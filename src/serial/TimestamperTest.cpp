// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng
//
// 帧时间戳、周期估计与数据导出/导入的独立自测（不依赖串口硬件）。
// 用法：scripts\run-selftest.ps1

#include "serial/FrameTimestamper.h"
#include "model/ChannelStore.h"
#include "model/ChannelConfig.h"
#include "io/DataExporter.h"
#include "io/DataImporter.h"
#include "protocol/FireWaterParser.h"
#include "ui/ValueFormat.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>

#include <cmath>
#include <limits>

static int g_failures = 0;
static QFile g_log;

static void check(bool ok, const QString &what)
{
    if (!ok) {
        ++g_failures;
        g_log.write(QStringLiteral("FAIL: %1\n").arg(what).toUtf8());
    } else {
        g_log.write(QStringLiteral("ok  : %1\n").arg(what).toUtf8());
    }
    g_log.flush();
}

static FrameBatch makeFrames(int count)
{
    FrameBatch frames;
    for (int i = 0; i < count; ++i) {
        Frame frame;
        frame.values << i;
        frames.append(frame);
    }
    return frames;
}

// 推进一批：更新时间戳并检查单调性
static void feed(FrameTimestamper &stamper, double now, int count,
                 double &prevLast, bool &monotonic)
{
    FrameBatch frames = makeFrames(count);
    stamper.onChunk(now, count);
    stamper.stamp(frames, now);
    for (const Frame &frame : frames) {
        if (prevLast >= 0.0 && frame.t <= prevLast)
            monotonic = false;
        prevLast = frame.t;
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // 通道配置用 QSettings 持久化：自测改用临时目录里的 INI 文件，
    // 避免写注册表（没有组织名时 QSettings 根本没有可用路径）。
    QCoreApplication::setOrganizationName(QStringLiteral("BaudSelfTest"));
    QCoreApplication::setApplicationName(QStringLiteral("BaudSelfTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::tempPath());

    g_log.setFileName(QDir::tempPath() + "/baud_timestamper_test.txt");
    if (!g_log.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return 1;
    }

    // ---- 0. 单调时钟纳秒 -> 秒换算（曾把毫秒当秒，时间轴放大 1000 倍）----
    {
        check(std::fabs(FrameTimestamper::secondsFromNanoseconds(1'000'000'000) - 1.0) < 1e-12,
              "纳秒换算：1e9 ns == 1 s");
        check(std::fabs(FrameTimestamper::secondsFromNanoseconds(16'000'000) - 0.016) < 1e-12,
              "纳秒换算：16e6 ns == 16 ms");
        check(std::fabs(FrameTimestamper::secondsFromNanoseconds(1'000'000) - 0.001) < 1e-12,
              "纳秒换算：1e6 ns == 1 ms");
    }

    // ---- 0b. 数值显示：定点区间内不要过早切科学计数 ----
    {
        check(ValueFormat::format(1234.5) == QStringLiteral("1234.5"),
              QStringLiteral("数值显示：1234.5 不丢有效位（%1）")
                  .arg(ValueFormat::format(1234.5)));
        check(ValueFormat::format(12345.0) == QStringLiteral("12345"),
              QStringLiteral("数值显示：12345 仍是定点（%1）")
                  .arg(ValueFormat::format(12345.0)));
        check(ValueFormat::format(9999999.0) == QStringLiteral("9999999"),
              QStringLiteral("数值显示：1e7 以下保持定点（%1）")
                  .arg(ValueFormat::format(9999999.0)));
        check(ValueFormat::format(0.000123456) == QStringLiteral("0.000123456"),
              QStringLiteral("数值显示：小数值保留有效位（%1）")
                  .arg(ValueFormat::format(0.000123456)));
        check(ValueFormat::format(1.5e8).contains(QStringLiteral("e+")),
              QStringLiteral("数值显示：超大值才用科学计数（%1）")
                  .arg(ValueFormat::format(1.5e8)));
        check(ValueFormat::format(std::nan("")) == QStringLiteral("--"),
              "数值显示：NaN 显示为 --");
    }

    // ---- 1. 稳态 1 kHz，批大小固定 ----
    {
        FrameTimestamper stamper;
        double now = 0.0;
        double prevLast = -1.0;
        bool monotonic = true;
        for (int batch = 0; batch < 300; ++batch) {
            now += 0.016;
            feed(stamper, now, 16, prevLast, monotonic);
        }
        check(monotonic, "稳态 1 kHz：时间戳严格递增");
        check(std::fabs(stamper.period() - 0.001) < 2e-5,
              QStringLiteral("稳态 1 kHz：周期估计 ~1 ms（实测 %1 ms）")
                  .arg(stamper.period() * 1000.0, 0, 'f', 4));
        check(stamper.jitter() < 5e-5,
              QStringLiteral("稳态 1 kHz：抖动 ~0（实测 %1 us）")
                  .arg(stamper.jitter() * 1e6, 0, 'f', 2));
    }

    // ---- 2. 设备空闲 2 秒后突然来一批（周期不应被高估）----
    {
        FrameTimestamper stamper;
        double now = 0.0;
        double prevLast = -1.0;
        bool monotonic = true;
        for (int batch = 0; batch < 300; ++batch) {
            now += 0.016;
            feed(stamper, now, 16, prevLast, monotonic);
        }
        const double before = stamper.period();
        now += 2.0;                       // 空闲 2 秒
        feed(stamper, now, 16, prevLast, monotonic);
        check(std::fabs(stamper.period() - before) < 2e-5,
              QStringLiteral("空闲 2 秒后突发：周期未被高估（%1 ms）")
                  .arg(stamper.period() * 1000.0, 0, 'f', 4));
        check(monotonic, "空闲 2 秒后突发：时间戳仍严格递增");
    }

    // ---- 3. 变速：1 kHz -> 100 Hz ----
    {
        FrameTimestamper stamper;
        double now = 0.0;
        double prevLast = -1.0;
        bool monotonic = true;
        for (int batch = 0; batch < 300; ++batch) {
            now += 0.016;
            feed(stamper, now, 16, prevLast, monotonic);
        }
        // 改成 100 Hz：每批 2 帧，每 20 ms 一批
        for (int batch = 0; batch < 400; ++batch) {
            now += 0.02;
            feed(stamper, now, 2, prevLast, monotonic);
        }
        check(stamper.period() > 0.007 && stamper.period() < 0.013,
              QStringLiteral("变速到 100 Hz：周期收敛到 ~10 ms（实测 %1 ms）")
                  .arg(stamper.period() * 1000.0, 0, 'f', 3));
        check(monotonic, "变速过程：时间戳始终严格递增");
    }

    // ---- 4. 极端批大小：一次交付 500 帧，周期 0.1 ms ----
    {
        FrameTimestamper stamper;
        double now = 0.0;
        double prevLast = -1.0;
        bool monotonic = true;
        for (int batch = 0; batch < 300; ++batch) {
            now += 0.05;
            feed(stamper, now, 500, prevLast, monotonic);
        }
        check(monotonic, "单批 500 帧：时间戳仍严格递增");
        check(std::fabs(stamper.period() - 0.0001) < 2e-5,
              QStringLiteral("单批 500 帧/50 ms：周期 ~0.1 ms（实测 %1 us）")
                  .arg(stamper.period() * 1e6, 0, 'f', 2));
    }

    // ---- 5. 批大小波动：帧数时多时少，但速率恒定 ----
    {
        FrameTimestamper stamper;
        double now = 0.0;
        double prevLast = -1.0;
        bool monotonic = true;
        const int sizes[] = {1, 7, 32, 3, 16, 5, 28, 9};
        int index = 0;
        for (int batch = 0; batch < 400; ++batch) {
            const int count = sizes[index++ % 8];
            now += count * 0.001;         // 速率恒为 1 kHz
            feed(stamper, now, count, prevLast, monotonic);
        }
        check(monotonic, "批大小波动：时间戳严格递增");
        check(std::fabs(stamper.period() - 0.001) < 2e-5,
              QStringLiteral("批大小波动：周期仍为 ~1 ms（实测 %1 ms）")
                  .arg(stamper.period() * 1000.0, 0, 'f', 4));
    }

    // ---- 6. 时间戳灌入 ChannelStore 后可按时间反查 ----
    {
        FrameTimestamper stamper;
        double now = 0.0;
        double prevLast = -1.0;
        bool monotonic = true;
        ChannelStore store;
        for (int batch = 0; batch < 100; ++batch) {
            now += 0.016;
            FrameBatch frames = makeFrames(16);
            stamper.onChunk(now, frames.size());
            stamper.stamp(frames, now);
            store.appendFrames(frames);
            for (const Frame &frame : frames) {
                if (prevLast >= 0.0 && frame.t <= prevLast)
                    monotonic = false;
                prevLast = frame.t;
            }
        }
        check(store.sampleCount() == 1600, "1600 帧全部入库");
        check(monotonic, "入库过程时间戳严格递增");
        check(store.indexAtTime(0.800) >= 790 && store.indexAtTime(0.800) <= 810,
              "按时间反查索引正确");
        check(store.nearestIndexAtTime(0.8005) >= 799, "最近邻索引查找正确");
        check(std::fabs(store.estimatedPeriod() - stamper.period()) < 1e-4,
              "Store 估计周期与时间戳器一致");
    }

    // ---- 6b. 区间统计：最小 / 最大 / 平均 / 中位数 ----
    {
        ChannelStore store;
        FrameBatch frames;
        // 0..9 共 10 个样本（偶数个，中位数取中间两数的平均）
        for (int i = 0; i < 10; ++i) {
            Frame frame;
            frame.t = 0.001 * (i + 1);
            frame.values = {static_cast<double>(i)};
            frames.append(frame);
        }
        store.appendFrames(frames);

        // 全区间 0..9：min 0 / max 9 / mean 4.5 / median (4+5)/2 = 4.5
        const ChannelStore::RangeStats all = store.rangeStats(0, 0, 9);
        check(all.hasData && all.count == 10, "区间统计：全区间样本数为 10");
        check(all.minValue == 0.0 && all.maxValue == 9.0, "区间统计：极值正确");
        check(std::fabs(all.mean - 4.5) < 1e-12,
              QStringLiteral("区间统计：平均值 = 4.5（实测 %1）").arg(all.mean));
        check(std::fabs(all.median - 4.5) < 1e-12,
              QStringLiteral("区间统计：偶数个样本的中位数取中间两数平均（实测 %1）")
                  .arg(all.median));

        // 子区间 2..6 共 5 个（奇数个）：min 2 / max 6 / mean 4 / median 4
        const ChannelStore::RangeStats sub = store.rangeStats(0, 2, 6);
        check(sub.hasData && sub.count == 5, "区间统计：子区间样本数为 5");
        check(sub.minValue == 2.0 && sub.maxValue == 6.0, "区间统计：子区间极值正确");
        check(std::fabs(sub.mean - 4.0) < 1e-12, "区间统计：子区间平均值 = 4");
        check(std::fabs(sub.median - 4.0) < 1e-12, "区间统计：奇数个样本的中位数取正中");

        // 乱序输入：中位数不能依赖插入顺序
        ChannelStore shuffled;
        FrameBatch unsorted;
        const double values[] = {5.0, 1.0, 4.0, 2.0, 3.0};
        for (int i = 0; i < 5; ++i) {
            Frame frame;
            frame.t = 0.001 * (i + 1);
            frame.values = {values[i]};
            unsorted.append(frame);
        }
        shuffled.appendFrames(unsorted);
        const ChannelStore::RangeStats ordered = shuffled.rangeStats(0, 0, 4);
        check(ordered.minValue == 1.0 && ordered.maxValue == 5.0,
              "区间统计：乱序输入的极值正确");
        check(std::fabs(ordered.median - 3.0) < 1e-12,
              QStringLiteral("区间统计：乱序输入的中位数 = 3（实测 %1）").arg(ordered.median));

        // 非有限值必须跳过，不能污染平均值（nan 会让 mean 变成 nan）
        ChannelStore dirty;
        FrameBatch dirtyFrames;
        for (int i = 0; i < 4; ++i) {
            Frame frame;
            frame.t = 0.001 * (i + 1);
            frame.values = {i == 1 ? std::nan("")
                                   : (i == 2 ? std::numeric_limits<double>::infinity()
                                             : static_cast<double>(i))};
            dirtyFrames.append(frame);
        }
        dirty.appendFrames(dirtyFrames);
        const ChannelStore::RangeStats clean = dirty.rangeStats(0, 0, 3);
        check(clean.hasData && clean.count == 2,
              QStringLiteral("区间统计：跳过 nan/inf 后样本数为 2（实测 %1）").arg(clean.count));
        check(clean.minValue == 0.0 && clean.maxValue == 3.0,
              "区间统计：跳过 nan/inf 后极值只来自有效样本");
        check(std::fabs(clean.mean - 1.5) < 1e-12,
              QStringLiteral("区间统计：nan/inf 不参与平均值（实测 %1）").arg(clean.mean));
        check(std::fabs(clean.median - 1.5) < 1e-12, "区间统计：nan/inf 不参与中位数");

        // 越界与空区间
        const ChannelStore::RangeStats empty = store.rangeStats(0, 8, 3);
        check(!empty.hasData, "区间统计：from > to 时无数据");
        const ChannelStore::RangeStats badChannel = store.rangeStats(5, 0, 9);
        check(!badChannel.hasData, "区间统计：通道号越界时无数据");
        check(store.rangeStats(0, 100, 200).hasData == false,
              "区间统计：完全在缓冲之外时无数据");

        // computeMedian=false（通道表最近 1000 点极值走这条路径）：
        // 极值与平均值照常给出，样本数同样只计有效值
        const ChannelStore::RangeStats light = store.rangeStats(0, 0, 9, false);
        check(light.hasData && light.count == 10 && light.minValue == 0.0
                  && light.maxValue == 9.0 && std::fabs(light.mean - 4.5) < 1e-12,
              "区间统计：跳过中位数时 min/max/mean/count 仍正确");
    }

    // ---- 6b2. 缓冲窗口：按时间裁剪数据（硬上限，超出即丢）----
    {
        ChannelStore store;
        FrameBatch frames;
        for (int i = 0; i < 1000; ++i) {
            Frame frame;
            frame.t = 0.001 * (i + 1);   // 1 kHz，共 1 s
            frame.values = {static_cast<double>(i)};
            frames.append(frame);
        }
        store.appendFrames(frames);
        check(store.sampleCount() == 1000, "缓冲窗口：未设置时全部保留");

        store.setRetentionSeconds(0.1);   // 只留最近 100 ms
        const qint64 first = store.firstStoredIndex();
        const qint64 last = store.sampleCount() - 1;
        check(store.sampleCount() == 1000, "缓冲窗口：总样本计数不回退");
        // 时间戳由浮点累加而来，边界样本可能落在 cutoff 两侧，允许 ±1
        check(first >= 899 && first <= 901,
              QStringLiteral("缓冲窗口：只保留最近 100 个样本（实测 %1）").arg(first));
        check(store.timeAt(last) - store.timeAt(first) <= 0.1 + 1e-6,
              "缓冲窗口：窗口内时间跨度不超过缓冲时长");
        check(std::isnan(store.valueAt(0, 0)), "缓冲窗口：窗口外的旧数据不可再访问");
        check(store.valueAt(0, last) == 999.0, "缓冲窗口：最新数据仍在");

        store.setRetentionSeconds(0.05);
        const qint64 trimmedFirst = store.firstStoredIndex();
        check(trimmedFirst >= 949 && trimmedFirst <= 951,
              QStringLiteral("缓冲窗口：缩短窗口后立即再裁剪（实测 %1）").arg(trimmedFirst));

        store.setRetentionSeconds(0.0);
        check(store.firstStoredIndex() == trimmedFirst,
              "缓冲窗口：取消限制不会恢复已丢弃的数据");

        // 边接收边裁剪：追加新批次时也要把窗口外的旧样本丢掉
        ChannelStore live;
        live.setRetentionSeconds(0.05);
        live.appendFrames(frames.mid(0, 500));
        live.appendFrames(frames.mid(500));
        check(live.firstStoredIndex() >= 949 && live.firstStoredIndex() <= 951,
              QStringLiteral("缓冲窗口：边接收边裁剪（实测 %1）")
                  .arg(live.firstStoredIndex()));
        check(live.valueAt(0, live.sampleCount() - 1) == 999.0,
              "缓冲窗口：边接收边裁剪时最新数据仍在");
    }

    // ---- 6c. 从无限制切回有限制：m_firstIndex 落后时也必须按时间裁剪 ----
    // 典型路径：CSV 导入把 retention 置 0 灌满环形缓冲，用户随后改一次缓冲窗口。
    // 此时 m_firstIndex 仍停在 0，槽位已被新样本覆盖；若直接按时间扫描，
    // 会读到偏新的时间而提前 break，时间裁剪失效、只剩容量上限生效。
    {
        ChannelStore store;
        const int total = static_cast<int>(ChannelStore::kCapacity) + 1000;
        FrameBatch frames;
        frames.reserve(total);
        for (int i = 0; i < total; ++i) {
            Frame frame;
            frame.t = 0.001 * (i + 1);
            frame.values = {static_cast<double>(i)};
            frames.append(frame);
        }

        store.setRetentionSeconds(0.0);   // 模拟 CSV 导入：无时间裁剪
        store.appendFrames(frames);
        check(store.firstStoredIndex() == total - static_cast<int>(ChannelStore::kCapacity),
              "缓冲窗口：无限制时由容量上限决定最早样本");

        store.setRetentionSeconds(0.1);   // 用户改回 100 ms
        const qint64 kept = store.sampleCount() - store.firstStoredIndex();
        check(kept >= 99 && kept <= 101,
              QStringLiteral("缓冲窗口：从无限制切回限制后按时间裁剪（实测保留 %1 个）")
                  .arg(kept));
    }

    // ---- 7. CSV 导出 -> 导入 往返 ----
    {
        const QString path = QDir::tempPath() + "/baud_csv_roundtrip.csv";
        QFile::remove(path);

        const int channelCount = 3;
        const int rowCount = 5;
        QVector<double> times;
        QVector<double> values;
        for (int row = 0; row < rowCount; ++row) {
            times.append(0.001 * (row + 1));
            for (int channel = 0; channel < channelCount; ++channel)
                values.append(row * 10.0 + channel);
        }

        DataExporter exporter;
        bool exportOk = false;
        QObject::connect(&exporter, &DataExporter::finished,
                         [&exportOk](bool ok, const QString &) { exportOk = ok; });
        exporter.open(path, QStringLiteral("# Baud Export v1\n"), channelCount);
        exporter.appendChunk(times, values);
        exporter.close();

        check(exportOk, "CSV 导出成功");
        check(QFile::exists(path), "CSV 文件已生成");

        // 文件内容：注释头 + 列名 + 数据行
        QFile file(path);
        QStringList lines;
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
            file.close();
        }
        check(!lines.isEmpty() && lines.at(0).startsWith(QLatin1Char('#')),
              "CSV 首行是元数据注释");
        check(lines.size() > 1 && lines.at(1).startsWith(QStringLiteral("time_s")),
              "CSV 第二行是列名（time_s 开头）");

        // 导入回来比对
        DataImporter importer;
        FrameBatch imported;
        bool importOk = false;
        qint64 importedRows = 0;
        int importedChannels = 0;
        QObject::connect(&importer, &DataImporter::framesParsed,
                         [&imported](const FrameBatch &batch) { imported += batch; });
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &, qint64 rows, int channels) {
                             importOk = ok;
                             importedRows = rows;
                             importedChannels = channels;
                         });
        importer.importFile(path);

        check(importOk, "CSV 导入成功");
        check(importedRows == rowCount,
              QStringLiteral("往返行数一致（导出 %1 / 导入 %2）").arg(rowCount).arg(importedRows));
        check(importedChannels == channelCount,
              QStringLiteral("往返通道数一致（导出 %1 / 导入 %2）")
                  .arg(channelCount).arg(importedChannels));
        check(imported.size() == rowCount, "往返帧数一致");

        bool valuesMatch = imported.size() == rowCount;
        for (int row = 0; row < imported.size() && valuesMatch; ++row) {
            if (std::fabs(imported.at(row).t - times.at(row)) > 1e-6)
                valuesMatch = false;
            for (int channel = 0; channel < channelCount && valuesMatch; ++channel) {
                const double expected = values.at(row * channelCount + channel);
                if (std::fabs(imported.at(row).values.at(channel) - expected) > 1e-6)
                    valuesMatch = false;
            }
        }
        check(valuesMatch, "往返后时间戳与通道值一致");

        QFile::remove(path);
    }

    // ---- 7b. 导出握手：open() 之后必须主动请求第一块数据 ----
    // 真实链路是 needMore -> GUI 线程切片 -> appendChunk；像第 7 节那样直接
    // 调 appendChunk 会掩盖“open 后一块数据都没被请求”的回归（文件只剩表头）。
    {
        const QString path = QDir::tempPath() + "/baud_csv_handshake.csv";
        QFile::remove(path);

        const int channelCount = 2;
        const int rowCount = 3;
        QVector<double> times;
        QVector<double> values;
        for (int row = 0; row < rowCount; ++row) {
            times.append(0.001 * (row + 1));
            for (int channel = 0; channel < channelCount; ++channel)
                values.append(row * 10.0 + channel);
        }

        DataExporter exporter;
        bool exportOk = false;
        bool chunkSent = false;
        int needMoreCount = 0;
        QObject::connect(&exporter, &DataExporter::needMore, [&]() {
            ++needMoreCount;
            if (!chunkSent) {
                chunkSent = true;
                exporter.appendChunk(times, values);
            }
        });
        QObject::connect(&exporter, &DataExporter::finished,
                         [&exportOk](bool ok, const QString &) { exportOk = ok; });

        check(exporter.open(path, QStringLiteral("# Baud Export v1\n"), channelCount),
              "握手用例：open 成功");
        check(needMoreCount >= 1 && chunkSent, "open 后立即请求第一块数据");
        exporter.close();
        check(exportOk, "握手用例：导出完成");

        int dataRows = 0;
        QFile file(path);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QStringList lines =
                QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
            for (const QString &line : lines) {
                if (!line.isEmpty() && !line.startsWith(QLatin1Char('#'))
                    && !line.startsWith(QStringLiteral("time_s")))
                    ++dataRows;
            }
            file.close();
        }
        check(dataRows == rowCount,
              QStringLiteral("握手用例：文件数据行数正确（%1）").arg(dataRows));

        QFile::remove(path);
    }

    // ---- 8. 带 UTF-8 BOM 的 CSV 也能正确导入 ----
    {
        const QString path = QDir::tempPath() + "/baud_csv_bom.csv";
        QFile::remove(path);

        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            const QByteArray content = QByteArray("\xEF\xBB\xBF")   // UTF-8 BOM
                + "# Baud Export v1\n"
                + "time_s,ch0,ch1\n"
                + "0.001,1.5,2.5\n";
            file.write(content);
            file.close();
        }

        DataImporter importer;
        FrameBatch imported;
        bool importOk = false;
        int importedChannels = 0;
        QObject::connect(&importer, &DataImporter::framesParsed,
                         [&imported](const FrameBatch &batch) { imported += batch; });
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &, qint64, int channels) {
                             importOk = ok;
                             importedChannels = channels;
                         });
        importer.importFile(path);

        check(importOk, "带 BOM 的 CSV 导入成功");
        check(importedChannels == 2, "带 BOM 的 CSV 通道数正确");
        check(imported.size() == 1 && std::fabs(imported.first().values.at(0) - 1.5) < 1e-9,
              "带 BOM 的 CSV 数据解析正确");

        QFile::remove(path);
    }

    // ---- 9. Markdown 导出：逐点表格 + ch0 起始列名 ----
    {
        const QString path = QDir::tempPath() + "/baud_export.md";
        QFile::remove(path);

        const int channelCount = 2;
        const int rowCount = 3;
        QVector<double> times;
        QVector<double> values;
        for (int row = 0; row < rowCount; ++row) {
            times.append(0.001 * (row + 1));
            for (int channel = 0; channel < channelCount; ++channel)
                values.append(row + channel * 0.5);
        }

        DataExporter exporter;
        bool exportOk = false;
        QObject::connect(&exporter, &DataExporter::finished,
                         [&exportOk](bool ok, const QString &) { exportOk = ok; });
        check(exporter.open(path, QStringLiteral("# Baud 数据导出\n\n"), channelCount,
                            static_cast<int>(DataExporter::Format::Markdown)),
              "Markdown 导出：open 成功");
        exporter.appendChunk(times, values);
        exporter.close();
        check(exportOk, "Markdown 导出成功");

        QString text;
        QFile file(path);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            text = QString::fromUtf8(file.readAll());
            file.close();
        }
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        const QStringList lines = text.split(QLatin1Char('\n'));

        int dataRows = 0;
        bool hasHeader = false;
        bool hasSeparator = false;
        for (const QString &line : lines) {
            if (line.startsWith(QStringLiteral("| 0.")))
                ++dataRows;
            if (line == QStringLiteral("| time_s | ch0 | ch1 |"))
                hasHeader = true;
            if (line.startsWith(QStringLiteral("| ---:")))
                hasSeparator = true;
        }
        check(dataRows == rowCount,
              QStringLiteral("Markdown 数据行数正确（%1）").arg(dataRows));
        check(hasHeader, "Markdown 表头列名从 ch0 开始");
        check(hasSeparator, "Markdown 表头带对齐分隔行");

        QFile::remove(path);
    }

    // ---- 10. 精简 Markdown：连续相同值合并成时间段（跨块也要合并）----
    {
        const QString path = QDir::tempPath() + "/baud_export_compact.md";
        QFile::remove(path);

        const int channelCount = 2;
        // 三组区间：0.001~0.002 → (1,2)；0.003~0.004 → (1,3)；0.005 → (2,3)
        QVector<double> times = {0.001, 0.002, 0.003, 0.004, 0.005};
        QVector<double> values = {1, 2, 1, 2, 1, 3, 1, 3, 2, 3};

        DataExporter exporter;
        bool exportOk = false;
        QString message;
        QObject::connect(&exporter, &DataExporter::finished,
                         [&](bool ok, const QString &text) { exportOk = ok; message = text; });
        check(exporter.open(path, QStringLiteral("# Baud 数据导出（精简）\n\n"), channelCount,
                            static_cast<int>(DataExporter::Format::CompactMarkdown)),
              "精简 Markdown：open 成功");

        // 故意按两块推送：第 2、3 行跨块且取值相同，必须合并成同一段
        exporter.appendChunk(times.mid(0, 2), values.mid(0, 4));
        exporter.appendChunk(times.mid(2, 3), values.mid(4, 6));
        exporter.close();

        check(exportOk, "精简 Markdown 导出成功");
        check(message.contains(QStringLiteral("3 段")),
              QStringLiteral("精简 Markdown 段数正确（%1）").arg(message));

        QString text;
        QFile file(path);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            text = QString::fromUtf8(file.readAll());
            file.close();
        }
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        const QStringList lines = text.split(QLatin1Char('\n'));

        check(lines.contains(QStringLiteral("| t_start_s | t_end_s | ch0 | ch1 |")),
              "精简 Markdown 表头包含起止时间列");
        check(lines.contains(QStringLiteral("| 0.001 | 0.002 | 1 | 2 |")),
              "精简 Markdown：首段区间合并正确");
        check(lines.contains(QStringLiteral("| 0.003 | 0.004 | 1 | 3 |")),
              "精简 Markdown：跨块相同值合并正确");
        check(lines.contains(QStringLiteral("| 0.005 | 0.005 | 2 | 3 |")),
              "精简 Markdown：单点区间的起止时间相同");

        int dataRows = 0;
        for (const QString &line : lines) {
            if (line.startsWith(QStringLiteral("| 0.")))
                ++dataRows;
        }
        check(dataRows == 3, QStringLiteral("精简 Markdown 数据行数正确（%1）").arg(dataRows));

        QFile::remove(path);
    }

    // ---- 11. 非有限值导出：nan / inf / -inf 必须能区分 ----
    {
        const QString path = QDir::tempPath() + "/baud_export_nonfinite.csv";
        QFile::remove(path);

        QVector<double> times = {0.001, 0.002, 0.003};
        QVector<double> values = {std::numeric_limits<double>::quiet_NaN(),
                                  std::numeric_limits<double>::infinity(),
                                  -std::numeric_limits<double>::infinity()};

        DataExporter exporter;
        check(exporter.open(path, QString(), 1,
                            static_cast<int>(DataExporter::Format::Csv)),
              "非有限值：open 成功");
        exporter.appendChunk(times, values);
        exporter.close();

        QString text;
        QFile file(path);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            text = QString::fromUtf8(file.readAll());
            file.close();
        }
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        const QStringList lines = text.split(QLatin1Char('\n'));

        check(lines.contains(QStringLiteral("0.001,nan")), "CSV 导出：NaN 保持为 nan");
        check(lines.contains(QStringLiteral("0.002,inf")), "CSV 导出：+Inf 写成 inf");
        check(lines.contains(QStringLiteral("0.003,-inf")), "CSV 导出：-Inf 写成 -inf");

        QFile::remove(path);
    }

    // ---- 11b. 导入边界：非有限值 / 超通道数 / 空文件 / 大时间戳 ----
    {
        // 11b-1. 非有限值往返：自家导出的 nan / inf 必须能原样导回来
        const QString path = QDir::tempPath() + "/baud_csv_nonfinite_roundtrip.csv";
        QFile::remove(path);

        const QVector<double> times = {0.001, 0.002, 0.003};
        const QVector<double> values = {std::numeric_limits<double>::quiet_NaN(),
                                        std::numeric_limits<double>::infinity(),
                                        -std::numeric_limits<double>::infinity()};
        DataExporter exporter;
        exporter.open(path, QString(), 1, static_cast<int>(DataExporter::Format::Csv));
        exporter.appendChunk(times, values);
        exporter.close();

        DataImporter importer;
        FrameBatch imported;
        bool importOk = false;
        qint64 importedRows = 0;
        QObject::connect(&importer, &DataImporter::framesParsed,
                         [&imported](const FrameBatch &batch) { imported += batch; });
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &, qint64 rows, int) {
                             importOk = ok;
                             importedRows = rows;
                         });
        importer.importFile(path);

        check(importOk, "非有限值往返：导入成功");
        check(importedRows == 3,
              QStringLiteral("非有限值往返：行数不丢（%1）").arg(importedRows));
        check(imported.size() == 3, "非有限值往返：帧数不丢");
        bool nonFiniteKept = imported.size() == 3;
        if (nonFiniteKept) {
            nonFiniteKept = std::isnan(imported.at(0).values.at(0))
                && std::isinf(imported.at(1).values.at(0)) && imported.at(1).values.at(0) > 0.0
                && std::isinf(imported.at(2).values.at(0)) && imported.at(2).values.at(0) < 0.0;
        }
        check(nonFiniteKept, "非有限值往返：nan / inf / -inf 原样保留");
        QFile::remove(path);
    }

    // 11b-2. 超过 64 通道必须直接失败，不能“导入成功但缓冲区是空的”
    {
        const QString path = QDir::tempPath() + "/baud_csv_too_many_channels.csv";
        QFile::remove(path);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            QStringList header;
            header << QStringLiteral("time_s");
            for (int channel = 0; channel < 65; ++channel)
                header << QStringLiteral("ch%1").arg(channel);
            QByteArray content = header.join(QLatin1Char(',')).toUtf8() + "\n0.001";
            for (int channel = 0; channel < 65; ++channel)
                content += ",1";
            content += "\n";
            file.write(content);
            file.close();
        }

        DataImporter importer;
        bool importOk = true;
        QString message;
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &text, qint64, int) {
                             importOk = ok;
                             message = text;
                         });
        importer.importFile(path);

        check(!importOk, "超通道数：导入被拒绝");
        check(message.contains(QStringLiteral("64")),
              QStringLiteral("超通道数：提示里写明上限（%1）").arg(message));
        QFile::remove(path);
    }

    // 11b-3. 只有表头没有数据行：必须报错，不能报“已导入 0 行”
    {
        const QString path = QDir::tempPath() + "/baud_csv_no_rows.csv";
        QFile::remove(path);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write("time_s,ch0\n");
            file.close();
        }

        DataImporter importer;
        bool importOk = true;
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &, qint64, int) { importOk = ok; });
        importer.importFile(path);

        check(!importOk, "无数据行：导入报失败");
        QFile::remove(path);
    }

    // 11b-4. 大时间戳（Unix 秒）下的重复时间戳必须被修正成严格递增
    {
        const QString path = QDir::tempPath() + "/baud_csv_epoch.csv";
        QFile::remove(path);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            const double base = 1700000000.0;
            QByteArray content = "time_s,ch0\n";
            content += QString::number(base, 'f', 6).toUtf8() + ",1\n";
            content += QString::number(base, 'f', 6).toUtf8() + ",2\n";   // 与上一行重复
            content += QString::number(base + 0.001, 'f', 6).toUtf8() + ",3\n";
            file.write(content);
            file.close();
        }

        DataImporter importer;
        FrameBatch imported;
        bool importOk = false;
        QObject::connect(&importer, &DataImporter::framesParsed,
                         [&imported](const FrameBatch &batch) { imported += batch; });
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &, qint64, int) { importOk = ok; });
        importer.importFile(path);

        check(importOk, "大时间戳：导入成功");
        check(imported.size() == 3, "大时间戳：行数不丢");
        bool strictlyIncreasing = imported.size() == 3;
        for (int i = 1; i < imported.size() && strictlyIncreasing; ++i)
            strictlyIncreasing = imported.at(i).t > imported.at(i - 1).t;
        check(strictlyIncreasing, "大时间戳：重复时间戳被修正成严格递增");
        QFile::remove(path);
    }

    // 11b-5. double 无损往返：FireWater 的 double 不能只保留 10 位有效数字
    {
        const QString path = QDir::tempPath() + "/baud_csv_double_precision.csv";
        QFile::remove(path);

        const QVector<double> times = {0.001, 0.002};
        const QVector<double> values = {3.3, 1.0 / 3.0};
        DataExporter exporter;
        exporter.open(path, QString(), 1, static_cast<int>(DataExporter::Format::Csv));
        exporter.appendChunk(times, values);
        exporter.close();

        DataImporter importer;
        FrameBatch imported;
        QObject::connect(&importer, &DataImporter::framesParsed,
                         [&imported](const FrameBatch &batch) { imported += batch; });
        importer.importFile(path);

        bool exact = imported.size() == 2;
        if (exact) {
            exact = imported.at(0).values.at(0) == 3.3
                && imported.at(1).values.at(0) == 1.0 / 3.0
                && imported.at(0).t == 0.001
                && imported.at(1).t == 0.002;
        }
        check(exact, "double 无损往返：3.3 与 1/3 精确还原");
        QFile::remove(path);
    }

    // ---- 11c. 无损格式化的基本性质 ----
    {
        check(ValueFormat::roundTrip(3.3) == QStringLiteral("3.3"),
              QStringLiteral("无损格式：3.3 不被改写（%1）").arg(ValueFormat::roundTrip(3.3)));
        check(ValueFormat::roundTrip(0.001) == QStringLiteral("0.001"),
              QStringLiteral("无损格式：0.001 不被改写（%1）")
                  .arg(ValueFormat::roundTrip(0.001)));
        check(ValueFormat::roundTrip(1234.5678) == QStringLiteral("1234.5678"),
              QStringLiteral("无损格式：1234.5678 不被截断（%1）")
                  .arg(ValueFormat::roundTrip(1234.5678)));
        bool roundTrips = true;
        const double samples[] = {3.3, 1.0 / 3.0, 1.0 / 7.0, 1234.5678, 1e-9, 1e18, -0.125, 0.0};
        for (double sample : samples) {
            bool ok = false;
            const double parsed = ValueFormat::roundTrip(sample).toDouble(&ok);
            if (!ok || parsed != sample)
                roundTrips = false;
        }
        check(roundTrips, "无损格式：往返后数值完全一致");
    }

    // ---- 12. 通道配置：名称 / 类型 / 码值解码 / 持久化往返 ----
    {
        ChannelConfig config;
        check(config.indexOfType(QStringLiteral("foc.state")) >= 0,
              "通道配置：默认类型 foc.state 存在");
        check(config.indexOfType(QStringLiteral("prot_val.fault")) >= 0,
              "通道配置：默认类型 prot_val.fault 存在");

        config.setChannelName(0, QStringLiteral("速度"));
        check(config.channelName(0) == QStringLiteral("速度"),
              "通道配置：自定义名称生效");
        check(config.channelName(1) == QStringLiteral("CH1"),
              "通道配置：未改名的通道仍是 CH1");
        check(config.channelDisplayName(0) == QStringLiteral("速度")
                  && config.channelDisplayName(1).isEmpty(),
              "通道配置：原始名与回退名区分正确");

        config.setChannelType(0, QStringLiteral("foc.state"));
        check(config.codeName(0, 6.0) == QStringLiteral("RUN"),
              "通道配置：命中码表返回码名 RUN");
        check(config.codeName(0, 7.0).isEmpty(),
              "通道配置：未命中码表返回空");
        check(config.codeName(1, 6.0).isEmpty(),
              "通道配置：未指定类型的通道不做码值解释");

        // 新增自定义类型与码表
        const int typeIndex = config.addType(QStringLiteral("my.state"),
                                              QStringLiteral("自定义状态"));
        check(typeIndex >= 0, "通道配置：新增通道类型成功");
        QVector<ChannelCode> codes;
        codes.append({QStringLiteral("OK"), 0.0});
        codes.append({QStringLiteral("BUSY"), 3.0});
        config.setCodes(typeIndex, codes);
        config.setChannelType(1, QStringLiteral("my.state"));
        check(config.codeName(1, 3.0) == QStringLiteral("BUSY"),
              "通道配置：自定义类型码值解码正确");

        // 删除类型后引用它的通道要回到纯数值
        config.removeType(typeIndex);
        check(config.channelTypeId(1).isEmpty(),
              "通道配置：删除类型后通道引用被清空");

        // 持久化往返
        config.save();
        ChannelConfig loaded;
        loaded.load();
        check(loaded.channelName(0) == QStringLiteral("速度"),
              "通道配置：持久化后名称往返正确");
        check(loaded.codeName(0, 6.0) == QStringLiteral("RUN"),
              "通道配置：持久化后码表往返正确");

        // 改类型 ID：引用该类型的通道必须跟着改，否则会变成悬空引用
        config.setTypeInfo(config.indexOfType(QStringLiteral("foc.state")),
                           QStringLiteral("my.state"), QStringLiteral("我的状态"));
        check(config.channelTypeId(0) == QStringLiteral("my.state"),
              "通道配置：改类型 ID 后通道引用同步更新");
        check(config.codeName(0, 6.0) == QStringLiteral("RUN"),
              "通道配置：改类型 ID 后码值解释仍然有效");

        // 删光所有类型后保存，重新加载仍然是“没有类型”，不能冒出默认类型
        while (config.typeCount() > 0)
            config.removeType(0);
        config.save();
        ChannelConfig emptyLoaded;
        emptyLoaded.load();
        check(emptyLoaded.typeCount() == 0,
              QStringLiteral("通道配置：删光类型后持久化仍为空（实测 %1 个类型）")
                  .arg(emptyLoaded.typeCount()));
        check(emptyLoaded.codeName(0, 6.0).isEmpty(),
              "通道配置：没有类型时不做码值解释");

        // 清理测试写入的设置（自测用独立应用名与临时目录，不会影响正式程序）
        QSettings settings;
        settings.remove(QStringLiteral("channels/config"));
        settings.sync();
        QFile::remove(QDir::tempPath() + "/BaudSelfTest/BaudSelfTest.ini");
    }

    // ---- 12. Markdown / 精简 Markdown 导入（问题 4）----
    // 导出侧写的是 | time_s | ch0 | … | 与 | t_start_s | t_end_s | … |，
    // 导入侧必须按内容识别格式并还原出同样的数据，否则往返会“导入成功但波形空”。
    {
        const int channelCount = 2;
        const int rowCount = 4;
        QVector<double> times;
        QVector<double> values;
        for (int row = 0; row < rowCount; ++row) {
            times.append(0.001 * (row + 1));
            for (int channel = 0; channel < channelCount; ++channel)
                values.append(row * 10.0 + channel);
        }

        const auto exportAndImport = [&](DataExporter::Format format, bool compact,
                                         const QString &path) {
            QFile::remove(path);
            DataExporter exporter;
            bool exportOk = false;
            QObject::connect(&exporter, &DataExporter::finished,
                             [&exportOk](bool ok, const QString &) { exportOk = ok; });
            exporter.open(path, QStringLiteral("# Baud 数据导出\n"), channelCount,
                          static_cast<int>(format));
            exporter.appendChunk(times, values);
            exporter.close();
            check(exportOk, QStringLiteral("%1 导出成功")
                                .arg(compact ? QStringLiteral("精简 Markdown")
                                             : (format == DataExporter::Format::Markdown
                                                    ? QStringLiteral("Markdown")
                                                    : QStringLiteral("CSV"))));

            const DataImporter::Format detected = DataImporter::detectFormat(path);
            check(detected == (compact ? DataImporter::Format::CompactMarkdown
                                       : (format == DataExporter::Format::Markdown
                                              ? DataImporter::Format::Markdown
                                              : DataImporter::Format::Csv)),
                  QStringLiteral("%1：格式按内容识别正确")
                      .arg(compact ? QStringLiteral("精简 Markdown")
                                   : (format == DataExporter::Format::Markdown
                                          ? QStringLiteral("Markdown")
                                          : QStringLiteral("CSV"))));

            DataImporter importer;
            FrameBatch imported;
            bool importOk = false;
            int importedChannels = 0;
            qint64 importedRows = 0;
            QObject::connect(&importer, &DataImporter::framesParsed,
                             [&imported](const FrameBatch &batch) { imported += batch; });
            QObject::connect(&importer, &DataImporter::imported,
                             [&](bool ok, const QString &, qint64 rows, int channels) {
                                 importOk = ok;
                                 importedRows = rows;
                                 importedChannels = channels;
                             });
            importer.importFile(path);

            check(importOk, QStringLiteral("%1：导入成功")
                                .arg(compact ? QStringLiteral("精简 Markdown")
                                             : QStringLiteral("Markdown")));
            check(importedChannels == channelCount,
                  QStringLiteral("%1：通道数正确（%2）")
                      .arg(compact ? QStringLiteral("精简 Markdown")
                                   : QStringLiteral("Markdown"))
                      .arg(importedChannels));
            check(importedRows == qint64(rowCount),
                  QStringLiteral("%1：行数正确（%2）")
                      .arg(compact ? QStringLiteral("精简 Markdown")
                                   : QStringLiteral("Markdown"))
                      .arg(importedRows));

            // 逐点 Markdown 必须与原数据完全一致
            bool valuesMatch = !compact && imported.size() == rowCount;
            for (int row = 0; row < imported.size() && valuesMatch; ++row) {
                if (std::fabs(imported.at(row).t - times.at(row)) > 1e-6)
                    valuesMatch = false;
                for (int channel = 0; channel < channelCount && valuesMatch; ++channel) {
                    if (std::fabs(imported.at(row).values.at(channel)
                                  - values.at(row * channelCount + channel)) > 1e-6)
                        valuesMatch = false;
                }
            }
            if (!compact)
                check(valuesMatch, "Markdown 往返后时间戳与通道值一致");

            // 精简 Markdown：每段展开成“起点 + 终点”两个采样点，值保持不变。
            // 这里的测试数据每个采样都变，所以每段只覆盖一个采样点，
            // 展开后应当与“逐点导入”完全一致。
            if (compact) {
                bool stairOk = imported.size() == rowCount;
                for (int row = 0; row < rowCount && stairOk; ++row) {
                    if (std::fabs(imported.at(row).t - times.at(row)) > 1e-6)
                        stairOk = false;
                    for (int channel = 0; channel < channelCount && stairOk; ++channel) {
                        if (std::fabs(imported.at(row).values.at(channel)
                                      - values.at(row * channelCount + channel)) > 1e-6)
                            stairOk = false;
                    }
                }
                bool monotonic = true;
                for (int i = 1; i < imported.size(); ++i) {
                    if (imported.at(i).t <= imported.at(i - 1).t)
                        monotonic = false;
                }
                check(stairOk, "精简 Markdown：时间段端点还原正确");
                check(monotonic, "精简 Markdown：展开后时间戳严格递增");
            }

            QFile::remove(path);
        };

        exportAndImport(DataExporter::Format::Csv, false,
                        QDir::tempPath() + "/baud_import_roundtrip.csv");
        exportAndImport(DataExporter::Format::Markdown, false,
                        QDir::tempPath() + "/baud_import_roundtrip.md");
        exportAndImport(DataExporter::Format::CompactMarkdown, true,
                        QDir::tempPath() + "/baud_import_roundtrip_compact.md");
    }

    // ---- 13. 重连后时间轴续接（问题 6）----
    // 断开再打开串口时，时间戳必须接着上一次的末尾往后走，
    // 否则新数据会与缓冲里的旧数据时间轴重叠，波形看起来“重来一遍”。
    {
        FrameTimestamper stamper;
        double prevLast = -1.0;
        bool monotonic = true;
        double now = 0.0;
        for (int batch = 0; batch < 50; ++batch) {
            now += 0.016;
            feed(stamper, now, 16, prevLast, monotonic);
        }
        const double sessionEnd = prevLast;
        check(sessionEnd > 0.5,
              QStringLiteral("重连用例：第一段会话末帧时刻 %1 s").arg(sessionEnd, 0, 'f', 3));

        // 模拟“断开再连”：GUI 侧把当前会话最后一帧的时刻作为时间轴起点传下去
        stamper.reset(sessionEnd);
        double reconnectPrev = prevLast;
        now = 0.0;
        for (int batch = 0; batch < 50; ++batch) {
            now += 0.016;
            feed(stamper, now, 16, reconnectPrev, monotonic);
        }
        check(monotonic, "重连用例：跨重连时间戳仍然严格递增");
        check(reconnectPrev > sessionEnd,
              QStringLiteral("重连用例：新数据接在旧数据之后（%1 > %2）")
                  .arg(reconnectPrev, 0, 'f', 3)
                  .arg(sessionEnd, 0, 'f', 3));

        // 清空后再连：起点归零，时间轴从头开始
        stamper.reset();
        double cleared = -1.0;
        bool clearedMonotonic = true;
        now = 0.0;
        for (int batch = 0; batch < 10; ++batch) {
            now += 0.016;
            feed(stamper, now, 16, cleared, clearedMonotonic);
        }
        check(clearedMonotonic && cleared < sessionEnd,
              QStringLiteral("清空用例：时间轴从头开始（末帧 %1 s）").arg(cleared, 0, 'f', 3));
    }

    // ---- 6d. 缓冲窗口的容量上限与时间窗口的关系（问题 1 / 5）----
    // 窗口时长超过“200000 点对应的时长”时，能回看的仍然只有容量内的数据；
    // 这正是波形在超长窗口下被挤到右侧、放大后“看起来消失”的根因。
    // 取 10 kHz：200000 点只有 20 s，而窗口设成 99.999 s，容量先于窗口生效。
    {
        ChannelStore store;
        store.setRetentionSeconds(99.999);   // 窗口远大于容量
        const int channelCount = 1;
        const double period = 0.0001;
        const qint64 total = ChannelStore::kCapacity + 5000;
        for (qint64 i = 0; i < total; ++i) {
            Frame frame;
            frame.t = double(i) * period;
            frame.values << double(i);
            FrameBatch batch;
            batch.append(frame);
            store.appendFrames(batch);
        }

        const qint64 retained = store.sampleCount() - store.firstStoredIndex();
        check(retained == ChannelStore::kCapacity,
              QStringLiteral("超长窗口：回看长度受容量上限约束（%1 / 上限 %2）")
                  .arg(retained)
                  .arg(ChannelStore::kCapacity));

        const double span = store.timeAt(store.sampleCount() - 1)
                            - store.timeAt(store.firstStoredIndex());
        check(span < 99.999 - 1e-6,
              QStringLiteral("超长窗口：实际可回看时长 %1 s 小于设置的 99.999 s")
                  .arg(span, 0, 'f', 3));
        check(std::fabs(span - (ChannelStore::kCapacity - 1) * period) < 0.01,
              QStringLiteral("超长窗口：实际时长 = 容量对应的时长（%1 s）")
                  .arg((ChannelStore::kCapacity - 1) * period, 0, 'f', 3));
    }

    // ---- 14. FireWater 的“通道组名 + 冒号”前缀 ----
    // VOFA+ 官方示例是 "channels: 1.38,0.97\n"，前缀与冒号可以为空。
    // 不识别前缀时，设备照官方写法发送会让整行解析失败、波形完全不显示。
    {
        FireWaterParser parser;
        const FrameBatch withPrefix = parser.feed("channels: 1,2,3\n");
        check(withPrefix.size() == 1, QStringLiteral("FireWater 前缀：带组名的行能解析（%1 帧）")
                                           .arg(withPrefix.size()));
        check(withPrefix.size() == 1 && withPrefix.first().values.size() == 3
                  && withPrefix.first().values.at(0) == 1.0
                  && withPrefix.first().values.at(1) == 2.0
                  && withPrefix.first().values.at(2) == 3.0,
              "FireWater 前缀：组名后面的数值解析正确");

        const FrameBatch plain = parser.feed("4,5\n");
        check(plain.size() == 1 && plain.first().values.size() == 2,
              "FireWater 前缀：没有前缀的普通行仍然正常");

        // 前缀与数据被分批切开：必须等整行到齐再解析
        const FrameBatch splitHead = parser.feed("samp");
        const FrameBatch splitTail = parser.feed("les: 6,7\n");
        check(splitHead.isEmpty() && splitTail.size() == 1
                  && splitTail.first().values.at(1) == 7.0,
              "FireWater 前缀：跨批次切开仍能解析");

        // "image:" 是 VOFA+ 的图片前缀，不是数据帧
        check(parser.feed("image: 1,2\n").isEmpty(), "FireWater 前缀：image 前缀被跳过");

        // 前缀里有中文/空格也不能影响解析
        const FrameBatch spaced = parser.feed("  电机状态 : 8 , 9 \n");
        check(spaced.size() == 1 && spaced.first().values.size() == 2
                  && spaced.first().values.at(0) == 8.0
                  && spaced.first().values.at(1) == 9.0,
              "FireWater 前缀：带空格的中文组名解析正确");

        // 冒号后面没有数据：整行丢弃，不能产生空帧
        check(parser.feed("status:\n").isEmpty(), "FireWater 前缀：只有组名没有数据时丢弃");
    }

    // ---- 15. 导入时按文件内容识别格式，入口选错不该失败 ----
    {
        const QString path = QDir::tempPath() + "/baud_import_hint_mismatch.md";
        QFile::remove(path);

        const int channelCount = 2;
        QVector<double> times = {0.001, 0.002};
        QVector<double> values = {1.0, 2.0, 3.0, 4.0};
        DataExporter exporter;
        exporter.open(path, QStringLiteral("# Baud 数据导出, 带逗号的元数据\n"), channelCount,
                      static_cast<int>(DataExporter::Format::Markdown));
        exporter.appendChunk(times, values);
        exporter.close();

        int importedRows = 0;
        int importedChannels = 0;
        bool importOk = false;
        FrameBatch imported;
        DataImporter importer;
        QObject::connect(&importer, &DataImporter::framesParsed,
                         [&imported](const FrameBatch &batch) { imported += batch; });
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool ok, const QString &, qint64 rows, int channels) {
                             importOk = ok;
                             importedRows = static_cast<int>(rows);
                             importedChannels = channels;
                         });
        // 用户从“导入数据 → CSV”打开一个 Markdown 文件
        importer.importFile(path, static_cast<int>(DataImporter::Format::Csv));

        check(importOk, "格式识别：入口选错（CSV 打开 Markdown）仍按内容成功导入");
        check(importedChannels == channelCount,
              QStringLiteral("格式识别：通道数正确（%1）").arg(importedChannels));
        check(importedRows == 2, QStringLiteral("格式识别：行数正确（%1）").arg(importedRows));

        QFile::remove(path);
    }

    // ---- 16. 时间轴单调性闸门 ----
    // indexAtTime()/nearestIndexAtTime() 直接在时间轴上二分，非单调会让
    // 测量区间、悬停取样与曲线裁剪全部错位。导入文件、跨重连残帧都可能
    // 送入乱序时间戳，ChannelStore 必须自己挡住。
    {
        ChannelStore store;
        const auto push = [&store](double t, double value) {
            Frame frame;
            frame.t = t;
            frame.values << value;
            FrameBatch batch;
            batch.append(frame);
            return store.appendFrames(batch).size();
        };

        check(push(1.0, 10.0) == 1, "时间轴闸门：首帧正常接收");
        check(push(2.0, 20.0) == 1, "时间轴闸门：递增帧正常接收");
        check(push(2.0, 30.0) == 0, "时间轴闸门：重复时间戳被丢弃");
        check(push(1.5, 40.0) == 0, "时间轴闸门：时间倒退被丢弃");
        check(push(std::numeric_limits<double>::quiet_NaN(), 50.0) == 0,
              "时间轴闸门：非有限时间戳被丢弃");
        check(store.sampleCount() == 2,
              QStringLiteral("时间轴闸门：只保留合法帧（%1）").arg(store.sampleCount()));
        check(store.timeAt(1) == 2.0 && store.timeAt(0) == 1.0,
              "时间轴闸门：时间轴仍然严格递增");

        // 清空后可以重新从任意时刻开始（重新导入/新会话）
        store.clear();
        check(push(0.5, 1.0) == 1, "时间轴闸门：清空后重新接收首帧");
    }

    // ---- 17. FireWater 前缀守卫：冒号前含逗号视为畸形数据 ----
    // 只按第一个冒号切会让 "1,2:3" 丢掉前两个数值、悄悄变成一个 1 通道的帧，
    // 通道数还没锁定的启动阶段会因此把校准带偏。畸形行必须整行丢弃。
    {
        FireWaterParser parser;
        check(parser.feed("1,2:3\n").isEmpty(),
              "FireWater 前缀：冒号前含逗号的畸形行整行丢弃");

        const FrameBatch named = parser.feed("ch: 4,5\n");
        check(named.size() == 1 && named.first().values.size() == 2
                  && named.first().values.at(0) == 4.0
                  && named.first().values.at(1) == 5.0,
              "FireWater 前缀：正常组名不受守卫影响");

        // 中文组名按 UTF-8 解码（此前用 fromLatin1 会得到乱码前缀）
        const FrameBatch cjk = parser.feed("状态: 6,7\n");
        check(cjk.size() == 1 && cjk.first().values.at(1) == 7.0,
              "FireWater 前缀：UTF-8 中文组名解析正确");
    }

    // ---- 18. 格式识别不区分大小写 ----
    // | Time_s | 开头的 Markdown 从“导入 → CSV”入口进来时必须按内容识别，
    // 否则会回退成 CSV 解析、整份文件报“没有找到表头”。
    {
        const QString path = QDir::tempPath() + "/baud_detect_case.md";
        QFile::remove(path);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write("| Time_s | ch0 |\n| ---: | ---: |\n| 0.001 | 1 |\n");
            file.close();
        }

        check(DataImporter::detectFormat(path) == DataImporter::Format::Markdown,
              "格式识别：| Time_s | 表头按 Markdown 识别（不区分大小写）");

        int rows = 0;
        bool ok = false;
        DataImporter importer;
        QObject::connect(&importer, &DataImporter::imported,
                         [&](bool importedOk, const QString &, qint64 rowCount, int) {
                             ok = importedOk;
                             rows = static_cast<int>(rowCount);
                         });
        importer.importFile(path, static_cast<int>(DataImporter::Format::Csv));
        check(ok && rows == 1,
              QStringLiteral("格式识别：| Time_s | 用 CSV 入口也能导入（%1 行）").arg(rows));

        QFile::remove(path);
    }

    // ---- 19. 坏时间戳不参与“通道数锁定”计数 ----
    // 被时间轴闸门丢掉的帧若仍计入连续同通道数，启动初期几个坏时间戳
    // 就能把通道数锁死，之后设备换通道数会被“锁定后整帧丢弃”卡成空白。
    {
        ChannelStore store;
        const auto pushN = [&store](double t, int channels) {
            Frame frame;
            frame.t = t;
            for (int i = 0; i < channels; ++i)
                frame.values << (i + 1);
            FrameBatch batch;
            batch.append(frame);
            return store.appendFrames(batch).size();
        };

        check(pushN(1.0, 2) == 1, "通道锁定：首帧建立 2 通道会话");
        store.unlockChannelCount();

        const double nan = std::numeric_limits<double>::quiet_NaN();
        for (int i = 0; i < 4; ++i)
            check(pushN(nan, 2) == 0, "通道锁定：坏时间戳帧被丢弃");

        // 先推入再取通道数：同一条 check 的实参求值顺序不确定，
        // 直接写在实参里会打印出推入之前的旧通道数。
        const int acceptedAfterBad = pushN(2.0, 3);
        check(acceptedAfterBad == 1 && store.channelCount() == 3,
              QStringLiteral("通道锁定：坏帧未参与计数，仍可重校准到 3 通道（%1）")
                  .arg(store.channelCount()));
    }

    g_log.write(QStringLiteral("%1\n")
                    .arg(g_failures == 0 ? QStringLiteral("ALL PASS")
                                        : QStringLiteral("FAILURES"))
                    .toUtf8());
    g_log.flush();
    g_log.close();
    return g_failures == 0 ? 0 : 1;
}
