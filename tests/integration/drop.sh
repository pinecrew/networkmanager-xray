#!/bin/bash
# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# Privilege drop under NetworkManager's capability bounding set (no CAP_SETPCAP).
# Needs root; skipped otherwise. Usage: sudo tests/integration/drop.sh [user]
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=${BUILD:-$ROOT/build}
TEST_DROP=${TEST_DROP:-$BUILD/tests/test-drop}
[ "$(id -u)" = 0 ] || { echo "skip  drop.sh (needs root)"; exit 77; }
U=${1:-nobody}
B=+dac_override,+kill,+setgid,+setuid,+net_bind_service,+net_admin,+net_raw,+sys_module,+sys_chroot,+audit_write,+bpf
out=$(setpriv --bounding-set=-all,$B -- "$TEST_DROP" "$U")
uid=$(id -u "$U")
echo "$out" | grep -q "^Uid:	$uid	$uid	$uid	$uid$" &&
echo "$out" | grep -q "^CapEff:	0000000000001000$" &&
echo "$out" | grep -q "^CapAmb:	0000000000001000$" &&
echo "$out" | grep -q "^NoNewPrivs:	1$" &&
echo "$out" | grep -q "^exit=0$" && { echo "ok    xray child runs as $U with CAP_NET_ADMIN only, no_new_privs"; exit 0; }
echo "FAIL  privilege drop:"; echo "$out"; exit 1
