#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# Run on the stick. Do not display peer or session data.
set -eu
ctl=/sys/kernel/saturn_live/flow
case "${1:-}" in
install|auto|dual|resident)
	mode=$1
	arg=${2:-}
	case "$mode:$arg" in
		install:48[0-9][0-9][0-9]|auto:|resident:|dual:*:*) ;;
		*) exit 2 ;;
	esac
	test "$(cat /tmp/pon-online/state)" = online
	set -- $(awk '$3=="ponwan" {print $1, $2}' /proc/net/pppoe)
	test "$#" = 2
	peer=$(awk '$1=="192.168.11.1" && $3=="0x2" && $6=="eth0" {print $4}' /proc/net/arp)
	test "${#peer}" = 17
	case "$mode" in
	auto|resident) printf '%s %s %s %s\n' "$mode"  "$1" "$2" "$peer" >"$ctl" ;;
	dual) printf 'dual %s %s %s %s\n' "$1" "$2" "$peer" "$arg" >"$ctl" ;;
	install) printf 'install %s %s %s %s\n' "$arg" "$1" "$2" "$peer" >"$ctl" ;;
	esac
	;;
remove) echo remove >"$ctl" ;;
status) ;;
*) exit 2 ;;
esac
cat "$ctl"
