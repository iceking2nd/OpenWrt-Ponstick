#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Upgrade Cortina Saturn (Nokia XS-010S-Q / CA8271S) from an earlier SquashFS
# OpenWrt build to a new Saturn A/B sysupgrade.bin (EROFS or SquashFS).
#
# Run on the OpenWrt stick from /tmp:
#   sh saturn-squashfs-upgrade.sh --dry-run <sysupgrade.bin>
#   sh saturn-squashfs-upgrade.sh <sysupgrade.bin>
#
# Writes ONLY the inactive A/B bank (Dtb if needed, Rootfs, Kernel), verifies
# SHA-256 read-back on every written partition, stages OpenWrt configuration
# into /overlay/saturn-pending for 79_saturn_overlay, and optionally switches
# both redundant U-Boot environment copies (mtd1 & mtd11). Never reboots.
set -eu
umask 077

block=131072
dtb_raw_size=8968
dtb_raw_sha256=fabeab3ec493f264eec3410a86e97338e82101f14831202c1422336f3c77b7b4
prefix=sysupgrade-nokia_xs-010s-q

dry=0
activate=1
yes=0
keep_cfg=1
expected=
image=
work=
envcfg=

usage() {
	cat >&2 <<'EOF'
Usage: sh saturn-squashfs-upgrade.sh [options] <openwrt-cortina-saturn-...-sysupgrade.bin>

Options:
  --dry-run        Validate device, MTD layout, image and U-Boot env only (no writes)
  --no-activate    Flash and verify inactive bank, but leave U-Boot env unchanged
  --activate       Flash, verify and switch both U-Boot env copies to target bank (default)
  --no-keep        Clean upgrade without preserving /etc configuration
  --sha256 <hex>   Verify the sysupgrade.bin SHA-256 before flashing
  --yes            Skip interactive YES confirmation prompt
EOF
	exit 2
}

die() {
	echo "ERROR: $*" >&2
	exit 1
}

cleanup() {
	[ -n "$work" ] && rm -rf "$work" || true
}
trap cleanup EXIT

while [ "$#" -gt 0 ]; do
	case "$1" in
		--dry-run) dry=1 ;;
		--activate) activate=1 ;;
		--no-activate) activate=0 ;;
		--no-keep) keep_cfg=0 ;;
		--keep) keep_cfg=1 ;;
		--yes) yes=1 ;;
		--sha256)
			[ "$#" -ge 2 ] || usage
			shift
			expected=$1
			[ "${#expected}" = 64 ] || die "Invalid --sha256 length"
			case "$expected" in *[!0-9a-f]*) die "Invalid --sha256 hex" ;; esac ;;
		-h|--help) usage ;;
		--) shift; break ;;
		-*) usage ;;
		*) [ -z "$image" ] || usage; image=$1 ;;
	esac
	shift
done
[ "$#" -eq 0 ] || { [ -z "$image" ] && [ "$#" -eq 1 ] && image=$1 || usage; }
[ -n "$image" ] || usage
[ -f "$image" ] || die "Image not found: $image"

for tool in awk cut dd df grep head hexdump mtd sha256sum sync tail tar tr wc zcat; do
	command -v "$tool" >/dev/null || die "Missing required tool: $tool"
done

work=$(mktemp -d /tmp/saturn-upg.XXXXXX) || die "Cannot create temp dir in /tmp"
envcfg=$work/saturn.env
cat >"$envcfg" <<'EOF'
/dev/mtd1 0x0 0x20000 0x20000 8
/dev/mtd11 0x0 0x20000 0x20000 8
EOF

hash_stdin() { sha256sum | cut -d' ' -f1; }
file_size() { wc -c <"$1" | tr -d ' \t'; }
member() { tar -xOf "$image" "$prefix/$1"; }

check_mtd() {
	local id=$1 name1=$2 name2=$3 off=$4 sz=$5 dir name
	dir=/sys/class/mtd/mtd$id
	[ -d "$dir" ] || die "Missing $dir"
	name=$(cat "$dir/name")
	[ "$name" = "$name1" ] || [ "$name" = "$name2" ] ||
		die "Unexpected mtd$id name '$name' (expected $name1 or $name2)"
	[ "$(cat "$dir/offset")" = "$off" ] || die "Unexpected mtd$id offset"
	[ "$(cat "$dir/size")" = "$sz" ] || die "Unexpected mtd$id size"
	[ "$(cat "$dir/erasesize")" = "$block" ] || die "Unexpected mtd$id erasesize"
	[ -c "/dev/mtd$id" ] && [ -c "/dev/mtd${id}ro" ] || die "Missing /dev/mtd$id char device"
}

detect_openwrt() {
	local model root rom
	model=$(tr -d '\000' </proc/device-tree/model 2>/dev/null || true)
	[ "$model" = 'Cortina Access Saturn SFP+' ] || die "Not a Cortina Saturn SFP+ ($model)"

	root=$(tr ' ' '\n' </proc/cmdline | grep '^root=' || true)
	rom=$(awk '($5=="/rom" || $5=="/mnt/rom" || $5=="/") && / - (squashfs|erofs) / {print $3; exit}' /proc/self/mountinfo)
	grep -Eq '^ubi0:(Intelligent|rootfs_data|userdata) /overlay ubifs rw,' /proc/mounts ||
		die "Expected rw UBIFS /overlay (ubi0:userdata|rootfs_data|Intelligent)"

	case "$root:$rom" in
		root=/dev/mtdblock4:31:4)
			active=A; target=B; part=1; dt=5; kid=6; rid=7
			prev_part=0; prev_rid=4
			ko=0x3500000; dto=0x3400000 ;;
		root=/dev/mtdblock7:31:7)
			active=B; target=A; part=0; dt=2; kid=3; rid=4
			prev_part=1; prev_rid=7
			ko=0x600000; dto=0x500000 ;;
		*)
			die "Unsupported active root ($root / mount $rom); expected OpenWrt on mtdblock4 or mtdblock7" ;;
	esac

	prev_fs=$(awk '($5=="/rom" || $5=="/mnt/rom" || $5=="/") && / - (squashfs|erofs) / {print $(NF-2); exit}' /proc/self/mountinfo)
	case "$prev_fs" in squashfs|erofs) ;; *) prev_fs=squashfs ;; esac

	check_mtd 0 ssb ssb 0 4194304
	check_mtd 1 uboot-env uboot-env 4194304 1048576
	check_mtd 2 DtbA dtb0 5242880 1048576
	check_mtd 3 KernelA kernel0 6291456 6291456
	check_mtd 4 RootfsA rootfs0 12582912 41943040
	check_mtd 5 DtbB dtb1 54525952 1048576
	check_mtd 6 KernelB kernel1 55574528 6291456
	check_mtd 7 RootfsB rootfs1 61865984 41943040
	check_mtd 8 Userdata userdata 103809024 20971520
	check_mtd 11 uboot-env2 uboot-env2 126877696 1048576

	for n in "$dt" "$kid" "$rid"; do
		[ "$(cat "/sys/class/mtd/mtd$n/bad_blocks")" = 0 ] || die "Bad blocks present on target mtd$n"
		awk -v d="31:$n" '$3==d {exit 1}' /proc/self/mountinfo || die "Target mtd$n is mounted"
	done

	[ ! -e /overlay/saturn-pending ] && [ ! -e /overlay/saturn-pending.used ] ||
		die "Pending upgrade exists in /overlay/saturn-pending; boot or clear it first"
}

check_standby_ubi() {
	local path dev num
	standby_ubi=
	for path in /sys/class/ubi/ubi[0-9]*/mtd_num; do
		[ -f "$path" ] || continue
		dev=${path%/mtd_num}; dev=${dev##*/}
		num=$(cat "$path") || die "Cannot inspect $dev"
		case "$num" in
			"$dt"|"$kid") die "$dev occupies target mtd$num" ;;
			"$rid")
				[ "$dev" != ubi0 ] || die "ubi0 is unexpectedly on target mtd$rid"
				standby_ubi=$dev
				command -v ubidetach >/dev/null || die "Missing ubidetach for $dev on mtd$rid" ;;
		esac
	done
	if [ -n "$standby_ubi" ]; then
		awk -v u="$standby_ubi" 'index($0,u) || /ubiblock/' /proc/self/mountinfo | grep -q . &&
			die "Standby UBI $standby_ubi appears mounted" || true
	fi
}

validate_image() {
	local bytes name size digest magic limit fmt digit suffix
	filehash=$(hash_stdin <"$image")
	[ "${#filehash}" = 64 ] && [ "${expected:-$filehash}" = "$filehash" ] ||
		die "Image SHA-256 mismatch (got $filehash)"

	if command -v fwtool >/dev/null; then
		fwtool -q -i /dev/null "$image" || die "Invalid fwtool metadata"
	else
		bytes=$(file_size "$image")
		[ "$bytes" -gt 16 ] && [ "$bytes" -lt 30000000 ] &&
		[ "$(hexdump -s "$((bytes-16))" -n4 -e '4/1 "%02x"' "$image")" = 46577830 ] ||
			die "Missing fwtool trailer"
	fi

	[ "$(tar -tf "$image")" = "$prefix/CONTROL
$prefix/kernelA
$prefix/kernelB
$prefix/root" ] || die "Unexpected sysupgrade tar member list"

	member CONTROL | head -c 512 >"$work/CONTROL" || die "Cannot read CONTROL"
	awk '
		NR==1 {if ($0!="BOARD=nokia_xs-010s-q") exit 1; next}
		NR==2 {if ($0!="SATURN_AB=1") exit 1; next}
		{if (NF!=3 || $1!=(NR==3 ? "kernelA" : NR==4 ? "kernelB" : "root") ||
		     $2!~/^[1-9][0-9]*$/ || length($2)>8 || $2%131072 ||
		     $2>(NR==5 ? 16777216 : 6291456) ||
		     length($3)!=64 || $3!~/^[0-9a-f]+$/) exit 1}
		END {if (NR!=5) exit 1}' "$work/CONTROL" || die "Invalid Saturn CONTROL manifest"

	kernel_fs=
	for name in kernelA kernelB root; do
		size=$(awk -v n="$name" '$1==n {print $2}' "$work/CONTROL")
		digest=$(awk -v n="$name" '$1==n {print $3}' "$work/CONTROL")
		[ "$(member "$name" | wc -c)" -eq "$size" ] || die "$name size mismatch"
		[ "$(member "$name" | hash_stdin)" = "$digest" ] || die "$name SHA-256 mismatch"
		case "$name" in
			kernel*)
				[ "$(member "$name" 2>/dev/null | hexdump -n4 -e '4/1 "%02x"')" = 27051956 ] ||
					die "$name bad uImage magic"
				case "$name" in kernelA) digit=4 ;; kernelB) digit=7 ;; esac
				[ "$(member "$name" 2>/dev/null | dd bs=1 skip=32 count=18 2>/dev/null)" = "Saturn-${name#kernel} mtdblock$digit" ] ||
					die "Unpaired $name header"
				suffix=$(member "$name" 2>/dev/null | dd bs=1 skip=50 count=6 2>/dev/null | tr -d '\000')
				case "$suffix" in
					" erofs") fmt=erofs ;;
					"") fmt=squashfs ;;
					*) die "Unknown kernel format '$suffix'" ;;
				esac
				[ "${kernel_fs:-$fmt}" = "$fmt" ] || die "kernelA/kernelB format mismatch"
				kernel_fs=$fmt
				if [ "$name" = "kernel$target" ]; then
					ksize=$size; khash=$digest
				fi ;;
			root)
				magic=$(member root 2>/dev/null | hexdump -n4 -e '4/1 "%02x"')
				if [ "$magic" = 68737173 ]; then
					fstype=squashfs
				elif [ "$(member root 2>/dev/null | dd bs=1 skip=1024 count=4 2>/dev/null | hexdump -n4 -e '4/1 "%02x"')" = e2e1f5e0 ]; then
					fstype=erofs
				else
					die "Unknown root filesystem magic ($magic)"
				fi
				[ "$fstype" = "$kernel_fs" ] || die "Kernel ($kernel_fs) vs root ($fstype) mismatch"
				rsize=$size; rhash=$digest ;;
		esac
	done
}

check_target_dtb() {
	local cur_hash
	cur_hash=$(head -c "$dtb_raw_size" "/dev/mtd${dt}ro" 2>/dev/null | hash_stdin)
	if [ "$cur_hash" = "$dtb_raw_sha256" ]; then
		need_dtb=0
		dhash=
	else
		need_dtb=1
		embedded_dtb | zcat >"$work/dtb" || die "Embedded DTB decompression failed"
		[ "$(file_size "$work/dtb")" = "$dtb_raw_size" ] &&
		[ "$(hash_stdin <"$work/dtb")" = "$dtb_raw_sha256" ] ||
			die "Embedded DTB self-check failed"
		dd if=/dev/zero bs=1 count=$((block - dtb_raw_size)) >>"$work/dtb" 2>/dev/null ||
			die "Cannot pad DTB"
		[ "$(file_size "$work/dtb")" = "$block" ] || die "Short padded DTB"
		dhash=$(hash_stdin <"$work/dtb")
	fi
}

env_get() { fw_printenv -c "$envcfg" -n "$1"; }

env_digest() {
	local dev="/dev/mtd${1}ro" crc payload
	[ "$(head -c "$block" "$dev" | wc -c)" = "$block" ] || return 1
	crc=$(hexdump -n4 -e '4/1 "%02x"' "$dev") || return 1
	payload=$(head -c "$block" "$dev" | tail -c +6 | hash_stdin) || return 1
	echo "$crc $payload"
}

env_pair_ok() {
	local a b
	a=$(env_digest 1) && b=$(env_digest 11) && [ "$a" = "$b" ]
}

check_env() {
	command -v fw_printenv >/dev/null && command -v fw_setenv >/dev/null ||
		die "Missing fw_printenv/fw_setenv; use --no-activate"
	for n in 1 11; do
		[ "$(cat "/sys/class/mtd/mtd$n/bad_blocks")" = 0 ] ||
			die "Bad blocks in mtd$n; use --no-activate"
	done
	[ "$(env_get b)" = 'bootm ${kernel_addr_r} - ${fdt_addr_r}' ] &&
	[ "$(env_get kernel_addr_r)" = 0x85100000 ] &&
	[ "$(env_get fdt_addr_r)" = 0x85000000 ] &&
	[ "$(env_get bootdelay)" -gt 0 ] &&
	[ "$(env_get process0)" = 'spi_nand read ${kernel_addr_r} 0x600000 0x600000; spi_nand read ${fdt_addr_r} 0x500000 0x20000' ] &&
	[ "$(env_get process1)" = 'spi_nand read ${kernel_addr_r} 0x3500000 0x600000; spi_nand read ${fdt_addr_r} 0x3400000 0x20000' ] ||
		die "Non-standard U-Boot environment; use --no-activate and switch via UART"
	env_get setbootargs | grep -q 'more_args' ||
		die "setbootargs does not reference more_args; use --no-activate"
}

select_boot_slot() {
	local cmd args pass
	cmd="run setparts process$part setbootargs setdtbargs b"
	args="root=/dev/mtdblock$rid rootfstype=$fstype"
	for pass in 1 2; do
		printf 'bootcmd %s\nmore_args %s\n' "$cmd" "$args" |
			fw_setenv -c "$envcfg" -s - || die "fw_setenv failed (pass $pass)"
		sync
		[ "$(env_get bootcmd)" = "$cmd" ] &&
		[ "$(env_get more_args)" = "$args" ] || die "U-Boot env read-back mismatch"
		if env_pair_ok; then
			return 0
		fi
	done
	die "Redundant U-Boot env copies (mtd1/mtd11) disagree; check UART before rebooting"
}

stage_config() {
	local dest=/overlay/saturn-pending stage=/overlay/saturn-pending.new backup=$work/backup.tgz
	rm -rf "$stage" && (umask 022; mkdir -p "$stage/upper" && chmod 0755 "$stage/upper") ||
		die "Cannot create $stage"
	echo "$rid" >"$stage/root" || die "Cannot write $stage/root"
	if [ "$keep_cfg" = 1 ]; then
		if command -v sysupgrade >/dev/null && sysupgrade -b "$backup" >/dev/null 2>&1; then
			echo "Staged OpenWrt configuration via sysupgrade -b"
		else
			(cd / && tar -czf "$backup" etc/config etc/dropbear etc/passwd etc/shadow etc/group etc/rc.local 2>/dev/null) ||
				die "Cannot create configuration backup"
			echo "Staged OpenWrt configuration via fallback tar"
		fi
		(umask 022; tar -xzf "$backup" -C "$stage/upper") || die "Cannot unpack backup to $stage/upper"
		chmod 0755 "$stage/upper" || die "Cannot set permissions on $stage/upper"
		cp "$backup" "$stage/sysupgrade.tgz" || die "Cannot copy backup archive"
		hash_stdin <"$backup" >"$stage/sha256"
		[ "$(hash_stdin <"$stage/sysupgrade.tgz")" = "$(cat "$stage/sha256")" ] ||
			die "Staged config digest mismatch"
	else
		echo "Clean upgrade: no previous configuration will be restored"
	fi
	mv "$stage" "$dest" || die "Cannot commit $dest"
	sync
}

verify_mtd() {
	local label=$1 id=$2 size=$3 digest=$4 count
	count=$((size / block))
	sync
	[ "$(dd if="/dev/mtd${id}ro" bs="$block" count="$count" 2>/dev/null | hash_stdin)" = "$digest" ] ||
		die "Read-back SHA-256 FAILED on mtd$id ($label)! Do NOT boot slot $target."
	echo "Verified mtd$id ($label, $count blocks)"
}

write_member() {
	local mem=$1 id=$2 size=$3 digest=$4
	echo "Writing $mem -> /dev/mtd$id ($((size / 1024)) KiB)..."
	member "$mem" | head -c "$size" | mtd -q write - "/dev/mtd$id" ||
		die "mtd write failed on /dev/mtd$id ($mem)"
	verify_mtd "$mem" "$id" "$size" "$digest"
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

detect_openwrt
check_standby_ubi
validate_image
check_target_dtb
[ "$activate" = 0 ] || check_env

echo "Saturn OpenWrt upgrade: active=$active ($prev_fs, mtdblock$prev_rid) -> target=$target ($fstype, mtd$dt/mtd$kid/mtd$rid)"
echo "Image SHA-256: $filehash"
echo "Kernel: $ksize bytes, Rootfs: $rsize bytes ($fstype), Config: $([ "$keep_cfg" = 1 ] && echo keep || echo clean)"
if [ "$need_dtb" = 1 ]; then
	echo "Target DTB mtd$dt differs from OpenWrt 6.18 DTB -> WILL update mtd$dt ($block bytes)"
else
	echo "Target DTB mtd$dt already matches OpenWrt 6.18 DTB -> unchanged"
fi
[ -z "$standby_ubi" ] || echo "Will detach unused standby UBI $standby_ubi on mtd$rid before writing"

if [ "$dry" = 1 ]; then
	echo "DRY RUN OK: no flash, overlay, or U-Boot environment modified."
	exit 0
fi

if [ "$yes" = 0 ]; then
	printf 'Overwrite inactive slot %s (mtd%s, mtd%s%s)? Type YES: ' \
		"$target" "$kid" "$rid" "$([ "$need_dtb" = 1 ] && echo ", mtd$dt" || true)"
	read -r reply && [ "$reply" = YES ] || die "Cancelled"
fi

if [ -n "$standby_ubi" ]; then
	ubidetach /dev/ubi_ctrl -m "$rid" || die "Cannot detach $standby_ubi"
	check_standby_ubi
	[ -z "$standby_ubi" ] || die "Standby UBI still attached"
fi

# 1. Invalidate inactive kernel first so an interrupted flash never boots half-written.
echo "Erasing target kernel /dev/mtd$kid..."
mtd -q erase "/dev/mtd$kid" || die "Failed to erase /dev/mtd$kid"

# 2. Write rootfs (streams directly from tar to NAND without extra /tmp copy).
write_member root "$rid" "$rsize" "$rhash"

# 3. Write OpenWrt 6.18 DTB if target bank still holds stock/old DTB.
if [ "$need_dtb" = 1 ]; then
	echo "Writing OpenWrt 6.18 DTB -> /dev/mtd$dt..."
	mtd -q write "$work/dtb" "/dev/mtd$dt" || die "Failed to write DTB to /dev/mtd$dt"
	verify_mtd dtb "$dt" "$block" "$dhash"
fi

# 4. Write slot-bound kernel last.
write_member "kernel$target" "$kid" "$ksize" "$khash"

# 5. Stage configuration for 79_saturn_overlay before switching U-Boot env.
stage_config

# 6. Switch U-Boot boot slot (both redundant env copies) if --activate.
if [ "$activate" = 1 ]; then
	select_boot_slot
	echo "SUCCESS: Slot $target ($fstype) verified and selected in both U-Boot env copies."
	echo "Run 'reboot' to boot the new firmware."
	echo "Rollback to slot $active ($prev_fs) via U-Boot UART if needed:"
	echo "  setenv bootcmd 'run setparts process$prev_part setbootargs setdtbargs b'"
	echo "  setenv more_args 'root=/dev/mtdblock$prev_rid rootfstype=$prev_fs'"
	echo "  saveenv; reset"
else
	echo "SUCCESS: Slot $target ($fstype) written and verified. U-Boot env unchanged."
	echo "Test boot slot $target once via U-Boot UART (without saveenv):"
	echo "  setenv more_args 'root=/dev/mtdblock$rid rootfstype=$fstype'"
	echo "  run setparts process$part setbootargs setdtbargs b"
	echo "Or switch persistently:"
	echo "  setenv bootcmd 'run setparts process$part setbootargs setdtbargs b'"
	echo "  setenv more_args 'root=/dev/mtdblock$rid rootfstype=$fstype'"
	echo "  saveenv; reset"
fi
