// SPDX-License-Identifier: GPL-2.0+
/* Exercise EPON crypto register programming with mocked PON registers. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define BIT(n) (1U << (n))
#define EPON_MPCP_LLID_TABLE		0x0064
#define EPON_MPCP_LLID_TABLE_ENTRIES	64
#define EPON_MPCP_LLID_EN		0x2024
#define EPON_MPCP_REG_STS_HI		0x2018
#define EPON_MPCP_REG_STS_LO		0x201c
#define SATURN_MAX_LLIDS		32
#define SATURN_PSDS_OFF			0xa000
#define SATURN_PON_MODE_EPON_1G		0
#define SATURN_PON_MODE_EPON_D10G	1
#define SATURN_PON_MODE_EPON_BI10G	2
#define SATURN_EPON_PORT_ETH_STATS	42
#define SATURN_EPON_PORT_MPCP_STATS	5
#define SATURN_EPON_LLID_ETH_STATS	36
#define SATURN_EPON_LLID_MPCP_STATS	9
#define SATURN_EPON_MPCP_MIB_STATS	10
#define SATURN_EPON_FEC_STATS		9
#define REG_MAX				0xb000

struct saturn_pon {
	int unused;
	int mode;
	u32 llid_en_mask;
	u32 epon_loopback_mask;
	u32 epon_traffic_mask;
	u8 epon_loopback_mode;
	u8 laser_mode;
};

static int burst_enable_last;

struct saturn_epon_mpcp_status {
	u32 llid_mode;
	u32 reg_mask;
	u32 llid_en_mask;
	u16 sync_time;
	u16 retry_times;
	u8 reg_flag;
	u8 olt_mac[6];
	u16 llid_val[SATURN_MAX_LLIDS];
};

struct saturn_epon_fec_status {
	u8 enabled;
	u8 mode;
	u32 stats[SATURN_EPON_FEC_STATS];
};

struct saturn_epon_stats {
	u32 mpcp_mib[SATURN_EPON_MPCP_MIB_STATS];
	u32 port_eth[SATURN_EPON_PORT_ETH_STATS];
	u32 port_mpcp[SATURN_EPON_PORT_MPCP_STATS];
	u32 llid_eth[SATURN_EPON_LLID_ETH_STATS];
	u32 llid_mpcp[SATURN_EPON_LLID_MPCP_STATS];
};

static u32 regs[REG_MAX];
static int stuck_nandi, stuck_ec;
static u32 ec_cmds[4], nandi_cmds[8], key_cmds[4];
static int ec_ncmd, nandi_ncmd, key_ncmd;

static u32 pon_rd(struct saturn_pon *p, u32 off)
{
	(void)p;
	assert(off < REG_MAX);
	return regs[off];
}

static void pon_wr(struct saturn_pon *p, u32 off, u32 val)
{
	(void)p;
	assert(off < REG_MAX);
	if (off == 0x1438 || off == 0x1578) {
		assert(nandi_ncmd < (int)(sizeof(nandi_cmds) / sizeof(nandi_cmds[0])));
		nandi_cmds[nandi_ncmd++] = val;
		regs[off] = stuck_nandi ? val : (val & ~1U);
	} else if (off == 0x14ec) {
		assert(ec_ncmd < (int)(sizeof(ec_cmds) / sizeof(ec_cmds[0])));
		ec_cmds[ec_ncmd++] = val;
		regs[off] = stuck_ec ? val : (val & ~BIT(31));
	} else if (off == 0x097c) {
		assert(key_ncmd < (int)(sizeof(key_cmds) / sizeof(key_cmds[0])));
		key_cmds[key_ncmd++] = val;
		regs[off] = stuck_ec ? val : (val & ~BIT(31));
	} else if (off == 0x0608 || off == 0x0610 || off == 0x0618 ||
		   off == 0x0620 || off == 0x0628 || off == 0x0630) {
		regs[off] = val & ~BIT(31);
		regs[off + 4] = val;
	} else {
		regs[off] = val;
	}
}

static void udelay(unsigned int us)
{
	(void)us;
}

void saturn_psds_burst_enable(struct saturn_pon *p, bool enable)
{
	(void)p;
	burst_enable_last = enable ? 1 : 0;
}

#include "enc.inc"

int main(void)
{
	struct saturn_pon pon = { 0 };
	u8 key[16];
	u16 said;
	u32 v0, v1;

	pon.mode = SATURN_PON_MODE_EPON_BI10G;

	for (unsigned int i = 0; i < sizeof(key); i++)
		key[i] = (u8)i;
	v0 = ((u32)key[5] << 24) | ((u32)key[0] << 16) |
	     (u32)key[2] | ((u32)key[1] << 8);
	v1 = ((u32)key[7] << 24) | ((u32)key[8] << 16) |
	     (u32)key[4] | ((u32)key[3] << 8);

	/* Registered LLID lookup skips invalid/other-index entries. */
	memset(regs, 0, sizeof(regs));
	regs[EPON_MPCP_LLID_TABLE + 0 * 4] = 0x00c000a9; /* bit22 set */
	regs[EPON_MPCP_LLID_TABLE + 1 * 4] = 0x000000a9; /* bit23 clear */
	regs[EPON_MPCP_LLID_TABLE + 2 * 4] = 0x018000a9; /* index 1 */
	regs[EPON_MPCP_LLID_TABLE + 3 * 4] = 0x008000a9; /* index 0 */
	regs[EPON_MPCP_LLID_TABLE + 4 * 4] = 0x03801234; /* index 3 */
	assert(!epon_mpcp_reg_llid_get(&pon, 0, &said) && said == 0xa9);
	assert(!epon_mpcp_reg_llid_get(&pon, 1, &said) && said == 0xa9);
	assert(!epon_mpcp_reg_llid_get(&pon, 3, &said) && said == 0x1234);
	assert(epon_mpcp_reg_llid_get(&pon, 2, &said) == -ENOENT);

	/* RX SAID enable/disable programming for direction 0. */
	ec_ncmd = 0;
	assert(!epon_rx_said_set(&pon, 0, true));
	assert(ec_ncmd == 2 && ec_cmds[0] == (BIT(31) | 0) &&
	       ec_cmds[1] == (0xc0000000U | 0));
	assert(regs[0x14f0] == (0xa9U | BIT(16)));
	ec_ncmd = 0;
	assert(!epon_rx_said_set(&pon, 0, false));
	assert(ec_cmds[0] == BIT(31) && ec_cmds[1] == 0xc0000000U);
	assert(regs[0x14f0] == 0xa9U);
	ec_ncmd = 0;
	assert(!epon_rx_said_set(&pon, 3, true));
	assert(ec_cmds[0] == (BIT(31) | 3) && ec_cmds[1] == (0xc0000000U | 3));
	assert(regs[0x14f0] == (0x1234U | (3U << 17) | BIT(16)));
	ec_ncmd = 0;
	assert(epon_rx_said_set(&pon, 2, true) == -ENOENT && ec_ncmd == 0);
	stuck_ec = 1;
	assert(epon_rx_said_set(&pon, 0, true) == -ETIMEDOUT);
	stuck_ec = 0;
	regs[0x14ec] = 0;

	/* Key slot writes update key words and the metadata valid mask. */
	memset(regs, 0, sizeof(regs));
	regs[0x1484] = 0x12345678U;
	regs[0x1488] = 0x80U;
	regs[0x15c4] = 0x9abcdef0U;
	regs[0x15c8] = 0x40U;
	nandi_ncmd = 0;
	assert(!epon_xg_key_set(&pon, 0, 0, key));
	assert(regs[0x1448] == v0 && regs[0x1444] == v1 &&
	       regs[0x1440] == key[6] && regs[0x143c] == 0);
	assert(regs[0x1588] == v0 && regs[0x1584] == v1 &&
	       regs[0x1580] == key[6] && regs[0x157c] == 0);
	assert(regs[0x1484] == 0x12345678U && regs[0x1488] == 0x81U);
	assert(regs[0x15c4] == 0x9abcdef0U && regs[0x15c8] == 0x41U);
	assert(nandi_ncmd == 4);
	assert(nandi_cmds[0] == 1 && nandi_cmds[1] == 3);
	assert(nandi_cmds[2] == 1 && nandi_cmds[3] == 3);

	nandi_ncmd = 0;
	assert(!epon_xg_key_set(&pon, 0, 1, key));
	assert(regs[0x1468] == v0 && regs[0x1464] == v1 &&
	       regs[0x1460] == key[6] && regs[0x145c] == 0);
	assert(regs[0x15a8] == v0 && regs[0x15a4] == v1 &&
	       regs[0x15a0] == key[6] && regs[0x159c] == 0);
	assert(regs[0x1488] == 0x85U && regs[0x15c8] == 0x45U);
	assert(nandi_ncmd == 4);

	/* Active key index updates both metadata words and masks. */
	regs[0x1484] = 0x12345678U;
	regs[0x1488] = 0x05U;
	regs[0x15c4] = 0x9abcdef0U;
	regs[0x15c8] = 0x05U;
	nandi_ncmd = 0;
	assert(!epon_xg_active_key_set(&pon, 0, 1));
	assert(regs[0x1484] == ((0x12345678U & ~3U) | 1U));
	assert(regs[0x15c4] == ((0x9abcdef0U & ~3U) | 1U));
	assert(regs[0x1488] == 0x85U && regs[0x15c8] == 0x85U);
	assert(nandi_ncmd == 4 && nandi_cmds[0] == 1 && nandi_cmds[1] == 3);
	assert(nandi_cmds[2] == 1 && nandi_cmds[3] == 3);

	/* 1G-EPON encryption mode applies 0x08b4/0x093c/0x08a8/0x0940. */
	memset(regs, 0, sizeof(regs));
	regs[0x08b4] = 0x12345678U;
	assert(!epon_1g_crypto_mode_apply(&pon, 0));
	assert(regs[0x08b4] == 0x12345678U);
	assert(regs[0x093c] == 0x00U);
	assert(regs[0x08a8] == 0x04U);
	assert(regs[0x0940] == 0x08U);

	memset(regs, 0, sizeof(regs));
	regs[0x08b4] = 0x12345678U;
	assert(!epon_1g_crypto_mode_apply(&pon, 2));
	assert(regs[0x08b4] == 0x92345678U);
	assert(regs[0x093c] == 0x01U);
	assert(regs[0x08a8] == 0x04U);
	assert(regs[0x0940] == 0x08U);

	memset(regs, 0, sizeof(regs));
	regs[0x08b4] = 0x12345678U;
	assert(!epon_1g_crypto_mode_apply(&pon, 5));
	assert(regs[0x08b4] == 0x12345678U);
	assert(regs[0x093c] == 0x81U);
	assert(regs[0x08a8] == 0x04U);
	assert(regs[0x0940] == 0x00U);
	assert(epon_1g_crypto_mode_apply(&pon, 1) == -EINVAL);

	/* 1G direct key slots pack the first three key bytes into slot word. */
	memset(regs, 0, sizeof(regs));
	assert(!epon_1g_key_set(&pon, 0, 0, key));
	assert(regs[0x08b8] == 0x02010000U);
	assert(regs[0x08bc] == 0 && regs[0x08c0] == 0 && regs[0x08c4] == 0);
	assert(!epon_1g_key_set(&pon, 0, 1, key));
	assert(regs[0x08c8] == 0x02010000U);
	assert(regs[0x08cc] == 0 && regs[0x08d0] == 0 && regs[0x08d4] == 0);

	/* 1G mode 4 uses the indirect 0x097c/0x0980 command interface. */
	memset(regs, 0, sizeof(regs));
	regs[0x08b4] = 4U << 29;
	key_ncmd = 0;
	assert(!epon_1g_key_set(&pon, 0, 1, key));
	assert(key_ncmd == 2 && key_cmds[0] == 0x80000001U &&
	       key_cmds[1] == 0xc0000001U);
	assert(regs[0x0980] == 0x0f0e0d0cU);
	assert(regs[0x0984] == 0x0b0a0908U);
	assert(regs[0x0988] == 0x07060504U);
	assert(regs[0x098c] == 0x03020100U);
	regs[0x08b4] = 2U << 29;
	assert(epon_1g_key_set(&pon, 0, 0, key) == -EOPNOTSUPP);

	/* 1G LLID enable writes assigned LLID and enable bit 19. */
	memset(regs, 0, sizeof(regs));
	regs[EPON_MPCP_LLID_TABLE + 3 * 4] = 0x008000a9;
	regs[EPON_MPCP_LLID_TABLE + 4 * 4] = 0x03801234;
	assert(!epon_1g_llid_enable_set(&pon, 0, true));
	assert(regs[0x0f5c] == (0xa9U | BIT(19)));
	assert(!epon_1g_llid_enable_set(&pon, 0, false));
	assert(regs[0x0f5c] == 0xa9U);
	assert(!epon_1g_llid_enable_set(&pon, 3, true));
	assert(regs[0x0f5c + 12] == (0x1234U | (3U << 16) | BIT(19)));

	/* MPCP timer value and selector registers. */
	{
		u16 timeout = 0;
		u8 id = 0;

		memset(regs, 0, sizeof(regs));
		regs[0x204c] = 0xdeadc000U;
		regs[EPON_MPCP_LLID_EN] = 0xffff0000U;
		assert(!epon_set_mpcp_timer(&pon, 500, 0));
		assert(regs[0x204c] == 0xdeadc1f4U);
		assert(regs[EPON_MPCP_LLID_EN] == 0xfffe0000U);
		assert(!epon_get_mpcp_timer(&pon, &timeout, &id));
		assert(timeout == 500 && id == 0);
		assert(!epon_set_mpcp_timer(&pon, 16383, 1));
		assert((regs[0x204c] & 0x3fffU) == 16383);
		assert(regs[EPON_MPCP_LLID_EN] & BIT(16));
		assert(!epon_get_mpcp_timer(&pon, &timeout, &id));
		assert(timeout == 16383 && id == 1);
		assert(epon_set_mpcp_timer(&pon, 499, 0) == -EINVAL);
		assert(epon_set_mpcp_timer(&pon, 16384, 0) == -EINVAL);
		assert(epon_set_mpcp_timer(&pon, 500, 2) == -EINVAL);
	}

	/* PUC EPON queue thresholds packed into 0x8078/0x807c. */
	{
		const u16 q[4] = { 10, 20, 30, 65535 };
		u16 out[4] = { 0 };

		memset(regs, 0, sizeof(regs));
		assert(!epon_set_queue_thresholds(&pon, q));
		assert(regs[0x8078] == (10U | (20U << 16)));
		assert(regs[0x807c] == (30U | (65535U << 16)));
		assert(!epon_get_queue_thresholds(&pon, out));
		assert(!memcmp(q, out, sizeof(q)));
	}

	/* MPCP status fields and per-LLID assigned LLID values. */
	{
		struct saturn_epon_mpcp_status st;
		const u8 mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };

		memset(regs, 0, sizeof(regs));
		pon.llid_en_mask = 0x3;
		regs[0x2020] = BIT(29);
		regs[0x20c8] = 0x1234;
		regs[0x20f0] = 0x5678U << 16;
		regs[0x20d8] = 0x9aU << 16;
		regs[0x20a0] = 0x00aabbccU;
		regs[0x20a4] = 0x00ddeeffU;
		regs[EPON_MPCP_REG_STS_LO] = 0x3;
		regs[EPON_MPCP_LLID_TABLE + 3 * 4] = 0x008000a9;
		assert(!epon_get_mpcp_status(&pon, &st));
		assert(st.llid_mode == 1 && st.reg_mask == 1);
		assert(st.llid_en_mask == 3);
		assert(st.sync_time == 0x1234 && st.retry_times == 0x5678);
		assert(st.reg_flag == 0x9a && !memcmp(st.olt_mac, mac, 6));
		assert(st.llid_val[0] == 0xa9 && st.llid_val[1] == 0xffff);
		pon.llid_en_mask = 0;
	}

	/* Laser TX mode updates PSDS A218 bit15 and burst enable. */
	{
		u8 lmode = 9;

		memset(regs, 0, sizeof(regs));
		regs[0xa218] = BIT(15);
		burst_enable_last = -1;
		assert(!epon_set_laser_mode(&pon, 1));
		assert(regs[0xa218] & BIT(15));
		assert(burst_enable_last == 1);
		assert(!epon_get_laser_mode(&pon, &lmode) && lmode == 1);
		assert(!epon_set_laser_mode(&pon, 2));
		assert(!(regs[0xa218] & BIT(15)));
		assert(burst_enable_last == 0);
		assert(!epon_set_laser_mode(&pon, 0));
		assert(burst_enable_last == 1);
		assert(epon_set_laser_mode(&pon, 3) == -EINVAL);
	}

	/* FEC status/config registers and statistics readback. */
	{
		struct saturn_epon_fec_status fs;

		memset(regs, 0, sizeof(regs));
		regs[0x0024] = 2U << 4;
		regs[0x1384] = 0x11111111;
		regs[0x13bc] = 0x22222222;
		assert(!epon_get_fec(&pon, &fs));
		assert(fs.enabled == 1 && fs.mode == 2);
		assert(fs.stats[0] == 0x11111111U);
		assert(fs.stats[8] == 0x22222222U);
		assert(!epon_set_fec(&pon, true, 0xff));
		assert(((regs[0x0024] >> 4) & 3) == 2);
		assert(regs[0x0024] & BIT(0));
		assert(regs[0x13bc] & BIT(19));
		assert(regs[0x0034] == 0x1b1a27d5U);
		assert(regs[0x0030] == 0xd61f1b48U && regs[0x002c] == 1);
		assert(!epon_set_fec(&pon, false, 0xff));
		assert(((regs[0x0024] >> 4) & 3) == 1);
		assert(!(regs[0x0024] & BIT(0)));
		assert(!(regs[0x13bc] & BIT(19)));
	}

	/* Complete port/LLID/MPCP MIB counter collection. */
	{
		struct saturn_epon_stats st;

		memset(regs, 0, sizeof(regs));
		regs[0x2104] = 0xaaaa0001U;
		regs[0x2100] = 0xbbbb0002U;
		regs[0x20bc] = 0xccdd0003U;
		regs[0x20c0] = 0xeeff0004U;
		assert(!epon_get_stats(&pon, 0, &st));
		assert(st.mpcp_mib[0] == 0xaaaa0001U);
		assert(st.mpcp_mib[1] == 0xbbbb0002U);
		assert(st.mpcp_mib[2] == 0xccdd0003U);
		assert(st.mpcp_mib[3] == 0xeeff0004U);
		assert(st.port_eth[0] == 0x80000000U);
		assert(st.port_eth[21] == 0x80000000U);
		assert(st.port_mpcp[0] == 0x80000401U);
		assert(st.port_mpcp[4] == 0x80000400U);
		assert(st.llid_eth[0] == 0x80000002U);
		assert(st.llid_eth[17] == 0x80000010U);
		assert(st.llid_eth[35] == 0x8000000aU);
		assert(st.llid_mpcp[0] == 0 && st.llid_mpcp[2] == 0x8000);
		assert(st.llid_mpcp[1] == 0 && st.llid_mpcp[3] == 1);
		assert(!epon_set_mib_clear(&pon, true));
		assert(regs[0x0604] & BIT(0));
		assert(!epon_set_mib_clear(&pon, false));
		assert(!(regs[0x0604] & BIT(0)));
	}

	/* LLID loopback control on the 10G MAC path. */
	{
		memset(regs, 0, sizeof(regs));
		regs[0x1004] = 0;
		regs[0x1258] = 0;
		pon.epon_loopback_mask = 0;
		assert(!epon_set_llid_loopback(&pon, 0, true, 1));
		assert(pon.epon_loopback_mask & BIT(0));
		assert(regs[0x1004] & BIT(4));
		assert(((regs[0x1258] >> 20) & 0x7f) == 1);
		assert(!epon_set_llid_loopback(&pon, 0, false, 0));
		assert(!(pon.epon_loopback_mask & BIT(0)));
		assert(!(regs[0x1004] & BIT(4)));
		assert(epon_set_llid_loopback(&pon, 0, true, 3) == -EINVAL);
	}

	stuck_nandi = 1;
	assert(epon_xg_key_set(&pon, 0, 0, key) == -ETIMEDOUT);
	stuck_nandi = 0;
	puts("Saturn EPON LLID lookup, SAID and key metadata checks passed");
	return 0;
}
