/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid.h — OUR OWN omcid (TASKS #375, the very last step): the ONE header for the compiling skeleton.
 *
 * Scope of this round (DESIGN_OMCID_BUILD.md §9 "THE SKELETON needs NONE of the decode debts"): ctx + dev_ctl +
 * the proven RX/TX ioctls + OMCI parse/build (baseline 0x0A + extended 0x0B) + a minimal MIB (ONU-Data(2),
 * ONU-G(256), ONU2-G(257)) + the me_class dispatch framework. It compiles and does a trivial Get/Set + MIB-Reset
 * round-trip against a built MIB with stub handlers. The HANDLER bodies (every provisioning ME), lib_hook
 * integration, events/PM, SW-download are LATER subsystems — stubbed here with a TODO + a DESIGN §-ref.
 *
 * The layering is FIXED (brief): transport (omcid_api.c) -> MIB + dispatch (omcid_mib.c / omcid_dispatch.c) ->
 * per-ME handlers (omcid_me_base.c) -> omci_api/dev_ctl (omcid_api.c) -> drivers. The codec (omcid_omci.c), MIB
 * (omcid_mib.c), handlers (omcid_me_base.c) and dispatch (omcid_dispatch.c) are the PURE tier (host + mips); the
 * device I/O (omcid_api.c) and the daemon loop (omcid_main.c) are MIPS-only (they issue ioctls on /dev/onu0).
 *
 * Tagging in comments: DATA = a spec offset/id or a file:line read directly; INFERENCE = a design choice of ours.
 * The ioctl ids + the ME attribute model are DATA (cited at the define); the C shape is ours (INFERENCE).
 */
#ifndef OMCID_H
#define OMCID_H

#include "base/base.h"
#include "str/str.h"
#include <sys/socket.h>

/*@ =============================================================================== the driver ioctl ABI (DATA)
 * 🔴 THE LOAD-BEARING RULE (brief; DESIGN §10 D1-D4 ✅ RESOLVED): every driver ioctl is the LIVE GE()/header
 * dispatch id, NOT the dead-450 FIO_* numbering (PROCESS 17 — those EINVAL). The three the skeleton's transport
 * needs are the OMCI RX/TX + event-enable ids, all independently confirmed by OUR gate-validated lib_hook
 * (its omio.h:51-52, until TASKS #632 step 3; src/common/omci_wire.h OMIO_IOC_* since) and W622 / DESIGN §10 / SPEC_transport_mib §1. */
#define OMCID_IOC_OMCI_SEND    0x87c00424u  /*@ DATA: FIO_GPE_OMCI_SEND; omio.h:51 OMIO_IOC_SEND; SPEC_transport §1.3 */
#define OMCID_IOC_EVENT_FIFO   0x400802c8u  /*@ DATA: FIO_ONU_EVENT_FIFO; omio.h:52 OMIO_IOC_EVENT; W622 §2 */
#define OMCID_IOC_EVENT_ENABLE 0x800402c9u  /*@ DATA: ONU_EVENT magic-2 nr 0xc9, _IOW size 4; DESIGN §10; SPEC_transport §1.2 */
#define OMCID_IOC_EVENT_GETEN  0x400402cau  /*@ DATA: nr 0xca (get-enable); SPEC_transport §1.2 — _IOR size 4 (INFERENCE on dir) */
#define OMCID_EV_OMCI          4u           /*@ DATA: the event-FIFO element id that carries an OMCI frame (W622; omio.h:53 OMIO_EV_RX) */
/*@ The device nodes (DATA: SPEC_transport_mib §1.1 / SPEC_omci_api §Architecture). */
#define OMCID_DEV_ONU   "/dev/onu0"
#define OMCID_DEV_OPTIC "/dev/optic0"

/*@ ======================================================= the GEM/T-CONT datapath provisioning ioctls (DATA)
 * 🔴 THE LOAD-BEARING RULE: each id is the LIVE dispatch id from OUR driver's drv_onu_abi751_tables.c GE()
 * table, independently matched to the 32-bit literal stock2's SHIPPED omcid loads at the ioctl() site
 * (SPEC_ioctl_abi.md §3). NEVER the dead-450 header FIO_* numbering (PROCESS 17 — those EINVAL). The SIZE
 * field of every id == OUR driver's struct sizeof, read from mod_onu DWARF (struct_offset.py --dump). */
#define OMCID_IOC_GPE_CFG_SET      0x80200401u  /* DATA: abi751 GPE nr 0x01, IOW, gpe_cfg 32 B; stock2 litpool 0x435f0c */
#define OMCID_IOC_GPE_CFG_GET      0x40200402u  /* DATA: abi751 GPE nr 0x02, IOR, gpe_cfg 32 B; stock2 litpool 0x435f08 */
#define OMCID_IOC_GPE_TCONT_CREATE 0x8008041bu  /* DATA: abi751 GPE nr 0x1b, IOW, gpe_tcont_cfg 8 B; stock2 litpool 0x441b98 */
#define OMCID_IOC_GPE_TCONT_SET    0x8010041cu  /* DATA: abi751 GPE nr 0x1c, IOW, gpe_tcont 16 B; stock2 litpool 0x441d9c */ /*@ D2 */
#define OMCID_IOC_GPE_TCONT_GET    0xc010041du  /* DATA: abi751 GPE nr 0x1d, IOWR, gpe_tcont 16 B; stock2 litpool 0x441d80 */
#define OMCID_IOC_GPE_TCONT_DELETE 0x8004041eu  /* DATA: abi751 GPE nr 0x1e, IOW, tcont_idx 4 B */
#define OMCID_IOC_GPE_GEM_PORT_ADD    0xc01c0404u /* DATA: abi751 GPE nr 0x04, IOWR, gpe_gem_port 28 B; stock2 litpool 0x43b858 */
#define OMCID_IOC_GPE_GEM_PORT_DELETE 0x80040405u /* DATA: abi751 GPE nr 0x05, IOW, gem_port_id 4 B; stock2 litpool 0x43b928 */
#define OMCID_IOC_GPE_GEM_PORT_GET    0xc01c0406u /* DATA: abi751 GPE nr 0x06, IOWR, gpe_gem_port 28 B */
#define OMCID_IOC_GPE_GEM_PORT_SET    0x801c045cu /* DATA: abi751 GPE nr 0x5c, IOW, gpe_gem_port 28 B; stock2 litpool 0x43b868 */

/*@ ================================================ the MAC-bridge group's ioctls (handler group 2, TASKS #375) (DATA)
 * The bridge, bridge-port, p-mapper, learning-limitation, DSCP and DS/US GEM-port tables are all programmed through the
 * GENERIC GPE table-entry pair (SPEC_ioctl_abi.md §3 "bridge-port / tables": stock2 never emits the dedicated
 * FIO_GPE_BRIDGE_PORT_CFG_SET/GET). Each id below = OUR drv_onu_abi751_tables.c GE() id AND the literal stock2's omcid
 * loads at the ioctl site (litpool VA cited). The driver copies 84 B in for SET and 48 B in / 84 B out for GET (GE()
 * size_in/size_out); our omci_api passes the whole 84-B gpe_table_entry either way. */
#define OMCID_IOC_GPE_TABLE_ENTRY_SET 0x80540500u /* DATA: abi751 GPE_TABLE nr 0x00, IOW 84 B; stock2 table_write litpool 0x444224 */
#define OMCID_IOC_GPE_TABLE_ENTRY_GET 0xc0540501u /* DATA: abi751 GPE_TABLE nr 0x01, IOWR 84 B (in 48); stock2 table_read litpool 0x444160 */
#define OMCID_IOC_GPE_AGING_TIME_SET  0x8004051bu /* DATA: abi751 GPE_TABLE nr 0x1b, IOW, sce_aging_time 4 B; stock2 litpool 0x43d98c */

/*@ GPE table ids (DATA: OUR drv_onu_resource_gpe_tables.h + GPE_TABLE_PE_MIN_ID 64 / GPE_TABLE_COP_OFFSET 3, each matched to
 * the `li a1,<id>` stock2's omcid passes to table_read @0x4440c0 — the stock2 site is cited). id >= 64 = a PE (firmware)
 * table: table_read sets instance 1, table_write instance 0x3F; a COP table uses instance 0 (stock2 0x4440ea-f6 /
 * 0x444192-a2, = 4.5.0 table_read/table_write). */
#define OMCID_GPE_PE_TABLE_MIN          64u
#define OMCID_GPE_TBL_LEARNING_LIMIT    11u  /* (COP_FWD 1 << 3) | 3; stock2 0x444978 (learning_limitation_modify) */
#define OMCID_GPE_TBL_DS_GEM_PORT       25u  /* (COP_TBL 3 << 3) | 1; stock2 0x4451ce (gem_port_interworking_modify) */
#define OMCID_GPE_TBL_US_GEM_PORT       33u  /* (COP_MSF 4 << 3) | 1; stock2 0x4457c0 (gem_port_us_info_get) */
#define OMCID_GPE_TBL_BRIDGE_PORT       65u  /* PE 64 + 1; stock2 0x445486 (bridge_port_count_get), 0x44554c (bridge_port_add) */
#define OMCID_GPE_TBL_PMAPPER           66u  /* PE 64 + 2; stock2 0x446926 (pmapper_add) */
#define OMCID_GPE_TBL_DSCP_DECODING     70u  /* PE 64 + 6; stock2 0x446b40 (dscp_profile_add) */
#define OMCID_GPE_TBL_BRIDGE            76u  /* PE 64 + 12; stock2 0x4445d2 (bridge_init), 0x4447ba (bridge_get) */
/* the data-size argument each caller hands table_read/table_write (DATA: the `li a3,<n>` at each stock2 call above;
 * = sizeof the driver's table struct, DWARF byte_size) */
#define OMCID_GPE_SZ_LEARNING_LIMIT  4u
#define OMCID_GPE_SZ_DS_GEM_PORT    16u
#define OMCID_GPE_SZ_US_GEM_PORT     8u
#define OMCID_GPE_SZ_BRIDGE_PORT    16u
#define OMCID_GPE_SZ_PMAPPER        12u
#define OMCID_GPE_SZ_DSCP_DECODING   1u
#define OMCID_GPE_SZ_BRIDGE         32u
/*@ resource bounds (DATA: OUR drv_onu_resource.h ONU_GPE_MAX_BRIDGES 8 (= the 3-bit bridge_index field) and
 * ONU_GPE_MAX_BRIDGE_PORT 126; drv_onu_resource_gpe_tables.h ONU_GPE_PMAPPER_TABLE_SIZE 32; stock2 mac_bridge_data_set
 * `sltiu a1,8` @0x43da32; the 16-slot bridge flooding list, stock2 bridge_get loop `cmpi s0,16` @0x4447d2) */
#define OMCID_GPE_MAX_BRIDGES        8u
#define OMCID_GPE_PMAPPER_TABLE_SIZE 32u
#define OMCID_BRIDGE_FLOOD_SLOTS    16u  /* OMCI_API_MAX_BRIDGE_PORT: egress_bridge_port_index0..15 */
#define OMCID_GPE_MAX_UNI            4u  /*@ ONU_GPE_MAX_UNI (stock2 flooding_modify `sltiu s0,4` @0x44432e) */

/* ======================================================= the driver structs these ioctls carry (DATA: DWARF)
 * Field order + width are read from OUR mod_onu DWARF (struct_offset.py --ko mod_onu --dump <name>); every member
 * is a native uint32_t, so the struct is byte-for-byte the driver's __PACKED__ layout with NO padding, and a
 * native read-back in the unit test is endian-faithful on host AND mips (no big-endian re-interpretation). */
struct gpe_tcont_cfg {   /*@ 8 B — GPE_TCONT_CREATE (DATA: DWARF gpe_tcont_cfg byte_size=8; ⚠ the MrLenin 4.5.0
                          * header's `_reserved[2]` making it 16 B is REFUTED by the ioctl size 8 AND the DWARF) */
	u32 epn;         /* 0x00 egress port number = me_id & 0xff (DATA: stock2 omcid 0x441b78 sw a1[zeb]) */
	u32 policy;      /* 0x04 scheduling policy (0 is coerced to 1; DATA: stock2 omcid 0x441b7a-7e) */
};
struct gpe_tcont {       /* 16 B — GPE_TCONT_SET/GET (DATA: DWARF gpe_tcont byte_size=16) */
	u32 tcont_idx;        /* 0x00 T-CONT index == the related T-CONT ME id (DATA: DWARF comment) */
	u32 alloc_id;         /* 0x04 allocation ID */
	u32 reg_egress_port;  /* 0x08 regular egress port = me_id & 0xff (DATA: stock2 omcid 0x441d26 zeb) */
	u32 pre_egress_port;  /* 0x0c preempting egress port */
};
struct gpe_gem_port {    /* 28 B — GPE_GEM_PORT_ADD/GET/SET (DATA: DWARF gpe_gem_port byte_size=28) */
	u32 gem_port_id;      /* 0x00 */
	u32 gem_port_index;   /* 0x04 gpix (driver-assigned) */
	u32 gem_port_is_omci; /* 0x08 */
	u32 gem_port_is_mc;   /* 0x0c */
	u32 data_direction;   /* 0x10 1=US, 2=DS, 3=both (enum gpe_direction; bitmask per 4.5.0) */
	u32 gem_port_enable;  /* 0x14 */
	u32 encryption_enable;/* 0x18 */
};
struct gpe_cfg {         /* 32 B — GPE_CFG_GET/SET (DATA: DWARF gpe_cfg byte_size=32) */
	u32 gem_blk_len;          /* 0x00 */
	u32 gem_payload_size_max; /* 0x04 the sole attribute GAL-Ethernet-profile drives */
	u32 pdu_size_max_eth;     /* 0x08 */
	u32 pdu_size_max_omci;    /* 0x0c */
	u32 pdu_size_max_ip;      /* 0x10 */
	u32 pdu_size_max_mpls;    /* 0x14 */
	u32 dbru_dbg_mode;        /* 0x18 */
	u32 aging_time;           /* 0x1c */
};
#define OMCID_GEM_PAYLOAD_SIZE_MAX 4095u  /* DATA: 4.5.0 gal_ethernet_profile gn_gem_payload_size_max cap */

/*@ 84 B — GPE_TABLE_ENTRY_SET/GET (DATA: DWARF gpe_table_entry byte_size=84: id@0 instance@4 index@8 nil@0xc
 * data@0x10 (32 B, union gpe_table_data) hashdata@0x30 (32 B) result@0x50). Every table struct in the data union is a
 * __PACKED__ big-endian BITFIELD struct; we never declare those bitfields (a C bitfield's layout is the compiler's and
 * the host is little-endian) — a field is addressed as {32-bit data word, shift, mask}, read from OUR mod_onu DWARF with
 * `./struct_offset.py --ko <mod_onu.ko> --dump <table>` (the `BE u32 @0xW >> S & M` column). A native u32 word holds the
 * same VALUE on host and mips, so a test that reads fields back through gte_get is endian-faithful. */
struct gpe_table_entry {
	u32 id;
	u32 instance;
	u32 index;
	u32 nil;
	u32 data[8];
	u32 hashdata[8];
	u32 result;
};
/*@ field = (data word, shift, mask): pass as gte_get(e, FIELD) — a FIELD macro expands to the three arguments.
 * gpe_bridge_port_table (16 B; DATA: struct_offset --dump gpe_bridge_port_table, 2026-10-13) */
#define BP_VALID              0, 31, 0x1u
#define BP_TP_TYPE            0,  8, 0x3u
#define BP_TP_POINTER         0,  0, 0xffu
#define BP_METER_ID_EGRESS    1,  7, 0x1ffu
#define BP_METER_ID_INGRESS   2, 23, 0x1ffu
#define BP_EGRESS_COLOR       3, 28, 0x7u
#define BP_INGRESS_COLOR      3, 25, 0x7u
#define BP_BRIDGE_INDEX       3, 16, 0x7u
#define BP_FORWARDING_METHOD  3, 12, 0xfu
#define BP_UMC_FLOOD_DIS_IPV6 3, 10, 0x1u
#define BP_METER_EGRESS_EN    3,  9, 0x1u
#define BP_LOCAL_SWITCHING    3,  8, 0x1u
#define BP_METER_INGRESS_EN   3,  5, 0x1u
#define BP_UMC_FLOOD_DIS      3,  4, 0x1u
#define BP_UUC_FLOOD_DIS      3,  3, 0x1u
#define BP_LEARNING_EN        3,  0, 0x1u
/* gpe_bridge_table (32 B): egress_bridge_port_index<i> = word 5 - i/4, shift (i%4)*8, 7 bits (gte_bridge_egress_*) */
#define BR_FLOODING_EN        6, 16, 0xffffu
/* gpe_learning_limitation_table (4 B) */
#define LL_LEARNING_LIMIT     0, 16, 0xffffu
/* gpe_ds_gem_port_table (16 B): bridge_port_index<i>, i<4: word 0, shift i*8; 4<=i<8: word 1, shift (i-4)*8; 7 bits */
#define DSG_INGRESS_COLOR     2, 26, 0x7u
#define DSG_VALID             3, 31, 0x1u
#define DSG_GEM_PORT_TYPE     3, 20, 0x1u
#define DSG_LAN_PORT_INDEX    3, 17, 0x7u
#define DSG_MAX_BRIDGE_INDEX  3, 12, 0x7u
#define DSG_INTERWORKING_OPT  3,  0, 0x7u
/* gpe_us_gem_port_table (8 B) */
#define USG_QUEUE_MARKING     0, 22, 0x7u
#define USG_VALID             1, 31, 0x1u
/* gpe_pmapper_table (12 B): itp_id<i>, i<4: word 2, shift i*8; 4<=i<8: word 1, shift (i-4)*8; 8 bits */
#define PM_VALID              0, 31, 0x1u
#define PM_UNMARKED_OPT       0, 30, 0x1u
#define PM_DEFAULT_PCP        0,  3, 0x7u
#define PM_DSCP_TABLE_PTR     0,  0, 0x7u
/* gpe_dscp_decoding_table (1 B, u8 bitfields: the byte is the top byte of data word 0) */
#define DSCP_COLOR            0, 28, 0x3u
#define DSCP_DE               0, 27, 0x1u
#define DSCP_PCP              0, 24, 0x7u

static inline u32 gte_get(const struct gpe_table_entry *e, u32 w, u32 shift, u32 mask)
{
	return (e->data[w] >> shift) & mask;
}
static inline void gte_set(struct gpe_table_entry *e, u32 w, u32 shift, u32 mask, u32 v)
{
	e->data[w] = (e->data[w] & ~(mask << shift)) | ((v & mask) << shift);
}
/* indexed fields (DATA: the DWARF dumps cited above) */
static inline u32 gte_bridge_egress_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, 5 - i / 4u, (i % 4u) * 8u, 0x7fu); }
static inline void gte_bridge_egress_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, 5 - i / 4u, (i % 4u) * 8u, 0x7fu, v); }
static inline u32 gte_dsg_bp_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, i / 4u, (i % 4u) * 8u, 0x7fu); }
static inline void gte_dsg_bp_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, i / 4u, (i % 4u) * 8u, 0x7fu, v); }
static inline u32 gte_pm_itp_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, 2 - i / 4u, (i % 4u) * 8u, 0xffu); }
static inline void gte_pm_itp_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, 2 - i / 4u, (i % 4u) * 8u, 0xffu, v); }

/*@ =========================================================== the omci_api mapper + bridge-group state (in ctx)
 * The mapper binds an ME instance id to a driver resource index (DATA shape: 4.5.0 omci_api_mapper.c — id_map takes the
 * LOWEST free index in [min,max], explicit_map pins one, index_get misses with OMCI_API_NOT_FOUND = -2; stock2 omcid
 * index_get @0x434de0, id_map @0x434be0, explicit_map @0x434ac0, id_remove @0x4352a0, index_remove @0x435498). The map
 * TYPE numbering is the daemon's own (stock2 uses 1/10/16/42/... — internal, never on a wire), so ours is an enum. */
#define OMCI_API_SUCCESS     0
#define OMCI_API_ERROR     (-1)   /* DATA: 4.5.0 include/omci_api.h enum omci_api_return */
#define OMCI_API_NOT_FOUND (-2)
enum omci_map_type {
	OMCI_MAP_MACBRIDGE = 0,      /* ME 45 -> bridge index 0..7 (stock2 type 10) */
	OMCI_MAP_MACBRIDGEPORT,      /* ME 47 -> bridge-port index 0..max_bridge_port-1 (stock2 type 1; 0..87) */
	OMCI_MAP_DOT1PMAPPER,        /* ME 130 -> p-mapper table row 0..31 (stock2 type 16) */
	OMCI_MAP_GEMITP_GPIX,        /* ME 266 -> GEM port index (gpix), explicit (stock2 type 42) */
	OMCI_MAP_PPTPETHUNI,         /* ME 11 -> LAN port 0..3 (stock2 type 27) — filled by the UNI group (not yet) */
	OMCI_MAP_TRAFFDESCR,         /* ME 280 -> meter index (stock2 type 24) — filled by the QoS group (not yet) */
	OMCI_MAP_BP_INGRESS_METER,   /* ME 47 -> ingress meter (stock2 type 13) — filled by the QoS group (not yet) */
	OMCI_MAP_BP_EGRESS_METER,    /* ME 47 -> egress meter (stock2 type 14) — filled by the QoS group (not yet) */
	OMCI_MAP_TYPES
};
/*@ W874 (port_scoping/a4_specs/W874_omcid_bounds.md §3.6): the pairs one map holds. stock2's mapper mallocs one item per pair
 * (@0x43481e, "Not enough memory for new mapper item") with no count limit; what bounds a map is its INDEX space — id_map takes a
 * free index of the type's range, explicit_map refuses a used one — and the driver behind it. 256 = the largest index space any
 * map type has on the 7.5.1 driver (DATA, oracle mod_onu.ko): GEM port index < 256 (types 42 GEM IWTP -> gpix and 19 GEM CTP ->
 * id<<16|gpix: ictrlg_gpix_free_get / gpe_gem_port_add 0x29118 answer -3011 past 255), 256 meters (types 13 / 14 / 20 / 21:
 * gpe_meter_create 0x27178 steps index 0, 2, … 510 — `addiu $20,$zero,0x200` @0x271b8 — then -3011), PQ / TBS 0..255 (type
 * 48), bridge ports <= the capability (88, type 1), T-CONTs 32, TDs 33, bridges 8, p-mappers 32, LAN ports <= 5. So a map's count
 * reaches its index space's end (the same "no free key" / driver error as stock2) before this cap. Until W874 it was 128: the
 * 129th GEM IWTP / GEM CTP / meter of a direction was refused where the driver still had room. OMCID-FIX(map pairs 256) */
#define OMCID_MAP_CAP 256u
struct omci_map {
	u32 n;                        /* live pairs */
	u32 id[OMCID_MAP_CAP];
	u32 idx[OMCID_MAP_CAP];
};
/*@ per-bridge data (DATA: stock2 mac_bridge_data_set @0x43da20 stores 5 bytes at ctx+5264 + idx*6, direction at +5269 —
 * the 4.5.0 file-static onu_mac_bridge_data[] moved into the ctx) */
struct omci_bridge_data {
	u8 learning_ind;
	u8 port_bridging_ind;
	u8 unknown_mac_discard;
	u8 mac_learning_depth;
	u8 valid;
	u8 direction;
};
/*@ DSCP->P-bit profiles (DATA: stock2 dscp_profile_create @0x4330a0: 8 x {u8 refcount; u8 map[24]} at ctx+4456, pcp[8][64]
 * at ctx+4656 — 4.5.0 omci_api.c:1169 ctx->dscp_prio_map/ctx->pcp) */
#define OMCID_DSCP_PROFILES 8u
struct omci_dscp_profile {
	u8 ref;
	u8 map[24];
};
/*@ ---- the QoS group's omci_api state (handler group "qos", TASKS #375: ME 277/278/280 + group 1's deferred legs) ----
 * Appended to struct omci_api_state (below) so the base group's MIB-Reset hook (omci_api_mapper_reset, a memset of
 * ctx->api) empties it with everything else. Field meanings, the stock2 offsets they mirror and the code that uses them:
 * omcid_qos.h / omcid_api_qos.c. */
#define OMCID_QOS_TD_MAX       64u   /*@ DATA: stock2 TD update `sltiu v0,64` @0x44222e (ctx+5312 + idx*152) */
#define OMCID_QOS_TD_SLOTS     32u   /*@ DATA: the 32 meter / 32 shaper slots per TD (`cmpi a0,32` @0x4422f4/0x442368) */
#define OMCID_QOS_GEM2PQ_MAX   64u   /*@ DATA: map_gem2pqueue 64 x 6 B at omci ctx+2030 (memset 384 @0x417af0) */
struct omci_qos_td {                 /* DATA: stock2 TD record, 152 B at api ctx+5312 + idx*152 (offsets in comments) */
	u8  valid;                   /*@ +0  (sb 1 @0x442294; 0 at destroy @0x4424d0) */
	u32 cir, pir, cbs, pbs;      /* +4 +8 +12 +16 (bytes/s and bytes, as the ME handler passes them) */
	u8  color_mode;              /* +20 (meter color_aware) */
	u8  meter_type;              /* +21 (meter / shaper mode) */
	u8  meter_idx[OMCID_QOS_TD_SLOTS], meter_en[OMCID_QOS_TD_SLOTS];    /* +24: {u8 index, u8 enable} x 32 */
	u8  shaper_idx[OMCID_QOS_TD_SLOTS], shaper_en[OMCID_QOS_TD_SLOTS];  /* +88: {u8 index, u8 enable} x 32 */
};
struct omci_qos_gem2pq {             /* DATA: one map_gem2pqueue entry, 6 B: pqueue_id@0, gem_port_id@2, mapped@4 */
	u16 pqueue_id;
	u16 gem_port_id;
	u8  mapped;
};
struct omci_qos_state {
	struct omci_qos_td td[OMCID_QOS_TD_MAX];
	/*@ the id<->index maps this group adds (stock2 mapper types in brackets; ranges from stock2's mapper table @0x492b20) */
	struct omci_map tcont;       /* ME 262 -> T-CONT index 0..31          [type 0]  */
	struct omci_map gemctp;      /* ME 268 -> gem_port_id<<16 | gpix      [type 19] */
	struct omci_map ds_meter;    /* ME 268 -> DS GEM meter index          [type 20] */
	struct omci_map us_meter;    /* ME 268 -> US GEM meter index          [type 21] */
	struct omci_map pq_tbs;      /* ME 277 (US) / 0x80 -> token-bucket shaper index 0..255 [type 48] */
	struct omci_qos_gem2pq gem2pq[OMCID_QOS_GEM2PQ_MAX];
	u8 ani_pcp_enabled;          /*@ DATA: the static byte @0x4a34dc (ME 268, traffic management option 2) */
};
struct omci_api_state {
	struct omci_map map[OMCI_MAP_TYPES];
	struct omci_bridge_data bridge[OMCID_GPE_MAX_BRIDGES];
	struct omci_dscp_profile dscp[OMCID_DSCP_PROFILES];
	u8 pcp[OMCID_DSCP_PROFILES][64];
	/*@ drop-precedence colour marking per LAN port (DATA: stock2 omci_api_priority_queue_drop_precedence_color_marking_get
	 * @0x43ff0c reads ctx+15040 (US) / ctx+15044 (DS) + lan, lan < 4). Written by the priority-queue ME (277, the QoS
	 * group — not yet); 0 until then. */
	u8 color_marking_us[OMCID_GPE_MAX_UNI];
	u8 color_marking_ds[OMCID_GPE_MAX_UNI];
	/*@ OURS (OMCID-FIX(dscp profile ref), omcid_api_bridge.c): the DSCP profile reference each p-mapper row holds, +1
	 * (0 = none) — stock keeps no such record (see the fix's comment). */
	u8 pmapper_dscp_ref[OMCID_GPE_PMAPPER_TABLE_SIZE];
	/* the QoS group's state (struct omci_qos_state above; omcid_api_qos.c) */
	struct omci_qos_state qos;
};

/*@ =============================================================================== OMCI wire constants (DATA)
 * Message byte 3 = Device Identifier: 0x0A baseline, 0x0B extended (omio.h:75-76; SPEC_transport §2.3).
 * The MT byte: bit7 DB, bit6 AR, bit5 AK, bits4-0 action (omio.h:77-79; SPEC_transport §2.1). */
#define OMCI_DEV_BASELINE 0x0Au
#define OMCI_DEV_EXTENDED 0x0Bu
#define OMCI_MT_DB     0x80u
#define OMCI_MT_AR     0x40u
#define OMCI_MT_AK     0x20u
#define OMCI_MT_ACTION 0x1Fu

/*@ The action/message-type codes we route (DATA: SPEC_transport §2.2 table + omio.h:80-88). */
#define OMCI_ACT_CREATE          4u
#define OMCI_ACT_DELETE          6u
#define OMCI_ACT_SET             8u
#define OMCI_ACT_GET             9u
#define OMCI_ACT_GET_ALL_ALARMS  11u
#define OMCI_ACT_GET_ALL_ALARMS_NEXT 12u
#define OMCI_ACT_MIB_UPLOAD      13u
#define OMCI_ACT_MIB_UPLOAD_NEXT 14u
#define OMCI_ACT_MIB_RESET       15u
#define OMCI_MT_ALARM            16u   /* ONU -> OLT (outbound only) */
#define OMCI_MT_AVC              17u   /* ONU -> OLT (outbound only) */
#define OMCI_ACT_TEST            18u   /*@ G.988 Test (was 16 = Alarm until 2026-10-13; stock2's records hold test at [18]) */
#define OMCI_ACT_SW_DL_START     19u
#define OMCI_ACT_SW_DL_SECTION   20u
#define OMCI_ACT_SW_DL_END       21u
#define OMCI_ACT_SW_ACTIVATE     22u
#define OMCI_ACT_SW_COMMIT       23u
#define OMCI_ACT_SYNC_TIME       24u
#define OMCI_ACT_REBOOT          25u
#define OMCI_ACT_GET_NEXT        26u
#define OMCI_MT_TEST_RESULT      27u   /* ONU -> OLT (outbound only) */
#define OMCI_ACT_GET_CURRENT     28u
#define OMCI_ACT_SET_TABLE       29u
#define OMCI_ACTION_MIN          4u   /*@ DATA: a request's action must be in 4..29 (SPEC §2.1 "4..28" + set-table 29) */
#define OMCI_ACTION_MAX          29u
#define OMCI_ACTIONS_NUM         32u  /* the 5-bit action space; actions[] is indexed by (mt & 0x1F) */

/*@ Baseline frame geometry (DATA: G.988 baseline; omio.h traces + SPEC_transport §2.3/§3).
 *   bytes 0-1 TCI | 2 MT | 3 device-id | 4-5 class | 6-7 instance | 8-39 content (32 B) |
 *   40-43 trailer 00 00 00 28 | 44-47 MIC (CRC-32 over bytes 0..43). */
#define OMCI_BASELINE_LEN     48u
#define OMCI_HDR_LEN          8u
#define OMCI_BASELINE_CONTENT 32u   /* content bytes 8..39 */
#define OMCI_BASELINE_TRAILER 0x00000028u  /* bytes 40..43 */
#define OMCI_MIC_LEN          4u
/* Baseline Get response: content[0]=result, content[1..2]=mask, content[3..27]=values (<=25 B),
 * content[28..29]=optional-attr mask, content[30..31]=attr-exec mask (DATA: omio.h:542-544). */
#define OMCI_BASELINE_GET_VALUES_MAX 25u
/*@ Extended frame (DATA: SPEC_transport §2.3): bytes 8-9 = content length (BE), content at byte 10, MIC = last 4. */
#define OMCI_EXT_HDR_LEN      10u
#define OMCI_EXT_CONTENT_MAX  1980u /*@ OMCI_SEND struct is 1984 B (DESIGN §10); headroom for an extended body */
#define OMCI_FRAME_MAX        (OMCI_EXT_HDR_LEN + OMCI_EXT_CONTENT_MAX + OMCI_MIC_LEN)

/*@ =============================================================================== result / reason codes (DATA)
 * G.988 Table 11.2.2-1 omcid result-reason (SPEC_transport §4.2 OMCI_MR_*; omio.h:200 "low nibble"). */
enum omci_result {
	OMCI_MR_OK              = 0,  /* command processed successfully */
	OMCI_MR_PROC_ERR        = 1,  /* command processing error */
	OMCI_MR_NOT_SUPPORTED   = 2,  /* command not supported */
	OMCI_MR_PARAM_ERR       = 3,  /* parameter error */
	OMCI_MR_UNKNOWN_ME      = 4,  /* unknown managed entity (class not supported) */
	OMCI_MR_UNKNOWN_ME_INST = 5,  /* unknown managed entity instance */
	OMCI_MR_DEVICE_BUSY     = 6,  /* device busy */
	OMCI_MR_INSTANCE_EXISTS = 7,  /* instance exists */
	OMCI_MR_ATTR_FAILED     = 9   /* attribute(s) failed or unknown */
};
/*@ a handler's "send NO reply" (an AR=0 Download Section, stock2 0x42374e returns before writing one): outside every G.988
 * result (0..9); msg_handle drops the frame (moved here from omcid_swimage.h at the merge, 2026-10-14) */
#define OMCI_RESULT_NO_REPLY ((enum omci_result)0x100)

/* =============================================================================== the decoded OMCI message (codec)
 * omcid_omci.c decodes the wire into this (native fields; pointers reference the caller's buffer). The wire is
 * big-endian; the codec is endian-independent so the host test (little-endian) is faithful. */
struct omci_msg {
	u16 tci;
	u8  mt;            /* raw MT byte, flags included */
	u8  dev_id;        /* 0x0A or 0x0B */
	u16 class_id;
	u16 instance;
	u8  action;        /* mt & OMCI_MT_ACTION */
	bool ar, ak, db;
	bool extended;
	const u8 *content; /* -> content start (baseline: byte 8; extended: byte 10) */
	u16 content_len;   /* usable content bytes (baseline: 32; extended: the length field) */
	/*@ (framework, 2026-10-13) the frame's trailing CRC-32 did not match. NOT a drop: stock2's omcid never checks the
	 * MIC on receive (DATA: msg_handle @0x4095b8 has no CRC test; the harness's bad-MIC control is answered) — the
	 * flag only feeds a diagnostic counter (ctx->run.mic_bad). A baseline frame shorter than 48 B has no MIC: false. */
	bool mic_bad;
};

/* The response builder. Handlers write result + attribute bytes into content[]; omci_rsp_finalize lays out the
 * frame (header, trailer, MIC) for the format the request used. */
struct omci_rsp {
	u16 tci;
	u8  mt;            /* response MT (action | AK), AR cleared */
	u8  dev_id;        /* mirrors the request (0x0A/0x0B) */
	u16 class_id;
	u16 instance;
	bool extended;
	u8  content[OMCI_EXT_CONTENT_MAX];
	u32 clen;          /* content bytes staged so far */
	bool overflow;     /* a put that did not fit latched this (checked once at finalize) */
};

/* ============================================================== the MIB (class array -> sorted instance list) */
#define OMCID_ME_DATA_MAX  400u   /*@ attribute bytes per ME (slack over stock2's OMCI_ME_DATA_SIZE_MAX 376 — DATA: mib_create
                                   * @0x40ca00 `sltiu a3,377` rejects a class data size > 376; the template parser memsets
                                   * 376 B @0x403dcc; the widest model class is 157 Large string, 376 B, and gen_model.py
                                   * refuses a class over 376). TASKS #632 N2.5: 384 -> 400 = a registered virtual class's
                                   * largest image (16 attributes x 25 bytes, the rule language's RL_VIRT_BYTES_MAX;
                                   * omcid_vclass.c). Table attributes (171 rx table, 309 ACLs) are a group's own storage. */
#define OMCID_MIB_POOL     512u   /*@ instance nodes in struct mib's STATIC part (no heap). stock2's live MIB held 112 MEs (cap5 `md`).
                                   * W874: NOT a bound — stock2 mallocs every ME with no count limit (mib_me_create @0x40bf00); the
                                   * nodes past these grow in omcid_pool.h chunks under the memory floor (omcid_mib.c pool_alloc,
                                   * OMCID-FIX(mib nodes under the memory floor)). Index n >= OMCID_MIB_POOL is a grown node. */
#define OMCID_MIB_ALARM_WORDS 5u  /* the alarm record's room in each MIB node: 40 B (omcid_alarm.c asserts it fits) */
#define OMCID_MODULE_CLASSES_MAX 129u   /* the MODULE's own classes — every handler group's (its persona-gated
                                   * capabilities included) and stock2's model's, by number: 101 (2026-12), omcid_test_rows.c
                                   * t_mib_classes_bound counts the union and holds it to this */ /*@ W1334 part M33 (D3) */
#define OMCID_MIB_CLASSES  673u   /* registered classes: A MODEL CAN NEVER COST THE MODULE A CLASS — a model's classes
                                   * of its own (one table document's entries, OMCID_LIB_TABLE_CLASSES_MAX, and the model's own,
                                   * OMCID_LIB_CLASSES_MAX: every one may be a number omcid lacks, and they register FIRST) beside the
                                   * module's own (OMCID_MODULE_CLASSES_MAX): 512 + 32 + 129, asserted in omcid_mib.c. A class is
                                   * looked up by binary search over the classes REGISTERED (mib_class_lookup), so the room costs no
                                   * request time; it costs struct mib 12 bytes a slot on the unit (417 slots: 5,004 bytes, once) */ /*@ W1334 part M33, D3 */

struct me {
	u16 class_id;
	u16 instance;
	const struct me_class *cls;
	u32 flags;                    /* ME-private provisioning state (OMCI_ME_F_*); 0 on create (memset) */
	u8  data[OMCID_ME_DATA_MAX];  /* attribute store, laid out by the class's me_attr offsets */
	u8  origin;
	u16 held;                     /* the attributes (mask bits) the MIB build stored but kept from the hardware (omcid_me_hold) */
};
/*@ TASKS #632 N1.0 (DESIGN_N1_UBUS_API §3.3): the origin of the work in progress (struct mib.origin) — stamped into every ME
 * it creates (me.origin) and carried by each mib.change event. The ubus API names them (omcid_ubusapi.c g_origin_name). */
enum { OMCID_ORIGIN_ONU = 0, OMCID_ORIGIN_TEMPLATE, OMCID_ORIGIN_OLT, OMCID_ORIGIN_CLI, OMCID_ORIGIN_POLICY, OMCID_ORIGIN_N };
/*@ OMCID_ORIGIN_POLICY ("policy"): omcid's own placement — the overlay's writes, LOCAL creates and deletes (omcid_overlay.c,
 * TASKS #672 Part 1). From TASKS #632 N2.4 to #672 it was the recipe executor's. The overlay never asks for a MIB rebuild, so
 * omcid.json's mib_state.resets has no `policy` member (W1224: removed with `api` / `simulate`, whose origins went with
 * the ubus methods in W906; the recording's origin codes, omci_log.h, follow this list). */
/* who asked for a MIB rebuild (mib.last_reset_by): the origin of the moment, or the start / a re-registration */
enum { OMCID_RESET_BY_ORIGIN = 0, OMCID_RESET_BY_START = OMCID_ORIGIN_N, OMCID_RESET_BY_REREGISTER, OMCID_RESET_BY_N };
/* me.flags bits. INITIALIZED = the first me_update ran (drives the T-CONT create-vs-update split, SPEC_me_handlers
 * first me_update -> omci_api_tcont_create(policy); later -> the set / delete on alloc_id, omcid_me_datapath.c). */ /*@ §262 */
#define OMCI_ME_F_INITIALIZED 0x1u

/*@ vtable (DATA: SPEC_transport §4.1 struct me_class). The skeleton populates class_id/name/attrs/data_size/init
 * + actions[]; shutdown/validate/update/tbl_ops are carried as fn-ptrs (NULL here) to keep the stock shape. */
struct mib;
struct omci_ctx;   /* forward: the typedefs below take a ctx pointer; the full definition is near the end */
typedef enum omci_result (*me_action_fn)(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp);
typedef void (*me_init_fn)(struct mib *mib, struct me *me);
typedef void (*me_shutdown_fn)(struct mib *mib, struct me *me);
/* validate (DATA shape: 4.5.0 me_validate(context, me_class, &exec_mask, data), run by the generic Create/Set handlers on
 * the CANDIDATE attribute data before it is stored): set a bit in *exec_mask for each attribute that fails; return
 * OMCI_MR_OK unless the check itself could not run. dp_create/dp_set (omcid_me_datapath.c) honour it: a failed
 * set-by-create (Create) or requested (Set) attribute -> PARAM_ERR + the attribute execution mask, nothing applied. */
typedef enum omci_result (*me_validate_fn)(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
typedef enum omci_result (*me_update_fn)(struct omci_ctx *ctx, struct mib *mib, struct me *me);

struct me_attr {
	u8  number;   /* OMCI attribute number (1..16); attribute n selects mask bit (0x8000 >> (n-1)) */
	u8  size;     /* bytes in the data store */
	u16 offset;   /* offset into me.data[] */
	u8  readable; /* 1 if a Get may return it (prop position 0 'R') */
	u8  writable; /* 1 if a Set may write it (prop position 1 'W') */
	const char *name;
};

struct me_class {
	u16 class_id;
	const char *name;
	const struct me_attr *attrs;
	u8  nattr;
	u16 data_size;              /* sum of the attribute sizes */
	u16 sbc_mask;               /* set-by-create attribute mask: bit for attr n = 0x8000>>(n-1); DATA: model prop 'S'.
	                             * The CLASS's own; a Create's content is read by dp_sbc_layout (the accessor, which
	                             * reads this where no class table in force states the class). 0 for non-creatable
	                             * classes. */
	me_init_fn     init;        /* set defaults on Create / MIB build */
	me_shutdown_fn shutdown;    /* TODO (later): tear down the driver resource on Delete (SPEC_me_handlers) */
	me_validate_fn validate;    /* candidate-data check run by dp_create/dp_set (NULL = none); first user: ME 130 */
	me_update_fn   update;      /* TODO (later): the hardware-driving hook via omci_api (SPEC_me_handlers) */
	me_action_fn   actions[OMCI_ACTIONS_NUM];
	/*@ APPENDED (VLAN group, 2026-10-13): the table-attribute hooks — table copy, mask-aware update, MCC table ops (stock
	 * me_class +0x610/+0x60c/+0x614). NULL for a class without table attributes; see omcid_table.h. */
	const struct omci_tbl_class *tbl;
	/*@ ---- (framework, 2026-10-13; appended — NULL in every table that does not name them) ----
	 * init_ex: stock2's me_class init (record +0x600) for an ME the MIB TEMPLATE (or mib_me_create_ex) creates, with
	 * the template line's attribute image. NULL = stock2's default_me_init (@0x42ade0): data = init_data (zeros if
	 * none) -> me_data_write (@0x40afd8) on an ME still in its init: validate (exec mask -> error) then update ALWAYS
	 * run (is_data_updated answers "all" before the ME is initialised, @0x40af4a); the ME is dropped on an error. A
	 * non-NULL init_ex owns all of that (it may call mib_me_default_init). OLT Creates keep the old path (init +
	 * actions[CREATE]). */
	enum omci_result (*init_ex)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data);
	/*@ data_read: the class's getters — what stock2's me_data_read @0x40ab28 runs per attribute (its get handlers). data
	 * holds a copy of me->data; write the live values of the class's volatile attributes into it. 0, or the error of the
	 * getter whose failure ends the read (stock2 me_data_read returns it; get_handle_helper fails that attribute) — a hook
	 * whose getters leave their stored value on a failure returns 0. NULL = the stored bytes. Run ONLY by the accessor
	 * (omcid_mib.c omcid_me_data_read, the upload's me_copy), where the model's bytes are laid after it (W1334 part M6) */
	int (*data_read)(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data);
	/*@ ---- (framework, 2026-10-13, orchestrator item 3; appended) the context-carrying forms of the three hooks. When
	 * set, the framework calls them INSTEAD of the old ones (omcid_me_update / omcid_me_validate / omcid_me_shutdown):
	 *   update_ex   stock2 me_update(ctx, me, data, attr_mask), called BEFORE the commit: new_data = the staged image
	 *               (me->data is still the old one), attr_mask = the attributes being written (the template / Create
	 *               path: every attribute the class has at this OMCC version; a Set: the requested ones). OK -> the
	 *               framework commits new_data; anything else -> me->data unchanged (stock2 0x42a032). The table
	 *               framework's tbl->update (omcid_table.h) has the same shape and is honoured when update_ex is NULL;
	 *   validate_ex stock2 me_validate(ctx, me_class, &exec_mask, data) with the ctx;
	 *   shutdown_ex stock2 me_shutdown(ctx, me): run for every ACTIVE ME a Delete or a MIB rebuild drops. */
	enum omci_result (*update_ex)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data,
				      u16 attr_mask);
	enum omci_result (*validate_ex)(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
					u16 *exec_mask);
	void (*shutdown_ex)(struct omci_ctx *ctx, struct mib *mib, struct me *me);
	/* a PERSONA CAPABILITY — a class stock2 lacks, registered (and its default instance created after the template) only
	 * while the persona in force states it (omcid_persona_states: the stock ONT's class set names it, or the owner's
	 * persona_class row says present); under any other persona the class is unknown to omcid, as before (ME 441) */ /*@ W1303 */
	bool persona_gated;
	/* the class's own answer to an OLT request BEFORE the instance is looked up — the message-level checks a stock ONT's
	 * parser runs first (Nokia's: a Create of a class without set-by-create attributes, a Delete of a class that is not
	 * deletable, a Set or Set table naming an attribute outside the writable mask, whatever the instance). true = answered
	 * (rsp built, nothing carried out); NULL / false = the normal path. OLT frames only */ /*@ W1310 */
	bool (*front)(const struct omci_msg *req, struct omci_rsp *rsp);
};

/*@ one latched upload entry (DATA: SPEC_transport §3.4 struct mib_copy_entry). 26 = the baseline MIB-Upload-Next
 * value budget: its 32-byte content carries class(2)+instance(2)+attr-mask(2)+values, so values <= 26. A ME wider
 * than that is SPLIT across several entries, attribute by attribute (stock2 mib_me_copy @0x40b998 — mib_copy_ex). */
#define OMCID_MIB_COPY_VALUES 26u
#define OMCID_MIB_COPY_MAX    1024u   /*@ split entries in struct mib's STATIC part (stock2 mallocs each, @0x40ba60; the corpus
                                       * test prints the largest shipped template's count). W874: NOT a bound — the entries
                                       * past it grow in a mapping under the memory floor; a refused growth -> -4, stock2's
                                       * allocation failure (omcid_mib.c copy_new) */
struct mib_copy_entry {
	u16 class_id;
	u16 instance;
	u16 attr_mask;
	u8  nvalues;
	u8  values[OMCID_MIB_COPY_VALUES];
};

/*@ The skeleton's lock is a depth guard in PURE code (no syscall): it proves msg_handle wraps the handler in
 * lock/unlock and that no path double-locks. TODO (DESIGN §2 / SPEC_transport §3.1): back it with a real rw_lock
 * (pthread rwlock) in the daemon — omng already links -lpthread. */
struct mib_lock { int depth; };

#define MIB_NODE_UNLINKED (-2)   /* struct mib_node.next of a node taken for an ME not in its class list yet */ /*@ W1218 */

struct mib {
	struct mib_class {
		u16 class_id;
		const struct me_class *cls;
		int head;      /* index of the first instance node (sorted by instance), or -1 */
	} classes[OMCID_MIB_CLASSES];
	u32 nclass;
	u32 nclass_lost;   /* classes the build could not register (the table full) — never 0 silently: the
	                    * build says it in the log; 0 by the bound above for every model the loader admits */ /*@ W1334 part M33 (D3) */

	struct mib_node {
		struct me me;
		int next;      /* next node index in this class's sorted list, -1 at its end; MIB_NODE_UNLINKED = taken, not linked yet */
		bool used;
		/* the alarm group's per-ME record (omcid_alarm.c struct alarm_rec — stock2 mallocs it per ME, me+16 /
		 * me+20), its lifetime the node's: it was a file-static array of OMCID_MIB_POOL records in omcid_alarm.c */ /*@ W874 */
		u64 alarm[OMCID_MIB_ALARM_WORDS];
	} pool[OMCID_MIB_POOL];
	u32 pool_free_lo;      /* every pool[] node below this index is used (the allocator's scan starts here) */ /*@ W1218 */
	u32 me_count;

	u8  mib_data_sync;     /*@ ONU-Data(2) attr 1 (DATA: SPEC_transport §3.2): ++ on change (1..255 wrap), 0 on reset */

	/*@ the MIB-Upload snapshot (DATA: SPEC_transport §3.4) */
	struct mib_copy_entry copy[OMCID_MIB_COPY_MAX];
	u32 copy_num;          /* entries latched by MIB-Upload; 0 = no snapshot */

	struct mib_lock lock;

	u16 copy_num_ext;
	u64 copy_expire_ms;
	bool reset_in_progress;
	bool copy_failed;      /* the last snapshot's copy failed: none is held, and a MIB upload takes one again */
	struct omci_ctx *ctx;
	u32 gen, seq;
	u8  origin;            /* OMCID_ORIGIN_* of the work being done now (each caller sets it around its work) */
	u8  reset_hint;        /* OMCID_RESET_BY_* for the next rebuild (0 = from origin) */
	u8  last_reset_by;     /* OMCID_ORIGIN_* / OMCID_RESET_BY_* of the newest MIB reset (rebuilt or not) */
	u64 last_reset_ms;     /* its monotonic ms (0 = none since the process started: the start's build counts) */
	u64 upload_ms;         /* the newest MIB upload / upload next answered (0 = none) */
	/*@ ---- W1334 part M12 (appended): THE ATTRIBUTES A CREATION'S CLASS REFUSED, so that the loader's message names them
	 * (omcid_mibfile.c parse_line). create_refused = the execution mask of the last mib_me_create_ex that failed (OMCI order:
	 * bit 15 = attribute 1): its class's validator's bits inside the drive mask; 0 = it failed otherwise (no such class, the
	 * instance exists, an init that refuses without its validator). refusing / refused_exec: what mib_me_default_init refused,
	 * read only by the creation of that same ME (a nested creation's refusal is never another's) */
	u16 create_refused;
	u16 refused_exec;
	const struct me *refusing;
	/*@ ---- r684 part IH1 (TASKS #825; appended): THE IP HOST — the ONE ME 134 instance bound to the `host` interface
	 * (omcid_me_uni.c THE IP HOST: the rule, who decides it, who reads it). iphost_bound false = none */
	u16 iphost;
	bool iphost_bound;
	/* r684 part IH2: THE MIB IS BEING TORN DOWN — set by mib_destroy_ex for its whole walk (every teardown goes through it: the
	 * exit, a re-registration, a MIB reset's), so a shutdown hook can tell its ME's single Delete (the MIB lives on) from the
	 * MIB going: nothing is bound anew in a teardown (omcid_me_uni.c THE IP HOST) */
	bool teardown;
	/* r684 part IH2: THE OLT'S ADDRESSING OF THE IP HOST IS IN FORCE — an OLT Set of THE IP host handed netifd its interface
	 * (omci_host) and nothing removed it since (a Set leaving none, the shutdown, THE IP host moving): what the host's carrier
	 * back hands over again (omcid_me_uni.c THE IP HOST, omcid_iphost_link_up) */
	bool iphost_handed;
	/* THE DATA SYNC THE OLT READS (omcid_mib.c mib_data_sync_shown): the count before the writes still to be shown, and when
	 * the last of them came (monotonic ms, 0 = none) */
	u8  sync_shown;
	u64 sync_write_ms;
};

/*@ ===================================================== (framework, 2026-10-13) the daemon's run-time state (in ctx)
 * What stock2 keeps in its omci context / omci_api context beyond the fds, each with its stock2 offset (DATA). Zeroed
 * by omci_ctx_open / the test's memset; omcid_run_defaults() sets the stock2 defaults. */
struct omcid_run {
	/* (the OMCC version / its bit, the IOP mask and the port map are NOT here: ONE store each — the OMCC version + bit
	 * in the equipment group (omcid_omcc_version_set / omcid_omcc_version / omcid_omcc_bit, omcid_equip.h) mirrored
	 * into ctx->omcc_mask by omcid_omcc_set, ctx->iop_mask and ctx->portmap (the QoS members below)) */
	u8  lct_port;         /* -g as a byte, 0xFF = none (stock2 ctx+5456) */
	/* (stock2 ctx+4420, the notification format, is the alarm group's latch: omcid_notify_rx / omcid_notify_format_reset) */
	u8  emerg_stop;       /*@ GTC_CFG_GET word @0x2c != 0 at omci_api_init (stock2 api+15185) */
	u32 cap[7];           /* FIO_GPE_CAPABILITY_GET words (stock2 stores words 0..5 at api+5172..5192) */
#define OMCID_CAP_MAX_BRIDGE_PORT 4u   /* cap[4] = struct gpe_capability .max_bridge_port (stock2 api+5188, 0x4344d0) */
	/* (the ANI exception meter's state — stock2 api+15160 / +15164 / +15168 — is the multicast group's: omcid_mcast.h) */
	u32 mic_bad;          /* received frames whose CRC-32 did not match (diagnostic only — stock2 does not check) */
	/* the MIB template (stock2 cfg->mib_on_reset = 0x4037b4, re-run by every MIB reset that rebuilds): NULL = no
	 * template (unit tests, a ctx-less MIB) — the handler groups' default singletons stand in. */
	int (*tmpl_load)(struct omci_ctx *ctx, struct mib *mib);
	const char *tmpl_path;
	/* told of an INACTIVE ('*') ME's init / update / shutdown, which no handler of its class sees. NULL = not called. */
	void (*hook)(struct omci_ctx *ctx, const char *what, u16 class_id, u16 instance);
	/* monotonic milliseconds (the MIB-upload snapshot timeout); NULL = no timeout armed */
	u64 (*now_ms)(void);
	/* called right before a start enables the PON line, never for a line that is up already (omcid_laser.h); NULL = nothing */
	void (*before_line)(struct omci_ctx *ctx);
	u64 line_ms;                     /* when omci_api_start had enabled the line (now_ms); 0 = it was up already */
};

/* ============================================================== the omci_api context (4 fds) (DATA: SPEC_omci_api)
 * /dev/onu0 + /dev/optic0, each blocking (ioctls) and non-blocking (the event thread select()s the _nfc copies). */
struct omci_ctx {
	int onu_fd;        /* /dev/onu0, blocking — provisioning ioctls + OMCI TX */
	int onu_fd_nfc;    /* /dev/onu0, non-blocking — the event FIFO wait/read */
	int optic_fd;      /* /dev/optic0, blocking */
	int optic_fd_nfc;  /* /dev/optic0, non-blocking */
	struct mib *mib;   /* the live MIB this daemon serves */
	/* The driver-ioctl seam (PURE): every omci_api_* body issues its driver ioctls through omci_api_issue, which
	 * routes HERE when dev_issue is set. The daemon wires it to the real dev_ctl on /dev/onu0 at omci_ctx_open
	 * (MIPS); the unit test wires a capture shim (no device, brief item 2a); NULL = a no-op (returns 0). */
	int  (*dev_issue)(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
	/* the same seam for /dev/optic0 (omci_api_issue_optic): ANI-G's optical levels/thresholds are mod_optic ioctls.
	 * Its magics overlap /dev/onu0's numerically, so the DEVICE is chosen by the call site, never by the ioctl id. */
	int  (*dev_issue_optic)(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
	void  *dev_user;   /* opaque for dev_issue / dev_issue_optic (the test's capture buffer) */
	/* the omci_api layer's own state: the id<->index mappers, the per-bridge data, the DSCP profiles (DATA: stock2 keeps
	 * them in its omci_api ctx — see struct omci_api_state). Zeroed by omci_ctx_open / the test's memset = all empty. */
	struct omci_api_state api;
	/*@ ---- appended by the QoS group (daemon options + init-time driver data that SURVIVE a MIB-Reset, unlike api) ----
	 * iop_mask: omcid's `-i` interoperability mask (DATA: stock2 omci ctx+5452, tested as `mask & option` by
	 *   omci_iop_mask_isset @0x408cec — a direct mask, not a bit number; stock2's omcid.sh passes
	 *   gpon.onu.omci_iop_mask / fw_printenv omci_iop_mask, default 0). Bits read by this group: 0x02 (T-CONT: keep the
	 *   Alloc-ID on deactivation, @0x423a9c), 0x10 (Traffic descriptor: CIR/PIR x125, @0x4242a0).
	 * omcc_mask: the OMCC-version bit (DATA: omci ctx+4416, set by omcc_version_set @0x408318: 0x80..0x86/0x96 -> 1 << (v
	 *   & 15), 0xA0..0xA4/0xB0..0xB4 -> 1 << ((v & 15) + 7), anything else -> 4; ours lifts 0x80/0x81 to 0x040 and
	 *   0xA3/0xA4/0xB3/0xB4 to 0x200 — omcid_omcc_version_set) tested against an attribute's OMCC mask
	 *   by @0x4086a0. 0 = not wired by the daemon yet: omcid_omcc_mask() then answers 128, the bit of stock2's
	 *   launch default `-o 160` (omcid.sh: gpon.onu.omcc_version, else 160).
	 * portmap: FIO_ONU_PORTMAP_GET's 12 bytes (DATA: struct onu_portmap {u8 cnt_lport; u8 map[11];} — our
	 *   drv_onu_abi751_stubs.c; stock2 copies them to api ctx+15173 in omci_api_init @0x432772) — the logical -> physical
	 *   LAN port map a downstream priority queue's egress port is computed from. Filled by the daemon at init. */
	u32 iop_mask;
	u32 omcc_mask;
	struct omcid_portmap { u8 cnt_lport; u8 map[11]; } portmap;
	/*@ W1457 UC (TASKS #835): WHO stated iop_mask — OMCID_IOP_BY_* (omcid_qos.h): the owner (his custom profile's item, a
	 * command line's -i, the CLI's iop_mask_set), the model in force, or nobody (the default 0). Read by the traffic
	 * descriptors' unit (omcid_td_unit_decide: an OWNER's bit 0x10 outranks what the line shows). 0 = nobody */
	u8  iop_by;   /* enum { OMCID_IOP_BY_NONE, OMCID_IOP_BY_MODEL, OMCID_IOP_BY_OWNER } below */
	/*@ ---- (framework, 2026-10-13; appended) ----
	 * the per-FILE seam (omci_api_issue_fd): stock2's omci_api holds four fds (api+8 onu, +12 optic, +16 onu event fd,
	 * +20 optic event fd) and issues the event enable / OMCI-MT enable / test mode on +16 and the optic event enable on
	 * +20 (DATA @0x43435e-0x4343b2) — the event FIFO is per open file. NULL = fd 0/2 -> dev_issue, 1/3 ->
	 * dev_issue_optic (so cap_ctx-built tests still see every ioctl). */
	int  (*dev_issue_fd)(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size);
	struct omcid_run run;
};
/*@ ctx->iop_by (W1457 UC). OMCID_CTX_IOP_BY: the member exists — a harness also built against an older tree that lacks it (the
 * identity matrix's base, identequiv/identdump.c) sets it only under this macro */
#define OMCID_CTX_IOP_BY 1
enum { OMCID_IOP_BY_NONE = 0, OMCID_IOP_BY_MODEL = 1, OMCID_IOP_BY_OWNER = 2 };

/* ================================================================================ omcid_omci.c — the OMCI codec */
/* Decode a wire frame (buf,len) into *m, validating the device id, the MT range and the length. Returns 0, or -errno on
 * a malformed frame (the caller drops it). The MIC is NOT a reason to drop (stock2 never checks it): a mismatch only
 * sets m->mic_bad. */
int omci_parse(const u8 *buf, u32 len, struct omci_msg *m);
/* The baseline MIC over buf[0..43] (DATA: lib/crc32/crc32.h crc32_aal5 IS the OMCI baseline MIC). */
u32 omci_mic_baseline(const u8 *buf44);
/* Build a full 48-byte baseline frame into buf48 (header + content padded to 32 + trailer + MIC). content may be
 * NULL when clen==0. Returns OMCI_BASELINE_LEN, or -EINVAL if clen > 32. Used for requests (tests) and the
 * baseline leg of omci_rsp_finalize. */
int omci_frame_baseline(u8 *buf48, u16 tci, u8 mt, u16 class_id, u16 instance, const u8 *content, u32 clen);

/* Start a response from a request: echo TCI/class/instance, mt = action | AK (AR cleared), dev_id mirrored. */
void omci_rsp_start(struct omci_rsp *rsp, const struct omci_msg *req);
/* Append to the staged content (latch overflow if it would exceed the format's content capacity). */
void omci_rsp_put_u8(struct omci_rsp *rsp, u8 v);
void omci_rsp_put_be16(struct omci_rsp *rsp, u16 v);
void omci_rsp_put_bytes(struct omci_rsp *rsp, const u8 *p, u32 n);
/* Lay out the staged response into buf/cap for the request's format; *out_len = bytes written. Returns 0 or -errno. */
int omci_rsp_finalize(const struct omci_rsp *rsp, u8 *buf, u32 cap, u32 *out_len);

/* ================================================================================ omcid_mib.c — the MIB */
void mib_init(struct mib *m);                 /* register the supported classes + create the default instances */
void mib_reset(struct mib *m);                /* MIB-Reset: tear everything down, re-create defaults, data_sync=0 */
struct me *mib_me_find(struct mib *m, u16 class_id, u16 instance);
struct me *mib_me_create(struct mib *m, u16 class_id, u16 instance, enum omci_result *why);
enum omci_result mib_me_delete(struct mib *m, u16 class_id, u16 instance);
/*@ walk one class in instance order: prev NULL = the first instance; NULL = past the last (or class not registered). The
 * stock daemon's mib_walk_by_class (stock2 @0x40c5b8) with the callback turned inside out. Do not create/delete instances
 * of the walked class while walking. */
struct me *mib_me_next(struct mib *m, u16 class_id, const struct me *prev);
const struct me_class *mib_class_lookup(struct mib *m, u16 class_id);  /* NULL if the class is not supported */
/* the class the MIB creates class_id's next MEs with becomes cls (a persona class's entry for the OLT's release; the
 * MEs already there keep theirs). False = the class is not registered */ /*@ W1297 */
bool mib_class_repoint(struct mib *m, u16 class_id, const struct me_class *cls);
/*@ data-sync (DATA: SPEC_transport §3.2) */
u8   mib_data_sync_get(const struct mib *m);
void mib_data_sync_bump(struct mib *m);       /* ++ on a MIB-affecting change; 255 -> 1 (skip 0) */
u8   mib_data_sync_shown(const struct omci_ctx *ctx, const struct mib *m);            /* what the OLT reads: the behaviour sync_when_idle */
void mib_data_sync_write(const struct omci_ctx *ctx, struct mib *m, u8 action);       /* an OLT request is about to be handled */
void mib_data_sync_at_once(struct mib *m);    /* ++, and what the OLT reads with it */
/* MIB-Upload snapshot */
u32  mib_copy_latch(struct mib *m);           /* flatten the live MIB into copy[]; returns the entry count */
const struct mib_copy_entry *mib_copy_at(const struct mib *m, u32 index);  /* NULL if out of range */
/* the MIB's nodes as one index space (the static pool[] then the grown chunks — omcid_mib.c) */ /*@ W874 */
u32  mib_node_cap(const struct mib *m);                         /* node indices that exist now */
struct mib_node *mib_node_at(struct mib *m, u32 n);             /* node n (used or not), NULL past mib_node_cap */
int  mib_me_node(const struct mib *m, const struct me *me);     /* the node index of a LIVE ME of m, -1 = none */
u32  mib_nodes_grown(const struct mib *m);                      /* grown nodes held (0 = only the static part) */
void mib_free(struct mib *m);                                   /* the grown parts given back (a MIB no longer used) */
/* the lock (skeleton: a depth guard) */
void mib_lock(struct mib *m);
void mib_unlock(struct mib *m);

/*@ ================================================================== omcid_groups.c — SELF-REGISTERING ME GROUPS
 * (2026-10-13 refactor, so handler groups are built in parallel without touching shared files.) A group defines its
 * me_class tables, its default-instance ids and an optional reset hook, then registers with ONE line in its own .c:
 *     static const struct omcid_group my_group = { "name", my_classes, N, my_default_ids, M, my_reset };
 *     OMCID_GROUP(my_group);
 * The pointer lands in the "omcid_groups" section; omcid_groups.c walks __start_/__stop_omcid_groups (GNU ld keeps a
 * C-identifier section its __start_/__stop_ symbols reference, even under --gc-sections; GCC's ASan never pads globals
 * placed in a user section, so the array stays contiguous). A group keeps its OWN ioctl ids / structs / prototypes in
 * its own omcid_<group>.h and its tests in test/omcid_test_<group>.c (OMCID_UTEST) — it edits NOTHING shared:
 * tool.mk picks up every src/omcid/omcid_X.c and every .c under test/ by wildcard (omcid_api.c, omcid_main.c, omcid_sys_X.c are the
 * MIPS-only device tier). Class ids must be unique across groups (t_registry checks). */
struct omcid_group {
	const char *name;
	const struct me_class *const *classes;
	u32 nclasses;
	const u16 *default_ids;              /* instance 0 of each is created at MIB build and MIB-Reset (NULL/0 = none) */
	u32 ndefault;
	void (*reset)(struct omci_ctx *ctx); /* MIB build (ctx NULL) and MIB-Reset (ctx set): drop the group's state; may be NULL */
};
#define OMCID_GROUP(g) \
	static const struct omcid_group *const omcid_group_ref_##g \
	__attribute__((used, section("omcid_groups"), aligned(sizeof(void *)))) = &(g)
u32 omcid_group_count(void);
const struct omcid_group *omcid_group_at(u32 i);           /* NULL past the end */
const struct me_class *omci_me_class_find(u16 class_id);  /* any registered group's me_class, or NULL */
bool omcid_class_is_capability(u16 class_id);            /* a persona_gated group's class (ME 441) */ /*@ W1303 */
void omcid_groups_reset(struct omci_ctx *ctx);            /* every group's reset hook (ctx NULL at MIB build) */
/*@ generic action handlers (shared by the stub classes; SPEC_me_handlers §"generic action handlers") */
enum omci_result omci_generic_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
/*@ omci_generic_get with `failed` = the requested attributes whose read failed (a class getter's error): each one joins the
 * execution mask with no value, so the answer is 9 with attribute mask 0 (stock2 get_handle_helper @0x429b6a-0x429b74) */
enum omci_result omci_generic_get_failed(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp, u16 failed);
/* the front of stock2's ONE Set (0x42a154 -> core 0x429e24) every Set handler runs first (omcid_me_base.c): perm = the
 * length check + the class masks (invalid / not supported / not writable -> 9, exec = the mask, opt = ~mask & the
 * not-supported mask); front = perm + the fetch of the values over a copy of the ME's data (short -> 1). false = the answer
 * is written; *res = its result. omcid_set_rsp = result, optional-attribute mask, execution mask. */
bool omcid_set_perm(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		    u16 *mask_out, enum omci_result *res);
bool omcid_set_front(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		     u16 *mask_out, u8 *stage, enum omci_result *res);
void omcid_set_rsp(struct omci_rsp *rsp, enum omci_result r, u16 opt, u16 exec);
/* the attributes the class has and does not support, as the OLT is shown them (omcid_attr_shown: valid, not defined — stock2's
 * prop 0x100 unless the stock ONT's class has them); a Set answer's optional-attribute mask */
u16  omcid_me_nsup_mask(const struct mib *mib, const struct me_class *cls);
/* THE result of a Get / Get current data — undef = the requested attributes the class does not define or the
 * session's OMCC version gates, failed = the flagged ones it defines; the stock ONT's answer by the persona's quirk */ /*@ TASKS #686 (W1289) */
u8   omcid_get_result(u16 mask, u16 undef, u16 failed, u16 *amask, u16 *opt, u16 *exec);

/*@ ============================================================= omcid_me_datapath.c — GEM/T-CONT datapath MEs
 * The FIRST per-ME provisioning group (TASKS #375 pattern-setter): T-CONT(262), GEM port network CTP(268), GEM
 * interworking TP(266), GAL Ethernet profile(272). Each is a static me_class with its model attribute table + an
 * me_update hook that drives the omci_api_* layer (below). These classes are REGISTERED but NOT auto-instantiated. */
/* The SHARED generic provisioning handlers the per-ME groups wire into their me_class.actions[] (group 1 defined them;
 * the bridge group reuses them). dp_sbc_layout = THE CREATE'S LAYOUT, the attributes a Create's content carries: the
 * accessor's set_by_create of each (omcid_attr_shown — the class table in force where the profile states the class, else
 * omcid's class); every reader of a Create's layout takes it (the parse, the set-by-create refusal of a class's validator,
 * a Create's update mask, the owner's mec). dp_sbc_parse copies those attributes from a Create's content into data[]
 * (attribute-number order; a short content leaves the rest as-is). dp_create = parse + validate + me_update; dp_set =
 * stage + validate + store + me_update; dp_delete_common = remove the instance + respond. */
u16  dp_sbc_layout(const struct me_class *cls);
void dp_sbc_parse(const struct me_class *cls, const struct omci_msg *req, u8 *data);
void dp_create_rsp(struct omci_rsp *rsp, enum omci_result result, u16 exec_mask);   /* result + exec mask */
enum omci_result dp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			   const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result dp_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result dp_delete_common(struct mib *mib, struct me *me, struct omci_rsp *rsp);

/* ============================================================== omcid_me_bridge.c — the MAC-bridge group
 * MAC bridge service profile(45) [+ its auto-created child MAC bridge configuration data(46)], MAC bridge port
 * configuration data(47), IEEE 802.1p mapper service profile(130). Registered (OMCID_GROUP), not auto-instantiated. */ /*@ #375 */

/* =========================================================== omcid_api_gem.c — the datapath omci_api layer (PURE)
 * One struct-build + driver ioctl per hardware action. The ioctl id/size and struct layout are the DATA pinned in
 * the ioctl-ABI block near the top. These compile on host AND mips: the actual ioctl is reached only through
 * ctx->dev_issue (omci_api_issue), so the pure test build needs no device code. Return 0 on success, <0 (-errno)
 * on an ioctl error. me_id is the OMCI instance id. */
int omci_api_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
int omci_api_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);   /* /dev/optic0 (ANI-G) */
/* how many /dev/onu0 requests have failed so far, the last one's id in *cmd (NULL: not wanted) */ /*@ TASKS #841 (output only) */
u32 omci_api_issue_failed(u32 *cmd);
/* T-CONT (262) — create(policy); ME 262's update dispatches set vs delete on alloc_id 0xff/0xffff itself */
int omci_api_tcont_create(struct omci_ctx *ctx, u16 me_id, u16 policy);
int omci_api_tcont_destroy(struct omci_ctx *ctx, u16 me_id);
/* GEM port network CTP (268) */
int omci_api_gem_port_network_ctp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 tcont_ptr,
					 u8 direction, u16 us_tm_ptr, u16 us_td_ptr, u16 ds_pq_ptr, u16 ds_td_ptr);
/*@ GEM interworking TP (266). The bridge-port list ME 266's update collects for the api (DATA: stock2 me_update @0x4172bc
 * passes its address as the api's 8th argument; layout = a 100-B stack buffer memset 0xff: u16 bridge ME id @0, 16 entries
 * of 6 B @2 {u16 ME 47 instance, u8 TP type, u8 -, u16 TP ptr}, u16 count @98 — ours keeps the fields, not the bytes) */
#define OMCID_IWTP_PORTS 16u
struct omcid_iwtp_ports {
	u16 bridge_me_id;
	u16 count;
	struct { u16 me_id; u8 tp_type; u16 tp_ptr; } e[OMCID_IWTP_PORTS];
};
int omci_api_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 iw_option,
					u16 svc_profile_ptr, u16 iwtp_ptr, u8 gal_loopback,
					const struct omcid_iwtp_ports *ports);
/*@ stock2 mac_bridge_direction_set @0x43dc60 (omcid_api_bridge.c): the bridge's direction byte |= dir */
void omci_api_mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir);
int omci_api_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id);
/* GAL Ethernet profile (272) */
int omci_api_gal_ethernet_profile_update(struct omci_ctx *ctx, u16 me_id, u16 max_gem_payload_size);
int omci_api_gal_ethernet_profile_destroy(struct omci_ctx *ctx, u16 me_id);

/* ==================================================== omcid_api_bridge.c — the bridge-group omci_api layer (PURE)
 * Same seam as omcid_api_gem.c: every driver access is one GPE table-entry ioctl through omci_api_issue. Return
 * OMCI_API_SUCCESS (0), OMCI_API_ERROR (-1), OMCI_API_NOT_FOUND (-2, a mapper miss) or an ioctl's -errno. */
/* the mapper (any type; NULL ctx = OMCI_API_ERROR) */
int  omci_map_index_get(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx);
int  omci_map_id_get(struct omci_ctx *ctx, enum omci_map_type t, u32 *id, u32 idx);
int  omci_map_id_map(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx);
int  omci_map_explicit(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 idx);
int  omci_map_id_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 id);
int  omci_map_index_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 idx);
void omci_api_mapper_reset(struct omci_ctx *ctx);   /* all maps + the bridge/DSCP state back to empty (MIB-Reset) */
/* every id -> index pair a map holds, with stock2's mapper type number (almd, stock2 AL_MapperDump 0x435694): the maps in
 * ctx->api (omcid_api_bridge.c), the UNI group's (omcid_api_uni.c) and the multicast group's map 22 (omcid_api_mcast.c) */
typedef void (*omci_map_visit_fn)(void *user, u32 stock_type, u32 id, u32 idx);
void omci_api_maps_visit(struct omci_ctx *ctx, omci_map_visit_fn fn, void *user);
void omcid_uni_maps_visit(omci_map_visit_fn fn, void *user);
void omci_mcast_maps_visit(omci_map_visit_fn fn, void *user);
/*@ the generic table access (DATA: stock2 table_read @0x4440c0 / table_write @0x444174) */
int omci_api_table_read(struct omci_ctx *ctx, u32 id, u32 idx, u32 size, struct gpe_table_entry *e);
int omci_api_table_write(struct omci_ctx *ctx, u32 size, struct gpe_table_entry *e);
/* MAC bridge service profile (45) */
int omci_api_mac_bridge_service_profile_init(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_service_profile_update(struct omci_ctx *ctx, u16 me_id, u8 learning_ind, u8 port_bridging_ind,
					       u8 unknown_mac_discard, u8 mac_learning_depth, u32 mac_aging_time);
int omci_api_mac_bridge_service_profile_destroy(struct omci_ctx *ctx, u16 me_id);
/*@ the 7.5.1 per-port learning-depth refresh run by ME 45's update when learning is on (stock2 @0x43d650) */
#define OMCID_MBP_REFRESH_PORTS 16u
struct omci_mbp_port { u16 me_id; u8 tp_type; u16 tp_ptr; u8 mac_learning_depth; };
struct omci_mbp_list { u16 bridge_me_id; u16 count; struct omci_mbp_port port[OMCID_MBP_REFRESH_PORTS]; };
int omci_api_refresh_mbp_mac_learning_depth(struct omci_ctx *ctx, const struct omci_mbp_list *l);
/* MAC bridge configuration data (46) */
int omci_api_bridge_port_count_get(struct omci_ctx *ctx, u16 bridge_me_id, u8 *count);
/* MAC bridge port configuration data (47) */
int omci_api_mac_bridge_port_config_data_update(struct omci_ctx *ctx, u16 me_id, u16 bridge_id_ptr, u8 port_num,
						u8 tp_type, u16 tp_ptr, u16 outbound_td_ptr, u16 inbound_td_ptr,
						u8 mac_learning_depth, u8 mcc_ipv4_enabled, u8 mcc_ipv6_enabled);
int omci_api_mac_bridge_port_config_data_destroy(struct omci_ctx *ctx, u16 me_id, u8 tp_type, u16 tp_ptr);
int omci_api_mac_bridge_port_config_data_pmapper(struct omci_ctx *ctx, u16 bridge_me_id, u16 bridge_port_me_id,
						 u16 pmapper_me_id);
int omci_api_mac_bridge_port_config_data_uni(struct omci_ctx *ctx, u16 bridge_me_id, u16 bridge_port_me_id,
					     u16 tp_ptr);   /* the PPTP-UNI map miss only, until the UNI group */
/* IEEE 802.1p mapper service profile (130) */
int omci_api_8021p_mapper_service_profile_update(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, const u16 gem_port_id[8],
						 u8 unmarked_frame_opt, const u8 dscp_prio_map[24],
						 u8 default_priority_marking, u8 tp_type);
int omci_api_8021p_mapper_service_profile_destroy(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, u8 tp_type);

/*@ ============================================================== omcid_me_misc.c — the misc group (#375) ======
 * ME 47's four children (stock2 ME 47 init @0x41a40c / shutdown @0x41a664; SPEC_misc_classes.md §2.0): the bridge group's
 * ME 47 Create calls _create after its store + update (79, 48, 49, 50, same instance; a failure rolls the made ones back
 * and is returned), its Delete / failed-Create path calls _teardown BEFORE the port's own destroy (each child's shutdown
 * runs with the ctx: 79's preassign destroy, 49's MAC-filter clear-all, 50's bridge-table destroy). The rest of the
 * group's interface is src/omcid/omcid_misc.h. */
enum omci_result omcid_misc_bp_children_create(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id);
void omcid_misc_bp_children_teardown(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id);

/* ================================================================================ omcid_dispatch.c */
/*@ The central router (DATA: SPEC_transport §4.2 msg_handle): parse -> find instance -> resolve me_class ->
 * actions[MT] -> lock -> call -> unlock -> finalize. Returns the response length (>0), 0 if the message is dropped
 * (no reply: a response, a bad device id/MIC/MT, or DB set), or -errno on a build error. */
int msg_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 req_len, u8 *rsp, u32 rsp_cap);
/*@ THE RETRANSMISSION CACHE (DATA, stock2 2026-10-14): one slot per priority (TCI bit 15) holding the request TCI and a
 * copy of the response the action thread SENT for it (0x409a84-0x409acc: only a response with AK set); a received
 * request whose TCI equals its slot's is NOT executed — the cached response is sent again ("OMCI - retransmit tid",
 * service_retransmission 0x409dc8, called before the dispatch @0x40a074); mib_reset clears both slots (0x40c704 ->
 * 0x40940c, unconditionally, before the rebuild). It is what an OLT's retransmission needs: a command whose response was
 * lost comes again with the SAME TCI, and re-executing it would apply a Create / Set / Delete twice.
 * omcid_retx_lookup: the cached response for this request (true, *out / *out_len set) or false.
 * omcid_retx_store: after a response was sent for `req`. omcid_retx_clear: both slots invalid. */
bool omcid_retx_lookup(const u8 *req, u32 req_len, const u8 **out, u32 *out_len);
void omcid_retx_store(const u8 *req, u32 req_len, const u8 *rsp, u32 rsp_len);
void omcid_retx_clear(void);
/* true when the last msg_handle call is one stock2's msg_handle 0x4095b8 answers non-zero (failsafe mode reads it):
 * a response / DB / out-of-range / unknown-device request (-9, AK cleared), an unknown class, instance or action
 * (-9 with result 4 / 5 / 2), or a handler that failed (omcid_dispatch.c) */
bool omcid_msg_handle_failed(void);

/*@ ---- the core's receive side (omcid_core.c, slice S2 2026-10-15): stock2's message FIFO (256), the processing switch
 * (omcid_notify_enabled), failsafe mode and the message-pool count. tx sends one frame upstream (the daemon: omci_tx);
 * log is optional (printf-like with one int). */
#define OMCID_CORE_MSG_MAX 1976u   /*@ OMCI_EXT_MSG_MAX_LEN (omci_msg_recv @0x406fa6) */
typedef int (*omcid_core_tx_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len);
typedef void (*omcid_core_log_fn)(const char *fmt, int v);
int  omcid_core_rx(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		   omcid_core_log_fn log);
int  omcid_core_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		       omcid_core_log_fn log);
int  omcid_core_queue(const u8 *frame, u32 len);
u32  omcid_core_drain(struct omci_ctx *ctx, struct mib *mib, omcid_core_tx_fn tx, omcid_core_log_fn log);
/*@ TASKS #632 N2.4 — OMCID-FIX(rmr injection answers held): the answer to a frame the command pipe's `rmr` handed in (origin
 * cli) whose transaction id is an INJECTION id (omcid_core_injection_tci: 0xB3DD-0xB3DF, vlan_injector's ME 171 template;
 * 0xFE00-0xFEFF, omci-utils-ng's) is not transmitted: omcid is told it was, and `held` gets the bytes the driver would have
 * been handed (the recording keeps them flagged DROPPED | INTERNAL). It replaces lib_hook's K40 hold-back (DESIGN_K40_DS_SPLIT
 * §3: the id plus a window of the OLT's last request ids); a frame the OLT sent is never held, whatever its id. */
typedef void (*omcid_core_held_fn)(const u8 *wire, u32 len);
void omcid_core_set_held(omcid_core_held_fn fn);
bool omcid_core_injection_tci(u16 tci);
u32  omcid_core_queued(void);
u32  omcid_core_session_drop(void);   /* a re-registration's step 4: the queued frames + pool slots dropped */ /*@ #634 */
u32  omcid_core_pool_size(void);
void omcid_core_failsafe_set(bool on);
bool omcid_core_failsafe(void);
void omcid_core_reset(void);

/* ================================================================================ omcid_api.c (MIPS only) */
#if defined(__mips__)
/*@ The one ioctl wrapper (DATA: SPEC_omci_api §Architecture dev_ctl). remote is reserved for the 4.5.0 remote path
 * (ignored here). Returns 0 or -errno. */
int dev_ctl(u8 remote, int fd, u32 cmd, void *p_data, u32 data_sz);
int omci_ctx_open(struct omci_ctx *ctx, struct mib *mib);   /* open the 4 fds, enable the OMCI event */
void omci_ctx_close(struct omci_ctx *ctx);
/* RX: pop one event-FIFO element, any id: 4 = an OMCI frame, the others' payload for their subsystem (PM 14, alarm
 * 13/18/20/21) — see omcid_api.c; and the optic FIFO's (FIO_OPTIC_EVENT_FIFO, 16-B elements, id 4 = an alarm) */
int omci_rx_event(struct omci_ctx *ctx, u32 *id, u8 *out, u32 cap, u32 *out_len);
#define OMCID_IOC_OPTIC_EVENT_FIFO 0x4010dc00u   /* stock2 pool 0x4342e0; _IOR(OPTIC magic 0xdc, 0, 16) */
int omci_rx_optic_event(struct omci_ctx *ctx, u32 *id, u8 out[8], u32 *out_len);
/* TX: send one built OMCI frame (msg,len) down FIO_GPE_OMCI_SEND. Returns 0 or -errno. */
int omci_tx(struct omci_ctx *ctx, const u8 *msg, u32 len);
#endif

/*@ ==========================================================================================================
 * (framework, 2026-10-13) APPENDED — the MIB/framework layer of TASKS #375 (omcid-framework agent): the compiled-in
 * model + fallback classes, the stock2 MIB reset / snapshot / upload, the MIB template loader, the option parser and
 * the startup ioctl sequence. Every stock2 address is the md5-5a40144b omcid; DATA/INFERENCE tags at each site.
 * ========================================================================================================== */

/* ---- the compiled-in ME model (omcid_model.c, GENERATED by gen_model.py from src/omcid/me_desc/omcid751_me.json) ---- */
#define OMCID_FMT_PTR  1u   /* attribute formats (stock2 record name-0x20; medesc FMT) */
#define OMCID_FMT_BF   2u
#define OMCID_FMT_SINT 3u
#define OMCID_FMT_UINT 4u
#define OMCID_FMT_STR  5u
#define OMCID_FMT_ENUM 6u
#define OMCID_FMT_TBL  7u
/* attribute property bits (stock2 record name-0x2c; medesc legend 'RWSAOUTPNEY' bit i; = 4.5.0 enum omci_attr_prop) */
#define OMCID_AP_RD        0x001u
#define OMCID_AP_WR        0x002u
#define OMCID_AP_SBC       0x004u
#define OMCID_AP_AVC       0x008u
#define OMCID_AP_OPTIONAL  0x010u
#define OMCID_AP_NO_UPLOAD 0x020u
#define OMCID_AP_TABLE     0x040u
#define OMCID_AP_NO_SWAP   0x080u
#define OMCID_AP_NOT_SUPP  0x100u
#define OMCID_AP_TEMPLATE  0x200u   /*@ the CLI legend calls it "Excluded from MIB upload" — the snapshot does NOT exclude
                                     * it (DATA: mib_me_copy masks 0x160 @0x40ba00) */
#define OMCID_AP_PARTLY    0x400u
/* class flags (stock2 record +0x628; = 4.5.0 enum omci_me_prop) */
#define OMCID_MP_NO_UPLOAD   0x0001u
#define OMCID_MP_HAS_ALARMS  0x0002u
#define OMCID_MP_HAS_ARC     0x0004u
#define OMCID_MP_PM          0x0008u
#define OMCID_MP_PM_INTERNAL 0x0010u
struct omcid_model_attr {
	u8  n;          /* attribute number 1..16 */
	u8  size;       /* bytes (a table attribute: one row) */
	u8  fmt;        /* OMCID_FMT_* */
	u16 prop;       /* OMCID_AP_* */
	u16 omcc_mask;  /* the OMCC versions the attribute exists in (0x3ff / 0x3fc / 0x300 / 0x200 in stock2) */
	const char *name;
};
struct omcid_model_class {
	u16 class_id;
	u16 flags;                    /* OMCID_MP_* (+0x8000 "review") */
	u16 data_size;                /* stock2 record +0x624 (= the sum of the attribute sizes; gen_model.py checks) */
	u8  nattr;
	u32 stock_actions;            /* bit a = stock2 answers action a (record +0x588) */
	const struct omcid_model_attr *attrs;
	const struct me_class *fallback;   /* the generated store-only stand-in */
	const char *name;
	u8  stock_shutdown;           /* 1 = stock2's record has a shutdown handler (+0x604 != 0): an inactive ME's delete
	                               * then runs omci_hook "shutdown" (mib_me_delete 0x40c1fe); 13 classes have none */
};
extern const struct omcid_model_class omcid_model_classes[];   /* sorted by class id */
extern const u32 omcid_model_nclasses;
/*@ TASKS #629: a class's OMCC 0xA4 / 0xB4 layout (MaxLinear omcid 8.19.3's; today ME 336's 12 attributes), sorted by class
 * id — the class's SECOND layout: omcid_model_find returns it instead of omcid_model_classes[]'s where omcid_layout_now says
 * so (OMCID-FIX(dyn pwr a4 layout)) */
extern const struct omcid_model_class omcid_model_a4[];
extern const u32 omcid_model_a4_n;
/*@ the configured OMCC version is 0xA4 or 0xB4: 8.19.3's omci_supports(ctx, 0x800) — the two versions stock2's and 8.19.3's
 * mapping (v & 15) + 7 send to bit 11 (omcid_me_equip.c; our ctx bit stays 0x200 there, OMCID-FIX(omcc a3 and later)) */
bool omcid_omcc_a4(void);
bool omcid_omcc_is_a4(u8 v);   /*@ (W1334 part O6i: the same test of a version v, not the one in force) */
/*@ W1334 part M4f — THE LAYOUTS OF A CLASS (omcid_fallback.c). A class the module has in more than one layout (today ME 336:
 * its first, omcid_model_classes[], and its OMCC 0xA4 / 0xB4 one, omcid_model_a4[]) is registered in ONE of them at a time:
 *   omcid_class_nlayouts   how many layouts the module has of class_id (0: it models none)
 *   omcid_model_layout     the model row of layout n (1 = the first), whatever is registered now; NULL: none
 *   omcid_class_layout     the class the MIB registers for layout n — a handler group's (its variant for n), else the model
 *                          row's stand-in; NULL: none
 *   omcid_layout_of        which of the module's layouts of class_id the class `on` IS — that class, its stand-in, or a
 *                          DERIVED class built on it (its first attributes a byte copy of the layout's); 0: none of them
 *   omcid_layout_stated    the layout the MODEL states: the class entry in force laid on one of the module's layouts (its
 *                          def_on — what its compiled `layout` named, omcid_library.c one_class), else (ME 336) the behaviour
 *                          dyn_pwr_later in force: 2; 0 = the model states none
 *   omcid_layout_now       the layout registered now: the one the model states, else the OMCC version's (0xA4 / 0xB4: the
 *                          second) — the ONE test of every site that picks a layout: the class the MIB registers
 *                          (omcid_class_variant), the model row (omcid_model_find), the validate records (omcid_vd_class),
 *                          ME 336's capability bound and its update
 *   omcid_layout_under     (W1334 part O6i) the same rule over a stated layout `stated` (0: none) and an OMCC version `omcc`
 *                          given, not the ones in force — the layout an owner's row is judged and laid on under the run of the
 *                          configuration it belongs to (omcid_persona.c omcid_prof_attr_model); omcid_layout_now is it over
 *                          the model's statement and the version in force
 *   omcid_layout_behaviour (W1334 part O6i) the layout a model's BEHAVIOUR states: ME 336's later one under dyn_pwr_later (TASKS
 *                          #736), else 0 — omcid_layout_stated's second half, for a profile not in force */
u8 omcid_class_nlayouts(u16 class_id);
const struct omcid_model_class *omcid_model_layout(u16 class_id, u8 n);
const struct me_class *omcid_class_layout(u16 class_id, u8 n);
u8 omcid_layout_of(u16 class_id, const struct me_class *on);
u8 omcid_layout_stated(u16 class_id);
u8 omcid_layout_now(u16 class_id);
u8 omcid_layout_under(u16 class_id, u8 stated, u8 omcc);
/* ME 336 is registered in its later (12-attribute) layout — omcid_layout_now(336) == 2 (omcid_me_equip.c) */
bool omcid_dyn_pwr_second(void);
/* the class the MIB registers for a handler group's class: its variant of omcid_layout_now's layout (ME 336's second,
 * omcid_me_equip.c), else cls itself; omcid_class_variant_at: the group's class of layout n, NULL where it has none */
const struct me_class *omcid_class_variant(const struct me_class *cls);
const struct me_class *omcid_class_variant_at(const struct me_class *cls, u8 n);
extern const u16 omcid_vendor_class_order[];                  /* stock2 me_def_class_array order (157 twice) */
extern const u32 omcid_vendor_class_order_n;
const struct omcid_model_class *omcid_model_find(u16 class_id);           /* NULL if not a model class */
/*@ W1299 F3: the model row that describes THIS class — none for a class the persona lays out itself (its own layout: a
 * `replaces` class is another class under omcid's number, the G-010G-R's 250 / 65282), else omcid_model_find of its number.
 * Every site that reads an ME's or a registered class's attribute properties asks this, never the number alone */
const struct omcid_model_class *omcid_model_of(const struct me_class *cls);
const struct omcid_model_attr *omcid_model_attr(const struct omcid_model_class *mc, u8 n);
/* the class the MIB registers for class_id: a handler group's (omci_me_class_find) first, else the model fallback;
 * NULL = stock2 has no such class (an OLT request answers UNKNOWN_ME, a template line is "Pass non-supported") */
const struct me_class *omcid_class_resolve(u16 class_id);
/* handlers the generated fallback tables name (omcid_fallback.c) */
enum omci_result omcid_fb_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);

/* ---- ME flags beyond the groups' low 16 bits ---- */
#define OMCI_ME_F_NO_UPLOAD 0x00000100u   /*@ never in the MIB-upload snapshot: a template '?' line or a class init that hides
                                            * itself (stock2 me+56 bit 0, tested by mib_copy @0x40bcea). = omcid_uni.h
                                            * OMCID_ME_F_HIDDEN — ONE bit (merge 2026-10-13); 0x10000 (stock2's
                                            * write-only admin-lock bit 16) is not kept (W1433 AU6) */
#define OMCI_ME_F_INACTIVE  0x00020000u   /*@ a template '*' line: init/update/shutdown skipped, omci_hook called instead
                                            * (stock2 me+56 bit 0x4000 clear — mib_me_create @0x40bff0, me_data_write) */
#define OMCI_ME_F_NO_IF     0x00080000u   /* an IP host config data (134) instance added by gpon.onu.ip_hosts
                                            * — bound to NO interface: its init reads no UCI, its update writes none and runs no
                                            * ifup, its get hooks read no interface, its shutdown reverts nothing, an ifup event
                                            * never reaches it (omcid_me_uni.c iph_ifname). OURS: stock2 has no such instance */ /*@ W866 (TASKS #633 MT1) */
#define OMCI_ME_F_OLT_ADDR  0x00100000u   /* an IP host config data (134) — or IPv6 host config data
                                            * (347, r684 RV2) — whose addressing the OLT itself configured: its last Set naming
                                            * IP options / the (IPv6) address left an addressing netifd is handed (omcid_me_uni.c
                                            * iph_update / ip6h_update): the operator reaches the ONT there, so the placement
                                            * keeps that IP host's VLANs on the module (omcid_place.h R8). OURS */ /*@ TASKS #717 (W1123) */
/* stock2 mib_me_create flags (the template line's first token: a class number -> 0x4000, '?' -> 0x4001, '*' -> 0;
 * DATA: the line parser 0x403d3c-0x403d68) */
#define OMCID_MECREATE_ACTIVE 0x4000u
#define OMCID_MECREATE_HIDDEN 0x0001u
/* OURS: the instance gets OMCI_ME_F_NO_IF before its init runs (gpon.onu.ip_hosts' added ME 134 instances) */ /*@ W866 */
#define OMCID_MECREATE_NO_IF  0x00010000u

/* ---- the MIB, stock2's way (omcid_mib.c) ---- */
/*@ mib_me_create @0x40be20 with stock2's flags + the init image: create, then (ACTIVE) the class's init_ex or the
 * default init; INACTIVE -> hook("init") only. *err (may be NULL) = 0 or the stock error (-10 ME exists, -8 class not
 * supported, -7 validate refused, -4 no room, or the update's failure); NULL on any error (nothing left behind). */
struct me *mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
			    const u8 *init_data, int *err);
/*@ stock2 default_me_init @0x42ade0 + me_data_write @0x40afd8 on our layout (the init_ex helper) */
enum omci_result mib_me_default_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data);
/* stock2 me_refresh 0x40b6a0: an active ME's update re-run on its own data with every valid attribute (inactive: the
 * omci_hook "update"). The lock/unlock walks of ONU-G / circuit pack / UNI-G use it. */
enum omci_result omcid_me_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me);
/* A TEMPLATE NEVER TAKES THE MODULE AWAY FROM ITS OWNER. The router's LAN port is also the only way to the module's own pages, and
 * a template (a shared profile, a file placed by hand, a model of an ONT that ships locked) may state a value that shuts it: an
 * administrative lock, a loopback, a filter, a frame size nothing fits in. While the MIB is built such a value is STORED — the OLT
 * reads what the original ONT shows — and the hardware gets the value that leaves the port open, so a lock the OLT had set before
 * its MIB reset is lifted as by a template that says "unlocked". It stays so until somebody WRITES the attribute: a Set of the
 * OLT's drives the hardware as ever, one that repeats the stored value too (omcid_me_changed).
 * Called by the update hook of a class that has such attributes; `shuts` = those whose value in the image would shut the port: a
 * build's creation holds them. Returns the ME's held attributes (me->held): the hook drives the open value for each. A writer
 * clears those it writes before the hook runs, and puts them back when the hook fails. */
u16 omcid_me_hold(const struct mib *mib, struct me *me, u16 shuts);
int omcid_me_attr_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 size);
/* stock2 me_data_read 0x40ab28: the whole ME through every getter into data[OMCID_ME_DATA_MAX] (omcid_mib.c) — THE
 * ACCESSOR: the model's bytes of a module-made companion laid after the getters. 0, or the class getter's
 * error (data_read) */ /*@ W1334 part M6 */
int omcid_me_data_read(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 *data);
/* THE Get of a class whose values come from its getters (stock2 get_handle_helper 0x429aec -> me_attr_read_with_interval
 * 0x40acc0 -> me_data_read): per requested attribute that fits the reply one whole-ME read through the accessor, into a
 * copy; a read that fails fails ITS attribute (execution mask, no value); the answer by omci_generic_get_failed */
enum omci_result omcid_me_getters_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp);
/* stock2 get_handle_helper 0x429aec: how many whole-ME reads (every getter) a Get of `mask` runs — one per requested
 * attribute that fits the reply. A class Get with getters runs them this many times. */
u32 omcid_get_read_count(const struct me *me, u16 mask, bool extended);
/* ME 287's transient instance (stock2 msg_handle 0x4096de, omcid_me_selfdesc.c): true and *out filled for class 287
 * instance 0 (cls = its class), false otherwise */
bool omcid_selfdesc_transient(const struct me_class *cls, u16 class_id, u16 instance, struct me *out);
/* mib_me_delete with the shutdown hooks run under THIS ctx (NULL = the MIB's own, mib->ctx) */
enum omci_result mib_me_delete_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance);
/* drop an instance with NO shutdown hook: a Create refused by the validate stock2 runs before mib_me_create (0x429ca6) —
 * that ME never existed there, so no shutdown ran. An init / update failure is mib_me_delete (its shutdown runs). */
enum omci_result mib_me_discard(struct mib *m, u16 class_id, u16 instance);
/* the generic Delete (stock2 0x42a928, every creatable class's actions[6]): mib_me_delete (the class's shutdown, then the
 * instance freed) and the result byte; a success bumps the data sync */
enum omci_result omcid_generic_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp);
/* the shape of a class init that PATCHES the template image (stock2 ONU-G 0x4207f8, ONU2-G 0x421850, circuit pack
 * 0x41185c: the image copied, fields replaced from the EEPROM / U-Boot env, then me_data_write): the image into me->data,
 * patch(mib, me) on it, then mib_me_default_init over the result. An init_ex is one line around it. */
enum omci_result mib_me_init_patched(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data,
				     me_init_fn patch);
/* the hook dispatchers every caller should use (they prefer the _ex form; NULL hooks = OK / nothing).
 * omcid_me_update = stock2 me_update + the commit: update_ex / tbl->update(staged new_data) then memcpy on success; the
 * old update after the memcpy. new_data NULL = me->data already current. */
enum omci_result omcid_me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask);
enum omci_result omcid_me_validate(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
				   u16 *exec_mask);
void omcid_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);
/* the validate a class runs (omcid_validate.c): its own hook, else stock2's default_me_validate (0x42a980, over the class
 * record's limits — omcid_validate_tbl.c) when stock2's record carries it, else NULL */
me_validate_fn omcid_class_validate(const struct me_class *cls);
/*@ stock2 is_data_updated @0x40af44 for an initialised ME: the attributes of attr_mask whose bytes in data differ from
 * me->data — a TABLE attribute always counts as changed. me_data_write runs NO validate and NO update when it is 0 (a Set
 * of unchanged values: the reply is still OK and the data sync still counts it). An ME still in its init (the template
 * or Create path) always counts every attribute (it returns ~inv_mask). */
u16  omcid_me_changed(const struct me *me, const u8 *data, u16 attr_mask);
/*@ THE attribute-validity rule (omcid_mib.c): attribute n of the class valid at the session's OMCC version — the stock ONT's
 * class facts first (W1297: an attribute its class lacks is not, one it has is at every version: omcid_persona.h `absent` /
 * `present`, a restatement), then stock2's OMCC mask (mib_create @0x40c91a) plus our OMCID-FIX exceptions. The OLT path
 * (omcid_me_valid_mask) and the owner's read-out (omcid_cli.c attr_info: the pipe, me.get, mib.dump, the agent) both ask it,
 * so they never disagree (W1135). */
bool omcid_attr_valid(const struct omci_ctx *ctx, u16 class_id, u8 n);
/* every attribute the class has that is valid at the MIB's OMCC version (omcid_attr_valid; stock2 ~inv_attr_mask) */
u16  omcid_me_valid_mask(const struct mib *mib, const struct me_class *cls);
/*@ W1297: the same without the stock ONT's facts — what an ME's init and refresh hand the driver (the module's own rule; W1342:
 * never a derived class's appended attribute) */
u16  omcid_me_drive_mask(const struct mib *mib, const struct me_class *cls);
/* what the OLT is SHOWN of attribute n of class cls — THE one accessor (omcid_mib.c: the
 * class fact in force where the profile states the class, else omcid's class; n 0 = the class's own entry, `uploaded` alone).
 * mib NULL = no OMCC version gate (every attribute valid). tools/attr_shown_lint.py: no other read of these properties */ /*@ W1342 (W1334 step 2, TASKS #782) */
struct omcid_attr_shown {
	bool defined, readable, writable, set_by_create, uploaded;
	bool held;   /* the stock ONT's record holds it unsupported — absent for the OLT, kept by the module */ /*@ W1334 part M31 (1b) */
};
void omcid_attr_shown(const struct mib *mib, const struct me_class *cls, u8 n, struct omcid_attr_shown *out);
/*@ mib_create @0x40c83c: register every class (groups first, then model fallbacks), then mib_reset(force). */
int  mib_init_ex(struct omci_ctx *ctx, struct mib *m);
/*@ mib_reset @0x40c6cc. Rebuilds iff force || data-sync != 0 || no snapshot; a rebuild = mib_destroy, data-sync 0, the
 * template (ctx->run.tmpl_load; none -> the groups' default singletons), the LCT ME (-g), the snapshot. Returns the
 * template's result (the MIB-Reset response's result byte is 1 on non-zero). */
int  mib_reset_ex(struct omci_ctx *ctx, struct mib *m, bool force);
int  mib_destroy_ex(struct omci_ctx *ctx, struct mib *m);      /* 0x40c2f0: every ME in stock2 class order + the api tail */
int  mib_lct_create(struct omci_ctx *ctx, struct mib *m);      /* 0x40c63c */
int  mib_copy_ex(struct omci_ctx *ctx, struct mib *m);         /* mib_copy 0x40bc9c: 0, or <0 = snapshot aborted */
/* r684 part IH1: whether the MIB upload carries this ME — the snapshot's own tests (omcid_me_upload_held: those on the ME,
 * omcid_me_uploaded: with its class's entry) */
bool omcid_me_upload_held(struct mib *m, const struct me *me);
bool omcid_me_uploaded(struct mib *m, const struct me *me);
void mib_data_sync_set(struct mib *m, u8 v);
void mib_copy_arm(struct omci_ctx *ctx, struct mib *m);        /* (re)arm the snapshot's 60-s clean timeout */
bool mib_copy_expire(struct mib *m, u64 now_ms);               /* mib_copy_clean_timeout_handle 0x41fbc8 */
/*@ the extended (0x0B) MIB-upload-next content for command seq (mib_upload_next @0x420190): ME records
 * {class, instance, mask, values} packed into OMCID_EXT_UPLOAD_BUDGET; returns the content length (0 past the end) */
u32  mib_upload_next_ext(const struct mib *m, u16 seq, u8 *out, u32 cap);
#define OMCID_EXT_UPLOAD_BUDGET 1966u
#define OMCID_COPY_TIMEOUT_MS   60000u   /*@ DATA: `li a2,60000` @0x41fe3e / 0x4202de */

/* ---- the MIB template loader (omcid_mibfile.c): stock2 mib_on_reset 0x4037b4 + the line parser 0x403cf4 ---- */
struct omcid_mibfile_res {
	u32 lines;        /* fgets(1024) chunks read (stock2's line counter) */
	u32 created;      /* MEs created */
	u32 unsupported;  /* lines skipped: class not in the MIB ("Pass non-supported Managed Entity") */
	u32 inactive;     /* '*' lines */
	u32 err_line;     /* the line that stopped the load (0 = read to the end) */
	int err;          /* 0, or what stopped it (stock2 returns it from mib_on_reset) */
	u32 sections;     /* mode section headers read (omcid_mibfile_section) */ /*@ W1344 */
	u32 mode_skipped; /* lines of a section that is not the mode in force's */ /*@ W1344 */
	char msg[160];    /* the last diagnostic, stock2's wording */
};
int omcid_mibfile_load(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res);
/* a MIB text's MODE SECTION header — a line whose first character is '[' (len bytes, no newline needed):
 * [common] the lines below hold in every mode
 * [mode A B...]... in those of p's modes (1-8 names)
 * 1 = the lines below load in mode (the index in p's modes), 0 = they do not, -1 = not a header this loader reads (another
 * word, no ']', a name p lacks — p NULL or without modes: every name —, none, more than 8): a typo never loads two sections */ /*@ W1344 (W1334 step 4) */
struct omcid_persona;
int omcid_mibfile_section(const char *line, u32 len, const struct omcid_persona *p, int mode);
/*@ the same with the transform stage (TASKS #619, omcid_config.h): every parsed line through xf (NULL = none) before its
 * ME is created; xf's edit log is reset and refilled (the last build's) */
struct omcid_mib_xform;
int omcid_mibfile_load_x(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res,
			 struct omcid_mib_xform *xf);
/* ONE template line (NUL-terminated, cut in place) parsed as the loader does — the command pipe's `mec` (stock2 0x4050c0
 * hands its argument to the same line parser 0x403cf4): 1 = a line to create (class, instance, the create flags, the
 * 376-byte image in data), 0 = skipped (short, class / instance 0, a class not in the MIB: "Pass non-supported"),
 * <0 = a parse error (stock2 then answers it). The line number in res->msg is 0, as stock2's mec passes. */
int omcid_mibfile_line(struct omci_ctx *ctx, struct mib *m, char *line, struct omcid_mibfile_res *res, u16 *cls,
		       u16 *inst, u32 *flags, u8 *data);

/* ---- options (omcid_startup.c): stock2 main 0x403450 + the getopt loop 0x403930 ---- */
struct omcid_opts {
	const char *mib_path;  /* -p (%1024s); NULL = "/etc/mib.ini" (DATA pool 0x40382c) */
	u32  omcc;             /* -o (%u); 0 when not given (-> version 0x82, mask 4: DATA 0x408318) */
	u32  iop_mask;         /* -i (%i) */
	u8   lct_port;         /* -g (%u, stored as a byte); 0xFF = none */
	int  dbg_level;        /* -d (%d); -1 = not given */
	const char *log_path;  /* -l (%1024s) */
	bool console;          /* -c */
	bool trace;            /* -t: accepted, no effect (DATA: jump-table slot = default) */
	u32  given;            /*@ OMCID_OPT_* (omcid_config.h): the keys a value was parsed for (TASKS #619: argv overrides) */
};
/* returns 0 = run, 1 = exit with status 0 (help / version / a bad value: stock2 prints and leaves rc 0, DATA main
 * 0x403490). Messages (stock2's wording) are appended to out. */
int omcid_opts_parse(struct omcid_opts *o, int argc, char *const argv[], strbuf *out);
/* -v prints the build record (src/common/omng_build.h: omci-utils-ng's version, release and git commit). The daemon reads it
 * and hands it in before the parse; NULL (or never called) = none found. The pointer is kept. */
void omcid_opts_build_record(const char *rec);

/* ---- startup (omcid_startup.c): omci_init 0x408370 / omci_api_init 0x432538 / omci_api_start 0x432bd0 ---- */
#define OMCID_FD_ONU      0   /* stock2 api+8  */
#define OMCID_FD_OPTIC    1   /* stock2 api+12 */
#define OMCID_FD_ONU_EV   2   /* stock2 api+16: event FIFO, enables, test mode */
#define OMCID_FD_OPTIC_EV 3   /* stock2 api+20 */
int  omci_api_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size);
void omcid_run_defaults(struct omci_ctx *ctx);     /* lct 0xFF, notify dev 0x0A (the OMCC is omcid_omcc_set's) */
/* -o (stock2 omci_init 0x408464 -> omcc_version_set 0x408318, compared as a u32): the ONE OMCC setter — the equipment
 * group's store (omcid_omcc_version_set; a value > 255 is unknown to stock2's ranges -> the 0x82 default, as there)
 * and its bit mirrored into ctx->omcc_mask (QoS's omcid_omcc_mask / omcid_omcc_isset read it, so does the MIB) */
void omcid_omcc_set(struct omci_ctx *ctx, u32 omcc);
int  omci_api_init_seq(struct omci_ctx *ctx);      /* CAPABILITY, PORTMAP, GTC_CFG, then the event start */
int  omci_api_event_start(struct omci_ctx *ctx);   /* 0x43433c: event mask, OMCI MT mask, optic event, test mode */
int  omci_api_start(struct omci_ctx *ctx);         /* 0x432bd0: the GPE bring-up */
int  omci_api_start_resume(struct omci_ctx *ctx);  /* its arm when the line is already up: the meter record + SCE */ /*@ TASKS #634 */
int  omci_api_mib_destroy_tail(struct omci_ctx *ctx);   /* mib_destroy's api part (FWD cleanup, the two meter resets) */
/* the driver ids the startup uses (each = OUR driver's live GE() id AND the literal stock2 loads — site cited in .c) */
#define OMCID_IOC_GPE_CAPABILITY_GET      0x401c0461u
#define OMCID_IOC_ONU_PORTMAP_GET         0x400c0111u
#define OMCID_IOC_GTC_CFG_GET             0x403a0302u
#define OMCID_IOC_GTC_CFG_SET             0x803a0301u
#define OMCID_IOC_GPE_OMCI_MT_ENABLE_SET  0x80040478u
#define OMCID_IOC_OPTIC_EVENT_SET         0x8004dc01u
#define OMCID_IOC_ONU_TEST_MODE_SET       0x8020010bu
#define OMCID_IOC_GPE_FWD_TABLES_CLEANUP  0x20000531u
#define OMCID_IOC_GPE_SCE_VERSION_GET     0xc008054fu
#define OMCID_IOC_ONU_LINE_ENABLE_GET     0x40040108u
#define OMCID_IOC_ONU_LINE_ENABLE_SET     0x80040107u
#define OMCID_IOC_GPE_LL_MODULES_ENABLE   0x80340445u
#define OMCID_IOC_GPE_EXC_QUEUE_CFG_SET   0x80140543u
#define OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET 0xc040040au
#define OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET 0x80400409u
#define OMCID_IOC_GPE_EGRESS_PORT_CFG_GET 0xc018042cu
#define OMCID_IOC_GPE_EGRESS_PORT_CFG_SET 0x8018042bu
#define OMCID_IOC_GPE_METER_CREATE        0x40040410u
#define OMCID_IOC_GPE_METER_DELETE        0x80040411u
#define OMCID_IOC_GPE_METER_CFG_SET       0x801c0412u
#define OMCID_IOC_GPE_METER_CFG_GET       0xc01c0413u
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET   0x40b00524u
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET   0x80b00525u
#define OMCID_EVENT_MASK                  0x00346018u  /* stock2 pool 0x43441c: events 3 4 13 14 18 20 21 */
#define OMCID_SCE_CONSTANTS_SIZE          176u

/* ---- transport helpers (omcid_omci.c) ---- */
/* the bytes stock2 hands FIO_GPE_OMCI_SEND for a built frame (0x432390): baseline = the 40-byte body + the
 * 00 00 00 28 trailer (44, NO MIC), extended = 10 + content (no MIC, content capped at 1966); 0 = not sendable */
u32  omci_tx_wire_len(const u8 *frame, u32 len);
/*@ does stock2 send this response? (the action thread sends only when the response's AK bit is set, @0x409a8e) */
bool omci_rsp_wants_reply(const u8 *frame, u32 len);
/*@ ================================================================== the alarm group (omcid_alarm.c / omcid_alarm.h)
 * me.flags bit owned by the alarm group: set the first time the alarm module keeps state for an ME (its alarm bitmap,
 * NO_UPLOAD flag, ARC timer). mib_me_create memsets the ME, so a re-created instance starts without it and the module
 * starts that instance's record afresh — the lifetime stock2 gets from its per-ME malloc'd bitmap (alarm_bitmap_alloc
 * @0x42910a). Other groups: allocate your me.flags bits from the low end. */
#define OMCI_ME_F_ALARM 0x80000000u

#endif /* OMCID_H */
