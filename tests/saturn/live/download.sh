#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# Run on the upstream router. Isolate downloads and DNS by source and destination.
set -eu
src=192.168.11.1
dst=162.159.140.220
test "$(ifstatus wan3 | jsonfilter -e @.up)" = false
test "$(ifstatus wan3 | jsonfilter -e @.pending)" = false
test -z "$(ip -4 rule show | grep -E '^91:|lookup 31111' || true)"
test -z "$(ip -4 route show table 31111 2>/dev/null || true)"
cleanup() {
	for ip in $dst 223.5.5.5; do
		ip rule del pref 91 from "$src/32" to "$ip/32" lookup 31111 2>/dev/null || :
		ip route del "$ip/32" via 192.168.11.33 dev lan.11 table 31111 2>/dev/null || :
	done
}
trap cleanup EXIT
trap "exit 1" HUP TERM INT
for ip in $dst 223.5.5.5; do
	ip route add "$ip/32" via 192.168.11.33 dev lan.11 table 31111
	ip rule add pref 91 from "$src/32" to "$ip/32" lookup 31111
	ip route get "$ip" from "$src" | grep -q "via 192.168.11.33 dev lan.11"
done
download() {
	bytes=$2
	if [ "$mode" = sustained ]; then bytes="{$2,$2,$2,$2,$2,$2,$2,$2}"; fi
	rate=
	if [ "$mode" = overlap ]; then
		bytes="{$2,$2,$2,$2}"
		rate=4M
	fi
	if [ "$mode" = resident ]; then rate=450K; fi
	curl ${rate:+--limit-rate "$rate"} -4fsS --http1.1 --interface "$src" --local-port "$1" --max-time 75 --connect-timeout 6 \
		--resolve "speed.cloudflare.com:443:$dst" "https://speed.cloudflare.com/__down?bytes=$bytes" \
		-o /dev/null -w "port=$1 connections=%{num_connects} status=%{http_code} bytes=%{size_download} seconds=%{time_total} Bps=%{speed_download}\\n"
}
dns() {
	ok=0
	for i in $(seq 1 12); do
		dig -4 -b "$src#$1" @223.5.5.5 example.com A +notcp +ignore +noedns +nocookie +short +tries=1 +time=1 | grep -q '^[0-9]' && ok=$((ok+1))
		sleep 1
	done
	echo "port=$1 DNS=$ok/12"
	test "$ok" = 12
}
mode=${3:-}
if [ "$mode" = capacity ]; then
	# 17 tuples exercise 16 bidirectional keys and the software fallback.
	# Second pass establishes the reply-seen flows, third pass tests hits.
	for pass in 1 2 3; do
		ok=0
		for n in $(seq 0 16); do
			dig -4 -b "$src#$(($1+n))" @223.5.5.5 example.com A +notcp +ignore +noedns +nocookie +short +tries=1 +time=1 | grep -q '^[0-9]' && ok=$((ok+1))
			if [ $((n % 6)) = 5 ]; then sleep 1; fi
		done
		echo "pass=$pass ok=$ok/17"
		test "$ok" = 17 || exit 1
	done
	exit 0
fi
download "$1" "$2" &
a=$!
if [ "$mode" = dual ] || [ "$mode" = overlap ]; then
	dns "$(($1+2))" &
	c=$!
	wait "$c" || { wait || :; exit 1; }
elif [ "$mode" = multi ] || [ "$mode" = resident ]; then
	download "$(($1+1))" "$2" &
	b=$!
	dns "$(($1+2))" &
	c=$!
	dns "$(($1+3))" &
	d=$!
	wait "$b" && wait "$c" && wait "$d" || { wait || :; exit 1; }
fi
wait "$a"
