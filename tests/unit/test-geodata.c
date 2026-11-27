/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* Unit tests for xray-geodata.c: list names from geosite.dat / geoip.dat,
 * on synthetic data so no .dat files need to be installed. */
#include "xray-geodata.h"

#include <stdio.h>
#include <string.h>

static int fails;

#define CHECK(cond, ...)                                                                           \
	do {                                                                                           \
		if (cond)                                                                                  \
			printf ("ok    ");                                                                     \
		else {                                                                                     \
			printf ("FAIL  ");                                                                     \
			fails++;                                                                               \
		}                                                                                          \
		printf (__VA_ARGS__);                                                                      \
		printf ("\n");                                                                             \
	} while (0)

int
main (void)
{
	/* entry{ code "CN", field 2 bytes }, entry{ field 3 varint, code "RU" }, entry{ code "CN" } */
	static const guint8 ok[] = {
		0x0a, 0x08, 0x0a, 0x02, 'C', 'N', 0x12, 0x02, 0x01, 0x02, 0x0a, 0x06,
		0x18, 0x01, 0x0a, 0x02, 'R', 'U', 0x0a, 0x04, 0x0a, 0x02, 'C',  'N',
	};
	static const guint8 truncated[] = { 0x0a, 0x08, 0x0a, 0x02, 'C' };
	g_auto (GStrv) l = xray_geodata_parse (ok, sizeof ok);
	g_auto (GStrv) bad = xray_geodata_parse (truncated, sizeof truncated);
	g_auto (GStrv) none = xray_geodata_list ("/nonexistent/geosite.dat");

	CHECK (l && g_strv_length (l) == 2 && !strcmp (l[0], "cn") && !strcmp (l[1], "ru"),
	       "synthetic list -> cn ru");
	CHECK (bad == NULL, "truncated data rejected");
	CHECK (none == NULL, "missing file -> NULL");

	return fails ? 1 : 0;
}
