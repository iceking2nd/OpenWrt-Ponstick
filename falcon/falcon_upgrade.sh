#!/bin/sh
# falcon_upgrade.sh (v3, 2026-11-11) — the first upgrade of a Falcon GPON stick to our firmware: the Huawei MA5671A, the
# Nokia / Alcatel-Lucent G-010S-P and the Nokia G-010S-A. Run it ON the stick, as root, from the firmware it runs now (stock,
# a 19.07 mod, an older Peter-Pon):
#
#     sh /tmp/falcon_upgrade.sh                         prepare: max_kernel_size for our kernel; a G-010S-A on its stock
#                                                       flash map also moves to the SPS map (copy /tmp/falcon_backup off,
#                                                       then reboot)
#     sh /tmp/falcon_upgrade.sh --flash /tmp/<our>-erofs-sysupgrade.bin
#                                                       writes the slot not running, verifies it, then makes U-Boot start
#                                                       it; reboot
#
# WHY (user, 2026-11-11: "改成三个通用的脚本，因为升级前需要处理max_kernel_size"): U-Boot copies only ${max_kernel_size}
# bytes of a slot before bootm. A stock 180000 is shorter than our kernel (2,031,616 B), so our firmware written by any
# sysupgrade fails bootm's CRC and does not start; a whole-slot 740000 makes U-Boot copy 7.25 MiB at every boot. Every model
# needs it set before the first write of our firmware; our own sysupgrade keeps it right from then on (platform.sh check 6).
# WHY the G-010S-A's map (user, 2026-11-10): its stock map, which U-Boot passes on the kernel command line from its env,
#     uboot 256k · uboot_env 512k · image0 6144k · image1 6144k (kernel1_offs 0x6C0000) · configfs 1024k · logfs 2112k ·
#     ri 64k · sfp 64k · ribackup 64k
# leaves a 6144 KiB slot; the SPS map the MA5671A and the G-010S-P ship with
#     uboot 256k · uboot_env 512k · image0 7424k · image1 8192k (kernel1_offs 0x800000)
# gives 7424 / 8192 KiB. It lives in the env only: addmtdparts0 / addmtdparts1, kernel1_offs, image1_addr.
# WHY --flash (user, 2026-11-11: "脚本自己写入"; DATA: a user's serial log, 2026-11-11): the 19.07 mod's web sysupgrade
# sets the next slot BEFORE it writes it (its lib/upgrade/common.sh), and on a stick without fibre its onu driver reboots it
# ("[onu] Reboot forced due GTC stuck in O1") — mid-erase in that log, so U-Boot started an empty slot at every boot
# ("Wrong Image Format"). --flash writes first, verifies, and switches last.
#
# THE BOARD: U-Boot's `ver` — 2015.04 is the G-010S-A's (CIG), any other the SPS board of the MA5671A and the G-010S-P
# (gpon_board.sh's rule, without its board_vendor override: what matters here is the U-Boot that reads the env).
#
# PREPARE (no option)
#   SPS board, and a G-010S-A that already runs the SPS map: max_kernel_size only (mks_plan, platform.sh check 6's rule:
#   raised for our kernel, a whole-slot value lowered). No reboot needed. Either slot may run.
#   G-010S-A on its stock map, only from slot 0 (0xC0000 — its offset is the same in both maps; slot 1 moves):
#     1. saves ri / sfp / ribackup (this unit's RI and A2h page: the SPS image1 covers them, and the first write into it
#        overwrites them) to /tmp/falcon_backup;
#     2. makes U-Boot start slot 0 whatever the env held (committed_image 0, next_active 0, image0_is_valid 1,
#        image1_is_valid 0, a bootcmd that boots slot 1 directly becomes `run flash_flash`) and sets max_kernel_size;
#     3. erases the stock image1 (it is not running; it becomes the tail of the SPS image0 and the head of the SPS image1);
#     4. writes slot 1's map (kernel1_offs, image1_addr, addmtdparts1), then slot 0's (addmtdparts0) LAST.
#   Every env write is one fw_setenv, read back. Every prefix of them boots slot 0 — on the stock map, or on the SPS map,
#   where the running firmware's partition simply grows by the erased 1280 KiB. It does NOT reboot: copy the backup off
#   first. After the reboot /proc/mtd shows linux 00740000 and image1 00800000.
#
# --flash IMAGE, every board on the SPS map, from either slot: the target is the slot not running (image1 8192k from slot 0,
# image0 7424k from slot 1).
#   1. checks the image: a uImage first, our OpenWrt metadata (supported_devices lantiq,falcon-sfp), which it does not write
#      (sysupgrade's fwtool -t does the same), and that it fits the target with room for the settings (5 erase blocks);
#   2. a G-010S-A writing image1: saves ri / sfp / ribackup again, from image1's tail, when /tmp/falcon_backup has none (it is
#      lost at the reboot), and then STOPS: copy it off and run the same command again;
#   3. stops what reboots the old firmware on its own: its monitor daemon (O5 reboot-try, FIFO overflow, optic restore) and
#      the onu driver's GTC watchdog (onu gtc_watchdog_set 0). Best effort: an interruption leaves the running slot as it was;
#   4. writes the target (mtd -e: the whole slot erased first) and reads it back (md5 of the written bytes);
#   5. only then: max_kernel_size (if the new kernel needs it), imageN_is_valid 1, committed_image N, and on a G-010S-A
#      next_active N — the switch platform.sh's falcon_activate makes. Its partial states boot one verified slot or the other.
# If the new slot does not boot, U-Boot (serial) starts the old one again: setenv committed_image <old>; [G-010S-A: setenv
# next_active <old>;] saveenv; reset
# From our firmware on, its own web sysupgrade does all of this (it writes the other slot, then switches).
#
# USAGE   sh falcon_upgrade.sh [--dry-run]  ·  sh falcon_upgrade.sh --flash IMAGE [--dry-run]
# EXIT    0 done (or already done, or the backup to copy off) · 1 a write failed (the message says the state) ·
#         2 refused, nothing written · 3 usage
# SHELL NOTE: old busybox ash under `set -e` (install.sh's rule): no function or loop body ends in a `[ … ] && …` list.

set -eu
PATH=/usr/sbin:/usr/bin:/sbin:/bin:/opt/lantiq/bin:$PATH
export PATH

ME=falcon_upgrade
BACKUP=/tmp/falcon_backup
NOKIA_MP0='setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),6144k(linux),6144k(image1),1024k(configfs),2112k(logfs),64k(ri),64k(sfp),64k(ribackup)'
NOKIA_MP1='setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),6144k(image0),6144k(linux),1024k(configfs),2112k(logfs),64k(ri),64k(sfp),64k(ribackup)'
SPS_MP0='setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)'
SPS_MP1='setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)'
# our kernel's uImage is ~2,228,224 B (Linux 6.18.68): prepare sizes max_kernel_size for it (--flash reads the image's)
OUR_KERNEL=2228224
# ri / sfp / ribackup in the SPS image1: the stock 0xFD0000 / 0xFE0000 / 0xFF0000, less image1's 0x800000, in 64 KiB blocks
TAIL_BLOCK=125

say() { echo "[$ME] $*"; }
die() { echo "[$ME] ERROR: $2" >&2; exit "$1"; }

DRY=0
IMG=""
while [ $# -gt 0 ]; do
	case "$1" in
		--dry-run|-n) DRY=1 ;;
		--flash)
			[ $# -gt 1 ] || die 3 "--flash needs the image: --flash /tmp/<our>-erofs-sysupgrade.bin"
			shift
			IMG=$1
			;;
		-h|--help) sed -n '2,12p' "$0"; exit 0 ;;
		*) die 3 "unknown argument $1 (only --dry-run and --flash IMAGE)" ;;
	esac
	shift
done

for t in fw_printenv fw_setenv mtd dd md5sum sed cut hexdump head tail wc tr; do
	command -v "$t" >/dev/null 2>&1 || die 2 "required tool '$t' not found on this firmware — refusing"
done
[ "$(printf ab | head -c 1 2>/dev/null)" = a ] || die 2 "this firmware's head has no -c — refusing"
if command -v id >/dev/null 2>&1; then [ "$(id -u)" = 0 ] || die 2 "must run as root"; fi
getenv() { fw_printenv "$1" 2>/dev/null | sed -n "s/^$1=//p"; }
mtd_dev() { sed -n "s/^\(mtd[0-9]*\): [0-9a-fA-F]* [0-9a-fA-F]* \"$1\"\$/\1/p" /proc/mtd; }
mtd_size() { sed -n "s/^mtd[0-9]*: \([0-9a-fA-F]*\) [0-9a-fA-F]* \"$1\"\$/\1/p" /proc/mtd; }
setenv_rb() { # name value — one variable, read back
	fw_setenv "$1" "$2" || die 1 "fw_setenv $1 failed — $3"
	[ "$(getenv "$1")" = "$2" ] || die 1 "fw_setenv $1 did not take (read back '$(getenv "$1")') — $3"
	say "  $1 = $2"
}
# the first 16 bytes of $1 as hex; a uImage header's ih_size is its last 8 digits
head16() { hexdump -v -n 16 -e '1/1 "%02x"' "$1" 2>/dev/null || true; }

# the env copies our tools write must be the ones U-Boot reads (install.sh v4.1's check)
check_fw_env_config() {
	local envdev n offs d o s rest
	envdev=/dev/$(mtd_dev uboot_env)
	[ -r /etc/fw_env.config ] || die 2 "no /etc/fw_env.config — the env layout cannot be checked; refusing"
	n=0; offs=""
	while read -r d o s rest; do
		case "$d" in ""|'#'*) continue ;; esac
		n=$((n + 1))
		[ "$d" = "$envdev" ] || die 2 "/etc/fw_env.config names $d, not $envdev (uboot_env) — refusing"
		[ "$((s))" = $((0x10000)) ] || die 2 "/etc/fw_env.config: env size $s, expected 0x10000 — refusing"
		offs="$offs $((o))"
	done < /etc/fw_env.config
	case "$n:$offs" in "2: 0 $((0x40000))"|"2: $((0x40000)) 0") ;; *) die 2 "/etc/fw_env.config holds $n env cop(ies) at$offs, expected 0x0 and 0x40000 — refusing" ;; esac
}

# mks_plan NEW_KERNEL — max_kernel_size: how much of a slot U-Boot copies before bootm (hex, with or without 0x).
# platform.sh check 6's rule, so our first upgrade keeps the value: need = the larger of the kernel to be written and the
# running slot's (the way back); a value in [need, need + 25 %] stays, any other becomes need + 10 %, up to 64 KiB.
# Without the running slot's uImage header it is only raised. Sets MKS_SET (empty: kept) and MKS_PLAN.
mks_plan() {
	local cur mks need lower hdr k0 want slow
	cur=$(getenv max_kernel_size)
	mks=${cur#0[xX]}
	case "$mks" in ""|*[!0-9a-fA-F]*) mks=0 ;; esac
	mks=$((0x$mks))
	need=$1
	lower=0
	hdr=$(head16 "/dev/$(mtd_dev linux)")
	case "$hdr" in
	27051956????????????????????????)
		k0=$((64 + 0x${hdr#????????????????????????}))
		if [ "$k0" -gt "$need" ]; then need=$k0; fi
		lower=1
		;;
	esac
	want=$(( (need + need / 10 + 0xffff) / 0x10000 * 0x10000 ))
	slow=$(( (need + need / 4 + 0xffff) / 0x10000 * 0x10000 ))
	MKS_SET=""
	if [ "$mks" -lt "$need" ]; then MKS_SET=$(printf %x "$want"); fi
	if [ "$lower" = 1 ] && [ "$mks" -gt "$slow" ]; then MKS_SET=$(printf %x "$want"); fi
	if [ -n "$MKS_SET" ]; then
		MKS_PLAN="max_kernel_size ${cur:-<unset>} -> $MKS_SET (the larger kernel is $need B; U-Boot copies kernel + 10 %)"
	else
		MKS_PLAN="max_kernel_size $cur kept (fits the larger kernel, $need B)"
	fi
}

# ================================================================ the stick
VER=$(getenv ver)
case "$VER" in
	*2015.04*) BOARD=cig; MODEL="Nokia G-010S-A" ;;
	"") die 2 "the env has no 'ver' (U-Boot's version) — the board cannot be told; refusing" ;;
	*) BOARD=sps; MODEL="Huawei MA5671A / Nokia G-010S-P" ;;
esac
MP0=$(getenv addmtdparts0); MP1=$(getenv addmtdparts1); K1=$(getenv kernel1_offs)
MP=""; for w in $(cat /proc/cmdline); do case "$w" in mtdparts=*) MP=${w#mtdparts=} ;; esac; done
BOOTCMD=$(getenv bootcmd | sed 's/  */ /g; s/^ //; s/[ ;]*$//')
for v in boot_image0 boot_image1 flash_flash; do
	[ -n "$(getenv "$v")" ] || die 2 "the env has no $v — not the boot chain this script knows; refusing"
done
for v in bootlimit altbootcmd upgrade_available bootcount; do
	[ -z "$(getenv "$v")" ] || die 2 "U-Boot has '$v' (a boot counter this script does not know) — refusing"
done
SPS_ENV=0
if [ "$MP0" = "$SPS_MP0" ] && [ "$MP1" = "$SPS_MP1" ] && [ "$K1" = 0x800000 ]; then SPS_ENV=1; fi
case "$(getenv kernel0_offs)" in 0xC0000|0xc0000) ;; *) die 2 "kernel0_offs is '$(getenv kernel0_offs)', not 0xC0000 — refusing" ;; esac

# the running slot on the SPS map, as U-Boot told the kernel: RUN, the target TGT (the other slot) and its size
RUN=""
case "$MP" in
	*"7424k(linux),8192k(image1)"*) RUN=0; TGT=image1; TSIZE=$((0x800000)) ;;
	*"7424k(image0),8192k(linux)"*) RUN=1; TGT=image0; TSIZE=$((0x740000)) ;;
esac
# sps_running — the env and the kernel both on the SPS map, /proc/mtd as it says; else refuses with what is missing
sps_running() {
	if [ "$SPS_ENV" != 1 ]; then
		if [ "$BOARD" = cig ] && [ "$MP0" = "$NOKIA_MP0" ]; then die 2 "the env holds the G-010S-A's stock map: run sh $0 first, copy the backup off, reboot, then --flash"; fi
		die 2 "the env holds no SPS flash map (fw_printenv addmtdparts0: '$MP0') — not a layout this script knows; refusing"
	fi
	if [ -z "$RUN" ]; then
		case "$MP" in
			*"6144k(linux),6144k(image1)"*) die 2 "the env holds the SPS map, the running kernel not yet: reboot, then run this again" ;;
			*) die 2 "the kernel command line carries no SPS mtdparts= (a RAM boot?) — refusing" ;;
		esac
	fi
	if [ "$RUN" = 0 ]; then EXP="linux:00740000 image1:00800000"; else EXP="image0:00740000 linux:00800000"; fi
	for p in uboot:00040000 uboot_env:00080000 $EXP; do
		[ "$(mtd_size "${p%%:*}")" = "${p#*:}" ] || die 2 "/proc/mtd: \"${p%%:*}\" is '$(mtd_size "${p%%:*}")', expected ${p#*:} — refusing"
	done
}

# ================================================================ --flash IMAGE
if [ -n "$IMG" ]; then
	sps_running
	TDEV=/dev/$(mtd_dev "$TGT")
	N=${TGT#image}
	O=$RUN
	if grep -q "^/dev/mtdblock${TDEV#/dev/mtd} " /proc/mounts; then die 2 "$TGT ($TDEV) is mounted — refusing"; fi
	case "$BOOTCMD" in
		"run flash_flash"|"run boot_image$O") ;;
		*) die 2 "bootcmd is '$BOOTCMD', not 'run flash_flash' (select_image picks the slot) — refusing; restore it: fw_setenv bootcmd 'run flash_flash'" ;;
	esac
	check_fw_env_config

	# ------------------------------------------------------------ the image
	[ -f "$IMG" ] && [ -r "$IMG" ] || die 2 "no readable image at $IMG"
	SIZE=$(($(wc -c < "$IMG")))
	H=$(head16 "$IMG")
	case "$H" in 27051956????????????????????????) ;; *) die 2 "$IMG does not start with a uImage — not our ...-erofs-sysupgrade.bin" ;; esac
	KSPAN=$((64 + 0x${H#????????????????????????}))
	# fwtool trailers from the end: 16 bytes (magic FWx0, crc32, type, pad, size of the chunk with its trailer)
	LEN=$SIZE; META=""; i=0
	while [ "$i" -lt 4 ] && [ "$LEN" -gt 16 ]; do
		T=$(hexdump -v -s $((LEN - 16)) -n 16 -e '1/1 "%02x"' "$IMG")
		case "$T" in 46577830????????????????????????) ;; *) break ;; esac
		TS=$((0x${T#????????????????????????}))
		[ "$TS" -gt 16 ] && [ "$TS" -le "$LEN" ] || die 2 "$IMG: a broken fwtool trailer (chunk size $TS) — refusing"
		TT=${T#????????????????}; TT=${TT%??????????????}
		if [ "$TT" = 01 ]; then META=$(head -c $((LEN - 16)) "$IMG" | tail -c $((TS - 16)) | tr -d '\000'); fi
		LEN=$((LEN - TS))
		i=$((i + 1))
	done
	case "$META" in
		*'"lantiq,falcon-sfp"'*) ;;
		"") die 2 "$IMG carries no OpenWrt metadata — not our ...-erofs-sysupgrade.bin" ;;
		*) die 2 "$IMG is not built for lantiq,falcon-sfp (its metadata: $(echo "$META" | sed -n 's/.*"supported_devices":\[\([^]]*\)\].*/\1/p'))" ;;
	esac
	[ "$LEN" -gt "$KSPAN" ] || die 2 "$IMG: the kernel ($KSPAN B) leaves no root file system — refusing"
	# the settings partition after the image needs 5 erase blocks (JFFS2's minimum; platform.sh's check)
	[ $((LEN + 5 * 0x10000)) -le "$TSIZE" ] || die 2 "$IMG: $LEN B leaves no room for the settings in $TGT ($((TSIZE / 1024)) KiB) — refusing"
	NAME=$(dd if="$IMG" bs=32 skip=1 count=1 2>/dev/null | tr -d '\000')
	SUM=$(head -c "$LEN" "$IMG" | md5sum | cut -d' ' -f1)
	SHA=""
	if command -v sha256sum >/dev/null 2>&1; then SHA=$(sha256sum "$IMG" | cut -d' ' -f1); fi
	mks_plan "$KSPAN"

	say "$MODEL; running slot $O on the SPS map; $VER"
	say "env now: bootcmd='$BOOTCMD' committed_image=$(getenv committed_image) next_active=$(getenv next_active) image0_is_valid=$(getenv image0_is_valid) image1_is_valid=$(getenv image1_is_valid) max_kernel_size=$(getenv max_kernel_size)"
	say "image: $IMG — '$NAME', kernel $KSPAN B, $LEN B to write (of $SIZE; the metadata stays out)"
	if [ -n "$SHA" ]; then say "  sha256 $SHA — compare it with the build's sha256sums"; fi
	say "will: stop the old firmware's own reboots · write and verify $TGT ($TDEV) · then start slot $N:"
	say "  $MKS_PLAN"
	if [ "$BOARD" = cig ]; then say "  image${N}_is_valid 1 · committed_image $N · next_active $N"; else say "  image${N}_is_valid 1 · committed_image $N"; fi

	# ------------------------------------------------------------ 2. a G-010S-A's ri / sfp / ribackup, before image1 covers them
	if [ "$BOARD" = cig ] && [ "$TGT" = image1 ]; then
		if [ ! -s "$BACKUP/ri.bin" ] || [ ! -s "$BACKUP/sfp.bin" ] || [ ! -s "$BACKUP/ribackup.bin" ]; then
			if [ "$DRY" = 1 ]; then say "DRY RUN — nothing written (a run saves ri/sfp/ribackup to $BACKUP first and stops)"; exit 0; fi
			mkdir -p "$BACKUP"
			b=$TAIL_BLOCK
			for p in ri sfp ribackup; do
				dd if="$TDEV" of="$BACKUP/$p.bin" bs=65536 skip=$b count=1 2>/dev/null || die 2 "backup of $p failed — nothing written"
				b=$((b + 1))
			done
			fw_printenv > "$BACKUP/fw_printenv.txt" 2>/dev/null || true
			( cd "$BACKUP" && md5sum ri.bin sfp.bin ribackup.bin > MD5SUMS )
			say "saved $BACKUP (ri.bin sfp.bin ribackup.bin from image1's tail; fw_printenv.txt holds your GPON serial/password — keep it private)"
			say "NOTHING WRITTEN YET. Copy it off (scp -O 'root@<stick-ip>:$BACKUP/*' .) — or skip this if you kept the first run's copy —"
			say "then run the same command again: sh $0 --flash $IMG"
			exit 0
		fi
	fi
	if [ "$DRY" = 1 ]; then say "DRY RUN — nothing written"; exit 0; fi

	# ------------------------------------------------------------ 3. what reboots the old firmware on its own
	for s in monitor monitomcid; do
		if [ -x "/etc/init.d/$s" ]; then
			/etc/init.d/$s stop >/dev/null 2>&1 || true
			say "stopped /etc/init.d/$s"
		fi
	done
	if command -v onu >/dev/null 2>&1 && onu gtc_watchdog_set 0 >/dev/null 2>&1; then
		say "onu: GTC watchdog off (a stick without fibre would reboot itself in O1)"
	else
		say "WARNING: could not turn the onu GTC watchdog off; if the stick reboots during the write, slot $O still starts: run this again"
	fi

	# ------------------------------------------------------------ 4. write, read back
	STATE="nothing in the env changed: slot $O still starts; run this again"
	say "writing $TGT ($TDEV): erasing all $((TSIZE / 1024))k, then $LEN B — about a minute ..."
	head -c "$LEN" "$IMG" | mtd -e "$TGT" write - "$TGT" || die 1 "mtd write $TGT failed — $STATE"
	GOT=$(head -c "$LEN" "$TDEV" | md5sum | cut -d' ' -f1)
	[ "$GOT" = "$SUM" ] || die 1 "$TGT reads back $GOT, not $SUM — $STATE"
	say "$TGT verified (md5 $SUM)"

	# ------------------------------------------------------------ 5. start the new slot
	# max_kernel_size first: it already covers the running slot's kernel. Then imageN_is_valid, then committed_image (and on
	# a G-010S-A next_active after it: committed N with next_active O boots slot O once more and select_image moves both to
	# N); every state boots a verified slot.
	STATE="$TGT is written and verified; U-Boot may start either slot. Run this again to finish"
	if [ -n "$MKS_SET" ]; then setenv_rb max_kernel_size "$MKS_SET" "$STATE"; fi
	if [ "$BOOTCMD" = "run boot_image$O" ]; then setenv_rb bootcmd 'run flash_flash' "$STATE"; fi
	setenv_rb "image${N}_is_valid" 1 "$STATE"
	setenv_rb committed_image "$N" "$STATE"
	BACK="setenv committed_image $O; saveenv; reset"
	if [ "$BOARD" = cig ]; then
		setenv_rb next_active "$N" "$STATE"
		BACK="setenv committed_image $O; setenv next_active $O; saveenv; reset"
	fi
	if [ "$N" = 1 ]; then NOW="image0 00740000, linux 00800000"; else NOW="linux 00740000, image1 00800000"; fi

	cat <<EOF
[$ME] ==================================================================
[$ME] DONE: $TGT holds our firmware, verified; U-Boot starts it at the next boot.
[$ME]   1. reboot
[$ME]   2. our firmware runs from slot $N (/proc/mtd: $NOW); slot $O keeps the old one
[$ME]   3. later upgrades: our own web page (it writes the other slot, then switches)
[$ME] If slot $N does not boot, in U-Boot (serial):
[$ME]   $BACK
[$ME] ==================================================================
EOF
	exit 0
fi

# ================================================================ PREPARE
# ---------------------------------------------------------------- on the SPS map: max_kernel_size only
if [ "$BOARD" = sps ] || [ "$SPS_ENV" = 1 ]; then
	sps_running
	check_fw_env_config
	mks_plan "$OUR_KERNEL"
	say "$MODEL; running slot $RUN on the SPS map; $VER"
	say "env now: bootcmd='$BOOTCMD' committed_image=$(getenv committed_image) image0_is_valid=$(getenv image0_is_valid) image1_is_valid=$(getenv image1_is_valid) max_kernel_size=$(getenv max_kernel_size)"
	say "  $MKS_PLAN"
	if [ "$DRY" = 1 ]; then say "DRY RUN — nothing written"; exit 0; fi
	if [ -n "$MKS_SET" ]; then setenv_rb max_kernel_size "$MKS_SET" "nothing else changed; the stick boots as before"; fi
	cat <<EOF
[$ME] ==================================================================
[$ME] DONE: U-Boot reads enough of a slot for our kernel. No reboot needed.
[$ME]   next: copy our ...-erofs-sysupgrade.bin to /tmp and write it into $TGT:
[$ME]        sh $0 --flash /tmp/<our>-erofs-sysupgrade.bin
[$ME]      (not the old firmware's web upgrade: it switches to the other slot before it writes it)
[$ME] ==================================================================
EOF
	exit 0
fi

# ---------------------------------------------------------------- a G-010S-A on its stock map, every variable of it
# (slot 1's variables may already hold the SPS values: a run interrupted in step 4 is run again; addmtdparts0 goes last)
[ "$MP0" = "$NOKIA_MP0" ] || die 2 "addmtdparts0 is neither the stock G-010S-A map nor the SPS one — refusing (fw_printenv addmtdparts0: '$MP0')"
[ "$MP1" = "$NOKIA_MP1" ] || [ "$MP1" = "$SPS_MP1" ] || die 2 "addmtdparts1 is not the stock G-010S-A map — refusing (fw_printenv addmtdparts1: '$MP1')"
case "$K1" in 0x6C0000|0x6c0000|0x800000) ;; *) die 2 "kernel1_offs is '$K1', not the stock 0x6C0000 — refusing" ;; esac

# the running slot, as U-Boot told the kernel: slot 0 is the one whose offset both maps share
case "$MP" in
	*"6144k(linux),6144k(image1)"*) ;;
	*"6144k(image0),6144k(linux)"*) die 2 "this firmware runs from slot 1 (0x6C0000), which the SPS map moves. Start slot 0 first: fw_setenv committed_image 0 ; fw_setenv next_active 0 ; reboot — then run this again (slot 0 must hold a firmware that boots)" ;;
	*) die 2 "the kernel command line carries no stock G-010S-A mtdparts= (a RAM boot?) — refusing" ;;
esac
for p in uboot:00040000 uboot_env:00080000 linux:00600000 image1:00600000 ri:00010000 sfp:00010000 ribackup:00010000; do
	[ "$(mtd_size "${p%%:*}")" = "${p#*:}" ] || die 2 "/proc/mtd: \"${p%%:*}\" is '$(mtd_size "${p%%:*}")', expected ${p#*:} — refusing"
done
IMG1=/dev/$(mtd_dev image1)
if grep -q "^/dev/mtdblock${IMG1#/dev/mtd} " /proc/mounts; then die 2 "image1 ($IMG1) is mounted — refusing"; fi
check_fw_env_config

# ---------------------------------------------------------------- the plan
mks_plan "$OUR_KERNEL"
say "$MODEL; running slot 0 (0xC0000) on the stock map; $VER"
say "env now: bootcmd='$BOOTCMD' committed_image=$(getenv committed_image) next_active=$(getenv next_active) image0_is_valid=$(getenv image0_is_valid) image1_is_valid=$(getenv image1_is_valid) max_kernel_size=$(getenv max_kernel_size)"
say "will: back up ri/sfp/ribackup to $BACKUP · start slot 0 for good · erase the stock image1 ($IMG1) · move to the SPS map:"
say "  image0 0xC0000 7424k · image1 0x800000 8192k (configfs, logfs, ri, sfp, ribackup leave the map)"
say "  $MKS_PLAN"
if [ "$DRY" = 1 ]; then say "DRY RUN — nothing written"; exit 0; fi

# ---------------------------------------------------------------- 1. backup
mkdir -p "$BACKUP"
for p in ri sfp ribackup; do
	dd if="/dev/$(mtd_dev $p)" of="$BACKUP/$p.bin" bs=65536 2>/dev/null || die 2 "backup of $p failed — nothing written"
done
fw_printenv > "$BACKUP/fw_printenv.txt" 2>/dev/null || true
( cd "$BACKUP" && md5sum ri.bin sfp.bin ribackup.bin > MD5SUMS )
say "saved $BACKUP (ri.bin sfp.bin ribackup.bin; fw_printenv.txt holds your GPON serial/password — keep it private)"

# ---------------------------------------------------------------- 2. start slot 0 for good
STATE="nothing that changes the boot is written yet; the stick boots as before"
case "$BOOTCMD" in "run boot_image1") setenv_rb bootcmd 'run flash_flash' "$STATE" ;; esac
setenv_rb image0_is_valid 1 "$STATE"
setenv_rb committed_image 0 "$STATE"
setenv_rb next_active 0 "$STATE"
setenv_rb image1_is_valid 0 "$STATE"
if [ -n "$MKS_SET" ]; then setenv_rb max_kernel_size "$MKS_SET" "$STATE"; fi

# ---------------------------------------------------------------- 3. erase the stock image1
STATE="the stick still boots slot 0 on the stock map; run this script again"
say "erasing $IMG1 (the stock image1, 6144k)..."
mtd erase image1 >/dev/null 2>&1 || die 1 "mtd erase image1 failed — $STATE"

# ---------------------------------------------------------------- 4. the SPS map: slot 1 first, slot 0 last
setenv_rb kernel1_offs 0x800000 "$STATE"
setenv_rb image1_addr 0xB0800000 "$STATE"
setenv_rb addmtdparts1 "$SPS_MP1" "$STATE"
setenv_rb addmtdparts0 "$SPS_MP0" "the stick still boots slot 0 on the stock map; run this script again"

cat <<EOF
[$ME] ==================================================================
[$ME] DONE: the env holds the SPS map; slot 0 starts. Nothing rebooted yet.
[$ME]   1. copy the backup off now (/tmp is lost at the reboot):  scp -O 'root@<stick-ip>:$BACKUP/*' .
[$ME]   2. reboot
[$ME]   3. check: grep -E 'linux|image1' /proc/mtd   ->  linux 00740000, image1 00800000
[$ME]   4. copy our ...-erofs-sysupgrade.bin to /tmp and write it:
[$ME]        sh $0 --flash /tmp/<our>-erofs-sysupgrade.bin
[$ME]      NOT the old firmware's web upgrade: it switches to slot 1 before it writes it
[$ME] ==================================================================
EOF
