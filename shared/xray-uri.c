/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* Share link -> Xray client config.
 *
 * Follows the XTLS share link format (XTLS/Xray-core discussion #716):
 *   vless://UUID@HOST:PORT?type=..&security=..&...#NAME
 *   trojan://PASSWORD@HOST:PORT?type=..&security=..&...#NAME
 * Query keys handled: type, security, encryption, flow, sni, fp, alpn, allowInsecure/insecure,
 * pbk, sid, spx, pqv (reality), path, host, headerType, serviceName, mode, authority,
 * seed, extra.
 */

#include "xray-uri.h"

#include <json-glib/json-glib.h>
#include <glib/gi18n-lib.h>
#include <string.h>

G_DEFINE_QUARK (xray - uri - error - quark, xray_uri_error)

static const char *
param (GHashTable *p, const char *key)
{
	const char *v = g_hash_table_lookup (p, key);
	return (v && *v) ? v : NULL;
}

static void
set_str_if (JsonObject *o, const char *member, const char *value)
{
	if (value)
		json_object_set_string_member (o, member, value);
}

static JsonArray *
split_list (const char *csv)
{
	JsonArray *arr = json_array_new ();
	g_auto (GStrv) parts = g_strsplit (csv, ",", -1);
	for (char **p = parts; *p; p++) {
		g_strstrip (*p);
		if (**p)
			json_array_add_string_element (arr, *p);
	}
	return arr;
}

static gboolean
build_stream_settings (JsonObject *ss, GHashTable *p, const char *host, GError **error)
{
	const char *network = param (p, "type") ?: "tcp";
	const char *security = param (p, "security") ?: "none";
	const char *path = param (p, "path");
	const char *hhost = param (p, "host");

	json_object_set_string_member (ss, "network", network);
	json_object_set_string_member (ss, "security", security);

	/* transport */
	if (g_str_equal (network, "ws") || g_str_equal (network, "httpupgrade")) {
		JsonObject *t = json_object_new ();
		set_str_if (t, "path", path);
		set_str_if (t, "host", hhost);
		json_object_set_object_member (
		    ss, g_str_equal (network, "ws") ? "wsSettings" : "httpupgradeSettings", t);
	} else if (g_str_equal (network, "grpc")) {
		JsonObject *t = json_object_new ();
		set_str_if (t, "serviceName", param (p, "serviceName"));
		set_str_if (t, "authority", param (p, "authority"));
		if (g_strcmp0 (param (p, "mode"), "multi") == 0)
			json_object_set_boolean_member (t, "multiMode", TRUE);
		json_object_set_object_member (ss, "grpcSettings", t);
	} else if (g_str_equal (network, "xhttp") || g_str_equal (network, "splithttp")) {
		JsonObject *t = json_object_new ();
		const char *extra = param (p, "extra");
		set_str_if (t, "path", path);
		set_str_if (t, "host", hhost);
		set_str_if (t, "mode", param (p, "mode"));
		if (extra) {
			g_autoptr (JsonParser) jp = json_parser_new ();
			if (!json_parser_load_from_data (jp, extra, -1, NULL)
			    || !JSON_NODE_HOLDS_OBJECT (json_parser_get_root (jp))) {
				g_set_error (error, XRAY_URI_ERROR, 1, _ ("xhttp 'extra' is not a JSON object"));
				json_object_unref (t);
				return FALSE;
			}
			json_object_set_member (t, "extra", json_node_copy (json_parser_get_root (jp)));
		}
		json_object_set_object_member (ss, "xhttpSettings", t);
	} else if (g_str_equal (network, "kcp") || g_str_equal (network, "mkcp")) {
		JsonObject *t = json_object_new ();
		if (param (p, "headerType")) {
			JsonObject *h = json_object_new ();
			json_object_set_string_member (h, "type", param (p, "headerType"));
			json_object_set_object_member (t, "header", h);
		}
		set_str_if (t, "seed", param (p, "seed"));
		json_object_set_object_member (ss, "kcpSettings", t);
	} else if ((g_str_equal (network, "tcp") || g_str_equal (network, "raw"))
	           && g_strcmp0 (param (p, "headerType"), "http") == 0) {
		JsonObject *t = json_object_new ();
		JsonObject *hdr = json_object_new ();
		JsonObject *req = json_object_new ();
		JsonArray *pa = json_array_new ();
		json_array_add_string_element (pa, path ?: "/");
		json_object_set_array_member (req, "path", pa);
		if (hhost) {
			JsonObject *hs = json_object_new ();
			json_object_set_array_member (hs, "Host", split_list (hhost));
			json_object_set_object_member (req, "headers", hs);
		}
		json_object_set_string_member (hdr, "type", "http");
		json_object_set_object_member (hdr, "request", req);
		json_object_set_object_member (t, "header", hdr);
		json_object_set_object_member (ss, "tcpSettings", t);
	} else if (!g_str_equal (network, "tcp") && !g_str_equal (network, "raw")) {
		g_set_error (error, XRAY_URI_ERROR, 1, _ ("unsupported transport type '%s'"), network);
		return FALSE;
	}

	/* security */
	if (g_str_equal (security, "tls")) {
		JsonObject *t = json_object_new ();
		const char *ins = param (p, "allowInsecure") ?: param (p, "insecure");
		json_object_set_string_member (t, "serverName", param (p, "sni") ?: hhost ?: host);
		set_str_if (t, "fingerprint", param (p, "fp"));
		if (param (p, "alpn"))
			json_object_set_array_member (t, "alpn", split_list (param (p, "alpn")));
		if (ins && (g_str_equal (ins, "1") || g_str_equal (ins, "true")))
			json_object_set_boolean_member (t, "allowInsecure", TRUE);
		json_object_set_object_member (ss, "tlsSettings", t);
	} else if (g_str_equal (security, "reality")) {
		JsonObject *t = json_object_new ();
		if (!param (p, "pbk")) {
			g_set_error (error, XRAY_URI_ERROR, 1, _ ("reality link has no public key (pbk)"));
			json_object_unref (t);
			return FALSE;
		}
		json_object_set_string_member (t, "serverName", param (p, "sni") ?: host);
		json_object_set_string_member (t, "publicKey", param (p, "pbk"));
		json_object_set_string_member (t, "fingerprint", param (p, "fp") ?: "chrome");
		set_str_if (t, "shortId", param (p, "sid"));
		set_str_if (t, "spiderX", param (p, "spx"));
		set_str_if (t, "mldsa65Verify", param (p, "pqv"));
		json_object_set_object_member (ss, "realitySettings", t);
	} else if (!g_str_equal (security, "none")) {
		g_set_error (error, XRAY_URI_ERROR, 1, _ ("unsupported security '%s'"), security);
		return FALSE;
	}
	return TRUE;
}

char *
xray_config_from_uri (const char *uri, char **out_name, char **out_server, GError **error)
{
	g_autoptr (GUri) u = NULL;
	g_autoptr (GHashTable) params = NULL;
	g_autofree char *cred = NULL;
	g_autofree char *trimmed = g_strstrip (g_strdup (uri));
	const char *scheme, *host;
	int port;
	JsonObject *outbound, *settings, *server, *ss;
	g_autoptr (JsonNode) root = NULL;
	JsonObject *conf;
	JsonArray *outbounds;

	u = g_uri_parse (trimmed, G_URI_FLAGS_ENCODED_QUERY | G_URI_FLAGS_NON_DNS, error);
	if (!u)
		return NULL;

	scheme = g_uri_get_scheme (u);
	if (!g_str_equal (scheme, "vless") && !g_str_equal (scheme, "trojan")) {
		g_set_error (error,
		             XRAY_URI_ERROR,
		             1,
		             _ ("unsupported link type '%s://' (supported: vless, trojan)"),
		             scheme);
		return NULL;
	}
	host = g_uri_get_host (u);
	port = g_uri_get_port (u);
	if (!g_uri_get_user (u) || !host || !*host || port <= 0) {
		g_set_error (
		    error, XRAY_URI_ERROR, 1, _ ("link must look like %s://ID@HOST:PORT?..."), scheme);
		return NULL;
	}
	cred = g_uri_unescape_string (g_uri_get_user (u), NULL);

	if (g_uri_get_query (u)) {
		params = g_uri_parse_params (g_uri_get_query (u), -1, "&", G_URI_PARAMS_NONE, error);
		if (!params)
			return NULL;
	} else {
		params = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	}

	outbound = json_object_new ();
	settings = json_object_new ();
	server = json_object_new ();
	json_object_set_string_member (outbound, "protocol", scheme);
	json_object_set_string_member (outbound, "tag", "proxy");
	json_object_set_string_member (server, "address", host);
	json_object_set_int_member (server, "port", port);

	if (g_str_equal (scheme, "vless")) {
		JsonArray *users = json_array_new ();
		JsonObject *user = json_object_new ();
		JsonArray *vnext = json_array_new ();
		json_object_set_string_member (user, "id", cred);
		json_object_set_string_member (user, "encryption", param (params, "encryption") ?: "none");
		set_str_if (user, "flow", param (params, "flow"));
		json_array_add_object_element (users, user);
		json_object_set_array_member (server, "users", users);
		json_array_add_object_element (vnext, server);
		json_object_set_array_member (settings, "vnext", vnext);
	} else { /* trojan */
		JsonArray *servers = json_array_new ();
		json_object_set_string_member (server, "password", cred);
		set_str_if (server, "flow", param (params, "flow"));
		json_array_add_object_element (servers, server);
		json_object_set_array_member (settings, "servers", servers);
		/* trojan defaults to TLS when security is not given */
		if (!param (params, "security"))
			g_hash_table_insert (params, g_strdup ("security"), g_strdup ("tls"));
	}
	json_object_set_object_member (outbound, "settings", settings);

	ss = json_object_new ();
	json_object_set_object_member (outbound, "streamSettings", ss);
	if (!build_stream_settings (ss, params, host, error)) {
		json_object_unref (outbound);
		return NULL;
	}

	root = json_node_new (JSON_NODE_OBJECT);
	conf = json_object_new ();
	outbounds = json_array_new ();
	json_array_add_object_element (outbounds, outbound);
	json_object_set_array_member (conf, "outbounds", outbounds);
	json_node_take_object (root, conf);

	if (out_name)
		*out_name =
		    g_uri_get_fragment (u) ? g_uri_unescape_string (g_uri_get_fragment (u), NULL) : NULL;
	if (out_server)
		*out_server = strchr (host, ':') ? g_strdup_printf ("[%s]:%d", host, port)
		                                 : g_strdup_printf ("%s:%d", host, port);
	return json_to_string (root, FALSE);
}

static JsonObject *
object_member (JsonObject *o, const char *member)
{
	JsonNode *n = o ? json_object_get_member (o, member) : NULL;
	return n && JSON_NODE_HOLDS_OBJECT (n) ? json_node_get_object (n) : NULL;
}

/* A non-empty string "address": dns has the DNS server there and wireguard
 * an array of local addresses, neither of which is a proxy server. */
static gboolean
has_address (JsonObject *o)
{
	JsonNode *n = json_object_get_member (o, "address");
	return n && JSON_NODE_HOLDS_VALUE (n) && json_node_get_value_type (n) == G_TYPE_STRING
	       && *json_node_get_string (n);
}

JsonObject *
xray_outbound_server (JsonObject *outbound)
{
	JsonObject *settings = object_member (outbound, "settings");

	static const char *const local[] = { "freedom", "blackhole", "dns", "loopback", NULL };

	if (!settings
	    || g_strv_contains (local,
	                        json_object_get_string_member_with_default (outbound, "protocol", "")))
		return NULL;
	for (const char *const *k = (const char *const[]) { "vnext", "servers", NULL }; *k; k++) {
		JsonNode *n = json_object_get_member (settings, *k);
		if (n && JSON_NODE_HOLDS_ARRAY (n) && json_array_get_length (json_node_get_array (n)) > 0) {
			JsonNode *e = json_array_get_element (json_node_get_array (n), 0);
			if (JSON_NODE_HOLDS_OBJECT (e) && has_address (json_node_get_object (e)))
				return json_node_get_object (e);
		}
	}
	return has_address (settings) ? settings : NULL;
}

int
xray_config_proxy_index (JsonArray *outbounds)
{
	for (guint i = 0; outbounds && i < json_array_get_length (outbounds); i++) {
		JsonNode *n = json_array_get_element (outbounds, i);
		JsonObject *o = JSON_NODE_HOLDS_OBJECT (n) ? json_node_get_object (n) : NULL;

		if (o && xray_outbound_server (o))
			return (int) i;
	}
	return -1;
}

char *
xray_config_normalize_json (const char *json, char **out_server, GError **error)
{
	g_autoptr (JsonParser) parser = json_parser_new ();
	JsonNode *root;
	JsonObject *conf;
	JsonArray *outbounds;

	if (!json_parser_load_from_data (parser, json, -1, error))
		return NULL;
	root = json_parser_get_root (parser);
	if (!root || !JSON_NODE_HOLDS_OBJECT (root)) {
		g_set_error (error, XRAY_URI_ERROR, 1, _ ("top level is not a JSON object"));
		return NULL;
	}
	conf = json_node_get_object (root);
	if (!json_object_has_member (conf, "outbounds")
	    || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (conf, "outbounds"))
	    || json_array_get_length (outbounds = json_object_get_array_member (conf, "outbounds"))
	           == 0) {
		g_set_error (error, XRAY_URI_ERROR, 1, _ ("config has no outbounds"));
		return NULL;
	}
	json_object_remove_member (conf, "inbounds");

	if (out_server) {
		int i = xray_config_proxy_index (outbounds);
		JsonObject *sv =
		    i >= 0 ? xray_outbound_server (json_array_get_object_element (outbounds, i)) : NULL;
		const char *a =
		    sv ? json_object_get_string_member_with_default (sv, "address", NULL) : NULL;

		*out_server = a ? g_strdup_printf (strchr (a, ':') ? "[%s]:%" G_GINT64_FORMAT
		                                                   : "%s:%" G_GINT64_FORMAT,
		                                   a,
		                                   json_object_get_int_member_with_default (sv, "port", 0))
		                : NULL;
	}
	return json_to_string (root, FALSE);
}
