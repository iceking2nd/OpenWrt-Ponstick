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
dtb_raw_size=9032
dtb_raw_sha256=afe46fdb950364b44b661ac163a688dd5f367d8ac96fccb34bb00d4ddabaaf08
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
		head -c "$bs"
		i=$((i + 1))
		done_b=$((i * bs))
		show_pct "$label" "$done_b" "$total"
	done
	if [ "$rem" -gt 0 ]; then
		head -c "$rem"
		show_pct "$label" "$total" "$total"
	fi
	printf "\n" >&2
}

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
		dd if=/dev/zero bs=$((block - dtb_raw_size)) count=1 >>"$work/dtb" 2>/dev/null ||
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
	local cmd args pass cur prefix=
	cur=$(env_get bootcmd 2>/dev/null) || true
	case "$cur" in
		'run uboot2 || '*) prefix='run uboot2 || ' ;;
	esac
	cmd="${prefix}run setparts process$part setbootargs setdtbargs b"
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
	[ "$(pipe_progress "Verifying mtd$id ($label)" "$size" "$block" <"/dev/mtd${id}ro" | hash_stdin)" = "$digest" ] ||
		die "Read-back SHA-256 FAILED on mtd$id ($label)! Do NOT boot slot $target."
	echo "Verified mtd$id ($label, $count blocks)"
}

write_member() {
	local mem=$1 id=$2 size=$3 digest=$4
	echo "Writing $mem -> /dev/mtd$id ($((size / 1024)) KiB)..."
	member "$mem" | pipe_progress "Writing mtd$id ($mem)" "$size" "$block" | mtd -q write - "/dev/mtd$id" ||
		die "mtd write failed on /dev/mtd$id ($mem)"
	verify_mtd "$mem" "$id" "$size" "$digest"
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
	pipe_progress "Writing mtd$dt (DTB)" "$block" 16384 <"$work/dtb" |
		mtd -q write - "/dev/mtd$dt" || die "Failed to write DTB to /dev/mtd$dt"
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
