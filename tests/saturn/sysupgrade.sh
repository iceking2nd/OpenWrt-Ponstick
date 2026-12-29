#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run from the OpenWrt root with a built ...-sysupgrade.bin.
set -e
image=${1:?expected sysupgrade.bin}
PATH="$PWD/staging_dir/host/bin:$PATH"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
lib=target/linux/cortina/base-files/lib
mkdir -p "$tmp/overlay" "$tmp/etc"
sed -e "s|/sys/class/mtd|$tmp|g;s|/tmp/sysinfo|$tmp|g;s|/tmp/saturn.env|$tmp/saturn.env|g;s|/proc/self/|$tmp/|g;s|/proc/|$tmp/|g" \
    -e "s|/dev/mtd|$tmp/mtd|g;s|$tmp/mtdblock|/dev/mtdblock|g;s|/overlay/|$tmp/overlay/|g" \
    "$lib/upgrade/platform.sh" >"$tmp/platform"
sed -n '/^saturn_apply_upgrade()/,/^}/p' "$lib/preinit/79_saturn_overlay" |
	sed "s|/overlay/|$tmp/overlay/|g;s|/proc/|$tmp/|g;s|/dev/console|$tmp/console|g" >>"$tmp/platform"
. "$tmp/platform"
echo rtk,sheipa >"$tmp/board_name"
echo 'ubi0:Intelligent /overlay ubifs rw,noatime 0 0' >"$tmp/mounts"
echo keep >"$tmp/etc/test"
tar czf "$tmp/config.tgz" -C "$tmp" etc
while read -r id name offset size; do
	dir="$tmp/mtd$id"
	mkdir "$dir"
	echo "$name" >"$dir/name"
	echo "$offset" >"$dir/offset"
	echo "$size" >"$dir/size"
	echo 131072 >"$dir/erasesize"
	echo 0 >"$dir/bad_blocks"
	printf '\320\015\376\355' >"${dir}ro"
done <<EOF
1 uboot-env 4194304 1048576
11 uboot-env2 126877696 1048576
2 DtbA 5242880 1048576
3 KernelA 6291456 6291456
4 RootfsA 12582912 41943040
5 DtbB 54525952 1048576
6 KernelB 55574528 6291456
7 RootfsB 61865984 41943040
EOF
# Simulate a loader that ignores the generation and prefers copy one.
for n in 1 11; do
	dd if=/dev/zero of="$tmp/mtd${n}ro" bs=131072 count=1 2>/dev/null
done
fw_printenv() {
	case "$4" in
		process0) echo 'spi_nand read ${kernel_addr_r} 0x600000 0x600000; spi_nand read ${fdt_addr_r} 0x500000 0x20000' ;;
		process1) echo 'spi_nand read ${kernel_addr_r} 0x3500000 0x600000; spi_nand read ${fdt_addr_r} 0x3400000 0x20000' ;;
		b) echo 'bootm ${kernel_addr_r} - ${fdt_addr_r}' ;;
		kernel_addr_r) echo 0x85100000 ;;
		fdt_addr_r) echo 0x85000000 ;;
		bootdelay) echo 2 ;;
		bootcmd|more_args|upgrade_available|bootcount) sed -n "s/^$4 //p" "$tmp/current" ;;
		*) return 1 ;;
	esac
}
fw_setenv() {
	[ "$3" = -s ] && [ "$4" = - ] || return 1
	[ -f "$tmp/overlay/saturn-pending/root" ] || return 1
	cat >"$tmp/current"
	n=11
	if [ -f "$tmp/first" ]; then n=1; rm "$tmp/first"; else touch "$tmp/first"; fi
	echo "$n" >>"$tmp/writes"
	dd if="$tmp/current" of="$tmp/mtd${n}ro" conv=notrunc 2>/dev/null
}
echo 'bootcmd run setparts process setbootargs setdtbargs b' >"$tmp/current"
sync() { :; }
mtd() {
	case "$2" in
		erase) [ "$3" = "$tmp/mtd$expected_k" ] && : >"${3}ro" ;;
		write)
			case "$4" in "$tmp/mtd$expected_k"|"$tmp/mtd$expected_r") ;; *) return 1 ;; esac
			cat >"${4}ro"
			if [ "$corrupt" = 1 ]; then : >"${4}ro"; fi ;;
		*) return 1 ;;
	esac
}
boot() {
	fs=squashfs
	[ "$1" != 7 ] || fs=erofs
	echo "root=/dev/mtdblock$1 rootfstype=$fs" >"$tmp/cmdline"
	echo "11 22 31:$1 / /mnt/rom ro - $fs /dev/root ro" >"$tmp/mountinfo"
}
reject() { if "$@"; then echo "unexpected success: $*" >&2; exit 1; fi; }
upper=$tmp/overlay/openwrt_upper
for active in 4 7; do
	if [ "$active" = 7 ]; then sed -i s/Intelligent/rootfs_data/ "$tmp/mounts"; fi
	boot "$active"
	expected_r=$((11-active))
	expected_k=$((expected_r-1))
	UPGRADE_BACKUP=
	if [ "$active" = 4 ]; then UPGRADE_BACKUP=$tmp/config.tgz; fi
	mkdir -p "$upper" "$tmp/overlay/openwrt_work"
	touch "$upper/legacy"
	echo 1 >"$tmp/mtd$expected_r/bad_blocks"
	reject saturn_target
	echo 0 >"$tmp/mtd$expected_r/bad_blocks"
	rm -f "$tmp/writes"
	echo 1 >"$tmp/mtd11/bad_blocks"
	reject platform_check_image "$image"
	echo 0 >"$tmp/mtd11/bad_blocks"
	corrupt=1
	reject saturn_upgrade "$image"
	test ! -s "$tmp/mtd${expected_k}ro"
	test ! -e "$tmp/overlay/saturn-pending"
	test ! -e "$tmp/writes"
	corrupt=0
	saturn_upgrade "$image"
	test "$(cat "$tmp/writes")" = "$(printf '11\n1')"
	test "$(saturn_env_get bootcmd)" = "run setparts process$(((expected_r-4)/3)) setbootargs setdtbargs b"
	test "$(saturn_env_get more_args)" = "root=/dev/mtdblock$expected_r rootfstype=$fstype"
	saturn_env_pair
	saturn_apply_upgrade
	test -e "$upper/legacy"
	boot "$expected_r"
	saturn_apply_upgrade
	saturn_apply_upgrade
	test ! -e "$upper/legacy"
	if [ "$active" = 4 ]; then grep -qx keep "$upper/etc/test"; else test ! -e "$upper/etc/test"; fi
done
# A divergent mirror must be detected without writing either copy.
printf X | dd of="$tmp/mtd11ro" bs=1 seek=15 conv=notrunc 2>/dev/null
reject saturn_env_pair
reject saturn_select A 7 erofs
reject saturn_select B 7 unknown
echo 'root=/dev/mtdblock7' >"$tmp/cmdline"
reject saturn_target
head -c 500000 "$image" >"$tmp/truncated"
reject saturn_validate "$tmp/truncated"
echo "Saturn shared overlay and A/B upgrade tests passed"

# Mixed CIG stock-loader environment: mtd1 is a single-copy 4-byte env and
# mtd11 is a redundant 5-byte env. Both must be updated in their native format
# and the target slot must follow in bl33_bootcmd.
cig=$tmp/cig
mkdir -p "$cig"
cat >"$cig/mtd1" <<'CIGEOF'
b bootm ${kernel_addr_r} - ${fdt_addr_r}
kernel_addr_r 0x85100000
fdt_addr_r 0x85000000
bootdelay 1
process0 spi_nand read ${kernel_addr_r} 0x600000 0x600000; spi_nand read ${fdt_addr_r} 0x500000 0x20000
process1 spi_nand read ${kernel_addr_r} 0x3500000 0x600000; spi_nand read ${fdt_addr_r} 0x3400000 0x20000
uboot2 spi_nand read 0x85100000 0x7a00000 0x60000 && bootm 0x85100000 || spi_nand read 0x85100000 0x7b00000 0x60000 && bootm 0x85100000
bootcmd run uboot2 || run setparts process1 setbootargs setdtbargs b
more_args root=/dev/mtdblock7 rootfstype=erofs
bl33_bootcmd slotboot B
upgrade_available 0
bootcount 0
CIGEOF
cp "$cig/mtd1" "$cig/mtd11"
cig_get() { sed -n "s/^$2 //p" "$1"; }
cig_dump() { sed 's/ /=/' "$1"; }
cig_set_var() {
	file=$1
	key=$2
	val=$3
	if grep -q "^$key " "$file"; then
		awk -v k="$key" -v v="$val" '$1==k {$0=k " " v} {print}' "$file" >"$file.tmp"
		mv "$file.tmp" "$file"
	else
		printf '%s %s\n' "$key" "$val" >>"$file"
	fi
}
cig_cfg_file() {
	cfg=$1
	case "$cfg" in
		"$SATURN_ENV_MTD1")
			[ "$(wc -l <"$cfg")" -eq 1 ] &&
			[ "$(awk 'NR==1 {print $1}' "$cfg")" = "$tmp/mtd1" ] || return 1
			echo "$cig/mtd1" ;;
		"$SATURN_ENV_MTD11")
			[ "$(wc -l <"$cfg")" -eq 2 ] &&
			[ "$(awk 'NR==1 {print $1}' "$cfg")" = "$tmp/mtd11" ] &&
			[ "$(awk 'NR==2 {print $1}' "$cfg")" = "$tmp/mtd11" ] || return 1
			echo "$cig/mtd11" ;;
		*) return 1 ;;
	esac
}
fw_printenv() {
	cfg=
	var=
	while [ "$#" -gt 0 ]; do
		case "$1" in
			-c) cfg=$2; shift 2 ;;
			-n) var=$2; shift 2 ;;
			*) shift ;;
		esac
	done
	if [ "$cfg" = "$SATURN_ENV" ]; then
		file=$cig/mtd11
	else
		file=$(cig_cfg_file "$cfg") || return 1
	fi
	if [ -n "$var" ]; then
		out=$(cig_get "$file" "$var")
		[ -n "$out" ] || return 1
		printf '%s\n' "$out"
	else
		cig_dump "$file"
	fi
}
fw_setenv() {
	cfg=
	script=
	while [ "$#" -gt 0 ]; do
		case "$1" in
			-c) cfg=$2; shift 2 ;;
			-s) script=$2; shift 2 ;;
			*) shift ;;
		esac
	done
	[ "$script" = - ] || return 1
	file=$(cig_cfg_file "$cfg") || return 1
	while read -r key rest; do
		[ -n "$key" ] || continue
		cig_set_var "$file" "$key" "$rest"
	done
	printf '%s\n' "$file" >>"$cig/writes"
}
printf A | dd of="$tmp/mtd1ro" bs=1 seek=1 conv=notrunc 2>/dev/null
printf B | dd of="$tmp/mtd11ro" bs=1 seek=1 conv=notrunc 2>/dev/null
saturn_env_check
saturn_env_pair
test "$(saturn_env_layout)" = mixed
: >"$cig/writes"
saturn_select A 4 erofs
test "$(cig_get "$cig/mtd1" bl33_bootcmd)" = 'slotboot A'
test "$(cig_get "$cig/mtd11" bl33_bootcmd)" = 'slotboot A'
test "$(cig_get "$cig/mtd1" bootcmd)" = 'run uboot2 || run setparts process0 setbootargs setdtbargs b'
test "$(cig_get "$cig/mtd11" bootcmd)" = 'run uboot2 || run setparts process0 setbootargs setdtbargs b'
test "$(cig_get "$cig/mtd1" more_args)" = 'root=/dev/mtdblock4 rootfstype=erofs'
test "$(cig_get "$cig/mtd11" more_args)" = 'root=/dev/mtdblock4 rootfstype=erofs'
test "$(cig_get "$cig/mtd1" upgrade_available)" = 1
test "$(cig_get "$cig/mtd11" upgrade_available)" = 1
test "$(sort "$cig/writes")" = "$(printf '%s\n%s\n' "$cig/mtd1" "$cig/mtd11" | sort)"
saturn_env_pair
: >"$cig/writes"
saturn_select B 7 erofs
test "$(cig_get "$cig/mtd1" bl33_bootcmd)" = 'slotboot B'
test "$(cig_get "$cig/mtd11" bl33_bootcmd)" = 'slotboot B'
test "$(cig_get "$cig/mtd1" more_args)" = 'root=/dev/mtdblock7 rootfstype=erofs'
test "$(cig_get "$cig/mtd11" more_args)" = 'root=/dev/mtdblock7 rootfstype=erofs'
saturn_env_pair
saturn_set_web_rescue
test "$(cig_get "$cig/mtd1" web_rescue)" = 1
test "$(cig_get "$cig/mtd11" web_rescue)" = 1
saturn_env_pair
: >"$cig/writes"
cig_set_var "$cig/mtd11" more_args 'root=/dev/mtdblock99 rootfstype=erofs'
reject saturn_env_pair
reject saturn_select A 4 erofs
test ! -s "$cig/writes"
cig_set_var "$cig/mtd11" more_args "$(cig_get "$cig/mtd1" more_args)"
saturn_env_pair
printf 'upgrade_available 0\nbootcount 0\n' | saturn_env_update mixed
test "$(cig_get "$cig/mtd1" upgrade_available)" = 0
test "$(cig_get "$cig/mtd11" upgrade_available)" = 0
test "$(cig_get "$cig/mtd1" bootcount)" = 0
test "$(cig_get "$cig/mtd11" bootcount)" = 0
saturn_env_pair
boot 4
platform_check_image "$image"
saturn_env_pair
echo "Saturn mixed CIG 4/5-byte environment tests passed"

# Reproduce the interval between ubiattach and procd creating device nodes.
# Extract the pre-mount part only. No real device operations in this test.
sed -n '/^saturn_ubi_node()/,/^[[:space:]]*mkdir -p \/overlay$/p' "$lib/preinit/79_saturn_overlay" |
	sed -e '/mkdir -p/d' -e 's|/usr/sbin/ubirsvol|fake_resize|g;s|/usr/sbin/ubiattach|fake_attach|g' \
	    -e "s|/sys/class/ubi|$tmp/ubi|g;s|/dev/|$tmp/dev/|g;s|/proc/mtd|$tmp/mtd-list|g" >"$tmp/preinit"
echo '}' >>"$tmp/preinit"
. "$tmp/preinit"
fake_attach() { [ "$*" = "-m 8" ]; }
fake_resize() { echo "$*" >"$tmp/resized"; }
mknod() {
	case "$3:$5:$6" in
		"$tmp/dev/ubi0:253:0") touch "$3" ;;
		"$tmp/dev/ubi0_0:253:1") printf '%044d\227\000\000\000' 0 >"$3" ;;
		*) return 1 ;;
	esac
}
mkdir -p "$tmp/dev" "$tmp/ubi/ubi0" "$tmp/ubi/ubi0_0"
echo 'mtd8: 01400000 00020000 "Userdata"' >"$tmp/mtd-list"
echo 8 >"$tmp/ubi/ubi0/mtd_num"
echo 253:0 >"$tmp/ubi/ubi0/dev"
echo 253:1 >"$tmp/ubi/ubi0_0/dev"
echo rootfs_data >"$tmp/ubi/ubi0_0/name"
echo 69 >"$tmp/ubi/ubi0_0/reserved_ebs"
echo 67 >"$tmp/ubi/ubi0/avail_eraseblocks"
echo 2 >"$tmp/ubi/ubi0/volumes_count"
do_saturn_overlay
test ! -e "$tmp/resized"
echo 1 >"$tmp/ubi/ubi0/volumes_count"
do_saturn_overlay
test "$(cat "$tmp/resized")" = "$tmp/dev/ubi0 -n 0 -S 136"
rm "$tmp/resized"
echo 0 >"$tmp/ubi/ubi0/avail_eraseblocks"
do_saturn_overlay
test ! -e "$tmp/resized"
echo userdata >"$tmp/ubi/ubi0_0/name"
echo 12 >"$tmp/ubi/ubi0/avail_eraseblocks"
# Observe selected volume at the point where the real script would mount it.
sed -i '$i echo "$volume" >"$tmp/volume"' "$tmp/preinit"
. "$tmp/preinit"
do_saturn_overlay
test "$(cat "$tmp/volume")" = userdata
test ! -e "$tmp/resized"
sed -i s/rootfs_data/userdata/ "$tmp/mounts"
boot 4
saturn_target
test "$slot" = B
echo "Saturn delayed UBI nodes, expansion and Nokia userdata tests passed"
