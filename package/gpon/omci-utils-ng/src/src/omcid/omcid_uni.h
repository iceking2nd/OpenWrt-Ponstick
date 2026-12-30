/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_uni.h — the UNI / VEIP / IP-host handler group (TASKS #375): its ioctl ids, driver structs, LAN-port table
 * fields, private maps, the host seam (UCI reads, netifd's dynamic interfaces, interface state) and the
 * omci_api prototypes. omcid_me_uni.c (the me_class tables + handlers), omcid_api_uni.c (the omci_api bodies, PURE),
 * omcid_sys_uni.c (the daemon's host seam, MIPS only), test/omcid_test_uni.c.
 *
 * Classes: 11 PPTP Ethernet UNI · 264 UNI-G · 329 VEIP · 134 IP host config data · 136 TCP/UDP config data · 137 Network
 * address · 157 Large string · 347 IPv6 host config data. Every behaviour was re-derived from STOCK2's omcid (md5 5a40144b,
 * MIPS16e, `port_scoping/scripts/mips16_dis.py`); the stock2 VA is cited at each site. DATA = read from the binary / our
 * DWARF / the model JSON; INFERENCE = a design choice or a meaning not read directly.
 */
#ifndef OMCID_UNI_H
#define OMCID_UNI_H
#include "omcid.h"
#include "omcid_misc.h"

/*@ ============================================================================== LAN-port ioctls (DATA)
 * Each id = OUR drv_onu_abi751_tables.c GE() id (LAN magic 7) AND the literal stock2's omcid loads at the ioctl site
 * (SPEC_ioctl_abi.md §3 "LAN-port"; litpools cited). Sizes = our mod_onu DWARF byte_size (struct_offset.py --dump). */
#define OMCID_IOC_LAN_PORT_CFG_SET   0x80340703u /* lan_port_cfg_751 52 B; stock2 litpool 0x43f050 / 0x43f4c0 */
#define OMCID_IOC_LAN_PORT_CFG_GET   0xc0340704u /* 52 B; stock2 litpool 0x43f028 / 0x43f1a0 / 0x43f4b8 / 0x43f7a4 */
#define OMCID_IOC_LAN_PORT_ENABLE    0x80040705u /* lan_port_index 4 B; stock2 litpool 0x43f2fc */
#define OMCID_IOC_LAN_PORT_DISABLE   0x80040706u /* 4 B; stock2 litpool 0x43f258 */
#define OMCID_IOC_LAN_LOOP_CFG_SET   0x80200707u /* lan_loop_cfg 32 B; stock2 litpool 0x43f05c */
#define OMCID_IOC_LAN_LOOP_CFG_GET   0xc0200708u /* 32 B; stock2 litpool 0x43f038 */
#define OMCID_IOC_LAN_PORT_STATUS_GET 0xc0140709u /* lan_port_status 20 B; stock2 litpool 0x43f254 / 0x43f2f8 */
#define OMCID_IOC_LAN_PORT_CAP_SET   0x80240719u /* lan_port_capability_cfg 36 B; stock2 litpool 0x43f054 */
#define OMCID_IOC_LAN_PORT_CAP_GET   0xc024071au /* 36 B; stock2 litpool 0x43f014 */
#define OMCID_IOC_LAN_802_1X_AUTH_SET 0x80080725u /* {u32 lport; u32 state} 8 B; stock2 litpool 0x443600 */
#define OMCID_IOC_ONU_PORTMAP_GET    0x400c0111u /*@ onu_portmap 12 B (common magic 1 nr 0x11); SPEC_ioctl_abi D3 */

/* ours: the 10 Gb/s LAN speed, beyond the Falcon driver's enum lan_mode_speed (it ends at 5 = 2500 and 6 = UNKNOWN; Falcon
 * never reports 7). The PRX300 backend's 10GBASE-R host link (lib/gpon/prx300.h PON_HAL_LAN_SPEED_10000, asserted equal in
 * omcid_api_uni.c) in a LAN config's speed_mode and a link-state event's speed: ME 11 Sensed type 49 (G.988 10G Ethernet,
 * what MaxLinear's own omcid reports for this port) and Configuration ind 0x04 (10 Gb/s Ethernet full duplex). */
#define OMCID_LAN_SPEED_10000 7u

/* the driver structs (DATA: mod_onu DWARF, struct_offset.py --ko src_onu_r649/mod_onu.ko --dump). Native members,
 * no padding: a field read back through the struct is endian-faithful on host and mips. */
struct lan_port_cfg_751 {        /* 52 B */
	u32 index;
	u32 uni_port_en;
	s32 mdio_dev_addr;
	u32 gmux_mode;
	u32 mode;                    /* 0x10 enum lan_mode_interface: 0 OFF, 14 TBI_MAC, 15 TBI_PHY */
	u32 duplex_mode;             /* 0x14 enum lan_mode_duplex: 0 AUTO, 1 FULL, 2 HALF */
	u32 flow_control_mode;
	u32 speed_mode;              /* 0x1c enum lan_mode_speed: 0 AUTO 1 10 2 100 3 200 4 1000 5 2500 (6 UNKNOWN; 7 10G:
	                              * OMCID_LAN_SPEED_10000) */
	u8  tx_clk_dly;
	u8  rx_clk_dly;
	u16 max_frame_size;          /* 0x22 */
	u32 lpi_enable;
	u32 autoneg_mode;            /* 0x28 */
	u32 invtx;
	u32 invrx;
};
struct lan_port_capability_cfg { /* 36 B */
	u32 index, full_duplex, half_duplex, mbit_10, mbit_100, mbit_1000, sym_pause, asym_pause, eee;
};
struct lan_loop_cfg {            /* 32 B */
	u32 index, mac_egress_loop_en, mii_ingress_loop_en, sgmii_ingress_loop_en, phy_ingress_loop_en,
	    phy_egress_loop_en, lan_port_ingress_loop_en, mac_swap_en;
};
struct lan_port_status {         /* 20 B */
	u32 index, mode, uni_port_en, link_status, phy_duplex;
};
struct lan_port_index { u32 index; };
/* struct lan_port_802_1x_auth_cfg {u32 lport; u32 state;} (8 B) and the dot1x update live in omcid_misc.h (one copy) */
struct onu_portmap { u8 cnt_lport; u8 map[11]; };           /* 12 B */

/* ============================================================== GPE LAN-port table (PE 67, 32 B) — DATA
 * table id 67 = PE 64 + 3 (stock2 `li a1,67` at every helper, e.g. 0x4461b2), data size 32 (`li a3,32`). Fields as
 * {data word, shift, mask} from OUR DWARF gpe_lan_port_table, each matched to the byte/bit stock2 writes: */
#define OMCID_GPE_TBL_LAN_PORT   67u
#define OMCID_GPE_SZ_LAN_PORT    32u
#define LP_VALID           0, 31, 0x1u    /*@ stock2 @0x446674: data byte 0 bit 7 */
#define LP_QUEUE_MARKING   2,  0, 0x7u    /*@ stock2 @0x446160: data byte 11 bits 0-2 */
#define LP_DOT1X_STATE     4, 28, 0x1u    /*@ stock2 @0x446708: data byte 16 bit 4 = (v == 0) */
#define LP_PPPOE_FILTER    4, 26, 0x1u    /*@ stock2 @0x4461f0: data byte 16 bit 2 */
#define LP_BASE_QUEUE      4,  8, 0xffu   /*@ stock2 @0x4462be: data byte 18 */
#define LP_IW_OPTION       4,  7, 0x1u    /*@ stock2 @0x44629a: data byte 19 bit 7 */
#define LP_IW_INDEX        4,  0, 0x7fu   /*@ stock2 @0x4462ac: data byte 19 bits 0-6 */
#define LP_W5_B27          5, 27, 0x1u    /*@ stock2 @0x4465fa: data byte 20 bit 3. OUR DWARF names these bits reserved_4;
                                           * INFERENCE: a 7.5.1 port-block bit (set by _disabled for an LCT port) */

/*@ the map types this group owns (stock2's own numbering, DATA: the mapper-name table @0x4a2d38.. "PPTP Eth UNI -> IDX",
 * "PPTP LCT UNI -> IDX", "PPTP LCT UNI -> Meter IDX", "VEIP -> IDX", "PPTP xDSL UNI -> IDX"; the type ids are the `li a1,N`
 * at index_get/explicit_map: 27 @0x43f34c, 28 @0x43f1c0, 30 @0x43fa9c, 31 @0x43c6d6). 27 is the shared
 * OMCI_MAP_PPTPETHUNI (ctx->api); 28/30/31 are kept here (file-static, emptied by the group's reset hook). */
enum omcid_uni_map { OMCID_UNI_MAP_LCT = 0, OMCID_UNI_MAP_VEIP, OMCID_UNI_MAP_XDSL,
		    OMCID_UNI_MAP_LCT_METER,   /*@ 29 "PPTP LCT UNI -> Meter IDX" (`li a1,29` @0x43fb96; ME 83, omcid_me_lct.c) */
		    OMCID_UNI_MAPS };

/*@ me.flags bits this group sets (DATA: stock2 keeps them in its struct me word +56): bit 0 = the ME is HIDDEN from the
 * MIB upload (set by ME 11's init when the LAN is not available @0x421eec, by ME 347's init @0x418a1a, and by the template's
 * "?" prefix — data_1v_8q.ini l.53 "? 11 0x0101 ..."). Our omcid.h keeps bit 0 for OMCI_ME_F_INITIALIZED, so the value
 * below is OURS (INFERENCE). Stock2's bit 16 = administratively LOCKED (ME 11 @0x421bf0, 264 @0x424872, 329 @0x426c76, 53,
 * 83) is written and never read: not kept (W1433 AU6) — the lock lives in the ME's own Administrative-state attribute. */
#define OMCID_ME_F_HIDDEN       0x00000100u

/* G.988 action 18 = Test (omcid.h's OMCI_ACT_TEST is 16 — that is Alarm; reported, not edited). */
#define OMCID_UNI_ACT_TEST 18u

/*@ ============================================================================== the host seam (PURE side)
 * Everything stock2's omcid does OUTSIDE the GPON driver for these classes reaches the outside through this ONE table: its
 * UCI reads (libuci in-process — DATA: stock2 imports uci_alloc_context / uci_load / uci_lookup_ptr …), its interface / /proc
 * reads, and the OLT's IP-host addressing handed to netifd. The daemon wires it (omcid_sys_uni.c, MIPS only, a constructor:
 * libuci in-process and netifd over libubus, through sysglue/); the unit test installs a recorder. A NULL hook = "failed"
 * (INFERENCE: the safe default for a pure build). OUR omcid runs no shell command and, since TASKS #675, writes NOTHING to the
 * UCI store: OMCID-FIX(ip host via netifd) in omcid_me_uni.c (stock2 saved uncommitted network.host / host6 deltas and ran
 * `ifup`; ours asks netifd for a dynamic interface — omcid_net_ops.h). */
#include "omcid_net_cfg.h"   /* the request's options (omcid_net_ops.h) and their builders; omcid_v6_fmt */
#include "base/base.h"
struct omcid_uni_host {
	void *user;
	long (*uci_get)(void *user, const char *path, char *out, u32 cap); /* `uci -q get`: value length, <0 = none */
	/* netifd's dynamic interface `name` with these options (`network add_dynamic`, replacing one of that name): 0 queued */
	int  (*net_set)(void *user, const char *name, const struct omcid_net_opt *o, u32 n);
	int  (*net_remove)(void *user, const char *name);                /* `network.interface.<name> remove`: 0 queued */
	int  (*if_hwaddr)(void *user, const char *ifname, u8 mac[6]);       /* SIOCGIFHWADDR; 0 ok */
	int  (*if_addr4)(void *user, const char *ifname, int netmask, u8 out[4]); /* SIOCGIFADDR / SIOCGIFNETMASK */
	int  (*if_ll6)(void *user, const char *ifname, u8 out[16]);         /* the interface's IPv6 link-local address */
	long (*read_file)(void *user, const char *path, char *buf, u32 cap);/* /proc/net/route, /etc/resolv.conf */
	/*@ (merge 2026-10-13: the "features" word is gone — stock2's ctx+4416, tested with 0x300 by ME 347's init @0x418a0c, IS
	 * the OMCC-version bit: omcc_version_set 0x408318 stores it there @0x408360. ONE store: omcid_omcc_supports.) */
};
/*@ netifd's `ifup` of interface `host` (its carrier back): the OLT's dynamic interfaces handed over again from THE IP host and
 * ME 347 — netifd removed them when the link went down (omcid_me_uni.c, OMCID-FIX(ip host via netifd)) */
void omcid_iphost_link_up(struct mib *mib);
/*@ THE IP HOST (omcid_me_uni.c, r684 part IH1, OMCID-FIX(one ip host)): the ONE ME 134 instance bound to the `host` interface —
 * the lowest-numbered one the OLT is shown (the MIB upload's own test) that can have an interface, else the lowest that can.
 * omcid_iphost_me: the bound instance (NULL: none); omcid_iphost_pick: the rule over the MIB as it stands (what the end of a
 * build binds); omcid_iphost_settle: that binding, at the end of every MIB build (mib_reset_ex) */
struct me *omcid_iphost_me(struct mib *mib);
struct me *omcid_iphost_pick(struct mib *mib);
void omcid_iphost_settle(struct omci_ctx *ctx, struct mib *mib);
void omcid_ip6host_link_up(struct mib *mib);
/* THE IP host's MAC (omcid_me_uni.c): the host netdev's own, as ME 134 attribute 2 reads it — the one source of ME 134's MAC and
 * of ME 47 TP type 4's destination-MAC filter. 0 = read; -1 = no host netdev (mac zeroed) */
int omcid_iphost_netdev_mac(u8 mac[6]);
void omcid_uni_host_set(const struct omcid_uni_host *h);   /* NULL = no host (every hook "failed") */
const struct omcid_uni_host *omcid_uni_host_get(void);

/* ============================================================================== omcid_api_uni.c — omci_api (PURE) */
/* the LAN portmap stock2 reads at omci_api_init (FIO_ONU_PORTMAP_GET; stored at api+15173/+15174) */
int  omci_api_uni_portmap_init(struct omci_ctx *ctx);
/* this group's private maps (28 / 30 / 31) */
int  omcid_uni_map_index_get(enum omcid_uni_map t, u32 id, u32 *idx);
int  omcid_uni_map_explicit(enum omcid_uni_map t, u32 id, u32 idx);
int  omcid_uni_map_id_remove(enum omcid_uni_map t, u32 id);
void omcid_uni_api_reset(void);
/* GPE LAN-port table helpers (PE 67) */
int omci_api_lan_port_valid_set(struct omci_ctx *ctx, u16 lan, u8 valid);               /*@ stock2 @0x446624 */
int omci_api_lan_port_w5b27_set(struct omci_ctx *ctx, u16 lan, u8 v);                    /*@ stock2 @0x4465d4 */
int omci_api_lan_port_dot1x_state_set(struct omci_ctx *ctx, u16 lan, u8 v);              /*@ stock2 @0x4466b8 */
int omci_api_lan_port_pppoe_modify(struct omci_ctx *ctx, u16 lan, u8 enable);            /*@ stock2 @0x4461a0 */
int omci_api_lan_port_queue_marking_modify(struct omci_ctx *ctx, u16 lan, u8 cm);        /*@ stock2 @0x446110 */
int omci_api_lan_port_interworking_modify(struct omci_ctx *ctx, u16 lan, u8 base_queue, u8 option, u8 index); /*@ @0x446234 */
/* PPTP Ethernet UNI (11) */
int omci_api_pptp_ethernet_uni_lan_is_available(struct omci_ctx *ctx, u16 me_id);       /*@ @0x43f08c: 1 / 0 */
int omci_api_pptp_ethernet_uni_create(struct omci_ctx *ctx, u16 me_id);                 /*@ @0x43f300 */
int omci_api_pptp_ethernet_uni_destroy(struct omci_ctx *ctx, u16 me_id);                /*@ @0x43f36c */
int omci_api_pptp_ethernet_uni_update(struct omci_ctx *ctx, u16 me_id, u8 expected_type, u8 auto_detect_cfg,
				      u8 ethernet_loopback, u16 max_frame_size, u8 dte_dce_ind, u16 pause_time,
				      u8 bridged_ip_ind, u8 pppoe_filter, u8 power_control);   /*@ @0x43f4c8 */
/*@ W1451 QQ3 (OMCID-FIX(owner outer tag size), ours): LAN port lan's programmed frame size limit = the value ME 11 attribute 8 last
 * gave it (stored and answered as the OLT set it) + extra bytes — OMCID_OUTER_TAG_BYTES while the owner's outer tag is placed at
 * the router's port (omcid_place.c size_realise), else 0. A change re-writes that port's max_frame_size alone (LAN_PORT_CFG
 * GET / SET; mod_onu's lan_port_cfg_set then skips the port set-up: only max_frame_size differs) once ME 11 has configured the
 * port; before, the next configuration carries it. 0 or the request's error */
#define OMCID_OUTER_TAG_BYTES 4u
int omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra);
int omci_api_pptp_ethernet_uni_enabled(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_ethernet_uni_disabled(struct omci_ctx *ctx, u16 me_id);
/* the router's port follows the lock of the port the OLT's services are on (omcid_me_uni.c): after a compile, and after an OLT's Set
 * of a port the model shows */
void omcid_uni_lane_follow(struct omci_ctx *ctx, struct mib *mib);
int omci_api_uni_host_link_keep(struct omci_ctx *ctx);   /* LAN_PORT_ENABLE of the host link's port at exit */
int omci_api_pptp_ethernet_uni_oper_state_get(struct omci_ctx *ctx, u16 me_id, u8 *oper);
int omci_api_pptp_ethernet_uni_sensed_type_get(struct omci_ctx *ctx, u16 me_id, u8 *sensed);
/* VEIP (329) */
int omci_api_veip_create(struct omci_ctx *ctx, u16 me_id);                              /*@ @0x43fa50 */
int omci_api_veip_destroy(struct omci_ctx *ctx, u16 me_id);                             /*@ @0x43fabc */

/* ===================================== the MAC-bridge-port legs this group fills (bodies in omcid_api_bridge.c) */
int omci_api_mac_bridge_port_config_data_ip_host(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id); /*@ tp 4 @0x43c774 */
int omci_api_mac_bridge_port_config_data_xdsl(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id,
					      u16 tp_ptr);                                   /*@ tp 7 @0x43c6c8 */
int omci_api_mac_bridge_port_config_data_veip(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id,
					      u16 tp_ptr);                                   /*@ tp 11 @0x43c71c */

/*@ ============================================================================== omcid_me_uni.c — the handlers
 * The ONU-created classes (11 / 264 / 329 / 134 / 347) are made by the MIB template through mib_me_create_ex: the class's
 * init_ex runs stock2's me_init WITH the driver (init_data laid out like me.data, the rest zero; the template's "?" prefix =
 * OMCID_MECREATE_HIDDEN), then the ME is linked; on an init failure it is shut down and freed (stock2 mib_me_create @0x40c0a6).
 * A teardown is mib_me_delete_ex (the group's shutdown runs there). */
/* refresh every get-hook attribute of this group's MEs into me.data (stock2 runs the hooks during MIB upload too) */
void omcid_uni_refresh(struct omci_ctx *ctx, struct mib *mib);
/*@ the same for ONE ME (a no-op for another group's class): the MIB snapshot runs the get hooks ME by ME, in the walk's
 * order, as stock2's mib_copy does (me_data_read @0x40b9c6) — merge 2026-10-13 */
void omcid_uni_refresh_me(struct omci_ctx *ctx, struct mib *mib, struct me *me);

#endif
