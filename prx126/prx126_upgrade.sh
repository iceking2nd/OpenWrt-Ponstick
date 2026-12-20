#!/bin/sh
#
# prx126_upgrade.sh — Safe dual-bank UBI flasher for MaxLinear PRX126 SFP+ PON sticks
#
# Migrates a PRX126 stick (8311 / stock MaxLinear / existing OpenWrt) to
# OpenWrt-Ponstick by flashing *-erofs-sysupgrade.bin into the INACTIVE UBI bank
# (A <-> B), verifying read-back MD5 checksums, and arming U-Boot A/B trial-boot
# with automatic rollback to the current active bank.
#
# Usage:
#   sh prx126_upgrade.sh [options] <openwrt-...-erofs-sysupgrade.bin>
#
# Options:
#   --dry-run        Inspect active/target bank, UBI volumes, and image without writing
#   --no-activate    Flash and verify inactive bank, but do not switch U-Boot boot bank
#   --yes            Skip interactive confirmation prompt
#   -h, --help       Show this help message
#

set -u

DRY_RUN=0
NO_ACTIVATE=0
ASSUME_YES=0
IMAGE_FILE=""
WORKDIR=""

MIN_KERNEL_SIZE=6291456    # 6 MiB
MIN_ROOTFS_SIZE=10485760   # 10 MiB

usage() {
	cat <<'EOF'
Usage: sh prx126_upgrade.sh [options] <openwrt-...-erofs-sysupgrade.bin>

Safe dual-bank UBI flasher for MaxLinear PRX126 SFP+ PON sticks.
Writes only to the INACTIVE bank (A <-> B) and keeps the current bank intact.

Options:
  --dry-run        Inspect active/target bank, UBI volumes, and image without writing
  --no-activate    Flash and verify inactive bank without switching U-Boot boot bank
  --yes            Skip interactive confirmation prompt
  -h, --help       Show this help message

Examples:
  sh /tmp/prx126_upgrade.sh --dry-run /tmp/openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-sysupgrade.bin
  sh /tmp/prx126_upgrade.sh /tmp/openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-sysupgrade.bin
EOF
}

log() {
	printf '[prx126_upgrade] %s\n' "$*"
}

warn() {
	printf '[prx126_upgrade] WARNING: %s\n' "$*" >&2
}

die() {
	printf '[prx126_upgrade] ERROR: %s\n' "$*" >&2
	exit 1
}

cleanup() {
	if [ -n "$WORKDIR" ] && [ -d "$WORKDIR" ]; then
		rm -rf "$WORKDIR"
	fi
}

trap cleanup EXIT INT TERM

need_cmd() {
	command -v "$1" >/dev/null 2>&1 || die "Required command '$1' not found in PATH."
}

ubi_sysfs_dir() {
	local vol_name="$1"
	local dir
	for dir in /sys/class/ubi/ubi0_*; do
		if [ -f "$dir/name" ] && [ "$(cat "$dir/name" 2>/dev/null)" = "$vol_name" ]; then
			echo "$dir"
			return 0
		fi
	done
	return 1
}

ubi_get_node() {
	local dir
	dir=$(ubi_sysfs_dir "$1") || return 1
	echo "/dev/${dir##*/}"
}

ubi_vol_size() {
	local dir rbytes
	dir=$(ubi_sysfs_dir "$1") || return 1
	if [ -f "$dir/reserved_ebs" ] && [ -f "$dir/usable_eb_size" ]; then
		local rebs ueb
		rebs=$(cat "$dir/reserved_ebs" 2>/dev/null)
		ueb=$(cat "$dir/usable_eb_size" 2>/dev/null)
		if [ -n "$rebs" ] && [ -n "$ueb" ]; then
			echo $((rebs * ueb))
			return 0
		fi
	fi
	rbytes=$(ubinfo /dev/ubi0 -N "$1" 2>/dev/null | grep "Size:" | tr '(),' '   ' | awk '{print $4}')
	[ -n "$rbytes" ] && echo "$rbytes"
}

ubi_data_bytes() {
	local dir
	dir=$(ubi_sysfs_dir "$1") || { echo "0"; return 1; }
	cat "$dir/data_bytes" 2>/dev/null || echo "0"
}

ubi_avail_bytes() {
	local avail eb
	avail=$(cat /sys/class/ubi/ubi0/avail_eraseblocks 2>/dev/null)
	eb=$(cat /sys/class/ubi/ubi0/eraseblock_size 2>/dev/null)
	if [ -n "$avail" ] && [ -n "$eb" ]; then
		echo $((avail * eb))
	else
		echo "0"
	fi
}

ubi_mknodes() {
	local d name dev maj min
	for d in /sys/class/ubi/ubi0 /sys/class/ubi/ubi0_*; do
		[ -f "$d/dev" ] || continue
		name="${d##*/}"
		[ -c "/dev/$name" ] && continue
		dev=$(cat "$d/dev")
		maj="${dev%:*}"
		min="${dev#*:}"
		mknod "/dev/$name" c "$maj" "$min" 2>/dev/null || true
	done
}

detect_active_bank() {
	local active=""
	active=$(grep -o 'rootfsname=rootfs[AB]' /proc/cmdline 2>/dev/null | head -n 1 | sed 's/.*rootfs//')
	if [ -z "$active" ] && command -v fw_printenv >/dev/null 2>&1; then
		active=$(fw_printenv -n active_bank 2>/dev/null | tr -d '\r\n')
	fi
	if [ -z "$active" ] && command -v fw_printenv >/dev/null 2>&1; then
		active=$(fw_printenv -n img_activate 2>/dev/null | tr -d '\r\n')
	fi
	case "$active" in
		A|B) echo "$active"; return 0 ;;
		*)   return 1 ;;
	esac
}

verify_ubi_md5() {
	local label="$1"
	local node="$2"
	local file="$3"
	local size="$4"
	local exp_md5 got_md5

	exp_md5=$(md5sum "$file" | awk '{print $1}')
	got_md5=$(head -c "$size" "$node" | md5sum | awk '{print $1}')
	if [ "$exp_md5" != "$got_md5" ]; then
		die "Read-back MD5 mismatch on ${label} (${node}): expected ${exp_md5}, got ${got_md5}. U-Boot env NOT modified; active bank is untouched."
	fi
	log "Verified ${label} (${size} bytes, md5=${got_md5})"
}

# Parse arguments
while [ $# -gt 0 ]; do
	case "$1" in
		--dry-run)
			DRY_RUN=1
			;;
		--no-activate)
			NO_ACTIVATE=1
			;;
		--yes|-y)
			ASSUME_YES=1
			;;
		-h|--help)
			usage
			exit 0
			;;
		-*)
			die "Unknown option: $1 (use --help for usage)"
			;;
		*)
			if [ -n "$IMAGE_FILE" ]; then
				die "Unexpected extra argument: $1"
			fi
			IMAGE_FILE="$1"
			;;
	esac
	shift
done

[ -n "$IMAGE_FILE" ] || { usage; exit 1; }
[ -f "$IMAGE_FILE" ] || die "Image file not found: $IMAGE_FILE"
[ "$(id -u)" -eq 0 ] || die "This script must be run as root."

for cmd in tar ubinfo ubiupdatevol ubimkvol ubirsvol fw_printenv fw_setenv md5sum awk sed grep head wc; do
	need_cmd "$cmd"
done

[ -d /sys/class/ubi/ubi0 ] || die "/sys/class/ubi/ubi0 not found. Is this a PRX126 stick with UBI attached on system_sw?"
ubi_mknodes

ACTIVE_BANK=$(detect_active_bank) || die "Could not determine active bank (A/B) from /proc/cmdline or U-Boot env. Refusing to guess."
if [ "$ACTIVE_BANK" = "A" ]; then
	TARGET_BANK="B"
else
	TARGET_BANK="A"
fi

KERNEL_VOL="kernel${TARGET_BANK}"
ROOTFS_VOL="rootfs${TARGET_BANK}"
BOOTCORE_VOL="bootcore${TARGET_BANK}"
BOOTCORE_SRC_VOL="bootcore${ACTIVE_BANK}"

# Inspect tar archive
TAR_LIST=$(tar tf "$IMAGE_FILE" 2>/dev/null) || die "Failed to read tar archive: $IMAGE_FILE (expected *-erofs-sysupgrade.bin)"

KERNEL_PATH=$(printf '%s\n' "$TAR_LIST" | grep -E '(^|/)kernel(\.bin)?$' | head -n 1)
ROOTFS_PATH=$(printf '%s\n' "$TAR_LIST" | grep -E '(^|/)root(fs\.img)?$' | head -n 1)
BOOTCORE_PATH=$(printf '%s\n' "$TAR_LIST" | grep -E '(^|/)bootcore(\.uimg|\.bin)?$' | head -n 1)
CONTROL_PATH=$(printf '%s\n' "$TAR_LIST" | grep -E '(^|/)CONTROL$' | head -n 1)

[ -n "$KERNEL_PATH" ] && [ -n "$ROOTFS_PATH" ] || die "Archive $IMAGE_FILE does not contain kernel and rootfs entries. Please pass *-erofs-sysupgrade.bin (NOT fullimage.img)."

if [ -n "$CONTROL_PATH" ]; then
	CONTROL_TXT=$(tar xf "$IMAGE_FILE" "$CONTROL_PATH" -O 2>/dev/null || true)
	case "$CONTROL_TXT" in
		*prx126*) ;;
		*)
			warn "CONTROL metadata does not mention 'prx126': $(printf '%s' "$CONTROL_TXT" | tr '\n' ' ')"
			die "Refusing to flash an image that does not match PRX126."
			;;
	esac
fi

WORKDIR="/tmp/prx126_upgrade.$$"
mkdir -p "$WORKDIR" || die "Failed to create $WORKDIR"

KERNEL_FILE="${WORKDIR}/kernel.bin"
ROOTFS_FILE="${WORKDIR}/rootfs.bin"
BOOTCORE_FILE="${WORKDIR}/bootcore.bin"

log "Extracting image payloads to ${WORKDIR}..."
tar xf "$IMAGE_FILE" "$KERNEL_PATH" -O > "$KERNEL_FILE" || die "Failed to extract $KERNEL_PATH"
tar xf "$IMAGE_FILE" "$ROOTFS_PATH" -O > "$ROOTFS_FILE" || die "Failed to extract $ROOTFS_PATH"

KERNEL_SIZE=$(wc -c < "$KERNEL_FILE" | awk '{print $1}')
ROOTFS_SIZE=$(wc -c < "$ROOTFS_FILE" | awk '{print $1}')

[ "$KERNEL_SIZE" -gt 1048576 ] || die "Extracted kernel is unexpectedly small (${KERNEL_SIZE} bytes)."
[ "$ROOTFS_SIZE" -gt 2097152 ] || die "Extracted rootfs is unexpectedly small (${ROOTFS_SIZE} bytes)."

CUR_KSIZE=$(ubi_vol_size "$KERNEL_VOL" 2>/dev/null || true)
CUR_RSIZE=$(ubi_vol_size "$ROOTFS_VOL" 2>/dev/null || true)
CUR_BCSIZE=$(ubi_vol_size "$BOOTCORE_VOL" 2>/dev/null || true)
CUR_BCDATA=$(ubi_data_bytes "$BOOTCORE_VOL" 2>/dev/null || echo 0)

NEED_K_RESIZE=0
NEED_R_RESIZE=0
NEED_BC_RESIZE=0
NEED_BC_WRITE=0
NEED_RESIZE=0
BC_WRITE_SIZE=0
BC_ACTION="keep existing (${CUR_BCDATA} bytes)"

if [ -z "$CUR_KSIZE" ] || [ "$KERNEL_SIZE" -gt "$CUR_KSIZE" ]; then
	NEED_K_RESIZE=1
	NEED_RESIZE=1
fi
if [ -z "$CUR_RSIZE" ] || [ "$ROOTFS_SIZE" -gt "$CUR_RSIZE" ]; then
	NEED_R_RESIZE=1
	NEED_RESIZE=1
fi

if [ -n "$BOOTCORE_PATH" ]; then
	tar xf "$IMAGE_FILE" "$BOOTCORE_PATH" -O > "$BOOTCORE_FILE" || die "Failed to extract $BOOTCORE_PATH"
	BC_WRITE_SIZE=$(wc -c < "$BOOTCORE_FILE" | awk '{print $1}')
	if [ "$BC_WRITE_SIZE" -gt 0 ]; then
		NEED_BC_WRITE=1
		BC_ACTION="flash bundled bootcore (${BC_WRITE_SIZE} bytes)"
		if [ -z "$CUR_BCSIZE" ] || [ "$BC_WRITE_SIZE" -gt "$CUR_BCSIZE" ]; then
			NEED_BC_RESIZE=1
			NEED_RESIZE=1
		fi
	fi
else
	SRC_BCDATA=$(ubi_data_bytes "$BOOTCORE_SRC_VOL" 2>/dev/null || echo 0)
	if { [ -z "$CUR_BCSIZE" ] || [ "$CUR_BCDATA" -eq 0 ]; } && [ "$SRC_BCDATA" -gt 0 ]; then
		BOOTCORE_SRC_NODE=$(ubi_get_node "$BOOTCORE_SRC_VOL") || die "Active bootcore volume ${BOOTCORE_SRC_VOL} not found."
		head -c "$SRC_BCDATA" "$BOOTCORE_SRC_NODE" > "$BOOTCORE_FILE" || die "Failed to read ${BOOTCORE_SRC_VOL}"
		BC_WRITE_SIZE="$SRC_BCDATA"
		NEED_BC_WRITE=1
		BC_ACTION="clone from ${BOOTCORE_SRC_VOL} (${BC_WRITE_SIZE} bytes)"
		if [ -z "$CUR_BCSIZE" ] || [ "$BC_WRITE_SIZE" -gt "$CUR_BCSIZE" ]; then
			NEED_BC_RESIZE=1
			NEED_RESIZE=1
		fi
	fi
fi

ALLOC_KSIZE="$KERNEL_SIZE"
ALLOC_RSIZE="$ROOTFS_SIZE"
[ "$ALLOC_KSIZE" -lt "$MIN_KERNEL_SIZE" ] && ALLOC_KSIZE="$MIN_KERNEL_SIZE"
[ "$ALLOC_RSIZE" -lt "$MIN_ROOTFS_SIZE" ] && ALLOC_RSIZE="$MIN_ROOTFS_SIZE"

EB_SIZE=$(cat /sys/class/ubi/ubi0/eraseblock_size 2>/dev/null)
[ -n "$EB_SIZE" ] || EB_SIZE=126976
AVAIL_BYTES=$(ubi_avail_bytes)
EXTRA_BYTES=0

if [ "$NEED_K_RESIZE" -eq 1 ]; then
	CK="${CUR_KSIZE:-0}"
	[ "$ALLOC_KSIZE" -gt "$CK" ] && EXTRA_BYTES=$((EXTRA_BYTES + ALLOC_KSIZE - CK + EB_SIZE))
fi
if [ "$NEED_R_RESIZE" -eq 1 ]; then
	CR="${CUR_RSIZE:-0}"
	[ "$ALLOC_RSIZE" -gt "$CR" ] && EXTRA_BYTES=$((EXTRA_BYTES + ALLOC_RSIZE - CR + EB_SIZE))
fi
if [ "$NEED_BC_RESIZE" -eq 1 ]; then
	CB="${CUR_BCSIZE:-0}"
	[ "$BC_WRITE_SIZE" -gt "$CB" ] && EXTRA_BYTES=$((EXTRA_BYTES + BC_WRITE_SIZE - CB + EB_SIZE))
fi

# Print plan
log "========================================================"
log "  Active bank (UNTOUCHED) : ${ACTIVE_BANK}"
log "  Target bank (TO FLASH)  : ${TARGET_BANK}"
log "  Image                   : ${IMAGE_FILE}"
log "  ${KERNEL_VOL}               : payload=${KERNEL_SIZE} B, current=${CUR_KSIZE:-missing} B (resize=${NEED_K_RESIZE})"
log "  ${ROOTFS_VOL}               : payload=${ROOTFS_SIZE} B, current=${CUR_RSIZE:-missing} B (resize=${NEED_R_RESIZE})"
log "  ${BOOTCORE_VOL}             : ${BC_ACTION} (resize=${NEED_BC_RESIZE})"
log "  UBI free space          : ${AVAIL_BYTES} B (extra needed: ${EXTRA_BYTES} B)"
if [ "$NO_ACTIVATE" -eq 1 ]; then
	log "  U-Boot switch           : DISABLED (--no-activate)"
else
	log "  U-Boot switch           : trial-boot bank ${TARGET_BANK} (commit_bank=${ACTIVE_BANK})"
fi
log "========================================================"

if [ "$NEED_RESIZE" -eq 1 ] && [ "$AVAIL_BYTES" -lt "$((EXTRA_BYTES + EB_SIZE * 2))" ]; then
	die "Insufficient free UBI PEBs on /dev/ubi0 to resize ${TARGET_BANK} volumes (avail=${AVAIL_BYTES} B, need~$((EXTRA_BYTES + EB_SIZE * 2)) B).
Refusing to remove live rootfs_data while running!
Safe alternatives:
  1) If already on OpenWrt: run 'sysupgrade -n ${IMAGE_FILE}' (pivots to RAMFS and recreates rootfs_data safely).
  2) From 8311 / stock firmware: flash '*-erofs-fullimage.img' via U-Boot TFTP ('run update_fullimage'). See prx126_upgrade.txt."
fi

if [ "$DRY_RUN" -eq 1 ]; then
	log "Dry-run complete. No flash or U-Boot environment changes were made."
	exit 0
fi

if [ "$ASSUME_YES" -ne 1 ]; then
	printf 'Proceed to flash inactive bank %s? [y/N]: ' "$TARGET_BANK"
	read -r ans
	case "$ans" in
		y|Y|yes|YES) ;;
		*) log "Aborted by user."; exit 0 ;;
	esac
fi

# Resize or create inactive-bank volumes if needed
if [ "$NEED_RESIZE" -eq 1 ]; then
	if [ "$NEED_K_RESIZE" -eq 1 ]; then
		if [ -z "$CUR_KSIZE" ]; then
			log "Creating ${KERNEL_VOL} (${ALLOC_KSIZE} bytes)..."
			ubimkvol /dev/ubi0 -N "$KERNEL_VOL" -s "$ALLOC_KSIZE" || die "ubimkvol ${KERNEL_VOL} failed"
		else
			log "Resizing ${KERNEL_VOL} (${CUR_KSIZE} -> ${ALLOC_KSIZE} bytes)..."
			ubirsvol /dev/ubi0 -N "$KERNEL_VOL" -s "$ALLOC_KSIZE" || die "ubirsvol ${KERNEL_VOL} failed"
		fi
	fi
	if [ "$NEED_R_RESIZE" -eq 1 ]; then
		ROOTFS_NODE=$(ubi_get_node "$ROOTFS_VOL" 2>/dev/null || true)
		if [ -n "$ROOTFS_NODE" ] && command -v ubiblock >/dev/null 2>&1; then
			ubiblock -r "$ROOTFS_NODE" 2>/dev/null || true
		fi
		if [ -z "$CUR_RSIZE" ]; then
			log "Creating ${ROOTFS_VOL} (${ALLOC_RSIZE} bytes)..."
			ubimkvol /dev/ubi0 -N "$ROOTFS_VOL" -s "$ALLOC_RSIZE" || die "ubimkvol ${ROOTFS_VOL} failed"
		else
			log "Resizing ${ROOTFS_VOL} (${CUR_RSIZE} -> ${ALLOC_RSIZE} bytes)..."
			ubirsvol /dev/ubi0 -N "$ROOTFS_VOL" -s "$ALLOC_RSIZE" || die "ubirsvol ${ROOTFS_VOL} failed"
		fi
	fi
	if [ "$NEED_BC_RESIZE" -eq 1 ]; then
		if [ -z "$CUR_BCSIZE" ]; then
			log "Creating ${BOOTCORE_VOL} (${BC_WRITE_SIZE} bytes)..."
			ubimkvol /dev/ubi0 -N "$BOOTCORE_VOL" -s "$BC_WRITE_SIZE" || die "ubimkvol ${BOOTCORE_VOL} failed"
		else
			log "Resizing ${BOOTCORE_VOL} (${CUR_BCSIZE} -> ${BC_WRITE_SIZE} bytes)..."
			ubirsvol /dev/ubi0 -N "$BOOTCORE_VOL" -s "$BC_WRITE_SIZE" || die "ubirsvol ${BOOTCORE_VOL} failed"
		fi
	fi
	ubi_mknodes
fi

KERNEL_NODE=$(ubi_get_node "$KERNEL_VOL") || die "UBI volume ${KERNEL_VOL} not found."
ROOTFS_NODE=$(ubi_get_node "$ROOTFS_VOL") || die "UBI volume ${ROOTFS_VOL} not found."

log "Flashing ${KERNEL_VOL} (${KERNEL_NODE}, ${KERNEL_SIZE} bytes)..."
ubiupdatevol "$KERNEL_NODE" "$KERNEL_FILE" || die "ubiupdatevol ${KERNEL_VOL} failed"
verify_ubi_md5 "$KERNEL_VOL" "$KERNEL_NODE" "$KERNEL_FILE" "$KERNEL_SIZE"

if command -v ubiblock >/dev/null 2>&1; then
	ubiblock -r "$ROOTFS_NODE" 2>/dev/null || true
fi
log "Flashing ${ROOTFS_VOL} (${ROOTFS_NODE}, ${ROOTFS_SIZE} bytes)..."
ubiupdatevol "$ROOTFS_NODE" "$ROOTFS_FILE" || die "ubiupdatevol ${ROOTFS_VOL} failed"
verify_ubi_md5 "$ROOTFS_VOL" "$ROOTFS_NODE" "$ROOTFS_FILE" "$ROOTFS_SIZE"

if [ "$NEED_BC_WRITE" -eq 1 ]; then
	BOOTCORE_NODE=$(ubi_get_node "$BOOTCORE_VOL") || die "UBI volume ${BOOTCORE_VOL} not found."
	log "Flashing ${BOOTCORE_VOL} (${BOOTCORE_NODE}, ${BC_WRITE_SIZE} bytes)..."
	ubiupdatevol "$BOOTCORE_NODE" "$BOOTCORE_FILE" || die "ubiupdatevol ${BOOTCORE_VOL} failed"
	verify_ubi_md5 "$BOOTCORE_VOL" "$BOOTCORE_NODE" "$BOOTCORE_FILE" "$BC_WRITE_SIZE"
fi

sync

if [ "$NO_ACTIVATE" -eq 1 ]; then
	log "Flash & verification complete! U-Boot environment was NOT changed (--no-activate)."
	log "To boot bank ${TARGET_BANK} later, run:"
	log "  fw_setenv img_valid${ACTIVE_BANK} true"
	log "  fw_setenv img_valid${TARGET_BANK} true"
	log "  fw_setenv commit_bank ${ACTIVE_BANK}"
	log "  fw_setenv img_activate ${TARGET_BANK}"
	exit 0
fi

# Prepare atomic U-Boot env update
ENV_SCRIPT=""
CUR_BOOTCMD=$(fw_printenv -n bootcmd 2>/dev/null || true)
case "$CUR_BOOTCMD" in
	*"ubi remove rootfs_data"*)
		NEW_BOOTCMD=$(printf '%s' "$CUR_BOOTCMD" | sed -E 's/(run[[:space:]]+ubi_init[[:space:]]*;[[:space:]]*)?ubi[[:space:]]+remove[[:space:]]+rootfs_data[[:space:]]*;?[[:space:]]*//g' | sed -E 's/^[[:space:];]+|[[:space:];]+$//g')
		[ -n "$NEW_BOOTCMD" ] || NEW_BOOTCMD="run flash_flash"
		log "Sanitizing U-Boot bootcmd -> ${NEW_BOOTCMD}"
		ENV_SCRIPT="${ENV_SCRIPT}bootcmd ${NEW_BOOTCMD}
"
		;;
esac

CUR_BOOTDELAY=$(fw_printenv -n bootdelay 2>/dev/null || true)
if [ "$CUR_BOOTDELAY" = "0" ]; then
	log "Raising U-Boot bootdelay: 0 -> 5"
	ENV_SCRIPT="${ENV_SCRIPT}bootdelay 5
"
fi

log "Arming U-Boot A/B trial-boot for bank ${TARGET_BANK} (rollback bank: ${ACTIVE_BANK})..."
ENV_SCRIPT="${ENV_SCRIPT}img_valid${ACTIVE_BANK} true
img_valid${TARGET_BANK} true
commit_bank ${ACTIVE_BANK}
img_activate ${TARGET_BANK}
"

printf '%s' "$ENV_SCRIPT" | fw_setenv -s - || die "fw_setenv failed!"
sync

log "========================================================"
log "SUCCESS! Bank ${TARGET_BANK} flashed and verified."
log "Next boot will trial-boot bank ${TARGET_BANK}."
log "If bank ${TARGET_BANK} fails to boot, U-Boot rolls back to bank ${ACTIVE_BANK}."
log ""
log "Manual UART rollback command (if ever needed):"
log "  setenv img_activate ${ACTIVE_BANK}; saveenv; reset"
log ""
log "Run 'reboot' now to boot into OpenWrt-Ponstick!"
log "========================================================"
