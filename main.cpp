// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "Baud.h"
#include "Version.h"
#include "protocol/ProtocolTypes.h"
#include "serial/PortEnumerator.h"
#include "serial/SerialSettings.h"
#include "ui/Theme.h"
#include "util/DiagLog.h"

#include <QApplication>
#include <QIcon>
#include <QMetaType>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Baud"));
    QApplication::setOrganizationName(QStringLiteral("Baud"));
    QApplication::setApplicationVersion(QStringLiteral(BAUD_VERSION_STRING));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/Baud/Baud.ico")));

    // 先开日志：串口生命周期、看门狗与线程收尾都记在这里，
    // 这类偶发卡死没有日志无法事后定位
    DiagLog::init();

    qRegisterMetaType<Frame>("Frame");
    qRegisterMetaType<FrameBatch>("FrameBatch");
    qRegisterMetaType<ProtocolMode>("ProtocolMode");
    qRegisterMetaType<SerialSettings>("SerialSettings");
    qRegisterMetaType<PortEntry>("PortEntry");
    qRegisterMetaType<PortEntryList>("PortEntryList");

    // 主题必须在窗口构造前应用：ScopePlot 创建时就要按当前主题取色
    Theme::apply(app, Theme::loadMode());

    Baud window;
    window.show();
    return app.exec();
}
