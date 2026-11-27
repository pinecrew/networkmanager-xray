/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QDialog>
#include <QIcon>

#include <functional>
#include <memory>

class QPushButton;

namespace Ui
{
class XrayPickerDialog;
}

struct PickerEntry {
    QString raw; // what gets added, e.g. "geosite:youtube" or an app ID
    QString text; // shown name
    QString detail; // shown greyed next to it
    QIcon icon;
};

struct PickerGroup {
    QString title;
    QList<PickerEntry> entries;
};

/* A search box over grouped, checkable results; used for adding sites and
 * applications to the split tunnelling lists. Ticked entries survive changes
 * to the search text. Accepting with nothing ticked takes fallback(query). */
class XrayPickerDialog : public QDialog
{
    Q_OBJECT
public:
    using Search = std::function<QList<PickerGroup>(const QString &query)>;
    using Fallback = std::function<QStringList(const QString &query, const QList<PickerGroup> &shown)>;

    XrayPickerDialog(const QString &title,
                     const QString &placeholder,
                     const QString &hint,
                     const QStringList &present,
                     Search search,
                     Fallback fallback,
                     QWidget *parent = nullptr);
    ~XrayPickerDialog() override;

    // entries to add, in the order they were ticked
    QStringList selected() const;

private:
    void refresh();
    void updateFooter();
    void finish();

    std::unique_ptr<Ui::XrayPickerDialog> m_ui;
    QPushButton *m_add = nullptr;
    Search m_search;
    Fallback m_fallback;
    QStringList m_present;
    QStringList m_checked;
    QList<PickerGroup> m_shown;
    QStringList m_result;
    bool m_toggledByIndicator = false;
};
