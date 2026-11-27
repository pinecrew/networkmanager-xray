# NetworkManager Xray

Connect to [Xray](https://github.com/XTLS/Xray-core) servers (VLESS, Reality,
XTLS-Vision, Trojan, …) as an ordinary NetworkManager VPN: from the Plasma
network applet, from System Settings, or with `nmcli`.

- **Paste and go:** import a `vless://` or `trojan://` share link, or any Xray client config in JSON.
- **Lean:** one `xray` process using Xray's own TUN device. No tun2socks, no local SOCKS proxy.
- **Native:** NetworkManager sets addresses, routes and DNS, as it does for any other VPN.
- **Split tunnelling:** send chosen sites, IP ranges, geosite/geoip lists or apps around the VPN, or only through it.
- **Safe to share:** users can own and edit a private connection without admin rights, and Xray itself always runs unprivileged.

> **Status: prototype.** IPv4 only. IPv6 traffic is not tunnelled (see [Limitations](#limitations)).

## Install

Arch Linux:

```sh
cd packaging/arch
makepkg -si                 # or: paru -Ui
sudo systemctl reload dbus  # pick up the D-Bus policy without a reboot
```

This installs two packages:

- `networkmanager-vpn-plugin-xray`: the VPN service and `nmcli` support. Needs `xray`.
- `plasma-nm-vpn-plugin-xray`: the Plasma UI. It is tied to your plasma-nm version. When plasma-nm moves to a new 6.x series, pacman holds the upgrade back until you rebuild this package ([why](docs/development.md#the-plasma-plugin-and-plasma-nm-versions)).

Other distributions: build from source, see [docs/development.md](docs/development.md).

## Add a connection

**Plasma:** System Settings → Connections → **+** → *Import VPN connection…*, then pick
a file that contains a share link (`.vless`, `.trojan`, `.txt`) or an Xray config (`.json`).
You can also add an *Xray (VLESS/Trojan)* connection and click **Import Configuration…** to paste a link.

**nmcli:**

```sh
echo 'vless://UUID@HOST:PORT?security=reality&pbk=…&sni=…#My server' > link.txt
nmcli connection import type xray file link.txt && rm link.txt
nmcli connection up "My server"
```

The connection takes its name from the link's `#fragment`. The config is
stored as a secret that only root can read.

## Split tunnelling

In Plasma, use the *Split tunneling* group on the connection's VPN page. With nmcli:

```sh
nmcli connection modify "My server" +vpn.data split-mode=exclude \
    +vpn.data "split-sites=example.com geosite:category-ru geoip:ru" \
    +vpn.data "split-apps=org.telegram.desktop steam"
nmcli connection down "My server"; nmcli connection up "My server"
```

- `exclude` sends the listed sites and apps around the VPN.
- `include` sends only the listed sites and apps through it.

`geosite:` and `geoip:` entries need `v2ray-domain-list-community` and `v2ray-geoip`.
All options are in [docs/configuration.md](docs/configuration.md).

## Troubleshooting

```sh
journalctl -u NetworkManager -f | grep -E 'nm-xray|xray'
```

After changing settings, run `down` and then `up`. Running `up` on a connection that is already active is refused.
More in [docs/configuration.md](docs/configuration.md#logs-and-debugging).

## Limitations

- **IPv6 is not tunnelled.** If your network has IPv6, that traffic goes around the VPN.
- **`vmess://` and `ss://` links can't be imported yet.** Import the server's JSON config instead.
- **No GNOME editor.** GNOME users can still import and connect with `nmcli`.
- **Split tunnelling is IPv4 only.** Sites are matched by host name, so an app that connects to a bare IP only matches IP and geoip entries.

## Documentation

- [Configuration](docs/configuration.md): every connection option, split tunnelling in detail, firewall zones, configs without import
- [Security](docs/security.md): private connections, how Xray is sandboxed, where secrets live
- [Architecture](docs/architecture.md): how it works and why it is built this way
- [Development](docs/development.md): building from source, tests, packaging, repository layout

## License

[GPL-2.0-or-later](LICENSE); the Plasma plugin in `plasma/` is
GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL, as KDE requires.
