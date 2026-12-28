/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * omcid_me_sec.c — ITU-T G.988 §9.13.11 ME 332 (Enhanced security control).
 *
 * G.988 3-step symmetric mutual authentication (AES-CMAC-128), plus Huawei's
 * private AES-ECB ONU challenge format and PSK source selection.
 * Self-registers via OMCID_GROUP(sec_group) with auto-created instance 0.
 */
#include "omcid.h"
#include "omcid_alarm.h"
#include "omcid_equip.h"
#include "omcid_sec.h"
#include "omcid_table.h"
#include "../uboot_inspect/ui.h"
#include "base/base.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

/* ========================================================================
 * Minimal FIPS 197 AES-128 + RFC 4493 AES-CMAC-128
 * ======================================================================== */

static const u8 aes_sbox[256] = {
	0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
	0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
	0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
	0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
	0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
	0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
	0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
	0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
	0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
	0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
	0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
	0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
	0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
	0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
	0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
	0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

static const u8 aes_inv_sbox[256] = {
	0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
	0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
	0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
	0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
	0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
	0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
	0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
	0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
	0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
	0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
	0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
	0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
	0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
	0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
	0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
	0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d,
};

static const u8 aes_rcon[10] = {
	0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36,
};

static inline u8 gf_xtime(u8 x)
{
	return (u8)((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u));
}

static void aes128_expand_key(const u8 key[16], u8 rk[176])
{
	memcpy(rk, key, 16);
	for (u32 i = 4; i < 44; i++) {
		u8 t[4];
		memcpy(t, rk + (i - 1u) * 4u, 4);
		if ((i & 3u) == 0u) {
			u8 tmp = t[0];
			t[0] = (u8)(aes_sbox[t[1]] ^ aes_rcon[(i >> 2) - 1u]);
			t[1] = aes_sbox[t[2]];
			t[2] = aes_sbox[t[3]];
			t[3] = aes_sbox[tmp];
		}
		for (u32 j = 0; j < 4; j++)
			rk[i * 4u + j] = (u8)(rk[(i - 4u) * 4u + j] ^ t[j]);
	}
}

void omcid_aes128_encrypt(const u8 key[16], const u8 in[16], u8 out[16])
{
	u8 rk[176];
	u8 s[16];

	aes128_expand_key(key, rk);
	for (u32 i = 0; i < 16; i++)
		s[i] = (u8)(in[i] ^ rk[i]);

	for (u32 round = 1; round <= 10; round++) {
		u8 t[16];
		/* SubBytes + ShiftRows */
		t[0]  = aes_sbox[s[0]];  t[1]  = aes_sbox[s[5]];
		t[2]  = aes_sbox[s[10]]; t[3]  = aes_sbox[s[15]];
		t[4]  = aes_sbox[s[4]];  t[5]  = aes_sbox[s[9]];
		t[6]  = aes_sbox[s[14]]; t[7]  = aes_sbox[s[3]];
		t[8]  = aes_sbox[s[8]];  t[9]  = aes_sbox[s[13]];
		t[10] = aes_sbox[s[2]];  t[11] = aes_sbox[s[7]];
		t[12] = aes_sbox[s[12]]; t[13] = aes_sbox[s[1]];
		t[14] = aes_sbox[s[6]];  t[15] = aes_sbox[s[11]];

		if (round < 10u) {
			/* MixColumns */
			for (u32 c = 0; c < 4; c++) {
				u8 *p = t + c * 4u;
				u8 a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
				u8 x = (u8)(a0 ^ a1 ^ a2 ^ a3);
				p[0] = (u8)(a0 ^ x ^ gf_xtime((u8)(a0 ^ a1)));
				p[1] = (u8)(a1 ^ x ^ gf_xtime((u8)(a1 ^ a2)));
				p[2] = (u8)(a2 ^ x ^ gf_xtime((u8)(a2 ^ a3)));
				p[3] = (u8)(a3 ^ x ^ gf_xtime((u8)(a3 ^ a0)));
			}
		}
		for (u32 i = 0; i < 16; i++)
			s[i] = (u8)(t[i] ^ rk[round * 16u + i]);
	}
	memcpy(out, s, 16);
}

static u8 gf_mul(u8 a, u8 b)
{
	u8 out = 0;
	while (b) {
		if (b & 1u)
			out ^= a;
		a = gf_xtime(a);
		b >>= 1;
	}
	return out;
}

void omcid_aes128_decrypt(const u8 key[16], const u8 in[16], u8 out[16])
{
	u8 rk[176];
	u8 s[16];

	aes128_expand_key(key, rk);
	for (u32 i = 0; i < 16; i++)
		s[i] = (u8)(in[i] ^ rk[160u + i]);

	for (int round = 9; round >= 0; round--) {
		u8 t[16];
		/* InvShiftRows + InvSubBytes */
		t[0]  = aes_inv_sbox[s[0]];  t[1]  = aes_inv_sbox[s[13]];
		t[2]  = aes_inv_sbox[s[10]]; t[3]  = aes_inv_sbox[s[7]];
		t[4]  = aes_inv_sbox[s[4]];  t[5]  = aes_inv_sbox[s[1]];
		t[6]  = aes_inv_sbox[s[14]]; t[7]  = aes_inv_sbox[s[11]];
		t[8]  = aes_inv_sbox[s[8]];  t[9]  = aes_inv_sbox[s[5]];
		t[10] = aes_inv_sbox[s[2]];  t[11] = aes_inv_sbox[s[15]];
		t[12] = aes_inv_sbox[s[12]]; t[13] = aes_inv_sbox[s[9]];
		t[14] = aes_inv_sbox[s[6]];  t[15] = aes_inv_sbox[s[3]];

		for (u32 i = 0; i < 16; i++)
			s[i] = (u8)(t[i] ^ rk[round * 16 + i]);
		if (round > 0) {
			/* InvMixColumns */
			for (u32 c = 0; c < 4; c++) {
				u8 *p = s + c * 4u;
				u8 a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
				p[0] = (u8)(gf_mul(a0, 14u) ^ gf_mul(a1, 11u) ^ gf_mul(a2, 13u) ^ gf_mul(a3, 9u));
				p[1] = (u8)(gf_mul(a0, 9u) ^ gf_mul(a1, 14u) ^ gf_mul(a2, 11u) ^ gf_mul(a3, 13u));
				p[2] = (u8)(gf_mul(a0, 13u) ^ gf_mul(a1, 9u) ^ gf_mul(a2, 14u) ^ gf_mul(a3, 11u));
				p[3] = (u8)(gf_mul(a0, 11u) ^ gf_mul(a1, 13u) ^ gf_mul(a2, 9u) ^ gf_mul(a3, 14u));
			}
		}
	}
	memcpy(out, s, 16);
}

static void cmac_subkey(const u8 in[16], u8 out[16])
{
	u8 carry = 0;
	for (int i = 15; i >= 0; i--) {
		u8 b = in[i];
		out[i] = (u8)((b << 1) | carry);
		carry = (u8)((b >> 7) & 1u);
	}
	if (in[0] & 0x80u)
		out[15] ^= 0x87u;
}

void omcid_aes_cmac128(const u8 key[16], const u8 *msg, u32 len, u8 out[16])
{
	u8 zero[16] = { 0 };
	u8 l[16], k1[16], k2[16];
	u8 x[16] = { 0 };
	u8 y[16];
	u8 m_last[16];
	u32 nblocks = (len + 15u) / 16u;
	bool complete;

	omcid_aes128_encrypt(key, zero, l);
	cmac_subkey(l, k1);
	cmac_subkey(k1, k2);

	if (nblocks == 0u) {
		nblocks = 1u;
		complete = false;
	} else {
		complete = (len % 16u) == 0u;
	}

	for (u32 b = 0; b + 1u < nblocks; b++) {
		for (u32 i = 0; i < 16; i++)
			y[i] = (u8)(x[i] ^ msg[b * 16u + i]);
		omcid_aes128_encrypt(key, y, x);
	}

	if (complete) {
		const u8 *last = msg + (nblocks - 1u) * 16u;
		for (u32 i = 0; i < 16; i++)
			m_last[i] = (u8)(last[i] ^ k1[i]);
	} else {
		u32 rem = len - (nblocks - 1u) * 16u;
		memset(m_last, 0, sizeof m_last);
		if (rem > 0u)
			memcpy(m_last, msg + (nblocks - 1u) * 16u, rem);
		m_last[rem] = 0x80u;
		for (u32 i = 0; i < 16; i++)
			m_last[i] ^= k2[i];
	}

	for (u32 i = 0; i < 16; i++)
		y[i] = (u8)(x[i] ^ m_last[i]);
	omcid_aes128_encrypt(key, y, out);
}

/* ========================================================================
 * ITU-T G.988 §9.13.11 ME 332 (Enhanced security control)
 * ======================================================================== */

#define C332 332u
#define BIT(n) ((u16)(0x8000u >> ((n) - 1u)))

#define SEC_TBL_MASK (BIT(2) | BIT(5) | BIT(6) | BIT(7) | BIT(11))
#define SEC_CAP_AES_CMAC_128 0x80u
#define SEC_SEL_AES_CMAC_128 1u

#define SEC_AUTH_INDETERMINATE 0u
#define SEC_AUTH_SUCCESS       3u
#define SEC_AUTH_FAILED        4u

#define SEC_MAX_ROWS   8u
#define SEC_ROW_BYTES  16u
#define SEC_MAX_CHAL   (SEC_MAX_ROWS * SEC_ROW_BYTES) /* 128 B */
#define SEC_ONU_CHAL_BYTES 48u
#define SEC_ONU_HEADER_BYTES 15u
#define SEC_BCAST_MAX  8u

/* Data layout inside me->data (table attributes hold their 4-byte u32 byte-size or staging row) */
enum {
	O_OLT_CAPS     = 0,   /* attr 1: 16B */
	O_OLT_CHAL_ROW = 16,  /* attr 2: 17B (table row staging for Set) */
	O_OLT_CHAL_ST  = 33,  /* attr 3: 1B */
	O_ONU_SEL_CAP  = 34,  /* attr 4: 1B */
	O_ONU_CHAL_LEN = 35,  /* attr 5: 4B (table byte length for AVC/Get) */
	O_ONU_RES_LEN  = 39,  /* attr 6: 4B (table byte length for AVC/Get) */
	O_OLT_RES_ROW  = 43,  /* attr 7: 17B (table row staging for Set) */
	O_OLT_RES_ST   = 60,  /* attr 8: 1B */
	O_ONU_AUTH_ST  = 61,  /* attr 9: 1B */
	O_MSK_NAME     = 62,  /* attr 10: 16B */
	O_BCAST_ROW    = 78,  /* attr 11: 18B (table row staging for Set) */
	O_EFF_KEY_LEN  = 96,  /* attr 12: 2B */
	DATA_SIZE      = 98,
};

static const struct me_attr sec_attrs[] = {
	{  1, 16, O_OLT_CAPS,     0, 1, "olt_crypto_capabilities" },
	{  2, 17, O_OLT_CHAL_ROW, 1, 1, "olt_random_challenge_table" },
	{  3,  1, O_OLT_CHAL_ST,  1, 1, "olt_challenge_status" },
	{  4,  1, O_ONU_SEL_CAP,  1, 0, "onu_selected_crypto_capabilities" },
	{  5,  4, O_ONU_CHAL_LEN, 1, 0, "onu_random_challenge_table" },
	{  6,  4, O_ONU_RES_LEN,  1, 0, "onu_authentication_result_table" },
	{  7, 17, O_OLT_RES_ROW,  0, 1, "olt_authentication_result_table" },
	{  8,  1, O_OLT_RES_ST,   1, 1, "olt_result_status" },
	{  9,  1, O_ONU_AUTH_ST,  1, 0, "onu_authentication_status" },
	{ 10, 16, O_MSK_NAME,     1, 0, "master_session_key_name" },
	{ 11, 18, O_BCAST_ROW,    1, 1, "broadcast_key_table" },
	{ 12,  2, O_EFF_KEY_LEN,  1, 0, "effective_key_length" },
};

/* Per-daemon ME 332 state (single instance 0) */
struct sec_state {
	u8   olt_chal[SEC_MAX_CHAL];
	u8   olt_chal_rows;
	u8   onu_chal[SEC_ONU_CHAL_BYTES];
	u32  onu_chal_len;
	u8   onu_res[SEC_ROW_BYTES];
	u32  onu_res_len;
	u8   olt_res[SEC_MAX_CHAL];
	u8   olt_res_rows;
	u8   bcast[SEC_BCAST_MAX][18];
	u8   bcast_rows;
	u8   psk_source;
	u8   msk[16];
	bool msk_valid;
	u8   pending_sn[8];
	bool msk_pending;
};

static struct sec_state g_sec;
static u8 g_explicit_psk[16];
static bool g_have_explicit_psk;
static bool g_sec_enabled;
static void (*g_rng_fn)(u8 *buf, u32 len);
static omcid_sec_msk_fn g_msk_fn;

static void default_rng(u8 *buf, u32 len)
{
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	u32 got = 0;
	if (fd >= 0) {
		while (got < len) {
			ssize_t r = read(fd, buf + got, len - got);
			if (r <= 0)
				break;
			got += (u32)r;
		}
		close(fd);
	}
	/* Fallback PRNG if /dev/urandom unavailable */
	static u32 seed = 0x5a3c9617u;
	while (got < len) {
		seed = seed * 1664525u + 1013904223u;
		buf[got++] = (u8)(seed >> 24);
	}
}

void omcid_sec_derive_omci_ik(const u8 msk[16], const u8 sn[8], const u8 pon_tag[8], u8 omci_ik[16])
{
	static const u8 session_k[8] = { 'S','e','s','s','i','o','n','K' };
	static const u8 omci_ik_lbl[16] = {
		'O','M','C','I','I','n','t','e','g','r','i','t','y','K','e','y',
	};
	u8 sk_in[24];
	u8 sk[16];

	memcpy(sk_in, sn, 8u);
	memcpy(sk_in + 8u, pon_tag, 8u);
	memcpy(sk_in + 16u, session_k, 8u);
	omcid_aes_cmac128(msk, sk_in, sizeof sk_in, sk);
	omcid_aes_cmac128(sk, omci_ik_lbl, sizeof omci_ik_lbl, omci_ik);
	memset(sk, 0, sizeof sk);
}

void omcid_sec_rng_set(void (*fn)(u8 *buf, u32 len))
{
	g_rng_fn = fn;
}

void omcid_sec_msk_hook_set(omcid_sec_msk_fn fn)
{
	g_msk_fn = fn;
}

void omcid_sec_msk_commit(struct omci_ctx *ctx)
{
	if (!g_sec.msk_pending)
		return;
	g_sec.msk_pending = false;
	if (g_sec.msk_valid && g_msk_fn)
		g_msk_fn(ctx, g_sec.msk, g_sec.pending_sn);
}

bool omcid_sec_msk_get(u8 out[16])
{
	if (!g_sec.msk_valid)
		return false;
	if (out)
		memcpy(out, g_sec.msk, 16);
	return true;
}

bool omcid_sec_broadcast_key_get(u8 key_index, u8 fragment, u8 out[16])
{
	for (u32 i = 0; i < g_sec.bcast_rows; i++) {
		const u8 *row = g_sec.bcast[i];
		if ((row[1] >> 6) == key_index && (row[1] & 0x0fu) == fragment) {
			if (out)
				memcpy(out, row + 2, 16);
			return true;
		}
	}
	return false;
}

void omcid_sec_fill_psk(const u8 *src, u32 len, u8 out[16])
{
	if (!src || len == 0u) {
		memset(out, 0x55, 16);
		return;
	}
	if (len >= 16u) {
		memcpy(out, src + (len - 16u), 16);
	} else {
		u32 pad = 16u - len;
		memset(out, 0x55, pad);
		memcpy(out + pad, src, len);
	}
}

static int hex_nibble(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

bool omcid_sec_enabled(void)
{
	return g_sec_enabled;
}

void omcid_sec_psk_set(const char *psk_str)
{
	if (!psk_str || !psk_str[0]) {
		g_sec_enabled = false;
		g_have_explicit_psk = false;
		memset(g_explicit_psk, 0, sizeof g_explicit_psk);
		return;
	}
	g_sec_enabled = true;
	if (str_eq(psk_str, "auto")) {
		g_have_explicit_psk = false;
		memset(g_explicit_psk, 0, sizeof g_explicit_psk);
		return;
	}
	const char *p = psk_str;
	if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
		p += 2;
	size_t n = strlen(p);
	if (n == 32u) {
		u8 raw[16];
		bool ok = true;
		for (u32 i = 0; i < 16u; i++) {
			int hi = hex_nibble(p[i * 2u]);
			int lo = hex_nibble(p[i * 2u + 1u]);
			if (hi < 0 || lo < 0) {
				ok = false;
				break;
			}
			raw[i] = (u8)((hi << 4) | lo);
		}
		if (ok) {
			memcpy(g_explicit_psk, raw, 16);
			g_have_explicit_psk = true;
			return;
		}
	}
	omcid_sec_fill_psk((const u8 *)psk_str, (u32)strlen(psk_str), g_explicit_psk);
	g_have_explicit_psk = true;
}

static u32 trim_right_len(const u8 *buf, u32 max_len)
{
	u32 n = 0;
	while (n < max_len && buf[n] != 0u)
		n++;
	while (n > 0u && buf[n - 1u] == ' ')
		n--;
	return n;
}

static void read_onu_sn(struct omci_ctx *ctx, struct mib *mib, u8 sn[8])
{
	memset(sn, 0, 8);
	if (!mib)
		return;
	struct me *onug = mib_me_find(mib, 256u, 0u);
	if (!onug)
		return;
	(void)omcid_me_attr_get(ctx, mib, onug, 3u, sn, 8u);
}

static bool sec_huawei_mode(struct omci_ctx *ctx, struct mib *mib)
{
	struct me *onug = mib ? mib_me_find(mib, 256u, 0u) : NULL;
	u8 vendor[4] = { 0 };
	return g_sec.olt_chal_rows == 3u && onug &&
	       omcid_me_attr_get(ctx, mib, onug, 1u, vendor, sizeof vendor) == 0 &&
	       memcmp(vendor, "HWTC", 4) == 0;
}

static void read_onu_g_credential(struct me *onug, u8 attr, u8 *out, u32 len)
{
	u8 data[OMCID_ME_DATA_MAX];
	memcpy(data, onug->data, sizeof data);
	omcid_onu_g_logical_readout(onug, data);
	memcpy(out, data + (attr == 10u ? 32u : 56u), len);
}

/* Huawei's SN-derived AES-ECB keys (HN8145X6N omci_me_enhanced_sec_ctrl.c):
 *   Up = MD5("HWOLT" | uppercase_hex(SN) | "HWONT" | 55 66)
 *   Dn = MD5("HWOLT" | uppercase_hex(SN) | "HWONT" | 88 77)
 * The firmware hard-codes a 29-byte template with the 16-byte SN slot at offset 5
 * and a trailing NUL, so the MD5 input is the 28-byte C string without the NUL. */
static void sec_aes_ecb_key(struct omci_ctx *ctx, struct mib *mib, bool down, u8 out[16])
{
	static const char hex[] = "0123456789ABCDEF";
	static const u8 suffix_up[2] = { 0x55u, 0x66u };
	static const u8 suffix_dn[2] = { 0x88u, 0x77u };
	u8 sn[8], ascii[16];
	struct ui_md5 md5;

	read_onu_sn(ctx, mib, sn);
	for (u32 i = 0; i < 8; i++) {
		ascii[i * 2u] = (u8)hex[sn[i] >> 4];
		ascii[i * 2u + 1u] = (u8)hex[sn[i] & 0x0fu];
	}
	ui_md5_init(&md5);
	ui_md5_update(&md5, (const u8 *)"HWOLT", 5u);
	ui_md5_update(&md5, ascii, sizeof ascii);
	ui_md5_update(&md5, (const u8 *)"HWONT", 5u);
	ui_md5_update(&md5, down ? suffix_dn : suffix_up, 2u);
	ui_md5_final(&md5, out);
}

static u8 sec_prepare_onu_challenge(struct omci_ctx *ctx, struct mib *mib)
{
	u8 first[16], key[16];
	u8 row0, row1, source, type;

	/* OLT Attr 2 row 1: AES-ECB(Dn, plaintext), then 16-bit swaps at
	 * 0/4/6/8. The ONU header echoes the pre-swap first two bytes. */
	memcpy(first, g_sec.olt_chal, sizeof first);
	sec_aes_ecb_key(ctx, mib, true, key);
	omcid_aes128_decrypt(key, first, first);
	row0 = first[0];
	row1 = first[1];
	static const u8 swap_off[] = { 0u, 4u, 6u, 8u };
	for (u32 i = 0; i < ARRAY_LEN(swap_off); i++) {
		u8 off = swap_off[i];
		u8 tmp = first[off];
		first[off] = first[off + 1u];
		first[off + 1u] = tmp;
	}
	if (first[4] == 0x83u && first[5] == 0u && first[6] == 0u && first[7] == 0u &&
	    memcmp(first + 10, "HWTC", 4) == 0) {
		u8 s = first[14];
		if (s >= 1u && s <= 4u) {
			source = s;
			type = 0u;
		} else {
			source = 3u;
			type = 3u;
		}
	} else {
		source = 3u;
		type = 2u;
	}
	if (g_have_explicit_psk)
		source = 4u;

	memset(g_sec.onu_chal, 0, SEC_ONU_HEADER_BYTES);
	g_sec.onu_chal[0] = row0;
	g_sec.onu_chal[1] = row1;
	g_sec.onu_chal[2] = 0x21u;
	g_sec.onu_chal[3] = 0x0bu;
	g_sec.onu_chal[4] = 1u;
	g_sec.onu_chal[9] = 5u;
	g_sec.onu_chal[10] = type;
	memcpy(g_sec.onu_chal + 11, "HWTC", 4);
	if (g_rng_fn)
		g_rng_fn(g_sec.onu_chal + SEC_ONU_HEADER_BYTES, SEC_ONU_CHAL_BYTES - SEC_ONU_HEADER_BYTES);
	else
		default_rng(g_sec.onu_chal + SEC_ONU_HEADER_BYTES, SEC_ONU_CHAL_BYTES - SEC_ONU_HEADER_BYTES);
	g_sec.onu_chal_len = SEC_ONU_CHAL_BYTES;

	sec_aes_ecb_key(ctx, mib, false, key);
	for (u32 off = 0; off < SEC_ONU_CHAL_BYTES; off += SEC_ROW_BYTES)
		omcid_aes128_encrypt(key, g_sec.onu_chal + off, g_sec.onu_chal + off);
	return source;
}

static void resolve_psk(struct omci_ctx *ctx, struct mib *mib, u8 source, u8 psk[16])
{
	if (source == 4u || g_have_explicit_psk) {
		memcpy(psk, g_explicit_psk, 16);
		return;
	}
	struct me *onug = mib ? mib_me_find(mib, 256u, 0u) : NULL;
	if (onug) {
		u8 loid[24] = { 0 };
		u8 lpwd[12] = { 0 };
		u32 loid_len = 0, lpwd_len = 0;

		if (source != 1u) {
			read_onu_g_credential(onug, 10u, loid, sizeof loid);
			loid_len = trim_right_len(loid, sizeof loid);
			read_onu_g_credential(onug, 11u, lpwd, sizeof lpwd);
			lpwd_len = trim_right_len(lpwd, sizeof lpwd);
		}
		if (source == 3u) {
			if (lpwd_len > 0u) {
				omcid_sec_fill_psk(lpwd, lpwd_len, psk);
				return;
			}
			if (loid_len > 0u) {
				omcid_sec_fill_psk(loid, loid_len, psk);
				return;
			}
		} else if (source == 2u) {
			if (loid_len > 0u) {
				omcid_sec_fill_psk(loid, loid_len, psk);
				return;
			}
			if (lpwd_len > 0u) {
				omcid_sec_fill_psk(lpwd, lpwd_len, psk);
				return;
			}
		}
		u8 sn[8] = { 0 };
		if (omcid_me_attr_get(ctx, mib, onug, 3u, sn, sizeof sn) == 0) {
			omcid_sec_fill_psk(sn, 8u, psk);
			return;
		}
	}
	memset(psk, 0x55, 16);
}

static bool ct_eq16(const u8 a[16], const u8 b[16])
{
	u8 diff = 0;
	for (u32 i = 0; i < 16u; i++)
		diff |= (u8)(a[i] ^ b[i]);
	return diff == 0u;
}

static void sec_init(struct mib *mib, struct me *me)
{
	(void)mib;
	memset(&g_sec, 0, sizeof g_sec);
	memset(me->data, 0, DATA_SIZE);
	me->data[O_OLT_CAPS] = SEC_CAP_AES_CMAC_128;
	me->data[O_ONU_AUTH_ST] = SEC_AUTH_INDETERMINATE;
	set_be16(me->data + O_EFF_KEY_LEN, 128u);
}

static void sec_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(&g_sec, 0, sizeof g_sec);
}

static enum omci_result sec_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, sec_init);
}

static enum omci_result sec_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     u8 attr, u8 *buf, u32 cap, u32 *size)
{
	(void)ctx;
	(void)mib;
	(void)me;
	switch (attr) {
	case 2: {
		u32 need = (u32)g_sec.olt_chal_rows * 17u;
		if (need > cap)
			return OMCI_MR_PARAM_ERR;
		for (u32 r = 0; r < g_sec.olt_chal_rows; r++) {
			buf[r * 17u] = (u8)(r + 1u);
			memcpy(buf + r * 17u + 1u, g_sec.olt_chal + r * 16u, 16u);
		}
		*size = need;
		return OMCI_MR_OK;
	}
	case 5:
		if (g_sec.onu_chal_len > cap)
			return OMCI_MR_PARAM_ERR;
		if (g_sec.onu_chal_len)
			memcpy(buf, g_sec.onu_chal, g_sec.onu_chal_len);
		*size = g_sec.onu_chal_len;
		return OMCI_MR_OK;
	case 6:
		if (g_sec.onu_res_len > cap)
			return OMCI_MR_PARAM_ERR;
		if (g_sec.onu_res_len)
			memcpy(buf, g_sec.onu_res, g_sec.onu_res_len);
		*size = g_sec.onu_res_len;
		return OMCI_MR_OK;
	case 7: {
		u32 need = (u32)g_sec.olt_res_rows * 17u;
		if (need > cap)
			return OMCI_MR_PARAM_ERR;
		for (u32 r = 0; r < g_sec.olt_res_rows; r++) {
			buf[r * 17u] = (u8)(r + 1u);
			memcpy(buf + r * 17u + 1u, g_sec.olt_res + r * 16u, 16u);
		}
		*size = need;
		return OMCI_MR_OK;
	}
	case 11: {
		u32 need = (u32)g_sec.bcast_rows * 18u;
		if (need > cap)
			return OMCI_MR_PARAM_ERR;
		for (u32 r = 0; r < g_sec.bcast_rows; r++) {
			buf[r * 18u] = (u8)(g_sec.bcast[r][0] & 0xf0u);
			buf[r * 18u + 1u] = g_sec.bcast[r][1];
			if (g_sec.msk_valid)
				omcid_aes128_encrypt(g_sec.msk, g_sec.bcast[r] + 2, buf + r * 18u + 2u);
			else
				memcpy(buf + r * 18u + 2u, g_sec.bcast[r] + 2, 16u);
		}
		*size = need;
		return OMCI_MR_OK;
	}
	default:
		return OMCI_MR_ATTR_FAILED;
	}
}

static bool sec_has_aes_cmac_128(const u8 caps[16])
{
	/* ITU-T G.988 §9.13.11: 128-bit bitmap, bit 1 (AES-CMAC-128) is LSB of byte 15 (0x01).
	 * Also accept MSB-first byte 0 bit 7 (0x80) for backward compatibility. */
	return ((caps[15] & 0x01u) != 0u) || ((caps[0] & SEC_CAP_AES_CMAC_128) != 0u);
}

static void sec_run_step2(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (!sec_has_aes_cmac_128(me->data + O_OLT_CAPS) || g_sec.olt_chal_rows == 0u) {
		me->data[O_ONU_SEL_CAP] = 0u;
		me->data[O_ONU_AUTH_ST] = SEC_AUTH_FAILED;
		g_sec.onu_chal_len = 0u;
		g_sec.onu_res_len = 0u;
		g_sec.msk_valid = false;
		set_be32(me->data + O_ONU_CHAL_LEN, 0u);
		set_be32(me->data + O_ONU_RES_LEN, 0u);
		memset(me->data + O_MSK_NAME, 0, 16);
		(void)omcid_avc_send(ctx, me, 9u);
		return;
	}

	bool huawei = sec_huawei_mode(ctx, mib);
	if (huawei) {
		g_sec.psk_source = sec_prepare_onu_challenge(ctx, mib);
	} else {
		g_sec.psk_source = g_have_explicit_psk ? 4u : 2u;
		if (g_rng_fn)
			g_rng_fn(g_sec.onu_chal, SEC_ROW_BYTES);
		else
			default_rng(g_sec.onu_chal, SEC_ROW_BYTES);
		g_sec.onu_chal_len = SEC_ROW_BYTES;
	}

	u8 psk[16];
	resolve_psk(ctx, mib, g_sec.psk_source, psk);

	/*
	 * G.988 §9.13.11:
	 * ONU_result = AES-CMAC-128(PSK, ONU_selected_cap(1B) | OLT_challenge | ONU_challenge | 0x00*8)
	 */
	u32 olt_len = (u32)g_sec.olt_chal_rows * 16u;
	u8 msg[1u + SEC_MAX_CHAL + SEC_ONU_CHAL_BYTES + 8u];
	u32 pos = 0;
	msg[pos++] = SEC_SEL_AES_CMAC_128;
	memcpy(msg + pos, g_sec.olt_chal, olt_len);
	pos += olt_len;
	memcpy(msg + pos, g_sec.onu_chal, g_sec.onu_chal_len);
	pos += g_sec.onu_chal_len;
	memset(msg + pos, 0, 8u);
	pos += 8u;

	omcid_aes_cmac128(psk, msg, pos, g_sec.onu_res);
	g_sec.onu_res_len = SEC_ROW_BYTES;
	g_sec.msk_valid = false;

	me->data[O_ONU_SEL_CAP] = SEC_SEL_AES_CMAC_128;
	me->data[O_ONU_AUTH_ST] = SEC_AUTH_INDETERMINATE;
	set_be32(me->data + O_ONU_CHAL_LEN, g_sec.onu_chal_len);
	set_be32(me->data + O_ONU_RES_LEN, g_sec.onu_res_len);
	memset(me->data + O_MSK_NAME, 0, 16);

	(void)omcid_avc_send(ctx, me, 5u);
	(void)omcid_avc_send(ctx, me, 6u);
	/* Huawei's private handshake announces only the challenge and result; G.988 also announces Attr 9. */
	if (!huawei)
		(void)omcid_avc_send(ctx, me, 9u);
}

static void sec_run_step3(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	static const u8 pi_const[8] = { 0x31, 0x41, 0x59, 0x26, 0x53, 0x58, 0x97, 0x93 };
	/* Huawei's private step 3 repeats the 8-byte constant to 16 bytes. */
	static const u8 pi_const16[16] = {
		0x31, 0x41, 0x59, 0x26, 0x53, 0x58, 0x97, 0x93,
		0x31, 0x41, 0x59, 0x26, 0x53, 0x58, 0x97, 0x93,
	};
	bool huawei = sec_huawei_mode(ctx, mib);
	const u8 *pi = huawei ? pi_const16 : pi_const;
	u32 pi_len = huawei ? 16u : 8u;

	if (g_sec.olt_chal_rows == 0u || g_sec.onu_chal_len == 0u || g_sec.olt_res_rows == 0u) {
		me->data[O_ONU_AUTH_ST] = SEC_AUTH_FAILED;
		g_sec.msk_valid = false;
		memset(me->data + O_MSK_NAME, 0, 16);
		(void)omcid_avc_send(ctx, me, 9u);
		return;
	}

	u8 psk[16];
	u8 sn[8];
	resolve_psk(ctx, mib, g_sec.psk_source ? g_sec.psk_source : 2u, psk);
	read_onu_sn(ctx, mib, sn);

	/*
	 * G.988 §9.13.11:
	 * OLT_result = AES-CMAC-128(PSK, ONU_selected_cap(1B) | ONU_challenge | OLT_challenge | ONU_SN(8B))
	 */
	u32 olt_len = (u32)g_sec.olt_chal_rows * 16u;
	u8 msg[1u + SEC_ONU_CHAL_BYTES + SEC_MAX_CHAL + 8u];
	u32 pos = 0;
	msg[pos++] = me->data[O_ONU_SEL_CAP];
	memcpy(msg + pos, g_sec.onu_chal, g_sec.onu_chal_len);
	pos += g_sec.onu_chal_len;
	memcpy(msg + pos, g_sec.olt_chal, olt_len);
	pos += olt_len;
	memcpy(msg + pos, sn, 8u);
	pos += 8u;

	u8 expected[16];
	omcid_aes_cmac128(psk, msg, pos, expected);

	if (ct_eq16(expected, g_sec.olt_res)) {
		/*
		 * MSK      = AES-CMAC-128(PSK, OLT_challenge | ONU_challenge)
		 * MSK_name = AES-CMAC-128(PSK, ONU_challenge | OLT_challenge | pi constant)
		 */
		u8 msk_in[SEC_MAX_CHAL + SEC_ONU_CHAL_BYTES];
		u32 mpos = 0;
		memcpy(msk_in + mpos, g_sec.olt_chal, olt_len);
		mpos += olt_len;
		memcpy(msk_in + mpos, g_sec.onu_chal, g_sec.onu_chal_len);
		mpos += g_sec.onu_chal_len;
		omcid_aes_cmac128(psk, msk_in, mpos, g_sec.msk);
		g_sec.msk_valid = true;
		memcpy(g_sec.pending_sn, sn, 8u);
		g_sec.msk_pending = true;

		u8 name_in[SEC_ONU_CHAL_BYTES + SEC_MAX_CHAL + 16u];
		u32 npos = 0;
		memcpy(name_in + npos, g_sec.onu_chal, g_sec.onu_chal_len);
		npos += g_sec.onu_chal_len;
		memcpy(name_in + npos, g_sec.olt_chal, olt_len);
		npos += olt_len;
		memcpy(name_in + npos, pi, pi_len);
		npos += pi_len;
		omcid_aes_cmac128(psk, name_in, npos, me->data + O_MSK_NAME);

		me->data[O_ONU_AUTH_ST] = SEC_AUTH_SUCCESS;
	} else {
		g_sec.msk_valid = false;
		g_sec.msk_pending = false;
		memset(me->data + O_MSK_NAME, 0, 16);
		me->data[O_ONU_AUTH_ST] = SEC_AUTH_FAILED;
	}

	(void)omcid_avc_send(ctx, me, 9u);
}

static int sec_update(struct omci_ctx *ctx, struct mib *mib, struct me *me,
		      const u8 *new_data, u16 mask)
{
	(void)ctx;
	(void)mib;
	(void)me;

	/* Attr 2: OLT random challenge table (1B row_num + 16B payload) */
	if (mask & BIT(2)) {
		u8 row = new_data[O_OLT_CHAL_ROW];
		if (row == 0u) {
			g_sec.olt_chal_rows = 0u;
			memset(g_sec.olt_chal, 0, sizeof g_sec.olt_chal);
		} else if (row <= SEC_MAX_ROWS) {
			memcpy(g_sec.olt_chal + (u32)(row - 1u) * 16u, new_data + O_OLT_CHAL_ROW + 1u, 16u);
			if (row > g_sec.olt_chal_rows)
				g_sec.olt_chal_rows = row;
		} else {
			return -1;
		}
	}

	/* Attr 7: OLT authentication result table (1B row_num + 16B payload) */
	if (mask & BIT(7)) {
		u8 row = new_data[O_OLT_RES_ROW];
		if (row == 0u) {
			g_sec.olt_res_rows = 0u;
			memset(g_sec.olt_res, 0, sizeof g_sec.olt_res);
		} else if (row <= SEC_MAX_ROWS) {
			memcpy(g_sec.olt_res + (u32)(row - 1u) * 16u, new_data + O_OLT_RES_ROW + 1u, 16u);
			if (row > g_sec.olt_res_rows)
				g_sec.olt_res_rows = row;
		} else {
			return -1;
		}
	}

	/* Attr 11: Broadcast key table (18B row; low two control bits select the action) */
	if (mask & BIT(11)) {
		static const u8 empty_row[18];
		if (memcmp(new_data + O_BCAST_ROW, empty_row, sizeof empty_row) == 0)
			return 0;
		u8 ctrl = new_data[O_BCAST_ROW];
		u8 id = new_data[O_BCAST_ROW + 1u];
		u8 act = (u8)(ctrl & 3u);
		u32 row = g_sec.bcast_rows;
		for (u32 i = 0; i < g_sec.bcast_rows; i++)
			if (g_sec.bcast[i][1] == id) {
				row = i;
				break;
			}
		if (act == 2u) {
			g_sec.bcast_rows = 0u;
			memset(g_sec.bcast, 0, sizeof g_sec.bcast);
		} else if (act == 1u) {
			if (row < g_sec.bcast_rows) {
				g_sec.bcast_rows--;
				for (u32 i = row; i < g_sec.bcast_rows; i++)
					memcpy(g_sec.bcast[i], g_sec.bcast[i + 1u], 18u);
				memset(g_sec.bcast[g_sec.bcast_rows], 0, 18u);
			}
		} else if (act == 0u) {
			if ((id >> 6) == 0u || row >= SEC_BCAST_MAX)
				return -1;
			g_sec.bcast[row][0] = (u8)(ctrl & 0xf0u);
			g_sec.bcast[row][1] = id;
			if (g_sec.msk_valid)
				omcid_aes128_decrypt(g_sec.msk, new_data + O_BCAST_ROW + 2u, g_sec.bcast[row] + 2u);
			else
				memcpy(g_sec.bcast[row] + 2u, new_data + O_BCAST_ROW + 2u, 16u);
			if (row == g_sec.bcast_rows)
				g_sec.bcast_rows++;
		} else {
			return -1;
		}
	}

	return 0;
}

static enum omci_result sec_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask = req->content_len >= 2 ? get_be16(req->content) : 0u;
	enum omci_result r = omci_tbl_set(ctx, mib, me, req, rsp);
	if (r != OMCI_MR_OK)
		return r;
	/* Enhanced security control off (no gpon.onu.omci_psk): the class is registered only for a persona that states ME 332
	 * (omcid_mib.c mib_register_classes) — it stores what the OLT writes and runs no authentication step */
	if (!omcid_sec_enabled())
		return r;

	/* Writing step-1/step-3 input restarts that phase's status. */
	if (mask & (BIT(1) | BIT(2)))
		me->data[O_OLT_CHAL_ST] = 0u;
	if (mask & BIT(7))
		me->data[O_OLT_RES_ST] = 0u;

	/* Trigger state transitions AFTER omci_tbl_set commits me->data */
	if (mask & BIT(3)) {
		if (me->data[O_OLT_CHAL_ST] == 1u)
			sec_run_step2(ctx, mib, me);
	}
	if ((mask & BIT(8)) && me->data[O_OLT_RES_ST] == 1u)
		sec_run_step3(ctx, mib, me);

	return r;
}

static const struct omci_tbl_class sec_tbl = {
	.tbl_mask = SEC_TBL_MASK,
	.copy     = sec_tbl_copy,
	.update   = sec_update,
};

static const struct me_class me_sec_ctrl = {
	.class_id      = C332,
	.name          = "Enhanced security control",
	.attrs         = sec_attrs,
	.nattr         = (u8)ARRAY_LEN(sec_attrs),
	.data_size     = DATA_SIZE,
	.init          = sec_init,
	.init_ex       = sec_init_ex,
	.tbl           = &sec_tbl,
	.actions       = {
		[OMCI_ACT_GET]       = omci_tbl_get,
		[OMCI_ACT_GET_NEXT]  = omci_tbl_get_next,
		[OMCI_ACT_SET]       = sec_set,
	},
};

static const struct me_class *const sec_classes[] = { &me_sec_ctrl };
static const u16 sec_defaults[] = { C332 };
static const struct omcid_group sec_group = {
	.name        = "sec",
	.classes     = sec_classes,
	.nclasses    = 1,
	.default_ids = sec_defaults,
	.ndefault    = 1,
	.reset       = sec_reset,
};
OMCID_GROUP(sec_group);
