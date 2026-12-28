# SPDX-License-Identifier: GPL-2.0-only
# /lib/preinit/79_unit_env_reset — the second half of a reset to defaults (omci-utils-ng, W844 / TASKS #637).
#
# `omng unit_env reset --go` (LuCI's "Perform reset", or the command line) only commits the reset: it writes the marker
# pp_reset=<slot> into the U-Boot environment and the unit restarts. Here, after the failsafe window and before 80_mount_root
# mounts the settings partition, `omng unit_env reset --preinit`:
#   1. without a marker naming THIS slot: returns at once (one read of the boot loader settings);
#   2. writes the reset's boot loader settings in ONE transaction (the GPON identity back to the factory serial, the credentials
#      and our settings removed, the address 192.168.1.1; the calibration, MAC address, console and boot settings kept) and
#      moves the marker to <slot>:2 in the same write;
#   3. erases rootfs_data (every block, read back blank) and leaves fstools' 0xdeadc0de mark, as a freshly written image does;
#   4. deletes the marker.
# mount_root then finds no file system: a temporary overlay this start, the new JFFS2 formatted at its end (fstools `done`).
# Every step can be cut by a power loss and is repeated at the next start; nothing is erased before the settings are written.
# A RAM boot (INITRAMFS=1) never runs it: the marker waits for a flash start of its slot. What it did is in the kernel log
# ("unit_env:") and in /var/run/omci-ng/unit_env_reset.json.

unit_env_reset_preinit() {
	[ -z "$no_boot_job" ] || return 0      # 78_boot_jobs
	/usr/sbin/omng unit_env reset --preinit
	return 0
}

[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main unit_env_reset_preinit
