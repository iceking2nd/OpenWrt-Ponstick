#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run under Nokia's BusyBox ash. No OpenWrt libraries required.
set -eu
umask 077
export LC_ALL=C
dry=0 yes=0 activate=0 image= expected= work=
prefix=sysupgrade-nokia_xs-010s-q
block=131072

usage() {
	cat <<'EOF'
Usage: sh saturn_upgrade.sh [options] openwrt-...-erofs-sysupgrade.bin
  --dry-run          Validate hardware, image and plan without touching flash
  --sha256 HASH      Check the whole file against a trusted release SHA-256
  --no-activate      Leave U-Boot unchanged (default, boot from serial)
  --activate         Persist a direct bootcmd after read-back; no auto rollback
  --yes              Skip the confirmation prompt
  -h, --help         Show this message
Only for stock Nokia XS-010S-Q (CA8271S), 128 KiB erase blocks, 6+40 MiB slots.
EOF
}

die() { echo "ERROR: $*" >&2; exit 1; }
have_cmd() {
	case "$1" in
		*/*) [ -x "$1" ] && [ ! -d "$1" ]; return $? ;;
	esac
	(
		IFS=:
		for d in ${PATH:-}; do
			[ -n "$d" ] || d=.
			[ -x "$d/$1" ] && [ ! -d "$d/$1" ] && exit 0
		done
		exit 1
	) && return 0
	(command -v "$1" || type "$1") >/dev/null 2>&1
}
cleanup() { [ -z "$work" ] || rm -rf "$work"; }
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
while [ "$#" -gt 0 ]; do
	case "$1" in
		-h|--help) usage; exit 0 ;;
		--dry-run) dry=1 ;;
		--yes) yes=1 ;;
		--no-activate) activate=0 ;;
		--activate) activate=1 ;;
		--sha256) shift; expected=${1:?missing SHA-256}; [ "${#expected}" = 64 ] || die "Invalid SHA-256" ;;
		-*) die "Unknown option $1" ;;
		*) [ -z "$image" ] || die "Only one image is allowed"; image=$1 ;;
	esac
	shift
done
[ -f "$image" ] || { usage >&2; exit 1; }
for cmd in awk cat cut dd df grep hexdump id mktemp rm sha256sum stat sync tar tr zcat flash_erase nandwrite; do
	have_cmd "$cmd" || die "Missing $cmd"
done
[ "$(id -u)" = 0 ] || die "Run as root"
work=$(mktemp -d /tmp/saturn-upgrade.XXXXXX) || die "Cannot create staging directory"

# The stock root is a UBI-emulated MTD. rootfs0 is a moving label, not slot A.
part() {
	local dir="/sys/class/mtd/mtd$1"
	[ "$(cat "$dir/name")" = "$2" ] &&
	[ "$(cat "$dir/offset")" = "$3" ] &&
	[ "$(cat "$dir/size")" = "$4" ] &&
	[ "$(cat "$dir/erasesize")" = "$block" ] &&
	[ -c "/dev/mtd$1" ] || die "Unexpected geometry/name for mtd$1 ($2)"
}

detect() {
	local first second root arg mounted
	[ "$(tr -d '\000' </proc/device-tree/model)" = 'Cortina Access Saturn SFP+' ] ||
		die "Not a Saturn SFP+"
	root=$(tr ' ' '\n' </proc/cmdline | grep '^root=' || :)
	arg=$(tr ' ' '\n' </proc/cmdline | grep '^ubi.mtd=' || :)
	mounted=$(awk '$5=="/" && / - squashfs / {print $3}' /proc/self/mountinfo)
	[ "$root" = root=/dev/mtdblock12 ] && [ "$arg" = ubi.mtd=rootfs0 ] &&
	[ "$mounted" = 31:12 ] && [ "$(cat /sys/class/mtd/mtd12/name)" = squashfs_ubi ] &&
	[ "$(cat /sys/class/ubi/ubi0_0/name)" = squashfs_ubi ] ||
		die "Expected stock rootfs0 on ubi0, squashfs_ubi mounted as mtdblock12"
	case "$(cat /sys/class/ubi/ubi0/mtd_num)" in
		4) active=A; target=B; first=0; second=1; dt=5; kernel=6; rootfs=7
		   ko=0x3500000; dto=0x3400000 ;;
		7) active=B; target=A; first=1; second=0; dt=2; kernel=3; rootfs=4
		   ko=0x600000; dto=0x500000 ;;
		*) die "Cannot identify physical boot bank" ;;
	esac
	part 0 ssb 0 4194304
	part 1 uboot-env 4194304 1048576
	part 2 dtb$first 5242880 1048576
	part 3 kernel$first 6291456 6291456
	part 4 rootfs$first 12582912 41943040
	part 5 dtb$second 54525952 1048576
	part 6 kernel$second 55574528 6291456
	part 7 rootfs$second 61865984 41943040
	part 8 userdata 103809024 20971520
	part 9 mfginfo1 124780544 1048576
	part 10 mfginfo2 125829120 1048576
	part 11 uboot-env2 126877696 1048576
	for n in "$dt" "$kernel" "$rootfs"; do
		[ "$(cat /sys/class/mtd/mtd$n/bad_blocks)" = 0 ] || die "Bad blocks on mtd$n"
		awk -v d="31:$n" '$3==d {exit 1}' /proc/self/mountinfo || die "Mounted mtd$n"
	done
}

# Only detach an unused, positively identified standby squashfs_ubi.
check_ubi() {
	local path dev num
	standby=
	for path in /sys/class/ubi/ubi[0-9]*/mtd_num; do
		[ -f "$path" ] || continue
		dev=${path%/mtd_num}; dev=${dev##*/}
		num=$(cat "$path") || die "Cannot inspect $dev"
		case "$num" in
			"$dt"|"$kernel") die "$dev occupies mtd$num" ;;
			"$rootfs")
				[ -z "$standby" ] && [ "$dev" != ubi0 ] &&
				[ "$(cat /sys/class/ubi/$dev/volumes_count)" = 1 ] &&
				[ "$(cat /sys/class/ubi/${dev}_0/name)" = squashfs_ubi ] ||
					die "Unknown UBI at mtd$num"
				standby=$dev
				have_cmd ubidetach || die "Missing ubidetach" ;;
		esac
	done
	# Include emulated MTD and ubiblock mounts; UBI also rejects a busy detach.
	if [ -n "$standby" ]; then
		awk -v u="$standby" 'index($0,u) || /ubiblock/ || ($3~/^31:/ && $3!="31:12" && / - squashfs /) {exit 1}' \
			/proc/self/mountinfo || die "Standby UBI may be mounted"
	fi
}

hash() { sha256sum | cut -d' ' -f1; }
magic() { hexdump -n4 -e '4/1 "%02x"' "$1"; }
member() { tar -xOf "$image" "$prefix/$1"; }

show_pct() {
	local label="$1" done="$2" total="$3" pct
	if [ "$total" -le 0 ] || [ "$done" -ge "$total" ]; then
		pct=100
	else
		pct=$((done * 100 / total))
	fi
	printf "\r%s: %3d%% (%d/%d bytes)" "$label" "$pct" "$done" "$total" >&2
}

pipe_progress() {
	local label="$1" total="$2" bs="$3" blocks rem i=0 done_b=0
	blocks=$((total / bs))
	rem=$((total % bs))
	show_pct "$label" 0 "$total"
	while [ "$i" -lt "$blocks" ]; do
		dd bs="$bs" count=1 2>/dev/null
		i=$((i + 1))
		done_b=$((i * bs))
		show_pct "$label" "$done_b" "$total"
	done
	if [ "$rem" -gt 0 ]; then
		dd bs="$rem" count=1 2>/dev/null
		show_pct "$label" "$total" "$total"
	fi
	printf "\n" >&2
}

validate_image() {
	local name size digest f need avail
	filehash=$(hash <"$image")
	[ "${#filehash}" = 64 ] && [ "${expected:-$filehash}" = "$filehash" ] || die "Image SHA-256 mismatch"
	[ "$(tar -tf "$image")" = "$prefix/CONTROL
$prefix/kernelA
$prefix/kernelB
$prefix/root" ] || die "Wrong sysupgrade board or member list"
	bytes=$(stat -c %s "$image")
	[ "$bytes" -gt 16 ] && [ "$bytes" -lt 30000000 ] &&
	[ "$(hexdump -s "$((bytes-16))" -n4 -e '4/1 "%02x"' "$image")" = 46577830 ] ||
		die "Missing fwtool trailer"
	(ulimit -f 4; member CONTROL >"$work/CONTROL") || die "Cannot extract CONTROL"
	awk '
		NR==1 {if ($0!="BOARD=nokia_xs-010s-q") exit 1; next}
		NR==2 {if ($0!="SATURN_AB=1") exit 1; next}
		{if (NF!=3 || $1!=(NR==3 ? "kernelA" : NR==4 ? "kernelB" : "root") ||
		     $2!~/^[1-9][0-9]*$/ || length($2)>8 || $2%131072 ||
		     $2>(NR==5 ? 16777216 : 6291456) ||
		     length($3)!=64 || $3!~/^[0-9a-f]+$/) exit 1}
		END {if (NR!=5) exit 1}' "$work/CONTROL" || die "Invalid Saturn pair manifest"
	need=$(awk -v k="kernel$target" '$1==k {n=$2} $1=="root" {n+=$2} END {print n/1024+512}' "$work/CONTROL")
	[ "$(df -k /tmp | awk 'END {print $(NF-2)}')" -ge "$need" ] ||
		die "Not enough space in /tmp (need $need KiB after upload)"
	avail=$(awk '$1=="MemAvailable:" {print $2}' /proc/meminfo)
	[ -z "$avail" ] || [ "$avail" -ge "$((need+2048))" ] || die "Insufficient RAM for staging"
	for name in kernelA kernelB root; do
		size=$(awk -v n="$name" '$1==n {print $2}' "$work/CONTROL")
		digest=$(awk -v n="$name" '$1==n {print $3}' "$work/CONTROL")
		f=$work/$name
		# Limit each extraction even if the tar header disagrees with CONTROL.
		(ulimit -f "$((size / 512 + 1))"; member "$name" >"$f") || die "Extraction failed: $name"
		[ "$(stat -c %s "$f")" = "$size" ] && [ "$(hash <"$f")" = "$digest" ] ||
			die "$name size or digest mismatch"
		case "$name" in
			root) if [ "$(magic "$f")" = 68737173 ]; then
					fstype=squashfs
				elif [ "$(hexdump -s 1024 -n4 -e '4/1 "%02x"' "$f")" = e2e1f5e0 ]; then
					fstype=erofs
				else
					die "Unknown root filesystem"
				fi
				[ "$fstype" = "$kernel_fs" ] || die "Kernel/root filesystem mismatch"
			      rsize=$size; rhash=$digest ;;
			kernel*)
				case "$name" in kernelA) digit=4 ;; kernelB) digit=7 ;; esac
				[ "$(magic "$f")" = 27051956 ] &&
				[ "$(dd if="$f" bs=1 skip=32 count=18 2>/dev/null)" = "Saturn-${name#kernel} mtdblock$digit" ] ||
					die "Unpaired $name"
				case "$(dd if="$f" bs=1 skip=50 count=6 2>/dev/null | tr -d '\000')" in
					" erofs") fmt=erofs ;;
					"") fmt=squashfs ;;
					*) die "Unknown kernel format" ;;
				esac
				[ "${kernel_fs:-$fmt}" = "$fmt" ] || die "Mismatched kernel formats"
				kernel_fs=$fmt
				if [ "$name" = "kernel$target" ]; then
					ksize=$size; khash=$digest
				else
					rm "$f"
				fi ;;
		esac
	done
}

# The stock tree has cortina,spi-nand, whereas the OpenWrt kernel needs
# cortina,ca-qspi and fixed A/B partitions. Embed the tested XS-010S-Q DTB.
stage_dtb() {
	embedded_dtb | zcat >"$work/dtb" || die "DTB decompression failed"
	[ "$(stat -c %s "$work/dtb")" = 9032 ] &&
	[ "$(hash <"$work/dtb")" = afe46fdb950364b44b661ac163a688dd5f367d8ac96fccb34bb00d4ddabaaf08 ] ||
		die "Embedded DTB is damaged"
	dd if=/dev/zero bs=$((block-9032)) count=1 >>"$work/dtb" 2>/dev/null || die "Cannot pad DTB"
	[ "$(stat -c %s "$work/dtb")" = "$block" ] || die "Short DTB"
	dhash=$(hash <"$work/dtb")
}

# Persisting a direct bootcmd is optional. Do not change img_* flags, more_args,
# original process scripts, partition identities or the stock fallback command.
check_env() {
	have_cmd fw_printenv && have_cmd fw_setenv ||
		die "Missing U-Boot environment tools"
	awk '!/^[[:space:]]*(#|$)/ {
		n++; if (NF!=5 || $1!=(n==1 ? "/dev/mtd1" : "/dev/mtd11") ||
		$2!~/^0x0+$/ || $3!="0x20000" || $4!="0x20000" || $5!=8) exit 1
	} END {if (n!=2) exit 1}' /etc/fw_env.config || die "Unknown redundant environment layout"
	for n in 1 11; do
		[ "$(cat /sys/class/mtd/mtd$n/bad_blocks)" = 0 ] || die "Bad blocks in environment"
	done
	[ "$(fw_printenv -n bootcmd)" = "$stockcmd" ] &&
	[ "$(fw_printenv -n kernel_addr_r)" = 0x85100000 ] &&
	[ "$(fw_printenv -n fdt_addr_r)" = 0x85000000 ] &&
	[ "$(fw_printenv -n bootdelay)" -gt 0 ] || die "Unexpected boot environment. Use --no-activate."
}

verify() {
	local file=$1 id=$2 count=$3 digest=$4 total
	total=$((count * block))
	sync
	[ "$(pipe_progress "Verifying mtd$id ($file)" "$total" "$block" <"/dev/mtd$id" | hash)" = "$digest" ] ||
		die "Read-back failed on mtd$id ($file). Do not boot $target."
	echo "Verified mtd$id $file ($count blocks)"
}

write_part() {
	local file=$1 id=$2 count=$3 digest=$4 total
	total=$((count * block))
	[ "$(stat -c %s "$work/$file")" = "$total" ] &&
	[ "$(hash <"$work/$file")" = "$digest" ] || die "Staged $file changed"
	show_pct "Writing mtd$id ($file)" 0 "$total"
	nandwrite -q -N "/dev/mtd$id" "$work/$file" || die "Write failed on mtd$id"
	show_pct "Writing mtd$id ($file)" "$total" "$total"
	printf "\n" >&2
	verify "$file" "$id" "$count" "$digest"
}

install_bank() {
	local planned=$target
	detect
	[ "$target" = "$planned" ] || die "Boot bank changed"
	check_ubi
	if [ -n "$standby" ]; then
		ubidetach /dev/ubi_ctrl -m "$rootfs" || die "Cannot detach $standby"
		check_ubi
		[ -z "$standby" ] || die "Standby UBI remains attached"
	fi
	# Invalidate the standby kernel first. Never erase trailing rootfs data.
	flash_erase "/dev/mtd$kernel" 0 "$((ksize/block))" || die "Kernel erase failed"
	flash_erase "/dev/mtd$rootfs" 0 "$((rsize/block))" || die "Root erase failed"
	write_part root "$rootfs" "$((rsize/block))" "$rhash"
	flash_erase "/dev/mtd$dt" 0 1 || die "DTB erase failed"
	write_part dtb "$dt" 1 "$dhash"
	write_part "kernel$target" "$kernel" "$((ksize/block))" "$khash"
	if [ "$activate" = 1 ]; then
		check_env
		# Nokia can boot the first CRC-valid environment regardless of the
		# generation selected by fw_printenv. Verify both physical copies.
		for pass in 1 2; do
			fw_setenv bootcmd "$bootcmd" || die "bootcmd update failed; check UART before rebooting"
			sync
			[ "$(fw_printenv -n bootcmd)" = "$bootcmd" ] || die "bootcmd read-back failed; check UART"
			mirrored=1
			for n in 1 11; do
				dd if="/dev/mtd$n" bs=131072 count=1 2>/dev/null |
					dd bs=1 skip=5 2>/dev/null | tr '\000' '\n' |
					grep -Fx "bootcmd=$bootcmd" >/dev/null || mirrored=0
			done
			[ "$mirrored" = 0 ] || break
		done
		[ "$mirrored" = 1 ] || die "Boot copies disagree; check UART before rebooting"
		echo "Persistent bootcmd selected $target. No automatic rollback."
	else
		echo "Boot environment unchanged. Select $target manually over UART."
	fi
}

embedded_dtb() {
	printf '\037\213\010\000\000\000\000\000\002\377\265\132\115\154\034\111\025\256\261\235\330\316\217\343\300\002\321\006\204\167\003\253'
	printf '\225\160\223\236\037\307\343\103\120\333\016\154\226\354\052\226\223\225\002\102\333\251\351\256\231\051\271\377\322\325\355\214'
	printf '\321\106\062\022\132\211\133\244\105\260\007\016\076\160\100\040\301\152\025\211\113\016\076\254\220\126\332\203\117\010\156\071'
	printf '\043\070\040\345\220\013\210\127\325\325\075\325\065\063\266\047\011\043\265\253\136\365\253\127\137\275\172\365\352\275\152\037'
	printf '\234\375\357\277\020\272\164\035\041\324\104\150\341\157\120\276\011\317\171\170\346\221\370\115\104\320\276\207\006\177\025\131'
	printf '\116\302\163\232\127\342\144\153\221\165\011\215\160\321\076\045\337\125\024\372\125\205\276\010\317\033\353\141\234\320\000\057'
	printf '\254\072\016\141\154\341\026\116\322\070\130\270\365\203\215\357\144\343\070\121\312\224\261\106\311\314\171\055\263\317\173\216'
	printf '\127\174\032\261\105\376\247\326\270\361\175\047\233\224\174\070\077\015\022\107\355\223\313\127\351\105\145\074\376\273\052\353'
	printf '\337\020\362\023\272\010\162\014\020\104\342\070\215\022\303\011\203\044\016\075\217\304\232\234\115\015\367\035\111\013\054\333'
	printf '\304\171\021\054\257\161\302\311\164\271\010\262\216\213\147\112\303\063\225\343\241\241\355\170\133\005\377\031\136\151\323\036'
	printf '\161\015\307\013\235\055\125\316\135\115\256\077\315\176\144\151\343\234\320\306\071\221\217\103\332\051\043\126\313\251\232\146'
	printf '\165\305\054\344\174\125\235\217\054\015\301\213\216\155\137\063\360\074\170\074\137\171\010\345\053\012\317\317\340\131\120\164'
	printf '\370\013\336\047\115\251\153\365\307\027\175\345\373\102\047\335\155\006\114\015\235\147\112\345\211\160\214\175\313\321\171\316'
	printf '\224\171\022\247\153\125\115\105\157\071\337\274\174\062\373\304\036\155\131\265\141\174\013\362\051\154\231\355\260\204\370\066'
	printf '\165\022\057\323\246\271\254\366\073\257\352\063\042\261\301\031\165\271\217\347\121\044\353\272\175\351\266\307\351\217\064\372'
	printf '\267\022\213\272\356\023\332\272\027\170\175\312\034\025\055\061\307\306\372\144\114\254\023\032\326\334\027\124\002\152\167\267'
	printf '\045\230\206\151\066\352\113\316\130\130\036\241\365\237\214\211\145\162\010\026\125\157\147\065\275\235\055\154\207\304\022\151'
	printf '\255\126\343\140\307\134\343\117\137\267\246\136\160\215\047\065\254\047\065\254\047\013\275\022\165\205\127\234\347\260\307\337'
	printf '\214\211\165\112\303\072\245\141\235\324\260\116\026\376\056\162\314\322\356\131\037\033\353\007\057\210\265\320\333\375\320\033'
	printf '\262\065\376\257\173\103\267\307\351\034\113\114\030\121\317\020\211\251\326\354\217\071\257\142\212\131\142\370\235\130\307\363'
	printf '\246\066\337\077\151\030\370\332\314\151\153\063\167\004\206\306\230\030\256\037\003\303\071\015\303\271\034\003\270\142\314\010'
	printf '\123\143\213\307\227\123\034\047\331\106\254\112\060\371\273\317\324\167\313\375\167\334\147\177\161\231\044\135\022\007\044\261'
	printf '\314\236\153\146\077\245\115\345\375\353\341\274\125\225\367\311\341\274\065\225\367\037\207\363\326\013\337\070\070\105\041\203'
	printf '\333\307\123\106\142\212\275\162\274\225\257\201\366\116\372\236\125\276\006\146\137\307\042\214\074\161\204\237\236\032\202\145'
	printf '\371\045\140\351\075\007\226\042\156\271\357\112\050\146\125\365\153\147\324\161\201\107\265\117\356\173\277\316\307\034\142\213'
	printf '\037\151\176\124\363\135\045\154\174\370\142\177\262\210\112\034\053\115\005\307\227\113\361\023\136\136\356\365\014\140\035\070'
	printf '\013\076\206\322\072\002\307\211\103\164\064\062\026\217\342\220\171\324\261\141\120\123\211\253\104\234\312\250\207\133\154\121'
	printf '\141\101\161\330\365\027\335\056\114\244\331\336\126\346\001\143\125\056\204\133\170\247\174\106\126\276\211\336\370\366\236\242'
	printf '\217\252\202\341\201\302\313\337\055\051\375\276\127\136\323\312\073\322\176\344\332\125\356\050\164\105\215\127\134\037\333\214'
	printf '\105\375\050\001\023\263\071\246\137\176\204\376\070\063\246\137\236\321\326\042\247\147\271\136\134\312\160\313\043\356\220\370'
	printf '\141\126\363\143\263\205\275\260\310\314\360\267\232\312\271\362\225\262\275\064\153\313\125\003\247\056\015\025\331\027\262\071'
	printf '\374\141\027\312\335\107\150\217\217\073\363\010\375\136\320\222\347\025\036\266\302\030\010\364\145\164\274\226\050\071\255\315'
	printf '\153\126\331\057\352\331\227\237\103\137\342\041\142\056\047\351\211\042\356\051\061\033\013\235\241\266\316\104\002\151\260\166'
	printf '\132\306\375\070\313\150\247\036\317\363\164\000\131\100\067\224\075\046\160\377\360\366\352\133\366\333\327\320\372\073\067\327'
	printf '\157\240\133\267\067\127\067\212\361\234\156\310\110\120\310\374\061\064\075\210\135\233\045\340\223\256\232\275\346\225\314\205'
	printf '\056\360\066\372\123\162\265\151\126\233\053\113\100\207\141\162\365\262\113\266\057\103\136\260\000\147\030\013\075\162\065\111'
	printf '\166\156\231\213\325\352\122\115\164\241\001\005\046\326\242\301\145\136\135\120\347\331\066\234\044\316\302\275\072\014\200\106'
	printf '\234\171\016\066\356\311\015\176\324\336\124\366\277\020\267\041\333\116\361\151\162\041\106\013\153\171\126\345\103\315\037\375'
	printf '\132\243\177\227\365\317\145\127\076\165\111\033\247\236\360\177\334\107\031\001\016\324\374\152\126\370\001\331\256\331\357\203'
	printf '\201\275\376\361\257\166\217\201\205\347\136\011\115\050\350\270\274\057\263\274\125\173\173\164\016\131\151\301\332\171\041\166'
	printf '\041\342\060\065\114\373\214\265\006\163\105\253\277\156\051\357\154\220\140\333\152\010\303\120\372\163\075\357\027\357\365\334'
	printf '\316\052\156\137\204\234\153\111\153\325\132\052\104\344\076\161\237\267\017\344\205\033\345\276\067\370\141\356\255\132\127\372'
	printf '\010\362\365\331\227\357\312\375\357\026\331\274\350\277\011\020\333\154\325\132\037\322\137\276\053\367\337\207\216\273\045\354'
	printf '\153\126\175\140\376\071\376\065\035\377\244\065\014\077\210\050\317\137\301\277\126\356\277\061\014\377\032\104\070\365\065\005'
	printf '\204\066\007\115\306\047\345\071\274\007\301\203\213\023\154\135\251\353\363\340\076\170\077\177\257\317\345\044\160\126\024\173'
	printf '\360\333\035\032\264\303\252\265\274\074\124\116\376\136\227\063\035\225\165\042\371\152\326\162\363\060\071\265\001\071\273\145'
	printf '\071\205\375\201\244\225\362\372\236\056\331\147\115\223\363\160\210\034\220\201\313\062\246\013\031\172\377\075\031\201\366\317'
	printf '\326\376\235\000\361\303\170\247\034\327\151\155\305\136\233\121\174\244\203\155\070\162\351\050\277\250\277\343\161\317\005\136'
	printf '\315\316\204\011\164\104\374\063\241\330\255\177\373\335\315\252\172\167\160\257\164\347\262\322\170\216\034\367\227\057\230\217'
	printf '\353\071\356\031\355\354\077\223\143\365\130\150\267\133\045\300\152\014\060\052\246\310\161\376\134\213\107\066\065\372\216\244'
	printf '\305\130\235\210\206\245\224\215\307\250\265\246\171\314\273\134\171\046\017\304\260\134\254\266\226\153\334\262\037\002\276\073'
	printf '\262\055\367\321\177\311\143\321\026\016\266\224\263\207\067\175\076\102\337\372\331\363\167\345\256\220\323\117\264\234\140\121'
	printf '\243\207\331\317\311\076\336\312\077\225\073\135\124\226\055\364\071\255\351\263\210\363\305\034\252\307\236\103\345\045\317\141'
	printf '\172\304\034\324\173\310\014\143\355\330\030\047\136\062\306\231\021\030\255\001\214\365\143\143\234\174\311\030\147\107\140\274'
	printf '\253\337\347\106\064\020\161\237\331\313\066\352\122\337\176\277\066\044\336\225\354\003\173\166\103\306\277\252\215\235\326\154'
	printf '\354\164\236\133\127\155\354\044\164\233\344\373\206\237\153\020\315\166\002\354\251\061\323\105\170\365\354\255\215\267\157\332'
	printf '\334\343\313\112\025\155\274\373\336\035\250\324\113\376\344\077\076\004\201\324\150\007\212\317\224\161\255\207\131\267\141\223'
	printf '\200\273\033\073\143\353\357\355\034\353\051\015\353\251\103\160\361\361\236\145\050\152\015\255\175\024\016\201\205\337\172\370'
	printf '\130\272\304\352\262\232\317\227\164\055\371\014\110\004\130\030\353\272\256\174\240\370\237\021\171\353\304\311\351\147\005\015'
	printf '\317\304\374\264\022\043\360\173\256\170\033\102\325\376\241\167\234\357\034\274\372\157\241\027\067\266\035\354\164\211\335\112'
	printf '\333\155\036\265\366\314\272\323\150\226\143\047\210\161\076\333\315\116\275\262\256\347\065\135\317\253\072\032\162\135\064\064'
	printf '\167\014\150\366\351\251\215\035\242\314\235\333\341\203\003\101\356\241\153\331\275\356\374\346\353\026\377\346\170\375\351\106'
	printf '\346\112\016\320\236\130\256\034\337\004\224\174\222\007\350\023\001\347\200\007\230\350\265\157\035\210\353\315\342\336\342\066'
	printf '\017\001\304\035\076\202\214\323\006\220\367\303\170\013\371\056\377\206\325\356\240\036\144\136\074\201\264\341\374\103\205\216'
	printf '\104\055\010\203\214\020\230\301\236\354\250\273\203\172\155\212\242\244\310\131\273\200\344\125\171\216\316\310\162\126\226\247'
	printf '\144\171\132\226\371\163\126\226\163\262\074\047\313\171\131\236\227\172\125\374\252\350\163\121\322\177\346\261\206\023\245\066'
	printf '\211\042\273\115\333\241\155\242\022\131\055\223\265\062\131\057\223\215\062\271\124\046\257\224\311\145\101\306\244\115\075\017'
	printf '\212\173\162\144\245\241\212\100\333\021\163\231\035\305\055\046\010\320\026\074\074\035\116\212\065\277\016\123\374\256\324\001'
	printf '\222\145\105\271\327\315\357\173\347\244\315\315\311\273\245\071\251\217\071\151\347\347\024\277\371\076\164\135\202\001\305\225'
	printf '\060\362\152\155\122\124\023\077\257\326\213\126\346\302\332\313\172\162\057\257\161\133\310\152\074\032\312\152\244\227\310\132'
	printf '\151\277\256\052\373\002\326\155\342\246\134\263\112\376\224\257\155\005\037\370\374\211\367\225\063\276\274\177\252\307\344\253'
	printf '\035\223\257\176\070\137\024\006\131\274\127\212\177\306\376\066\121\362\227\264\346\310\153\330\322\267\311\141\167\216\300\072'
	printf '\160\357\272\040\377\317\340\260\163\122\075\243\236\112\041\243\356\040\175\124\371\160\117\301\067\353\204\176\204\023\012\347'
	printf '\012\272\204\141\233\023\306\014\207\170\160\130\134\342\167\063\262\356\207\056\361\320\045\345\103\271\150\036\372\341\334\243'
	printf '\101\332\133\214\272\070\160\271\120\361\011\134\362\147\365\066\354\213\224\004\316\016\212\111\007\005\235\070\114\043\006\165'
	printf '\067\015\134\034\044\212\324\010\307\104\155\000\120\362\373\206\020\227\335\125\233\262\254\242\174\235\315\242\326\157\253\025'
	printf '\265\072\162\311\066\165\210\235\354\104\044\203\304\107\347\142\303\300\110\250\117\302\024\166\003\354\316\224\211\153\027\037'
	printf '\367\024\314\224\121\321\352\300\014\221\003\263\204\324\332\166\302\024\160\272\244\225\166\154\217\154\203\256\062\201\042\004'
	printf '\207\131\032\001\366\211\252\257\214\346\071\037\216\073\331\060\111\317\150\245\314\270\117\335\244\053\032\142\265\101\006\055'
	printf '\206\131\324\062\021\036\156\301\150\324\105\132\022\001\172\205\006\120\130\326\056\364\045\252\061\016\072\320\017\244\060\324'
	printf '\116\101\024\015\003\224\370\314\340\060\161\121\153\051\132\067\140\303\223\300\205\104\107\314\052\327\126\006\040\073\177\171'
	printf '\037\056\310\335\241\101\247\203\131\224\115\035\224\013\061\200\217\035\103\332\026\372\037\017\127\066\121\110\043\000\000'
}

detect
check_ubi
stockcmd='run setparts process setbootargs setdtbargs b'
[ "$activate" = 0 ] || check_env
echo "Nokia XS-010S-Q: stock $active -> OpenWrt $target (mtd$dt, mtd$kernel, mtd$rootfs)"
[ -z "$standby" ] || echo "Will detach standby $standby on mtd$rootfs before writing"
validate_image
stage_dtb
echo "Image SHA-256: $filehash"
echo "DTB $block bytes, kernel $ksize bytes, root $rsize bytes. Userdata unchanged."
len=$(printf '0x%x' "$ksize")
args="console=ttyS0,115200 root=/dev/mtdblock$rootfs rootfstype=$fstype"
bootcmd="run setparts && setenv bootargs $args \${mtdparts} && spi_nand read 0x85100000 $ko $len && spi_nand read 0x85000000 $dto 0x20000 && fdt addr 0x85000000 0x4000 && fdt set /chosen bootargs \"\${bootargs}\" && bootm 0x85100000 - 0x85000000"
if [ "$activate" = 1 ]; then
	echo "WARNING: --activate replaces bootcmd after verification. Keep serial access available."
fi
if [ "$dry" = 1 ]; then
	echo "DRY RUN: no detach, flash, activation or reboot."
else
	if [ "$yes" = 0 ]; then
		printf 'Overwrite standby bank %s? Type YES: ' "$target"
		read -r reply && [ "$reply" = YES ] || die "Cancelled"
	fi
	install_bank
fi
echo "UART boot for $target (only after successful installation):"
cat <<EOF
run setparts
setenv bootargs $args \${mtdparts}
spi_nand read 0x85100000 $ko $len
spi_nand read 0x85000000 $dto 0x20000
fdt addr 0x85000000 0x4000
fdt set /chosen bootargs "\${bootargs}"
fdt print /chosen bootargs
bootm 0x85100000 - 0x85000000
EOF
if [ "$activate" = 1 ]; then
	echo "Restore original bootcmd at the U-Boot prompt after --activate:"
	echo "setenv bootcmd '$stockcmd'"
	echo "saveenv"
	echo "reset"
fi
