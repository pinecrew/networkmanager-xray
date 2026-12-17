# Configuration

## Connection options (`vpn.data`)

| key           | default            | meaning |
|---------------|--------------------|---------|
| `config`      | (none)             | path to an Xray client config, read by root; used when `vpn.secrets.config-json` is unset (shared connections only) |
| `xray-path`   | `/usr/bin/xray`, then `/usr/local/bin/xray` | Xray binary (shared connections only) |
| `tun-name`    | `xray0`            | TUN device name; must not exist yet |
| `mtu`         | `1500`             | TUN MTU |
| `address`     | `172.19.0.1/30`    | IPv4 address of the TUN interface |
| `dns`         | `1.1.1.1`          | comma-separated IPv4 DNS servers, queried through the tunnel |
| `bind-uplink` | `yes`              | bind outbounds to the VPN's base device (the physical uplink) |
| `split-mode`  | `off`              | `exclude`: listed sites/apps bypass the VPN; `include`: only they use it |
| `split-sites` | (none)             | space-separated sites, see [Split tunnelling](#split-tunnelling) |
| `split-apps`  | (none)             | space-separated application IDs, see [Split tunnelling](#split-tunnelling) |

The imported Xray config is stored as the secret `vpn.secrets.config-json`
(flags 0, system-owned). NetworkManager keeps it in the root-only keyfile under
`/etc/NetworkManager/system-connections/`. `nmcli` hides it unless you pass `--show-secrets`.

Standard NetworkManager settings work as usual. For example, `ipv4.never-default yes`
plus `ipv4.routes` routes only a few subnets through the VPN, and a Wi-Fi profile's
`connection.secondaries` brings the VPN up with that network.

## What import accepts

A file holding either:

- a share link on its first line: `vless://…` or `trojan://…`, with transport
  tcp/raw, ws, grpc, httpupgrade, xhttp or kcp, and security none, tls or reality; or
- an Xray client config in JSON: anything with an `outbounds` array. Any
  protocol Xray supports works here, including VMess and Shadowsocks.

## The Plasma editor

The VPN page shows the stored config as an overview: protocol, server, transport
and TLS/REALITY parameters. The user ID and password stay hidden until you click
the eye button.

- **Edit Configuration…** opens the config as JSON, keeping its own key order.
  You can paste a link or JSON over it to replace it. The text is checked as you
  type, and OK stays disabled until it converts.
- A new connection shows **Import Configuration…** instead of the overview.
- **Add…** beside *Sites* opens one search box. Type or paste domains, web
  addresses or IP networks, or search the geosite lists and geoip countries in
  `/usr/share/xray/*.dat` or, failing that, `/usr/share/v2ray/*.dat`, then tick
  as many as you need.
- **Add…** beside *Applications* lists running apps first, then installed ones,
  or takes any app ID.

## Using a config file instead of import

A shared connection can point at a root-only config file instead of carrying the config as a secret:

```sh
sudo install -Dm600 -o root -g root config.json /etc/nm-xray/myserver.json
nmcli connection add type vpn con-name myserver ifname '*' \
    vpn-type org.freedesktop.NetworkManager.xray \
    vpn.data "config=/etc/nm-xray/myserver.json"
```

To see the config the plugin will hand to Xray (the output contains credentials):

```sh
sudo /usr/lib/nm-xray-service --dump-config /etc/nm-xray/myserver.json | xray run -test -config stdin:
```

## Split tunnelling

```sh
nmcli connection modify MST +vpn.data split-mode=exclude \
    +vpn.data "split-sites=example.ru geosite:category-ru geoip:ru" \
    +vpn.data "split-apps=org.telegram.desktop steam"
nmcli connection down MST; nmcli connection up MST
```

### Sites

Sites are matched by Xray's router, using the host name it sniffs from TLS SNI,
HTTP Host or QUIC. One entry each:

- `example.com`: the domain and its subdomains
- `full:www.example.com`: exactly that host
- `geosite:LIST`: a list from `v2ray-domain-list-community`, e.g. `category-ads-all`
- `10.0.0.0/8`, `203.0.113.7`: addresses
- `geoip:CC`: a country from `v2ray-geoip`

Connections to a bare IP (no host name) only match IP and geoip entries.

### Apps

Apps are matched by cgroup. Plasma, GNOME and `systemd-run --user` start each
app in its own unit (`app-<ID>@….service` or `app-<ID>-….scope`). The ID is
what the editor shows in parentheses after the app name, usually the desktop
file name.

- All of an app's processes are covered, including helpers it starts later.
- Scopes an app starts for its children under its own name count as the app:
  ghostty's `app-ghostty-surface-…` and kitty's `kitty-<pid>-<n>.scope` (one
  per window's shell).
- An app started from a terminal is in the terminal's cgroup instead.
- The service watches `app.slice` and adds new instances as they start.

How the traffic is actually steered is described in
[architecture.md](architecture.md#split-tunnelling).

## Firewall zone

With firewalld running, NetworkManager puts the tunnel interface (`xray0`) into
the connection's `connection.zone` (or firewalld's default zone) and removes it
on disconnect. The plugin itself isn't involved. Set the zone on the *General
configuration* tab in Plasma or with nmcli:

```sh
nmcli connection modify MST connection.zone trusted
nmcli connection down MST; nmcli connection up MST
firewall-cmd --get-zone-of-interface=xray0
```

The zone only filters traffic arriving on `xray0`. Xray accepts nothing from the
server side that the client did not open, so in practice that traffic is only
replies, which every zone lets through. The split-tunnel rules live in their own
nft table (`inet nm_xray`), separate from firewalld's. The two have not yet been
tested together.

## Trying it next to another VPN

To test without giving up an existing tunnel, route a single address through it:

```sh
nmcli connection add type vpn con-name xray-test ifname '*' \
    vpn-type org.freedesktop.NetworkManager.xray \
    vpn.data "config=/etc/nm-xray/myserver.json" \
    ipv4.never-default yes ipv4.routes "104.16.124.96/32" connection.autoconnect no
nmcli connection up xray-test
ip route get 104.16.124.96          # -> dev xray0
```

Pick an address the other VPN doesn't route itself. Some VPN clients add metric-0
host routes, for example for their DNS servers (often 1.1.1.1), and those beat
NetworkManager's metric-50 VPN routes.

## Logs and debugging

The service and Xray log to the NetworkManager journal:

```sh
journalctl -u NetworkManager -f | grep -E 'nm-xray|xray'
```

For debug output, set `NM_VPN_LOG_LEVEL=7` in NetworkManager's environment, or
run `nmcli general logging level TRACE domains VPN_PLUGIN`.

After changing settings, run `down` and then `up`. Running `up` on a VPN that is already active is refused.
