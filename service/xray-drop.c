/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE /* setresuid */
#include "xray-drop.h"

#include <errno.h>
#include <grp.h>
#include <linux/capability.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

void
xray_drop_privileges (gpointer data)
{
	const XrayDropCreds *c = data;
	struct __user_cap_header_struct hdr = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct caps[2] = { { 0 } };

	/* Shrinking the bounding set needs CAP_SETPCAP, which NetworkManager's
     * unit does not grant. It only limits what exec of setuid/file-capability
     * binaries could gain, and no_new_privs below rules that out anyway. */
	for (int cap = 0; cap <= 63; cap++)
		if (cap != CAP_NET_ADMIN)
			prctl (PR_CAPBSET_DROP, cap, 0, 0, 0);

	if (prctl (PR_SET_KEEPCAPS, 1, 0, 0, 0) < 0 || setgroups (0, NULL) < 0
	    || setresgid (c->gid, c->gid, c->gid) < 0 || setresuid (c->uid, c->uid, c->uid) < 0)
		_exit (126);
	caps[0].effective = caps[0].permitted = caps[0].inheritable = 1u << CAP_NET_ADMIN;
	if (syscall (SYS_capset, &hdr, caps) < 0
	    || prctl (PR_CAP_AMBIENT, PR_CAP_AMBIENT_RAISE, CAP_NET_ADMIN, 0, 0) < 0
	    || prctl (PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0
	    || prctl (PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0) < 0)
		_exit (126);
}
