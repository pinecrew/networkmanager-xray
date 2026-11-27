/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* test-uri LINK: print the Xray config generated from a share link.
 * Exit 1 with the error on stderr if the link is rejected. */

#include "xray-uri.h"

#include <stdio.h>

int
main (int argc, char **argv)
{
	GError *error = NULL;
	g_autofree char *name = NULL;
	g_autofree char *server = NULL;
	g_autofree char *json;

	if (argc != 2) {
		fprintf (stderr, "usage: %s LINK\n", argv[0]);
		return 2;
	}
	json = xray_config_from_uri (argv[1], &name, &server, &error);
	if (!json) {
		fprintf (stderr, "%s\n", error->message);
		g_error_free (error);
		return 1;
	}
	fprintf (stderr, "name=%s server=%s\n", name ? name : "(none)", server);
	printf ("%s\n", json);
	return 0;
}
