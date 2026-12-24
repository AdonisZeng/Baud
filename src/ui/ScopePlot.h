// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include "model/ChannelConfig.h"
#include "model/ChannelStore.h"
#include "protocol/ProtocolTypes.h"

#include "qcustomplot.h"

#include <QColor>
#include <QElapsedTimer>
#include <QMetaType>
#include <QPoint>
#include <QString>
#include <QVector>

class QContextMenuEvent;
class QEvent;
class QMouseEvent;
class QWheelEvent;

// 单个通道在测量区间 [A, B] 内的统计结果（只统计可见通道）
struct MeasureStat {
    int channel = 0;
    bool hasData = false;
    qint64 count = 0;         // 区间内参与统计的有效样本数
    double minValue = 0.0;
    double maxValue = 0.0;
    double meanValue = 0.0;   // 区间算术平均
    double medianValue = 0.0; // 区间中位数
};

// 一次测量结果：A/B 时间 + 各可见通道统计
struct MeasurementInfo {
    bool hasRange = false;   // A/B 都是有效时间坐标
    bool hasData = false;    // 至少已收到一个采样点
    double from = 0.0;       // A（秒）
    double to = 0.0;         // B（秒）
    QVector<MeasureStat> stats;
};

// 目前是 GUI 线程内直连，走队列连接前必须先注册，这里提前声明
Q_DECLARE_METATYPE(MeasureStat)
Q_DECLARE_METATYPE(MeasurementInfo)

// 基于 QCustomPlot 的实时波形控件
class ScopePlot : public QCustomPlot {
    Q_OBJECT

public:
    explicit ScopePlot(QWidget *parent = nullptr);

    // 缓冲窗口长度（毫秒）。它同时是“数据保留时长”与“可回看范围”。
    //
    // 上限取 10 分钟：窗口本身几乎不占内存（ChannelStore 固定按 200000 点/通道
    // 分配环形缓冲），但它决定“最多能往回看多久”。真正卡住回看长度的是点数：
    // 200000 点/通道在 1 kHz 下只有 200 s、在 10 kHz 下只有 20 s，因此
    // 超过点数上限后窗口再大也看不到更早的数据——这种情况下
    // bufferRange() 会把窗口左界收在真实数据起点上，不再留一片空白。
    static constexpr qint64 kMinViewSpanMs = 10;
    static constexpr qint64 kMaxViewSpanMs = 600000;
    static constexpr qint64 kDefaultViewSpanMs = 25000;

    void setChannelCount(int count);
    void appendFrames(const FrameBatch &frames, qint64 firstSampleIndex);
    void rebuildFromStore(const ChannelStore &store);
    void setChannelVisible(int channel, bool visible);
    bool isChannelVisible(int channel) const;
    void setFollowLatest(bool follow);
    void setPaused(bool paused);
    // 实测采样周期（秒），用于判断数据流中断并断开折线
    void setSamplePeriod(double seconds);
    void setStore(const ChannelStore *store);
    // 通道配置（自定义名称 / 类型 / 码表），为空时全部按默认 CH{n} 处理。
    // 允许传 nullptr：退出时解除引用，避免配置对象先于本控件析构。
    void setChannelConfig(const ChannelConfig *config);
    // 通道名称改动后刷新图例与悬停标签
    void refreshChannelNames();
    void clearData();
    qint64 viewSpan() const;
    // 关闭/恢复“缓冲窗口”限制：CSV 导入的是离线文件，需要能整体回看。
    // 恢复限制时立即按窗口裁剪曲线数据。
    void setBufferUnlimited(bool unlimited);

signals:
    void viewSpanChanged(qint64 spanMs);
    void followLatestChanged(bool follow);
    void measurementChanged(const MeasurementInfo &info);

public slots:
    // 按当前主题重新着色（背景、坐标轴、网格、游标、悬停、图例、曲线）
    void applyTheme();
    void refresh();
    void setViewSpan(qint64 span);
    void resetView();
    void clearMarkers();

protected:
    void wheelEvent(QWheelEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    // 特殊游标 id 为负数，用户固定的游标 id >= 0
    static constexpr int kStartMarkerId = -2;
    static constexpr int kEndMarkerId = -1;

    struct Marker {
        int id = 0;
        double x = 0.0;   // X 坐标（秒）
        QColor color;
        QCPItemLine *line = nullptr;
        QCPItemText *label = nullptr;
    };

    void setupStyle();
    void resetYRange();
    void setupItems();
    void rebuildValueLabels(int count);

    // 以“最新时刻 - 窗口长度”为显示窗口；无数据时窗口为 [-span, 0]，
    // 让左右边界在连接前就可见。导入（无限制）模式下显示整段数据。
    void applyWindow();
    void setXRangeProgrammatic(double lower, double upper);
    void setYRangeProgrammatic(double lower, double upper);
    // 缓冲区两端的时间坐标（左界/右界游标就画在这里，不再固定贴视口）
    void bufferRange(double &lower, double &upper) const;
    // 估计当前有效采样周期（秒）：优先用上报的实测周期，其次 store 估计值，
    // 都没有时从曲线末尾相邻点的平均间隔推算；无法估计返回 0。
    double estimatedPeriodSeconds() const;
    // 跟随状态滚轮缩放的最小时间跨度（秒）：至少容纳约 20 个采样点，
    // 避免低采样率（如 200 Hz / 周期 5 ms）下放大到 1 ms 只剩 1 个点导致折线消失
    double minFollowSpanSeconds() const;
    // 缩放/拖动后把 X 范围夹回缓冲窗口（宽度不超过窗口长度）
    void clampXRange();
    // 按缓冲时长裁剪曲线数据；kCapacity 点数上限仍然兜底
    void trimGraphData();
    // 只清曲线数据，保留用户固定的游标（暂停恢复时使用）
    void clearGraphData();

    QCPItemLine *createVerticalLine(const QColor &color, bool dashed);
    QCPItemText *createBadge(const QColor &color);
    void setVerticalLineX(QCPItemLine *line, double x);
    void setHorizontalLineY(QCPItemLine *line, double y);

    void addFixedMarker(double x);
    int markerAt(const QPoint &pos) const;
    void setMeasureEnd(bool start, const QPoint &pos);
    void removeMarkerAt(int index);
    void syncMarkers();
    // 悬停竖线与数值标签。竖线按鼠标像素锚定：波形刷新导致 X 轴滚动时，
    // 竖线仍停在鼠标位置，只有它对应的时间与数值随波形更新。
    void syncHover(const QPoint &pos, bool requestReplot = true);
    void hideHover();
    void updateMeasurement();
    // 周期刷新时按上次统计耗时退避：区间覆盖整个 20 万点缓冲、64 个通道全可见时
    // 一次统计要 ~100 ms，固定 250 ms 节流会吃掉 40% 的 GUI 线程。
    void maybeUpdateMeasurement();
    // 测量区间是否仍是默认的“整段缓冲”（A/B 为两条边界游标）。
    // 是则统计可以低频刷新，否则必须保持 250 ms 节奏。
    bool hasFixedMarkers() const;
    void setFollow(bool follow, bool autoY);

    bool isXBand(const QPoint &pos) const;
    bool isYBand(const QPoint &pos) const;
    bool isPlotArea(const QPoint &pos) const;
    double markerX(int id) const;
    // 按时间坐标取最近的采样点值
    double sampleValueAt(const QCPGraph *graph, double time) const;
    // 时间坐标 -> 最接近的采样序号
    qint64 indexAtTime(double time) const;
    // 通道显示名（自定义名称，未设置时为 CH{n}）
    QString channelDisplayName(int channel) const;
    // 通道数值显示文本：命中码表时为“码名：码值”，否则为数值本身
    QString channelValueText(int channel, double value) const;

    const ChannelStore *m_store = nullptr;
    const ChannelConfig *m_config = nullptr;
    QVector<QCPGraph *> m_graphs;
    QVector<QCPItemText *> m_valueLabels;
    QVector<Marker> m_markers;

    QCPItemText *m_hint = nullptr;
    QCPItemLine *m_hoverVertical = nullptr;
    QCPItemLine *m_hoverHorizontal = nullptr;
    QCPItemText *m_hoverXBadge = nullptr;
    QCPItemText *m_hoverYBadge = nullptr;

    QPoint m_pressPosition;
    // 鼠标位置（控件坐标）：悬停竖线按它锚定，刷新时竖线不会被波形带走
    QPoint m_lastMousePos;
    bool m_mouseInside = false;
    qint64 m_latestSample = -1;    // 最新帧的序号（查环形缓冲用）
    double m_latestTime = 0.0;      // 最新帧的时间坐标（秒）
    qint64 m_viewSpan = kDefaultViewSpanMs;  // 视图窗口长度（毫秒）
    double m_samplePeriod = 0.0;             // 实测采样周期（秒），0 表示未知
    int m_nextMarkerId = 0;
    int m_measureA = kStartMarkerId;
    int m_measureB = kEndMarkerId;
    bool m_followLatest = true;
    bool m_autoY = true;
    // 跟随最新时的自定义时间跨度（秒，对应 X 轴放大后的窗口宽度）：
    // <= 0 表示未缩放、跟随整个缓冲区；> 0 时视窗为 [latest - m_followXSpanSec, latest]，
    // 滚轮缩放 X 只改这个跨度，不退出跟随。
    double m_followXSpanSec = 0.0;
    bool m_paused = false;
    // 为 true 时不按缓冲时长裁剪；缩放/平移范围改为“已加载数据的首尾”
    // （CSV 导入的离线数据，仍受 kCapacity 点数上限约束）
    bool m_bufferUnlimited = false;
    bool m_pressWasClick = false;
    bool m_hoverVerticalVisible = false;
    // 程序内调整坐标范围时置位，避免被当成用户缩放而关闭“跟随最新”/自动 Y
    bool m_settingRange = false;
    QString m_lastMeasurement;
    QElapsedTimer m_measureTimer;
    // 上一次 updateMeasurement() 的耗时（毫秒），用于自适应节流间隔
    qint64 m_lastMeasureCostMs = 0;
};
