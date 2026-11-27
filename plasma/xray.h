/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "vpnuiplugin.h"

#include <QVariant>

class Q_DECL_EXPORT XrayUiPlugin : public VpnUiPlugin
{
    Q_OBJECT
public:
    explicit XrayUiPlugin(QObject *parent = nullptr, const QVariantList & = QVariantList());
    ~XrayUiPlugin() override;

    SettingWidget *widget(const NetworkManager::VpnSetting::Ptr &setting, QWidget *parent) override;
    SettingWidget *askUser(const NetworkManager::VpnSetting::Ptr &setting, const QStringList &hints, QWidget *parent) override;
    // pure virtual in VpnUiPlugin; only used for export, which is not implemented
    QString suggestedFileName(const NetworkManager::ConnectionSettings::Ptr &connection) const override;
    QStringList supportedFileExtensions() const override;
    ImportResult importConnectionSettings(const QString &fileName) override;
};
