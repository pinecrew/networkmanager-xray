# Security

## Xray runs unprivileged

`nm-xray-service` runs as root, because NetworkManager starts it that way. It
never runs Xray as root:

- Xray always runs as the system user `nm-xray`, created from
  `/usr/lib/sysusers.d/nm-xray.conf`.
- It keeps only `CAP_NET_ADMIN`, which it needs to create the TUN device, and runs with `no_new_privs` set.
- Its config arrives on stdin from an in-memory file (`memfd`), so the config is never
  written to disk, and Xray can read and write only what any unprivileged user can.

This applies to every connection, shared or private. As a result, files that an
Xray config refers to (a client certificate, for example) must be readable by `nm-xray`.

## Private connections

A connection is *private* when `connection.permissions` names its users (in
Plasma, untick "All users may connect to this network"). Its owner can edit and
connect it without admin rights, so the service treats its settings as
untrusted. In a private connection, the service:

- always runs `/usr/bin/xray`, and refuses `xray-path`
- refuses `config` file paths (store the config in `vpn.secrets.config-json` instead)
- refuses `ext:` file lists in `split-sites`
- refuses unix socket server addresses (`/path`, `@abstract`) anywhere in the outbounds
- refuses `sockopt.mark` and `sockopt.tproxy` in the outbounds: they use Xray's
  `CAP_NET_ADMIN` to slip past policy routing and firewall marks, or to send from
  addresses that are not the host's
- lets `split-apps` steer only its owners' apps

For any connection, `tun-name` must be a plain interface name that does not exist yet.

```sh
sudo nmcli connection modify MST connection.permissions user:$USER   # once, as admin
nmcli connection modify MST +vpn.data split-mode=exclude              # from now on, no password
```

This is what `supports-safe-private-file-access=true` in `nm-xray-service.name`
promises NetworkManager: a private connection can't make the root service read
files or run programs on its behalf.

## Secrets

The whole Xray config, including the user ID or password, is one system-owned
secret (`vpn.secrets.config-json`, flags 0). It lives in the root-only keyfile in
`/etc/NetworkManager/system-connections/`. Agent-owned secrets (kept in a
per-user keyring) are not supported yet.

`nm-xray-service --dump-config` prints the effective config with credentials in
it. Don't paste its output anywhere public.

## Kernel state

Split tunnelling adds an nft table `inet nm_xray`, `ip rule` entries at priorities
7870 and 7871, and routing table 7872. All of it is removed on disconnect and
before each connect, so a crashed session can't leave rules behind for the next one.
