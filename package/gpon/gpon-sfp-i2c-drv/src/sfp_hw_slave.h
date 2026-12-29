/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
/*
 * The SoC's own I2C block as the module's EEPROM at address 0x50, for the owner's setting router_eeprom `id`: the answer to a router whose
 * I2C bus has other devices on it. The block compares the address by itself and touches nothing that is not ours; software only fills its
 * FIFO. It has one address, so there is no page at 0x51, and the page at 0x50 says so (hws_page).
 *
 * As a 24C02 that is write-protected: the first byte written sets the address counter; a read goes on from the counter and wraps at 256. Two
 * differences. A router that writes on after the offset is refused: the pads go away until its transfer is over, and the block starts afresh
 * (after 45 bytes taken it held the clock at the next read, 112 times of 112). And the block empties its FIFO at the end of a read without telling how much had gone out, so a read WITHOUT an
 * offset goes on after the last byte known to have been sent: exact after reads of one byte, too early after longer ones.
 *
 * What the block does and does not do by itself, and what follows:
 *  - It holds the clock from our address to the first word written to it. Nothing in it ends that hold: hws_tick does after HWS_QUIET_MS, and
 *    whoever goes down first gives the pads back (the includer's panic and reboot hooks).
 *  - Later in a read it does not hold: with an empty FIFO it sends 0xFF. So the FIFO is filled whenever half of it is free, and after
 *    an underrun the rest of that read stays 0xFF (feeding it again would shift every later byte).
 *  - What a read leaves behind can spoil the next one: it is started afresh after every read (hws_fresh).
 *  - A received byte is lost when its request is cleared before the byte is read, and TXD must not be written while the block receives.
 *
 * Started afresh, it must not take the middle of somebody's transfer for a START. So the pads go away first, and come back only when both
 * lines are high and the block, running again, has seen no START; until then it hears the bus and cannot move it. A router's transfer that
 * begins in that moment gets no answer at all, never half of one.
 *
 * The includer provides u8 / u32 and HWS_RD(reg) · HWS_WR(reg, v) (the block's registers) · HWS_PADS(on) (both pads: 1 the block, 0 inputs) ·
 * HWS_HIGH() (both lines high now) · HWS_MS() (a millisecond clock) · HWS_TIMER(us) (hws_tick after that time, instead of a tick set before) ·
 * HWS_SEEN(offset) (the router read this byte). Every function runs with the includer's lock held.
 */
#ifndef SFP_HW_SLAVE_H
#define SFP_HW_SLAVE_H

/* registers, from the block's base */
enum {
	HWS_CLC = 0x00, HWS_ID = 0x08, HWS_RUN = 0x10, HWS_FDIV = 0x18, HWS_FDIVH = 0x1C, HWS_ADDR = 0x20, HWS_BUS = 0x24, HWS_FIFO = 0x28,
	HWS_MRPS = 0x2C, HWS_TPS = 0x34, HWS_FFS = 0x38, HWS_TIM = 0x40, HWS_EM = 0x60, HWS_ES = 0x64, HWS_EC = 0x68, HWS_PM = 0x70,
	HWS_PS = 0x74, HWS_PC = 0x78, HWS_RIS = 0x80, HWS_IMSC = 0x84, HWS_MIS = 0x88, HWS_ICR = 0x8C, HWS_TXD = 0x8000, HWS_RXD = 0xC000
};
enum {
	HWS_R_LBREQ = 4, HWS_R_BREQ = 8, HWS_R_ERR = 16, HWS_R_P = 32,		/* RIS, IMSC, MIS; ICR clears the low four */
	HWS_P_AM = 1, HWS_P_NACK = 16, HWS_P_TXEND = 32, HWS_P_RX = 64,		/* PS, PM, PC: our address, a NACK, the end, receiving */
	HWS_E_RXOFL = 2, HWS_E_TXUFL = 4,					/* ES, EM, EC */
	HWS_BUS_FREE = 0, HWS_BUS_OURS = 3, HWS_BUS_SEND = 3			/* BUS bits 0-1: 3 = we are addressed; bit 2 clear: we send */
};
#define HWS_ID_BLOCK	0x57u			/* ID bits 8-15 */
#define HWS_FDIV_VAL	((20u << 16) | 463u)	/* 250 ns from our data to the clock's release after a hold */
#define HWS_FIFO_VAL	0x30020u		/* flow control both ways, bytes, 4 words a send burst, 1 a receive burst */
#define HWS_TIM_VAL	0x1Bu
#define HWS_TPS_VAL	16383u			/* a read has no length: the most the block counts */
#define HWS_WORDS	8u			/* the FIFO */
#define HWS_BURST	4u
#define HWS_IRQ_WAIT	(HWS_R_P | HWS_R_ERR)	/* waiting for a transfer: no data request can come up */
#define HWS_IRQ_XFER	(HWS_IRQ_WAIT | HWS_R_LBREQ | HWS_R_BREQ)
#define HWS_LOOKS	64			/* in one interrupt; more = a source that does not go away */
/* We are addressed and no byte moves for this long: the router is gone. SMBus lets a device give up after 25 ms of a held clock and wants
 * it off the bus by 35. A router of 10 kHz, the slowest SMBus knows, takes half a FIFO in 14 ms, so none is cut off that still clocks */
#define HWS_QUIET_MS	30u
/* The looks for a quiet bus: the first one soon (the router's STOP is often still to come), then close together, for between two transfers of
 * others the bus is quiet for some 10 us only and the router may ask us next. Busy for longer than HWS_REST_NEAR_MS, it is a line that stays low
 * or a transfer that was ours and that nobody serves any more: from then on each look comes after twice the time of the one before */
#define HWS_REST_US	15u
#define HWS_REST_NEAR_US	30u
#define HWS_REST_NEAR_MS	20u
#define HWS_REST_MAX_US	5000u
#define HWS_STORMS	8			/* interrupts that did not go away within HWS_LOOKS, before the block is given up */

enum { HWS_OFF, HWS_REST, HWS_ON, HWS_FAILED };

struct hws {
	u8 page[256];		/* what the router reads */
	u8 state;		/* HWS_OFF pads away, not running · REST pads away, waits for a quiet bus · ON · FAILED pads away for good */
	u8 cur;			/* the address counter */
	u8 first;		/* the next byte received is an address */
	u8 tx, starve, dirty;	/* a read runs · its FIFO ran empty · a read is over and the block not started afresh since */
	u8 armed;		/* hws_tick will come */
	u8 from, next;		/* the read: its first offset, the next byte for the FIFO */
	u32 fed, gone;		/* the read: words written, of those the ones that had left the FIFO at the last look */
	u32 stamp;		/* HWS_MS() at the last sign of life; REST: at its first look */
	u32 wait;		/* REST: the present wait, us */
	/* since the module started */
	u32 reads, offsets, bytes;	/* reads begun · offsets set · bytes known to have gone out (a read's last ones are not) */
	u32 writes;			/* writes refused: more than an offset */
	u32 fresh, rests;		/* started afresh · of those, not at once back on the bus */
	u32 cut, quiet, underrun, overrun;	/* our own transfers given up: begun before the fresh start · no byte moved · 0xFF sent · a byte refused */
	u32 storms;			/* HWS_STORMS */
};

/* The page as the router gets it: the module's A0h, and nowhere a word of a page at 0x51 (SFF-8472's A2h). d = A0h bytes 0 to 255. */
static void hws_page(u8 *out, const volatile u8 *d)
{
	unsigned int i;
	u8 s = 0;

	for (i = 0; i < 256; i++)
		out[i] = d[i];
	out[64] &= (u8)~0x10;
	out[65] &= (u8)~0xC0;
	out[92] = out[93] = out[94] = 0;
	for (i = 64; i < 95; i++)
		s = (u8)(s + out[i]);
	out[95] = s;
}

/* the block set up and running, nothing in it, no request up. The pads are away */
static void hws_cfg(struct hws *h)
{
	HWS_WR(HWS_RUN, 0);			/* the registers below may only be written now; it empties the FIFO too */
	HWS_WR(HWS_CLC, 0x100);
	HWS_WR(HWS_FDIVH, 0);
	HWS_WR(HWS_FDIV, HWS_FDIV_VAL);
	HWS_WR(HWS_FIFO, HWS_FIFO_VAL);
	HWS_WR(HWS_TIM, HWS_TIM_VAL);
	HWS_WR(HWS_ADDR, 0x50 << 1);		/* a slave, seven bits, no general call, no master code */
	HWS_WR(HWS_MRPS, 0);
	HWS_WR(HWS_EM, HWS_E_RXOFL | HWS_E_TXUFL);
	HWS_WR(HWS_PM, HWS_P_AM | HWS_P_NACK | HWS_P_TXEND | HWS_P_RX);
	HWS_WR(HWS_ICR, 0x3F);
	HWS_WR(HWS_EC, 0xF);
	HWS_WR(HWS_PC, 0x7F);
	h->tx = h->starve = h->dirty = 0;
	h->first = 1;
	HWS_WR(HWS_RUN, 1);
}

/* the block hears the bus, the pads are away: give them to it if the bus is quiet, else look again later */
static void hws_attach(struct hws *h)
{
	/* it heard our address meanwhile: that transfer gets no answer, and leaves nothing in the block */
	if ((HWS_RD(HWS_BUS) & 3) == HWS_BUS_OURS || HWS_RD(HWS_PS) || HWS_RD(HWS_FFS))
		hws_cfg(h);
	/* the block first, the lines last: a START before the look at them shows in one or the other */
	if ((HWS_RD(HWS_BUS) & 3) == HWS_BUS_FREE && HWS_HIGH()) {
		h->state = HWS_ON;
		h->wait = 0;
		HWS_WR(HWS_IMSC, HWS_IRQ_WAIT);
		HWS_PADS(1);
		return;
	}
	if (!h->wait) {
		h->rests++;
		h->stamp = HWS_MS();
		h->wait = HWS_REST_US;
	} else if (HWS_MS() - h->stamp < HWS_REST_NEAR_MS) {
		h->wait = HWS_REST_NEAR_US;
	} else {
		h->wait = h->wait >= HWS_REST_MAX_US / 2 ? HWS_REST_MAX_US : 2 * h->wait;
	}
	h->armed = 1;
	HWS_TIMER(h->wait);
}

static void hws_away(struct hws *h, u8 state)
{
	HWS_WR(HWS_IMSC, 0);
	HWS_PADS(0);
	h->state = state;
}

static void hws_fresh(struct hws *h)
{
	hws_away(h, HWS_REST);
	hws_cfg(h);
	h->fresh++;
	h->wait = 0;
	hws_attach(h);
}

static void hws_stop(struct hws *h, u8 state)
{
	hws_away(h, state);
	HWS_WR(HWS_RUN, 0);
}

/* a read is over. What went out for certain: of each word that left the FIFO all bytes, of the last one the first */
static void hws_read_over(struct hws *h)
{
	u32 sent = h->gone ? 4 * h->gone - 3 : 1, i;

	for (i = 0; i < sent && i < 256; i++)
		HWS_SEEN((u8)(h->from + i));
	h->cur = (u8)(h->from + sent);
	h->bytes += sent;
	h->tx = h->starve = 0;
	h->dirty = 1;
}

/* the FIFO filled while the router reads. The requests cleared BEFORE the look at the FIFO: one that comes up after it is not lost */
static void hws_feed(struct hws *h)
{
	for (;;) {
		u32 n, i, k;

		HWS_WR(HWS_ICR, 0xF);
		n = HWS_RD(HWS_FFS);
		h->gone = h->fed > n ? h->fed - n : 0;
		if (n > HWS_WORDS - HWS_BURST || (HWS_RD(HWS_BUS) & 7) != HWS_BUS_SEND)
			return;
		for (i = 0; i < HWS_BURST; i++) {
			u32 w = 0;

			for (k = 0; k < 32; k += 8)
				w |= (u32)h->page[h->next++] << k;
			HWS_WR(HWS_TXD, w);
		}
		h->fed += HWS_BURST;
	}
}

/* what is up now, handled once; 1 = look again, whether or not an interrupt is still up */
static int hws_step(struct hws *h)
{
	u32 r = HWS_RD(HWS_RIS), p = HWS_RD(HWS_PS), e = HWS_RD(HWS_ES), bus, n, w, more = 0;

	if (p)
		HWS_WR(HWS_PC, p);
	if (e)
		HWS_WR(HWS_EC, e);
	h->stamp = HWS_MS();
	if (h->tx && !h->starve && (e & HWS_E_TXUFL)) {
		h->underrun++;
		h->starve = 1;
		HWS_WR(HWS_IMSC, HWS_R_P);
	}
	/* the end of a read: these three come up after its address, which was cleared before its first byte was fed */
	if (h->tx && (p & (HWS_P_NACK | HWS_P_TXEND | HWS_P_RX)))
		hws_read_over(h);
	if (e & HWS_E_RXOFL) {
		h->overrun++;
		h->dirty = 1;
	}
	bus = HWS_RD(HWS_BUS) & 7;
	if (h->dirty) {
		/* Our next transfer is already here. One that writes is given up: its next byte is refused and the router asks again. One that
		 * reads is held at its first byte, and giving that up would make 0xFF of it: it is served as the block is */
		if (!(p & HWS_P_AM) || bus != HWS_BUS_SEND) {
			if (p & HWS_P_AM)
				h->cut++;
			hws_fresh(h);
			return 0;
		}
	}
	if (p & HWS_P_AM)
		HWS_WR(HWS_IMSC, HWS_IRQ_XFER);
	if (!h->tx) {
		if (p & HWS_P_RX)
			h->first = 1;
		for (n = 0; HWS_RD(HWS_FFS) && n < 2 * HWS_WORDS; n++) {
			if (h->dirty && !(p & HWS_P_RX)) {	/* not received: left over from the read before */
				h->cut++;
				hws_fresh(h);
				return 0;
			}
			w = HWS_RD(HWS_RXD);
			if (h->first) {
				h->cur = w & 0xFF;
				h->first = 0;
				h->offsets++;
			} else {
				more = 1;
			}
		}
		if (more && (HWS_RD(HWS_BUS) & 7) != HWS_BUS_SEND) {
			h->writes++;
			hws_fresh(h);
			return 0;
		}
		if (r & HWS_R_LBREQ)
			h->first = 1;			/* that packet is over */
		if (r & 0xF)
			HWS_WR(HWS_ICR, r & 0xF);	/* the bytes are out: their request may go */
		if ((HWS_RD(HWS_BUS) & 7) != HWS_BUS_SEND) {
			if ((p & HWS_P_TXEND) && (HWS_RD(HWS_BUS) & 3) != HWS_BUS_OURS)
				HWS_WR(HWS_IMSC, HWS_IRQ_WAIT);
			return 0;
		}
		/* the clock is held for us. Whatever is still up came before that: taken first, so that it is not read as the end of this */
		if (HWS_RD(HWS_PS) || (HWS_RD(HWS_RIS) & (HWS_R_LBREQ | HWS_R_BREQ)) || HWS_RD(HWS_FFS))
			return 1;
		h->tx = 1;
		h->starve = 0;
		h->from = h->next = h->cur;
		h->fed = h->gone = 0;
		h->reads++;
		HWS_WR(HWS_TPS, HWS_TPS_VAL);
	}
	if (!h->starve)
		hws_feed(h);
	return 0;
}

/* the interrupt. 0 = nothing of ours was up */
static int hws_irq(struct hws *h)
{
	int n = 0, more = 0;

	while (h->state == HWS_ON && (more || HWS_RD(HWS_MIS))) {
		if (++n > HWS_LOOKS) {
			if (++h->storms >= HWS_STORMS)
				hws_stop(h, HWS_FAILED);
			else
				hws_fresh(h);
			return n;
		}
		more = hws_step(h);
	}
	if (n && h->state == HWS_ON && !h->armed && (HWS_RD(HWS_BUS) & 3) != HWS_BUS_FREE) {
		h->armed = 1;
		HWS_TIMER(HWS_QUIET_MS * 1000);
	}
	return n;
}

/* the timer: one tick in HWS_QUIET_MS while the bus is busy after a transfer of ours, none on a quiet bus */
static void hws_tick(struct hws *h)
{
	u32 idle;

	h->armed = 0;
	if (h->state == HWS_REST) {
		hws_attach(h);
		return;
	}
	if (h->state != HWS_ON || (HWS_RD(HWS_BUS) & 3) == HWS_BUS_FREE)
		return;
	idle = HWS_MS() - h->stamp;
	if (idle < HWS_QUIET_MS) {
		h->armed = 1;
		HWS_TIMER((HWS_QUIET_MS - idle) * 1000);
		return;
	}
	if ((HWS_RD(HWS_BUS) & 3) == HWS_BUS_OURS)
		h->quiet++;
	hws_fresh(h);				/* also with others busy for that long: it touches nothing of theirs */
}

/* on = the page is there and may be read. Off at once, whatever runs */
static void hws_serve(struct hws *h, int on)
{
	if (on && h->state == HWS_OFF)
		hws_fresh(h);
	else if (!on && (h->state == HWS_ON || h->state == HWS_REST))
		hws_stop(h, HWS_OFF);
}

#endif
