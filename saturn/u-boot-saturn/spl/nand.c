// SPDX-License-Identifier: GPL-2.0-only
/* Saturn QSPI, based on overlay/board/cortina/saturn/flash.c.
 * All opcodes are fixed. Require the existing ECC configuration. */
#include "loader.h"

#define REG(x) (*(volatile uint32_t *)(0xb2223000u + (x)))
#define TYPE REG(0x0c)
#define START REG(0x10)
#define ACCESS REG(0x30)
#define EXT REG(0x34)
#define ADDRESS REG(0x38)
#define DATA REG(0x3c)
#define PAGE 2048
#define TRY(op) do { int err_ = (op); if (err_) return err_; } while (0)

static int kick(void)
{
	__asm__ volatile("sync" ::: "memory");
	START |= 2;
	for (unsigned i = 0; i < 30000; i++) {
		if (!(START & 2))
			return 0;
		TRY(spl_delay(1));
	}
	return QSPI_TIMEOUT;
}

static int transfer(unsigned op, unsigned addr, unsigned naddr, unsigned dummy,
		    uint8_t *dst, unsigned len)
{
	ACCESS = 0xf00 | op | (len > 4 ? 0x2000 : 0);
	EXT = 0x80000000u | ((dummy ? 7u : 63u) << 24) |
	      ((naddr ? naddr - 1 : 7u) << 21) |
	      ((len > 4 ? 3u : len - 1) << 8) | op;
	if (naddr)
		ADDRESS = addr;
	while (len) {
		TRY(kick());
		uint32_t word = DATA;
		for (unsigned n = 0; n < 4 && len; n++, len--) {
			*dst++ = word;
			word >>= 8;
		}
	}
	ACCESS = 0;
	return 0;
}

static int ready(uint8_t *status)
{
	for (unsigned i = 0; i < 3000; i++) {
		TRY(transfer(0x0f, 0xc0, 1, 0, status, 1));
		if (!(*status & 1))
			return 0;
		TRY(spl_delay(10));
	}
	return NAND_BUSY;
}

static int read_pages(uint8_t *dst, volatile uint32_t *corrected)
{
	uint8_t id[2], status, cfg, marker;

	TRY(ready(&status));
	TRY(transfer(0x9f, 0, 0, 1, id, 2));
	if (id[0] != 0xc2 || id[1] != 0x12)
		return NAND_ID;
	TRY(transfer(0x0f, 0xb0, 1, 0, &cfg, 1));
	if ((cfg & 0x50) != 0x10)
		return NAND_CONFIG;
	for (unsigned page = 0; page < SNAPSHOT_SIZE / PAGE; page++) {
		ACCESS = 0x513;
		TYPE &= ~0x600u;
		ADDRESS = page;
		TRY(kick());
		TRY(spl_delay(10));
		TRY(ready(&status));
		if (status & 0x20)
			return NAND_ECC;
		if (status & 0x10)
			(*corrected)++;
		if (!(page % 64)) {
			TRY(transfer(3, PAGE, 2, 1, &marker, 1));
			if (marker != 0xff)
				return NAND_BAD;
		}
		TRY(transfer(3, 0, 2, 1, dst + page * PAGE, PAGE));
	}
	return 0;
}

int nand_snapshot(uint8_t *dst, volatile uint32_t *corrected)
{
	uint32_t start = START, type = TYPE, ext = EXT, addr = ADDRESS, access = ACCESS;

	if (start & 2)
		return QSPI_TIMEOUT;
	START = start & ~0x200u;
	int rc = read_pages(dst, corrected);
	if (!(START & 2)) {
		ACCESS = access;
		EXT = ext;
		ADDRESS = addr;
		TYPE = type;
		START = start;
	}
	return rc;
}
