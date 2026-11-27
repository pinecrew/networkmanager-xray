/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "xray-policy.h"

#include <glib/gi18n-lib.h>
#include <json-glib/json-glib.h>
#include <string.h>

#define POLICY_ERROR (g_quark_from_static_string ("xray-policy-error"))

gboolean
xray_policy_check_tun_name (const char *name, GError **error)
{
	gsize n = name ? strlen (name) : 0;

	if (n == 0 || n > 15 || g_str_equal (name, ".") || g_str_equal (name, "..")
	    || strspn (name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")
	           != n) {
		g_set_error (error,
		             POLICY_ERROR,
		             1,
		             _ ("invalid tun-name '%s': use up to 15 letters, digits, '_', '.', '-'"),
		             name ? name : "");
		return FALSE;
	}
	return TRUE;
}

static gboolean
is_socket_path (const char *s)
{
	return s && (s[0] == '/' || s[0] == '@');
}

/* sockopt members that need CAP_NET_ADMIN, which Xray keeps for the TUN
 * device: SO_MARK steers past policy routing and firewall marks, IP_TRANSPARENT
 * sends from addresses that are not the host's. */
static gboolean
check_sockopt (JsonObject *so, const char *where, GError **error)
{
	JsonNode *mark = json_object_get_member (so, "mark");
	JsonNode *tproxy = json_object_get_member (so, "tproxy");

	if (mark
	    && !(JSON_NODE_HOLDS_VALUE (mark) && json_node_get_value_type (mark) == G_TYPE_INT64
	         && json_node_get_int (mark) == 0)) {
		g_set_error (error,
		             POLICY_ERROR,
		             5,
		             _ ("%s: sockopt.mark is not allowed in a private connection"),
		             where);
		return FALSE;
	}
	if (tproxy
	    && !(JSON_NODE_HOLDS_VALUE (tproxy) && json_node_get_value_type (tproxy) == G_TYPE_STRING
	         && g_str_equal (json_node_get_string (tproxy), "off"))) {
		g_set_error (error,
		             POLICY_ERROR,
		             5,
		             _ ("%s: sockopt.tproxy is not allowed in a private connection"),
		             where);
		return FALSE;
	}
	return TRUE;
}

/* Walk every object below node; complain about "address" members that are
 * socket paths and about privileged sockopt settings, whatever protocol or
 * nesting they sit in. */
static gboolean
walk (JsonNode *node, const char *where, GError **error)
{
	if (JSON_NODE_HOLDS_ARRAY (node)) {
		JsonArray *a = json_node_get_array (node);
		for (guint i = 0; i < json_array_get_length (a); i++)
			if (!walk (json_array_get_element (a, i), where, error))
				return FALSE;
	} else if (JSON_NODE_HOLDS_OBJECT (node)) {
		JsonObjectIter it;
		const char *key;
		JsonNode *val;
		json_object_iter_init (&it, json_node_get_object (node));
		while (json_object_iter_next (&it, &key, &val)) {
			if (g_str_equal (key, "address") && JSON_NODE_HOLDS_VALUE (val)
			    && json_node_get_value_type (val) == G_TYPE_STRING
			    && is_socket_path (json_node_get_string (val))) {
				g_set_error (
				    error,
				    POLICY_ERROR,
				    2,
				    _ ("%s: unix socket address '%s' is not allowed in a private connection"),
				    where,
				    json_node_get_string (val));
				return FALSE;
			}
			if (g_str_equal (key, "sockopt") && JSON_NODE_HOLDS_OBJECT (val)
			    && !check_sockopt (json_node_get_object (val), where, error))
				return FALSE;
			if (!walk (val, where, error))
				return FALSE;
		}
	}
	return TRUE;
}

gboolean
xray_policy_check_config (const char *json, GError **error)
{
	g_autoptr (JsonParser) p = json_parser_new ();
	JsonObject *root;

	if (!json_parser_load_from_data (p, json, -1, error))
		return FALSE;
	if (!JSON_NODE_HOLDS_OBJECT (json_parser_get_root (p))) {
		g_set_error_literal (error, POLICY_ERROR, 3, _ ("config is not a JSON object"));
		return FALSE;
	}
	root = json_node_get_object (json_parser_get_root (p));
	if (json_object_has_member (root, "outbounds")
	    && !walk (json_object_get_member (root, "outbounds"), "outbounds", error))
		return FALSE;
	return TRUE;
}

gboolean
xray_policy_check_sites (char **sites, GError **error)
{
	for (char **s = sites; s && *s; s++) {
		g_autofree char *l = g_ascii_strdown (*s, -1);
		/* "ext:FILE:TAG", and the older "ext-domain:"/"ext-ip:" spellings */
		if (g_str_has_prefix (l, "ext:") || g_str_has_prefix (l, "ext-")) {
			g_set_error (error,
			             POLICY_ERROR,
			             4,
			             _ ("split-sites: '%s' loads a file; not allowed in a private connection"),
			             *s);
			return FALSE;
		}
	}
	return TRUE;
}
