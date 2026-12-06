// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "ChannelStore.h"

#include <algorithm>
#include <cmath>
#include <limits>

void ChannelStore::ensureBuffers()
{
    if (m_channelCount <= 0) {
        m_data.clear();
        m_times.clear();
        return;
    }

    m_data.resize(m_channelCount);
    for (auto &channel : m_data) {
        if (channel.size() != kCapacity)
            channel.resize(kCapacity);
    }
    if (m_times.size() != kCapacity)
        m_times.resize(kCapacity);
}

void ChannelStore::resetTimeline()
{
    m_data.clear();
    m_times.clear();
    m_sampleCount = 0;
    m_firstIndex = 0;
}

FrameBatch ChannelStore::appendFrames(const FrameBatch &frames)
{
    FrameBatch accepted;

    for (const Frame &frame : frames) {
        const int count = frame.values.size();
        if (count <= 0 || count > kMaxChannels)
            continue;

        if (m_channelCount == 0) {
            m_channelCount = count;
            m_matchingChannelFrames = 0;
            ensureBuffers();
        } else if (count != m_channelCount) {
            if (m_matchingChannelFrames >= kChannelLockThreshold)
                continue;

            // 打开串口时可能正好处在一帧中间。通道数尚未稳定时，允许后续
            // 完整帧重新校准，避免首个残帧导致正确数据一直被整帧丢弃。
            m_channelCount = count;
            m_matchingChannelFrames = 0;
            resetTimeline();
            accepted.clear();
            ensureBuffers();
        }

        // 时间戳必须严格递增：indexAtTime()/nearestIndexAtTime() 直接在这条时间轴上
        // 二分，非单调会让测量区间、悬停取样与曲线裁剪全错位。
        // 正常路径由 FrameTimestamper 保证，但导入文件、跨重连残帧、以及
        // 未来新增的数据来源都可能把乱序时间戳送进来，这里做最后一道闸门：
        // 不大于上一帧的直接丢弃（宁少一个采样点，也不要破坏整条时间轴）。
        if (m_sampleCount > 0) {
            const double last = rawTime(m_sampleCount - 1);
            if (std::isfinite(last) && (!std::isfinite(frame.t) || frame.t <= last))
                continue;
        }

        // “连续同通道数”的计数只统计真正入库的帧：被上面时间轴闸门丢掉的
        // 坏帧若参与计数，启动初期几帧坏时间戳就能把通道数提前锁死，之后
        // 设备换通道数时会被“锁定后整帧丢弃”卡成空白。
        if (m_matchingChannelFrames < kChannelLockThreshold)
            ++m_matchingChannelFrames;

        const qint64 slot = m_sampleCount % kCapacity;
        for (int channel = 0; channel < m_channelCount; ++channel)
            m_data[channel][slot] = frame.values.at(channel);
        m_times[slot] = frame.t;

        ++m_sampleCount;
        accepted.append(frame);
    }

    trimByRetention();
    return accepted;
}

void ChannelStore::clear()
{
    m_channelCount = 0;
    m_matchingChannelFrames = 0;
    m_sampleCount = 0;
    m_firstIndex = 0;
    m_data.clear();
    m_times.clear();
}

void ChannelStore::unlockChannelCount()
{
    m_matchingChannelFrames = 0;
}

double ChannelStore::lastTime() const
{
    if (m_sampleCount <= 0 || m_times.isEmpty())
        return std::numeric_limits<double>::quiet_NaN();
    return rawTime(m_sampleCount - 1);
}

int ChannelStore::channelCount() const
{
    return m_channelCount;
}

qint64 ChannelStore::sampleCount() const
{
    return m_sampleCount;
}

void ChannelStore::setRetentionSeconds(double seconds)
{
    m_retentionSeconds = (std::isfinite(seconds) && seconds > 0.0) ? seconds : 0.0;
    trimByRetention();
}

double ChannelStore::retentionSeconds() const
{
    return m_retentionSeconds;
}

qint64 ChannelStore::firstStoredIndex() const
{
    return std::max<qint64>(std::max<qint64>(0, m_firstIndex), m_sampleCount - kCapacity);
}

double ChannelStore::rawTime(qint64 index) const
{
    if (index < 0 || index >= m_sampleCount || m_times.isEmpty())
        return std::numeric_limits<double>::quiet_NaN();
    return m_times.at(index % kCapacity);
}

// 按保留时长前移 m_firstIndex；容量上限（kCapacity）仍然生效，
// 两者取更严格者，保证任何采样率下内存与导出范围都不失控。
void ChannelStore::trimByRetention()
{
    if (m_retentionSeconds <= 0.0 || m_sampleCount <= 1 || m_times.isEmpty())
        return;

    // 容量上限必须先对齐：无限制模式（retention=0，例如 CSV 导入）或单批
    // 超过 kCapacity 时，m_firstIndex 会落后于环形缓冲的实际起点，它对应的
    // 槽位已被更新的样本覆盖。若先按时间扫描，rawTime() 读到偏新的时间会
    // 立刻 break，时间裁剪就退化成只剩容量上限（导出范围仍是 20 万点）。
    const qint64 capacityFirst = m_sampleCount - kCapacity;
    if (m_firstIndex < capacityFirst)
        m_firstIndex = capacityFirst;

    const double latest = rawTime(m_sampleCount - 1);
    if (!std::isfinite(latest))
        return;

    const double cutoff = latest - m_retentionSeconds;
    while (m_firstIndex + 1 < m_sampleCount) {
        const double time = rawTime(m_firstIndex);
        if (std::isfinite(time) && time >= cutoff)
            break;
        ++m_firstIndex;
    }
}

double ChannelStore::valueAt(int channel, qint64 index) const
{
    if (channel < 0 || channel >= m_channelCount)
        return std::numeric_limits<double>::quiet_NaN();
    if (index < firstStoredIndex() || index >= m_sampleCount)
        return std::numeric_limits<double>::quiet_NaN();

    return m_data.at(channel).at(index % kCapacity);
}

double ChannelStore::timeAt(qint64 index) const
{
    if (index < firstStoredIndex() || index >= m_sampleCount)
        return std::numeric_limits<double>::quiet_NaN();
    if (m_times.isEmpty())
        return std::numeric_limits<double>::quiet_NaN();

    return m_times.at(index % kCapacity);
}

qint64 ChannelStore::indexAtTime(double time) const
{
    if (m_sampleCount <= 0 || m_times.isEmpty())
        return -1;

    const qint64 first = firstStoredIndex();
    const qint64 last = m_sampleCount - 1;

    // 时间戳严格单调递增，可直接二分查找
    qint64 low = first;
    qint64 high = last;
    while (low < high) {
        const qint64 mid = low + (high - low + 1) / 2;
        if (timeAt(mid) <= time)
            low = mid;
        else
            high = mid - 1;
    }
    return low;
}

qint64 ChannelStore::nearestIndexAtTime(double time) const
{
    const qint64 index = indexAtTime(time);
    if (index < 0)
        return -1;

    const qint64 next = index + 1;
    if (next >= m_sampleCount)
        return index;

    const double current = timeAt(index);
    const double following = timeAt(next);
    if (!std::isfinite(current) || !std::isfinite(following))
        return index;

    return (time - current <= following - time) ? index : next;
}

double ChannelStore::estimatedPeriod() const
{
    if (m_sampleCount < 2 || m_times.isEmpty())
        return 0.0;

    const qint64 last = m_sampleCount - 1;
    const qint64 first = std::max(firstStoredIndex(), last - kDtWindow);
    if (last <= first)
        return 0.0;

    const double from = timeAt(first);
    const double to = timeAt(last);
    if (!std::isfinite(from) || !std::isfinite(to))
        return 0.0;

    return (to - from) / static_cast<double>(last - first);
}

double ChannelStore::periodJitter() const
{
    if (m_sampleCount < 3 || m_times.isEmpty())
        return 0.0;

    const qint64 last = m_sampleCount - 1;
    const qint64 first = std::max(firstStoredIndex(), last - kDtWindow);
    if (last - first < 2)
        return 0.0;

    double sum = 0.0;
    double sumSquares = 0.0;
    int used = 0;
    double previous = timeAt(first);
    for (qint64 index = first + 1; index <= last; ++index) {
        const double current = timeAt(index);
        if (!std::isfinite(previous) || !std::isfinite(current))
            continue;
        const double delta = current - previous;
        sum += delta;
        sumSquares += delta * delta;
        ++used;
        previous = current;
    }
    if (used < 2)
        return 0.0;

    const double mean = sum / used;
    const double variance = std::max(0.0, sumSquares / used - mean * mean);
    return std::sqrt(variance);
}

void ChannelStore::readRange(qint64 from, qint64 to,
                            QVector<double> &times, QVector<double> &values) const
{
    times.clear();
    values.clear();

    if (m_channelCount <= 0 || m_times.isEmpty())
        return;

    from = std::max(from, firstStoredIndex());
    to = std::min(to, m_sampleCount - 1);
    if (from > to)
        return;

    const int rows = static_cast<int>(to - from + 1);
    times.reserve(rows);
    values.reserve(static_cast<qsizetype>(rows) * m_channelCount);

    for (qint64 index = from; index <= to; ++index) {
        times.append(m_times.at(index % kCapacity));
        for (int channel = 0; channel < m_channelCount; ++channel)
            values.append(m_data.at(channel).at(index % kCapacity));
    }
}

ChannelStore::RangeStats ChannelStore::rangeStats(int channel, qint64 from, qint64 to,
                                                 bool computeMedian) const
{
    RangeStats stats;
    if (channel < 0 || channel >= m_channelCount || m_sampleCount <= 0)
        return stats;

    from = std::max(from, firstStoredIndex());
    to = std::min(to, m_sampleCount - 1);
    if (from > to)
        return stats;

    const auto &data = m_data.at(channel);

    // 第一遍：极值 + 求和，同时把有效样本收进临时缓冲（中位数要用）。
    // 区间长度上限是 kCapacity，复用成员缓冲，避免每 250 ms 重新分配一大块内存。
    QVector<double> &samples = m_statsScratch;
    samples.clear();
    if (computeMedian)
        samples.reserve(static_cast<qsizetype>(to - from + 1));

    double sum = 0.0;
    for (qint64 index = from; index <= to; ++index) {
        const double value = data.at(index % kCapacity);
        if (!std::isfinite(value))
            continue;
        if (!stats.hasData) {
            stats.minValue = stats.maxValue = value;
            stats.hasData = true;
        } else {
            stats.minValue = std::min(stats.minValue, value);
            stats.maxValue = std::max(stats.maxValue, value);
        }
        sum += value;
        if (computeMedian)
            samples.append(value);
        else
            ++stats.count;
    }
    if (!stats.hasData)
        return stats;

    if (computeMedian)
        stats.count = samples.size();
    stats.mean = sum / static_cast<double>(stats.count);
    if (!computeMedian)
        return stats;

    // 第二遍：中位数。偶数个取中间两数的平均；用 nth_element 做线性选择，
    // 不对整个区间排序（一个缓冲窗口内最多 20 万点）。
    const qsizetype middle = samples.size() / 2;
    std::nth_element(samples.begin(), samples.begin() + middle, samples.end());
    const double upperMedian = samples.at(middle);
    if (samples.size() % 2 == 1) {
        stats.median = upperMedian;
    } else {
        const double lowerMedian = *std::max_element(samples.begin(), samples.begin() + middle);
        stats.median = (lowerMedian + upperMedian) / 2.0;
    }
    return stats;
}

QVector<double> ChannelStore::latestValues() const
{
    QVector<double> values;
    if (m_channelCount <= 0 || m_sampleCount <= 0)
        return values;

    values.reserve(m_channelCount);
    const qint64 latest = m_sampleCount - 1;
    for (int channel = 0; channel < m_channelCount; ++channel)
        values.append(valueAt(channel, latest));
    return values;
}
