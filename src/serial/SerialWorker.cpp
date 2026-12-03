// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "SerialWorker.h"

#include "protocol/ParserFactory.h"

#include <QSerialPort>
#include <QTimer>

namespace {
// 周期/抖动上报节流（毫秒）：串口批次可能非常密集，
// 每个批次都发 timingUpdated 会把 GUI 线程淹没（每批都刷一次状态栏）。
constexpr int kTimingReportIntervalMs = 200;
} // namespace

SerialWorker::SerialWorker(QObject *parent)
    : QObject(parent)
{
    m_flushTimer = new QTimer(this);
    m_flushTimer->setInterval(kFlushIntervalMs);
    m_flushTimer->setSingleShot(false);
    // 不能直接把 &SerialWorker::flushPending 交给 connect：
    // 带默认实参的成员函数取地址后不匹配 Qt 的槽签名，用 lambda 包一层
    connect(m_flushTimer, &QTimer::timeout, this, [this]() { flushPending(); });
}

SerialWorker::~SerialWorker()
{
    closePortInternal(false);
}

void SerialWorker::openPort(const SerialSettings &settings, ProtocolMode mode,
                           double timeOrigin)
{
    closePortInternal(true);

    m_mode = mode;
    m_parser = createParser(mode);

    // QSerialPort 必须在工作线程内创建
    m_port = new QSerialPort(this);
    m_port->setPortName(settings.portName);
    m_port->setBaudRate(settings.baudRate);
    m_port->setDataBits(settings.dataBits);
    m_port->setParity(settings.parity);
    m_port->setStopBits(settings.stopBits);
    m_port->setFlowControl(settings.flowControl);

    if (!m_port->open(QIODevice::ReadWrite)) {
        const QString message = QStringLiteral("无法打开串口 %1：%2")
                                    .arg(settings.portName, m_port->errorString());
        delete m_port;
        m_port = nullptr;
        m_parser.reset();
        emit errorOccurred(message);
        return;
    }

    connect(m_port, &QSerialPort::readyRead, this, &SerialWorker::onReadyRead);
    connect(m_port, &QSerialPort::errorOccurred, this, &SerialWorker::onSerialError);

    m_open = true;
    m_flushTimer->start();
    // 时钟从本次连接开始计时，帧时间戳 = 时间轴起点 + “连接后多少秒”。
    // 起点由 GUI 侧按会话最后一帧给出：断开再连要接着上一次的时间轴走，
    // 只有“清空”才把它归零，否则重连后波形会从 0 重新开始、
    // 与缓冲里残留的旧数据时间轴重叠。
    m_clock.restart();
    m_timestamper.reset(timeOrigin);
    m_lastTimingReportTime = 0.0;
    m_timingReported = false;
    emit opened();
}

void SerialWorker::closePort()
{
    closePortInternal(true);
}

void SerialWorker::closePortInternal(bool notify)
{
    if (!m_port)
        return;

    if (m_flushTimer)
        m_flushTimer->stop();

    flushPending(true);

    // 必须在 close() 之前置位：close() 挂住时，任何后续回调都不该再认为端口可用
    m_open = false;
    // 先断开信号再关：设备已掉线时 close() 可能长时间不返回，
    // 期间 QSerialPort 仍可能发 errorOccurred/readyRead，回调进已失效状态。
    m_port->disconnect(this);
    // clear() 只丢弃读写缓冲，比 close() 轻；真正释放句柄仍靠 close()，
    // 但它必须在没有回调的前提下执行。
    m_port->clear();
    m_port->close();
    // 不能用 delete：close() 期间若有其它线程仍在持有该对象的引用会崩，
    // 而且删除会在关闭路径上再跑一次析构。交给事件循环回收。
    m_port->deleteLater();
    m_port = nullptr;
    m_parser.reset();
    m_pendingRaw.clear();
    m_pendingFrames.clear();
    m_backpressured = false;
    m_deferredCount = 0;

    if (notify)
        emit closed();
}

void SerialWorker::changeProtocol(ProtocolMode mode)
{
    if (m_mode != mode) {
        m_mode = mode;
        m_parser = createParser(mode);
        // 丢弃上一协议残留的原始字节，避免切换后仍被送到监视页
        m_pendingRaw.clear();
        m_pendingFrames.clear();
    }
    // 无论模式是否变化都要回执，GUI 侧据此恢复接收
    emit protocolApplied();
}

void SerialWorker::writeBytes(const QByteArray &bytes)
{
    if (!m_open || !m_port) {
        emit errorOccurred(QStringLiteral("串口未连接，无法发送数据"));
        return;
    }
    m_port->write(bytes);
}

void SerialWorker::onReadyRead()
{
    if (!m_port)
        return;

    const QByteArray chunk = m_port->readAll();
    if (chunk.isEmpty())
        return;

    // 本批数据的到达时刻（单调时钟，秒）。
    // QElapsedTimer::nsecsElapsed() 是纳秒，必须经 FrameTimestamper 换算成秒，
    // 否则时间轴、周期估计和 CSV 元数据会整体放大 1000 倍。
    const double chunkTime =
        FrameTimestamper::secondsFromNanoseconds(m_clock.nsecsElapsed());

    m_pendingRaw.append(chunk);
    if (m_pendingRaw.size() > kRawPendingLimit)
        m_pendingRaw = m_pendingRaw.right(kRawPendingLimit);

    if (!m_parser)
        return;

    FrameBatch frames = m_parser->feed(chunk);
    if (!frames.isEmpty()) {
        const bool timingChanged = m_timestamper.onChunk(chunkTime, frames.size());
        m_timestamper.stamp(frames, chunkTime);
        if (timingChanged && shouldReportTiming(chunkTime))
            emit timingUpdated(m_timestamper.period(), m_timestamper.jitter());
        m_pendingFrames += frames;
        // 背压期间 pending 会一直攒，必须有硬上限：超过 kPendingFrameLimit 就
        // 丢掉最旧的一半。宁可少画一段，也不能让串口线程把内存吃光。
        if (m_pendingFrames.size() > kPendingFrameLimit) {
            if (m_backpressure
                && m_backpressure->load(std::memory_order_relaxed) >= kMaxQueuedBatches) {
                m_pendingFrames.remove(0, m_pendingFrames.size() / 2);
            } else {
                flushPending();
            }
        }
    }
}

bool SerialWorker::shouldReportTiming(double now)
{
    if (!m_timingReported) {
        m_timingReported = true;
        m_lastTimingReportTime = now;
        return true;
    }
    if ((now - m_lastTimingReportTime) * 1000.0 < kTimingReportIntervalMs)
        return false;

    m_lastTimingReportTime = now;
    return true;
}

void SerialWorker::flushPending(bool force)
{
    const bool hasRaw = !m_pendingRaw.isEmpty();
    const bool hasFrames = !m_pendingFrames.isEmpty();
    if (!hasRaw && !hasFrames)
        return;

    // 背压：GUI 线程欠着的批次太多时先不发，数据继续攒在本线程的 pending 缓冲里，
    // 下次 flush 合并成一个更大的批次。这样 GUI 卡住时事件队列不会无限膨胀
    // （原来每 16 ms 无条件 emit，GUI 一慢就形成“越积越卡”的正反馈）。
    // 但背压不能无限期：万一计数因为丢批次卡在高位，串口线程会永久停发，
    // 表现为“连接着却再也不来数据”。超过上限就强行放行一批。
    // force=true 用于关闭端口：残留的最后一批必须送出去，不能静默丢掉。
    if (!force && m_backpressure
        && m_backpressure->load(std::memory_order_relaxed) >= kMaxQueuedBatches) {
        if (++m_deferredCount < kMaxDeferredFlushes) {
            m_backpressured = true;
            return;
        }
        // 强行放行：计数清零重新开始，接受一次 GUI 抖动
        m_deferredCount = 0;
        m_backpressure->store(0, std::memory_order_relaxed);
    } else if (!force) {
        m_deferredCount = 0;
    }

    // 攒了多轮才发出去时，把定时器调快一点，尽快把积压送走
    if (m_backpressured && m_flushTimer && m_open) {
        m_backpressured = false;
        m_flushTimer->start(kFlushIntervalMs);
    }

    if (hasFrames) {
        if (m_backpressure)
            m_backpressure->fetch_add(1, std::memory_order_relaxed);
        // 先换出来再 emit：emit 会同步投递到 GUI 队列，之后本线程不再碰这批数据
        FrameBatch batch;
        batch.swap(m_pendingFrames);
        emit framesReceived(batch);
    }
    if (hasRaw) {
        if (m_backpressure)
            m_backpressure->fetch_add(1, std::memory_order_relaxed);
        QByteArray raw;
        raw.swap(m_pendingRaw);
        emit rawBytesReceived(raw);
    }
}

void SerialWorker::onSerialError(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError || !m_port)
        return;

    const QString message = QStringLiteral("串口错误：%1").arg(m_port->errorString());
    emit errorOccurred(message);

    switch (error) {
    case QSerialPort::ResourceError:
    case QSerialPort::PermissionError:
    case QSerialPort::DeviceNotFoundError:
        // 不能在 QSerialPort 自己发射信号的调用栈里销毁它：
        // 先断开信号，再延后到下一轮事件循环关闭并释放
        m_open = false;
        if (m_flushTimer)
            m_flushTimer->stop();
        m_port->disconnect(this);
        QMetaObject::invokeMethod(this, [this]() { closePortInternal(true); },
                                  Qt::QueuedConnection);
        break;
    default:
        break;
    }
}
