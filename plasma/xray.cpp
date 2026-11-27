/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "xray.h"

#include "plasma_nm_xray.h"
#include "xrayauth.h"
#include "xraywidget.h"

#include <KLocalizedString>
#include <KPluginFactory>

#include "xray-import.h"

K_PLUGIN_CLASS_WITH_JSON(XrayUiPlugin, "plasmanetworkmanagement_xrayui.json")

XrayUiPlugin::XrayUiPlugin(QObject *parent, const QVariantList &)
    : VpnUiPlugin(parent)
{
}

XrayUiPlugin::~XrayUiPlugin() = default;

SettingWidget *XrayUiPlugin::widget(const NetworkManager::VpnSetting::Ptr &setting, QWidget *parent)
{
    return new XraySettingWidget(setting, parent);
}

SettingWidget *XrayUiPlugin::askUser(const NetworkManager::VpnSetting::Ptr &setting, const QStringList &hints, QWidget *parent)
{
    // Only reached when a connection has no config at all.
    return new XrayAuthWidget(setting, hints, parent);
}

QString XrayUiPlugin::suggestedFileName(const NetworkManager::ConnectionSettings::Ptr &connection) const
{
    return connection->id().simplified().replace(QLatin1Char(' '), QLatin1Char('_')) + QStringLiteral(".json");
}

QStringList XrayUiPlugin::supportedFileExtensions() const
{
    return {QStringLiteral("*.vless"), QStringLiteral("*.trojan"), QStringLiteral("*.json"), QStringLiteral("*.txt")};
}

VpnUiPlugin::ImportResult XrayUiPlugin::importConnectionSettings(const QString &fileName)
{
    GError *error = nullptr;
    NMConnection *connection = xray_import_file(fileName.toUtf8().constData(), &error);

    if (!connection) {
        const QString message = QString::fromUtf8(error->message);
        g_error_free(error);
        qCWarning(PLASMA_NM_XRAY_LOG) << "Could not import" << fileName << ":" << message;
        return ImportResult::fail(i18nc("@info", "Could not import %1: %2", fileName, message));
    }
    return ImportResult::pass(connection);
}

#include "moc_xray.cpp"
#include "xray.moc"
