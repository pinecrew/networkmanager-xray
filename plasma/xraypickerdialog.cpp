/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "xraypickerdialog.h"
#include "ui_xraypickerdialog.h"

#include <KLocalizedString>

#include <QHeaderView>
#include <QPushButton>

namespace
{
constexpr int RawRole = Qt::UserRole;
}

XrayPickerDialog::XrayPickerDialog(const QString &title,
                                   const QString &placeholder,
                                   const QString &hint,
                                   const QStringList &present,
                                   Search search,
                                   Fallback fallback,
                                   QWidget *parent)
    : QDialog(parent)
    , m_ui(std::make_unique<Ui::XrayPickerDialog>())
    , m_search(std::move(search))
    , m_fallback(std::move(fallback))
    , m_present(present)
{
    m_ui->setupUi(this);
    setWindowTitle(title);
    m_ui->query->setPlaceholderText(placeholder);
    m_ui->query->addAction(QIcon::fromTheme(QStringLiteral("search")), QLineEdit::LeadingPosition);
    m_ui->results->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_ui->hint->setText(hint);
    m_ui->hint->setVisible(!hint.isEmpty());

    m_add = m_ui->buttons->addButton(i18nc("@action:button", "Add"), QDialogButtonBox::AcceptRole);
    m_add->setObjectName(QStringLiteral("add"));
    m_add->setIcon(QIcon::fromTheme(QStringLiteral("list-add")));

    connect(m_ui->buttons, &QDialogButtonBox::accepted, this, &XrayPickerDialog::finish);
    connect(m_ui->buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_ui->query, &QLineEdit::textChanged, this, &XrayPickerDialog::refresh);
    connect(m_ui->query, &QLineEdit::returnPressed, this, &XrayPickerDialog::finish);

    connect(m_ui->results, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item) {
        const QString raw = item->data(0, RawRole).toString();
        if (raw.isEmpty() || m_present.contains(raw)) {
            return;
        }
        m_toggledByIndicator = true;
        if (item->checkState(0) == Qt::Checked) {
            if (!m_checked.contains(raw)) {
                m_checked << raw;
            }
        } else {
            m_checked.removeAll(raw);
        }
        updateFooter();
    });
    // a click anywhere on a row ticks it, not only on the check box
    connect(m_ui->results, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        if (m_toggledByIndicator) {
            m_toggledByIndicator = false;
            return;
        }
        if (item->flags() & Qt::ItemIsUserCheckable && item->flags() & Qt::ItemIsEnabled) {
            item->setCheckState(0, item->checkState(0) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
            m_toggledByIndicator = false;
        }
    });
    connect(m_ui->results, &QTreeWidget::itemPressed, this, [this] {
        m_toggledByIndicator = false;
    });

    refresh();
    m_ui->query->setFocus();
}

XrayPickerDialog::~XrayPickerDialog() = default;

void XrayPickerDialog::refresh()
{
    const QString query = m_ui->query->text().trimmed();
    m_shown = m_search(query);

    QTreeWidget *list = m_ui->results;
    const QSignalBlocker block(list);
    list->clear();
    QFont groupFont = list->font();
    groupFont.setBold(true);
    groupFont.setPointSizeF(groupFont.pointSizeF() * 0.85);

    for (const PickerGroup &g : std::as_const(m_shown)) {
        if (g.entries.isEmpty()) {
            continue;
        }
        auto header = new QTreeWidgetItem(list, {g.title.toUpper()});
        header->setFlags(Qt::ItemIsEnabled);
        header->setFont(0, groupFont);
        header->setForeground(0, palette().brush(QPalette::Disabled, QPalette::Text));
        header->setFirstColumnSpanned(true);
        for (const PickerEntry &e : g.entries) {
            auto item = new QTreeWidgetItem(list, {e.text, e.detail});
            item->setIcon(0, e.icon);
            item->setData(0, RawRole, e.raw);
            item->setToolTip(0, e.raw);
            item->setForeground(1, palette().brush(QPalette::Disabled, QPalette::Text));
            if (m_present.contains(e.raw)) {
                item->setFlags(Qt::ItemIsUserCheckable); // shown ticked, but disabled
                item->setCheckState(0, Qt::Checked);
                item->setText(1, i18nc("@item", "already in the list"));
            } else {
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                item->setCheckState(0, m_checked.contains(e.raw) ? Qt::Checked : Qt::Unchecked);
            }
        }
    }
    if (list->topLevelItemCount() == 0) {
        auto none = new QTreeWidgetItem(list, {query.isEmpty() ? QString() : i18nc("@info", "Nothing matches “%1”", query)});
        none->setFlags(Qt::NoItemFlags);
        none->setFirstColumnSpanned(true);
    }
    updateFooter();
}

void XrayPickerDialog::updateFooter()
{
    const int n = m_checked.size();
    m_ui->count->setText(n ? i18ncp("@info", "%1 selected", "%1 selected", n) : QString());
    const QStringList fallback = n ? QStringList() : m_fallback(m_ui->query->text().trimmed(), m_shown);
    m_add->setText(n > 1 ? i18nc("@action:button %1 is a count", "Add %1", n) : i18nc("@action:button", "Add"));
    m_add->setEnabled(n > 0 || !fallback.isEmpty());
    m_add->setToolTip(n == 0 && !fallback.isEmpty() ? i18nc("@info:tooltip", "Adds: %1", fallback.join(QStringLiteral(", "))) : QString());
}

void XrayPickerDialog::finish()
{
    m_result = m_checked.isEmpty() ? m_fallback(m_ui->query->text().trimmed(), m_shown) : m_checked;
    if (m_result.isEmpty()) {
        return; // Enter with nothing to add
    }
    accept();
}

QStringList XrayPickerDialog::selected() const
{
    return m_result;
}

#include "moc_xraypickerdialog.cpp"
