# Development

## Repository layout

One directory per built artifact, plus the code they share:

```
shared/        libxray-common.a: share links, JSON import, split-tunnel parsing, geodata names
service/       nm-xray-service: the D-Bus VPN service (policy checks and privilege drop included)
editor/        libnm-vpn-plugin-xray.so: NMVpnEditorPlugin for libnm clients (nmcli import)
plasma/        plasmanetworkmanagement_xrayui.so: plasma-nm UI plugin, plus its headless selftest
data/          nm-xray-service.name.in, D-Bus policy, sysusers entry
tests/unit/        no network, no xray, no root
tests/integration/ run real xray on generated configs; drop.sh needs root
docs/          this documentation
packaging/arch/    split PKGBUILD for both packages
```

Directory names say what each part is rather than following upstream
conventions (`src/`, `properties/`). In this project "plugin" could mean any of
four things, so no directory is called that.

## Building

Requirements: CMake ≥ 3.22, a C compiler, `libnm`, `json-glib`, `glib2`.
The Plasma plugin also needs a C++20 compiler, Qt 6, KDE Frameworks 6
(CoreAddons, I18n, WidgetsAddons, NetworkManagerQt, Service),
extra-cmake-modules, plasma-nm, and plasma-nm's source tree (see below).

```sh
cmake -S . -B build \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBEXECDIR=lib \
    -DPLASMA_NM_SOURCE_DIR=/path/to/plasma-nm-6.8.3
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build                       # everything
sudo cmake --install build --component core      # service + nmcli support only
sudo cmake --install build --component plasma    # Plasma plugin only
```

Without Plasma: `-DBUILD_PLASMA=OFF` (no Qt or KDE needed). Only the Plasma
plugin, against an installed service: `-DBUILD_CORE=OFF`.

| option | default | |
|---|---|---|
| `BUILD_CORE` | `ON` | build the service, the libnm editor plugin, data files, translations and the C tests |
| `BUILD_PLASMA` | `ON` | build the Plasma plugin |
| `BUILD_TESTING` | `ON` | build the tests (with `BUILD_CORE`) and the Plasma selftest (with `BUILD_PLASMA`) |
| `PLASMA_NM_SOURCE_DIR` | | plasma-nm source tree matching the installed version |
| `CMAKE_INSTALL_LIBEXECDIR` | `libexec` | where `nm-xray-service` goes; Arch uses `lib` |
| `NM_PLUGIN_DIR` | `<libdir>/NetworkManager` | editor plugin and `VPN/*.name` |
| `DBUS_SYSTEM_POLICY_DIR` | `<datadir>/dbus-1/system.d` | D-Bus policy |
| `SYSUSERS_DIR` | `lib/sysusers.d` | `nm-xray` system user |
| `PLASMA_VPN_PLUGIN_DIR` | `<Qt plugins>/plasma/network/vpn` | Plasma plugin |

NetworkManager and D-Bus only read their own directories, so a working install
needs `CMAKE_INSTALL_PREFIX=/usr`. After installing, run `systemd-sysusers` and
reload D-Bus (`systemctl reload dbus`). Packages do both for you.

## Tests

`ctest` runs:

| test | needs |
|---|---|
| `unit-split`, `unit-policy`, `unit-geodata` | nothing |
| `integration-uri` | `xray`, `python3`; converts sample links and validates each result with `xray run -test` |
| `integration-split` | `xray`, `python3`; runs `nm-xray-service --dump-config` with split settings and checks the routing rules; the geosite/geoip case runs only if `v2ray-domain-list-community` and `v2ray-geoip` are installed |
| `integration-drop` | root; checks that the xray child keeps only `CAP_NET_ADMIN` under NetworkManager's bounding set |
| `plasma-selftest` | Plasma build; loads the plugin as plasma-nm does, offscreen, and imports a link |

Tests whose requirements are missing report *Skipped* (exit code 77) rather than failing.
To run the root-only test:

```sh
sudo env TEST_DROP=$PWD/build/tests/test-drop tests/integration/drop.sh
```

The integration scripts find the binaries in `./build` by default. Override that
with `BUILD=…`, or point at each binary with `TEST_URI`, `TEST_DROP` and `NM_XRAY_SERVICE`.

## The Plasma plugin and plasma-nm versions

plasma-nm's plugins link its private `libplasmanm_editor.so`. That library
installs no headers and has no stable ABI. This plugin therefore:

- compiles against the plasma-nm **source tree** of the installed version
  (`PLASMA_NM_SOURCE_DIR`, with a one-line export header in `plasma/shim/` that
  plasma-nm normally generates at build time), and
- must be rebuilt whenever plasma-nm changes, at least for each new 6.x series.

On Arch the PKGBUILD downloads the matching plasma-nm source (`_plasmanmver`),
and the Plasma package depends on `plasma-nm>=X.Y.Z, <X.Y.99`. When plasma-nm
moves to a new series, pacman refuses the upgrade until you bump `_plasmanmver`
and its checksum and rebuild.

The lasting fix would be to upstream the plugin into plasma-nm, which already
carries plugins for other third-party VPN types.

## Packaging (Arch / AUR)

There are two PKGBUILDs that share one definition:

| file | builds from | used for |
|---|---|---|
| `packaging/aur/PKGBUILD` | git tag `${pkgver}` at `url` | the AUR package; the only full recipe |
| `packaging/arch/PKGBUILD` | the working tree | local test builds before tagging |

The local one sources `../aur/PKGBUILD` and replaces only `source` and `prepare()`,
so a local build runs exactly the `build()`, `check()` and `package()` the AUR
package will run. Both build the two packages from one CMake build, installed
twice with `--component core` and `--component plasma`.

```sh
cd packaging/arch && makepkg -si      # test the current tree
```

Releasing:

1. Bump `pkgver` (reset `pkgrel=1`) in `packaging/aur/PKGBUILD`, the `project()` VERSION in
   `CMakeLists.txt` and `Version` in `plasma/plasmanetworkmanagement_xrayui.json`;
   commit, then tag and push `${pkgver}` (no `v` prefix).
2. Copy that PKGBUILD into the AUR repository (`ssh://aur@aur.archlinux.org/networkmanager-vpn-plugin-xray.git`),
   run `makepkg --printsrcinfo > .SRCINFO`, commit both and push.

The project source comes from a git tag, so its checksum is `SKIP` and doesn't
need updating. Only the plasma-nm tarball has a checksum. When plasma-nm moves to
a new series, bump `_plasmanmver`, its checksum and `pkgrel`, then push to the AUR again.
No new tag is needed.

Split packages share `pkgver` and `pkgrel`, so a plasma-nm rebuild also bumps the
service package, even though its files don't change.

`xray` appears in two places. It's a runtime `depends` of the service package,
because the service runs it. It's also in the global `checkdepends`, because
`makepkg` doesn't install per-package `depends` before `check()`, and the
integration tests run xray.

Before the first AUR upload, publish the repository and replace the `FIXME` `url`
in `packaging/aur/PKGBUILD`.

## License

The project is GPL-2.0-or-later (`LICENSE`, and an SPDX header in every source
file), except `plasma/` (see below). The choice follows from what the code links:

| part | links | effect |
|---|---|---|
| service, editor plugin | libnm, GLib, json-glib (LGPL-2.1-or-later) | any GPL works |
| Plasma plugin | `libplasmanm_editor.so`, which contains plasma-nm code under GPL-2.0-only OR GPL-3.0-only; Qt 6 (LGPL-3.0); KDE Frameworks (LGPL) | the built plugin can only be distributed under GPL-3.0, so our code must allow GPL-3.0 |
| xray | runs as a separate process (MPL-2.0) | no constraint |

GPL-2.0-or-later satisfies both rows, and it's the license of the upstream
NetworkManager VPN plugins. Keep new files outside `plasma/` under the same
SPDX header.

`plasma/` instead uses the license KDE requires for plasma-nm contributions,
`GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL` (texts in
`plasma/LICENSES/`), so the plugin can move into plasma-nm unchanged. It also
allows GPL-3.0, so the row above still holds.
