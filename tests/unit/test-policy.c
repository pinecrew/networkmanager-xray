/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* Checks applied to private connections. */
#include "xray-policy.h"

#include <stdio.h>

static int fails;

static void
check (gboolean got, gboolean want, const char *what, GError *error)
{
	printf ("%s  %-62s %s%s%s\n",
	        got == want ? "ok   " : "FAIL ",
	        what,
	        want ? "accepted" : "rejected",
	        error ? ": " : "",
	        error ? error->message : "");
	if (got != want)
		fails++;
}

static void
tun (const char *name, gboolean want)
{
	GError *e = NULL;
	char what[80];
	snprintf (what, sizeof what, "tun-name '%s'", name);
	gboolean got = xray_policy_check_tun_name (name, &e);
	check (got, want, what, e);
	g_clear_error (&e);
}

static void
conf (const char *what, const char *json, gboolean want)
{
	GError *e = NULL;
	gboolean got = xray_policy_check_config (json, &e);
	check (got, want, what, e);
	g_clear_error (&e);
}

static void
sites (const char *what, const char *list, gboolean want)
{
	GError *e = NULL;
	g_auto (GStrv) v = g_strsplit (list, " ", -1);
	gboolean got = xray_policy_check_sites (v, &e);
	check (got, want, what, e);
	g_clear_error (&e);
}

int
main (void)
{
	tun ("xray0", TRUE);
	tun ("my_vpn.1-a", TRUE);
	tun ("", FALSE);
	tun ("..", FALSE);
	tun ("abcdefghijklmnop", FALSE); /* 16 */
	tun ("x/../y", FALSE);
	tun ("x y", FALSE);
	tun ("x\"y", FALSE);

	conf ("vless to a host",
	      "{\"outbounds\":[{\"protocol\":\"vless\",\"settings\":{\"vnext\":[{\"address\":\"a."
	      "example\",\"port\":443}]}}]}",
	      TRUE);
	conf ("flat address",
	      "{\"outbounds\":[{\"protocol\":\"vless\",\"settings\":{\"address\":\"1.2.3.4\",\"port\":"
	      "443}}]}",
	      TRUE);
	conf ("unix socket in vnext",
	      "{\"outbounds\":[{\"protocol\":\"vless\",\"settings\":{\"vnext\":[{\"address\":\"/run/"
	      "docker.sock\",\"port\":0}]}}]}",
	      FALSE);
	conf ("abstract socket, flat",
	      "{\"outbounds\":[{\"protocol\":\"freedom\",\"settings\":{\"address\":\"@x\"}}]}",
	      FALSE);
	conf ("socket deep in xhttp downloadSettings",
	      "{\"outbounds\":[{\"protocol\":\"vless\",\"streamSettings\":{\"xhttpSettings\":{"
	      "\"extra\":{\"downloadSettings\":{\"address\":\"/run/s\"}}}}}]}",
	      FALSE);
	conf ("trojan servers socket",
	      "{\"outbounds\":[{\"protocol\":\"trojan\",\"settings\":{\"servers\":[{\"address\":\"@"
	      "abc\"}]}}]}",
	      FALSE);
	conf ("socket outside outbounds is not ours to judge",
	      "{\"dns\":{\"address\":\"/x\"},\"outbounds\":[]}",
	      TRUE);
	conf ("sockopt.mark",
	      "{\"outbounds\":[{\"protocol\":\"freedom\",\"streamSettings\":{\"sockopt\":{\"mark\":"
	      "30834}}}]}",
	      FALSE);
	conf ("sockopt.mark 0",
	      "{\"outbounds\":[{\"protocol\":\"freedom\",\"streamSettings\":{\"sockopt\":{\"mark\":0}}}"
	      "]}",
	      TRUE);
	conf ("sockopt.tproxy",
	      "{\"outbounds\":[{\"protocol\":\"freedom\",\"streamSettings\":{\"sockopt\":{\"tproxy\":"
	      "\"tproxy\"}}}]}",
	      FALSE);
	conf ("sockopt.tproxy off, interface",
	      "{\"outbounds\":[{\"protocol\":\"freedom\",\"streamSettings\":{\"sockopt\":{\"tproxy\":"
	      "\"off\",\"interface\":\"eth0\"}}}]}",
	      TRUE);
	conf ("not JSON", "{", FALSE);
	conf ("not an object", "[]", FALSE);

	sites ("domains and geosite", "example.com geosite:category-ru full:a.b", TRUE);
	sites ("names containing 'ext'", "next-gen.example ext.example", TRUE);
	sites ("ext:file:tag", "ext:../../etc/shadow:x", FALSE);
	sites ("EXT: uppercase", "EXT:foo.dat:x", FALSE);
	sites ("ext-domain:", "ext-domain:foo.dat:x", FALSE);

	printf (fails ? "%d FAILED\n" : "all policy checks passed\n", fails);
	return fails ? 1 : 0;
}
