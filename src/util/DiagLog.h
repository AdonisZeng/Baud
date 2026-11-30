// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

// 轻量诊断日志：这类“偶发卡死”问题没有日志基本无法事后定位。
// 只记录串口生命周期、错误、背压/看门狗事件与线程收尾结果，
// 不记录采样数据本身，文件大小有硬上限（超过就轮转一次）。
//
// 位置：%LOCALAPPDATA%/Baud/logs/baud.log（无 LOCALAPPDATA 时退回临时目录）
// 用法：DiagLog::init() 在 main() 里调一次；其余地方直接 DiagLog::write(...)。

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QString>

namespace DiagLog {

namespace detail {
// 单个日志文件的上限：2 MB，超过就把它改名为 baud.log.1 再重开
constexpr qint64 kMaxFileBytes = 2 * 1024 * 1024;

inline QMutex &mutex()
{
    static QMutex instance;
    return instance;
}

inline QFile &file()
{
    static QFile instance;
    return instance;
}

inline QString filePath()
{
    static const QString path = [] {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (dir.isEmpty())
            dir = QDir::tempPath();
        dir += QStringLiteral("/logs");
        QDir().mkpath(dir);
        return dir + QStringLiteral("/baud.log");
    }();
    return path;
}

// 把当前日志改名为 baud.log.1（旧的 .1 先删掉）。调用方必须已经关闭文件。
inline void rotateLocked()
{
    const QString path = filePath();
    QFile::remove(path + QStringLiteral(".1"));
    QFile::rename(path, path + QStringLiteral(".1"));
}
} // namespace detail

// 打开日志文件；重复调用是安全的
inline void init()
{
    QMutexLocker locker(&detail::mutex());
    QFile &log = detail::file();
    if (log.isOpen())
        return;

    const QString path = detail::filePath();
    // 上次运行留下的日志超限时先轮转（此时文件未打开，Windows 允许改名）
    if (QFileInfo(path).size() > detail::kMaxFileBytes)
        detail::rotateLocked();

    log.setFileName(path);
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;

    log.write("\n==== Baud 启动 ====\n");
    log.flush();
}

// 线程安全地追加一行（自动带时间戳与线程信息）
inline void write(const QString &message)
{
    QMutexLocker locker(&detail::mutex());
    QFile &log = detail::file();
    if (!log.isOpen())
        return;

    const QString line = QStringLiteral("[%1] %2\n")
                             .arg(QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                  message);
    log.write(line.toUtf8());
    log.flush();

    // 运行期也可能把文件写爆：超限就当场轮转一次（关闭 → 改名 → 重开）。
    // 注意必须先 close()：Windows 下文件被本进程打开时无法改名，
    // 不关闭会 rename 失败、日志继续无限增长。
    if (log.size() > detail::kMaxFileBytes) {
        log.close();
        detail::rotateLocked();
        log.setFileName(detail::filePath());
        if (log.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
            log.write("\n==== Baud 日志轮转 ====\n");
        log.flush();
    }
}

// 日志文件路径（目录已创建）；用于“帮助 → 打开日志目录”
inline QString path()
{
    return detail::filePath();
}

} // namespace DiagLog
