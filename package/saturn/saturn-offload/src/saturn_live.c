// SPDX-License-Identifier: GPL-2.0+
/* XS-010S-Q v8 diagnostic. Scoped conntrack offload, optional T1 binding.
 * Serialize SRAM access with the built-in PON driver. Keep default FIBs and LAN defaults.
 * Only use the SDK control value while the test owns the idle engine.
 */
#include <linux/device.h>
#include <linux/etherdevice.h>
#include <linux/iopoll.h>
#include <linux/ip.h>
#include <linux/inet.h>
#include <linux/inetdevice.h>
#include <linux/module.h>
#include <linux/netfilter_ipv4.h>
#include <linux/workqueue.h>
#include <net/ip.h>
#include <net/netfilter/nf_conntrack_core.h>
#include <net/netfilter/nf_conntrack_zones.h>
#include "ca_saturn_pon.h"
#include "ca_saturn_lan.h"

#define NE ((void __iomem *)0xb4000000UL)
#define HL 0x3e64
#define L3E 0x3000

static DEFINE_MUTEX(control);
static struct saturn_hl_pair pair;
static void drain_lookup(void)
{
	usleep_range(1000, 1500);
}

static struct saturn_cls cls = { .drain = drain_lookup };
static u32 snapshot[14][6];
static struct saturn_profile profile = { .snapshot = snapshot };
static bool bind_t1;
static bool upstream_only;
module_param(upstream_only, bool, 0400);
module_param(bind_t1, bool, 0400);
static unsigned int lan_lspid;
module_param(lan_lspid, uint, 0400);
static bool sdk_ctrl, ctrl_owned;
module_param(sdk_ctrl, bool, 0400);
static u32 vlan_meta[2], sid_ok[2], dbl_fail[2];
static u16 session_id;
struct output_meta { u32 samples, dpid, eif, pol, keep, drop; };
static struct output_meta pe[2];
static bool trace_hdr;
module_param(trace_hdr, bool, 0400);
static bool trace_counters;
module_param(trace_counters, bool, 0400);
MODULE_PARM_DESC(trace_counters, "Read shared counters including clear-on-read XGE and L3QM");
static struct saturn_lan_rule lan_rule;
static unsigned int lan_ops;
static u16 udp_ports[2];
static u64 sources[2];
static unsigned int sampled[2], classified[2], hl_seen[2], profiles[2];
static int stage;
static u32 occupied;
static struct nf_conn __rcu *selected;
static atomic_t seen[2];
static unsigned long until;
static int ppp_index;
static char ppp_name[IFNAMSIZ] = "ppp-test";
module_param_string(ppp_name, ppp_name, sizeof(ppp_name), 0400);
static u8 gem_slot, tcont;
static int last_error, staged, restored, verified, age_changes;
#include "egress.h"
static u8 last_age[2];
static unsigned int age_transitions[2];
static struct kobject *root;
static void monitor(struct work_struct *work);
static DECLARE_DELAYED_WORK(timer_work, monitor);

static int idle(unsigned int reg)
{
	u32 value;

	return readl_poll_timeout(NE + reg, value, !(value & BIT(31)), 1, 1000);
}

static int table_io(void *ctx, u32 addr, u32 *words, unsigned int n, int write)
{
	unsigned int reg = HL, data = HL + 24, i;

	if (addr >= SATURN_PAIR_PORT && addr < SATURN_PAIR_PORT + 3) {
		unsigned int port = addr - SATURN_PAIR_PORT;

		if (!lan_lspid || n != 1)
			return -EINVAL;
		reg = port ? 0x1650 : 0x1420;
		data = reg + 4;
		addr = 25 | (port == 2 ? 128 : 0);
	} else if (addr >= SATURN_CLS_FIB) {
		addr -= SATURN_CLS_FIB;
		if (n != 7 || !((addr <= 125 && addr % 4 < 2) || (!write && addr >= 256 && addr < 264)))
			return -EINVAL;
		reg = 0x3330;
		data = 0x334c;
	} else if (addr >= SATURN_CLS_KEY) {
		addr -= SATURN_CLS_KEY;
		if (n != 11 || addr >= 64 || (write && addr > 31))
			return -EINVAL;
		reg = 0x3300;
		data = 0x332c;
	} else if (addr >= SATURN_HL_DIRECT) {
		reg = addr - SATURN_HL_DIRECT;
		if (n != 1)
			return -EINVAL;
		switch (reg) {
		case SATURN_HL_DEFAULT(14):
		case SATURN_HL_DEFAULT(15):
		case SATURN_HL_HIT(12):
		case SATURN_HL_HIT(13):
		case SATURN_HL_PROFILE(12):
		case SATURN_HL_PROFILE(13):
		case SATURN_HL_PROFILE(12) + 8:
		case SATURN_HL_PROFILE(13) + 8:
			break;
		default:
			return -EINVAL;
		}
		if (write) {
			writel(*words, NE + reg);
			return readl(NE + reg) == *words ? 0 : -EIO;
		}
		*words = readl(NE + reg);
		return 0;
	} else if (addr >= SATURN_PAIR_L3E + 32 && addr <= SATURN_PAIR_L3E + 63) {
		if (n != 3)
			return -EINVAL;
		reg = L3E;
		data = L3E + 12;
		addr -= SATURN_PAIR_L3E;
	} else if (!((addr == 0 && n == 4) || (addr == 0x400 && n == 3) ||
		     ((addr == 0x500e || addr == 0x500f ||
		       addr == 0x540e || addr == 0x540f) && n == 6) ||
		     (addr >= 0x1000 && addr < 0x1400 && n == 1) ||
		     (addr >= 0x3000 && addr < 0x3800 && n == 6) ||
		     (addr >= 0x6000 && addr < 0x6040 && n == 2))) {
		return -EINVAL;
	}
	if (idle(reg))
		return -ETIMEDOUT;
	if (write) {
		for (i = 0; i < n; i++)
			writel(words[i], NE + data - i * 4);
		writel(BIT(31) | BIT(30) | addr, NE + reg);
		if (idle(reg))
			return -ETIMEDOUT;
	}
	writel(BIT(31) | addr, NE + reg);
	if (idle(reg))
		return -ETIMEDOUT;
	for (i = 0; i < n; i++) {
		u32 val = readl(NE + data - i * 4);

		if (write && val != words[i]) {
			/* A packet can refresh a rearmed nibble before readback. */
			unsigned int shift;

			if (reg != HL || addr < 0x6000 || addr >= 0x6040)
				return -EIO;
			for (shift = 0; shift < 32; shift += 4) {
				u32 expected = (words[i] >> shift) & 15;
				u32 actual = (val >> shift) & 15;

				if (expected != actual && !(expected == 7 && actual == 14))
					return -EIO;
			}
		}
		if (!write)
			words[i] = val;
	}
	return 0;
}

static bool dormant(void)
{
	int i;

	if (readl(NE + 0x3380) != 0xc7c7f || readl(NE + 0x3d00) ||
	    readl(NE + 0x3e60) || readl(NE + 0x3e88))
		return false;
	for (i = 0; i < 28; i++)
		if (readl(NE + 0x3dac + 4 * i) & 0xffffff)
			return false;
	return true;
}

/* No other key or default may reach the scratch profiles. Verify the
 * default pair in hardware before relying on the FIB word order.
 */
static int t1_ready(void)
{
	u32 words[11];
	unsigned int i;
	int ret;

	for (i = 0; i < 4; i++)
		if (readl(NE + 0x338c + 12 * i) != 0x3c0 ||
		    readl(NE + 0x3390 + 12 * i) != 0x18100190)
			return -EBUSY;
	for (i = 0; i < 14; i++)
		if (readl(NE + SATURN_HL_PROFILE(i)))
			return -EBUSY;
	for (i = 0; i < 64; i++) {
		ret = table_io(NULL, SATURN_CLS_KEY + i, words, 11, 0);
		if (ret || memchr_inv(words, 0, sizeof(words)))
			return ret ?: -EBUSY;
	}
	for (i = 0; i < 8; i++) {
		u32 expected[7] = { 0 };

		expected[5] = i & 1 ? 0 : 0xffff0000;
		expected[6] = i & 1 ? 0x800 : 0x3ff;
		ret = table_io(NULL, SATURN_CLS_FIB + 256 + i, words, 7, 0);
		if (ret || memcmp(words, expected, sizeof(expected)))
			return ret ?: -ESTALE;
	}
	occupied = 0;
	saturn_profile_build(&profile, pair.mask);
	for (i = 0; i < ARRAY_SIZE(profile.op); i++) {
		struct saturn_profile_write *w = &profile.op[i];

		ret = table_io(NULL, w->addr, words, w->count, 0);
		if (ret)
			return ret;
		if (memchr_inv(words, 0, w->count * 4))
			occupied |= BIT(i);
	}
	for (i = 0; i < 6; i++) {
		ret = saturn_cls_io(&cls, i, table_io, NULL, 0, 1);
		if (ret == -EBUSY)
			occupied |= BIT(16 + i);
		else if (ret)
			return ret;
	}
	/* Only mask SRAM and the four dormant miss halves may be nonzero. */
	if (occupied & ~0x18fU)
		return -EBUSY;
	stage = 0;
	return 0;
}

/* Rows 1,2 and the downstream bank belong to existing services. */
static int lan_at(struct saturn_lan_rule *rule, unsigned int row,
		  bool key, bool write, bool empty)
{
	u32 reg = key ? 0x1b10 : 0x1b80;
	u32 *words = key ? rule->key : rule->fib;
	unsigned int i, n = key ? 13 : 5;

	if (idle(reg))
		return -ETIMEDOUT;
	if (write) {
		for (i = 0; i < n; i++)
			writel(empty ? 0 : words[i], NE + (key ? 0x1b44 - i*4 : 0x1b84 + i*4));
		writel(BIT(31) | BIT(30) | row, NE + reg);
		if (idle(reg))
			return -ETIMEDOUT;
	}
	writel(BIT(31) | row, NE + reg);
	if (idle(reg))
		return -ETIMEDOUT;
	for (i = 0; i < n; i++)
		if (readl(NE + (key ? 0x1b44 - i*4 : 0x1b84 + i*4)) != (empty ? 0 : words[i]))
			return write ? -EIO : empty ? -EBUSY : -ESTALE;
	return 0;
}

static int lan_io(bool key, bool write, bool empty)
{
	return lan_at(&lan_rule, SATURN_LAN_ROW, key, write, empty);
}

/* All 64 inputs must start on LPB0. Give only LAN 6 a private
 * default destination CPU0 to avoid feeding misses back into L2.
 */
#define LPB1_PORT 0x339c
#define LPB_RESTORE 0x18100190U
#define LPB_LAN 0x06100100U
static unsigned int lpb_ops;

static int lpb_index(unsigned int idx, bool write, unsigned int value)
{
	if (idle(0x33b8))
		return -ETIMEDOUT;
	if (write) {
		writel(value, NE + 0x33bc);
		writel(BIT(31) | BIT(30) | idx, NE + 0x33b8);
		if (idle(0x33b8))
			return -ETIMEDOUT;
	}
	writel(BIT(31) | idx, NE + 0x33b8);
	if (idle(0x33b8))
		return -ETIMEDOUT;
	return (readl(NE + 0x33bc) & 3) == value ? 0 : -ESTALE;
}

static int lpb_prepare(void)
{
	unsigned int i;
	int ret;

	for (i = 0; i < 64; i++) {
		ret = lpb_index(i, false, 0);
		if (ret)
			return ret;
	}
	if (readl(NE + LPB1_PORT) != LPB_RESTORE || readl(NE + 0x3394))
		return -EBUSY;
	lpb_ops = 1;
	writel(LPB_LAN, NE + LPB1_PORT);
	if (readl(NE + LPB1_PORT) != LPB_LAN)
		return -EIO;
	lpb_ops = 2;
	return lpb_index(6, true, 1);
}

static int lan_ready(void)
{
	int ret = lan_io(true, false, true);

	return ret ?: lan_io(false, false, true);
}

/* Vendor HDR_I debug selectors. No payload or addresses are exported.
 * Hardware words are sampled separately. Reject a changed port pair.
 */
static u32 hdr_word(u32 reg, u32 sel, u32 word)
{
	writel(sel | word, NE + reg);
	return readl(NE + reg + 4);
}

static u32 hdr_ports(u32 reg, u32 sel)
{
	u32 lo = hdr_word(reg, sel, 2), hi = hdr_word(reg, sel, 3);

	return (lo >> 10) | (hi << 22);
}

static void sample_hdr(void)
{
	unsigned int i;

	for (i = 0; i < 3; i++) {
		u32 reg = i ? 0x3108 : 0x3100;
		u32 sel = i ? (i == 1 ? 4U : 8U) << 5 : BIT(8) | (1 << 5);
		u32 ports = hdr_ports(reg, sel), meta, flags, ctrl;
		unsigned int d;

		if (ports == ((u32)udp_ports[0] << 16 | 53))
			d = 0;
		else if (ports == (53U << 16 | udp_ports[1]))
			d = 1;
		else
			continue;
		meta = hdr_word(reg, sel, 25);
		if (!i) {
			u32 v = hdr_word(reg, sel, 17);
			u32 sid = (hdr_word(reg, sel, 15) >> 25) |
				  ((hdr_word(reg, sel, 16) & 511) << 7);

			vlan_meta[d] = (v >> 6) & 0x1ffff;
			sid_ok[d] = sid == (d ? session_id : 0);
		}
		flags = hdr_word(reg, sel, 27);
		ctrl = hdr_word(reg, sel, 30);
		if (ports != hdr_ports(reg, sel))
			continue;
		if (!i) {
			sources[d] |= BIT_ULL((meta >> 22) & 63);
			sampled[d]++;
		} else if (i == 2) {
			u32 pol = hdr_word(reg, sel, 24);
			u32 a = hdr_word(reg, sel, 22), b = hdr_word(reg, sel, 23);

			pe[d].dpid = (meta >> 4) & 1023;
			pe[d].eif = ((a >> 30) | (b << 2)) & 255;
			pe[d].pol = (pol >> 16) & 2047;
			pe[d].keep = (ctrl >> 14) & 1;
			pe[d].drop = (flags >> 18) & 63;
			pe[d].samples++;
		} else {
			dbl_fail[d] |= (flags >> 6) & 7;
			profiles[d] |= BIT((ctrl >> 21) & 15);
			if (flags & BIT(9))
				classified[d]++;
			if ((flags >> 15) & 3)
				hl_seen[d]++;
		}
	}
}

static int cleanup_tables(void)
{
	while (lan_ops) {
		if (lan_io(lan_ops == 2, true, true))
			return -EIO;
		if (--lan_ops == 1)
			drain_lookup();
	}
	if (lpb_ops == 2) {
		if (lpb_index(6, true, 0))
			return -EIO;
		lpb_ops--;
		drain_lookup();
	}
	if (lpb_ops) {
		writel(LPB_RESTORE, NE + LPB1_PORT);
		if (readl(NE + LPB1_PORT) != LPB_RESTORE)
			return -EIO;
		lpb_ops = 0;
	}
	if (saturn_cls_remove(&cls, table_io, NULL))
		return -EIO;
	if (ctrl_owned) {
		drain_lookup();
		writel(0, NE + 0x3e88);
		if (readl(NE + 0x3e88))
			return -EIO;
		ctrl_owned = false;
	}
	if (profile.used) {
		drain_lookup();
		if (saturn_profile_remove(&profile, table_io, NULL))
			return -EIO;
	}
	return saturn_pair_restore(&pair, table_io, NULL);
}

/* SDK aal_l3pe_cntr_drop_src_pkt_get. Global, never clear counters.
 * Read only with the PON lock held, outside the 40 ms header sampler.
 */
static u64 drop_base[64], drop_delta[64];
static int drop_error;

/* XGE1 unicast TX, index 8 per aal_ni_xge_mac_mib_get_uc_tx.
 * Compare port-wide deltas with Linux TX and global L3QM TX/RX.
 */
static u32 port_base[4], port_delta[4];
static int port_error;
/* SDK aal_l3qm_dump_rmu_fe_drop_counter and aal_puc_bmc_rx_stats_get.
 * The hardware counters are global, read-to-clear. Never expose DMA bases. */
static u32 qm_drop[2], qm_info, puc_stats[6], eq_profile, eq_cfg[2][3], ni_sel[2];

static void snapshot_qm(struct saturn_pon *p, bool start)
{
	unsigned int i;
	u32 val;

	if (!trace_counters)
		return;
	eq_profile = readl(NE + 0x712c);
	for (i = 0; i < 2; i++) {
		u32 off = 0x71a4 + (4 + i) * 20;

		ni_sel[i] = readl(NE + 0x717c + 4*i) & 7;
		eq_cfg[i][0] = readl(NE + off) & 1;
		eq_cfg[i][1] = readl(NE + off + 4);
		eq_cfg[i][2] = readl(NE + off + 8);
	}
	qm_info = readl(NE + 0x7788);
	for (i = 0; i < 2; i++) {
		val = readl(NE + 0x778c + 4*i);
		qm_drop[i] = start ? 0 : qm_drop[i] + (i ? val : val & 0xffff);
	}
	for (i = 0; i < 6; i++) {
		val = pon_rd(p, 0x813c + 4*i);
		puc_stats[i] = start ? 0 : puc_stats[i] + val;
	}
}

static void snapshot_port(struct net_device *lan, bool start)
{
	u32 v, count[4];
	struct rtnl_link_stats64 stats;
	unsigned int i;

	if (!trace_counters)
		return;
	if (start) {
		port_error = 0;
		memset(port_delta, 0, sizeof(port_delta));
	}
	if (port_error)
		return;
	if (readl(NE + 0x4cf0) & BIT(31)) {
		port_error = -EBUSY;
		return;
	}
	writel(BIT(31) | 8, NE + 0x4cf0);
	if (readl_poll_timeout_atomic(NE + 0x4cf0, v, !(v & BIT(31)), 1, 100)) {
		port_error = -ETIMEDOUT;
		return;
	}
	count[0] = readl(NE + 0x4cf8);
	dev_get_stats(lan, &stats);
	count[1] = stats.tx_packets;
	count[2] = readl(NE + 0x7758);
	count[3] = readl(NE + 0x774c);
	for (i = 0; i < ARRAY_SIZE(count); i++) {
		/* Only the Linux netdevice count is cumulative on v8. */
		if (start)
			port_base[i] = count[i];
		else if (i == 1)
			port_delta[i] = count[i] - port_base[i];
		else
			port_delta[i] += count[i];
	}
}

static void snapshot_drops(bool start)
{
	u32 i, v;

	if (start) {
		drop_error = 0;
		memset(drop_delta, 0, sizeof(drop_delta));
	}
	if (!trace_counters || drop_error)
		return;
	for (i = 0; i < ARRAY_SIZE(drop_base); i++) {
		u64 packets;

		if (readl(NE + 0x35c0) & BIT(31)) {
			drop_error = -EBUSY;
			return;
		}
		writel(BIT(31) | i, NE + 0x35c0);
		if (readl_poll_timeout_atomic(NE + 0x35c0, v, !(v & BIT(31)), 1, 100)) {
			drop_error = -ETIMEDOUT;
			return;
		}
		packets = readl(NE + 0x35c8);
		packets |= (u64)readl(NE + 0x35c4) << 32;
		if (start)
			drop_base[i] = packets;
		else
			drop_delta[i] = packets - drop_base[i];
	}
}

static int check_slots(void)
{
	unsigned int i;
	u8 age[2];
	int ret;

	if (ctrl_owned && readl(NE + 0x3e88) != 3)
		return -ESTALE;
	if (lan_lspid && (lpb_ops != 2 || lpb_index(6, false, 1) ||
			 readl(NE + LPB1_PORT) != LPB_LAN || lan_ops != 2 || lan_io(true, false, false) ||
			 lan_io(false, false, false)))
		return -ESTALE;
	for (i = 0; i < cls.used; i++)
		if (saturn_cls_io(&cls, i, table_io, NULL, 0, 0))
			return -ESTALE;
	for (i = 0; i < profile.used; i++) {
		struct saturn_profile_write *w = &profile.op[i];
		u32 val[6];

		if (table_io(NULL, w->addr, val, w->count, 0) ||
		    memcmp(val, w->data, 4 * w->count))
			return -ESTALE;
	}

	ret = saturn_pair_sample(&pair, table_io, NULL, age);
	if (ret)
		return ret;
	for (i = 0; i < 2; i++) {
		if (age[i] != last_age[i]) {
			age_transitions[i]++;
			age_changes++;
			last_age[i] = age[i];
		}
	}
	verified++;
	return 0;
}

/* The built-in driver publishes pon0 as a child of eth0's platform
 * device. Pin the binding during each operation, never cache drvdata.
 */
enum op { PROBE, INSTALL, CHECK, REMOVE, SAMPLE };

/* v8 starts with an empty NI profile. Do not direct a test flow to
 * unprovisioned queues. CPU-only experiments can still run without DQ.
 */
static bool direct_ready(void)
{
	unsigned int dirs = (lan_lspid ? 1U : 0U) | (upstream_only ? 0U : 2U);
	unsigned int i;

	if (cpu_egress)
		dirs &= ~cpu_dirs;
	if (!sdk_ctrl || !dirs)
		return true;
	if ((dirs & 1) && (readl(NE + 0x7180) & 7) != 2)
		return false;
	if ((dirs & 2) && (readl(NE + 0x717c) & 7) != 2)
		return false;
	if (readl(NE + 0x712c) != 0x54)
		return false;
	for (i = 0; i < 2; i++) {
		void __iomem *r = NE + 0x71a4 + (4 + i) * 20;

		if (!(readl(r) & 1) || !(readl(r + 4) & 0x3fff0000) ||
		    (readl(r + 8) & 0x8f) != 5)
			return false;
	}
	return true;
}
#include "batch.h"

static int access_tables(enum op op, struct saturn_nat4 *flow, struct saturn_hl_path *path)
{
	struct net_device *lan = dev_get_by_name(&init_net, "eth0"), *wan;
	struct device *parent, *child;
	struct saturn_pon *p;
	int ret = -ENODEV;

	if (!lan)
		return ret;
	parent = lan->dev.parent;
	if (!parent || !device_trylock(parent))
		goto put_lan;
	if (!parent->driver || strcmp(parent->driver->name, "ca-saturn-eth") ||
	    dev_get_drvdata(parent) != lan)
		goto unlock;
	child = device_find_child_by_name(parent, "pon0");
	if (!child)
		goto unlock;
	p = dev_get_drvdata(child);
	if (!p || child != p->sysfs_dev || p->parent_dev != parent || p->ndev != lan)
		goto put_child;
	mutex_lock(&p->lock);
	ret = -EBUSY;
	if (op == SAMPLE) {
		sample_hdr();
		ret = 0;
		goto release;
	}
	if (op == REMOVE) {
		ret = batch_clear(p) ?: cleanup_tables();
		if (!ret && bind_t1)
			ret = t1_ready();
		goto release;
	}
	if ((op == INSTALL || op == CHECK) && !direct_ready()) {
		stage = 9;
		ret = -ENOBUFS;
		goto release;
	}
	if (op != CHECK && !dormant())
		goto release;
	if (bind_t1 && op != CHECK) {
		stage = 1;
		ret = t1_ready();
		if (ret)
			goto release;
	}
	if (lan_lspid && op != CHECK) {
		stage = 5;
		ret = lan_ready();
		if (ret)
			goto release;
		stage = 0;
	}
	ret = -ENETDOWN;
	if (!netif_running(lan) || p->wan_gem_id != 1792 || p->wan_vid != 111 ||
	    !p->wan_slot || p->wan_slot >= SATURN_MAX_GEMS ||
	    !p->gems[p->wan_slot].valid || p->gems[p->wan_slot].gem_id != 1792)
		goto release;
	if (op != INSTALL) {
		if (op == CHECK && (gem_slot != p->wan_slot ||
				    tcont != p->gems[p->wan_slot].tcont_idx))
			goto release;
		if (op == CHECK && armed) {
			ret = batch_check(p);
			goto release;
		}
		ret = op == CHECK ? check_slots() : 0;
		if (!ret && op == CHECK) {
			snapshot_drops(false);
			snapshot_port(lan, false);
			snapshot_qm(p, false);
		}
		goto release;
	}
	wan = dev_get_by_name(&init_net, "ponwan");
	if (!wan)
		goto release;
	if (netif_running(wan) && netif_carrier_ok(wan)) {
		ether_addr_copy(path->hop[0].src, wan->dev_addr);
		ether_addr_copy(path->hop[1].src, lan->dev_addr);
		path->cpu_dirs = cpu_egress ? cpu_dirs : 0;
		if (cpu_egress)
			memcpy(tx_hop, path->hop, sizeof(tx_hop));
		path->vid = p->wan_vid;
		path->gem = p->wan_slot;
		path->tcont = p->gems[p->wan_slot].tcont_idx;
		gem_slot = path->gem;
		tcont = path->tcont;
		snapshot_drops(true);
		snapshot_port(lan, true);
		snapshot_qm(p, true);
		if (armed) {
			ret = batch_start();
			dev_put(wan);
			goto release;
		}
		stage = 2;
		ret = saturn_pair_prepare(&pair, flow, table_io, NULL, !!lan_lspid);
		if (!ret && bind_t1) {
			stage = 3;
			ret = saturn_profile_install(&profile, pair.mask, table_io, NULL);
			if (!ret) {
				if (sdk_ctrl) {
					stage = 7;
					ctrl_owned = true;
					writel(3, NE + 0x3e88);
					if (readl(NE + 0x3e88) != 3)
						ret = -EIO;
				}
			}
			if (!ret) {
				stage = 4;
				ret = saturn_cls_install(&cls, flow, table_io, NULL);
			}
			if (!ret && lan_lspid) {
				stage = 6;
				ret = lpb_prepare();
				if (!ret)
					ret = saturn_lan_build(&lan_rule, flow);
				while (!ret && lan_ops < 2) {
					lan_ops++;
					ret = lan_io(lan_ops == 2, true, false);
				}
			}
			if (ret && cleanup_tables())
				ret = -EUCLEAN;
		}
		if (!ret)
			stage = 0;
	}
	dev_put(wan);
release:
	mutex_unlock(&p->lock);
put_child:
	put_device(child);
unlock:
	device_unlock(parent);
put_lan:
	dev_put(lan);
	return ret;
}

static unsigned int classify(void *priv, struct sk_buff *skb,
			     const struct nf_hook_state *state)
{
	struct nf_conn *ct;
	enum ip_conntrack_info info;
	unsigned int dir;
	const struct iphdr *ip;

	ct = nf_ct_get(skb, &info);
	if (smp_load_acquire(&armed) && ct && (info == IP_CT_ESTABLISHED ||
				     info == IP_CT_ESTABLISHED_REPLY))
		batch_observe(ct, CTINFO2DIR(info), state, skb);
	if (!ct || ct != rcu_dereference(selected) ||
	    (info != IP_CT_ESTABLISHED && info != IP_CT_ESTABLISHED_REPLY))
		return NF_ACCEPT;
	dir = CTINFO2DIR(info);
	ip = ip_hdr(skb);
	if (ip->ihl == 5 && !ip_is_fragment(ip) && ip->protocol == IPPROTO_UDP &&
	    !strcmp(state->in->name, dir ? ppp_name : "eth0") &&
	    !strcmp(state->out->name, dir ? "eth0" : ppp_name))
		atomic_inc(&seen[dir]);
	return NF_ACCEPT;
}

static const struct nf_hook_ops hooks[] = { {
	.hook = classify, .pf = NFPROTO_IPV4, .hooknum = NF_INET_FORWARD,
	.priority = NF_IP_PRI_LAST,
}, {
	.hook = classify, .pf = NFPROTO_IPV6, .hooknum = NF_INET_FORWARD,
	.priority = NF_IP_PRI_LAST,
} };

static struct nf_conn *current_flow(void)
{
	return rcu_dereference_protected(selected, lockdep_is_held(&control));
}

static void trace_work_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(trace_work, trace_work_fn);

static void trace_work_fn(struct work_struct *work)
{
	mutex_lock(&control);
	if (current_flow() && !last_error && time_before(jiffies, until)) {
		access_tables(SAMPLE, NULL, NULL);
		schedule_delayed_work(&trace_work, msecs_to_jiffies(40));
	}
	mutex_unlock(&control);
}

static int withdraw(void)
{
	struct nf_conn *ct = current_flow();
	int ret;

	if (!ct && !armed)
		return 0;
	ret = access_tables(REMOVE, NULL, NULL);
	if (ret)
		return ret;
	if (armed) {
		batch_stop();
		module_put(THIS_MODULE);
		return 0;
	}
	rcu_assign_pointer(selected, NULL);
	synchronize_net();
	if (cpu_egress)
		egress_stop();
	nf_ct_put(ct);
	restored++;
	module_put(THIS_MODULE);
	return 0;
}

static int ppp_device(const struct nf_conn *ct)
{
	struct net_device *dev;
	int index = 0;

	dev = dev_get_by_name(&init_net, ppp_name);
	if (dev) {
		if (netif_running(dev) && netif_carrier_ok(dev) &&
		    (!ct || nf_ct_l3num(ct) == NFPROTO_IPV6 ||
		     inet_select_addr(dev, 0, RT_SCOPE_UNIVERSE) ==
		     nf_ct_tuple(ct, IP_CT_DIR_REPLY)->dst.u3.ip))
			index = dev->ifindex;
		dev_put(dev);
	}
	return index;
}

static void monitor(struct work_struct *work)
{
	struct nf_conn *ct;
	int ret = 0;

	mutex_lock(&control);
	ct = current_flow();
	if (armed) {
		if (!last_error) {
			last_error = access_tables(CHECK, NULL, NULL);
			if (!last_error) {
				schedule_delayed_work(&timer_work, msecs_to_jiffies(100));
				goto out;
			}
		}
		if (withdraw())
			goto again;
		goto out;
	}
	if (!ct)
		goto out;
	if (!last_error && time_before(jiffies, until) && !nf_ct_is_dying(ct) &&
	    !nf_ct_is_expired(ct) && ppp_device(ct) == ppp_index) {
		last_error = access_tables(CHECK, NULL, NULL);
		if (!last_error)
			goto again;
	}
	ret = withdraw();
	if (!ret)
		goto out;
	last_error = ret;
again:
	schedule_delayed_work(&timer_work, HZ);
out:
	mutex_unlock(&control);
}

static int install(unsigned int port, unsigned int sid, char *peer, char *next)
{
	struct saturn_hl_path path = { .ttl_cmd = 1, .pol_en = 3, .tpid = 1 };
	struct saturn_nat4 flow = {
		.proto = IPPROTO_UDP, .lan_port = 25, .wan_port = 24, .path = &path,
	};
	struct nf_conntrack_tuple t = {};
	struct nf_conntrack_tuple_hash *hash;
	const struct nf_conntrack_tuple *r;
	struct nf_conn *ct;
	int ret = -EINVAL;

	if (armed || current_flow())
		return -EBUSY;
	if (port < 48000 || port > 48999 || !sid || sid >= 65535 ||
	    !mac_pton(peer, path.hop[0].dst) || !mac_pton(next, path.hop[1].dst))
		return ret;
	path.hop[0].if_id = 62;
	path.hop[1].if_id = 63;
	flow.sid = ntohs((__force __be16)sid);
	if (lan_lspid)
		flow.lan_port = lan_lspid;
	flow.original = (struct saturn_hl_tuple4){ 0xc0a80b01, 0xdf050505, port, 53 };
	t.src.l3num = NFPROTO_IPV4;
	t.src.u3.ip = htonl(flow.original.src);
	t.dst.u3.ip = htonl(flow.original.dst);
	t.src.u.udp.port = htons(port);
	t.dst.u.udp.port = htons(53);
	t.dst.protonum = IPPROTO_UDP;
	hash = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &t);
	if (!hash)
		return -ENOENT;
	ct = nf_ct_tuplehash_to_ctrack(hash);
	if (hash != &ct->tuplehash[IP_CT_DIR_ORIGINAL] || !nf_ct_is_confirmed(ct) ||
	    nf_ct_is_dying(ct) || nf_ct_is_expired(ct) ||
	    (ct->status & (IPS_NAT_MASK | IPS_SEEN_REPLY | IPS_SRC_NAT_DONE |
			   IPS_HELPER | IPS_OFFLOAD | IPS_HW_OFFLOAD)) !=
		    (IPS_SRC_NAT | IPS_SEEN_REPLY | IPS_SRC_NAT_DONE))
		goto put;
	ppp_index = ppp_device(ct);
	if (!ppp_index)
		goto put;
	r = nf_ct_tuple(ct, IP_CT_DIR_REPLY);
	flow.reply = (struct saturn_hl_tuple4){
		ntohl(r->src.u3.ip), ntohl(r->dst.u3.ip),
		ntohs(r->src.u.udp.port), ntohs(r->dst.u.udp.port),
	};
	if (!try_module_get(THIS_MODULE)) {
		ret = -ENODEV;
		goto put;
	}
	last_error = access_tables(INSTALL, &flow, &path);
	if (last_error && !ctrl_owned && !lan_ops && !lpb_ops && !pair.ports && !cls.used && !profile.used && !pair.keys && !pair.halves && !pair.ages && !pair.interfaces) {
		module_put(THIS_MODULE);
		ret = last_error;
		goto put;
	}
	for (unsigned int i = 0; i < 2; i++) {
		atomic_set(&matched[i], 0);
		atomic_set(&delivered[i], 0);
		atomic_set(&invalid[i], 0);
		atomic_set(&tx_error[i], 0);
	}
	atomic_set(&seen[0], 0);
	atomic_set(&seen[1], 0);
	verified = age_changes = 0;
	last_age[0] = last_age[1] = 7;
	age_transitions[0] = age_transitions[1] = 0;
	memset(pe, 0, sizeof(pe));
	session_id = flow.sid;
	memset(vlan_meta, 0, sizeof(vlan_meta));
	memset(sid_ok, 0, sizeof(sid_ok));
	memset(dbl_fail, 0, sizeof(dbl_fail));
	udp_ports[0] = port;
	udp_ports[1] = flow.reply.dport;
	memset(sources, 0, sizeof(sources));
	memset(sampled, 0, sizeof(sampled));
	memset(classified, 0, sizeof(classified));
	memset(hl_seen, 0, sizeof(hl_seen));
	memset(profiles, 0, sizeof(profiles));
	until = jiffies + 45 * HZ;
	rcu_assign_pointer(selected, ct);
	if (!last_error)
		staged++;
	if (trace_hdr && !last_error)
		mod_delayed_work(system_wq, &trace_work, 1);
	mod_delayed_work(system_wq, &timer_work, HZ);
	return last_error;
put:
	nf_ct_put(ct);
	return ret;
}

static ssize_t flow_show(struct kobject *k, struct kobj_attribute *attr, char *buf)
{
	ssize_t len;

	mutex_lock(&control);
	len = sysfs_emit(buf, "installed=%d installs=%d removals=%d checks=%d age_changes=%d cpu_up=%d cpu_down=%d err=%d stage=%d occupied=%x profile_ops=%u cls_ops=%u redirect=%d t4_bound=%d age_up=%u age_down=%u changes_up=%u changes_down=%u\n",
			 !!current_flow(), staged, restored, verified, age_changes,
			 atomic_read(&seen[0]), atomic_read(&seen[1]), last_error,
			 stage, occupied, profile.used, cls.used, cls.used > 4,
			 cls.used == (upstream_only ? 5 : 6) && profile.used == 14 && verified && !last_error,
			 last_age[0], last_age[1], age_transitions[0], age_transitions[1]);
	len += sysfs_emit_at(buf, len, "elpb_saved=%x lan_ops=%u lspid=%u sources=%llx/%llx samples=%u/%u cls=%u/%u t4_mask=%x/%x hl=%u/%u\n",
			pair.port_saved[0], lan_ops, lan_lspid, sources[0], sources[1], sampled[0], sampled[1],
			classified[0], classified[1], profiles[0], profiles[1], hl_seen[0], hl_seen[1]);
	len += sysfs_emit_at(buf, len, "ctrl_owned=%u vlan=%x/%x sid_match=%u/%u dbl=%x/%x\n",
			ctrl_owned, vlan_meta[0], vlan_meta[1], sid_ok[0], sid_ok[1], dbl_fail[0], dbl_fail[1]);
	len += sysfs_emit_at(buf, len, "pe=%u/%u dpid=%u/%u eif=%u/%u pol=%x/%x keep=%u/%u drop=%u/%u\n",
			pe[0].samples, pe[1].samples, pe[0].dpid, pe[1].dpid, pe[0].eif, pe[1].eif,
			pe[0].pol, pe[1].pol, pe[0].keep, pe[1].keep, pe[0].drop, pe[1].drop);
	if (cpu_egress)
		len += sysfs_emit_at(buf, len, "edited=%d/%d driver_tx=%d/%d invalid=%d/%d tx_error=%d/%d\n",
				     atomic_read(&matched[0]), atomic_read(&matched[1]),
				     atomic_read(&delivered[0]), atomic_read(&delivered[1]),
				     atomic_read(&invalid[0]), atomic_read(&invalid[1]),
				     atomic_read(&tx_error[0]), atomic_read(&tx_error[1]));
	if (trace_counters) {
		unsigned int i;

		len += sysfs_emit_at(buf, len, "ni=%u/%u profile2=%x eq4=%u/%x/%x eq5=%u/%x/%x\n",
				ni_sel[0], ni_sel[1], eq_profile, eq_cfg[0][0], eq_cfg[0][1], eq_cfg[0][2],
				eq_cfg[1][0], eq_cfg[1][1], eq_cfg[1][2]);
		len += sysfs_emit_at(buf, len, "no_buf=%u fe_drop=%u eqid=%u voq=%u puc=%u/%u/%u/%u/%u/%u\n",
				qm_drop[0], qm_drop[1], qm_info & 15, (qm_info >> 16) & 511,
				puc_stats[0], puc_stats[1], puc_stats[2], puc_stats[3], puc_stats[4], puc_stats[5]);
		len += sysfs_emit_at(buf, len, "port_err=%d xge_uc=%u eth_tx=%u qm_7758=%u qm_774c=%u\n",
				     port_error, port_delta[0], port_delta[1], port_delta[2], port_delta[3]);
		len += sysfs_emit_at(buf, len, "pe_drop_err=%d", drop_error);
		for (i = 0; !drop_error && i < ARRAY_SIZE(drop_delta); i++)
			if (drop_delta[i])
				len += sysfs_emit_at(buf, len, " src%u=%llu", i, drop_delta[i]);
		len += sysfs_emit_at(buf, len, "\n");
	}
	len = batch_show(buf, len);
	mutex_unlock(&control);
	return len;
}

static ssize_t flow_store(struct kobject *k, struct kobj_attribute *attr,
			  const char *buf, size_t count)
{
	unsigned int port, sid;
	char peer[18], next[18], extra, addr[46];
	int ret = -EINVAL;

	mutex_lock(&control);
	if (sysfs_streq(buf, "remove"))
		ret = withdraw();
	else if (sscanf(buf, "resident %x %17s %17s %c", &sid, peer, next, &extra) == 3)
		ret = batch_arm(sid, peer, next, "*");
	else if (sscanf(buf, "auto %x %17s %17s %c", &sid, peer, next, &extra) == 3)
		ret = batch_arm(sid, peer, next, NULL);
	else if (sscanf(buf, "dual %x %17s %17s %45s %c", &sid, peer, next, addr, &extra) == 4)
		ret = batch_arm(sid, peer, next, addr);
	else if (sscanf(buf, "install %u %x %17s %17s %c", &port, &sid, peer, next, &extra) == 4)
		ret = install(port, sid, peer, next);
	mutex_unlock(&control);
	return ret ? ret : count;
}

static struct kobj_attribute flow_attr = __ATTR(flow, 0600, flow_show, flow_store);

static int __init live_init(void)
{
	int ret;

	if ((sdk_ctrl && !bind_t1) || (lan_lspid && (!bind_t1 || lan_lspid != 6)))
		return -EINVAL;
	if (cpu_egress && (!bind_t1 || !sdk_ctrl || !cpu_dirs || cpu_dirs > 3))
		return -EINVAL;
	if (upstream_only && !lan_lspid)
		return -EINVAL;
	cls.upstream_only = upstream_only;
	ret = access_tables(PROBE, NULL, NULL);

	if (ret)
		return ret;
	root = kobject_create_and_add("saturn_live", kernel_kobj);
	if (!root)
		return -ENOMEM;
	ret = nf_register_net_hooks(&init_net, hooks, ARRAY_SIZE(hooks));
	if (!ret) {
		if (cpu_egress) {
			skb_queue_head_init(&pending_tx);
			dev_add_pack(&edited_pt);
		}
		ret = sysfs_create_file(root, &flow_attr.attr);
		if (!ret)
			return 0;
		if (cpu_egress)
			dev_remove_pack(&edited_pt);
		nf_unregister_net_hooks(&init_net, hooks, ARRAY_SIZE(hooks));
	}
	kobject_put(root);
	return ret;
}

static void __exit live_exit(void)
{
	sysfs_remove_file(root, &flow_attr.attr);
	if (cpu_egress) {
		dev_remove_pack(&edited_pt);
		egress_stop();
	}
	cancel_delayed_work_sync(&timer_work);
	cancel_delayed_work_sync(&trace_work);
	nf_unregister_net_hooks(&init_net, hooks, ARRAY_SIZE(hooks));
	synchronize_net();
	kobject_put(root);
}

module_init(live_init);
module_exit(live_exit);
MODULE_LICENSE("GPL");
MODULE_INFO(description, "Saturn v8 scoped TCP/UDP NAT and IPv6 forwarding diagnostic");
