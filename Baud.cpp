// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "Baud.h"

#include "io/DataExporter.h"
#include "io/DataImporter.h"
#include "serial/SerialWorker.h"
#include "serial/PortEnumerator.h"
#include "ui/ChannelConfigDialog.h"
#include "ui/Settings.h"
#include "ui/ScopePlot.h"
#include "ui/Theme.h"
#include "ui/TimeFormat.h"
#include "ui/ValueFormat.h"
#include "update/UpdateChecker.h"
#include "update/UpdateDialog.h"
#include "util/DiagLog.h"

#include <QApplication>

#include <QAction>
#include <QAbstractItemView>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QSerialPortInfo>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTextCursor>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {
QString protocolDisplayName(ProtocolMode mode)
{
    switch (mode) {
    case ProtocolMode::JustFloat:
        return QStringLiteral("JustFloat");
    case ProtocolMode::FireWater:
        return QStringLiteral("FireWater");
    case ProtocolMode::RawData:
        return QStringLiteral("RawData");
    }
    return QStringLiteral("Unknown");
}

// 操作指南正文：原先塞在波形控件的 tooltip 里，悬停即弹一大段文字太吵，
// 现在收进“帮助 → 操作指南”。不写死颜色，跟随当前主题的前景色。
QString userGuideHtml()
{
    // 用 fromUtf8 而不是 QStringLiteral(R"(...)" )：后者展开成 u"" R"(...)"，
    // 窄/宽字面量拼接是 MSVC 扩展，换 GCC/Clang 编不过。
    return QString::fromUtf8(R"(<!DOCTYPE html>
<html><body>
<h2>操作指南</h2>

<h3>连接与协议</h3>
<ul>
<li>选择端口和波特率后点“连接”；数据位 / 校验 / 停止位 / 流控按设备配置填写。</li>
<li><b>JustFloat / FireWater</b> 会解析成波形；<b>RawData</b> 不解析数值，右侧显示原始字节（ASCII 或 HEX）。</li>
<li>FireWater 兼容 VOFA+ 的两种写法：直接 <code>1,2,3</code>，或带组名前缀的 <code>channels: 1,2,3</code>（前缀与冒号可为空，<code>image:</code> 前缀会被跳过）。</li>
<li>波特率下拉框可以直接输入非标准值（设备用私有波特率时不必迁就列表）。</li>
<li>切换协议会清空当前会话，避免两种协议的数据混在同一份缓冲里。</li>
<li>串口列表每 2 秒自动刷新，也可以点端口输入框右侧的刷新按钮。</li>
</ul>

<h3>波形区交互</h3>
<ul>
<li>滚轮：在绘图区或 X 轴刻度带缩放时间跨度；在右侧 Y 轴刻度带只缩放 Y（关闭自动 Y）。</li>
<li><b>跟随最新时滚轮放大 X 不会停住波形</b>：视窗右端始终钉在最新数据上、按缩放后的时间跨度继续滚动；若自动 Y 开启，纵向也会自动聚焦当前放大区段的波形极值。缩小回整个缓冲区宽度即恢复标准整窗跟随。</li>
<li>左键拖动平移：会关闭“跟随最新”（用于回看历史波形），平移不会越过缓冲区两端；想看历史也可先取消勾选「跟随最新」再放大。单击波形设置 A/B 游标不会打断跟随。</li>
<li>双击：绘图区或 X 轴带固定一根竖线；双击已有竖线将其移除；Y 轴带双击复位视图。</li>
<li>单击竖线设为测量起点 A，Shift+单击设为终点 B；A/B 只用于测量，不裁剪波形。</li>
<li>右键菜单：固定 / 移除竖线、设为 A / B、清除手动游标、复位视图。</li>
<li>“缓冲窗口(ms)”是数据保留时长：内存只保留最近这么多毫秒的数据，超出部分直接丢弃，导出、测量与回看同样只针对这一段。窗口改大只是“允许留更久”，已经被丢掉的数据不会回来。</li>
<li>左右两条彩色竖线就是缓冲区两端（间距恒等于缓冲时长）：缩放到最宽时正好贴住绘图区左右边缘；放大 X 后右边界仍在最新数据处可见、左边界移到画面左侧之外（回看历史时两条边界线都可能移出画面）。</li>
<li>“跟随最新”恢复整缓冲跟随与自动 Y（清除滚轮缩放跨度）；暂停时波形停止刷新，继续后自动补齐。</li>
</ul>

<h3>通道与测量</h3>
<ul>
<li>通道编号从 <b>CH0</b> 开始（与协议里的 ch0 对应）。左侧“通道与测量”面板按行合并了通道控制与区间统计：“显示”列勾选框控制波形显示 / 隐藏，“通道”列色块对应曲线颜色。</li>
<li>“当前”列是最近一次收到的数值（命中码表时显示“码名：码值”）；“最小 / 最大 / 平均 / 中位”四列是上方 Δt 所对应 A→B 测量区间内的统计，只统计已勾选的通道。未勾选的通道仍保留在表中，当前值照常刷新、区间列显示 <code>--</code>，方便随时重新勾选。</li>
<li>鼠标悬停在数值单元格上可查看完整精度与区间样本数。默认 A/B 在缓冲区两端，区间统计是“整段缓冲概览”（约 600 ms 刷新一次）；一旦把 A 或 B 设为固定游标，区间统计按 250 ms（或统计耗时的 4 倍退避）刷新，而“当前”列始终按 4 Hz 刷新。</li>
<li>导出时若默认目录里已有同名文件（同一秒内连按两次“保存”），会依次改用 <code>_2</code>、<code>_3</code> 后缀，不会静默覆盖上一次的结果。</li>
</ul>

<h3>通道配置（名称 / 状态码 / 错误码）</h3>
<ul>
<li><b>改名</b>：双击“通道”列的名称直接改名，或点左侧面板的“通道配置…”。新名字会同步到波形图例与悬停提示，配置会被记住。</li>
<li><b>码值解释</b>：不同工程、不同工程师的状态码 / 错误码定义都不一样，可以在“通道配置 → 通道类型”里新增自己的类型（如 <code>foc.state</code>、<code>prot_val.fault</code>），并给每种类型定义“码名 = 码值”（例如 <code>RUN = 6</code>）。</li>
<li>给通道指定类型后，波形悬停提示与通道表当前值会直接显示成 <b>码名：码值</b>（如 <code>RUN：6</code>），不用再对着数字猜含义。</li>
<li>“视图 → 通道配置…”是同一个入口；导出的 CSV / Markdown 元数据里也会带上通道名称。</li>
</ul>

<h3>发送</h3>
<ul>
<li>ASCII 或 HEX 发送，可选 CR / LF / CRLF 行尾；HEX 允许空格、逗号和 0x 前缀。</li>
<li>USB-TTL 把 TX 与 RX 短接即可做回环自测。</li>
</ul>

<h3>导入与导出</h3>
<ul>
<li><b>文件 → 导出数据</b> 下先选数据类型：<b>CSV</b>（宽表 <code>time_s,ch0,…</code>，带 # 注释元数据，Excel / pandas 可直接打开）、<b>Markdown</b>（逐点表格，便于粘贴到文档或对话里）、<b>精简 Markdown</b>（连续不变的采样合并成时间段 <code>t_start_s</code> / <code>t_end_s</code>，文件更小，便于给 AI 阅读）。</li>
<li>鼠标停在数据类型上，右侧还有两个选项：<b>保存</b> 直接写进「文件 → 设置…」里配置的默认保存路径，文件名自动带时间戳；<b>另存为</b> 每次手动选位置，并记住上一次另存为的目录（不会改动默认路径）。</li>
<li><b>文件 → 导入数据</b> 支持 CSV、Markdown 与精简 Markdown：格式按文件内容自动识别，按时间列重建时间轴并回放波形。导入不受“缓冲窗口(ms)”限制，但每个通道最多保留 200000 个采样点，超出部分会被覆盖。</li>
<li>导出期间冻结接收、导入期间丢弃串口帧，避免环形缓冲被覆盖或两份数据混在一起。</li>
</ul>

<h3>显示</h3>
<ul>
<li>菜单栏右上角按钮切换深色 / 浅色主题，选择会被记住；“设置…”用于配置导出文件的默认保存路径。</li>
<li>“缓冲窗口(ms)”同时决定可回看的数据长度，默认 25 s，可设 10 ms ~ 600 s（10 分钟），设置会被记住；200000 点 / 通道是绝对上限，采样率较高时窗口设得再大也看不到更早的数据。</li>
<li>断开串口再重新打开，波形会接着上一次继续画（时间轴接着往后走）；只有点“清空”才会把波形全部清掉。</li>
</ul>

<h3>串口卡住 / 掉线时</h3>
<ul>
<li>程序会自动处理大多数链路异常，通常不需要拔 USB：断开超时会强制复位串口线程；端口打开但长时间收不到数据时，接收看门狗会自动重连一次。</li>
<li>如果状态栏提示“正在尝试自动重连…”，等它重连即可；重连仍失败时点一次“刷新”再连接。</li>
<li>仍然连不上时，<b>帮助 → 打开日志目录</b> 里会记录串口打开 / 关闭 / 错误、看门狗与线程复位的时间点，反馈问题时请附上 <code>baud.log</code>。</li>
</ul>
</body></html>)");
}

// 导出文件的元数据头：CSV 用 # 注释行，Markdown 用标题 + 列表
QString buildExportMeta(DataExporter::Format format, const QString &protocolName,
                        double periodSeconds, int channelCount, qint64 rowCount,
                        const QStringList &channelNames)
{
    const QString created = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QString sampleRate =
        periodSeconds > 0.0 ? QString::number(1.0 / periodSeconds, 'f', 3)
                            : QStringLiteral("0");
    const QString dt = periodSeconds > 0.0 ? QString::number(periodSeconds, 'f', 9)
                                           : QStringLiteral("0");

    if (format == DataExporter::Format::Csv) {
        QStringList meta;
        meta << QStringLiteral("# Baud Export v1");
        meta << QStringLiteral("# created=%1").arg(created);
        meta << QStringLiteral("# protocol=%1").arg(protocolName);
        meta << QStringLiteral("# time_base=pc_arrival");
        meta << QStringLiteral("# sample_rate=%1").arg(sampleRate);
        meta << QStringLiteral("# dt_auto=%1").arg(dt);
        meta << QStringLiteral("# channels=%1").arg(channelCount);
        if (!channelNames.isEmpty())
            meta << QStringLiteral("# channel_names=%1").arg(channelNames.join(QLatin1Char(',')));
        meta << QStringLiteral("# rows=%1").arg(rowCount);
        return meta.join(QLatin1Char('\n')) + QLatin1Char('\n');
    }

    const bool compact = format == DataExporter::Format::CompactMarkdown;
    QStringList meta;
    meta << (compact ? QStringLiteral("# Baud 数据导出（精简）")
                     : QStringLiteral("# Baud 数据导出"));
    meta << QString();
    meta << (compact
                 ? QStringLiteral("> 每行是一个时间段：区间内所有通道的值保持不变；"
                                  "`t_start_s` / `t_end_s` 是相对会话起点的时间（秒）。")
                 : QStringLiteral("> 每行是一个采样点：`time_s` 是相对会话起点的时间（秒），"
                                  "`ch0`… 为各通道数值。"));
    meta << QString();
    meta << QStringLiteral("- 创建时间：%1").arg(created);
    meta << QStringLiteral("- 协议：%1").arg(protocolName);
    meta << QStringLiteral("- 时间基准：pc_arrival（上位机接收时刻）");
    meta << QStringLiteral("- 采样率：%1 Hz").arg(sampleRate);
    meta << QStringLiteral("- 自动估计 Δt：%1 s").arg(dt);
    meta << QStringLiteral("- 通道数：%1").arg(channelCount);
    if (!channelNames.isEmpty())
        meta << QStringLiteral("- 通道名称：%1").arg(channelNames.join(QStringLiteral("、")));
    meta << (compact ? QStringLiteral("- 原始采样点数：%1").arg(rowCount)
                     : QStringLiteral("- 采样行数：%1").arg(rowCount));
    meta << QString();
    return meta.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

// 通道色块随主题变化，统一从这里生成，避免波形、通道表、测量面板各画一套
QIcon channelSwatch(int channel)
{
    QPixmap swatch(12, 12);
    swatch.fill(Theme::channelColor(channel));
    return QIcon(swatch);
}
} // namespace

Baud::Baud(QWidget *parent)
    : QMainWindow(parent)
{
    ui.setupUi(this);
    // 背压计数器必须在 setupSerialThread 之前就存在（worker 会共享它的所有权）
    m_inflightBatches = std::make_shared<std::atomic<int>>(0);
    // 通道名称 / 类型 / 码表是持久化配置，先读回来再建界面
    m_channelConfig.load();
    buildUi();
    setupSerialThread();
    setupPortThread();
    setupTimers();
    refreshPorts();
    updateConnectionUi();
    updateStatus();
}

Baud::~Baud()
{
    stopSerialThread();
    stopPortThread();
    stopIoThreads();
}

void Baud::buildUi()
{
    setWindowTitle(QStringLiteral("Baud · VOFA 串口上位机"));
    setMinimumSize(900, 600);
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect available = screen->availableGeometry();
        const int width = std::min(1280, available.width() - 40);
        const int height = std::min(800, available.height() - 80);
        resize(width, height);
        move(available.x() + (available.width() - width) / 2,
             available.y() + (available.height() - height) / 2);
    } else {
        resize(1280, 800);
    }
    ui.mainToolBar->hide();

    QMenu *fileMenu = menuBar()->addMenu(QStringLiteral("文件"));

    // 导出数据分两级：先选数据类型（CSV / Markdown / 精简 Markdown），
    // 鼠标停在该类型上，右侧再展开“保存 / 另存为”。
    //   保存  ：直接写到「设置 → 导出文件的默认保存路径」，文件名自动带时间戳
    //   另存为：每次手动选位置，并记住这次选的目录（与默认目录分开记忆）
    // 两条路径的目录是分开记忆的：另存为不会改写设置里的默认目录。
    QMenu *exportMenu = fileMenu->addMenu(QStringLiteral("导出数据"));

    const struct {
        DataExporter::Format format;
        const char *label;
        const char *tip;
    } exportFormats[] = {
        {DataExporter::Format::Csv, "CSV",
         "宽表 time_s,ch0,…，带 # 注释元数据，Excel / pandas 可直接打开"},
        {DataExporter::Format::Markdown, "Markdown",
         "同样的逐点数据写成 Markdown 表格，便于粘贴到文档或对话里"},
        {DataExporter::Format::CompactMarkdown, "精简 Markdown",
         "连续不变的采样合并成时间段，文件更小，便于给 AI 阅读"},
    };
    for (const auto &entry : exportFormats) {
        QMenu *formatMenu = exportMenu->addMenu(QString::fromUtf8(entry.label));
        formatMenu->setToolTip(QString::fromUtf8(entry.tip));
        const DataExporter::Format format = entry.format;

        QAction *saveAction = formatMenu->addAction(QStringLiteral("保存"));
        saveAction->setToolTip(QStringLiteral(
            "直接保存到「设置 → 导出文件的默认保存路径」，文件名自动带时间戳"));
        connect(saveAction, &QAction::triggered, this, [this, format]() {
            startExport(format, false);
        });

        QAction *saveAsAction = formatMenu->addAction(QStringLiteral("另存为…"));
        saveAsAction->setToolTip(QStringLiteral(
            "手动选择保存位置；会记住上一次另存为的目录（不改动默认保存路径）"));
        connect(saveAsAction, &QAction::triggered, this, [this, format]() {
            startExport(format, true);
        });

        m_ioActions.append(saveAction);
        m_ioActions.append(saveAsAction);
    }

    // 导入：CSV / Markdown / 精简 Markdown 由文件内容自动识别，
    // 这里按格式给三个入口只是让用户一眼看出支持哪些格式。
    QMenu *importMenu = fileMenu->addMenu(QStringLiteral("导入数据"));
    const struct {
        int format;
        const char *label;
        const char *tip;
    } importFormats[] = {
        {static_cast<int>(DataImporter::Format::Csv), "CSV",
         "读取 CSV（time_s,ch0,…）并按时间轴回放波形"},
        {static_cast<int>(DataImporter::Format::Markdown), "Markdown",
         "读取逐点 Markdown 表格并按时间轴回放波形"},
        {static_cast<int>(DataImporter::Format::CompactMarkdown), "精简 Markdown",
         "读取“时间段”格式的 Markdown（t_start_s / t_end_s）"},
    };
    for (const auto &entry : importFormats) {
        QAction *action = importMenu->addAction(QString::fromUtf8(entry.label));
        action->setToolTip(QString::fromUtf8(entry.tip));
        const int format = entry.format;
        connect(action, &QAction::triggered, this, [this, format]() {
            onImportData(format);
        });
        m_ioActions.append(action);
    }
    fileMenu->addSeparator();
    QAction *settingsAction = fileMenu->addAction(QStringLiteral("设置…"));
    settingsAction->setToolTip(QStringLiteral("导出文件的默认保存路径"));
    connect(settingsAction, &QAction::triggered, this, &Baud::showSettingsDialog);
    fileMenu->addSeparator();
    QAction *quitAction = fileMenu->addAction(QStringLiteral("退出"));
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    QMenu *viewMenu = menuBar()->addMenu(QStringLiteral("视图"));
    QAction *pauseAction = viewMenu->addAction(QStringLiteral("暂停 / 继续"));
    connect(pauseAction, &QAction::triggered, this, [this]() {
        if (!m_pauseButton->isEnabled())
            return;
        m_pauseButton->setChecked(!m_pauseButton->isChecked());
        onPauseClicked();
    });
    QAction *clearAction = viewMenu->addAction(QStringLiteral("清空"));
    connect(clearAction, &QAction::triggered, this, &Baud::onClearClicked);
    viewMenu->addSeparator();
    QAction *channelConfigAction = viewMenu->addAction(QStringLiteral("通道配置…"));
    channelConfigAction->setToolTip(QStringLiteral(
        "自定义通道名称、通道类型（状态码 / 错误码）与码表"));
    connect(channelConfigAction, &QAction::triggered, this, &Baud::showChannelConfigDialog);

    QMenu *helpMenu = menuBar()->addMenu(QStringLiteral("帮助"));
    QAction *guideAction = helpMenu->addAction(QStringLiteral("操作指南"));
    connect(guideAction, &QAction::triggered, this, &Baud::showUserGuide);
    QAction *logAction = helpMenu->addAction(QStringLiteral("打开日志目录"));
    logAction->setToolTip(QStringLiteral(
        "串口打开/关闭/错误、看门狗与线程复位都会记录在 baud.log，"
        "反馈“串口卡住”问题时请附上该文件"));
    connect(logAction, &QAction::triggered, this, []() {
        const QString dir = QFileInfo(DiagLog::path()).absolutePath();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    helpMenu->addSeparator();
    QAction *updateAction = helpMenu->addAction(QStringLiteral("检查更新"));
    connect(updateAction, &QAction::triggered, this, [this]() {
        checkForUpdates(false);
    });
    helpMenu->addSeparator();
    QAction *aboutAction = helpMenu->addAction(QStringLiteral("关于"));
    connect(aboutAction, &QAction::triggered, this, [this]() {
        QMessageBox::about(this, QStringLiteral("关于 Baud"),
                           QStringLiteral("Baud · VOFA 串口上位机\n"
                                          "版本 %1\n"
                                          "支持 RawData / JustFloat / FireWater\n"
                                          "波形渲染：QCustomPlot 2.1.1 (GPLv3)")
                               .arg(QApplication::applicationVersion()));
    });

    // 菜单栏右上角：设置 + 主题切换。放在这里不占波形工具栏，RawData 页也能用。
    // 用容器是为了让两个按钮并排（setCornerWidget 只接受一个控件）。
    QWidget *cornerTools = new QWidget(menuBar());
    QHBoxLayout *cornerLayout = new QHBoxLayout(cornerTools);
    cornerLayout->setContentsMargins(0, 0, 4, 0);
    cornerLayout->setSpacing(6);

    m_settingsButton = new QPushButton(QStringLiteral("设置"), cornerTools);
    m_settingsButton->setObjectName(QStringLiteral("themeToggle"));
    m_settingsButton->setCursor(Qt::PointingHandCursor);
    m_settingsButton->setFocusPolicy(Qt::NoFocus);
    m_settingsButton->setToolTip(QStringLiteral("导出文件的默认保存路径"));
    cornerLayout->addWidget(m_settingsButton);

    m_themeButton = new QPushButton(cornerTools);
    m_themeButton->setObjectName(QStringLiteral("themeToggle"));
    m_themeButton->setCursor(Qt::PointingHandCursor);
    m_themeButton->setFocusPolicy(Qt::NoFocus);
    cornerLayout->addWidget(m_themeButton);

    menuBar()->setCornerWidget(cornerTools, Qt::TopRightCorner);
    connect(m_settingsButton, &QPushButton::clicked, this, &Baud::showSettingsDialog);
    connect(m_themeButton, &QPushButton::clicked, this, &Baud::onThemeToggled);
    updateThemeButton();

    QWidget *central = ui.centralWidget;
    QVBoxLayout *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(8, 8, 8, 8);
    centralLayout->setSpacing(0);

    QSplitter *splitter = new QSplitter(Qt::Horizontal, central);
    splitter->setChildrenCollapsible(false);
    centralLayout->addWidget(splitter);

    // 左侧控制面板
    QWidget *left = new QWidget(splitter);
    left->setMinimumWidth(430);
    left->setMaximumWidth(560);
    QVBoxLayout *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(8);

    QGroupBox *serialGroup = new QGroupBox(QStringLiteral("串口"), left);
    QGridLayout *serialGrid = new QGridLayout(serialGroup);
    serialGrid->setHorizontalSpacing(8);
    serialGrid->setVerticalSpacing(6);
    serialGrid->setContentsMargins(10, 12, 10, 8);

    m_portCombo = new QComboBox(serialGroup);
    // 串口描述（"COM9 · USB-SERIAL CH340"）可能很长，sizeHint 不要跟着最长项变宽
    m_portCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_portCombo->setMinimumContentsLength(12);
    m_refreshPortsButton = new QPushButton(serialGroup);
    m_refreshPortsButton->setFixedSize(28, 28);
    m_refreshPortsButton->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    m_refreshPortsButton->setToolTip(QStringLiteral("刷新串口列表"));
    m_baudCombo = new QComboBox(serialGroup);
    const QStringList baudRates = {QStringLiteral("3000000"), QStringLiteral("2500000"),
                                   QStringLiteral("2000000"), QStringLiteral("1500000"),
                                   QStringLiteral("1000000"), QStringLiteral("921600"),
                                   QStringLiteral("500000"),  QStringLiteral("460800"),
                                   QStringLiteral("256000"),  QStringLiteral("230400"),
                                   QStringLiteral("115200"),  QStringLiteral("57600"),
                                   QStringLiteral("38400"),   QStringLiteral("19200"),
                                   QStringLiteral("9600"),    QStringLiteral("4800"),
                                   QStringLiteral("2400"),    QStringLiteral("1200")};
    m_baudCombo->addItems(baudRates);
    m_baudCombo->setCurrentText(QStringLiteral("460800"));
    // 允许手填非常规波特率（很多设备用 1.5M、2.5M 之外的私有值，
    // 固定列表选不到就只能改注册表）。输入只允许正整数，范围按 QSerialPort 的上限。
    m_baudCombo->setEditable(true);
    m_baudCombo->setInsertPolicy(QComboBox::NoInsert);
    m_baudCombo->lineEdit()->setValidator(new QIntValidator(50, 12000000, m_baudCombo));
    m_baudCombo->setToolTip(QStringLiteral(
        "可以直接输入非标准波特率（如 1500000）；"
        "设备用私有波特率时不必再迁就列表里的值"));

    m_dataBitsCombo = new QComboBox(serialGroup);
    m_dataBitsCombo->addItem(QStringLiteral("8 位"), static_cast<int>(QSerialPort::Data8));
    m_dataBitsCombo->addItem(QStringLiteral("7 位"), static_cast<int>(QSerialPort::Data7));
    m_dataBitsCombo->addItem(QStringLiteral("6 位"), static_cast<int>(QSerialPort::Data6));
    m_dataBitsCombo->addItem(QStringLiteral("5 位"), static_cast<int>(QSerialPort::Data5));

    m_parityCombo = new QComboBox(serialGroup);
    m_parityCombo->addItem(QStringLiteral("无校验"), static_cast<int>(QSerialPort::NoParity));
    m_parityCombo->addItem(QStringLiteral("偶校验"), static_cast<int>(QSerialPort::EvenParity));
    m_parityCombo->addItem(QStringLiteral("奇校验"), static_cast<int>(QSerialPort::OddParity));
    m_parityCombo->addItem(QStringLiteral("标记"), static_cast<int>(QSerialPort::MarkParity));
    m_parityCombo->addItem(QStringLiteral("空格"), static_cast<int>(QSerialPort::SpaceParity));

    m_stopBitsCombo = new QComboBox(serialGroup);
    m_stopBitsCombo->addItem(QStringLiteral("1 位"), static_cast<int>(QSerialPort::OneStop));
    m_stopBitsCombo->addItem(QStringLiteral("1.5 位"), static_cast<int>(QSerialPort::OneAndHalfStop));
    m_stopBitsCombo->addItem(QStringLiteral("2 位"), static_cast<int>(QSerialPort::TwoStop));

    m_flowCombo = new QComboBox(serialGroup);
    m_flowCombo->addItem(QStringLiteral("无流控"), static_cast<int>(QSerialPort::NoFlowControl));
    m_flowCombo->addItem(QStringLiteral("RTS/CTS"), static_cast<int>(QSerialPort::HardwareControl));
    m_flowCombo->addItem(QStringLiteral("XON/XOFF"),
                         static_cast<int>(QSerialPort::SoftwareControl));
    m_flowCombo->setToolTip(QStringLiteral("硬件流控 RTS/CTS，或软件流控 XON/XOFF"));

    // 两列并排后每个下拉框只有一半宽度：统一按内容长度策略，
    // 避免某个长选项（如 RTS/CTS）把整块面板顶宽。
    for (QComboBox *combo : {m_dataBitsCombo, m_parityCombo, m_stopBitsCombo, m_flowCombo}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
    }

    m_connectButton = new QPushButton(QStringLiteral("连接"), serialGroup);
    m_connectButton->setObjectName(QStringLiteral("primaryButton"));
    m_connectButton->setMinimumHeight(28);

    // 端口行：下拉框和刷新按钮放进同一个横向布局并整行铺满，
    // 右边缘与下面的波特率等字段对齐（此前按钮单独占一列，端口框比下面窄一截）
    QWidget *portRow = new QWidget(serialGroup);
    QHBoxLayout *portRowLayout = new QHBoxLayout(portRow);
    portRowLayout->setContentsMargins(0, 0, 0, 0);
    portRowLayout->setSpacing(6);
    portRowLayout->addWidget(m_portCombo, 1);
    portRowLayout->addWidget(m_refreshPortsButton, 0);

    // 端口/波特率各占一行；数据位/停止位、校验/流控两两一行，少占纵向空间
    serialGrid->addWidget(new QLabel(QStringLiteral("端口"), serialGroup), 0, 0);
    serialGrid->addWidget(portRow, 0, 1, 1, 3);
    serialGrid->addWidget(new QLabel(QStringLiteral("波特率"), serialGroup), 1, 0);
    serialGrid->addWidget(m_baudCombo, 1, 1, 1, 3);
    serialGrid->addWidget(new QLabel(QStringLiteral("数据位"), serialGroup), 2, 0);
    serialGrid->addWidget(m_dataBitsCombo, 2, 1);
    serialGrid->addWidget(new QLabel(QStringLiteral("停止位"), serialGroup), 2, 2);
    serialGrid->addWidget(m_stopBitsCombo, 2, 3);
    serialGrid->addWidget(new QLabel(QStringLiteral("校验"), serialGroup), 3, 0);
    serialGrid->addWidget(m_parityCombo, 3, 1);
    serialGrid->addWidget(new QLabel(QStringLiteral("流控"), serialGroup), 3, 2);
    serialGrid->addWidget(m_flowCombo, 3, 3);
    serialGrid->addWidget(m_connectButton, 4, 0, 1, 4);
    serialGrid->setColumnStretch(1, 1);
    serialGrid->setColumnStretch(3, 1);
    serialGrid->setVerticalSpacing(6);
    leftLayout->addWidget(serialGroup, 0);

    QGroupBox *protocolGroup = new QGroupBox(QStringLiteral("协议"), left);
    QGridLayout *protocolGrid = new QGridLayout(protocolGroup);
    protocolGrid->setHorizontalSpacing(8);
    protocolGrid->setVerticalSpacing(8);
    protocolGrid->setContentsMargins(10, 14, 10, 10);

    m_protocolCombo = new QComboBox(protocolGroup);
    m_protocolCombo->addItem(QStringLiteral("JustFloat（浮点波形）"),
                             static_cast<int>(ProtocolMode::JustFloat));
    m_protocolCombo->addItem(QStringLiteral("FireWater（CSV 文本）"),
                             static_cast<int>(ProtocolMode::FireWater));
    m_protocolCombo->addItem(QStringLiteral("RawData（原始字节）"),
                             static_cast<int>(ProtocolMode::RawData));

    m_pauseButton = new QPushButton(QStringLiteral("暂停"), protocolGroup);
    m_pauseButton->setCheckable(true);
    m_clearButton = new QPushButton(QStringLiteral("清空"), protocolGroup);

    QHBoxLayout *protocolButtons = new QHBoxLayout;
    protocolButtons->setContentsMargins(0, 0, 0, 0);
    protocolButtons->setSpacing(8);
    protocolButtons->addWidget(m_pauseButton);
    protocolButtons->addWidget(m_clearButton);

    protocolGrid->addWidget(new QLabel(QStringLiteral("协议"), protocolGroup), 0, 0);
    protocolGrid->addWidget(m_protocolCombo, 0, 1, 1, 2);
    protocolGrid->addLayout(protocolButtons, 1, 1, 1, 2);
    protocolGrid->setColumnStretch(1, 1);
    protocolGrid->setVerticalSpacing(6);
    protocolGrid->setContentsMargins(10, 12, 10, 8);
    leftLayout->addWidget(protocolGroup, 0);

    // 通道与测量合并面板：每行一个通道（行号即通道号），
    // 列依次为：显示（勾选）/ 通道（色块+名称）/ 当前 / 最小 / 最大 / 平均 / 中位。
    // 原先两张表各列一遍通道名，既重复又把测量表限死在 120 px（只看得到三四行）。
    QGroupBox *channelGroup = new QGroupBox(QStringLiteral("通道与测量"), left);
    QVBoxLayout *channelLayout = new QVBoxLayout(channelGroup);
    channelLayout->setContentsMargins(10, 14, 10, 10);
    channelLayout->setSpacing(6);

    // A/B 摘要与 Δt 并排：Δt 是区间测量的核心信息，用更大字号右对齐
    QHBoxLayout *measureHeaderLayout = new QHBoxLayout;
    measureHeaderLayout->setContentsMargins(0, 0, 0, 0);
    measureHeaderLayout->setSpacing(8);

    m_measureSummary = new QLabel(
        QStringLiteral("A 左边界  →  B 右边界"), channelGroup);
    m_measureSummary->setObjectName(QStringLiteral("measureSummary"));
    m_measureSummary->setFont(QFont(QStringLiteral("Consolas"), 9));
    m_measureSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_measureSummary->setToolTip(QStringLiteral(
        "A / B 测量游标位置：单击波形上的竖线设为 A，Shift+单击设为 B；"
        "未设置手动游标时 A/B 跟随缓冲窗口左右边界。下面四列统计该区间内的数据。"));
    measureHeaderLayout->addWidget(m_measureSummary, 1);

    m_measureDelta = new QLabel(QStringLiteral("Δt --"), channelGroup);
    m_measureDelta->setObjectName(QStringLiteral("measureDelta"));
    QFont deltaFont(QStringLiteral("Consolas"), 12);
    deltaFont.setBold(true);
    m_measureDelta->setFont(deltaFont);
    m_measureDelta->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_measureDelta->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_measureDelta->setToolTip(QStringLiteral("A→B 测量区间的时间跨度（绝对值）"));
    measureHeaderLayout->addWidget(m_measureDelta, 0);

    channelLayout->addLayout(measureHeaderLayout);

    m_channelTable = new QTableWidget(0, 7, channelGroup);
    m_channelTable->setObjectName(QStringLiteral("channelTable"));
    m_channelTable->setHorizontalHeaderLabels(
        {QStringLiteral("显示"), QStringLiteral("通道"), QStringLiteral("当前"), QStringLiteral("最小"),
         QStringLiteral("最大"), QStringLiteral("平均"), QStringLiteral("中位")});
    m_channelTable->horizontalHeader()->setSectionsClickable(false);
    m_channelTable->horizontalHeader()->setToolTip(
        QStringLiteral("当前：最近一个采样值\n最小/最大/平均/中位：A→B 测量区间统计（仅已勾选通道）"));
    // 只有“通道”列可编辑（双击改名），其余列的单元格没有 Editable 标记
    m_channelTable->setEditTriggers(QAbstractItemView::DoubleClicked
                                    | QAbstractItemView::EditKeyPressed);
    m_channelTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_channelTable->setAlternatingRowColors(true);
    m_channelTable->setShowGrid(false);
    m_channelTable->verticalHeader()->setVisible(false);
    m_channelTable->verticalHeader()->setDefaultSectionSize(24);
    m_channelTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    QHeaderView *channelHeader = m_channelTable->horizontalHeader();
    channelHeader->setSectionResizeMode(0, QHeaderView::Fixed);
    channelHeader->setSectionResizeMode(1, QHeaderView::Fixed);
    for (int column = 2; column < 7; ++column)
        channelHeader->setSectionResizeMode(column, QHeaderView::Stretch);
    // 列宽经原生 Windows QPA 逐像素验证：5 个数值列全部 Stretch，
    // 最小左栏宽（430）且 64 行出垂直滚动条时每列仍可分到 >= 58 px，
    // 可完整显示 0.123457 / -123.457 / 1234.57 / -1234.57 / 999999 等 6 位有效数字。
    m_channelTable->setColumnWidth(0, 34);
    m_channelTable->setColumnWidth(1, 62);
    m_channelTable->setFont(QFont(QStringLiteral("Consolas"), 9));
    channelLayout->addWidget(m_channelTable);

    // 通道配置入口：自定义名称、通道类型（状态码 / 错误码）与码表
    m_channelConfigButton = new QPushButton(QStringLiteral("通道配置…"), channelGroup);
    m_channelConfigButton->setFixedHeight(26);
    m_channelConfigButton->setToolTip(QStringLiteral(
        "自定义通道名称、通道类型（状态码 / 错误码）与码值表；"
        "也可以直接双击通道表“通道”列的名称改名；"
        "勾选“显示”列可切换该通道是否显示并参与区间统计"));
    channelLayout->addWidget(m_channelConfigButton);
    leftLayout->addWidget(channelGroup, 1);

    // 右侧波形 / 原始数据区
    QWidget *right = new QWidget(splitter);
    QVBoxLayout *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(8);

    m_stack = new QStackedWidget(right);

    QWidget *scopePage = new QWidget(m_stack);
    QVBoxLayout *scopeLayout = new QVBoxLayout(scopePage);
    scopeLayout->setContentsMargins(0, 0, 0, 0);
    scopeLayout->setSpacing(6);

    QWidget *scopeBar = new QWidget(scopePage);
    QHBoxLayout *scopeBarLayout = new QHBoxLayout(scopeBar);
    scopeBarLayout->setContentsMargins(2, 0, 2, 0);
    scopeBarLayout->setSpacing(8);
    scopeBarLayout->addWidget(new QLabel(QStringLiteral("缓冲窗口"), scopeBar));
    m_viewSpanSpin = new QSpinBox(scopeBar);
    m_viewSpanSpin->setRange(static_cast<int>(ScopePlot::kMinViewSpanMs),
                             static_cast<int>(ScopePlot::kMaxViewSpanMs));
    m_viewSpanSpin->setSingleStep(1000);
    m_viewSpanSpin->setKeyboardTracking(false);
    m_viewSpanSpin->setGroupSeparatorShown(true);
    m_viewSpanSpin->setSuffix(QStringLiteral(" ms"));
    m_viewSpanSpin->setValue(
        QSettings().value(QStringLiteral("plot/bufferWindowMs"),
                          static_cast<int>(ScopePlot::kDefaultViewSpanMs))
            .toInt());
    m_viewSpanSpin->setToolTip(QStringLiteral(
        "数据保留时长：只保留最近这么多毫秒的数据，超出部分直接丢弃，"
        "导出、测量与回看同样只针对这一段。左右两条边界线的间距就是该值，"
        "缩放到最宽时正好贴住绘图区左右边缘（点数上限 200000 点/通道仍然兜底："
        "采样率较高时，窗口设得再大也看不到更早的数据）。"
        "上限 %1 ms（%2 分钟），默认 %3 ms")
        .arg(ScopePlot::kMaxViewSpanMs)
        .arg(ScopePlot::kMaxViewSpanMs / 60000)
        .arg(ScopePlot::kDefaultViewSpanMs));
    scopeBarLayout->addWidget(m_viewSpanSpin);
    m_followButton = new QPushButton(QStringLiteral("跟随最新"), scopeBar);
    m_followButton->setCheckable(true);
    m_followButton->setChecked(true);
    m_followButton->setToolTip(QStringLiteral(
        "跟随最新并自动缩放 Y 轴（开启时滚轮缩放 X 只改变跟随的时间跨度，波形继续滚动）"));
    scopeBarLayout->addWidget(m_followButton);
    m_clearMarkersButton = new QPushButton(QStringLiteral("清除游标"), scopeBar);
    scopeBarLayout->addWidget(m_clearMarkersButton);
    // 交互说明统一放在“帮助 → 操作指南”，工具栏不再挂长提示：
    // 窄窗口下 QLabel 自动换行会把波形区顶下去一大截。
    scopeBarLayout->addStretch(1);
    scopeLayout->addWidget(scopeBar);

    m_scope = new ScopePlot(scopePage);
    m_scope->setStore(&m_store);
    m_scope->setChannelConfig(&m_channelConfig);
    // 缓冲窗口同时是数据保留上限：串口数据只保留最近 N ms
    m_store.setRetentionSeconds(static_cast<double>(m_viewSpanSpin->value()) / 1000.0);
    scopeLayout->addWidget(m_scope, 1);
    m_stack->addWidget(scopePage);

    QWidget *rawPage = new QWidget(m_stack);
    QVBoxLayout *rawLayout = new QVBoxLayout(rawPage);
    rawLayout->setContentsMargins(0, 0, 0, 0);
    rawLayout->setSpacing(6);
    QHBoxLayout *rawToolbar = new QHBoxLayout;
    rawToolbar->setContentsMargins(0, 0, 0, 0);
    rawToolbar->setSpacing(8);
    rawToolbar->addWidget(new QLabel(QStringLiteral("显示模式"), rawPage));
    m_rawModeCombo = new QComboBox(rawPage);
    m_rawModeCombo->addItem(QStringLiteral("ASCII"), 0);
    m_rawModeCombo->addItem(QStringLiteral("HEX"), 1);
    rawToolbar->addWidget(m_rawModeCombo);
    rawToolbar->addStretch(1);
    rawLayout->addLayout(rawToolbar);
    m_rawMonitor = new QPlainTextEdit(rawPage);
    m_rawMonitor->setReadOnly(true);
    m_rawMonitor->setMaximumBlockCount(10000);
    m_rawMonitor->setFont(QFont(QStringLiteral("Consolas"), 9));
    m_rawMonitor->setPlaceholderText(QStringLiteral("RawData 模式下显示收到的原始字节"));
    rawLayout->addWidget(m_rawMonitor, 1);
    m_stack->addWidget(rawPage);
    rightLayout->addWidget(m_stack, 1);

    QWidget *sendBar = new QWidget(right);
    QHBoxLayout *sendLayout = new QHBoxLayout(sendBar);
    sendLayout->setContentsMargins(0, 0, 0, 0);
    sendLayout->setSpacing(8);
    m_sendModeCombo = new QComboBox(sendBar);
    m_sendModeCombo->addItem(QStringLiteral("ASCII"), 0);
    m_sendModeCombo->addItem(QStringLiteral("HEX"), 1);
    m_sendEdit = new QLineEdit(sendBar);
    m_sendEdit->setPlaceholderText(QStringLiteral("输入要发送的内容"));
    m_lineEndingCombo = new QComboBox(sendBar);
    m_lineEndingCombo->addItem(QStringLiteral("无行尾"), QString());
    m_lineEndingCombo->addItem(QStringLiteral("CR"), QStringLiteral("\r"));
    m_lineEndingCombo->addItem(QStringLiteral("LF"), QStringLiteral("\n"));
    m_lineEndingCombo->addItem(QStringLiteral("CRLF"), QStringLiteral("\r\n"));
    m_sendButton = new QPushButton(QStringLiteral("发送"), sendBar);
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    sendLayout->addWidget(m_sendModeCombo);
    sendLayout->addWidget(m_sendEdit, 1);
    sendLayout->addWidget(m_lineEndingCombo);
    sendLayout->addWidget(m_sendButton);
    rightLayout->addWidget(sendBar, 0);

    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes(QList<int>() << 470 << 810);

    // 状态栏
    m_statusState = new QLabel(QStringLiteral("未连接"), this);
    m_statusState->setMinimumWidth(250);
    m_statusRxRate = new QLabel(this);
    m_statusFrameRate = new QLabel(this);
    m_statusFrameRate->setToolTip(QStringLiteral(
        "接收帧率由串口数据决定；绘制耗时为波形最近平均重绘耗时，"
        "界面刷新目标约 60 fps"));
    m_statusSamples = new QLabel(this);
    m_statusChannels = new QLabel(this);
    m_statusTiming = new QLabel(this);
    m_statusTiming->setToolTip(QStringLiteral(
        "由接收节奏自动推算的采样周期与抖动，无需手工填写 Δt；"
        "它是上位机侧的估计值，不等于下位机内部定时器周期"));
    statusBar()->addWidget(m_statusState, 1);
    statusBar()->addPermanentWidget(m_statusRxRate);
    statusBar()->addPermanentWidget(m_statusFrameRate);
    statusBar()->addPermanentWidget(m_statusTiming);
    statusBar()->addPermanentWidget(m_statusSamples);
    statusBar()->addPermanentWidget(m_statusChannels);

    connect(m_refreshPortsButton, &QPushButton::clicked, this, &Baud::onRefreshPortsClicked);
    connect(m_connectButton, &QPushButton::clicked, this, &Baud::onConnectClicked);
    connect(m_protocolCombo, &QComboBox::currentIndexChanged,
            this, &Baud::onProtocolChanged);
    connect(m_pauseButton, &QPushButton::clicked, this, &Baud::onPauseClicked);
    connect(m_clearButton, &QPushButton::clicked, this, &Baud::onClearClicked);
    connect(m_viewSpanSpin, &QSpinBox::valueChanged, this, [this](int value) {
        // 先裁剪 ChannelStore（硬上限），再让波形控件同步窗口与游标
        m_store.setRetentionSeconds(static_cast<double>(value) / 1000.0);
        if (m_scope)
            m_scope->setViewSpan(value);
        // 记住用户的窗口长度，下次启动沿用（默认 25 s）
        QSettings().setValue(QStringLiteral("plot/bufferWindowMs"), value);
    });
    connect(m_scope, &ScopePlot::viewSpanChanged, this, [this](qint64 span) {
        QSignalBlocker blocker(m_viewSpanSpin);
        m_viewSpanSpin->setValue(static_cast<int>(span));
    });
    connect(m_scope, &ScopePlot::followLatestChanged, this, [this](bool follow) {
        QSignalBlocker blocker(m_followButton);
        m_followButton->setChecked(follow);
    });
    connect(m_followButton, &QPushButton::toggled, this, [this](bool checked) {
        if (!m_scope)
            return;
        if (checked)
            m_scope->resetView();
        else
            m_scope->setFollowLatest(false);
    });
    connect(m_clearMarkersButton, &QPushButton::clicked,
            m_scope, &ScopePlot::clearMarkers);
    // 合并后的通道与测量表：A/B 摘要 + 大字 Δt 更新顶部栏，
    // 区间统计写入缓存并回填各行的“最小/最大/平均/中位”列。
    connect(m_scope, &ScopePlot::measurementChanged, this,
            [this](const MeasurementInfo &info) {
                if (!info.hasRange) {
                    m_measureSummary->setText(QStringLiteral("测量游标：A / B 未定义"));
                    m_measureDelta->setText(QStringLiteral("Δt --"));
                } else {
                    const QString rangeText = QStringLiteral("A %1 → B %2")
                                                  .arg(TimeFormat::formatCompact(info.from),
                                                       TimeFormat::formatCompact(info.to));
                    m_measureSummary->setText(rangeText);
                    m_measureSummary->setToolTip(QStringLiteral(
                        "A：%1\nB：%2\n单击波形竖线设为 A，Shift+单击设为 B；"
                        "未设手动游标时 A/B 为缓冲窗口左右边界")
                                                    .arg(TimeFormat::format(info.from),
                                                         TimeFormat::format(info.to)));
                    // 区间极值按 [min, max] 统计，Δt 也取绝对值，
                    // 否则 A 设在 B 右侧时会显示负值，与统计方向矛盾
                    m_measureDelta->setText(
                        info.hasData ? QStringLiteral("Δt %1").arg(TimeFormat::formatDelta(
                                           std::fabs(info.to - info.from)))
                                     : QStringLiteral("Δt 等待数据"));
                }

                m_rangeStats.clear();
                for (const MeasureStat &stat : info.stats) {
                    RangeStatCache cached;
                    cached.hasData = stat.hasData;
                    cached.count = stat.count;
                    cached.minValue = stat.minValue;
                    cached.maxValue = stat.maxValue;
                    cached.meanValue = stat.meanValue;
                    cached.medianValue = stat.medianValue;
                    m_rangeStats.insert(stat.channel, cached);
                }
                applyMeasurementToTable();
            });
    connect(m_sendButton, &QPushButton::clicked, this, &Baud::onSendClicked);
    connect(m_sendEdit, &QLineEdit::returnPressed, this, &Baud::onSendClicked);
    connect(m_rawModeCombo, &QComboBox::currentIndexChanged,
            this, &Baud::onRawModeChanged);
    connect(m_sendModeCombo, &QComboBox::currentIndexChanged,
            this, &Baud::onSendModeChanged);

    connect(m_channelTable, &QTableWidget::itemChanged, this,
            [this](QTableWidgetItem *item) {
                if (!item || !m_scope)
                    return;

                if (item->column() == 0) {
                    const int channel = item->row();
                    const bool checked = item->checkState() == Qt::Checked;
                    if (m_scope->isChannelVisible(channel) != checked) {
                        m_scope->setChannelVisible(channel, checked);
                        // ScopePlot::setChannelVisible 通常同步发 measurementChanged；
                        // 若因区间未定义等原因去重 key 未变而没发信号，这里同步清理缓存
                        if (!checked)
                            m_rangeStats.remove(channel);
                        applyMeasurementToTable();
                    }
                    return;
                }

                if (item->column() == 1) {
                    // 双击“通道”列改名：立刻同步到图例与悬停提示
                    const int channel = item->row();
                    const QString name = item->text().trimmed();
                    // 与默认名 CH{n} 相同视为“未自定义”，不往配置里写显式名称
                    const QString defaultName = QStringLiteral("CH%1").arg(channel);
                    m_channelConfig.setChannelName(
                        channel, (name.isEmpty() || name == defaultName) ? QString() : name);
                    m_channelConfig.save();
                    m_scope->refreshChannelNames();

                    const QString effectiveName = m_channelConfig.channelName(channel);
                    if (item->text() != effectiveName) {
                        QSignalBlocker blocker(m_channelTable);
                        item->setText(effectiveName);
                    }
                    item->setToolTip(channelTypeTooltip(channel));
                }
            });

    connect(m_channelConfigButton, &QPushButton::clicked,
            this, &Baud::showChannelConfigDialog);

    m_protocolCombo->setCurrentIndex(0);
    m_stack->setCurrentIndex(0);
}

void Baud::setupSerialThread()
{
    m_serialThread = new QThread(this);
    m_worker = new SerialWorker;
    // 背压计数器必须在 moveToThread 之前设置（由 GUI 线程写、串口线程读）
    m_worker->setBackpressureCounter(m_inflightBatches);
    m_worker->moveToThread(m_serialThread);

    connect(m_serialThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(this, &Baud::openPortRequested, m_worker, &SerialWorker::openPort);
    connect(this, &Baud::closePortRequested, m_worker, &SerialWorker::closePort);
    connect(this, &Baud::protocolChangeRequested, m_worker, &SerialWorker::changeProtocol);
    connect(this, &Baud::writeRequested, m_worker, &SerialWorker::writeBytes);
    connect(m_worker, &SerialWorker::opened, this, &Baud::onWorkerOpened);
    connect(m_worker, &SerialWorker::closed, this, &Baud::onWorkerClosed);
    connect(m_worker, &SerialWorker::protocolApplied, this, &Baud::onWorkerProtocolApplied);
    connect(m_worker, &SerialWorker::errorOccurred, this, &Baud::onWorkerError);
    connect(m_worker, &SerialWorker::rawBytesReceived, this, &Baud::onRawBytesReceived);
    connect(m_worker, &SerialWorker::framesReceived, this, &Baud::onFramesReceived);
    connect(m_worker, &SerialWorker::timingUpdated, this, &Baud::onTimingUpdated);

    m_serialThread->start();
}

// 关掉并重建串口线程与 worker。
// 场景：设备掉线后 QSerialPort::close() 可能在内核里挂住，整个 worker 线程
// 就死在那一次调用上——之后所有排队的 openPort/closePort 永远不执行，
// 用户看到的就是“串口再也用不了，只能拔 USB 换口”。
// 这里放弃旧线程（泄漏一个 QThread 对象，绝不能让它随父对象析构），
// 换一个干净线程继续，端口句柄由旧线程的 close 自己收尾。
bool Baud::restartSerialThread(const QString &reason)
{
    DiagLog::write(QStringLiteral("重建串口线程：%1").arg(reason));

    if (m_serialThread) {
        m_serialThread->disconnect(this);
        if (m_worker) {
            // 旧 worker 的 framesReceived/errorOccurred 也不能再打到本对象：
            // 否则复位期间到达的旧批次会把新会话的数据搅乱。
            m_worker->disconnect(this);
            // 不阻塞等待：这条调用可能正是卡住的那条
            QMetaObject::invokeMethod(m_worker, "closePort", Qt::QueuedConnection);
            m_worker = nullptr;
        }
        m_serialThread->quit();
        // 给一点时间让正常情况下的线程退出；超时就放弃它
        if (!m_serialThread->wait(500)) {
            DiagLog::write(QStringLiteral("旧串口线程 500 ms 内未退出，已放弃（线程仍卡在驱动调用里）"));
            m_serialThread->setParent(nullptr);
        } else {
            m_serialThread->deleteLater();
        }
        m_serialThread = nullptr;
    }

    // 旧线程可能仍在递增在途计数，重建前把它清零即可
    m_inflightBatches->store(0, std::memory_order_relaxed);

    setupSerialThread();
    return true;
}

void Baud::setupTimers()
{
    m_renderTimer = new QTimer(this);
    m_renderTimer->setInterval(16);
    m_renderTimer->setTimerType(Qt::PreciseTimer);
    connect(m_renderTimer, &QTimer::timeout, this, &Baud::onRenderTimer);

    m_uiTimer = new QTimer(this);
    m_uiTimer->setInterval(250);
    connect(m_uiTimer, &QTimer::timeout, this, &Baud::onUiTimer);

    m_rateTimer = new QTimer(this);
    m_rateTimer->setInterval(1000);
    connect(m_rateTimer, &QTimer::timeout, this, &Baud::onRateTimer);

    m_portTimer = new QTimer(this);
    m_portTimer->setInterval(2000);
    connect(m_portTimer, &QTimer::timeout, this, &Baud::onPortRefreshTimer);

    // 接收看门狗：2 s 检查一次，端口打开但长时间没有任何字节时主动重连。
    // 设备掉线后 Windows 不一定立刻报 errorOccurred，串口会“假活着”，
    // 只能靠这条兜底把它拉回来。
    m_watchdogTimer = new QTimer(this);
    m_watchdogTimer->setInterval(2000);
    connect(m_watchdogTimer, &QTimer::timeout, this, &Baud::onWatchdogTimer);

    m_renderTimer->start();
    m_uiTimer->start();
    m_rateTimer->start();
    m_portTimer->start();
    m_watchdogTimer->start();

    if (UpdateChecker::shouldAutoCheck()) {
        QTimer::singleShot(8000, this, [this]() {
            checkForUpdates(true);
        });
    }
}

void Baud::checkForUpdates(bool automatic)
{
    if (automatic && (!UpdateChecker::shouldAutoCheck()
                      || (m_updateDialog && m_updateDialog->isVisible())))
        return;

    if (!m_updateChecker) {
        m_updateChecker = new UpdateChecker(this);
        m_updateDialog = new UpdateDialog(m_updateChecker, this);
        connect(m_updateDialog, &UpdateDialog::installLaunched,
                this, []() { QApplication::closeAllWindows(); });
    }

    if (m_updateChecker->isBusy())
        return;

    m_updateDialog->startCheck(automatic);
}

void Baud::setupPortThread()
{
    m_portThread = new QThread(this);
    m_portEnumerator = new PortEnumerator;
    m_portEnumerator->moveToThread(m_portThread);
    connect(m_portThread, &QThread::finished, m_portEnumerator, &QObject::deleteLater);
    // 请求信号 → 枚举线程（队列连接，GUI 线程不阻塞）
    connect(this, &Baud::portScanRequested, m_portEnumerator, &PortEnumerator::enumerate);
    connect(m_portEnumerator, &PortEnumerator::enumerated,
            this, &Baud::onPortsEnumerated);
    m_portThread->start();
}

// QSerialPortInfo::availablePorts() 在 Windows 上走 SetupAPI/注册表，
// 设备刚掉线、驱动状态异常时能阻塞几百毫秒到数秒。原来它在 GUI 线程里
// 被 2 s 定时器和 onWorkerClosed 直接调用，故障瞬间界面就“卡一下”，
// 现在统一改成后台线程枚举。
void Baud::requestPortScan()
{
    if (!m_portEnumerator || !m_portThread || !m_portThread->isRunning())
        return;
    if (m_portScanPending)
        return;

    m_portScanPending = true;
    emit portScanRequested();

    // 兜底：枚举线程若因驱动异常卡在 SetupAPI 里，pending 标记会永远不复位，
    // 之后所有刷新都被“已在扫描”挡掉，端口列表就再也不更新了。
    QTimer::singleShot(3000, this, [this]() {
        if (!m_portScanPending || m_shuttingDown)
            return;
        m_portScanPending = false;
        DiagLog::write(QStringLiteral("串口枚举超过 3 s 未返回，放弃本次扫描"));
    });
}

void Baud::refreshPorts()
{
    requestPortScan();
}

void Baud::onPortsEnumerated(const PortEntryList &ports)
{
    m_portScanPending = false;

    // 连接/连接中或用户正展开下拉框时不刷新，避免打断选择
    if (m_connected || m_connecting)
        return;
    if (m_portCombo->view() && m_portCombo->view()->isVisible())
        return;

    const QString previousPort = m_portCombo->currentData().toString();
    QSignalBlocker blocker(m_portCombo);
    m_portCombo->clear();

    for (const PortEntry &entry : ports) {
        const QString text = entry.description.isEmpty()
                                 ? entry.portName
                                 : QStringLiteral("%1  ·  %2")
                                       .arg(entry.portName, entry.description);
        m_portCombo->addItem(text, entry.portName);
    }

    if (m_portCombo->count() == 0)
        m_portCombo->addItem(QStringLiteral("未发现串口"), QString());

    const int previousIndex = m_portCombo->findData(previousPort);
    m_portCombo->setCurrentIndex(previousIndex >= 0 ? previousIndex : 0);
}

void Baud::updateConnectionUi()
{
    // 导入/导出期间串口、协议、清空等会改动 ChannelStore 的控件全部锁住，
    // 否则导出区间会被清空/重连/切协议破坏，或导入数据与串口会话混在一起。
    const bool ioBusy = m_exporting || m_importing;
    const bool configEnabled = !m_connected && !m_connecting && !ioBusy;
    const bool rawMode = currentProtocol() == ProtocolMode::RawData;

    m_portCombo->setEnabled(configEnabled);
    m_baudCombo->setEnabled(configEnabled);
    m_dataBitsCombo->setEnabled(configEnabled);
    m_parityCombo->setEnabled(configEnabled);
    m_stopBitsCombo->setEnabled(configEnabled);
    m_flowCombo->setEnabled(configEnabled);
    m_refreshPortsButton->setEnabled(configEnabled);
    m_protocolCombo->setEnabled(!m_connecting && !ioBusy);

    m_connectButton->setEnabled(!m_connecting && !ioBusy);
    m_connectButton->setText(m_connecting ? QStringLiteral("连接中…")
                                          : (m_connected ? QStringLiteral("断开")
                                                         : QStringLiteral("连接")));

    m_sendEdit->setEnabled(m_connected && !ioBusy);
    m_sendModeCombo->setEnabled(m_connected && !ioBusy);
    m_lineEndingCombo->setEnabled(m_connected && !ioBusy);
    m_sendButton->setEnabled(m_connected && !ioBusy);

    m_pauseButton->setEnabled(m_connected && !rawMode && !ioBusy);
    m_clearButton->setEnabled(!ioBusy);
    // 缓冲窗口会直接裁剪 ChannelStore：导出区间在开始时已固定，
    // 导出途中改缓冲会把正在导出的数据裁掉（行数与 # rows= 对不上）；
    // 导入途中改则会把已导入的前半段清掉。
    m_viewSpanSpin->setEnabled(!ioBusy);

    // 导入/导出期间菜单项一并禁用：只靠 startExport/onImportData 里的判空兜底，
    // 会把状态栏的“正在导出…”换成一条 3 秒后就消失的提示。
    for (QAction *action : m_ioActions) {
        if (action)
            action->setEnabled(!ioBusy);
    }

    if (rawMode && m_pauseButton->isChecked()) {
        m_pauseButton->setChecked(false);
        m_paused = false;
        if (m_scope)
            m_scope->setPaused(false);
    }
    m_pauseButton->setText(m_paused ? QStringLiteral("继续") : QStringLiteral("暂停"));
    // RawData 下默认显示原始监视页；但 CSV 导入的是数值波形，
    // 导入期间/缓冲区已有通道数据时仍显示波形页，避免导入后看不到数据。
    const bool showScope = !rawMode || m_importing || m_store.channelCount() > 0;
    m_stack->setCurrentIndex(showScope ? 0 : 1);

    if (m_connecting) {
        m_statusState->setText(QStringLiteral("连接中…"));
    } else if (m_connected) {
        m_statusState->setText(QStringLiteral("已连接 %1 @ %2 bps")
                                   .arg(m_portCombo->currentData().toString(),
                                        m_baudCombo->currentText()));
    } else {
        m_statusState->setText(QStringLiteral("未连接"));
    }
}

SerialSettings Baud::currentSettings() const
{
    SerialSettings settings;
    settings.portName = m_portCombo->currentData().toString();

    settings.baudRate = m_baudCombo->currentText().toInt();

    settings.dataBits =
        static_cast<QSerialPort::DataBits>(m_dataBitsCombo->currentData().toInt());
    settings.parity =
        static_cast<QSerialPort::Parity>(m_parityCombo->currentData().toInt());
    settings.stopBits =
        static_cast<QSerialPort::StopBits>(m_stopBitsCombo->currentData().toInt());
    settings.flowControl =
        static_cast<QSerialPort::FlowControl>(m_flowCombo->currentData().toInt());
    return settings;
}

ProtocolMode Baud::currentProtocol() const
{
    return static_cast<ProtocolMode>(m_protocolCombo->currentData().toInt());
}

void Baud::onConnectClicked()
{
    if (m_connected || m_connecting) {
        // 断开前先停止接收：worker 在关闭前还会 flush 一次残留批次，
        // 不挡住的话断开后波形仍会“冒”出一截旧数据。
        m_acceptData = false;
        emit closePortRequested();
        // 正在断开：这条兜底定时器只对“这一次点击”有效。
        // 此前它用 m_connected 判断是否超时，用户点“断开”后 1.5 s 内又点了
        // “连接”，回调仍会看到 m_connected == true，于是刚连上的端口被
        // restartSerialThread() 强行拆掉，界面跳成“未连接”，用户看到的是
        // “断开后马上重连，连不上 / 刚连上就掉线”，只能再点一次。
        m_disconnectPending = true;
        // 兜底：正常路径下 worker 会立刻发 closed；如果它卡在驱动调用里，
        // 这里在 1.5 s 后强制重建线程，避免“断开后再也连不上”。
        QTimer::singleShot(1500, this, [this]() {
            if (m_shuttingDown || !m_disconnectPending)
                return;
            m_disconnectPending = false;
            DiagLog::write(QStringLiteral("关闭端口超时，强制重建串口线程"));
            m_acceptData = true;
            m_connected = false;
            m_connecting = false;
            restartSerialThread(QStringLiteral("关闭端口超时"));
            updateConnectionUi();
            statusBar()->showMessage(QStringLiteral("串口已强制复位，可重新连接"), 5000);
            refreshPorts();
        });
        return;
    }

    const SerialSettings settings = currentSettings();
    if (settings.portName.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("串口"),
                                 QStringLiteral("没有可用串口，请插入设备后刷新。"));
        return;
    }
    // 波特率输入框现在允许手填：清空或填了非法值时 currentText().toInt()
    // 会得到 0，QSerialPort 会以 “Invalid baud rate” 打开失败并弹一条
    // 语焉不详的错误。这里提前拦下，给出能照做的提示。
    if (settings.baudRate <= 0) {
        QMessageBox::warning(this, QStringLiteral("串口"),
                             QStringLiteral("波特率无效：请在波特率输入框里填写正整数（如 115200）。"));
        return;
    }

    // 上一次的 worker 可能已经卡死：只要线程不在运行就重建
    if (!m_serialThread || !m_serialThread->isRunning())
        restartSerialThread(QStringLiteral("连接前发现串口线程未运行"));

    // 重新打开串口不清波形：只有“清空”才需要把波形全部清掉，
    // 断开再连应当接着上一次的波形继续画（时间轴由 sessionTimeOrigin() 续上）。
    continueSession();
    // 这次是“连接”，此前那次断开（如果还没回 closed）不再需要超时兜底：
    // 留着它会在 1.5 s 后把这条新连接拆掉。
    m_disconnectPending = false;
    m_connecting = true;
    m_lastRxTimer.restart();
    m_idleChecks = 0;
    m_rxSinceOpen = false;
    updateConnectionUi();
    DiagLog::write(QStringLiteral("请求打开串口：%1 @ %2")
                       .arg(settings.portName, QString::number(settings.baudRate)));
    emit openPortRequested(settings, currentProtocol(), sessionTimeOrigin());
}

void Baud::onPauseClicked()
{
    if (!m_connected)
        return;

    m_paused = m_pauseButton->isChecked();
    m_pauseButton->setText(m_paused ? QStringLiteral("继续") : QStringLiteral("暂停"));
    m_scope->setPaused(m_paused);

    if (!m_paused) {
        m_plotDirty = false;
        m_scope->rebuildFromStore(m_store);
        m_scope->setFollowLatest(true);
        m_lastChannelCount = m_store.channelCount();
    }
}

void Baud::onClearClicked()
{
    if (m_exporting || m_importing) {
        statusBar()->showMessage(QStringLiteral("正在导入/导出，请稍候…"), 0);
        return;
    }
    resetSession();
    updateConnectionUi();
    statusBar()->showMessage(QStringLiteral("已清空当前会话数据"), 3000);
}

void Baud::onProtocolChanged(int index)
{
    Q_UNUSED(index);

    const ProtocolMode mode = currentProtocol();
    // 切换协议时先暂停接收，等 worker 回执后再恢复，
    // 避免旧协议已排队的批次被新会话接收
    m_acceptData = false;
    if (m_worker)
        emit protocolChangeRequested(mode);
    else
        m_acceptData = true;

    resetSession();
    updateConnectionUi();
    statusBar()->showMessage(
        QStringLiteral("已切换协议：%1").arg(protocolDisplayName(mode)), 3000);
}

void Baud::onWorkerProtocolApplied()
{
    m_acceptData = true;
}

void Baud::onRefreshPortsClicked()
{
    refreshPorts();
}

void Baud::onPortRefreshTimer()
{
    refreshPorts();
}

void Baud::onWorkerOpened()
{
    if (m_shuttingDown)
        return;

    m_acceptData = true;
    m_connected = true;
    m_connecting = false;
    // 端口已经打开：上一次断开的兜底定时器不能再触发
    m_disconnectPending = false;
    m_idleChecks = 0;
    m_rxSinceOpen = false;
    m_lastRxTimer.restart();
    DiagLog::write(QStringLiteral("串口已打开：%1 @ %2")
                       .arg(m_portCombo->currentData().toString(),
                            m_baudCombo->currentText()));
    updateConnectionUi();
    statusBar()->showMessage(QStringLiteral("串口已打开"), 3000);
}

void Baud::onWorkerClosed()
{
    // 看门狗/强制复位会先重建线程再发 openPortRequested；
    // 旧 worker 延迟到达的 closed 不能把新连接的状态又打回未连接。
    if (m_connecting) {
        m_acceptData = true;
        return;
    }

    m_acceptData = true;
    m_connected = false;
    m_connecting = false;
    // 断开已经完成：兜底定时器无事可做
    m_disconnectPending = false;
    m_idleChecks = 0;
    const bool wasPaused = m_paused;
    m_paused = false;
    m_pauseButton->setChecked(false);
    if (m_scope) {
        m_scope->setPaused(false);
        // 断开时如果还停在暂停状态，把暂停期间进入缓冲区、但没画出来的数据补上
        if (wasPaused && !m_shuttingDown) {
            m_scope->rebuildFromStore(m_store);
            m_lastChannelCount = m_store.channelCount();
        }
        // 把最后 16 ms 内还没等到渲染定时器的新数据刷出来
        if (!m_shuttingDown) {
            m_scope->refresh();
            m_plotDirty = false;
        }
    }
    updateConnectionUi();

    if (!m_shuttingDown) {
        statusBar()->showMessage(QStringLiteral("串口已关闭"), 3000);
        refreshPorts();
    }
}

// 接收看门狗：端口打开、但连续若干秒一个字节都没收到时，认为链路已经僵死。
// 设备掉线（尤其 USB 重新枚举失败）时 Windows 不一定立刻发 errorOccurred，
// 串口会“假活着”：界面显示已连接，实际再也不来数据。
// 这里做一次“软复位”——重建串口线程并重新打开端口，避免用户必须拔 USB。
void Baud::onWatchdogTimer()
{
    if (!m_connected || m_connecting || m_shuttingDown)
        return;
    // 用户已经点了“断开”、正在等 worker 回 closed：这时再去“自动重连”等于
    // 跟用户的意图打架，会把刚拆掉的端口重新打开。
    if (m_disconnectPending)
        return;
    // 导出/导入期间本来就冻结接收，不能当成故障
    if (m_exporting || m_importing || m_paused)
        return;
    // 本次打开后从未收到过任何数据：设备可能本来就不发，不能判定为僵死
    if (!m_rxSinceOpen)
        return;
    if (!m_lastRxTimer.isValid())
        m_lastRxTimer.restart();

    // 5 s 无任何字节才报警：低采样率设备可能很久才发一帧
    constexpr qint64 kIdleWarnMs = 5000;
    if (m_lastRxTimer.elapsed() < kIdleWarnMs) {
        m_idleChecks = 0;
        return;
    }

    ++m_idleChecks;
    if (m_idleChecks == 1) {
        DiagLog::write(QStringLiteral("看门狗：%1 ms 未收到任何数据，准备重连")
                           .arg(m_lastRxTimer.elapsed()));
        statusBar()->showMessage(
            QStringLiteral("串口长时间无数据，正在尝试自动重连…"), 0);
        return;
    }

    // 第二次检查仍然没有数据：重建串口线程并重新打开端口
    if (m_idleChecks >= 2) {
        m_idleChecks = 0;
        const SerialSettings settings = currentSettings();
        const ProtocolMode mode = currentProtocol();
        if (settings.portName.isEmpty()) {
            m_lastRxTimer.restart();
            return;
        }

        DiagLog::write(QStringLiteral("看门狗：主动重建串口线程并重连 %1")
                           .arg(settings.portName));
        m_acceptData = false;
        restartSerialThread(QStringLiteral("接收看门狗超时"));
        // 看门狗是“自动重连”，属于同一会话的延续：波形必须留下来
        continueSession();
        m_connecting = true;
        m_connected = false;
        m_rxSinceOpen = false;
        updateConnectionUi();
        emit openPortRequested(settings, mode, sessionTimeOrigin());
    }
}

void Baud::onWorkerError(const QString &message)
{
    if (m_shuttingDown)
        return;

    DiagLog::write(QStringLiteral("串口错误：%1").arg(message));

    if (m_connecting) {
        m_connecting = false;
        m_connected = false;
        m_disconnectPending = false;
        updateConnectionUi();
        QMessageBox::warning(this, QStringLiteral("串口错误"), message);
        return;
    }

    statusBar()->showMessage(message, 6000);
}

void Baud::onRawBytesReceived(const QByteArray &bytes)
{
    // 背压在 GUI 侧收账：串口线程发一批就 +1，这里消费掉就 -1
    if (m_inflightBatches->load(std::memory_order_relaxed) > 0)
        m_inflightBatches->fetch_sub(1, std::memory_order_relaxed);

    if (!m_acceptData)
        return;

    m_rxBytes += bytes.size();
    m_rxSinceOpen = true;
    m_lastRxTimer.restart();
    if (currentProtocol() == ProtocolMode::RawData)
        appendRawData(bytes);
}

void Baud::onFramesReceived(const FrameBatch &frames)
{
    // 与 rawBytesReceived 共用同一个在途计数：一批帧或一批原始字节各算一个
    if (m_inflightBatches->load(std::memory_order_relaxed) > 0)
        m_inflightBatches->fetch_sub(1, std::memory_order_relaxed);

    if (!m_acceptData || frames.isEmpty())
        return;

    // 导出期间冻结接收，保证导出区间对应的缓冲数据不被新数据覆盖；
    // 导入期间丢弃串口帧，避免与导入帧混进同一份缓冲。
    if (m_exporting || m_importing)
        return;

    m_lastRxTimer.restart();
    m_rxSinceOpen = true;

    const FrameBatch accepted = m_store.appendFrames(frames);
    if (accepted.isEmpty())
        return;

    // 校准通道数时 ChannelStore 可能丢弃残帧并从零重新编号
    const qint64 firstSampleIndex = m_store.sampleCount() - accepted.size();
    const int channelCount = m_store.channelCount();
    if (channelCount != m_lastChannelCount) {
        m_scope->setChannelCount(channelCount);
        // 校准阶段改写通道数时时间轴会从零重来，旧游标已无意义
        m_scope->clearMarkers();
        rebuildChannelTable(channelCount);
        m_lastChannelCount = channelCount;
    } else if (firstSampleIndex == 0 && m_store.sampleCount() == accepted.size()) {
        // 校准过程中可能绕了一圈又回到相同通道数，此时图形也须从零重建
        m_scope->clearData();
    }

    if (!m_paused) {
        m_scope->appendFrames(accepted, firstSampleIndex);
        m_plotDirty = true;
    }

    m_acceptedFrames += accepted.size();
}

void Baud::onTimingUpdated(double period, double jitter)
{
    m_measuredPeriod = period;
    m_measuredJitter = jitter;
    if (m_scope)
        m_scope->setSamplePeriod(period);
    updateStatus();
}

void Baud::onUiTimer()
{
    if (m_store.channelCount() > 0)
        updateChannelTable();
    updateStatus();
}

void Baud::onRateTimer()
{
    m_rxRate = m_rxBytes - m_lastRxBytes;
    m_frameRate = m_acceptedFrames - m_lastFrames;
    m_lastRxBytes = m_rxBytes;
    m_lastFrames = m_acceptedFrames;
    updateStatus();
}

void Baud::onRenderTimer()
{
    // 导入期间串口是断开的，但导入的数据同样要实时画出来
    if ((m_connected || m_importing) && !m_paused && m_plotDirty) {
        m_plotDirty = false;
        m_scope->refresh();
    }
}

void Baud::onSendClicked()
{
    if (!m_connected) {
        statusBar()->showMessage(QStringLiteral("串口未连接，无法发送"), 4000);
        return;
    }

    QByteArray data;
    if (m_sendModeCombo->currentData().toInt() == 1) {
        QString hex = m_sendEdit->text();
        hex.remove(QRegularExpression(QStringLiteral("0[xX]")));
        hex.remove(QRegularExpression(QStringLiteral("[\\s,]")));
        if (hex.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("发送内容为空"), 4000);
            return;
        }
        if ((hex.size() % 2) != 0
            || hex.contains(QRegularExpression(QStringLiteral("[^0-9A-Fa-f]")))) {
            statusBar()->showMessage(QStringLiteral("HEX 格式无效，请输入成对十六进制字节"), 4000);
            return;
        }
        data = QByteArray::fromHex(hex.toLatin1());
    } else {
        data = m_sendEdit->text().toUtf8();
    }

    data.append(m_lineEndingCombo->currentData().toString().toUtf8());
    if (data.isEmpty()) {
        statusBar()->showMessage(QStringLiteral("发送内容为空"), 4000);
        return;
    }

    emit writeRequested(data);
    statusBar()->showMessage(QStringLiteral("已发送 %1 字节").arg(data.size()), 3000);
}

void Baud::onRawModeChanged(int index)
{
    Q_UNUSED(index);
    m_hexColumn = 0;
    m_rawTextChars = 0;
    m_rawMonitor->clear();
}

void Baud::onSendModeChanged(int index)
{
    Q_UNUSED(index);
    if (m_sendModeCombo->currentData().toInt() == 1)
        m_sendEdit->setPlaceholderText(QStringLiteral("输入 HEX 字节，如 01 02 AF FA"));
    else
        m_sendEdit->setPlaceholderText(QStringLiteral("输入要发送的 ASCII 文本"));
}

// 文件名里用的后缀：精简 Markdown 用 .compact.md，避免与逐点版同名覆盖
static QString exportSuffix(DataExporter::Format format)
{
    switch (format) {
    case DataExporter::Format::Markdown:
        return QStringLiteral("md");
    case DataExporter::Format::CompactMarkdown:
        return QStringLiteral("compact.md");
    case DataExporter::Format::Csv:
    default:
        return QStringLiteral("csv");
    }
}

// “保存”的落盘路径：设置里的默认目录 + 自动文件名（Baud_时间戳）。
// 目录缺失时退回文档目录；仍然不可用则返回空，由调用方提示去设置里改。
QString Baud::autoExportPath(DataExporter::Format format) const
{
    QString dir = SettingsDialog::effectiveExportDir();
    if (dir.isEmpty())
        dir = QDir::currentPath();
    if (!QDir().mkpath(dir))
        return QString();

    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QDir target(dir);
    const QString suffix = exportSuffix(format);

    // 文件名只精确到秒，而 DataExporter 打开文件时用的是 Truncate：
    // 同一秒内连按两次“保存”会**静默覆盖**上一次导出的文件。
    // 这里在同名文件已存在时依次尝试 _2、_3…，保证每次导出都落到新文件上。
    const QString base = QStringLiteral("Baud_%1").arg(stamp);
    QString path = target.filePath(QStringLiteral("%1.%2").arg(base, suffix));
    for (int attempt = 2; QFileInfo::exists(path) && attempt <= 999; ++attempt) {
        path = target.filePath(
            QStringLiteral("%1_%2.%3").arg(base).arg(attempt).arg(suffix));
    }
    return path;
}

// 设置对话框：目前只有“导出文件的默认保存路径”
void Baud::showSettingsDialog()
{
    SettingsDialog dialog(this);
    if (dialog.exec() == QDialog::Accepted) {
        const QString dir = SettingsDialog::exportDir();
        statusBar()->showMessage(
            dir.isEmpty()
                ? QStringLiteral("已恢复默认导出目录（文档目录）")
                : QStringLiteral("导出默认目录已设为 %1").arg(QDir::toNativeSeparators(dir)),
            4000);
    }
}

void Baud::startExport(DataExporter::Format format, bool saveAs)
{
    if (m_exportThread) {
        // 用 0 超时：否则这条“请稍候”3 秒后过期，状态栏变空，反而看不出还在导出
        statusBar()->showMessage(QStringLiteral("正在导出，请稍候…（导出期间暂停接收）"), 0);
        return;
    }
    if (m_importThread) {
        statusBar()->showMessage(QStringLiteral("正在导入，请稍候…"), 0);
        return;
    }
    if (m_store.channelCount() <= 0 || m_store.sampleCount() <= 0) {
        QMessageBox::information(this, QStringLiteral("导出数据"),
                                 QStringLiteral("当前没有可导出的数据。"));
        return;
    }

    QString caption;
    QString filter;
    QString busyText;
    switch (format) {
    case DataExporter::Format::Markdown:
        caption = QStringLiteral("导出 Markdown");
        filter = QStringLiteral("Markdown 文件 (*.md)");
        busyText = QStringLiteral("正在导出 Markdown（导出期间暂停接收）…");
        break;
    case DataExporter::Format::CompactMarkdown:
        caption = QStringLiteral("导出精简 Markdown");
        filter = QStringLiteral("Markdown 文件 (*.md)");
        busyText = QStringLiteral("正在导出精简 Markdown（导出期间暂停接收）…");
        break;
    case DataExporter::Format::Csv:
    default:
        caption = QStringLiteral("导出 CSV");
        filter = QStringLiteral("CSV 文件 (*.csv)");
        busyText = QStringLiteral("正在导出 CSV（导出期间暂停接收）…");
        break;
    }

    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString defaultName = QStringLiteral("Baud_%1.%2").arg(stamp, exportSuffix(format));

    QString path;
    if (saveAs) {
        // 另存为：默认打开上一次另存为的目录（与设置里的默认目录分开记忆），
        // 没选过再退回默认导出目录。
        QString startDir = SettingsDialog::lastSaveAsDir();
        if (startDir.isEmpty())
            startDir = SettingsDialog::effectiveExportDir();
        const QString suggested =
            startDir.isEmpty() ? defaultName : QDir(startDir).filePath(defaultName);

        path = QFileDialog::getSaveFileName(this, caption, suggested, filter);
        if (path.isEmpty())
            return;

        // 记住这一次选的目录，下次“另存为”直接打开这里
        const QString chosenDir = QFileInfo(path).absolutePath();
        if (!chosenDir.isEmpty())
            SettingsDialog::setLastSaveAsDir(chosenDir);
    } else {
        // 保存：直接落到设置里的默认目录，文件名自动带时间戳，不弹对话框
        path = autoExportPath(format);
        if (path.isEmpty()) {
            QMessageBox::warning(
                this, QStringLiteral("导出数据"),
                QStringLiteral("默认保存目录不可用，请先在「文件 → 设置…」里重新指定。"));
            return;
        }
    }

    m_exportThread = new QThread(this);
    m_exporter = new DataExporter;
    m_exporter->moveToThread(m_exportThread);
    connect(m_exportThread, &QThread::finished, m_exporter, &QObject::deleteLater);

    connect(m_exporter, &DataExporter::needMore, this, &Baud::onExportNeedMore);
    connect(m_exporter, &DataExporter::finished, this, &Baud::onExportFinished);

    // 导出区间在开始时就固定下来：导出期间冻结接收，
    // 否则环形缓冲回绕会把已导出的区间覆盖掉，导致时间列回退、行数对不上。
    m_exportFrom = m_store.firstStoredIndex();
    m_exportTo = m_store.sampleCount() - 1;
    m_exportCursor = m_exportFrom;
    m_exporting = true;
    statusBar()->showMessage(busyText, 0);
    updateConnectionUi();

    QStringList channelNames;
    for (int channel = 0; channel < m_store.channelCount(); ++channel)
        channelNames.append(m_channelConfig.channelName(channel));

    const QString meta = buildExportMeta(format, protocolDisplayName(currentProtocol()),
                                         m_store.estimatedPeriod(), m_store.channelCount(),
                                         m_exportTo - m_exportFrom + 1, channelNames);

    m_exportThread->start();
    // invokeMethod 找不到槽或参数类型未注册时只返回 false（并往 stderr 打一行），
    // 不处理的话 open 永不执行，needMore/finished 都不会来，m_exporting 永远为 true。
    const bool invoked = QMetaObject::invokeMethod(
        m_exporter, "open", Qt::QueuedConnection,
        Q_ARG(QString, path),
        Q_ARG(QString, meta),
        Q_ARG(int, m_store.channelCount()),
        Q_ARG(int, static_cast<int>(format)));
    if (!invoked)
        abortExport(QStringLiteral("无法启动导出任务（导出线程未接受请求）。"));
}

void Baud::onExportNeedMore()
{
    if (!m_exporter)
        return;

    // 区间已取完（或缓冲被清空）：通知导出线程写完收尾内容并关闭文件
    if (m_exportCursor > m_exportTo) {
        if (!QMetaObject::invokeMethod(m_exporter, "close", Qt::QueuedConnection))
            abortExport(QStringLiteral("导出收尾失败（导出线程未响应）。"));
        return;
    }

    // 每次取一块，避免一次性拷贝整个缓冲区
    constexpr qint64 kChunkRows = 8192;
    const qint64 to = std::min(m_exportTo, m_exportCursor + kChunkRows - 1);

    QVector<double> times;
    QVector<double> values;
    m_store.readRange(m_exportCursor, to, times, values);
    m_exportCursor = to + 1;

    // 区间被清空/越界时立刻收尾，避免空块在两侧来回空转
    if (times.isEmpty()) {
        if (!QMetaObject::invokeMethod(m_exporter, "close", Qt::QueuedConnection))
            abortExport(QStringLiteral("导出收尾失败（导出线程未响应）。"));
        return;
    }

    if (!QMetaObject::invokeMethod(m_exporter, "appendChunk", Qt::QueuedConnection,
                                   Q_ARG(QVector<double>, times),
                                   Q_ARG(QVector<double>, values))) {
        abortExport(QStringLiteral("导出数据块失败（导出线程未响应）。"));
    }
}

// 导出请求发不出去（槽签名/参数类型不匹配、线程已退出）时的兜底：
// 不复位 m_exporting 的话 updateConnectionUi() 会把串口/协议/清空/发送永久禁用。
void Baud::abortExport(const QString &message)
{
    m_exporting = false;
    if (m_exportThread)
        stopIoThread(m_exportThread);
    m_exporter = nullptr;
    m_exportCursor = 0;
    m_exportFrom = 0;
    m_exportTo = 0;
    updateConnectionUi();
    statusBar()->clearMessage();
    QMessageBox::warning(this, QStringLiteral("导出数据"), message);
}

void Baud::onExportFinished(bool ok, const QString &message)
{
    m_exporting = false;

    if (ok) {
        statusBar()->showMessage(message, 5000);
    } else {
        statusBar()->clearMessage();
        QMessageBox::warning(this, QStringLiteral("导出数据"), message);
    }

    stopIoThread(m_exportThread);
    m_exporter = nullptr;
    m_exportCursor = 0;
    m_exportFrom = 0;
    m_exportTo = 0;
    updateConnectionUi();
}

void Baud::onImportData(int format)
{
    if (m_importThread) {
        statusBar()->showMessage(QStringLiteral("正在导入，请稍候…"), 0);
        return;
    }
    if (m_exportThread) {
        statusBar()->showMessage(QStringLiteral("正在导出，请稍候…（导出期间暂停接收）"), 0);
        return;
    }

    const QString filter =
        QStringLiteral("Baud 数据文件 (*.csv *.md *.txt);;"
                       "CSV 文件 (*.csv);;Markdown 文件 (*.md);;所有文件 (*)");
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入数据"), SettingsDialog::lastImportDir(), filter);
    if (path.isEmpty())
        return;

    // 记住这次选的目录，下次导入直接打开这里
    SettingsDialog::setLastImportDir(QFileInfo(path).absolutePath());

    // 导入会替换当前会话，先断开串口避免两路数据混在一起。
    // m_importing 让 onFramesReceived 直接丢弃串口帧：closePortRequested 是异步的，
    // 关闭前 worker 还会把残留批次发过来，若不丢弃会与导入帧混进同一份缓冲，
    // 甚至触发通道数重校准把已导入的数据整体清空。
    m_importing = true;
    m_acceptData = false;
    if (m_connected) {
        emit closePortRequested();
    }
    resetSession();
    // 导入的是离线文件，不受实时缓冲窗口限制：允许整份文件加载与整体回看
    // （连接/清空/改一次缓冲参数后恢复实时裁剪）
    m_store.setRetentionSeconds(0.0);
    if (m_scope)
        m_scope->setBufferUnlimited(true);
    updateConnectionUi();
    statusBar()->showMessage(QStringLiteral("正在导入…"), 0);

    m_importThread = new QThread(this);
    m_importer = new DataImporter;
    m_importer->moveToThread(m_importThread);
    connect(m_importThread, &QThread::finished, m_importer, &QObject::deleteLater);

    connect(m_importer, &DataImporter::framesParsed, this, &Baud::onImportFrames);
    connect(m_importer, &DataImporter::imported, this, &Baud::onImportFinished);
    connect(m_importer, &DataImporter::progressChanged, this, [this](int percent) {
        if (!m_importing)
            return;
        statusBar()->showMessage(QStringLiteral("正在导入… %1%").arg(percent));
    });

    m_importThread->start();
    // 同导出：请求投递失败时 importFile 不会执行，m_importing 会永久卡住界面
    if (!QMetaObject::invokeMethod(m_importer, "importFile", Qt::QueuedConnection,
                                   Q_ARG(QString, path), Q_ARG(int, format))) {
        m_importing = false;
        m_acceptData = true;
        stopIoThread(m_importThread);
        m_importer = nullptr;
        updateConnectionUi();
        statusBar()->clearMessage();
        QMessageBox::warning(this, QStringLiteral("导入数据"),
                             QStringLiteral("无法启动导入任务（导入线程未接受请求）。"));
    }
}

void Baud::onImportFrames(const FrameBatch &frames)
{
    if (frames.isEmpty())
        return;

    const FrameBatch accepted = m_store.appendFrames(frames);
    if (accepted.isEmpty())
        return;

    const qint64 firstSampleIndex = m_store.sampleCount() - accepted.size();
    const int channelCount = m_store.channelCount();
    if (channelCount != m_lastChannelCount) {
        m_scope->setChannelCount(channelCount);
        rebuildChannelTable(channelCount);
        m_lastChannelCount = channelCount;
    } else if (firstSampleIndex == 0 && m_store.sampleCount() == accepted.size()) {
        m_scope->clearData();
    }

    m_scope->appendFrames(accepted, firstSampleIndex);
    m_plotDirty = true;
}

void Baud::onImportFinished(bool ok, const QString &message, qint64 rowCount, int channelCount)
{
    m_importing = false;
    // 串口若已经关闭，onWorkerClosed 会恢复接收，这里补一次；
    // 串口仍开着则保持关闭，等 onWorkerClosed 再恢复，避免残留帧混入导入结果。
    if (!m_connected)
        m_acceptData = true;

    if (ok) {
        // 导入数据的周期/抖动直接由文件里的时间列统计
        m_measuredPeriod = m_store.estimatedPeriod();
        m_measuredJitter = m_store.periodJitter();
        if (m_scope)
            m_scope->setSamplePeriod(m_measuredPeriod);
        // 导入不受“缓冲窗口(ms)”限制，但仍受 200000 点/通道上限：
        // 超长文件后半段会覆盖前半段，提示里给出实际保留行数，避免误解。
        const qint64 retained = m_store.sampleCount() - m_store.firstStoredIndex();
        QString summary = QStringLiteral("%1，%2 个通道").arg(message).arg(channelCount);
        if (retained < rowCount) {
            summary += QStringLiteral("（受 %1 点/通道上限限制，实际保留 %2 行）")
                           .arg(ChannelStore::kCapacity)
                           .arg(retained);
        }
        statusBar()->showMessage(summary, 5000);
        m_scope->resetView();
    } else {
        // 导入失败：恢复到实时缓冲限制，避免半份数据无限累积
        m_store.setRetentionSeconds(static_cast<double>(m_viewSpanSpin->value()) / 1000.0);
        if (m_scope)
            m_scope->setBufferUnlimited(false);
        QMessageBox::warning(this, QStringLiteral("导入数据"), message);
    }

    stopIoThread(m_importThread);
    m_importer = nullptr;
    updateConnectionUi();
}

void Baud::updateStatus()
{
    m_statusRxRate->setText(QStringLiteral("接收: %1 B/s").arg(m_rxRate));
    const QString replotMs = m_scope
                                 ? QString::number(m_scope->replotTime(true), 'f', 1)
                                 : QStringLiteral("0.0");
    m_statusFrameRate->setText(QStringLiteral("接收帧率: %1 fps · 绘制: %2 ms")
                                   .arg(m_frameRate)
                                   .arg(replotMs));
    // 环形缓冲按时间裁剪后，可用样本数 = sampleCount - firstStoredIndex
    m_statusSamples->setText(QStringLiteral("样本: %1")
                                 .arg(m_store.sampleCount() - m_store.firstStoredIndex()));
    m_statusChannels->setText(QStringLiteral("通道: %1").arg(m_store.channelCount()));

    // 实测采样周期与抖动：由接收节奏自动推算，无需用户填写 Δt
    if (m_measuredPeriod > 0.0) {
        m_statusTiming->setText(QStringLiteral("实测 Δt: %1 · 抖动 ±%2")
                                    .arg(TimeFormat::format(m_measuredPeriod))
                                    .arg(TimeFormat::format(m_measuredJitter)));
    } else {
        m_statusTiming->setText(QStringLiteral("实测 Δt: --"));
    }
}

void Baud::rebuildChannelTable(int channelCount)
{
    QSignalBlocker blocker(m_channelTable);
    m_channelTable->setRowCount(0);
    m_channelTable->setRowCount(channelCount);
    m_rangeStats.clear();

    for (int channel = 0; channel < channelCount; ++channel) {
        // 行号恒等于通道号（0..N-1 顺序创建），合并后未勾选通道也不会从表中消失
        QTableWidgetItem *checkItem = new QTableWidgetItem;
        checkItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        checkItem->setCheckState(Qt::Checked);
        m_channelTable->setItem(channel, 0, checkItem);

        QTableWidgetItem *nameItem = new QTableWidgetItem(
            channelSwatch(channel), m_channelConfig.channelName(channel));
        nameItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsEditable);
        nameItem->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        nameItem->setToolTip(channelTypeTooltip(channel));
        m_channelTable->setItem(channel, 1, nameItem);

        for (int column = 2; column <= 6; ++column) {
            QTableWidgetItem *valueItem = new QTableWidgetItem(QStringLiteral("--"));
            valueItem->setFlags(Qt::ItemIsEnabled);
            valueItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_channelTable->setItem(channel, column, valueItem);
        }
    }
    applyMeasurementToTable();
}

void Baud::updateChannelTable()
{
    const int channelCount = m_store.channelCount();
    if (channelCount <= 0 || m_channelTable->rowCount() != channelCount)
        return;

    const QVector<double> latest = m_store.latestValues();
    if (latest.size() != channelCount)
        return;

    QSignalBlocker blocker(m_channelTable);
    for (int channel = 0; channel < channelCount; ++channel) {
        // 第 2 列“当前”：最新采样值，命中码表时显示“码名：码值”；
        // 区间四列（第 3~6 列）交给 measurementChanged + applyMeasurementToTable，
        // 避免 4 Hz 的当前值刷新覆盖更精确或节流周期不同的区间统计。
        const double current = latest.at(channel);
        const QString code = m_channelConfig.codeName(channel, current);
        if (QTableWidgetItem *item = m_channelTable->item(channel, 2)) {
            const QString text = code.isEmpty()
                                     ? ValueFormat::format(current)
                                     : QStringLiteral("%1：%2").arg(code,
                                                                   ValueFormat::format(current));
            const QString tip = code.isEmpty()
                                    ? ValueFormat::formatExact(current)
                                    : QStringLiteral("%1：%2").arg(code,
                                                                  ValueFormat::formatExact(current));
            if (item->text() != text)
                item->setText(text);
            if (item->toolTip() != tip)
                item->setToolTip(tip);
        }
    }

    // 数据已到达时，确保没有区间统计的行也填上 --（而不是一直空白）
    applyMeasurementToTable();
}

// 把缓存的 A→B 区间统计回填到合并表的“最小 / 最大 / 平均 / 中位”四列。
// 未勾选的通道保留行与当前值，区间列显示 -- 并弱化文字颜色。
void Baud::applyMeasurementToTable()
{
    if (!m_channelTable || m_channelTable->rowCount() <= 0)
        return;

    QSignalBlocker blocker(m_channelTable);
    const QColor muted = Theme::colors().textDisabled;
    const QColor normal = Theme::colors().text;

    const auto formatStat = [](bool hasData, double value) {
        return hasData && std::isfinite(value) ? ValueFormat::format(value)
                                               : QStringLiteral("--");
    };

    for (int row = 0; row < m_channelTable->rowCount(); ++row) {
        QTableWidgetItem *checkItem = m_channelTable->item(row, 0);
        if (!checkItem)
            continue;
        const bool visible = checkItem->checkState() == Qt::Checked;
        const auto it = m_rangeStats.constFind(row);
        const bool hasEntry = visible && it != m_rangeStats.constEnd();
        const RangeStatCache stat = hasEntry ? it.value() : RangeStatCache{};
        const bool hasData = stat.hasData;

        const struct {
            int column;
            double RangeStatCache::*member;
            const char *label;
        } columns[] = {
            {3, &RangeStatCache::minValue, "区间最小值"},
            {4, &RangeStatCache::maxValue, "区间最大值"},
            {5, &RangeStatCache::meanValue, "区间平均值"},
            {6, &RangeStatCache::medianValue, "区间中位数"},
        };

        for (const auto &spec : columns) {
            QTableWidgetItem *cell = m_channelTable->item(row, spec.column);
            if (!cell)
                continue;
            const QString text = hasData ? formatStat(true, stat.*spec.member)
                                         : QStringLiteral("--");
            if (cell->text() != text)
                cell->setText(text);

            QString tip;
            if (!visible) {
                tip = QStringLiteral("通道未勾选显示，不参与区间统计");
            } else if (hasData) {
                tip = QStringLiteral("%1：%2\n区间样本数：%3")
                          .arg(QString::fromUtf8(spec.label),
                               ValueFormat::formatExact(stat.*spec.member),
                               QString::number(stat.count));
            } else {
                tip = QStringLiteral("该通道在 A→B 区间内没有有效样本");
            }
            if (cell->toolTip() != tip)
                cell->setToolTip(tip);

            const QColor color = visible ? normal : muted;
            if (cell->foreground().color() != color)
                cell->setForeground(color);
        }
    }
}

// 主题切换后只换色块图标，不能 rebuildChannelTable：
// 那会把用户取消勾选的通道可见性重置回全选。
void Baud::refreshChannelSwatches()
{
    if (!m_channelTable || m_channelTable->rowCount() <= 0)
        return;

    QSignalBlocker blocker(m_channelTable);
    for (int channel = 0; channel < m_channelTable->rowCount(); ++channel) {
        if (QTableWidgetItem *item = m_channelTable->item(channel, 1))
            item->setIcon(channelSwatch(channel));
    }
}

// 通道配置对话框：编辑在副本上进行，确定后才写回并持久化
void Baud::showChannelConfigDialog()
{
    ChannelConfigDialog dialog(m_channelConfig, m_store.channelCount(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    m_channelConfig = dialog.config();
    m_channelConfig.save();
    applyChannelConfigToUi();
    statusBar()->showMessage(QStringLiteral("通道配置已保存"), 3000);
}

// 配置改动后同步到图例与合并后的通道表
void Baud::applyChannelConfigToUi()
{
    if (m_scope)
        m_scope->refreshChannelNames();

    if (m_channelTable) {
        QSignalBlocker blocker(m_channelTable);
        for (int channel = 0; channel < m_channelTable->rowCount(); ++channel) {
            QTableWidgetItem *item = m_channelTable->item(channel, 1);
            if (!item)
                continue;
            const QString name = m_channelConfig.channelName(channel);
            if (item->text() != name)
                item->setText(name);
            item->setToolTip(channelTypeTooltip(channel));
        }
    }
}

// 通道名称单元格的提示：完整名称 + 类型
QString Baud::channelTypeTooltip(int channel) const
{
    QStringList lines;
    lines << QStringLiteral("名称：%1").arg(m_channelConfig.channelName(channel));
    const QString typeId = m_channelConfig.channelTypeId(channel);
    if (!typeId.isEmpty())
        lines << QStringLiteral("类型：%1").arg(typeId);
    lines << QStringLiteral("双击可改名");
    return lines.join(QLatin1Char('\n'));
}

void Baud::updateThemeButton()
{
    if (!m_themeButton)
        return;

    const bool dark = Theme::mode() == Theme::Mode::Dark;
    m_themeButton->setText(dark ? QStringLiteral("浅色模式") : QStringLiteral("深色模式"));
    m_themeButton->setToolTip(dark
                                  ? QStringLiteral("当前：深色主题，点击切换到浅色")
                                  : QStringLiteral("当前：浅色主题，点击切换到深色"));
}

// 操作指南：波形区的交互说明原先挂在控件 tooltip 上，鼠标一进绘图区就弹一大段
// 文字，干扰读数；现在改成按需打开的对话框。
void Baud::showUserGuide()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("操作指南"));
    dialog.resize(640, 620);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QTextBrowser *browser = new QTextBrowser(&dialog);
    browser->setOpenExternalLinks(false);
    browser->setHtml(userGuideHtml());
    layout->addWidget(browser, 1);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    // 应用没有加载 Qt 翻译文件，标准按钮默认是英文 "Close"，这里改成中文
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);

    dialog.exec();
}

void Baud::onThemeToggled()
{
    const Theme::Mode next = Theme::mode() == Theme::Mode::Dark ? Theme::Mode::Light
                                                               : Theme::Mode::Dark;
    Theme::apply(*qApp, next);
    Theme::saveMode(next);
    updateThemeButton();

    if (m_scope)
        m_scope->applyTheme();

    refreshChannelSwatches();

    // 单元格显式设置了前景色（区间列的常规/弱化色），切主题后按新令牌重刷一次
    applyMeasurementToTable();

    if (m_updateDialog)
        m_updateDialog->applyTheme();

    statusBar()->showMessage(next == Theme::Mode::Dark ? QStringLiteral("已切换到深色主题")
                                                       : QStringLiteral("已切换到浅色主题"),
                             2000);
}

void Baud::appendRawData(const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return;

    QString text;
    if (m_rawModeCombo->currentData().toInt() == 1) {
        text.reserve(bytes.size() * 3);
        for (const char byte : bytes) {
            const unsigned char value = static_cast<unsigned char>(byte);
            text.append(QString::number(value, 16).toUpper().rightJustified(2, QLatin1Char('0')));
            text.append(QLatin1Char(' '));
            ++m_hexColumn;
            if (m_hexColumn >= 16) {
                text.append(QLatin1Char('\n'));
                m_hexColumn = 0;
            }
        }
    } else {
        text.reserve(bytes.size());
        for (const char byte : bytes) {
            const unsigned char value = static_cast<unsigned char>(byte);
            if (value == 0x0A || value == 0x0D || value == 0x09
                || (value >= 0x20 && value <= 0x7E)) {
                text.append(QChar(static_cast<ushort>(value)));
            } else {
                text.append(QLatin1Char('.'));
            }
        }
    }

    if (text.isEmpty())
        return;

    // maximumBlockCount 只限制“段落数”，设备发不带换行的连续文本时整页
    // 只有 1 个段落，会无限增长（每次 insertPlainText 都要重排整段，
    // 代价随长度平方增长 → 典型的“跑一会儿就卡死”）。
    // 这里再加一道字符总量上限：超限就丢掉最前面的一段。
    constexpr qint64 kRawTextCharLimit = 2 * 1024 * 1024;
    m_rawTextChars += text.size();
    if (m_rawTextChars > kRawTextCharLimit) {
        QTextCursor cursor(m_rawMonitor->document());
        cursor.movePosition(QTextCursor::Start);
        // 一次删掉约 1/4，避免每批数据都触发一次全文重排
        cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor,
                            static_cast<int>(m_rawTextChars - kRawTextCharLimit
                                             + kRawTextCharLimit / 4));
        cursor.removeSelectedText();
        m_rawTextChars = m_rawMonitor->document()->characterCount();
    }

    m_rawMonitor->moveCursor(QTextCursor::End);
    m_rawMonitor->insertPlainText(text);
}

// 重新打开串口前调用：保留缓冲里的波形与通道，只把会话级的统计与
// 暂停状态复位，让新数据接在旧数据后面继续画。
void Baud::continueSession()
{
    // 通道数锁定要解除：重连后设备可能换了通道数，锁着会把新帧整帧丢弃，
    // 表现为“重连后波形完全没有”。通道数真的变了的话，appendFrames 会按
    // 既有规则重置时间轴并重新校准（不同通道数的数据本来也没法拼在一起）。
    m_store.unlockChannelCount();

    // 结束上一次 CSV 导入的“无限制”状态：实时接收必须重新按缓冲窗口裁剪，
    // 否则导入过的文件会一直留在内存里，与新数据混在同一段缓冲上。
    m_store.setRetentionSeconds(static_cast<double>(m_viewSpanSpin->value()) / 1000.0);
    if (m_scope)
        m_scope->setBufferUnlimited(false);

    m_paused = false;
    m_pauseButton->setChecked(false);
    m_pauseButton->setText(QStringLiteral("暂停"));
    if (m_scope)
        m_scope->setPaused(false);

    m_plotDirty = false;
    m_rxBytes = 0;
    m_acceptedFrames = 0;
    m_lastRxBytes = 0;
    m_lastFrames = 0;
    m_rxRate = 0;
    m_frameRate = 0;
    m_measuredPeriod = 0.0;
    m_measuredJitter = 0.0;
    m_rawTextChars = 0;
    m_hexColumn = 0;
    updateStatus();
}

// 下一次打开串口的时间轴起点：接着当前会话最后一帧的时刻。
double Baud::sessionTimeOrigin() const
{
    const double last = m_store.lastTime();
    return std::isfinite(last) && last > 0.0 ? last : 0.0;
}

void Baud::resetSession()
{
    m_store.clear();
    // 结束上一次导入的“无限制”状态，恢复缓冲窗口（硬上限）
    m_store.setRetentionSeconds(static_cast<double>(m_viewSpanSpin->value()) / 1000.0);
    if (m_scope) {
        m_scope->setBufferUnlimited(false);
        m_scope->setChannelCount(0);
        m_scope->clearData();
    }
    m_channelTable->setRowCount(0);
    m_rangeStats.clear();
    m_lastChannelCount = 0;
    m_plotDirty = false;
    m_rawMonitor->clear();
    m_hexColumn = 0;
    m_rawTextChars = 0;

    m_paused = false;
    m_pauseButton->setChecked(false);
    m_pauseButton->setText(QStringLiteral("暂停"));
    if (m_scope)
        m_scope->setPaused(false);

    m_rxBytes = 0;
    m_acceptedFrames = 0;
    m_lastRxBytes = 0;
    m_lastFrames = 0;
    m_rxRate = 0;
    m_frameRate = 0;
    m_measuredPeriod = 0.0;
    m_measuredJitter = 0.0;
    if (m_scope)
        m_scope->setSamplePeriod(0.0);
    updateStatus();
}

// 退出时的串口线程收尾。
// 绝不能再用 BlockingQueuedConnection：设备掉线后 QSerialPort::close() 可能
// 在内核里挂住，那条阻塞调用会让 GUI 线程永久停在关闭路径上（表现为
// “整个界面卡死、只能杀进程”）。这里改成异步投递 + 有限等待，
// 超时就放弃线程（泄漏一个 QThread 对象），宁可泄漏也不能挂死界面。
void Baud::stopSerialThread()
{
    if (!m_serialThread)
        return;

    m_serialThread->disconnect(this);
    if (m_worker) {
        m_worker->disconnect(this);
        QMetaObject::invokeMethod(m_worker, "closePort", Qt::QueuedConnection);
        m_worker = nullptr;
    }

    if (m_serialThread->isRunning()) {
        m_serialThread->quit();
        if (!m_serialThread->wait(1000)) {
            DiagLog::write(QStringLiteral("退出：串口线程 1000 ms 内未退出，已放弃"));
            // 线程仍未退出时不能让它随父对象析构（QThread 运行中被销毁会 qFatal），
            // 脱离父子关系，宁可泄漏也不崩。
            m_serialThread->setParent(nullptr);
        } else {
            m_serialThread->deleteLater();
        }
    } else {
        m_serialThread->deleteLater();
    }
    m_serialThread = nullptr;
}

// 串口枚举线程的收尾：与导入/导出线程同样的策略
void Baud::stopPortThread()
{
    if (!m_portThread)
        return;

    m_portThread->disconnect(this);
    if (m_portEnumerator) {
        m_portEnumerator->disconnect(this);
        m_portEnumerator = nullptr;
    }
    if (m_portThread->isRunning()) {
        m_portThread->quit();
        if (!m_portThread->wait(1000)) {
            DiagLog::write(QStringLiteral("退出：串口枚举线程 1000 ms 内未退出，已放弃"));
            m_portThread->setParent(nullptr);
        } else {
            m_portThread->deleteLater();
        }
    } else {
        m_portThread->deleteLater();
    }
    m_portThread = nullptr;
}

// 导入/导出线程的收尾：quit + wait；等待超时说明线程仍卡在写盘/解析里，
// 此时绝不能让它随父对象析构（QThread 运行中被销毁会 qFatal），
// 脱离父子关系，宁可泄漏一个 QThread 对象也不能让程序崩掉。
bool Baud::stopIoThread(QThread *&thread)
{
    if (!thread)
        return true;

    thread->quit();
    const bool stopped = thread->wait(3000);
    if (stopped)
        thread->deleteLater();
    else
        thread->setParent(nullptr);
    thread = nullptr;
    return stopped;
}

// 退出前停掉 CSV 导入/导出线程（原因见 stopIoThread）
void Baud::stopIoThreads()
{
    stopIoThread(m_exportThread);
    m_exporter = nullptr;
    stopIoThread(m_importThread);
    m_importer = nullptr;
}

void Baud::closeEvent(QCloseEvent *event)
{
    m_shuttingDown = true;

    if (m_renderTimer)
        m_renderTimer->stop();
    if (m_uiTimer)
        m_uiTimer->stop();
    if (m_rateTimer)
        m_rateTimer->stop();
    if (m_portTimer)
        m_portTimer->stop();
    if (m_watchdogTimer)
        m_watchdogTimer->stop();

    stopSerialThread();
    stopPortThread();
    stopIoThreads();

    // 解除波形控件对通道配置的引用：Baud 的成员比子控件先析构，
    // 不解除的话 m_scope 析构时 m_channelConfig 可能已经是悬空指针。
    if (m_scope)
        m_scope->setChannelConfig(nullptr);
    event->accept();
}
