// SPDX-License-Identifier: GPL-2.0+
#include <assert.h>
#include <stdio.h>
#include "ca_saturn_hl_pair.h"

static struct ram {
	__u32 tags[1024], actions[2048][6], ages[64][2], egress[64][3], ports[3];
} ram, saved;

static unsigned int calls, fail, writes, map_ports = 1;

static int xfer(void *ctx, __u32 addr, __u32 *words, unsigned int count, int write)
{
	__u32 *ptr;

	assert(ctx == &ram);
	if (addr >= SATURN_PAIR_PORT) {
		assert(map_ports);
		assert(addr < SATURN_PAIR_PORT + 3 && count == 1);
		ptr = &ram.ports[addr - SATURN_PAIR_PORT];
	} else if (addr >= SATURN_PAIR_L3E) {
		assert(addr < SATURN_PAIR_L3E + 64 && count == 3);
		ptr = ram.egress[addr - SATURN_PAIR_L3E];
	} else if (addr >= 0x6000) {
		assert(addr < 0x6040 && count == 2);
		ptr = ram.ages[addr - 0x6000];
	} else if (addr >= 0x3000) {
		assert(addr < 0x3800 && count == 6);
		ptr = ram.actions[addr - 0x3000];
	} else {
		assert(addr >= 0x1000 && addr < 0x1400 && count == 1);
		ptr = &ram.tags[addr - 0x1000];
	}
	if (write) {
		writes++;
		memcpy(ptr, words, count * 4);
	} else {
		memcpy(words, ptr, count * 4);
	}
	return ++calls == fail ? -ETIMEDOUT : 0;
}

static void check_sample(const struct saturn_hl_pair *p)
{
	unsigned int saved_calls = calls, saved_writes = writes;
	__u8 age[2] = { 19, 21 };

	for (fail = 1; fail <= 10; fail++) {
		calls = 0;
		assert(saturn_pair_sample(p, xfer, &ram, age) == -ETIMEDOUT);
		assert(age[0] == 19 && age[1] == 21);
	}
	fail = 0;
	for (unsigned int i = 0; i < 2; i++) {
		const struct saturn_hl_dir *d = &p->dir[i];
		unsigned int idx = d->index;
		__u32 *fields[] = { &ram.tags[idx], &ram.actions[idx][5],
			&ram.actions[idx+1024][0], &ram.egress[d->if_id][2] };

		for (unsigned int j = 0; j < 4; j++) {
			*fields[j] ^= 1;
			assert(saturn_pair_sample(p, xfer, &ram, age) == -ESTALE);
			assert(age[0] == 19 && age[1] == 21);
			*fields[j] ^= 1;
		}
	}
	for (unsigned int i = 0; i < 16; i++) {
		unsigned int idx = p->dir[1].index;
		assert(!saturn_hl_age_update(ram.ages[idx/16], idx%16, i));
		assert(!saturn_pair_sample(p, xfer, &ram, age));
		assert(age[0] == 7 && age[1] == i);
		assert(!saturn_hl_age_update(ram.ages[idx/16], idx%16, 7));
	}
	assert(writes == saved_writes);
	calls = saved_calls;
}

static void exercise(struct saturn_nat4 ct, unsigned int groups)
{
	struct saturn_hl_pair p = {0};
	struct saturn_hl_tuple4 up = ct.original, down = ct.reply;
	struct saturn_hl_action a;
	unsigned int i, n, total, row;

	memset(&ram, 0, sizeof(ram));
	ram.ports[0] = 0x1c0187;
	ram.ports[1] = 7;
	ram.ports[2] = 9;
	memset(ram.actions, 0xab, sizeof(ram.actions));
	assert(!saturn_nat4_build(&p, &ct));
	row = saturn_hl_row(p.dir[0].match.selector);
	for (i = 0; i < 7; i++)
		ram.tags[row * 16 + i] = i + 1;
	ram.ages[row][0] = 0x7654321;
	saved = ram;
	calls = fail = 0;
	assert(!saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports));
	if (ct.path && map_ports) {
		assert(ram.ports[0] == 0x1c018f);
		assert(ram.ports[1] == 13 && ram.ports[2] == 13);
	}
	assert(p.groups == groups && p.dir[0].index != p.dir[1].index);
	assert(p.dir[0].index == row * 16 + 7);
	assert(ram.ages[row][0] == 0x77654321);
	if (groups == 1)
		assert(ram.ages[row][1] == 7);
	up.src = ct.reply.dst;
	up.sport = ct.reply.dport;
	down.dst = ct.original.src;
	down.dport = ct.original.sport;
	for (i = 0; i < 2; i++) {
		n = p.dir[i].index;
		assert(ram.tags[n] == p.dir[i].match.tag);
		saturn_hl_nat4(&a, i ? &ct.reply : &ct.original, i ? &down : &up);
		if (ct.path) {
			struct saturn_l3e_if e;

			assert(!saturn_hl_path_pack(&a, &e, ct.path, ct.sid, i));
			assert(!memcmp(ram.egress[ct.path->hop[i].if_id], e.word, sizeof(e)));
		}
		assert(!memcmp(ram.actions[n], a.word, 24));
		assert(!memcmp(ram.actions[n + 1024], a.word + 6, 24));
	}
	assert(saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports) == -EBUSY);
	if (ct.path)
		check_sample(&p);
	n = calls;
	assert(!saturn_pair_restore(&p, xfer, &ram));
	total = calls;
	assert(!memcmp(&ram, &saved, sizeof(ram)));
	for (fail = 1; fail <= total; fail++) {
		calls = 0;
		if (fail <= n) {
			assert(saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports) == -ETIMEDOUT);
		} else {
			assert(!saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports));
			assert(saturn_pair_restore(&p, xfer, &ram) == -EIO);
			assert(!saturn_pair_restore(&p, xfer, &ram));
		}
		assert(!memcmp(&ram, &saved, sizeof(ram)));
	}
	fail = writes = 0;
	if (ct.path) {
		ram.egress[ct.path->hop[1].if_id][2] = 1;
		assert(saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports) == -EBUSY);
		ram = saved;
	}
	ram.tags[p.dir[1].index] = p.dir[1].match.tag;
	assert(saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports) == -EBUSY);
	ram = saved;
	ram.ages[row][0] |= 1U << 28;
	assert(saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports) == -EBUSY);
	ram = saved;
	for (i = 7; i < 16; i++)
		ram.tags[row * 16 + i] = i + 1;
	assert(saturn_pair_prepare(&p, &ct, xfer, &ram, map_ports) == -EBUSY);
	assert(!writes);
	printf("HashLite proto %u, %u rows, %s: %u injected failures passed\n",
	       ct.proto, groups, !ct.path ? "pair" : map_ports ? "path" : "online", total);
}

int main(void)
{
	struct saturn_hl_path path = {
		.hop = { { {2}, {4}, 62 }, { {6}, {8}, 63 } },
		.vid = 111, .gem = 4, .tcont = 1, .ttl_cmd = 1, .pol_en = 1,
	};
	struct saturn_nat4 ct = {
		.original = { 0xc0000201, 0xcb007109, 54321, 443 },
		.reply = { 0xcb007109, 0xc6336407, 443, 45678 },
		.sid = 0x1357, .proto = 6, .lan_port = 6, .wan_port = 24,
	};
	struct saturn_hl_pair p = {0};
	unsigned int i;

	assert(!saturn_nat4_build(&p, &ct));
	exercise(ct, 2);
	ct.path = &path;
	exercise(ct, 2);
	map_ports = 0;
	exercise(ct, 2);
	map_ports = 1;
	ct.path = NULL;
	ct.proto = 17;
	ct.reply.dport = ct.original.sport;
	for (i = 1; i < 65535; i++) {
		ct.sid = i;
		assert(!saturn_nat4_build(&p, &ct));
		if (saturn_hl_row(p.dir[0].match.selector) == saturn_hl_row(p.dir[1].match.selector))
			break;
	}
	assert(i < 65535);
	exercise(ct, 1);
	ct.path = &path;
	exercise(ct, 1);
	map_ports = 0;
	exercise(ct, 1);
	ct.sid = 0;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	ct.sid = 42;
	ct.reply.src++;
	assert(saturn_nat4_build(&p, &ct) == -EINVAL);
	return 0;
}
