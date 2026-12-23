// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_cls.h"

static const unsigned int slot[] = { 0x50078, 0x50079, 0x5007c, 0x5007d,
				      0x4001e, 0x4001f };
static __u32 mem[6][11], zero[6][11];
static unsigned int calls, fail, again, offset;

static int io(void *ctx, __u32 addr, __u32 *w, unsigned int n, int write)
{
	unsigned int i;

	assert(!ctx);
	for (i = 0; i < 6 && slot[i] - offset * (i < 4 ? 4 : 1) != addr; i++)
		;
	assert(i < 6 && n == (i < 4 ? 7 : 11));
	if (write) {
		if (i < 4)
			assert(!mem[4][10] && !mem[5][10]);
		memcpy(mem[i], w, n * 4);
	} else {
		memcpy(w, mem[i], n * 4);
	}
	return ++calls == fail || calls == again ? -ETIMEDOUT : 0;
}

static unsigned int extract(unsigned int d, unsigned int bit, unsigned int width)
{
	unsigned long long x = mem[d+4][bit/32];

	x |= (unsigned long long)mem[d+4][bit/32+1] << 32;
	return (x >> (bit%32)) & ((1ULL << width) - 1);
}

#ifdef VENDOR_CHECK
extern void vendor_key(__u32 *words);
extern void vendor_fib(__u32 *words);
extern void target_fib(__u32 *words);
static __u32 field[175];

void capture(unsigned int id, unsigned int val)
{
	assert(id < 175);
	field[id] = val;
}
#endif

int main(void)
{
	struct saturn_cls c = {0};
	struct saturn_hl_path path = { .vid = 111, .tpid = 1 };
	struct saturn_nat4 f = {
		.original = { 0xc0a80b01, 0xdf050505, 48401, 53 },
		.reply = { 0xdf050505, 0xc0000201, 53, 62123 },
		.proto = 17, .sid = 0xf513, .lan_port = 25, .wan_port = 24,
		.path = &path,
	};
	unsigned int i;

	assert(!saturn_cls_install(&c, &f, io, NULL));
	assert(saturn_cls_install(&c, &f, io, NULL) == -EBUSY);
	for (i = 0; i < 2; i++) {
		const struct saturn_hl_tuple4 *t = i ? &f.reply : &f.original;

#ifdef VENDOR_CHECK
		memset(field, 0xff, sizeof(field));
		vendor_key(mem[4+i]);
		vendor_fib(mem[2*i]);
		assert(!field[70] && field[71] == t->dport && field[72] == t->sport);
		assert(!field[73] && field[74] && !field[33] && !field[34]);
		assert(field[78] == 32 && field[79] == t->dst);
		assert(field[82] == 32 && field[83] == t->src);
		assert(!field[84] && field[85] == 17 && !field[40] && field[42] == 1);
		assert(!field[43] && field[44] == i * f.sid);
		assert(field[47] == !i && field[48] == i * 111);
		assert(field[49] == !i && field[50] == i);
		assert(!field[51] && field[52] == i && !field[67] && field[68] == 25-i);
		/* The two modules use different format-string indices. */
		assert(field[161] == 15 && field[163] == 15);
		assert(field[165] == 12+i && field[167] == 15);
		for (unsigned j = 162; j <= 174; j += 2)
			assert(field[j] == 1);
		assert(field[169] == 1 && field[171] == 1 && field[173] == 1);
#ifdef TARGET_FIB
		__u32 reference[14];
		memcpy(reference, &field[161], sizeof(reference));
		memset(field, 0xff, sizeof(field));
		/* Reproduce the original binding error with the target decoder. */
		__u32 old[7] = { [5] = 0xffff0000U, [6] = 0x33f + i * 64 };
		target_fib(old);
		assert(field[148] == 12+i && field[152] == 15);
		memset(field, 0xff, sizeof(field));
		target_fib(mem[2*i]);
		assert(!memcmp(reference, &field[148], sizeof(reference)));
#endif
#endif
		assert(mem[4+i][10] == 0x260000);
		assert(extract(i, 0, 3) == 0 && extract(i, 3, 16) == t->dport);
		assert(extract(i, 19, 16) == t->sport);
		assert(extract(i, 49, 7) == 32 && extract(i, 56, 32) == t->dst);
		assert(extract(i, 93, 7) == 32 && extract(i, 100, 32) == t->src);
		assert(extract(i, 132, 14) == 0x1022);
		assert(extract(i, 146, 16) == i * f.sid);
		assert(extract(i, 182, 12) == i * 111 && extract(i, 199, 2) == i);
		assert(extract(i, 229, 6) == 25-i);
		assert(mem[2*i][5] == (i ? 0xdfff0000U : 0xcfff0000U));
		assert(mem[2*i][6] == 0x3ff);
		assert(mem[2*i+1][6] == 0x800);
	}
	mem[5][2]++;
	assert(saturn_cls_io(&c, 5, io, NULL, 0, 0) == -ESTALE);
	assert(!saturn_cls_remove(&c, io, NULL));
	for (fail = 1; fail <= 18; fail++) {
		calls = 0;
		if (fail <= 12)
			assert(saturn_cls_install(&c, &f, io, NULL) == -ETIMEDOUT);
		else {
			assert(!saturn_cls_install(&c, &f, io, NULL));
			assert(saturn_cls_remove(&c, io, NULL) == -EIO);
			assert(!saturn_cls_remove(&c, io, NULL));
		}
		assert(!c.used && !memcmp(mem, zero, sizeof(mem)));
	}
	calls = 0;
	fail = 12;
	again = 13;
	assert(saturn_cls_install(&c, &f, io, NULL) == -EUCLEAN);
	assert(c.used && !saturn_cls_remove(&c, io, NULL));
	c.upstream_only = 1;
	f.lan_port = 6;
	again = fail = calls = 0;
	assert(!saturn_cls_install(&c, &f, io, NULL));
	assert(c.used == 5 && extract(0, 229, 6) == 6);
	assert(mem[4][10] && !memcmp(mem[5], zero[5], sizeof(mem[5])));
	assert(!saturn_cls_remove(&c, io, NULL));
	for (fail = 1; fail <= 16; fail++) {
		calls = 0;
		if (fail <= 11)
			assert(saturn_cls_install(&c, &f, io, NULL) == -ETIMEDOUT);
		else {
			assert(!saturn_cls_install(&c, &f, io, NULL));
			assert(saturn_cls_remove(&c, io, NULL) == -EIO);
			assert(!saturn_cls_remove(&c, io, NULL));
		}
		assert(!c.used && !memcmp(mem, zero, sizeof(mem)));
	}
	fail = 0;
	c.upstream_only = 0;
	for (offset = 0; offset <= 30; offset += 2) {
		c.offset = offset;
		assert(!saturn_cls_install(&c, &f, io, NULL));
		assert(c.used == 6);
		for (i = 0; i < 6; i++)
			assert(!saturn_cls_io(&c, i, io, NULL, 0, 0));
		assert(!saturn_cls_remove(&c, io, NULL));
		assert(!memcmp(mem, zero, sizeof(mem)));
	}
	offset = c.offset = 32;
	assert(saturn_cls_install(&c, &f, io, NULL) == -EINVAL);
	offset = c.offset = 1;
	assert(saturn_cls_install(&c, &f, io, NULL) == -EINVAL);
	offset = c.offset = 0;
	mem[5][10] = 1;
	assert(saturn_cls_install(&c, &f, io, NULL) == -EBUSY);
	assert(mem[5][10] == 1 && !c.used);
	path.vid = 43;
	assert(saturn_cls_install(&c, &f, io, NULL) == -EINVAL);
	puts("Saturn T1 key, T4 HashLite FIB and rollback checks passed");
}
