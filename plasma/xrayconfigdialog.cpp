/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "xrayconfigdialog.h"
#include "ui_xrayconfigdialog.h"

#include <KLocalizedString>

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QPushButton>

XrayConfigDialog::XrayConfigDialog(const QString &text, QWidget *parent)
    : QDialog(parent)
    , m_ui(std::make_unique<Ui::XrayConfigDialog>())
{
    m_ui->setupUi(this);
    m_ui->help->setText(xi18nc("@info",
                               "Paste a share link (<icode>vless://</icode> or <icode>trojan://</icode>) "
                               "or an Xray client config in JSON. It replaces the current configuration."));
    m_ui->configText->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_ui->configText->setPlaceholderText(QStringLiteral("vless://UUID@HOST:PORT?security=reality&pbk=…&sni=…#Name"));
    m_ui->configText->setPlainText(text);
    m_ui->buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("ok"));

    connect(m_ui->paste, &QPushButton::clicked, this, [this] {
        const QString clip = QApplication::clipboard()->text().trimmed();
        if (!clip.isEmpty()) {
            m_ui->configText->setPlainText(clip);
        }
        m_ui->configText->setFocus();
    });
    connect(m_ui->copy, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(m_ui->configText->toPlainText());
    });
    connect(m_ui->buttons, &QDialogButtonBox::accepted, this, [this] {
        if (!m_result.json.isEmpty()) {
            accept();
        }
    });
    connect(m_ui->buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_ui->configText, &QPlainTextEdit::textChanged, this, &XrayConfigDialog::recheck);

    recheck();
    m_ui->configText->setFocus();
}

XrayConfigDialog::~XrayConfigDialog() = default;

void XrayConfigDialog::recheck()
{
    const QString text = m_ui->configText->toPlainText().trimmed();
    m_result = text.isEmpty() ? XrayConfig::Check{} : XrayConfig::check(text);
    if (text.isEmpty()) {
        XrayConfig::setStatus(m_ui->configStatus, i18nc("@info", "Enter a link or a config."), KColorScheme::InactiveText);
    } else if (m_result.json.isEmpty()) {
        XrayConfig::setStatus(m_ui->configStatus, m_result.error, KColorScheme::NegativeText);
    } else {
        XrayConfig::setStatus(m_ui->configStatus, i18nc("@info config is usable; %1 is its summary", "✓ %1", m_result.summary), KColorScheme::PositiveText);
    }
    m_ui->buttons->button(QDialogButtonBox::Ok)->setEnabled(!m_result.json.isEmpty());
}

XrayConfig::Check XrayConfigDialog::result() const
{
    return m_result;
}

QString XrayConfigDialog::text() const
{
    return m_ui->configText->toPlainText();
}

#include "moc_xrayconfigdialog.cpp"
