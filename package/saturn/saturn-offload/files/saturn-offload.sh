#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# Never start a dialer. Wait for the single routed VLAN 111 session.
set -eu
ctl=/sys/kernel/saturn_live/flow
# The downstream router may be different from the management gateway.
lan_peer() {
	local peer
	peer=$(uci -q get network.wan.saturn_lan_peer) ||
		peer=$(uci -q get network.saturn_mgmt.gateway) ||
		peer=$(uci -q get network.lan.gateway) || return 1
	case "$peer" in ''|*[!0-9.]*) return 1 ;; esac
	awk -v peer="$peer" '$1==peer && $3=="0x2" && $6=="eth0" {print $4; exit}' /proc/net/arp
}

session() {
	[ -r /proc/net/pppoe ] || return 1
	set -- $(awk '$3=="ponwan" {print $1, $2}' /proc/net/pppoe)
	[ "$#" -eq 2 ] || return 1
	grep -q 'wan .*ovid=111' /sys/class/saturn-pon/pon0/svc_rule || return 1
	if [ -d /sys/class/net/pppoe-wan ]; then
		dev=pppoe-wan
	elif [ -d /sys/class/net/ppp-test ]; then
		dev=ppp-test
	else
		return 1
	fi
	index=$(cat "/sys/class/net/$dev/ifindex") || return 1
	addr=$(ip -4 addr show dev "$dev" | awk '/inet / {print $2; exit}')
	[ -n "$addr" ] || return 1
	mac=$(lan_peer) || return 1
	[ "${#mac}" -eq 17 ] || return 1
	printf '%s %s %s %s %s %s\n' "$1" "$2" "$mac" "$dev" "$index" "$addr"
}

disarm() {
	if [ -r "$ctl" ] && grep -q '^resident=1 ' "$ctl"; then
		echo remove >"$ctl"
	fi
}

arm() {
	# The DMA pools cannot be unloaded after their addresses reach the NI.
	if [ ! -d /sys/module/saturn_dq ]; then
		insmod saturn_dq enable=1 || return 1
	fi
	[ "$(cat /sys/module/saturn_dq/parameters/ready)" = Y ] || return 1
	if [ -r "$ctl" ] && [ "$(cat /sys/module/saturn_live/parameters/ppp_name)" != "$4" ]; then
		grep -q '^installed=0 .*profile_ops=0 cls_ops=0 redirect=0' "$ctl" || return 1
		rmmod saturn_live || return 1
	fi
	if [ ! -r "$ctl" ]; then
		insmod saturn_live bind_t1=1 sdk_ctrl=1 lan_lspid=6 ppp_name="$4" || return 1
	fi
	printf 'resident %s %s %s\n' "$1" "$2" "$3" >"$ctl"
}

trap 'exit 0' TERM INT
trap disarm EXIT
previous=
disarm
while :; do
	now=$(session) || now=
	if [ "$previous" != "$now" ]; then
		disarm
		previous=$now
		if [ -n "$now" ] && ! arm $now; then
			logger -t saturn-offload 'Hardware unavailable, retaining software forwarding'
		fi
	fi
	sleep 2
done
