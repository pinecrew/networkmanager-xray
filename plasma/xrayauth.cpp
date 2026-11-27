/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "xrayauth.h"
#include "ui_xrayauth.h"

#include "xrayconfig.h"

#include <KLocalizedString>

#include <QFontDatabase>

#include "nm-service-defines.h"

XrayAuthWidget::XrayAuthWidget(const NetworkManager::VpnSetting::Ptr &setting, const QStringList &hints, QWidget *parent)
    : SettingWidget(setting, hints, parent)
    , m_ui(std::make_unique<Ui::XrayAuth>())
{
    m_ui->setupUi(this);
    m_ui->help->setText(xi18nc("@info", "Paste a <icode>vless://</icode> or <icode>trojan://</icode> link, or an Xray client config in JSON."));
    m_ui->config->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_ui->config->setPlaceholderText(QStringLiteral("vless://UUID@HOST:PORT?security=reality&pbk=…&sni=…#Name"));

    connect(m_ui->config, &QPlainTextEdit::textChanged, this, [this] {
        convert();
        slotWidgetChanged();
    });
    watchChangedSetting();
    // watchChangedSetting() skips QPlainTextEdit
    connect(m_ui->config, &QPlainTextEdit::textChanged, this, &SettingWidget::settingChanged);

    KAcceleratorManager::manage(this);

    if (setting && !setting->isNull()) {
        loadSecrets(setting);
    }
    convert();
}

XrayAuthWidget::~XrayAuthWidget() = default;

void XrayAuthWidget::loadSecrets(const NetworkManager::Setting::Ptr &setting)
{
    const auto vpn = setting.staticCast<NetworkManager::VpnSetting>();
    if (!vpn) {
        return;
    }
    const QString json = vpn->secrets().value(QStringLiteral(NM_XRAY_KEY_CONFIG_JSON));
    if (!json.isEmpty()) {
        // show stored configs readably; links typed by the user are left as they are
        m_ui->config->setPlainText(XrayConfig::pretty(json));
    }
}

void XrayAuthWidget::convert()
{
    const QString text = m_ui->config->toPlainText().trimmed();
    if (text.isEmpty()) {
        m_json.clear();
        XrayConfig::setStatus(m_ui->status, i18nc("@info", "A configuration is required to connect."), KColorScheme::InactiveText);
        return;
    }
    const XrayConfig::Check c = XrayConfig::check(text);
    m_json = c.json;
    if (c.json.isEmpty()) {
        XrayConfig::setStatus(m_ui->status, c.error, KColorScheme::NegativeText);
    } else {
        XrayConfig::setStatus(m_ui->status, i18nc("@info config is usable; %1 is its summary", "✓ %1", c.summary), KColorScheme::PositiveText);
    }
}

QVariantMap XrayAuthWidget::setting() const
{
    NMStringMap secrets;
    if (!m_json.isEmpty()) {
        secrets.insert(QStringLiteral(NM_XRAY_KEY_CONFIG_JSON), m_json);
    }
    QVariantMap map;
    map.insert(QStringLiteral("secrets"), QVariant::fromValue<NMStringMap>(secrets));
    return map;
}

bool XrayAuthWidget::isValid() const
{
    return !m_json.isEmpty();
}

#include "moc_xrayauth.cpp"
