/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

/* Loads the plugin the way plasma-nm does and exercises it without a display:
 *   QT_QPA_PLATFORM=offscreen QT_PLUGIN_PATH=<dir containing plasma/network/vpn> \
 *     xray-plasma-selftest LINK IMPORT_FILE
 */

#include "vpnuiplugin.h"

#include <KPluginFactory>
#include <KPluginMetaData>

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>

#include <cstdio>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s LINK IMPORT_FILE\n", argv[0]);
        return 2;
    }
    const QString service = QStringLiteral("org.freedesktop.NetworkManager.xray");

    const auto plugins = KPluginMetaData::findPlugins(QStringLiteral("plasma/network/vpn"), [&](const KPluginMetaData &md) {
        return md.value(QStringLiteral("X-NetworkManager-Services")) == service;
    });
    if (plugins.isEmpty()) {
        std::fprintf(stderr, "FAIL plugin not found by service name\n");
        return 1;
    }
    std::printf("ok   found %s (%s)\n", qPrintable(plugins.first().pluginId()), qPrintable(plugins.first().name()));

    auto result = KPluginFactory::instantiatePlugin<VpnUiPlugin>(plugins.first());
    if (!result) {
        std::fprintf(stderr, "FAIL instantiate: %s\n", qPrintable(result.errorText));
        return 1;
    }
    std::printf("ok   instantiated; extensions: %s\n", qPrintable(result.plugin->supportedFileExtensions().join(QLatin1Char(' '))));

    NetworkManager::VpnSetting::Ptr setting(new NetworkManager::VpnSetting);
    setting->setServiceType(service);
    SettingWidget *w = result.plugin->widget(setting, nullptr);
    std::printf("%s  empty editor is %s\n", w->isValid() ? "FAIL" : "ok  ", w->isValid() ? "valid" : "invalid");

    // the config is edited in a dialog opened from the page
    auto import = w->findChild<QPushButton *>(QStringLiteral("importConfig"));
    auto editConfig = w->findChild<QPushButton *>(QStringLiteral("editConfig"));
    if (!import || !editConfig || !import->isVisibleTo(w) || editConfig->isVisibleTo(w)) {
        std::fprintf(stderr, "FAIL empty editor does not offer Import Configuration\n");
        return 1;
    }
    int configChanges = 0;
    auto counter = QObject::connect(w, &SettingWidget::settingChanged, [&configChanges] {
        configChanges++;
    });
    // returns the dialog's text before typing; ok is whether OK was enabled
    auto throughDialog = [w](QPushButton *button, const QString &text, bool *ok) {
        button->click();
        auto dialog = w->findChild<QDialog *>(QStringLiteral("configDialog"));
        if (!dialog || !dialog->isVisible()) {
            *ok = false;
            return QString();
        }
        auto edit = dialog->findChild<QPlainTextEdit *>(QStringLiteral("configText"));
        const QString before = edit->toPlainText();
        edit->setPlainText(text);
        auto okButton = dialog->findChild<QPushButton *>(QStringLiteral("ok"));
        *ok = okButton->isEnabled();
        if (*ok)
            okButton->click();
        else
            dialog->reject();
        std::printf("       dialog status: %s\n", qPrintable(dialog->findChild<QLabel *>(QStringLiteral("configStatus"))->text()));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return before;
    };
    bool okEnabled = true;
    throughDialog(import, QStringLiteral("garbage"), &okEnabled);
    std::printf("%s  garbage: OK %s, editor %s\n",
                !okEnabled && !w->isValid() ? "ok  " : "FAIL",
                okEnabled ? "enabled" : "disabled",
                w->isValid() ? "valid" : "invalid");

    throughDialog(import, QString::fromUtf8(argv[1]), &okEnabled);
    const bool valid = okEnabled && w->isValid() && configChanges == 1 && editConfig->isVisibleTo(w) && !import->isVisibleTo(w);
    NetworkManager::VpnSetting out;
    out.fromMap(w->setting());
    std::printf("%s  link is %s (%d change); data: %s; secret config-json: %d bytes; flags: %s\n",
                valid ? "ok  " : "FAIL",
                w->isValid() ? "valid" : "invalid",
                configChanges,
                qPrintable(QStringList(out.data().keys()).join(QLatin1Char(','))),
                int(out.secrets().value(QStringLiteral("config-json")).size()),
                qPrintable(out.data().value(QStringLiteral("config-json-flags"))));

    // reopening shows the stored config as 2-space JSON; cancelling changes nothing
    {
        editConfig->click();
        auto dialog = w->findChild<QDialog *>(QStringLiteral("configDialog"));
        const QString shown = dialog ? dialog->findChild<QPlainTextEdit *>(QStringLiteral("configText"))->toPlainText() : QString();
        if (dialog)
            dialog->reject();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const bool pretty = shown.startsWith(QLatin1String("{\n  \"")) && configChanges == 1 && w->isValid();
        std::printf("%s  Edit Configuration shows 2-space JSON; Cancel keeps it\n", pretty ? "ok  " : "FAIL");
        if (!pretty)
            return 1;
    }
    QObject::disconnect(counter);

    // split tunnelling: lists filled through the pickers
    {
        QComboBox *mode = nullptr;
        for (auto c : w->findChildren<QComboBox *>()) {
            if (c->findData(QStringLiteral("exclude")) >= 0)
                mode = c;
        }
        auto sites = w->findChild<QTreeWidget *>(QStringLiteral("sites"));
        auto apps = w->findChild<QListWidget *>(QStringLiteral("apps"));
        auto siteAdd = w->findChild<QPushButton *>(QStringLiteral("siteAdd"));
        auto appAdd = w->findChild<QPushButton *>(QStringLiteral("appAdd"));
        if (!mode || !sites || !apps || !siteAdd || !appAdd) {
            std::printf("FAIL split widgets missing\n");
            return 1;
        }
        // "+" opens a search dialog; typing and pressing Enter adds what was typed
        auto addThrough = [w](QPushButton *plus, const char *dialogName, const QString &query, const QStringList &tick = {}) {
            plus->click();
            auto dialog = w->findChild<QDialog *>(QString::fromLatin1(dialogName));
            if (!dialog || !dialog->isVisible())
                return false;
            dialog->findChild<QLineEdit *>(QStringLiteral("query"))->setText(query);
            auto results = dialog->findChild<QTreeWidget *>(QStringLiteral("results"));
            for (const QString &raw : tick) {
                for (int i = 0; i < results->topLevelItemCount(); i++) {
                    if (results->topLevelItem(i)->data(0, Qt::UserRole).toString() == raw)
                        results->topLevelItem(i)->setCheckState(0, Qt::Checked);
                }
            }
            dialog->findChild<QPushButton *>(QStringLiteral("add"))->click();
            const bool closed = !dialog->isVisible();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return closed;
        };
        int changes = 0;
        QObject::connect(w, &SettingWidget::settingChanged, [&changes] {
            changes++;
        });
        mode->setCurrentIndex(mode->findData(QStringLiteral("exclude")));
        const int afterMode = changes;
        const bool siteOk = addThrough(siteAdd, "addSitesDialog", QStringLiteral("x.org"));
        const int afterSites = changes;
        const bool appOk = addThrough(appAdd, "addAppsDialog", QStringLiteral("y"));
        const bool notified = siteOk && appOk && afterMode > 0 && afterSites > afterMode && changes > afterSites;
        std::printf("%s  edits notify the editor (mode %d, sites %d, apps %d)\n",
                    notified ? "ok  " : "FAIL",
                    afterMode,
                    afterSites - afterMode,
                    changes - afterSites);
        if (!notified)
            return 1;
        sites->clear();
        apps->clear();
        // a pasted web address, the vpn.data syntax, an address, a duplicate
        addThrough(siteAdd, "addSitesDialog", QStringLiteral("https://www.Example.com/path geosite:category-ads-all 10.0.0.0/8 example.com"));
        // a searched list, ticked
        const bool geo = QFile::exists(QStringLiteral("/usr/share/xray/geosite.dat")) || QFile::exists(QStringLiteral("/usr/share/v2ray/geosite.dat"));
        if (geo)
            addThrough(siteAdd, "addSitesDialog", QStringLiteral("youtube"), {QStringLiteral("geosite:youtube")});
        addThrough(appAdd, "addAppsDialog", QStringLiteral("zen"));
        addThrough(appAdd, "addAppsDialog", QStringLiteral("org.telegram.desktop"));
        NetworkManager::VpnSetting::Ptr s2(new NetworkManager::VpnSetting);
        s2->fromMap(w->setting());
        s2->setInitialized(true); // as ConnectionSettings::fromMap does
        const NMStringMap d = s2->data();
        const bool ok = d.value(QStringLiteral("split-mode")) == QLatin1String("exclude")
            && d.value(QStringLiteral("split-sites"))
                == QLatin1String("www.example.com geosite:category-ads-all 10.0.0.0/8 example.com") + QLatin1String(geo ? " geosite:youtube" : "")
            && d.value(QStringLiteral("split-apps")) == QLatin1String("zen org.telegram.desktop");
        std::printf("%s  split settings saved: mode=%s sites='%s' apps='%s'\n",
                    ok ? "ok  " : "FAIL",
                    qPrintable(d.value(QStringLiteral("split-mode"))),
                    qPrintable(d.value(QStringLiteral("split-sites"))),
                    qPrintable(d.value(QStringLiteral("split-apps"))));
        if (!ok)
            return 1;

        // reload into a fresh editor
        SettingWidget *w2 = result.plugin->widget(s2, nullptr);
        auto sites2 = w2->findChild<QTreeWidget *>(QStringLiteral("sites"));
        auto apps2 = w2->findChild<QListWidget *>(QStringLiteral("apps"));
        const bool ok2 = sites2->topLevelItemCount() == (geo ? 5 : 4) && apps2->count() == 2
            && sites2->topLevelItem(1)->data(0, Qt::UserRole).toString() == QLatin1String("geosite:category-ads-all")
            && apps2->item(1)->data(Qt::UserRole).toString() == QLatin1String("org.telegram.desktop");
        std::printf("%s  split settings reload into editor\n", ok2 ? "ok  " : "FAIL");
        for (int i = 0; i < sites2->topLevelItemCount(); i++)
            std::printf("       site: %-28s %s\n", qPrintable(sites2->topLevelItem(i)->text(0)), qPrintable(sites2->topLevelItem(i)->text(1)));
        for (int i = 0; i < apps2->count(); i++)
            std::printf("       app:  %s\n", qPrintable(apps2->item(i)->text()));
        delete w2;
        if (!ok2)
            return 1;
    }

    // overview of the converted config
    {
        int rows = 0;
        for (auto g : w->findChildren<QGroupBox *>()) {
            if (auto f = g->findChild<QFormLayout *>();
                f && g->isVisibleTo(w) && g->findChild<QLineEdit *>() == nullptr && g->title() != QLatin1String("Split tunneling")) {
                rows = f->rowCount();
                for (int i = 0; i < f->rowCount(); i++) {
                    auto l = qobject_cast<QLabel *>(f->itemAt(i, QFormLayout::LabelRole) ? f->itemAt(i, QFormLayout::LabelRole)->widget() : nullptr);
                    auto fw = f->itemAt(i, QFormLayout::FieldRole) ? f->itemAt(i, QFormLayout::FieldRole)->widget() : nullptr;
                    auto v = qobject_cast<QLabel *>(fw);
                    if (!v && fw)
                        v = fw->findChild<QLabel *>();
                    std::printf("       %-20s %s\n", l ? qPrintable(l->text()) : "", v ? qPrintable(v->text()) : "");
                }
            }
        }
        std::printf("%s  overview has %d rows\n", rows >= 4 ? "ok  " : "FAIL", rows);
        if (rows < 4)
            return 1;
    }

    // the secrets dialog: a text box that takes a link or a config
    {
        NetworkManager::VpnSetting::Ptr empty(new NetworkManager::VpnSetting);
        empty->setServiceType(service);
        SettingWidget *auth = result.plugin->askUser(empty, {}, nullptr);
        auto text = auth ? auth->findChild<QPlainTextEdit *>() : nullptr;
        if (!text) {
            std::printf("FAIL secrets dialog has no text box\n");
            return 1;
        }
        const bool emptyInvalid = !auth->isValid();
        text->setPlainText(QStringLiteral("garbage"));
        const bool garbageInvalid = !auth->isValid();
        text->setPlainText(QString::fromUtf8(argv[1]));
        const bool ok = emptyInvalid && garbageInvalid && auth->isValid()
            && !auth->setting().value(QStringLiteral("secrets")).value<NMStringMap>().value(QStringLiteral("config-json")).isEmpty();
        std::printf("%s  secrets dialog: empty and garbage invalid, link valid and returned as config-json\n", ok ? "ok  " : "FAIL");
        delete auth;
        if (!ok)
            return 1;
    }

    const auto imported = result.plugin->importConnectionSettings(QString::fromUtf8(argv[2]));
    if (!imported) {
        std::printf("FAIL import: %s\n", qPrintable(imported.errorMessage()));
        return 1;
    }
    std::printf("ok   import produced connection '%s'\n", nm_connection_get_id(imported.connection()));
    g_object_unref(imported.connection());

    delete w;
    delete result.plugin;
    return valid ? 0 : 1;
}
