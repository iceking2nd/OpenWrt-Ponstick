// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_hashlite.h"

#ifdef VENDOR_CHECK
extern void vendor_egress(const struct saturn_l3e_if *);
static unsigned int fields[35];
void capture(unsigned int field, unsigned int value)
{
	assert(field >= 11 && field <= 34);
	fields[field] = value;
}
#endif

int main(void)
{
	struct saturn_l3e_if entry;
	struct saturn_hl_action a;
	struct saturn_hl_route route = { .use_egress = 1, .egress_id = 63 };

	assert(sizeof(entry) == 12);
	for (unsigned int sid = 0; sid < 65535; sid++) {
		unsigned int vid = sid ? 111 : 0, port = sid ? 32 : 6;
		unsigned int tpid = sid ? sid & 7 : 0;

		assert(!saturn_l3e_pack(&entry, sid, vid, tpid, port));
		assert(((entry.word[1] >> 23) & 3) == (sid ? 3U : 1U));
		assert(entry.word[0] == 0x10000);
		assert(((entry.word[1] >> 25) | ((entry.word[2] & 511) << 7)) == sid);
		assert((entry.word[2] >> 22) == port);
#ifdef VENDOR_CHECK
		vendor_egress(&entry);
		assert(fields[11] == 1 && fields[18] == vid && fields[19] == tpid);
		assert(fields[20] == !!vid && fields[21] == 1 && fields[22] == !!sid);
		assert(fields[23] == sid && fields[30] == 1 && fields[31] == port);
#endif
	}
	assert(saturn_l3e_pack(&entry, 65535, 111, 0, 32));
	assert(saturn_l3e_pack(&entry, 1, 4095, 0, 32));
	assert(saturn_l3e_pack(&entry, 1, 111, 8, 32));
	assert(saturn_l3e_pack(&entry, 1, 111, 0, 64));
	assert(!saturn_hl_route_pack(&a, &route));
	assert(a.word[0] & (1U << 19));
	assert(((a.word[2] >> 5) & 0xfff) == 0x3f3);
	route.egress_id = 64;
	assert(saturn_hl_route_pack(&a, &route));
	puts("Saturn L3 egress checks passed");
}
