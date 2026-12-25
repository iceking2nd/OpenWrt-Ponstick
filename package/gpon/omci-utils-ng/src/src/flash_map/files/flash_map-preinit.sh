# SPDX-License-Identifier: GPL-2.0-only
# /lib/preinit/79_flash_layout — the second half of moving the image0 / image1 boundary down (a shrink: back to the factory
# layout, or from the single-slot layout back to two slots). omci-utils-ng, W950 (src/flash_map/fm.h).
#
# `omng flash_map layout run --go` (the GPON › Flash page) kept this module's settings as a file in the overlay and wrote the
# marker pp_layout=shrink:<boundary>:1:<length>:<crc> into the U-Boot environment (with image1 marked not bootable); the module
# then restarted. Here, after the failsafe window and before 80_mount_root mounts the settings partition, `omng flash_map preinit`:
#   start 1 (marker phase 1, the old layout still in place): reads the settings back from the old overlay (its JFFS2 mounted
#     read-only), keeps a copy in erase blocks outside the new image0 that cost the old layout nothing, writes the new layout's
#     boot loader settings and the marker's phase 2 in ONE transaction, and restarts at once;
#   start 2 (marker phase 2, the new layout in place): erases the settings partition, writes the kept settings there as OpenWrt's
#     sysupgrade does (sysupgrade.tgz in a JFFS2 node, then the 0xdeadc0de end mark), removes the marker; 80_mount_root then
#     restores the settings ("- config restore -").
# A power loss at any step leaves a module that starts: before the layout write the old layout starts (the step is repeated,
# or the change is withdrawn when the settings cannot be read); after it the new one (start 2 is repeated). A step that FAILS
# is never retried (W1039): in start 1 the change is withdrawn (the old layout and its settings, the kept file removed); in
# start 2 the settings partition gets the end mark alone (default settings) — so no marker is left to refuse every flash job.
# Settings too big for the new, smaller settings partition (with the room their restore needs) are refused before the change
# starts; a marker written without that rule is withdrawn in start 1. Without a marker it returns after one read of the boot
# loader settings. A RAM boot (INITRAMFS=1) never runs it. What it did is in the kernel
# log ("flash_map:").

flash_map_preinit() {
	[ -z "$no_boot_job" ] || return 0      # 78_boot_jobs
	/usr/sbin/omng flash_map preinit
	return 0
}

[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main flash_map_preinit
