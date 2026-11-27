/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/* Read the list names out of Xray's geosite.dat / geoip.dat, so the editor can
 * offer them for geosite:NAME and geoip:CC entries. */

#include <glib.h>

G_BEGIN_DECLS

/* List names in a GeoSiteList/GeoIPList protobuf (lowercase, sorted, unique).
 * Returns NULL if the data is not such a list. */
GStrv xray_geodata_parse (const guint8 *data, gsize len);

/* Same, for a file; NULL if it cannot be read or parsed. */
GStrv xray_geodata_list (const char *path);

G_END_DECLS
