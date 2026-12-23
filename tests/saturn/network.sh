#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run under OpenWrt ash from the source root. All UCI writes are temporary.
set -e
test -x /sbin/uci
test ! -e target/linux/cortina/base-files/etc/uci-defaults/99_saturn_network
tmp=$(mktemp -d /tmp/saturn-uci.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/config" "$tmp/override" "$tmp/delta"
echo "config system" >"$tmp/config/system"
export CFG="$tmp/board.json"
sh target/linux/cortina/base-files/etc/board.d/02_network
test -s "$CFG"
uci() {
	/sbin/uci -c "$tmp/config" -C "$tmp/override" -t "$tmp/delta" "$@"
}
sed -e 's|/etc/config/|$tmp/config/|g; s|^CFG=.*|CFG=$tmp/board.json|; s|/bin/board_detect|false|; s/^uci commit$/uci commit network/' \
	package/base-files/files/bin/config_generate >"$tmp/generate"
generate() ( set +e; . "$tmp/generate" )
generate
test "$(uci get network.lan.ipaddr)" = 192.168.1.1/24
test "$(uci get network.lan.device)" = eth0
test "$(uci get network.lan.proto)" = static
for k in lan.gateway lan.dns '@device[0].type'; do
	if uci -q get "network.$k" >/dev/null; then exit 1; fi
done
uci batch <<'EOF'
set network.lan.ipaddr='10.2.3.4/24'
set network.lan.gateway='10.2.3.1'
set network.lan.dns='10.2.3.53'
set network.test=device
set network.test.name='eth0.23'
commit network
EOF
cp "$tmp/config/network" "$tmp/expected"
generate
cmp "$tmp/expected" "$tmp/config/network"
sed -n '/^lan_peer() {/,/^}/p' package/saturn/saturn-offload/files/saturn-offload.sh |
	sed 's|/proc/net/arp|"$tmp/arp"|' >"$tmp/peer"
. "$tmp/peer"
cat >"$tmp/arp" <<'EOF'
10.2.3.1 0x1 0x2 02:00:00:00:00:01 * eth0
10.2.3.2 0x1 0x2 02:00:00:00:00:02 * eth0
10.2.3.3 0x1 0x2 02:00:00:00:00:03 * eth0
EOF
test "$(lan_peer)" = 02:00:00:00:00:01
uci set network.saturn_mgmt=route
uci set network.saturn_mgmt.gateway=10.2.3.2
test "$(lan_peer)" = 02:00:00:00:00:02
uci set network.wan=interface
uci set network.wan.saturn_lan_peer=10.2.3.3
test "$(lan_peer)" = 02:00:00:00:00:03
uci set network.wan.saturn_lan_peer=10.2.3.9
test -z "$(lan_peer)"
# Other boards retain the default LAN bridge.
rm "$tmp/config/network" "$tmp/delta/network"
sed 's/no_bridge 1/no_bridge 0/' target/linux/cortina/base-files/etc/board.d/02_network >"$tmp/board"
rm "$CFG"
sh "$tmp/board"
generate
test "$(uci get network.lan.device)" = br-lan
echo 'Fresh LAN, retained network, offload peer and bridge defaults passed'
