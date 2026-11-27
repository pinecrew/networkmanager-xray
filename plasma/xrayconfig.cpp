/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "xrayconfig.h"

#include <KLocalizedString>

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMap>

#include <json-glib/json-glib.h>

#include "xray-import.h"
#include "xray-uri.h"

namespace XrayConfig
{
namespace
{
QString str(const QJsonValue &v)
{
    if (v.isDouble()) {
        return QString::number(v.toInteger());
    }
    if (v.isBool()) {
        return v.toBool() ? i18nc("@info boolean value", "yes") : i18nc("@info boolean value", "no");
    }
    if (v.isArray()) {
        QStringList parts;
        const QJsonArray array = v.toArray();
        for (const QJsonValue &e : array) {
            parts << str(e);
        }
        return parts.join(QStringLiteral(", "));
    }
    return v.toString();
}

QString protocolName(const QString &p)
{
    static const QHash<QString, QString> names = {
        {QStringLiteral("vless"), QStringLiteral("VLESS")},
        {QStringLiteral("vmess"), QStringLiteral("VMess")},
        {QStringLiteral("trojan"), QStringLiteral("Trojan")},
        {QStringLiteral("shadowsocks"), QStringLiteral("Shadowsocks")},
        {QStringLiteral("socks"), QStringLiteral("SOCKS")},
        {QStringLiteral("http"), QStringLiteral("HTTP")},
        {QStringLiteral("wireguard"), QStringLiteral("WireGuard")},
        {QStringLiteral("hysteria"), QStringLiteral("Hysteria")},
    };
    return names.value(p, p);
}

QString transportName(const QString &n)
{
    static const QHash<QString, QString> names = {
        {QStringLiteral("tcp"), QStringLiteral("TCP")},
        {QStringLiteral("raw"), QStringLiteral("TCP")},
        {QStringLiteral("ws"), QStringLiteral("WebSocket")},
        {QStringLiteral("grpc"), QStringLiteral("gRPC")},
        {QStringLiteral("xhttp"), QStringLiteral("XHTTP")},
        {QStringLiteral("splithttp"), QStringLiteral("XHTTP")},
        {QStringLiteral("httpupgrade"), QStringLiteral("HTTPUpgrade")},
        {QStringLiteral("kcp"), QStringLiteral("mKCP")},
        {QStringLiteral("mkcp"), QStringLiteral("mKCP")},
        {QStringLiteral("h2"), QStringLiteral("HTTP/2")},
        {QStringLiteral("http"), QStringLiteral("HTTP/2")},
        {QStringLiteral("quic"), QStringLiteral("QUIC")},
    };
    return names.value(n, n);
}

// The outbound the service connects through, by its own rule.
int proxyIndex(const QJsonArray &outbounds)
{
    const QByteArray json = QJsonDocument(outbounds).toJson(QJsonDocument::Compact);
    g_autoptr(JsonNode) node = json_from_string(json.constData(), nullptr);
    return node && JSON_NODE_HOLDS_ARRAY(node) ? xray_config_proxy_index(json_node_get_array(node)) : -1;
}

// Stored configs are shown with 2-space indents and in their own key order
// (QJsonDocument would sort the keys and indent by 4).
void writeJson(JsonNode *node, int depth, GString *out)
{
    const auto newline = [out](int d) {
        g_string_append_c(out, '\n');
        for (int i = 0; i < d; i++) {
            g_string_append(out, "  ");
        }
    };
    if (JSON_NODE_HOLDS_OBJECT(node)) {
        JsonObject *o = json_node_get_object(node);
        GList *members = json_object_get_members(o); // in insertion order
        if (!members) {
            g_string_append(out, "{}");
            return;
        }
        g_string_append_c(out, '{');
        for (GList *m = members; m; m = m->next) {
            newline(depth + 1);
            g_autoptr(JsonNode) key = json_node_new(JSON_NODE_VALUE);
            json_node_set_string(key, static_cast<const char *>(m->data));
            g_autofree char *k = json_to_string(key, FALSE);
            g_string_append_printf(out, "%s: ", k);
            writeJson(json_object_get_member(o, static_cast<const char *>(m->data)), depth + 1, out);
            if (m->next) {
                g_string_append_c(out, ',');
            }
        }
        g_list_free(members);
        newline(depth);
        g_string_append_c(out, '}');
    } else if (JSON_NODE_HOLDS_ARRAY(node)) {
        JsonArray *a = json_node_get_array(node);
        const guint n = json_array_get_length(a);
        if (n == 0) {
            g_string_append(out, "[]");
            return;
        }
        g_string_append_c(out, '[');
        for (guint i = 0; i < n; i++) {
            newline(depth + 1);
            writeJson(json_array_get_element(a, i), depth + 1, out);
            if (i + 1 < n) {
                g_string_append_c(out, ',');
            }
        }
        newline(depth);
        g_string_append_c(out, ']');
    } else {
        g_autofree char *v = json_to_string(node, FALSE);
        g_string_append(out, v);
    }
}
}

QList<Row> describe(const QJsonObject &conf)
{
    QList<Row> rows;
    const QJsonArray outbounds = conf.value(QStringLiteral("outbounds")).toArray();
    const int proxy = proxyIndex(outbounds);
    QJsonObject ob;
    QStringList others;
    for (int i = 0; i < outbounds.size(); i++) {
        const QJsonObject o = outbounds.at(i).toObject();
        if (i == proxy) {
            ob = o;
            continue;
        }
        const QString tag = o.value(QStringLiteral("tag")).toString();
        const QString proto = o.value(QStringLiteral("protocol")).toString();
        others << (tag.isEmpty() ? proto : QStringLiteral("%1 (%2)").arg(tag, proto));
    }
    if (ob.isEmpty()) {
        rows << Row{Row::Server, i18nc("@label", "Server:"), i18nc("@info", "no proxy outbound found"), false, true};
        return rows;
    }

    const QString proto = ob.value(QStringLiteral("protocol")).toString();
    const QJsonObject settings = ob.value(QStringLiteral("settings")).toObject();

    // server: settings.vnext[0] (VLESS/VMess), settings.servers[0] (Trojan,
    // Shadowsocks, SOCKS, HTTP) or, in newer configs, settings itself
    QJsonObject server;
    if (settings.contains(QStringLiteral("vnext"))) {
        server = settings.value(QStringLiteral("vnext")).toArray().at(0).toObject();
    } else if (settings.contains(QStringLiteral("servers"))) {
        server = settings.value(QStringLiteral("servers")).toArray().at(0).toObject();
    } else {
        server = settings;
    }
    QJsonObject user = server;
    if (server.contains(QStringLiteral("users"))) {
        user = server.value(QStringLiteral("users")).toArray().at(0).toObject();
    }

    rows << Row{Row::Protocol, i18nc("@label", "Protocol:"), protocolName(proto)};
    const QString address = server.value(QStringLiteral("address")).toString();
    if (!address.isEmpty()) {
        const QString port = str(server.value(QStringLiteral("port")));
        rows << Row{Row::Server, i18nc("@label", "Server:"), port.isEmpty() ? address : QStringLiteral("%1:%2").arg(address, port)};
    }

    if (user.contains(QStringLiteral("id"))) {
        rows << Row{Row::Other, i18nc("@label", "User ID:"), user.value(QStringLiteral("id")).toString(), true};
    }
    if (user.contains(QStringLiteral("user"))) {
        rows << Row{Row::Other, i18nc("@label", "User name:"), user.value(QStringLiteral("user")).toString()};
    }
    if (user.contains(QStringLiteral("password")) || user.contains(QStringLiteral("pass"))) {
        const QJsonValue pw = user.contains(QStringLiteral("password")) ? user.value(QStringLiteral("password")) : user.value(QStringLiteral("pass"));
        rows << Row{Row::Other, i18nc("@label", "Password:"), pw.toString(), true};
    }
    if (user.contains(QStringLiteral("method"))) {
        rows << Row{Row::Other, i18nc("@label", "Cipher:"), user.value(QStringLiteral("method")).toString()};
    }
    const QString flow = user.value(QStringLiteral("flow")).toString();
    if (!flow.isEmpty()) {
        rows << Row{Row::Other, i18nc("@label", "Flow:"), flow};
    }

    const QJsonObject stream = ob.value(QStringLiteral("streamSettings")).toObject();
    const QString network = stream.value(QStringLiteral("network")).toString(QStringLiteral("tcp"));
    if (proto != QLatin1String("wireguard")) {
        rows << Row{Row::Transport, i18nc("@label", "Transport:"), transportName(network)};
    }
    // transport details: <network>Settings; raw also reads tcpSettings, and
    // xhttp/splithttp read either key, preferring xhttpSettings like Xray
    QString key = network + QStringLiteral("Settings");
    if (network == QLatin1String("raw") && !stream.contains(key)) {
        key = QStringLiteral("tcpSettings");
    } else if (network == QLatin1String("xhttp") || network == QLatin1String("splithttp")) {
        key = stream.contains(QStringLiteral("xhttpSettings")) ? QStringLiteral("xhttpSettings") : QStringLiteral("splithttpSettings");
    }
    const QJsonObject t = stream.value(key).toObject();
    if (!t.isEmpty()) {
        QJsonValue host = t.value(QStringLiteral("host"));
        if (str(host).isEmpty()) {
            const QJsonObject headers = t.value(QStringLiteral("headers")).toObject();
            for (auto it = headers.begin(); it != headers.end(); ++it) {
                if (it.key().compare(QLatin1String("host"), Qt::CaseInsensitive) == 0 && !str(it.value()).isEmpty()) {
                    host = it.value();
                    break;
                }
            }
        }
        if (!str(host).isEmpty()) {
            rows << Row{Row::Other, i18nc("@label", "HTTP host:"), str(host)};
        }
        if (t.contains(QStringLiteral("path"))) {
            rows << Row{Row::Other, i18nc("@label", "Path:"), t.value(QStringLiteral("path")).toString()};
        }
        if (t.contains(QStringLiteral("serviceName"))) {
            rows << Row{Row::Other, i18nc("@label", "gRPC service:"), t.value(QStringLiteral("serviceName")).toString()};
        }
        if (t.contains(QStringLiteral("mode"))) {
            rows << Row{Row::Other, i18nc("@label transport mode", "Mode:"), t.value(QStringLiteral("mode")).toString()};
        }
        const QString headerType = t.value(QStringLiteral("header")).toObject().value(QStringLiteral("type")).toString();
        if (!headerType.isEmpty() && headerType != QLatin1String("none")) {
            rows << Row{Row::Other, i18nc("@label", "Header:"), headerType};
        }
    }

    const QString security = stream.value(QStringLiteral("security")).toString(QStringLiteral("none"));
    if (security == QLatin1String("reality")) {
        rows << Row{Row::Security, i18nc("@label", "Security:"), QStringLiteral("REALITY")};
    } else if (security == QLatin1String("tls")) {
        rows << Row{Row::Security, i18nc("@label", "Security:"), QStringLiteral("TLS")};
    } else if (proto != QLatin1String("wireguard") && proto != QLatin1String("shadowsocks")) {
        rows << Row{Row::Security,
                    i18nc("@label", "Security:"),
                    i18nc("@info", "none (not encrypted by the transport)"),
                    false,
                    proto != QLatin1String("vmess")};
    }
    const QJsonObject sec = stream.value(security + QStringLiteral("Settings")).toObject();
    if (!sec.isEmpty()) {
        const QList<std::pair<QString, QString>> fields = {
            {QStringLiteral("serverName"), i18nc("@label", "Server name (SNI):")},
            {QStringLiteral("fingerprint"), i18nc("@label", "Fingerprint:")},
            {QStringLiteral("alpn"), i18nc("@label", "ALPN:")},
            {QStringLiteral("publicKey"), i18nc("@label", "Public key:")},
            {QStringLiteral("password"), i18nc("@label", "Public key:")}, // newer name of publicKey
            {QStringLiteral("shortId"), i18nc("@label", "Short ID:")},
            {QStringLiteral("spiderX"), i18nc("@label", "Spider path:")},
        };
        for (const auto &[k, label] : fields) {
            const QString v = str(sec.value(k));
            if (!v.isEmpty()) {
                rows << Row{Row::Other, label, v};
            }
        }
        if (sec.value(QStringLiteral("allowInsecure")).toBool()) {
            rows << Row{Row::Other, i18nc("@label", "Certificate:"), i18nc("@info", "not verified (allowInsecure)"), false, true};
        }
    }

    if (!others.isEmpty()) {
        rows << Row{Row::Other, i18nc("@label", "Other outbounds:"), others.join(QStringLiteral(", "))};
    }
    const int rules = conf.value(QStringLiteral("routing")).toObject().value(QStringLiteral("rules")).toArray().size();
    if (rules > 0) {
        rows << Row{Row::Other, i18nc("@label", "Routing rules:"), i18ncp("@info", "%1 rule from the config", "%1 rules from the config", rules)};
    }
    return rows;
}

QString pretty(const QString &json)
{
    g_autoptr(JsonParser) parser = json_parser_new();
    const QByteArray utf8 = json.toUtf8();
    if (!json_parser_load_from_data(parser, utf8.constData(), utf8.size(), nullptr) || !json_parser_get_root(parser)) {
        return json;
    }
    GString *out = g_string_new(nullptr);
    writeJson(json_parser_get_root(parser), 0, out);
    g_string_append_c(out, '\n');
    const QString result = QString::fromUtf8(out->str, out->len);
    g_string_free(out, TRUE);
    return result;
}

Check check(const QString &text)
{
    Check c;
    GError *error = nullptr;
    char *name = nullptr;
    char *server = nullptr;
    const QByteArray utf8 = text.trimmed().toUtf8();
    char *json = xray_config_from_text(utf8.constData(), &name, &server, &error);
    if (!json) {
        c.error = error ? QString::fromUtf8(error->message) : i18nc("@info", "Not a usable configuration.");
        g_clear_error(&error);
        return c;
    }
    c.json = QString::fromUtf8(json);
    c.server = server ? QString::fromUtf8(server) : QString();
    g_free(json);
    g_free(name);
    g_free(server);

    QMap<Row::Kind, Row> byKind;
    const QList<Row> rows = describe(QJsonDocument::fromJson(c.json.toUtf8()).object());
    for (const Row &r : rows) {
        if (r.kind != Row::Other && !byKind.contains(r.kind)) {
            byKind.insert(r.kind, r);
        }
    }
    QStringList parts;
    for (const Row::Kind k : {Row::Protocol, Row::Security, Row::Transport}) {
        const Row r = byKind.value(k);
        if (!r.value.isEmpty() && !r.value.contains(QLatin1Char(' '))) { // skip long warnings like "none (…)"
            parts << r.value;
        }
    }
    const QString srv = c.server.isEmpty() ? byKind.value(Row::Server).value : c.server;
    c.summary = parts.join(QStringLiteral(" · "));
    if (!srv.isEmpty()) {
        c.summary = c.summary.isEmpty() ? srv : i18nc("@info protocol summary, server", "%1 — %2", c.summary, srv);
    }
    return c;
}

void setStatus(QLabel *label, const QString &text, KColorScheme::ForegroundRole role)
{
    QPalette palette = label->parentWidget() ? label->parentWidget()->palette() : label->palette();
    if (role != KColorScheme::NormalText) {
        KColorScheme::adjustForeground(palette, role, QPalette::WindowText, KColorScheme::Window);
    }
    label->setPalette(palette);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
}
}
