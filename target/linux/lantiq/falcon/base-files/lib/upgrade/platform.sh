#
# lantiq/falcon sysupgrade support.
#
# #FLASHABLE-D2 (2026-09-03). WHAT WAS WRONG BEFORE, in two lines of upstream
# boilerplate:
#
#   PART_NAME=firmware            <- no partition of that name exists on this
#                                    board, in either slot, under any parser
#   platform_check_image() { return 0; }
#
# CONSEQUENCE OF THE FIRST: default_do_upgrade() (package/base-files/files/lib/
# upgrade/common.sh) does
#       get_image "$1" "$2" | mtd $MTD_ARGS write - "${PART_NAME:-image}"
# and mtd_open() (package/system/mtd/src/mtd.c) looks the name up in /proc/mtd,
# then FALLS BACK to open(mtd, flags) -- i.e. open("firmware") in the CWD. That
# fails, mtd_check_open() prints "Could not open mtd device: firmware", mtd
# exit(1)s, and default_do_upgrade's `[ $? -ne 0 ] && exit 1` aborts the upgrade
# AFTER sysupgrade has already torn userspace down. Nothing is written -- the
# unit just needs a reboot -- but no flash was ever possible.
#
# CONSEQUENCE OF THE SECOND: this board's mtd1 holds the ONLY copy of the unit's
# goi_config laser calibration, and `return 0` accepted ANY file as firmware.
#
# ⛔ PART_NAME MUST EQUAL THE NAME THE RUNNING KERNEL GIVES THE SLOT WE BOOTED.
# It is "linux", and since 2026-09-15 (W320) that is right on BOTH slots rather
# than only on one.
#
# U-Boot names the slots per boot from ${committed_image} and passes the table on
# the kernel command line:
#   committed_image=0  ...,7424k(linux),8192k(image1)     <- booting 0xC0000
#   committed_image=1  ...,7424k(image0),8192k(linux)     <- booting 0x800000
# i.e. the partition called "linux" is ALWAYS the one being booted. That cmdline
# used to be discarded by our kernel (cmdlinepart matches <mtd_id> against
# master->name, which spi-nor set to "spi0.0"), so the names came from the DTS
# instead and "linux" was permanently pinned to 0xC0000 -- correct only when
# committed_image=0. patches-6.12/902-mtd-spi-nor-name-from-device-tree.patch plus
# `linux,mtd-name = "sflash"` in falcon_sflash-16m.dtsi restore stock's behaviour:
# cmdlinepart wins, and CONFIG_MTD_SPLIT_FIRMWARE_NAME="linux"
# (falcon/config-6.12) then splits whichever slot is actually running.
#
# ⚠ CONSEQUENCE, AND IT IS A REAL CHANGE: sysupgrade now writes THE SLOT YOU
# BOOTED FROM. Before W320, a unit booted from image1 would have had sysupgrade
# write image0 -- the slot it was not running. The new behaviour is the ordinary
# OpenWrt one and the safer of the two, but do not carry the old mental model.
# For writing the OTHER slot (the "flash from stock, activate later" flow), use
# `mtd` directly -- port_scoping/FLASHING_PROCEDURE.md Path B.
#
# ⚠ The DTS fixed-partitions table is the map only when the boot loader passes no mtdparts=; the bench's RAM boots DO pass
# one (the spare's addmtdparts1, naming image1 "linux"). That is why check 0 (falcon_booted_slot) proves the running root
# lives inside $PART_NAME and refuses a RAM boot, instead of trusting the name. Change the DTS labels and this value together.
#
# ⚠ WHAT THIS FILE DELIBERATELY DOES NOT DO: it does not touch the U-Boot
# environment. Two env facts govern a flashed boot on this board and both are
# operator decisions, not sysupgrade's:
#   * ACTIVATION/REVERT. U-Boot's select_image picks the slot from
#     ${committed_image} and only fails over when ${imageN_is_valid} is 0. On the
#     SPARE (decoded from device_backup/spare/spare_mtd1_uboot_env.bin) that is
#     committed_image=1, image0_is_valid=1, image1_is_valid=1 -- so writing the
#     0xC0000 slot changes NOTHING until an explicit `setenv committed_image 0`,
#     and the revert is `setenv committed_image 1`. Flash and activate are two
#     separate, individually reversible steps in this layout.
#   * ${max_kernel_size}. U-Boot reads only that many bytes of the slot into RAM
#     (kernel0_from_sf = "sf probe 0;sf read ${ram_addr} ${kernel0_offs}
#     ${max_kernel_size}") before bootm, read as U-Boot's simple_strtoul reads it (hex, an optional
#     lowercase 0x: both forms are in the field, W1186). The units' env holds 180000 (the live
#     unit: 1572864, below our uImage), 200000 or 300000 (the spare), and a
#     kernel longer than the value fails bootm's data CRC; every byte above the
#     kernel is read for nothing at every boot (~0.5 s per MiB, BOOT_BASELINE
#     §8). ONE value serves BOTH slots, so "the kernel" is the largest U-Boot may
#     boot: this image's, or the other slot's when ${imageN_is_valid} is 1.
#     THE UPGRADE KEEPS IT AT THAT KERNEL + 10 % (user 2026-10-02, TASKS #534;
#     raising a too-small value is TASKS #497 item 2, user 2026-09-29): the
#     target is (kernel + kernel/10) rounded up to 64 KiB, written when the value
#     is below the kernel (it would not boot) or above (kernel + kernel/4) rounded
#     up to 64 KiB (the slack is one upgrade's growth, so an upgrade whose kernel
#     barely changed writes nothing). Check 6 leaves the target in
#     $FALCON_KSIZE_MARK and platform_do_upgrade writes that ONE variable with the
#     real fw_setenv (since r513; RAMFS_COPY_BIN carries it into stage2) BEFORE it
#     writes the slot, reads it back, and refuses to write the slot if that
#     failed. `sysupgrade -T` only reports it. Nothing else in the env is touched.
#     The LuCI U-Boot page (gpon_uboot.js, config_onu co_uboot.c) flags a value
#     above the same (kernel + kernel/4) bound as "mks_slow".
#
# ONE FIRMWARE SLOT (falcon_one_slot: /proc/mtd names a "linux" and no image0 / image1 — a Zyxel PMG3000-D20B on our
# image, W1305): the upgrade writes that one partition like any one-partition OpenWrt device, settings kept. Nothing here
# assumes a second slot: there is no fallback slot, committed_image and imageN_is_valid are not read, and check 6 runs only
# when the boot command the unit's env holds (bootcmd and every `run` it reaches) reads ${max_kernel_size}; where it does
# not, check 6 says so in one line and writes nothing. The MA5671A (two slots) takes none of these branches.
#

PART_NAME=linux
REQUIRE_IMAGE_METADATA=1
# stage2 runs from a ramfs: platform_do_upgrade's max_kernel_size write needs these (the ipq40xx/ipq806x/bcm4908 idiom)
RAMFS_COPY_BIN='fw_printenv fw_setenv'
RAMFS_COPY_DATA='/etc/fw_env.config /var/lock/fw_printenv.lock'
# Where check 0 leaves the proven booted slot for platform_do_upgrade (stage2 cannot re-derive it; see there).
FALCON_SLOT_MARK=/tmp/.falcon_booted_slot
# Where check 6 leaves the max_kernel_size platform_do_upgrade must write first (hex, in the env's own form: 0x when its value
# has it — W1186), when the env's is outside the bounds.
FALCON_KSIZE_MARK=/tmp/.falcon_max_kernel_size

# Read one U-Boot env var, or print nothing. Never fails the caller. platform_check_image asks for several: it reads the
# environment once, into $falcon_env, with a line break in front of every variable.
falcon_uboot_env_get() {
	local v
	if [ -n "$falcon_env" ]; then
		case "$falcon_env" in *"
$1="*) ;; *) return 0 ;; esac
		v="${falcon_env#*"
$1="}"
		printf '%s\n' "${v%%"
"*}"
		return 0
	fi
	[ -x /usr/sbin/fw_printenv ] || return 0
	[ -r /etc/fw_env.config ] || return 0
	/usr/sbin/fw_printenv -n "$1" 2>/dev/null
}

# True when image $1 is a plain file whose bytes ARE what default_do_upgrade writes: get_image() (lib/upgrade/common.sh)
# inflates only a gzip wrapper (magic 1f8b) and passes anything else through `cat`.
#
# ⏱ WHY THE PLAIN PATH EXISTS (2026-10-07, TASKS #568). Every probe below used to stream the image through get_image and a
# pipe: the size (`get_image | wc -c`, the whole 7.3 MB) and two words ~1.9 MB in (`head -c | tail -c`). Measured on the
# spare (r624, SMP, idle): 1.57 s + 2 x 0.61 s of a 4.2 s platform_check_image, inside a 6.1 s validate_firmware_image —
# and LuCI runs the check twice before flashing under a 20 s browser RPC timeout (rpc.js: L.env.rpctimeout ?? 20), then
# `sysupgrade` runs it again under rpcd's exec timeout. The live unit (r621, one CPU, 11 MB available) took 10-20 s per
# check: its second LuCI attempt hung on "Verifying the uploaded image file.", and its first was SIGKILLed by rpcd mid-
# backup — nothing written, no message (see etc/uci-defaults/97-rpcd-exec-timeout). A plain file is read in place:
# `hexdump -s` seeks (busybox dump.c do_skip fseeks a regular file) and `ls -ln` stats it; busybox has no stat applet and
# its `wc -c <file` still reads every byte (1.35 s, measured).
# platform_check_image asks once and leaves the answer in $falcon_plain.
falcon_image_plain() {
	[ -n "$falcon_plain" ] && [ "$falcon_plain" = "$1" ] && return 0
	[ -f "$1" ] && [ "$(dd if="$1" bs=2 count=1 2>/dev/null | hexdump -v -n 2 -e '1/1 "%02x"')" != 1f8b ]
}

# Byte length of image $1 as default_do_upgrade will pipe it (the inflated length for a gzip wrapper).
falcon_image_size() {
	local img="$1"

	if falcon_image_plain "$img"; then
		set -f
		set -- $(ls -ln "$img" 2>/dev/null)	# mode links uid gid SIZE ...
		set +f
		case "$5" in ""|*[!0-9]*) ;; *) echo "$5"; return ;; esac
	fi
	get_image "$img" | wc -c
}

# Big-endian 32-bit word at byte offset $2 of image $1, as lowercase hex.
#
# 🔴 OVER A PIPE: head -c | tail -c, NOT dd. `dd bs=$off skip=1 count=1` over a
# PIPE skips only as much as one read() returned -- dd counts a partial read as
# a whole block -- so it silently reads the WRONG OFFSET. Measured while writing
# this file: the squashfs probe at offset 2617724 came back 334fec9c instead of
# 68737173 and the check refused a known-good image. head -c/tail -c are
# byte-exact over a stream; both applets are present in this build
# (BUSYBOX_CONFIG_FEATURE_FANCY_HEAD=y, ..._FANCY_TAIL=y), and tail buffers only
# 4 bytes. That path stays for a gzip-wrapped image; a plain file is read at the
# offset with `hexdump -s`, which seeks (falcon_image_plain). Past EOF both
# print nothing, and every caller treats nothing as a refusal.
falcon_image_be32() {
	local img="$1" off="$2"

	if falcon_image_plain "$img"; then
		hexdump -v -s "$off" -n 4 -e '1/1 "%02x"' "$img" 2>/dev/null
		return
	fi
	(get_image "$img" | head -c $((off + 4)) | tail -c 4) 2>/dev/null | \
		hexdump -v -n 4 -e '1/1 "%02x"'
}

# ⛔ THE SLOT SYSUPGRADE WRITES IS THE SLOT THE RUNNING SYSTEM BOOTED FROM — PROVEN, NOT ASSUMED BY NAME (user, 2026-09-24).
# "linux" is the booted slot only when U-Boot booted the kernel FROM FLASH: U-Boot names the slot it boots "linux" in the
# mtdparts= it passes. A RAM boot has no booted slot at all, yet its bootargs still carry an mtdparts= table (the bench's
# ramboot passes the spare's addmtdparts1, which names IMAGE1 "linux" — the STOCK slot), so the name alone would send a RAM
# boot's sysupgrade into whatever the bootargs happened to call "linux". Measured 2026-09-24 on the spare: RAM boot ->
# mtd3 "linux" = 0x800000 (stock2's slot); flash boot of image0 -> mtd2 "linux" = 0xC0000, rootfs at 0x26798b inside it.
# Rule: the root filesystem must be the flash read-only root (/rom mounted from /dev/root: squashfs, or EROFS since the
# W548 trial), and the mtd partition "rootfs" that holds it must lie INSIDE $PART_NAME (absolute offsets from
# /sys/class/mtd/*/offset). Anything else refuses.
# Prints "<offset> <size>" of the booted slot, or nothing (RAM boot / inconsistent map); never fails the caller.
falcon_booted_slot() {
	local d name ro rs po ps
	grep -qsE '^/dev/root /rom (squashfs|erofs) ' /proc/mounts || return 0
	for d in /sys/class/mtd/mtd*; do
		case "${d##*/}" in *ro) continue ;; esac
		[ -r "$d/name" ] && read -r name < "$d/name" || continue
		[ "$name" = rootfs ] && [ -r "$d/offset" ] && [ -r "$d/size" ] && { read -r ro < "$d/offset"; read -r rs < "$d/size"; }
		[ "$name" = "$PART_NAME" ] && [ -r "$d/offset" ] && [ -r "$d/size" ] && { read -r po < "$d/offset"; read -r ps < "$d/size"; }
	done
	case "$ro$rs$po$ps" in ""|*[!0-9]*) return 0 ;; esac
	[ "$ro" -ge "$po" ] && [ $((ro + rs)) -le $((po + ps)) ] || return 0
	echo "$po $ps"
}

# The uImage span (64 + ih_size) of the slot this upgrade does NOT write, when U-Boot may boot it (${imageN_is_valid} = 1)
# and it starts with a uImage; else nothing. Never fails the caller. U-Boot keeps the other slot's name (image0/image1);
# the booted one is "linux". /sys/class/mtd also lists mtdNro twins: skipped.
falcon_other_kernel_span() {
	local d name hdr
	for d in /sys/class/mtd/mtd*; do
		case "${d##*/}" in *ro) continue ;; esac
		[ -r "$d/name" ] && read -r name < "$d/name" || continue
		case "$name" in image0|image1) ;; *) continue ;; esac
		[ "$(falcon_uboot_env_get "${name}_is_valid")" = 1 ] || continue
		hdr="$(hexdump -v -n 16 -e '1/1 "%02x"' "/dev/${d##*/}" 2>/dev/null)"
		case "$hdr" in 27051956????????????????????????) echo $((64 + 0x${hdr#????????????????????????})) ;; esac
		return 0
	done
}

# True when the unit has ONE firmware partition: a "linux" in /proc/mtd and no image0 / image1. Decided by the partitions the
# unit has, never by a board name (the MA5671A keeps its other slot's name on every flash boot: falcon_other_kernel_span).
falcon_one_slot() {
	grep -qs ' "linux"$' /proc/mtd && ! grep -qsE ' "image[01]"$' /proc/mtd
}

# Does the boot command in the U-Boot env read ${$1}? Followed from bootcmd through every `run NAME …` it reaches (a ${…} or
# $… inside a name, as in `run boot_image${c_img}`, matches any variable). 0 = yes · 1 = no (a built-in command such as T&W's
# tw_boot, or a size typed as a number) · 2 = the env cannot be read (no fw_printenv / config, or no valid copy).
falcon_uboot_chain_reads() {
	[ -x /usr/sbin/fw_printenv ] && [ -r /etc/fw_env.config ] || return 2
	case "$(/usr/sbin/fw_printenv 2>&1 >/dev/null)" in *"Bad CRC"*) return 2 ;; esac
	/usr/sbin/fw_printenv 2>/dev/null | awk -v want="$1" '
	{ i = index($0, "="); if (i > 1) { val[substr($0, 1, i - 1)] = substr($0, i + 1); any = 1 } }
	END {
		if (!any) exit 2
		if (!("bootcmd" in val)) exit 1
		q[1] = "bootcmd"; seen["bootcmd"] = 1; h = 1; t = 1
		while (h <= t) {
			s = val[q[h++]]
			if (s ~ ("[$][{]?" want "([^A-Za-z0-9_]|$)")) exit 0
			gsub(/;|&&|[|][|]/, " ; ", s)
			k = split(s, w, /[ \t]+/); r = 0
			for (j = 1; j <= k; j++) {
				if (w[j] == "run") { r = 1; continue }
				if (w[j] == ";" || w[j] == "then" || w[j] == "else" || w[j] == "fi" || w[j] == "do" || w[j] == "done") { r = 0; continue }
				if (!r || w[j] == "") continue
				p = w[j]
				gsub(/[$][{][^}]*[}]|[$][A-Za-z0-9_]+/, "@", p)
				if (p ~ /[^A-Za-z0-9_@]/) continue
				gsub(/@/, ".*", p)
				for (n in val)
					if (!(n in seen) && n ~ ("^" p "$")) { seen[n] = 1; q[++t] = n }
			}
		}
		exit 1
	}'
}

# Human name of a slot by its absolute offset (this board's layout: image0 at 0xC0000, image1 at 0x800000).
falcon_slot_label() {
	case "$1" in 786432) echo image0 ;; 8388608) echo image1 ;; *) echo "offset $1" ;; esac
}

# ---- check 6 of platform_check_image: U-Boot must be willing to copy the whole kernel, and no more than it needs ----
# $1 = this image's uImage span (64 + ih_size). ADVISORY IF UNREADABLE; outside [kernel, (kernel + kernel/4) up to 64 KiB] = the
# upgrade sets (kernel + kernel/10) up to 64 KiB (see the header): the value goes to $FALCON_KSIZE_MARK for platform_do_upgrade.
# Refused (1, forceable) only when the value is too SMALL and fw_setenv cannot write it; too large without fw_setenv is only
# reported. W1186: the value is read as U-Boot 2011.12 reads `sf read`'s size — simple_strtoul(arg, &end, 16) over the whole word:
# an optional "0x" (lowercase x, before a hex digit), then hex digits; anything else makes `sf read` refuse (0X…, 0x, a space),
# and more than 8 significant digits wrap to another number (co_uboot.h cu_uboot_hex). Such a value covers nothing (the slot
# would not boot), so it is replaced like a too-small one. The value written keeps the env's form: 0x when its value has it.
falcon_kernel_read_check() {
	local kernel_span="$1" need other want slow max_kernel_size mks_text mks_pfx="" mks_bad=""
	rm -f "$FALCON_KSIZE_MARK"
	# one firmware slot: the size step only when this unit's own boot command reads the variable (never written otherwise)
	if falcon_one_slot; then
		falcon_uboot_chain_reads max_kernel_size
		if [ $? = 1 ]; then
			v "This module's boot command does not read \${max_kernel_size}: check 6 skipped, the U-Boot environment is not written (the kernel is $kernel_span bytes)."
			return 0
		fi
	fi
	need=$kernel_span
	other="$(falcon_other_kernel_span)"
	[ -n "$other" ] && [ "$other" -gt "$need" ] && need=$other
	want=$(( (need + need / 10 + 0xffff) / 0x10000 * 0x10000 ))
	slow=$(( (need + need / 4 + 0xffff) / 0x10000 * 0x10000 ))
	mks_text="$(falcon_uboot_env_get max_kernel_size)"
	if [ -z "$mks_text" ]; then
		v "WARNING: could not read U-Boot \${max_kernel_size} -- CHECK 6 DID NOT RUN."
		v "U-Boot copies only that many bytes of the slot before bootm; if it is smaller"
		v "than $kernel_span, the flashed image will fail bootm's data CRC and will not boot."
		return 0
	fi
	max_kernel_size="$mks_text"
	case "$max_kernel_size" in 0x[0-9a-fA-F]*) max_kernel_size="${max_kernel_size#0x}"; mks_pfx=0x ;; esac
	while [ "${#max_kernel_size}" -gt 1 ] && [ "${max_kernel_size#0}" != "$max_kernel_size" ]; do max_kernel_size="${max_kernel_size#0}"; done
	case "$max_kernel_size" in
	*[!0-9a-fA-F]*|"") mks_bad=1 ;;
	*) if [ "${#max_kernel_size}" -gt 8 ]; then mks_bad=1; else max_kernel_size=$((0x$max_kernel_size)); fi ;;
	esac
	if [ -n "$mks_bad" ]; then
		max_kernel_size=0
		mks_pfx=""
		v "U-Boot cannot read \${max_kernel_size} = \"$mks_text\" as a size (hex digits, optionally after a lowercase 0x): it covers no kernel."
	fi
	# ram_addr 0x80F00000 + want stays far below VPE1's 0x83F00000 for any kernel that fits a slot (7424k)
	if [ "$need" -gt "$max_kernel_size" ]; then
		if [ ! -x /usr/sbin/fw_setenv ] || [ ! -r /etc/fw_env.config ]; then
			v "U-Boot would not load this kernel: \${max_kernel_size} = $max_kernel_size but the largest uImage is $need bytes,"
			v "and this system cannot write the U-Boot environment (no fw_setenv / fw_env.config) to raise it."
			v "Fix it first, e.g. from U-Boot:  setenv max_kernel_size $(printf %x "$want") ; saveenv  -- then re-run."
			notify_firmware_test_result uboot_max_kernel_size 0
			return 1
		fi
		printf '%s%x\n' "$mks_pfx" "$want" > "$FALCON_KSIZE_MARK"
		v "U-Boot's \${max_kernel_size} = $max_kernel_size is smaller than the largest kernel ($need bytes): the upgrade sets it to"
		v "$mks_pfx$(printf %x "$want") (hex, = $want, kernel + 10 %) in the U-Boot environment before writing the slot, so the new firmware can boot."
	elif [ "$max_kernel_size" -gt "$slow" ]; then
		if [ ! -x /usr/sbin/fw_setenv ] || [ ! -r /etc/fw_env.config ]; then
			v "U-Boot's \${max_kernel_size} = $max_kernel_size reads $((max_kernel_size - need)) bytes past the largest kernel at every boot;"
			v "this system cannot write the U-Boot environment to lower it to $(printf %x "$want") (hex)."
		else
			printf '%s%x\n' "$mks_pfx" "$want" > "$FALCON_KSIZE_MARK"
			v "U-Boot's \${max_kernel_size} = $max_kernel_size reads $((max_kernel_size - need)) bytes past the largest kernel ($need) at every"
			v "boot: the upgrade sets it to $mks_pfx$(printf %x "$want") (hex, = $want, kernel + 10 %) before writing the slot."
		fi
	fi
	notify_firmware_test_result uboot_max_kernel_size 1
	return 0
}

platform_check_image() {
	local part_size file_size magic ih_size rootfs_off rootfs_magic erofs_magic
	local kernel_span falcon_plain= falcon_env=

	[ "$#" -gt 1 ] && return 1
	falcon_image_plain "$1" && falcon_plain="$1"
	[ -x /usr/sbin/fw_printenv ] && [ -r /etc/fw_env.config ] && falcon_env="
$(/usr/sbin/fw_printenv 2>/dev/null)"

	# ---- 0. we must have BOOTED FROM FLASH, and $PART_NAME must be that slot ----
	# 74 (not forceable-by-design intent): a RAM boot has no slot of its own; write a slot from one with `mtd` directly,
	# naming the slot explicitly.
	local booted committed slot set_by set_to
	rm -f "$FALCON_SLOT_MARK"
	booted="$(falcon_booted_slot)"
	if [ -z "$booted" ]; then
		v "Refusing: this system did not boot from a flash slot (no /rom squashfs or erofs from /dev/root inside \"$PART_NAME\")."
		v "sysupgrade writes the slot the running system booted from; a RAM boot has none, and its \"$PART_NAME\""
		v "is only a name in the boot arguments. Flash a slot explicitly with mtd instead (FLASHING_PROCEDURE.md Path B)."
		[ -r /proc/mtd ] && sed 's/^/  /' /proc/mtd >&2
		notify_firmware_test_result booted_from_flash 0
		return 74
	fi
	notify_firmware_test_result booted_from_flash 1
	echo "$booted" > "$FALCON_SLOT_MARK"
	if falcon_one_slot; then
		v "Writing the module's only firmware slot (\"$PART_NAME\", ${booted#* } bytes at ${booted%% *}): there is no other slot to fall back to while it is written."
	else
		slot="$(falcon_slot_label)"
		# (a bootcmd that starts one slot directly: committed_image is not read)
		committed="$(falcon_uboot_env_get bootcmd)"
		case "$committed" in
		"run boot_image"[01]) committed="${committed#run boot_image}"; set_by="bootcmd"; set_to="bootcmd 'run boot_image${slot#image}'" ;;
		*) committed="$(falcon_uboot_env_get committed_image)"; set_by="committed_image=$committed"; set_to="committed_image ${slot#image}" ;;
		esac
		v "Writing the booted slot: ${slot:+$slot }(\"$PART_NAME\", ${booted#* } bytes at ${booted%% *})."
		case "$slot:$committed" in
		image0:1|image1:0)
			v "NOTE: U-Boot's $set_by selects the other slot, image$committed: the next restart starts the"
			v "firmware in image$committed, not the one written now to $slot. To start the new firmware, select $slot"
			v "(GPON > Flash, or: fw_setenv $set_to) and restart." ;;
		esac
	fi

	# ---- 1. the partition we are told to write must actually exist ----------
	# Property test, not a board-name test: this platform.sh is shared by every
	# falcon device, and the precondition is simply that PART_NAME resolves.
	# Without this, mtd falls through to open("linux") in the CWD and the failure
	# arrives only after sysupgrade has killed userspace.
	part_size="$(mtd_get_part_size "$PART_NAME")"
	case "$part_size" in
	""|*[!0-9]*|0)
		v "No usable mtd partition named \"$PART_NAME\" (mtd_get_part_size gave \"$part_size\")."
		v "This kernel's partition map does not match platform.sh -- see /proc/mtd."
		[ -r /proc/mtd ] && sed 's/^/  /' /proc/mtd >&2
		notify_firmware_test_result target_partition_present 0
		return 74
		;;
	esac
	notify_firmware_test_result target_partition_present 1

	# ---- 2. it must start with a legacy U-Boot uImage header ---------------
	# U-Boot bootm and mtdsplit_uimage both key on 0x27051956 at offset 0
	# (mtdsplit_uimage.c uimage_verify_default(); IH_MAGIC).
	magic="$(falcon_image_be32 "$1" 0)"
	if [ "$magic" != "27051956" ]; then
		v "Invalid image: expected a uImage magic 27051956 at offset 0, got \"$magic\"."
		notify_firmware_test_result uimage_magic 0
		return 74
	fi
	notify_firmware_test_result uimage_magic 1

	# ---- 3. the declared kernel length must be sane ------------------------
	# ih_size is the big-endian u32 at offset 12; the payload starts at 64.
	ih_size="$(falcon_image_be32 "$1" 12)"
	case "$ih_size" in
	""|*[!0-9a-fA-F]*)
		v "Invalid image: could not read the uImage ih_size field."
		notify_firmware_test_result uimage_size_sane 0
		return 74
		;;
	esac
	ih_size=$((0x$ih_size))
	# Size as default_do_upgrade will actually pipe it: get_image inflates a gzip
	# wrapper, so for one the on-flash length is get_image's output length, not
	# the file's length on disk (falcon_image_size: a plain file is stat'ed).
	file_size="$(falcon_image_size "$1")"
	kernel_span=$((64 + ih_size))
	if [ "$ih_size" -le 0 ] || [ "$kernel_span" -ge "$file_size" ]; then
		v "Invalid image: uImage ih_size=$ih_size does not fit the $file_size-byte file."
		notify_firmware_test_result uimage_size_sane 0
		return 74
	fi
	notify_firmware_test_result uimage_size_sane 1

	# ---- 4. a squashfs or EROFS rootfs must sit exactly where mtdsplit will look
	# __mtdsplit_parse_uimage() calls mtd_find_rootfs_from(master, uimage_offset
	# + uimage_size, ...) and mtd_find_rootfs_from probes that EXACT offset
	# first. mtd_check_rootfs_magic() tests le32(magic) == SQUASHFS_MAGIC
	# (0x73717368), i.e. the on-flash bytes "hsqs" = 68 73 71 73, and -- with
	# patches-6.12/904 (W548) -- le32 EROFS_SUPER_MAGIC_V1 (0xE0F5E1E2) 1024
	# bytes further on (EROFS_SUPER_OFFSET), i.e. the bytes e2 e1 f5 e0.
	# Without this the kernel boots and then has no rootfs -- and
	# CONFIG_MTD_ROOTFS_ROOT_DEV has nothing named "rootfs" to point ROOT_DEV at.
	# ⚠ An image built WITHOUT 904 cannot mount an EROFS rootfs; this check
	# trusts that the image's own kernel matches its own rootfs (same build).
	rootfs_off="$kernel_span"
	rootfs_magic="$(falcon_image_be32 "$1" "$rootfs_off")"
	erofs_magic="$(falcon_image_be32 "$1" $((rootfs_off + 1024)))"
	if [ "$rootfs_magic" != "68737173" ] && [ "$erofs_magic" != "e2e1f5e0" ]; then
		v "Invalid image: no squashfs at offset $rootfs_off (found \"$rootfs_magic\", want 68737173 = \"hsqs\")"
		v "and no EROFS superblock at offset $((rootfs_off + 1024)) (found \"$erofs_magic\", want e2e1f5e0)."
		v "mtdsplit would find no rootfs, so the flashed kernel would boot with no root filesystem."
		notify_firmware_test_result rootfs_at_split_offset 0
		return 74
	fi
	notify_firmware_test_result rootfs_at_split_offset 1

	# ---- 5. the whole file must fit the partition ---------------------------
	# default_do_upgrade pipes the file through unchanged, INCLUDING the fwtool
	# metadata (and signature) trailer, which the build appends AFTER
	# Build/check-size -- so IMAGE_SIZE at build time does not bound what gets
	# written here. mtd write prints "Insufficient space." and exit(1)s on a
	# short write, but only after having already erased and written up to the
	# partition end, which destroys the slot. Refuse instead.
	if [ "$file_size" -gt "$part_size" ]; then
		v "Image too big for \"$PART_NAME\": $file_size > $part_size bytes."
		v "mtd write would erase and partially fill the slot before failing."
		notify_firmware_test_result fits_partition 0
		return 74
	fi
	notify_firmware_test_result fits_partition 1

	# ---- 5b. what is left after the rootfs must be a MOUNTABLE overlay: >= 5 erase blocks ----------------------------
	# rootfs_data is the rest of the slot from the first erase block past the rootfs (mtdsplit; patches-6.12/904 for EROFS).
	# fs/jffs2/fs.c jffs2_do_fill_super refuses a partition under 5 erase blocks ("Too few erase blocks"), mount_root then has
	# no overlay, and the system comes up read-only with no configuration and NO NETWORK. Measured 2026-10-08 on the spare
	# (TASKS #578): r628 left image0 4 blocks and the unit was reachable only on serial. The rootfs length comes from its own
	# superblock (EROFS: le32 blocks << blkszbits; squashfs: le64 bytes_used), as port_scoping/scripts/flash_headroom.py reads it.
	local fs_w fs_b fs_len erase data_off overlay
	if [ "$erofs_magic" = "e2e1f5e0" ]; then
		fs_w="$(falcon_image_be32 "$1" $((rootfs_off + 1024 + 36)) | sed 's/\(..\)\(..\)\(..\)\(..\)/\4\3\2\1/')"
		fs_b="$(falcon_image_be32 "$1" $((rootfs_off + 1024 + 12)) | cut -c1-2)"
		[ -n "$fs_w" ] && [ -n "$fs_b" ] && fs_len=$(( 0x$fs_w << 0x$fs_b ))
	else
		fs_w="$(falcon_image_be32 "$1" $((rootfs_off + 40)) | sed 's/\(..\)\(..\)\(..\)\(..\)/\4\3\2\1/')"
		[ -n "$fs_w" ] && fs_len=$(( 0x$fs_w ))
	fi
	erase="$(awk -v n="\"$PART_NAME\"" '$4 == n { print $3 }' /proc/mtd 2>/dev/null)"
	erase=$(( 0x${erase:-10000} ))
	if [ -z "$fs_len" ] || [ "$fs_len" -le 0 ]; then
		v "Invalid image: no rootfs length in its superblock at offset $rootfs_off."
		notify_firmware_test_result overlay_blocks 0
		return 74
	fi
	data_off=$(( (rootfs_off + fs_len + erase - 1) / erase * erase ))
	overlay=$(( part_size - data_off ))
	if [ "$overlay" -lt $((5 * erase)) ]; then
		v "Image too big for a settings partition in \"$PART_NAME\": it leaves $((overlay / erase)) erase block(s) after the rootfs,"
		v "and JFFS2 needs at least 5. The flashed system would boot read-only, with no configuration and no network."
		notify_firmware_test_result overlay_blocks 0
		return 74
	fi
	notify_firmware_test_result overlay_blocks 1

	# ---- 6. U-Boot must be willing to copy the whole kernel, and no more than it needs (falcon_kernel_read_check) ----
	falcon_kernel_read_check "$kernel_span" || return $?

	return 0
}

platform_do_upgrade() {
	# Plain NOR firmware-partition write. default_do_upgrade appends the config
	# tarball as a jffs2 file (mtd -j "$UPGRADE_BACKUP") when SAVE_CONFIG=1,
	# which lands in the "rootfs_data" sub-partition mtdsplit_squashfs (or, for
	# an EROFS image, mtdsplit_erofs -- patches-6.12/904) creates
	# inside "$PART_NAME" -- so PART_NAME must span kernel + rootfs +
	# rootfs_data, i.e. the whole slot. It does.
	# `mtd -u` leaves the whole slot as it is to be: the image, the settings and clean blocks behind them, whatever the slot held
	#    before (an old overlay's data beyond a new image would let the module start and not keep its settings). It erases and
	#    writes the blocks that differ and reads each back.
	# MTD_ARGS is a plain (non-local) variable read by default_do_upgrade at
	#   package/base-files/files/lib/upgrade/common.sh, so injecting it here is the supported seam — no need to duplicate
	#   the mtd invocation.
	# Safety net for `sysupgrade -F`, which ignores platform_check_image's verdict. ⛔ It CANNOT re-run falcon_booted_slot:
	# this runs in stage2, after sysupgrade has pivoted to a ramfs and unmounted /rom, so /proc/mounts no longer shows the
	# flash root and every upgrade would be refused (measured 2026-09-24: r559's first version of this line silently
	# blocked the r559 -> r560 upgrade; image0 stayed r559). Instead check 0 — which ran in the full system minutes ago —
	# leaves the proven slot in $FALCON_SLOT_MARK (/tmp survives into stage2; the image itself is read from there), and only
	# on SUCCESS; a RAM boot never writes it. Here: the mark must exist and still match $PART_NAME's offset and size.
	local mark cur d
	mark="$(cat "$FALCON_SLOT_MARK" 2>/dev/null)"
	[ -n "$mark" ] || { v "Refusing to write: no booted-slot proof from platform_check_image (a RAM boot, or the check did not pass)."; exit 1; }
	for d in /sys/class/mtd/mtd*; do
		[ "$(cat "$d/name" 2>/dev/null)" = "$PART_NAME" ] && cur="$(cat "$d/offset" 2>/dev/null) $(cat "$d/size" 2>/dev/null)"
	done
	[ -z "$cur" ] || [ "$cur" = "$mark" ] || { v "Refusing to write: \"$PART_NAME\" is now \"$cur\", not the booted slot \"$mark\"."; exit 1; }
	# check 6's verdict: the env's max_kernel_size is too small for this kernel — raise it FIRST (one variable, read back);
	# a slot written without it would not boot, so a failed write refuses the upgrade (the running slot stays as it is)
	local ks got
	ks="$(cat "$FALCON_KSIZE_MARK" 2>/dev/null)"
	if [ -n "$ks" ]; then
		fw_setenv max_kernel_size "$ks" && got="$(fw_printenv -n max_kernel_size 2>/dev/null)"
		[ "$got" = "$ks" ] || { v "Refusing to write: could not set U-Boot's max_kernel_size to $ks (read back \"$got\")."; exit 1; }
		v "U-Boot's max_kernel_size is now $ks."
	fi
	MTD_ARGS="-u"
	# a failed write ends stage 2, and with it this system: upgraded restarts the module at once. (default_do_upgrade ends itself
	# with 1 then; when all went well its last command, a test, returns 1 as well)
	( default_do_upgrade "$1" ; exit 0 ) || {
		echo "<2>upgrade: writing the firmware FAILED, the slot \"$PART_NAME\" is not whole. The module restarts now and cannot start from this slot." > /dev/kmsg
		exit 1
	}
}

# ⭐ A BACKUP RESTORE NEVER CHANGES THIS UNIT'S OPTICAL CALIBRATION (W839, TASKS #639; DEVIATIONS §G "a restore keeps this
# unit's calibration"). LuCI's "Restore backup" and `sysupgrade -r FILE` call this hook instead of their plain
# `tar -C / -xzf FILE` (sysupgrade: `type -t platform_restore_backup`).
#   WHY: /etc/config/goi_config is the laser calibration recover_goi.sh (S21) extracted from THIS unit's U-Boot env, once: the
#   stamp /etc/optic/.goi_recovered stops a second extraction. OpenWrt's backup carries /etc/config/ whole (base-files keep.d),
#   not the stamp, and a restore untars over the running system — so an archive made on ANOTHER unit replaced this unit's file,
#   this unit's stamp kept it, and optic.sh's `config_apply` drove the laser on the other unit's calibration (W839: on r658 the
#   nine calibration SETs were byte-identical to the other unit's; port_scoping/scripts/restore_calibration_check.py). A
#   calibration import staged in the archive's /etc/config/gpon (gpon.goi.overwrite + goivalue) went further: config_onu's
#   stop at the restore's reboot runs `config_onu update`, which wrote the other unit's calibration INTO this unit's env.
#   The calibration a unit runs on is its own: its env's (re-extracted by a reset to defaults), or one the user imports on
#   the Optical Calibration page of THIS unit (written to the env).
#   WHAT: (1) no archive member that lands on /etc/config/goi_config or under /etc/optic/ (the tables, goi_age, the stamp,
#   config_onu's env backups: per-unit, all of it) is extracted — the names come from the archive's own listing, normalised
#   (./ / // /./), and go to `tar -X` escaped, so they never touch the files. (2) A net: the calibration paths are packed
#   before and after; if anything still changed them, the saved copy is put back and the restore says so (rc 1 if even
#   that fails). (3) The archive's staged import (only when the archive carries /etc/config/gpon) is removed from it.
#   Same unit: the calibration is unchanged (its file and env already agree). A unit without an env calibration keeps what
#   it runs on. NOT here: a keep-settings sysupgrade's archive (preinit untars it; the stamp is not in it, so the env's
#   calibration is re-extracted — except on a unit whose env holds none), the env, the MACs; the complete backup/restore
#   (env snapshot, unit identity, recovery of a lost calibration from the owner's own archive) is TASKS #639's (W841).
FALCON_CAL_PATHS='etc/config/goi_config etc/optic'

falcon_restore_say() {
	echo "$*"
	logger -t sysupgrade "$*" 2>/dev/null
}

# $1 = a file name prefix: $1.list = every non-directory under the calibration paths now (sorted, relative to /), $1.tar =
# them packed (files only: a directory's own mtime moves when a file in it is rewritten, and is not calibration)
falcon_cal_pack() {
	( cd / && find $FALCON_CAL_PATHS ! -type d 2>/dev/null ) | sort > "$1.list"
	rm -f "$1.tar"
	[ -s "$1.list" ] || return 0
	tar -C / -cf "$1.tar" -T "$1.list"
}

# true when the two packs ($1, $2: falcon_cal_pack prefixes) hold the same paths with the same bytes
falcon_cal_same() {
	cmp -s "$1.list" "$2.list" || return 1
	[ -s "$1.list" ] || return 0
	cmp -s "$1.tar" "$2.tar"
}

# $1 = the work dir. gpon.goi.overwrite / goivalue out of the restored /etc/config/gpon. uci runs on a COPY under another
# package name: uci always reads the deltas in /tmp/.uci (omcid stages gpon writes there), and a commit of "gpon" would
# commit those too.
falcon_restore_drop_import() {
	local c="$1/uci" k=w839restoregpon
	mkdir -p "$c/conf" "$c/save" && cp /etc/config/gpon "$c/conf/$k" 2>/dev/null || return 0
	[ -n "$(uci -q -c "$c/conf" -t "$c/save" get $k.goi.overwrite)$(uci -q -c "$c/conf" -t "$c/save" get $k.goi.goivalue)" ] ||
		return 0
	uci -q -c "$c/conf" -t "$c/save" delete $k.goi.overwrite
	uci -q -c "$c/conf" -t "$c/save" delete $k.goi.goivalue
	uci -q -c "$c/conf" -t "$c/save" commit $k && cat "$c/conf/$k" > /etc/config/gpon &&
		falcon_restore_say "The backup held an optical calibration import; it was not applied. A calibration is imported on the unit it belongs to."
}

# W841 (TASKS #639): the COMPLETE restore is `omng unit_env restore` (omci-utils-ng src/unit_env/unit_env.c; design
# port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §4.4) — the archive unpacked in a private directory, THIS unit's
# own files never taken from it (the calibration paths above, its credential record, its EEPROM originals, its fw_env.config),
# the staged import dropped, on ANOTHER unit's archive its MAC options set to this unit's own and its GPON identity restored
# (always — the user's answer Q4, W848), the rest installed file by file, then the boot loader settings the archive's
# /etc/omci-ng/unit_env.snapshot carries applied in ONE env transaction, and /etc/omci-ng/restore_report.json. It supersedes the
# tar path below (W839's), which stays for an omng without the applet (`omng unit_env version` answers 127 there).
platform_restore_backup() {
	if [ -x /usr/sbin/omng ] && /usr/sbin/omng unit_env version >/dev/null 2>&1; then
		/usr/sbin/omng unit_env restore --archive "$CONF_RESTORE"
		return
	fi
	falcon_restore_backup_tar "$@"
}

falcon_restore_backup_tar() {
	local TAR_V=$1 d a rc=0 gpon=0
	d=$(mktemp -d /tmp/restore.XXXXXX) || return 1
	a="$CONF_RESTORE"
	if [ "$a" = "-" ]; then
		a="$d/backup.tar.gz"
		cat > "$a" || { rm -rf "$d"; return 1; }
	fi
	if ! tar -tzf "$a" > "$d/members"; then
		echo "Cannot read the backup archive." >&2
		rm -rf "$d"
		return 1
	fi
	: > "$d/exclude"
	awk -v X="$d/exclude" '{
		n = $0; gsub(/\/+/, "/", n); while (sub(/^\.\//, "", n)) {} while (sub(/\/\.\//, "/", n)) {}
		sub(/^\//, "", n); sub(/\/$/, "", n)
		if (n == "etc/config/goi_config" || n == "etc/optic" || index(n, "etc/optic/") == 1) {
			o = $0; gsub(/[][*?\\]/, "\\\\&", o); print o > X
		}
		if (n == "etc/config/gpon") g = 1
	} END { exit !g }' "$d/members" && gpon=1
	if ! falcon_cal_pack "$d/before"; then
		echo "Cannot save this unit's optical calibration files before the restore; nothing was restored." >&2
		rm -rf "$d"
		return 1
	fi
	tar -C / -x${TAR_V}zf "$a" -X "$d/exclude" || rc=$?
	falcon_cal_pack "$d/after"
	if ! falcon_cal_same "$d/before" "$d/after"; then
		# the two FIXED paths, never a name read from the archive or the file system (a member name may hold a newline)
		rm -rf /etc/config/goi_config /etc/optic
		mkdir -p /etc/optic
		[ -s "$d/before.list" ] && tar -C / -xf "$d/before.tar"
		falcon_cal_pack "$d/after"
		if falcon_cal_same "$d/before" "$d/after"; then
			falcon_restore_say "The backup tried to replace this unit's optical calibration; this unit's own was put back."
		else
			echo "The backup changed this unit's optical calibration files and they could not be put back." >&2
			rc=1
		fi
	elif [ -s "$d/exclude" ]; then
		falcon_restore_say "This unit kept its own optical calibration; the copy in the backup was not restored."
	fi
	[ "$gpon" = 1 ] && falcon_restore_drop_import "$d"
	rm -rf "$d"
	return $rc
}
