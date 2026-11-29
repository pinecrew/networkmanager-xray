/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "xray-split.h"
#include "xray-uri.h"

#include <arpa/inet.h>
#include <glib/gi18n-lib.h>
#include <string.h>

G_DEFINE_QUARK (xray - split - error - quark, xray_split_error)
#define XRAY_SPLIT_ERROR (xray_split_error_quark ())

static GStrv
split_list (const char *s)
{
	GStrvBuilder *b = g_strv_builder_new ();
	g_auto (GStrv) parts = g_regex_split_simple ("[\\s,;]+", s ? s : "", 0, 0);

	for (char **p = parts; *p; p++)
		if (**p)
			g_strv_builder_add (b, *p);
	return g_strv_builder_end (b);
}

static gboolean
is_ip_or_cidr (const char *s)
{
	g_autofree char *copy = g_strdup (s);
	char *slash = strchr (copy, '/');
	unsigned char buf[16];

	if (slash)
		*slash = '\0';
	return inet_pton (AF_INET, copy, buf) == 1 || inet_pton (AF_INET6, copy, buf) == 1;
}

gboolean
xray_split_parse (
    const char *mode, const char *sites, const char *apps, XraySplit *out, GError **error)
{
	GStrvBuilder *doms = g_strv_builder_new ();
	GStrvBuilder *ips = g_strv_builder_new ();
	g_auto (GStrv) list = NULL;

	memset (out, 0, sizeof *out);
	if (!mode || !*mode || g_str_equal (mode, "off"))
		out->mode = XRAY_SPLIT_OFF;
	else if (g_str_equal (mode, "exclude"))
		out->mode = XRAY_SPLIT_EXCLUDE;
	else if (g_str_equal (mode, "include"))
		out->mode = XRAY_SPLIT_INCLUDE;
	else {
		g_set_error (error,
		             XRAY_SPLIT_ERROR,
		             1,
		             _ ("split-mode must be off, exclude or include, not '%s'"),
		             mode);
		g_strv_builder_unref (doms);
		g_strv_builder_unref (ips);
		return FALSE;
	}

	list = split_list (sites);
	for (char **p = list; *p; p++) {
		const char *e = *p;
		if (g_str_has_prefix (e, "geoip:") || is_ip_or_cidr (e))
			g_strv_builder_add (ips, e);
		else if (g_str_has_prefix (e, "geosite:") || g_str_has_prefix (e, "domain:")
		         || g_str_has_prefix (e, "full:") || g_str_has_prefix (e, "regexp:")
		         || g_str_has_prefix (e, "keyword:") || g_str_has_prefix (e, "ext:"))
			g_strv_builder_add (doms, e);
		else {
			/* bare "example.com" or "*.example.com": the domain and its subdomains */
			const char *d = g_str_has_prefix (e, "*.") ? e + 2 : e;
			g_autofree char *v = g_strdup_printf ("domain:%s", d);
			g_strv_builder_add (doms, v);
		}
	}
	out->domains = g_strv_builder_end (doms);
	out->ips = g_strv_builder_end (ips);
	out->apps = split_list (apps);
	return TRUE;
}

void
xray_split_clear (XraySplit *split)
{
	g_clear_pointer (&split->domains, g_strfreev);
	g_clear_pointer (&split->ips, g_strfreev);
	g_clear_pointer (&split->apps, g_strfreev);
	split->mode = XRAY_SPLIT_OFF;
}

gboolean
xray_split_has_sites (const XraySplit *s)
{
	return s->mode != XRAY_SPLIT_OFF && ((s->domains && *s->domains) || (s->ips && *s->ips));
}

gboolean
xray_split_has_apps (const XraySplit *s)
{
	return s->mode != XRAY_SPLIT_OFF && s->apps && *s->apps;
}

gboolean
xray_split_kernel_only (const XraySplit *s)
{
	return s->mode == XRAY_SPLIT_INCLUDE && !xray_split_has_sites (s);
}

/*****************************************************************************/

static JsonArray *
strv_to_array (char **v)
{
	JsonArray *a = json_array_new ();
	for (; v && *v; v++)
		json_array_add_string_element (a, *v);
	return a;
}

static JsonObject *
rule (const char *outbound)
{
	JsonObject *r = json_object_new ();
	json_object_set_string_member (r, "type", "field");
	json_object_set_string_member (r, "outboundTag", outbound);
	return r;
}

void
xray_split_apply_routing (JsonObject *conf, const XraySplit *split, const char *app_src_ip)
{
	JsonArray *outbounds, *inbounds, *rules, *new_rules;
	JsonObject *proxy, *routing;
	const char *proxy_tag;
	const char *match_to, *other_to;
	int i;

	if (!xray_split_has_sites (split))
		return; /* apps-only setups are handled in the kernel */

	outbounds = json_object_get_array_member (conf, "outbounds");
	i = xray_config_proxy_index (outbounds);
	if (i < 0)
		return; /* the service rejects such configs */
	proxy = json_array_get_object_element (outbounds, i);
	{
		JsonNode *tag = json_object_get_member (proxy, "tag");

		/* a missing, empty or non-string tag cannot be routed to: name it */
		if (!tag || !JSON_NODE_HOLDS_VALUE (tag) || json_node_get_value_type (tag) != G_TYPE_STRING
		    || !*json_node_get_string (tag))
			json_object_set_string_member (proxy, "tag", XRAY_PROXY_TAG);
	}
	proxy_tag = json_object_get_string_member (proxy, "tag");

	/* direct outbound; the service binds it to the uplink like all others */
	{
		JsonObject *direct = json_object_new ();
		json_object_set_string_member (direct, "tag", XRAY_DIRECT_TAG);
		json_object_set_string_member (direct, "protocol", "freedom");
		json_array_add_object_element (outbounds, direct);
	}

	/* sniff names for domain rules, but keep connecting to the IP the app chose */
	inbounds = json_object_get_array_member (conf, "inbounds");
	for (guint i = 0; inbounds && i < json_array_get_length (inbounds); i++) {
		JsonObject *in = json_array_get_object_element (inbounds, i);
		JsonObject *sn = json_object_new ();
		JsonArray *ov = json_array_new ();
		json_array_add_string_element (ov, "http");
		json_array_add_string_element (ov, "tls");
		json_array_add_string_element (ov, "quic");
		json_object_set_boolean_member (sn, "enabled", TRUE);
		json_object_set_array_member (sn, "destOverride", ov);
		json_object_set_boolean_member (sn, "routeOnly", TRUE);
		json_object_set_object_member (in, "sniffing", sn);
	}

	if (split->mode == XRAY_SPLIT_EXCLUDE) {
		match_to = XRAY_DIRECT_TAG;
		other_to = NULL; /* whatever the config routes unmatched traffic to */
	} else {
		match_to = proxy_tag;
		other_to = XRAY_DIRECT_TAG;
	}

	new_rules = json_array_new ();
	if (split->domains && *split->domains) {
		JsonObject *r = rule (match_to);
		json_object_set_array_member (r, "domain", strv_to_array (split->domains));
		json_array_add_object_element (new_rules, r);
	}
	if (split->ips && *split->ips) {
		JsonObject *r = rule (match_to);
		json_object_set_array_member (r, "ip", strv_to_array (split->ips));
		json_array_add_object_element (new_rules, r);
	}
	if (split->mode == XRAY_SPLIT_INCLUDE && app_src_ip && xray_split_has_apps (split)) {
		JsonObject *r = rule (proxy_tag);
		JsonArray *src = json_array_new ();
		g_autofree char *cidr = g_strdup_printf ("%s/32", app_src_ip);
		json_array_add_string_element (src, cidr);
		json_object_set_array_member (r, "sourceIP", src);
		json_array_add_object_element (new_rules, r);
	}

	/* keep rules the config already had, after ours */
	if (!json_object_has_member (conf, "routing"))
		json_object_set_object_member (conf, "routing", json_object_new ());
	routing = json_object_get_object_member (conf, "routing");
	if (json_object_has_member (routing, "rules")) {
		rules = json_object_get_array_member (routing, "rules");
		for (guint i = 0; i < json_array_get_length (rules); i++)
			json_array_add_element (new_rules, json_node_copy (json_array_get_element (rules, i)));
	}
	if (other_to) {
		JsonObject *r = rule (other_to);
		json_object_set_string_member (r, "network", "tcp,udp");
		json_array_add_object_element (new_rules, r);
	}
	json_object_set_array_member (routing, "rules", new_rules);
}

/*****************************************************************************/

/* systemd unit names escape '-' and others as \xNN */
static char *
unescape_unit (const char *name)
{
	GString *s = g_string_new (NULL);
	for (const char *p = name; *p; p++) {
		if (p[0] == '\\' && p[1] == 'x' && g_ascii_isxdigit (p[2]) && g_ascii_isxdigit (p[3])) {
			g_string_append_c (
			    s, (char) (g_ascii_xdigit_value (p[2]) * 16 + g_ascii_xdigit_value (p[3])));
			p += 3;
		} else
			g_string_append_c (s, *p);
	}
	return g_string_free (s, FALSE);
}

/* "app-<body>.service|.scope|.slice" -> body, else NULL */
static char *
cgroup_body (const char *cgroup_name)
{
	g_autofree char *u = unescape_unit (cgroup_name);
	const char *suffixes[] = { ".service", ".scope", ".slice", NULL };

	if (!g_str_has_prefix (u, "app-"))
		return NULL;
	for (const char *const *sfx = suffixes; *sfx; sfx++)
		if (g_str_has_suffix (u, *sfx))
			return g_strndup (u + 4, strlen (u) - 4 - strlen (*sfx));
	return NULL;
}

static gboolean
boundary (char c)
{
	return c == '\0' || c == '@' || c == '-';
}

/* the id must be a whole '-'/'@'-delimited part of the name:
 * "zen@x", "flatpak-org.mozilla.firefox-1234", "org.kde.kate-1234" */
static gboolean
contains_part (const char *name, const char *id)
{
	gsize n = strlen (id);
	if (!n)
		return FALSE;
	for (const char *p = name; (p = strstr (p, id)); p++)
		if ((p == name || p[-1] == '-') && boundary (p[n]))
			return TRUE;
	return FALSE;
}

/* the id is the first '-'/'@'-delimited part of the name: "kitty-1083-0" */
static gboolean
leading_part (const char *name, const char *id)
{
	gsize n = strlen (id);
	return n && g_str_has_prefix (name, id) && boundary (name[n]);
}

/* "<name>-<more>.scope" outside the "app-" naming -> "<name>-<more>", else NULL.
 * Only scopes: services and slices there are the user's own units. */
static char *
helper_scope_body (const char *cgroup_name)
{
	g_autofree char *u = unescape_unit (cgroup_name);

	if (g_str_has_prefix (u, "app-") || !g_str_has_suffix (u, ".scope") || !strchr (u, '-'))
		return NULL;
	return g_strndup (u, strlen (u) - strlen (".scope"));
}

gboolean
xray_split_cgroup_matches (const char *cgroup_name, const char *app_id)
{
	g_autofree char *body = cgroup_body (cgroup_name);
	g_autofree char *lb = NULL;
	g_autofree char *li = NULL;

	gboolean helper = FALSE;

	if (!app_id || !*app_id)
		return FALSE;
	if (!body) {
		/* Some apps put their children in scopes without the "app-" prefix,
		 * named after themselves: kitty (app-kitty@….service) runs each
		 * window's shell in kitty-<pid>-<n>.scope. */
		body = helper_scope_body (cgroup_name);
		if (!body)
			return FALSE;
		helper = TRUE;
	}
	lb = g_ascii_strdown (body, -1);
	li = g_ascii_strdown (app_id, -1);
	/* "foo.desktop" names the desktop file of app "foo"; but ids like
     * "org.telegram.desktop" end in ".desktop" themselves, so try both */
	if (helper ? leading_part (lb, li) : contains_part (lb, li))
		return TRUE;
	if (g_str_has_suffix (li, ".desktop")) {
		li[strlen (li) - 8] = '\0';
		if (helper ? leading_part (lb, li) : contains_part (lb, li))
			return TRUE;
	}
	/* Apps put helper processes in scopes named by their short name, e.g.
     * ghostty (app-com.mitchellh.ghostty.service) runs each tab's shell in
     * app-ghostty-surface-transient-N.scope: let "com.mitchellh.ghostty"
     * match those through its last component, when the name starts with it. */
	{
		const char *dot = strrchr (li, '.');
		if (dot) {
			const char *last = dot + 1;
			/* only as the leading part of the name ("ghostty-surface-..."), so
             * "com.example.client" does not match "app-foo-client-1.scope" */
			if (strlen (last) >= 3 && !g_str_equal (last, "desktop") && leading_part (lb, last))
				return TRUE;
		}
	}
	return FALSE;
}

char *
xray_split_cgroup_app_id (const char *cgroup_name)
{
	g_autofree char *body = cgroup_body (cgroup_name);
	char *at, *dash;

	if (!body || g_str_has_prefix (body, "dbus-"))
		return NULL; /* D-Bus activated helpers are not apps a user picks */
	if ((at = strchr (body, '@')))
		*at = '\0';
	/* drop a trailing "-<digits>" (scope instance) */
	if ((dash = strrchr (body, '-')) && dash[1]
	    && strspn (dash + 1, "0123456789") == strlen (dash + 1))
		*dash = '\0';
	/* drop launcher prefixes systemd-xdg-autostart/flatpak add */
	if (g_str_has_prefix (body, "flatpak-"))
		return g_strdup (body + 8);
	return g_strdup (body);
}

GStrv
xray_split_list_running_apps (const char *app_slice_dir)
{
	g_autoptr (GDir) dir = g_dir_open (app_slice_dir, 0, NULL);
	g_autoptr (GPtrArray) ids = g_ptr_array_new_with_free_func (g_free);
	GStrvBuilder *b = g_strv_builder_new ();
	const char *name;

	while (dir && (name = g_dir_read_name (dir))) {
		char *id = xray_split_cgroup_app_id (name);
		if (id)
			g_ptr_array_add (ids, id);
	}
	g_ptr_array_sort_values (ids, (GCompareFunc) g_strcmp0);
	for (guint i = 0; i < ids->len; i++)
		if (i == 0 || g_strcmp0 (ids->pdata[i], ids->pdata[i - 1]) != 0)
			g_strv_builder_add (b, ids->pdata[i]);
	return g_strv_builder_end (b);
}
