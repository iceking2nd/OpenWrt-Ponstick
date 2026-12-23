// SPDX-License-Identifier: GPL-2.0+
/* Experimental Saturn SFP+ DDR3, 800 MHz, x16, 128 MiB.
 * Offsets relative to GLB. Only the modeled revision C profile is supported.
 * Run entirely from SRAM before any other DRAM user. Destructive RAM tests.
 */
#include "ddr.h"

typedef uint32_t u32;
#define BIT(n) (1u << (n))
#define TRY(call) do { enum ddr_status rc_ = (call); if (rc_) return rc_; } while (0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define REG(off) (*(volatile u32 *)(uintptr_t)(0xbc100000u + (off)))
#define RAM(addr) (*(volatile u32 *)(uintptr_t)(addr))
#define SYNC() __asm__ volatile("sync" ::: "memory")
#define COUNT_PER_US 500u /* 0x98055258 -> 0x9805526c, strap index 1 */

static void put(u32 off, u32 value)
{
	REG(off) = value;
	SYNC();
}

static void update(u32 off, u32 clear, u32 set)
{
	put(off, (REG(off) & ~clear) | set);
}

static u32 count(void)
{
	u32 value;

	__asm__ volatile("mfc0 %0,$9" : "=r"(value) :: "memory");
	return value;
}

/* Separate instruction budget so a stopped CP0 Count cannot hang early boot. */
static __attribute__((noinline,noclone)) enum ddr_status delay_us(u32 us)
{
	u32 start = count(), ticks = us * COUNT_PER_US;
	u32 budget = ticks * 4 + 128;

	while (budget--)
		if (count() - start >= ticks)
			return DDR_OK;
	return DDR_TIMER;
}

static enum ddr_status wait_bits(u32 off, u32 mask, u32 value,
				 enum ddr_status error)
{
	for (unsigned i = 0; i < 10000; i++) {
		if ((REG(off) & mask) == value)
			return DDR_OK;
		TRY(delay_us(1));
	}
	return error;
}

static void phy_latch(void)
{
	put(0x8004, 0);
	u32 low = REG(0x8008) & 0xffff;

	put(0x8008, 0x30a00000 | low);
	put(0x8004, 0x77);
	put(0x8008, 0xb0a30000 | low);
}

static enum ddr_status pll_init(void)
{
	update(0x9014, 0xff000000, 0x93000000);
	TRY(delay_us(10));
	update(0x28, 0, BIT(4));
	TRY(delay_us(1));
	update(0x28, BIT(4), 0);
	put(0x8704, 0x10);
	put(0x8704, 0x1c);
	update(0x8704, 0, 2);
	update(0x8704, 0, 0x10);
	TRY(delay_us(1));
	update(0x8864, 0x400074, 0x30000);
	put(0x8018, 0x05505545);
	update(0x808c, 0, 1);
	put(0x80ac, BIT(31));
	update(0x801c, 0, 1);
	put(0x8024, 0);
	put(0x8028, 0x281d1d);
	put(0x8010, 0x200);
	TRY(delay_us(1));
	update(0x8008, 2, 0);
	put(0x8014, 0x707);
	TRY(delay_us(1));
	put(0x809c, 0x1010015f);
	u32 trim = REG(0x8030) & ~BIT(28);

	put(0x8030, trim);
	put(0x80a4, trim);
	for (u32 off = 0x8030; off <= 0x8058; off += 4)
		put(off, trim);
	put(0x8000, 0x42400021);
	put(0x8080, 0x22222222);
	update(0x808c, 0, 6);
	update(0x808c, 0, 8);
	update(0x8028, 0, BIT(26));
	update(0x8028, BIT(26), 0);
	TRY(wait_bits(0x870c, 1, 1, DDR_PLL));
	TRY(delay_us(100));
	if (!(REG(0x870c) & 1))
		return DDR_PLL;
	phy_latch();
	return DDR_OK;
}

static int saturated(u32 state, u32 code, u32 max)
{
	return (state == 1 && code == max) || (state == 2 && !code);
}

static enum ddr_status calibrate(struct ddr_report *r)
{
	update(0x8318, 0x400800c0, 0x8042);
	put(0x82fc, 0x5dd80000);
	put(0x821c, 0x0c000000);
	put(0x831c, 15);
	TRY(delay_us(200000));
	for (unsigned n = 0; n < 3; n++) {
		update(0x821c, 0, BIT(16));
		enum ddr_status rc = wait_bits(0x8388, 1, 1, DDR_RZQ);
		r->rzq = REG(0x8388) >> 1;
		update(0x821c, BIT(16), 0);
		if (rc)
			return rc;
		if (r->rzq >= 1 && r->rzq <= 18)
			break;
		if (n == 2)
			return DDR_RZQ;
	}
	for (unsigned bank = 0; bank < 2; bank++) {
		put(0x821c, 0x0c000000 | (bank << 28));
		put(0x82fc, 0x5d180000);
		put(0x82cc, 0xd0d0d0);
		put(0x831c, 15);
		put(0x8598, bank ? 0x146c36 : 0x286c36);
		if (!bank)
			TRY(delay_us(40000));
		update(0x821c, 0, BIT(24));
		enum ddr_status rc = wait_bits(0x8220, BIT(31), BIT(31), DDR_ZQ);
		u32 v = r->zq[bank] = REG(0x8220);

		update(0x821c, BIT(24), 0);
		if (rc)
			return rc;
		if ((v & 0x1e00000) ||
		    saturated(v >> 27 & 3, v >> 14 & 127, 127) ||
		    saturated(v >> 25 & 3, v >> 8 & 63, 63))
			return DDR_ZQ;
	}
	return DDR_OK;
}

struct setting { u32 off, value; };

static enum ddr_status controller(unsigned mode, int latch)
{
	put(0x860c, mode);
	TRY(wait_bits(0x860c, 0x700, mode, DDR_CONTROLLER));
	if (mode == 0x700) {
		put(0x8600, 1);
		if (latch)
			phy_latch();
		TRY(wait_bits(0x8600, 1, 1, DDR_CONTROLLER));
	}
	return DDR_OK;
}

static enum ddr_status setup(void)
{
	static const struct setting pads[] = {
		{0x8300, 0x40}, {0x85c8, 0x110011}, {0x85d0, 0x11001100},
		{0x8308, 0}, {0x83f8, 0}, {0x830c, 0}, {0x8310, 0},
		{0x8314, 0}, {0x82f8, 0}, {0x82f4, 0}, {0x84c0, 12},
		{0x84c4, 12}, {0x852c, 12}, {0x8530, 12},
	};
	static const struct setting timing[] = {
		{0x8604, 0x40000223}, {0x8608, 0x303218}, {0x863c, 0x18},
		{0x8638, 0}, {0x8634, 0xd70}, {0x8630, 0xc4},
		{0x8610, 0x11000000}, {0x8614, 0x1f066cf6},
		{0x8618, 0x10569943}, {0x861c, 0x58726f},
	};

	for (unsigned i = 0; i < ARRAY_SIZE(pads); i++)
		put(pads[i].off, pads[i].value);
	update(0x8704, 0, 0x20);
	put(0x8528, 1);
	for (unsigned i = 0; i < ARRAY_SIZE(timing); i++)
		put(timing[i].off, timing[i].value);
	return controller(0x700, 1);
}

static void dq_phase(u32 pi)
{
	update(0x8008, 0x10, pi & 0x10);
	update(0x8008, 0x20, (pi >> 7) & 0x20);
}

static enum ddr_status level(struct ddr_report *r)
{
	for (unsigned i = 0; i < 2; i++) {
		u32 cmd = i ? 0x2020086 : 0x2040018;

		put(0x8624, cmd);
		put(0x8628, cmd);
		put(0x862c, i ? 0x17 : 0x13);
		put(0x8600, 8);
		TRY(wait_bits(0x8600, 8, 8, DDR_CONTROLLER));
	}
	put(0x8390, 0xffff);
	put(0x839c, 0xffff);
	/* Reject an already high strobe rather than accepting a false edge. */
	put(0x8224, 15);
	if (REG(0x8228) & 0xffff) {
		put(0x8224, 0);
		put(0x8390, 0);
		return DDR_LEVEL;
	}
	unsigned seen = 0;
	for (unsigned tap = 0; tap < 16 && seen != 3; tap++) {
		put(0x8224, 15);
		u32 sample = REG(0x8228);

		for (unsigned lane = 0; lane < 2; lane++) {
			if ((sample >> (lane * 8)) & 255)
				seen |= BIT(lane);
			else if (!(seen & BIT(lane)))
				r->strobe[lane]++;
		}
		if (seen != 3) {
			u32 pi = r->strobe[0] | (r->strobe[1] << 8);

			put(0x8010, 0x200 | (pi << 16));
			TRY(delay_us(1));
			update(0x8008, 2, 0);
			put(0x8014, pi + 0x707);
			TRY(delay_us(1));
		}
	}
	put(0x8224, 0);
	put(0x8390, 0);
	if (seen != 3)
		return DDR_LEVEL;
	dq_phase(REG(0x8014));
	TRY(controller(0x700, 1));
	return controller(0x300, 0);
}

static const u32 rx[] = {
	0x828c, 0x82ac, 0x829c, 0x82bc, 0x8290, 0x82b0, 0x82a0, 0x82c0
};

static enum ddr_status diag_word(u32 offset, u32 data)
{
	put(0x8718, data);
	put(0x8714, 0xc0000000 | offset);
	return wait_bits(0x8714, BIT(31), 0, DDR_DIAG);
}

static enum ddr_status patterns(void)
{
	static const u32 commands[] = {0xffffff0b, 31, 0xffffff0a, 31};

	put(0x86d0, 0xf00);
	put(0x86d0, 0x14000a);
	for (unsigned i = 0; i < ARRAY_SIZE(commands); i++)
		TRY(diag_word(4 * i, commands[i]));
	for (unsigned i = 0; i < 5; i++) {
		u32 data = (i == 1 || i == 2) ? 0x3c5ac3a5 : 0xc3a53c5a;

		for (unsigned bank = 0; bank < 2; bank++)
			for (unsigned j = 0; j < 16; j += 4)
				TRY(diag_word((bank ? 0xc000 : 0x3800) + 16*i + j, data));
	}
	for (unsigned i = 0; i < ARRAY_SIZE(rx); i++)
		put(rx[i], 0x12121212);
	put(0x8244, 0x08000001);
	put(0x8248, 0x08000001);
	put(0x8254, 2);
	put(0x831c, 15);
	return DDR_OK;
}

static enum ddr_status probe(u32 *failed)
{
	put(0x8600, 4);
	TRY(wait_bits(0x8600, 4, 4, DDR_DIAG));
	*failed = REG(0x86dc) >> 16;
	if (*failed)
		update(0x86d0, 0, 0x20);
	return DDR_OK;
}

static void latch_gate(void)
{
	update(0x8318, 12, 12);
	update(0x8318, 12, 4);
	update(0x846c, 0x83000000, BIT(24));
	update(0x846c, 0, BIT(31));
	update(0x846c, 0x83000000, 0);
	put(0x831c, 15);
}

static enum ddr_status gates(struct ddr_report *r)
{
	for (unsigned lane = 0; lane < 2; lane++) {
		u32 off = 0x8244 + lane * 4, tap, failed;

		for (tap = 1; tap <= 18; tap++) {
			update(off, 127, tap);
			put(0x831c, 15);
			TRY(probe(&failed));
			if (failed)
				break;
		}
		/* Require a measured trailing edge and two taps of headroom. */
		if (tap <= 2 || tap > 18)
			return DDR_GATE;
		r->gate[lane] = tap - 2;
		update(off, 127, tap - 2);
		latch_gate();
		TRY(probe(&failed));
		if (failed)
			return DDR_GATE;
	}
	return DDR_OK;
}

/* The diagnostic comparison is aggregate. Move one field at a time.
 * A split eye must never select a failing tap between two passing runs.
 */
static enum ddr_status eye(struct ddr_report *r, u32 off, unsigned shift)
{
	int tx = off == 0x8014;
	u32 mask = tx ? 0x1f1f : 31u << shift;
	u32 base = REG(off) & ~mask, best = 0, width = 0, run = 0;

	for (u32 tap = 0; tap < 32; tap++) {
		u32 failed;

		put(off, base | (tx ? tap * 0x101 : tap << shift));
		if (tx)
			TRY(delay_us(1));
		else
			put(0x831c, 15);
		TRY(probe(&failed));
		run = failed ? 0 : run + 1;
		if (run > width) {
			width = run;
			best = tap - run / 2;
		}
	}
	if (width < 5 || width == 32)
		return tx ? DDR_WRITE : DDR_READ;
	if (width < r->min_eye)
		r->min_eye = width;
	put(off, base | (tx ? best * 0x101 : best << shift));
	if (tx) {
		r->write_pi = best;
		dq_phase(REG(0x8014));
		TRY(delay_us(1));
	} else {
		put(0x831c, 15);
	}
	return DDR_OK;
}

static enum ddr_status train(struct ddr_report *r)
{
	u32 failed;

	TRY(level(r));
	TRY(patterns());
	TRY(probe(&failed));
	if (failed)
		return DDR_DIAG;
	update(0x86d0, 0, 0x7000);
	TRY(eye(r, 0x8014, 0));
	TRY(controller(0x700, 1));
	TRY(controller(0x300, 0));
	TRY(gates(r));
	for (unsigned i = 0; i < ARRAY_SIZE(rx); i++) {
		for (unsigned shift = 0; shift < 32; shift += 8)
			TRY(eye(r, rx[i], shift));
		if (i & 2)
			put(0x844c + (i & 1) * 16 + (i & 4), REG(rx[i]));
	}
	latch_gate();
	for (unsigned i = 0; i < 8; i++) {
		TRY(probe(&failed));
		if (failed)
			return DDR_VERIFY;
	}
	put(0x8610, 0x01000000);
	TRY(controller(0x700, 0));
	TRY(controller(0x600, 0));
	/* Fixed 128 MiB case: tRFC 110 ns / 2.5 ns, tREFI 3900 ns. */
	put(0x8610, 0x01000000 | ((1560 - 44) << 8) | 44);
	update(0x8864, 0x70, 0);
	return DDR_OK;
}

static enum ddr_status check(struct ddr_report *r, u32 addr, u32 expected)
{
	u32 observed = RAM(addr);

	if (observed == expected)
		return DDR_OK;
	r->bad_address = addr;
	r->expected = expected;
	r->observed = observed;
	return DDR_MEMORY;
}

/* Destructive KSEG1 checks. Keep all addresses within the 128 MiB aperture. */
static enum ddr_status memory_test(struct ddr_report *r)
{
	static const u32 pages[] = {0xa0000000, 0xa4000000, 0xa7fff000};
	static const u32 patterns[] = {0, ~0u, 0xaaaaaaaa, 0x55555555,
				       0x9e3779b9, 0x61c88646};

	for (u32 bit = 1; bit; bit <<= 1) {
		RAM(pages[0]) = bit;
		RAM(pages[1]) = ~bit;
		SYNC();
		TRY(check(r, pages[0], bit));
		TRY(check(r, pages[1], ~bit));
	}
	RAM(pages[0]) = 0;
	for (u32 bit = 4; bit < BIT(27); bit <<= 1)
		RAM(pages[0] + bit) = bit;
	SYNC();
	TRY(check(r, pages[0], 0));
	for (u32 bit = 4; bit < BIT(27); bit <<= 1)
		TRY(check(r, pages[0] + bit, bit));

	for (unsigned pass = 0; pass < ARRAY_SIZE(patterns); pass++) {
		for (unsigned phase = 0; phase < 2; phase++) {
			if (phase) {
				SYNC();
				TRY(delay_us(1000));
			}
			for (unsigned p = 0; p < ARRAY_SIZE(pages); p++)
				for (unsigned i = 0; i < 4096; i += 4) {
					u32 addr = pages[p] + i;
					u32 data = patterns[pass];

					if (pass >= 4)
						data ^= addr * 0x45d9f3bu;
					if (phase)
						TRY(check(r, addr, data));
					else
						RAM(addr) = data;
				}
		}
	}
	return DDR_OK;
}

enum ddr_status saturn_ddr_init(struct ddr_report *r)
{
	if (!r || REG(0) != 0x1a17d8f3 || (REG(0x34) & 6) != 2 ||
	    *(volatile uint8_t *)0xbfc1fffc != 12)
		return DDR_PROFILE;
	for (unsigned i = 0; i < sizeof(*r); i++)
		((volatile unsigned char *)r)[i] = 0;
	r->min_eye = 32;
	TRY(pll_init());
	TRY(calibrate(r));
	TRY(setup());
	TRY(train(r));
	if (!(REG(0x870c) & 1))
		return DDR_PLL;
	TRY(memory_test(r));
	return REG(0x870c) & 1 ? DDR_OK : DDR_PLL;
}

#ifdef STOCK_LOADER
int spl_delay(uint32_t us)
{
	return delay_us(us);
}
#endif
