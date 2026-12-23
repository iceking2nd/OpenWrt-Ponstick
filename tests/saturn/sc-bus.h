// SPDX-License-Identifier: GPL-2.0-only
#include "ca_saturn_sc.h"

/* Model just the CA8271S indirect bank zero windows. Other writes fail. */
struct bus {
	__u32 map[2], map1[2], latch[2], cfg[2][7], map_stall[2];
	__u32 table[2][20], window[2][20];
	unsigned int write_masks[2], commands, fail, mismatch, stall[2], live, disabled;
};

static int window(unsigned int addr, unsigned int *idx)
{
	int d = addr >= 0x1578;
	unsigned int base = d ? 0x1578 : 0x1438;

	assert(addr >= base && addr <= base + 0x50 && !(addr & 3));
	*idx = (addr - base) / 4;
	return d;
}

static const unsigned regs[] = { 0x148c, 0x1490, 0x1494, 0x1498, 0x14d8, 0x14dc, 0x1430 };

static __u32 read_reg(void *ctx, unsigned int addr)
{
	struct bus *b = ctx;
	unsigned int i;
	if (addr == 0x1434)
		return !b->disabled;
	if (addr == 0x1010 || addr == 0x1014)
		return b->live;
	int d = addr >= 0x1570;
	unsigned off = addr - d * 0x140;
	if (off == 0x14ec)
		return b->map_stall[d];
	if (off == 0x14f0)
		return b->latch[d];
	for (i = 0; i < 7; i++)
		if (off == regs[i])
			return b->cfg[d][i];
	d = window(addr, &i);
	if (!i)
		return b->stall[d] != 0;
	assert(i <= 20);
	return b->window[d][i-1] ^ (i == 1 && b->commands == b->mismatch);
}

static void write_reg(void *ctx, unsigned int addr, __u32 val)
{
	struct bus *b = ctx;
	unsigned int i;
	int d = addr >= 0x1570;
	unsigned off = addr - d * 0x140;
	if (off == 0x14ec) {
		__u32 *row = (val & 1) ? &b->map1[d] : &b->map[d];
		val &= ~1U;
		assert(!b->map_stall[d]);
		if (val == 0x80000000)
			b->latch[d] = *row;
		else {
			assert(val == 0xc0000000);
			*row = b->latch[d];
		}
		if (++b->commands == b->fail)
			b->map_stall[d] = 0x80000000;
		return;
	}
	if (off == 0x14f0) {
		b->latch[d] = val;
		return;
	}
	for (i = 0; i < 7; i++)
		if (off == regs[i]) {
			b->cfg[d][i] = val;
			return;
		}
	d = window(addr, &i);
	assert(!b->stall[d]);
	if (i) {
		assert(i <= 20);
		b->window[d][i-1] = val;
		return;
	}
	assert(val == 1 || val == 3);
	if (val == 1) {
		memcpy(b->window[d], b->table[d], sizeof(b->window[d]));
	} else {
		unsigned m = b->window[d][19];
		b->write_masks[d] |= m;
		assert(m && !(m & ~0x3fff) && (d || !(m & 0x80)));
		for (i = 0; i < 16; i++)
			if (m & (1U << (i / 4)))
				b->table[d][i] = b->window[d][i];
		if (m & 32)
			b->table[d][16] = b->window[d][16];
		if (m & 64)
			b->table[d][17] = b->window[d][17];
		if (m & 0x3f90) {
			assert((m & 0x3f90) == (d ? 0x3f90 : 0x3f10));
			b->table[d][18] = b->window[d][18];
		}
	}
	if (++b->commands == b->fail)
		b->stall[d] = 1;
}

static void delay(void *ctx) { (void)ctx; }
