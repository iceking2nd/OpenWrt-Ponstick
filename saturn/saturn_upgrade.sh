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
	command -v "$cmd" >/dev/null || die "Missing $cmd"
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
				command -v ubidetach >/dev/null || die "Missing ubidetach" ;;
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
	[ "$(stat -c %s "$work/dtb")" = 8968 ] &&
	[ "$(hash <"$work/dtb")" = fabeab3ec493f264eec3410a86e97338e82101f14831202c1422336f3c77b7b4 ] ||
		die "Embedded DTB is damaged"
	dd if=/dev/zero bs=1 count=$((block-8968)) >>"$work/dtb" 2>/dev/null || die "Cannot pad DTB"
	[ "$(stat -c %s "$work/dtb")" = "$block" ] || die "Short DTB"
	dhash=$(hash <"$work/dtb")
}

# Persisting a direct bootcmd is optional. Do not change img_* flags, more_args,
# original process scripts, partition identities or the stock fallback command.
check_env() {
	command -v fw_printenv >/dev/null && command -v fw_setenv >/dev/null ||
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
	local file=$1 id=$2 count=$3 digest=$4
	sync
	[ "$(dd if="/dev/mtd$id" bs=$block count="$count" 2>/dev/null | hash)" = "$digest" ] ||
		die "Read-back failed on mtd$id ($file). Do not boot $target."
	echo "Verified mtd$id $file ($count blocks)"
}

write_part() {
	local file=$1 id=$2 count=$3 digest=$4
	[ "$(stat -c %s "$work/$file")" = "$((count*block))" ] &&
	[ "$(hash <"$work/$file")" = "$digest" ] || die "Staged $file changed"
	nandwrite -q -N "/dev/mtd$id" "$work/$file" || die "Write failed on mtd$id"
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
	printf '\037\213\010\000\000\000\000\000\002\377\265\132\115\154\034\111\025\256\031\073\261\235\037\307\201\005\242\015\010\357\006\126'
	printf '\053\341\046\075\077\316\214\017\101\155\073\260\131\262\253\130\116\126\012\010\155\247\247\273\146\246\344\376\113\127\267\063'
	printf '\106\033\311\110\010\211\133\244\105\260\007\016\071\160\100\040\261\253\125\044\056\071\370\260\102\102\342\340\023\202\133\316'
	printf '\010\016\110\173\310\005\304\253\352\352\236\252\232\031\377\044\141\244\166\325\253\176\365\352\253\127\257\136\275\127\355\375'
	printf '\263\377\375\027\102\227\146\021\102\155\204\026\077\202\362\115\170\316\303\263\200\370\257\032\103\373\135\064\372\253\210\162'
	printf '\012\236\323\254\222\244\133\113\264\217\111\354\224\355\323\342\135\105\242\137\225\350\213\360\274\261\036\045\051\011\235\305'
	printf '\125\327\305\224\056\336\162\322\054\011\027\157\175\157\343\133\371\070\156\234\121\151\254\111\062\013\136\313\034\362\236\143'
	printf '\225\200\304\164\211\375\251\067\157\174\327\315\047\045\036\306\117\302\324\225\373\024\362\145\172\111\032\217\375\256\212\372'
	printf '\327\270\374\224\054\201\034\003\004\341\044\311\342\324\160\243\060\115\042\337\307\211\046\147\123\303\175\107\320\034\313\066'
	printf '\166\137\004\313\153\214\160\163\135\056\201\254\243\342\231\326\360\114\027\170\110\144\273\376\126\311\177\206\125\272\144\200'
	printf '\075\303\365\043\167\113\226\163\127\223\033\314\320\037\130\332\070\047\264\161\116\024\343\340\156\106\261\325\161\153\246\131'
	printf '\133\061\113\071\137\226\347\043\112\203\363\242\043\333\027\263\353\007\117\026\052\017\241\174\105\342\371\011\074\213\222\016'
	printf '\177\316\372\144\031\361\254\341\370\274\257\170\137\352\244\277\115\201\251\251\363\114\313\074\261\223\070\201\345\352\074\147'
	printf '\124\236\324\355\133\065\123\322\133\301\267\040\236\334\076\035\237\164\254\372\070\276\105\361\224\266\114\167\150\212\003\233'
	printf '\270\251\237\153\323\154\311\375\316\313\372\214\161\142\060\106\135\356\223\005\024\213\272\156\137\272\355\061\372\103\215\376'
	printf '\215\300\042\257\173\125\133\367\022\157\100\250\053\243\305\346\261\261\076\075\046\326\252\206\265\360\005\225\220\330\375\155'
	printf '\001\246\151\232\315\306\262\173\054\054\217\321\372\217\216\211\145\152\014\026\131\157\147\065\275\235\055\155\007\047\002\151'
	printf '\275\136\147\140\217\271\306\237\276\156\115\277\340\032\117\151\130\117\152\130\117\226\172\305\362\012\257\270\317\141\217\277'
	printf '\076\046\326\151\015\353\264\206\165\112\303\072\125\372\273\330\065\225\335\263\176\154\254\037\274\040\326\122\157\367\043\177'
	printf '\314\326\370\277\356\015\335\036\147\012\054\011\246\130\076\103\004\246\172\173\070\346\202\214\051\241\251\021\364\022\035\317'
	printf '\233\332\174\077\326\060\260\265\231\327\326\146\376\020\014\315\143\142\270\176\004\014\347\064\014\347\012\014\340\212\035\212'
	printf '\251\034\133\074\271\234\071\111\232\157\304\232\000\123\274\373\114\176\327\032\276\143\076\373\057\227\161\332\307\111\210\123'
	printf '\313\034\170\146\376\223\332\144\336\277\036\314\133\223\171\237\036\314\133\227\171\377\161\060\157\243\364\215\243\123\344\062'
	printf '\230\175\174\116\161\102\034\137\215\267\212\065\320\336\011\337\263\312\326\300\034\352\230\207\221\047\016\361\323\323\143\260'
	printf '\264\136\002\226\301\163\140\051\343\226\373\236\200\142\326\144\277\166\106\036\027\170\144\373\144\276\367\253\154\314\061\266'
	printf '\370\241\346\107\065\337\245\140\143\303\227\373\223\306\104\340\130\151\113\070\276\250\304\117\116\253\065\030\030\300\072\162'
	printf '\026\260\230\337\072\004\307\211\003\164\064\061\026\217\223\210\372\304\265\141\120\123\212\253\170\234\112\211\357\164\350\222'
	printf '\304\202\222\250\037\054\171\175\230\110\273\273\055\315\003\306\252\134\210\266\234\035\365\214\254\174\035\275\361\315\107\222'
	printf '\076\152\022\206\007\022\057\173\267\054\365\373\216\272\246\225\167\204\375\210\265\253\334\221\350\212\034\257\170\201\143\123'
	printf '\032\017\243\004\007\233\355\143\372\345\307\350\017\263\307\364\313\263\332\132\024\364\034\323\213\107\250\323\361\261\067\046'
	printf '\176\230\323\374\330\134\151\057\064\066\163\374\235\266\164\256\174\111\265\227\166\275\125\063\234\314\043\221\044\373\102\076'
	printf '\207\337\357\102\271\373\030\075\142\343\316\076\106\277\343\264\340\171\205\205\255\060\006\002\175\031\075\277\303\113\106\153'
	printf '\363\232\223\366\213\174\366\025\347\320\027\130\210\130\310\111\007\274\110\006\122\314\106\043\167\254\255\123\236\100\032\264'
	printf '\233\251\270\237\344\031\355\364\223\005\226\016\040\013\350\246\264\307\070\356\357\337\136\175\313\176\373\032\132\177\347\346'
	printf '\372\015\164\353\366\346\352\106\071\236\333\217\050\016\113\231\077\204\246\007\211\147\323\024\174\322\125\163\320\276\222\273'
	printf '\320\105\326\106\176\214\257\266\315\132\173\145\031\350\050\112\257\136\366\360\366\145\310\013\026\341\014\243\221\217\257\246'
	printf '\351\316\055\163\251\126\133\256\363\056\044\044\300\104\073\044\274\314\252\213\362\074\273\206\233\046\171\270\327\200\001\320'
	printf '\204\063\317\165\214\173\142\203\037\266\067\245\375\317\305\155\210\266\123\154\232\114\210\321\161\264\074\253\362\063\315\037'
	printf '\375\112\243\177\233\367\057\144\127\076\365\160\327\311\174\356\377\230\217\062\102\047\224\363\253\071\356\007\104\273\146\277'
	printf '\017\106\366\372\107\277\334\075\002\026\226\173\245\044\045\240\143\165\137\346\171\253\366\366\360\034\262\322\201\265\363\043'
	printf '\307\203\210\303\324\060\355\121\332\031\315\025\255\341\272\145\254\263\201\303\155\253\311\015\103\352\317\364\274\127\276\327'
	printf '\163\073\253\274\175\341\162\256\245\235\125\153\271\024\121\370\304\075\326\076\222\027\156\250\175\157\260\303\334\137\265\256'
	printf '\014\021\024\353\263\047\336\251\375\357\226\331\074\357\277\011\020\273\164\325\132\037\323\137\274\123\373\357\101\307\135\005'
	printf '\373\232\325\030\231\177\201\177\115\307\077\145\215\303\017\042\324\371\113\370\327\324\376\033\343\360\257\101\204\323\130\223'
	printf '\100\150\163\320\144\174\242\316\341\075\010\036\074\047\165\254\053\015\175\036\314\007\357\025\357\365\271\234\004\316\212\144'
	printf '\017\101\267\107\302\156\124\263\132\255\261\162\212\367\272\234\231\130\325\211\340\253\133\255\366\101\162\352\043\162\166\125'
	printf '\071\245\375\201\244\025\165\175\117\053\366\131\327\344\074\124\344\124\225\234\036\007\121\262\243\306\145\132\133\271\127\146'
	printf '\045\037\347\072\066\034\231\144\222\137\323\337\261\270\345\002\253\346\076\275\212\016\211\137\252\222\335\005\267\337\335\254'
	printf '\311\271\377\075\345\316\144\245\371\034\071\352\057\136\060\237\326\163\324\063\332\331\175\246\300\352\323\310\356\166\024\300'
	printf '\362\031\076\051\046\050\160\376\124\213\047\066\065\372\216\240\371\130\275\230\104\112\312\305\142\314\172\333\074\342\135\254'
	printf '\070\123\107\142\120\046\126\133\313\065\146\231\017\001\337\035\321\126\370\330\077\025\261\144\307\011\267\244\263\203\065\375'
	printf '\171\202\276\365\263\343\357\322\135\037\243\237\152\061\375\222\106\217\263\237\223\103\274\225\177\112\167\262\110\225\315\365'
	printf '\071\243\351\263\214\323\371\034\152\107\236\103\345\045\317\141\146\302\034\344\173\304\034\143\375\310\030\253\057\031\343\354'
	printf '\004\214\326\010\306\306\221\061\116\275\144\214\163\023\060\336\325\357\143\143\022\362\270\315\034\344\033\165\171\150\277\137'
	printf '\031\023\257\012\366\221\075\273\041\342\127\331\306\116\153\066\166\272\310\215\153\266\343\246\144\033\027\373\206\235\113\020'
	printf '\215\366\102\307\227\143\236\213\360\352\331\133\033\157\337\264\231\327\027\225\032\332\170\367\275\073\120\151\050\376\344\077'
	printf '\001\004\161\304\350\206\222\317\024\161\251\357\320\176\323\306\041\163\067\166\316\066\334\333\005\326\123\032\326\123\007\340'
	printf '\142\343\075\313\121\324\233\132\373\044\034\034\013\273\265\010\034\341\022\153\055\071\037\127\164\055\370\014\010\344\151\224'
	printf '\350\272\256\174\040\371\237\011\171\147\365\344\314\263\222\206\247\272\060\043\235\361\354\236\052\331\206\120\163\170\350\035'
	printf '\345\073\005\253\376\233\353\305\113\154\327\161\373\330\356\144\335\056\213\072\007\146\303\155\266\325\330\007\142\224\317\166'
	printf '\363\123\117\325\365\202\246\353\005\131\107\143\256\173\306\346\176\041\311\077\035\165\035\027\113\163\147\166\370\140\237\223'
	printf '\217\320\265\374\136\166\141\363\165\353\157\120\136\377\174\043\167\045\373\350\021\137\256\002\137\025\112\066\311\175\364\011'
	printf '\207\263\317\002\104\364\332\067\366\371\365\144\171\357\160\233\205\000\374\016\036\101\306\150\003\310\373\121\262\205\002\217'
	printf '\175\203\352\366\320\000\062\047\226\000\332\160\376\241\122\107\274\026\106\141\116\160\314\140\117\166\334\337\101\203\056\101'
	printf '\161\132\346\234\175\100\362\252\070\107\147\105\071\047\312\123\242\074\055\312\342\071\053\312\171\121\236\023\345\202\050\317'
	printf '\013\275\112\176\225\367\271\050\350\077\262\130\303\215\063\033\307\261\335\045\335\310\066\221\102\326\124\262\256\222\015\225'
	printf '\154\252\344\262\112\136\121\311\026\047\023\334\045\276\017\305\075\061\262\324\120\103\240\355\230\172\324\216\223\016\345\004'
	printf '\150\013\036\226\316\246\345\232\137\207\051\176\133\350\000\211\262\042\335\313\026\367\265\363\302\346\346\305\335\320\274\320'
	printf '\307\274\260\363\163\222\337\174\037\272\056\303\200\374\112\027\371\365\056\056\253\151\120\124\033\145\053\365\140\355\105\075'
	printf '\275\127\324\230\055\344\065\026\015\345\065\074\110\105\115\331\257\253\322\276\200\165\253\336\024\153\126\051\036\365\332\225'
	printf '\363\201\317\257\276\057\235\361\352\376\251\035\221\257\176\104\276\306\301\174\161\024\346\361\236\022\377\034\373\333\202\342'
	printf '\057\111\335\025\327\250\312\267\305\161\167\206\300\072\162\157\272\050\376\117\340\240\163\122\076\243\076\027\102\046\335\041'
	printf '\006\220\322\077\222\360\315\271\121\020\073\051\201\163\005\135\162\140\233\143\112\015\027\373\160\130\134\142\167\053\242\036'
	printf '\104\036\366\321\045\351\103\067\157\036\373\341\333\047\141\066\130\212\373\116\350\061\241\374\023\266\340\317\353\135\330\027'
	printf '\031\016\335\035\224\340\036\012\173\111\224\305\024\352\136\026\172\116\230\112\122\143\047\301\162\003\200\022\337\047\270\270'
	printf '\374\256\331\024\145\015\025\353\154\226\265\141\133\275\254\065\220\207\267\211\213\355\164\047\306\071\044\066\072\023\033\205'
	printf '\106\112\002\034\145\260\033\140\167\146\224\137\233\004\316\100\302\114\050\341\255\056\314\020\271\060\113\110\215\155\067\312'
	printf '\000\247\207\073\131\317\366\361\066\350\052\027\310\103\160\230\245\021\072\001\226\365\225\323\054\357\163\222\136\076\114\072'
	printf '\060\072\031\065\356\023\057\355\363\206\104\156\020\101\213\141\226\265\134\204\357\164\140\064\342\041\055\211\000\275\102\003'
	printf '\050\054\157\347\372\342\325\304\011\173\320\017\244\120\324\315\100\024\211\102\224\006\324\140\060\235\262\326\221\264\156\300'
	printf '\206\307\241\007\211\016\237\125\241\255\034\100\176\376\262\076\114\220\267\103\302\136\317\241\161\076\165\120\056\304\000\201'
	printf '\343\032\302\266\320\377\000\210\032\305\364\010\043\000\000'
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
