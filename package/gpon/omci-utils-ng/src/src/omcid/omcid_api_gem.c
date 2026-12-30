/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_gem.c — the GEM/T-CONT datapath omci_api layer (PURE tier, host + mips).
 *
 * This is the FIRST per-ME omci_api group (TASKS #375 pattern-setter): each function builds exactly ONE driver
 * struct (DATA layout from OUR mod_onu DWARF, pinned in omcid.h) and issues the LIVE ioctl (DATA id from OUR
 * drv_onu_abi751_tables.c GE() table, each matched to stock2's shipped-omcid literal pool — SPEC_ioctl_abi.md).
 *
 * D6 arg-order confirmation (brief): the 4.5.0 omci_api source (external_repos/MrLenin_8311-lantiq-firmware/
 * .../gpon_omci_api-4.5.0/src/me/omci_api_*.c) is the structural reference; every struct field assignment below
 * was re-confirmed against OUR DWARF (field offset/width) and, for T-CONT, against stock2's shipped omcid
 * disassembly (CREATE @0x441b70: epn=me_id&0xff@0, policy=(policy?:1)@4, size 8; SET @0x441d00: GET-then-SET,
 * reg_egress_port=me_id&0xff@8, size 16). Tagged at each site. Where the binary and the 4.5.0 source disagree the
 * binary wins (e.g. gpe_tcont_cfg is 8 B here, NOT the MrLenin header's 16 B — DWARF + ioctl size both say 8).
 *
 * WHY PURE (not the MIPS-only omcid_api.c): the per-ME handlers (omcid_me_datapath.c) are PURE and must call this
 * layer in the host+mips unit test. The real device is reached ONLY through ctx->dev_issue (omci_api_issue), which
 * the daemon wires to dev_ctl at omci_ctx_open and the test wires to a capture shim — so no device code is linked
 * into the pure test. The full 7.5.1 side-effect chains (US/DS firmware tables, meters, shapers, exception
 * profiles, the mapper + GET-loop index discovery, the GEM-IWTP bridge walk) are LATER subsystems; each deferred
 * leg carries a TODO with its 4.5.0 line reference. This group lands the CORE datapath that carries a GEM.
 */
#include "omcid.h"
#include "omcid_place.h"   /* TASKS #672 R1: the LAN owner */
#include "omcid_qos.h"   /* the QoS group finishes the T-CONT and GEM-CTP legs (TASKS #375) */
#include "omcid_uni.h"   /* the LAN-port helpers (@0x446234 / @0x446624 / @0x4466b8) and map 31 for the 266 port walk */
#include "omcid_persona.h"   /* W1079: a failed driver request marks the RESOURCE REFUSAL's cause */
#if defined(__mips__)
#include "gpon/pon_hal.h"
#endif
#include "base/base.h"
#include <string.h>

/*@ The single driver-ioctl seam. Routes through ctx->dev_issue when bound (daemon -> dev_ctl on /dev/onu0; test ->
 * capture shim); a NULL hook / NULL ctx is a successful no-op (the host skeleton has no device). W1079: a request the driver
 * refuses (rc < 0) marks the frame's RESOURCE REFUSAL cause (omcid_persona.h) — what tells "could not fit" from "not here" */
static u32 g_issue_failed, g_issue_failed_cmd;   /* the multicast core's igmp.failed_last */ /*@ TASKS #841 (output only) */

u32 omci_api_issue_failed(u32 *cmd)
{
	if (cmd)
		*cmd = g_issue_failed_cmd;
	return g_issue_failed;
}

int omci_api_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (ctx && ctx->dev_issue) {
		int rc = ctx->dev_issue(ctx, cmd, data, size);
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);
		if (rc != 0) {
			g_issue_failed++;
			g_issue_failed_cmd = cmd;
		}
		return rc;
	}
	return 0;
}

int omci_api_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (ctx && ctx->dev_issue_optic) {
		int rc = ctx->dev_issue_optic(ctx, cmd, data, size);
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);
		return rc;
	}
	return 0;
}

/* ================================================================================ T-CONT (262) ============ */
/* DATA (4.5.0 omci_api_tcont_create l.20-35; stock2 omcid 0x441b70-92): epn = me_id & 0xff, policy coerced
 * 0 -> 1, struct gpe_tcont_cfg (8 B), FIO_GPE_TCONT_CREATE. */
int omci_api_tcont_create(struct omci_ctx *ctx, u16 me_id, u16 policy)
{
	struct gpe_tcont_cfg cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.epn = (u32)(me_id & 0xff);
	cfg.policy = policy ? policy : 1u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_CREATE, &cfg, sizeof cfg);   /* 8 B */
}

/*@ T-CONT set / delete: the full 7.5.1 bodies (the T-CONT mapper + the FIO_GPE_TCONT_GET slot walk) are the QoS group's
 * omci_api_tcont_set / omci_api_tcont_delete (omcid_api_qos.c, stock2 @0x441b9c / @0x441da4). */

/*@ DATA (4.5.0 omci_api_tcont_update l.139-147): alloc_id 0xff/0xffff -> delete, else set. CORRECTED vs 4.5.0: 7.5.1 has
 * no omci_api_tcont_update — ME 262's me_update @0x423a70 does this dispatch itself with an IOP gate in front of the
 * delete (omcid_me_datapath.c tcont_update); ours does too, so no such wrapper exists. */

/*@ CONFIRMED (stock2 omci_api_tcont_destroy @0x441e04 = 4.5.0 l.149-161): no ioctl — the T-CONT map entry is dropped if
 * there is one; always 0. (Called by ME 262's me_shutdown @0x423990, whose alloc_id argument it ignores.) */
int omci_api_tcont_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx;
	if (ctx && omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx) == OMCI_API_SUCCESS)
		(void)omci_qos_map_id_remove(ctx, QOS_MAP_TCONT, me_id);
	return 0;
}

/* ===================================================================== GEM port network CTP (268) ========= */
/*@ CORRECTED vs 4.5.0 (stock2 omci_api_gem_port_network_ctp_update @0x43b3d0, string 0x48d0f4). D6 — stock2's 12
 * arguments (me_id, gem_port_id, tcont_ptr, direction, us_pq_ptr, us_dpcm, us_ecm, us_td_ptr, ds_pq_ptr, ds_td_ptr,
 * mcc_enable) CONFIRMED vs ME 268 me_update @0x4178a0-0x4178e8; us_dpcm / us_ecm are 0 there and never read here, and
 * mcc_enable is the constant 1 (`li v0,1; sw v0,44(sp)` @0x4178dc), so this prototype (group 1's) carries the rest and
 * fixes mcc_enable = 1 -> the exception mask 0x00800000.
 *  1. GEMPORTCTP map (stock2 type 19, value gem_port_id << 16 | gpix) miss: FIO_GPE_GEM_PORT_GET by id; a failure means
 *     the port is new -> FIO_GPE_GEM_PORT_ADD {id, direction, encryption 0} (failure -> err); then explicit_map.
 *     A hit: FIO_GPE_GEM_PORT_SET {id, gpix, direction} (failure -> err); ours SETs the port's current state (a
 *     GEM_PORT_GET first) with those three replaced (the fix's comment at the arm).
 *  2. direction & 1 (US): us_add(gpix, us_pq & 0xff) (result only logged); ani_exception_setup(gpix, US, profile 5,
 *     egress |= mask) — a failure is RETURNED.
 *  3. direction & 2 (DS): DS ingress colour marking 3 (7.5.1; 4.5.0 1) (logged); ani_exception_setup(gpix, DS, 5,
 *     ingress |= mask) — failure returned; the DS GEM meter from ds_td_ptr (gemport_meter_add dir 2).
 *  4. direction & 1: traffic-management option (ONU-G attr 4) 1 -> a valid us_pq gets the TD's shaper
 *     (gem_port_shaper_add); option 2 -> the US GEM meter from us_td_ptr (gemport_meter_add dir 1) — 7.5.1 (4.5.0 had
 *     only the shaper, for any option).
 *  5. a valid ds_pq: FIO_GPE_EGRESS_QUEUE_CFG_GET (failure -> reset below); a disabled queue -> 0; else
 *     FIO_GPE_EGRESS_QUEUE_PATH_GET (failure -> 0); egress port 64..67 -> prio_selection_modify(gpix, 0, info[0].leaf);
 *     -> 0. No valid ds_pq (or the CFG_GET failed) -> prio_selection_modify(gpix, 0, 0) -> 0.
 *  err: a mapped gpix -> id_remove (its failure returned), -1. */
int omci_api_gem_port_network_ctp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 tcont_ptr,
					 u8 direction, u16 us_tm_ptr, u16 us_td_ptr, u16 ds_pq_ptr, u16 ds_td_ptr)
{
	struct gpe_gem_port g;
	u32 v = 0, gpix = 0xffffffffu;
	u32 exc = OMCID_EXC_IGMP_MLD;   /* mcc_enable = 1 */
	u8 tm;
	int rc;
	(void)tcont_ptr;
#if defined(__mips__)
	if (pon_hal_is_active() && (direction & 1u) && tcont_ptr != 0u && tcont_ptr != 0xffffu) {
		u32 tc_idx = 0u;
		if (omci_qos_map_index_get(ctx, QOS_MAP_TCONT, tcont_ptr, &tc_idx) == OMCI_API_SUCCESS)
			pon_hal_gem_tcont_hint(gem_port_id, (int)tc_idx);
		else
			pon_hal_gem_tcont_hint(gem_port_id, (int)(tcont_ptr & 0xffu));
	}
#endif
	memset(&g, 0, sizeof g);
	if (omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, me_id, &v) != OMCI_API_SUCCESS) {
		g.gem_port_id = gem_port_id;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, sizeof g) != 0) {
			memset(&g, 0, sizeof g);
			g.gem_port_id = gem_port_id;
			g.data_direction = direction;
			g.encryption_enable = 0;
			if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_ADD, &g, sizeof g) != 0)
				goto err;   /* "FIO_GPE_GEM_PORT_ADD %d failed" */
		}   /* else "gem_port_id %d already defined (gpix %d)" */
		gpix = g.gem_port_index;
		if (omci_qos_map_explicit(ctx, QOS_MAP_GEMCTP, me_id, ((u32)gem_port_id << 16) | gpix) != OMCI_API_SUCCESS)
			goto err;
	} else {
		/*@ OMCID-FIX(gem set keeps port state): the SET is the port's CURRENT state with only what ME 268 sets
		 * replaced (id, gpix, direction). Stock2's arm (0x43b558-0x43b5b0) SETs the buffer it zeroed at 0x43b47a, and the
		 * 7.5.1 gpe_gem_port_set (0x22224) writes what it is given: is_omci / is_mc (+0x8 / +0xc) as the GPIX's ingress
		 * queue, encryption_enable (+0x18) as the Port-ID's decryption bit (cleared for any value but 1) — so an OLT Set
		 * of a mapped CTP undid the OLT's PLOAM encryption and turned the multicast port (is_mc, from the type-6 bridge
		 * port) into a unicast one. The GET answers the three: the bit per Port-ID, is_omci / is_mc from the GPIX's
		 * ingress config, which the driver writes only for a port with downstream — so those two are carried only when
		 * the GET's port is this gpix and has downstream. A failed GET (no index for this Port-ID: a Set of attribute 1,
		 * or a removed port) keeps stock2's zeroed SET. */
		struct gpe_gem_port cur;
		gpix = v & 0xffffu;   /* "map gem_port_id %d - gpix %d already defined" */
		memset(&cur, 0, sizeof cur);
		cur.gem_port_id = gem_port_id;
		memset(&g, 0, sizeof g);
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &cur, sizeof cur) == 0) {
			g.encryption_enable = cur.encryption_enable;
			if (cur.gem_port_index == gpix && (cur.data_direction & 2u)) {
				g.gem_port_is_omci = cur.gem_port_is_omci;
				g.gem_port_is_mc = cur.gem_port_is_mc;
			}
		}
		g.gem_port_index = gpix;
		g.gem_port_id = gem_port_id;
		g.data_direction = direction;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_SET, &g, sizeof g) != 0)
			goto err;   /* "FIO_GPE_GEM_PORT_SET %d" */
	}
	if (direction & 1u) {
		(void)omci_api_gem_port_us_add(ctx, (u16)gpix, (u8)us_tm_ptr);
		rc = omci_api_ani_exception_setup(ctx, (u8)gpix, 1, OMCID_EXC_PROFILE_GEM, 0, 0, exc, 0);
		if (rc != 0)
			return rc;   /* "GEM port %d US exc profile set failed, %d" */
	}
	if (direction & 2u) {
		(void)omci_api_gem_port_ds_ingress_color_marking_set(ctx, (u16)gpix, 3);
		rc = omci_api_ani_exception_setup(ctx, (u8)gpix, 2, OMCID_EXC_PROFILE_GEM, exc, 0, 0, 0);
		if (rc != 0)
			return rc;   /* "GEM port %d DS exc profile set failed, %d" */
		(void)omci_api_gemport_meter_add(ctx, 2, (u16)gpix, me_id, ds_td_ptr);
	}
	if (direction & 1u) {
		tm = omcid_traffic_management_opt(ctx);
		if (tm == 1 && (u16)(us_tm_ptr - 1u) < 0xfffeu)
			(void)omci_api_gem_port_shaper_add(ctx, (u16)gpix, us_tm_ptr, us_td_ptr);
		if (tm == 2)
			(void)omci_api_gemport_meter_add(ctx, 1, (u16)gpix, me_id, us_td_ptr);
	}
	if ((u16)(ds_pq_ptr - 1u) < 0xfffeu) {
		struct gpe_equeue_cfg c;
		memset(&c, 0, sizeof c);
		c.index = ds_pq_ptr;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_GET, &c, sizeof c) == 0) {
			struct gpe_equeue_path p;
			if (!c.enable)
				return OMCI_API_SUCCESS;
			memset(&p, 0, sizeof p);
			p.lvl = ds_pq_ptr;   /* the request union's `in.index` overlays the first word */
			if (omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_PATH_GET, &p, sizeof p) != 0)
				return OMCI_API_SUCCESS;
			if (p.epn - 64u < 4u)
				(void)omci_api_gem_port_ds_prio_selection_modify(ctx, (u16)gpix, 0, (u16)p.info[0].leaf);
			return OMCI_API_SUCCESS;
		}
	}
	(void)omci_api_gem_port_ds_prio_selection_modify(ctx, (u16)gpix, 0, 0);
	return OMCI_API_SUCCESS;
err:
	if (gpix != 0xffffffffu) {
		rc = omci_qos_map_id_remove(ctx, QOS_MAP_GEMCTP, me_id);
		if (rc != OMCI_API_SUCCESS)
			return rc;   /*@ stock2 error_notify(262, ...) @0x43b82a first */
	}
	return OMCI_API_ERROR;
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_gem_port_network_ctp_destroy @0x43b888; its 4th argument is the UPSTREAM TD
 * pointer — ME 268 me_shutdown @0x417a74 passes data 7-8, where 4.5.0's shutdown passed the US traffic-management
 * pointer). Unmapped -> 0, no ioctl. Else: gemport_meter_delete DS then US, gemport_shaper_delete(td), US + DS GEM table
 * rows cleared, FIO_GPE_GEM_PORT_DELETE {gem_port_id} (result ignored), id_remove (failure returned). */
int omci_api_gem_port_network_ctp_destroy(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 us_td_ptr)
{
	struct gpe_gem_port g;
	u32 v = 0;
	u16 gpix;
	if (omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, me_id, &v) != OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	gpix = (u16)(v & 0xffffu);
	(void)omci_api_gemport_meter_delete(ctx, 2, gpix, me_id);
	(void)omci_api_gemport_meter_delete(ctx, 1, gpix, me_id);
	(void)omci_api_gemport_shaper_delete(ctx, gpix, us_td_ptr);
	(void)omci_api_gem_port_us_delete(ctx, gpix);
	(void)omci_api_gem_port_ds_delete(ctx, gpix);
	memset(&g, 0, sizeof g);
	g.gem_port_id = gem_port_id;
	(void)omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_DELETE, &g, 4u);          /* 4 B: gem_port_id only */
	return omci_qos_map_id_remove(ctx, QOS_MAP_GEMCTP, me_id);
}

/* ===================================================================== GEM interworking TP (266) ========== */
/*@ FIO_GPE_GEM_LOOP_CFG_SET (abi751 GPE_TABLE nr 52, _IOW 16 B; our drv_onu_gpe.c gpe_gem_loop_cfg_set reads in[0..3] =
 * {gem_port_index, aux_index, gem_port_loop_en, mac_swap}) — stock2 literal @0x445158, dev_ctl length 16 (`li v0,16`
 * @0x4450f4) */
#define OMCID_IOC_GPE_GEM_LOOP_CFG_SET 0x80100534u
struct gpe_gem_loop_cfg {
	u32 gem_port_index;
	u32 aux_index;        /* loop on: the US egress queue; off: the bridge port to restore */
	u32 gem_port_loop_en;
	u32 mac_swap;
};

/*@ stock2 .bss @0x4a3b70: one byte per GEM port index, the DS row's bridge port saved when a loop is switched on. DATA:
 * its only reference is the literal-pool word @0x43b334 (a scan of stock2's file for 0x004a3b70); the update sets it to
 * 0xff when it binds a NEW IWTP (@0x43b1e6-0x43b1ec) and the loop helper reads / fills it; never reset otherwise —
 * copied (process-lifetime, starts at 0 like bss). */
static u8 iwtp_loop_saved[256];

/*@ stock2 omci_api_gem_port_loop_modify @0x444fcc(ctx, gpix, loop, &saved): the DS GEM row (table 25, size 16) is read
 * (failure -> -1, @0x444fde). loop != 0: the US GEM row (table 33, size 8) too (failure -> -1); both must be valid (DS
 * entry byte 28 bit 7 = DSG_VALID, US entry byte 20 bit 7 = USG_VALID, @0x445000-0x445012; else -1, no ioctl); saved
 * still 0xff -> saved = the DS row's bridge_port_index0 (byte 19 & 0x7f, @0x44507c-0x445090); then {gpix, the US row's
 * egress_queue_index (byte 19, @0x445094), 1, 1}. loop == 0: {gpix, saved != 0xff ? saved : the DS row's
 * bridge_port_index0 (@0x4450ce-0x4450e0), 0, 0} — saved is NOT reset. -> FIO_GPE_GEM_LOOP_CFG_SET length 16; its code. */
static int gem_port_loop_modify(struct omci_ctx *ctx, u16 gpix, u16 loop, u8 *saved)
{
	struct gpe_table_entry ds, us;
	struct gpe_gem_loop_cfg c;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &ds) != 0)
		return OMCI_API_ERROR;
	memset(&c, 0, sizeof c);
	c.gem_port_index = gpix;
	if (loop) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &us) != 0)
			return OMCI_API_ERROR;
		if (!gte_get(&ds, DSG_VALID) || !gte_get(&us, USG_VALID))
			return OMCI_API_ERROR;   /* "DS/US_GEM_PORT_TABLE[%d]: not valid port for loop setting" */
		if (*saved == 0xffu)
			*saved = (u8)(ds.data[0] & 0x7fu);
		c.aux_index = us.data[0] & 0xffu;
		c.gem_port_loop_en = 1;
		c.mac_swap = 1;
	} else {
		c.aux_index = *saved != 0xffu ? *saved : (ds.data[0] & 0x7fu);
	}
	return omci_api_issue(ctx, OMCID_IOC_GPE_GEM_LOOP_CFG_SET, &c, (u32)sizeof c);
}

/*@ stock2 omci_api_gem_interworking_tp_update @0x43b0b0 (args: me_id, gem_port_id, iw_option, svc_profile_ptr, iwtp_ptr,
 * gal_loopback, the port list — DATA: caller 0x4173ba). FIO_GPE_GEM_PORT_GET {gem_port_id} (28 B; failure -> -1,
 * 0x43b140-0x43b184); gem_port_index < 256 or -1 (`sltiu s1,256` @0x43b188); an IWTP not mapped yet is bound
 * explicit_map(GEMITP->GPIX, me_id, gpix) (type 42, @0x43b1cc / @0x43b1da; its error returned) and its saved-port byte
 * set to 0xff (@0x43b1e6). Then (the legs below ignore their results; the function returns 0):
 *   iw_option != 6 -> gem_port_loop_modify(gpix, gal_loopback) (@0x43b1fc);
 *   the GEM port's data_direction == 3 (`lw v1,56(sp); cmpi v1,3` @0x43b202) -> every port of the list (0x43b210-
 *     0x43b2da) whose TP type is 1 / 4 / 7 and whose ME 47 has a bridge-port index (map type 1): type 1 -> LAN = map 27
 *     of its TP ptr, lan_port_interworking_modify(LAN, (LAN + 16) * 8, 0, port) (@0x43b26c); type 7 -> idx = map 31,
 *     (idx, ((idx + 64) * 2) & 0xff, 0, port) (@0x43b29e); type 4 -> (4, 160, 0, port), LAN 4 valid (@0x43b2c2), its
 *     802.1x state 0 (@0x43b2cc);
 *   iw_option == 1 -> the bridge of svc_profile_ptr (map type 10, a miss ends it) gets direction |= data_direction
 *     (@0x43b2f2, mac_bridge_direction_set @0x43dc60).
 * 4.5.0 had the loop leg and a bridge walk of its own shape (l.67-142); 7.5.1's is followed. */
int omci_api_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 iw_option,
					u16 svc_profile_ptr, u16 iwtp_ptr, u8 gal_loopback,
					const struct omcid_iwtp_ports *ports)
{
	struct gpe_gem_port g;
	u32 tmp, gpix, bridge_idx = 0;
	int rc;
	(void)iwtp_ptr;   /*@ printed only (@0x43b11e) */
	memset(&g, 0, sizeof g);
	g.gem_port_id = gem_port_id;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, sizeof g);         /* 28 B */
	if (rc < 0)
		return OMCI_API_ERROR;
	if (g.gem_port_index >= 256u)
		return OMCI_API_ERROR;
	gpix = g.gem_port_index;
	if (ctx && omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &tmp) != OMCI_API_SUCCESS) {
		rc = omci_map_explicit(ctx, OMCI_MAP_GEMITP_GPIX, me_id, gpix);
		if (rc != OMCI_API_SUCCESS)
			return rc;
		iwtp_loop_saved[gpix] = 0xffu;
	}
	if (iw_option != 6)
		(void)gem_port_loop_modify(ctx, (u16)gpix, gal_loopback, &iwtp_loop_saved[gpix]);
	if (g.data_direction == 3u && ports) {
		for (u32 i = 0; i < ports->count && i < OMCID_IWTP_PORTS; i++) {
			u8 tp = ports->e[i].tp_type;
			u32 bp = 0, lan = 0;
			if (tp != 1 && tp != 4 && tp != 7)
				continue;
			if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, ports->e[i].me_id, &bp) != OMCI_API_SUCCESS)
				continue;
			/*@ TASKS #672 R1, OMCID-FIX(lan owner): the LAN's own row only for the LAN owner (omcid_api_bridge.c bp_uni_core) */
			if ((tp == 1 || tp == 7) && !omcid_place_lan_owner(ctx, ports->e[i].me_id))
				continue;
			if (tp == 1 && omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, ports->e[i].tp_ptr, &lan) == OMCI_API_SUCCESS)
				(void)omci_api_lan_port_interworking_modify(ctx, (u16)lan, (u8)((lan + 16u) << 3), 0, (u8)bp);
			if (tp == 7 && omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, ports->e[i].tp_ptr, &lan) == OMCI_API_SUCCESS)
				(void)omci_api_lan_port_interworking_modify(ctx, (u16)lan, (u8)((lan + 64u) << 1), 0, (u8)bp);
			if (tp == 4) {
				(void)omci_api_lan_port_interworking_modify(ctx, 4, 160, 0, (u8)bp);
				(void)omci_api_lan_port_valid_set(ctx, 4, 1);
				(void)omci_api_lan_port_dot1x_state_set(ctx, 4, 0);
			}
		}
	}
	if (iw_option == 1 && omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, svc_profile_ptr, &bridge_idx) == OMCI_API_SUCCESS)
		omci_api_mac_bridge_direction_set(ctx, bridge_idx, (u8)g.data_direction);
	return 0;
}

/* DATA (4.5.0 omci_api_gem_interworking_tp_destroy l.145-168): mapper-only cleanup, no ioctl — drop the GEMITP->GPIX
 * binding if there is one. */
int omci_api_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 tmp;
	if (!ctx || omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &tmp) != OMCI_API_SUCCESS)
		return 0;
	return omci_map_id_remove(ctx, OMCI_MAP_GEMITP_GPIX, me_id);
}

/* ===================================================================== GAL Ethernet profile (272) ========= */
/*@ DATA (stock2 omci_api_gal_ethernet_profile_update @0x43b050, re-decoded 2026-10-14; reached only from a Set, through
 * 272's update 0x416f34 — a Create never calls it, see gal_create):
 *   value > the cap (u16 global @0x4a2fa0, initial 0x0fff) -> 0, no ioctl                               (0x43b05a)
 *   FIO_GPE_CFG_GET 0x40200402 (32 B; dev_ctl 0x432244 zeroes a READ buffer first, returns min(ret, ioctl rc))
 *   `beqz v0` @0x43b076: a SUCCESSFUL GET returns 0 — the OLT's value is NEVER applied
 *   only after a FAILED GET: FIO_GPE_CFG_SET 0x80200401 of that zeroed buffer with +4 = the value (@0x43b086), then the
 *   cap = the value.
 * mod_onu 7.5.1's gpe_cfg_get (0x22ae0) has one return, 0, so on a working driver the hardware keeps what octrlg_init put
 * there — octrlg_config_set(0x30, 0xfff) @0x5a8a4: an upstream max GEM payload of 4095 whatever the OLT sends. Ours
 * does the same. Why the earlier fix that applied it (GET + SET of the OLT's value, "gal max payload set") was withdrawn: gpe_cfg_set
 * (0x22930) passes +4 unchecked to octrlg_config_set (0x5a530), which writes value & 0xfff into OCTRLG+8; the corpus's
 * OLTs send 1600 (Huawei, tester2, fs) and 48 (anime4000's ALCL, both runs) — applying 48 would cap every upstream GEM
 * payload at 48 bytes, which no stock firmware ever ran against that OLT, and what the hardware does with a small value
 * (or 0) is not knowable from the oracle. (The "wacke OLT sends 0" of the #375 phase 3 runs was the harness's zero
 * fill of a snapshot value masked "personal, no consent"; wacke's tr069 snapshots read 0x0640.)
 * OMCID-FIX(gal cfg get fail): after a FAILED GET stock2 SETs the zeroed buffer — +0 = 0 (octrlg_config_set returns -1
 * unwritten, ignored) and +8..+0x14 = 0, which gpe_cfg_set hands to ictrlg_pdu_size_set (0x22aa8): every ingress PDU size
 * limit zeroed. Ours returns the GET's error and writes nothing. Unreachable on 7.5.1 short of the ioctl layer failing. */
int omci_api_gal_ethernet_profile_update(struct omci_ctx *ctx, u16 me_id, u16 max_gem_payload_size)
{
	struct gpe_cfg cfg;
	int rc;
	(void)me_id;
	if (max_gem_payload_size > OMCID_GEM_PAYLOAD_SIZE_MAX)
		return 0;
	memset(&cfg, 0, sizeof cfg);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &cfg, sizeof cfg);          /* 32 B */
	return rc < 0 ? rc : 0;
}

/* DATA (4.5.0 omci_api_gal_ethernet_profile_destroy l.47-52): no ioctl. */
int omci_api_gal_ethernet_profile_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	return 0;
}
