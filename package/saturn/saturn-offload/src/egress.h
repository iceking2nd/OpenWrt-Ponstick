/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef SATURN_TEST_EGRESS_H
#define SATURN_TEST_EGRESS_H

/* Scope the CPU transmit experiment to the existing DNS test. The v8
 * driver has removed the VLAN on ponwan. On eth0 Linux holds it as metadata.
 * Never mutate a shared packet tap skb or send an unverified translation.
 */
#include <linux/if_vlan.h>
#include <linux/unaligned.h>

static unsigned int cpu_dirs = 3;
module_param(cpu_dirs, uint, 0400);
MODULE_PARM_DESC(cpu_dirs, "CPU egress direction mask: 1 upstream, 2 downstream, 3 both");
static bool cpu_egress;
module_param(cpu_egress, bool, 0400);
MODULE_PARM_DESC(cpu_egress, "Test only: use CPU0 TX after hardware NAT");
static struct saturn_hl_hop tx_hop[2];
static atomic_t matched[2], delivered[2], invalid[2], tx_error[2];

static struct sk_buff_head pending_tx;
static void egress_worker(struct work_struct *work);
static DECLARE_WORK(egress_work, egress_worker);

static void submit_edited(struct sk_buff *tx)
{
	struct nf_conn *ct = rcu_dereference(selected);
	const struct nf_conntrack_tuple *t;
	struct net_device *out;
	struct ethhdr *eth;
	const u8 *buf = tx->data, *ip = buf + 8;
	unsigned int d = tx->cb[0], len, offset;
	int rc;

	if (!ct || READ_ONCE(last_error) || time_after_eq(jiffies, READ_ONCE(until)) ||
	    nf_ct_is_dying(ct) || nf_ct_is_expired(ct))
		goto drop;
	t = nf_ct_tuple(ct, d ? IP_CT_DIR_ORIGINAL : IP_CT_DIR_REPLY);
	len = get_unaligned_be16(ip + 2);
	if (len < 28 || len + 8 != tx->len || get_unaligned_be16(buf + 4) != len + 2 ||
	    !ip[8] || (get_unaligned_be16(ip + 6) & (IP_MF | IP_OFFSET)) ||
	    get_unaligned_be16(ip + 24) != len - 20 || ip_compute_csum(ip, 20) ||
	    (get_unaligned_be16(ip + 26) &&
	     csum_tcpudp_magic(t->dst.u3.ip, t->src.u3.ip, len - 20, IPPROTO_UDP,
			       csum_partial(ip + 20, len - 20, 0)))) {
		atomic_inc(&invalid[d]);
		goto drop;
	}
	out = dev_get_by_name_rcu(&init_net, d ? "eth0" : "ponwan");
	if (!out || !netif_running(out) || !netif_carrier_ok(out))
		goto error;
	offset = d ? 8 : 0;
	skb_pull(tx, offset);
	eth = skb_push(tx, ETH_HLEN);
	skb_reset_mac_header(tx);
	tx->dev = out;
	ether_addr_copy(eth->h_dest, tx_hop[d].dst);
	ether_addr_copy(eth->h_source, tx_hop[d].src);
	eth->h_proto = htons(d ? ETH_P_IP : ETH_P_PPP_SES);
	tx->protocol = eth->h_proto;
	skb_set_network_header(tx, ETH_HLEN);
	/* dev_queue_xmit consumes tx. net_xmit_eval can evaluate its
	 * argument twice, so only pass the saved status to that macro.
	 */
	rc = dev_queue_xmit(tx);
	if (net_xmit_eval(rc))
		atomic_inc(&tx_error[d]);
	else
		atomic_inc(&delivered[d]);
	return;
error:
	atomic_inc(&tx_error[d]);
drop:
	kfree_skb(tx);
}

static void egress_worker(struct work_struct *work)
{
	struct sk_buff *tx;

	while ((tx = skb_dequeue(&pending_tx))) {
		rcu_read_lock();
		submit_edited(tx);
		rcu_read_unlock();
	}
}

static void egress_stop(void)
{
	/* Call after unpublishing selected and waiting for RX readers. */
	cancel_work_sync(&egress_work);
	skb_queue_purge(&pending_tx);
}

static int edited_frame(struct sk_buff *skb, struct net_device *dev,
			struct packet_type *pt, struct net_device *orig)
{
	struct nf_conn *ct = rcu_dereference(selected);
	const struct nf_conntrack_tuple *t;
	struct sk_buff *tx;
	struct ethhdr *eth;
	const u8 *ip;
	unsigned int d;
	u8 buf[36] __aligned(4);

	if (!ct || READ_ONCE(last_error) || time_after_eq(jiffies, READ_ONCE(until)) ||
	    nf_ct_is_dying(ct) || nf_ct_is_expired(ct) ||
	    skb->pkt_type != PACKET_OTHERHOST || skb->protocol != htons(ETH_P_PPP_SES) ||
	    skb->len < 36 || skb->len > 512)
		goto done;
	if (!strcmp(dev->name, "eth0")) {
		if (!skb_vlan_tag_present(skb) || skb_vlan_tag_get_id(skb) != 111)
			goto done;
		d = 0;
	} else if (!strcmp(dev->name, "ponwan") && !skb_vlan_tag_present(skb)) {
		d = 1;
	} else {
		goto done;
	}
	if (!(cpu_dirs & BIT(d)))
		goto done;
	eth = eth_hdr(skb);
	if (memcmp(eth->h_source, tx_hop[d].src, ETH_ALEN) ||
	    memcmp(eth->h_dest, tx_hop[d].dst, ETH_ALEN) ||
	    skb_copy_bits(skb, 0, buf, sizeof(buf)) ||
	    get_unaligned_be16(buf) != 0x1100 ||
	    get_unaligned_be16(buf + 2) != session_id ||
	    get_unaligned_be16(buf + 6) != 0x21)
		goto done;

	/* Reverse the opposite conntrack tuple to get the post-NAT tuple. */
	t = nf_ct_tuple(ct, d ? IP_CT_DIR_ORIGINAL : IP_CT_DIR_REPLY);
	ip = buf + 8;
	if (ip[0] != 0x45 || ip[9] != IPPROTO_UDP ||
	    get_unaligned_be32(ip + 12) != ntohl(t->dst.u3.ip) ||
	    get_unaligned_be32(ip + 16) != ntohl(t->src.u3.ip) ||
	    get_unaligned_be16(ip + 20) != ntohs(t->dst.u.udp.port) ||
	    get_unaligned_be16(ip + 22) != ntohs(t->src.u.udp.port))
		goto done;
	atomic_inc(&matched[d]);
	/* No nested TX from the receive path. Copy only a matching test packet.
	 * Leave L2 headroom and keep the IP header naturally aligned on MIPS.
	 */
	tx = alloc_skb(NET_SKB_PAD + ETH_HLEN + VLAN_HLEN + 2 + skb->len, GFP_ATOMIC);
	if (!tx)
		goto error;
	skb_reserve(tx, NET_SKB_PAD + ETH_HLEN + VLAN_HLEN + 2);
	tx->cb[0] = d;
	if (skb_copy_bits(skb, 0, skb_put(tx, skb->len), skb->len)) {
		kfree_skb(tx);
		goto error;
	}
	spin_lock_bh(&pending_tx.lock);
	if (skb_queue_len(&pending_tx) >= 8) {
		spin_unlock_bh(&pending_tx.lock);
		kfree_skb(tx);
		goto error;
	}
	__skb_queue_tail(&pending_tx, tx);
	spin_unlock_bh(&pending_tx.lock);
	schedule_work(&egress_work);
	goto done;
error:
	atomic_inc(&tx_error[d]);
done:
	consume_skb(skb);
	return 0;
}

static struct packet_type edited_pt = {
	.type = cpu_to_be16(ETH_P_ALL),
	.ignore_outgoing = true,
	.af_packet_net = &init_net,
	.func = edited_frame,
};
#endif
