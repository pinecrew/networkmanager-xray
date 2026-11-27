/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <NetworkManager.h>

#include "nm-service-defines.h"

G_BEGIN_DECLS

/* text: a share link (vless://, trojan://) on its first non-empty line, or an
 * Xray client config in JSON. Returns the normalized Xray config JSON. */
char *xray_config_from_text (const char *text, char **out_name, char **out_server, GError **error);

/* Build a complete NM connection (connection, vpn, ipv4, ipv6 settings) from
 * a file holding a share link or Xray JSON config. The config is stored as the
 * system-owned secret vpn.secrets.config-json. */
NMConnection *xray_import_file (const char *path, GError **error);

G_END_DECLS
