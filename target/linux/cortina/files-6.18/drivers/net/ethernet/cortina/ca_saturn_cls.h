/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef CA_SATURN_CLS_H
#define CA_SATURN_CLS_H

#include "ca_saturn_hl_profile.h"

/* T1 profile 0, final two rows in the first 32-key bank. Type 1
 * (IPv4 tunnel ID) uses the first pair at FIB index 4 * key index.
 * The second FIB word group selects mode 1, as in the bypass FIB.
 */
#define SATURN_CLS_KEY 0x40000U
#define SATURN_CLS_FIB 0x50000U
#define SATURN_CLS_FIRST 30U

struct saturn_cls {
	__u32 key[2][11], fib[2][2][7];
	unsigned int used, offset; /* pairs below the last two rows */
	unsigned int upstream_only; /* Leave the reply classifier key empty. */
	void (*drain)(void);
};

static inline void saturn_cls_build(struct saturn_cls *c, const struct saturn_nat4 *ct)
{
	unsigned int d;

	memset(c->key, 0, sizeof(c->key));
	memset(c->fib, 0, sizeof(c->fib));
	for (d = 0; d < 2; d++) {
		const struct saturn_hl_tuple4 *t = d ? &ct->reply : &ct->original;
		__u8 *k = (__u8 *)c->key[d];

		/* Exact ports, L4 valid, no fragment or multicast. */
		saturn_hl_field(k, 3, 16, t->dport);
		saturn_hl_field(k, 19, 16, t->sport);
		saturn_hl_field(k, 36, 2, 3); /* L4 valid, ignore SPI */
		saturn_hl_field(k, 44, 1, 1); /* ignore encoded DA */
		saturn_hl_field(k, 49, 7, 32);
		saturn_hl_field(k, 56, 32, t->dst);
		saturn_hl_field(k, 88, 1, 1); /* ignore encoded SA */
		saturn_hl_field(k, 93, 7, 32);
		saturn_hl_field(k, 100, 32, t->src);
		saturn_hl_field(k, 133, 8, ct->proto);
		if (ct->route6) {
			/* The full 128-bit addresses are selected in T4. */
			saturn_hl_field(k, 49, 7, 0);
			saturn_hl_field(k, 56, 32, 0);
			saturn_hl_field(k, 93, 7, 0);
			saturn_hl_field(k, 100, 32, 0);
			saturn_hl_field(k, 142, 1, 1);
		}
		saturn_hl_field(k, 144, 1, 1); /* valid IP */
		saturn_hl_field(k, 146, 16, d ? ct->sid : 0);
		saturn_hl_field(k, 162, 1, 1); /* no inner VID */
		saturn_hl_field(k, 175, 1, 1); /* ignore inner TPID */
		saturn_hl_field(k, 179, 1, 1); /* ignore priority tag flag */
		saturn_hl_field(k, 181, 1, !d);
		saturn_hl_field(k, 182, 12, d ? ct->path->vid : 0);
		saturn_hl_field(k, 194, 1, !d);
		saturn_hl_field(k, 195, 3, d ? ct->path->tpid : 0);
		saturn_hl_field(k, 199, 2, d); /* untagged LAN, single WAN */
		saturn_hl_field(k, 201, 1, 1); /* ignore EtherType encoding */
		saturn_hl_field(k, 214, 1, 1); /* ignore AN hit */
		saturn_hl_field(k, 216, 1, 1); /* ignore AN selection */
		saturn_hl_field(k, 221, 1, 1); /* match current LSPID only */
		saturn_hl_field(k, 229, 6, d ? ct->wan_port : ct->lan_port);
		c->key[d][10] = (1U << 21) | (1U << 18) | (1U << 17);
		/* T2 is Hash, T3 is LPM, T4 is HashLite. Preserve the bypass
		 * FIB's valid bits, keep_orig_pkt and all other selectors.
		 * Only the hit action may clear keep_orig_pkt.
		 */
		c->fib[d][0][5] = 0x0fff0000U | ((SATURN_HL_T4_FIRST + d) << 28);
		c->fib[d][0][6] = 0x3ff;
		c->fib[d][1][6] = 0x800;
	}
}

/* Four FIB halves first, then both keys. */
static inline int saturn_cls_io(struct saturn_cls *c, unsigned int i,
				saturn_hl_xfer io, void *ctx, int write, int empty)
{
	__u32 buf[11] = { 0 };
	unsigned int key = i >= 4, d = key ? i - 4 : i / 2;
	unsigned int row = SATURN_CLS_FIRST - c->offset + d, n = key ? 11 : 7;
	__u32 addr = key ? SATURN_CLS_KEY + row : SATURN_CLS_FIB + 4 * row + i % 2;
	__u32 *data = key ? c->key[d] : c->fib[d][i % 2];
	int ret;

	if (write)
		return io(ctx, addr, empty ? buf : data, n, 1);
	ret = io(ctx, addr, buf, n, 0);
	if (ret)
		return ret;
	if (empty) {
		while (n)
			if (buf[--n])
				return -EBUSY;
		return 0;
	}
	return memcmp(buf, data, n * sizeof(*data)) ? -ESTALE : 0;
}

static inline int saturn_cls_remove(struct saturn_cls *c, saturn_hl_xfer io, void *ctx)
{
	while (c->used) {
		if (saturn_cls_io(c, c->used - 1, io, ctx, 1, 1))
			return -EIO;
		c->used--;
		if (c->used == 4 && c->drain)
			c->drain();
	}
	return 0;
}

static inline int saturn_cls_install(struct saturn_cls *c, const struct saturn_nat4 *ct,
				     saturn_hl_xfer io, void *ctx)
{
	unsigned int i;
	int ret;

	if (c->used)
		return -EBUSY;
	if (c->offset > SATURN_CLS_FIRST || (c->offset & 1) ||
	    (ct->proto != 17 && ct->proto != 6) || !ct->path || ct->path->vid != 111 ||
	    !ct->sid || ct->sid == 65535 || ct->wan_port != 24 || (ct->lan_port != 25 && ct->lan_port != 6))
		return -EINVAL;
	saturn_cls_build(c, ct);
	for (i = 0; i < 6; i++) {
		ret = saturn_cls_io(c, i, io, ctx, 0, 1);
		if (ret)
			return ret;
	}
	while (c->used < (c->upstream_only ? 5 : 6)) {
		ret = saturn_cls_io(c, c->used++, io, ctx, 1, 0);
		if (ret)
			return saturn_cls_remove(c, io, ctx) ? -EUCLEAN : ret;
	}
	return 0;
}
#endif
