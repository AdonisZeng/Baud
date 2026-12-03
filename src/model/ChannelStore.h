// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include "protocol/ProtocolTypes.h"

#include <QVector>

// GUI 线程内的通道环形缓冲；启动初期自动校准通道数，稳定后锁定
class ChannelStore {
public:
    static constexpr int kMaxChannels = 64;
    static constexpr int kChannelLockThreshold = 4;
    static constexpr qint64 kCapacity = 200000;

    // 自动估计采样周期与抖动时使用的窗口长度（帧）
    static constexpr int kDtWindow = 64;

    // 一个通道在某个样本区间内的统计结果（非有限值一律跳过）
    struct RangeStats {
        bool hasData = false;
        qint64 count = 0;      // 参与统计的有效样本数（已排除 nan/inf）
        double minValue = 0.0;
        double maxValue = 0.0;
        double mean = 0.0;     // 算术平均
        double median = 0.0;   // 中位数（偶数个取中间两数的平均）
    };

    FrameBatch appendFrames(const FrameBatch &frames);
    void clear();

    // 重新打开串口（同一会话继续）时调用：只解除通道数锁定，不清数据。
    // 锁定后通道数不匹配的帧会被整帧丢弃，而重新连接后设备可能换了通道数；
    // 解除锁定后若通道数真的变了，appendFrames 会按既有规则重置时间轴
    // （不同通道数的数据本来也没法拼在一起）。
    void unlockChannelCount();
    // 最后一个样本的时间戳（秒）；无数据时返回 NaN
    double lastTime() const;

    // 数据保留时长（秒）：只保留最近 N 秒的样本，0 表示不按时间裁剪。
    // 与 kCapacity 的点数上限同时生效，先到者为准。
    void setRetentionSeconds(double seconds);
    double retentionSeconds() const;

    int channelCount() const;
    qint64 sampleCount() const;
    qint64 firstStoredIndex() const;

    double valueAt(int channel, qint64 index) const;
    // 区间统计：最小 / 最大 / 平均 / 中位数，一次扫描完成（中位数额外做一次
    // 线性选择，不整体排序）。非有限值一律跳过，与绘图、导出、极值语义一致。
    // computeMedian=false 时只算 min/max/mean：通道表的“最近 1000 点极值”
    // 每 250 ms 刷一次且用不到中位数，没必要为此做线性选择。
    RangeStats rangeStats(int channel, qint64 from, qint64 to,
                          bool computeMedian = true) const;
    QVector<double> latestValues() const;

    // 第 index 帧的时间轴坐标（秒，相对本次会话起点）
    double timeAt(qint64 index) const;
    // 时间轴坐标 -> 帧序号（二分查找，插值到相邻两帧之间）
    qint64 indexAtTime(double time) const;
    // 时间轴坐标 -> 最接近的帧序号
    qint64 nearestIndexAtTime(double time) const;
    // 自动估计的采样周期（秒），数据不足时返回 0
    double estimatedPeriod() const;
    // 采样周期抖动（标准差，秒），数据不足时返回 0
    double periodJitter() const;

    // 批量读取 [from, to] 区间的数据用于导出。
    // times 长度为行数，values 按行主序展开（行 * 通道数 + 通道）。
    void readRange(qint64 from, qint64 to,
                   QVector<double> &times, QVector<double> &values) const;

private:
    void ensureBuffers();
    void resetTimeline();
    void trimByRetention();
    // 绕过 firstStoredIndex() 的槽位访问，供裁剪时统计使用
    double rawTime(qint64 index) const;

    int m_channelCount = 0;
    int m_matchingChannelFrames = 0;
    qint64 m_sampleCount = 0;
    // 环形缓冲中最早有效样本的绝对序号（按时间裁剪时前移）
    qint64 m_firstIndex = 0;
    double m_retentionSeconds = 0.0;
    QVector<QVector<double>> m_data;
    // 与 m_data 同槽位的时间轴（秒，SerialWorker 侧以连接时刻为零点）
    QVector<double> m_times;
    // rangeStats() 的中位数临时缓冲：复用同一块内存，
    // 避免每 250 ms 为每个可见通道重新分配最多 20 万个 double。
    mutable QVector<double> m_statsScratch;
};
