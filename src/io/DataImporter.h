// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include "protocol/ProtocolTypes.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

// 数据导入器：在独立线程读取 Baud 导出的文件，解析出带时间戳的帧批次，
// 回送到 GUI 线程灌入 ChannelStore。
//
// 支持三种格式（与 DataExporter 的三档导出对应）：
//   CSV              宽表 time_s,ch0,…（带 # 注释元数据）
//   Markdown         逐点表格 | time_s | ch0 | … |
//   精简 Markdown    时间段表格 | t_start_s | t_end_s | ch0 | … |
// 格式按文件内容自动识别，不看扩展名——另存为时用户可能把 .md 改成 .txt，
// 或者直接把导出内容贴进文件里。
class DataImporter : public QObject {
    Q_OBJECT

public:
    enum class Format {
        Auto = 0,
        Csv = 1,
        Markdown = 2,
        CompactMarkdown = 3,
    };

    explicit DataImporter(QObject *parent = nullptr);

    // 按文件内容猜格式（只读文件头，不解析数据）
    static Format detectFormat(const QString &path);

public slots:
    // 开始导入；解析完成后发出 imported()。format=Auto 时自动识别
    void importFile(const QString &path,
                    int format = static_cast<int>(Format::Auto));

signals:
    // 分批送回解析出的帧
    void framesParsed(const FrameBatch &frames);
    void progressChanged(int percent);
    void imported(bool ok, const QString &message, qint64 rowCount, int channelCount);

private:
    QString m_path;
};
