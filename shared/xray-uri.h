/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/* Convert a share link (vless://, trojan://) to an Xray client config
 * (JSON text with a single proxy outbound, no inbounds).
 *
 * out_name:   the link's #fragment (URL-decoded), or NULL if it had none
 * out_server: "host:port" for display
 */
char *xray_config_from_uri (const char *uri, char **out_name, char **out_server, GError **error);

/* Validate an Xray JSON config: must be an object with a non-empty
 * "outbounds" array. Returns it re-serialized compactly, inbounds removed. */
char *xray_config_normalize_json (const char *json, char **out_server, GError **error);

/* The object holding an outbound's server "address" (a non-empty string):
 * settings.vnext[0], settings.servers[0] or, in the flat layout, settings
 * itself. NULL for local outbounds (freedom, blackhole, dns, loopback) and
 * for those without such an address (e.g. wireguard). */
JsonObject *xray_outbound_server (JsonObject *outbound);

/* Index of the proxy outbound: the first one xray_outbound_server() accepts.
 * The service pins it, split tunnelling routes to it and the Plasma overview
 * shows it. -1 if there is none. */
int xray_config_proxy_index (JsonArray *outbounds);

#define XRAY_URI_ERROR (xray_uri_error_quark ())
GQuark xray_uri_error_quark (void);

G_END_DECLS
