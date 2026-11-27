#!/bin/bash
# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# Convert sample share links and validate each result with `xray run -test`.
# Credentials below are made up; the Reality key pair is generated per run.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=${BUILD:-$ROOT/build}
T=${TEST_URI:-$BUILD/tests/test-uri}
XRAY=${XRAY:-xray}
command -v "$XRAY" >/dev/null && command -v python3 >/dev/null || { echo "skip  uri.sh (needs xray and python3)"; exit 77; }
fail=0

PBK=$($XRAY x25519 | awk -F': *' 'tolower($0) ~ /^(public|password)/ {print $2; exit}')
[ -n "$PBK" ] || { echo "cannot get a Reality public key from '$XRAY x25519'"; exit 1; }
ID=b8c3a3a2-1f0e-4f43-9d55-2b5f0f3f0e11

ok() {   # ok "description" LINK [jq-like python check]
    local desc=$1 link=$2 check=${3:-}
    local out
    if ! out=$($T "$link" 2>/dev/null); then
        echo "FAIL  $desc: rejected: $($T "$link" 2>&1 >/dev/null)"; fail=1; return
    fi
    if ! echo "$out" | $XRAY run -test -config stdin: >/dev/null 2>&1; then
        echo "FAIL  $desc: xray rejected config"; echo "$out" | $XRAY run -test -config stdin: 2>&1 | tail -2; fail=1; return
    fi
    if [ -n "$check" ] && ! echo "$out" | python3 -I -c "import json,sys; c=json.load(sys.stdin); o=c['outbounds'][0]; s=o['streamSettings']; assert $check, 'check failed'" 2>/dev/null; then
        echo "FAIL  $desc: check '$check'"; fail=1; return
    fi
    echo "ok    $desc"
}

bad() {  # bad "description" LINK
    if $T "$2" >/dev/null 2>&1; then echo "FAIL  $1: accepted"; fail=1; else echo "ok    $1 (rejected: $($T "$2" 2>&1 >/dev/null))"; fi
}

ok "vless reality vision" \
   "vless://$ID@203.0.113.7:8443?type=tcp&security=reality&pbk=$PBK&fp=chrome&sni=www.example.com&sid=6ba85179e30d4fc2&flow=xtls-rprx-vision#My%20Server" \
   "s['realitySettings']['publicKey'] and o['settings']['vnext'][0]['users'][0]['flow']=='xtls-rprx-vision'"
ok "vless reality, no type/fp (defaults)" \
   "vless://$ID@203.0.113.7:443?security=reality&pbk=$PBK&sni=a.example" \
   "s['network']=='tcp' and s['realitySettings']['fingerprint']=='chrome'"
ok "vless ws tls, hostname server" \
   "vless://$ID@cdn.example.com:443?type=ws&security=tls&path=%2Fws%3Fed%3D2048&host=cdn.example.com&sni=cdn.example.com&alpn=h2,http/1.1&fp=firefox#ws" \
   "s['wsSettings']['path']=='/ws?ed=2048' and s['tlsSettings']['alpn']==['h2','http/1.1']"
ok "vless grpc multi" \
   "vless://$ID@203.0.113.7:443?type=grpc&security=tls&serviceName=svc&mode=multi&sni=g.example" \
   "s['grpcSettings']['multiMode'] is True"
ok "vless xhttp with extra" \
   "vless://$ID@203.0.113.7:443?type=xhttp&security=reality&pbk=$PBK&sni=x.example&path=%2Fx&mode=auto&extra=%7B%22xPaddingBytes%22%3A%22100-1000%22%7D" \
   "s['xhttpSettings']['extra']['xPaddingBytes']=='100-1000'"
ok "vless tcp http header" \
   "vless://$ID@10.0.0.5:80?type=tcp&headerType=http&host=a.example,b.example&path=%2F" \
   "s['tcpSettings']['header']['request']['headers']['Host']==['a.example','b.example']"
ok "vless IPv6 host" \
   "vless://$ID@[2001:db8::1]:443?security=reality&pbk=$PBK&sni=a.example" \
   "o['settings']['vnext'][0]['address']=='2001:db8::1'"
ok "trojan default tls" \
   "trojan://p%40ss@203.0.113.7:443?sni=t.example#tro" \
   "s['security']=='tls' and o['settings']['servers'][0]['password']=='p@ss'"

bad "vmess not supported yet" "vmess://eyJ2IjoyfQ=="
bad "missing port" "vless://$ID@203.0.113.7?security=none"
bad "reality without pbk" "vless://$ID@203.0.113.7:443?security=reality&sni=a.example"
bad "unknown transport" "vless://$ID@203.0.113.7:443?type=quic"
bad "garbage" "not a link"

exit $fail
