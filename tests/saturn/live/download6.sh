#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
set -eu
: "${src:?delegated test address}"
dst=2606:4700:7::da
dns=2400:3200::1
gw=fe80::1239:4eff:feb5:dc82
test -z "$(ip -6 rule show | grep -E '^91:|lookup 31111' || true)"
test -z "$(ip -6 route show table 31111 2>/dev/null || true)"
cleanup() {
	for ip in $dst $dns; do
		ip -6 rule del pref 91 from "$src/128" to "$ip/128" lookup 31111 2>/dev/null || :
		ip -6 route del "$ip/128" via "$gw" dev lan.11 table 31111 2>/dev/null || :
	done
	if [ "${temp:-0}" = 1 ]; then ip -6 neigh del "$gw" dev lan.11; fi
	ip -6 addr del "$src/128" dev lan.11
}
ip -6 addr add "$src/128" dev lan.11 nodad valid_lft 90 preferred_lft 80
trap cleanup EXIT
trap "exit 1" HUP TERM INT
if ! ip -6 neigh show to "$gw" dev lan.11 |grep -q lladdr; then
	ip -6 neigh replace "$gw" lladdr 10:39:4e:b5:dc:82 dev lan.11 nud permanent
	temp=1
fi
for ip in $dst $dns; do
	ip -6 route add "$ip/128" via "$gw" dev lan.11 table 31111
	ip -6 rule add pref 91 from "$src/128" to "$ip/128" lookup 31111
	ip -6 route get "$ip" from "$src" | grep -q "via $gw dev lan.11"
done
ping -6 -I "$src" -c 2 -W 1 "$dns" 2>/dev/null |grep transmitted || :
query6() {
	ok=0
	for i in $(seq 1 5); do
		dig -6 -b "$src#$1" @"$dns" example.com AAAA +notcp +ignore +noedns +nocookie +short +tries=1 +time=1 | grep -q ':' && ok=$((ok+1))
		sleep 1
	done
	echo "DNS6=$ok/5"
	test "$ok" = 5
}
if [ "${3:-}" = resident ]; then
	query6 "$1" &
	query=$!
else
	query6 "$1"
fi
bytes=$2
if [ "${3:-}" = sustained ]; then bytes="{$2,$2,$2,$2,$2,$2,$2,$2}"; fi
rate=
if [ "${3:-}" = overlap ]; then
	bytes="{$2,$2,$2,$2}"
	rate=4M
fi
if [ "${3:-}" = resident ]; then rate=450K; fi
curl ${rate:+--limit-rate "$rate"} -6fsS --http1.1 --interface "$src" --local-port "$(($1+1))" --max-time 75 --connect-timeout 6 \
	--resolve "speed.cloudflare.com:443:[$dst]" "https://speed.cloudflare.com/__down?bytes=$bytes" \
	-o /dev/null -w "connections=%{num_connects} status=%{http_code} bytes=%{size_download} seconds=%{time_total} Bps=%{speed_download}\\n"
if [ -n "${query:-}" ]; then wait "$query"; fi
