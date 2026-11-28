# Architecture

## Components

```
nmcli / Plasma ──▶ NetworkManager ──D-Bus──▶ nm-xray-service (root)
       │                 │                       │ spawns, as user nm-xray
       │                 │                       ▼
       │                 │                     xray ── TUN xray0 ──▶ server
       │                 └─ loads libnm-vpn-plugin-xray.so (import, for nmcli/libnm)
       └─ Plasma loads plasmanetworkmanagement_xrayui.so (editor, import, connect)
```

| Component | Built from | Package |
|---|---|---|
| `nm-xray-service`: D-Bus VPN service that NetworkManager starts | `service/` | `networkmanager-vpn-plugin-xray` |
| `libnm-vpn-plugin-xray.so`: `NMVpnEditorPlugin` used by libnm clients, mainly for import | `editor/` | `networkmanager-vpn-plugin-xray` |
| `nm-xray-service.name`, D-Bus policy, sysusers entry | `data/` | `networkmanager-vpn-plugin-xray` |
| `plasmanetworkmanagement_xrayui.so`: plasma-nm UI plugin | `plasma/` | `plasma-nm-vpn-plugin-xray` |
| `libxray-common.a`: link and JSON import, split-tunnel parsing, geodata names; linked into all of the above | `shared/` | (static, not installed) |

## Connecting

```
nmcli con up  ─▶  NetworkManager  ─D-Bus─▶  nm-xray-service (root)
                                              │ 1. read Xray client config (secret or config= file)
                                              │ 2. rewrite: TUN inbound, server pinned to IPv4,
                                              │    outbounds bound to the physical uplink
                                              │ 3. spawn xray as nm-xray, config on stdin
                                              │ 4. wait for the tun device, report
                                              ▼    tundev + server IP + IPv4 config
                       NetworkManager sets address, routes, DNS, host route to server
```

The service runs a single `xray` process using Xray's native TUN inbound and
leaves the rest to NetworkManager: interface address, routes, DNS (through
systemd-resolved if present), and the host route that keeps the connection to the
server outside the tunnel.

### Why native TUN

Many desktop clients pair Xray with tun2socks. There, every packet goes through
a userspace TCP/IP stack (often gVisor) and a local SOCKS hop before Xray sees
it. Xray's own TUN inbound removes both steps. That means less work per packet,
one process to supervise, and no local proxy port that other programs could use.

### The config rewrite

The rewrite only touches what it has to:

- `inbounds` is replaced by one `tun` inbound (`xray0`, MTU 1500).
- The proxy outbound, the first one that has a server address, is pinned to an
  IPv4 literal. If it was a host name, the service resolves it before the tunnel
  is up and keeps the name where the transport would have used it: the TLS or
  REALITY `serverName` (SNI), the WebSocket, HTTPUpgrade or XHTTP `host` (an
  explicit `headers.Host` is kept instead) and, without TLS, the gRPC
  `authority`. Names already set in the config are left as they are. This
  way Xray never needs DNS to reach its server, and NetworkManager can add a host
  route to a known address. Split tunnelling routes to the same outbound.
- Every outbound except `blackhole` gets `sockopt.interface = <uplink>`, so
  `freedom` (direct) outbounds can't loop back into the tunnel. Set `bind-uplink=no` to turn this off.
- `log.loglevel` defaults to `warning` (no per-connection access log) unless the config sets its own;
  NetworkManager's VPN plugin debug logging raises it to `info` (with the access log) or `debug`.

Known consequences:

- Only the first proxy outbound is pinned. Extra proxy outbounds that use host
  names resolve through the system resolver, which by then is inside the tunnel.
- The uplink is the VPN's base device as NetworkManager reports it at connect
  time (falling back to the lowest-metric default route), not whatever holds
  the default route: with another VPN connected first, that would be the other
  VPN's tun device, and Xray would die with it. NetworkManager tears this VPN
  down together with its base device.

## Split tunnelling

Sites are handled inside Xray, with routing rules plus sniffing. Apps are
handled in the kernel: nftables marks packets by cgroup, and `ip rule` routes the
marked packets.

| mode    | lists        | mechanism |
|---------|--------------|-----------|
| exclude | sites        | Xray routes matches to a `freedom` outbound bound to the uplink |
| exclude | apps         | nftables marks the app's packets; `ip rule` sends them to the uplink, masqueraded |
| include | sites        | matches go to the proxy, everything else to `freedom`; the default route stays on the tunnel |
| include | apps only    | the tunnel is not the default route (`never-default`); marked packets are routed into it |
| include | sites + apps | as above for sites; app packets are SNATed to a second tunnel address (the one after `address`, so its prefix must be /30 or shorter) that Xray proxies unconditionally |

Kernel state lives in the `inet nm_xray` nft table, rules at priorities 7870/7871
and routing table 7872. All of it is removed on disconnect and before each connect.

## Why Plasma needs its own plugin

A NetworkManager VPN has two halves:

1. **The NetworkManager side**, the same on every desktop: the service, the
   `.name` file and a libnm editor plugin. GNOME's `nm-connection-editor` loads a
   separate GTK editor library, which this project doesn't have.
2. **The desktop side.** plasma-nm doesn't use NetworkManager's editor plugins.
   It loads its own Qt plugins from `…/qt6/plugins/plasma/network/vpn/` and picks
   one by matching the connection's service type against `X-NetworkManager-Services`
   in the plugin metadata. Without a matching plugin, Plasma refuses even to
   *activate* the connection ("Plasma is missing support for 'xray' VPN connections").

plasma-nm's own plugins (OpenVPN, OpenConnect, WireGuard, strongSwan, …) are built
inside the `plasma-nm` package, which is why you never install a
`plasma-nm-vpn-plugin-openvpn` on Arch. Xray is a third-party VPN type, so its
plugin has to come from this project.

### Why a separate package, but one repository

- **Separate packages**: GNOME and `nmcli`-only systems get the VPN service
  without Qt, KDE Frameworks or plasma-nm. The Plasma plugin also has to be
  rebuilt for every plasma-nm series (see
  [development.md](development.md#the-plasma-plugin-and-plasma-nm-versions)),
  and keeping it separate stops that churn from touching the service package.
- **One repository**: the Plasma plugin links the same shared code as the service
  and the editor, and the connection keys (`split-*`, `config-json`, …) are a
  contract between the editor and the service. Keeping them together means a
  change to that contract lands on both sides in one commit, under one test run.
  The repository would only split if the Plasma plugin moved upstream into plasma-nm.
