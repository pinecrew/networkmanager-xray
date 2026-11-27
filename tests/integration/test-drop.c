/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* Run as root: spawns /bin/grep through xray_drop_privileges and prints the
 * child's credentials. Used by tests/integration/drop.sh under NetworkManager's
 * capability bounding set. */
#include "xray-drop.h"

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>

int
main (int argc, char **argv)
{
	struct passwd *pw = getpwnam (argc > 1 ? argv[1] : "nobody");
	XrayDropCreds c;
	char *out = NULL;
	int status;
	GError *e = NULL;
	const char *cmd[] = { "/bin/grep",
	                      "-E",
	                      "^(Uid|Gid|Groups|Cap(Inh|Prm|Eff|Amb)|NoNewPrivs)",
	                      "/proc/self/status",
	                      NULL };

	if (!pw)
		return 2;
	c.uid = pw->pw_uid;
	c.gid = pw->pw_gid;
	if (!g_spawn_sync (
	        "/", (char **) cmd, NULL, 0, xray_drop_privileges, &c, &out, NULL, &status, &e)) {
		fprintf (stderr, "spawn: %s\n", e->message);
		return 1;
	}
	fputs (out, stdout);
	printf ("exit=%d\n", WIFEXITED (status) ? WEXITSTATUS (status) : -1);
	return 0;
}
