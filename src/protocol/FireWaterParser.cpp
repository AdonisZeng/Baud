// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "FireWaterParser.h"

#include <QString>

#include <cmath>

namespace {
constexpr int kLineLimit = 4 * 1024;
} // namespace

void FireWaterParser::reset()
{
    m_buffer.clear();
}

FrameBatch FireWaterParser::feed(const QByteArray &bytes)
{
    FrameBatch frames;
    m_buffer.append(bytes);

    while (true) {
        const int newlineIndex = m_buffer.indexOf('\n');
        if (newlineIndex < 0) {
            // 长时间没有换行，视为无效数据，避免缓冲无限增长
            if (m_buffer.size() > kLineLimit)
                m_buffer.clear();
            break;
        }

        QByteArray line = m_buffer.left(newlineIndex);
        m_buffer.remove(0, newlineIndex + 1);

        if (line.endsWith('\r'))
            line.chop(1);
        line = line.trimmed();

        if (line.isEmpty())
            continue;
        if (line.size() > kLineLimit)
            continue;

        // VOFA+ 的 FireWater 允许在数据前加一个可选的“通道组名 + 冒号”前缀：
        //   "channels: 1.386578,0.977929\n"   或直接 "1.386578,0.977929\n"
        // 前缀与冒号可以为空。官方示例就是带前缀的写法，此前不识别前缀，
        // 设备照官方示例发 "channels: 1,2,3" 时整行解析失败、波形完全不显示。
        // 冒号前必须是纯文本组名：数字里不会出现 ':'，但**逗号是数据分隔符**，
        // 所以“冒号前含逗号”说明这一行不是组名+数据，而是畸形数据（如 1,2:3）。
        // 这种情况不切前缀，整行按原样解析 → 数值字段非法 → 整行丢弃，
        // 与“非法行整行丢弃”的既有约定一致；否则会把 1,2:3 悄悄改判成一个
        // 1 通道的帧，在通道数尚未锁定的启动阶段干扰校准。
        // "image:" 是 VOFA+ 用来传图片的保留前缀，这里不解析，整行丢弃。
        // 用 UTF-8 解码：组名可以是中文，虽然前缀最终被丢弃，但注释与实现要一致。
        QString text = QString::fromUtf8(line);
        const int colon = text.indexOf(QLatin1Char(':'));
        if (colon >= 0 && !text.left(colon).contains(QLatin1Char(','))) {
            const QString prefix = text.left(colon).trimmed();
            if (prefix.compare(QLatin1String("image"), Qt::CaseInsensitive) == 0)
                continue;
            text = text.mid(colon + 1);
        }
        text = text.trimmed();
        if (text.isEmpty())
            continue;

        const QStringList parts = text.split(QLatin1Char(','));
        Frame frame;
        frame.values.reserve(parts.size());

        bool valid = true;
        for (const QString &part : parts) {
            bool ok = false;
            const double value = part.trimmed().toDouble(&ok);
            // toDouble 会把 nan / inf 视为合法数字，它们不能进入绘图数据
            if (!ok || !std::isfinite(value)) {
                valid = false;
                break;
            }
            frame.values.append(value);
        }

        if (valid && !frame.values.isEmpty())
            frames.append(std::move(frame));
    }

    return frames;
}
