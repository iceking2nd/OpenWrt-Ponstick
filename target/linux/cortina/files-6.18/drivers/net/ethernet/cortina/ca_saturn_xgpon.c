// SPDX-License-Identifier: GPL-2.0+
/*
 * Cortina Access Saturn (CA8271S) XG-PON1 / XGS-PON MAC, ACTP/PLOAM & OMCI MIC Backend
 *
 * Hardware block base: SATURN_PON_BASE + 0x4000 (0xb4034000..0xb4034fff).
 * Verified register map, init sequence, PLOAM RX buffer, and G.987.3 OMCI_IK/MIC
 * against Saturn SFU_E ca-ne.ko and live Huawei XG-PON1 OLT.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/string.h>

#include "ca_saturn_pon.h"

/* XG-PON1 / XGS-PON register offsets from SATURN_PON_BASE (0xb4030000) */
#define XGPN_GLB_CTRL		0x4004
#define XGPN_TOP_INT_STATUS	0x4008
#define XGPN_TOP_INT_ENABLE	0x400c

#define XGPN_DSFP_XGTC_CTRL	0x4108
#define XGPN_DSFP_RXMAC_CTRL0	0x4110
#define XGPN_DSFP_RXMAC_CTRL1	0x4114
#define XGPN_DSFP_INT_STATUS	0x4118
#define XGPN_DSFP_INT_ENABLE	0x411c
#define XGPN_DSFP_XGEM_BASE	0x412c	/* 128 x 32-bit entries */

#define XGPN_USBG_GLB_CTRL	0x4400
#define XGPN_USBG_XGEM_ACCESS	0x4418
#define XGPN_USBG_XGEM_DATA	0x441c
#define XGPN_USBG_PLOAMU_Q_CFG	0x4428
#define XGPN_USBG_INT_STATUS	0x4440
#define XGPN_USBG_INT_ENABLE	0x4444

#define XGPN_BWMP_RSP_TM	0x4604
#define XGPN_BWMP_BST_MG	0x4608
#define XGPN_BWMP_SEQ_TM	0x460c
#define XGPN_BWMP_INT_STATUS	0x462c
#define XGPN_BWMP_INT_ENABLE	0x4630
#define XGPN_BWMP_TCONT_ACCESS	0x4638
#define XGPN_BWMP_TCONT_DATA	0x463c
#define XGPN_BWMP_EQD_STS	0x4644	/* Live hardware-assigned EQD */

#define XGPN_PLOAM_GLB_CTRL	0x4800
#define XGPN_PLOAM_DS_CTRL	0x4804
#define XGPN_PLOAM_ONU_ID	0x4808
#define XGPN_PLOAM_VENDOR_ID	0x4810
#define XGPN_PLOAM_VSSN		0x4814
#define XGPN_PLOAM_RGST_ID_TOP	0x4850	/* 9 words down to 0x4830 (BE) */
#define XGPN_PLOAM_EQD		0x485c
#define XGPN_PLOAM_INT_STATUS	0x48a0
#define XGPN_PLOAM_INT_ENABLE	0x48a4
#define XGPN_PLOAM_RXBUF0_STS	0x4924	/* bit 31 = valid, write 0 to clear */
#define XGPN_PLOAM_RXBUF1_STS	0x4928
#define XGPN_PLOAM_RXBUF0_DATA	0x4980	/* 12 x 32-bit BE words (48 bytes) */
#define XGPN_PLOAM_RXBUF1_DATA	0x49b0	/* 12 x 32-bit BE words (48 bytes) */

#define XGPN_ACTP_CTRL		0x4b00
#define XGPN_ACTP_SYNC_HUNT	0x4b04
#define XGPN_ACTP_TOZ		0x4b08
#define XGPN_ACTP_TO1		0x4b0c
#define XGPN_ACTP_TO23		0x4b10
#define XGPN_ACTP_TO4		0x4b14
#define XGPN_ACTP_TO5		0x4b18
#define XGPN_ACTP_INT_STATUS	0x4b1c
#define XGPN_ACTP_INT_ENABLE	0x4b20
#define XGPN_ACTP_STS_CHG_INT	0x4b28
#define XGPN_ACTP_STS_CHG_EN	0x4b2c
#define XGPN_ACTP_STATUS	0x4b30
#define XGPN_ACTP_STATUS2	0x4b34

#define XGPN_AES_PLMP_GLB_CTRL	0x4c00
#define XGPN_AES_PLMP_SUBKEY	0x4c04

/* ==================== Self-contained AES-128 & RFC 4493 CMAC ==================== */

static const u8 xgpn_sbox[256] = {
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

static const u8 xgpn_rcon[10] = {
	0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36,
};

static inline u8 gf_xtime(u8 x)
{
	return (u8)((x << 1) ^ ((x & 0x80) ? 0x1b : 0x00));
}

static void xgpn_aes128_expand(const u8 key[16], u8 rk[176])
{
	int i;

	memcpy(rk, key, 16);
	for (i = 16; i < 176; i += 4) {
		u8 t0 = rk[i - 4], t1 = rk[i - 3], t2 = rk[i - 2], t3 = rk[i - 1];

		if ((i & 15) == 0) {
			u8 tmp = t0;

			t0 = xgpn_sbox[t1] ^ xgpn_rcon[(i >> 4) - 1];
			t1 = xgpn_sbox[t2];
			t2 = xgpn_sbox[t3];
			t3 = xgpn_sbox[tmp];
		}
		rk[i + 0] = rk[i - 16] ^ t0;
		rk[i + 1] = rk[i - 15] ^ t1;
		rk[i + 2] = rk[i - 14] ^ t2;
		rk[i + 3] = rk[i - 13] ^ t3;
	}
}

static void xgpn_aes128_enc(const u8 rk[176], const u8 in[16], u8 out[16])
{
	u8 s[16], t[16];
	int r, i;

	for (i = 0; i < 16; i++)
		s[i] = in[i] ^ rk[i];

	for (r = 1; r <= 10; r++) {
		/* SubBytes + ShiftRows */
		t[0]  = xgpn_sbox[s[0]];  t[1]  = xgpn_sbox[s[5]];
		t[2]  = xgpn_sbox[s[10]]; t[3]  = xgpn_sbox[s[15]];
		t[4]  = xgpn_sbox[s[4]];  t[5]  = xgpn_sbox[s[9]];
		t[6]  = xgpn_sbox[s[14]]; t[7]  = xgpn_sbox[s[3]];
		t[8]  = xgpn_sbox[s[8]];  t[9]  = xgpn_sbox[s[13]];
		t[10] = xgpn_sbox[s[2]];  t[11] = xgpn_sbox[s[7]];
		t[12] = xgpn_sbox[s[12]]; t[13] = xgpn_sbox[s[1]];
		t[14] = xgpn_sbox[s[6]];  t[15] = xgpn_sbox[s[11]];

		if (r < 10) {
			/* MixColumns */
			for (i = 0; i < 16; i += 4) {
				u8 a = t[i], b = t[i + 1], c = t[i + 2], d = t[i + 3];
				u8 e = a ^ b ^ c ^ d;

				s[i + 0] = a ^ e ^ gf_xtime(a ^ b);
				s[i + 1] = b ^ e ^ gf_xtime(b ^ c);
				s[i + 2] = c ^ e ^ gf_xtime(c ^ d);
				s[i + 3] = d ^ e ^ gf_xtime(d ^ a);
			}
		} else {
			memcpy(s, t, 16);
		}

		for (i = 0; i < 16; i++)
			s[i] ^= rk[r * 16 + i];
	}
	memcpy(out, s, 16);
}

static void xgpn_cmac_dbl(const u8 in[16], u8 out[16])
{
	u8 carry = 0;
	int i;

	for (i = 15; i >= 0; i--) {
		u8 b = in[i];

		out[i] = (u8)((b << 1) | carry);
		carry = (b >> 7) & 1;
	}
	if (carry)
		out[15] ^= 0x87;
}

static void xgpn_aes128_cmac_pfx(const u8 key[16], int pfx_byte,
				 const u8 *msg, size_t msg_len, u8 mac[16])
{
	u8 rk[176], zero[16] = { 0 }, L[16], K1[16], K2[16];
	u8 x[16] = { 0 }, blk[16];
	size_t total = msg_len + (pfx_byte >= 0 ? 1 : 0);
	size_t n = total ? ((total + 15) / 16) : 1;
	size_t i, j, rem;

	xgpn_aes128_expand(key, rk);
	xgpn_aes128_enc(rk, zero, L);
	xgpn_cmac_dbl(L, K1);
	xgpn_cmac_dbl(K1, K2);

	for (i = 0; i < n; i++) {
		size_t off = i * 16;

		if (i + 1 < n) {
			for (j = 0; j < 16; j++) {
				size_t idx = off + j;
				u8 b = (pfx_byte >= 0) ?
					(idx == 0 ? (u8)pfx_byte : msg[idx - 1]) :
					msg[idx];
				blk[j] = x[j] ^ b;
			}
			xgpn_aes128_enc(rk, blk, x);
		} else {
			rem = total - off;
			memset(blk, 0, sizeof(blk));
			for (j = 0; j < rem; j++) {
				size_t idx = off + j;

				blk[j] = (pfx_byte >= 0) ?
					(idx == 0 ? (u8)pfx_byte : msg[idx - 1]) :
					msg[idx];
			}
			if (total > 0 && rem == 16) {
				for (j = 0; j < 16; j++)
					blk[j] ^= K1[j] ^ x[j];
			} else {
				blk[rem] = 0x80;
				for (j = 0; j < 16; j++)
					blk[j] ^= K2[j] ^ x[j];
			}
			xgpn_aes128_enc(rk, blk, mac);
		}
	}
}

static void xgpn_aes128_cmac(const u8 key[16], const u8 *msg, size_t len, u8 mac[16])
{
	xgpn_aes128_cmac_pfx(key, -1, msg, len, mac);
}

static void xgpon_update_omci_ik(struct saturn_pon *p)
{
	static const u8 msk_key[16] = {
		0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,
		0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55,
	};
	static const u8 sk_const[8] = "SessionK";
	static const u8 omci_ik_const[16] = "OMCIIntegrityKey";
	u8 msk[16], sk_in[24], sk[16];

	if (!p->pon_tag_valid)
		return;

	/* G.987.3 / G.9807.1 §C.15.5.2 key hierarchy: use ME 332 MSK when active, else default from Reg_ID */
	if (p->msk_valid)
		memcpy(msk, p->msk, 16);
	else
		xgpn_aes128_cmac(msk_key, p->reg_id, 36, msk);
	memcpy(sk_in, p->serial, 8);
	memcpy(sk_in + 8, p->pon_tag, 8);
	memcpy(sk_in + 16, sk_const, 8);
	xgpn_aes128_cmac(msk, sk_in, 24, sk);
	xgpn_aes128_cmac(sk, omci_ik_const, 16, p->omci_ik);
	memzero_explicit(msk, sizeof(msk));
	memzero_explicit(sk, sizeof(sk));
	p->omci_ik_valid = true;

	dev_info_ratelimited(p->parent_dev,
			     "saturn-pon: XG-PON OMCI_IK updated (src=%s pon_tag=%*phN)\n",
			     p->msk_valid ? "me332-msk" : "default",
			     8, p->pon_tag);
}

static void xgpon_set_omci_msk(struct saturn_pon *p, const u8 msk[16])
{
	if (msk) {
		memcpy(p->msk, msk, 16);
		p->msk_valid = true;
	} else {
		memzero_explicit(p->msk, sizeof(p->msk));
		p->msk_valid = false;
	}
	xgpon_update_omci_ik(p);
}

static void xgpon_sign_omci_tx(struct saturn_pon *p, u8 *buf, u32 len)
{
	u8 mac[16];
	u32 body_len;

	if (!p->omci_ik_valid || len < 14 || len > SATURN_PKT_MAX_LEN)
		return;

	if (buf[3] == 0x0a) {
		if (len < 48)
			return;
		body_len = 44;
	} else if (buf[3] == 0x0b) {
		body_len = 10U + (((u32)buf[8] << 8) | buf[9]);
		if (body_len + 4 > len)
			return;
	} else {
		return;
	}

	/* Upstream OMCI MIC direction byte = 0x02 (G.987.3 / ca_generate_omci_mic) */
	xgpn_aes128_cmac_pfx(p->omci_ik, 0x02, buf, body_len, mac);
	memcpy(buf + body_len, mac, 4);
}

/* ==================== XG-PON Hardware Helpers ==================== */

static int xgpon_poll_indirect(struct saturn_pon *p, u32 acc_reg)
{
	int i;

	for (i = 0; i < 10000; i++) {
		if (!(pon_rd(p, acc_reg) & BIT(31)))
			return 0;
		udelay(1);
	}
	return -ETIMEDOUT;
}

static void xgpon_drain_ploam_rx(struct saturn_pon *p)
{
	static const u32 sts_regs[2] = { XGPN_PLOAM_RXBUF0_STS, XGPN_PLOAM_RXBUF1_STS };
	static const u32 dat_regs[2] = { XGPN_PLOAM_RXBUF0_DATA, XGPN_PLOAM_RXBUF1_DATA };
	int b, i;

	for (b = 0; b < 2; b++) {
		u32 sts = pon_rd(p, sts_regs[b]);
		u8 msg[48];

		if (!(sts & BIT(31)))
			continue;

		for (i = 0; i < 12; i++) {
			u32 w = pon_rd(p, dat_regs[b] + i * 4);

			msg[i * 4 + 0] = (w >> 24) & 0xff;
			msg[i * 4 + 1] = (w >> 16) & 0xff;
			msg[i * 4 + 2] = (w >> 8) & 0xff;
			msg[i * 4 + 3] = w & 0xff;
		}
		/* Acknowledge/release RX buffer (verified from __xgpon_ploam_isr) */
		pon_wr(p, sts_regs[b], 0);

		/* msg[2] == 0x01: Burst Profile PLOAM -> PON_TAG at bytes 25..32 */
		if (msg[2] == 0x01) {
			if (!p->pon_tag_valid || memcmp(p->pon_tag, msg + 25, 8) != 0) {
				memcpy(p->pon_tag, msg + 25, 8);
				p->pon_tag_valid = true;
				xgpon_update_omci_ik(p);
			}
		} else if (msg[2] != 0x00) {
			dev_dbg(p->parent_dev,
				"saturn-pon: PLOAM RX buf%d onu=0x%04x type=0x%02x seq=0x%02x\n",
				b, ((u16)msg[0] << 8) | msg[1], msg[2], msg[3]);
		}
	}
}

static void xgpon_apply_identity(struct saturn_pon *p)
{
	u32 vid, vssn;
	int i;

	/* Vendor ID (4 ASCII chars, BE) & VSSN (4 bytes, BE) */
	vid = ((u32)p->serial[0] << 24) | ((u32)p->serial[1] << 16) |
	      ((u32)p->serial[2] << 8) | p->serial[3];
	vssn = ((u32)p->serial[4] << 24) | ((u32)p->serial[5] << 16) |
	       ((u32)p->serial[6] << 8) | p->serial[7];

	pon_wr(p, XGPN_PLOAM_VENDOR_ID, vid);
	pon_wr(p, XGPN_PLOAM_VSSN, vssn);

	/*
	 * Registration ID: 36 bytes written in reverse word order from
	 * 0xb4034850 down to 0xb4034830 (9 words, big-endian per word),
	 * exact match to aal_ploam_rgst_id_cfg_set.
	 */
	for (i = 0; i < 9; i++) {
		const u8 *b = &p->reg_id[i * 4];
		u32 w = ((u32)b[0] << 24) | ((u32)b[1] << 16) |
			((u32)b[2] << 8) | b[3];

		pon_wr(p, XGPN_PLOAM_RGST_ID_TOP - i * 4, w);
	}

	if (p->pon_tag_valid)
		xgpon_update_omci_ik(p);
}

static int xgpon_set_tcont(struct saturn_pon *p, u8 idx, u16 alloc_id,
			   bool valid, bool omci)
{
	u32 data;

	if (idx >= SATURN_MAX_TCONTS)
		return -EINVAL;

	/* Read-modify-write BWMP T-CONT table (0xb4034638/463c) */
	pon_wr(p, XGPN_BWMP_TCONT_ACCESS, BIT(31) | idx);
	if (xgpon_poll_indirect(p, XGPN_BWMP_TCONT_ACCESS))
		return -ETIMEDOUT;

	data = pon_rd(p, XGPN_BWMP_TCONT_DATA);
	data &= ~(0x3fffU | BIT(24) | BIT(28));
	if (valid) {
		data |= (alloc_id & 0x3fffU);
		/*
		 * Verified from ca_gpon_port_tcont_set / aal_xgpon_bwmp_tcont_set
		 * and live XG-PON1 hardware: BOTH BIT(24) (ploam_flag) and BIT(28)
		 * (omci_valid) MUST be set for every active T-CONT, otherwise HW
		 * rejects the entry (reads back 0x0000baad).
		 */
		data |= BIT(24) | BIT(28);
	} else {
		data |= 0x3fffU;
	}

	pon_wr(p, XGPN_BWMP_TCONT_DATA, data);
	pon_wr(p, XGPN_BWMP_TCONT_ACCESS, BIT(31) | BIT(30) | idx);
	if (xgpon_poll_indirect(p, XGPN_BWMP_TCONT_ACCESS))
		return -ETIMEDOUT;

	p->tconts[idx].valid = valid;
	p->tconts[idx].alloc_id = valid ? alloc_id : 0xffff;
	p->tconts[idx].omci = valid && omci;
	return 0;
}

static int xgpon_write_usbg_xgem(struct saturn_pon *p, u8 idx, u16 gem_id,
				 bool valid, bool aes, u32 *out_val)
{
	u32 us_val;

	pon_wr(p, XGPN_USBG_XGEM_ACCESS, BIT(31) | idx);
	if (xgpon_poll_indirect(p, XGPN_USBG_XGEM_ACCESS))
		return -ETIMEDOUT;

	us_val = pon_rd(p, XGPN_USBG_XGEM_DATA);
	us_val &= ~(0xffffU | BIT(16) | BIT(17) | BIT(18));
	us_val |= (gem_id & 0xffffU);
	if (valid)
		us_val |= BIT(16);
	if (aes)
		us_val |= BIT(18) | BIT(17);

	pon_wr(p, XGPN_USBG_XGEM_DATA, us_val);
	pon_wr(p, XGPN_USBG_XGEM_ACCESS, BIT(31) | BIT(30) | idx);
	if (xgpon_poll_indirect(p, XGPN_USBG_XGEM_ACCESS))
		return -ETIMEDOUT;

	if (out_val) {
		pon_wr(p, XGPN_USBG_XGEM_ACCESS, BIT(31) | idx);
		if (!xgpon_poll_indirect(p, XGPN_USBG_XGEM_ACCESS))
			*out_val = pon_rd(p, XGPN_USBG_XGEM_DATA);
		else
			*out_val = us_val;
	}
	return 0;
}

/*
 * Program OMCI downstream XGEM[0] and upstream USBG XGEM[6].
 * PUC_US_OMCI_HDR_A_CFG (0x8128) routes every upstream OMCI packet (0xfff1)
 * to USBG XGEM index 6. Hardware ACTP populates BWMP T-CONT 0 and DSFP
 * XGEM[0], but does NOT populate USBG XGEM[6] — verified against Saturn
 * ca-ne.ko (ploam_ngpon2_proc_assign_onuid & __xgpn_active_deactive_proc).
 */
static void xgpon_sync_omci_xgem(struct saturn_pon *p, u16 onu_id)
{
	u32 ds_val = (onu_id & 0xffffU) | BIT(17);
	u32 us_val = 0;

	pon_wr(p, XGPN_DSFP_XGEM_BASE, ds_val);
	if (xgpon_write_usbg_xgem(p, SATURN_OMCI_US_GEM_IDX, onu_id, true, false,
				  &us_val) == 0)
		p->usbg_omci_reg = us_val;

	p->gems[0].valid = true;
	p->gems[0].gem_id = onu_id;
	p->gems[0].tcont_idx = 0;
	p->gems[0].mc = false;
	p->gems[0].aes = false;
}

static int xgpon_set_gem(struct saturn_pon *p, u8 idx, u16 gem_id,
			 u8 tcont_idx, bool valid, bool mc, bool aes)
{
	u32 ds_val;
	int ret;

	if (idx >= SATURN_MAX_GEMS)
		return -EINVAL;
	/* Slots 6 & 7 are reserved for PUC upstream OMCI / HP-OMCI */
	if (idx == SATURN_OMCI_US_GEM_IDX || idx == SATURN_OMCI_HP_GEM_IDX)
		return -EBUSY;

	/*
	 * 1. Downstream XGEM table (0xb403412c + idx*4):
	 *    verified from aal_xgpon_dsfp_xgem_set:
	 *    bits[15:0]=gem_id, BIT(16)=mc, BIT(17)=valid.
	 */
	ds_val = (gem_id & 0xffffU) | (mc ? BIT(16) : 0) | (valid ? BIT(17) : 0);
	pon_wr(p, XGPN_DSFP_XGEM_BASE + idx * 4, ds_val);

	/*
	 * 2. Upstream USBG XGEM table (0xb4034418/441c) for unicast ports:
	 *    verified from aal_xgpon_usbg_xgem_cfg_set:
	 *    bits[15:0]=gem_id, BIT(16)=valid, BIT(17)=aes_mode, BIT(18)=aes_en.
	 */
	if (!mc) {
		ret = xgpon_write_usbg_xgem(p, idx, gem_id, valid, aes, NULL);
		if (ret)
			return ret;
	}

	/* 3. PDC mapping: idx 0 (OMCI) -> CPU0 (0x10, cos=0) fe_bypass=1; data -> Port 6 */
	if (valid) {
		if (idx == 0)
			saturn_pdc_map_set(p, idx, 0x10, 7, 0, true);
		else if (idx != p->wan_slot)
			saturn_pdc_map_set(p, idx, 6, 7, 0, false);
	}

	p->gems[idx].valid = valid;
	p->gems[idx].gem_id = valid ? gem_id : 0xffff;
	p->gems[idx].tcont_idx = tcont_idx;
	p->gems[idx].mc = mc;
	p->gems[idx].aes = aes;
	return 0;
}

static void xgpon_refresh_state(struct saturn_pon *p)
{
	u32 actp_sts = pon_rd(p, XGPN_ACTP_STATUS);
	u32 eqd_reg = pon_rd(p, XGPN_BWMP_EQD_STS);
	u8 prev_state = p->onu_state;
	u8 new_state = actp_sts & 0x7U;
	u16 new_onu_id = 0xffff;

	/* Drain any pending Profile PLOAM to capture PON_TAG early */
	xgpon_drain_ploam_rx(p);

	/*
	 * Hardware ACTP auto-populates BWMP T-CONT 0 (0xb4034638/463c) with the
	 * OLT-assigned ONU-ID (which may validly be 0!) and sets BIT(28)=valid.
	 */
	pon_wr(p, XGPN_BWMP_TCONT_ACCESS, BIT(31) | 0U);
	if (!xgpon_poll_indirect(p, XGPN_BWMP_TCONT_ACCESS)) {
		u32 t0 = pon_rd(p, XGPN_BWMP_TCONT_DATA);

		if (t0 & BIT(28)) {
			u16 aid = t0 & 0x3fffU;

			if (aid < 0x3ffU) {
				new_onu_id = aid;
				p->tconts[0].valid = true;
				p->tconts[0].alloc_id = aid;
				p->tconts[0].omci = !!(t0 & BIT(24));
			}
		}
	}

	p->onu_state = new_state;
	p->onu_id = new_onu_id;
	p->eqd = eqd_reg & 0xffffffU;

	/* Revert ME 332 MSK-derived OMCI_IK back to default when leaving O5 / re-ranging */
	if (p->msk_valid && (new_state < 3 && (prev_state == 3 || new_state < 2))) {
		memzero_explicit(p->msk, sizeof(p->msk));
		p->msk_valid = false;
		if (p->pon_tag_valid)
			xgpon_update_omci_ik(p);
		else
			p->omci_ik_valid = false;
	}

	if ((new_state == 2 || new_state == 3) && new_onu_id < 0x3ffU) {
		if (!p->gems[0].valid || p->gems[0].gem_id != new_onu_id ||
		    (new_state == 3 && prev_state != 3))
			xgpon_sync_omci_xgem(p, new_onu_id);
	} else if (new_state < 2 || new_onu_id >= 0x3ffU) {
		p->gems[0].valid = false;
		p->gems[0].gem_id = 0xffff;
		p->usbg_omci_reg = 0;
	}
}

static int xgpon_init(struct saturn_pon *p, enum saturn_pon_mode mode)
{
	u32 glb_base, glb_en, val;

	p->pon_tag_valid = false;
	memzero_explicit(p->msk, sizeof(p->msk));
	p->msk_valid = false;
	p->omci_ik_valid = false;

	/* Disable top & sub-block IRQs before re-configuring */
	pon_wr(p, XGPN_TOP_INT_ENABLE, 0);
	pon_wr(p, XGPN_ACTP_CTRL, 0);

	/* 1. XGPN_GLB_CTRL: keep mode bits [1:0]=0 during sub-block setup */
	if (mode == SATURN_PON_MODE_XGSPON) {
		glb_base = 0x000000a0U;
		glb_en   = 0x000000a2U; /* mode=2 (XGS-PON) */
	} else {
		glb_base = 0x00000060U;
		glb_en   = 0x00000061U; /* mode=1 (XG-PON1) */
	}
	pon_wr(p, XGPN_GLB_CTRL, glb_base);

	/* 2. DSFP init (__xgpon_dsfp_init): XGTC ctrl=0x1000000f, min=14, max=12000, omci=1980 */
	pon_wr(p, XGPN_DSFP_XGTC_CTRL, 0x1000000fU);
	pon_wr(p, XGPN_DSFP_RXMAC_CTRL0, (12000U << 16) | (14U << 4) | 1U);
	pon_wr(p, XGPN_DSFP_RXMAC_CTRL1, 1980U << 16);

	/* 3. AES & PLOAM init (__xgpon_ploam_init) */
	pon_wr(p, XGPN_AES_PLMP_GLB_CTRL, 0x00000050U);
	pon_wr(p, XGPN_AES_PLMP_SUBKEY, 0x00000000U);
	xgpon_apply_identity(p);
	val = pon_rd(p, XGPN_PLOAM_DS_CTRL);
	val = (val & ~BIT(2)) | BIT(4) | BIT(23) | BIT(24);
	pon_wr(p, XGPN_PLOAM_DS_CTRL, val);
	pon_wr(p, XGPN_PLOAM_GLB_CTRL, 0x0000007eU);
	pon_wr(p, XGPN_PLOAM_ONU_ID, 0xffffffffU);
	pon_wr(p, XGPN_PLOAM_EQD, 0x00ffffffU);
	pon_wr(p, XGPN_PLOAM_RXBUF0_STS, 0);
	pon_wr(p, XGPN_PLOAM_RXBUF1_STS, 0);

	/* 4. BWMP init (__xgpon_bwmp_init): rsp_tm=0x1543, bst_mg=64, seq_tm=1024 */
	pon_wr(p, XGPN_BWMP_RSP_TM, 0x00001543U);
	pon_wr(p, XGPN_BWMP_BST_MG, 64U);
	pon_wr(p, XGPN_BWMP_SEQ_TM, 1024U);

	/*
	 * 5. USBG init (__xgpon_usbg_init):
	 *    clear bits[5:4] (must be 0 for burst TX), set BIT(6),
	 *    laser_align=3 at bits[31:24] -> 0x030000c3.
	 */
	val = pon_rd(p, XGPN_USBG_GLB_CTRL);
	val = (val & ~(0xff000000U | 0x30U)) | (3U << 24) | BIT(6);
	pon_wr(p, XGPN_USBG_GLB_CTRL, val);
	pon_wr(p, XGPN_USBG_PLOAMU_Q_CFG, 0);

	/* 6. ACTP timers & hardware activation processor (aal_xgpon_actp_init) */
	pon_wr(p, XGPN_ACTP_SYNC_HUNT, 0x00013888U);
	pon_wr(p, XGPN_ACTP_TOZ, 80000U);
	pon_wr(p, XGPN_ACTP_TO1, 80000U);
	pon_wr(p, XGPN_ACTP_TO23, 1000U);
	pon_wr(p, XGPN_ACTP_TO4, 1000U);
	pon_wr(p, XGPN_ACTP_TO5, 1000U);
	pon_wr(p, XGPN_ACTP_STATUS, 0);
	pon_wr(p, XGPN_ACTP_STS_CHG_INT, 0x0fffffffU);
	pon_wr(p, XGPN_ACTP_STS_CHG_EN, 0x0fa3dfffU);

	/* 7. Clear & enable sub-block + top-level IRQs (aal_xgpon_intr_init) */
	pon_wr(p, XGPN_ACTP_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_PLOAM_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_USBG_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_DSFP_INT_STATUS, 0xffffffffU);
	pon_wr(p, XGPN_ACTP_INT_ENABLE, 0x0000000fU);
	pon_wr(p, XGPN_PLOAM_INT_ENABLE, 0xc00000e0U);
	pon_wr(p, XGPN_USBG_INT_ENABLE, 0x00000001U);
	pon_wr(p, XGPN_DSFP_INT_ENABLE, 0x0000000fU);
	pon_wr(p, XGPN_TOP_INT_ENABLE, 0x00000016U);

	/* 8. ACTP ctrl: to1_max=10 (0xa0); BIT(0) MUST be 0 so HW ACTP runs! */
	pon_wr(p, XGPN_ACTP_CTRL, 10U << 4);

	/* 9. Enable laser burst TX and activate XGPN_GLB_CTRL */
	saturn_psds_burst_enable(p, true);
	pon_wr(p, XGPN_GLB_CTRL, glb_en);

	xgpon_refresh_state(p);
	dev_info(p->parent_dev,
		 "saturn-pon: %s MAC/ACTP started (glb=0x%02x usbg=0x%08x actp=0x%04x sn=%c%c%c%c%02x%02x%02x%02x)\n",
		 (mode == SATURN_PON_MODE_XGSPON) ? "XGS-PON" : "XG-PON1",
		 glb_en, pon_rd(p, XGPN_USBG_GLB_CTRL), pon_rd(p, XGPN_ACTP_CTRL),
		 p->serial[0], p->serial[1], p->serial[2], p->serial[3],
		 p->serial[4], p->serial[5], p->serial[6], p->serial[7]);
	return 0;
}

static void xgpon_stop(struct saturn_pon *p)
{
	pon_wr(p, XGPN_TOP_INT_ENABLE, 0);
	pon_wr(p, XGPN_ACTP_STS_CHG_EN, 0);
	pon_wr(p, XGPN_ACTP_INT_ENABLE, 0);
	pon_wr(p, XGPN_PLOAM_INT_ENABLE, 0);
	pon_wr(p, XGPN_USBG_INT_ENABLE, 0);
	pon_wr(p, XGPN_DSFP_INT_ENABLE, 0);
	pon_wr(p, XGPN_ACTP_CTRL, 0);
	pon_wr(p, XGPN_GLB_CTRL, 0);
}

static void xgpon_irq(struct saturn_pon *p)
{
	u32 top_en = pon_rd(p, XGPN_TOP_INT_ENABLE);
	u32 top_sts = pon_rd(p, XGPN_TOP_INT_STATUS) & top_en;
	u32 actp_sts, actp_chg, ploam_sts, dsfp_sts, usbg_sts;
	u8 prev_state = p->onu_state;

	if (!top_sts)
		return;

	pon_wr(p, XGPN_TOP_INT_ENABLE, 0);

	/* Drain PLOAM RX buffers first to capture Profile PON_TAG */
	xgpon_drain_ploam_rx(p);

	/* ACTP state change & sub-interrupts */
	actp_chg = pon_rd(p, XGPN_ACTP_STS_CHG_INT) & pon_rd(p, XGPN_ACTP_STS_CHG_EN);
	if (actp_chg)
		pon_wr(p, XGPN_ACTP_STS_CHG_INT, actp_chg);

	actp_sts = pon_rd(p, XGPN_ACTP_INT_STATUS) & pon_rd(p, XGPN_ACTP_INT_ENABLE);
	if (actp_sts)
		pon_wr(p, XGPN_ACTP_INT_STATUS, actp_sts);

	/* PLOAM / DSFP / USBG W1C acks */
	ploam_sts = pon_rd(p, XGPN_PLOAM_INT_STATUS) & pon_rd(p, XGPN_PLOAM_INT_ENABLE);
	if (ploam_sts)
		pon_wr(p, XGPN_PLOAM_INT_STATUS, ploam_sts);

	dsfp_sts = pon_rd(p, XGPN_DSFP_INT_STATUS) & pon_rd(p, XGPN_DSFP_INT_ENABLE);
	if (dsfp_sts)
		pon_wr(p, XGPN_DSFP_INT_STATUS, dsfp_sts);

	usbg_sts = pon_rd(p, XGPN_USBG_INT_STATUS) & pon_rd(p, XGPN_USBG_INT_ENABLE);
	if (usbg_sts)
		pon_wr(p, XGPN_USBG_INT_STATUS, usbg_sts);

	xgpon_refresh_state(p);

	if (p->onu_state != prev_state) {
		dev_info_ratelimited(p->parent_dev,
				     "saturn-pon: XG-PON state %u -> %u (onu_id=%u eqd=%u actp_chg=0x%08x)\n",
				     prev_state, p->onu_state, p->onu_id, p->eqd, actp_chg);

		if (p->onu_state == 3 && p->onu_id < 0x3ffU)
			dev_info_ratelimited(p->parent_dev,
					     "saturn-pon: XG-PON OMCI XGEM bound (onu_id=%u dsfp0=0x%08x usbg6=0x%08x)\n",
					     p->onu_id, pon_rd(p, XGPN_DSFP_XGEM_BASE),
					     p->usbg_omci_reg);
	}

	pon_wr(p, XGPN_TOP_INT_ENABLE, top_en);
}

static int xgpon_dump_regs(struct saturn_pon *p, char *buf, size_t max_len)
{
	return scnprintf(buf, max_len,
		"XGPN: glb=0x%08x usbg=0x%08x top_sts=0x%08x actp_ctrl=0x%08x actp_sts=0x%08x\n"
		"      onu_id=%u eqd=0x%08x vid=0x%08x vssn=0x%08x ploam_sts=0x%08x\n"
		"      dsfp_xgem0=0x%08x usbg_xgem6=0x%08x pon_tag=%*phN (%s) omci_ik=%s\n",
		pon_rd(p, XGPN_GLB_CTRL),
		pon_rd(p, XGPN_USBG_GLB_CTRL),
		pon_rd(p, XGPN_TOP_INT_STATUS),
		pon_rd(p, XGPN_ACTP_CTRL),
		pon_rd(p, XGPN_ACTP_STATUS),
		p->onu_id,
		pon_rd(p, XGPN_BWMP_EQD_STS),
		pon_rd(p, XGPN_PLOAM_VENDOR_ID),
		pon_rd(p, XGPN_PLOAM_VSSN),
		pon_rd(p, XGPN_PLOAM_INT_STATUS),
		pon_rd(p, XGPN_DSFP_XGEM_BASE),
		p->usbg_omci_reg,
		8, p->pon_tag, p->pon_tag_valid ? "valid" : "none",
		!p->omci_ik_valid ? "none" : (p->msk_valid ? "me332-msk" : "default"));
}

const struct saturn_pon_ops saturn_xgpon_ops = {
	.name		= "xgpon",
	.init		= xgpon_init,
	.stop		= xgpon_stop,
	.irq		= xgpon_irq,
	.refresh_state	= xgpon_refresh_state,
	.apply_identity	= xgpon_apply_identity,
	.set_omci_msk	= xgpon_set_omci_msk,
	.sign_omci_tx	= xgpon_sign_omci_tx,
	.set_tcont	= xgpon_set_tcont,
	.set_gem	= xgpon_set_gem,
	.dump_regs	= xgpon_dump_regs,
};
