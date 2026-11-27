/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "xray-import.h"
#include "xray-uri.h"

#include <glib/gi18n-lib.h>
#include <string.h>

char *
xray_config_from_text (const char *text, char **out_name, char **out_server, GError **error)
{
	GError *local = NULL;
	char *json;

	if (out_name)
		*out_name = NULL;
	while (*text && g_ascii_isspace (*text))
		text++;

	if (*text == '{') {
		json = xray_config_normalize_json (text, out_server, &local);
	} else {
		g_auto (GStrv) lines = g_strsplit (text, "\n", 2);
		json = xray_config_from_uri (lines[0] ? lines[0] : "", out_name, out_server, &local);
	}
	if (!json) {
		g_set_error (error,
		             NM_CONNECTION_ERROR,
		             NM_CONNECTION_ERROR_FAILED,
		             _ ("not an Xray share link or config: %s"),
		             local->message);
		g_error_free (local);
	}
	return json;
}

NMConnection *
xray_import_file (const char *path, GError **error)
{
	g_autofree char *contents = NULL;
	g_autofree char *json = NULL;
	g_autofree char *name = NULL;
	g_autofree char *server = NULL;
	NMConnection *connection;
	NMSettingConnection *s_con;
	NMSettingVpn *s_vpn;
	NMSetting *s_ip4, *s_ip6;

	if (!g_file_get_contents (path, &contents, NULL, error))
		return NULL;
	json = xray_config_from_text (contents, &name, &server, error);
	if (!json)
		return NULL;

	if (!name || !*name) {
		g_autofree char *base = g_path_get_basename (path);
		char *dot = strrchr (base, '.');
		if (dot && dot != base)
			*dot = '\0';
		g_free (name);
		name = g_strdup (base);
	}

	connection = nm_simple_connection_new ();

	s_con = NM_SETTING_CONNECTION (nm_setting_connection_new ());
	g_object_set (s_con,
	              NM_SETTING_CONNECTION_ID,
	              name,
	              NM_SETTING_CONNECTION_TYPE,
	              NM_SETTING_VPN_SETTING_NAME,
	              NULL);
	nm_connection_add_setting (connection, NM_SETTING (s_con));

	s_vpn = NM_SETTING_VPN (nm_setting_vpn_new ());
	g_object_set (s_vpn, NM_SETTING_VPN_SERVICE_TYPE, NM_VPN_SERVICE_TYPE_XRAY, NULL);
	if (server)
		nm_setting_vpn_add_data_item (s_vpn, NM_XRAY_KEY_SERVER, server);
	nm_setting_vpn_add_secret (s_vpn, NM_XRAY_KEY_CONFIG_JSON, json);
	/* system-owned: NetworkManager stores it in the root-only keyfile */
	nm_setting_set_secret_flags (
	    NM_SETTING (s_vpn), NM_XRAY_KEY_CONFIG_JSON, NM_SETTING_SECRET_FLAG_NONE, NULL);
	nm_connection_add_setting (connection, NM_SETTING (s_vpn));

	s_ip4 = nm_setting_ip4_config_new ();
	g_object_set (s_ip4, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP4_CONFIG_METHOD_AUTO, NULL);
	nm_connection_add_setting (connection, s_ip4);

	/* the plugin does not carry IPv6 yet */
	s_ip6 = nm_setting_ip6_config_new ();
	g_object_set (s_ip6, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP6_CONFIG_METHOD_DISABLED, NULL);
	nm_connection_add_setting (connection, s_ip6);

	return connection;
}
