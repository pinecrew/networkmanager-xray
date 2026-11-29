/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* Unit tests for xray-split.c: cgroup name matching and parsing. */
#include "xray-split.h"
#include "xray-uri.h"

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

static void
match (const char *cg, const char *id, gboolean want)
{
	gboolean got = xray_split_cgroup_matches (cg, id);
	CHECK (got == want, "%-55s %s %s", cg, want ? "matches" : "does not match", id);
}

static void
proxy (const char *outbounds, int want)
{
	g_autoptr (JsonNode) n = json_from_string (outbounds, NULL);
	int got = n ? xray_config_proxy_index (json_node_get_array (n)) : -2;
	CHECK (got == want, "proxy %d (want %d) in %s", got, want, outbounds);
}

static void
appid (const char *cg, const char *want)
{
	g_autofree char *got = xray_split_cgroup_app_id (cg);
	CHECK (g_strcmp0 (got, want) == 0,
	       "%-55s -> %s (want %s)",
	       cg,
	       got ? got : "(null)",
	       want ? want : "(null)");
}

int
main (void)
{
	XraySplit s;
	GError *error = NULL;

	/* real names from a Plasma session */
	match ("app-zen@e727406c3e8a4689986ee2dec5c7a49f.service", "zen", TRUE);
	match ("app-zen@e727406c3e8a4689986ee2dec5c7a49f.service", "Zen", TRUE);
	match ("app-org.telegram.desktop@autostart.service", "org.telegram.desktop", TRUE);
	match ("app-org.telegram.desktop@autostart.service", "org.telegram.desktop.desktop", TRUE);
	match ("app-org.telegram.desktop@autostart.service", "telegram", FALSE);
	match ("app-kitty@ec6c19387b2148339d46b93d7d2a19cc.service", "kitty", TRUE);
	match ("app-org.kde.spectacle.service", "org.kde.spectacle", TRUE);
	match ("app-flatpak-org.mozilla.firefox-12345.scope", "org.mozilla.firefox", TRUE);
	match ("app-org.kde.kate-4242.scope", "org.kde.kate", TRUE);
	match ("app-org.kde.kate-4242.scope", "kate", FALSE);
	match ("app-zenith@x.service", "zen", FALSE);
	match ("app-tg\\x2dws\\x2dproxy@autostart.service", "tg-ws-proxy", TRUE);
	/* helpers in scopes named by the short name (ghostty tabs) */
	match ("app-com.mitchellh.ghostty.service", "com.mitchellh.ghostty", TRUE);
	match ("app-ghostty-surface-transient-162238.scope", "com.mitchellh.ghostty", TRUE);
	match ("app-ghostty-surface-transient-162238.scope", "ghostty", TRUE);
	match ("app-ghosttyx-1.scope", "com.mitchellh.ghostty", FALSE);
	match ("app-desktop-1.scope", "org.telegram.desktop", FALSE);
	match ("app-com.mitchellh.ghostty.service", "ghostty", FALSE);
	/* the last component only matches at the start of the name */
	match ("app-foo-client-1.scope", "com.example.client", FALSE);
	match ("app-client@x.service", "com.example.client", TRUE);
	/* kitty runs each window's shell in kitty-<pid>-<n>.scope, no "app-" */
	match ("kitty-1083-0.scope", "kitty", TRUE);
	match ("kitty-1083-0.scope", "kitty.desktop", TRUE);
	match ("kitty-1083-0.scope", "net.kovidgoyal.kitty", TRUE);
	match ("kittyx-1083-0.scope", "kitty", FALSE);
	match ("foo-kitty-1.scope", "kitty", FALSE);
	match ("kitty-1083-0.service", "kitty", FALSE);
	match ("kitty.scope", "kitty", FALSE);
	match ("drkonqi-coredump-launcher@1-4407-0.service", "drkonqi", FALSE);
	appid ("kitty-1083-0.scope", NULL);
	match ("session.slice", "zen", FALSE);
	match ("cgroup.procs", "zen", FALSE);

	appid ("app-zen@e727406c3e8a4689986ee2dec5c7a49f.service", "zen");
	appid ("app-org.telegram.desktop@autostart.service", "org.telegram.desktop");
	appid ("app-org.kde.kate-4242.scope", "org.kde.kate");
	appid ("app-flatpak-org.mozilla.firefox-12345.scope", "org.mozilla.firefox");
	appid ("app-org.kde.spectacle.service", "org.kde.spectacle");
	appid ("app-dbus\\x2d:1.2\\x2dorg.kde.kwalletd6.slice", NULL);
	appid ("cgroup.events", NULL);

	/* the proxy is the first outbound with a real server address */
	proxy ("[{\"protocol\":\"dns\",\"settings\":{\"address\":\"1.1.1.1\",\"port\":53}},"
	       "{\"protocol\":\"vless\",\"settings\":{\"vnext\":[{\"address\":\"1.2.3.4\"}]}}]",
	       1);
	proxy ("[{\"protocol\":\"wireguard\",\"settings\":{\"address\":[\"10.0.0.2/32\"]}},"
	       "{\"protocol\":\"trojan\",\"settings\":{\"servers\":[{\"address\":\"h\"}]}}]",
	       1);
	proxy ("[{\"protocol\":\"freedom\",\"settings\":{\"address\":\"x\"}},"
	       "{\"protocol\":\"vless\",\"settings\":{\"address\":\"\"}},"
	       "{\"protocol\":\"vless\",\"settings\":{\"address\":\"h\",\"port\":1}}]",
	       2);
	proxy ("[{\"protocol\":\"blackhole\"}]", -1);

	/* an empty proxy tag is replaced, so the rules have somewhere to go */
	{
		g_autoptr (JsonNode) n = json_from_string (
		    "{\"inbounds\":[],\"outbounds\":[{\"tag\":\"\",\"protocol\":\"vless\","
		    "\"settings\":{\"address\":\"h\"}}]}",
		    NULL);
		g_autofree char *out = NULL;

		xray_split_parse ("include", "example.com", NULL, &s, NULL);
		xray_split_apply_routing (json_node_get_object (n), &s, NULL);
		xray_split_clear (&s);
		out = json_to_string (n, FALSE);
		CHECK (strstr (out, "\"outboundTag\":\"" XRAY_PROXY_TAG "\"") != NULL
		           && !strstr (out, "\"outboundTag\":\"\""),
		       "empty proxy tag replaced: %s",
		       out);
	}

	CHECK (xray_split_parse ("exclude",
	                         "example.com, *.ru.example 10.0.0.0/8;geoip:ru geosite:category-ads "
	                         "full:a.b 2001:db8::/32",
	                         "zen org.telegram.desktop",
	                         &s,
	                         &error),
	       "parse exclude list");
	{
		g_autofree char *d = g_strjoinv (" ", s.domains);
		g_autofree char *i = g_strjoinv (" ", s.ips);
		g_autofree char *a = g_strjoinv (" ", s.apps);
		CHECK (
		    g_str_equal (d, "domain:example.com domain:ru.example geosite:category-ads full:a.b"),
		    "domains: %s",
		    d);
		CHECK (g_str_equal (i, "10.0.0.0/8 geoip:ru 2001:db8::/32"), "ips: %s", i);
		CHECK (g_str_equal (a, "zen org.telegram.desktop"), "apps: %s", a);
		CHECK (!xray_split_kernel_only (&s), "exclude is not kernel-only");
	}
	xray_split_clear (&s);

	CHECK (xray_split_parse ("include", "", "zen", &s, NULL) && xray_split_kernel_only (&s),
	       "include + apps only is kernel-only");
	xray_split_clear (&s);
	CHECK (xray_split_parse (NULL, "a.com", "zen", &s, NULL) && !xray_split_has_sites (&s)
	           && !xray_split_has_apps (&s),
	       "mode off ignores lists");
	xray_split_clear (&s);
	CHECK (!xray_split_parse ("sometimes", NULL, NULL, &s, &error),
	       "bad mode rejected: %s",
	       error ? error->message : "");
	g_clear_error (&error);

	return fails ? 1 : 0;
}
