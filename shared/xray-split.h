/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/* Split tunnelling: the parts that need no privileges, shared by the service,
 * the Plasma plugin and the tests.
 *
 * vpn.data keys:
 *   split-mode   off (default) | exclude | include
 *   split-sites  domains, geosite:NAME, IPs/CIDRs, geoip:CC   (space/comma/semicolon separated)
 *   split-apps   application IDs as in systemd app cgroups, e.g. "zen org.telegram.desktop"
 *
 * exclude: listed sites and apps bypass the VPN, everything else uses it.
 * include: only listed sites and apps use the VPN.
 *
 * Sites are matched by Xray (sniffed TLS SNI / HTTP Host / QUIC, or destination IP).
 * Apps are matched by the kernel: nftables marks packets from their cgroups.
 */

#include <glib.h>
#include <json-glib/json-glib.h>

#include "nm-service-defines.h"

G_BEGIN_DECLS

#define XRAY_DIRECT_TAG "nm-xray-direct"
#define XRAY_PROXY_TAG  "nm-xray-proxy" /* given to the proxy outbound if it has no tag */

typedef enum {
	XRAY_SPLIT_OFF = 0,
	XRAY_SPLIT_EXCLUDE,
	XRAY_SPLIT_INCLUDE,
} XraySplitMode;

typedef struct {
	XraySplitMode mode;
	GStrv domains; /* Xray "domain" rule entries (domain:, full:, geosite:, ...) */
	GStrv ips;     /* Xray "ip" rule entries (CIDR, geoip:) */
	GStrv apps;    /* application IDs */
} XraySplit;

/* Parse vpn.data values (any may be NULL). Unknown mode -> error. */
gboolean xray_split_parse (
    const char *mode, const char *sites, const char *apps, XraySplit *out, GError **error);
void xray_split_clear (XraySplit *split);

gboolean xray_split_has_sites (const XraySplit *split);
gboolean xray_split_has_apps (const XraySplit *split);

/* include mode with apps but no sites: done entirely in the kernel, the VPN is
 * not the default route and only marked traffic enters the tunnel. */
gboolean xray_split_kernel_only (const XraySplit *split);

/* Add sniffing, the direct outbound and routing rules to an Xray config.
 * The proxy is the outbound xray_config_proxy_index() picks; it is tagged
 * XRAY_PROXY_TAG if it has no tag.
 * app_src_ip: in include mode with sites, marked app traffic arrives from this
 *             address (SNAT) and is routed to the proxy. May be NULL. */
void xray_split_apply_routing (JsonObject *conf, const XraySplit *split, const char *app_src_ip);

/* Does an app cgroup directory name (e.g. "app-zen@e7274.service",
 * "app-flatpak-org.mozilla.firefox-1234.scope") belong to application id? */
gboolean xray_split_cgroup_matches (const char *cgroup_name, const char *app_id);

/* Application ID shown for an app cgroup name, or NULL if it isn't one.
 * "app-zen@e7274.service" -> "zen", "app-org.kde.kate-1234.scope" -> "org.kde.kate" */
char *xray_split_cgroup_app_id (const char *cgroup_name);

/* App IDs currently running in app_slice_dir (sorted, unique). */
GStrv xray_split_list_running_apps (const char *app_slice_dir);

G_END_DECLS
