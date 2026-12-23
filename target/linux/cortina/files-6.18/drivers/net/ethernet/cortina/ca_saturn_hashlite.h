/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef CA_SATURN_HASHLITE_H
#define CA_SATURN_HASHLITE_H

#include <linux/types.h>
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

#define SATURN_HL_REWRITE 0x02817eU
#define SATURN_HL_ROUTE   0x0ce900U
#define SATURN_HL_FLOW    0x0fc200U

/* Software image before transfer to the two six-word lookup windows.
 * Fields are numbered from the low bit of word zero. All scalar inputs
 * are host order. These are independent actions, not a stage binding.
 */
struct saturn_hl_action {
	__u32 word[12];
};

struct saturn_hl_tuple4 {
	__u32 src, dst;
	__u16 sport, dport;
};

/* Insert into an initially zero action. Only constant, disjoint fields
 * of at most 32 bits are used below.
 */
static inline void saturn_hl_put(struct saturn_hl_action *a, unsigned int bit,
				 unsigned int width, __u32 value)
{
	unsigned int shift = bit % 32;

	value &= ~0U >> (32 - width);
	a->word[bit / 32] |= value << shift;
	if (shift + width > 32)
		a->word[bit / 32 + 1] |= value >> (32 - shift);
}

/* Groups 1..6. Leave high 96-bit address fields disabled for IPv4. */
static inline void saturn_hl_nat4(struct saturn_hl_action *a,
				  const struct saturn_hl_tuple4 *in,
				  const struct saturn_hl_tuple4 *out)
{
	memset(a, 0, sizeof(*a));
	if (in->dport != out->dport)
		saturn_hl_put(a, 0, 17, ((__u32)out->dport << 1) | 1);
	if (in->sport != out->sport)
		saturn_hl_put(a, 17, 17, ((__u32)out->sport << 1) | 1);
	if (in->dst != out->dst) {
		saturn_hl_put(a, 34, 1, 1);
		saturn_hl_put(a, 35, 32, out->dst);
	}
	if (in->src != out->src) {
		saturn_hl_put(a, 164, 1, 1);
		saturn_hl_put(a, 165, 32, out->src);
	}
}

/* L3E interface SRAM, three words in software order. A zero SID
 * requests PPPoE removal. A zero VID requests untagged output.
 * TPID is the hardware encoding, not an Ethernet protocol number.
 */
struct saturn_l3e_if {
	__u32 word[3];
};

static inline int saturn_l3e_pack(struct saturn_l3e_if *entry, __u16 sid,
				  __u16 vid, __u8 tpid, __u8 ldpid)
{
	memset(entry, 0, sizeof(*entry));
	if (sid == 0xffff || vid > 4094 || tpid > 7 || ldpid > 63 ||
	    (!vid && tpid))
		return -1;
	entry->word[0] = 1U << 16; /* vlan_vld */
	/* SET applies the edit. VLD selects presence on the output.
	 * SET=0 leaves the ingress PPPoE header on a routed LAN reply.
	 */
	entry->word[1] = (1U << 23) | ((__u32)sid << 25);
	if (sid)
		entry->word[1] |= 1U << 24; /* pppoe_vld */
	if (vid)
		entry->word[1] |= (1U << 21) | (tpid << 18) | (vid << 6);
	entry->word[2] = (sid >> 7) | (1U << 21) | (ldpid << 22);
	return 0;
}

/* Groups 8, 11, 13, 18 and 19. The caller must supply the silicon's TTL
 * command and subsequent stage selection. MAC is in wire order.
 */
struct saturn_hl_route {
	__u8 mac[6];
	__u16 dpid;
	__u8 ttl_cmd, check_mask, t2, t3, t4, t5;
	__u8 use_egress, egress_id;
};

static inline int saturn_hl_route_pack(struct saturn_hl_action *a,
				       const struct saturn_hl_route *r)
{
	unsigned int i;

	memset(a, 0, sizeof(*a));
	if (r->use_egress > 1 || r->egress_id > 63 ||
	    (!r->use_egress && r->egress_id) || r->dpid > 1023 || r->ttl_cmd > 3 || r->check_mask > 63 ||
	    (r->t2 | r->t3 | r->t4 | r->t5) > 15)
		return -1;
	saturn_hl_put(a, 0, 4, 3 | (r->ttl_cmd << 2)); /* valid, discard zero */
	if (r->use_egress) {
		saturn_hl_put(a, 19, 1, 1); /* l3_egress_if_vld */
		saturn_hl_put(a, 69, 4, 3); /* MDATA word 1 low byte */
		saturn_hl_put(a, 73, 8, r->egress_id);
	}
	saturn_hl_put(a, 20, 1, 1);
	for (i = 0; i < 6; i++)
		saturn_hl_put(a, 21 + 8 * i, 8, r->mac[5 - i]);
	saturn_hl_put(a, 133, 1, 1); /* dpid valid */
	saturn_hl_put(a, 135, 1, 1); /* permit */
	saturn_hl_put(a, 137, 10, r->dpid);
	saturn_hl_put(a, 148, 6, r->check_mask);
	saturn_hl_put(a, 161, 1, 1); /* keep_orig_pkt valid, value zero */
	saturn_hl_put(a, 167, 5, 1 | (r->t5 << 1));
	saturn_hl_put(a, 172, 5, 1 | (r->t4 << 1));
	saturn_hl_put(a, 177, 5, 1 | (r->t3 << 1));
	saturn_hl_put(a, 182, 5, 1 | (r->t2 << 1));
	return 0;
}
#endif
