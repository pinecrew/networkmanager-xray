/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "xray-geodata.h"

#include "nm-service-defines.h"

/* geosite.dat and geoip.dat are protobuf messages of the same shape:
 *   message GeoSiteList { repeated GeoSite entry = 1; }
 *   message GeoSite     { string country_code = 1; ... }
 * (GeoIPList / GeoIP likewise). Only the names are read; the rest is skipped. */

static gboolean
read_varint (const guint8 **p, const guint8 *end, guint64 *out)
{
	guint64 v = 0;
	for (int shift = 0; shift < 64 && *p < end; shift += 7) {
		guint8 b = *(*p)++;
		v |= (guint64) (b & 0x7f) << shift;
		if (!(b & 0x80)) {
			*out = v;
			return TRUE;
		}
	}
	return FALSE;
}

/* Skip a field of the given wire type; FALSE on malformed data. */
static gboolean
skip_field (const guint8 **p, const guint8 *end, guint wire)
{
	guint64 n;
	switch (wire) {
	case 0:
		return read_varint (p, end, &n);
	case 1:
		n = 8;
		break;
	case 2:
		if (!read_varint (p, end, &n))
			return FALSE;
		break;
	case 5:
		n = 4;
		break;
	default:
		return FALSE;
	}
	if (n > (guint64) (end - *p))
		return FALSE;
	*p += n;
	return TRUE;
}

static int
cmp_str (gconstpointer a, gconstpointer b)
{
	return g_strcmp0 (*(char *const *) a, *(char *const *) b);
}

GStrv
xray_geodata_parse (const guint8 *data, gsize len)
{
	const guint8 *p = data, *end = data + len;
	g_autoptr (GPtrArray) names = g_ptr_array_new_with_free_func (g_free);
	GStrvBuilder *b;

	while (p < end) {
		guint64 key, n;
		if (!read_varint (&p, end, &key))
			return NULL;
		if (key != ((1 << 3) | 2)) { /* not an entry */
			if (!skip_field (&p, end, key & 7))
				return NULL;
			continue;
		}
		if (!read_varint (&p, end, &n) || n > (guint64) (end - p))
			return NULL;

		const guint8 *q = p, *qend = p + n;
		p = qend;
		while (q < qend) {
			guint64 k, m;
			if (!read_varint (&q, qend, &k))
				return NULL;
			if (k != ((1 << 3) | 2)) {
				if (!skip_field (&q, qend, k & 7))
					return NULL;
				continue;
			}
			if (!read_varint (&q, qend, &m) || m > (guint64) (qend - q))
				return NULL;
			if (m > 0 && g_utf8_validate ((const char *) q, m, NULL))
				g_ptr_array_add (names, g_ascii_strdown ((const char *) q, m));
			break; /* name found, rest of the entry is data */
		}
	}

	g_ptr_array_sort (names, cmp_str);
	b = g_strv_builder_new ();
	for (guint i = 0; i < names->len; i++)
		if (i == 0 || g_strcmp0 (names->pdata[i], names->pdata[i - 1]) != 0)
			g_strv_builder_add (b, names->pdata[i]);
	return g_strv_builder_unref_to_strv (b);
}

GStrv
xray_geodata_list (const char *path)
{
	g_autoptr (GMappedFile) f = g_mapped_file_new (path, FALSE, NULL);
	if (!f)
		return NULL;
	return xray_geodata_parse ((const guint8 *) g_mapped_file_get_contents (f),
	                           g_mapped_file_get_length (f));
}

const char *
xray_geodata_dir (const char *const *dirs)
{
	static const char *const defaults[] = { NM_XRAY_ASSET_DIRS, NULL };

	if (!dirs)
		dirs = defaults;
	for (const char *const *d = dirs; *d; d++) {
		g_autofree char *site = g_build_filename (*d, "geosite.dat", NULL);
		g_autofree char *ip = g_build_filename (*d, "geoip.dat", NULL);

		if (g_file_test (site, G_FILE_TEST_IS_REGULAR) || g_file_test (ip, G_FILE_TEST_IS_REGULAR))
			return *d;
	}
	return dirs[0];
}
