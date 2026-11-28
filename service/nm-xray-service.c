/* SPDX-FileCopyrightText: 2026 citrux
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* nm-xray-service: NetworkManager VPN service plugin that runs Xray-core with
 * its native TUN inbound.
 *
 * Flow on connect:
 *   1. read the Xray client config (vpn.secrets "config-json" or the file
 *      named by vpn.data "config")
 *   2. rewrite it: replace inbounds with a TUN inbound, pin the server address
 *      to an IPv4 literal, bind outbounds to the physical uplink
 *   3. start `xray run -c stdin:` and wait for the TUN device to appear
 *   4. hand NetworkManager the tun device, the external gateway (server IP)
 *      and the IPv4 config; NM then sets the address, routes and DNS, and
 *      keeps a host route to the server outside the tunnel.
 *
 * Everything but Xray itself is NetworkManager's job, so there is no
 * tun2socks, no SOCKS hop and no route juggling in here.
 */

#define _GNU_SOURCE /* memfd_create */

#include "nm-service-defines.h"
#include "xray-drop.h"
#include "xray-policy.h"
#include "xray-split.h"
#include "xray-uri.h"

#include <NetworkManager.h>
#include <glib-unix.h>
#include <glib/gi18n-lib.h>
#include <json-glib/json-glib.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <locale.h>
#include <net/if.h>
#include <netdb.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <syslog.h>
#include <unistd.h>

#define RUNDIR "/run/nm-xray"

#define XRAY_USER "nm-xray"       /* Xray runs as this user, with CAP_NET_ADMIN only */
#define XRAY_BIN  "/usr/bin/xray" /* the only binary a private connection may run */

#define DEFAULT_TUN     "xray0"
#define DEFAULT_MTU     1500
#define DEFAULT_ADDRESS "172.19.0.1/30"
#define DEFAULT_DNS     "1.1.1.1"

#define TUN_WAIT_INTERVAL_MS 100
#define TUN_WAIT_TRIES       100 /* 10 s */
#define ADDR_WAIT_TRIES      50  /* 5 s */

/* split tunnelling by app: nftables marks packets from matching cgroups */
#define NFT_TABLE      "nm_xray"
#define SPLIT_MARK     "0x7872"
#define SPLIT_RT_TABLE "7872"
#define SPLIT_PRIO_A   "7870" /* fwmark -> main, but ignore default routes */
#define SPLIT_PRIO_B   "7871" /* fwmark -> SPLIT_RT_TABLE */
#define CGROUP_ROOT    "/sys/fs/cgroup/"
#define APP_SLICES     CGROUP_ROOT "user.slice/user-*.slice/user@*.service/app.slice"
#define APP_SLICES_UID CGROUP_ROOT "user.slice/user-%u.slice/user@%u.service/app.slice"
#define APP_CG_LEVEL   "5" /* user.slice/user-N.slice/user@N.service/app.slice/<app> */

/*****************************************************************************/

/* Process-wide state: logging, and what outlives one connection. */
static struct {
	gboolean debug;
	gboolean log_stderr; /* --dump-config: stdout carries the config */
	int log_level;
	GPid dying_pid; /* an xray that was told to stop but may still be exiting */
	guint dying_watch;
	guint kernel_cleanup_id;
	guint quit_id;
} gl = {
	.log_level = LOG_NOTICE,
};

#define _NMLOG(level, ...)                                                                         \
	G_STMT_START                                                                                   \
	{                                                                                              \
		if (gl.log_level >= (level)) {                                                             \
			g_autofree char *_msg = g_strdup_printf (__VA_ARGS__);                                 \
			(gl.log_stderr ? g_printerr : g_print) (                                               \
			    "nm-xray[%ld] %-7s %s\n", (long) getpid (), syslog_to_str (level), _msg);          \
		}                                                                                          \
	}                                                                                              \
	G_STMT_END

#define _LOGD(...) _NMLOG (LOG_INFO, __VA_ARGS__)
#define _LOGI(...) _NMLOG (LOG_NOTICE, __VA_ARGS__)
#define _LOGW(...) _NMLOG (LOG_WARNING, __VA_ARGS__)

static const char *
syslog_to_str (int level)
{
	switch (level) {
	case LOG_DEBUG:
		return "<debug>";
	case LOG_INFO:
		return "<info>";
	case LOG_NOTICE:
		return "<notice>";
	case LOG_WARNING:
		return "<warn>";
	default:
		return "<error>";
	}
}

/*****************************************************************************/

typedef struct {
	NMVpnServicePlugin parent;
} NMXrayPlugin;

typedef struct {
	NMVpnServicePluginClass parent;
} NMXrayPluginClass;

/* One connection per service instance (supports-multiple-connections=false). */
typedef struct {
	GPid pid;
	guint child_watch_id;
	guint tun_wait_id;
	int tun_wait_tries;
	gboolean stopping;

	char *tun;
	guint32 mtu;
	guint32 addr; /* network byte order */
	guint32 prefix;
	GArray *dns;    /* guint32, network byte order */
	guint32 server; /* network byte order */

	XraySplit split;
	char *uplink;
	guint32 uplink_gw;  /* network byte order, 0 = none */
	char *app_src;      /* include+sites: SNAT source for marked app traffic */
	gboolean kernel_on; /* nft table / ip rules installed */
	char **app_slices;  /* glob patterns of the app.slice dirs split-apps may match */
	int inotify_fd;
	guint inotify_id;
	guint rebuild_id;
} NMXrayPluginPrivate;

GType nm_xray_plugin_get_type (void);
#define NM_TYPE_XRAY_PLUGIN (nm_xray_plugin_get_type ())

G_DEFINE_TYPE_WITH_PRIVATE (NMXrayPlugin, nm_xray_plugin, NM_TYPE_VPN_SERVICE_PLUGIN)

#define NM_XRAY_PLUGIN_GET_PRIVATE(o)                                                              \
	((NMXrayPluginPrivate *) nm_xray_plugin_get_instance_private ((NMXrayPlugin *) (o)))

/*****************************************************************************/
/* small helpers */

static const char *
opt (NMSettingVpn *s_vpn, const char *key, const char *dflt)
{
	const char *v = s_vpn ? nm_setting_vpn_get_data_item (s_vpn, key) : NULL;

	return (v && *v) ? v : dflt;
}

/* Errors from GLib and libc go to NetworkManager in its own domain. */
static void
set_errno_error (GError **error, const char *what, const char *path, int errsv)
{
	g_set_error (error,
	             NM_VPN_PLUGIN_ERROR,
	             NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
	             "%s %s: %s",
	             what,
	             path,
	             g_strerror (errsv));
}

static gboolean
parse_cidr4 (const char *str, guint32 *addr, guint32 *prefix, GError **error)
{
	g_autofree char *copy = g_strdup (str);
	char *slash = strchr (copy, '/');
	struct in_addr a;
	gint64 p = 32;

	if (slash) {
		*slash = '\0';
		p = g_ascii_strtoll (slash + 1, NULL, 10);
	}
	if (inet_pton (AF_INET, copy, &a) != 1 || p < 1 || p > 32) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("invalid IPv4 address/prefix '%s'"),
		             str);
		return FALSE;
	}
	*addr = a.s_addr;
	*prefix = (guint32) p;
	return TRUE;
}

static GArray *
parse_dns_list (const char *str, GError **error)
{
	GArray *arr = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_auto (GStrv) parts = g_strsplit_set (str, ", ", -1);

	for (char **p = parts; *p; p++) {
		struct in_addr a;

		if (!**p)
			continue;
		if (inet_pton (AF_INET, *p, &a) != 1) {
			g_set_error (error,
			             NM_VPN_PLUGIN_ERROR,
			             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
			             _ ("invalid DNS server '%s'"),
			             *p);
			g_array_unref (arr);
			return NULL;
		}
		g_array_append_val (arr, a.s_addr);
	}
	return arr;
}

/* The address after the tun's own, if it is a usable host address in the
 * same subnet; marked app traffic is SNATed to it in include mode with sites. */
static char *
second_tun_address (guint32 addr, guint32 prefix, GError **error)
{
	guint32 host = ntohl (addr);
	guint32 mask = prefix ? 0xffffffffu << (32 - prefix) : 0;
	guint32 next = host + 1;
	guint32 a;
	char ip[INET_ADDRSTRLEN];

	if (prefix > 30 || (next & mask) != (host & mask) || (next | mask) == 0xffffffffu) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("split tunnelling with sites and apps needs a second address after the tun "
		                "address in its subnet; use a prefix of /30 or shorter"));
		return NULL;
	}
	a = htonl (next);
	inet_ntop (AF_INET, &a, ip, sizeof ip);
	return g_strdup (ip);
}

/* Resolve host to an IPv4 address. Done before the tunnel exists, so the
 * lookup goes over the normal uplink and Xray never needs DNS for its server. */
static gboolean
resolve4 (const char *host, guint32 *out, GError **error)
{
	struct in_addr a;
	struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
	struct addrinfo *res = NULL;
	int rc;

	if (inet_pton (AF_INET, host, &a) == 1) {
		*out = a.s_addr;
		return TRUE;
	}
	rc = getaddrinfo (host, NULL, &hints, &res);
	if (rc != 0 || !res) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
		             _ ("cannot resolve server '%s': %s"),
		             host,
		             gai_strerror (rc));
		return FALSE;
	}
	*out = ((struct sockaddr_in *) res->ai_addr)->sin_addr.s_addr;
	freeaddrinfo (res);
	return TRUE;
}

/* Interface of the current IPv4 default route (lowest metric), or NULL;
 * its gateway (network byte order, 0 if none) in *gw_out. */
/* The lowest-metric IPv4 default route: its interface, and its gateway in
 * *gw_out. With @only, just that interface's default route counts. */
static char *
default_route (const char *only, const char *exclude, guint32 *gw_out)
{
	g_autofree char *contents = NULL;
	g_auto (GStrv) lines = NULL;
	char *best = NULL;
	gulong best_metric = G_MAXULONG;

	if (!g_file_get_contents ("/proc/net/route", &contents, NULL, NULL))
		return NULL;

	lines = g_strsplit (contents, "\n", -1);
	for (char **l = lines + 1; *l && **l; l++) {
		char iface[IF_NAMESIZE + 1];
		gulong dest, gw, flags, refcnt, use, metric, mask;

		if (sscanf (*l,
		            "%16s %lx %lx %lx %lu %lu %lu %lx",
		            iface,
		            &dest,
		            &gw,
		            &flags,
		            &refcnt,
		            &use,
		            &metric,
		            &mask)
		    != 8)
			continue;
		if (dest != 0 || mask != 0 || !(flags & 0x1 /* RTF_UP */))
			continue;
		if (exclude && g_str_equal (iface, exclude))
			continue;
		if (only && !g_str_equal (iface, only))
			continue;
		if (metric < best_metric) {
			g_free (best);
			best = g_strdup (iface);
			best_metric = metric;
			if (gw_out) /* already in in_addr layout */
				*gw_out = (flags & 0x2 /* RTF_GATEWAY */) ? (guint32) gw : 0;
		}
	}
	return best;
}

/* The device NetworkManager runs this VPN on (the active connection's base
 * device). That is the physical uplink even when another VPN holds the
 * default route, and NM takes this VPN down when the device goes away.
 * NULL if NM does not know (yet). */
static char *
nm_parent_iface (const char *uuid)
{
	g_autoptr (GError) error = NULL;
	g_autoptr (NMClient) client = nm_client_new (NULL, &error);
	const GPtrArray *acs;

	if (!client) {
		_LOGD ("uplink: cannot ask NetworkManager: %s", error->message);
		return NULL;
	}
	acs = nm_client_get_active_connections (client);
	for (guint i = 0; acs && i < acs->len; i++) {
		NMActiveConnection *ac = g_ptr_array_index (acs, i);
		const GPtrArray *devs;
		const char *iface;

		if (!NM_IS_VPN_CONNECTION (ac) || g_strcmp0 (nm_active_connection_get_uuid (ac), uuid))
			continue;
		devs = nm_active_connection_get_devices (ac);
		if (!devs || devs->len == 0)
			return NULL;
		iface = nm_device_get_ip_iface (g_ptr_array_index (devs, 0));
		if (!iface)
			iface = nm_device_get_iface (g_ptr_array_index (devs, 0));
		return g_strdup (iface);
	}
	return NULL;
}

/*****************************************************************************/
/* Xray config rewriting */

static JsonObject *
get_or_add_object (JsonObject *parent, const char *member)
{
	JsonNode *n = json_object_get_member (parent, member);

	if (!n || !JSON_NODE_HOLDS_OBJECT (n))
		json_object_set_object_member (parent, member, json_object_new ());
	return json_object_get_object_member (parent, member);
}

static const char *
string_member (JsonObject *o, const char *member)
{
	JsonNode *n = o ? json_object_get_member (o, member) : NULL;

	if (!n || !JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string (n);
}

/* A Host header the user set in a transport's "headers" (any letter case). */
static const char *
header_host (JsonObject *transport)
{
	JsonNode *n = json_object_get_member (transport, "headers");
	g_autoptr (GList) keys = NULL;
	JsonObject *headers;

	if (!n || !JSON_NODE_HOLDS_OBJECT (n))
		return NULL;
	headers = json_node_get_object (n);
	keys = json_object_get_members (headers);
	for (GList *k = keys; k; k = k->next) {
		const char *v;

		if (g_ascii_strcasecmp (k->data, "host") == 0 && (v = string_member (headers, k->data))
		    && *v)
			return v;
	}
	return NULL;
}

/* The server is about to be addressed by IP: keep every name the transport
 * would have derived from the host name (TLS/REALITY SNI, HTTP Host, gRPC
 * authority). Names the user set explicitly are left alone. */
static void
keep_server_name (JsonObject *outbound, const char *host)
{
	/* Xray accepts either settings key for xhttp and prefers xhttpSettings */
	static const struct {
		const char *network;
		const char *settings[2];
	} http_transports[] = {
		{ "ws", { "wsSettings", NULL } },
		{ "httpupgrade", { "httpupgradeSettings", NULL } },
		{ "xhttp", { "xhttpSettings", "splithttpSettings" } },
		{ "splithttp", { "xhttpSettings", "splithttpSettings" } },
	};
	JsonObject *ss = get_or_add_object (outbound, "streamSettings");
	const char *security = string_member (ss, "security");
	const char *network = string_member (ss, "network");

	for (const char *const *s = (const char *const[]) { "tls", "reality", NULL }; *s; s++) {
		g_autofree char *member = g_strconcat (*s, "Settings", NULL);

		if (g_strcmp0 (security, *s) == 0 || json_object_has_member (ss, member)) {
			JsonObject *sec = get_or_add_object (ss, member);

			if (!string_member (sec, "serverName"))
				json_object_set_string_member (sec, "serverName", host);
		}
	}

	for (guint i = 0; i < G_N_ELEMENTS (http_transports); i++) {
		const char *member = http_transports[i].settings[0];
		JsonObject *t;

		if (g_strcmp0 (network, http_transports[i].network) != 0)
			continue;
		for (guint j = 0; j < G_N_ELEMENTS (http_transports[i].settings); j++) {
			const char *m = http_transports[i].settings[j];
			JsonNode *n = m ? json_object_get_member (ss, m) : NULL;

			if (n && JSON_NODE_HOLDS_OBJECT (n)) {
				member = m;
				break;
			}
		}
		t = get_or_add_object (ss, member);
		if (!string_member (t, "host")) {
			const char *h = header_host (t);

			/* "host" outranks headers.Host in Xray, so mirror the header */
			json_object_set_string_member (t, "host", h ? h : host);
		}
	}

	/* without TLS, the gRPC :authority falls back to the dialed address */
	if (g_strcmp0 (network, "grpc") == 0 && g_strcmp0 (security, "tls") != 0
	    && g_strcmp0 (security, "reality") != 0) {
		JsonObject *g = get_or_add_object (ss, "grpcSettings");

		if (!string_member (g, "authority"))
			json_object_set_string_member (g, "authority", host);
	}
}

/* Build the config Xray will run with. On success returns the JSON text and
 * stores the server IPv4 in *server. */
static char *
build_xray_config (const char *src_path,
                   const char *src_json,
                   const char *tun,
                   guint32 mtu,
                   const char *bind_iface,
                   const XraySplit *split,
                   const char *app_src,
                   guint32 *server,
                   GError **error)
{
	g_autoptr (JsonParser) parser = json_parser_new ();
	JsonNode *root;
	JsonObject *conf;
	JsonArray *outbounds;
	JsonObject *proxy, *srv;
	const char *host;
	int proxy_i;

	if (src_json) {
		src_path = "vpn.secrets." NM_XRAY_KEY_CONFIG_JSON; /* for messages */
		if (!json_parser_load_from_data (parser, src_json, -1, error))
			return NULL;
	} else if (!json_parser_load_from_file (parser, src_path, error))
		return NULL;

	root = json_parser_get_root (parser);
	if (!root || !JSON_NODE_HOLDS_OBJECT (root)) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("%s: top level is not a JSON object"),
		             src_path);
		return NULL;
	}
	conf = json_node_get_object (root);

	if (!json_object_has_member (conf, "outbounds")
	    || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (conf, "outbounds"))
	    || json_array_get_length (outbounds = json_object_get_array_member (conf, "outbounds"))
	           == 0) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("%s: no outbounds"),
		             src_path);
		return NULL;
	}

	proxy_i = xray_config_proxy_index (outbounds);
	proxy = proxy_i >= 0 ? json_array_get_object_element (outbounds, proxy_i) : NULL;
	srv = proxy ? xray_outbound_server (proxy) : NULL;
	host = string_member (srv, "address");
	if (!host || !*host) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("%s: no outbound with a server address"),
		             src_path);
		return NULL;
	}

	/* Replace whatever inbounds the config had (e.g. a client's local SOCKS one). */
	{
		JsonArray *inbounds = json_array_new ();
		JsonObject *in = json_object_new ();
		JsonObject *settings = json_object_new ();

		json_object_set_string_member (settings, "name", tun);
		json_object_set_int_member (settings, "mtu", mtu);
		json_object_set_string_member (in, "tag", "tun-in");
		json_object_set_string_member (in, "protocol", "tun");
		json_object_set_int_member (in, "port", 0);
		json_object_set_object_member (in, "settings", settings);
		json_array_add_object_element (inbounds, in);
		json_object_set_array_member (conf, "inbounds", inbounds);
	}

	/* Pin the proxy server to an IPv4 literal: NM routes exactly that address
	 * outside the tunnel, and Xray needs no DNS to reach it. */
	if (!resolve4 (host, server, error))
		return NULL;
	if (!g_hostname_is_ip_address (host)) {
		g_autofree char *h = g_strdup (host);
		char ip[INET_ADDRSTRLEN];

		inet_ntop (AF_INET, server, ip, sizeof ip);
		keep_server_name (proxy, h);
		json_object_set_string_member (srv, "address", ip);
		_LOGI ("server %s pinned to %s", h, ip);
	}

	/* Split tunnelling by site: sniffing, direct outbound, routing rules.
	 * Done before the loop below so the direct outbound gets bound too. */
	if (split)
		xray_split_apply_routing (conf, split, app_src);

	/* Keep every socket Xray opens on the physical uplink, so "direct"
	 * outbounds cannot loop back into the tunnel. */
	for (guint i = 0; bind_iface && i < json_array_get_length (outbounds); i++) {
		JsonNode *n = json_array_get_element (outbounds, i);
		JsonObject *ob = JSON_NODE_HOLDS_OBJECT (n) ? json_node_get_object (n) : NULL;
		JsonObject *so;

		if (!ob || g_strcmp0 (string_member (ob, "protocol"), "blackhole") == 0)
			continue;
		so = get_or_add_object (get_or_add_object (ob, "streamSettings"), "sockopt");
		if (!json_object_has_member (so, "interface"))
			json_object_set_string_member (so, "interface", bind_iface);
	}

	/* Quiet by default: the access log (separate from loglevel, on unless set
	 * to "none") writes a journal line for every connection. */
	if (!json_object_has_member (conf, "log")) {
		JsonObject *log = json_object_new ();
		const char *level = gl.log_level >= LOG_DEBUG  ? "debug"
		                    : gl.log_level >= LOG_INFO ? "info"
		                                               : "warning";

		json_object_set_string_member (log, "loglevel", level);
		json_object_set_string_member (log, "access", gl.log_level >= LOG_INFO ? "" : "none");
		json_object_set_object_member (conf, "log", log);
	}

	return json_to_string (root, FALSE);
}

static gboolean
write_private_file (const char *path, const char *contents, GError **error)
{
	gsize len = strlen (contents);
	gssize n;
	int fd;

	if (g_mkdir_with_parents (RUNDIR, 0700) != 0) {
		set_errno_error (error, "mkdir", RUNDIR, errno);
		return FALSE;
	}
	fd = open (path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0) {
		set_errno_error (error, "open", path, errno);
		return FALSE;
	}
	n = write (fd, contents, len);
	close (fd);
	if (n != (gssize) len) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
		             "short write to %s",
		             path);
		unlink (path);
		return FALSE;
	}
	return TRUE;
}

/* An anonymous in-memory file holding contents, positioned at its start; the
 * config with its credentials never touches a file system. */
static int
memfd_with (const char *name, const char *contents, GError **error)
{
	gsize len = strlen (contents);
	int fd = memfd_create (name, MFD_CLOEXEC);

	if (fd < 0) {
		set_errno_error (error, "memfd_create", name, errno);
		return -1;
	}
	while (len > 0) {
		gssize n = write (fd, contents, len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			set_errno_error (error, "write", name, n < 0 ? errno : EIO);
			close (fd);
			return -1;
		}
		contents += n;
		len -= n;
	}
	if (lseek (fd, 0, SEEK_SET) != 0) {
		set_errno_error (error, "lseek", name, errno);
		close (fd);
		return -1;
	}
	return fd;
}

/*****************************************************************************/
/* split tunnelling by app: nftables + policy routing + a cgroup watcher
 *
 *   exclude:            VPN is the default route. Marked packets use the main
 *                       table without its default routes, then a table whose
 *                       default is the uplink, and are masqueraded there.
 *   include, apps only: VPN is not the default route. Marked packets use a
 *                       table whose default is the tun device, SNAT to the tun
 *                       address. Nothing else enters the tunnel.
 *   include with sites: VPN is the default route and Xray picks per site.
 *                       Marked packets get SNAT to priv->app_src, which an
 *                       Xray rule sends to the proxy.
 */

static gboolean
run_argv (const char *const *argv, gboolean quiet, GError **error)
{
	g_autofree char *err_out = NULL;
	int status;

	if (!g_spawn_sync (NULL,
	                   (char **) argv,
	                   NULL,
	                   G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL,
	                   NULL,
	                   NULL,
	                   NULL,
	                   &err_out,
	                   &status,
	                   error))
		return FALSE;
	if (!g_spawn_check_wait_status (status, NULL)) {
		g_autofree char *cmd = g_strjoinv (" ", (char **) argv);

		g_strstrip (err_out);
		if (!quiet)
			_LOGW ("'%s' failed: %s", cmd, err_out);
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
		             "'%s' failed: %s",
		             cmd,
		             err_out);
		return FALSE;
	}
	return TRUE;
}

#define RUN(quiet, err, ...) run_argv ((const char *const[]) { __VA_ARGS__, NULL }, quiet, err)

static gboolean
run_nft (const char *script, gboolean quiet, GError **error)
{
	const char *path = RUNDIR "/split.nft";

	if (!write_private_file (path, script, error))
		return FALSE;
	return RUN (quiet, error, "nft", "-f", path);
}

/* Two processes, not one per rule: this runs inside disconnect, which must be quick. */
static void
kernel_cleanup (void)
{
	const char *batch = RUNDIR "/cleanup.ip";

	RUN (TRUE, NULL, "nft", "delete", "table", "inet", NFT_TABLE);
	/* -force: keep going past "no such rule"; two of each in case a crash left duplicates */
	if (write_private_file (
	        batch,
	        "rule del priority " SPLIT_PRIO_A "\nrule del priority " SPLIT_PRIO_A "\n"
	        "rule del priority " SPLIT_PRIO_B "\nrule del priority " SPLIT_PRIO_B "\n"
	        "route flush table " SPLIT_RT_TABLE "\n",
	        NULL))
		RUN (TRUE, NULL, "ip", "-4", "-force", "-batch", batch); /* -4 is not accepted per line */
}

/* Disconnect must return quickly: libnm reports STOPPED only after it does,
 * and a STOPPED that arrives after NetworkManager has started the next
 * activation (down; up) fails that activation. So the nft/ip processes run
 * from an idle callback; a following Connect does the cleanup itself. */
static gboolean
kernel_cleanup_idle (gpointer data)
{
	gl.kernel_cleanup_id = 0;
	kernel_cleanup ();
	return G_SOURCE_REMOVE;
}

/* All app.slice directories of the users this connection may steer. */
static void
glob_app_slices (NMXrayPluginPrivate *priv, glob_t *g)
{
	int flags = GLOB_NOSORT;

	for (char **p = priv->app_slices; p && *p; p++) {
		glob (*p, flags, NULL, g);
		flags |= GLOB_APPEND;
	}
}

/* Fill the nft set with the app cgroups that currently exist. */
static void
apps_rebuild (NMXrayPluginPrivate *priv)
{
	glob_t g = { 0 };
	GString *elts = g_string_new (NULL);
	guint n = 0;
	g_autofree char *script = NULL;

	glob_app_slices (priv, &g);
	for (size_t i = 0; i < g.gl_pathc; i++) {
		g_autoptr (GDir) dir = g_dir_open (g.gl_pathv[i], 0, NULL);
		const char *name;

		while (dir && (name = g_dir_read_name (dir))) {
			if (strchr (name, '"') || strchr (name, '\\'))
				continue; /* escaped unit names: not worth quoting for nft */
			for (char **a = priv->split.apps; *a; a++) {
				if (xray_split_cgroup_matches (name, *a)) {
					g_string_append_printf (elts,
					                        "%s\"%s/%s\"",
					                        n++ ? ", " : "",
					                        g.gl_pathv[i] + strlen (CGROUP_ROOT),
					                        name);
					break;
				}
			}
		}
	}
	globfree (&g);

	script = n ? g_strdup_printf ("flush set inet " NFT_TABLE " apps\n"
	                              "add element inet " NFT_TABLE " apps { %s }\n",
	                              elts->str)
	           : g_strdup ("flush set inet " NFT_TABLE " apps\n");
	g_string_free (elts, TRUE);
	/* a cgroup can vanish between listing and nft; the next event retries */
	if (run_nft (script, TRUE, NULL))
		_LOGD ("app set: %u cgroup(s)", n);
}

static gboolean
rebuild_timeout (gpointer user_data)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (user_data);

	priv->rebuild_id = 0;
	apps_rebuild (priv);
	return G_SOURCE_REMOVE;
}

static gboolean
inotify_ready (int fd, GIOCondition cond, gpointer user_data)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (user_data);
	char buf[4096] __attribute__ ((aligned (__alignof__ (struct inotify_event))));

	while (read (fd, buf, sizeof buf) > 0)
		;
	/* coalesce bursts; short so new apps are covered before they connect */
	if (!priv->rebuild_id)
		priv->rebuild_id = g_timeout_add (30, rebuild_timeout, user_data);
	return G_SOURCE_CONTINUE;
}

static void
watcher_stop (NMXrayPluginPrivate *priv)
{
	g_clear_handle_id (&priv->rebuild_id, g_source_remove);
	g_clear_handle_id (&priv->inotify_id, g_source_remove);
	if (priv->inotify_fd >= 0) {
		close (priv->inotify_fd);
		priv->inotify_fd = -1;
	}
}

static void
watcher_start (NMXrayPlugin *plugin)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);
	glob_t g = { 0 };

	priv->inotify_fd = inotify_init1 (IN_NONBLOCK | IN_CLOEXEC);
	if (priv->inotify_fd < 0) {
		_LOGW ("inotify: %s; app list is only read at connect", g_strerror (errno));
		return;
	}
	glob_app_slices (priv, &g);
	for (size_t i = 0; i < g.gl_pathc; i++)
		if (inotify_add_watch (priv->inotify_fd, g.gl_pathv[i], IN_CREATE | IN_DELETE | IN_ONLYDIR)
		    < 0)
			_LOGW ("inotify %s: %s", g.gl_pathv[i], g_strerror (errno));
	globfree (&g);
	priv->inotify_id = g_unix_fd_add (priv->inotify_fd, G_IO_IN, inotify_ready, plugin);
}

static gboolean
kernel_setup (NMXrayPlugin *plugin, GError **error)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);
	g_autofree char *nat = NULL;
	g_autofree char *script = NULL;
	g_autofree char *list = NULL;
	char tun_ip[INET_ADDRSTRLEN];
	gboolean use_rules = FALSE;

	if (!xray_split_has_apps (&priv->split))
		return TRUE;
	inet_ntop (AF_INET, &priv->addr, tun_ip, sizeof tun_ip);

	if (priv->split.mode == XRAY_SPLIT_EXCLUDE) {
		if (!priv->uplink) {
			g_set_error_literal (error,
			                     NM_VPN_PLUGIN_ERROR,
			                     NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
			                     _ ("split-apps: no uplink interface found"));
			return FALSE;
		}
		nat = g_strdup_printf ("oifname \"%s\" meta mark %s masquerade", priv->uplink, SPLIT_MARK);
		use_rules = TRUE;
	} else if (xray_split_kernel_only (&priv->split)) {
		nat = g_strdup_printf (
		    "oifname \"%s\" meta mark %s snat ip to %s", priv->tun, SPLIT_MARK, tun_ip);
		use_rules = TRUE;
	} else {
		nat = g_strdup_printf (
		    "oifname \"%s\" meta mark %s snat ip to %s", priv->tun, SPLIT_MARK, priv->app_src);
	}

	script = g_strdup_printf ("table inet " NFT_TABLE " {\n"
	                          "  set apps { typeof socket cgroupv2 level " APP_CG_LEVEL "; }\n"
	                          "  chain output {\n"
	                          "    type route hook output priority mangle; policy accept;\n"
	                          "    socket cgroupv2 level " APP_CG_LEVEL
	                          " @apps meta mark set " SPLIT_MARK "\n"
	                          "  }\n"
	                          "  chain postrouting {\n"
	                          "    type nat hook postrouting priority srcnat; policy accept;\n"
	                          "    %s\n"
	                          "  }\n"
	                          "}\n",
	                          nat);
	if (!run_nft (script, FALSE, error))
		return FALSE;
	priv->kernel_on = TRUE;

	if (use_rules) {
		gboolean ok;

		if (priv->split.mode == XRAY_SPLIT_EXCLUDE && priv->uplink_gw) {
			char gw[INET_ADDRSTRLEN];

			inet_ntop (AF_INET, &priv->uplink_gw, gw, sizeof gw);
			ok = RUN (FALSE,
			          error,
			          "ip",
			          "-4",
			          "route",
			          "replace",
			          "default",
			          "via",
			          gw,
			          "dev",
			          priv->uplink,
			          "table",
			          SPLIT_RT_TABLE);
		} else {
			const char *dev = priv->split.mode == XRAY_SPLIT_EXCLUDE ? priv->uplink : priv->tun;

			ok = RUN (FALSE,
			          error,
			          "ip",
			          "-4",
			          "route",
			          "replace",
			          "default",
			          "dev",
			          dev,
			          "table",
			          SPLIT_RT_TABLE);
		}
		if (!ok)
			return FALSE;
		if (!RUN (FALSE,
		          error,
		          "ip",
		          "-4",
		          "rule",
		          "add",
		          "priority",
		          SPLIT_PRIO_A,
		          "fwmark",
		          SPLIT_MARK,
		          "lookup",
		          "main",
		          "suppress_prefixlength",
		          "0")
		    || !RUN (FALSE,
		             error,
		             "ip",
		             "-4",
		             "rule",
		             "add",
		             "priority",
		             SPLIT_PRIO_B,
		             "fwmark",
		             SPLIT_MARK,
		             "lookup",
		             SPLIT_RT_TABLE))
			return FALSE;
	}

	apps_rebuild (priv);
	watcher_start (plugin);
	list = g_strjoinv (" ", priv->split.apps);
	_LOGI ("split-apps active (%s): %s",
	       priv->split.mode == XRAY_SPLIT_EXCLUDE ? "bypass VPN" : "use VPN",
	       list);
	return TRUE;
}

/*****************************************************************************/
/* process management */

static void
cleanup_state (NMXrayPluginPrivate *priv)
{
	g_clear_handle_id (&priv->tun_wait_id, g_source_remove);
	priv->tun_wait_tries = 0;
	watcher_stop (priv);
	if (priv->kernel_on && !gl.kernel_cleanup_id)
		gl.kernel_cleanup_id = g_idle_add_full (G_PRIORITY_LOW, kernel_cleanup_idle, NULL, NULL);
	priv->kernel_on = FALSE;
	g_clear_pointer (&priv->tun, g_free);
	g_clear_pointer (&priv->dns, g_array_unref);
	g_clear_pointer (&priv->uplink, g_free);
	g_clear_pointer (&priv->app_src, g_free);
	g_clear_pointer (&priv->app_slices, g_strfreev);
	xray_split_clear (&priv->split);
}

static void
dying_exited (GPid pid, int status, gpointer data)
{
	g_spawn_close_pid (pid);
	gl.dying_pid = 0;
	gl.dying_watch = 0;
}

/* Has pid exited? Also TRUE once something else (GLib's child watch) has
 * reaped it: then the pid may already belong to another process. */
static gboolean
reaped (GPid pid, int options)
{
	int status;
	pid_t r;

	do
		r = waitpid (pid, &status, options);
	while (r < 0 && errno == EINTR);
	return r == pid || (r < 0 && errno == ECHILD);
}

/* Block until a stopping xray is gone (it holds the tun device), SIGKILL after 2 s. */
static void
wait_dying (void)
{
	gboolean gone = FALSE;

	if (!gl.dying_pid)
		return;
	g_clear_handle_id (&gl.dying_watch, g_source_remove);
	for (int i = 0; i < 100 && !(gone = reaped (gl.dying_pid, WNOHANG)); i++)
		g_usleep (20 * 1000);
	if (!gone) {
		_LOGW ("xray (pid %d) did not exit, killing it", gl.dying_pid);
		kill (gl.dying_pid, SIGKILL);
		reaped (gl.dying_pid, 0);
	}
	g_spawn_close_pid (gl.dying_pid);
	gl.dying_pid = 0;
}

/* Stop without blocking: NetworkManager does not wait for a VPN plugin to
 * report STOPPED before activating again (down; up), and a late STOPPED from
 * a slow disconnect makes it fail the new activation. So signal xray, clean
 * up, and let a child watch reap it; a following connect waits for it. */
static void
stop_xray (NMXrayPluginPrivate *priv)
{
	g_clear_handle_id (&priv->child_watch_id, g_source_remove);
	if (priv->pid > 0) {
		wait_dying (); /* at most one in flight */
		kill (priv->pid, SIGTERM);
		gl.dying_pid = priv->pid;
		gl.dying_watch = g_child_watch_add (priv->pid, dying_exited, NULL);
		priv->pid = 0;
	}
	cleanup_state (priv);
}

/* Stop and tell NetworkManager the connection failed. */
static void
fail_connection (NMXrayPlugin *plugin)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);

	priv->stopping = TRUE;
	stop_xray (priv);
	nm_vpn_service_plugin_failure (NM_VPN_SERVICE_PLUGIN (plugin),
	                               NM_VPN_PLUGIN_FAILURE_CONNECT_FAILED);
	nm_vpn_service_plugin_disconnect (NM_VPN_SERVICE_PLUGIN (plugin), NULL);
}

static void
xray_exited (GPid pid, int status, gpointer user_data)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (user_data);

	priv->child_watch_id = 0;
	priv->pid = 0;
	g_spawn_close_pid (pid);

	if (WIFEXITED (status))
		_LOGW ("xray exited with status %d", WEXITSTATUS (status));
	else if (WIFSIGNALED (status))
		_LOGW ("xray killed by signal %d", WTERMSIG (status));

	cleanup_state (priv);
	if (!priv->stopping) {
		nm_vpn_service_plugin_failure (NM_VPN_SERVICE_PLUGIN (user_data),
		                               NM_VPN_PLUGIN_FAILURE_CONNECT_FAILED);
		nm_vpn_service_plugin_disconnect (NM_VPN_SERVICE_PLUGIN (user_data), NULL);
	}
}

static void
send_config (NMXrayPlugin *plugin)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);
	NMVpnServicePlugin *vpn = NM_VPN_SERVICE_PLUGIN (plugin);
	GVariantBuilder b;
	GVariantBuilder dns;

	g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add (
	    &b, "{sv}", NM_VPN_PLUGIN_CONFIG_TUNDEV, g_variant_new_string (priv->tun));
	g_variant_builder_add (
	    &b, "{sv}", NM_VPN_PLUGIN_CONFIG_EXT_GATEWAY, g_variant_new_uint32 (priv->server));
	g_variant_builder_add (&b, "{sv}", NM_VPN_PLUGIN_CONFIG_MTU, g_variant_new_uint32 (priv->mtu));
	g_variant_builder_add (&b, "{sv}", NM_VPN_PLUGIN_CONFIG_HAS_IP4, g_variant_new_boolean (TRUE));
	g_variant_builder_add (&b, "{sv}", NM_VPN_PLUGIN_CONFIG_HAS_IP6, g_variant_new_boolean (FALSE));
	nm_vpn_service_plugin_set_config (vpn, g_variant_builder_end (&b));

	g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add (
	    &b, "{sv}", NM_VPN_PLUGIN_IP4_CONFIG_ADDRESS, g_variant_new_uint32 (priv->addr));
	g_variant_builder_add (
	    &b, "{sv}", NM_VPN_PLUGIN_IP4_CONFIG_PREFIX, g_variant_new_uint32 (priv->prefix));
	g_variant_builder_init (&dns, G_VARIANT_TYPE ("au"));
	for (guint i = 0; i < priv->dns->len; i++)
		g_variant_builder_add (&dns, "u", g_array_index (priv->dns, guint32, i));
	g_variant_builder_add (&b, "{sv}", NM_VPN_PLUGIN_IP4_CONFIG_DNS, g_variant_builder_end (&dns));
	if (xray_split_kernel_only (&priv->split))
		g_variant_builder_add (
		    &b, "{sv}", NM_VPN_PLUGIN_IP4_CONFIG_NEVER_DEFAULT, g_variant_new_boolean (TRUE));
	nm_vpn_service_plugin_set_ip4_config (vpn, g_variant_builder_end (&b));

	_LOGI ("tunnel up on %s", priv->tun);
}

/* NM configures the tun device after set_ip4_config; routes in our table
 * need it up, so the kernel part waits for the address to appear. */
static gboolean
kernel_setup_when_ready (gpointer user_data)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (user_data);
	g_autoptr (GError) error = NULL;
	g_autofree char *addrs = NULL;
	char tun_ip[INET_ADDRSTRLEN];
	const char *argv[] = { "ip", "-4", "-o", "addr", "show", "dev", priv->tun, NULL };

	inet_ntop (AF_INET, &priv->addr, tun_ip, sizeof tun_ip);
	g_spawn_sync (NULL,
	              (char **) argv,
	              NULL,
	              G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
	              NULL,
	              NULL,
	              &addrs,
	              NULL,
	              NULL,
	              NULL);
	if ((!addrs || !strstr (addrs, tun_ip)) && ++priv->tun_wait_tries < ADDR_WAIT_TRIES)
		return G_SOURCE_CONTINUE;
	priv->tun_wait_tries = 0;
	priv->tun_wait_id = 0; /* this source is done; don't let cleanup remove it again */

	if (!kernel_setup (user_data, &error)) {
		_LOGW ("split tunnelling setup failed: %s", error->message);
		fail_connection (user_data);
	}
	return G_SOURCE_REMOVE;
}

static gboolean
wait_for_tun (gpointer user_data)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (user_data);

	if (if_nametoindex (priv->tun) != 0) {
		priv->tun_wait_id = 0;
		priv->tun_wait_tries = 0;
		send_config (user_data);
		if (xray_split_has_apps (&priv->split))
			priv->tun_wait_id =
			    g_timeout_add (TUN_WAIT_INTERVAL_MS, kernel_setup_when_ready, user_data);
		return G_SOURCE_REMOVE;
	}
	if (++priv->tun_wait_tries >= TUN_WAIT_TRIES) {
		_LOGW ("tun device %s did not appear", priv->tun);
		priv->tun_wait_id = 0;
		fail_connection (user_data);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

static const char *
find_xray (NMSettingVpn *s_vpn)
{
	const char *p = opt (s_vpn, NM_XRAY_KEY_XRAY_PATH, NULL);

	if (p)
		return p;
	for (const char *const *c =
	         (const char *const[]) { "/usr/bin/xray", "/usr/local/bin/xray", NULL };
	     *c;
	     c++)
		if (g_file_test (*c, G_FILE_TEST_IS_EXECUTABLE))
			return *c;
	return NULL;
}

/*****************************************************************************/
/* NMVpnServicePlugin vfuncs */

/* Private connections (connection.permissions set) are editable without
 * admin rights: their owner must not get root to read, write or run
 * anything. Fills owner uids for split-apps. */
static gboolean
check_private (NMConnection *connection,
               NMSettingVpn *s_vpn,
               GArray *uids,
               gboolean *is_private,
               GError **error)
{
	NMSettingConnection *s_con = nm_connection_get_setting_connection (connection);
	guint n = s_con ? nm_setting_connection_get_num_permissions (s_con) : 0;

	for (guint i = 0; i < n; i++) {
		const char *type, *item;
		struct passwd *pw;

		if (!nm_setting_connection_get_permission (s_con, i, &type, &item, NULL)
		    || !g_str_equal (type, "user"))
			continue;
		if ((pw = getpwnam (item)))
			g_array_append_val (uids, pw->pw_uid);
	}
	*is_private = n > 0;
	if (n == 0)
		return TRUE;
	if (opt (s_vpn, NM_XRAY_KEY_XRAY_PATH, NULL)) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("%s is not allowed in a private connection (it would run as root)"),
		             NM_XRAY_KEY_XRAY_PATH);
		return FALSE;
	}
	if (opt (s_vpn, NM_XRAY_KEY_CONFIG, NULL)) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("%s (a file read as root) is not allowed in a private connection; store "
		                "the config in vpn.secrets %s"),
		             NM_XRAY_KEY_CONFIG,
		             NM_XRAY_KEY_CONFIG_JSON);
		return FALSE;
	}
	return TRUE;
}

static gboolean
real_connect (NMVpnServicePlugin *plugin, NMConnection *connection, GError **error)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);
	NMSettingVpn *s_vpn = nm_connection_get_setting_vpn (connection);
	const char *src, *src_json, *xray;
	g_autofree char *uplink = NULL;
	g_autofree char *json = NULL;
	g_autoptr (GArray) owners = g_array_new (FALSE, FALSE, sizeof (uid_t));
	gboolean private_conn;
	XrayDropCreds creds = { 0 };
	struct passwd *pw;
	int conf_fd;
	gboolean ok;
	gint64 mtu;

	g_clear_handle_id (&gl.quit_id, g_source_remove);
	if (priv->pid > 0) {
		g_set_error (
		    error, NM_VPN_PLUGIN_ERROR, NM_VPN_PLUGIN_ERROR_WRONG_STATE, _ ("already connected"));
		return FALSE;
	}
	wait_dying (); /* the previous xray must release the tun device first */
	priv->stopping = FALSE;

	if (!check_private (connection, s_vpn, owners, &private_conn, error))
		return FALSE;

	src = opt (s_vpn, NM_XRAY_KEY_CONFIG, NULL);
	src_json = s_vpn ? nm_setting_vpn_get_secret (s_vpn, NM_XRAY_KEY_CONFIG_JSON) : NULL;
	if (src_json && !*src_json)
		src_json = NULL;
	if (!src && !src_json) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_BAD_ARGUMENTS,
		             _ ("no Xray config: set vpn.secrets %s or vpn.data %s"),
		             NM_XRAY_KEY_CONFIG_JSON,
		             NM_XRAY_KEY_CONFIG);
		return FALSE;
	}
	if (private_conn)
		xray = g_file_test (XRAY_BIN, G_FILE_TEST_IS_EXECUTABLE) ? XRAY_BIN : NULL;
	else
		xray = find_xray (s_vpn);
	if (!xray) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
		             _ ("xray binary not found (set vpn.data %s)"),
		             NM_XRAY_KEY_XRAY_PATH);
		return FALSE;
	}

	pw = getpwnam (XRAY_USER);
	if (pw) {
		creds.uid = pw->pw_uid;
		creds.gid = pw->pw_gid;
	} else if (private_conn) {
		g_set_error (
		    error,
		    NM_VPN_PLUGIN_ERROR,
		    NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
		    _ ("user %s does not exist (run systemd-sysusers); private connections need it"),
		    XRAY_USER);
		return FALSE;
	} else {
		_LOGW ("user %s does not exist; running xray as root", XRAY_USER);
	}

	priv->tun = g_strdup (opt (s_vpn, NM_XRAY_KEY_TUN_NAME, DEFAULT_TUN));
	if (!xray_policy_check_tun_name (priv->tun, error))
		goto fail;
	/* NM would otherwise configure an existing device (say the uplink) as the tunnel */
	if (if_nametoindex (priv->tun) != 0) {
		g_set_error (error,
		             NM_VPN_PLUGIN_ERROR,
		             NM_VPN_PLUGIN_ERROR_LAUNCH_FAILED,
		             _ ("tun device %s already exists"),
		             priv->tun);
		goto fail;
	}
	mtu = g_ascii_strtoll (opt (s_vpn, NM_XRAY_KEY_MTU, G_STRINGIFY (DEFAULT_MTU)), NULL, 10);
	priv->mtu = (mtu >= 576 && mtu <= 65535) ? (guint32) mtu : DEFAULT_MTU;
	if (!parse_cidr4 (
	        opt (s_vpn, NM_XRAY_KEY_ADDRESS, DEFAULT_ADDRESS), &priv->addr, &priv->prefix, error))
		goto fail;
	if (!(priv->dns = parse_dns_list (opt (s_vpn, NM_XRAY_KEY_DNS, DEFAULT_DNS), error)))
		goto fail;

	if (!xray_split_parse (opt (s_vpn, NM_XRAY_KEY_SPLIT_MODE, NULL),
	                       opt (s_vpn, NM_XRAY_KEY_SPLIT_SITES, NULL),
	                       opt (s_vpn, NM_XRAY_KEY_SPLIT_APPS, NULL),
	                       &priv->split,
	                       error))
		goto fail;
	if (private_conn
	    && (!xray_policy_check_sites (priv->split.domains, error)
	        || !xray_policy_check_sites (priv->split.ips, error)))
		goto fail;
	if (private_conn) {
		/* split-apps steers only the owners' own apps */
		GPtrArray *pats = g_ptr_array_new ();

		for (guint i = 0; i < owners->len; i++) {
			uid_t u = g_array_index (owners, uid_t, i);

			g_ptr_array_add (pats, g_strdup_printf (APP_SLICES_UID, (unsigned) u, (unsigned) u));
		}
		g_ptr_array_add (pats, NULL);
		priv->app_slices = (char **) g_ptr_array_free (pats, FALSE);
	} else {
		priv->app_slices = g_strdupv ((char *[]) { APP_SLICES, NULL });
	}

	/* leftovers from a crashed instance (or the last disconnect) would misroute traffic */
	g_clear_handle_id (&gl.kernel_cleanup_id, g_source_remove);
	kernel_cleanup ();

	/* NM's base device for this VPN; the default route is only a fallback,
	 * since it may well belong to another VPN that can go away under us. */
	priv->uplink = nm_parent_iface (nm_connection_get_uuid (connection));
	if (priv->uplink) {
		g_free (default_route (priv->uplink, NULL, &priv->uplink_gw));
	} else {
		priv->uplink = default_route (NULL, priv->tun, &priv->uplink_gw);
		_LOGD ("uplink: NetworkManager named no base device, using the default route (%s)",
		       priv->uplink ? priv->uplink : "none");
	}
	if (!g_str_equal (opt (s_vpn, NM_XRAY_KEY_BIND_UPLINK, "yes"), "no"))
		uplink = g_strdup (priv->uplink);

	if (priv->split.mode == XRAY_SPLIT_INCLUDE && xray_split_has_sites (&priv->split)
	    && xray_split_has_apps (&priv->split)) {
		if (!(priv->app_src = second_tun_address (priv->addr, priv->prefix, error)))
			goto fail;
	}

	json = build_xray_config (src,
	                          src_json,
	                          priv->tun,
	                          priv->mtu,
	                          uplink,
	                          &priv->split,
	                          priv->app_src,
	                          &priv->server,
	                          error);
	if (!json)
		goto fail;
	if (private_conn && !xray_policy_check_config (json, error))
		goto fail;

	/* The config goes in on stdin: XRAY_USER needs no access to any file. */
	conf_fd = memfd_with ("nm-xray-config", json, error);
	if (conf_fd < 0)
		goto fail;
	{
		const char *argv[] = { xray, "run", "-c", "stdin:", NULL };
		const char *envp[] = { "PATH=/usr/bin:/bin",
		                       "XRAY_LOCATION_ASSET=" NM_XRAY_ASSET_DIR,
		                       NULL };

		ok = g_spawn_async_with_pipes_and_fds ("/",
		                                       argv,
		                                       envp,
		                                       G_SPAWN_DO_NOT_REAP_CHILD,
		                                       pw ? xray_drop_privileges : NULL,
		                                       &creds,
		                                       conf_fd,
		                                       -1,
		                                       -1,
		                                       NULL,
		                                       NULL,
		                                       0,
		                                       &priv->pid,
		                                       NULL,
		                                       NULL,
		                                       NULL,
		                                       error);
		close (conf_fd);
		if (!ok)
			goto fail;
	}
	_LOGI ("started %s (pid %d) as %s%s, uplink %s",
	       xray,
	       priv->pid,
	       pw ? XRAY_USER : "root",
	       private_conn ? ", private connection" : "",
	       uplink ? uplink : "(not bound)");

	priv->child_watch_id = g_child_watch_add (priv->pid, xray_exited, plugin);
	priv->tun_wait_tries = 0;
	priv->tun_wait_id = g_timeout_add (TUN_WAIT_INTERVAL_MS, wait_for_tun, plugin);
	return TRUE;

fail:
	cleanup_state (priv);
	return FALSE;
}

static gboolean
real_need_secrets (NMVpnServicePlugin *plugin,
                   NMConnection *connection,
                   const char **setting_name,
                   GError **error)
{
	NMSettingVpn *s_vpn = nm_connection_get_setting_vpn (connection);
	const char *json = s_vpn ? nm_setting_vpn_get_secret (s_vpn, NM_XRAY_KEY_CONFIG_JSON) : NULL;

	/* Either an inline config (secret) or a root-only file path is enough. */
	if ((json && *json) || opt (s_vpn, NM_XRAY_KEY_CONFIG, NULL))
		return FALSE;
	*setting_name = NM_SETTING_VPN_SETTING_NAME;
	return TRUE;
}

static gboolean
real_disconnect (NMVpnServicePlugin *plugin, GError **error)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);

	priv->stopping = TRUE;
	stop_xray (priv);
	_LOGI ("disconnected");
	return TRUE;
}

static void
nm_xray_plugin_init (NMXrayPlugin *plugin)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (plugin);

	priv->inotify_fd = -1;
}

static void
dispose (GObject *object)
{
	NMXrayPluginPrivate *priv = NM_XRAY_PLUGIN_GET_PRIVATE (object);

	priv->stopping = TRUE;
	stop_xray (priv);

	G_OBJECT_CLASS (nm_xray_plugin_parent_class)->dispose (object);
}

static void
nm_xray_plugin_class_init (NMXrayPluginClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	NMVpnServicePluginClass *parent_class = NM_VPN_SERVICE_PLUGIN_CLASS (klass);

	object_class->dispose = dispose;

	parent_class->connect = real_connect;
	parent_class->need_secrets = real_need_secrets;
	parent_class->disconnect = real_disconnect;
}

/*****************************************************************************/

static gboolean
quit_now (gpointer loop)
{
	gl.quit_id = 0;
	g_main_loop_quit (loop);
	return G_SOURCE_REMOVE;
}

static gboolean
signal_handler (gpointer loop)
{
	g_main_loop_quit (loop);
	return G_SOURCE_REMOVE;
}

/* libnm emits "quit" as soon as a connection reaches STOPPED, but NM may
 * already have queued the next Connect to this instance (down; up). Exiting
 * right away loses it, so quitting waits a moment and a Connect cancels it. */
static void
quit_mainloop (NMVpnServicePlugin *plugin, gpointer loop)
{
	if (!gl.quit_id)
		gl.quit_id = g_timeout_add (2000, quit_now, loop);
}

/* --dump-config: print the config Xray would get, without D-Bus or root.
 * Useful to check the rewrite; the output contains your credentials. */
static int
dump_config (const char *path,
             const char *tun,
             const char *bind,
             const char *mode,
             const char *sites,
             const char *apps)
{
	g_autoptr (GError) error = NULL;
	g_autofree char *uplink = bind ? g_strdup (bind) : default_route (NULL, tun, NULL);
	g_autofree char *json = NULL;
	g_autofree char *app_src = NULL;
	guint32 server = 0;
	guint32 addr, prefix;
	char ip[INET_ADDRSTRLEN];
	XraySplit split;

	if (!xray_split_parse (mode, sites, apps, &split, &error)) {
		g_printerr ("error: %s\n", error->message);
		return EXIT_FAILURE;
	}
	/* include + sites + apps: marked app traffic comes from the 2nd tun address */
	if (split.mode == XRAY_SPLIT_INCLUDE && xray_split_has_sites (&split)
	    && xray_split_has_apps (&split)) {
		parse_cidr4 (DEFAULT_ADDRESS, &addr, &prefix, NULL);
		app_src = second_tun_address (addr, prefix, NULL);
	}
	json =
	    build_xray_config (path, NULL, tun, DEFAULT_MTU, uplink, &split, app_src, &server, &error);
	xray_split_clear (&split);

	if (!json) {
		g_printerr ("error: %s\n", error->message);
		return EXIT_FAILURE;
	}
	inet_ntop (AF_INET, &server, ip, sizeof ip);
	g_printerr ("server (external gateway): %s, uplink: %s\n", ip, uplink ? uplink : "(none)");
	g_print ("%s\n", json);
	return EXIT_SUCCESS;
}

static int
env_int (const char *name, int min, int max, int dflt)
{
	const char *s = getenv (name);
	char *end;
	gint64 v;

	if (!s || !*s)
		return dflt;
	v = g_ascii_strtoll (s, &end, 10);
	return (*end || v < min || v > max) ? dflt : (int) v;
}

int
main (int argc, char *argv[])
{
	NMVpnServicePlugin *plugin;
	GMainLoop *loop;
	g_autoptr (GError) error = NULL;
	gboolean persist = FALSE;
	char *bus_name = NULL;
	char *dump = NULL;
	char *dump_bind = NULL;
	char *dump_mode = NULL, *dump_sites = NULL, *dump_apps = NULL;
	GOptionContext *opt_ctx;
	GOptionEntry entries[] = { { "persist",
	                             0,
	                             0,
	                             G_OPTION_ARG_NONE,
	                             &persist,
	                             N_ ("Don’t quit when VPN connection terminates"),
	                             NULL },
	                           { "debug",
		                         0,
		                         0,
		                         G_OPTION_ARG_NONE,
		                         &gl.debug,
		                         N_ ("Enable verbose debug logging (may expose credentials)"),
		                         NULL },
	                           { "bus-name",
		                         0,
		                         0,
		                         G_OPTION_ARG_STRING,
		                         &bus_name,
		                         N_ ("D-Bus name to use for this instance"),
		                         NULL },
	                           { "dump-config",
		                         0,
		                         0,
		                         G_OPTION_ARG_FILENAME,
		                         &dump,
		                         N_ ("Print the generated Xray config for FILE and exit"),
		                         "FILE" },
	                           { "dump-bind",
		                         0,
		                         0,
		                         G_OPTION_ARG_STRING,
		                         &dump_bind,
		                         N_ ("With --dump-config: uplink interface to bind"),
		                         "IFACE" },
	                           { "split-mode",
		                         0,
		                         0,
		                         G_OPTION_ARG_STRING,
		                         &dump_mode,
		                         N_ ("With --dump-config: off|exclude|include"),
		                         "MODE" },
	                           { "split-sites",
		                         0,
		                         0,
		                         G_OPTION_ARG_STRING,
		                         &dump_sites,
		                         N_ ("With --dump-config: sites list"),
		                         "LIST" },
	                           { "split-apps",
		                         0,
		                         0,
		                         G_OPTION_ARG_STRING,
		                         &dump_apps,
		                         N_ ("With --dump-config: app ids"),
		                         "LIST" },
	                           { NULL } };

	/* locale will be set according to environment LC_* variables */
	setlocale (LC_ALL, "");
	bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
	bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
	textdomain (GETTEXT_PACKAGE);

	opt_ctx = g_option_context_new (NULL);
	g_option_context_set_translation_domain (opt_ctx, GETTEXT_PACKAGE);
	g_option_context_set_ignore_unknown_options (opt_ctx, FALSE);
	g_option_context_set_help_enabled (opt_ctx, TRUE);
	g_option_context_add_main_entries (opt_ctx, entries, NULL);
	g_option_context_set_summary (opt_ctx,
	                              _ ("nm-xray-service provides integrated Xray-core (VLESS, "
	                                 "Trojan) capability to NetworkManager."));
	if (!g_option_context_parse (opt_ctx, &argc, &argv, &error)) {
		g_printerr ("Error parsing the command line options: %s\n", error->message);
		g_option_context_free (opt_ctx);
		return EXIT_FAILURE;
	}
	g_option_context_free (opt_ctx);

	/* NM_VPN_LOG_LEVEL is a syslog level (NetworkManager's "debug" is LOG_INFO).
	 * NM_VPN_LOG_SYSLOG does not apply: everything goes to stdout, which
	 * NetworkManager forwards to its journal, and Xray has no syslog output. */
	gl.log_level = env_int ("NM_VPN_LOG_LEVEL", 0, LOG_DEBUG, -1);
	if (gl.log_level < 0)
		gl.log_level = gl.debug ? LOG_INFO : LOG_NOTICE;

	if (dump) {
		gl.log_stderr = TRUE;
		return dump_config (dump, DEFAULT_TUN, dump_bind, dump_mode, dump_sites, dump_apps);
	}

	_LOGD ("nm-xray-service (version " NM_XRAY_VERSION ") starting...");

	plugin = g_initable_new (NM_TYPE_XRAY_PLUGIN,
	                         NULL,
	                         &error,
	                         NM_VPN_SERVICE_PLUGIN_DBUS_SERVICE_NAME,
	                         bus_name ? bus_name : NM_DBUS_SERVICE_XRAY,
	                         NM_VPN_SERVICE_PLUGIN_DBUS_WATCH_PEER,
	                         !gl.debug,
	                         NULL);
	if (!plugin) {
		_LOGW ("Failed to initialize a plugin instance: %s", error->message);
		return EXIT_FAILURE;
	}

	loop = g_main_loop_new (NULL, FALSE);
	if (!persist)
		g_signal_connect (plugin, "quit", G_CALLBACK (quit_mainloop), loop);
	g_unix_signal_add (SIGTERM, signal_handler, loop);
	g_unix_signal_add (SIGINT, signal_handler, loop);

	g_main_loop_run (loop);

	real_disconnect (plugin, NULL);
	g_object_unref (plugin);
	wait_dying (); /* don't leave an orphan xray behind */
	if (gl.kernel_cleanup_id) {
		g_clear_handle_id (&gl.kernel_cleanup_id, g_source_remove);
		kernel_cleanup ();
	}
	g_main_loop_unref (loop);
	return EXIT_SUCCESS;
}
