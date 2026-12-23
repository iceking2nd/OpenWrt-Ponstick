/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef CA_SATURN_HL_PROFILE_H
#define CA_SATURN_HL_PROFILE_H

#include "ca_saturn_hl_pair.h"

/* A single type-0 tuple per direction. The mask index must match the
 * check-mask pointer in both packed actions (currently zero). No traffic
 * may reference these resources during setup or teardown.
 */
#define SATURN_HL_T4_FIRST 12U
#define SATURN_HL_DIRECT 0x30000U
#define SATURN_HL_PROFILE(i) (0x3d04U + 12 * (i))
#define SATURN_HL_HIT(i) (0x3dacU + 4 * (i))
#define SATURN_HL_DEFAULT(i) (0x3e20U + 4 * (i))

struct saturn_profile_write {
	__u32 addr, data[6];
	unsigned int count;
};

struct saturn_profile {
	struct saturn_profile_write op[14];
	unsigned int used;
	/* Optional storage owned by a caller that verified all consumers
	 * are disabled. Never use nonzero direct registers as scratch.
	 */
	__u32 (*snapshot)[6];
};

/* Keep unmodified packets on miss. Upstream returns to CPU0; downstream
 * must retain the existing LPB destination so L2FE can demux the VLAN.
 * Use the same fallback for empty and expired entries.
 */
static inline void saturn_hl_miss(struct saturn_hl_action *a, unsigned int reply)
{
	memset(a, 0, sizeof(*a));
	if (!reply) {
		saturn_hl_put(a, 133, 1, 1);
		saturn_hl_put(a, 135, 1, 1);
		saturn_hl_put(a, 137, 10, 16);
	}
	saturn_hl_put(a, 161, 2, 3);
	saturn_hl_put(a, 167, 20, 0xfffff);
}

static inline void saturn_profile_build(struct saturn_profile *p, const __u8 *mask)
{
	unsigned int i;

	/* hl_mask_table uses four words per transfer, unlike actions. */
	p->op[0] = (struct saturn_profile_write){ .addr = 0, .count = 4 };
	p->op[1] = (struct saturn_profile_write){ .addr = 0x400, .count = 3 };
	for (i = 0; i < 28; i++)
		p->op[i / 16].data[(i % 16) / 4] |= (__u32)mask[i] << (8 * (i % 4));
	for (i = 0; i < 2; i++) {
		struct saturn_hl_action a;
		struct saturn_profile_write *w = &p->op[2 + 5 * i];
		unsigned int def = 14 + i, id = SATURN_HL_T4_FIRST + i;
		unsigned int base = SATURN_HL_DIRECT + SATURN_HL_PROFILE(id);

		saturn_hl_miss(&a, i);
		w[0] = (struct saturn_profile_write){ .addr = 0x5000 + def, .count = 6 };
		w[1] = (struct saturn_profile_write){ .addr = 0x5400 + def, .count = 6 };
		memcpy(w[0].data, a.word, 24);
		memcpy(w[1].data, a.word + 6, 24);
		w[2] = (struct saturn_profile_write){
			SATURN_HL_DIRECT + SATURN_HL_DEFAULT(def), { SATURN_HL_ROUTE }, 1 };
		w[3] = (struct saturn_profile_write){
			SATURN_HL_DIRECT + SATURN_HL_HIT(id), { SATURN_HL_NAPT4 }, 1 };
		w[4] = (struct saturn_profile_write){ base + 8, { 0 }, 1 };
		/* Publish the count only after both sets of dependencies. */
		p->op[12 + i] = (struct saturn_profile_write){
			base, { 1U | (def << 16) | (def << 20) }, 1 };
	}
}

static inline int saturn_profile_remove(struct saturn_profile *p,
					saturn_hl_xfer io, void *ctx)
{
	__u32 empty[6] = { 0 };

	while (p->used) {
		struct saturn_profile_write *w = &p->op[p->used - 1];
		__u32 *saved = p->snapshot ? p->snapshot[p->used - 1] : empty;

		if (io(ctx, w->addr, saved, w->count, 1))
			return -EIO;
		p->used--;
	}
	return 0;
}

/* Require zero slots unless preserving dormant SRAM. xfer reads back every write. A failure
 * after the bus transaction still needs rollback of the current word.
 */
static inline int saturn_profile_install(struct saturn_profile *p, const __u8 *mask,
					 saturn_hl_xfer io, void *ctx)
{
	unsigned int i, j;
	int ret;

	if (p->used)
		return -EBUSY;
	saturn_profile_build(p, mask);
	for (i = 0; i < 14; i++) {
		struct saturn_profile_write *w = &p->op[i];
		__u32 old[6];

		ret = io(ctx, w->addr, old, w->count, 0);
		if (ret)
			return ret;
		if (p->snapshot) {
			memcpy(p->snapshot[i], old, w->count * sizeof(*old));
			if (w->addr < SATURN_HL_DIRECT)
				continue;
		}
		for (j = 0; j < w->count; j++)
			if (old[j])
				return -EBUSY;
	}
	while (p->used < 14) {
		struct saturn_profile_write *w = &p->op[p->used++];

		ret = io(ctx, w->addr, w->data, w->count, 1);
		if (ret)
			return saturn_profile_remove(p, io, ctx) ? -EUCLEAN : ret;
	}
	return 0;
}
#endif
