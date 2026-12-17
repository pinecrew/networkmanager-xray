#!/bin/bash
# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# Generate configs with split tunnelling via `nm-xray-service --dump-config`,
# validate them with `xray run -test` and check the routing rules.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=${BUILD:-$ROOT/build}
T=${TEST_URI:-$BUILD/tests/test-uri}
SERVICE=${NM_XRAY_SERVICE:-$BUILD/service/nm-xray-service}
XRAY=${XRAY:-xray}
command -v "$XRAY" >/dev/null && command -v python3 >/dev/null || { echo "skip  split.sh (needs xray and python3)"; exit 77; }
if [ -z "${XRAY_LOCATION_ASSET:-}" ]; then
    XRAY_LOCATION_ASSET=/usr/share/xray
    for d in /usr/share/xray /usr/share/v2ray; do
        [ -s "$d/geosite.dat" ] || [ -s "$d/geoip.dat" ] && { XRAY_LOCATION_ASSET=$d; break; }
    done
fi
export XRAY_LOCATION_ASSET
fail=0
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT

PBK=$($XRAY x25519 | awk -F': *' 'tolower($0) ~ /^(public|password)/ {print $2; exit}')
"$T" "vless://b8c3a3a2-1f0e-4f43-9d55-2b5f0f3f0e11@203.0.113.7:8443?security=reality&pbk=$PBK&sni=a.example#t" \
    > "$TMP/base.json" 2>/dev/null

geo=""
[ -s "$XRAY_LOCATION_ASSET/geoip.dat" ] && [ -s "$XRAY_LOCATION_ASSET/geosite.dat" ] && geo=1

# The proxy is not the first outbound, and is a host name with TLS but no
# tlsSettings: pinning it to an IP must keep SNI and the WebSocket Host.
python3 -I -c "
import json,sys
c=json.load(open(sys.argv[1])); p=c['outbounds'][0]
p['settings']['vnext'][0]['address']='localhost'
p['streamSettings']={'network':'ws','security':'tls','wsSettings':{'path':'/p'}}
c['outbounds']=[{'tag':'direct','protocol':'freedom'},p]
json.dump(c,open(sys.argv[2],'w'))" "$TMP/base.json" "$TMP/second.json"

case_() {  # case_ desc mode sites apps python-check  (BASE=file overrides the input)
    local desc=$1 mode=$2 sites=$3 apps=$4 check=$5 out=$TMP/out.json
    if ! "$SERVICE" --dump-config "${BASE:-$TMP/base.json}" --dump-bind lo \
            --split-mode "$mode" --split-sites "$sites" --split-apps "$apps" > "$out" 2>/dev/null; then
        echo "FAIL  $desc: dump-config failed"; fail=1; return
    fi
    if ! $XRAY run -test -c "$out" >/dev/null 2>&1; then
        echo "FAIL  $desc: xray rejected config"; $XRAY run -test -c "$out" 2>&1 | tail -2; fail=1; return
    fi
    if ! python3 -I -c "
import json,sys
c=json.load(open(sys.argv[1])); R=c.get('routing',{}).get('rules',[]); O={o.get('tag'):o for o in c['outbounds']}
I=c['inbounds'][0]
assert $check" "$out" 2>/dev/null; then
        echo "FAIL  $desc: check: $check"; fail=1; return
    fi
    echo "ok    $desc"
}

case_ "off: no routing, no sniffing" off "a.com" "zen" \
      "not R and 'sniffing' not in I and 'nm-xray-direct' not in O"
case_ "exclude sites -> direct, default proxy" exclude "a.com 10.0.0.0/8" "" \
      "R[0]['domain']==['domain:a.com'] and R[0]['outboundTag']=='nm-xray-direct' and R[1]['ip']==['10.0.0.0/8'] and len(R)==2 and I['sniffing']['routeOnly'] and O['nm-xray-direct']['streamSettings']['sockopt']['interface']=='lo'"
case_ "include sites -> proxy, rest direct" include "a.com" "" \
      "R[0]['outboundTag']=='proxy' and R[-1]=={'type':'field','outboundTag':'nm-xray-direct','network':'tcp,udp'}"
case_ "include sites + apps: sourceIP rule" include "a.com" "zen" \
      "R[1]['sourceIP']==['172.19.0.2/32'] and R[1]['outboundTag']=='proxy' and R[-1]['outboundTag']=='nm-xray-direct'"
BASE=$TMP/second.json case_ "proxy not first: include routes to it" include "a.com" "" \
      "R[0]['outboundTag']=='proxy' and O['proxy']['protocol']=='vless' and O['direct']['protocol']=='freedom'"
BASE=$TMP/second.json case_ "host name pinned: SNI and ws host kept" off "" "" \
      "O['proxy']['settings']['vnext'][0]['address']=='127.0.0.1' and O['proxy']['streamSettings']['tlsSettings']['serverName']=='localhost' and O['proxy']['streamSettings']['wsSettings']['host']=='localhost'"
case_ "apps only (exclude): Xray untouched" exclude "" "zen" \
      "not R and 'sniffing' not in I"
case_ "apps only (include): Xray untouched" include "" "zen" \
      "not R and 'sniffing' not in I"
if [ -n "$geo" ]; then
    case_ "geosite/geoip entries load" exclude "geosite:category-ads-all geoip:private" "" \
          "R[0]['domain']==['geosite:category-ads-all'] and R[1]['ip']==['geoip:private']"
else
    echo "skip  geosite/geoip (install v2ray-domain-list-community and v2ray-geoip)"
fi

exit $fail
