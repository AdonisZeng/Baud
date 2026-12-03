// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 AdonisZeng

#include "Settings.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {
const char *kExportDirKey = "io/exportDir";
const char *kLastSaveAsDirKey = "io/lastSaveAsDir";
const char *kLastImportDirKey = "io/lastImportDir";
} // namespace

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("设置"));
    setMinimumWidth(560);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 12);
    layout->setSpacing(10);

    QLabel *title = new QLabel(QStringLiteral("导出文件"), this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);

    QLabel *desc = new QLabel(
        QStringLiteral("“保存”会直接把数据写到这里（文件名自动带时间戳）；"
                       "“另存为”每次手动选择位置，且会记住上一次另存为的目录。"),
        this);
    desc->setWordWrap(true);
    layout->addWidget(desc);

    QHBoxLayout *pathRow = new QHBoxLayout;
    pathRow->setSpacing(8);
    m_exportDirEdit = new QLineEdit(this);
    m_exportDirEdit->setPlaceholderText(QStringLiteral("留空表示使用“文档”目录"));
    m_exportDirEdit->setClearButtonEnabled(true);
    pathRow->addWidget(m_exportDirEdit, 1);
    m_browseButton = new QPushButton(QStringLiteral("浏览…"), this);
    pathRow->addWidget(m_browseButton, 0);
    layout->addLayout(pathRow);

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    layout->addWidget(m_hint);

    layout->addStretch(1);

    QDialogButtonBox *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    // 应用没有加载 Qt 翻译文件，标准按钮默认是英文，这里统一改成中文
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText(QStringLiteral("恢复默认"));
    layout->addWidget(buttons);

    connect(m_browseButton, &QPushButton::clicked, this, &SettingsDialog::browseForExportDir);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::acceptSettings);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked,
            this, &SettingsDialog::restoreDefaults);

    loadValues();
}

QString SettingsDialog::exportDir()
{
    return QSettings().value(QLatin1String(kExportDirKey)).toString().trimmed();
}

void SettingsDialog::setExportDir(const QString &dir)
{
    QSettings settings;
    if (dir.trimmed().isEmpty())
        settings.remove(QLatin1String(kExportDirKey));
    else
        settings.setValue(QLatin1String(kExportDirKey), QDir::toNativeSeparators(dir.trimmed()));
}

QString SettingsDialog::lastSaveAsDir()
{
    return QSettings().value(QLatin1String(kLastSaveAsDirKey)).toString().trimmed();
}

void SettingsDialog::setLastSaveAsDir(const QString &dir)
{
    QSettings settings;
    if (dir.trimmed().isEmpty())
        settings.remove(QLatin1String(kLastSaveAsDirKey));
    else
        settings.setValue(QLatin1String(kLastSaveAsDirKey), QDir::toNativeSeparators(dir.trimmed()));
}

QString SettingsDialog::lastImportDir()
{
    return QSettings().value(QLatin1String(kLastImportDirKey)).toString().trimmed();
}

void SettingsDialog::setLastImportDir(const QString &dir)
{
    QSettings settings;
    if (dir.trimmed().isEmpty())
        settings.remove(QLatin1String(kLastImportDirKey));
    else
        settings.setValue(QLatin1String(kLastImportDirKey), QDir::toNativeSeparators(dir.trimmed()));
}

// “保存”实际使用的目录：先看设置，再看上次另存为的目录，最后退到文档目录。
// 三者都没有时返回空字符串，由调用方退到当前工作目录。
QString SettingsDialog::effectiveExportDir()
{
    const QString configured = exportDir();
    if (!configured.isEmpty() && QDir(configured).exists())
        return configured;

    const QString lastSaveAs = lastSaveAsDir();
    if (!lastSaveAs.isEmpty() && QDir(lastSaveAs).exists())
        return lastSaveAs;

    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

void SettingsDialog::loadValues()
{
    m_exportDirEdit->setText(exportDir());
    const QString effective = effectiveExportDir();
    m_hint->setText(
        effective.isEmpty()
            ? QStringLiteral("当前保存目录：未设置（将使用程序当前目录）")
            : QStringLiteral("当前保存目录：%1").arg(QDir::toNativeSeparators(effective)));
}

void SettingsDialog::browseForExportDir()
{
    const QString start = m_exportDirEdit->text().trimmed().isEmpty()
                              ? effectiveExportDir()
                              : m_exportDirEdit->text().trimmed();
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择导出文件的默认保存路径"), start);
    if (dir.isEmpty())
        return;

    m_exportDirEdit->setText(QDir::toNativeSeparators(dir));
    m_hint->setText(QStringLiteral("当前保存目录：%1").arg(QDir::toNativeSeparators(dir)));
}

void SettingsDialog::restoreDefaults()
{
    m_exportDirEdit->clear();
    m_hint->setText(QStringLiteral("当前保存目录：未设置（将使用“文档”目录）"));
}

void SettingsDialog::acceptSettings()
{
    const QString dir = m_exportDirEdit->text().trimmed();
    // 用户手填了一个不存在的目录：先建出来，避免“保存”时静默失败
    if (!dir.isEmpty() && !QDir(dir).exists()) {
        if (!QDir().mkpath(dir)) {
            m_hint->setText(QStringLiteral("目录不可用，无法创建：%1")
                                .arg(QDir::toNativeSeparators(dir)));
            return;
        }
    }

    setExportDir(dir);
    accept();
}
