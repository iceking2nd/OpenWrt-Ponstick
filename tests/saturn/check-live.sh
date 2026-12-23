#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Read-only checks for the XS-010S-Q temporary test boot and the 111/4 site.
# Run on the stick, after OMCI provisioning. No credentials or packet dumps.
set -eu

fail() {
	echo "FAIL: $*" >&2
	exit 1
}

case "${1:-}" in
	bridge|ponwan) mode=$1 ;;
	*) echo "Usage: sh check-live.sh bridge|ponwan" >&2; exit 2 ;;
esac
grep -q 'root=/dev/mtdblock7 ' /proc/cmdline || fail "unexpected root partition"
cd /sys/class/saturn-pon/pon0
boot=$(cat /proc/sys/kernel/random/boot_id)
grep -q '^state=O5 ' onu_state || fail "PON not registered"
pid=$(pidof omcid) || fail "no omcid"
digest() { sha256sum "$1" | cut -d' ' -f1; }
rom=$(digest /rom/usr/sbin/omcid)
[ -n "$rom" ] && [ "$(digest "/proc/$pid/exe")" = "$rom" ] || fail "omcid differs from ROM"
rules=$(cat svc_rule)
check_rule() {
	echo "$rules" | grep -Eq "^rule\\[[0-9]+\\]: $1 gem=[1-9][0-9]* tcont=[1-9][0-9]* rvid=$2 ovid=$3$" ||
		fail "missing $1 rule $2 to $3"
}
check_rule uc 45 45
check_rule uc 43 43
[ "$(echo "$rules" | grep -c ' ovid=111$')" = 1 ] || fail "expected one VLAN 111 rule"
if [ "$mode" = ponwan ]; then
	check_rule wan 4 111
	slot=$(sed -n 's/^1792 111 slot=\([1-9][0-9]*\)$/\1/p' wan_service)
	[ -n "$slot" ] || fail "WAN GEM not assigned"
	echo "$rules" | grep -q "wan gem=$slot .* rvid=4 ovid=111$" || fail "GEM mismatch"
	grep -q "^ponwan=cpu gem_slot=$slot .* vid=111 " l3fe || fail "WAN path mismatch"
	[ "$(cat /sys/class/net/ponwan/carrier)" = 1 ] || fail "carrier down"
else
	check_rule uc 4 111
	[ "$(cat wan_service)" = "0 0 slot=0" ] || fail "WAN still assigned"
	grep -q '^ponwan=inactive ' l3fe || fail "WAN path still enabled"
	[ ! -e /tmp/pon-verify ] && [ ! -e /sys/class/net/ppp-test ] || fail "test session residue"
	[ "$(uci -q get network.wan.auto)" = 0 ] || fail "unexpected auto setting"
	[ -z "$(uci changes network; uci changes firewall)" ] || fail "pending UCI changes"
fi
[ "$boot" = "$(cat /proc/sys/kernel/random/boot_id)" ] || fail "boot changed"
[ "$rules" = "$(cat svc_rule)" ] || fail "service rules changed during check"
cat onu_state svc_rule l3fe
echo "PASS $mode (configuration only)"
