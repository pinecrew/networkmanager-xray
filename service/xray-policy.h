/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* Checks for connections whose settings an unprivileged user may edit
 * (private connections: connection.permissions is set). The plugin runs as
 * root, so nothing in such a connection may name a file or program for it,
 * and Xray itself runs as an unprivileged user. */
#pragma once

#include <glib.h>

/* A TUN device name: 1-15 of [A-Za-z0-9_.-], not "." or "..". */
gboolean xray_policy_check_tun_name (const char *name, GError **error);

/* Refuse what file permissions do not cover once Xray runs unprivileged:
 * unix socket addresses (abstract "@..." sockets have no permissions at all)
 * and sockopt.mark / sockopt.tproxy (they use Xray's CAP_NET_ADMIN) anywhere
 * under "outbounds". */
gboolean xray_policy_check_config (const char *json, GError **error);

/* Split-sites entries that load files: "ext:FILE:TAG" and friends. */
gboolean xray_policy_check_sites (char **sites, GError **error);
