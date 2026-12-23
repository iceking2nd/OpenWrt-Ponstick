#!/bin/sh
# Run from the repository root after building both root filesystems.
set -eu
umask 022
images=${1:-bin/targets/cortina/saturn-glibc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
staging_dir/host/bin/fsck.erofs --extract="$tmp/ero" "$images"/*-erofs-rootfs.bin
unsquashfs -no-progress -d "$tmp/sq" "$images"/*-squashfs-rootfs.bin \
	sbin lib/upgrade lib/preinit usr/sbin etc/passwd www/luci-static/resources >/dev/null
for root in "$tmp/ero" "$tmp/sq"; do
	# procd drops privileges before executing ubusd.
	grep -q '^ubus:x:81:81:' "$root/etc/passwd"
	for file in sbin sbin/ubusd sbin/saturn-slot; do
		[ "$(stat -c %a "$root/$file")" = 755 ] || {
			echo "$root/$file must have mode 0755" >&2
			exit 1
		}
	done
	for file in fw_printenv fw_setenv ubirmvol ubimkvol; do
		test -x "$root/usr/sbin/$file"
	done
	for file in lib/preinit/79_saturn_overlay lib/upgrade/platform.sh sbin/saturn-slot; do
		cmp "target/linux/cortina/base-files/$file" "$root/$file"
	done
	node tests/saturn/web.js "$root/www/luci-static/resources"
done
echo "Saturn EROFS and SquashFS checks passed"
