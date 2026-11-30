// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "PortEnumerator.h"

#include <QSerialPortInfo>

void PortEnumerator::enumerate()
{
    PortEntryList ports;
    const QList<QSerialPortInfo> available = QSerialPortInfo::availablePorts();
    ports.reserve(available.size());
    for (const QSerialPortInfo &info : available) {
        PortEntry entry;
        entry.portName = info.portName();
        entry.description = info.description().trimmed();
        ports.append(entry);
    }

    emit enumerated(ports);
}
