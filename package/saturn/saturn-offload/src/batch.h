// SPDX-License-Identifier: GPL-2.0+
/* Saturn v8 conntrack offload. The forwarding hook only takes references. All
 * hardware programming runs in process context under control + pon lock.
 */
static int access_tables(enum op, struct saturn_nat4 *, struct saturn_hl_path *);
static int ppp_device(const struct nf_conn *);
static int withdraw(void);
#include <net/ipv6.h>
#define BATCH_CAPACITY (SATURN_CLS_FIRST / 2 + 1)
static bool armed, dual_stack, resident;
static unsigned long started;
static unsigned int peak, released, tcp_close, idle_out, full, fresh[2];
static struct in6_addr client6;
static DEFINE_SPINLOCK(batch_lock);
static struct saturn_hl_path base_path;
static struct batch_slot {
	struct nf_conn *ct;
	struct saturn_hl_pair hw;
	struct saturn_lan_rule rule;
	struct saturn_cls classifier;
	unsigned int lan, row, family, proto, port;
	int error;
	bool active;
	atomic_t cpu[2];
	u8 age[2];
	unsigned long last_hit, rearm;
	unsigned int hits[2];
} slots[BATCH_CAPACITY];
static unsigned int added, skipped, polls;

static void batch_observe(struct nf_conn *ct, int dir, const struct nf_hook_state *st,
			  struct sk_buff *skb)
{
	const struct nf_conntrack_tuple *t = nf_ct_tuple(ct, 0);
	unsigned int i, free = ARRAY_SIZE(slots);

	if (nf_ct_l3num(ct) != st->pf)
		return;
	if (st->pf == NFPROTO_IPV6) {
		if (!dual_stack || (resident ? (t->src.u3.in6.s6_addr[0] & 0xe0) != 0x20 :
				    !ipv6_addr_equal(&client6, &t->src.u3.in6)) ||
		    ipv6_hdr(skb)->nexthdr != t->dst.protonum)
			return;
	} else if (t->src.u3.ip != htonl(0xc0a80b01) ||
		   ip_hdr(skb)->ihl != 5 || ip_is_fragment(ip_hdr(skb))) {
		return;
	}
	if ((!resident && (ntohs(t->src.u.all) < 48000 || ntohs(t->src.u.all) > 48999)) ||
	    (t->dst.protonum != IPPROTO_UDP && t->dst.protonum != IPPROTO_TCP) ||
	    strcmp(st->in->name, dir ? ppp_name : "eth0") ||
	    strcmp(st->out->name, dir ? "eth0" : ppp_name))
		return;

	spin_lock_bh(&batch_lock);
	if (!armed)
		goto out;
	for (i = 0; i < ARRAY_SIZE(slots); i++) {
		if (!slots[i].ct)
			free = min(free, i);
		if (slots[i].ct == ct) {
			if (slots[i].active)
				atomic_inc(&slots[i].cpu[dir]);
			goto out;
		}
	}
	/* Learn the LAN peer only on an original packet from the bound router.
	 * Do not infer a next hop from a return packet or the source IP alone.
	 */
	if (resident && (dir || !skb_mac_header_was_set(skb) ||
			 !ether_addr_equal(eth_hdr(skb)->h_source, base_path.hop[1].dst)))
		goto out;
	if (free == ARRAY_SIZE(slots)) {
		full++;
		goto out;
	}
	if (nf_ct_is_confirmed(ct) &&
	    (t->dst.protonum == IPPROTO_UDP || (ct->status & IPS_ASSURED))) {
		nf_conntrack_get(&ct->ct_general);
		slots[free].ct = ct;
	}
out:
	spin_unlock_bh(&batch_lock);
}

/* Only modify our nibbles. A second connection may have been installed
 * in the same row since the original snapshot was taken.
 */
static int batch_io(void *ctx, u32 addr, u32 *words, unsigned int n, int write)
{
	struct saturn_hl_pair *hw = ctx;
	u32 merged[2];
	unsigned int i;
	int ret;

	if (!write || addr < 0x6000 || addr >= 0x6040 || n != 2)
		return table_io(NULL, addr, words, n, write);
	ret = table_io(NULL, addr, merged, n, 0);
	if (ret)
		return ret;
	for (i = 0; i < 2; i++) {
		unsigned int idx = hw->dir[i].index, slot = idx % 16;

		if (0x6000 + idx / 16 == addr)
			saturn_hl_age_update(merged, slot,
				(words[slot / 8] >> (4 * (slot % 8))) & 15);
	}
	return table_io(NULL, addr, merged, n, 1);
}

static int batch_del(struct batch_slot *s)
{
	while (s->lan) {
		if (lan_at(&s->rule, s->row, s->lan == 2, true, true))
			return -EIO;
		if (--s->lan == 1)
			drain_lookup();
	}
	if (saturn_cls_remove(&s->classifier, table_io, NULL))
		return -EIO;
	return saturn_pair_restore(&s->hw, batch_io, &s->hw);
}

static int batch_clear(struct saturn_pon *p)
{
	unsigned int i = ARRAY_SIZE(slots);

	while (i) {
		struct batch_slot *s = &slots[--i];

		/* A service update can claim an upstream row while we run. */
		if (s->lan && s->row && p->svc_rules[s->row].valid)
			s->lan = 0;
		if (batch_del(s))
			return -EIO;
	}
	return 0;
}

static void batch_stop(void)
{
	unsigned int i;

	spin_lock_bh(&batch_lock);
	WRITE_ONCE(armed, false);
	spin_unlock_bh(&batch_lock);
	synchronize_net();
	for (i = 0; i < ARRAY_SIZE(slots); i++) {
		if (slots[i].ct)
			nf_ct_put(slots[i].ct);
		slots[i].ct = NULL;
		slots[i].active = false;
	}
}

static int batch_start(void)
{
	struct saturn_hl_key k;
	struct saturn_hl_flow f = { .proto = 17, .ipv6 = dual_stack };
	int ret;

	ret = saturn_hl_make_key(&k, &f);
	saturn_hl_tcp_control_mask(k.mask);
	if (!ret)
		ret = saturn_profile_install(&profile, k.mask, table_io, NULL);
	if (ret)
		return ret;
	ctrl_owned = true;
	writel(3, NE + 0x3e88);
	if (readl(NE + 0x3e88) != 3)
		return -EIO;
	/* ELPB25 and the two ARB banks are shared by the entire batch.
	 * cleanup_tables restores them after the last ingress rule drains.
	 */
	while (pair.ports < 3) {
		unsigned int i = pair.ports;
		u32 value;

		ret = table_io(NULL, SATURN_PAIR_PORT + i, &pair.port_saved[i], 1, 0);
		if (ret)
			return ret;
		value = i ? 13 : pair.port_saved[0] | 0x001c018fU;
		pair.ports++;
		ret = table_io(NULL, SATURN_PAIR_PORT + i, &value, 1, 1);
		if (ret)
			return ret;
	}
	return lpb_prepare();
}

static struct saturn_hl_tuple4 tuple4(const struct nf_conntrack_tuple *t)
{
	return (struct saturn_hl_tuple4) { ntohl(t->src.u3.ip), ntohl(t->dst.u3.ip),
					  ntohs(t->src.u.all), ntohs(t->dst.u.all) };
}

/* Find vacant resources independently. The PON mutex spans the scan
 * and commit. Each hardware transaction checks vacancy again before use.
 */
static int batch_reserve(struct batch_slot *s, struct saturn_hl_path *path,
			 struct saturn_pon *p)
{
	unsigned int i, j;
	int ret;

	for (i = 0; i < SATURN_MAX_SVC_RULES; i++) {
		if (i == 1 || i == 2 || (i && p->svc_rules[i].valid))
			continue;
		ret = lan_at(&s->rule, i, true, false, true);
		if (!ret)
			ret = lan_at(&s->rule, i, false, false, true);
		if (!ret)
			break;
		if (ret != -EBUSY)
			return ret;
	}
	if (i == SATURN_MAX_SVC_RULES)
		return -ENOSPC;
	s->row = i;
	for (i = 0; i < BATCH_CAPACITY; i++) {
		s->classifier.offset = 2 * i;
		for (j = 0; j < 6; j++) {
			ret = saturn_cls_io(&s->classifier, j, table_io, NULL, 0, 1);
			if (ret == -EBUSY)
				break;
			if (ret)
				return ret;
		}
		if (j == 6)
			break;
	}
	if (i == BATCH_CAPACITY)
		return -ENOSPC;
	for (i = 0; i < BATCH_CAPACITY; i++) {
		for (j = 0; j < 2; j++) {
			u32 words[3];
			unsigned int id = 62 - 2 * i + j;

			ret = table_io(NULL, SATURN_PAIR_L3E + id, words, 3, 0);
			if (ret)
				return ret;
			if (memchr_inv(words, 0, sizeof(words)))
				break;
			path->hop[j].if_id = id;
		}
		if (j == 2)
			return 0;
	}
	return -ENOSPC;
}

static int batch_add(struct batch_slot *s, struct saturn_pon *p)
{
	struct saturn_hl_path path = base_path;
	struct saturn_route6 v;
	struct saturn_nat4 flow = {
		.original = tuple4(nf_ct_tuple(s->ct, 0)),
		.reply = tuple4(nf_ct_tuple(s->ct, 1)),
		.sid = session_id, .lan_port = 6, .wan_port = 24,
		.proto = nf_ct_protonum(s->ct), .path = &path,
	};
	int ret;

	if (nf_ct_l3num(s->ct) == NFPROTO_IPV6) {
		const struct nf_conntrack_tuple *t = nf_ct_tuple(s->ct, 0);
		unsigned int j;

		for (j = 0; j < 4; j++) {
			v.src[j] = ntohl(t->src.u3.ip6[3 - j]);
			v.dst[j] = ntohl(t->dst.u3.ip6[3 - j]);
		}
		flow.route6 = &v;
	}
	ret = batch_reserve(s, &path, p);
	if (ret)
		return ret;
	s->family = flow.route6 ? 6 : 4;
	s->proto = flow.proto;
	s->port = flow.original.sport;
	s->classifier.drain = drain_lookup;
	ret = saturn_lan_exact(&s->rule, &flow);
	if (!ret)
		ret = lan_at(&s->rule, s->row, true, false, true);
	if (!ret)
		ret = lan_at(&s->rule, s->row, false, false, true);
	if (!ret)
		ret = saturn_pair_prepare(&s->hw, &flow, batch_io, &s->hw, false);
	if (!ret)
		ret = saturn_cls_install(&s->classifier, &flow, table_io, NULL);
	while (!ret && s->lan < 2) {
		s->lan++;
		ret = lan_at(&s->rule, s->row, s->lan == 2, true, false);
	}
	return ret;
}

/* As in nf_flow_table_core, the software TCP window no longer describes
 * the wire after hardware has forwarded data. Let conntrack resynchronize
 * on the next punted packet without changing its state or timeouts.
 */
static void batch_tcp_resync(struct nf_conn *ct)
{
	unsigned int d;

	spin_lock_bh(&ct->lock);
	if (ct->proto.tcp.state == TCP_CONNTRACK_ESTABLISHED)
		for (d = 0; d < 2; d++) {
			ct->proto.tcp.seen[d].td_maxwin = 0;
			ct->proto.tcp.seen[d].flags &= ~IP_CT_TCP_FLAG_MAXACK_SET;
		}
	spin_unlock_bh(&ct->lock);
}

/* Read fresh activity, not a permanently latched hit. Rearm only this
 * pair and retain the latest observed hit separately for diagnostics.
 */
static int batch_activity(struct batch_slot *s)
{
	u8 age[2];
	unsigned int i;
	bool hit = false;
	int ret;

	ret = saturn_pair_sample(&s->hw, table_io, NULL, age);
	if (ret)
		return ret;
	for (i = 0; i < 2; i++) {
		if (age[i] == 7)
			continue;
		if (age[i] != 14)
			return -ESTALE;
		s->age[i] = 14;
		s->hits[i]++;
		fresh[i]++;
		hit = true;
	}
	if (hit) {
		if (s->proto == IPPROTO_TCP)
			batch_tcp_resync(s->ct);
		s->last_hit = jiffies;
		if (nf_ct_expires(s->ct) < 20 * HZ &&
		    !(s->ct->status & IPS_FIXED_TIMEOUT))
			nf_ct_refresh(s->ct, 30 * HZ);
		for (i = 0; i < s->hw.groups; i++) {
			ret = batch_io(&s->hw, 0x6000 + s->hw.group[i].row,
				       s->hw.group[i].ages, 2, 1);
			if (ret)
				return ret;
		}
	}
	s->rearm = jiffies + HZ;
	return 0;
}

static int batch_check(struct saturn_pon *p)
{
	unsigned int i, j, count = 0;

	if (ppp_device(NULL) != ppp_index)
		return -ENETDOWN;
	if (readl(NE + 0x3e88) != 3 || lpb_ops != 2 || lpb_index(6, false, 1) ||
	    readl(NE + LPB1_PORT) != LPB_LAN)
		return -ESTALE;
	polls++;
	for (i = 0; i < ARRAY_SIZE(slots); i++) {
		struct batch_slot *s = &slots[i];
		struct nf_conn *ct;
		int ret = -EINVAL;

		spin_lock_bh(&batch_lock);
		ct = s->ct;
		spin_unlock_bh(&batch_lock);
		if (!ct)
			continue;
		if (s->active && s->row && p->svc_rules[s->row].valid)
			return -ESTALE;
		if (nf_ct_is_dying(ct) || nf_ct_is_expired(ct) || ppp_device(ct) != ppp_index ||
		    (ct->status & (IPS_NAT_MASK | IPS_SEEN_REPLY | IPS_SRC_NAT_DONE |
				   IPS_HELPER | IPS_OFFLOAD | IPS_HW_OFFLOAD)) !=
			(nf_ct_l3num(ct) == NFPROTO_IPV6 ? (IPS_SEEN_REPLY | (ct->status & IPS_SRC_NAT_DONE)) :
			 (IPS_SRC_NAT | IPS_SEEN_REPLY | IPS_SRC_NAT_DONE)) ||
		    (nf_ct_protonum(ct) == IPPROTO_TCP &&
		     READ_ONCE(ct->proto.tcp.state) != TCP_CONNTRACK_ESTABLISHED))
			goto drop;
		if (s->active) {
			if (time_before(jiffies, s->rearm)) {
				count++;
				continue;
			}
			for (j = 0; j < 6; j++)
				if (saturn_cls_io(&s->classifier, j, table_io, NULL, 0, 0))
					return -ESTALE;
			if (lan_at(&s->rule, s->row, true, false, false) ||
			    lan_at(&s->rule, s->row, false, false, false))
				return -ESTALE;
			ret = batch_activity(s);
			if (ret)
				return ret;
			if (time_after_eq(jiffies, s->last_hit +
			    (s->proto == IPPROTO_TCP ? 15 : 8) * HZ)) {
				idle_out++;
				goto drop;
			}
			count++;
			continue;
		}
		ret = batch_add(s, p);
		s->error = ret;
		if (!ret) {
			spin_lock_bh(&batch_lock);
			atomic_set(&s->cpu[0], 0);
			atomic_set(&s->cpu[1], 0);
			s->active = true;
			spin_unlock_bh(&batch_lock);
			s->age[0] = s->age[1] = 7;
			s->hits[0] = s->hits[1] = 0;
			s->last_hit = jiffies;
			s->rearm = jiffies + HZ / 2;
			count++;
			added++;
			continue;
		}
drop:
		if (batch_del(s))
			return -EUCLEAN;
		if (!s->active) {
			skipped++;
		} else {
			released++;
			if (s->proto == IPPROTO_TCP &&
			    READ_ONCE(ct->proto.tcp.state) != TCP_CONNTRACK_ESTABLISHED)
				tcp_close++;
		}
		spin_lock_bh(&batch_lock);
		s->ct = NULL;
		s->active = false;
		spin_unlock_bh(&batch_lock);
		nf_ct_put(ct);
		if (ret && ret != -EINVAL && ret != -EADDRINUSE && ret != -EBUSY && ret != -ENOSPC)
			return ret;
	}
	peak = max(peak, count);
	return 0;
}

static int batch_arm(unsigned int sid, char *peer, char *next, const char *addr)
{
	struct saturn_hl_path path = { .ttl_cmd = 1, .pol_en = 3, .tpid = 1 };
	int ret;

	if (armed || rcu_access_pointer(selected) || !sdk_ctrl || lan_lspid != 6 ||
	    cpu_egress || upstream_only || trace_hdr || !sid || sid >= 65535 ||
	    !mac_pton(peer, path.hop[0].dst) || !mac_pton(next, path.hop[1].dst))
		return -EINVAL;
	ppp_index = ppp_device(NULL);
	if (!ppp_index)
		return -ENETDOWN;
	resident = addr && !strcmp(addr, "*");
	if (addr && !resident && (!in6_pton(addr, -1, client6.s6_addr, -1, NULL) ||
		     (client6.s6_addr[0] & 0xe0) != 0x20))
		return -EINVAL;
	dual_stack = !!addr;
	if (!try_module_get(THIS_MODULE))
		return -ENODEV;
	session_id = ntohs((__force __be16)sid);
	base_path = path;
	memset(slots, 0, sizeof(slots));
	polls = added = skipped = last_error = 0;
	started = jiffies;
	peak = released = tcp_close = idle_out = full = fresh[0] = fresh[1] = 0;
	smp_store_release(&armed, true);
	ret = access_tables(INSTALL, NULL, &base_path);
	if (ret) {
		last_error = ret;
		if (!withdraw())
			return ret;
	}
	mod_delayed_work(system_wq, &timer_work, 1);
	return ret;
}

static ssize_t batch_show(char *buf, ssize_t len)
{
	unsigned int i;

	len += sysfs_emit_at(buf, len, "auto=%u dual=%u added=%u skipped=%u polls=%u\n",
			     armed, dual_stack, added, skipped, polls);
	len += sysfs_emit_at(buf, len,
		"resident=%u seconds=%lu capacity=%u active=%u peak=%u released=%u tcp_close=%u idle=%u full_pkts=%u fresh=%u/%u\n",
		armed && resident, armed ? (jiffies - started) / HZ : 0UL,
		BATCH_CAPACITY, armed ? added - released : 0, peak, released,
		tcp_close, idle_out, READ_ONCE(full), fresh[0], fresh[1]);
	for (i = 0; i < ARRAY_SIZE(slots); i++) {
		struct batch_slot *s = &slots[i];

		if (s->port)
			len += sysfs_emit_at(buf, len,
				"slot=%u active=%u ip=%u proto=%u port=%u age=%u/%u error=%d cpu=%d/%d windows=%u/%u row=%u\n",
				i, s->active, s->family, s->proto, s->port, s->age[0], s->age[1], s->error,
				atomic_read(&s->cpu[0]), atomic_read(&s->cpu[1]),
				s->hits[0], s->hits[1], s->row);
	}
	return len;
}
