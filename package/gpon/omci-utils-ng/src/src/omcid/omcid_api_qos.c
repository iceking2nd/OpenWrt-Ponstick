/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_qos.c — the QoS group's omci_api layer (PURE tier, host + mips) — TASKS #375.
 *
 * Same seam as groups 1-2: every driver access is one ioctl through omci_api_issue -> ctx->dev_issue (daemon: dev_ctl on
 * /dev/onu0; test: the capture shim). D6: every body below was re-derived from STOCK2's shipped omcid (md5 5a40144b,
 * MIPS16e) — stock2 VA at each function — and compared with MrLenin's 4.5.0(-mod) gpon_omci_api source. Each carries
 * CONFIRMED (stock2 == 4.5.0), CORRECTED (stock2 differs — stock2 followed) or OMCID-FIX (a stock2 defect not copied).
 * Return values are stock2's: 0, OMCI_API_ERROR (-1), OMCI_API_NOT_FOUND (-2), OMCID_API_NOT_AVAIL (-3), or an ioctl's.
 *
 * The api-context offsets stock2 keeps this state at are named next to each field in omcid.h (struct omci_qos_state).
 */
#include "omcid_qos.h"
#include "omcid_equip.h"   /* omcid_onu_g_traff_mgmt_latched: the option the module runs */ /*@ W1164 */
#include "base/base.h"
#include <string.h>


/* ================================================================================== the group's maps ======== */
/* A private copy of the mapper semantics groups 1-2 use (omcid_api_bridge.c: id_map takes the LOWEST free index in
 * [0, max], explicit_map needs both keys free and idx <= max, index_get misses with OMCI_API_NOT_FOUND). The ranges are
 * stock2's own (DATA: the mapper table at 0x492b20 — type, key range, index range, name — 32 B per entry). */
static struct omci_map *qmap(struct omci_ctx *ctx, enum omci_qos_map t, u32 *max)
{
	struct omci_qos_state *q;
	*max = 0;
	if (!ctx)
		return NULL;   /* no omci ctx (no api state): every map operation fails cleanly */
	q = &ctx->api.qos;
	switch (t) {
	case QOS_MAP_TCONT:    *max = 0x1fu;        return &q->tcont;     /* type 0:  idx 0..0x1f */
	case QOS_MAP_GEMCTP:   *max = 0xffffffffu;  return &q->gemctp;    /* type 19: idx 0..0xffffffff */
	case QOS_MAP_DS_METER: *max = 0xffffu;      return &q->ds_meter;  /* type 20: idx 0..0xffff */
	case QOS_MAP_US_METER: *max = 0xffffu;      return &q->us_meter;  /* type 21: idx 0..0xffff */
	case QOS_MAP_PQ_TBS:   *max = 0xffu;        return &q->pq_tbs;    /* type 48: idx 0..0xff */
	}
	*max = 0;
	return NULL;
}

static int qm_find_id(const struct omci_map *m, u32 id)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->id[i] == id)
			return (int)i;
	return -1;
}

static int qm_find_idx(const struct omci_map *m, u32 idx)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return (int)i;
	return -1;
}

int omci_qos_map_index_get(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 *idx)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = qm_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*idx = m->idx[pos];
	return OMCI_API_SUCCESS;
}

/*@ OMCID-FIX(driver shapers kept) (W1151): stock2 hands out pq_tbs indices 0..0xff lowest-free first (its mapper row for type
 * 48, VA 0x4a2f7c: index range 0..0xff) and knows nothing of the driver's own shapers 64-66 (omcid_qos.h). A template with
 * 64 upstream priority queues (every stock2 template; + the DS scheduler 67's shaper first) needs 65 shapers, so the 65th
 * queue got index 64 — and FIO_GPE_TOKEN_BUCKET_SHAPER_CREATE checks nothing but the range (7.5.1 @0x27694): it re-linked
 * the driver's shaper of the "host" netdev's path (epn 68, sbin 0x220) to that queue's input and reset its 512 kbit/s to
 * 312,500,000 B/s, while SBIT[0x220] still names it (tmu_token_bucket_shaper_link_set @0x644f0 never unlinks the old input)
 * — the host path unlimited, and it and the queue drawing on ONE bucket (an OLT rate on that queue would then cap the host
 * path too). Ours skips 64-66; every index below 64 is stock2's. */
static bool qmap_reserved(enum omci_qos_map t, u32 v)
{
	return t == QOS_MAP_PQ_TBS && v >= OMCID_TBS_DRIVER_FIRST && v <= OMCID_TBS_DRIVER_LAST;
}

static int qmap_id_map(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 *idx)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	if (!m || qm_find_id(m, id) >= 0 || m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	for (u32 v = 0;; v++) {
		if (!qmap_reserved(t, v) && qm_find_idx(m, v) < 0) {
			m->id[m->n] = id;
			m->idx[m->n] = v;
			m->n++;
			*idx = v;
			return OMCI_API_SUCCESS;
		}
		if (v == max)
			return OMCI_API_ERROR;   /* no free key */
	}
}

int omci_qos_map_explicit(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 idx)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	if (!m || idx > max || qm_find_id(m, id) >= 0 || qm_find_idx(m, idx) >= 0 || m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

int omci_qos_map_id_remove(struct omci_ctx *ctx, enum omci_qos_map t, u32 id)
{
	u32 max;
	struct omci_map *m = qmap(ctx, t, &max);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = qm_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
	return OMCI_API_SUCCESS;
}

/* ============================================================================ daemon options / MIB reads ==== */
u32 omcid_omcc_mask(const struct omci_ctx *ctx)
{
	return ctx && ctx->omcc_mask ? ctx->omcc_mask : 128u;   /* 0 = not wired: stock2's launch default -o 160 */
}

/*@ DATA (stock2 @0x4086a0): (omci ctx+4416 & mask) != 0. */
bool omcid_omcc_isset(const struct omci_ctx *ctx, u32 attr_omcc_mask)
{
	return (omcid_omcc_mask(ctx) & attr_omcc_mask) != 0;
}

/*@ DATA (stock2 omci_iop_mask_isset @0x408cec: `and s1,v0; sltiu s1,1; xor 1`): (iop_mask & option) != 0 — the option is
 * a MASK (MrLenin DIVERGENCES §11a: 4.5.0 shifted 1 << option). */
bool omcid_iop_isset(const struct omci_ctx *ctx, u32 mask)
{
	return ctx && (ctx->iop_mask & mask) != 0;
}

/*@ stock2 caches ONU-G attr 4 twice (omci ctx+2028 written by ONU-G me_update @0x420724 after omci_api_onu_g_update @0x43e494
 * stored it at api ctx+5168); both are the ONU-G instance's attr 4, read-only in its record — the template's value. Ours: the
 * option the module runs, latched by the ONU-G init from the template (OMCID-FIX(tm mode own), omcid_me_equip.c) — what the OLT
 * reads or writes as attribute 4 never moves it (W1164); 0 while the MIB has no ONU-G. ONU-G's hooks are the equipment group's */
u8 omcid_traffic_management_opt(struct omci_ctx *ctx)
{
	struct me *g = ctx && ctx->mib ? mib_me_find(ctx->mib, 256, 0) : NULL;
	return g ? omcid_onu_g_traff_mgmt_latched() : 0u;
}

/* =================================================================================== traffic descriptor ===== */
static struct omci_qos_td *td_at(struct omci_ctx *ctx, u32 idx)
{
	return ctx && idx < OMCID_QOS_TD_MAX ? &ctx->api.qos.td[idx] : NULL;
}

/*@ CONFIRMED (stock2 @0x441e30; 4.5.0 l.153-163): a copy of the TD record; idx >= 64 -> -1. */
int omci_api_traffic_descriptor_get(struct omci_ctx *ctx, u32 td_idx, struct omci_qos_td *out)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	memcpy(out, t, sizeof *out);
	return OMCI_API_SUCCESS;
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x441e58): the meter index is first DETACHED from every valid TD that lists it (enable 0,
 * index 0xff — `sb s0,5337` / `sb -1,5336` @0x441e8c-94), then the first free slot of this TD takes it (enable 1). No
 * free slot -> -1; td_idx >= 64 -> -1. 4.5.0 l.165-187 skipped the global detach. */
int omci_api_traffic_descriptor_meter_attach(struct omci_ctx *ctx, u32 td_idx, u8 meter_idx)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	(void)omci_api_traffic_descriptor_meter_detach(ctx, meter_idx);
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (!t->meter_en[i]) {
			t->meter_idx[i] = meter_idx;
			t->meter_en[i] = 1;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x441eec — 7.5.1 takes no td index): in every valid TD, the first enabled slot holding this
 * index is cleared (enable 0, index 0xff). Always 0. (4.5.0 l.189-211 searched one TD and always returned -1.) */
int omci_api_traffic_descriptor_meter_detach(struct omci_ctx *ctx, u8 meter_idx)
{
	if (!ctx)
		return OMCI_API_ERROR;
	for (u32 k = 0; k < OMCID_QOS_TD_MAX; k++) {
		struct omci_qos_td *t = &ctx->api.qos.td[k];
		if (!t->valid)
			continue;
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
			if (t->meter_en[i] == 1 && t->meter_idx[i] == meter_idx) {
				t->meter_en[i] = 0;
				t->meter_idx[i] = 0xff;
				break;
			}
	}
	return OMCI_API_SUCCESS;
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x441f40): the same shape on the shaper slots (+88): global detach of this shaper index,
 * then the first free slot of this TD. */
int omci_api_traffic_descriptor_shaper_attach(struct omci_ctx *ctx, u32 td_idx, u8 shaper_idx)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	for (u32 k = 0; k < OMCID_QOS_TD_MAX; k++) {
		struct omci_qos_td *o = &ctx->api.qos.td[k];
		if (!o->valid)
			continue;
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
			if (o->shaper_en[i] == 1 && o->shaper_idx[i] == shaper_idx) {
				o->shaper_en[i] = 0;
				o->shaper_idx[i] = 0xff;
				break;
			}
	}
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (!t->shaper_en[i]) {
			t->shaper_idx[i] = shaper_idx;
			t->shaper_en[i] = 1;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;
}

/*@ CONFIRMED (stock2 @0x441fd4; 4.5.0 l.252-272): every shaper slot's enable cleared; returns -1 ALWAYS (the loop runs to
 * the end and falls into `li v0,1; neg` @0x441ff6 — 4.5.0's `i == MAX` test is always true). Kept: every caller ignores
 * it (gemport_shaper_delete returns it, and its callers drop that). */
int omci_api_traffic_descriptor_shaper_detach(struct omci_ctx *ctx, u32 td_idx)
{
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (t)
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
			t->shaper_en[i] = 0;
	return OMCI_API_ERROR;
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x441ffc): ONE TD's rates program the shaper — {index, enable 1, mode = meter_type, cir,
 * pir, cbs, pbs} -> FIO_GPE_TOKEN_BUCKET_SHAPER_CFG_SET (28 B). td_idx >= 64 -> -1. 4.5.0's omci_api_shaper_update(index)
 * took the MAX of every TD attached to the shaper and its mode from td[0] (`td->meter_type`). */
int omci_api_shaper_set(struct omci_ctx *ctx, u32 td_idx, u32 shaper_idx)
{
	struct gpe_token_bucket_shaper_cfg s;
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_ERROR;
	memset(&s, 0, sizeof s);
	s.index = shaper_idx;
	s.enable = 1;
	s.mode = t->meter_type;
	s.cir = t->cir;
	s.pir = t->pir;
	s.cbs = t->cbs;
	s.pbs = t->pbs;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CFG_SET, &s, sizeof s);
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x4423ac): each ENABLED shaper slot of the TD gets {index, enable 0, mode 0, cir = pir =
 * 312500000, cbs = pbs = 16000000} (pool 0x442400/0x442404; 4.5.0 used the ONU_GPE_TBS_*_DEF constants). The ioctl
 * results are ignored; returns 0. */
int omci_api_shaper_clean(struct omci_ctx *ctx, u32 td_idx)
{
	struct gpe_token_bucket_shaper_cfg s;
	struct omci_qos_td *t = td_at(ctx, td_idx);
	if (!t)
		return OMCI_API_SUCCESS;
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++) {
		if (!t->shaper_en[i])
			continue;
		memset(&s, 0, sizeof s);
		s.index = t->shaper_idx[i];
		s.cir = s.pir = OMCID_TBS_CLEAN_RATE;
		s.cbs = s.pbs = OMCID_TBS_CLEAN_BURST;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CFG_SET, &s, sizeof s);
	}
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 @0x445a68; 4.5.0 l.1186-1201): FIO_GPE_METER_CREATE; *meter_idx = the driver's index EVEN on failure
 * (as stock); the ioctl's result is returned. */
int omci_api_meter_create(struct omci_ctx *ctx, u32 *meter_idx)
{
	u32 m = 0;   /* gpe_meter {index} (4 B, _IOR) */
	int rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CREATE, &m, sizeof m);
	*meter_idx = m;
	return rc;
}

/*@ CONFIRMED (stock2 @0x445ad8): FIO_GPE_METER_DELETE {index} (4 B). */
int omci_api_meter_delete(struct omci_ctx *ctx, u8 meter_idx)
{
	u32 m = meter_idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_METER_DELETE, &m, sizeof m);
}

/*@ CONFIRMED (stock2 @0x445bf0; 4.5.0 l.1220-1250): gpe_meter_cfg {index, cir, pir, cbs, pbs, color_aware = color_mode,
 * mode = meter_type} -> FIO_GPE_METER_CFG_SET (28 B). The ingress/egress colour markings never reach a meter. */
int omci_api_meter_set(struct omci_ctx *ctx, u16 meter_idx, const struct omci_qos_td *td)
{
	struct gpe_meter_cfg m;
	memset(&m, 0, sizeof m);
	m.index = meter_idx;
	m.cir = td->cir;
	m.pir = td->pir;
	m.cbs = td->cbs;
	m.pbs = td->pbs;
	m.color_aware = td->color_mode;
	m.mode = td->meter_type;
	return omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, sizeof m);
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_traffic_descriptor_update @0x44209c, string 0x48f994). D6 arg order (me_id, cir,
 * pir, cbs, pbs, color_mode, ingress_cm, egress_cm, meter_type) CONFIRMED vs ME 280 me_update @0x424254. 7.5.1 adds a
 * range check BEFORE anything else (pbs, then cbs > 0xfffff; pir, then cir > 312500000 -> "Para error" + -1, @0x44211a-
 * 0x4421ae); then the TD map (index_get, a miss id_maps in 0..32; any other error -1), idx >= 64 -> -1; the record
 * {valid 1, rates, color_mode, meter_type} (the two colour markings are only logged); then EVERY enabled shaper slot ->
 * shaper_set(td, index) and EVERY enabled meter slot -> meter_set(index, td), the first failure -> -1 (4.5.0 ignored
 * both results). */
int omci_api_traffic_descriptor_update(struct omci_ctx *ctx, u16 me_id, u32 cir, u32 pir, u32 cbs, u32 pbs,
				       u8 color_mode, u8 ingress_color_marking, u8 egress_color_marking, u8 meter_type)
{
	u32 idx = 0;
	struct omci_qos_td *t;
	int rc;
	(void)ingress_color_marking; (void)egress_color_marking;
	if (pbs > OMCID_TD_BURST_MAX || cbs > OMCID_TD_BURST_MAX || pir > OMCID_TD_RATE_MAX || cir > OMCID_TD_RATE_MAX)
		return OMCI_API_ERROR;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, me_id, &idx);
	if (rc == OMCI_API_NOT_FOUND) {
		if (omci_map_id_map(ctx, OMCI_MAP_TRAFFDESCR, me_id, &idx) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;
	} else if (rc != OMCI_API_SUCCESS) {
		return OMCI_API_ERROR;
	}
	t = td_at(ctx, idx);
	if (!t)
		return OMCI_API_ERROR;   /* "Not enough Traffic Descriptor buffer available" */
	t->cir = cir;
	t->pir = pir;
	t->cbs = cbs;
	t->pbs = pbs;
	t->color_mode = color_mode;
	t->meter_type = meter_type;
	t->valid = 1;
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (t->shaper_en[i] == 1 && omci_api_shaper_set(ctx, idx, t->shaper_idx[i]) != 0)
			return OMCI_API_ERROR;   /* "Failed to update shaper index=%d" */
	for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++)
		if (t->meter_en[i] == 1 && omci_api_meter_set(ctx, t->meter_idx[i], t) != 0)
			return OMCI_API_ERROR;   /* "Failed to update meter index=%d" */
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED vs 4.5.0 l.120-150 (stock2 @0x44240e): TD map miss -> -1; shaper_clean; every shaper and meter slot disabled,
 * valid 0; index_remove (failure: stock2 error_notify(47, ...) @0x4424e8 — the notification is not modelled — and -1).
 * The meters a deleted TD fed stay programmed and mapped to their owners, as stock. */
int omci_api_traffic_descriptor_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx = 0;
	struct omci_qos_td *t;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, me_id, &idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = omci_api_shaper_clean(ctx, idx);
	if (rc != 0)
		return rc;
	t = td_at(ctx, idx);
	if (t) {
		for (u32 i = 0; i < OMCID_QOS_TD_SLOTS; i++) {
			t->shaper_en[i] = 0;
			t->meter_en[i] = 0;
		}
		t->valid = 0;
	}
	if (omci_map_index_remove(ctx, OMCI_MAP_TRAFFDESCR, idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	return OMCI_API_SUCCESS;
}

/* ==================================================================================== traffic scheduler ===== */
/*@ CORRECTED vs 4.5.0 (stock2 omci_api_traffic_scheduler_create @0x442510, string 0x48fb54). D6 (me_id, tcont_ptr,
 * sched_ptr, policy, priority_weight) CONFIRMED vs ME 278 me_update @0x424514 (data 0-1, 2-3, 4, 5).
 * gpe_sched_create {index = me_id & 0xff, scheduler_id = me_id, policy, priority_weight}; a parent scheduler pointer
 * (1..0xfffe) -> connected = ptr & 0xff; else a T-CONT pointer (1..0xfffe) -> connected = 93 + (tcont & 0xff), and the
 * T-CONT's egress port is enabled after the create; else use_regular 1, port_idx = index. A connected scheduler is read
 * (FIO_GPE_SCHEDULER_GET, its failure returned) and level = its level + 1. SCHEDULER_CREATE; the regular scheduler 67
 * then gets a token-bucket shaper (pq_tbs map key 128 -> FIO_GPE_TOKEN_BUCKET_SHAPER_CREATE {tbs, 0x218}). Any failure
 * after the create deletes the scheduler and returns the error — 7.5.1 also on the shaper's map / create failure, which
 * 4.5.0-mod only logged. */
int omci_api_traffic_scheduler_create(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight)
{
	struct gpe_sched_create c, conn;
	u32 sched_index = me_id & 0xffu, epn = tcont_ptr & 0xffu, tbs = 0;
	bool ani = false;
	int rc;
	memset(&c, 0, sizeof c);
	c.index = sched_index;
	c.scheduler_id = me_id;
	c.scheduler_policy = policy;
	c.priority_weight = priority_weight;
	if ((u16)(sched_ptr - 1u) < 0xfffeu) {
		c.connected_scheduler_index = sched_ptr & 0xffu;
	} else if ((u16)(tcont_ptr - 1u) < 0xfffeu) {
		c.connected_scheduler_index = OMCID_SCHED_INDEX_TCONT + epn;
		ani = true;
	} else {
		c.use_regular = 1;
		c.port_idx = sched_index;
	}
	if (!c.use_regular) {
		memset(&conn, 0, sizeof conn);
		conn.index = c.connected_scheduler_index;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_GET, &conn, sizeof conn);
		if (rc != 0)
			return rc;   /* "Can't get scheduler configuration" — before the create, nothing to undo */
		c.level = conn.level + 1u;
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_CREATE, &c, sizeof c);
	if (rc != 0)
		goto sched_delete;
	if (ani) {
		u32 e = epn;   /* gpe_epn */
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_EGRESS_PORT_ENABLE, &e, sizeof e);
		if (rc != 0)
			goto sched_delete;
	}
	if (c.use_regular && sched_index == OMCID_SCHED_DS_TBS) {
		struct gpe_token_bucket_shaper s;
		rc = qmap_id_map(ctx, QOS_MAP_PQ_TBS, OMCID_SCHED_DS_TBS_ID, &tbs);
		if (rc != 0)
			goto sched_delete;   /* "Can't get Token bucket shaper index!" */
		s.index = tbs;
		s.tbs_scheduler_block_input = OMCID_TBS_DS_INPUT;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CREATE, &s, sizeof s);
		if (rc != 0)
			goto sched_delete;   /* "Can't create Token bucket shaper!" (the 128 mapping stays, as stock) */
	}
	return OMCI_API_SUCCESS;
sched_delete:
	{
		u32 i = sched_index;   /* gpe_scheduler_idx */
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_DELETE, &i, sizeof i);
	}
	return rc;
}

/*@ CONFIRMED (stock2 @0x442850; 4.5.0 l.170-200): FIO_GPE_SCHEDULER_CFG_GET {index = me_id & 0xff} (its failure
 * returned), weight = priority_weight, FIO_GPE_SCHEDULER_CFG_SET. tcont/sched/policy are only logged. */
int omci_api_traffic_scheduler_update(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight)
{
	struct gpe_scheduler_cfg c;
	int rc;
	(void)tcont_ptr; (void)sched_ptr; (void)policy;
	memset(&c, 0, sizeof c);
	c.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_CFG_GET, &c, sizeof c);
	if (rc != 0)
		return rc;
	c.weight = priority_weight;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_CFG_SET, &c, sizeof c);
}

/*@ CONFIRMED (stock2 @0x4427a4; 4.5.0 l.134-168): scheduler (me_id & 0x7f) == 67 with a mapped shaper (key 128) ->
 * FIO_GPE_TOKEN_BUCKET_SHAPER_DELETE {tbs, 0x218} (result ignored; the mapping is NOT removed — harmless: ME 278 has no
 * Delete action, it goes only at MIB-Reset, which empties the maps); then FIO_GPE_SCHEDULER_DELETE {me_id & 0xff}. */
int omci_api_traffic_scheduler_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 tbs = 0, i;
	if ((me_id & 0x7fu) == OMCID_SCHED_DS_TBS &&
	    omci_qos_map_index_get(ctx, QOS_MAP_PQ_TBS, OMCID_SCHED_DS_TBS_ID, &tbs) == OMCI_API_SUCCESS) {
		struct gpe_token_bucket_shaper s;
		s.index = tbs;
		s.tbs_scheduler_block_input = OMCID_TBS_DS_INPUT;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TBS_DELETE, &s, sizeof s);
	}
	i = me_id & 0xffu;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCHED_DELETE, &i, sizeof i);
}

/* ======================================================================================= priority queue ===== */
/*@ CORRECTED vs 4.5.0 (stock2 @0x43fe92): lan >= 4 -> -3; cm > 7 -> -1 ("Unsupported color marking mode"); dir 1 (US)
 * -> api ctx+15040+lan, dir 2 (DS) -> +15044+lan; any other dir -> -3. (4.5.0 kept a file-static array.) Group 2's
 * colour_marking_get (omcid_api_bridge.c, stock2 @0x43ff0c) reads the same two arrays. */
int omci_api_priority_queue_drop_precedence_color_marking_set(struct omci_ctx *ctx, u8 dir, u8 lan, u8 cm)
{
	if (!ctx || lan >= OMCID_GPE_MAX_UNI)
		return OMCID_API_NOT_AVAIL;
	if (cm >= 8)
		return OMCI_API_ERROR;
	if (dir == 1)
		ctx->api.color_marking_us[lan] = cm;
	else if (dir == 2)
		ctx->api.color_marking_ds[lan] = cm;
	else
		return OMCID_API_NOT_AVAIL;
	return OMCI_API_SUCCESS;
}

/*@ DATA (stock2 uni2lan @0x433390): a UNI ME id's low byte 0 -> -1, else lport = (u8)(id - 1). */
int omci_api_uni2lan(struct omci_ctx *ctx, u16 uni_me_id, u8 *lport)
{
	(void)ctx;
	if (!(uni_me_id & 0xffu))
		return OMCI_API_ERROR;
	*lport = (u8)(uni_me_id - 1u);
	return OMCI_API_SUCCESS;
}

/*@ DATA (stock2 @0x4333b0): lport < the port map's count -> map[lport]; else "lport %d >= defined lports %d" and -3. */
int omci_api_lport2port(struct omci_ctx *ctx, u8 lport, u8 *pport)
{
	if (!ctx || lport >= ctx->portmap.cnt_lport || lport >= sizeof ctx->portmap.map)
		return OMCID_API_NOT_AVAIL;
	*pport = ctx->portmap.map[lport];
	return OMCI_API_SUCCESS;
}

/*@ DATA (stock2 omci_api_priority_scale_get @0x43ff34; not in 4.5.0): the ONU2-G priority-queue scale factor if non-zero
 * (api ctx+15048, written by omci_api_onu2_g_update @0x43e808); else FIO_GPE_CFG_GET's gem_blk_len, 48 if that is 0; a
 * failed CFG_GET sets 1 and returns the error. Ours: while the MIB holds ONU2-G, the scale the module RUNS — never its
 * attribute 14, which is what the OLT reads (OMCID-FIX(pq scale own), omcid_me_equip.c; the value ONU2-G's update hands the
 * driver); 0 while the MIB has no ONU2-G, as omcid_traffic_management_opt reads ONU-G */
int omci_api_priority_scale_get(struct omci_ctx *ctx, u32 *scale)
{
	struct me *g2 = ctx && ctx->mib ? mib_me_find(ctx->mib, 257, 0) : NULL;
	struct gpe_cfg cfg;
	u16 sf = g2 ? OMCID_PQ_SCALE_OWN : 0u;
	int rc;
	if (sf) {
		*scale = sf;
		return OMCI_API_SUCCESS;
	}
	memset(&cfg, 0, sizeof cfg);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &cfg, sizeof cfg);
	if (rc != 0) {
		*scale = 1;
		return rc;
	}
	*scale = cfg.gem_blk_len ? cfg.gem_blk_len : OMCID_PQ_SCALE_OWN;   /* (stock2's literal 48: the driver's start value) */
	return OMCI_API_SUCCESS;
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_priority_queue_update @0x4400f0, string 0x48efec). D6: 7.5.1 has NO
 * alloc_queue_size argument — (me_id, discard_reset, discard_thr, weight, bp_oper, bp_time, bp_occur, bp_clear, green_min,
 * green_max, yellow_min, yellow_max, prob_green, prob_yellow, avg_coef, dpcm), CONFIRMED vs ME 277 me_update @0x422b26.
 * scale_get (result ignored, scale 1 on failure); FIO_GPE_EGRESS_QUEUE_CFG_GET {me_id & 0xff} (its failure returned);
 * then enable 1, weight, wred_enable 1, avg_weight = coef < 15 ? coef : 3, the four thresholds = value * scale >> 9,
 * drop_probability = p * 16 + ((15 * p + 255) >> 8), coloring_mode = dpcm, reservation_threshold 40; sbin_enable, size and
 * drop_threshold_red keep the driver's values; FIO_GPE_EGRESS_QUEUE_CFG_SET. (4.5.0-mod set sbin_enable 1 and not
 * wred_enable — stock2 the reverse: `sw v0,104(sp)` @0x440236, nothing at +8.) */
static u32 pq_threshold(const struct omci_pq_params *p, u16 value, u32 scale)
{
	u32 t = (u32)(value * scale) >> 9;
	return p->longer && t < OMCID_PQ_LONG ? MIN(2u * t, OMCID_PQ_LONG) : t;
}

static void pq_thresholds(struct gpe_equeue_cfg *c, const struct omci_pq_params *p, u32 scale)
{
	c->drop_threshold_yellow_min = pq_threshold(p, p->yellow_min, scale);
	c->drop_threshold_green_min = pq_threshold(p, p->green_min, scale);
	c->drop_threshold_yellow_max = pq_threshold(p, p->yellow_max, scale);
	c->drop_threshold_green_max = pq_threshold(p, p->green_max, scale);
}

int omci_api_priority_queue_update(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *p)
{
	struct gpe_equeue_cfg c;
	u32 scale = 1;
	int rc;
	(void)omci_api_priority_scale_get(ctx, &scale);
	memset(&c, 0, sizeof c);
	c.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_GET, &c, sizeof c);
	if (rc != 0)
		return rc;
	c.enable = 1;
	c.weight = p->weight;
	c.wred_enable = 1;
	c.avg_weight = p->avg_coef < 15u ? p->avg_coef : 3u;
	pq_thresholds(&c, p, scale);
	c.drop_probability_green = (u32)p->prob_green * 16u + (u32)((15 * (int)p->prob_green + 255) >> 8);
	c.drop_probability_yellow = (u32)p->prob_yellow * 16u + (u32)((15 * (int)p->prob_yellow + 255) >> 8);
	if (p->early && !p->prob_green && c.drop_threshold_green_min == c.drop_threshold_green_max) {
		c.drop_threshold_green_min = MIN(OMCID_PQ_EARLY_FROM, c.drop_threshold_green_max * 2u / 5u);
		c.drop_probability_green = OMCID_PQ_EARLY_PROB;
		c.avg_weight = OMCID_PQ_EARLY_AVG;
	}
	c.coloring_mode = p->dpcm;
	c.reservation_threshold = OMCID_EQ_RESERVATION_THR;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_SET, &c, sizeof c);
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_priority_queue_create @0x440308, string 0x48f02c). D6: (me_id, related_port,
 * sched_ptr, then update's 15) — no alloc_queue_size (CONFIRMED vs ME 277 me_update @0x422a5e). upstream = me_id bit
 * 15; qid = me_id & 0xff; leaf = related_port & 7; sbid = sched_ptr & 0x7f, or 93 + T-CONT id for an upstream queue with
 * no scheduler; scheduler_input = sbid * 8 + leaf; egress port = T-CONT id & 0xff (US) or 67 - physical port of the UNI
 * (DS: uni2lan + the port map, each failure returned). FIO_GPE_EGRESS_QUEUE_CREATE, then update; an upstream queue then
 * maps a shaper (pq_tbs, key = me_id) and FIO_GPE_TOKEN_BUCKET_SHAPER_CREATE {tbs, scheduler_input}. Every failure is
 * returned without undoing the earlier steps (as stock). */
int omci_api_priority_queue_create(struct omci_ctx *ctx, u16 me_id, u32 related_port, u16 sched_ptr,
				   const struct omci_pq_params *p)
{
	struct gpe_equeue_create q;
	bool up = (me_id & 0x8000u) != 0;
	u32 epn = related_port >> 16, sbid = sched_ptr & 0x7fu, tbs = 0;
	int rc;
	if (up && sched_ptr == 0)
		sbid = (OMCID_SCHED_INDEX_TCONT + epn) & 0xffu;
	memset(&q, 0, sizeof q);
	q.index = me_id & 0xffu;
	q.scheduler_input = (sbid << 3) + (related_port & 7u);
	q.egress_port_number = epn & 0xffu;
	if (!up) {
		u8 lport = 0, pport = 0;
		rc = omci_api_uni2lan(ctx, (u16)epn, &lport);
		if (rc != 0)
			return rc;
		rc = omci_api_lport2port(ctx, lport, &pport);
		if (rc != 0)
			return rc;
		q.egress_port_number = OMCID_UNI3_EGRESS_PORT - pport;
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CREATE, &q, sizeof q);
	if (rc != 0)
		return rc;
	rc = omci_api_priority_queue_update(ctx, me_id, p);
	if (rc != 0)
		return rc;
	if (!up)
		return OMCI_API_SUCCESS;
	rc = qmap_id_map(ctx, QOS_MAP_PQ_TBS, me_id, &tbs);
	if (rc != 0)
		return rc;
	{
		struct gpe_token_bucket_shaper s;
		s.index = tbs;
		s.tbs_scheduler_block_input = q.scheduler_input;
		return omci_api_issue(ctx, OMCID_IOC_GPE_TBS_CREATE, &s, sizeof s);
	}
}

/*@ CONFIRMED (stock2 @0x43ffb8; 4.5.0 l.219-261): FIO_GPE_EGRESS_QUEUE_GET {qid = me_id & 0xff} (failure returned); a
 * mapped shaper (pq_tbs, key me_id) -> FIO_GPE_TOKEN_BUCKET_SHAPER_DELETE {tbs, the queue's scheduler_input} (result
 * ignored, mapping kept — the queues go only at MIB-Reset); FIO_GPE_EGRESS_QUEUE_DELETE {qid}. */
int omci_api_priority_queue_destroy(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_equeue_create q;
	u32 tbs = 0, i;
	int rc;
	memset(&q, 0, sizeof q);
	q.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_GET, &q, sizeof q);
	if (rc != 0)
		return rc;
	if (omci_qos_map_index_get(ctx, QOS_MAP_PQ_TBS, me_id, &tbs) == OMCI_API_SUCCESS) {
		struct gpe_token_bucket_shaper s;
		s.index = tbs;
		s.tbs_scheduler_block_input = q.scheduler_input;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TBS_DELETE, &s, sizeof s);
	}
	i = me_id & 0xffu;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_DELETE, &i, sizeof i);
}

int omci_api_priority_queue_alloc_size_get(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *own, u16 *size)
{
	struct gpe_equeue_cfg c;
	u32 scale = 1, m, v;
	int rc = omci_api_priority_scale_get(ctx, &scale);
	if (rc != 0)
		return rc;
	memset(&c, 0, sizeof c);
	c.index = me_id & 0xffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_GET, &c, sizeof c);
	if (rc != 0)
		return rc;
	if (own)
		pq_thresholds(&c, own, scale);
	m = c.drop_threshold_green_max;
	if (m < c.drop_threshold_green_min)
		m = c.drop_threshold_green_min;
	if (m < c.drop_threshold_yellow_max)
		m = c.drop_threshold_yellow_max;
	if (m < c.drop_threshold_yellow_min)
		m = c.drop_threshold_yellow_min;
	v = scale ? (m << 9) / scale : 0xffffu;   /* scale is never 0 (scale_get: factor, gem_blk_len or 48) */
	*size = v < 0x10000u ? (u16)v : 0xffffu;
	return OMCI_API_SUCCESS;
}

/* ========================================================================= T-CONT (group 1 deferred) ======= */
/*@ CORRECTED vs 4.5.0 (stock2 omci_api_tcont_set @0x441b9c; strings "FIO_GPE_TCONT_GET failed", "map failed %d -> %d"):
 * a mapped T-CONT -> FIO_GPE_TCONT_GET of its index (failure returned); an unmapped one walks the 32 driver T-CONTs with
 * FIO_GPE_TCONT_GET (a failure ends the walk): the one already carrying this Alloc-ID is explicitly mapped (map failure
 * returned), else the first with Alloc-ID 0xff is remembered and mapped after the walk, with pre_egress_port 127.
 * Common tail: FIO_GPE_TCONT_GET (failure returned), then FIO_GPE_TCONT_SET {index, alloc_id, reg_egress_port = me_id &
 * 0xff, pre_egress_port as read (127 on a fresh map)}.
 * ⛔ OMCID-FIX(tcont no free slot): when the walk finds neither this Alloc-ID nor a free T-CONT, stock2 falls through
 * to the tail with the LAST slot read (index 31, its own Alloc-ID — sp32/sp36 hold the final GET's reply @0x441ca8-
 * 0x441d04) and re-programs T-CONT 31's egress port to THIS ME, unmapped (4.5.0 l.48-92 the same). That hijacks another
 * T-CONT's queue binding; ours returns -1 and touches nothing. */
int omci_api_tcont_set(struct omci_ctx *ctx, u16 me_id, u16 alloc_id)
{
	struct gpe_tcont t;
	u32 idx = 0, first_free = 0xff, pre;
	int rc;
	memset(&t, 0, sizeof t);
	if (omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx) == OMCI_API_SUCCESS) {
		t.tcont_idx = idx;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_GET, &t, sizeof t);
		if (rc != 0)
			return rc;
		t.alloc_id = alloc_id;
	} else {
		bool found = false;
		rc = 0;
		for (u32 i = 0; i < 32u; i++) {
			t.tcont_idx = i;
			rc = omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_GET, &t, sizeof t);
			if (rc != 0)
				break;   /* "FIO_GPE_TCONT_GET failed" */
			if (t.alloc_id == alloc_id) {
				rc = omci_qos_map_explicit(ctx, QOS_MAP_TCONT, me_id, i);
				if (rc != 0)
					return rc;   /* "map failed %d -> %d" */
				found = true;
				break;
			}
			if (t.alloc_id == 0xffu && first_free == 0xffu)
				first_free = i;
		}
		if (!found) {
			if (first_free == 0xffu) {
				if (rc != 0)
					return rc;
				return OMCI_API_ERROR;   /*@ OMCID-FIX(tcont no free slot): see above */
			}
			rc = omci_qos_map_explicit(ctx, QOS_MAP_TCONT, me_id, first_free);
			if (rc != 0)
				return rc;   /* "map failed %d -> %d (2)" */
			t.alloc_id = alloc_id;
			t.tcont_idx = first_free;
			t.pre_egress_port = 127u;
		}
	}
	/* the common tail (stock2 0x441d04): keep alloc_id + pre_egress_port across the GET */
	alloc_id = (u16)t.alloc_id;
	pre = t.pre_egress_port;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_GET, &t, sizeof t);
	if (rc != 0)
		return rc;
	t.reg_egress_port = me_id & 0xffu;
	t.pre_egress_port = pre;
	t.alloc_id = alloc_id;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_SET, &t, sizeof t);
}

/*@ CONFIRMED (stock2 omci_api_tcont_delete @0x441da4; 4.5.0 l.110-137): unmapped -> 0 (another map error returned);
 * FIO_GPE_TCONT_DELETE {index} (result ignored); id_remove (failure: stock2 error_notify(262, ...) and the error). */
int omci_api_tcont_delete(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx = 0;
	int rc = omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx);
	if (rc == OMCI_API_NOT_FOUND)
		return OMCI_API_SUCCESS;
	if (rc != OMCI_API_SUCCESS)
		return rc;
	{
		struct gpe_tcont t;
		memset(&t, 0, sizeof t);
		t.tcont_idx = idx;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_DELETE, &t, 4u);   /* 4 B: tcont_idx only */
	}
	return omci_qos_map_id_remove(ctx, QOS_MAP_TCONT, me_id);
}

/* ======================================================================= GEM-port table legs (group 1) ====== */
/*@ CONFIRMED (stock2 omci_api_gem_port_us_add @0x445650; 4.5.0 l.968-993): a fresh US_GEM_PORT row (COP 33): valid 1 (sb 0x80
 * @0x4456a2), egress_queue_index (sb @0x4456aa), queue_marking_mode 1 (sh 0x40 @0x4456b0); written, never read. */
int omci_api_gem_port_us_add(struct omci_ctx *ctx, u16 gpix, u8 egress_queue_index)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_US_GEM_PORT;
	e.index = gpix;
	gte_set(&e, USG_VALID, 1);
	gte_set(&e, USG_EGRESS_QUEUE_INDEX, egress_queue_index);
	gte_set(&e, USG_QUEUE_MARKING, 1);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x4456d0): the US_GEM_PORT row written all-zero. */
int omci_api_gem_port_us_delete(struct omci_ctx *ctx, u16 gpix)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_US_GEM_PORT;
	e.index = gpix;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x445810): the DS_GEM_PORT row written ALL-ZERO (data words 0-3 = 0 @0x44584c-52) — 4.5.0
 * l.1045-1061 set the four fid_mask_* bits. */
int omci_api_gem_port_ds_delete(struct omci_ctx *ctx, u16 gpix)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_DS_GEM_PORT;
	e.index = gpix;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x445944; 4.5.0 l.1118-1137): read DS_GEM_PORT, ingress_color_marking (word 2 bits 26-28), write;
 * a failed read -> -1. */
int omci_api_gem_port_ds_ingress_color_marking_set(struct omci_ctx *ctx, u16 gpix, u8 marking)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INGRESS_COLOR, marking);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x44599c; 4.5.0 l.1140-1162): read DS_GEM_PORT, queue_selection_mode = enable & 1 (word 3 bit 21),
 * egress_queue_offset = prio & 7 (word 3 bits 3-5), write. */
int omci_api_gem_port_ds_prio_selection_modify(struct omci_ctx *ctx, u16 gpix, u8 enable, u16 prio)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_QUEUE_SEL_MODE, enable);
	gte_set(&e, DSG_EGRESS_QUEUE_OFF, prio);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

/*@ DATA (stock2 ani_exception_setup @0x4332a0; 4.5.0 omci_api_common.c's helper of the same shape): dir must be 1..3 (else
 * -1); FIO_GPE_EXCEPTION_PROFILE_CFG_GET {profile}; ingress = (ingress | ing_set) & ~ing_clr, egress likewise;
 * EXCEPTION_PROFILE_CFG_SET; FIO_GPE_ANI_EXCEPTION_CFG_GET {gpix}; dir 1 sets the US profile, 2 the DS one, 3 both;
 * ANI_EXCEPTION_CFG_SET. Each failure is returned. */
int omci_api_ani_exception_setup(struct omci_ctx *ctx, u8 gpix, u32 dir, u8 profile, u32 ing_set, u32 ing_clr,
				 u32 eg_set, u32 eg_clr)
{
	struct gpe_exception_profile_cfg p;
	struct gpe_ani_exception_cfg a;
	int rc;
	if (dir - 1u >= 3u)
		return OMCI_API_ERROR;
	memset(&p, 0, sizeof p);
	p.exception_profile = profile;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_GET, &p, sizeof p);
	if (rc != 0)
		return rc;
	p.ingress_exception_mask = (p.ingress_exception_mask | ing_set) & ~ing_clr;
	p.egress_exception_mask = (p.egress_exception_mask | eg_set) & ~eg_clr;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, &p, sizeof p);
	if (rc != 0)
		return rc;
	memset(&a, 0, sizeof a);
	a.gem_port_index = gpix;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_ANI_EXC_CFG_GET, &a, sizeof a);
	if (rc != 0)
		return rc;
	a.gem_port_index = gpix;
	if (dir == 1u || dir == 3u)
		a.us_exception_profile = profile;
	if (dir == 2u || dir == 3u)
		a.ds_exception_profile = profile;
	return omci_api_issue(ctx, OMCID_IOC_GPE_ANI_EXC_CFG_SET, &a, sizeof a);
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_gemport_meter_delete @0x445cb4 — 7.5.1 has a DIRECTION and no td pointer): dir 2
 * (DS) clears ds_gem_meter_id + ds_gem_meter_enable in the DS_GEM_PORT row, dir 1 (US) us_gem_meter_id +
 * us_gem_meter_enable in the US_GEM_PORT row (a failed read -> -1; the write's result ignored); any other dir -> -1. Then
 * the direction's meter map (DS 20 / US 21): a miss is returned; else meter_detach, meter_delete, id_remove, 0. */
int omci_api_gemport_meter_delete(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id)
{
	struct gpe_table_entry e;
	enum omci_qos_map t;
	u32 meter = 0;
	int rc;
	if (dir - 1u >= 2u)
		return OMCI_API_ERROR;
	if (dir == 2u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSG_METER_ID, 0);
		gte_set(&e, DSG_METER_EN, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
		t = QOS_MAP_DS_METER;
	} else {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, USG_METER_ID, 0);
		gte_set(&e, USG_METER_EN, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
		t = QOS_MAP_US_METER;
	}
	rc = omci_qos_map_index_get(ctx, t, me_id, &meter);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)omci_api_traffic_descriptor_meter_detach(ctx, (u8)meter);
	(void)omci_api_meter_delete(ctx, (u8)meter);
	(void)omci_qos_map_id_remove(ctx, t, me_id);
	return OMCI_API_SUCCESS;
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_gemport_meter_add @0x445d78 — 7.5.1 adds the direction; 4.5.0 was DS-only): dir must
 * be 1/2 (else -1). TD map miss -> gemport_meter_delete(dir) and the miss returned. TD record copied. The direction's
 * meter map: a miss creates a meter (failure returned) and maps it (failure -1), another error -1. meter_attach on EVERY
 * call (failure returned — 4.5.0 attached only on create). Then the row — DS: ds_gem_meter_id = meter & 0x1ff,
 * ds_gem_meter_enable 1; US: us_gem_meter_id, us_gem_meter_enable — read (-1) and written (result ignored) BEFORE
 * meter_set (4.5.0: meter_set first), whose result is returned. */
int omci_api_gemport_meter_add(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id, u16 td_ptr)
{
	struct omci_qos_td td;
	struct gpe_table_entry e;
	enum omci_qos_map t;
	u32 td_idx = 0, meter = 0;
	int rc;
	if (dir - 1u >= 2u)
		return OMCI_API_ERROR;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td_idx);
	if (rc != OMCI_API_SUCCESS) {
		(void)omci_api_gemport_meter_delete(ctx, dir, gpix, me_id);
		return rc;
	}
	rc = omci_api_traffic_descriptor_get(ctx, td_idx, &td);
	if (rc != 0)
		return rc;
	t = dir == 2u ? QOS_MAP_DS_METER : QOS_MAP_US_METER;
	rc = omci_qos_map_index_get(ctx, t, me_id, &meter);
	if (rc == OMCI_API_NOT_FOUND) {
		rc = omci_api_meter_create(ctx, &meter);
		if (rc != 0)
			return rc;
		if (omci_qos_map_explicit(ctx, t, me_id, meter) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;   /* "MAPPER_GEMPORTCTP_MEID_TO_METER_IDX: can't map" */
	} else if (rc != OMCI_API_SUCCESS) {
		return OMCI_API_ERROR;
	}
	rc = omci_api_traffic_descriptor_meter_attach(ctx, td_idx, (u8)meter);
	if (rc != 0)
		return rc;
	if (dir == 2u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSG_METER_ID, meter);
		gte_set(&e, DSG_METER_EN, 1);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
	} else {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, USG_METER_ID, meter);
		gte_set(&e, USG_METER_EN, 1);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
	}
	return omci_api_meter_set(ctx, (u16)meter, &td);
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_gem_port_shaper_add @0x445c74): the queue's shaper (pq_tbs) and the TD map, each miss
 * returned; shaper_attach (failure returned); then shaper_set(td, shaper) — the per-TD 7.5.1 form, not 4.5.0's MAX
 * over every attached TD. gpix is not used. */
int omci_api_gem_port_shaper_add(struct omci_ctx *ctx, u16 gpix, u16 queue_ptr, u16 td_ptr)
{
	u32 shaper = 0, td_idx = 0;
	int rc;
	(void)gpix;
	rc = omci_qos_map_index_get(ctx, QOS_MAP_PQ_TBS, queue_ptr, &shaper);
	if (rc != 0)
		return rc;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td_idx);
	if (rc != 0)
		return rc;
	rc = omci_api_traffic_descriptor_shaper_attach(ctx, td_idx, (u8)shaper);
	if (rc != 0)
		return rc;
	return omci_api_shaper_set(ctx, td_idx, shaper);
}

/*@ CONFIRMED (stock2 omci_api_gemport_shaper_delete @0x445f30; 4.5.0 l.1338-1357): TD map miss returned; shaper_clean
 * (failure returned); shaper_detach (whose -1 is returned — see that function). */
int omci_api_gemport_shaper_delete(struct omci_ctx *ctx, u16 gpix, u16 td_ptr)
{
	u32 td_idx = 0;
	int rc;
	(void)gpix;
	rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td_idx);
	if (rc != 0)
		return rc;
	rc = omci_api_shaper_clean(ctx, td_idx);
	if (rc != 0)
		return rc;
	return omci_api_traffic_descriptor_shaper_detach(ctx, td_idx);
}

/*@ DATA (stock2 @0x43b92c; not in 4.5.0): FIO_GPE_SCE_CONSTANTS_GET (176 B; failure returned), ani_pcp_en = enable,
 * FIO_GPE_SCE_CONSTANTS_SET. */
int omci_api_ani_pcp_set(struct omci_ctx *ctx, u8 enable)
{
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	int rc;
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, sizeof sce);
	if (rc != 0)
		return rc;
	sce[OMCID_SCE_ANI_PCP_EN_WORD] = enable;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, sizeof sce);
}

/* ======================================================= MAC bridge port meters (group 2's deferred arm) ===== */
/*@ DATA (stock2 omci_api_bridge_port_meter_add @0x445fc0, the arm after a TD-map hit; 4.5.0 l.1359-1430 without its
 * uni2lan / hw_version <= 0xA12 firmware-policer branch, which 7.5.1 dropped): td_get; the port's ingress (type 13) or
 * egress (type 14) meter map: a miss creates a meter (failure returned) and maps it (failure -1), another error -1;
 * meter_attach (failure returned). *meter_idx receives the meter for the caller's bridge-port row write (enable 1) and
 * meter_set, which group 2's bp_meter_add issues in stock2's order. */
int omci_api_bridge_port_meter_attach(struct omci_ctx *ctx, u32 td_idx, u16 me_id, bool ingress, u32 *meter_idx)
{
	enum omci_map_type t = ingress ? OMCI_MAP_BP_INGRESS_METER : OMCI_MAP_BP_EGRESS_METER;
	u32 meter = 0;
	int rc = omci_map_index_get(ctx, t, me_id, &meter);
	if (rc == OMCI_API_NOT_FOUND) {
		rc = omci_api_meter_create(ctx, &meter);
		if (rc != 0)
			return rc;
		if (omci_map_explicit(ctx, t, me_id, meter) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;   /* "MAPPER_MACBRIDGEPORT_MEID_TO_xxx_METER_IDX: can't map %d id" */
	} else if (rc != OMCI_API_SUCCESS) {
		return OMCI_API_ERROR;
	}
	rc = omci_api_traffic_descriptor_meter_attach(ctx, td_idx, (u8)meter);
	if (rc != 0)
		return rc;
	*meter_idx = meter;
	return OMCI_API_SUCCESS;
}
