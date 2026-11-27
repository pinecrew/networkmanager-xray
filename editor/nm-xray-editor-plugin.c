/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* libnm-vpn-plugin-xray.so: the libnm side of the plugin.
 *
 * Loaded by nmcli, nm-connection-editor and other libnm clients. It has no
 * GUI editor; it provides import:
 *
 *   nmcli connection import type xray file <FILE>
 *
 * FILE holds either a share link (vless://, trojan://) on its first non-empty
 * line, or an Xray client config in JSON. See xray-import.c.
 */

#include "xray-import.h"

#include <glib/gi18n-lib.h>

#define XRAY_PLUGIN_NAME _ ("Xray (VLESS/Trojan)")
#define XRAY_PLUGIN_DESC _ ("Xray-core client: VLESS, Reality, XTLS-Vision, Trojan")

typedef struct {
	GObject parent;
} XrayEditorPlugin;

typedef struct {
	GObjectClass parent;
} XrayEditorPluginClass;

enum { PROP_0, PROP_NAME, PROP_DESC, PROP_SERVICE };

static void xray_editor_plugin_iface_init (NMVpnEditorPluginInterface *iface);

GType xray_editor_plugin_get_type (void);
G_DEFINE_TYPE_EXTENDED (XrayEditorPlugin,
                        xray_editor_plugin,
                        G_TYPE_OBJECT,
                        0,
                        G_IMPLEMENT_INTERFACE (NM_TYPE_VPN_EDITOR_PLUGIN,
                                               xray_editor_plugin_iface_init))

static NMConnection *
import_from_file (NMVpnEditorPlugin *plugin, const char *path, GError **error)
{
	return xray_import_file (path, error);
}

static NMVpnEditor *
get_editor (NMVpnEditorPlugin *plugin, NMConnection *connection, GError **error)
{
	g_set_error_literal (error,
	                     NM_CONNECTION_ERROR,
	                     NM_CONNECTION_ERROR_FAILED,
	                     _ ("the xray plugin has no GTK editor; use nmcli or Plasma"));
	return NULL;
}

static NMVpnEditorPluginCapability
get_capabilities (NMVpnEditorPlugin *plugin)
{
	return NM_VPN_EDITOR_PLUGIN_CAPABILITY_IMPORT | NM_VPN_EDITOR_PLUGIN_CAPABILITY_NO_EDITOR;
}

static void
get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
	switch (prop_id) {
	case PROP_NAME:
		g_value_set_string (value, XRAY_PLUGIN_NAME);
		break;
	case PROP_DESC:
		g_value_set_string (value, XRAY_PLUGIN_DESC);
		break;
	case PROP_SERVICE:
		g_value_set_string (value, NM_VPN_SERVICE_TYPE_XRAY);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
xray_editor_plugin_init (XrayEditorPlugin *plugin)
{
}

static void
xray_editor_plugin_iface_init (NMVpnEditorPluginInterface *iface)
{
	iface->get_editor = get_editor;
	iface->get_capabilities = get_capabilities;
	iface->import_from_file = import_from_file;
}

static void
xray_editor_plugin_class_init (XrayEditorPluginClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = get_property;
	g_object_class_override_property (object_class, PROP_NAME, NM_VPN_EDITOR_PLUGIN_NAME);
	g_object_class_override_property (object_class, PROP_DESC, NM_VPN_EDITOR_PLUGIN_DESCRIPTION);
	g_object_class_override_property (object_class, PROP_SERVICE, NM_VPN_EDITOR_PLUGIN_SERVICE);
}

G_MODULE_EXPORT NMVpnEditorPlugin *
nm_vpn_editor_plugin_factory (GError **error)
{
	g_return_val_if_fail (!error || !*error, NULL);

	bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
	bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");

	return g_object_new (xray_editor_plugin_get_type (), NULL);
}
