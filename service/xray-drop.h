/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <glib.h>
#include <sys/types.h>

typedef struct {
	uid_t uid;
	gid_t gid;
} XrayDropCreds;

/* A GSpawnChildSetupFunc (data: XrayDropCreds*): runs between fork and exec,
 * switches to uid/gid keeping only CAP_NET_ADMIN (to create the TUN device),
 * and sets no_new_privs. Exits the child with 126 if any step fails. Since
 * Linux 5.7, binding a socket to the uplink needs no capability. */
void xray_drop_privileges (gpointer data);
