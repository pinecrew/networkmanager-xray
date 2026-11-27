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
class XrayWidget;
}

/* The connection editor page. The user imports a share link or an Xray JSON
 * config; it is converted with the same code as `nmcli connection import` and
 * stored as vpn.secrets.config-json. The page shows a readable overview and
 * edits the text in an XrayConfigDialog. */
class XraySettingWidget : public SettingWidget
{
    Q_OBJECT
public:
    explicit XraySettingWidget(const NetworkManager::VpnSetting::Ptr &setting, QWidget *parent = nullptr);
    ~XraySettingWidget() override;

    void loadConfig(const NetworkManager::Setting::Ptr &setting) override;
    void loadSecrets(const NetworkManager::Setting::Ptr &setting) override;
    QVariantMap setting() const override;
    bool isValid() const override;

private:
    void updateOverview();
    void openConfigDialog();
    void updateSplitEnabled();

    void openSiteDialog();
    void openAppDialog();
    void addSite(const QString &entry);
    void addApp(const QString &id);
    QStringList sites() const;
    QStringList apps() const;

    std::unique_ptr<Ui::XrayWidget> m_ui;
    NetworkManager::VpnSetting::Ptr m_setting;

    QString m_json; // converted config, empty if invalid
    QString m_server; // host:port
    QStringList m_geosite; // loaded on first use
    QStringList m_geoip;
};
