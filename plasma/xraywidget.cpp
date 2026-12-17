/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "xraywidget.h"
#include "ui_xraywidget.h"

#include "xrayconfig.h"
#include "xrayconfigdialog.h"
#include "xraypickerdialog.h"

#include <KApplicationTrader>
#include <KLocalizedString>
#include <KService>

#include <QAction>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QToolButton>
#include <QUrl>

#include <unistd.h>

#include "nm-service-defines.h"
#include "xray-geodata.h"
#include "xray-split.h"

namespace
{
const QString kSecret = QStringLiteral(NM_XRAY_KEY_CONFIG_JSON);
const QString kSecretFlags = QStringLiteral(NM_XRAY_KEY_CONFIG_JSON "-flags");
const QString kServer = QStringLiteral(NM_XRAY_KEY_SERVER);
const QString kDns = QStringLiteral(NM_XRAY_KEY_DNS);
const QString kSplitMode = QStringLiteral(NM_XRAY_KEY_SPLIT_MODE);
const QString kSplitSites = QStringLiteral(NM_XRAY_KEY_SPLIT_SITES);
const QString kSplitApps = QStringLiteral(NM_XRAY_KEY_SPLIT_APPS);

constexpr int RawRole = Qt::UserRole; // the vpn.data form of a list entry

// stored space-separated in vpn.data
QStringList toList(const QString &s)
{
    return s.split(QRegularExpression(QStringLiteral("[\\s,;]+")), Qt::SkipEmptyParts);
}

/* ---- split tunnelling entries ---- */

QString countryName(const QString &code)
{
    if (code == QLatin1String("private")) {
        return i18nc("@item", "Private and local networks");
    }
    const QLocale::Territory t = QLocale::codeToTerritory(code.toUpper());
    return t == QLocale::AnyTerritory ? QString() : QLocale::territoryToString(t);
}

bool isAddress(const QString &s)
{
    if (s.contains(QLatin1Char('/'))) {
        return QHostAddress::parseSubnet(s).first.protocol() != QAbstractSocket::UnknownNetworkLayerProtocol;
    }
    return !QHostAddress(s).isNull();
}

struct SiteInfo {
    QString value;
    QString kind;
    QString icon;
};

SiteInfo describeSite(const QString &e)
{
    const qsizetype colon = e.indexOf(QLatin1Char(':'));
    const QString prefix = colon > 0 ? e.left(colon) : QString();
    const QString rest = e.mid(colon + 1);
    const QString web = QStringLiteral("internet-web-browser");
    if (prefix == QLatin1String("geosite")) {
        return {rest, i18nc("@item", "Site list"), QStringLiteral("view-list-details")};
    }
    if (prefix == QLatin1String("geoip")) {
        if (rest == QLatin1String("private")) {
            return {rest, countryName(rest), QStringLiteral("network-wired")};
        }
        const QString name = countryName(rest);
        return {rest, name.isEmpty() ? i18nc("@item", "Address list") : i18nc("@item", "Addresses in %1", name), QStringLiteral("flag")};
    }
    if (prefix == QLatin1String("full")) {
        return {rest, i18nc("@item", "Exactly this host"), web};
    }
    if (prefix == QLatin1String("domain")) {
        return {rest, i18nc("@item", "Domain and subdomains"), web};
    }
    if (prefix == QLatin1String("keyword")) {
        return {rest, i18nc("@item", "Host name contains"), web};
    }
    if (prefix == QLatin1String("regexp")) {
        return {rest, i18nc("@item", "Host name matches regular expression"), web};
    }
    if (prefix == QLatin1String("ext")) {
        return {rest, i18nc("@item", "External list file"), QStringLiteral("text-x-generic")};
    }
    if (isAddress(e)) {
        return {e, e.contains(QLatin1Char('/')) ? i18nc("@item", "Network") : i18nc("@item", "IP address"), QStringLiteral("network-wired")};
    }
    return {e, i18nc("@item", "Domain and subdomains"), web};
}

KService::Ptr appService(const QString &id)
{
    KService::Ptr s = KService::serviceByMenuId(id + QStringLiteral(".desktop"));
    if (!s) {
        s = KService::serviceByDesktopName(id);
    }
    return s;
}

QString appId(const KService::Ptr &s)
{
    QString id = s->menuId();
    if (id.endsWith(QLatin1String(".desktop"))) {
        id.chop(8);
    }
    return id;
}

/* "Add…" and "Remove" beside a list; "Remove" and the Delete key remove the selection. */
void setupList(QAbstractItemView *view, QPushButton *add, QPushButton *remove, const std::function<void()> &doAdd, const std::function<void()> &doRemove)
{
    // as in plasma-nm's bridge/team pages and KEditListWidget: labelled
    // buttons in a column to the right of the list
    QObject::connect(add, &QPushButton::clicked, view, doAdd);
    QObject::connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, remove, [view, remove] {
        remove->setEnabled(view->selectionModel()->hasSelection());
    });
    QObject::connect(remove, &QPushButton::clicked, view, doRemove);
    auto del = new QAction(view);
    del->setShortcut(QKeySequence::Delete);
    del->setShortcutContext(Qt::WidgetShortcut);
    view->addAction(del);
    QObject::connect(del, &QAction::triggered, view, doRemove);
}

/* A typed site in the vpn.data form, or empty if it isn't one:
 * "https://www.example.com/x" -> "www.example.com", "10.0.0.0/8", "geosite:youtube". */
QString normalizeSite(QString t)
{
    static const QRegularExpression prefixed(QStringLiteral("^(geosite|geoip|full|domain|keyword|regexp|ext):(.+)$"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (const auto m = prefixed.match(t); m.hasMatch()) {
        return m.captured(1).toLower() + QLatin1Char(':') + m.captured(2);
    }
    if (isAddress(t)) {
        return t;
    }
    if (t.contains(QLatin1String("://"))) {
        t = QUrl(t).host();
    } else {
        t = t.section(QLatin1Char('/'), 0, 0);
    }
    if (t.startsWith(QLatin1String("*."))) {
        t = t.mid(2);
    }
    t = t.toLower();
    static const QRegularExpression host(QStringLiteral("^[a-z0-9_]([a-z0-9_-]*[a-z0-9_])?(\\.[a-z0-9_]([a-z0-9_-]*[a-z0-9_])?)+$"));
    const QByteArray ace = QUrl::toAce(t);
    return !ace.isEmpty() && host.match(QString::fromLatin1(ace)).hasMatch() ? t : QString();
}

PickerEntry siteEntry(const QString &raw, const QString &detail = QString())
{
    const SiteInfo info = describeSite(raw);
    return {raw, info.value, detail.isEmpty() ? info.kind : detail, QIcon::fromTheme(info.icon)};
}

/* Something typed rather than searched for: a domain, an address, a URL, a
 * prefixed entry, or several of those. */
bool looksTyped(const QString &q)
{
    const QStringList tokens = toList(q);
    return tokens.size() > 1 || (tokens.size() == 1 && (tokens[0].contains(QLatin1Char('.')) || tokens[0].contains(QLatin1Char(':')) || isAddress(tokens[0])));
}

QList<PickerGroup> searchSites(const QString &q, const QStringList &geosite, const QStringList &geoip)
{
    QList<PickerGroup> groups;
    if (looksTyped(q)) {
        PickerGroup typed{i18nc("@title:group", "As typed"), {}};
        const QStringList tokens = toList(q);
        for (const QString &t : tokens) {
            const QString raw = normalizeSite(t);
            if (raw.isEmpty()) {
                typed.entries << PickerEntry{QString(), t, i18nc("@item", "not a domain or address"), QIcon::fromTheme(QStringLiteral("dialog-warning"))};
                continue;
            }
            typed.entries << siteEntry(raw);
            if (tokens.size() == 1 && raw == describeSite(raw).value && !isAddress(raw)) {
                typed.entries << siteEntry(QStringLiteral("full:") + raw, i18nc("@item", "Only this host, not its subdomains"));
            }
        }
        groups << typed;
    }

    const QString needle = toList(q).size() == 1 ? q.toLower() : QString();
    if (!q.isEmpty() && needle.isEmpty()) {
        return groups; // several typed entries: nothing to search for
    }

    // site lists: names starting with the text first
    PickerGroup lists{i18nc("@title:group", "Site lists"), {}};
    QList<PickerEntry> later;
    for (const QString &n : geosite) {
        if (needle.isEmpty() || n.startsWith(needle)) {
            lists.entries << siteEntry(QStringLiteral("geosite:") + n);
        } else if (n.contains(needle)) {
            later << siteEntry(QStringLiteral("geosite:") + n);
        }
    }
    lists.entries << later;

    PickerGroup countries{i18nc("@title:group", "Countries"), {}}, other{i18nc("@title:group", "Address lists"), {}};
    for (const QString &code : geoip) {
        const QString name = countryName(code);
        if (!needle.isEmpty() && !code.contains(needle) && !name.contains(needle, Qt::CaseInsensitive)) {
            continue;
        }
        const QString raw = QStringLiteral("geoip:") + code;
        if (name.isEmpty()) {
            other.entries << PickerEntry{raw, code, i18nc("@item", "Address list"), QIcon::fromTheme(QStringLiteral("network-wired"))};
        } else {
            countries.entries << PickerEntry{raw,
                                             name,
                                             code,
                                             QIcon::fromTheme(code == QLatin1String("private") ? QStringLiteral("network-wired") : QStringLiteral("flag"))};
        }
    }
    std::sort(countries.entries.begin(), countries.entries.end(), [&needle](const PickerEntry &a, const PickerEntry &b) {
        // exact code first, then by name
        if ((a.detail == needle) != (b.detail == needle)) {
            return a.detail == needle;
        }
        return QString::localeAwareCompare(a.text, b.text) < 0;
    });
    groups << lists << countries << other;
    return groups;
}

/* Enter or Add with nothing ticked: what was typed, else an exact name, else the only hit. */
QStringList siteFallback(const QString &q, const QList<PickerGroup> &shown)
{
    if (q.isEmpty()) {
        return {};
    }
    if (looksTyped(q)) {
        QStringList out;
        for (const QString &t : toList(q)) {
            const QString raw = normalizeSite(t);
            if (raw.isEmpty()) {
                return {}; // don't add half of it
            }
            out << raw;
        }
        return out;
    }
    // an exact name, or the only match; otherwise the user has to tick
    const QString lower = q.toLower();
    QStringList all;
    for (const PickerGroup &g : shown) {
        for (const PickerEntry &e : g.entries) {
            if (e.raw.isEmpty()) {
                continue;
            }
            if (e.raw.section(QLatin1Char(':'), 1) == lower || e.text.compare(q, Qt::CaseInsensitive) == 0) {
                return {e.raw};
            }
            all << e.raw;
        }
    }
    return all.size() == 1 ? all : QStringList();
}

struct AppChoice {
    QString id;
    KService::Ptr service; // null for a running app without a desktop file
    bool running;
};

QList<AppChoice> appChoices()
{
    const KService::List services = KApplicationTrader::query([](const KService::Ptr &s) {
        return !s->noDisplay() && !s->exec().isEmpty();
    });
    QHash<QString, KService::Ptr> byId;
    for (const KService::Ptr &s : services) {
        byId.insert(appId(s), s);
    }

    QList<AppChoice> out;
    QSet<QString> running;
    const QByteArray dir = QStringLiteral("/sys/fs/cgroup/user.slice/user-%1.slice/user@%1.service/app.slice").arg(getuid()).toUtf8();
    GStrv ids = xray_split_list_running_apps(dir.constData());
    for (GStrv p = ids; p && *p; p++) {
        const QString id = QString::fromUtf8(*p);
        KService::Ptr s = byId.value(id);
        out << AppChoice{id, s ? s : appService(id), true};
        running.insert(id);
    }
    g_strfreev(ids);
    for (const KService::Ptr &s : services) {
        if (!running.contains(appId(s))) {
            out << AppChoice{appId(s), s, false};
        }
    }
    std::sort(out.begin(), out.end(), [](const AppChoice &a, const AppChoice &b) {
        if (a.running != b.running) {
            return a.running;
        }
        return QString::localeAwareCompare(a.service ? a.service->name() : a.id, b.service ? b.service->name() : b.id) < 0;
    });
    return out;
}

QIcon appIcon(const KService::Ptr &s)
{
    return QIcon::fromTheme(s ? s->icon() : QString(), QIcon::fromTheme(QStringLiteral("application-x-executable")));
}

bool validAppId(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    return re.match(s).hasMatch();
}

QList<PickerGroup> searchApps(const QString &q, const QList<AppChoice> &choices)
{
    PickerGroup running{i18nc("@title:group", "Running"), {}}, installed{i18nc("@title:group", "Installed"), {}}, other{i18nc("@title:group", "Other"), {}};
    bool exact = false;
    for (const AppChoice &c : choices) {
        const QString name = c.service ? c.service->name() : c.id;
        if (!q.isEmpty() && !name.contains(q, Qt::CaseInsensitive) && !c.id.contains(q, Qt::CaseInsensitive)
            && !(c.service && c.service->genericName().contains(q, Qt::CaseInsensitive))) {
            continue;
        }
        exact = exact || c.id.compare(q, Qt::CaseInsensitive) == 0;
        (c.running ? running : installed).entries << PickerEntry{c.id, name, c.id, appIcon(c.service)};
    }
    if (!q.isEmpty() && !exact && validAppId(q)) {
        other.entries << PickerEntry{q, q, i18nc("@item", "Use as an application ID"), QIcon::fromTheme(QStringLiteral("application-x-executable"))};
    }
    return {running, installed, other};
}

QStringList appFallback(const QString &q, const QList<PickerGroup> &shown)
{
    if (q.isEmpty()) {
        return {};
    }
    QStringList all;
    for (const PickerGroup &g : shown) {
        for (const PickerEntry &e : g.entries) {
            if (e.raw.compare(q, Qt::CaseInsensitive) == 0 || e.text.compare(q, Qt::CaseInsensitive) == 0) {
                return {e.raw};
            }
            all << e.raw;
        }
    }
    // a typed ID is offered as its own entry, so it matched above
    return all.size() == 1 ? all : QStringList();
}

QStringList loadGeodata(const char *file)
{
    QStringList out;
    char *path = g_build_filename(xray_geodata_dir(nullptr), file, nullptr);
    GStrv names = xray_geodata_list(path);
    g_free(path);
    for (GStrv p = names; p && *p; p++) {
        out << QString::fromUtf8(*p);
    }
    g_strfreev(names);
    return out;
}
}

XraySettingWidget::XraySettingWidget(const NetworkManager::VpnSetting::Ptr &setting, QWidget *parent)
    : SettingWidget(setting, parent)
    , m_ui(std::make_unique<Ui::XrayWidget>())
    , m_setting(setting)
{
    m_ui->setupUi(this);

    connect(m_ui->editConfig, &QPushButton::clicked, this, &XraySettingWidget::openConfigDialog);
    connect(m_ui->importConfig, &QPushButton::clicked, this, &XraySettingWidget::openConfigDialog);

    m_ui->splitMode->addItem(i18nc("@item:inlistbox split tunneling mode", "Off: all traffic uses the VPN"), QStringLiteral("off"));
    m_ui->splitMode->addItem(i18nc("@item:inlistbox split tunneling mode", "Listed sites and apps bypass the VPN"), QStringLiteral("exclude"));
    m_ui->splitMode->addItem(i18nc("@item:inlistbox split tunneling mode", "Only listed sites and apps use the VPN"), QStringLiteral("include"));
    m_ui->sites->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

    setupList(
        m_ui->sites,
        m_ui->siteAdd,
        m_ui->siteRemove,
        [this] {
            openSiteDialog();
        },
        [this] {
            qDeleteAll(m_ui->sites->selectedItems());
        });
    setupList(
        m_ui->apps,
        m_ui->appAdd,
        m_ui->appRemove,
        [this] {
            openAppDialog();
        },
        [this] {
            qDeleteAll(m_ui->apps->selectedItems());
        });

    connect(m_ui->dns, &QLineEdit::textChanged, this, &XraySettingWidget::slotWidgetChanged);
    connect(m_ui->splitMode, &QComboBox::currentIndexChanged, this, [this] {
        updateSplitEnabled();
        slotWidgetChanged();
    });
    for (QAbstractItemModel *model : {m_ui->sites->model(), m_ui->apps->model()}) {
        connect(model, &QAbstractItemModel::rowsInserted, this, &XraySettingWidget::settingChanged);
        connect(model, &QAbstractItemModel::rowsRemoved, this, &XraySettingWidget::settingChanged);
    }

    watchChangedSetting();
    // watchChangedSetting() treats every push button click as a change; the
    // dialogs and lists report their own changes
    const QList<QPushButton *> buttons = findChildren<QPushButton *>();
    for (QPushButton *b : buttons) {
        disconnect(b, &QPushButton::clicked, this, &SettingWidget::settingChanged);
    }

    updateSplitEnabled();
    KAcceleratorManager::manage(this);

    if (m_setting && !m_setting->isNull()) {
        loadConfig(m_setting);
        loadSecrets(m_setting);
    }
    updateOverview();
}

XraySettingWidget::~XraySettingWidget() = default;

void XraySettingWidget::openConfigDialog()
{
    auto dialog = new XrayConfigDialog(m_json.isEmpty() ? QString() : XrayConfig::pretty(m_json), this);
    dialog->setObjectName(QStringLiteral("configDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const XrayConfig::Check c = dialog->result();
        if (c.json.isEmpty() || (c.json == m_json && c.server == m_server)) {
            return;
        }
        m_json = c.json;
        m_server = c.server;
        updateOverview();
        slotWidgetChanged();
        Q_EMIT settingChanged();
    });
    dialog->open();
}

void XraySettingWidget::openSiteDialog()
{
    if (m_geosite.isEmpty()) {
        m_geosite = loadGeodata("geosite.dat");
    }
    if (m_geoip.isEmpty()) {
        m_geoip = loadGeodata("geoip.dat");
    }
    QString hint = i18nc("@info", "Type a domain or web address, or paste several, one per line. Search site lists and countries by name.");
    if (m_geosite.isEmpty() || m_geoip.isEmpty()) {
        hint += QLatin1Char(' ') + i18nc("@info", "Install v2ray-domain-list-community and v2ray-geoip to search site lists and countries.");
    }
    auto dialog = new XrayPickerDialog(
        i18nc("@title:window", "Add Sites"),
        i18nc("@info:placeholder", "Domain, address, site list or country"),
        hint,
        sites(),
        [geosite = m_geosite, geoip = m_geoip](const QString &q) {
            return searchSites(q, geosite, geoip);
        },
        siteFallback,
        this);
    dialog->setObjectName(QStringLiteral("addSitesDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const QStringList selected = dialog->selected();
        for (const QString &raw : selected) {
            addSite(raw);
        }
    });
    dialog->open();
}

void XraySettingWidget::openAppDialog()
{
    auto dialog = new XrayPickerDialog(
        i18nc("@title:window", "Add Applications"),
        i18nc("@info:placeholder", "Search applications, or type an application ID"),
        i18nc("@info", "Running applications are listed first: their IDs are known to match."),
        apps(),
        [choices = appChoices()](const QString &q) {
            return searchApps(q, choices);
        },
        appFallback,
        this);
    dialog->setObjectName(QStringLiteral("addAppsDialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const QStringList selected = dialog->selected();
        for (const QString &id : selected) {
            addApp(id);
        }
    });
    dialog->open();
}

void XraySettingWidget::addSite(const QString &entry)
{
    if (sites().contains(entry)) {
        return;
    }
    const SiteInfo info = describeSite(entry);
    auto item = new QTreeWidgetItem({info.value, info.kind});
    item->setIcon(0, QIcon::fromTheme(info.icon));
    item->setData(0, RawRole, entry);
    item->setToolTip(0, entry);
    item->setToolTip(1, entry);
    m_ui->sites->addTopLevelItem(item);
}

QStringList XraySettingWidget::sites() const
{
    QStringList out;
    for (int i = 0; i < m_ui->sites->topLevelItemCount(); i++) {
        out << m_ui->sites->topLevelItem(i)->data(0, RawRole).toString();
    }
    return out;
}

void XraySettingWidget::addApp(const QString &id)
{
    if (apps().contains(id)) {
        return;
    }
    const KService::Ptr s = appService(id);
    auto item = new QListWidgetItem(appIcon(s), s ? i18nc("@item app name, app ID", "%1 (%2)", s->name(), id) : id);
    item->setData(RawRole, id);
    item->setToolTip(s && !s->comment().isEmpty() ? s->comment() : id);
    m_ui->apps->addItem(item);
}

QStringList XraySettingWidget::apps() const
{
    QStringList out;
    for (int i = 0; i < m_ui->apps->count(); i++) {
        out << m_ui->apps->item(i)->data(RawRole).toString();
    }
    return out;
}

void XraySettingWidget::loadConfig(const NetworkManager::Setting::Ptr &setting)
{
    Q_UNUSED(setting)
    if (!m_setting) {
        return;
    }
    const NMStringMap data = m_setting->data();
    m_ui->dns->setText(data.value(kDns));
    const int idx = m_ui->splitMode->findData(data.value(kSplitMode, QStringLiteral("off")));
    m_ui->splitMode->setCurrentIndex(idx >= 0 ? idx : 0);
    m_ui->sites->clear();
    const QStringList siteList = toList(data.value(kSplitSites));
    for (const QString &s : siteList) {
        addSite(s);
    }
    m_ui->apps->clear();
    const QStringList appList = toList(data.value(kSplitApps));
    for (const QString &a : appList) {
        addApp(a);
    }
    updateSplitEnabled();
}

void XraySettingWidget::updateSplitEnabled()
{
    const bool on = m_ui->splitMode->currentData().toString() != QLatin1String("off");
    m_ui->sitesBox->setEnabled(on);
    m_ui->appsBox->setEnabled(on);
}

void XraySettingWidget::loadSecrets(const NetworkManager::Setting::Ptr &setting)
{
    const auto vpn = setting.staticCast<NetworkManager::VpnSetting>();
    if (!vpn) {
        return;
    }
    const QString json = vpn->secrets().value(kSecret);
    if (json.isEmpty()) {
        return;
    }
    const XrayConfig::Check c = XrayConfig::check(json);
    m_json = c.json;
    m_server = c.server;
    updateOverview();
}

void XraySettingWidget::updateOverview()
{
    QFormLayout *form = m_ui->overviewForm;
    while (form->rowCount() > 0) {
        form->removeRow(0);
    }
    m_ui->overview->setVisible(!m_json.isEmpty());
    m_ui->empty->setVisible(m_json.isEmpty());
    if (m_json.isEmpty()) {
        return;
    }

    const QList<XrayConfig::Row> rows = XrayConfig::describe(QJsonDocument::fromJson(m_json.toUtf8()).object());
    for (const XrayConfig::Row &r : rows) {
        auto value = new QLabel(m_ui->overview);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        value->setWordWrap(true);
        XrayConfig::setStatus(value, r.value, r.warning ? KColorScheme::NegativeText : KColorScheme::NormalText);
        if (!r.secret) {
            form->addRow(r.label, value);
            continue;
        }
        // secrets hidden until asked for
        auto row = new QWidget(m_ui->overview);
        auto h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        const QString masked(10, QChar(0x2022)); // same length for every secret
        value->setText(masked);
        auto reveal = new QToolButton(row);
        reveal->setCheckable(true);
        reveal->setAutoRaise(true);
        reveal->setIcon(QIcon::fromTheme(QStringLiteral("view-visible")));
        reveal->setToolTip(i18nc("@info:tooltip", "Show"));
        connect(reveal, &QToolButton::toggled, value, [value, reveal, masked, secret = r.value](bool on) {
            value->setText(on ? secret : masked);
            reveal->setIcon(QIcon::fromTheme(on ? QStringLiteral("view-hidden") : QStringLiteral("view-visible")));
            reveal->setToolTip(on ? i18nc("@info:tooltip", "Hide") : i18nc("@info:tooltip", "Show"));
        });
        h->addWidget(value, 1);
        h->addWidget(reveal);
        form->addRow(r.label, row);
    }
}

QVariantMap XraySettingWidget::setting() const
{
    NMStringMap secrets;
    if (!m_json.isEmpty()) {
        secrets.insert(kSecret, m_json);
    }

    // Keep options this widget does not show (mtu, tun-name, address, ...).
    NMStringMap data = m_setting ? m_setting->data() : NMStringMap();
    data.remove(kServer);
    data.remove(kDns);
    data.remove(kSplitMode);
    data.remove(kSplitSites);
    data.remove(kSplitApps);
    if (!m_server.isEmpty()) {
        data.insert(kServer, m_server);
    }
    const QString dns = m_ui->dns->text().trimmed();
    if (!dns.isEmpty()) {
        data.insert(kDns, dns);
    }
    const QString mode = m_ui->splitMode->currentData().toString();
    if (mode != QLatin1String("off")) {
        data.insert(kSplitMode, mode);
    }
    // keep the lists even when off, so switching modes doesn't lose them
    const QStringList siteList = sites();
    const QStringList appList = apps();
    if (!siteList.isEmpty()) {
        data.insert(kSplitSites, siteList.join(QLatin1Char(' ')));
    }
    if (!appList.isEmpty()) {
        data.insert(kSplitApps, appList.join(QLatin1Char(' ')));
    }
    data.insert(kSecretFlags, QString::number(NetworkManager::Setting::None)); // system-owned

    NetworkManager::VpnSetting vpn;
    vpn.setServiceType(QStringLiteral(NM_VPN_SERVICE_TYPE_XRAY));
    vpn.setData(data);
    vpn.setSecrets(secrets);
    return vpn.toMap();
}

bool XraySettingWidget::isValid() const
{
    // Never let the editor save a connection without a config: that would
    // drop the stored one.
    return !m_json.isEmpty();
}

#include "moc_xraywidget.cpp"
