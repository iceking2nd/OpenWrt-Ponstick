#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# Site-specific. Run with "sample" on the stick and "send" on the router.
set -eu

port=${2:-48372}
case "$port" in
	48[0-9][0-9][0-9]) ;;
	*) echo "Select a UDP source port in 48000..48999" >&2; exit 2 ;;
esac

control=${3:-}
case "$control" in
	"") ;;
	48[0-9][0-9][0-9]) test "$control" != "$port" || exit 2 ;;
	*) exit 2 ;;
esac

case "${1:-}" in
sample)
	cd /sys/class/saturn-pon/pon0
	test "$(cat /proc/sys/net/netfilter/nf_conntrack_acct)" = 1
	test -e /sys/class/net/ppp-test
	addr=$(ip -4 addr show dev ppp-test |awk '/inet /{print $2; exit}' |cut -d/ -f1)
	test -n "$addr"
	awk -v port="$port" -v wan="$addr" '
	$3=="udp" && index($0,"src=192.168.11.1 dst=223.5.5.5 sport=" port " dport=53 ") {
		n++; k=nat=0; count[1]=count[2]="missing"
		for(i=1;i<=NF;i++) {
			if ($i~/^packets=/) count[++k]=substr($i,9)
			if ($i=="dst="wan) nat=1
		}
		print "nat="nat+0, "origin="count[1],"reply="count[2],"offload=" ($0~/HW_OFFLOAD/?"hw":($0~/OFFLOAD/?"software":"none"))
	}
	END{print "entries="n+0; if(n>1)exit 1}' /proc/net/nf_conntrack
	awk '/ppp-test:|ponwan:/{print $1,"rx="$2+0,"rx_pkts="$3,"tx_pkts="$11}' /proc/net/dev
	awk '/^Ip: [0-9]/{print "Forwarded=" $7}' /proc/net/snmp
	cat l3fe
	;;
send)
	test "$(ifstatus wan3 | jsonfilter -e @.up)" = false
	test "$(ifstatus wan3 | jsonfilter -e @.pending)" = false
	test -z "$(ip -4 rule show |grep -E '^91:|lookup 31111' || true)"
	test -z "$(ip -4 route show table 31111 2>/dev/null || true)"
	test "$(ip -4 route get 192.168.11.33 |head -1 |grep -c 'dev lan.11')" = 1
	dst=223.5.5.5
	src=192.168.11.1
	command -v dig >/dev/null
	failed=0
	r=0
	cleanup(){
		if [ "$r" = 1 ]; then
			ip -4 rule del pref 91 from $src/32 to $dst/32 lookup 31111
		fi
		ip -4 route del $dst/32 via 192.168.11.33 dev lan.11 table 31111
		echo 'test policy removed'
	}
	ip -4 route add $dst/32 via 192.168.11.33 dev lan.11 table 31111
	trap cleanup EXIT
	trap "exit 1" HUP TERM INT
	ip -4 rule add pref 91 from $src/32 to $dst/32 lookup 31111
	r=1
	ip -4 route get $dst from $src |head -1 |grep -F 'via 192.168.11.33 dev lan.11'
	query(){
		dig -4 -b "$src#$1" @"$dst" example.com A +notcp +ignore +noedns +nocookie +short +tries=1 +time=2 | grep -q '^[0-9]'
	}
	for batch in 4 20; do
		ok=0
		control_ok=0
		for i in $(seq 1 $batch); do
			if query "$port"; then ok=$((ok+1)); fi
			if [ -n "$control" ] && query "$control"; then control_ok=$((control_ok+1)); fi
			sleep 1
		done
		echo "UDP requests=$batch responses=$ok"
		[ "$ok" = "$batch" ] || failed=1
		if [ -n "$control" ]; then
			echo "control requests=$batch responses=$control_ok"
			[ "$control_ok" = "$batch" ] || failed=1
		fi
		if [ "$batch" = 4 ]; then sleep 5; fi
	done
	exit "$failed"
	;;
*)
	echo "Usage: sh nat-flow.sh sample (stick) or send (router)" >&2
	exit 2
	;;
esac
