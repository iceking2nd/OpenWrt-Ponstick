/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * omcid_test_sec.c — Unit tests for RFC 4493 AES-CMAC-128 and ITU-T G.988 §9.13.11
 * ME 332 (Enhanced security control) 3-step symmetric mutual authentication.
 */
#include "omcid_test.h"
#include "omcid_sec.h"
#include "omcid_alarm.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include <stdlib.h>
#include <string.h>

static void t_sec_aes128_fips197(void)
{
	static const u8 key[16] = {
		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,
		0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,
	};
	static const u8 plain[16] = {
		0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
		0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff,
	};
	static const u8 encrypted[16] = {
		0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,
		0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a,
	};
	u8 out[16];

	omcid_aes128_encrypt(key, plain, out);
	expect(memcmp(out, encrypted, 16) == 0, "FIPS 197 AES-128 encrypt");
	omcid_aes128_decrypt(key, encrypted, out);
	expect(memcmp(out, plain, 16) == 0, "FIPS 197 AES-128 decrypt (ECB block)");
}
OMCID_UTEST(t_sec_aes128_fips197);

static void t_sec_aes_cmac_rfc4493(void)
{
	/* Official RFC 4493 Section 4 test vectors */
	static const u8 key[16] = {
		0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,
		0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c,
	};
	static const u8 msg[64] = {
		0x6b,0xc1,0xbe,0xe2,0x2e,0x40,0x9f,0x96,
		0xe9,0x3d,0x7e,0x11,0x73,0x93,0x17,0x2a,
		0xae,0x2d,0x8a,0x57,0x1e,0x03,0xac,0x9c,
		0x9e,0xb7,0x6f,0xac,0x45,0xaf,0x8e,0x51,
		0x30,0xc8,0x1c,0x46,0xa3,0x5c,0xe4,0x11,
		0xe5,0xfb,0xc1,0x19,0x1a,0x0a,0x52,0xef,
		0xf6,0x9f,0x24,0x45,0xdf,0x4f,0x9b,0x17,
		0xad,0x2b,0x41,0x7b,0xe6,0x6c,0x37,0x10,
	};
	static const u8 exp0[16] = {
		0xbb,0x1d,0x69,0x29,0xe9,0x59,0x37,0x28,
		0x7f,0xa3,0x7d,0x12,0x9b,0x75,0x67,0x46,
	};
	static const u8 exp16[16] = {
		0x07,0x0a,0x16,0xb4,0x6b,0x4d,0x41,0x44,
		0xf7,0x9b,0xdd,0x9d,0xd0,0x4a,0x28,0x7c,
	};
	static const u8 exp40[16] = {
		0xdf,0xa6,0x67,0x47,0xde,0x9a,0xe6,0x30,
		0x30,0xca,0x32,0x61,0x14,0x97,0xc8,0x27,
	};
	static const u8 exp64[16] = {
		0x51,0xf0,0xbe,0xbf,0x7e,0x3b,0x9d,0x92,
		0xfc,0x49,0x74,0x17,0x79,0x36,0x3c,0xfe,
	};
	u8 mac[16];

	omcid_aes_cmac128(key, msg, 0, mac);
	expect(memcmp(mac, exp0, 16) == 0, "RFC 4493 AES-CMAC-128: len=0");
	omcid_aes_cmac128(key, msg, 16, mac);
	expect(memcmp(mac, exp16, 16) == 0, "RFC 4493 AES-CMAC-128: len=16");
	omcid_aes_cmac128(key, msg, 40, mac);
	expect(memcmp(mac, exp40, 16) == 0, "RFC 4493 AES-CMAC-128: len=40");
	omcid_aes_cmac128(key, msg, 64, mac);
	expect(memcmp(mac, exp64, 16) == 0, "RFC 4493 AES-CMAC-128: len=64");
}
OMCID_UTEST(t_sec_aes_cmac_rfc4493);

static void test_rng_fixed(u8 *buf, u32 len)
{
	for (u32 i = 0; i < len; i++)
		buf[i] = (u8)(0xa0u + i);
}

static u16 g_avc_masks[8];
static u32 g_avc_cnt;

static int capture_notify(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	if (len >= 10 && frame[2] == OMCID_MT_AVC && g_avc_cnt < ARRAY_LEN(g_avc_masks))
		g_avc_masks[g_avc_cnt++] = get_be16(frame + 8);
	return 0;
}

static enum omci_result send_req(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 u8 action, const u8 *payload, u16 len, struct omci_rsp *rsp)
{
	struct omci_msg req;
	memset(&req, 0, sizeof req);
	req.class_id = 332u;
	req.instance = 0u;
	req.action = action;
	req.content = payload;
	req.content_len = len;
	memset(rsp, 0, sizeof *rsp);
	return me->cls->actions[action](ctx, mib, me, &req, rsp);
}

static void t_sec_me332_handshake(void)
{
	static const u8 psk_raw[16] = {
		0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,
		0x31,0x30,0x30,0x30,0x31,0x32,0x33,0x34,
	};
	u8 psk_check[16];
	omcid_sec_fill_psk((const u8 *)"10001234", 8, psk_check);
	expect(memcmp(psk_check, psk_raw, 16) == 0, "ME 332 PSK 0x55 left-pad");

	omcid_sec_psk_set("10001234");
	omcid_sec_rng_set(test_rng_fixed);
	omcid_ident_set(NULL);

	struct mib *mib = calloc(1, sizeof *mib);
	expect(mib != NULL, "ME 332 test: mib alloc");
	struct omci_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	mib_init_ex(&ctx, mib);

	struct me *me = mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0);
	expect(me != NULL, "ME 332 instance 0 auto-created");
	struct me *onug = mib_me_find(mib, 256u, 0u);
	expect(onug != NULL, "ME 332 standard test: ONU-G exists");
	memcpy(onug->data, "ZZZZ", 4);

	g_avc_cnt = 0;
	omcid_notify_hook_set(capture_notify);
	omcid_notify_enable(true);

	u8 buf[32];
	struct omci_rsp rsp;

	/* A trigger with no usable challenge fails; the next Attr 1 write resets its status. */
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x2000u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Attr 3 early trigger");
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, buf, 1u) == 0 && buf[0] == 4u,
	       "ME 332 unsupported challenge -> Attr 9 == 4 (failed)");
	g_avc_cnt = 0;

	/* Step 1: OLT Set Attr 1 (G.988 standard LSB: byte 15 bit 0 = 0x01 for AES-CMAC-128), clearing Attr 3 */
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x8000u);
	buf[17] = 0x01u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 18, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 1");
	expect(omcid_me_attr_get(&ctx, mib, me, 3u, buf, 1u) == 0 && buf[0] == 0u,
	       "ME 332 Attr 1 write clears Attr 3");

	/* OLT Set Attr 2 row 1 (16B challenge) */
	u8 olt_chal[16];
	for (u32 i = 0; i < 16; i++)
		olt_chal[i] = (u8)(0x10u + i);
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x4000u);
	buf[2] = 1u;
	memcpy(buf + 3, olt_chal, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 2");

	/* OLT Set Attr 3 = 1 (trigger ONU step 2) */
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x2000u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 3=1");
	expect(g_avc_cnt == 3 && g_avc_masks[0] == 0x0800u && g_avc_masks[1] == 0x0400u && g_avc_masks[2] == 0x0080u,
	       "ME 332 step 2 emits AVCs for Attr 5, 6, 9");
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, buf, 1u) == 0 && buf[0] == 0u,
	       "ME 332 authentication in progress keeps Attr 9 == 0 (1 and 2 are reserved)");
	expect(omcid_me_attr_get(&ctx, mib, me, 12u, buf, 2u) == 0 && get_be16(buf) == 128u,
	       "ME 332 effective key length is 128 bits");

	/* Verify Attr 6 via Get + Get Next against an independently computed vector. */
	static const u8 exp_onu_res[16] = {
		0x7e,0xa9,0x26,0x8a,0x9c,0x6c,0x40,0xff,
		0xa5,0xaf,0xf1,0x51,0xf4,0x9b,0xb3,0x07,
	};
	u8 onu_chal[16];
	test_rng_fixed(onu_chal, 16);

	set_be16(buf, 0x0400u); /* Attr 6 */
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET, buf, 2, &rsp) == OMCI_MR_OK, "ME 332 Get Attr 6 size");
	expect(get_be32(rsp.content + 3) == 16u, "ME 332 Attr 6 size == 16");

	set_be16(buf, 0x0400u);
	set_be16(buf + 2, 0u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET_NEXT, buf, 4, &rsp) == OMCI_MR_OK, "ME 332 GetNext Attr 6");
	expect(memcmp(rsp.content + 3, exp_onu_res, 16) == 0, "ME 332 ONU_result matches AES-CMAC-128");

	/* Step 3: an independently computed OLT_result; an Attr 7 write clears Attr 8. */
	u8 olt_res[16] = {
		0x55,0x1b,0x35,0x00,0x3c,0x6c,0x3a,0x6e,
		0x91,0xce,0x6e,0x78,0xca,0xfe,0x9a,0xdf,
	};
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0100u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Attr 8 early trigger");
	g_avc_cnt = 0;

	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0200u); /* Attr 7 */
	buf[2] = 1u;
	memcpy(buf + 3, olt_res, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 7");
	expect(omcid_me_attr_get(&ctx, mib, me, 8u, buf, 1u) == 0 && buf[0] == 0u,
	       "ME 332 Attr 7 write clears Attr 8");

	set_be16(buf, 0x0100u); /* Attr 8 = 1 */
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 8=1");
	expect(g_avc_cnt == 1 && g_avc_masks[0] == 0x0080u, "ME 332 step 3 emits AVC for Attr 9");

	/* Check Attr 9 == 3 (authenticated) and Attr 10 (MSK_name) */
	u8 auth_st = 0, msk_name[16], msk[16];
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, &auth_st, 1u) == 0 && auth_st == 3u,
	       "ME 332 Attr 9 == 3 (authenticated)");
	expect(omcid_me_attr_get(&ctx, mib, me, 10u, msk_name, 16u) == 0, "ME 332 Get Attr 10");

	static const u8 exp_msk[16] = {
		0x19,0x22,0xc2,0x28,0x38,0x20,0xbc,0xa0,
		0xc5,0x9c,0x33,0x51,0x73,0x2c,0x1c,0xc8,
	};
	static const u8 exp_msk_name[16] = {
		0x11,0xe1,0xad,0x18,0xd6,0x24,0xec,0x08,
		0xf7,0xe4,0xbe,0x94,0x51,0x0e,0x0b,0xa5,
	};
	expect(omcid_sec_msk_get(msk) && memcmp(msk, exp_msk, 16) == 0, "ME 332 derived MSK matches");
	expect(memcmp(msk_name, exp_msk_name, 16) == 0, "ME 332 MSK_name uses ONU_challenge | OLT_challenge | 8-byte pi");

	/* Broadcast key fragments are AES-ECB encrypted with the MSK on the OMCI wire. */
	static const u8 plain_key[16] = {
		0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
		0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff,
	};
	static const u8 encrypted_key[16] = {
		0xf6,0xb5,0x40,0xa5,0x1a,0xd7,0x2a,0x72,
		0xc0,0xf7,0x39,0x15,0xdb,0x00,0xa8,0x6b,
	};
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0020u); /* Attr 11 */
	buf[2] = 0u;            /* 16-byte fragment, set row */
	buf[3] = 0x40u;         /* key index 1, fragment 0 */
	memcpy(buf + 4, encrypted_key, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 20, &rsp) == OMCI_MR_OK, "ME 332 Set broadcast key row");
	u8 plain_out[16];
	expect(omcid_sec_broadcast_key_get(1u, 0u, plain_out) && memcmp(plain_out, plain_key, 16) == 0,
	       "ME 332 broadcast key AES-ECB decryption");

	set_be16(buf, 0x0020u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET, buf, 2, &rsp) == OMCI_MR_OK && get_be32(rsp.content + 3) == 18u,
	       "ME 332 Get broadcast key table size");
	set_be16(buf, 0x0020u);
	set_be16(buf + 2, 0u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET_NEXT, buf, 4, &rsp) == OMCI_MR_OK &&
	       rsp.content[3] == 0u && rsp.content[4] == 0x40u && memcmp(rsp.content + 5, encrypted_key, 16) == 0,
	       "ME 332 broadcast key AES-ECB encryption and read-back control");

	memset(buf + 2, 0, 18);
	buf[2] = 1u;            /* clear the specified row */
	buf[3] = 0x40u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 20, &rsp) == OMCI_MR_OK &&
	       !omcid_sec_broadcast_key_get(1u, 0u, plain_out), "ME 332 clear broadcast key row");

	/* Negative test: corrupt OLT_result -> Attr 9 == 4 (failed) */
	olt_res[0] ^= 0xffu;
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0200u);
	buf[2] = 1u;
	memcpy(buf + 3, olt_res, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 Set bad Attr 7");

	set_be16(buf, 0x0100u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 Set Attr 8=1 (bad)");
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, &auth_st, 1u) == 0 && auth_st == 4u,
	       "ME 332 bad OLT_result -> Attr 9 == 4 (failed)");
	expect(!omcid_sec_msk_get(msk), "ME 332 bad OLT_result clears MSK");

	omcid_notify_hook_set(NULL);
	omcid_sec_rng_set(NULL);
	omcid_sec_psk_set(NULL);
	omcid_ident_set(NULL);
	mib_free(mib);
	free(mib);
}
OMCID_UTEST(t_sec_me332_handshake);

static u8 g_order[16];
static u32 g_order_n;

static int order_notify(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	if (len >= 10 && frame[2] == OMCID_MT_AVC) {
		u16 mask = get_be16(frame + 8);
		if (g_order_n < ARRAY_LEN(g_order))
			g_order[g_order_n++] = mask == 0x0800u ? '5' : mask == 0x0400u ? '6' : mask == 0x0080u ? '9' : '?';
	}
	return 0;
}

static int order_tx(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	(void)frame;
	(void)len;
	if (g_order_n < ARRAY_LEN(g_order))
		g_order[g_order_n++] = 'R';
	return 0;
}

/* The Set Attr 3 response precedes the Asynchronous AVCs (G.988 Attr 5, 6 and 9 for a standard device). */
static void t_sec_step2_avc_after_response(void)
{
	omcid_sec_psk_set("10001234");
	omcid_sec_rng_set(test_rng_fixed);
	omcid_ident_set(NULL);
	struct mib *mib = calloc(1, sizeof *mib);
	expect(mib != NULL, "ME 332 ordering test: mib alloc");
	struct omci_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	mib_init_ex(&ctx, mib);
	struct me *me = mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0u);
	struct me *onug = mib_me_find(mib, 256u, 0u);
	expect(me != NULL && onug != NULL, "ME 332 ordering test: MEs exist");
	if (me && onug) {
		memcpy(onug->data, "ZZZZ", 4);
		g_order_n = 0;
		omcid_notify_hook_set(order_notify);
		omcid_notify_enable(true);

		u8 buf[32];
		struct omci_rsp rsp;
		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x8000u);
		buf[2] = 0x80u;
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 18, &rsp) == OMCI_MR_OK, "ordering: Set Attr 1");
		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x4000u);
		buf[2] = 1u;
		memcpy(buf + 3, "0123456789abcdef", 16u);
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ordering: Set Attr 2 row 1");

		u8 content[3];
		set_be16(content, 0x2000u);
		content[2] = 1u;
		u8 frame[OMCI_BASELINE_LEN];
		expect(omci_frame_baseline(frame, 0x1234u, (u8)(OMCI_MT_AR | OMCI_ACT_SET), 332u, 0u, content, 3u) ==
		       OMCI_BASELINE_LEN, "ordering: Set Attr 3 frame");
		g_order_n = 0;
		(void)omcid_core_handle(&ctx, mib, frame, sizeof frame, order_tx, NULL);
		expect(g_order_n == 4 && g_order[0] == 'R' && g_order[1] == '5' && g_order[2] == '6' && g_order[3] == '9',
		       "ME 332 Set Attr 3 response precedes AVC Attr 5, Attr 6 and Attr 9");
		expect(omcid_notify_held() == 0, "ME 332 deferred AVCs drained");
	}
	omcid_notify_hook_set(NULL);
	omcid_sec_rng_set(NULL);
	omcid_sec_psk_set(NULL);
	omcid_ident_set(NULL);
	mib_free(mib);
	free(mib);
}
OMCID_UTEST(t_sec_step2_avc_after_response);

/* ours (prx300): with enhanced security control off (no gpon.onu.omci_psk) the registered ME 332 is a store — the OLT's
 * writes are kept and no authentication step runs (the same early trigger that fails the handshake above with the setting on) */
static void t_sec_me332_off_store(void)
{
	omcid_sec_psk_set("10001234");   /* (on for the build: the class and its instance 0, as the module makes them) */
	omcid_sec_rng_set(test_rng_fixed);
	omcid_ident_set(NULL);
	struct mib *mib = calloc(1, sizeof *mib);
	expect(mib != NULL, "ME 332 off: mib alloc");
	struct omci_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	mib_init_ex(&ctx, mib);
	struct me *me = mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0);
	expect(me != NULL, "ME 332 off: instance 0 (built with the setting on)");
	omcid_sec_psk_set(NULL);
	expect(!omcid_sec_enabled(), "ME 332 off: the setting cleared");
	g_avc_cnt = 0;
	omcid_notify_hook_set(capture_notify);
	omcid_notify_enable(true);

	u8 buf[32], v = 0xffu;
	struct omci_rsp rsp;
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x8000u);
	buf[17] = 0x01u;
	expect(me && send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 18, &rsp) == OMCI_MR_OK, "ME 332 off: Set Attr 1 stored");
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x4000u);
	buf[2] = 1u;
	for (u32 i = 0; i < 16; i++)
		buf[3 + i] = (u8)(0x10u + i);
	expect(me && send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "ME 332 off: Set Attr 2 row stored");
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x2000u);
	buf[2] = 1u;
	expect(me && send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "ME 332 off: Set Attr 3 = 1 answered 0");
	expect(me && omcid_me_attr_get(&ctx, mib, me, 3u, &v, 1u) == 0 && v == 1u, "ME 332 off: Attr 3 holds the OLT's 1");
	v = 0xffu;
	expect(me && omcid_me_attr_get(&ctx, mib, me, 9u, &v, 1u) == 0 && v == 0u,
	       "ME 332 off: Attr 9 stays 0 (indeterminate): no authentication step ran");
	expect(g_avc_cnt == 0, "ME 332 off: no AVC sent");

	omcid_notify_hook_set(NULL);
	omcid_sec_rng_set(NULL);
	omcid_ident_set(NULL);
	mib_free(mib);
	free(mib);
}
OMCID_UTEST(t_sec_me332_off_store);

/* ours (prx300): with the setting off, ME 332 is in the MIB's class table for a persona that states it (the GR141DG: its own
 * class entry, its template line, its upload plan) and for no other (the FGW6 states none; no persona) */
static int me332_registered(const struct omcid_persona *p)
{
	struct mib *mib = calloc(1, sizeof *mib);
	struct omci_ctx ctx;
	int reg;
	if (!mib)
		return -1;
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	omcid_test_persona_set(p);
	mib_init_ex(&ctx, mib);
	reg = mib_class_lookup(mib, OMCID_ME_ENHANCED_SEC_CTRL) != NULL;
	omcid_test_persona_set(NULL);
	mib_free(mib);
	free(mib);
	return reg;
}

static void t_sec_me332_off_persona(void)
{
	const struct omcid_persona *g = omcid_persona_find("gr141dg"), *f = omcid_persona_find("fgw6");
	omcid_sec_psk_set(NULL);
	expect(g != NULL && f != NULL, "ME 332 off: the GR141DG and FGW6 personas are in the shipped library");
	expect(g && me332_registered(g) == 1, "ME 332 off: registered for the GR141DG, which states it");
	expect(f && me332_registered(f) == 0, "ME 332 off: not registered for the FGW6, which states none");
	expect(me332_registered(NULL) == 0, "ME 332 off: not registered with no persona");
	omcid_sec_psk_set("auto");
	expect(f && me332_registered(f) == 1, "ME 332 on: registered (the handler) whatever the persona");
	omcid_sec_psk_set(NULL);
}
OMCID_UTEST(t_sec_me332_off_persona);


static void t_sec_huawei_private_handshake(void)
{
	static const u8 olt_chal[48] = {
		0xdd,0xc8,0x54,0x30,0xe4,0xf8,0xb2,0xdc,0x21,0xdf,0x50,0xcc,0x7f,0x97,0x5e,0x3c,
		0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x2f,
		0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,
	};
	static const u8 onu_chal[48] = {
		0x86,0xd4,0x55,0x7c,0x87,0x6d,0xeb,0x39,0x3e,0xe7,0xfe,0xbd,0xce,0xb9,0x7d,0x98,
		0x84,0xdc,0x73,0x54,0xbd,0x96,0x9a,0x8a,0x62,0xc3,0x52,0xc3,0x13,0xf4,0x6f,0xbb,
		0xe5,0xfd,0x53,0x07,0xdf,0x14,0x44,0x63,0x56,0x11,0x56,0x9b,0x8b,0x0e,0x00,0x0b,
	};
	static const u8 onu_res[16] = {
		0xc1,0xa0,0x76,0x6f,0xa4,0xff,0x5f,0x86,0x42,0x00,0xff,0x8c,0x48,0xd1,0xf1,0xd3,
	};
	static const u8 olt_res[16] = {
		0x99,0xbd,0xcc,0x29,0x3c,0x60,0x50,0x75,0xfd,0xbc,0x03,0xb6,0x5b,0xaf,0x99,0x84,
	};
	static const u8 exp_msk[16] = {
		0x3f,0x45,0xae,0x92,0x18,0xde,0x53,0x86,0x75,0x51,0x16,0x08,0x2f,0x81,0xb2,0x8d,
	};
	static const u8 exp_msk_name[16] = {
		0x2c,0x23,0xd6,0x6e,0xa6,0x94,0xe9,0x22,0x7f,0x96,0x75,0x98,0xc9,0x4d,0xe6,0x64,
	};
	static const u8 sn[8] = { 'H','W','T','C',0x3d,0x27,0x9a,0xa8 };
	static const char loid[] = "1080011B99435EC0";
	static const char lpwd[] = "TESTLPWD0123";
	struct omcid_cfg cfg;
	const char *const uci[] = {
		"gpon.onu.vendor_id", "HWTC",
		"gpon.onu.omci_loid", loid,
		"gpon.onu.omci_lpwd", lpwd,
		"gpon.onu.omci_psk", "auto",
		NULL,
	};
	expect(omcid_test_cli_env_byname(&cfg, uci, NULL), "Huawei ME 332 test: UCI environment builds");
	struct omci_ctx ctx = *omcid_test_cli_ctx();
	struct mib *mib = omcid_test_cli_mib();
	cfg.id.on = true;
	cfg.id.vendor_src = OMCID_ID_CONFIG;
	memcpy(cfg.id.vendor, "HWTC", 4);
	cfg.id.cred_src[0] = cfg.id.cred_src[1] = OMCID_CRED_CONFIG;
	snprintf(cfg.id.cred[0], sizeof cfg.id.cred[0], "%s", loid);
	snprintf(cfg.id.cred[1], sizeof cfg.id.cred[1], "%s", lpwd);
	omcid_ident_set(&cfg.id);
	omcid_test_cli_serial(sn);
	(void)mib_me_delete(mib, 256u, 0u);
	struct me *onug = mib_me_create(mib, 256u, 0u, NULL);
	omcid_onu_g_logical_set(true);
	omcid_ident_set(&cfg.id);
	omcid_sec_rng_set(test_rng_fixed);
	expect(onug != NULL, "Huawei ME 332 test: ONU-G exists");
	expect(omcid_sec_enabled(), "Huawei ME 332 UCI omci_psk enabled");
	expect(mib_class_lookup(mib, OMCID_ME_ENHANCED_SEC_CTRL) != NULL, "Huawei ME 332 class registered");
	struct me *me = mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0u);
	expect(me != NULL, "Huawei ME 332 instance 0 auto-created");
	{
		u8 key_len[2] = { 0 };
		expect(omcid_me_attr_get(&ctx, mib, me, 12u, key_len, sizeof key_len) == 0 && get_be16(key_len) == 128u,
		       "Huawei ME 332 template init sets 128-bit key length");
	}

	g_avc_cnt = 0;
	omcid_notify_hook_set(capture_notify);
	omcid_notify_enable(true);
	u8 buf[64];
	struct omci_rsp rsp;

	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x8000u);
	buf[2] = 0x80u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 18, &rsp) == OMCI_MR_OK, "Huawei ME 332 Set Attr 1");
	for (u32 row = 0; row < 3; row++) {
		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x4000u);
		buf[2] = (u8)(row + 1u);
		memcpy(buf + 3, olt_chal + row * 16u, 16);
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK,
		       "Huawei ME 332 Set Attr 2 row");
	}
	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x2000u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "Huawei ME 332 trigger step 2");
	expect(g_avc_cnt == 2 && g_avc_masks[0] == 0x0800u && g_avc_masks[1] == 0x0400u,
	       "Huawei ME 332 step 2 emits AVCs for Attr 5 and 6");

	set_be16(buf, 0x0800u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET, buf, 2, &rsp) == OMCI_MR_OK &&
	       get_be32(rsp.content + 3) == 48u, "Huawei ME 332 Attr 5 is 48 bytes");
	set_be16(buf, 0x0800u);
	set_be16(buf + 2, 0u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET_NEXT, buf, 4, &rsp) == OMCI_MR_OK &&
	       memcmp(rsp.content + 3, onu_chal, 29) == 0, "Huawei ME 332 Attr 5 ciphertext block 0");
	set_be16(buf, 0x0800u);
	set_be16(buf + 2, 1u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET_NEXT, buf, 4, &rsp) == OMCI_MR_OK &&
	       memcmp(rsp.content + 3, onu_chal + 29, 19) == 0, "Huawei ME 332 Attr 5 ciphertext block 1");

	set_be16(buf, 0x0400u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET, buf, 2, &rsp) == OMCI_MR_OK &&
	       get_be32(rsp.content + 3) == 16u, "Huawei ME 332 Attr 6 is 16 bytes");
	set_be16(buf, 0x0400u);
	set_be16(buf + 2, 0u);
	expect(send_req(&ctx, mib, me, OMCI_ACT_GET_NEXT, buf, 4, &rsp) == OMCI_MR_OK &&
	       memcmp(rsp.content + 3, onu_res, 16) == 0, "Huawei ME 332 Attr 6 uses encrypted ONU challenge");

	memset(buf, 0, sizeof buf);
	set_be16(buf, 0x0200u);
	buf[2] = 1u;
	memcpy(buf + 3, olt_res, 16);
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "Huawei ME 332 Set Attr 7");
	g_avc_cnt = 0;
	set_be16(buf, 0x0100u);
	buf[2] = 1u;
	expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "Huawei ME 332 trigger step 3");
	expect(g_avc_cnt == 1, "Huawei ME 332 step 3 emits AVC");

	u8 auth_st = 0, msk[16], msk_name[16];
	expect(omcid_me_attr_get(&ctx, mib, me, 9u, &auth_st, 1u) == 0 && auth_st == 3u,
	       "Huawei ME 332 authentication succeeds");
	expect(omcid_sec_msk_get(msk) && memcmp(msk, exp_msk, 16) == 0, "Huawei ME 332 MSK matches");
	expect(omcid_me_attr_get(&ctx, mib, me, 10u, msk_name, 16u) == 0 &&
	       memcmp(msk_name, exp_msk_name, 16) == 0, "Huawei ME 332 MSK_name matches");

	omcid_notify_hook_set(NULL);
	omcid_sec_rng_set(NULL);
	omcid_sec_psk_set(NULL);
	omcid_ident_set(NULL);
	omcid_test_cli_env_byname_end();
}
OMCID_UTEST(t_sec_huawei_private_handshake);

static u8 g_committed_msk[16];
static u8 g_committed_sn[8];
static u32 g_commit_cnt;

static void order_msk_commit(struct omci_ctx *ctx, const u8 msk[16], const u8 sn[8])
{
	(void)ctx;
	memcpy(g_committed_msk, msk, 16u);
	memcpy(g_committed_sn, sn, 8u);
	g_commit_cnt++;
	if (g_order_n < ARRAY_LEN(g_order))
		g_order[g_order_n++] = 'K';
}

/* ITU-T G.9807.1 §C.15.5.2 / Figure C.15.8:
 *  - OMCI_IK = AES-CMAC-128(AES-CMAC-128(MSK, SN || PON-TAG || "SessionK"), "OMCIIntegrityKey")
 *  - Set Attr 8=1 response ('R') leaves under the old OMCI_IK, THEN the MSK commit hook ('K')
 *    switches OMCI_IK, and THEN the deferred Attr 9 AVC ('9') leaves under the new OMCI_IK.
 *  - On authentication failure, the commit hook does NOT fire ('R' followed directly by '9'). */
static void t_sec_step3_omci_ik_transition(void)
{
	/* 1. Verify G.987.3 / G.9807.1 OMCI_IK key hierarchy */
	static const u8 test_msk[16] = {
		0x19,0x22,0xc2,0x28,0x38,0x20,0xbc,0xa0,
		0xc5,0x9c,0x33,0x51,0x73,0x2c,0x1c,0xc8,
	};
	static const u8 test_sn[8] = { 'Z','Z','Z','Z',0x01,0x02,0x03,0x04 };
	static const u8 test_tag[8] = { 'H','W','T','C',' ','P','O','N' };
	u8 sk_in[24], exp_sk[16], exp_ik[16], got_ik[16];
	memcpy(sk_in, test_sn, 8u);
	memcpy(sk_in + 8u, test_tag, 8u);
	memcpy(sk_in + 16u, "SessionK", 8u);
	omcid_aes_cmac128(test_msk, sk_in, sizeof sk_in, exp_sk);
	omcid_aes_cmac128(exp_sk, (const u8 *)"OMCIIntegrityKey", 16u, exp_ik);
	omcid_sec_derive_omci_ik(test_msk, test_sn, test_tag, got_ik);
	expect(memcmp(got_ik, exp_ik, 16u) == 0, "ME 332 OMCI_IK derivation matches G.9807.1 C.15.5.2");

	/* 2. Verify ordering: Set Attr 8 response ('R') -> MSK commit ('K') -> Attr 9 AVC ('9') */
	omcid_sec_psk_set("10001234");
	omcid_sec_rng_set(test_rng_fixed);
	omcid_ident_set(NULL);
	struct mib *mib = calloc(1, sizeof *mib);
	expect(mib != NULL, "step3 ordering: mib alloc");
	struct omci_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	mib_init_ex(&ctx, mib);
	struct me *me = mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0u);
	struct me *onug = mib_me_find(mib, 256u, 0u);
	expect(me != NULL && onug != NULL, "step3 ordering: MEs exist");
	if (me && onug) {
		u8 active_sn[8] = { 0 };
		memcpy(onug->data, "ZZZZ", 4u);
		expect(omcid_me_attr_get(&ctx, mib, onug, 3u, active_sn, 8u) == 0, "step3 ordering: read active SN");
		omcid_notify_hook_set(order_notify);
		omcid_sec_msk_hook_set(order_msk_commit);
		omcid_notify_enable(true);

		u8 buf[32], psk[16], olt_chal[16], onu_chal[16], msg[41], olt_res[16];
		struct omci_rsp rsp;
		omcid_sec_fill_psk((const u8 *)"10001234", 8u, psk);
		memcpy(olt_chal, "0123456789abcdef", 16u);
		test_rng_fixed(onu_chal, 16u);

		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x8000u);
		buf[2] = 0x80u;
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 18, &rsp) == OMCI_MR_OK, "step3 ordering: Set Attr 1");
		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x4000u);
		buf[2] = 1u;
		memcpy(buf + 3, olt_chal, 16u);
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "step3 ordering: Set Attr 2");
		set_be16(buf, 0x2000u);
		buf[2] = 1u;
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 3, &rsp) == OMCI_MR_OK, "step3 ordering: Set Attr 3");

		msg[0] = 1u;
		memcpy(msg + 1, onu_chal, 16u);
		memcpy(msg + 17, olt_chal, 16u);
		memcpy(msg + 33, active_sn, 8u);
		omcid_aes_cmac128(psk, msg, sizeof msg, olt_res);

		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x0200u);
		buf[2] = 1u;
		memcpy(buf + 3, olt_res, 16u);
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "step3 ordering: Set Attr 7");

		u8 content[3], frame[OMCI_BASELINE_LEN];
		set_be16(content, 0x0100u);
		content[2] = 1u;
		expect(omci_frame_baseline(frame, 0x5678u, (u8)(OMCI_MT_AR | OMCI_ACT_SET), 332u, 0u, content, 3u) ==
		       OMCI_BASELINE_LEN, "step3 ordering: Set Attr 8 frame");

		g_order_n = 0;
		g_commit_cnt = 0;
		memset(g_committed_msk, 0, sizeof g_committed_msk);
		memset(g_committed_sn, 0xff, sizeof g_committed_sn);
		(void)omcid_core_handle(&ctx, mib, frame, sizeof frame, order_tx, NULL);

		u8 exp_msk[16], msk_in[32];
		memcpy(msk_in, olt_chal, 16u);
		memcpy(msk_in + 16u, onu_chal, 16u);
		omcid_aes_cmac128(psk, msk_in, sizeof msk_in, exp_msk);

		expect(g_order_n == 3 && g_order[0] == 'R' && g_order[1] == 'K' && g_order[2] == '9',
		       "ME 332 Set Attr 8 response ('R') precedes OMCI_IK commit ('K') which precedes Attr 9 AVC ('9')");
		expect(g_commit_cnt == 1u && memcmp(g_committed_msk, exp_msk, 16u) == 0 &&
		       memcmp(g_committed_sn, active_sn, 8u) == 0,
		       "ME 332 commit hook receives exact MSK and ONU SN");

		/* 3. Negative case: bad OLT_result must NOT invoke commit hook */
		olt_res[0] ^= 0xffu;
		memset(buf, 0, sizeof buf);
		set_be16(buf, 0x0200u);
		buf[2] = 1u;
		memcpy(buf + 3, olt_res, 16u);
		expect(send_req(&ctx, mib, me, OMCI_ACT_SET, buf, 19, &rsp) == OMCI_MR_OK, "step3 bad: Set Attr 7");

		expect(omci_frame_baseline(frame, 0x5679u, (u8)(OMCI_MT_AR | OMCI_ACT_SET), 332u, 0u, content, 3u) ==
		       OMCI_BASELINE_LEN, "step3 bad: Set Attr 8 frame");
		g_order_n = 0;
		g_commit_cnt = 0;
		(void)omcid_core_handle(&ctx, mib, frame, sizeof frame, order_tx, NULL);
		expect(g_commit_cnt == 0u && g_order_n == 2 && g_order[0] == 'R' && g_order[1] == '9',
		       "ME 332 failed auth emits response then Attr 9 AVC without switching OMCI_IK");
	}
	omcid_sec_msk_hook_set(NULL);
	omcid_notify_hook_set(NULL);
	omcid_sec_rng_set(NULL);
	omcid_sec_psk_set(NULL);
	omcid_ident_set(NULL);
	mib_free(mib);
	free(mib);
}
OMCID_UTEST(t_sec_step3_omci_ik_transition);
