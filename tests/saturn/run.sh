#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
sh tests/saturn/boot.sh
sh tests/saturn/restore.sh
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -O2 -ffunction-sections -fdata-sections -Ipackage/gpon/omci-utils-ng/src/lib \
	tests/saturn/wan.c -Wl,--gc-sections,--wrap=open,--wrap=write,--wrap=close -ldl -o "$tmp/wan"
"$tmp/wan"
sed "s|/sys/class/saturn-pon/pon0|$tmp|g;s|/usr/sbin/oamd|$tmp/oamd|g;s|/var/run/saturn-pon|$tmp/run|g;s|/dev/saturn_omci|/dev/null|g" package/saturn/saturn-pond/files/etc/init.d/saturn-pond > "$tmp/init"
. "$tmp/init"
config_load() { package=$1; }
config_get() {
	local result
	result=$(mock_option "$package.$2.$3")
	export "$1=$result"
}
mock_option() {
	case "$1" in
		gpon.onu.pon_mode) echo "$test_mode" ;;
		gpon.onu.pon_mac) echo "$test_mac" ;;
		gpon.onu.saturn_epon_mode) echo "$test_profile" ;;
		gpon.onu.serial_number) echo TEST00000001 ;;
		network.wan.proto) echo pppoe ;;
		network.wan.device) echo ponwan ;;
		network.wan.auto) echo "$auto" ;;
		network.wan.pon_vid) echo "$test_vid" ;;
		network.wan.pon_gem) echo 1792 ;;
	esac
}
touch "$tmp/wan_service"
test_mode=xgpon auto=0 test_vid=111
apply_uci_native
test "$(cat "$tmp/wan_service")" = '0 0'
auto=1
apply_uci_native
test "$(cat "$tmp/wan_service")" = '1792 111'
test "$(cat "$tmp/mode")" = xgpon1
test_vid=4095
if apply_uci_native; then exit 1; fi
if mode_str_to_num active-eth; then exit 1; fi
echo 'Saturn WAN profile checks passed'
touch "$tmp/epon_mac" "$tmp/oamd"
chmod +x "$tmp/oamd"
procd_open_instance() { test "$1" = oamd; }
procd_set_param() { if [ "$1" = command ]; then test "$2" = "$tmp/oamd"; started=yes; fi; }
procd_close_instance() { test "$started" = yes; }
logger() { :; }
auto=0 test_profile=2 test_mac=02:00:00:00:00:01
rm -f "$tmp/serial" "$tmp/reg_id"
for test_mode in 1g-epon 10g1g-epon 10g-epon; do
	started=no
	start_service
	test "$started" = yes
	test "$(cat "$tmp/mode")" = "$test_mode"
	test "$(cat "$tmp/epon_mac")" = "$test_mac"
	test "$(cat "$tmp/wan_service")" = '0 0'
	test ! -e "$tmp/serial" && test ! -e "$tmp/reg_id"
done
test_mac=01:00:00:00:00:01
if apply_uci_native; then exit 1; fi
test_mac='' test_profile=1
if apply_uci_native; then exit 1; fi
test_mode=10g-epon test_profile=2
apply_uci_native
test "$(cat "$tmp/bridge_enable")" = 1
test_profile=2 auto=1
if apply_uci_native; then exit 1; fi
echo 'Saturn EPON procd selection and mode checks passed'
cc -O2 -Wall -Wextra -DFILTER_SELFTEST tests/saturn/ppp-phases.c -o "$tmp/filter"
"$tmp/filter"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/hashlite.c -o "$tmp/hashlite"
"$tmp/hashlite"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/hl-key.c -o "$tmp/hl-key"
"$tmp/hl-key"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/egress.c -o "$tmp/egress"
"$tmp/egress"
sed -n '/^static ssize_t reg_rw_store(/,/^}/p' \
	target/linux/cortina/files-6.18/drivers/net/ethernet/cortina/ca_saturn_pon.c > "$tmp/reg-store.inc"
cc -O2 -Wall -Werror -I"$tmp" tests/saturn/reg-guard.c -o "$tmp/reg-guard"
"$tmp/reg-guard"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/hl-pair.c -o "$tmp/hl-pair"
"$tmp/hl-pair"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/hl-path.c -o "$tmp/hl-path"
"$tmp/hl-path"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/hl-profile.c -o "$tmp/hl-profile"
"$tmp/hl-profile"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/cls.c -o "$tmp/cls"
"$tmp/cls"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina tests/saturn/lan.c -o "$tmp/lan"
"$tmp/lan"
sed -n '/^static int epon_nandi_cmd(/,/^}/p; /^static int epon_mpcp_reg_llid_get(/,/^}/p; /^static int epon_rx_said_cmd_wait(/,/^}/p; /^static int epon_1g_cmd_wait(/,/^}/p; /^static int epon_rx_said_set(/,/^}/p; /^static u32 epon_key_le32(/,/^}/p; /^static int epon_1g_crypto_mode_apply(/,/^}/p; /^static int epon_1g_key_set(/,/^}/p; /^static int epon_1g_llid_enable_set(/,/^}/p; /^static int epon_xg_key_set(/,/^}/p; /^static int epon_xg_active_key_set(/,/^}/p; /^static int epon_set_mpcp_timer(/,/^}/p; /^static int epon_get_mpcp_timer(/,/^}/p; /^static int epon_set_queue_thresholds(/,/^}/p; /^static int epon_get_queue_thresholds(/,/^}/p; /^static int epon_get_mpcp_status(/,/^}/p; /^static int epon_set_laser_mode(/,/^}/p; /^static int epon_get_laser_mode(/,/^}/p; /^static int epon_mib_read(/,/^}/p; /^static int epon_get_fec(/,/^}/p; /^static int epon_set_fec(/,/^}/p; /^static const u16 epon_llid_eth_idx/,/^};/p; /^static int epon_get_stats(/,/^}/p; /^static int epon_set_mib_clear(/,/^}/p; /^static int epon_set_llid_loopback(/,/^}/p' \
	target/linux/cortina/files-6.18/drivers/net/ethernet/cortina/ca_saturn_epon.c > "$tmp/enc.inc"
cc -O2 -Wall -Wextra -Werror -I"$tmp" tests/saturn/enc.c -o "$tmp/enc"
"$tmp/enc"
src=package/saturn/saturn-pond/src
: > "$tmp/epon_key"
: > "$tmp/epon_enc"
cc -O2 -Wall -Wextra -Werror -I"$src" -DPON="\"$tmp/\"" tests/saturn/oam.c "$src/oam.c" "$src/ctc.c" "$src/dpoe.c" -o "$tmp/oam"
"$tmp/oam"
cc -O2 -Wall -Wextra -Werror -I"$src" -DPON="\"$tmp/\"" tests/saturn/dpoe.c "$src/oam.c" "$src/ctc.c" "$src/dpoe.c" -o "$tmp/dpoe"
"$tmp/dpoe"
sed -n '/^static bool saturn_oam_frame(/,/^}/p; /^bool ca_saturn_pon_rx_pkt(/,/^}/p' \
	target/linux/cortina/files-6.18/drivers/net/ethernet/cortina/ca_saturn_pon.c > "$tmp/oam-rx.inc"
cc -O2 -Wall -Werror -I"$tmp" tests/saturn/oam-rx.c -o "$tmp/oam-rx"
"$tmp/oam-rx"
sed -n '/EPON L2 multicast hardware begin/,/EPON L2 multicast hardware end/p' \
	target/linux/cortina/files-6.18/drivers/net/ethernet/cortina/ca_saturn_eth.c > "$tmp/mcast.inc"
cc -O2 -Wall -Wextra -Werror -I"$tmp" tests/saturn/mcast.c -o "$tmp/mcast"
"$tmp/mcast"
sed -n '/^static bool ca_saturn_epon_pvid_tagged(/,/^}/p; /^static u16 ca_saturn_epon_vlan_tag_vid(/,/^}/p; /^static void ca_saturn_epon_vlan_clear_hw(/,/^}/p; /^static int ca_saturn_epon_vlan_program(struct ca_saturn_priv \*priv, u8 port)$/,/^}/p' \
	target/linux/cortina/files-6.18/drivers/net/ethernet/cortina/ca_saturn_eth.c > "$tmp/vlan.inc"
cc -O2 -Wall -Wextra -Werror -I"$tmp" tests/saturn/vlan.c -o "$tmp/vlan"
"$tmp/vlan"
cc -O2 -Wall -Wextra -Werror -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina \
	tests/saturn/mvl88x3310.c -o "$tmp/mvl88x3310"
"$tmp/mvl88x3310"
if grep -En "sysfs_emit\(buf *\+" target/linux/cortina/files-6.18/drivers/net/ethernet/cortina/*.c; then exit 1; fi
echo "Saturn sysfs buffer usage checks passed"
