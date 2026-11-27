/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "settingwidget.h"

#include <NetworkManagerQt/VpnSetting>

#include <memory>

namespace Ui
{
class XrayAuth;
}

/* The "secrets needed" dialog: only shown for a connection that has no config
 * at all. The user pastes a share link or an Xray JSON config, which is
 * converted as `nmcli connection import` does and returned as
 * vpn.secrets.config-json. */
class XrayAuthWidget : public SettingWidget
{
    Q_OBJECT
public:
    explicit XrayAuthWidget(const NetworkManager::VpnSetting::Ptr &setting, const QStringList &hints, QWidget *parent = nullptr);
    ~XrayAuthWidget() override;

    void loadSecrets(const NetworkManager::Setting::Ptr &setting) override;
    QVariantMap setting() const override;
    bool isValid() const override;

private:
    void convert();

    std::unique_ptr<Ui::XrayAuth> m_ui;
    QString m_json; // converted config, empty if invalid
};
