/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef CA_SATURN_HL_PAIR_H
#define CA_SATURN_HL_PAIR_H

#include <linux/errno.h>
#include "ca_saturn_hl_key.h"
#include "ca_saturn_hl_path.h"

/* Low word first, host order. IPv6 forwarding never rewrites the tuple. */
struct saturn_route6 {
	__u32 src[4], dst[4];
};

/* Shared transport/session metadata for IPv4 SNAT and routed IPv6. */
struct saturn_nat4 {
	struct saturn_hl_tuple4 original, reply;
	__u16 sid;
	__u8 proto, lan_port, wan_port;
	const struct saturn_hl_path *path;
	const struct saturn_route6 *route6;
};

struct saturn_hl_dir {
	struct saturn_hl_match match;
	struct saturn_hl_action action, saved;
	struct saturn_l3e_if egress;
	unsigned int index, if_id;
};

struct saturn_hl_pair {
	struct saturn_hl_dir dir[2];
	struct {
		unsigned int row;
		__u32 old[2], ages[2];
	} group[2];
	unsigned int groups, halves, ages, keys;
	__u32 action_mask;
	__u8 mask[28];
	unsigned int interfaces, ports;
	__u32 port_saved[3];
};

/* Software-only selector, routed to the separate L3E window by the backend. */
#define SATURN_PAIR_L3E 0x10000U
/* ELPB[25], then ARB[25] in the two non-deep-queue banks. */
#define SATURN_PAIR_PORT 0x20000U

typedef int (*saturn_hl_xfer)(void *ctx, __u32 addr, __u32 *words,
			      unsigned int count, int write);

static inline int saturn_nat4_build(struct saturn_hl_pair *pair,
				    const struct saturn_nat4 *ct)
{
	const struct saturn_hl_tuple4 *o = &ct->original, *r = &ct->reply;
	unsigned int i;

	if (!ct->sid || ct->lan_port == ct->wan_port ||
	    !o->sport || !o->dport || !r->dport ||
	    o->dport != r->sport)
		return -EINVAL;
	if (ct->route6) {
		if (!ct->path || o->sport != r->dport ||
		    !memcmp(ct->route6->src, ct->route6->dst, 16))
			return -EINVAL;
	} else if (!o->src || !o->dst || !r->dst || o->dst != r->src || o->src == r->dst)
		return -EINVAL;
	for (i = 0; i < 2; i++) {
		const struct saturn_hl_tuple4 *in = i ? r : o, *peer = i ? o : r;
		struct saturn_hl_tuple4 out = {
			.src = peer->dst, .sport = peer->dport,
			.dst = peer->src, .dport = peer->sport,
		};
		struct saturn_hl_flow f = {
			.src = { in->src }, .dst = { in->dst },
			.sport = in->sport, .dport = in->dport, .proto = ct->proto,
			.sid = i ? ct->sid : 0,
			.lspid = i ? ct->wan_port : ct->lan_port,
		};
		struct saturn_hl_key key;

		if (ct->route6) {
			const struct saturn_route6 *v = ct->route6;

			f.ipv6 = 1;
			memcpy(f.src, i ? v->dst : v->src, sizeof(f.src));
			memcpy(f.dst, i ? v->src : v->dst, sizeof(f.dst));
		}
		if (saturn_hl_make_key(&key, &f))
			return -EINVAL;
		if (!i)
			memcpy(pair->mask, key.mask, sizeof(pair->mask));
		else if (memcmp(pair->mask, key.mask, sizeof(pair->mask)))
			return -EINVAL;
		pair->dir[i].match = saturn_hl_match_key(&key);
		if (ct->route6)
			memset(&pair->dir[i].action, 0, sizeof(pair->dir[i].action));
		else
			saturn_hl_nat4(&pair->dir[i].action, in, &out);
		if (ct->path)
			pair->dir[i].if_id = ct->path->hop[i].if_id;
		if (ct->path && saturn_hl_path_pack(&pair->dir[i].action,
						  &pair->dir[i].egress, ct->path, ct->sid, i))
			return -EINVAL;
	}
	pair->action_mask = ct->path ? SATURN_HL_NAPT4 : SATURN_HL_REWRITE;
	return 0;
}

/* Sample both directions under the table lock. A sample is valid only
 * when both tags, all action halves and both L3E interfaces still match.
 * Age is a four-bit observation, not a packet counter.
 */
static inline int saturn_pair_sample(const struct saturn_hl_pair *p,
				     saturn_hl_xfer io, void *ctx, __u8 age[2])
{
	__u8 sample[2];
	unsigned int i, h;

	if (p->interfaces != 2 || p->halves != 4 || p->keys != 2)
		return -EINVAL;
	for (i = 0; i < 2; i++) {
		const struct saturn_hl_dir *d = &p->dir[i];
		unsigned int slot = d->index % 16;
		__u32 buf[6];
		int ret;

		ret = io(ctx, 0x1000 + d->index, buf, 1, 0);
		if (ret || buf[0] != d->match.tag)
			return ret ? ret : -ESTALE;
		for (h = 0; h < 2; h++) {
			ret = io(ctx, 0x3000 + d->index + h * 1024, buf, 6, 0);
			if (ret || memcmp(buf, d->action.word + h * 6, sizeof(buf)))
				return ret ? ret : -ESTALE;
		}
		ret = io(ctx, SATURN_PAIR_L3E + d->if_id, buf, 3, 0);
		if (ret || memcmp(buf, d->egress.word, sizeof(d->egress.word)))
			return ret ? ret : -ESTALE;
		ret = io(ctx, 0x6000 + d->index / 16, buf, 2, 0);
		if (ret)
			return ret;
		sample[i] = (buf[slot / 8] >> (4 * (slot % 8))) & 15;
	}
	memcpy(age, sample, sizeof(sample));
	return 0;
}

/* Caller serializes the complete lifetime with lookup and aging disabled.
 * xfer must verify writes. A timeout may occur AFTER a write took effect.
 * Keep undo cursors intact on failure so a restore can be retried.
 */
static inline int saturn_pair_restore(struct saturn_hl_pair *p,
				      saturn_hl_xfer io, void *ctx)
{
	__u32 zero = 0;

	while (p->ports) {
		unsigned int i = p->ports - 1;

		if (io(ctx, SATURN_PAIR_PORT + i, &p->port_saved[i], 1, 1))
			return -EIO;
		p->ports--;
	}
	while (p->keys) {
		unsigned int i = 2 - p->keys;

		if (io(ctx, 0x1000 + p->dir[i].index, &zero, 1, 1))
			return -EIO;
		p->keys--;
	}
	while (p->ages) {
		unsigned int g = p->ages - 1;

		if (io(ctx, 0x6000 + p->group[g].row, p->group[g].old, 2, 1))
			return -EIO;
		p->ages--;
	}
	while (p->halves) {
		unsigned int n = p->halves - 1, h = n % 2;
		struct saturn_hl_dir *d = &p->dir[n / 2];

		if (io(ctx, 0x3000 + d->index + h * 1024, d->saved.word + h * 6, 6, 1))
			return -EIO;
		p->halves--;
	}
	while (p->interfaces) {
		struct saturn_l3e_if empty = { { 0 } };
		unsigned int id = p->dir[p->interfaces - 1].if_id;

		if (io(ctx, SATURN_PAIR_L3E + id, empty.word, 3, 1))
			return -EIO;
		p->interfaces--;
	}
	return 0;
}

/* Zero-initialized transaction. Reserve both slots before touching SRAM. */
static inline int saturn_pair_prepare(struct saturn_hl_pair *p,
				    const struct saturn_nat4 *ct,
				    saturn_hl_xfer io, void *ctx, int map_ports)
{
	unsigned int i, h;
	int ret;

	if (p->keys || p->ages || p->halves || p->interfaces || p->ports)
		return -EBUSY;
	ret = saturn_nat4_build(p, ct);
	if (ret)
		return ret;
	p->groups = 0;
	for (i = 0; i < 2; i++) {
		struct saturn_hl_dir *d = &p->dir[i];
		unsigned int row = saturn_hl_row(d->match.selector);
		unsigned int g = i && p->group[0].row != row;
		__u32 tags[16];
		int slot;

		for (h = 0; h < 16; h++) {
			ret = io(ctx, 0x1000 + row * 16 + h, &tags[h], 1, 0);
			if (ret)
				return ret;
		}
		if (i && !g)
			tags[p->dir[0].index % 16] = p->dir[0].match.tag;
		slot = saturn_hl_find_slot(tags, d->match.tag);
		if (slot < 0)
			return -EBUSY;
		d->index = row * 16 + slot;
		if (g == p->groups) {
			p->group[g].row = row;
			ret = io(ctx, 0x6000 + row, p->group[g].old, 2, 0);
			if (ret)
				return ret;
			memcpy(p->group[g].ages, p->group[g].old, sizeof(p->group[g].ages));
			p->groups++;
		}
		if ((p->group[g].ages[slot / 8] >> (4 * (slot % 8))) & 15)
			return -EBUSY;
		saturn_hl_age_update(p->group[g].ages, slot, 7);
		for (h = 0; h < 2; h++) {
			ret = io(ctx, 0x3000 + d->index + h * 1024, d->saved.word + h * 6, 6, 0);
			if (ret)
				return ret;
		}
	}
	/* Scratch interfaces must be unused. Never overwrite a live session. */
	if (ct->path) {
		for (i = 0; i < 2; i++) {
			struct saturn_l3e_if old;

			ret = io(ctx, SATURN_PAIR_L3E + p->dir[i].if_id, old.word, 3, 0);
			if (ret)
				return ret;
			if (old.word[0] || old.word[1] || old.word[2])
				return -EBUSY;
		}
		for (i = 0; map_ports && i < 3; i++) {
			ret = io(ctx, SATURN_PAIR_PORT + i, &p->port_saved[i], 1, 0);
			if (ret)
				return ret;
		}
		while (p->interfaces < 2) {
			struct saturn_hl_dir *d = &p->dir[p->interfaces++];

			ret = io(ctx, SATURN_PAIR_L3E + d->if_id, d->egress.word, 3, 1);
			if (ret)
				goto undo;
		}
	}
	while (p->halves < 4) {
		unsigned int n = p->halves++;
		struct saturn_hl_dir *d = &p->dir[n / 2];

		h = n % 2;
		ret = io(ctx, 0x3000 + d->index + h * 1024, d->action.word + h * 6, 6, 1);
		if (ret)
			goto undo;
	}
	while (p->ages < p->groups) {
		unsigned int g = p->ages++;

		ret = io(ctx, 0x6000 + p->group[g].row, p->group[g].ages, 2, 1);
		if (ret)
			goto undo;
	}
	/* Reply first. Withdraw the original direction first on removal. */
	while (p->keys < 2) {
		struct saturn_hl_dir *d = &p->dir[1 - p->keys++];

		ret = io(ctx, 0x1000 + d->index, &d->match.tag, 1, 1);
		if (ret)
			goto undo;
	}
	/* No L2 classifier is redirected by this scratch transaction. */
	if (ct->path && map_ports) {
		while (p->ports < 3) {
			unsigned int port = p->ports++;
			__u32 val = port ? 13 : p->port_saved[0] | 0x001c018fU;

			ret = io(ctx, SATURN_PAIR_PORT + port, &val, 1, 1);
			if (ret)
				goto undo;
		}
	}
	return 0;
undo:
	return saturn_pair_restore(p, io, ctx) ? -EUCLEAN : ret;
}

/* Only the offline path test owns the L2 port maps. */
static inline int saturn_pair_stage(struct saturn_hl_pair *p,
				    const struct saturn_nat4 *ct,
				    saturn_hl_xfer io, void *ctx)
{
	return saturn_pair_prepare(p, ct, io, ctx, 1);
}
#endif
