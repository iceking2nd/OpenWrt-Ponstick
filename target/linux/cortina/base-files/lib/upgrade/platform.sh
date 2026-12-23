# SPDX-License-Identifier: GPL-2.0-only
REQUIRE_IMAGE_METADATA=1
RAMFS_COPY_BIN="sha256sum head"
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
				magic=68737173
				suffix=
				if [ "$(saturn_member "$image" root | dd bs=1 skip=1024 count=4 2>/dev/null | hexdump -n4 -e '4/1 "%02x"')" = e2e1f5e0 ]; then
					magic=00000000
					suffix=" erofs"
				fi ;;
			*) limit=6291456; magic=27051956 ;;
		esac
		[ "$size" -le "$limit" ] &&
		[ "$(saturn_member "$image" "$name" | wc -c)" -eq "$size" ] &&
		[ "$(saturn_member "$image" "$name" | sha256sum | cut -d' ' -f1)" = "$hash" ] &&
		[ "$(saturn_member "$image" "$name" | hexdump -n4 -e '4/1 "%02x"')" = "$magic" ] || return 1
		case "$name" in
			root) rsize=$size; rhash=$hash ;;
			kernel*)
				case "$name" in kernelA) digit=4 ;; kernelB) digit=7 ;; esac
				[ "$(saturn_member "$image" "$name" | dd bs=1 skip=32 count=24 2>/dev/null | tr -d '\000')" = "Saturn-${name#kernel} mtdblock$digit$suffix" ] || return 1
				if [ "$name" = "kernel$slot" ]; then ksize=$size; khash=$hash; fi ;;
		esac
	done
}

platform_check_image() {
	saturn_target || { echo "Saturn: unsafe slot, DTB or flash layout" >&2; return 74; }
	[ ! -e /overlay/saturn-pending ] && [ ! -e /overlay/saturn-pending.used ] || { echo "Saturn: boot the pending upgrade first" >&2; return 74; }
	saturn_validate "$1" || { echo "Saturn: invalid kernel/rootfs pair" >&2; return 74; }
	echo "Saturn: target Kernel$slot + Rootfs$slot. Boot selection unchanged, select $slot at serial console." >&2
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
		tar -xzf "$UPGRADE_BACKUP" -C "$stage/upper" || return 1
	fi
	sync
	# Invalidate the inactive kernel before changing its root. Commit
	# the matching kernel last. Never erase the entire rootfs partition.
	mtd -q erase "/dev/mtd$kid" || return 1
	saturn_write "$1" root "$rid" "$rsize" "$rhash" || return 1
	saturn_write "$1" "kernel$slot" "$kid" "$ksize" "$khash" || return 1
	mv "$stage" "$dest" || return 1
	sync
}

platform_do_upgrade() {
	saturn_upgrade "$1" && return 0
	# do_stage2 otherwise ignores errors and announces success.
	echo "Saturn upgrade failed. Select the previous slot at the serial console." >&2
	sync
	exit 1
}
