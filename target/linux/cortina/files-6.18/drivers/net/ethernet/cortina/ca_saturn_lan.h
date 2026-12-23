// SPDX-License-Identifier: GPL-2.0+
#ifndef CA_SATURN_LAN_H
#define CA_SATURN_LAN_H
#include "ca_saturn_cls.h"

/* WAN slot 0 uses only the downstream row. One full IPv4 key, not dual short. */
#define SATURN_LAN_ROW 0U
struct saturn_lan_rule {
	__u32 key[13], fib[5];
};

static inline int saturn_lan_exact(struct saturn_lan_rule *r, const struct saturn_nat4 *ct)
{
	const struct saturn_hl_tuple4 *t = &ct->original;
	__u32 *k = r->key;

	if ((ct->proto != 17 && ct->proto != 6) || (!ct->route6 && (!t->src || !t->dst)) ||
	    !t->sport || !t->dport)
		return -EINVAL;
	memset(r, 0, sizeof(*r));
	/* AND, priority 2, untagged, no IP options or fragments, exact IPs.
	 * Ignore encoded EtherType, DSCP, flags, special and global fields.
	 * Both L4 closed intervals have identical low/high endpoints.
	 */
	k[0] = 2U | (1U << 5) | (1U << 17) | (0xffU << 20) | (0xaU << 28);
	k[1] = 0x1f8;
	k[2] = (__u32)t->sport << 17;
	k[3] = (t->sport >> 15) | ((__u32)t->sport << 1) | ((__u32)t->dport << 17);
	k[4] = (t->dport >> 15) | ((__u32)t->dport << 1) | ((__u32)ct->proto << 25);
	k[5] = (ct->proto >> 7) | (t->src << 1);
	k[6] = (t->src >> 31) | (t->dst << 1);
	k[7] = t->dst >> 31;
	k[11] = 1U << 8;
	k[12] = 2;
	if (ct->route6) {
		/* aal_l2_cls_ipv6_short_key_set, exact addresses and L4 ports. */
		__u8 *bytes = (__u8 *)k;
		unsigned int i;

		memset(k, 0, sizeof(r->key));
		k[0] = 0xfd2;
		saturn_hl_field(bytes, 37, 16, t->sport);
		saturn_hl_field(bytes, 53, 16, t->dport);
		saturn_hl_field(bytes, 101, 8, ct->proto);
		for (i = 0; i < 4; i++) {
			saturn_hl_field(bytes, 123 + 32 * i, 32, ct->route6->src[i]);
			saturn_hl_field(bytes, 251 + 32 * i, 32, ct->route6->dst[i]);
		}
		k[11] |= (1U << 30) | (1U << 27);
		k[12] = 2;
	}
	/* Permit, no VLAN edit, DPID 25 (recirculation). */
	r->fib[1] = 25 >> 2;
	r->fib[2] = (1U << 30) | (1U << 29) | 0x7c00;
	return 0;
}

static inline int saturn_lan_build(struct saturn_lan_rule *r, const struct saturn_nat4 *ct)
{
	const struct saturn_hl_tuple4 *t = &ct->original;

	if (ct->proto != 17 || t->sport < 48000 || t->sport > 48999 || t->dport != 53 ||
	    t->src != 0xc0a80b01 || t->dst != 0xdf050505)
		return -EINVAL;
	return saturn_lan_exact(r, ct);
}
#endif
