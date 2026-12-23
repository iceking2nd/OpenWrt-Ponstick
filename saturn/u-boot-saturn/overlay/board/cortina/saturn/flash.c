// SPDX-License-Identifier: GPL-2.0-only
/* Read-only MX35LF1GE4AB boot path. QSPI register sequence follows
 * target/linux/cortina/files-6.18/drivers/spi/spi-ca-qspi.c. */
#include <common.h>
#include <linux/delay.h>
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

/* Single-bit data phase, 4-byte bursts, optional one-byte dummy. Only
 * SET FEATURE can send data, solely for the volatile ECC bit. */
static int transfer(u8 op, u32 addr, int naddr, bool dummy, u8 *p, int len)
{
	bool write = op == 0x1f;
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
		u32 word;

		if (write)
			DATA = *p;
		ret = kick();
		if (ret)
			return ret;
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

	for (i = 0; i < 3000; i++) {
		if (transfer(0x0f, 0xc0, 1, false, status, 1))
			return -EIO;
		if (!(*status & 1))
			return 0;
		udelay(10);
	}
	return -ETIMEDOUT;
}

static int config(u8 value)
{
	u8 v, status;

	if (transfer(0x1f, 0xb0, 1, false, &value, 1) || ready(&status) ||
	    transfer(0x0f, 0xb0, 1, false, &v, 1) || v != value)
		return -EIO;
	return 0;
}

int flash_close(void)
{
	int ret = 0;

	if (!opened)
		return 0;
	if (changed)
		ret = config(saved_cfg);
	if (!stuck) {
		ACCESS = 0;
		EXT = saved_ext;
		TYPE = saved_type;
		START = saved_start;
	}
	opened = false;
	printf("NAND corrected pages: %u\n", corrected);
	return stuck ? -EIO : ret;
}

int flash_open(void)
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
		if (config(saved_cfg | ECC_EN))
			goto bad;
	}
	puts("MX35LF1GE4AB 128 MiB, 2048+64, ECC on\n");
	return 0;
bad:
	flash_close();
	puts("NAND ID, ready or ECC check failed\n");
	return -EIO;
}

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
