// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_hl_key.h"

#ifdef VENDOR_CHECK
extern int vendor_hash(void *, void *, void *);
int vendor_debug;
void *wrap_set(void *p, int x, size_t n) { return memset(p, x, n); }
void *wrap_copy(void *p, const void *q, size_t n) { return memcpy(p, q, n); }
void unexpected(void) { assert(0); }
#endif

int main(void)
{
	struct saturn_hl_flow f = {
		.src = { 0xc0000201, 0, 0, 0x20010db8 },
		.dst = { 0xcb007109, 0, 0, 0x20010db8 },
		.sport = 54321, .dport = 443, .lspid = 24, .sid = 0x1357, .proto = 6,
	};
	struct saturn_hl_key k;
	__u32 tags[16] = { 0 }, ages[2] = { 0xabcdef12, 0x12345678 };

	for (unsigned int i = 0; i < 1024; i++) {
		struct saturn_hl_match m;

		f.ipv6 = i & 1;
		f.proto = i & 2 ? 17 : 6;
		f.sid = i & 4 ? 0 : 0x1357;
		f.lspid = i & 4 ? 6 : 24;
		f.sport = 54321 + i;
		if (i >= 256) {
			f.dport = i * 191U;
			f.sport = i * 79U;
			f.src[1] = i * 0xc0000001U;
			f.dst[2] = i * 0x7fffffffU;
			f.dst[0] ^= i;
		}
		assert(!saturn_hl_make_key(&k, &f));
		m = saturn_hl_match_key(&k);
		assert(saturn_hl_row(m.selector) < 64);
#ifdef VENDOR_CHECK
		struct saturn_hl_key copy = k;
		if (f.proto == 6) {
			saturn_hl_tcp_control_mask(copy.mask);
			saturn_hl_field(copy.data, 1, 9, 0x18); /* PSH + ACK */
		}
		/* A real parser supplies TTL, unlike a zeroed tuple. */
		saturn_hl_field(copy.data, 95, 8, i & 255);
		__u32 out[2] = { 0 };

		assert(!vendor_hash(copy.data, copy.mask, out));
		for (int j = 0; j < 92; j++)
			if (copy.data[j] != k.data[j])
				fprintf(stderr, "vector %u byte %d %02x -> %02x\n", i, j, k.data[j], copy.data[j]);
		assert(!memcmp(copy.data, k.data, 92));
		assert(out[0] == m.tag && out[1] == (0x10000U | m.selector));
		if (f.proto == 6) {
			for (unsigned flag = 1; flag <= 4; flag <<= 1) {
				saturn_hl_field(copy.data, 1, 9, 0x10 | flag);
				assert(!vendor_hash(copy.data, copy.mask, out));
				assert(out[0] != m.tag);
			}
		}
#endif
		if (!i) {
			assert(m.tag == 0x5faf57be && m.selector == 0xefc2);
			assert(saturn_hl_row(m.selector) == 55);
		} else if (i == 1) {
			assert(m.tag == 0xa4456f3f && m.selector == 0xbf18);
		}
	}
	f.proto = 1;
	assert(saturn_hl_make_key(&k, &f));
	f.proto = 6;
	f.sid = 65535;
	assert(saturn_hl_make_key(&k, &f));
	f.sid = 1;
	f.lspid = 64;
	assert(saturn_hl_make_key(&k, &f));
	assert(!saturn_hl_age_update(ages, 7, 15));
	assert(!saturn_hl_age_update(ages, 8, 0));
	assert(ages[0] == 0xfbcdef12 && ages[1] == 0x12345670);
	assert(saturn_hl_age_update(ages, 16, 1));
	assert(saturn_hl_age_update(ages, 0, 16));
	tags[15] = 42;
	assert(saturn_hl_find_slot(tags, 42) < 0);
	assert(saturn_hl_find_slot(tags, 0) < 0);
	assert(saturn_hl_find_slot(tags, 17) == 0);
	for (int i = 0; i < 16; i++)
		tags[i] = i + 1;
	assert(saturn_hl_find_slot(tags, 17) < 0);
	puts("Saturn HashLite key checks passed");
}
