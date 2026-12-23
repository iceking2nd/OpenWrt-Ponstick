// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_lan.h"

#ifdef VENDOR_CHECK
unsigned vlock;
void noop(unsigned lock) { assert(!lock); }
void *vzero(void *p, int v, size_t n) { return memset(p, v, n); }
extern int vendor_lan(unsigned, unsigned, unsigned, unsigned, const unsigned *);
extern int vendor_lan6(unsigned, unsigned, unsigned, unsigned, const unsigned *);
static unsigned captured[13];
void key_read(unsigned row, unsigned *k)
{
	assert(row == SATURN_LAN_ROW);
	memset(k, 0, sizeof(captured));
}
void key_write(unsigned row, const unsigned *k)
{
	assert(row == SATURN_LAN_ROW);
	memcpy(captured, k, sizeof(captured));
}
#endif

int main(void)
{
	struct saturn_nat4 ct = { .original = {0xc0a80b01, 0xdf050505, 48000, 53}, .proto = 17 };
	struct saturn_lan_rule r;
	for (unsigned port = 48000; port <= 48999; port++) {
		ct.original.sport = port;
		assert(!saturn_lan_build(&r, &ct));
		assert(((r.key[2] >> 17) | ((r.key[3] & 1) << 15)) == port);
		assert(((r.key[3] >> 1) & 65535) == port);
		assert(((r.fib[1] << 2) | (r.fib[2] >> 30)) == 25);
#ifdef VENDOR_CHECK
		unsigned fields[50] = { [0]=1, [8]=3, [13]=3, [16]=3, [18]=1,
			[21]=ct.original.dst, [23]=ct.original.src, [26]=17, [27]=1,
			[32]=1, [34]=1, [35]=53, [36]=53, [37]=2,
			[38]=port, [39]=port, [40]=2, [46]=15, [47]=3, [49]=2 };
		assert(!vendor_lan(0, SATURN_LAN_ROW, 0xbfffffc3, 0xfffff, fields));
		for (int i = 0; i < 13; i++)
			if (r.key[i] != captured[i]) {
				fprintf(stderr,"word %d got %08x expected %08x\\n",i,r.key[i],captured[i]);
				return 1;
			}
#endif
	}
	ct.original.sport++;
	assert(saturn_lan_build(&r, &ct) == -EINVAL);
	ct.original.sport = 48000;
	ct.proto = 6;
	assert(saturn_lan_build(&r, &ct) == -EINVAL);
	struct saturn_route6 v = {
		.src = { 0xaabbccdd, 5, 0x12345678, 0x20010db8 },
		.dst = { 0x99aa8877, 0x11112222, 0x80008888, 0x20010db8 },
	};
	ct.route6 = &v;
	for (unsigned int n = 0; n < 1000; n++) {
		ct.proto = n & 1 ? 6 : 17;
		ct.original.sport = 48000 + n;
		ct.original.dport = n & 1 ? 443 : 53;
		assert(!saturn_lan_exact(&r, &ct));
		assert((r.key[1] >> 5 & 65535) == ct.original.sport);
		assert((r.key[3] >> 5 & 255) == ct.proto);
#ifdef VENDOR_CHECK
		unsigned fields[37] = { [0]=1, [14]=ct.proto, [15]=1,
			[30]=ct.original.dport, [31]=ct.original.sport, [36]=2 };
		for (unsigned j = 0; j < 4; j++) {
			fields[4+j] = v.dst[3-j];
			fields[8+j] = v.src[3-j];
		}
		assert(!vendor_lan6(0, SATURN_LAN_ROW, 0xfffffbff, 31, fields));
		assert(!memcmp(captured, r.key, sizeof(captured)));
#endif
	}
	puts("LAN IPv4 and IPv6 ingress keys passed");
}
