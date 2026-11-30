// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVector>

// 一个可用串口（端口名 + 设备描述）
struct PortEntry {
    QString portName;
    QString description;
};

using PortEntryList = QVector<PortEntry>;

Q_DECLARE_METATYPE(PortEntry)
Q_DECLARE_METATYPE(PortEntryList)

// 在独立线程里枚举串口。
// QSerialPortInfo::availablePorts() 在 Windows 上走 SetupAPI/注册表，
// 设备刚掉线、驱动状态异常时可能阻塞几百毫秒到数秒。
// 直接在 GUI 线程调用会让界面在故障瞬间“卡一下”，甚至看起来像死掉，
// 所以放到专用线程里做，结果通过队列连接回传。
class PortEnumerator : public QObject {
    Q_OBJECT

public slots:
    // 注意：本槽在枚举线程内执行，绝不能碰任何 UI 对象
    void enumerate();

signals:
    void enumerated(const PortEntryList &ports);
};
