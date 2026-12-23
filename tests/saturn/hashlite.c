// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_hl_profile.h"

#ifdef VENDOR_CHECK
#include <stdarg.h>

int report(int n, ...)
{
	static const int count[62] = {
		[1] = 4, [4] = 3, [6] = 7, [8] = 2, [15] = 6, [17] = 2, [20] = 2,
		[21] = 2, [22] = 2, [23] = 2, [24] = 2, [50] = 2, [52] = 2,
		[54] = 2, [56] = 4, [58] = 2, [60] = 4,
	};
	va_list ap;

	assert(n >= 0 && n < 62);
	va_start(ap, n);
	if (count[n]) {
		printf("field %d", n);
		for (int i = 0; i < count[n]; i++)
			printf(" %x", va_arg(ap, unsigned int));
		puts("");
	}
	va_end(ap);
	return 0;
}

extern int vendor_dump(unsigned int, const void *);
#endif

int main(void)
{
	struct saturn_hl_tuple4 lan = { 0xc0000201, 0xcb007101, 12345, 443 };
	struct saturn_hl_tuple4 wan = { 0xc6336407, 0xcb007101, 54321, 443 };
	struct saturn_hl_tuple4 reply = { wan.dst, wan.src, wan.dport, wan.sport };
	struct saturn_hl_tuple4 local = { lan.dst, lan.src, lan.dport, lan.sport };
	struct saturn_hl_route r = {
		.mac = { 2, 0x12, 0x34, 0x56, 0x78, 0x9a }, .dpid = 0x225,
		.use_egress = 1, .egress_id = 63,
		.ttl_cmd = 2, .check_mask = 37, .t2 = 4, .t3 = 8, .t4 = 9, .t5 = 15,
	};
	struct saturn_hl_action a, zero = { 0 };

	assert(sizeof(a) == 48);
	saturn_hl_nat4(&a, &lan, &lan);
	assert(!memcmp(&a, &zero, sizeof(a)));
	saturn_hl_nat4(&a, &lan, &wan);
	assert(a.word[0] == 0x50c60000 && a.word[1] == 3);
	assert(a.word[5] == 0xc66c80f0 && a.word[6] == 0x18);
#ifdef VENDOR_CHECK
	vendor_dump(SATURN_HL_REWRITE, &a);
#endif
	saturn_hl_nat4(&a, &reply, &local);
	assert(a.word[0] == 0x6073 && a.word[1] == 0x100c && a.word[2] == 6);
	for (unsigned int i = 3; i < 12; i++)
		assert(!a.word[i]);
#ifdef VENDOR_CHECK
	vendor_dump(SATURN_HL_REWRITE, &a);
#endif
	assert(!saturn_hl_route_pack(&a, &r));
	assert(a.word[0] == 0x1358000b && a.word[1] == 0x42468acf);
	assert(a.word[4] == 0x02544aa0 && a.word[5] == 0x02633f82);
#ifdef VENDOR_CHECK
	vendor_dump(SATURN_HL_ROUTE, &a);
	for (unsigned int i = 0; i < 2; i++) {
		saturn_hl_miss(&a, i);
		vendor_dump(SATURN_HL_ROUTE, &a);
	}
#endif
	r.dpid = 1024;
	assert(saturn_hl_route_pack(&a, &r) && !memcmp(&a, &zero, sizeof(a)));
	puts("Saturn HashLite action checks passed");
}
