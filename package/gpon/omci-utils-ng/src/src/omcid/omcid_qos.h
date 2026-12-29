/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_qos.h — the QoS handler group of OUR omcid (TASKS #375): Traffic descriptor (280), Traffic scheduler (278),
 * Priority queue (277), and the datapath legs groups 1-2 deferred to it (the T-CONT mapper + GET slot loop, the GEM port
 * network CTP's US/DS forwarding tables, exception profiles, meters, shapers, DS egress-queue selection and the
 * traffic-management-option-1 GEM -> priority-queue allocator; the MAC bridge port meters).
 *
 * Everything here is DATA from stock2's shipped omcid (md5 5a40144b, MIPS16e; `port_scoping/scripts/mips16_dis.py`),
 * each function's stock2 VA cited at its definition in omcid_api_qos.c / omcid_me_qos.c; ioctl ids = OUR driver's LIVE
 * drv_onu_abi751_tables.c GE() ids, each equal to the literal stock2 loads (pool VA cited); struct layouts = OUR mod_onu
 * DWARF (`./struct_offset.py --ko <mod_onu.ko> --dump <name>`), every member a native u32 (no padding).
 */
#ifndef OMCID_QOS_H
#define OMCID_QOS_H
#include "omcid.h"
#include "base/base.h"

/* ================================================================================ ioctl ids (DATA) ========== */
#define OMCID_IOC_GPE_STATUS_GET           0x40140403u /* GE nr 0x03, gpe_status 20 B */
#define OMCID_IOC_GPE_EQUEUE_CREATE        0x800c0407u /* GE nr 0x07, gpe_equeue_create 12 B; stock2 pool 0x440578 */
#define OMCID_IOC_GPE_EQUEUE_DELETE        0x80040408u /* GE nr 0x08, gpe_equeue 4 B; pool 0x4400e8 */
#define OMCID_IOC_GPE_EQUEUE_CFG_SET       0x80400409u /* GE nr 0x09, gpe_equeue_cfg 64 B; pool 0x440300 (#69: see below) */
#define OMCID_IOC_GPE_EQUEUE_CFG_GET       0xc040040au /* GE nr 0x0a, in 4 / out 64; pool 0x4402f8, 0x43b880 */
#define OMCID_IOC_GPE_SCHED_CFG_SET        0x800c040eu /* GE nr 0x0e, gpe_scheduler_cfg 12 B; pool 0x4428e4 */
#define OMCID_IOC_GPE_SCHED_CFG_GET        0xc00c040fu /* GE nr 0x0f, in 4 / out 12; pool 0x4428e0 */
#define OMCID_IOC_GPE_METER_CREATE         0x40040410u /* GE nr 0x10, gpe_meter 4 B out; pool 0x445ac4 */
#define OMCID_IOC_GPE_METER_DELETE         0x80040411u /* GE nr 0x11, gpe_meter 4 B; pool 0x445b34 */
#define OMCID_IOC_GPE_METER_CFG_SET        0x801c0412u /* GE nr 0x12, gpe_meter_cfg 28 B; pool 0x445c60 */
#define OMCID_IOC_GPE_SCHED_CREATE         0x8024041fu /* GE nr 0x1f, gpe_sched_create 36 B; pool 0x442788 */
#define OMCID_IOC_GPE_SCHED_DELETE         0x80040420u /* GE nr 0x20, gpe_scheduler_idx 4 B; pool 0x4427a0 */
#define OMCID_IOC_GPE_TBS_CFG_SET          0x801c0422u /* GE nr 0x22, gpe_token_bucket_shaper_cfg 28 B; pool 0x442088 */
#define OMCID_IOC_GPE_TBS_CREATE           0x80080446u /* GE nr 0x46, gpe_token_bucket_shaper 8 B; pool 0x442798 */
#define OMCID_IOC_GPE_TBS_DELETE           0x80080447u /* GE nr 0x47, gpe_token_bucket_shaper 8 B; pool 0x442848 */
#define OMCID_IOC_GPE_EQUEUE_GET           0xc00c044au /* GE nr 0x4a, in 4 / out gpe_equeue_create 12; pool 0x4400dc */
#define OMCID_IOC_GPE_SCHED_GET            0xc024044bu /* GE nr 0x4b, in 4 / out gpe_sched_create 36; pool 0x442780 */
#define OMCID_IOC_GPE_EQUEUE_PATH_GET      0xc1380455u /* GE nr 0x55, in 4 / out gpe_equeue_path 312; pool 0x43b884 */
#define OMCID_IOC_GPE_EGRESS_PORT_ENABLE   0x80040462u /* GE nr 0x62, gpe_epn 4 B; pool 0x442790 */
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET    0x40b00524u /* GE TABLE nr 0x24, gpe_sce_constants 176 B; pool 0x43b964 */
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET    0x80b00525u /* GE TABLE nr 0x25, 176 B; pool 0x43b968 */
#define OMCID_IOC_GPE_ANI_EXC_CFG_SET      0x800c0545u /* GE TABLE nr 0x45, gpe_ani_exception_cfg 12 B; pool 0x433354 */
#define OMCID_IOC_GPE_ANI_EXC_CFG_GET      0xc00c0546u /* GE TABLE nr 0x46, in 4 / out 12; pool 0x433350 */
#define OMCID_IOC_GPE_EXC_PROFILE_CFG_SET  0x800c0549u /* GE TABLE nr 0x49, gpe_exception_profile_cfg 12 B; pool 0x43334c */
#define OMCID_IOC_GPE_EXC_PROFILE_CFG_GET  0xc00c054au /* GE TABLE nr 0x4a, in 4 / out 12; pool 0x433348 */
/*@ ⚠ #69 (CLAUDE.md HAZARDS, port_scoping/EGRESS_QUEUE_CFG_SET_ORACLE_SPEC_2026-08-07.md §0): the DRIVER's
 * gpe_egress_queue_cfg_set is the call that once hung the board. This group issues it exactly where stock2's omcid
 * does — once per priority-queue create/update, after a CFG_GET of the same queue — and nowhere else. */

/* GPE table ids + data sizes this group adds (DATA: `li a1,<id>` / `li a3,<size>` at the stock2 sites cited) */
#define OMCID_GPE_TBL_US_GEM_PORT_ID 33u /*@ = OMCID_GPE_TBL_US_GEM_PORT (us_add @0x445696 `li v0,33`) */

/* constants (DATA) */
#define OMCID_SCHED_INDEX_TCONT      93u        /*@ scheduler 93 + epn feeds T-CONT epn (`addiu v0,93` @0x4425c2/0x4403ea) */
#define OMCID_SCHED_DS_TBS           67u        /*@ the DS scheduler that owns a shaper (`cmpi a0,67` @0x4426b0) */
#define OMCID_SCHED_DS_TBS_ID        128u       /*@ its shaper's pq_tbs map key (`li a2,128` @0x4426bc) */
#define OMCID_TBS_DS_INPUT           0x218u     /*@ its tbs_scheduler_block_input (`li v0,536` @0x4426fa) */
/*@ OMCID-FIX(driver shapers kept) (W1151): the three token-bucket shapers mod_onu creates for ITSELF at gpe_init, before any
 * omcid runs — 7.5.1 gpe_shaper_create @0x29778 takes the first index from 64 (`li s0,0x40` @0x297b8) whose link reads free
 * (0x3ff, seeded for all 256 by tmu_init @0x65810), once per CPU egress port it shapes (the three calls of 0x2b258 @0x2b3dc:
 * epn 68 = the "host" netdev's path at 64,000 B/s, epn 69 and 71 at 10,493,125 B/s) -> indices 64, 65, 66, on every unit
 * (the live unit and all 48 tester TBST captures). The pq_tbs allocator skips them; see qmap_id_map. */
#define OMCID_TBS_DRIVER_FIRST       64u
#define OMCID_TBS_DRIVER_LAST        66u
#define OMCID_UNI3_EGRESS_PORT       67u        /*@ DS egress port = 67 - physical LAN port (`li v1,67` @0x440434) */
#define OMCID_EQ_RESERVATION_THR     40u        /*@ reservation_threshold (`li v0,40` @0x440292) */
#define OMCID_TD_RATE_MAX            312500000u /* CIR/PIR bound (pool 0x44238c) — 2.5 Gbit/s in bytes/s */
#define OMCID_TD_BURST_MAX           0x000fffffu/* CBS/PBS bound (pool 0x442388) */
#define OMCID_TBS_CLEAN_RATE         312500000u /* shaper_clean cir/pir (pool 0x442400) */
#define OMCID_TBS_CLEAN_BURST        16000000u  /* shaper_clean cbs/pbs (pool 0x442404) */
#define OMCID_EXC_PROFILE_GEM        5u         /* the GEM ports' exception profile, both directions (`li a3,5`) */
#define OMCID_EXC_IGMP_MLD           0x00800000u/* the mcc exception bit (pool 0x43b83c) */
#define OMCID_API_NOT_AVAIL          (-3)       /* DATA: the `-3` the colour-marking / port-map helpers return */

/* ============================================================================= driver structs (DATA: DWARF) == */
struct gpe_equeue_create {     /* 12 B (also FIO_GPE_EGRESS_QUEUE_GET's output) */
	u32 index;
	u32 egress_port_number;
	u32 scheduler_input;
};
struct gpe_equeue_cfg {        /* 64 B */
	u32 index, enable, sbin_enable, weight, wred_enable, avg_weight, size, reservation_threshold;
	u32 drop_threshold_red, drop_threshold_green_max, drop_threshold_green_min;
	u32 drop_threshold_yellow_max, drop_threshold_yellow_min;
	u32 drop_probability_green, drop_probability_yellow, coloring_mode;
};
struct gpe_equeue_path_level { /* 32 B */
	u32 sbid, leaf, sie, sit, iwgt, qsid, soe, lvl;
};
struct gpe_equeue_path {       /* 312 B */
	u32 lvl, sbid, qe, epn, omid, epe;
	struct gpe_equeue_path_level info[9];
};
struct gpe_sched_create {      /* 36 B (also FIO_GPE_SCHEDULER_GET's output) */
	u32 index, use_tcont, level, scheduler_id, port_idx, connected_scheduler_index, use_regular;
	u32 scheduler_policy, priority_weight;
};
struct gpe_scheduler_cfg {     /* 12 B */
	u32 index, output_enable, weight;
};
struct gpe_meter_cfg {         /* 28 B */
	u32 index, cir, pir, cbs, pbs, color_aware, mode;
};
struct gpe_token_bucket_shaper_cfg { /* 28 B */
	u32 index, enable, mode, cir, pir, cbs, pbs;
};
struct gpe_token_bucket_shaper {     /* 8 B */
	u32 index, tbs_scheduler_block_input;
};
struct gpe_exception_profile_cfg {   /* 12 B */
	u32 exception_profile, ingress_exception_mask, egress_exception_mask;
};
struct gpe_ani_exception_cfg {       /* 12 B */
	u32 gem_port_index, ds_exception_profile, us_exception_profile;
};
#define OMCID_SCE_CONSTANTS_WORDS   44u  /* gpe_sce_constants, 176 B */
#define OMCID_SCE_ANI_PCP_EN_WORD   28u  /*@ ani_pcp_en @0x70 (DWARF; stock2 `sw v0,144(sp)` with the struct at sp+32) */

/* table-entry fields this group adds ({data word, shift, mask} from OUR DWARF, as omcid.h) */
#define USG_EGRESS_QUEUE_INDEX  0,  0, 0xffu
#define USG_METER_EN            0, 31, 0x1u
#define USG_METER_ID            1,  0, 0x1ffu
#define DSG_METER_EN            2,  9, 0x1u
#define DSG_METER_ID            2,  0, 0x1ffu
#define DSG_QUEUE_SEL_MODE      3, 21, 0x1u
#define DSG_EGRESS_QUEUE_OFF    3,  3, 0x7u

/* ================================================================================= the group's maps ========== */
enum omci_qos_map { QOS_MAP_TCONT, QOS_MAP_GEMCTP, QOS_MAP_DS_METER, QOS_MAP_US_METER, QOS_MAP_PQ_TBS };
int  omci_qos_map_index_get(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 *idx);
int  omci_qos_map_explicit(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 idx);
int  omci_qos_map_id_remove(struct omci_ctx *ctx, enum omci_qos_map t, u32 id);

/* ========================================================================= daemon options / MIB reads ======== */
u32  omcid_omcc_mask(const struct omci_ctx *ctx);          /* ctx->omcc_mask, 0 -> 128 (stock2's launch default) */
bool omcid_omcc_isset(const struct omci_ctx *ctx, u32 attr_omcc_mask);   /*@ stock2 @0x4086a0 */
bool omcid_iop_isset(const struct omci_ctx *ctx, u32 mask);              /*@ stock2 @0x408cec (direct mask) */
u8   omcid_traffic_management_opt(struct omci_ctx *ctx);   /* ONU-G (256,0) attr 4, read through the MIB */

/*@ ================================================= THE UNIT OF THE OLT'S TRAFFIC DESCRIPTORS (W1457 UC, TASKS #835) =====
 * G.988 9.2.12 states ME 280's CIR / PIR in bytes per second; stock2 reads them so unless its IOP mask has 0x10, which reads
 * them as kbit/s (x125: ME 280 me_update @0x4242a0; ours tests the bit as every IOP bit is tested: omcid_iop_isset(ctx,
 * 0x10u)). THE LINES WE HOLD (DATA, port_scoping/a4_specs/W1457_parts/UC.md §1):
 * a Huawei OLT at OMCC version 0x80 sends kbit/s to an ONT that presents the vendor id HWTC — three OLTs (ds8's, the Saudi
 * line's, the household's trial E5), the same subscriber's limits x125 smaller than at 0x85 / 0xA0 or than to the household's
 * PTIN ONT at 0x80 on the same line — and bytes per second at 0x85 and 0xA0 and to the PTIN ONT at 0x80; a rate above 2,500,000
 * is bytes per second on every line; every other OLT maker sends bytes per second or no limit. Another vendor at 0x80 reads bytes
 * per second on the strength of one vendor (PTIN) on one OLT (said in its reason). OMCC 0x81-0x84 and the other versions no line
 * shows: bytes per second, OPEN. OMCID-FIX(td unit chosen): stock2 takes the
 * unit from -i alone; ours decides it at each descriptor with THE PRECEDENCE every setting has:
 *   owner    ctx->iop_by OWNER (his custom profile's iop_mask, -i, the CLI's ims) with bit 0x10 SET: kbit/s, whatever the
 *            line shows. A mask of his WITHOUT the bit states nothing about the unit (he changed another switch, or none): the
 *            layers below decide — a mask given for another switch must not fix the unit at bytes (the cap seen on three lines)
 *   line     the OLT named itself this MIB session (OLT-G attribute 1), or a descriptor holds a rate above
 *            OMCID_TD_KBIT_MAX: omcid_td_unit_rule
 *   model    ctx->iop_by MODEL with bit 0x10 set: kbit/s
 *   default  bytes per second (G.988)
 * An OLT that sends bytes per second to a line the rule reads as kbit/s gets limits 125 times too high (the upload not limited
 * by the module; the OLT's own grant still is): the harmless side of a wrong unit, and the one the page names.
 * A change of the unit re-programs every descriptor of the MIB at once (each TD's meters / shapers: omci_api_..._update).
 * Read-only for the documents: omcid_td_unit_now (omcid.json `td_unit`, the Service Map's `td_unit` and each rate's pir_kbps). */
#define OMCID_TD_KBIT_MAX    2500000u     /* the largest rate a kbit/s reading allows: x125 = 312,500,000 B/s (OMCID_TD_RATE_MAX,
					   * 2.5 Gbit/s), above every GPON line rate */
enum { OMCID_TDU_BY_DEFAULT = 0, OMCID_TDU_BY_MODEL, OMCID_TDU_BY_LINE, OMCID_TDU_BY_OWNER };
enum {
	OMCID_TDU_WHY_DEFAULT = 0,     /* nothing tells: G.988's bytes per second */
	OMCID_TDU_WHY_STATED,          /* the owner's or the model's mask (bit 0x10) */
	OMCID_TDU_WHY_HUAWEI_KBIT,     /* a Huawei OLT, OMCC 0x80, ONU-G HWTC, no rate above OMCID_TD_KBIT_MAX: kbit/s */
	OMCID_TDU_WHY_HUAWEI_OMCC,     /* a Huawei OLT, OMCC 0x85 or 0xA0 (recorded): bytes per second */
	OMCID_TDU_WHY_HUAWEI_OMCC_OPEN,/* a Huawei OLT, an OMCC version no line shows (0x81-0x84, …): bytes per second, OPEN */
	OMCID_TDU_WHY_HUAWEI_VENDOR,   /* a Huawei OLT, OMCC 0x80, another ONU-G vendor id: bytes per second (PTIN recorded) */
	OMCID_TDU_WHY_OTHER_OLT,       /* an OLT of another maker: bytes per second */
	OMCID_TDU_WHY_TOO_LARGE,       /* a rate above OMCID_TD_KBIT_MAX: bytes per second */
};
struct omcid_td_unit {
	bool kbit;                     /* CIR / PIR read as kbit/s (x125) */
	u8   by, why;                  /* OMCID_TDU_BY_* / OMCID_TDU_WHY_* */
	bool olt_known;                /* the OLT named a vendor id this MIB session (omcid_olt_named) */
	u8   olt[4];                   /* that vendor id */
	u8   onu[4];                   /* ONU-G attribute 1 as the OLT reads it */
	u8   omcc;                     /* ONU2-G attribute 2 as the OLT reads it */
	u32  largest;                  /* the largest CIR / PIR of the MIB's descriptors, as sent */
};
/* THE RULE (pure): what the line shows — *why one of HUAWEI_KBIT / HUAWEI_OMCC / HUAWEI_OMCC_OPEN / HUAWEI_VENDOR / OTHER_OLT /
 * TOO_LARGE, or DEFAULT when nothing tells (no OLT named, no rate too large for kbit/s). true = kbit/s */
bool omcid_td_unit_rule(bool olt_known, const u8 *olt, u8 omcc, const u8 *onu, u32 largest, u8 *why);
/* the decision for ctx / mib (the precedence above); extra = a descriptor not yet in mib's list (NULL: none) */
void omcid_td_unit_decide(struct omci_ctx *ctx, struct mib *mib, const struct me *extra, struct omcid_td_unit *u);
/* decide again; a changed unit re-programs every ME 280 of mib (an OLT-G Set, the CLI's ims) */
void omcid_td_unit_refresh(struct omci_ctx *ctx, struct mib *mib);
const struct omcid_td_unit *omcid_td_unit_now(void);   /* the decision the descriptors were last programmed under (all zero =
							* bytes per second, by default, after a MIB build or reset) */
u32  omcid_td_kbit(u32 rate, bool kbit);               /* a rate as programmed, in kbit/s (bytes/s x 8 / 1000, rounded down) */
const char *omcid_td_unit_by_name(u8 by);              /* owner | line | model | default */
const char *omcid_td_unit_why_name(u8 why);            /* the word of a why */
/* one line, English: why the unit is what it is (omcid.json / the Service Map `text`; the page shows it) — into out */
void omcid_td_unit_text(const struct omcid_td_unit *u, char *out, u32 cap);
struct omcid_rb_ops;
void omcid_td_unit_render(const struct omcid_rb_ops *rb, const char *name);   /* the `td_unit` table; null before a decision */

/* ================================================================================== omci_api: TD (280) ====== */
int omci_api_traffic_descriptor_update(struct omci_ctx *ctx, u16 me_id, u32 cir, u32 pir, u32 cbs, u32 pbs,
				       u8 color_mode, u8 ingress_color_marking, u8 egress_color_marking, u8 meter_type);
int omci_api_traffic_descriptor_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_traffic_descriptor_get(struct omci_ctx *ctx, u32 td_idx, struct omci_qos_td *out);
int omci_api_traffic_descriptor_meter_attach(struct omci_ctx *ctx, u32 td_idx, u8 meter_idx);
int omci_api_traffic_descriptor_meter_detach(struct omci_ctx *ctx, u8 meter_idx);
int omci_api_traffic_descriptor_shaper_attach(struct omci_ctx *ctx, u32 td_idx, u8 shaper_idx);
int omci_api_traffic_descriptor_shaper_detach(struct omci_ctx *ctx, u32 td_idx);
int omci_api_shaper_set(struct omci_ctx *ctx, u32 td_idx, u32 shaper_idx);
int omci_api_shaper_clean(struct omci_ctx *ctx, u32 td_idx);
int omci_api_meter_create(struct omci_ctx *ctx, u32 *meter_idx);
int omci_api_meter_delete(struct omci_ctx *ctx, u8 meter_idx);
int omci_api_meter_set(struct omci_ctx *ctx, u16 meter_idx, const struct omci_qos_td *td);

/* ======================================================================== omci_api: scheduler (278) ======== */
int omci_api_traffic_scheduler_create(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight);
int omci_api_traffic_scheduler_update(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight);
int omci_api_traffic_scheduler_destroy(struct omci_ctx *ctx, u16 me_id);

/* ================================================================== omci_api: priority queue (277) ========== */
struct omci_pq_params {        /* the 15 hardware-relevant attributes, in stock2's argument order (create/update) */
	u16 discard_block_cnt_reset_interval;   /* attr 4 — passed, never used by the driver path (stock2 the same) */
	u16 discard_block_thr;                  /* attr 5 — idem */
	u8  weight;                             /* attr 8 */
	u16 back_pressure_oper;                 /* attr 9  — passed, unused */
	u32 back_pressure_time;                 /* attr 10 — passed, unused */
	u16 back_pressure_occur_thr;            /* attr 11 — passed, unused */
	u16 back_pressure_clear_thr;            /* attr 12 — passed, unused */
	u16 green_min, green_max, yellow_min, yellow_max;   /* attr 13, OMCI units */
	u8  prob_green, prob_yellow;            /* attr 14 */
	u8  avg_coef;                           /* attr 15 */
	u8  dpcm;                               /* attr 16, drop precedence colour marking */
	bool longer;                            /* twice the length, at most OMCID_PQ_LONG: a download queue of a port at 1 Gbit/s */
	bool early;                             /* an upload queue whose dropping the OLT did not set: OMCID_PQ_EARLY_* */
};
/* AN UPLOAD QUEUE DROPS EARLY. mod_onu holds the router back while its packet memory fills (drv_onu_fsqm_pause.h), so nothing was ever
 * dropped here, no sender slowed down, and what waited did so in the router: some hundred ms in one whose hardware queues it. Single
 * packets go from a filling of _FROM units of 512 bytes on (never more than two fifths of the queue), 1 % of them at its full
 * length. The filling is averaged over 2^_AVG looks: a burst passes, a backlog that stays is answered */
#define OMCID_PQ_EARLY_FROM 512u
#define OMCID_PQ_EARLY_PROB 41u         /* of 4096 */
#define OMCID_PQ_EARLY_AVG 9u
/* the length a download queue is given at most where it is made longer, in the driver's unit (512 bytes). mod_onu's PAUSE marks at
 * 1 Gbit/s lie above it (drv_onu_fsqm_pause.h FSQM_PAUSE_DOWN_1G = 8 segments of 64 bytes a unit): change both together */
#define OMCID_PQ_LONG 1024u
/* the driver says a LAN port's link is up at `speed` (its status words: 4 = 1 Gbit/s, 5 = 2.5): that port's download queues get the
 * length that goes with it. The speed is kept over MIB builds; queues made later take it */
void omcid_qos_port_speed(struct omci_ctx *ctx, u8 port, u32 speed);
int omci_api_priority_queue_create(struct omci_ctx *ctx, u16 me_id, u32 related_port, u16 sched_ptr,
				   const struct omci_pq_params *p);
int omci_api_priority_queue_update(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *p);
int omci_api_priority_queue_destroy(struct omci_ctx *ctx, u16 me_id);
/* own = NULL: the size as the driver holds it; else the size these thresholds make (a queue made longer than they say) */
int omci_api_priority_queue_alloc_size_get(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *own, u16 *size);
int omci_api_priority_scale_get(struct omci_ctx *ctx, u32 *scale);
int omci_api_priority_queue_drop_precedence_color_marking_set(struct omci_ctx *ctx, u8 dir, u8 lan, u8 cm);
int omci_api_uni2lan(struct omci_ctx *ctx, u16 uni_me_id, u8 *lport);
int omci_api_lport2port(struct omci_ctx *ctx, u8 lport, u8 *pport);

/* ======================================================== omci_api: T-CONT legs (group 1 deferred) ========== */
int omci_api_tcont_set(struct omci_ctx *ctx, u16 me_id, u16 alloc_id);
int omci_api_tcont_delete(struct omci_ctx *ctx, u16 me_id);

/* ====================================================== omci_api: GEM-port legs (group 1 deferred) ========== */
int omci_api_gem_port_us_add(struct omci_ctx *ctx, u16 gpix, u8 egress_queue_index);
int omci_api_gem_port_us_delete(struct omci_ctx *ctx, u16 gpix);
int omci_api_gem_port_ds_delete(struct omci_ctx *ctx, u16 gpix);
int omci_api_gem_port_ds_ingress_color_marking_set(struct omci_ctx *ctx, u16 gpix, u8 marking);
int omci_api_gem_port_ds_prio_selection_modify(struct omci_ctx *ctx, u16 gpix, u8 enable, u16 prio);
int omci_api_ani_exception_setup(struct omci_ctx *ctx, u8 gpix, u32 dir, u8 profile, u32 ing_set, u32 ing_clr,
				 u32 eg_set, u32 eg_clr);
int omci_api_gemport_meter_add(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id, u16 td_ptr);
int omci_api_gemport_meter_delete(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id);
int omci_api_gem_port_shaper_add(struct omci_ctx *ctx, u16 gpix, u16 queue_ptr, u16 td_ptr);
int omci_api_gemport_shaper_delete(struct omci_ctx *ctx, u16 gpix, u16 td_ptr);
int omci_api_ani_pcp_set(struct omci_ctx *ctx, u8 enable);
/* the full 7.5.1 GEM-CTP destroy (group 1's 3-argument prototype in omcid.h forwards here with td_ptr 0xffff) */
int omci_api_gem_port_network_ctp_destroy(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 us_td_ptr);

/* ===================================================== omci_api: MAC bridge port meters (group 2 legs) ====== */
int omci_api_bridge_port_meter_attach(struct omci_ctx *ctx, u32 td_idx, u16 me_id, bool ingress, u32 *meter_idx);

/* ======================================================================== ME level (omcid_me_qos.c) ========= */
/*@ The ctx-carrying shutdown of every class this group owns or finishes (262, 268, 277, 278, 280): what stock2's
 * me_shutdown does for that class. The framework's me_shutdown slot has no ctx (DESIGN §11, group 1's open item), so a
 * MIB-Reset cannot reach it yet; Delete actions call it directly. Returns OMCI_MR_OK or OMCI_MR_PROC_ERR. */
enum omci_result omcid_qos_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);
void omcid_qos_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me);   /* the me_class.shutdown_ex form */
enum omci_result omcid_tcont_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);    /* omcid_me_datapath.c */
enum omci_result omcid_gemctp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);   /* omcid_me_datapath.c */
/*@ the GEM-CTP me_validate (stock2 @0x417948) — exported for group 1's me_class */
enum omci_result omcid_gemctp_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
/* THE UPSTREAM QUEUE OF A GEM PORT (omcid_me_datapath.c): the priority-queue pointer the module hands the driver for the GEM
 * port on CTP me (ME 268), by the traffic management option the module runs, the direction and the two pointers — read by the
 * programming (take true: option 1's allocator takes a queue) and by the Service Map (take false: read only). *pq = that
 * pointer (unchanged on NONE). Above OMCID_USQ_DOWN = an upstream queue */
enum omcid_usq {
	OMCID_USQ_NONE,          /* option 1's allocator has no queue for it */
	OMCID_USQ_DOWN,          /* the direction carries no upstream traffic (no upstream row is written) */
	OMCID_USQ_STORED,        /* attr 4 as the OLT wrote it */
	OMCID_USQ_ALLOC,         /* option 1, both directions: the allocator's queue */
	OMCID_USQ_TCONT_FIRST,   /* option 2, both directions, attr 4 == attr 2: the T-CONT's first upstream queue */
	OMCID_USQ_CARRIED        /*@ W1439 FHB: attr 4 names no queue the module holds — the T-CONT's first upstream queue, attr 4 kept */
};
enum omcid_usq omcid_gemctp_us_queue(struct omci_ctx *ctx, struct mib *mib, const struct me *me, bool take, u16 *pq);

#endif /* OMCID_QOS_H */
