// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include "FrameTimestamper.h"
#include "SerialSettings.h"
#include "protocol/IProtocolParser.h"
#include "protocol/ProtocolTypes.h"

#include <QElapsedTimer>
#include <QObject>

#include <atomic>
#include <memory>

class QSerialPort;
class QTimer;

// 在独立线程中持有 QSerialPort 与解析器，按批次向 GUI 发送数据
class SerialWorker : public QObject {
    Q_OBJECT

public:
    explicit SerialWorker(QObject *parent = nullptr);
    ~SerialWorker() override;

    // GUI 侧“在途批次”计数（与 Baud 共享所有权）。
    // 必须用 shared_ptr 而不是裸指针：worker 卡死时其线程会被放弃，
    // 它可能比 Baud 活得更久，裸指针会在窗口关闭后解引用已释放内存。
    // 必须在 moveToThread/start 之前、在 GUI 线程里设置。
    // 超过 kMaxQueuedBatches 时暂缓发送，把数据攒在本线程的 pending 缓冲里
    // 合并成更大的批次——否则 GUI 一卡，事件队列就会无限膨胀，越积越卡。
    using BackpressureCounter = std::shared_ptr<std::atomic<int>>;
    void setBackpressureCounter(const BackpressureCounter &counter)
    {
        m_backpressure = counter;
    }

    // 本次打开端口时的时间轴起点（秒）。
    // “断开再连”要继续上一次的时间轴（波形不能从头再来），所以起点由 GUI 侧
    // 按当前会话的最后一帧时刻给出（见 SerialWorker::openPort）；只有清空窗口
    // 才会把它重置回 0。必须在 moveToThread/start 之前设置。


public slots:
    // timeOrigin 是时间轴起点（秒）：重新连接时由 GUI 侧传当前会话的最后一帧时刻，
    // 新数据接着上一次的时间轴往后排；只有“清空”才会把它归零。
    void openPort(const SerialSettings &settings, ProtocolMode mode, double timeOrigin);
    void closePort();
    void changeProtocol(ProtocolMode mode);
    void writeBytes(const QByteArray &bytes);

signals:
    void opened();
    void closed();
    void protocolApplied();
    void errorOccurred(const QString &message);
    void rawBytesReceived(const QByteArray &bytes);
    void framesReceived(const FrameBatch &frames);
    // 实测采样周期（秒）与抖动（秒），由接收节奏自动推算
    void timingUpdated(double period, double jitter);

private slots:
    void onReadyRead();
    // force=true 时忽略背压，用于关闭端口时送出残留的最后一批
    void flushPending(bool force = false);
    void onSerialError(QSerialPort::SerialPortError error);

private:
    // 周期/抖动上报节流：串口批次可能非常密集，
    // 每批都发信号会把 GUI 线程淹没
    bool shouldReportTiming(double now);

    void closePortInternal(bool notify);

    static constexpr int kFlushIntervalMs = 16;
    static constexpr int kRawPendingLimit = 1024 * 1024;
    // pending 帧上限：超过就直接发出去，避免内存无限增长（真丢数据也比卡死好）
    static constexpr int kPendingFrameLimit = 20000;
    // 在途批次数上限：GUI 已排队的批次超过这个数就暂缓发送，合并成大批次。
    // 一次 flush 最多产生两批（raw + frames），正常 16 ms 节拍下计数在 0~2 之间
    // 波动，取 6 既不会误伤正常渲染，也能在 GUI 真卡住时把队列按在个位数。
    static constexpr int kMaxQueuedBatches = 6;

    QSerialPort *m_port = nullptr;
    std::unique_ptr<IProtocolParser> m_parser;
    ProtocolMode m_mode = ProtocolMode::RawData;
    QTimer *m_flushTimer = nullptr;
    QByteArray m_pendingRaw;
    FrameBatch m_pendingFrames;
    bool m_open = false;

    // 单调时钟，用于给每帧打时间戳
    QElapsedTimer m_clock;
    // 时间戳重建与采样周期估计
    FrameTimestamper m_timestamper;
    // 上报节流：记录上次上报时刻（秒，连接后）与是否已上报过
    double m_lastTimingReportTime = 0.0;
    bool m_timingReported = false;
    // 在途批次计数（与 Baud 共享所有权）；为空表示不做背压
    BackpressureCounter m_backpressure;
    // 上一次发送是否因背压被推迟：推迟期间攒下来的数据要尽快发出去
    bool m_backpressured = false;
    // 连续被背压挡回去的次数。计数万一因为丢批次卡在高位，
    // 串口线程就会永久停发——超过上限必须强行放行一批，宁可让 GUI 卡一下。
    int m_deferredCount = 0;
    static constexpr int kMaxDeferredFlushes = 120; // ≈2 s（16 ms 一拍）
};
