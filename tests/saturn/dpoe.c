// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "oam.h"

#ifndef PON
#define PON "/sys/class/saturn-pon/pon0/"
#endif

static uint8_t wire[1600];
static size_t wire_len;
static int send_frame(void *ctx, const uint8_t *f, size_t n)
{
	(void)ctx;
	assert(n >= 60 && n <= sizeof(wire));
	memcpy(wire, f, n);
	wire_len = n;
	return 0;
}

static size_t mk_dpoe(uint8_t *f, uint8_t opcode, const uint8_t *data, size_t len)
{
	static const uint8_t dst[6] = { 1, 0x80, 0xc2, 0, 0, 2 };
	static const uint8_t src[6] = { 2, 0, 0, 0, 0, 2 };

	memset(f, 0, 512);
	memcpy(f, dst, 6);
	memcpy(f + 6, src, 6);
	f[12] = 0x88;
	f[13] = 9;
	f[14] = 3;
	f[16] = 0x50;
	f[17] = 0xfe;
	memcpy(f + 18, (uint8_t[]){ 0x00, 0x10, 0x00 }, 3);
	f[21] = opcode;
	if (len)
		memcpy(f + 22, data, len);
	return 22 + len;
}

int main(void)
{
	struct oam o = {
		.mac = { 2, 0, 0, 0, 0, 1 },
		.peer = { 2, 0, 0, 0, 0, 2 },
		.send = send_frame,
	};
	uint8_t f[512];
	size_t n;
	FILE *lf;

	o.state = SEND_ANY;
	lf = fopen(PON "llid", "w");
	assert(lf);
	fputs("reg_mask=0x00000001\nen_mask=0x00000001\n", lf);
	fclose(lf);

	/* GET device info object [0xd6][id][len][payload]. */
	const uint8_t get_info[] = { 0xd6, 0x00, 0x00, 0x00 };
	n = mk_dpoe(f, 0x01, get_info, sizeof(get_info));
	oam_rx(&o, 100, f, n);
	assert(o.dpoe_rx == 1 && o.dpoe_tx == 1);
	assert(wire[21] == 0x02);
	assert(!memcmp(wire + 18, "\x00\x10\x00", 3));
	assert(wire[22] == 0xd6 && wire[23] == 0 && wire[24] == 0);
	assert(wire[25] == 6 && !memcmp(wire + 26, o.mac, 6));

	/* GET LLID masks object [1]. */
	const uint8_t get_llid[] = { 0xd6, 0x00, 0x01, 0x00 };
	n = mk_dpoe(f, 0x01, get_llid, sizeof(get_llid));
	oam_rx(&o, 101, f, n);
	assert(o.dpoe_tx == 2 && wire[21] == 0x02);
	assert(wire[25] == 8);
	assert(wire[26] == 0 && wire[27] == 0 && wire[28] == 0 &&
	       wire[29] == 1 && wire[30] == 0 && wire[31] == 0 &&
	       wire[32] == 0 && wire[33] == 1);

	/* SET object [2] returns status success. */
	const uint8_t set_obj[] = { 0xd6, 0x00, 0x02, 0x00 };
	n = mk_dpoe(f, 0x03, set_obj, sizeof(set_obj));
	oam_rx(&o, 102, f, n);
	assert(o.dpoe_tx == 3 && wire[21] == 0x04);
	assert(wire[22] == 0xd6 && wire[23] == 0 && wire[24] == 2);
	assert(wire[25] == 1 && wire[26] == 0);

	/* Multicast control/registration and key exchange opcodes. */
	uint8_t mc[6] = { 0 };
	n = mk_dpoe(f, 0x05, mc, sizeof(mc));
	oam_rx(&o, 103, f, n);
	assert(o.dpoe_tx == 4 && wire[21] == 0x0a);

	n = mk_dpoe(f, 0x06, mc, sizeof(mc));
	oam_rx(&o, 104, f, n);
	assert(o.dpoe_tx == 5 && wire[21] == 0x07);

	n = mk_dpoe(f, 0x08, mc, sizeof(mc));
	oam_rx(&o, 105, f, n);
	assert(o.dpoe_tx == 5);

	const uint8_t bad_get[] = { 0xd6, 0x00, 0x00 };
	n = mk_dpoe(f, 0x01, bad_get, sizeof(bad_get));
	unsigned int rej = o.rejected;
	oam_rx(&o, 106, f, n);
	assert(o.rejected == rej + 1);

	puts("Saturn DPoE OAM object core checks passed");
	return 0;
}
