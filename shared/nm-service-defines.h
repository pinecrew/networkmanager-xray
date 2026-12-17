/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

/* Names shared by the service, the libnm editor plugin and the Plasma plugin. */

#define NM_VPN_SERVICE_TYPE_XRAY "org.freedesktop.NetworkManager.xray"
#define NM_DBUS_SERVICE_XRAY     "org.freedesktop.NetworkManager.xray"

/* vpn.data keys */
#define NM_XRAY_KEY_CONFIG      "config"      /* Xray client JSON config file, read by root */
#define NM_XRAY_KEY_XRAY_PATH   "xray-path"   /* default: /usr/bin/xray, /usr/local/bin/xray */
#define NM_XRAY_KEY_TUN_NAME    "tun-name"    /* default: xray0 */
#define NM_XRAY_KEY_MTU         "mtu"         /* default: 1500 */
#define NM_XRAY_KEY_ADDRESS     "address"     /* tun IPv4 address/prefix, default: 172.19.0.1/30 */
#define NM_XRAY_KEY_DNS         "dns"         /* comma-separated IPv4 DNS, default: 1.1.1.1 */
#define NM_XRAY_KEY_BIND_UPLINK "bind-uplink" /* yes (default) / no: SO_BINDTODEVICE outbounds */
#define NM_XRAY_KEY_SERVER      "server"      /* "host:port", for display only */
#define NM_XRAY_KEY_SPLIT_MODE  "split-mode"  /* off (default) | exclude | include */
#define NM_XRAY_KEY_SPLIT_SITES "split-sites" /* domains, geosite:NAME, IPs/CIDRs, geoip:CC */
#define NM_XRAY_KEY_SPLIT_APPS  "split-apps"  /* application IDs, as in systemd app cgroups */

/* vpn.secrets keys */
#define NM_XRAY_KEY_CONFIG_JSON "config-json" /* Xray client config inline (set by import) */

/* Where geosite.dat and geoip.dat are looked for, in order: Xray's own assets,
 * then the v2ray-geoip / v2ray-domain-list-community packages. */
#define NM_XRAY_ASSET_DIRS "/usr/share/xray", "/usr/share/v2ray"
