// SPDX-License-Identifier: GPL-2.0+
/* PRX126 safe UBI & MTD flashing helpers:
 *   - OpenWrt sysupgrade.bin (tar: kernel + root + optional bootcore)
 *   - MaxLinear/OpenWrt fullimage.img (IH_TYPE_MULTI: kernel + bootcore + rootfs)
 *   - SPL-preserving mtd0 U-Boot update (keeps device's own 0x0000..0xf7ff SPL)
 *   - rootfs_data factory reset
 * Never writes mtd3 (gphyfirmware), mtd4 (calibration), or mtd7 (res). */
#include <config.h>
#include <env.h>
#include <errno.h>
#include <malloc.h>
#include <mtd.h>
#include <stdio.h>
#include <u-boot/crc.h>
#include <ubi_uboot.h>
#undef crc32
#include <asm/unaligned.h>
#include <linux/mtd/mtd.h>
#include <linux/string.h>
#include "boot.h"

#define UIMG_MAGIC	0x27051956U
#define IH_OS_LINUX	5
#define IH_OS_U_BOOT	17
#define IH_ARCH_MIPS	5
#define IH_TYPE_KERNEL	2
#define IH_TYPE_MULTI	4
#define IH_TYPE_FW	5
#define IH_TYPE_FS	7
#define IH_COMP_NONE	0
#define IH_COMP_LZMA	3

static bool ubi_attached;

int prx_ubi_attach(void)
{
	int ret;

	if (ubi_attached)
		return 0;
	mtd_probe_devices();
	ret = ubi_part("system_sw", "2048");
	if (ret) {
		printf("PRX300: ubi_part(system_sw) failed: %d\n", ret);
		return ret;
	}
	ubi_attached = true;
	return 0;
}

void prx_ubi_get_vol_stat(const char *name, struct prx_ubi_vol_stat *st)
{
	struct ubi_volume *vol;

	memset(st, 0, sizeof(*st));
	if (prx_ubi_attach())
		return;
	vol = ubi_find_volume((char *)name);
	if (!vol)
		return;
	st->present = true;
	st->reserved_bytes = (u32)vol->reserved_pebs * (u32)vol->usable_leb_size;
	st->data_bytes = (u32)vol->used_bytes;
}

int prx_ubi_read_vol(const char *name, void *buf, size_t max_len, size_t *out_len)
{
	struct ubi_volume *vol;
	size_t n;
	int ret;

	if (prx_ubi_attach())
		return -EIO;
	vol = ubi_find_volume((char *)name);
	if (!vol)
		return -ENOENT;
	n = (size_t)vol->used_bytes;
	if (!n)
		n = (size_t)vol->reserved_pebs * (size_t)vol->usable_leb_size;
	if (n > max_len)
		return -EFBIG;
	ret = ubi_volume_read((char *)name, buf, 0, n);
	if (ret)
		return ret;
	if (out_len)
		*out_len = n;
	return 0;
}

static bool validate_uimage(const u8 *buf, u32 len, u32 *data_size_out,
			    u32 *load_out, u32 *ep_out, u8 *type_out, u8 *comp_out)
{
	u8 hdr[64];
	u32 hcrc, dsize, dcrc;

	if (len < 64)
		return false;
	if (get_unaligned_be32(buf) != UIMG_MAGIC)
		return false;
	memcpy(hdr, buf, 64);
	hcrc = get_unaligned_be32(hdr + 4);
	memset(hdr + 4, 0, 4);
	if (crc32(0, hdr, 64) != hcrc)
		return false;
	dsize = get_unaligned_be32(buf + 12);
	dcrc = get_unaligned_be32(buf + 24);
	if (dsize == 0 || dsize > len - 64)
		return false;
	if (crc32(0, buf + 64, dsize) != dcrc)
		return false;
	if (data_size_out) *data_size_out = dsize;
	if (load_out)      *load_out = get_unaligned_be32(buf + 16);
	if (ep_out)        *ep_out = get_unaligned_be32(buf + 20);
	if (type_out)      *type_out = buf[30];
	if (comp_out)      *comp_out = buf[31];
	return true;
}

static bool validate_rootfs(const u8 *buf, u32 len)
{
	if (len < 4096)
		return false;
	/* EROFS superblock magic at offset 1024 (0xe0f5e1e2 LE) */
	if (get_unaligned_le32(buf + 1024) == 0xe0f5e1e2U)
		return true;
	/* SquashFS magic "hsqs" (LE) or "sqsh" (BE) */
	if (!memcmp(buf, "hsqs", 4) || !memcmp(buf, "sqsh", 4))
		return true;
	return false;
}

static int ensure_ubi_vol_and_write(const char *name, const u8 *data, u32 len,
				    u32 min_alloc, char *log, size_t log_sz)
{
	struct prx_ubi_vol_stat st;
	u32 alloc = len > min_alloc ? len : min_alloc;
	u8 *verify;
	int ret;

	prx_ubi_get_vol_stat(name, &st);
	if (!st.present || st.reserved_bytes < len) {
		if (st.present) {
			ret = ubi_remove_vol((char *)name);
			if (ret) {
				snprintf(log, log_sz, "ubi_remove_vol(%s) failed: %d", name, ret);
				return ret;
			}
		}
		ret = ubi_create_vol((char *)name, alloc, true, UBI_VOL_NUM_AUTO, false);
		if (ret == -ENOSPC) {
			/* Reclaim space from rootfs_data, then recreate rootfs_data after */
			if (ubi_find_volume("rootfs_data"))
				ubi_remove_vol("rootfs_data");
			ret = ubi_create_vol((char *)name, alloc, true, UBI_VOL_NUM_AUTO, false);
		}
		if (ret) {
			snprintf(log, log_sz, "ubi_create_vol(%s, %u) failed: %d", name, alloc, ret);
			return ret;
		}
	}

	ret = ubi_volume_write((char *)name, (void *)data, 0, len);
	if (ret) {
		snprintf(log, log_sz, "ubi_volume_write(%s, %u) failed: %d", name, len, ret);
		return ret;
	}

	/* Readback CRC32 verification */
	verify = malloc(len);
	if (verify) {
		ret = ubi_volume_read((char *)name, verify, 0, len);
		if (ret || crc32(0, verify, len) != crc32(0, data, len)) {
			free(verify);
			snprintf(log, log_sz, "Readback CRC mismatch on UBI volume %s", name);
			return -EIO;
		}
		free(verify);
	}
	return 0;
}

static void ensure_rootfs_data_exists(void)
{
	if (!ubi_find_volume("rootfs_data")) {
		/* Create 32 MiB (or remaining space if smaller) dynamic volume */
		if (ubi_create_vol("rootfs_data", 32 * 1024 * 1024, true,
				   UBI_VOL_NUM_AUTO, false))
			ubi_create_vol("rootfs_data", 0, true,
				       UBI_VOL_NUM_AUTO, false);
	}
}

static int arm_trial_boot(char target_bank, char *log, size_t log_sz)
{
	char prev = prx_get_commit_bank();
	char tstr[2] = { target_bank, '\0' };
	char pstr[2] = { prev, '\0' };
	char vkey[16];

	snprintf(vkey, sizeof(vkey), "img_valid%c", target_bank);
	env_set(vkey, "true");
	snprintf(vkey, sizeof(vkey), "img_valid%c", prev);
	env_set(vkey, "true");
	env_set("commit_bank", pstr);
	env_set("img_activate", tstr);
	env_set("upgrade_available", "1");
	env_set("bootcount", "0");
	if (env_save()) {
		snprintf(log, log_sz, "Failed to save U-Boot environment");
		return -EIO;
	}
	return 0;
}

/* Parse octal field in POSIX ustar header */
static u64 parse_tar_octal(const u8 *p, size_t n)
{
	u64 v = 0;
	size_t i;

	for (i = 0; i < n && p[i]; i++) {
		if (p[i] == ' ')
			continue;
		if (p[i] < '0' || p[i] > '7')
			break;
		v = (v << 3) | (u64)(p[i] - '0');
	}
	return v;
}

static bool ends_with(const char *s, const char *suf)
{
	size_t sl = strlen(s), sufl = strlen(suf);

	return sl >= sufl && !strcmp(s + sl - sufl, suf);
}

int prx_flash_sysupgrade(const u8 *buf, u32 len, char target_bank,
			 char *log, size_t log_sz)
{
	const u8 *k_ptr = NULL, *r_ptr = NULL, *bc_ptr = NULL;
	u32 k_len = 0, r_len = 0, bc_len = 0;
	u32 off = 0;
	char kvol[16], rvol[16], bcvol[16], bcsrc[16];
	int ret;

	if (target_bank != 'A' && target_bank != 'B')
		target_bank = prx_get_active_bank() == 'A' ? 'B' : 'A';

	/* Walk POSIX ustar tar entries in RAM */
	while (off + 512 <= len) {
		const u8 *hdr = buf + off;
		char name[101];
		u64 fsz;
		u32 sum_stored, sum_calc = 0, i;

		/* Two zero blocks mark end of archive */
		for (i = 0; i < 512 && hdr[i] == 0; i++)
			;
		if (i == 512)
			break;

		sum_stored = (u32)parse_tar_octal(hdr + 148, 8);
		for (i = 0; i < 512; i++)
			sum_calc += (i >= 148 && i < 156) ? ' ' : hdr[i];
		if (sum_calc != sum_stored) {
			snprintf(log, log_sz, "Invalid tar header checksum at offset 0x%x", off);
			return -EINVAL;
		}

		memcpy(name, hdr, 100);
		name[100] = '\0';
		fsz = parse_tar_octal(hdr + 124, 12);
		off += 512;
		if (fsz > len - off) {
			snprintf(log, log_sz, "Truncated tar entry '%s'", name);
			return -EINVAL;
		}

		if (hdr[156] == '0' || hdr[156] == '\0') {
			if (ends_with(name, "/kernel") || ends_with(name, "/kernel.bin")) {
				k_ptr = buf + off;
				k_len = (u32)fsz;
			} else if (ends_with(name, "/root") || ends_with(name, "/rootfs.img")) {
				r_ptr = buf + off;
				r_len = (u32)fsz;
			} else if (ends_with(name, "/bootcore") || ends_with(name, "/bootcore.uimg")) {
				bc_ptr = buf + off;
				bc_len = (u32)fsz;
			}
		}
		off += (u32)((fsz + 511) & ~511ULL);
	}

	if (!k_ptr || !r_ptr) {
		snprintf(log, log_sz, "sysupgrade tar missing kernel or rootfs");
		return -EINVAL;
	}
	if (!validate_uimage(k_ptr, k_len, NULL, NULL, NULL, NULL, NULL)) {
		snprintf(log, log_sz, "Invalid kernel uImage header/CRC inside sysupgrade");
		return -EINVAL;
	}
	if (!validate_rootfs(r_ptr, r_len)) {
		snprintf(log, log_sz, "Invalid rootfs (expected EROFS or SquashFS) inside sysupgrade");
		return -EINVAL;
	}
	if (bc_ptr && !validate_uimage(bc_ptr, bc_len, NULL, NULL, NULL, NULL, NULL)) {
		snprintf(log, log_sz, "Invalid bootcore uImage header/CRC inside sysupgrade");
		return -EINVAL;
	}

	if (prx_ubi_attach()) {
		snprintf(log, log_sz, "Failed to attach UBI system_sw");
		return -EIO;
	}

	snprintf(kvol, sizeof(kvol), "kernel%c", target_bank);
	snprintf(rvol, sizeof(rvol), "rootfs%c", target_bank);
	snprintf(bcvol, sizeof(bcvol), "bootcore%c", target_bank);
	snprintf(bcsrc, sizeof(bcsrc), "bootcore%c", target_bank == 'A' ? 'B' : 'A');

	ret = ensure_ubi_vol_and_write(kvol, k_ptr, k_len, PRX_MIN_KERNEL_VOL, log, log_sz);
	if (ret)
		return ret;
	ret = ensure_ubi_vol_and_write(rvol, r_ptr, r_len, PRX_MIN_ROOTFS_VOL, log, log_sz);
	if (ret)
		return ret;

	if (bc_ptr && bc_len > 0) {
		ret = ensure_ubi_vol_and_write(bcvol, bc_ptr, bc_len, 256 * 1024, log, log_sz);
		if (ret)
			return ret;
	} else {
		struct prx_ubi_vol_stat st;

		prx_ubi_get_vol_stat(bcvol, &st);
		if (!st.present || !st.data_bytes) {
			u8 *tmp = malloc(PRX_BOOTCORE_MAX);
			size_t got = 0;

			if (tmp && !prx_ubi_read_vol(bcsrc, tmp, PRX_BOOTCORE_MAX, &got) && got > 0)
				(void)ensure_ubi_vol_and_write(bcvol, tmp, (u32)got, 256 * 1024, log, log_sz);
			free(tmp);
		}
	}

	ensure_rootfs_data_exists();
	ret = arm_trial_boot(target_bank, log, log_sz);
	if (ret)
		return ret;

	snprintf(log, log_sz,
		 "Flashed OpenWrt sysupgrade to Bank %c (kernel=%u B, rootfs=%u B, bootcore=%u B) + CRC verified. Trial-boot armed.",
		 target_bank, k_len, r_len, bc_len);
	return 0;
}

int prx_flash_fullimage(const u8 *buf, u32 len, char target_bank,
			char *log, size_t log_sz)
{
	u32 outer_dsize = 0;
	u8 outer_type = 0;
	const u8 *p, *end;
	const u8 *k_ptr = NULL, *r_ptr = NULL, *bc_ptr = NULL;
	u32 k_len = 0, r_len = 0, bc_len = 0;
	char kvol[16], rvol[16], bcvol[16];
	int ret;

	if (!validate_uimage(buf, len, &outer_dsize, NULL, NULL, &outer_type, NULL) ||
	    outer_type != IH_TYPE_MULTI) {
		snprintf(log, log_sz, "Invalid fullimage outer multi-uImage header/CRC");
		return -EINVAL;
	}

	if (target_bank != 'A' && target_bank != 'B')
		target_bank = prx_get_active_bank() == 'A' ? 'B' : 'A';

	/* PRX300 fullimage packs concatenated sub-uImages inside the outer payload
	 * (optionally prefixed by a 0-terminated size table if standard IH_TYPE_MULTI). */
	p = buf + 64;
	end = buf + 64 + outer_dsize;
	if (end - p >= 8 && get_unaligned_be32(p) != UIMG_MAGIC) {
		/* Skip standard IH_TYPE_MULTI size table ending in 0 */
		while (p + 4 <= end && get_unaligned_be32(p) != 0)
			p += 4;
		if (p + 4 <= end)
			p += 4;
	}

	while (p + 64 <= end) {
		u32 sub_dsize = 0, sub_total;
		u8 sub_type = 0;
		char sub_name[33];

		if (get_unaligned_be32(p) != UIMG_MAGIC) {
			p += 4;
			continue;
		}
		if (!validate_uimage(p, (u32)(end - p), &sub_dsize, NULL, NULL, &sub_type, NULL)) {
			snprintf(log, log_sz, "Corrupted sub-uImage inside fullimage");
			return -EINVAL;
		}
		memcpy(sub_name, p + 32, 32);
		sub_name[32] = '\0';
		sub_total = 64 + sub_dsize;

		if (sub_type == IH_TYPE_FS) {
			/* RootFS payload starts after its 64-byte wrapper header */
			r_ptr = p + 64;
			r_len = sub_dsize;
		} else if (strstr(sub_name, "Bootcore") || strstr(sub_name, "bootcore") ||
			   strstr(sub_name, "4Kec") || (k_ptr && sub_total < 512 * 1024)) {
			bc_ptr = p;
			bc_len = sub_total;
		} else if (sub_type == IH_TYPE_KERNEL && !k_ptr) {
			k_ptr = p;
			k_len = sub_total;
		}

		p += sub_total;
	}

	if (!k_ptr || !r_ptr) {
		snprintf(log, log_sz, "fullimage missing kernel or rootfs sub-image");
		return -EINVAL;
	}
	if (!validate_rootfs(r_ptr, r_len)) {
		snprintf(log, log_sz, "Invalid rootfs payload inside fullimage");
		return -EINVAL;
	}
	if (prx_ubi_attach()) {
		snprintf(log, log_sz, "Failed to attach UBI system_sw");
		return -EIO;
	}

	snprintf(kvol, sizeof(kvol), "kernel%c", target_bank);
	snprintf(rvol, sizeof(rvol), "rootfs%c", target_bank);
	snprintf(bcvol, sizeof(bcvol), "bootcore%c", target_bank);

	ret = ensure_ubi_vol_and_write(kvol, k_ptr, k_len, PRX_MIN_KERNEL_VOL, log, log_sz);
	if (ret)
		return ret;
	ret = ensure_ubi_vol_and_write(rvol, r_ptr, r_len, PRX_MIN_ROOTFS_VOL, log, log_sz);
	if (ret)
		return ret;
	if (bc_ptr && bc_len > 0) {
		ret = ensure_ubi_vol_and_write(bcvol, bc_ptr, bc_len, 256 * 1024, log, log_sz);
		if (ret)
			return ret;
	}

	ensure_rootfs_data_exists();
	ret = arm_trial_boot(target_bank, log, log_sz);
	if (ret)
		return ret;

	snprintf(log, log_sz,
		 "Flashed fullimage to Bank %c (kernel=%u B, rootfs=%u B, bootcore=%u B) + CRC verified. Trial-boot armed.",
		 target_bank, k_len, r_len, bc_len);
	return 0;
}

static bool valid_prx_spl(const u8 *spl)
{
	/* PRX300 BootROM CH header magic at offset 0x08 (0xaa0055ff) */
	return get_unaligned_be32(spl + 8) == 0xaa0055ffU;
}

static bool valid_prx_uboot_uimage(const u8 *buf, u32 len)
{
	u32 dsize = 0, load = 0, ep = 0;
	u8 type = 0, comp = 0;

	if (len > PRX_MAX_UBOOT_UIMG)
		return false;
	if (!validate_uimage(buf, len, &dsize, &load, &ep, &type, &comp))
		return false;
	if (load != CONFIG_TEXT_BASE || ep != CONFIG_TEXT_BASE)
		return false;
	if ((buf[28] != IH_OS_LINUX && buf[28] != IH_OS_U_BOOT) ||
	    buf[29] != IH_ARCH_MIPS ||
	    type != IH_TYPE_FW || comp != IH_COMP_LZMA)
		return false;
	return true;
}

int prx_flash_uboot(const u8 *buf, u32 len, char *log, size_t log_sz)
{
	struct mtd_info *mtd;
	struct erase_info ei;
	u8 *img = NULL, *verify = NULL;
	size_t retlen = 0;
	u32 write_len;
	int ret;

	mtd_probe_devices();
	mtd = get_mtd_device_nm("uboot");
	if (IS_ERR_OR_NULL(mtd)) {
		snprintf(log, log_sz, "MTD partition 'uboot' (mtd0) not found");
		return -ENODEV;
	}

	img = malloc(PRX_MTD0_SIZE);
	verify = malloc(PRX_MTD0_SIZE);
	if (!img || !verify) {
		free(img);
		free(verify);
		put_mtd_device(mtd);
		snprintf(log, log_sz, "Out of memory preparing mtd0 image");
		return -ENOMEM;
	}
	memset(img, 0xff, PRX_MTD0_SIZE);

	if (valid_prx_uboot_uimage(buf, len)) {
		/* Preserve this stick's own 62 KiB SPL (0x0000..0xf7ff) verbatim! */
		ret = mtd_read(mtd, 0, PRX_SPL_SIZE, &retlen, img);
		if ((ret && ret != -EUCLEAN) || retlen != PRX_SPL_SIZE || !valid_prx_spl(img)) {
			snprintf(log, log_sz, "Existing mtd0 SPL invalid or unreadable; aborting to prevent brick");
			ret = -EIO;
			goto out;
		}
		memcpy(img + PRX_SPL_SIZE, buf, len);
		write_len = (PRX_SPL_SIZE + len + mtd->writesize - 1) & ~(mtd->writesize - 1);
	} else if (len > PRX_SPL_SIZE + 64 && len <= PRX_MTD0_SIZE &&
		   valid_prx_spl(buf) &&
		   valid_prx_uboot_uimage(buf + PRX_SPL_SIZE, len - PRX_SPL_SIZE)) {
		memcpy(img, buf, len);
		write_len = (len + mtd->writesize - 1) & ~(mtd->writesize - 1);
	} else {
		snprintf(log, log_sz,
			 "Rejected: not a valid PRX126 U-Boot uImage (0xa0400000 LZMA) or full mtd0 binary");
		ret = -EINVAL;
		goto out;
	}

	memset(&ei, 0, sizeof(ei));
	ei.mtd = mtd;
	ei.addr = 0;
	ei.len = (write_len + mtd->erasesize - 1) & ~(mtd->erasesize - 1);
	ret = mtd_erase(mtd, &ei);
	if (ret) {
		snprintf(log, log_sz, "mtd0 erase failed: %d", ret);
		goto out;
	}

	ret = mtd_write(mtd, 0, write_len, &retlen, img);
	if (ret || retlen != write_len) {
		snprintf(log, log_sz, "mtd0 write failed: %d", ret);
		ret = ret ? ret : -EIO;
		goto out;
	}

	ret = mtd_read(mtd, 0, write_len, &retlen, verify);
	if ((ret && ret != -EUCLEAN) || retlen != write_len || memcmp(verify, img, write_len)) {
		snprintf(log, log_sz, "mtd0 readback verification failed!");
		ret = -EIO;
		goto out;
	}

	snprintf(log, log_sz,
		 "Updated mtd0 U-Boot (%u bytes, original 62 KiB SPL preserved & verified).",
		 write_len);
	ret = 0;
out:
	free(img);
	free(verify);
	put_mtd_device(mtd);
	return ret;
}

int prx_reset_rootfs_data(char *log, size_t log_sz)
{
	int ret;

	if (prx_ubi_attach()) {
		snprintf(log, log_sz, "Failed to attach UBI system_sw");
		return -EIO;
	}
	if (ubi_find_volume("rootfs_data")) {
		ret = ubi_remove_vol("rootfs_data");
		if (ret) {
			snprintf(log, log_sz, "Failed to remove rootfs_data: %d", ret);
			return ret;
		}
	}
	ret = ubi_create_vol("rootfs_data", 32 * 1024 * 1024, true, UBI_VOL_NUM_AUTO, false);
	if (ret)
		ret = ubi_create_vol("rootfs_data", 0, true, UBI_VOL_NUM_AUTO, false);
	if (ret) {
		snprintf(log, log_sz, "Failed to recreate rootfs_data: %d", ret);
		return ret;
	}
	snprintf(log, log_sz, "Reset rootfs_data UBI volume (OpenWrt will format clean /overlay on boot).");
	return 0;
}
