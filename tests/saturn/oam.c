// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "oam.h"

static uint8_t wire[1600];
static size_t wire_len;
static int broken;
static int send_frame(void *ctx, const uint8_t *f, size_t n)
{
	assert(!ctx && n >= 60 && n <= sizeof(wire));
	memcpy(wire, f, n);
	wire_len = n;
	return broken;
}

static size_t mk_ctc(uint8_t *f, uint8_t opcode, const uint8_t *data, size_t len)
{
	static const uint8_t peer[6] = { 2, 0, 0, 0, 0, 2 };

	memset(f, 0, 512);
	memcpy(f, (uint8_t[]){ 1, 0x80, 0xc2, 0, 0, 2 }, 6);
	memcpy(f + 6, peer, 6);
	f[12] = 0x88;
	f[13] = 9;
	f[14] = 3;
	f[15] = 0;
	f[16] = 0x50;
	f[17] = 0xfe;
	memcpy(f + 18, (uint8_t[]){ 0x11, 0x11, 0x11 }, 3);
	f[21] = opcode;
	if (len)
		memcpy(f + 22, data, len);
	return 22 + len;
}

int main(void)
{
	struct oam o = {
		.mac = {2,0,0,0,0,1}, .loid = "TEST", .password = "demo",
		.send = send_frame,
	};
	uint8_t f[64], auth[64] = {0};

	oam_tick(&o, 0, false);
	assert(!o.tx && o.state == WAIT_LLID);
	oam_tick(&o, 100, true);
	assert(o.tx == 1 && o.state == ACTIVE_SEND_LOCAL && wire[16] == 8);
	memcpy(f, wire, 60);
	f[11] = 2;
	f[24] = 0;
	memcpy(auth, f, 17);
	memcpy(auth + 17, (uint8_t[]){0xfe,0x11,0x11,0x11,5,1,0,1,1}, 9);
	oam_rx(&o, 105, auth, 60);
	assert(o.tx == 1 && o.auth == IDLE);
	for (unsigned i = 0; i <= 45; i++)
		oam_rx(&o, 106, f, i);
	assert(!o.rx);
	f[35] = 255;
	oam_rx(&o, 107, f, 60);
	assert(!o.rx);
	assert(wire[35] == 11 && wire[40] == 0 && wire[44] == 0x30);
	f[35] = 7;
	f[40] = 0x30;
	memset(f+41, 0, 19);
	oam_rx(&o, 110, f, 60);
	assert(o.state == SEND_LOCAL_REMOTE && o.ctc);
	oam_tick(&o, 220, true);
	assert(o.tx == 2 && wire[34] == 2 && !memcmp(f+19, wire+35, 15));
	memmove(f+50, f+34, 8);
	memcpy(f+34, wire+18, 16);
	f[34] = 2;
	oam_rx(&o, 230, f, 60);
	assert(o.state == SEND_LOCAL_REMOTE_OK);
	f[16] = 0x50;
	oam_rx(&o, 250, f, 60);
	assert(o.state == SEND_ANY);
	oam_tick(&o, 360, true);
	assert(wire[16] == 0x50);
	auth[11] = 3;
	oam_rx(&o, 370, auth, 60);
	auth[11] = 2;
	auth[24] = 40;
	oam_rx(&o, 380, auth, 60);
	assert(o.auth == IDLE);
	auth[24] = 1;
	oam_rx(&o, 390, auth, 60);
	assert(o.auth == SENT && wire[22] == 2 && wire[24] == 37);
	assert(!memcmp(wire+26, (uint8_t[20]){0}, 20));
	assert(!memcmp(wire+46, "TEST", 4) && !memcmp(wire+58, "demo", 4));
	unsigned tx = o.tx;
	oam_rx(&o, 400, auth, 60);
	assert(o.tx == tx);
	auth[22] = 4;
	oam_rx(&o, 420, auth, 60);
	assert(o.auth == FAILED);
	auth[22] = 1;
	broken = 1;
	oam_rx(&o, 1500, auth, 60);
	assert(o.errors == 1 && o.auth == IDLE);
	broken = 0;
	oam_rx(&o, 2600, auth, 60);
	auth[22] = 3;
	auth[24] = 0;
	oam_rx(&o, 2610, auth, 60);
	assert(o.auth == SUCCESS);
	{
		uint8_t frame[512];
		const uint8_t var_sn[] = { 0xc7, 0x00, 0x01, 0x00, 0x00 };
		const uint8_t var_bad[] = { 0xc7, 0x00, 0x7f, 0x00, 0x00 };
		const uint8_t set_vlan[] = {
			0x36, 0x00, 0x01, 0x01, 0x01,
			0xc7, 0x00, 0x21, 13,
			2, 0x81, 0x00, 0x00, 0x64,
			0x81, 0x00, 0x00, 0x65,
			0x88, 0xa8, 0x03, 0xe8,
			0, 0
		};
		const uint8_t get_vlan[] = {
			0x36, 0x00, 0x01, 0x01, 0x01,
			0xc7, 0x00, 0x21,
			0, 0
		};
		const uint8_t churn_req[] = { 0, 0 };
		size_t n;
		unsigned rej = o.rejected;

		n = mk_ctc(frame, 0x01, var_sn, sizeof(var_sn));
		oam_rx(&o, 2620, frame, n);
		assert(wire_len > 60 && wire[21] == 0x02);
		assert(wire[22] == 0xc7 && wire[23] == 0 && wire[24] == 1);
		assert(wire[25] == 54 && !memcmp(wire + 26, "HWTC", 4));
		assert(o.rejected == rej);

		n = mk_ctc(frame, 0x01, var_bad, sizeof(var_bad));
		oam_rx(&o, 2621, frame, n);
		assert(wire[21] == 0x02 && wire[25] == 0x86);

		n = mk_ctc(frame, 0x03, set_vlan, sizeof(set_vlan));
		oam_rx(&o, 2622, frame, n);
		assert(wire_len >= 60 && wire[21] == 0x04);
		assert(wire[22] == 0x36 && wire[27] == 0xc7 && wire[30] == 0x80);

		n = mk_ctc(frame, 0x01, get_vlan, sizeof(get_vlan));
		oam_rx(&o, 2623, frame, n);
		assert(wire[21] == 0x02 && wire[22] == 0x36);
		assert(wire[27] == 0xc7 && wire[28] == 0 && wire[29] == 0x21);
		assert(wire[30] == 13 && wire[31] == 2 && wire[32] == 0x81);
		assert(wire[35] == 0x64 && wire[36] == 0x81 && wire[39] == 0x65);
		assert(wire[43] == 0xe8);

		unsigned tx_churn = o.tx;
		unsigned rx_churn = o.rx;

		n = mk_ctc(frame, 0x09, churn_req, sizeof(churn_req));
		oam_rx(&o, 2624, frame, n);
		assert(o.tx == tx_churn && o.rx == rx_churn + 1);
		assert(!o.ctc_state.enc_on);
	}
	oam_tick(&o, 5250, true);
	assert(o.auth == IDLE && !o.ctc && o.timeouts == 1 && o.state == ACTIVE_SEND_LOCAL);
	oam_tick(&o, 5260, false);
	assert(o.state == WAIT_LLID && !o.peer[0]);
	puts("Saturn OAM discovery, peer, TLV, CTC auth, timeout and LLID checks passed");
}
