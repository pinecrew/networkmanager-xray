# AGENTS.md

A NetworkManager VPN plugin for Xray-core (VLESS/Reality, Trojan) that uses
Xray's own TUN device, plus a Plasma (plasma-nm) UI plugin. Read
[docs/development.md](docs/development.md) for layout, build options, tests,
packaging and licensing; [docs/architecture.md](docs/architecture.md) for how
the service, split tunnelling and privilege drop work;
[docs/configuration.md](docs/configuration.md) for every `vpn.data` key;
[docs/security.md](docs/security.md) for the threat model.

## Layout

| dir | artifact |
|---|---|
| `shared/` | `libxray-common.a`: share-link parsing, JSON import, split-tunnel parsing and cgroup matching, geodata names |
| `service/` | `nm-xray-service`, the root D-Bus VPN service: runs `xray`, sets up nftables / policy routing for split tunnelling, drops privileges |
| `editor/` | `libnm-vpn-plugin-xray.so`: libnm editor plugin (`nmcli connection import type xray`) |
| `plasma/` | `plasmanetworkmanagement_xrayui.so` (Qt 6 / KF6) and its headless `selftest` |
| `data/` | `.name` file, D-Bus policy, sysusers entry |
| `tests/` | `unit/` (no network, no root) and `integration/` (real `xray`; `drop.sh` needs root) |
| `packaging/` | `aur/<pkgname>/PKGBUILD` (release recipes, one per package) and `arch/<pkgname>/PKGBUILD` (local builds) |

## Build and test (development loop)

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBEXECDIR=lib \
    -DPLASMA_NM_SOURCE_DIR=$PWD/packaging/arch/plasma-nm-vpn-plugin-xray/src/plasma-nm-6.8.3
cmake --build build -j
ctest --test-dir build --output-on-failure
```

- The Plasma plugin compiles against the **source tree** of the installed
  plasma-nm version. A `makepkg` run in `packaging/arch/plasma-nm-vpn-plugin-xray`
  extracts it to `packaging/arch/plasma-nm-vpn-plugin-xray/src/plasma-nm-<ver>`.
  Without it, configure with `-DBUILD_PLASMA=OFF`.
- Tests whose requirements are missing report *Skipped*, not failed.
  `integration-drop` always skips unless run as root.
- Single test binaries live in `build/tests/` (e.g. `build/tests/test-split`
  prints one `ok`/`FAIL` line per case).
- `nm-xray-service --dump-config` prints the Xray config the service would
  generate, without D-Bus or root. Its output contains credentials.

## Installing locally: always via `packaging/arch/<pkgname>/PKGBUILD`

Do not `cmake --install` into `/usr` on the dev machine: the installed files are
owned by pacman packages. Reinstall by building packages from the working tree,
one directory per package, the service first (the Plasma package depends on it):

```sh
cd packaging/arch/networkmanager-vpn-plugin-xray
makepkg -f     # build-only test; check() runs the C tests
makepkg -fi    # build and install exactly the package just built (asks for sudo)
cd ../plasma-nm-vpn-plugin-xray
makepkg -fi    # Plasma plugin only (-DBUILD_CORE=OFF); check() runs its selftest
```

- Each `packaging/arch/<pkgname>/PKGBUILD` sources `../../aur/<pkgname>/PKGBUILD`
  and then `../local.sh`, which only replaces the project source and adds a
  `prepare()` that copies the **working tree (uncommitted changes included)**;
  `build()`, `check()` and `package()` are exactly the AUR package's. A
  successful `makepkg` is therefore also the test that the AUR package builds
  and passes its tests; run it after changing CMake files, install rules,
  `data/`, or the PKGBUILDs.
- `pkgver`/`pkgrel` stay the same between local builds; `pacman -U` reinstalls
  the same version fine, and `-f` makes `makepkg` overwrite the old package file.
  Older `*.pkg.tar.zst` files pile up in `packaging/arch/<pkgname>/`; when installing by
  hand with `pacman -U`, name the current `pkgver-pkgrel`, not a glob.
- Installing needs sudo. Ask the user for the password; never guess it.

### After installing

- **Reconnect the VPN** for service changes to take effect:
  `nmcli c down <name>; nmcli c up <name>`. A connection that was up during the
  install keeps the old `nm-xray-service` process, and that process may still be
  the old binary. Check with `sudo ls -l /proc/$(pgrep -x nm-xray-service)/exe`:
  `(deleted)` means it is stale. Builds older than commit `919c352` wait 2 s
  before quitting, so an immediate down/up reuses them: wait a few seconds
  between down and up once.
- Plasma plugin changes need System Settings (or the applet) restarted.
- Verify on the live system, not only in tests: e.g.
  `sudo nft list table inet nm_xray` for split-by-app sets,
  `sudo journalctl -u NetworkManager --since -5min` for service logs (the user
  is not in `systemd-journal`, so it needs sudo).

## Conventions

- **C** (`shared/`, `service/`, `editor/`, `tests/`): NetworkManager VPN plugin
  style, enforced by `.clang-format`: tabs, a space before `(`, 100 columns,
  return type and function brace on their own lines. GLib idioms
  (`g_autofree`, `g_autoptr`, `g_clear_handle_id`, `GError`).
- **C++** (`plasma/`): KDE style from `plasma/.clang-format`. User-visible
  strings go through `i18n`/`i18nc`; C strings through `_()` (gettext, see `po/`).
- Format only the files you change: `clang-format -i <file>`.
- Every source file carries an SPDX header: `GPL-2.0-or-later` everywhere except
  `plasma/`, which uses `GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL`
  so it can move into plasma-nm unchanged.
- Follow upstream NetworkManager plugins (NetworkManager-openvpn) and plasma-nm
  for behaviour as well as style; when in doubt, read their source.
- Split-by-app matching (`shared/xray-split.c`) is tested against **real cgroup
  names** copied from a running session (`ls /sys/fs/cgroup/user.slice/user-$UID.slice/user@$UID.service/app.slice/`).
  Add the real name to `tests/unit/test-split.c` when fixing a new app.
- Update the docs in `docs/` and `README.md` in the same commit as the
  behaviour they describe.

## Git

- Commit subjects are scope-based, as in NetworkManager:
  `<scope>: <imperative summary>`, lowercase after the colon, no trailing
  period, about 72 columns at most. Example:
  `service: quit as soon as the connection stops`.
- Pick the scope from what the change is about:

  | scope | covers |
  |---|---|
  | `service` | `service/` (nm-xray-service, policy routing, privilege drop) |
  | `split` | split tunnelling: `shared/xray-split.*`, its nftables/cgroup handling |
  | `uri`, `import`, `geodata` | the matching `shared/xray-*` module |
  | `editor` | `editor/` (libnm editor plugin) |
  | `plasma` | `plasma/` |
  | `data` | `data/` (`.name` file, D-Bus policy, sysusers) |
  | `po` | translations and gettext setup |
  | `tests` | test-only changes (fixes ship their tests in the same commit) |
  | `build` | CMake, `.clang-format`, repository layout |
  | `packaging` | `packaging/` PKGBUILDs |
  | `docs` | `README.md`, `docs/`, `AGENTS.md` alone |
  | `all` | genuinely tree-wide changes (mass renames, reformatting) |

  If a change needs two scopes, it is usually two commits; otherwise use the
  scope of the behaviour that changed (docs and tests ride along with it).
- The body explains the cause and the fix, wrapped at 72 columns.
