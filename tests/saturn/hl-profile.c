// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_hl_profile.h"

static const __u32 sel[] = {
	0, 0x400, 0x500e, 0x540e, 0x33e58, 0x33ddc, 0x33d9c,
	0x500f, 0x540f, 0x33e5c, 0x33de0, 0x33da8, 0x33d94, 0x33da0,
};
static const int widths[] = {4,3,6,6,1,1,1,6,6,1,1,1,1,1};
static __u32 mem[14][6], empty[14][6];
static int calls, fail, writes;

static int xfer(void *ctx, __u32 addr, __u32 *words, unsigned int count, int write)
{
	int i;

	assert(!ctx);
	for (i = 0; i < 14 && sel[i] != addr; i++)
		;
	assert(i < 14 && count == (unsigned int)widths[i]);
	if (write) {
		if (i < 12)
			assert(!mem[12][0] && !mem[13][0]);
		memcpy(mem[i], words, 4 * count);
		writes++;
	} else {
		memcpy(words, mem[i], 4 * count);
	}
	return ++calls == fail ? -ETIMEDOUT : 0;
}

int main(void)
{
	struct saturn_hl_flow f = { .proto = 17, .sid = 0x1234, .lspid = 24 };
	struct saturn_hl_key key;
	struct saturn_profile p = {0};

	assert(!saturn_hl_make_key(&key, &f));
	assert(!saturn_profile_install(&p, key.mask, xfer, NULL));
	assert(saturn_profile_install(&p, key.mask, xfer, NULL) == -EBUSY);
	assert(!memcmp(mem[0], key.mask, 16) && !memcmp(mem[1], key.mask + 16, 12));
	assert(mem[4][0] == SATURN_HL_ROUTE && mem[9][0] == SATURN_HL_ROUTE);
	assert(mem[5][0] == SATURN_HL_NAPT4 && mem[10][0] == SATURN_HL_NAPT4);
	assert(mem[12][0] == 0xee0001 && mem[13][0] == 0xff0001);
	assert(mem[2][4] == 0x20a0 && mem[7][4] == 0);
	assert(mem[2][5] == 0x07ffff86 && mem[7][5] == 0x07ffff86);
	assert(!saturn_profile_remove(&p, xfer, NULL));
	assert(!memcmp(mem, empty, sizeof(mem)));
	for (fail = 1; fail <= 42; fail++) {
		calls = writes = 0;
		if (fail <= 28) {
			assert(saturn_profile_install(&p, key.mask, xfer, NULL) == -ETIMEDOUT);
		} else {
			assert(!saturn_profile_install(&p, key.mask, xfer, NULL));
			assert(saturn_profile_remove(&p, xfer, NULL) == -EIO);
			assert(!saturn_profile_remove(&p, xfer, NULL));
		}
		assert(!p.used && !memcmp(mem, empty, sizeof(mem)));
	}
	fail = writes = 0;
	for (int i = 0; i < 14; i++) {
		mem[i][widths[i]-1] = 1;
		assert(saturn_profile_install(&p, key.mask, xfer, NULL) == -EBUSY);
		assert(!writes && !p.used);
		mem[i][widths[i]-1] = 0;
	}
	__u32 saved[14][6], baseline[14][6];

	p.snapshot = saved;
	for (int i = 0; i < 14; i++)
		if (sel[i] < SATURN_HL_DIRECT)
			mem[i][widths[i]-1] = 0xa5a0 + i;
	memcpy(baseline, mem, sizeof(mem));
	for (fail = 1; fail <= 42; fail++) {
		calls = 0;
		if (fail <= 28)
			assert(saturn_profile_install(&p, key.mask, xfer, NULL) == -ETIMEDOUT);
		else {
			assert(!saturn_profile_install(&p, key.mask, xfer, NULL));
			assert(saturn_profile_remove(&p, xfer, NULL) == -EIO);
			assert(!saturn_profile_remove(&p, xfer, NULL));
		}
		assert(!p.used && !memcmp(mem, baseline, sizeof(mem)));
	}
	mem[5][0] = 1;
	assert(saturn_profile_install(&p, key.mask, xfer, NULL) == -EBUSY);
	puts("Saturn dormant profile snapshot and rollback checks passed");
	puts("Saturn HashLite profiles: 42 failure and 14 occupied-slot cases passed");
}
