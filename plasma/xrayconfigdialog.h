/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "xrayconfig.h"

#include <QDialog>

#include <memory>

namespace Ui
{
class XrayConfigDialog;
}

/* Edits the configuration as text: a share link or an Xray JSON config.
 * The text is checked as it is typed; OK is enabled only for a usable config. */
class XrayConfigDialog : public QDialog
{
    Q_OBJECT
public:
    explicit XrayConfigDialog(const QString &text, QWidget *parent = nullptr);
    ~XrayConfigDialog() override;

    XrayConfig::Check result() const;
    QString text() const;

private:
    void recheck();

    std::unique_ptr<Ui::XrayConfigDialog> m_ui;
    XrayConfig::Check m_result;
};
