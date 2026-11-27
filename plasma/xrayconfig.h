/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <KColorScheme>

#include <QList>
#include <QString>

class QJsonObject;
class QLabel;

// Reading Xray client configs for display; shared by the editor page, the
// configuration dialog and the secrets dialog.
namespace XrayConfig
{
// One line of the readable overview of a config.
struct Row {
    enum Kind {
        Other,
        Protocol,
        Server,
        Transport,
        Security,
    };
    Kind kind = Other;
    QString label;
    QString value;
    bool secret = false;
    bool warning = false;
};

// Result of converting a pasted link or JSON config.
struct Check {
    QString json; // converted config, empty if the text is not usable
    QString server; // host:port
    QString summary; // one line shown when json is set
    QString error; // shown when json is empty
};

QList<Row> describe(const QJsonObject &conf);

// Convert a link or JSON config as `nmcli connection import` does.
Check check(const QString &text);

// A config as 2-space indented JSON in its own key order.
QString pretty(const QString &json);

// Show text in a label, coloured with a role of the colour scheme.
void setStatus(QLabel *label, const QString &text, KColorScheme::ForegroundRole role);
}
