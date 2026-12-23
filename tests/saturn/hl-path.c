// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_hl_pair.h"

#ifdef VENDOR_CHECK
extern int vendor_group(unsigned int, unsigned int);
extern int vendor_width(unsigned int, unsigned int);
#endif

static unsigned int bits(const struct saturn_hl_action *a, int off, int len)
{
	unsigned int x = 0;

	while (len--) {
		int pos = off + len;

		x = x * 2 + ((a->word[pos / 32] >> (pos % 32)) & 1);
	}
	return x;
}

int main(void)
{
	struct saturn_hl_path path = {
		.hop = {
			{ {2,1,2,3,4,5}, {4,6,7,8,9,10}, 62 },
			{ {6,11,12,13,14,15}, {8,16,17,18,19,20}, 63 },
		},
		.vid = 111, .gem = 4, .tcont = 1, .ttl_cmd = 1, .pol_en = 1,
	};
	struct saturn_nat4 ct = {
		.original = { 0xc0000201, 0xcb007109, 54321, 443 },
		.reply = { 0xcb007109, 0xc6336407, 443, 45678 },
		.sid = 0x1357, .proto = 6, .lan_port = 25, .wan_port = 24,
		.path = &path,
	};
	struct saturn_hl_pair p = {0};

#ifdef VENDOR_CHECK
	assert(vendor_group(SATURN_HL_NAPT4, 0) == 0);
	assert(vendor_group(SATURN_HL_NAPT4, 1) == -9);
	assert(vendor_group(SATURN_HL_ROUTE | SATURN_HL_REWRITE, 0) == -9);
	assert(vendor_width(SATURN_HL_NAPT4, 0) == SATURN_HL_NAPT4_BITS);
	assert(vendor_width(SATURN_HL_ROUTE, 0) == 187);
	puts("Vendor confirmed 358-bit size and 1K-only mode");
#endif
	for (unsigned int n = 1; n <= 4094; n++) {
		path.vid = n;
		path.gem = n % 255 + 1;
		path.pol_en = n % 3 + 1;
		path.tcont = n % 15 + 1;
		ct.proto = n & 1 ? 6 : 17;
		ct.reply.dport = n & 2 ? 45678 : ct.original.sport;
		assert(!saturn_nat4_build(&p, &ct));
		assert(p.action_mask == 0x0ded2e);
		for (unsigned int i = 0; i < 2; i++) {
			const struct saturn_hl_action *a = &p.dir[i].action;
			struct saturn_l3e_if e;
			unsigned int dpid = i ? 6 : 31 + path.tcont;
			unsigned int port = i ? ct.original.sport : ct.reply.dport;

			assert(!saturn_l3e_pack(&e, i ? 0 : ct.sid, i ? 0 : n, 0, dpid));
			assert(!memcmp(&p.dir[i].egress, &e, sizeof(e)));
			assert(bits(a, i ? 0 : 17, 17) == (n & 2 ? 1 + 2 * port : 0));
			assert(!bits(a, i ? 17 : 0, 17));
			assert(bits(a, i ? 34 : 67, 1) == 1);
			assert(bits(a, i ? 35 : 68, 32) == (i ? ct.original.src : ct.reply.dst));
			assert(!bits(a, i ? 67 : 34, 1) && !bits(a, i ? 68 : 35, 32));
			assert(bits(a, 100, 4) == 7 && bits(a, 119, 2) == 3);
			assert(bits(a, 169, 1));
			for (unsigned int j = 0; j < 6; j++) {
				assert(bits(a, 121 + 8*j, 8) == path.hop[i].src[5-j]);
				assert(bits(a, 170 + 8*j, 8) == path.hop[i].dst[5-j]);
			}
			assert(bits(a, 218, 12) == 3U + 16U * path.hop[i].if_id);
			assert(bits(a, 278, 22) == (i ? 0 : (1U | (path.pol_en << 3) | (path.gem << 5) | (2U << 14))));
			assert(bits(a, 304, 4) == 15U && bits(a, 308, 10) == dpid);
			assert(bits(a, 332, 2) == 1 && bits(a, 338, 20) == 0xfffff);
			assert(!bits(a, 358, 26));
		}
		path.tpid = 1;
		for (path.cpu_dirs = 1; path.cpu_dirs <= 3; path.cpu_dirs++) {
			assert(!saturn_nat4_build(&p, &ct));
			for (unsigned int i = 0; i < 2; i++) {
				struct saturn_l3e_if e;
				const struct saturn_hl_action *a = &p.dir[i].action;
				int cpu = path.cpu_dirs & (1U << i);
				unsigned int dpid = cpu ? 16 : (i ? 6 : 31 + path.tcont);
				int tagged = !i || cpu;

				assert(!saturn_l3e_pack(&e, tagged ? ct.sid : 0,
							tagged ? n : 0, tagged, dpid));
				assert(!memcmp(&p.dir[i].egress, &e, sizeof(e)));
				assert(bits(a, 304, 4) == (cpu ? 7U : 15U));
				assert(bits(a, 308, 10) == dpid);
				assert(bits(a, i ? 35 : 68, 32) == (i ? ct.original.src : ct.reply.dst));
			}
		}
		path.cpu_dirs = path.tpid = 0;
	}
	struct saturn_route6 v = {
		.src = { 1, 2, 3, 0x20010db8 }, .dst = { 4, 5, 6, 0x20010db8 }
	};
	ct.route6 = &v;
	ct.reply.dport = ct.original.sport;
	for (unsigned n = 0; n < 2; n++) {
		ct.proto = n ? 6 : 17;
		assert(!saturn_nat4_build(&p, &ct));
		for (unsigned d = 0; d < 2; d++) {
			const struct saturn_hl_action *a = &p.dir[d].action;
			unsigned tag = p.dir[d].match.tag;

			for (unsigned bit = 0; bit < 100; bit++)
				assert(!bits(a, bit, 1));
			assert(bits(a, 308, 10) == (d ? 6 : 31U + path.tcont));
			v.src[2] ^= 1;
			assert(!saturn_nat4_build(&p, &ct));
			assert(p.dir[d].match.tag != tag);
			v.src[2] ^= 1;
			assert(!saturn_nat4_build(&p, &ct));
		}
	}
	ct.reply.dport++;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	ct.route6 = NULL;
	path.cpu_dirs = 4;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	path.cpu_dirs = 0;
	path.hop[1].src[0] |= 1;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	path.hop[1].src[0] &= ~1;
	path.hop[1].if_id = path.hop[0].if_id;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	path.hop[1].if_id = 63;
	path.tcont = 0;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	puts("Saturn combined NAPT4 and L3E checks passed");
}
