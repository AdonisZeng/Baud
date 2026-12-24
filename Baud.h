// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include "io/DataExporter.h"
#include "model/ChannelConfig.h"
#include "model/ChannelStore.h"
#include "protocol/ProtocolTypes.h"
#include "serial/PortEnumerator.h"
#include "serial/SerialSettings.h"
#include "ui_Baud.h"

#include <QMainWindow>

#include <QElapsedTimer>
#include <QHash>
#include <QList>

#include <atomic>
#include <memory>

class QAction;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QThread;
class QTimer;
class DataImporter;
class ScopePlot;
class SerialWorker;
class UpdateChecker;
class UpdateDialog;

class Baud : public QMainWindow {
    Q_OBJECT

public:
    explicit Baud(QWidget *parent = nullptr);
    ~Baud() override;

signals:
    // timeOrigin：本次连接的时间轴起点（秒）。断开再连要接着上一次的时间轴走，
    // 波形不能从 0 重新开始（只有“清空”才会归零）。
    void openPortRequested(const SerialSettings &settings, ProtocolMode mode, double timeOrigin);
    void closePortRequested();
    void protocolChangeRequested(ProtocolMode mode);
    void writeRequested(const QByteArray &bytes);
    // 请求后台枚举串口（GUI 线程不阻塞）
    void portScanRequested();

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onConnectClicked();
    void onPauseClicked();
    void onClearClicked();
    void onProtocolChanged(int index);
    void onRefreshPortsClicked();
    void onPortRefreshTimer();
    void onPortsEnumerated(const PortEntryList &ports);
    void onWorkerOpened();
    void onWorkerClosed();
    void onWorkerProtocolApplied();
    void onWorkerError(const QString &message);
    void onRawBytesReceived(const QByteArray &bytes);
    void onFramesReceived(const FrameBatch &frames);
    void onUiTimer();
    void onRateTimer();
    void onRenderTimer();
    void onWatchdogTimer();
    void onSendClicked();
    void onRawModeChanged(int index);
    void onSendModeChanged(int index);
    // 导入：format 为 DataImporter::Format 的整数值（-1 表示按内容自动识别）
    void onImportData(int format);
    void onExportNeedMore();
    void onExportFinished(bool ok, const QString &message);
    void onImportFrames(const FrameBatch &frames);
    void onImportFinished(bool ok, const QString &message, qint64 rowCount, int channelCount);
    void onTimingUpdated(double period, double jitter);
    void onThemeToggled();

private:
    void buildUi();
    void setupSerialThread();
    void setupPortThread();
    void setupTimers();
    void refreshPorts();
    // 请求异步枚举串口（结果由 onPortsEnumerated 回填下拉框）
    void requestPortScan();
    // 关掉并重建串口线程与 worker。worker 卡在驱动调用里时，
    // 只能放弃旧线程（泄漏一个 QThread 对象），换一个干净线程继续用，
    // 否则用户只能拔 USB 换口。
    bool restartSerialThread(const QString &reason);
    void updateConnectionUi();
    void updateStatus();
    void rebuildChannelTable(int channelCount);
    void updateChannelTable();
    void refreshChannelSwatches();
    // 通道配置：自定义名称、通道类型（状态码/错误码）与码表
    void showChannelConfigDialog();
    // 配置改动后同步到图例与合并后的通道/测量表
    void applyChannelConfigToUi();
    // 把缓存的 A→B 区间统计写回合并表的“最小/最大/平均/中位”四列；
    // 未勾选的通道保留行与当前值，区间列显示 -- 并弱化颜色
    void applyMeasurementToTable();
    // 通道名称单元格的提示文字
    QString channelTypeTooltip(int channel) const;
    void updateThemeButton();
    void showUserGuide();
    // saveAs=false：直接存到设置里的默认目录（文件名自动带时间戳）
    // saveAs=true ：弹出文件对话框，并记住这次选的目录（与默认目录分开）
    void startExport(DataExporter::Format format, bool saveAs);
    // “保存”用的落盘路径：默认导出目录 + 自动文件名
    QString autoExportPath(DataExporter::Format format) const;
    // 设置对话框（导出默认保存路径）
    void showSettingsDialog();
    // 导出/导入线程的收尾：超时则脱离父子关系（运行中的 QThread 不能析构）
    bool stopIoThread(QThread *&thread);
    void abortExport(const QString &message);
    void appendRawData(const QByteArray &bytes);
    // 下一次打开串口的时间轴起点（秒）：取当前会话最后一帧的时刻，
    // 让断开重连后的新数据接着上一次的波形往后排。
    double sessionTimeOrigin() const;
    // 重新打开串口前调用：保留波形，只复位会话级状态（暂停、速率统计）
    void continueSession();
    void resetSession();
    void stopSerialThread();
    void stopPortThread();
    void stopIoThreads();
    void checkForUpdates(bool automatic);

    SerialSettings currentSettings() const;
    ProtocolMode currentProtocol() const;

    Ui::BaudClass ui;

    SerialWorker *m_worker = nullptr;
    QThread *m_serialThread = nullptr;
    // 在途批次计数（串口线程 → GUI 线程的背压信号量）。
    // 用 shared_ptr 共享所有权：worker 卡死时其线程会被放弃，
    // 它可能比本窗口活得更久，裸指针会在窗口关闭后解引用已释放内存。
    // 串口线程重建后继续复用同一个计数器。
    std::shared_ptr<std::atomic<int>> m_inflightBatches;
    // 异步串口枚举线程
    QThread *m_portThread = nullptr;
    PortEnumerator *m_portEnumerator = nullptr;
    bool m_portScanPending = false;
    ChannelStore m_store;
    ChannelConfig m_channelConfig;
    ScopePlot *m_scope = nullptr;
    QStackedWidget *m_stack = nullptr;
    QSpinBox *m_viewSpanSpin = nullptr;
    QPushButton *m_followButton = nullptr;
    QPushButton *m_clearMarkersButton = nullptr;
    QLabel *m_measureSummary = nullptr;
    QLabel *m_measureDelta = nullptr;
    QPushButton *m_themeButton = nullptr;
    QPushButton *m_settingsButton = nullptr;

    QComboBox *m_portCombo = nullptr;
    QComboBox *m_baudCombo = nullptr;
    QComboBox *m_dataBitsCombo = nullptr;
    QComboBox *m_parityCombo = nullptr;
    QComboBox *m_stopBitsCombo = nullptr;
    QComboBox *m_flowCombo = nullptr;
    QPushButton *m_refreshPortsButton = nullptr;
    QPushButton *m_connectButton = nullptr;

    QComboBox *m_protocolCombo = nullptr;
    QPushButton *m_pauseButton = nullptr;
    QPushButton *m_clearButton = nullptr;

    // 导入/导出期间要禁用的菜单项
    // 导入/导出相关的全部菜单项（导出三种格式 × 保存/另存为，导入三种格式），
    // 这些操作进行期间统一禁用，避免同时跑两个或把导出区间清掉。
    QList<QAction *> m_ioActions;

    QTableWidget *m_channelTable = nullptr;
    QPushButton *m_channelConfigButton = nullptr;
    // A→B 区间统计缓存（键为通道号，只含当前可见通道）：
    // 由 ScopePlot::measurementChanged 写入，勾选/取消勾选时立即重算回填，
    // 不必让 4 Hz 的“当前值”刷新去重复扫描大区间
    struct RangeStatCache {
        bool hasData = false;
        qint64 count = 0;
        double minValue = 0.0;
        double maxValue = 0.0;
        double meanValue = 0.0;
        double medianValue = 0.0;
    };
    QHash<int, RangeStatCache> m_rangeStats;
    QPlainTextEdit *m_rawMonitor = nullptr;
    QComboBox *m_rawModeCombo = nullptr;

    QLineEdit *m_sendEdit = nullptr;
    QComboBox *m_sendModeCombo = nullptr;
    QComboBox *m_lineEndingCombo = nullptr;
    QPushButton *m_sendButton = nullptr;

    QLabel *m_statusState = nullptr;
    QLabel *m_statusRxRate = nullptr;
    QLabel *m_statusFrameRate = nullptr;
    QLabel *m_statusTiming = nullptr;
    QLabel *m_statusSamples = nullptr;
    QLabel *m_statusChannels = nullptr;

    QTimer *m_renderTimer = nullptr;
    QTimer *m_uiTimer = nullptr;
    QTimer *m_rateTimer = nullptr;
    QTimer *m_portTimer = nullptr;
    // 接收看门狗：端口 open 但长时间没有数据时主动重连一次
    QTimer *m_watchdogTimer = nullptr;

    UpdateChecker *m_updateChecker = nullptr;
    UpdateDialog *m_updateDialog = nullptr;

    // 数据导出（CSV / Markdown）与 CSV 导入
    QThread *m_exportThread = nullptr;
    DataExporter *m_exporter = nullptr;
    QThread *m_importThread = nullptr;
    DataImporter *m_importer = nullptr;
    qint64 m_exportFrom = 0;
    qint64 m_exportTo = 0;
    qint64 m_exportCursor = 0;

    bool m_connected = false;
    bool m_connecting = false;
    bool m_paused = false;
    bool m_shuttingDown = false;
    // 是否还有一次“用户点了断开、正在等 worker 回 closed”。
    // 断开兜底定时器只认这个标记，不能看 m_connected：用户断开后立刻重连时，
    // m_connected 已经是新连接的状态，回调会把刚连上的端口又拆掉。
    bool m_disconnectPending = false;
    bool m_acceptData = true;
    bool m_plotDirty = false;
    // 导出期间冻结接收：保证导出区间对应的缓冲数据不被新数据覆盖
    bool m_exporting = false;
    // 导入期间丢弃串口数据：避免串口帧与导入帧混进同一份缓冲
    bool m_importing = false;
    int m_lastChannelCount = 0;
    int m_hexColumn = 0;
    // 看门狗状态：上次收到字节的时刻（单调计时器）与连续无数据的检查次数
    QElapsedTimer m_lastRxTimer;
    int m_idleChecks = 0;
    // 本次打开端口后是否真的收到过数据：从没来过数据（设备本来就不发）
    // 不能当成链路僵死，否则看门狗会无限重连
    bool m_rxSinceOpen = false;
    // RawData ASCII 监视页的字符总量（maximumBlockCount 只管段落数，
    // 设备发不带换行的连续文本时会无限增长）
    qint64 m_rawTextChars = 0;

    qint64 m_rxBytes = 0;
    qint64 m_acceptedFrames = 0;
    qint64 m_lastRxBytes = 0;
    qint64 m_lastFrames = 0;
    qint64 m_rxRate = 0;
    qint64 m_frameRate = 0;

    // 由串口线程实测的采样周期与抖动（秒）
    double m_measuredPeriod = 0.0;
    double m_measuredJitter = 0.0;
};
