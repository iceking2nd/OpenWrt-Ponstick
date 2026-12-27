// SPDX-License-Identifier: GPL-2.0-only
/* MX35LF1GE4AB QSPI driver. QSPI register sequence follows
 * target/linux/cortina/files-6.18/drivers/spi/spi-ca-qspi.c.
 * Writes are compiled only for BL33 and restricted to mtd1/mtd11 env blocks. */
#include <config.h>
#include <errno.h>
#include <stdio.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include "boot.h"

#define REG(off) (*(volatile u32 *)(0xb2223000UL + (off)))
#define TYPE REG(0x0c)
#define START REG(0x10)
#define ACCESS REG(0x30)
#define EXT REG(0x34)
#define ADDRESS REG(0x38)
#define DATA REG(0x3c)
#define REQUEST BIT(1)
#define WRITE_DATA BIT(9)
#define ECC_EN BIT(4)

static u32 saved_type, saved_start, saved_ext, corrected;
static u8 saved_cfg;
static bool changed, opened, stuck;

static int kick(void)
{
	int i;

	START |= REQUEST;
	for (i = 0; i < 30000; i++) {
		if (!(START & REQUEST))
			return 0;
		udelay(1);
	}
	stuck = true;
	puts("QSPI timeout\n");
	return -ETIMEDOUT;
}

/* Single-bit data phase, 4-byte bursts, optional one-byte dummy. */
static int transfer(u8 op, u32 addr, int naddr, bool dummy, u8 *p, int len)
{
	bool write = op == 0x1f || op == 0x02;
	bool burst = len > 4;
	int ret;

	if (stuck)
		return -EIO;
	ACCESS = 0xf00 | op | (burst ? BIT(13) : 0);
	EXT = BIT(31) | ((dummy ? 7U : 63U) << 24) |
	      ((naddr ? naddr - 1U : 7U) << 21) |
	      ((burst ? 3U : len - 1U) << 8) | op;
	START = (START & ~WRITE_DATA) | (write ? WRITE_DATA : 0);
	if (naddr)
		ADDRESS = addr;
	while (len) {
		int n = min(len, 4);
		u32 word = 0;

		if (write) {
			memcpy(&word, p, n);
			DATA = word;
		}
		ret = kick();
		if (ret) {
			ACCESS = 0;
			return ret;
		}
		if (!write) {
			word = DATA;
			memcpy(p, &word, n);
		}
		len -= n;
		p += n;
	}
	ACCESS = 0;
	return 0;
}

static int ready(u8 *status)
{
	int i;

	for (i = 0; i < 5000; i++) {
		if (transfer(0x0f, 0xc0, 1, false, status, 1))
			return -EIO;
		if (!(*status & 1))
			return 0;
		udelay(10);
	}
	return -ETIMEDOUT;
}

static int set_feature(u8 reg, u8 value)
{
	u8 v, status;

	if (transfer(0x1f, reg, 1, false, &value, 1) || ready(&status) ||
	    transfer(0x0f, reg, 1, false, &v, 1) || v != value)
		return -EIO;
	return 0;
}

static int do_flash_close(bool quiet)
{
	int ret = 0;

	if (!opened)
		return 0;
	if (changed)
		ret = set_feature(0xb0, saved_cfg);
	if (!stuck) {
		ACCESS = 0;
		EXT = saved_ext;
		TYPE = saved_type;
		START = saved_start;
	}
	opened = false;
	if (!quiet)
		printf("NAND corrected pages: %u\n", corrected);
	return stuck ? -EIO : ret;
}

int flash_close(void) { return do_flash_close(false); }
int flash_close_quiet(void) { return do_flash_close(true); }

static int do_flash_open(bool quiet)
{
	u8 id[2], status;

	if (opened || stuck || (START & REQUEST))
		return -EBUSY;
	saved_start = START;
	saved_ext = EXT;
	saved_type = TYPE;
	changed = false;
	opened = true;
	corrected = 0;
	/* READID with 8 dummy clocks gives c2 12 (stock raw ID 0x12c200). */
	if (transfer(0x9f, 0, 0, true, id, 2) ||
	    id[0] != 0xc2 || id[1] != 0x12 || ready(&status) ||
	    transfer(0x0f, 0xb0, 1, false, &saved_cfg, 1) ||
	    (saved_cfg & BIT(6)))
		goto bad;
	if (!(saved_cfg & ECC_EN)) {
		changed = true;
		if (set_feature(0xb0, saved_cfg | ECC_EN))
			goto bad;
	}
	if (!quiet)
		puts("MX35LF1GE4AB 128 MiB, 2048+64, ECC on\n");
	return 0;
bad:
	do_flash_close(quiet);
	if (!quiet)
		puts("NAND ID, ready or ECC check failed\n");
	return -EIO;
}

int flash_open(void) { return do_flash_open(false); }
int flash_open_quiet(void) { return do_flash_open(true); }

static int read_page(u32 page, u8 *dst)
{
	u8 status, marker;

	ACCESS = 0x513; /* PAGE READ, 3-byte row */
	TYPE &= ~0x600U;
	ADDRESS = page;
	if (kick())
		return -EIO;
	udelay(10);
	if (ready(&status))
		return -ETIMEDOUT;
	if (status & BIT(5)) {
		printf("Uncorrectable ECC or invalid status, page %u\n", page);
		return -EBADMSG;
	}
	if (status & BIT(4))
		corrected++;
	/* Never shift a fixed OpenWrt partition around a bad block. */
	if (!(page % 64)) {
		if (transfer(0x03, NAND_PAGE, 2, true, &marker, 1) || marker != 0xff) {
			printf("Bad block at page %u\n", page);
			return -EIO;
		}
	}
	return transfer(0x03, 0, 2, true, dst, NAND_PAGE);
}

int flash_read(u32 offset, void *dest, u32 size)
{
	u8 *p = dest;

	if (!opened || offset >= 0x8000000 || size > 0x8000000 - offset ||
	    (offset | size) % NAND_PAGE)
		return -EINVAL;
	while (size) {
		int ret = read_page(offset / NAND_PAGE, p);

		if (ret)
			return ret;
		offset += NAND_PAGE;
		p += NAND_PAGE;
		size -= NAND_PAGE;
	}
	return 0;
}

#ifdef CONFIG_SATURN_BL33
static int cmd_only(u8 op)
{
	if (stuck)
		return -EIO;
	ACCESS = op;
	if (kick())
		return -EIO;
	udelay(10);
	return 0;
}

static int cmd_row(u8 op, u32 page)
{
	if (stuck)
		return -EIO;
	ACCESS = 0x500U | op;
	TYPE &= ~0x600U;
	ADDRESS = page;
	if (kick())
		return -EIO;
	udelay(10);
	return 0;
}

static bool write_allowed(u32 offset, u32 len)
{
	static const struct { u32 start, max_len; } allow[] = {
		{ 0x0400000U, ERASE_SIZE },  /* mtd1: uboot-env (block 0 only) */
		{ 0x0600000U, 0x0600000U },  /* mtd3: KernelA */
		{ 0x0c00000U, 0x2800000U },  /* mtd4: RootfsA */
		{ 0x3500000U, 0x0600000U },  /* mtd6: KernelB */
		{ 0x3b00000U, 0x2800000U },  /* mtd7: RootfsB */
		{ 0x7900000U, ERASE_SIZE },  /* mtd11: uboot-env2 (block 0 only) */
		{ 0x7a00000U, 0x0100000U },  /* mtd12: uboot2 primary */
		{ 0x7b00000U, 0x0100000U },  /* mtd12: uboot2 backup */
	};
	int i;

	if (!len || (offset % ERASE_SIZE))
		return false;
	for (i = 0; i < ARRAY_SIZE(allow); i++) {
		if (offset == allow[i].start && len <= allow[i].max_len)
			return true;
	}
	return false;
}

int flash_write_region(u32 offset, u32 part_limit, const void *src, u32 len,
		       void *verify_buf)
{
	const u8 *p = src;
	u8 status, marker, lock = 0;
	u8 pad_page[NAND_PAGE];
	bool unlocked = false;
	u32 pos = 0;
	int ret = -EIO;

	if (!opened || !len || len > part_limit || !write_allowed(offset, len))
		return -EACCES;
	if (transfer(0x0f, 0xa0, 1, false, &lock, 1))
		return -EIO;
	if (lock & 0x38) {
		if (set_feature(0xa0, lock & ~0x38))
			return -EIO;
		unlocked = true;
	}
	while (pos < len) {
		u32 blk_off = offset + pos;
		u32 base_page = blk_off / NAND_PAGE;
		u32 chunk = min(len - pos, ERASE_SIZE);
		u32 pages = (chunk + NAND_PAGE - 1) / NAND_PAGE;
		u32 i;

		/* Never erase or program a factory-marked bad block. */
		if (cmd_row(0x13, base_page) || ready(&status) ||
		    transfer(0x03, NAND_PAGE, 2, true, &marker, 1) ||
		    marker != 0xff)
			goto out;
		if (cmd_only(0x06) || cmd_row(0xd8, base_page) ||
		    ready(&status) || (status & BIT(2)))
			goto out;
		for (i = 0; i < pages; i++) {
			u32 off_in_blk = i * NAND_PAGE;
			u32 plen = min(chunk - off_in_blk, NAND_PAGE);
			const u8 *pg = p + pos + off_in_blk;

			if (plen < NAND_PAGE) {
				memcpy(pad_page, pg, plen);
				memset(pad_page + plen, 0xff, NAND_PAGE - plen);
				pg = pad_page;
			}
			if (cmd_only(0x06) ||
			    transfer(0x02, 0, 2, false, (u8 *)pg, NAND_PAGE) ||
			    cmd_row(0x10, base_page + i) || ready(&status) ||
			    (status & BIT(3)))
				goto out;
		}
		if (flash_read(blk_off, verify_buf, pages * NAND_PAGE) ||
		    memcmp(verify_buf, p + pos, chunk))
			goto out;
		pos += chunk;
	}
	ret = 0;
out:
	if (unlocked)
		set_feature(0xa0, lock);
	return ret;
}

int flash_write_env_block(u32 offset, const void *src, void *verify_buf)
{
	if (offset != 0x400000U && offset != 0x7900000U)
		return -EACCES;
	return flash_write_region(offset, ERASE_SIZE, src, ERASE_SIZE, verify_buf);
}
#endif
