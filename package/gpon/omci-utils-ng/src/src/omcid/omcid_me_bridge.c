/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_bridge.c — per-ME provisioning handler GROUP 2 (TASKS #375): the MAC bridge.
 *
 * Classes: MAC bridge service profile(45) [auto-creates/deletes its child MAC bridge configuration data(46)], MAC bridge
 * port configuration data(47), IEEE 802.1p mapper service profile(130). COPIES group 1's pattern (omcid_me_datapath.c):
 *   (1) an attribute table — DATA: src/omcid/me_desc/omcid751_me.json (stock2 md5 5a40144b) {number, size, R/W}, offset =
 *       cumulative size, set-by-create 'S' -> sbc_mask;
 *   (2) an me_update hook that reads the stored wire attributes and drives the omci_api layer (omcid_api_bridge.c);
 *   (3) the shared generic handlers (dp_create / dp_set / dp_delete_common / omci_generic_get) wired into actions[],
 *       plus a class-specific Create/Delete where stock's me_init/me_shutdown do more than update/destroy.
 *
 * The handler side was decoded from STOCK2's omcid (MIPS16e) through each class's me_class record (the record VA is the
 * model JSON's "record"; actions[] at +0x588, me_init +0x600, me_shutdown +0x604, me_validate +0x608, me_update +0x60c —
 * layout confirmed against MrLenin's named me266_* handlers @0x4172bc/0x41740c/0x41747c):
 *   45  record 0x465d00: init 0x41b768 · shutdown 0x41b700 · validate 0x41b5d8 (no-op) · update 0x41b604
 *   46  record 0x462400: init 0x419698 (no-op) · update 0x419668 (no-op); actions Set+Get only; attribute get hooks
 *       attr 2 @0x4196c8, attr 5 @0x419560 (the pointer at attribute-name - 0x24 in the descriptor)
 *   47  record 0x463a28: init 0x41a40c · shutdown 0x41a664 · validate 0x41a068 (no-op) · update 0x41a094
 *   130 record 0x455130: init 0x411e74 (= default init -> update) · shutdown 0x411e18 · validate 0x411d38 · update 0x411b30
 * DATA vs INFERENCE is tagged at each site; the driver-side D6 is in omcid_api_bridge.c.
 */
#include "omcid.h"
#include "omcid_uni.h"   /*@ the tp 4/7/11 legs (UNI group, TASKS #375); omcid_iphost_netdev_mac (the TP 4 host MAC) */
#include "omcid_place.h" /* omcid_bridge_pmapper_resolve's contract */ /*@ TASKS #672 */
#include "omcid_overlay.h" /* a LOCAL bridge port is not counted for the OLT */ /*@ TASKS #672 */
#include "omcid_misc.h"  /* the ME 49 filter APIs (0x43d1f0 / 0x43d28c / 0x43d0d0) + the ME 79 preassign (0x43ce0c) */
#include "omcid_persona.h" /* the model's bytes in the module's own companion (46) */ /*@ W1334 part M3b */
#include "base/base.h"
#include <string.h>


/* =================================================== 45 MAC bridge service profile (Bridge service profile) == */
static const struct me_attr msbp_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Spanning tree ind" },
	{ .number = 2,  .size = 1, .offset = 1,  .readable = 1, .writable = 1, .name = "Learning ind" },
	{ .number = 3,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Port bridging ind" },
	{ .number = 4,  .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Priority" },
	{ .number = 5,  .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Max age" },
	{ .number = 6,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Hello time" },
	{ .number = 7,  .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "Forward delay" },
	{ .number = 8,  .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "Unknown MAC addr discard" },
	{ .number = 9,  .size = 1, .offset = 12, .readable = 1, .writable = 1, .name = "MAC learning depth" },
	{ .number = 10, .size = 4, .offset = 13, .readable = 1, .writable = 1, .name = "MAC aging time" },
};

/*@ the ME-47 ports of a bridge for the 7.5.1 learning-depth refresh (DATA: stock2 walk callback @0x41b4ac over class 47:
 * attr 1 == the bridge id and count < 16 -> {instance, attr 3 tp_type, attr 4 tp_ptr, attr 13 depth}). */
static void msbp_mbp_collect(struct mib *mib, u16 bridge_me_id, struct omci_mbp_list *l)
{
	memset(l, 0, sizeof *l);
	l->bridge_me_id = bridge_me_id;
	for (struct me *p = mib_me_next(mib, 47, NULL); p; p = mib_me_next(mib, 47, p)) {
		struct omci_mbp_port *e;
		if (get_be16(p->data) != bridge_me_id || l->count >= OMCID_MBP_REFRESH_PORTS)
			continue;
		e = &l->port[l->count++];
		e->me_id = p->instance;
		e->tp_type = p->data[3];
		e->tp_ptr = get_be16(p->data + 4);
		e->mac_learning_depth = p->data[23];
	}
}

/*@ me_update (DATA: stock2 @0x41b604): omci_api_mac_bridge_service_profile_update(learning_ind = attr 2 (data 1),
 * port_bridging_ind = attr 3 (data 2), unknown_mac_discard = attr 8 (data 11), mac_learning_depth = attr 9 (data 12),
 * mac_aging_time = attr 10 (data 13-16, big-endian)) — a failure is OMCI_ERROR_DRV (-13). Then, 7.5.1 only, when
 * learning_ind == 1 exactly: collect the bridge's ports and refresh their per-port learning depth; a walk/refresh
 * failure is logged and the update still succeeds (0x41b6ac-0x41b6dc fall through to `li v0,0`). The spanning-tree /
 * priority / timer attributes are MIB-only (stock passes none of them to the driver). */
static enum omci_result msbp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	if (omci_api_mac_bridge_service_profile_update(ctx, me->instance, d[1], d[2], d[11], d[12],
						       get_be32(d + 13)) != 0)
		return OMCI_MR_PROC_ERR;
	if (d[1] == 1) {
		struct omci_mbp_list l;
		msbp_mbp_collect(mib, me->instance, &l);
		(void)omci_api_refresh_mbp_mac_learning_depth(ctx, &l);
	}
	return OMCI_MR_OK;
}

/*@ me_shutdown (DATA: stock2 @0x41b700): omci_api destroy; only when it succeeds, find and delete the child ME 46 of
 * the same instance (a failed destroy returns -13 first, leaving the child — unreachable for a created 45, whose
 * bridge is always mapped). */
static void msbp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (omci_api_mac_bridge_service_profile_destroy(ctx, me->instance) != 0)
		return;
	(void)mib_me_delete(mib, 46, me->instance);
}

/*@ Create = me_init (DATA: stock2 @0x41b768, reached from the generic create): set-by-create attributes stored;
 * omci_api_mac_bridge_service_profile_init (-13 on failure); the update; then mib_me_create(46, same instance, no init
 * data). A failure anywhere runs me_shutdown before the ME is dropped — 7.5.1's mib_me_create does that for an
 * active ME whose me_init fails (@0x40c0a6-0x40c0ca: jalr class+0x604), so the bridge index is released (4.5.0 leaked
 * it: no shutdown on that path). Response: result + attribute execution mask (generic create @0x42a850). */
static enum omci_result msbp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result = OMCI_MR_OK;
	dp_sbc_parse(me->cls, req, me->data);
	if (omci_api_mac_bridge_service_profile_init(ctx, me->instance) != 0)
		result = OMCI_MR_PROC_ERR;
	if (result == OMCI_MR_OK)
		result = msbp_update(ctx, mib, me);
	if (result == OMCI_MR_OK) {
		struct me *bcd = mib_me_create(mib, 46, me->instance, NULL);
		if (!bcd)
			result = OMCI_MR_PROC_ERR;
		else   /* the model's bytes in the module's own companion (omcid_persona.c THE MODULE'S OWN COMPANIONS) */ /*@ W1334 part M3b */
			omcid_persona_companion_lay(mib, bcd, bcd->data);   /* persona-mutant:inst_module_made */
	}
	if (result != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* its shutdown (msbp_shutdown) runs there */
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* ================================================ 46 MAC bridge configuration data (Bridge config data) ====== */
static const struct me_attr mbcd_attrs[] = {
	{ .number = 1, .size = 6, .offset = 0,  .readable = 1, .writable = 0, .name = "Bridge MAC address" },
	{ .number = 2, .size = 2, .offset = 6,  .readable = 1, .writable = 0, .name = "Bridge priority" },
	{ .number = 3, .size = 8, .offset = 8,  .readable = 1, .writable = 0, .name = "Designated root" },
	{ .number = 4, .size = 4, .offset = 16, .readable = 1, .writable = 0, .name = "Root path cost" },
	{ .number = 5, .size = 1, .offset = 20, .readable = 1, .writable = 0, .name = "Bridge port count" },
	{ .number = 6, .size = 2, .offset = 21, .readable = 1, .writable = 0, .name = "Root port num" },
	{ .number = 7, .size = 2, .offset = 23, .readable = 1, .writable = 0, .name = "Hello time" },
	{ .number = 8, .size = 2, .offset = 25, .readable = 1, .writable = 0, .name = "Forward delay" },
};

/*@ me_data_read for 46: the two attributes stock2 computes on read (DATA: the get-hook pointers in record 0x462400's
 * attribute descriptors), in attribute order: attr 2 = the parent ME 45's attr 4 Priority (@0x4196c8: mib_me_find(45,
 * instance), me_attr_read(4)); attr 5 = omci_api_bridge_port_count_get (@0x419560 -> 0x445430: 128 bridge-port rows
 * read). The first error ends the read and is returned. Into a COPY: stock2 never stores a getter's value. Run only by the
 * accessor (omcid_mib.c omcid_me_data_read: a Get — omcid_me_getters_get —, the owner's read-out, an AVC; me_copy: the
 * upload), which lays the model's bytes after it (W1334 part M6: until then the lay was this getter's own last line) */
static int mbcd_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	struct me *parent = mib_me_find(mib, 45, me->instance);
	u8 count = 0;
	if (!parent)
		return -11;
	memcpy(data + 6, parent->data + 3, 2);
	if (omci_api_bridge_port_count_get(ctx, me->instance, &count) != 0)
		return -13;
	/* the overlay's LOCAL ports are the GPE's but never the OLT's — the count it reads is its own */
	for (struct me *p = mib_me_next(mib, 47, NULL); p; p = mib_me_next(mib, 47, p)) {
		u16 here = get_be16(p->data), his = here;
		u8 b[2];
		if (omcid_overlay_is_local(47, p->instance)) {
			if (here == me->instance && count)
				count--;
			continue;
		}
		/* ... and a port the module joined to the router's bridge is counted in the bridge the OLT put it in */
		if (omcid_overlay_olt_value(47, p->instance, 1, b, sizeof b))
			his = get_be16(b);
		if (here != his && here == me->instance && count)
			count--;
		else if (here != his && his == me->instance)
			count++;
	}
	data[20] = count;
	return 0;
}

/* ============================================ 47 MAC bridge port configuration data (Bridge port config data) == */
static const struct me_attr mbpcd_attrs[] = {
	{ .number = 1,  .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "Bridge id ptr" },
	{ .number = 2,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Port num" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 1, .name = "TP type" },
	{ .number = 4,  .size = 2, .offset = 4,  .readable = 1, .writable = 1, .name = "TP ptr" },
	{ .number = 5,  .size = 2, .offset = 6,  .readable = 1, .writable = 1, .name = "Port priority" },
	{ .number = 6,  .size = 2, .offset = 8,  .readable = 1, .writable = 1, .name = "Port path cost" },
	{ .number = 7,  .size = 1, .offset = 10, .readable = 1, .writable = 1, .name = "Port spanning tree ind" },
	{ .number = 8,  .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "Encapsulation method" },
	{ .number = 9,  .size = 1, .offset = 12, .readable = 1, .writable = 1, .name = "LAN FCS ind" },
	{ .number = 10, .size = 6, .offset = 13, .readable = 1, .writable = 0, .name = "Port MAC address" },
	{ .number = 11, .size = 2, .offset = 19, .readable = 1, .writable = 1, .name = "Outbound TD ptr" },
	{ .number = 12, .size = 2, .offset = 21, .readable = 1, .writable = 1, .name = "Inbound TD ptr" },
	{ .number = 13, .size = 1, .offset = 23, .readable = 1, .writable = 1, .name = "MAC learning depth" },
};

/*@ the bridge walker run when this port is an 802.1p-mapper port (DATA: stock2 me_update 0x41a10e-0x41a1e0; the walk
 * callback @0x41197c collects up to 16 ports of the bridge {instance, tp_type, tp_ptr}): every UNI-like port of the
 * same bridge is re-wired — tp 1 PPTP UNI (@0x43c674), 4 IP host (@0x43c774), 7 PPTP xDSL UNI (@0x43c6c8; the UNI group
 * REFUTED the earlier "IPv6 host" label: G.988 TP type 7 is xDSL, stock2's map 31 is "PPTP xDSL UNI -> IDX"), 11 VEIP
 * (@0x43c71c) — the legs are the UNI group's (omcid_api_bridge.c). 4.5.0's bridge_port_walker (l.47-66) re-wired tp 1 only. */
static void mbpcd_bridge_walker(struct omci_ctx *ctx, struct mib *mib, u16 bridge_me_id)
{
	u32 seen = 0;
	for (struct me *p = mib_me_next(mib, 47, NULL); p && seen < 16u; p = mib_me_next(mib, 47, p)) {
		if (get_be16(p->data) != bridge_me_id)
			continue;
		seen++;
		switch (p->data[3]) {
		case 1:
			(void)omci_api_mac_bridge_port_config_data_uni(ctx, bridge_me_id, p->instance, get_be16(p->data + 4));
			break;
		case 4:   /*@ IP host (UNI group): stock2 @0x41a1a2 -> helper @0x43c774 */
			(void)omci_api_mac_bridge_port_config_data_ip_host(ctx, bridge_me_id, p->instance);
			break;
		case 7:   /*@ PPTP xDSL UNI (UNI group; NOT IPv6 host): stock2 @0x41a1bc -> helper @0x43c6c8 */
			(void)omci_api_mac_bridge_port_config_data_xdsl(ctx, bridge_me_id, p->instance, get_be16(p->data + 4));
			break;
		case 11:  /*@ VEIP (UNI group): stock2 @0x41a1d6 -> helper @0x43c71c */
			(void)omci_api_mac_bridge_port_config_data_veip(ctx, bridge_me_id, p->instance, get_be16(p->data + 4));
			break;
		default:
			break;
		}
	}
}

/*@ me_update (DATA: stock2 @0x41a094): omci_api_mac_bridge_port_config_data_update(me_id, bridge_id_ptr = attr 1
 * (data 0-1), port_num = attr 2 (2), tp_type = attr 3 (3), tp_ptr = attr 4 (4-5), outbound_td_ptr = attr 11 (19-20),
 * inbound_td_ptr = attr 12 (21-22), mac_learning_depth = attr 13 (23), mcc_ipv4_enabled = 1, mcc_ipv6_enabled = 1 —
 * the two constants at 0x41a0ea-0x41a0f2); -13 on failure. tp_type 3 -> the bridge walker.
 * TODO (IPv6 group): stock2 0x41a1e2-0x41a232 then, for tp_type 7/8, (re)arms a 100-ms timer on the ME's private
 * struct (@0x410544 / @0x41045c). */
static enum omci_result mbpcd_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	if (omci_api_mac_bridge_port_config_data_update(ctx, me->instance, get_be16(d), d[2], d[3], get_be16(d + 4),
							get_be16(d + 19), get_be16(d + 21), d[23], 1, 1) != 0)
		return OMCI_MR_PROC_ERR;
	if (d[3] == 3)
		mbpcd_bridge_walker(ctx, mib, get_be16(d));
	return OMCI_MR_OK;
}

/*@ ======================================= ME 47 with TP type 4 (IP host): the host-MAC DA filter (stock2, DATA) ==
 * At create (@0x41a522, after the four children, its result IGNORED) stock2 @0x41a2d4 reads the host's MAC, adds it and
 * the broadcast MAC to a MAC filter list, points the bridge port's DA filter at that list (mode 3) and pre-assigns the
 * port's filters (everything filtered but ARP); at shutdown (@0x41a68c, first, result ignored) @0x41a544 removes both. */

/*@ stock2 .data @0x4a27a0 = 0xffffffff: the filter list both functions add to / remove from. DATA: its only references
 * are the literal-pool words @0x41a3fc and @0x41a654 (a scan of stock2's file for 0x004a27a0), so it is never reset —
 * not at MIB reset, not per bridge; copied (a process-lifetime static). */
static u32 iphost_filter_list = 0xffffffffu;
/*@ OMCID-FIX(host mac follows the netdev) (N4, N5; DEVIATIONS §G "MAC one home"): the host MAC that list holds. Every IP-host
 * port's add puts the host MAC into the ONE list above, so while the list is held its host MAC is one fact. stock2 kept none:
 * its shutdown removed whatever it read THEN, so after the host MAC changed the remove missed the entry the add had made (it
 * stayed in the list), and nothing made the filter again until the OLT created the port again — unicast to the module's own
 * IP host was dropped meanwhile, while the netdev and ME 134 already carried the new MAC. Ours: a port's remove deletes the held
 * MAC, and when the netdev's MAC moves the list follows it (omcid_bridge_iphost_follow: netifd's `ifup` of host, which comes
 * after netifd has put a changed MAC on the netdev — omcid_ifevent.c; and a port created while the list is held). */
static u8 iphost_held[6];
static bool iphost_held_ok;

/*@ mac[0..5] = the host MAC — the one the list holds while it is held, else THE host MAC now — mac[6..11] = ff:ff:ff:ff:ff:ff
 * (stock2 @0x41a2fc-0x41a352 / @0x41a574-0x41a5d0: the same two).
 * THE host MAC now — OMCID-FIX(host mac from the netdev) (N3, N5; DEVIATIONS §G "MAC one home"): stock2 took it from `uci get
 * network.host.macaddr` (popen @0x41a258 of .rodata @0x4638e0; each octet a strtoul(p, &end, 16) that must be followed by a
 * character), and stock2's .rodata @0x4639f4 ac:9a:96:00:02:00 when the read failed or did not parse. That option is not what
 * the host netdev carries (netifd ignores it beside the `config device` section of `host` every configuration since r604 has),
 * so where the two differed the port's DA filter admitted another MAC than the one the IP host answers from. Ours reads the
 * netdev's own MAC, the one ME 134 attribute 2 reports to the OLT (omcid_uni.h omcid_iphost_netdev_mac) — one source, never
 * the configuration: a value netifd could not put on the netdev (mod_onu_netdev ignores a zero or multicast address) is not in
 * force, so the filter does not move to it. A netdev with no MAC set (00:00:00:00:00:00: the driver assigns none at probe)
 * or no host netdev: the filter admits zero + broadcast — DATA, Linux eth_skb_pkt_type: a frame is the host's iff its
 * destination equals dev_addr, a zero one included; nothing derived that no netdev carries. */
static void iphost_macs(u8 mac[12])
{
	if (iphost_held_ok && iphost_filter_list != 0xffffffffu)
		memcpy(mac, iphost_held, 6);
	else
		(void)omcid_iphost_netdev_mac(mac);
	memset(mac + 6, 0xff, 6);
}

/*@ stock2 @0x41a2d4(ctx, bridge_me_id, me_id): for each of the two MACs, filter_table_entry_add(me_id, list_in = the
 * static list, mac, &list_out) (@0x43d1f0; error -> -1, "Can't add mac filter entry"); when list_out differs from the
 * static, filter_assign(me_id, bridge_me_id, list_out, is_sa 0, mode 3) (@0x43d0d0, @0x41a38a; error -> -1); the
 * static := list_out. Then filter_preassign_table_update(me_id, f) (@0x43ce0c, @0x41a3c4) with f = attrs 1-8 = 1, attr
 * 9 (ARP) = 0 (stack word 40 = t8, the loop's final `cmp` = 0), attr 10 = 1 (args in order: a2, a3, stack 16-44 ->
 * f[0..9], 0x43ce14-0x43ce3e); error -> -1, else 0.
 * Ours (OMCID-FIX(host mac follows the netdev)): a list already held follows the netdev's MAC first, so the port joins a list
 * that holds the MAC the IP host answers from. */
static int iphost_filter_add(struct omci_ctx *ctx, struct mib *mib, u16 bridge_me_id, u16 me_id)
{
	static const u8 f[10] = { 1, 1, 1, 1, 1, 1, 1, 1, 0, 1 };
	u8 mac[12];
	u32 list_out = 0xffffffffu;
	(void)omcid_bridge_iphost_follow(ctx, mib);   /* (nothing when no list is held or the MAC is the same; a failure keeps it) */
	iphost_macs(mac);
	for (u32 i = 0; i < 2u; i++) {
		if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, me_id, iphost_filter_list, mac + 6u * i,
								    &list_out) != 0)
			return -1;
		if (i == 0) {                    /*@ the list holds this host MAC now (OMCID-FIX(host mac follows the netdev)) */
			memcpy(iphost_held, mac, 6);
			iphost_held_ok = true;
		}
		if (iphost_filter_list != list_out &&
		    omci_api_mac_bridge_port_filter_assign(ctx, me_id, bridge_me_id, list_out, 0, 3) != 0)
			return -1;
		iphost_filter_list = list_out;
	}
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me_id, f) != 0 ? -1 : 0;
}

/*@ stock2 @0x41a544(ctx, bridge_me_id, me_id): list = the static, read ONCE (@0x41a56c); for each of the two MACs,
 * filter_table_entry_remove(me_id, list, mac, &list_out) (@0x43d28c; error -> -1); when list_out differs from list:
 * the static := list_out, and filter_assign(me_id, bridge_me_id, list', 0, mode') with list' = mode' = 0 when list_out
 * is 0xffffffff (the list emptied: the DA filter off), else list' = list_out, mode' = 3 (`addiu v1,v0,1; beqz v1`
 * @0x41a5f6-0x41a5fe); list := list' (error -> -1). 0. (A MAC the list did not hold answers the list unchanged since
 * OMCID-FIX(mac filter delete not found), omcid_api_misc.c; stock2 re-pointed the port at list 0.) */
static int iphost_filter_remove(struct omci_ctx *ctx, u16 bridge_me_id, u16 me_id)
{
	u8 mac[12];
	u32 list = iphost_filter_list, list_out = 0xffffffffu;
	iphost_macs(mac);
	for (u32 i = 0; i < 2u; i++) {
		u8 mode;
		if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, me_id, list, mac + 6u * i, &list_out) != 0)
			return -1;
		if (list == list_out)
			continue;
		iphost_filter_list = list_out;
		list = list_out + 1u == 0 ? 0 : list_out;
		mode = list_out + 1u == 0 ? 0 : 3;
		if (omci_api_mac_bridge_port_filter_assign(ctx, me_id, bridge_me_id, list, 0, mode) != 0)
			return -1;
	}
	if (iphost_filter_list == 0xffffffffu)
		iphost_held_ok = false;          /* the list emptied: it holds no host MAC any more */
	return 0;
}

/* every IP-host port (ME 47 with TP type 4) of the MIB: its DA filter -> list, mode (stock2's remove rule for a list id the
 * driver moved, applied to each port of the one list) */
static int iphost_assign_all(struct omci_ctx *ctx, struct mib *mib, u32 list, u8 mode)
{
	for (struct me *m = mib ? mib_me_next(mib, 47, NULL) : NULL; m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4 && omci_api_mac_bridge_port_filter_assign(ctx, m->instance, get_be16(m->data), list, 0, mode) != 0)
			return -1;
	return 0;
}

int omcid_bridge_iphost_follow(struct omci_ctx *ctx, struct mib *mib)
{
	u8 now[6];
	u32 list = iphost_filter_list, out = 0xffffffffu;
	u16 any = 0xffffu;
	if (!iphost_held_ok || list == 0xffffffffu)
		return 0;                        /* no IP-host filter is made: the next port's add takes the netdev's MAC */
	if (omcid_iphost_netdev_mac(now) != 0)
		return -2;                       /* the netdev's MAC not read: never a change to a MAC nobody read; the list keeps its own */
	if (!memcmp(now, iphost_held, 6))
		return 0;
	for (struct me *m = mib ? mib_me_next(mib, 47, NULL) : NULL; m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4) {
			any = m->instance;       /*@ (the driver calls' me_id is printed only, @0x43d22e) */
			break;
		}
	/*@ the new MAC first, then the old one out: the list never lacks the host MAC. The ADD keeps the list's id (DATA, 7.5.1
	 * gpe_mac_filter_add @0x33c84-0x33ca4: the reply's list is the request's unless that is -1), so only the DELETE moves it */
	if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, any, list, now, &out) != 0)
		return -1;
	if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, any, list, iphost_held, &out) != 0)
		return -1;                       /* (the held MAC stays: the next ifup swaps again; the new one's row is found) */
	memcpy(iphost_held, now, 6);
	if (out != list) {
		/*@ DATA, 7.5.1 gpe_mac_filter_delete @0x3ae38-0x3ae50: the list's id moves when the deleted row headed it (the next
		 * row's index; INFERENCE: the old host MAC, added first, is the usual head) and is -1 when the list emptied — every
		 * IP-host port of the one list follows (stock2's remove rule: list 0 / mode 0 for an emptied list, else mode 3) */
		const bool empty = out == 0xffffffffu;
		iphost_filter_list = out;
		iphost_held_ok = !empty;
		if (iphost_assign_all(ctx, mib, empty ? 0 : out, empty ? 0 : 3) != 0)
			return -1;
	}
	return 1;
}

/*@ the test seam: the process-lifetime static (stock2 @0x4a27a0) */
u32 omcid_bridge_iphost_list_get(void) { return iphost_filter_list; }
void omcid_bridge_iphost_list_set(u32 v) { iphost_filter_list = v; }

/*@ me_shutdown (DATA: stock2 @0x41a664): tp_type 4 -> the host-MAC filter removed first (@0x41a544, result ignored); find + delete the
 * four children 79/48/49/50 (@0x41a692-0x41a6e8, each only if present; their shutdowns run on the way out — the misc
 * group's omcid_misc_bp_children_teardown, SPEC_misc_classes.md §2.0); then
 * omci_api_mac_bridge_port_config_data_destroy(me_id, tp_type = attr 3, tp_ptr = attr 4) (the caller also passes the
 * two TD pointers, which 7.5.1's destroy never reads). */
static void mbpcd_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (me->data[3] == 4)
		(void)iphost_filter_remove(ctx, get_be16(me->data), me->instance);
	omcid_misc_bp_children_teardown(ctx, mib, me->instance);
	(void)omci_api_mac_bridge_port_config_data_destroy(ctx, me->instance, me->data[3], get_be16(me->data + 4));
}

/*@ Create = me_init (DATA: stock2 @0x41a40c): set-by-create attributes stored; me_update (7.5.1 checks its result —
 * 4.5.0 l.140 overwrote it); a failure runs me_shutdown (mib_me_create @0x40c0a6) so a half-made port is torn down.
 * Then (DATA: 0x41a48c-0x41a50e) it creates ME 79 (filter preassign table), 48 (designation data), 49 (filter table
 * data), 50 (bridge table data) with this instance id, rolling the earlier ones back on a failure, whose error fails the
 * init — the misc group's omcid_misc_bp_children_create (SPEC_misc_classes.md §2.0; none of the four issues an ioctl at
 * create: 79's update waits for is_initialized, the 48/49/50 inits are driver-free).
 * Then (DATA: 0x41a510-0x41a526) for tp_type 4 the host-MAC filter (@0x41a2d4, its result ignored: the init returns 0). */
static enum omci_result mbpcd_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result;
	dp_sbc_parse(me->cls, req, me->data);
	result = mbpcd_update(ctx, mib, me);
	if (result == OMCI_MR_OK)
		result = omcid_misc_bp_children_create(ctx, mib, me->instance);
	if (result != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* its shutdown (mbpcd_shutdown) runs there */
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	if (me->data[3] == 4)
		(void)iphost_filter_add(ctx, mib, get_be16(me->data), me->instance);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* ================================================== 130 IEEE 802.1p mapper service profile ================== */
static const struct me_attr d1pm_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "TP ptr" },
	{ .number = 2,  .size = 2,  .offset = 2,  .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 0" },
	{ .number = 3,  .size = 2,  .offset = 4,  .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 1" },
	{ .number = 4,  .size = 2,  .offset = 6,  .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 2" },
	{ .number = 5,  .size = 2,  .offset = 8,  .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 3" },
	{ .number = 6,  .size = 2,  .offset = 10, .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 4" },
	{ .number = 7,  .size = 2,  .offset = 12, .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 5" },
	{ .number = 8,  .size = 2,  .offset = 14, .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 6" },
	{ .number = 9,  .size = 2,  .offset = 16, .readable = 1, .writable = 1, .name = "Interwork TP ptr prio 7" },
	{ .number = 10, .size = 1,  .offset = 18, .readable = 1, .writable = 1, .name = "Unmarked frame option" },
	{ .number = 11, .size = 24, .offset = 19, .readable = 1, .writable = 1, .name = "DSCP to P-bit mapping" },
	{ .number = 12, .size = 1,  .offset = 43, .readable = 1, .writable = 1, .name = "Default P-bit marking" },
	{ .number = 13, .size = 1,  .offset = 44, .readable = 1, .writable = 1, .name = "TP type" },
};

/*@ me_validate (DATA: stock2 @0x411d38): default_me_validate first (@0x42a980; for this class its only effective checks
 * are the two ENUM attributes against the record's code points — attr 10 {0,1} @0x4557a0, attr 13 {0..6} @0x455790;
 * the PTR/UINT limits are the full range), then by TP type the pointed-at ME must exist: 0 -> TP ptr == 0xffff,
 * 1 PPTP Ethernet UNI (11), 2 IP host config data (134), 3 Ethernet flow TP (286), 4 PPTP xDSL UNI part 1 (98), 5 PPTP
 * 802.11 UNI (91), 6 PPTP MoCA UNI (162), anything else fails — a failure flags attrs 1 + 13 (mask 0x8008,
 * `li v0,32760; neg` @0x411df4). The bit numbering of the ENUM failures is 4.5.0 num/enum_validate's (attr n ->
 * 0x8000 >> (n-1)) — INFERENCE for 7.5.1 (its default_me_validate body is not decoded here). */
static enum omci_result d1pm_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec_mask)
{
	u16 tp_ptr = get_be16(d);
	bool bad;
	(void)me;
	if (d[18] > 1)
		*exec_mask |= 0x0040u;    /* attr 10 */
	if (d[44] > 6)
		*exec_mask |= 0x0008u;    /* attr 13 */
	switch (d[44]) {
	case 0:  bad = tp_ptr != 0xffffu; break;
	case 1:  bad = !mib_me_find(mib, 11, tp_ptr); break;
	case 2:  bad = !mib_me_find(mib, 134, tp_ptr); break;
	case 3:  bad = !mib_me_find(mib, 286, tp_ptr); break;
	case 4:  bad = !mib_me_find(mib, 98, tp_ptr); break;
	case 5:  bad = !mib_me_find(mib, 91, tp_ptr); break;
	case 6:  bad = !mib_me_find(mib, 162, tp_ptr); break;
	default: bad = true; break;
	}
	if (bad)
		*exec_mask |= 0x8008u;
	return OMCI_MR_OK;
}

/*@ the p-mapper walker (DATA: stock2 me_update 0x411bf4-0x411d02, callbacks @0x4119f4 / @0x41197c; = 4.5.0
 * pmapper_walker l.204-238 with the 7.5.1 port kinds): up to 8 ports with tp_type 3 pointing at this mapper give
 * (bridge, port); for each, walk up to 16 ports of that bridge: tp 1 -> _uni, tp 3 -> _pmapper(that bridge, THE
 * mapper's port, this mapper) — once per tp-3 port found, as stock —, tp 7 / 11 -> the xDSL / VEIP helpers (UNI group). */
static void d1pm_walker(struct omci_ctx *ctx, struct mib *mib, u16 me_id)
{
	u16 bridge[8], port[8];
	u32 n = 0;
	for (struct me *p = mib_me_next(mib, 47, NULL); p && n < 8u; p = mib_me_next(mib, 47, p)) {
		if (p->data[3] != 3 || get_be16(p->data + 4) != me_id)
			continue;
		bridge[n] = get_be16(p->data);
		port[n] = p->instance;
		n++;
	}
	for (u32 k = 0; k < n; k++) {
		u32 seen = 0;
		for (struct me *p = mib_me_next(mib, 47, NULL); p && seen < 16u; p = mib_me_next(mib, 47, p)) {
			if (get_be16(p->data) != bridge[k])
				continue;
			seen++;
			switch (p->data[3]) {
			case 1:
				(void)omci_api_mac_bridge_port_config_data_uni(ctx, bridge[k], p->instance,
									       get_be16(p->data + 4));
				break;
			case 3:
				(void)omci_api_mac_bridge_port_config_data_pmapper(ctx, bridge[k], port[k], me_id);
				break;
			case 7:   /*@ PPTP xDSL UNI (UNI group): stock2 @0x411cd6 -> @0x43c6c8 */
				(void)omci_api_mac_bridge_port_config_data_xdsl(ctx, bridge[k], p->instance,
										 get_be16(p->data + 4));
				break;
			case 11:  /*@ VEIP (UNI group): stock2 @0x411cee -> @0x43c71c */
				(void)omci_api_mac_bridge_port_config_data_veip(ctx, bridge[k], p->instance,
										 get_be16(p->data + 4));
				break;
			default:
				break;
			}
		}
	}
}

/*@ me_update (DATA: stock2 @0x411b30): omci_api_8021p_mapper_service_profile_update(me_id, tp_ptr = attr 1 (data 0-1),
 * the 8 interwork TP pointers = attrs 2-9 (data 2-17), unmarked_frame_option = attr 10 (18), DSCP map = attr 11
 * (data 19..42), default P-bit = attr 12 (43), tp_type = attr 13 (44)); -13 on failure; then the p-mapper walker. */
/*@ OMCID-FIX(mapper forward pointer), TASKS #672 (W966 / W973): G.988 lets an 802.1p mapper's interworking TP pointers name GEM
 * interworking TPs the OLT creates LATER; stock2 resolves them only inside this update, which runs again only when an attribute
 * changes — so a mapper created with its final pointers before its ME 266s stays empty (its GEMs never join the bridge port).
 * Ours remembers a mapper whose non-null pointer did not resolve (d1pm_open) and the placement compile re-runs its update once
 * every pointer resolves (omcid_bridge_pmapper_resolve). The update itself is stock2's. */
#define D1PM_OPEN_MAX 16u
static u16 d1pm_open[D1PM_OPEN_MAX];
static u32 d1pm_nopen;

static bool d1pm_resolved(struct omci_ctx *ctx, const u8 *d)
{
	for (u32 i = 0; i < 8; i++) {
		u16 p = (u16)get_be16(d + 2 + 2 * i);
		u32 gpix;
		if (p != 0xffffu && omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p, &gpix) != OMCI_API_SUCCESS)
			return false;
	}
	return true;
}

static void d1pm_note(u16 id, bool open)
{
	u32 k;
	for (k = 0; k < d1pm_nopen && d1pm_open[k] != id; k++)
		;
	if (open && k == d1pm_nopen && d1pm_nopen < D1PM_OPEN_MAX)
		d1pm_open[d1pm_nopen++] = id;
	else if (!open && k < d1pm_nopen)
		d1pm_open[k] = d1pm_open[--d1pm_nopen];
}

/* does the mapper's GPE row already hold the gpix of every non-null pointer (only then is a re-run of its update a no-op) */
static bool d1pm_row_complete(struct omci_ctx *ctx, const struct me *me)
{
	struct gpe_table_entry e;
	u32 pm = 0;
	if (omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me->instance, &pm) != OMCI_API_SUCCESS ||
	    omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0 || !gte_get(&e, PM_VALID))
		return false;
	for (u32 i = 0; i < 8; i++) {
		u16 p = (u16)get_be16(me->data + 2 + 2 * i);
		u32 gpix;
		if (p == 0xffffu)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p, &gpix) != OMCI_API_SUCCESS ||
		    gte_pm_itp_get(&e, i) != (gpix & 0xffu))
			return false;
	}
	return true;
}

u32 omcid_bridge_pmapper_resolve(struct omci_ctx *ctx, struct mib *mib)
{
	u32 n = 0;
	for (u32 k = d1pm_nopen; k-- > 0;) {
		struct me *me = mib_me_find(mib, 130, d1pm_open[k]);
		if (!me) {
			d1pm_note(d1pm_open[k], false);
			continue;
		}
		if (!d1pm_resolved(ctx, me->data))
			continue;
		if (d1pm_row_complete(ctx, me)) {   /* another path filled the row meanwhile: nothing to re-run */
			d1pm_note(d1pm_open[k], false);
			continue;
		}
		(void)omcid_me_refresh(ctx, mib, me);   /* its update: the mapper row with every GEM, the bridge ports re-wired */
		n++;
	}
	return n;
}

static enum omci_result d1pm_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	u16 gem[8];
	d1pm_note(me->instance, !d1pm_resolved(ctx, d));
	for (u32 i = 0; i < 8; i++)
		gem[i] = get_be16(d + 2 + 2 * i);
	if (omci_api_8021p_mapper_service_profile_update(ctx, me->instance, get_be16(d), gem, d[18], d + 19, d[43],
							 d[44]) != 0)
		return OMCI_MR_PROC_ERR;
	d1pm_walker(ctx, mib, me->instance);
	return OMCI_MR_OK;
}

/*@ me_shutdown (DATA: stock2 @0x411e18): omci_api_8021p_mapper_service_profile_destroy(me_id, 0, tp_type = attr 13). */
static void d1pm_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_8021p_mapper_service_profile_destroy(ctx, me->instance, 0, me->data[44]);
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_msbp = {
	.class_id = 45, .name = "Bridge service profile",
	.attrs = msbp_attrs, .nattr = (u8)ARRAY_LEN(msbp_attrs), .data_size = 17,
	.sbc_mask = 0xFFC0,   /* set-by-create attrs 1-10 (DATA: model prop 'S' on every attribute) */
	.update = msbp_update,
	.shutdown_ex = msbp_shutdown,   /*@ @0x41b700 */
	.actions = {
		[OMCI_ACT_CREATE] = msbp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_mbcd = {
	.class_id = 46, .name = "Bridge config data",
	.attrs = mbcd_attrs, .nattr = (u8)ARRAY_LEN(mbcd_attrs), .data_size = 27,
	.sbc_mask = 0,        /* ONU-created by ME 45 (DATA: record 0x462400 actions = Set + Get only) */
	.update = NULL,       /*@ stock me_update @0x419668 is a no-op */
	.data_read = mbcd_data_read,
	.actions = {
		[OMCI_ACT_SET] = dp_set,       /* every attribute read-only -> ATTR_FAILED, as the generic set */
		/*@ the whole ME read once per requested attribute that fits the reply (stock2 get_handle_helper 0x429aec -> 0x40acc0 ->
		 * me_data_read 0x40ab28), so a Get of attrs 1-8 costs seven 128-row bridge-port walks (attr 8 is past the 25-byte budget:
		 * #375 2026-10-14, the differential fuzzer's me45_create_delete_cycle — stock2 896 table reads, ours 128): the accessor's
		 * Get (omcid_mib.c) */
		[OMCI_ACT_GET] = omcid_me_getters_get,
	},
};

static const struct me_class me_mbpcd = {
	.class_id = 47, .name = "Bridge port config data",
	.attrs = mbpcd_attrs, .nattr = (u8)ARRAY_LEN(mbpcd_attrs), .data_size = 24,
	.sbc_mask = 0xFF88,   /* set-by-create attrs 1-9, 13 (DATA: model prop 'S') */
	.update = mbpcd_update,
	.shutdown_ex = mbpcd_shutdown,  /*@ @0x41a664 */
	.actions = {
		[OMCI_ACT_CREATE] = mbpcd_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_d1pm = {
	.class_id = 130, .name = "802.1p mapper service pro",
	.attrs = d1pm_attrs, .nattr = (u8)ARRAY_LEN(d1pm_attrs), .data_size = 45,
	.sbc_mask = 0xFFD8,   /* set-by-create attrs 1-10, 12, 13 (DATA: model prop 'S'; attr 11 DSCP map is RW only) */
	.validate = d1pm_validate,
	.update = d1pm_update,
	.shutdown_ex = d1pm_shutdown,   /*@ @0x411e18 */
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,   /*@ stock me_init @0x411e74 = default_me_init -> me_update */
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const bridge_classes[] = { &me_msbp, &me_mbcd, &me_mbpcd, &me_d1pm };

/* registered, not auto-instantiated (ME 46 is created by ME 45); its state lives in ctx->api (the base group's hook) */
/*@ MIB build / MIB-Reset: no mapper is open any more (TASKS #672, OMCID-FIX(mapper forward pointer)) */
static void bridge_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	d1pm_nopen = 0;
}

static const struct omcid_group bridge_group = { "bridge", bridge_classes, (u32)ARRAY_LEN(bridge_classes), NULL, 0,
						 bridge_reset };
OMCID_GROUP(bridge_group);
