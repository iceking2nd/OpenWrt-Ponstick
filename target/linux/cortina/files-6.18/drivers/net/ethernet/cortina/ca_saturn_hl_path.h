/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef CA_SATURN_HL_PATH_H
#define CA_SATURN_HL_PATH_H

#include <linux/errno.h>
#include "ca_saturn_hashlite.h"

/* Candidate 1K mode format. The vendor has no decoder for this exact
 * combination. Keep it off active profiles until wire tests confirm it.
 * Groups 1,2,3,5 occupy 100 bits, group 10 adds 49, group 16 adds 22
 * to the 187-bit route. No high IPv6 words or QoS overrides.
 */
#define SATURN_HL_NAPT4 (SATURN_HL_ROUTE | 0x01042eU)
#define SATURN_HL_NAPT4_BITS 358

struct saturn_hl_hop {
	__u8 src[6], dst[6], if_id;
};

struct saturn_hl_path {
	struct saturn_hl_hop hop[2]; /* first to PON, then to LAN */
	__u16 vid;
	__u8 tpid, tcont, gem, ttl_cmd, pol_en;
	__u8 cpu_dirs; /* CPU0 transmit mask: bit 0 upstream, bit 1 downstream. */
};

static inline int saturn_hl_unicast(const __u8 mac[6])
{
	return !(mac[0] & 1) &&
		(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]);
}

/* Copy a group range between two different action layouts. Destination
 * fields must be disjoint and zero. Neither operand aliases the other.
 */
static inline void saturn_hl_copy_bits(struct saturn_hl_action *to, unsigned int dst,
				       const struct saturn_hl_action *from, unsigned int src,
				       unsigned int bits)
{
	while (bits) {
		unsigned int width = 32 - src % 32;

		if (width > bits)
			width = bits;
		saturn_hl_put(to, dst, width, from->word[src / 32] >> (src % 32));
		src += width;
		dst += width;
		bits -= width;
	}
}

static inline int saturn_hl_path_pack(struct saturn_hl_action *rewrite,
				      struct saturn_l3e_if *ifc,
				      const struct saturn_hl_path *path,
				      __u16 sid, unsigned int reply)
{
	struct saturn_hl_route route = {
		.use_egress = 1, .t2 = 15, .t3 = 15, .t4 = 15, .t5 = 15,
	};
	struct saturn_hl_action r, a = { { 0 } };
	const struct saturn_hl_hop *hop;
	unsigned int tagged, cpu;
	unsigned int i;

	if (path->cpu_dirs > 3 || reply > 1 || !sid || sid == 65535 || !path->vid || path->vid > 4094 ||
	    path->tpid > 7 || !path->gem || !path->tcont || path->tcont > 15 ||
	    !path->pol_en || path->pol_en > 3 || !path->ttl_cmd ||
	    path->hop[0].if_id == path->hop[1].if_id)
		return -EINVAL;
	hop = &path->hop[reply];
	if (!saturn_hl_unicast(hop->src) || !saturn_hl_unicast(hop->dst) ||
	    !memcmp(hop->src, hop->dst, 6))
		return -EINVAL;
	memcpy(route.mac, hop->dst, 6);
	route.ttl_cmd = path->ttl_cmd;
	route.egress_id = hop->if_id;
	cpu = path->cpu_dirs & (1U << reply);
	route.dpid = cpu ? 16 : (reply ? 6 : 32 + path->tcont - 1);
	/* The v8 CPU receive path on ingress 24 requires tagged PPPoE. */
	tagged = !reply || cpu;
	if (saturn_hl_route_pack(&r, &route) ||
	    saturn_l3e_pack(ifc, tagged ? sid : 0, tagged ? path->vid : 0,
			    tagged ? path->tpid : 0, route.dpid))
		return -EINVAL;

	saturn_hl_copy_bits(&a, 0, rewrite, 0, 67);
	saturn_hl_copy_bits(&a, 67, rewrite, 164, 33);
	saturn_hl_copy_bits(&a, 100, &r, 0, 20);
	/* Group 10 uses the inferred source MAC layout symmetric to DA. */
	saturn_hl_put(&a, 120, 1, 1);
	for (i = 0; i < 6; i++)
		saturn_hl_put(&a, 121 + i * 8, 8, hop->src[5 - i]);
	saturn_hl_copy_bits(&a, 169, &r, 20, 109);
	if (!reply) {
		saturn_hl_put(&a, 278, 1, 1); /* pol_vld */
		saturn_hl_put(&a, 281, 2, path->pol_en);
		saturn_hl_put(&a, 283, 9, path->gem);
		saturn_hl_put(&a, 292, 3, 2);
	}
	saturn_hl_copy_bits(&a, 300, &r, 129, 58);
	saturn_hl_put(&a, 305, 1, 1);
	saturn_hl_put(&a, 307, 1, !cpu); /* NI deep queue, never CPU EPP */
	*rewrite = a;
	return 0;
}
#endif
