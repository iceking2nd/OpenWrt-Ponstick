PART_NAME=firmware
REQUIRE_IMAGE_METADATA=1

RAMFS_COPY_BIN='fw_printenv fw_setenv ubinfo ubiblock tr head mknod sort'
RAMFS_COPY_DATA='/etc/fw_env.config /var/lock/fw_printenv.lock'

platform_check_image() {
	local board=$(board_name)

	case "$board" in
	maxlinear,prx126-sfp-pon)
		nand_do_platform_check "$board" "$1"
		return $?
		;;
	*)
		return 0
		;;
	esac
}

prx126_select_inactive_bank() {
	local active

	active=$(grep -o 'rootfsname=rootfs[AB]' /proc/cmdline | sed 's/.*rootfs//')
	if [ -z "$active" ] && command -v fw_printenv >/dev/null 2>&1; then
		active=$(fw_printenv -n active_bank 2>/dev/null)
	fi

	case "$active" in
	A) echo "B" ;;
	*) echo "A" ;;
	esac
}

# An interrupted rewrite must never become a boot-count fallback candidate.
prx126_invalidate_target() {
	local active="$1" target="$2"
	case "$active:$target" in A:B|B:A) ;; *) return 1 ;; esac
	[ "$(fw_printenv -n active_bank)" = "$active" ] || return 1
	[ "$(fw_printenv -n commit_bank)" = "$active" ] || return 1
	[ -z "$(fw_printenv -n img_activate 2>/dev/null)" ] || return 1
	[ "$(fw_printenv -n "img_valid$target" 2>/dev/null)" = false ] && return 0
	fw_setenv "img_valid$target" false || return 1
	[ "$(fw_printenv -n "img_valid$target")" = false ]
}

prx126_arm_trial() {
	local active_bank="$1" target_bank="$2" env_script="$3"
	case "$active_bank:$target_bank" in A:B|B:A) ;; *) return 1 ;; esac
	echo "Arming U-Boot A/B trial-boot for bank ${target_bank} (rollback bank: ${active_bank})..."
	env_script="${env_script}img_valid${active_bank} true
img_valid${target_bank} true
commit_bank ${active_bank}
img_activate ${target_bank}
prx_tries 0
"
	printf '%s' "$env_script" | fw_setenv -s - || return 1
	[ "$(fw_printenv -n commit_bank)" = "$active_bank" ] &&
		[ "$(fw_printenv -n img_activate)" = "$target_bank" ] &&
		[ "$(fw_printenv -n "img_valid$target_bank")" = true ] &&
		[ "$(fw_printenv -n prx_tries)" = 0 ]
}

prx126_ubi_sysfs_dir() {
	local vol_name="$1"
	local dir

	for dir in /sys/class/ubi/ubi0_*; do
		if [ -f "$dir/name" ] && [ "$(cat "$dir/name")" = "$vol_name" ]; then
			echo "$dir"
			return 0
		fi
	done
	return 1
}

prx126_get_ubi_node() {
	local dir

	dir=$(prx126_ubi_sysfs_dir "$1") || return 1
	echo "/dev/${dir##*/}"
}

prx126_ubi_vol_size() {
	ubinfo /dev/ubi0 -N "$1" 2>/dev/null | grep "Size:" | tr '(),' '   ' | awk '{print $4}'
}

prx126_ubi_data_bytes() {
	local dir

	dir=$(prx126_ubi_sysfs_dir "$1") || { echo "0"; return 1; }
	cat "$dir/data_bytes" 2>/dev/null || echo "0"
}

prx126_ubi_avail_bytes() {
	local avail eb

	avail=$(cat /sys/class/ubi/ubi0/avail_eraseblocks 2>/dev/null)
	eb=$(cat /sys/class/ubi/ubi0/eraseblock_size 2>/dev/null)
	if [ -n "$avail" ] && [ -n "$eb" ]; then
		echo $((avail * eb))
	else
		echo "0"
	fi
}

prx126_ubi_mknodes() {
	local d name dev maj min

	for d in /sys/class/ubi/ubi0 /sys/class/ubi/ubi0_*; do
		[ -f "$d/dev" ] || continue
		name="${d##*/}"
		[ -c "/dev/$name" ] && continue
		dev=$(cat "$d/dev")
		maj="${dev%:*}"
		min="${dev#*:}"
		mknod "/dev/$name" c "$maj" "$min"
	done
}

platform_pre_upgrade() {
	local svc

	for svc in ubihealthd pon_watch omci_ngd omcid tr069d msd_lite; do
		[ -x "/etc/init.d/$svc" ] && /etc/init.d/"$svc" stop 2>/dev/null || true
	done
	killall -TERM ubihealthd pon_watch omci_ngd omcid tr069d 2>/dev/null || true
	sleep 1
	killall -KILL ubihealthd pon_watch omci_ngd omcid tr069d 2>/dev/null || true
	sync
}

prx126_unmount_rootfs_data() {
	local mp i

	sync
	# Detach old root overlay (e.g. /mnt) before unmounting ubifs (/mnt/overlay)
	for i in 1 2 3 4 5; do
		local busy=0
		for mp in $(awk '$3 == "overlay" && $2 != "/" { print $2 }' /proc/mounts | sort -r); do
			umount "$mp" 2>/dev/null || busy=1
		done
		for mp in $(awk '$3 == "ubifs" { print $2 }' /proc/mounts | sort -r); do
			umount "$mp" 2>/dev/null || busy=1
		done
		[ "$busy" -eq 0 ] && return 0
		sleep 1
	done
	for mp in $(awk '$3 == "overlay" && $2 != "/" { print $2 }' /proc/mounts | sort -r); do
		umount -l "$mp" 2>/dev/null || true
	done
	for mp in $(awk '$3 == "ubifs" { print $2 }' /proc/mounts | sort -r); do
		umount -l "$mp" 2>/dev/null || true
	done
}

prx126_do_upgrade() {
	local tar_file="$1"
	local target_bank active_bank kernel_path rootfs_path bootcore_path
	local kernel_file="/tmp/kernel.bin"
	local rootfs_file="/tmp/rootfs.bin"
	local bootcore_file="/tmp/bootcore.bin"
	local kernel_vol rootfs_vol bootcore_vol bootcore_src_vol
	local kernel_size rootfs_size cur_ksize cur_rsize cur_bcsize
	local cur_bc_data=0 bc_write_size=0 need_bc_write=0 need_bc_resize=0
	local need_k_resize=0 need_r_resize=0 need_resize=0
	local kernel_node rootfs_node bootcore_node bootcore_src_node data_node mtdnum

	if [ ! -d /sys/class/ubi/ubi0 ]; then
		mtdnum=$(find_mtd_index system_sw)
		[ -n "$mtdnum" ] || { echo "FATAL: mtd 'system_sw' not found"; return 1; }
		ubiattach -m "$mtdnum" || { echo "FATAL: ubiattach system_sw failed"; return 1; }
	fi
	prx126_ubi_mknodes

	kernel_path=$(tar tf "$tar_file" | grep -E '/kernel(\.bin)?$' | head -n 1)
	rootfs_path=$(tar tf "$tar_file" | grep -E '/root(fs\.img)?$' | head -n 1)
	bootcore_path=$(tar tf "$tar_file" | grep -E '/bootcore(\.uimg|\.bin)?$' | head -n 1)
	if [ -z "$kernel_path" ] || [ -z "$rootfs_path" ]; then
		echo "FATAL: Failed to locate kernel or rootfs inside $tar_file"
		return 1
	fi

	target_bank=$(prx126_select_inactive_bank)
	if [ "$target_bank" = "B" ]; then
		active_bank="A"
	else
		active_bank="B"
	fi
	kernel_vol="kernel${target_bank}"
	rootfs_vol="rootfs${target_bank}"
	bootcore_vol="bootcore${target_bank}"
	bootcore_src_vol="bootcore${active_bank}"
	echo "PRX126 dual-bank upgrade: installing to bank ${target_bank} (${kernel_vol} + ${rootfs_vol})"

	tar xf "$tar_file" "$kernel_path" -O > "$kernel_file" || return 1
	tar xf "$tar_file" "$rootfs_path" -O > "$rootfs_file" || return 1

	kernel_size=$(wc -c < "$kernel_file" | awk '{print $1}')
	rootfs_size=$(wc -c < "$rootfs_file" | awk '{print $1}')
	cur_ksize=$(prx126_ubi_vol_size "$kernel_vol")
	cur_rsize=$(prx126_ubi_vol_size "$rootfs_vol")

	if [ -z "$cur_ksize" ] || [ "$kernel_size" -gt "$cur_ksize" ]; then
		need_k_resize=1
		need_resize=1
	fi
	if [ -z "$cur_rsize" ] || [ "$rootfs_size" -gt "$cur_rsize" ]; then
		need_r_resize=1
		need_resize=1
	fi

	cur_bcsize=$(prx126_ubi_vol_size "$bootcore_vol")
	cur_bc_data=$(prx126_ubi_data_bytes "$bootcore_vol" 2>/dev/null || echo 0)
	if [ -n "$bootcore_path" ]; then
		tar xf "$tar_file" "$bootcore_path" -O > "$bootcore_file" || return 1
		bc_write_size=$(wc -c < "$bootcore_file" | awk '{print $1}')
		if [ "$bc_write_size" -gt 0 ]; then
			echo "Bundled bootcore found (${bc_write_size} bytes) -> ${bootcore_vol}"
			need_bc_write=1
			if [ -z "$cur_bcsize" ] || [ "$bc_write_size" -gt "$cur_bcsize" ]; then
				need_bc_resize=1
				need_resize=1
			fi
		fi
	else
		bc_write_size=$(prx126_ubi_data_bytes "$bootcore_src_vol" 2>/dev/null || echo 0)
		if { [ -z "$cur_bcsize" ] || [ "$cur_bc_data" -eq 0 ]; } && [ "$bc_write_size" -gt 0 ]; then
			bootcore_src_node=$(prx126_get_ubi_node "$bootcore_src_vol") || {
				echo "FATAL: $bootcore_src_vol not found"
				return 1
			}
			echo "Preparing to clone ${bootcore_src_vol} (${bc_write_size} bytes) to ${bootcore_vol}..."
			head -c "$bc_write_size" "$bootcore_src_node" > "$bootcore_file" || return 1
			need_bc_write=1
			if [ -z "$cur_bcsize" ] || [ "$bc_write_size" -gt "$cur_bcsize" ]; then
				need_bc_resize=1
				need_resize=1
			fi
		fi
	fi

	prx126_invalidate_target "$active_bank" "$target_bank" || {
		echo "FATAL: cannot safely disarm bank $target_bank before upgrade"
		return 1
	}

	if [ "$need_resize" -eq 1 ]; then
		local alloc_ksize="$kernel_size"
		local alloc_rsize="$rootfs_size"
		local eb avail_bytes extra_bytes=0 ck cr cb
		[ "$alloc_ksize" -lt 6291456 ] && alloc_ksize=6291456
		[ "$alloc_rsize" -lt 10485760 ] && alloc_rsize=10485760

		eb=$(cat /sys/class/ubi/ubi0/eraseblock_size 2>/dev/null)
		[ -n "$eb" ] || eb=126976
		avail_bytes=$(prx126_ubi_avail_bytes)

		if [ "$need_k_resize" -eq 1 ]; then
			ck="${cur_ksize:-0}"
			[ "$alloc_ksize" -gt "$ck" ] && extra_bytes=$((extra_bytes + alloc_ksize - ck + eb))
		fi
		if [ "$need_r_resize" -eq 1 ]; then
			cr="${cur_rsize:-0}"
			[ "$alloc_rsize" -gt "$cr" ] && extra_bytes=$((extra_bytes + alloc_rsize - cr + eb))
		fi
		if [ "$need_bc_resize" -eq 1 ]; then
			cb="${cur_bcsize:-0}"
			[ "$bc_write_size" -gt "$cb" ] && extra_bytes=$((extra_bytes + bc_write_size - cb + eb))
		fi

		if [ "$avail_bytes" -lt "$((extra_bytes + eb * 2))" ]; then
			echo "Resizing ${kernel_vol}/${rootfs_vol} (unmounting and removing rootfs_data for free PEBs)..."
			prx126_unmount_rootfs_data
			if prx126_get_ubi_node "rootfs_data" >/dev/null; then
				ubirmvol /dev/ubi0 -N rootfs_data || return 1
			fi
		else
			echo "Resizing ${kernel_vol}/${rootfs_vol} using available UBI PEBs..."
		fi

		if [ "$need_k_resize" -eq 1 ]; then
			if [ -z "$cur_ksize" ]; then
				ubimkvol /dev/ubi0 -N "$kernel_vol" -s "$alloc_ksize" || return 1
			else
				ubirsvol /dev/ubi0 -N "$kernel_vol" -s "$alloc_ksize" || return 1
			fi
		fi
		if [ "$need_r_resize" -eq 1 ]; then
			rootfs_node=$(prx126_get_ubi_node "$rootfs_vol" 2>/dev/null) || rootfs_node=""
			[ -n "$rootfs_node" ] && ubiblock -r "$rootfs_node" 2>/dev/null || true
			if [ -z "$cur_rsize" ]; then
				ubimkvol /dev/ubi0 -N "$rootfs_vol" -s "$alloc_rsize" || return 1
			else
				ubirsvol /dev/ubi0 -N "$rootfs_vol" -s "$alloc_rsize" || return 1
			fi
		fi
		if [ "$need_bc_resize" -eq 1 ]; then
			if [ -z "$cur_bcsize" ]; then
				ubimkvol /dev/ubi0 -N "$bootcore_vol" -s "$bc_write_size" || return 1
			else
				ubirsvol /dev/ubi0 -N "$bootcore_vol" -s "$bc_write_size" || return 1
			fi
		fi
		if ! prx126_get_ubi_node "rootfs_data" >/dev/null; then
			ubimkvol /dev/ubi0 -N rootfs_data -m || return 1
		fi
		prx126_ubi_mknodes
	fi

	kernel_node=$(prx126_get_ubi_node "$kernel_vol") || { echo "FATAL: $kernel_vol not found"; return 1; }
	rootfs_node=$(prx126_get_ubi_node "$rootfs_vol") || { echo "FATAL: $rootfs_vol not found"; return 1; }

	echo "Flashing ${kernel_vol} (${kernel_node}, ${kernel_size} bytes)..."
	ubiupdatevol "$kernel_node" "$kernel_file" || return 1
	rm -f "$kernel_file"

	echo "Releasing ubiblock on ${rootfs_vol} before flashing..."
	ubiblock -r "$rootfs_node" 2>/dev/null || true
	echo "Flashing ${rootfs_vol} (${rootfs_node}, ${rootfs_size} bytes)..."
	ubiupdatevol "$rootfs_node" "$rootfs_file" || return 1
	rm -f "$rootfs_file"

	if [ "$need_bc_write" -eq 1 ]; then
		bootcore_node=$(prx126_get_ubi_node "$bootcore_vol") || { echo "FATAL: $bootcore_vol not found"; return 1; }
		echo "Flashing ${bootcore_vol} (${bootcore_node}, ${bc_write_size} bytes)..."
		ubiupdatevol "$bootcore_node" "$bootcore_file" || return 1
		rm -f "$bootcore_file"
	fi

	data_node=$(prx126_get_ubi_node "rootfs_data")
	if [ -z "$data_node" ]; then
		ubimkvol /dev/ubi0 -N rootfs_data -m || return 1
		prx126_ubi_mknodes
		data_node=$(prx126_get_ubi_node "rootfs_data")
	fi
	if [ -n "$data_node" ]; then
		prx126_unmount_rootfs_data
		if [ -s "$UPGRADE_BACKUP" ]; then
			echo "Restoring config backup into rootfs_data (${data_node})..."
			ubiupdatevol "$data_node" -t
			mkdir -p /tmp/restore_data
			if mount -t ubifs "$data_node" /tmp/restore_data; then
				cp "$UPGRADE_BACKUP" "/tmp/restore_data/$BACKUP_FILE"
				sync
				umount /tmp/restore_data
			else
				echo "WARNING: Failed to mount $data_node for config backup"
			fi
		else
			echo "Truncating rootfs_data (${data_node})..."
			ubiupdatevol "$data_node" -t || true
		fi
	fi

	if command -v fw_setenv >/dev/null 2>&1; then
		local env_script=""
		if command -v fw_printenv >/dev/null 2>&1; then
			local cur_bootcmd new_bootcmd
			cur_bootcmd=$(fw_printenv -n bootcmd 2>/dev/null)
			case "$cur_bootcmd" in
				*"ubi remove rootfs_data"*)
					new_bootcmd=$(printf '%s' "$cur_bootcmd" | sed -E 's/(run[[:space:]]+ubi_init[[:space:]]*;[[:space:]]*)?ubi[[:space:]]+remove[[:space:]]+rootfs_data[[:space:]]*;?[[:space:]]*//g' | sed -E 's/^[[:space:];]+|[[:space:];]+$//g')
					[ -n "$new_bootcmd" ] || new_bootcmd="run flash_flash"
					echo "Sanitizing U-Boot bootcmd -> ${new_bootcmd}"
					env_script="${env_script}bootcmd ${new_bootcmd}
"
					;;
			esac

			local cur_bootdelay
			cur_bootdelay=$(fw_printenv -n bootdelay 2>/dev/null)
			if [ "$cur_bootdelay" = "0" ]; then
				echo "Raising U-Boot bootdelay: 0 -> 5"
				env_script="${env_script}bootdelay 5
"
			fi
		fi
		prx126_arm_trial "$active_bank" "$target_bank" "$env_script" || return 1
	fi

	sync
	echo "PRX126 upgrade to bank ${target_bank} complete (pending boot confirmation)!"
	return 0
}

platform_do_upgrade() {
	local board=$(board_name)

	case "$board" in
	maxlinear,prx126-sfp-pon)
		prx126_do_upgrade "$1"
		;;
	*)
		default_do_upgrade "$1"
		;;
	esac
}
