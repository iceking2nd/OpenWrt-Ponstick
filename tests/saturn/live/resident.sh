#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# procd supervision for the v8 RAM deployment. No dialer or credentials.
set -eu
cd /tmp/pon-online
ctl=/sys/kernel/saturn_live/flow
case "${1:-}" in
start)
	test -r "$ctl"
	test "$(cat /sys/module/saturn_dq/parameters/ready)" = Y
	ubus call service set '{"name":"saturn-resident","instances":{"main":{"command":["/bin/sh","/tmp/pon-online/resident.sh","run"],"respawn":[60,5,3],"term_timeout":5}}}'
	exit ;;
stop)
	ubus call service delete '{"name":"saturn-resident"}'
	exit ;;
run) ;;
*) exit 2 ;;
esac

session() {
	test "$(cat state 2>/dev/null)" = online || return 1
	test -r /sys/class/net/ppp-test/ifindex || return 1
	set -- $(awk '$3=="ponwan" {print $1, $2}' /proc/net/pppoe)
	test "$#" = 2 || return 1
	mac=$(awk '$1=="192.168.11.1" && $3=="0x2" && $6=="eth0" {print $4}' /proc/net/arp)
	test "${#mac}" = 17 || return 1
	ip=$(ip -4 addr show dev ppp-test | awk '/inet /{print $2; exit}')
	test -n "$ip" || return 1
	printf '%s %s %s %s %s\n' "$1" "$2" "$mac" "$(cat /sys/class/net/ppp-test/ifindex)" "$ip"
}
disarm() {
	if grep -q '^resident=1 ' "$ctl"; then
		echo remove >"$ctl"
	fi
}
trap 'exit 0' INT TERM
trap disarm EXIT
previous=
# Reconcile on startup and only arm once per session. If the hardware
# monitor withdraws on a fault, wait for a new binding or explicit restart.
disarm
while :; do
	now=$(session) || now=
	if [ "$previous" != "$now" ]; then
		disarm
		previous=$now
		if [ -n "$now" ]; then
			set -- $now
			if ! printf 'resident %s %s %s\n' "$1" "$2" "$3" >"$ctl"; then
				logger -t saturn-resident 'Hardware unavailable, keeping software forwarding'
			fi
		fi
	fi
	sleep 2
done
