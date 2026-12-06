// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "DataImporter.h"

#include "model/ChannelStore.h"

#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
// 每批送回的帧数，兼顾内存占用与信号频率
constexpr int kBatchFrames = 4096;

// 解析单元格数值。QString::toDouble 对 "nan"/"inf" 的解析依赖 Qt 的区域设置实现，
// 这里显式兜底，保证自家导出的 nan / inf / -inf 能原样读回（否则往返会静默丢行）。
bool parseCell(const QString &text, double &value)
{
    const QString trimmed = text.trimmed();
    bool ok = false;
    value = trimmed.toDouble(&ok);
    if (ok)
        return true;

    const QString lower = trimmed.toLower();
    if (lower == QLatin1String("nan") || lower == QLatin1String("+nan")
        || lower == QLatin1String("-nan")) {
        value = std::numeric_limits<double>::quiet_NaN();
        return true;
    }
    if (lower == QLatin1String("inf") || lower == QLatin1String("+inf")
        || lower == QLatin1String("infinity") || lower == QLatin1String("+infinity")) {
        value = std::numeric_limits<double>::infinity();
        return true;
    }
    if (lower == QLatin1String("-inf") || lower == QLatin1String("-infinity")) {
        value = -std::numeric_limits<double>::infinity();
        return true;
    }
    return false;
}

// Markdown 表格行是不是表头分隔行（| ---: | ---: |）
bool isTableSeparator(const QString &line)
{
    bool sawDash = false;
    for (const QChar ch : line) {
        if (ch == QLatin1Char('-')) {
            sawDash = true;
        } else if (ch != QLatin1Char('|') && ch != QLatin1Char(':')
                   && !ch.isSpace()) {
            return false;
        }
    }
    return sawDash;
}

// 把 | a | b | c | 拆成 ["a","b","c"]；容忍首尾没有竖线、空单元格与多余空格
QStringList splitTableRow(const QString &line)
{
    QString text = line.trimmed();
    if (text.startsWith(QLatin1Char('|')))
        text.remove(0, 1);
    if (text.endsWith(QLatin1Char('|')))
        text.chop(1);

    QStringList cells = text.split(QLatin1Char('|'));
    for (QString &cell : cells)
        cell = cell.trimmed();
    return cells;
}

// 去掉行内代码标记与反引号：元数据里写了 `time_s` 这类内容，表头不带
QString stripDecorations(const QString &text)
{
    QString result = text.trimmed();
    result.remove(QLatin1Char('`'));
    result.remove(QLatin1Char('*'));
    return result.trimmed();
}
} // namespace

DataImporter::DataImporter(QObject *parent)
    : QObject(parent)
{
}

// 按文件内容识别格式：先找表头行，再看第一列是不是 t_start_s。
// 不用扩展名判断：用户另存为时可能改名，而内容是我们自己写的，足够可靠。
DataImporter::Format DataImporter::detectFormat(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return Format::Auto;

    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);

    for (int scanned = 0; scanned < 200 && !stream.atEnd(); ++scanned) {
        QString line = stream.readLine();
        if (line.startsWith(QChar(0xFEFF)))
            line.remove(0, 1);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
            continue;

        // 精简 Markdown 的表头第一列是 t_start_s
        if (trimmed.startsWith(QLatin1Char('|'))) {
            const QStringList cells = splitTableRow(trimmed);
            if (!cells.isEmpty()) {
                const QString first = stripDecorations(cells.first());
                if (first.startsWith(QLatin1String("t_start_s"), Qt::CaseInsensitive))
                    return Format::CompactMarkdown;
                // 与下面 CSV 分支保持一致：表头比较不区分大小写，
                // 否则 | Time_s | 开头的文件从“导入 → CSV”入口进来会识别失败。
                if (first.startsWith(QLatin1String("time_s"), Qt::CaseInsensitive))
                    return Format::Markdown;
            }
            continue;
        }

        // 普通 CSV 表头：time_s,ch0,…
        // 不能只看“含英文逗号”：Markdown 的正文行里也可能出现逗号，
        // 误判成 CSV 后整份文件都会解析失败（表头第一列不是 time_s）。
        if (trimmed.startsWith(QLatin1String("time_s"), Qt::CaseInsensitive)
            && trimmed.contains(QLatin1Char(','))) {
            return Format::Csv;
        }
    }
    return Format::Auto;
}

namespace {

// 时间戳严格递增的兜底：重复时用 nextafter 推进，
// 因为 Unix 秒级大时间戳下 lastTime + 1e-9 等于没加。
bool ensureStrictlyIncreasing(double &time, double lastTime, bool hasLastTime)
{
    if (!hasLastTime || time > lastTime)
        return true;
    double candidate = lastTime + 1e-9;
    if (candidate <= lastTime)
        candidate = std::nextafter(lastTime, std::numeric_limits<double>::infinity());
    if (!std::isfinite(candidate))
        return false;
    time = candidate;
    return true;
}

} // namespace

void DataImporter::importFile(const QString &path, int format)
{
    m_path = path;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        emit imported(false, QStringLiteral("无法打开文件：%1").arg(path), 0, 0);
        return;
    }

    // 格式以文件内容为准：导入菜单里的三个入口只是“提示”，用户选错入口
    // （例如把导出的 .md 用“CSV”打开）时不应该直接失败。
    // 先按内容识别，识别不出来才退回入口传进来的格式，最后兜底 CSV。
    const Format requested = static_cast<Format>(format);
    Format resolved = detectFormat(path);
    if (resolved == Format::Auto)
        resolved = requested;
    if (resolved == Format::Auto)
        resolved = Format::Csv;

    const bool markdown = resolved != Format::Csv;
    const bool compact = resolved == Format::CompactMarkdown;
    const QString formatName = compact ? QStringLiteral("精简 Markdown")
                                       : (markdown ? QStringLiteral("Markdown")
                                                   : QStringLiteral("CSV"));

    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);

    // 文件总字节数，用于估算进度
    const qint64 totalBytes = file.size();
    int lastPercent = -1;
    const auto reportProgress = [&]() {
        if (totalBytes <= 0)
            return;
        // QTextStream::pos() 是流内的字符位置，与字节数不完全一致（中文注释会偏小），
        // 只用于展示进度，不影响解析结果。
        const int percent = qBound(0, static_cast<int>(stream.pos() * 100 / totalBytes), 99);
        if (percent != lastPercent) {
            lastPercent = percent;
            emit progressChanged(percent);
        }
    };

    // 时间列数量：CSV / 逐点 Markdown 是 1 列（time_s），精简 Markdown 是 2 列
    const int timeColumns = compact ? 2 : 1;
    int expectedColumns = 0;   // 表头总列数（含时间列）
    int channelCount = 0;
    bool headerFound = false;

    FrameBatch batch;
    batch.reserve(kBatchFrames);
    qint64 rowCount = 0;
    double lastTime = 0.0;
    bool hasLastTime = false;

    while (!stream.atEnd()) {
        QString line = stream.readLine();
        // 去掉 UTF-8 BOM：Excel 另存为“UTF-8 CSV”会带 BOM，
        // 不剥离的话首行不会被识别为注释行，会被误当成表头。
        if (line.startsWith(QChar(0xFEFF)))
            line.remove(0, 1);

        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty())
            continue;
        // 元数据注释行（CSV 的 # 注释、Markdown 末尾的 <!-- ... -->）
        if (trimmed.startsWith(QLatin1Char('#')) || trimmed.startsWith(QStringLiteral("<!--")))
            continue;

        QStringList cells;
        if (markdown) {
            if (!trimmed.startsWith(QLatin1Char('|')))
                continue;   // Markdown 标题、列表等非表格内容
            if (isTableSeparator(trimmed))
                continue;   // | ---: | ---: |
            cells = splitTableRow(trimmed);
            if (!cells.isEmpty())
                cells[0] = stripDecorations(cells.first());
            if (cells.size() > 1)
                cells[1] = stripDecorations(cells.at(1));
        } else {
            cells = trimmed.split(QLatin1Char(','));
        }

        if (!headerFound) {
            if (cells.size() < timeColumns + 1)
                continue;

            // 表头第一列必须是时间列；不是的话说明还没走到表头
            const QString first = cells.first().trimmed();
            if (!(first.startsWith(QLatin1String("time_s"), Qt::CaseInsensitive)
                  || first.startsWith(QLatin1String("t_start_s"), Qt::CaseInsensitive)))
                continue;

            expectedColumns = cells.size();
            channelCount = expectedColumns - timeColumns;
            // 通道数上限与 ChannelStore 一致：超过上限的帧会被 ChannelStore 整帧丢弃，
            // 那样会出现“导入成功但缓冲区为空”的假象，必须在解析前就拒绝。
            if (channelCount > ChannelStore::kMaxChannels) {
                emit imported(false,
                              QStringLiteral("通道数 %1 超出上限，最多支持 %2 个通道。")
                                  .arg(channelCount)
                                  .arg(ChannelStore::kMaxChannels),
                              0, 0);
                return;
            }
            if (channelCount <= 0) {
                emit imported(false,
                              QStringLiteral("文件格式不正确：表头里没有数据列"), 0, 0);
                return;
            }
            headerFound = true;
            continue;
        }

        if (cells.size() < expectedColumns)
            continue;

        bool ok = false;
        double time = cells.at(0).trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(time))
            continue;

        Frame frame;
        frame.values.reserve(channelCount);

        if (compact) {
            // 精简 Markdown：一行覆盖 [t_start_s, t_end_s] 这一整段，
            // 段内所有通道值保持不变。回放时按“端点各一个采样点”展开即可，
            // 既能还原阶梯形状，又不会把文件撑回原始点数。
            bool endOk = false;
            double endTime = cells.at(1).trimmed().toDouble(&endOk);
            if (!endOk || !std::isfinite(endTime) || endTime < time)
                endTime = time;

            for (int channel = 0; channel < channelCount; ++channel) {
                double value = 0.0;
                if (!parseCell(cells.at(channel + timeColumns), value)) {
                    frame.values.clear();
                    break;
                }
                frame.values.append(value);
            }
            if (frame.values.size() != channelCount)
                continue;

            if (!ensureStrictlyIncreasing(time, lastTime, hasLastTime))
                continue;
            frame.t = time;
            lastTime = time;
            hasLastTime = true;
            batch.append(frame);
            ++rowCount;

            // 区间右端点（与起点相同时不重复添加，避免制造重复时间戳）
            if (endTime > time) {
                if (!ensureStrictlyIncreasing(endTime, lastTime, hasLastTime))
                    endTime = time;
                if (endTime > time) {
                    Frame tail;
                    tail.t = endTime;
                    tail.values = frame.values;
                    lastTime = endTime;
                    batch.append(tail);
                    ++rowCount;
                }
            }
        } else {
            for (int channel = 0; channel < channelCount; ++channel) {
                double value = 0.0;
                if (!parseCell(cells.at(channel + timeColumns), value)) {
                    frame.values.clear();
                    break;
                }
                // 非有限值（nan / inf）保留而不是丢整行：导出端本来就会写出这些值，
                // 整行跳过会让自家导出的文件往返后静默少掉采样点。
                // 绘图、悬停与极值统计本来就跳过非有限值，保留是安全的。
                frame.values.append(value);
            }
            if (frame.values.size() != channelCount)
                continue;

            // 时间戳必须严格递增，否则绘图时 X 坐标会重复
            if (!ensureStrictlyIncreasing(time, lastTime, hasLastTime))
                continue;
            frame.t = time;
            lastTime = time;
            hasLastTime = true;
            batch.append(std::move(frame));
            ++rowCount;
        }

        if (batch.size() >= kBatchFrames) {
            emit framesParsed(batch);
            batch.clear();
            batch.reserve(kBatchFrames);
            reportProgress();
        }
    }

    if (!batch.isEmpty())
        emit framesParsed(batch);

    if (!headerFound) {
        emit imported(false,
                      QStringLiteral("无法识别文件格式：没有找到 %1 的数据表头。")
                          .arg(formatName),
                      0, 0);
        return;
    }

    // 一行有效数据都没有：要么是空文件，要么整份文件都解析失败。
    // 报成功会让用户看到空白波形却以为导入完成，必须当成失败处理。
    if (rowCount == 0) {
        emit imported(false, QStringLiteral("文件中没有可导入的有效数据行。"), 0, channelCount);
        return;
    }

    emit progressChanged(100);
    emit imported(true,
                  QStringLiteral("已导入 %1 行（%2）").arg(rowCount).arg(formatName),
                  rowCount, channelCount);
}
