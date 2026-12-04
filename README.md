# NetworkManager Xray

Use [Xray](https://github.com/XTLS/Xray-core) servers (VLESS, Reality,
XTLS-Vision, Trojan, …) like any other VPN on Linux: connect from the Plasma
network applet, set it up in System Settings, or script it with `nmcli`.

- **Paste and go:** import a `vless://` or `trojan://` share link, or an Xray client config in JSON.
- **Lean:** one `xray` process using Xray's own TUN device. No tun2socks, no local SOCKS proxy.
- **Native:** NetworkManager sets the addresses, routes and DNS, as it does for any other VPN.
- **Split tunnelling:** route chosen sites, IP ranges, country lists or apps around the VPN, or only those through it.
- **Safe to share:** a user can own and edit a private connection without admin rights, and Xray itself never runs as root.

> **Status: prototype.** It works day to day, but expect rough edges.
> IPv6 traffic is not tunnelled yet (see [Limitations](#limitations)).

## Install

### Arch Linux

There are two packages in the AUR:

- `networkmanager-vpn-plugin-xray`: the VPN itself and `nmcli` support. Needs
  only `libnm` and `json-glib` to build, no Qt or KDE.
- `plasma-nm-vpn-plugin-xray`: the Plasma settings and applet integration.

```sh
paru -S networkmanager-vpn-plugin-xray plasma-nm-vpn-plugin-xray
```

Any package that provides `xray` works: `xray` (built from source), `xray-bin`
(the upstream release binary) or `xray-git`. Your AUR helper may ask which one
to use; to pick in advance, install it first, e.g. `paru -S xray-bin`.

The Plasma package is built for one plasma-nm release series. When plasma-nm
moves to a new 6.x series, pacman holds the upgrade back until you rebuild and
reinstall it ([why](docs/development.md#the-plasma-plugin-and-plasma-nm-versions)).

To build the current source instead, clone this repository and build each
package in its directory, the service first:

```sh
cd packaging/arch/networkmanager-vpn-plugin-xray && makepkg -si
cd ../plasma-nm-vpn-plugin-xray && makepkg -si
```

For sites and countries in split tunnelling (`geosite:` / `geoip:`), also
install `v2ray-domain-list-community` and `v2ray-geoip`.

### Other distributions

Build from source with CMake; see [docs/development.md](docs/development.md#building).
GNOME and other desktops can use the VPN through `nmcli`.

## Add a connection

### In Plasma

System Settings → **Connections** → **+**, then either:

- **Import VPN connection…** and pick a file with a share link (`.vless`, `.trojan`, `.txt`)
  or an Xray config (`.json`), or
- choose **Xray (VLESS/Trojan)**, click **Import Configuration…** and paste a link or config.

The connection then shows up in the network applet like any other VPN.

### With nmcli

```sh
echo 'vless://UUID@HOST:PORT?security=reality&pbk=…&sni=…#My server' > link.txt
nmcli connection import type xray file link.txt && rm link.txt
nmcli connection up "My server"
```

The connection is named after the part of the link after `#`.

Your server credentials are stored as a system secret that only root can read.
See [docs/security.md](docs/security.md) for details and for private,
per-user connections.

## Split tunnelling

Choose a mode:

- **Exclude:** everything goes through the VPN except the listed sites and apps.
- **Include:** only the listed sites and apps go through the VPN.

In Plasma, open the connection and use the **Split tunneling** group: **Add…**
next to *Sites* takes domains, IP ranges and country lists; **Add…** next to
*Applications* lists running and installed apps. With nmcli:

```sh
nmcli connection modify "My server" +vpn.data split-mode=exclude \
    +vpn.data "split-sites=example.com 10.0.0.0/8 geosite:category-ru geoip:ru" \
    +vpn.data "split-apps=org.telegram.desktop kitty"
nmcli connection down "My server"; nmcli connection up "My server"
```

Good to know:

- An app's helper processes are included. So are the shells of terminals that
  give each window its own scope (kitty, ghostty).
- A program you start *from* a terminal follows the terminal's rule, not its own.
- Changes apply the next time you connect.

All options and matching rules: [docs/configuration.md](docs/configuration.md#split-tunnelling).

## Troubleshooting

- **Settings changed but nothing happened:** disconnect and connect again.
  `nmcli connection up` on an active connection is refused rather than reapplied.
- **Logs:** `sudo journalctl -u NetworkManager -f | grep -E 'nm-xray|xray'`.
  For more detail, see [Logs and debugging](docs/configuration.md#logs-and-debugging).
- **Running it next to another VPN:** see
  [docs/configuration.md](docs/configuration.md#trying-it-next-to-another-vpn).

## Limitations

- **IPv6 is not tunnelled.** If your network has IPv6, that traffic goes around the VPN.
- **`vmess://` and `ss://` links can't be imported yet.** Import the server's JSON config instead.
- **No GNOME settings page.** GNOME users can import and connect with `nmcli`.
- **Split tunnelling is IPv4 only.** Sites are matched by host name, so a connection to a bare IP only matches IP ranges and `geoip:` entries.

## Documentation

- [Configuration](docs/configuration.md): every connection option, split tunnelling in detail, firewall zones, using a config file instead of import
- [Security](docs/security.md): private connections, how Xray is sandboxed, where secrets are kept
- [Architecture](docs/architecture.md): how it works and why it is built this way
- [Development](docs/development.md): building from source, tests, packaging

## License

[GPL-2.0-or-later](LICENSE). The Plasma plugin in `plasma/` is
GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL, as KDE requires.
