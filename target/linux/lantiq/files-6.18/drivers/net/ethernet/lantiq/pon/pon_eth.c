// SPDX-License-Identifier: GPL-2.0
/*
 * MaxLinear/Intel PRX300 PON Ethernet Data Plane driver (pon0 / tcont / gem)
 *
 * Reconstructed for Linux 6.18 from PRX126 XG_v0.0.9 mod_pon_eth.ko.
 * Registers the PON WAN port (DPM port 2 / CQM PON dequeue port 26) with
 * GWDPA-DPM, exposes master netdev pon0, and provides RTNL link types "tcont"
 * and "gem" for hardware-accelerated 10G PON <-> SFP+ bridging.
 */

#include <linux/etherdevice.h>
#include <linux/in.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pon_mbox.h>
#include <linux/rtnetlink.h>
#include <linux/skbuff.h>
#include <linux/workqueue.h>
#include <net/datapath_api.h>
#include <net/rtnetlink.h>

#define DRV_NAME		"pon_eth"
#define PON_MAX_GEM_IDX		256

/* Opt in via bootarg (pon_eth.mcast_no_learn=1) or sysfs until validated
 * across OLT profiles.
 */
static bool mcast_no_learn;

extern bool cqm_is_ready(void);
extern int32_t (*dp_alloc_port_ext_fn)(int, struct module *, struct net_device *,
				       u32, s32, dp_pmac_cfg_t *,
				       struct dp_port_data *, u32);

struct pon_eth_tcont {
	struct net_device *ndev;
	struct pon_eth_priv *master;
	struct list_head list;
	u16 tcont_idx;		/* qos_idx: 0 = OMCI, 1..63 = data T-CONT */
	u16 alloc_id;
	u16 alloc_idx;
	u32 alloc_link_ref;
};

struct pon_eth_gem {
	struct net_device *ndev;
	struct pon_eth_priv *master;
	struct pon_eth_tcont *tcont;
	struct list_head list;
	u16 gem_id;
	u16 max_size;
	u8 gem_idx;
	u8 dir;
	u8 enc;
	u8 traffic_type;
	u8 mc;
	bool fw_configured;
	bool subif_registered;
	bool pce_active;
	int pce_index;
	struct dp_pce_blk_info pce_block;
	dp_subif_t subif;
};

struct pon_eth_priv {
	struct device *dev;
	struct net_device *ndev;
	u32 dev_port;
	int dp_port_id;
	bool with_rx_fcs;
	bool with_tx_fcs;
	struct list_head gem_list;
	struct list_head tcont_list;
	struct work_struct fw_reset_work;
	struct pon_eth_gem *gem_by_idx[PON_MAX_GEM_IDX];
};

static struct pon_eth_priv *g_pon_eth;
static struct module g_pon_eth_module;

static struct module *pon_eth_owner(void)
{
	if (THIS_MODULE)
		return THIS_MODULE;
	if (!g_pon_eth_module.name[0])
		strscpy(g_pon_eth_module.name, DRV_NAME,
			sizeof(g_pon_eth_module.name));
	return &g_pon_eth_module;
}

static int32_t pon_eth_dp_rx(struct net_device *rxif, struct net_device *txif,
			     struct sk_buff *skb, int32_t len)
{
	struct net_device *ndev = rxif;

	if (!skb || skb->len <= sizeof(struct pmac_rx_hdr)) {
		if (skb)
			dev_kfree_skb_any(skb);
		return 0;
	}

	if (!ndev && g_pon_eth) {
		if (g_pon_eth->gem_by_idx[0])
			ndev = g_pon_eth->gem_by_idx[0]->ndev;
		else
			ndev = g_pon_eth->ndev;
	}
	if (!ndev) {
		dev_kfree_skb_any(skb);
		return 0;
	}

	/* Strip 8-byte PMAC header prepended by DPM before L2 framing */
	skb_pull(skb, sizeof(struct pmac_rx_hdr));

	skb->dev = ndev;
	skb->protocol = eth_type_trans(skb, ndev);
	ndev->stats.rx_packets++;
	ndev->stats.rx_bytes += skb->len;
	netif_rx(skb);
	return 0;
}

static int pon_eth_open(struct net_device *ndev)
{
	netif_start_queue(ndev);
	return 0;
}

static int pon_eth_stop(struct net_device *ndev)
{
	netif_stop_queue(ndev);
	return 0;
}

static netdev_tx_t pon_eth_start_xmit(struct sk_buff *skb,
				      struct net_device *ndev)
{
	dev_kfree_skb_any(skb);
	ndev->stats.tx_dropped++;
	return NETDEV_TX_OK;
}

static const struct net_device_ops pon_eth_master_ops = {
	.ndo_open		= pon_eth_open,
	.ndo_stop		= pon_eth_stop,
	.ndo_start_xmit		= pon_eth_start_xmit,
	.ndo_set_mac_address	= eth_mac_addr,
};

/* ---- GEM netdevice (RTNL link type "gem") ---- */

static netdev_tx_t pon_gem_start_xmit(struct sk_buff *skb,
				      struct net_device *ndev)
{
	struct pon_eth_gem *gem = netdev_priv(ndev);
	unsigned int len = skb->len;
	int ret;

	if (!gem->subif_registered) {
		dev_kfree_skb_any(skb);
		ndev->stats.tx_dropped++;
		return NETDEV_TX_OK;
	}

	if (skb_put_padto(skb, ETH_ZLEN)) {
		ndev->stats.tx_dropped++;
		return NETDEV_TX_OK;
	}

	((struct dma_tx_desc_1 *)&skb->DW1)->field.ep = gem->subif.port_id;
	((struct dma_tx_desc_0 *)&skb->DW0)->field.dest_sub_if_id =
		gem->subif.subif;
	len = skb->len;

	ret = dp_xmit(ndev, &gem->subif, skb, len, 0);
	if (ret == DP_SUCCESS) {
		ndev->stats.tx_packets++;
		ndev->stats.tx_bytes += len;
	} else {
		ndev->stats.tx_dropped++;
	}
	return NETDEV_TX_OK;
}

/* A multicast source can also be the unicast gateway in the same FID.
 * Keep the port learning flag intact; suppress learning only for IPv4
 * multicast UDP data on this downstream-only CTP. RTNL serializes changes.
 */
static void pon_gem_pce_remove(struct pon_eth_gem *gem)
{
	GSW_PCE_ruleDelete_t del = { 0 };

	if (!gem->pce_active)
		return;

	del.region = GSW_PCE_RULE_CTP;
	del.logicalportid = gem->pce_block.info.portid;
	del.subifidgroup = gem->pce_block.info.subif;
	del.nIndex = gem->pce_index;
	if (dp_pce_rule_del(&gem->pce_block, &del) != DP_SUCCESS) {
		netdev_warn(gem->ndev, "failed to remove multicast learning rule on CTP %u\n",
			    gem->gem_idx);
		return;
	}
	gem->pce_active = false;
}

static void pon_gem_pce_sync(struct pon_eth_gem *gem)
{
	struct dp_pce_blk_info block = { 0 };
	GSW_PCE_rule_t *rule;
	int idx;

	/* ME 281 can arrive after creation. Use the provisioned direction,
	 * not the temporary RX-only state while a T-CONT awaits its grant.
	 */
	if (!mcast_no_learn || !gem->subif_registered || !gem->fw_configured ||
	    !gem->gem_id || !gem->gem_idx || gem->traffic_type ||
	    gem->dir != 2 || gem->tcont) {
		pon_gem_pce_remove(gem);
		return;
	}
	if (gem->pce_active)
		return;

	rule = kzalloc(sizeof(*rule), GFP_KERNEL);
	if (!rule)
		return;

	/* PON VAP is the GEM index, not the GEM ID or the VLAN bridge port. */
	block.region = GSW_PCE_RULE_CTP;
	block.info.portid = gem->subif.port_id;
	block.info.subif = gem->gem_idx;
	block.info.subblk_size = 1;
	strscpy(block.info.subblk_name, "pon_mc_nolearn", sizeof(block.info.subblk_name));
	rule->region = block.region;
	rule->logicalportid = block.info.portid;
	rule->subifidgroup = block.info.subif;
	rule->pattern.bEnable = 1;
	rule->pattern.eDstIP_Select = GSW_PCE_IP_V4;
	rule->pattern.nDstIP.nIPv4 = 0xe0000000;
	/* One don't-care bit per nibble, starting at the LSB: 224/4. */
	rule->pattern.nDstIP_Mask = 0xff7f;
	rule->pattern.bProtocolEnable = 1;
	rule->pattern.nProtocol = IPPROTO_UDP;
	rule->action.eLearningAction = GSW_PCE_ACTION_LEARNING_FORCE_NOT;

	idx = dp_pce_rule_add(&block, rule);
	if (idx < 0) {
		kfree(rule);
		netdev_warn(gem->ndev, "no multicast learning guard on CTP %u: %d\n",
			    gem->gem_idx, idx);
		return;
	}
	/* The sub-block relative index can be zero. Keep DPM's block ID. */
	gem->pce_block = block;
	gem->pce_index = idx;
	gem->pce_active = true;

	/* A successful allocation alone does not confirm the programmed match. */
	memset(rule, 0, sizeof(*rule));
	rule->region = block.region;
	rule->logicalportid = block.info.portid;
	rule->subifidgroup = block.info.subif;
	rule->pattern.nIndex = idx;
	if (dp_pce_rule_get(&gem->pce_block, rule) != DP_SUCCESS ||
	    !rule->pattern.bEnable || !rule->pattern.bProtocolEnable ||
	    rule->pattern.nProtocol != IPPROTO_UDP || rule->pattern.nProtocolMask ||
	    rule->pattern.eDstIP_Select != GSW_PCE_IP_V4 ||
	    rule->pattern.nDstIP.nIPv4 != 0xe0000000 ||
	    (rule->pattern.nDstIP_Mask & 0xff) != 0x7f ||
	    rule->action.eLearningAction != GSW_PCE_ACTION_LEARNING_FORCE_NOT) {
		netdev_warn(gem->ndev, "multicast learning rule readback failed on CTP %u\n",
			    gem->gem_idx);
		pon_gem_pce_remove(gem);
	}
	kfree(rule);
}

static int pon_mcast_no_learn_set(const char *val, const struct kernel_param *kp)
{
	struct pon_eth_gem *gem;
	bool next;
	int ret;

	if (!val) {
		next = true;
	} else {
		ret = kstrtobool(val, &next);
		if (ret)
			return ret;
	}

	/* Early boot cmdline parsing runs before pon_eth_probe(); GEMs created
	 * later pick up mcast_no_learn in pon_gem_newlink() / changelink().
	 */
	if (!READ_ONCE(g_pon_eth)) {
		WRITE_ONCE(mcast_no_learn, next);
		return 0;
	}

	rtnl_lock();
	WRITE_ONCE(mcast_no_learn, next);
	if (g_pon_eth) {
		list_for_each_entry(gem, &g_pon_eth->gem_list, list)
			pon_gem_pce_sync(gem);
	}
	rtnl_unlock();
	return 0;
}

static const struct kernel_param_ops pon_mcast_no_learn_ops = {
	.set = pon_mcast_no_learn_set,
	.get = param_get_bool,
};

module_param_cb(mcast_no_learn, &pon_mcast_no_learn_ops, &mcast_no_learn, 0644);
MODULE_PARM_DESC(mcast_no_learn, "Skip IPv4 multicast UDP source learning on RX-only GEMs");

static void pon_gem_uninit(struct net_device *ndev)
{
	struct pon_eth_gem *gem = netdev_priv(ndev);

	if (gem->subif_registered) {
		pon_gem_pce_remove(gem);
		dp_register_subif_ext(0, pon_eth_owner(), ndev, ndev->name,
				      &gem->subif, NULL, DP_F_DEREGISTER);
		gem->subif_registered = false;
	}
}

static int pon_gem_change_mtu(struct net_device *ndev, int new_mtu)
{
	struct pon_eth_gem *gem = netdev_priv(ndev);
	int ret;

	if (ndev->mtu == new_mtu)
		return 0;

	if (gem->subif_registered) {
		ret = dp_set_mtu_size(ndev, (u32)new_mtu);
		if (ret != DP_SUCCESS) {
			netdev_err(ndev, "%s new_mtu = %d failed (dp_set_mtu_size=%d)\n",
				   __func__, new_mtu, ret);
			return -EINVAL;
		}
	}

	WRITE_ONCE(ndev->mtu, new_mtu);
	return 0;
}

extern int prx300_eth_setup_tc(struct net_device *dev, enum tc_setup_type type,
			       void *type_data);

static const struct net_device_ops pon_gem_ops = {
	.ndo_open		= pon_eth_open,
	.ndo_stop		= pon_eth_stop,
	.ndo_uninit		= pon_gem_uninit,
	.ndo_start_xmit		= pon_gem_start_xmit,
	.ndo_set_mac_address	= eth_mac_addr,
	.ndo_change_mtu		= pon_gem_change_mtu,
	.ndo_setup_tc		= prx300_eth_setup_tc,
};

enum {
	IFLA_PON_GEM_UNSPEC,
	IFLA_PON_GEM_IDX,
	IFLA_PON_GEM_ID,
	IFLA_PON_GEM_TCONT,
	IFLA_PON_GEM_DIR,
	IFLA_PON_GEM_ENC,
	IFLA_PON_GEM_TRAFFIC_TYPE,
	IFLA_PON_GEM_MAX_SIZE,
	IFLA_PON_GEM_MC,
	__IFLA_PON_GEM_MAX,
};
#define IFLA_PON_GEM_MAX (__IFLA_PON_GEM_MAX - 1)

static const struct nla_policy pon_gem_policy[IFLA_PON_GEM_MAX + 1] = {
	[IFLA_PON_GEM_IDX]          = { .type = NLA_U8 },
	[IFLA_PON_GEM_ID]           = { .type = NLA_U16 },
	[IFLA_PON_GEM_TCONT]        = { .type = NLA_U32 },
	[IFLA_PON_GEM_DIR]          = { .type = NLA_U8 },
	[IFLA_PON_GEM_ENC]          = { .type = NLA_U8 },
	[IFLA_PON_GEM_TRAFFIC_TYPE] = { .type = NLA_U8 },
	[IFLA_PON_GEM_MAX_SIZE]     = { .type = NLA_U16 },
	[IFLA_PON_GEM_MC]           = { .type = NLA_U8 },
};

static struct pon_eth_tcont *pon_tcont_find_by_ifindex(struct pon_eth_priv *master,
						       u32 ifindex)
{
	struct pon_eth_tcont *tc;

	if (!master || !ifindex)
		return NULL;
	list_for_each_entry(tc, &master->tcont_list, list) {
		if (tc->ndev && tc->ndev->ifindex == (int)ifindex)
			return tc;
	}
	return NULL;
}

static int pon_tcont_fw_link(struct pon_eth_tcont *tc)
{
	u32 req, rep[2] = { 0 };
	int ret;

	if (!tc || !tc->alloc_id || !tc->tcont_idx)
		return 0;

	/* 0x2063 READ: byte0=qos_idx (tcont_idx), bit23=1 (link), bits13:0=alloc_id */
	req = ((u32)(tc->tcont_idx & 0xff) << 24) | BIT(23) | (tc->alloc_id & 0x3fff);
	ret = pon_mbox_send(PONFW_ALLOC_ID_LINK_CMD_ID, PON_MBOX_D_READ,
			    &req, sizeof(req), rep, sizeof(rep));
	if (ret < 0) {
		netdev_err(tc->ndev, "0x2063 link qos_idx=%u alloc_id=%u failed: %d\n",
			   tc->tcont_idx, tc->alloc_id, ret);
		return ret;
	}
	if (ret != sizeof(rep)) {
		netdev_err(tc->ndev, "0x2063 link qos_idx=%u alloc_id=%u short reply: %d\n",
			   tc->tcont_idx, tc->alloc_id, ret);
		return -EIO;
	}

	tc->alloc_idx = rep[1] & 0xff;
	if (rep[0] & BIT(22)) { /* byte 1 bit 6 (0x40) = linked */
		tc->alloc_link_ref = rep[1];
		netdev_info(tc->ndev, "T-CONT linked: qos_idx=%u alloc_id=%u alloc_idx=%u ref=0x%08x\n",
			    tc->tcont_idx, tc->alloc_id, tc->alloc_idx, tc->alloc_link_ref);
		return 0;
	}

	netdev_info(tc->ndev, "T-CONT link pending PLOAM: qos_idx=%u alloc_id=%u (rep=%08x %08x)\n",
		    tc->tcont_idx, tc->alloc_id, rep[0], rep[1]);
	return -EAGAIN;
}

static int pon_gem_fw_add(struct pon_eth_gem *gem)
{
	u32 msg[3] = { 0 };
	u32 w0 = 0, w1 = 0, w2 = 0;
	u8 dir = gem->dir ? gem->dir : 3;
	u16 max_sz = gem->max_size ? gem->max_size : 4095;
	bool had_ref;
	int ret;

	/* Only push non-OMCI data GEM ports to PON FW 0x2060 */
	if (gem->traffic_type == 1 || gem->gem_id == 0)
		return 0;

	had_ref = (gem->tcont && gem->tcont->alloc_link_ref != 0);
	if (gem->tcont) {
		if (!gem->tcont->alloc_link_ref)
			pon_tcont_fw_link(gem->tcont);
		if (gem->tcont->alloc_link_ref) {
			w1 |= ((u32)(gem->tcont->alloc_id & 0x3fff) << 16);
			w2 = gem->tcont->alloc_link_ref;
		} else {
			/* DS-only until ALLOC_ID_LINK completes over PLOAM */
			dir = 2;
		}
	} else {
		dir = 2;
	}

	w0 |= ((u32)gem->gem_id << 16);
	w0 |= ((u32)(gem->traffic_type & 0x3) << 14);
	w0 |= ((u32)(gem->enc & 0x3) << 12);
	w0 |= ((u32)(dir & 0x3) << 10);
	if (gem->gem_idx) {
		w0 |= BIT(8);
		w0 |= (u32)gem->gem_idx;
	}

	w1 |= (u32)(max_sz & 0x3fff);

	msg[0] = w0;
	msg[1] = w1;
	msg[2] = w2;

	ret = pon_mbox_send(PONFW_GEM_PORT_CMD_ID, PON_MBOX_D_WRITE,
			    msg, sizeof(msg), NULL, 0);
	if (ret < 0 && had_ref) {
		netdev_info(gem->ndev,
			    "0x2060 failed with cached alloc_link_ref=0x%08x (%d), refreshing T-CONT %u link\n",
			    w2, ret, gem->tcont->alloc_id);
		gem->tcont->alloc_link_ref = 0;
		pon_tcont_fw_link(gem->tcont);
		if (gem->tcont->alloc_link_ref) {
			w2 = gem->tcont->alloc_link_ref;
			msg[2] = w2;
			ret = pon_mbox_send(PONFW_GEM_PORT_CMD_ID, PON_MBOX_D_WRITE,
					    msg, sizeof(msg), NULL, 0);
		}
	}
	if (ret < 0)
		netdev_err(gem->ndev, "0x2060 GEM add failed (gem_id=%u idx=%u dir=%u enc=%u alloc=%u ref=0x%08x): %d\n",
			   gem->gem_id, gem->gem_idx, dir, gem->enc,
			   gem->tcont ? gem->tcont->alloc_id : 0, w2, ret);
	else
		netdev_info(gem->ndev, "Mapped GEM id=%u idx=%u dir=%u enc=%u alloc=%u ref=0x%08x\n",
			    gem->gem_id, gem->gem_idx, dir, gem->enc,
			    gem->tcont ? gem->tcont->alloc_id : 0, w2);
	return ret;
}

static void pon_gem_fw_del(struct pon_eth_gem *gem)
{
	u32 msg;

	if (!gem->fw_configured)
		return;
	msg = gem->gem_id & 0xffff;
	pon_mbox_send(PONFW_GEM_PORT_REMOVE_CMD_ID, PON_MBOX_D_WRITE,
		      &msg, sizeof(msg), NULL, 0);
	gem->fw_configured = false;
}

static void pon_gem_setup(struct net_device *ndev)
{
	ether_setup(ndev);
	ndev->netdev_ops = &pon_gem_ops;
	ndev->features |= NETIF_F_HW_TC;
	ndev->hw_features |= NETIF_F_HW_TC;
	ndev->min_mtu = ETH_MIN_MTU;
	ndev->max_mtu = 4095;
	eth_hw_addr_random(ndev);
}

static int pon_gem_newlink(struct net_device *ndev,
			   struct rtnl_newlink_params *params,
			   struct netlink_ext_ack *extack)
{
	struct pon_eth_gem *gem = netdev_priv(ndev);
	struct pon_eth_priv *master = g_pon_eth;
	struct nlattr **data = params->data;
	struct dp_subif_data sdata = { 0 };
	int ret;

	if (!master || master->dp_port_id < 0)
		return -ENODEV;

	gem->ndev = ndev;
	gem->master = master;
	gem->gem_idx = (data && data[IFLA_PON_GEM_IDX]) ?
		       nla_get_u8(data[IFLA_PON_GEM_IDX]) : 0;
	gem->gem_id = (data && data[IFLA_PON_GEM_ID]) ?
		      nla_get_u16(data[IFLA_PON_GEM_ID]) : gem->gem_idx;
	gem->dir = (data && data[IFLA_PON_GEM_DIR]) ?
		   nla_get_u8(data[IFLA_PON_GEM_DIR]) : 3;
	gem->enc = (data && data[IFLA_PON_GEM_ENC]) ?
		   nla_get_u8(data[IFLA_PON_GEM_ENC]) : 0;
	gem->traffic_type = (data && data[IFLA_PON_GEM_TRAFFIC_TYPE]) ?
			    nla_get_u8(data[IFLA_PON_GEM_TRAFFIC_TYPE]) :
			    (gem->gem_idx == 0 ? 1 : 0);
	gem->max_size = (data && data[IFLA_PON_GEM_MAX_SIZE]) ?
			nla_get_u16(data[IFLA_PON_GEM_MAX_SIZE]) : 4095;
	gem->mc = (data && data[IFLA_PON_GEM_MC]) ?
		  nla_get_u8(data[IFLA_PON_GEM_MC]) : 0;
	if (data && data[IFLA_PON_GEM_TCONT]) {
		gem->tcont = pon_tcont_find_by_ifindex(
			master, nla_get_u32(data[IFLA_PON_GEM_TCONT]));
	}

	if (master->gem_by_idx[gem->gem_idx])
		return -EEXIST;

	ret = register_netdevice(ndev);
	if (ret)
		return ret;

	gem->subif.port_id = master->dp_port_id;
	gem->subif.subif = gem->gem_idx;
	sdata.deq_port_idx = gem->tcont ? (s8)gem->tcont->tcont_idx : 0;
	if (gem->traffic_type == 1) {
		sdata.flag_ops |= DP_SUBIF_SWDEV;
		sdata.swdev_en_flag = 0;
	} else if (gem->mc || (gem->dir == 2 && !gem->tcont)) {
		/* Downstream-only multicast GEM (omcid creates it with dir=2,
		 * tcont=NULL before ME 281 marks is_mc=1) is hardware-bridged
		 * directly in GSWIP (CTP ingress ExtVLAN -> BP -> LAN BP
		 * egress ExtVLAN). Exclude CPU port 0 from its bridge port map
		 * so high-rate multicast streams never punt to CPU 0 or get
		 * duplicated by the Linux software bridge.
		 */
		sdata.flag_ops |= DP_SUBIF_BP_CPU_DISABLE;
	}
	ret = dp_register_subif_ext(0, pon_eth_owner(), ndev, ndev->name,
				    &gem->subif, &sdata, 0);
	if (ret != DP_SUCCESS) {
		netdev_err(ndev, "dp_register_subif_ext failed: %d\n", ret);
		unregister_netdevice(ndev);
		return -EIO;
	}

	netdev_info(ndev, "Registered GEM subif=%u gem_id=%u deq_port_idx=%d q_id=%d\n",
		    gem->gem_idx, gem->gem_id, sdata.deq_port_idx, sdata.q_id);

	if (pon_gem_fw_add(gem) >= 0 && gem->gem_id != 0 && gem->traffic_type == 0)
		gem->fw_configured = true;

	gem->subif_registered = true;
	pon_gem_pce_sync(gem);
	master->gem_by_idx[gem->gem_idx] = gem;
	list_add_tail(&gem->list, &master->gem_list);
	return 0;
}

static void pon_gem_dellink(struct net_device *ndev, struct list_head *head)
{
	struct pon_eth_gem *gem = netdev_priv(ndev);
	struct pon_eth_priv *master = gem->master;

	pon_gem_fw_del(gem);
	if (master && master->gem_by_idx[gem->gem_idx] == gem) {
		master->gem_by_idx[gem->gem_idx] = NULL;
		list_del(&gem->list);
	}
	unregister_netdevice_queue(ndev, head);
}

static int pon_gem_changelink(struct net_device *ndev,
			      struct nlattr *tb[], struct nlattr *data[],
			      struct netlink_ext_ack *extack)
{
	struct pon_eth_gem *gem = netdev_priv(ndev);
	u8 old_dir = gem->dir, old_enc = gem->enc;
	bool changed = false;

	if (!data)
		return 0;

	if (data[IFLA_PON_GEM_ENC]) {
		u8 enc = nla_get_u8(data[IFLA_PON_GEM_ENC]) & 0x3;
		if (gem->enc != enc) {
			gem->enc = enc;
			changed = true;
		}
	}
	if (data[IFLA_PON_GEM_DIR]) {
		u8 dir = nla_get_u8(data[IFLA_PON_GEM_DIR]) & 0x3;
		if (dir && gem->dir != dir) {
			gem->dir = dir;
			changed = true;
		}
	}

	if (changed && gem->gem_id != 0 && gem->traffic_type == 0) {
		int ret = pon_gem_fw_add(gem);

		if (ret < 0) {
			/* Do not suppress a retry or change the guard on failure. */
			gem->dir = old_dir;
			gem->enc = old_enc;
			return ret;
		}
		gem->fw_configured = true;
		pon_gem_pce_sync(gem);
	}
	return 0;
}

static struct rtnl_link_ops pon_gem_link_ops = {
	.kind		= "gem",
	.priv_size	= sizeof(struct pon_eth_gem),
	.setup		= pon_gem_setup,
	.newlink	= pon_gem_newlink,
	.changelink	= pon_gem_changelink,
	.dellink	= pon_gem_dellink,
	.policy		= pon_gem_policy,
	.maxtype	= IFLA_PON_GEM_MAX,
};

/* ---- TCONT netdevice (RTNL link type "tcont") ---- */

enum {
	IFLA_PON_TCONT_UNSPEC,
	IFLA_PON_TCONT_IDX,
	IFLA_PON_TCONT_ID,
	__IFLA_PON_TCONT_MAX,
};
#define IFLA_PON_TCONT_MAX (__IFLA_PON_TCONT_MAX - 1)

static const struct nla_policy pon_tcont_policy[IFLA_PON_TCONT_MAX + 1] = {
	[IFLA_PON_TCONT_IDX] = { .type = NLA_U16 },
	[IFLA_PON_TCONT_ID]  = { .type = NLA_U16 },
};

static const struct net_device_ops pon_tcont_ops = {
	.ndo_open	= pon_eth_open,
	.ndo_stop	= pon_eth_stop,
	.ndo_start_xmit	= pon_eth_start_xmit,
};

static void pon_tcont_setup(struct net_device *ndev)
{
	ether_setup(ndev);
	ndev->netdev_ops = &pon_tcont_ops;
	eth_hw_addr_random(ndev);
}

static int pon_tcont_newlink(struct net_device *ndev,
			     struct rtnl_newlink_params *params,
			     struct netlink_ext_ack *extack)
{
	struct pon_eth_tcont *tc = netdev_priv(ndev);
	struct nlattr **data = params->data;
	int ret;

	if (!g_pon_eth)
		return -ENODEV;

	tc->ndev = ndev;
	tc->master = g_pon_eth;
	tc->tcont_idx = (data && data[IFLA_PON_TCONT_IDX]) ?
			nla_get_u16(data[IFLA_PON_TCONT_IDX]) : 0;
	tc->alloc_id = (data && data[IFLA_PON_TCONT_ID]) ?
		       nla_get_u16(data[IFLA_PON_TCONT_ID]) : 0;

	ret = register_netdevice(ndev);
	if (ret)
		return ret;

	list_add_tail(&tc->list, &g_pon_eth->tcont_list);
	pon_tcont_fw_link(tc);
	return 0;
}

static void pon_tcont_dellink(struct net_device *ndev, struct list_head *head)
{
	struct pon_eth_tcont *tc = netdev_priv(ndev);

	if (tc->alloc_link_ref) {
		u32 msg[2] = {
			tc->alloc_id & 0x3fff,
			tc->alloc_link_ref,
		};

		pon_mbox_send(PONFW_ALLOC_ID_UNLINK_CMD_ID, PON_MBOX_D_WRITE,
			      msg, sizeof(msg), NULL, 0);
		tc->alloc_link_ref = 0;
	}
	list_del(&tc->list);
	unregister_netdevice_queue(ndev, head);
}

static struct rtnl_link_ops pon_tcont_link_ops = {
	.kind		= "tcont",
	.priv_size	= sizeof(struct pon_eth_tcont),
	.setup		= pon_tcont_setup,
	.newlink	= pon_tcont_newlink,
	.dellink	= pon_tcont_dellink,
	.policy		= pon_tcont_policy,
	.maxtype	= IFLA_PON_TCONT_MAX,
};

static void pon_eth_fw_reset_work(struct work_struct *work)
{
	struct pon_eth_priv *priv = container_of(work, struct pon_eth_priv,
						 fw_reset_work);
	struct pon_eth_tcont *tc;
	struct pon_eth_gem *gem;

	rtnl_lock();
	if (!netif_carrier_ok(priv->ndev)) {
		list_for_each_entry(tc, &priv->tcont_list, list)
			tc->alloc_link_ref = 0;
		list_for_each_entry(gem, &priv->gem_list, list)
			gem->fw_configured = false;
	}
	rtnl_unlock();
}

static void pon_eth_ploam_cb(u32 state)
{
	if (!g_pon_eth || !g_pon_eth->ndev)
		return;
	if (state == 5 || state == 50 || state == 51 || state == 52) {
		netif_carrier_on(g_pon_eth->ndev);
	} else {
		netif_carrier_off(g_pon_eth->ndev);
		schedule_work(&g_pon_eth->fw_reset_work);
	}
}

static void pon_eth_alloc_link_cb(const void *msg, size_t len)
{
	const u8 *b = msg;
	struct pon_eth_tcont *tc;
	struct pon_eth_gem *gem;
	u16 alloc_id;

	if (!g_pon_eth || !msg || len < 8)
		return;

	alloc_id = ((u16)(b[2] & 0x3f) << 8) | b[3];

	rtnl_lock();
	list_for_each_entry(tc, &g_pon_eth->tcont_list, list) {
		if (tc->alloc_id != alloc_id)
			continue;
		if (!tc->alloc_link_ref)
			pon_tcont_fw_link(tc);
		if (tc->alloc_link_ref) {
			list_for_each_entry(gem, &g_pon_eth->gem_list, list) {
				if (gem->tcont != tc)
					continue;
				if (pon_gem_fw_add(gem) >= 0 &&
				    gem->gem_id != 0 && gem->traffic_type == 0)
					gem->fw_configured = true;
			}
		}
	}
	rtnl_unlock();
}

static void pon_eth_alloc_unlink_cb(const void *msg, size_t len, u8 seq)
{
	const u8 *b = msg;
	struct pon_eth_tcont *tc;
	u16 alloc_id;
	u32 ref;

	if (g_pon_eth && msg && len >= 8) {
		alloc_id = ((u16)(b[2] & 0x3f) << 8) | b[3];
		ref = ((u32)b[4] << 24) | ((u32)b[5] << 16) |
		      ((u32)b[6] << 8) | b[7];

		rtnl_lock();
		list_for_each_entry(tc, &g_pon_eth->tcont_list, list) {
			if (tc->alloc_id == alloc_id &&
			    (!tc->alloc_link_ref || tc->alloc_link_ref == ref))
				tc->alloc_link_ref = 0;
		}
		rtnl_unlock();
	}

	pon_mbox_send_ack(PONFW_ALLOC_ID_UNLINK_CMD_ID, PON_MBOX_D_WRITE, seq);
}

static int pon_eth_register_dp_port(struct pon_eth_priv *priv)
{
	struct dp_port_data port_data = { 0 };
	struct dp_dev_data dev_data = { 0 };
	dp_cb_t cb = { 0 };
	int port_id, ret;

	port_data.flag_ops = DP_F_DATA_RESV_Q | DP_F_DATA_RESV_SCH;
	if (!priv->with_tx_fcs)
		port_data.flag_ops |= DP_F_DATA_FCS_DISABLE;
	port_data.num_resv_q = 64;
	port_data.num_resv_sched = 64;

	port_id = dp_alloc_port_ext(0, pon_eth_owner(), NULL, priv->dev_port,
				    priv->dev_port, NULL, &port_data,
				    DP_F_GPON);
	if (port_id < 0) {
		dev_err(priv->dev, "dp_alloc_port_ext(DP_F_GPON) failed: %d\n",
			port_id);
		return -ENODEV;
	}

	cb.rx_fn = pon_eth_dp_rx;
	ret = dp_register_dev_ext(0, pon_eth_owner(), port_id, &cb, &dev_data, 0);
	if (ret != DP_SUCCESS) {
		dev_err(priv->dev, "dp_register_dev_ext(port %d) failed: %d\n",
			port_id, ret);
		dp_alloc_port_ext(0, pon_eth_owner(), NULL, priv->dev_port,
				  port_id, NULL, NULL, DP_F_DEREGISTER);
		return -ENODEV;
	}

	priv->dp_port_id = port_id;
	dev_info(priv->dev, "Registered PON WAN DPM port %d (dev_port=%u, rx_fcs=%u)\n",
		 port_id, priv->dev_port, priv->with_rx_fcs);
	return 0;
}

static int pon_eth_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct net_device *ndev;
	struct pon_eth_priv *priv;
	u8 dp_flags;
	int ret;

	if (!cqm_is_ready() || !dp_alloc_port_ext_fn)
		return -EPROBE_DEFER;

	ndev = alloc_netdev_mqs(sizeof(*priv), "pon%d", NET_NAME_UNKNOWN,
				ether_setup, 8, 8);
	if (!ndev)
		return -ENOMEM;

	SET_NETDEV_DEV(ndev, dev);
	ndev->netdev_ops = &pon_eth_master_ops;
	ndev->priv_flags |= IFF_LIVE_ADDR_CHANGE;
	eth_hw_addr_random(ndev);

	priv = netdev_priv(ndev);
	priv->dev = dev;
	priv->ndev = ndev;
	priv->dp_port_id = -1;
	INIT_LIST_HEAD(&priv->gem_list);
	INIT_LIST_HEAD(&priv->tcont_list);
	INIT_WORK(&priv->fw_reset_work, pon_eth_fw_reset_work);

	of_property_read_u32(dev->of_node, "reg", &priv->dev_port);
	priv->with_rx_fcs = of_property_read_bool(dev->of_node, "intel,with-rx-fcs");
	priv->with_tx_fcs = of_property_read_bool(dev->of_node, "intel,with-tx-fcs");
	dp_flags = priv->with_rx_fcs ? 1 : 0;
	pon_mbox_save_pon_dp_flags(&dp_flags);

	platform_set_drvdata(pdev, priv);

	ret = pon_eth_register_dp_port(priv);
	if (ret) {
		free_netdev(ndev);
		return ret;
	}

	ret = register_netdev(ndev);
	if (ret) {
		dp_register_dev_ext(0, pon_eth_owner(), priv->dp_port_id, NULL, NULL,
				    DP_F_DEREGISTER);
		dp_alloc_port_ext(0, pon_eth_owner(), NULL, priv->dev_port,
				  priv->dp_port_id, NULL, NULL, DP_F_DEREGISTER);
		free_netdev(ndev);
		return ret;
	}

	netif_carrier_off(ndev);
	rtnl_lock();
	WRITE_ONCE(g_pon_eth, priv);
	rtnl_unlock();
	pon_mbox_ploam_state_callback_func_register(pon_eth_ploam_cb);
	pon_mbox_alloc_id_link_callback_register(pon_eth_alloc_link_cb);
	pon_mbox_alloc_id_unlink_callback_register(pon_eth_alloc_unlink_cb);
	dev_info(dev, "PRX300 PON Ethernet master %s ready (DPM port %d)\n",
		 ndev->name, priv->dp_port_id);
	return 0;
}

static void pon_eth_remove(struct platform_device *pdev)
{
	struct pon_eth_priv *priv = platform_get_drvdata(pdev);

	pon_mbox_alloc_id_unlink_callback_register(NULL);
	pon_mbox_alloc_id_link_callback_register(NULL);
	pon_mbox_ploam_state_callback_func_register(NULL);
	cancel_work_sync(&priv->fw_reset_work);
	rtnl_lock();
	WRITE_ONCE(g_pon_eth, NULL);
	rtnl_unlock();
	unregister_netdev(priv->ndev);
	if (priv->dp_port_id >= 0) {
		dp_register_dev_ext(0, pon_eth_owner(), priv->dp_port_id, NULL, NULL,
				    DP_F_DEREGISTER);
		dp_alloc_port_ext(0, pon_eth_owner(), NULL, priv->dev_port,
				  priv->dp_port_id, NULL, NULL, DP_F_DEREGISTER);
	}
	free_netdev(priv->ndev);
}

static const struct of_device_id pon_eth_of_match[] = {
	{ .compatible = "intel,prx300-pon" },
	{ }
};
MODULE_DEVICE_TABLE(of, pon_eth_of_match);

static struct platform_driver pon_eth_driver = {
	.probe	= pon_eth_probe,
	.remove	= pon_eth_remove,
	.driver	= {
		.name		= DRV_NAME,
		.of_match_table	= pon_eth_of_match,
	},
};

static int __init pon_eth_init(void)
{
	int ret;

	ret = rtnl_link_register(&pon_gem_link_ops);
	if (ret)
		return ret;
	ret = rtnl_link_register(&pon_tcont_link_ops);
	if (ret) {
		rtnl_link_unregister(&pon_gem_link_ops);
		return ret;
	}
	ret = platform_driver_register(&pon_eth_driver);
	if (ret) {
		rtnl_link_unregister(&pon_tcont_link_ops);
		rtnl_link_unregister(&pon_gem_link_ops);
	}
	return ret;
}

static void __exit pon_eth_exit(void)
{
	platform_driver_unregister(&pon_eth_driver);
	rtnl_link_unregister(&pon_tcont_link_ops);
	rtnl_link_unregister(&pon_gem_link_ops);
}

late_initcall(pon_eth_init);
module_exit(pon_eth_exit);

MODULE_DESCRIPTION("MaxLinear PRX300 PON Ethernet Data Plane Driver");
MODULE_LICENSE("GPL");
