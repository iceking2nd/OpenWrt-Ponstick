# SPDX-License-Identifier: GPL-2.0-only
REQUIRE_IMAGE_METADATA=1
RAMFS_COPY_BIN="sha256sum head"
SATURN_ENV=/lib/upgrade/saturn.env
RAMFS_COPY_DATA="$SATURN_ENV"
SATURN_DIR=sysupgrade-nokia_xs-010s-q

saturn_mtd() {
	local dir=/sys/class/mtd/mtd$1
	[ "$(cat "$dir/name")" = "$2" ] &&
	[ "$(cat "$dir/offset")" = "$3" ] &&
	[ "$(cat "$dir/size")" = "$4" ] &&
	[ "$(cat "$dir/erasesize")" = 131072 ] &&
	[ "$(cat "$dir/bad_blocks")" = 0 ]
}

saturn_target() {
	local root rom
	case "$(cat /tmp/sysinfo/board_name)" in
		nokia,xs-010s-q|rtk,sheipa) ;;
		*) return 1 ;;
	esac
	root="$(tr ' ' '\n' </proc/cmdline | grep '^root=')"
	rom="$(awk '($5=="/rom" || $5=="/mnt/rom") && / - (squashfs|erofs) / {print $3}' /proc/self/mountinfo)"
	grep -Eq '^ubi0:(Intelligent|rootfs_data|userdata) /overlay ubifs rw,' /proc/mounts || return 1
	case "$root:$rom" in
		root=/dev/mtdblock4:31:4)
			slot=B; kid=6; rid=7
			saturn_mtd 5 DtbB 54525952 1048576 &&
			saturn_mtd 6 KernelB 55574528 6291456 &&
			saturn_mtd 7 RootfsB 61865984 41943040 || return 1 ;;
		root=/dev/mtdblock7:31:7)
			slot=A; kid=3; rid=4
			saturn_mtd 2 DtbA 5242880 1048576 &&
			saturn_mtd 3 KernelA 6291456 6291456 &&
			saturn_mtd 4 RootfsA 12582912 41943040 || return 1 ;;
		*) return 1 ;;
	esac
	[ "$(hexdump -n4 -e '4/1 "%02x"' /dev/mtd$((kid-1))ro)" = d00dfeed ]
}

# The Nokia loader can prefer the first environment even when Linux picks
# the other copy by its newer redundancy flag. Keep both payloads in sync.
saturn_env_get() {
	fw_printenv -c "$SATURN_ENV" -n "$1"
}

saturn_env_check() {
	local cmd
	saturn_mtd 1 uboot-env 4194304 1048576 &&
	saturn_mtd 11 uboot-env2 126877696 1048576 &&
	command -v fw_setenv >/dev/null &&
	[ "$(saturn_env_get b)" = 'bootm ${kernel_addr_r} - ${fdt_addr_r}' ] &&
	[ "$(saturn_env_get kernel_addr_r)" = 0x85100000 ] &&
	[ "$(saturn_env_get fdt_addr_r)" = 0x85000000 ] &&
	[ "$(saturn_env_get bootdelay)" -gt 0 ] &&
	[ "$(saturn_env_get process0)" = 'spi_nand read ${kernel_addr_r} 0x600000 0x600000; spi_nand read ${fdt_addr_r} 0x500000 0x20000' ] &&
	[ "$(saturn_env_get process1)" = 'spi_nand read ${kernel_addr_r} 0x3500000 0x600000; spi_nand read ${fdt_addr_r} 0x3400000 0x20000' ] || return 1
	cmd=$(saturn_env_get bootcmd) || return 1
	case "$cmd" in
		'run uboot2 || run setparts process'[01]' setbootargs setdtbargs b')
			[ -n "$(saturn_env_get uboot2)" ] || return 1 ;;
		'run setparts process setbootargs setdtbargs b'|\
		'run setparts process'[01]' setbootargs setdtbargs b'|\
		'run setparts && setenv bootargs console=ttyS0,115200 root=/dev/mtdblock'[47]' rootfstype='*' && bootm 0x85100000 - 0x85000000') ;;
		*) return 1 ;;
	esac
}

saturn_env_digest() {
	local dev="/dev/mtd${1}ro" crc payload
	[ "$(head -c 131072 "$dev" | wc -c)" = 131072 ] || return 1
	crc=$(hexdump -n4 -e '4/1 "%02x"' "$dev") || return 1
	payload=$(head -c 131072 "$dev" | tail -c +6 | sha256sum) || return 1
	echo "$crc $payload"
}

saturn_env_pair() {
	local a b
	a=$(saturn_env_digest 1) && b=$(saturn_env_digest 11) && [ "$a" = "$b" ]
}

saturn_select() {
	local part cmd pass args cur prefix=
	case "$1:$2" in A:4) part=0 ;; B:7) part=1 ;; *) return 1 ;; esac
	case "$3" in erofs|squashfs) ;; *) return 1 ;; esac
	cur=$(saturn_env_get bootcmd 2>/dev/null) || true
	case "$cur" in
		'run uboot2 || '*) prefix='run uboot2 || ' ;;
	esac
	cmd="${prefix}run setparts process$part setbootargs setdtbargs b"
	args="root=/dev/mtdblock$2 rootfstype=$3"
	for pass in 1 2; do
		printf 'bootcmd %s\nmore_args %s\nupgrade_available 1\nbootcount 0\n' "$cmd" "$args" |
			fw_setenv -c "$SATURN_ENV" -s - || return 1
		sync
		[ "$(saturn_env_get bootcmd)" = "$cmd" ] &&
		[ "$(saturn_env_get more_args)" = "$args" ] &&
		[ "$(saturn_env_get upgrade_available)" = 1 ] &&
		[ "$(saturn_env_get bootcount)" = 0 ] || return 1
		saturn_env_pair && return 0
	done
	return 1
}

saturn_set_web_rescue() {
	local pass
	saturn_env_check && saturn_env_pair || return 1
	for pass in 1 2; do
		printf 'web_rescue 1\n' | fw_setenv -c "$SATURN_ENV" -s - || return 1
		sync
		[ "$(saturn_env_get web_rescue)" = 1 ] || return 1
		saturn_env_pair && return 0
	done
	return 1
}

saturn_member() {
	tar -xOf "$1" "$SATURN_DIR/$2"
}

saturn_validate() {
	local image="$1" name size hash magic limit control digit suffix
	fwtool -q -i /dev/null "$image" || return 1
	[ "$(tar -tf "$image")" = "$SATURN_DIR/CONTROL
$SATURN_DIR/kernelA
$SATURN_DIR/kernelB
$SATURN_DIR/root" ] || return 1
	control="$(saturn_member "$image" CONTROL | head -c 512)" || return 1
	printf '%s\n' "$control" | awk '
		NR==1 {if ($0!="BOARD=nokia_xs-010s-q") exit 1; next}
		NR==2 {if ($0!="SATURN_AB=1") exit 1; next}
		{if (NF!=3 || $1!=(NR==3 ? "kernelA" : NR==4 ? "kernelB" : "root") ||
		     $2!~/^[1-9][0-9]*$/ || length($2)>8 || $2%131072 ||
		     length($3)!=64 || $3!~/^[0-9a-f]+$/) exit 1}
		END {if (NR!=5) exit 1}' || return 1

	for name in root kernelA kernelB; do
		size="$(echo "$control" | awk -v n="$name" '$1==n {print $2}')"
		hash="$(echo "$control" | awk -v n="$name" '$1==n {print $3}')"
		case "$name" in
			root)
				limit=16777216
				fstype=squashfs
				magic=68737173
				suffix=
				if [ "$(saturn_member "$image" root 2>/dev/null | dd bs=1 skip=1024 count=4 2>/dev/null | hexdump -n4 -e '4/1 "%02x"')" = e2e1f5e0 ]; then
					fstype=erofs
					magic=00000000
					suffix=" erofs"
				fi ;;
			*) limit=6291456; magic=27051956 ;;
		esac
		[ "$size" -le "$limit" ] &&
		[ "$(saturn_member "$image" "$name" | wc -c)" -eq "$size" ] &&
		[ "$(saturn_member "$image" "$name" | sha256sum | cut -d' ' -f1)" = "$hash" ] &&
		[ "$(saturn_member "$image" "$name" 2>/dev/null | hexdump -n4 -e '4/1 "%02x"')" = "$magic" ] || return 1
		case "$name" in
			root) rsize=$size; rhash=$hash ;;
			kernel*)
				case "$name" in kernelA) digit=4 ;; kernelB) digit=7 ;; esac
				[ "$(saturn_member "$image" "$name" 2>/dev/null | dd bs=1 skip=32 count=24 2>/dev/null | tr -d '\000')" = "Saturn-${name#kernel} mtdblock$digit$suffix" ] || return 1
				if [ "$name" = "kernel$slot" ]; then ksize=$size; khash=$hash; fi ;;
		esac
	done
}

platform_check_image() {
	saturn_target || { echo "Saturn: unsafe slot, DTB or flash layout" >&2; return 74; }
	[ ! -e /overlay/saturn-pending ] && [ ! -e /overlay/saturn-pending.used ] || { echo "Saturn: boot the pending upgrade first" >&2; return 74; }
	saturn_validate "$1" || { echo "Saturn: invalid kernel/rootfs pair" >&2; return 74; }
	saturn_env_check && saturn_env_pair || { echo "Saturn: unsupported or inconsistent boot environments" >&2; return 74; }
	echo "Saturn: target Kernel$slot + Rootfs$slot. Select $slot after read-back." >&2
}

saturn_write() {
	local image="$1" member="$2" id="$3" size="$4" hash="$5"
	saturn_member "$image" "$member" | head -c "$size" | mtd -q write - "/dev/mtd$id" || return 1
	sync
	[ "$(dd if="/dev/mtd${id}ro" bs=131072 count=$((size/131072)) 2>/dev/null | sha256sum | cut -d' ' -f1)" = "$hash" ]
}

saturn_upgrade() {
	local dest stage
	platform_check_image "$1" || return 1
	dest=/overlay/saturn-pending
	stage=$dest.new
	[ ! -e "$dest" ] && [ ! -e "$dest.used" ] || return 1
	rm -rf "$stage" && mkdir -p "$stage/upper" || return 1
	echo "$rid" >"$stage/root" || return 1
	if [ -n "$UPGRADE_BACKUP" ]; then
		echo "config_restore: staging backup for $slot" >&2
		tar -xzf "$UPGRADE_BACKUP" -C "$stage/upper" || return 1
		# Keep upper for older readers and the archive for the new preinit.
		cp "$UPGRADE_BACKUP" "$stage/sysupgrade.tgz" || return 1
		sha256sum "$UPGRADE_BACKUP" | cut -d' ' -f1 >"$stage/sha256"
		[ "$(sha256sum "$stage/sysupgrade.tgz" | cut -d' ' -f1)" = "$(cat "$stage/sha256")" ] || return 1
	else
		echo "config_restore: clean upgrade without settings" >&2
	fi
	sync
	# Invalidate the inactive kernel before changing its root. Commit
	# the matching kernel last. Never erase the entire rootfs partition.
	mtd -q erase "/dev/mtd$kid" || return 1
	saturn_write "$1" root "$rid" "$rsize" "$rhash" || return 1
	saturn_write "$1" "kernel$slot" "$kid" "$ksize" "$khash" || return 1
	mv "$stage" "$dest" || return 1
	sync
	# The pending configuration must be durable before the boot selection.
	saturn_select "$slot" "$rid" "$fstype" || {
		echo "Saturn: boot selection failed. Check both copies before reboot." >&2
		return 1
	}
	echo "Saturn: both boot environments verified, next boot $slot ($fstype)." >&2
}

platform_do_upgrade() {
	saturn_upgrade "$1" && return 0
	# do_stage2 otherwise ignores errors and announces success.
	echo "Saturn upgrade failed. Select the previous slot at the serial console." >&2
	sync
	exit 1
}
