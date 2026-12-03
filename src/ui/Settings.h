// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;

// 应用设置（菜单栏右上角“设置…”）。目前只有一项：导出文件的默认保存路径。
// 路径存在 QSettings 的 io/exportDir；为空表示“未设置”，此时“保存”会退回到
// 上次使用的目录（再退回“文档”目录）。
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    // 默认导出目录；未设置时返回空字符串
    static QString exportDir();
    static void setExportDir(const QString &dir);
    // 上次“另存为”用过的目录（与默认导出目录分开记忆）
    static QString lastSaveAsDir();
    static void setLastSaveAsDir(const QString &dir);
    // 上次“导入数据”用过的目录
    static QString lastImportDir();
    static void setLastImportDir(const QString &dir);
    // “保存”实际要用的目录：默认导出目录 → 上次另存为目录 → 文档目录
    static QString effectiveExportDir();

private slots:
    void browseForExportDir();
    void restoreDefaults();
    void acceptSettings();

private:
    void loadValues();

    QLineEdit *m_exportDirEdit = nullptr;
    QPushButton *m_browseButton = nullptr;
    QLabel *m_hint = nullptr;
};
