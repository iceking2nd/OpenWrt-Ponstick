/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_alarm.c — alarms, AVCs, ARC and Get-all-alarms for OUR omcid (TASKS #375). PURE tier (host + mips).
 *
 * Every behaviour below is stock2's (omcid md5 5a40144b), decoded from the stripped MIPS16e with mips16_dis.py; the VA
 * at each site is where it was read. 4.5.0 (gpon_omci_onu-4.5.0) is cited only where it agrees (CONFIRMED) or where
 * stock2 changed it (CORRECTED). See omcid_alarm.h for the map of stock2 functions.
 *
 * STATE (INFERENCE — ours): stock2 hangs the alarm bitmap (me+16, 28 B malloc) and the ARC context (me+20) off each
 * ME object and keeps the sequence number in its mib (ctx+1216), the snapshot list at ctx+1312, the OMCC-format byte at
 * ctx+4420. Our struct me / struct mib are shared and fixed, so this module keeps that state file-static:
 *   - one record per MIB node (struct mib_node.alarm — W874: until then a file-static array of OMCID_MIB_POOL records,
 *     indexed by the ME's node, which the MIB's grown nodes would have outrun), VALID only while the ME carries
 *     OMCI_ME_F_ALARM in me->flags. mib_me_create memsets the ME (flags = 0), so a deleted-and-recreated instance never
 *     inherits an old bitmap or ARC timer — the same lifetime as stock2's per-ME malloc;
 *   - the sequence number, the extended-format latch, the snapshot, the clock.
 * The group's reset hook empties it at MIB build (ctx NULL) and applies stock2's MIB-Reset rules (ctx set).
 */
#include "omcid_alarm.h"
#include "omcid_present.h"   /*@ W1440 S4c: a bound entity's notifications, an internal one's silence */
#include "omcid_pool.h"      /* the Get-all-alarms snapshot past its static part */ /*@ W874 */
#include "omcid_loopdet.h"   /* ME 65528: its timers ride on this group's tick, its event 21 on the switch below */
#include "omcid_equip.h"     /* the U-Boot env write hook: the PLOAM emergency-stop state (driver event 3) */
#include "omcid_mcc.h"       /* omci_mcc_port_reset: leaving O5 resets every ME 310's MCC port (driver event 3) */
#include "omcid_powershed.h" /* ME 133's AC-power timers ride on this group's tick (acoff / acon) */
#include "omcid_pots.h"      /* ME 53's shutting-down step (stock2's "pots_sd" thread) rides on this group's tick */
#include "omcid_ubusapi.h"   /*@ TASKS #632 N1.0: bump site B4 + the session.state event */
#include "omcid_qos.h"       /* omci_api_lport2port: the driver's port map (ctx->portmap) */
#include "omcid_persona.h"   /* omcid_persona_class_denied — a class the OLT holds no copy of */ /*@ W1334 part O10b */
#include "base/base.h"
#include <string.h>
#include <errno.h>

/*@ ======================================================================== the class table (DATA)
 * prop = stock2 class record +0x628 (= the model's "flags"; omci-utils-ng/src/omcid/me_desc/omcid751_me.json); avc = the
 * model's attribute prop position 3 'A' (bit 0x8000 >> (n-1)); arc/arci = the attribute numbers stock2's me_init writes
 * into the ARC context (ANI-G @0x410c3a/@0x410c46 = 8/9, PPTP-Eth-UNI @0x421ef0/@0x421ef6 = 12/13, POTS-UNI
 * @0x42262c/@0x422634 = 3/4); admin = the Administrative-state attribute whose value 1 sets the ADMIN_LOCK instance flag
 * (stock2 OR-s 0x10000 / AND-s 0xfffeffff into me+56 in the update of exactly these classes: 6 @0x4117b0, 256
 * @0x420744-pool, 11 @0x421d54-pool, 83 @0x4220fa, 53 @0x4223fa, 264 @0x424994-pool, 329 @0x426d34-pool — the
 * attribute numbers are the model's "Administrative state"; the data offsets of 6 (28), 83 (0) and 53 (0) were read at
 * the site, the other four are INFERENCE from the model). Generated from the model (every class with alarm/ARC/PM
 * props, an AVC attribute or an admin flag). */
struct alarm_class {
	u16 class_id;
	u16 prop;
	u16 avc;
	u8  arc, arci;
	u8  admin;
};
static const struct alarm_class g_classes[] = {
	{     5, 0x8002, 0x8900,  0,  0, 0 },  /* Cardholder (no ARC context in stock2: prop has no HAS_ARC) */
	{     6, 0x8002, 0x0200,  0,  0, 6 },  /* Circuit pack */
	{    11, 0x8006, 0x4410, 12, 13, 5 },  /* PPTP Ethernet UNI */
	{    24, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet PMHD */
	{    51, 0x800a, 0x0000,  0,  0, 0 },  /* Bridge PMHD */
	{    52, 0x800a, 0x0000,  0,  0, 0 },  /* Bridge port PMHD */
	{    53, 0x8004, 0xa080,  3,  4, 1 },  /* PPTP POTS UNI (ARC but no alarm bitmap) */
	{    83, 0x8001, 0x0000,  0,  0, 1 },  /* PPTP LCT UNI */
	{    89, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet PMHD 2 */
	{   133, 0x8000, 0x0020,  0,  0, 0 },  /* ONU power shedding */
	{   134, 0x8000, 0x00fe,  0,  0, 0 },  /* IP host config data */
	{   135, 0x8012, 0x0000,  0,  0, 0 },  /* IP host monitoring data */
	{   160, 0x8002, 0x0000,  0,  0, 0 },  /* Equipment extension pkg */
	{   256, 0x8002, 0xe160,  0,  0, 7 },  /* ONU-G */
	{   257, 0x8000, 0x4000,  0,  0, 0 },  /* ONU2-G */
	{   263, 0x8006, 0x0100,  8,  9, 0 },  /* ANI-G */
	{   264, 0x8000, 0x0000,  0,  0, 2 },  /* UNI-G */
	{   266, 0x8002, 0x0000,  0,  0, 0 },  /* GEM interworking TP */
	{   267, 0x800a, 0x0000,  0,  0, 0 },  /* GEM port PMHD */
	{   268, 0x8002, 0x0000,  0,  0, 0 },  /* GEM port network CTP */
	{   276, 0x800a, 0x0000,  0,  0, 0 },  /* GAL Ethernet PMHD */
	{   277, 0x8002, 0x0000,  0,  0, 0 },  /* Priority queue */
	{   281, 0x8002, 0x0400,  0,  0, 0 },  /* Multicast GEM TP */
	{   296, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet PMHD 3 */
	{   302, 0x8002, 0x0000,  0,  0, 0 },  /* Dot1ag MEP */
	{   309, 0x8002, 0x0000,  0,  0, 0 },  /* Multicast oper profile */
	{   312, 0x800a, 0x0000,  0,  0, 0 },  /* FEC PMHD */
	{   321, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet frame PMHD DS */
	{   322, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet frame PMHD US */
	{   329, 0x8002, 0x4000,  0,  0, 1 },  /* Virtual Eth i/f point */
	{   332, 0x8002, 0x0c80,  0,  0, 0 },  /* Enhanced security control (AVCs: attr 5, 6, 9) */
	{   334, 0x8012, 0x0000,  0,  0, 0 },  /* Ethernet Extended PMHD */
	{   341, 0x800a, 0x0000,  0,  0, 0 },  /* GEM port network CTP PMHD */
	{   343, 0x800a, 0x0000,  0,  0, 0 },  /* Energy consumption PMHD */
	{   425, 0x8012, 0x0000,  0,  0, 0 },  /* Ethernet Extended PMHD 64 */
	{ 65528, 0x8002, 0x0000,  0,  0, 0 },  /* ONU Loop Detection */
	{ 65530, 0x0001, 0x6000,  0,  0, 0 },  /* LOID */
	{ 65531, 0x8002, 0x0000,  0,  0, 0 },  /* Ext MC Oper Profile */
};

static const struct alarm_class *class_info(u16 class_id)
{
	for (u32 i = 0; i < ARRAY_LEN(g_classes); i++)
		if (g_classes[i].class_id == class_id)
			return &g_classes[i];
	return NULL;
}

u16 omcid_class_prop(u16 class_id)
{
	const struct alarm_class *c = class_info(class_id);
	return c ? c->prop : 0;
}

u16 omcid_class_avc_mask(u16 class_id)
{
	const struct alarm_class *c = class_info(class_id);
	return c ? c->avc : 0;
}

/* ======================================================================== module state (INFERENCE: ours) */
struct alarm_rec {
	u8  bitmap[OMCID_ALARM_BITMAP_SIZE];
	u8  arc_armed;
	u64 arc_deadline;  /* absolute ms */
};

_Static_assert(sizeof(struct alarm_rec) <= sizeof(((struct mib_node *)0)->alarm), "the alarm record fits its MIB node's room");
/*@ the armed ARC timers, {record, deadline} per armed record: what omcid_alarm_next_deadline reads without touching a MIB
 * (W874 — the records live in the MIB's nodes now). It mirrors every record's arc_armed (arc_note / arc_drop at each site that
 * changes it) and is emptied with the records at every MIB build and destroy (alarm_reset). */
struct arc_ent { bool used; const struct alarm_rec *r; u64 due; };
static struct arc_ent g_arc_base[64];
static struct omcid_pool g_arc = OMCID_POOL_OVER(g_arc_base, struct arc_ent, used, "ARC: a timer");
static void arc_drop(const struct alarm_rec *r)
{
	for (u32 i = 0; i < omcid_pool_cap(&g_arc); i++) {
		struct arc_ent *e = omcid_pool_at(&g_arc, i);
		if (e->used && e->r == r)
			e->used = false;
	}
}
static void arc_note(const struct alarm_rec *r)
{
	struct arc_ent *e;
	arc_drop(r);
	if (r->arc_armed && (e = omcid_pool_take(&g_arc, NULL))) {   /* a refused entry costs only the wake-up time: the tick scans */
		e->used = true;
		e->r = r;
		e->due = r->arc_deadline;
	}
}
/*@ the Get-all-alarms snapshot: stock2 alarm_copy_init 0x428fb0 (omci_init: memset ctx+1308 40 B, list_init(ctx+1312,
 * 32-B entries) = an empty list) and alarm_copy_shutdown 0x428ff8 (list_delete). Ours: a static array of OMCID_MIB_POOL
 * entries, then omcid_pool.h chunks under the memory floor (W874: stock2 mallocs one 32-B entry per ME, 0x42954d @0x41fffc,
 * with no count limit — a failed malloc skips that ME, @0x420006-0x42000c); empty (n = 0) from the start; the process exit
 * is its shutdown. */
static struct alarm_copy_ent { u16 class_id, instance; u8 bitmap[OMCID_ALARM_BITMAP_SIZE]; bool used; } g_copy_base[OMCID_MIB_POOL];
static struct omcid_pool g_copy = OMCID_POOL_OVER(g_copy_base, struct alarm_copy_ent, used, "Get all alarms: an entry");
static u32  g_copy_n;            /* 0 = no snapshot (stock2: the list is empty) */
static u64  g_copy_deadline;     /* 0 = no cleanup armed */
static u8   g_seq;               /* the alarm sequence number (stock2 ctx+1216) */
static bool g_ext;               /* the OMCC-format latch (stock2 ctx+4420: 11 = extended) */
static bool g_enabled = true;    /* omci_processing_enable (stock2 ctx+1872) */
static u64  g_now;               /* the last tick */
static omcid_notify_fn g_hook;

/* Notifications emitted inside a request handler wait here until the response is on the wire. */
#define OMCID_NOTIFY_HELD_MAX 8u
static struct notify_held {
	u16 len;
	u8  frame[OMCI_FRAME_MAX];
} g_held_notify[OMCID_NOTIFY_HELD_MAX];
static u8 g_held_n;
static u8 g_hold_depth;

/* ---- helpers ---------------------------------------------------------------------------------------------- */

static const struct me_attr *attr_find(const struct me_class *cls, u8 n)
{
	if (!cls || !cls->attrs)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

/* the ME's byte value of attribute n (1-byte attributes only: ARC, ARC interval, admin state); false if absent */
static bool attr_u8(const struct me *me, u8 n, u8 *v)
{
	const struct me_attr *a = attr_find(me->cls, n);
	if (!a || a->size != 1 || (u32)a->offset >= OMCID_ME_DATA_MAX)
		return false;
	*v = me->data[a->offset];
	return true;
}

/* the record of an ME (NULL when the ME is not in ctx's MIB pool). A record is reset the first time an ME that does not
 * carry OMCI_ME_F_ALARM is seen — i.e. once per ME lifetime. */
static struct alarm_rec *node_rec(struct mib_node *n) { return (struct alarm_rec *)(void *)n->alarm; }

static struct alarm_rec *rec_of(struct omci_ctx *ctx, struct me *me)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	struct alarm_rec *r;
	int idx;
	if (!mib || !me || (idx = mib_me_node(mib, me)) < 0)
		return NULL;
	r = node_rec(mib_node_at(mib, (u32)idx));
	if (!(me->flags & OMCI_ME_F_ALARM)) {
		arc_drop(r);   /* a previous ME's timer in this node dies with it */
		memset(r, 0, sizeof *r);
		me->flags |= OMCI_ME_F_ALARM;
	}
	return r;
}

/* the read-only view: the record if the ME already has one, else NULL (an ME never touched has an all-zero bitmap) */
static const struct alarm_rec *rec_peek(struct omci_ctx *ctx, const struct me *me)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	int idx;
	if (!mib || !me || !(me->flags & OMCI_ME_F_ALARM) || (idx = mib_me_node(mib, me)) < 0)
		return NULL;
	return node_rec(mib_node_at(mib, (u32)idx));
}

static bool bitmap_empty(const u8 *b)
{
	for (u32 i = 0; i < OMCID_ALARM_BITMAP_SIZE; i++)
		if (b[i])
			return false;
	return true;
}

/* ======================================================================== the outbound seam + the format latch */
void omcid_notify_hook_set(omcid_notify_fn fn) { g_hook = fn; }
static omcid_rxlow_fn g_rxlow;
void omcid_rxlow_hook_set(omcid_rxlow_fn fn) { g_rxlow = fn; }

void omcid_notify_hold(bool on)
{
	if (on) {
		if (g_hold_depth < 255u)
			g_hold_depth++;
	} else if (g_hold_depth) {
		g_hold_depth--;
	}
}

u32 omcid_notify_held(void) { return g_held_n; }

int omcid_notify_release(struct omci_ctx *ctx)
{
	int rc = 0;
	if (g_hold_depth)
		return 0;
	for (u8 i = 0; i < g_held_n; i++) {
		int r = g_hook ? g_hook(ctx, g_held_notify[i].frame, g_held_notify[i].len) : 0;
		if (r && !rc)
			rc = r;
	}
	g_held_n = 0;
	return rc;
}

int omcid_notify_issue(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	if (g_hold_depth) {
		if (!frame || len > OMCI_FRAME_MAX)
			return -EINVAL;
		if (g_held_n >= OMCID_NOTIFY_HELD_MAX)
			return -ENOBUFS;
		g_held_notify[g_held_n].len = (u16)len;
		memcpy(g_held_notify[g_held_n].frame, frame, len);
		g_held_n++;
		return 0;
	}
	return g_hook ? g_hook(ctx, frame, len) : 0;
}

void omcid_notify_rx(const struct omci_msg *m)
{
	/*@ DATA: stock2 @0x409600-0x409636 — device id 11 whose content length (bytes 8..9) is < 1967 latches ctx+4420 = 11;
	 * nothing in the RX path ever writes 10 back (only mib_reset @0x40c6f8). */
	if (m && m->dev_id == OMCI_DEV_EXTENDED && m->content_len < 1967u)
		g_ext = true;
}

bool omcid_notify_extended(void) { return g_ext; }
void omcid_notify_format_reset(void) { g_ext = false; }
void omcid_notify_enable(bool on) { g_enabled = on; }
bool omcid_notify_enabled(void) { return g_enabled; }

/*@ frame one autonomous notification (TCI 0, the given MT, no AR/AK/DB — stock2 @0x40a160-0x40a166 / @0x40a394-0x40a3a0)
 * in the latched format and push it through the seam */
static int notify_emit(struct omci_ctx *ctx, u8 mt, u16 class_id, u16 instance, const u8 *content, u32 clen)
{
	static struct omci_rsp r;   /* 2 KiB: static, the daemon is single-threaded (INFERENCE) */
	u8 frame[OMCI_FRAME_MAX];
	u32 n = 0;
	int rc;
	memset(&r, 0, sizeof r);
	r.tci = 0;
	r.mt = mt;
	r.class_id = class_id;
	r.instance = instance;
	r.extended = g_ext;
	r.dev_id = g_ext ? OMCI_DEV_EXTENDED : OMCI_DEV_BASELINE;
	omci_rsp_put_bytes(&r, content, clen);
	omcid_present_rsp_out(ctx ? ctx->mib : NULL, &r);   /*@ W1440 S4c: a bound entity's alarm / AVC names its shown id (its value too) */
	rc = omci_rsp_finalize(&r, frame, sizeof frame, &n);
	if (rc < 0)
		return rc;
	return omcid_notify_issue(ctx, frame, n);
}

/* ======================================================================== suppression (stock2 me+56 & 0x10001) */
bool omcid_alarm_me_suppressed(const struct me *me)
{
	const struct alarm_class *c;
	u8 v;
	if (!me)
		return true;
	c = class_info(me->class_id);
	return c && c->admin && attr_u8(me, c->admin, &v) && v == 1;
}

/*@ stock2 me+56 & 0x10001: bit 0 is the NO_UPLOAD create flag (mib_me_create @0x40be20; ours OMCI_ME_F_NO_UPLOAD, set by
 * mib_me_create_ex from OMCID_MECREATE_HIDDEN — a template '?' line, the placement overlay's LOCAL instances), bit 16 the
 * ADMIN_LOCK half (omcid_alarm_me_suppressed). W978: until then the NO_UPLOAD half read a per-record copy only a test set,
 * so a hidden instance sent its Alarms and AVCs. */
/* AN INSTANCE OF A CLASS THE OLT IS TOLD DOES NOT EXIST — the stock ONT's class set leaves it out (the owner's
 * class row, a model's set) and the policy answers such a class by its own word, its upload holding none of it: the ONE predicate
 * the upload reads (omcid_persona_class_denied: the dispatcher's own decision, with its exception of a class the model's rows give,
 * which the upload carries) — announces nothing: no AVC, no alarm or TCA here, no sequence number in omcid_alarm_set, no entry in
 * Get all alarms. The module's own state stays the module's (the bitmap, the ARC, the stored values): shown again, it is whole */ /*@ W1334 part O10b */
static bool me_quiet(struct omci_ctx *ctx, const struct me *me)
{
	(void)ctx;
	return (me->flags & OMCI_ME_F_NO_UPLOAD) || omcid_alarm_me_suppressed(me) ||
	       omcid_persona_class_denied(me->class_id);   /* request-mutant:quiet_denied */
}

/*@ ======================================================================== Alarm message (stock2 alarm_send @0x40a2f0) */
int omcid_alarm_send(struct omci_ctx *ctx, const struct me *me, const u8 bitmap[OMCID_ALARM_BITMAP_SIZE], u8 seq)
{
	u8 c[32];
	if (!me || !bitmap)
		return -EINVAL;   /*@ stock2 @0x40a316: a NULL bitmap -> -3 */
	if (me_quiet(ctx, me))
		return 0;            /*@ stock2 @0x40a346-0x40a358: me+56 & 0x10001 -> return 0, nothing sent */
	memset(c, 0, sizeof c);
	memcpy(c, bitmap, OMCID_ALARM_BITMAP_SIZE);
	if (g_ext) {
		/*@ extended: content = bitmap(28) + seq; length 29 (stock2 @0x40a3be-0x40a3d8) */
		c[OMCID_ALARM_BITMAP_SIZE] = seq;
		return notify_emit(ctx, OMCID_MT_ALARM, me->class_id, me->instance, c, OMCID_ALARM_MSG_EXT_LEN);
	}
	/*@ baseline: bitmap at 8..35, bytes 36..38 zero, seq at byte 39 = content[31] (stock2 @0x40a3de-0x40a3f8) */
	c[OMCI_BASELINE_CONTENT - 1] = seq;
	return notify_emit(ctx, OMCID_MT_ALARM, me->class_id, me->instance, c, OMCI_BASELINE_CONTENT);
}

u8 omcid_alarm_seq_get(void) { return g_seq; }
void omcid_alarm_seq_reset(void) { g_seq = 0; }

/* ======================================================================== the bitmap (stock2 alarm_set/alarm_get) */
static bool has_bitmap(const struct me *me)
{
	return (omcid_class_prop(me->class_id) & OMCID_ME_PROP_HAS_ALARMS) != 0;   /*@ stock2 mib_me_create @0x40bf3c */
}

int omcid_alarm_get(struct omci_ctx *ctx, const struct me *me, u8 alarm, bool *active)
{
	const struct alarm_rec *r;
	if (!me || !active || !has_bitmap(me))
		return -EINVAL;
	if (alarm >= OMCID_ALARMS_NUM)
		return -ERANGE;   /*@ stock2 alarm_get @0x4290da `sltiu a1,224` -> -2 */
	r = rec_peek(ctx, me);
	/*@ MSB first: bit (7 - alarm % 8) of byte alarm / 8 (stock2 @0x4290de-0x4290ee: srl 3, not & 7, srav) */
	*active = r && (r->bitmap[alarm / 8u] & (u8)(1u << (7u - alarm % 8u)));
	return 0;
}

int omcid_alarm_bitmap_get(struct omci_ctx *ctx, const struct me *me, u8 out[OMCID_ALARM_BITMAP_SIZE])
{
	const struct alarm_rec *r;
	if (!me || !out || !has_bitmap(me))
		return -EINVAL;
	r = rec_peek(ctx, me);
	if (r)
		memcpy(out, r->bitmap, OMCID_ALARM_BITMAP_SIZE);
	else
		memset(out, 0, OMCID_ALARM_BITMAP_SIZE);
	return 0;
}

static void bit_put(u8 *b, u8 alarm, bool on)
{
	u8 m = (u8)(1u << (7u - alarm % 8u));
	if (on)
		b[alarm / 8u] |= m;
	else
		b[alarm / 8u] &= (u8)~m;
}

/*@ ======================================================================== me_alarm_set (stock2 @0x40b2bc) */
int omcid_alarm_set(struct omci_ctx *ctx, struct me *me, u8 alarm, bool active)
{
	struct alarm_rec *r;
	bool cur, quiet = false;
	int rc;
	if (!ctx || !me)
		return -EINVAL;
	rc = omcid_alarm_get(ctx, me, alarm, &cur);   /*@ stock2 @0x40b2ee alarm_get; an error returns it */
	if (rc < 0)
		return rc;
	if (cur == active)
		return 0;                                  /*@ stock2 @0x40b302: already in that state -> 0 */
	r = rec_of(ctx, me);
	if (!r)
		return -ENOENT;
	bit_put(r->bitmap, alarm, active);

	/*@ ARC (raise only — a CLEAR is always reported, stock2 @0x40b38e takes no ARC branch; = 4.5.0 me_alarm_set) */
	if (active) {
		const struct alarm_class *c = class_info(me->class_id);
		u8 arc = 0, arci = 0;
		bool have = false;
		if (c && c->arc && (c->prop & OMCID_ME_PROP_HAS_ARC)) {
			if (ctx->mib) {
				/*@ stock2 @0x40b32c / @0x40b346: ARC, then ARC interval, each through me_attr_get 0x40ad70 — a
				 * whole-ME read that runs every getter first (a PPTP UNI: two FIO_LAN_PORT_CFG_GET each, ANI-G:
				 * its BOSA / GTC reads); an error returns at once (@0x40b33e / @0x40b356 -> 0x40b426), the bit
				 * already set and nothing sent. Until W923 ours read the stored bytes: cli_xdiff `meas 11 257 0 1`,
				 * stock2 four driver reads more than ours. */
				rc = omcid_me_attr_get(ctx, ctx->mib, me, c->arc, &arc, 1);
				if (rc == 0)
					rc = omcid_me_attr_get(ctx, ctx->mib, me, c->arci, &arci, 1);
				if (rc != 0)
					return rc;
				have = true;
			} else {
				have = attr_u8(me, c->arc, &arc) && attr_u8(me, c->arci, &arci);   /* a unit test's bare ME */
			}
		}
		if (have && arc == OMCID_ARC_ENABLED) {
			/*@ stock2 @0x40b35e-0x40b38a: ARC on -> the alarm is not sent; with ARC interval 0 the ARC is first
			 * switched off through the internal write (which AVCs the ARC attribute) — still not sent. */
			quiet = true;
			if (arci == 0) {
				u8 off = OMCID_ARC_DISABLED;
				rc = omcid_attr_write(ctx, me, c->arc, &off, 1, 0);
				if (rc < 0)
					return rc;
			}
		}
	}

	if (omcid_class_prop(me->class_id) & OMCID_ME_PROP_PM) {
		/*@ the PM arm = a TCA (stock2 @0x40b3a4-0x40b3cc): a bitmap with ONLY this alarm, sent with sequence number 0
		 * (tca_send @0x40a448 -> alarm_send(..., 0)), regardless of ARC, never touching g_seq.
		 * OMCID-FIX(tca clear bit): stock2 sets the bit on a CLEAR too (@0x40b3b8 alarm_set(tca, alarm, 1) on both
		 * edges) — the OLT would read a clear as a fresh crossing. Ours carries the bit as it now is: set on a raise,
		 * all-zero on a clear. */
		u8 tca[OMCID_ALARM_BITMAP_SIZE];
		memset(tca, 0, sizeof tca);
		if (active)
			bit_put(tca, alarm, true);
		return omcid_alarm_send(ctx, me, tca, 0);
	}
	if (quiet || omcid_persona_class_denied(me->class_id))   /* request-mutant:seq_denied */
		return 0;   /* (part O10b: a class the OLT holds no copy of has no alarm: no number either) */
	/*@ the sequence number: 1..255, wrapping 255 -> 1, incremented before every non-ARC-suppressed send
	 * (stock2 @0x40b3e8-0x40b406; = 4.5.0). A send alarm_send then suppresses (hidden / admin-locked ME) still
	 * consumes a number — a stock quirk kept faithfully: the OLT sees a gap and resynchronises with Get all alarms,
	 * which DOES report the alarm (get_all_alarms does not test me+56). */
	g_seq = g_seq == 255u ? 1u : (u8)(g_seq + 1u);
	return omcid_alarm_send(ctx, me, r->bitmap, g_seq);
}

int omcid_alarm_set_by_id(struct omci_ctx *ctx, u16 class_id, u16 instance, u8 alarm, bool active)
{
	struct me *me;
	if (!ctx || !ctx->mib)
		return -EINVAL;
	me = mib_me_find(ctx->mib, class_id, instance);   /*@ stock2 omci_me_alarm_set @0x4070f8: find, lock, me_alarm_set */
	if (!me)
		return -ENOENT;
	return omcid_alarm_set(ctx, me, alarm, active);
}

/*@ ======================================================================== AVC (stock2 avc_send @0x40a0c4) */
int omcid_avc_send(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	const struct me_attr *a;
	u8 c[OMCI_EXT_CONTENT_MAX];
	u32 size;
	if (!me)
		return -EINVAL;
	if (me_quiet(ctx, me))
		return 0;                       /*@ stock2 @0x40a0ee-0x40a102: me+56 & 0x10001 -> 0, nothing sent */
	a = attr_find(me->cls, attr);
	if (!a || attr < 1 || attr > 16)
		return -EINVAL;              /*@ stock2 @0x40a13e is_me_attr_exist -> -7 */
	size = a->size;
	if ((u32)a->offset + size > OMCID_ME_DATA_MAX)
		return -EINVAL;
	if (!g_ext && size > OMCID_AVC_BASELINE_VALUES)
		return -ERANGE;              /*@ stock2 @0x40a1e8 `sltiu v1,31` else -2 */
	if (size + 2u > sizeof c)
		return -ERANGE;
	/*@ content = attribute mask (1 << (16 - attr)) + the value. Baseline: mask at bytes 8..9, value from byte 10, the
	 * rest zero (stock2 @0x40a1c0-0x40a1f4); extended: length = size + 2, mask at 10..11, value at 12 (@0x40a188-0x40a1bc).
	 * The value is read through me_attr_get 0x40ad70 (@0x40a1aa extended / @0x40a1f4 baseline): the WHOLE ME's getters run
	 * first (a PPTP UNI's LAN_PORT_CFG_GETs — cli_xdiff `meads 11 257 12 01`: stock2 two calls more than ours until
	 * 2026-10-15), and its error is returned with no AVC sent (@0x40a1fc). */
	memset(c, 0, sizeof c);
	set_be16(c, (u16)(1u << (16u - attr)));
	if (ctx && ctx->mib) {
		int rc = omcid_me_attr_get(ctx, ctx->mib, (struct me *)me, attr, c + 2, size);
		if (rc != 0)
			return rc;
	} else {
		memcpy(c + 2, me->data + a->offset, size);   /* no MIB to read through (a unit test's bare ME) */
	}
	if (!g_enabled)
		return 0;                       /*@ stock2 @0x40a218-0x40a250: processing disabled -> not sent, 0 */
	{
		/* an AVC names only an attribute the OLT is SHOWN (omcid_mib.c omcid_attr_shown, `defined`). To the OLT
		 * an attribute it is not shown does not exist — one the stock ONT's record lacks or holds unsupported, or one an
		 * owner's `=absent` row hides —, and the stock ONT that lacks it never announces it: nothing is sent, 0, as for
		 * processing disabled above. The write that changed it stands (the value is the module's), and the read above ran,
		 * so what the driver is asked does not depend on what the OLT is shown. Every AVC names one attribute (the mask
		 * above): a write over a shown and a hidden one sends the shown one's alone */ /*@ W1334 part O6j */
		struct omcid_attr_shown sh;
		omcid_attr_shown(ctx ? ctx->mib : NULL, me->cls, attr, &sh);
		if (!sh.defined)   /* request-mutant:avc_shown */
			return 0;
	}
	return notify_emit(ctx, OMCID_MT_AVC, me->class_id, me->instance, c,
			   g_ext ? size + 2u : OMCI_BASELINE_CONTENT);
}

int omcid_avc_send_empty(struct omci_ctx *ctx, const struct me *me)
{
	u8 c[OMCI_BASELINE_CONTENT];
	if (!me)
		return -EINVAL;
	if (me_quiet(ctx, me) || !g_enabled)
		return 0;
	memset(c, 0, sizeof c);
	return notify_emit(ctx, OMCID_MT_AVC, me->class_id, me->instance, c, g_ext ? 2u : OMCI_BASELINE_CONTENT);
}

/*@ the internal write (stock2 me_attr_write @0x40b1d8 -> me_data_write @0x40afd8): the AVC loop @0x40b154-0x40b1a4 sends
 * an AVC for each AVC-flagged attribute that CHANGED, gated by (avc & attr_mask & upd & ~suppress); for one attribute
 * that is exactly "changed, AVC-flagged, not suppressed". */
int omcid_attr_write(struct omci_ctx *ctx, struct me *me, u8 attr, const void *buf, u32 size, u16 suppress_avc)
{
	const struct me_attr *a;
	u16 bit;
	if (!me || !buf || attr < 1 || attr > 16)
		return -EINVAL;
	a = attr_find(me->cls, attr);
	if (!a || a->size != size || (u32)a->offset + size > OMCID_ME_DATA_MAX)
		return -EINVAL;              /*@ stock2 me_attr_write @0x40b226-0x40b238 asserts attr_size == buff_size */
	bit = (u16)(0x8000u >> (attr - 1u));
	if (!ctx || !ctx->mib) {
		/* a unit test's bare ME (no MIB, no class handlers to run): store and announce */
		if (memcmp(me->data + a->offset, buf, size) == 0)
			return 0;
		memcpy(me->data + a->offset, buf, size);
		if ((omcid_class_avc_mask(me->class_id) & bit) && !(suppress_avc & bit))
			return omcid_avc_send(ctx, me, attr);
		return 0;
	}
	{
		/*@ stock2 me_attr_write @0x40b1d8 (DATA, W923): me_data_read 0x40ab28 of the WHOLE ME into an image (every getter
		 * runs: a PPTP UNI's two FIO_LAN_PORT_CFG_GET), the value put in, then me_data_write 0x40afd8 with mask = this
		 * attribute's bit: is_data_updated 0x40af44 (unchanged -> 0, nothing else); the class's validate (class+1544) —
		 * its execution mask meeting the write's mask -> -7 (@0x40b076-0x40b0a0); an ACTIVE ME (me+56 & 0x4000) runs the
		 * class's update with that mask (class+1548 @0x40b0ba), its error returned before the store; an inactive one runs
		 * omci_hook "update" (@0x40b0f6); the image stored (@0x40b10c); the AVC loop (@0x40b154-0x40b1a4: avc & upd &
		 * mask & ~suppress). Until W923 ours stored and announced only, on the INFERENCE that every internal write is a
		 * status attribute whose update arm does nothing: true for a PPTP UNI's op state / config ind (pptp_update's
		 * `mask & 0xb9ff` is 0) and REFUTED for ARC — 0x421bbc acts on 0x0018 (the LAN port re-provisioned, then
		 * arc_interval_set). Measured: cli_xdiff `meads 11 257 12 01` then `meas 11 257 1 1`, stock2 ten driver calls
		 * (the update) and four reads more than ours. */
		u8 local[OMCID_ME_DATA_MAX];          /* on the stack: an update may itself write another ME (me_update's `old`) */
		u8 stored[OMCID_ME_DATA_MAX];
		struct mib *mib = ctx->mib;
		u16 upd, exec = 0;
		/* stock2's getters fill the IMAGE (0x421d94 stores through its out pointer); OUR uni refresh stores into the ME.
		 * is_data_updated compares the image with what was STORED, so the read must leave the ME as it was: an op state
		 * the getter already reads 1 is still a change from a stored 0 (an AVC, as stock2's). */
		memcpy(stored, me->data, sizeof stored);
		omcid_me_data_read(ctx, mib, me, local);
		memcpy(me->data, stored, sizeof stored);
		memcpy(local + a->offset, buf, size);
		upd = omcid_me_changed(me, local, bit);
		if (!upd)
			return 0;
		(void)omcid_me_validate(ctx, mib, me, local, &exec);
		if (exec & bit)
			return -EACCES;          /* stock2 -7 "Can't set" */
		if (me->flags & OMCI_ME_F_INACTIVE) {
			if (ctx->run.hook)
				ctx->run.hook(ctx, "update", me->class_id, me->instance);
			memcpy(me->data, local, OMCID_ME_DATA_MAX);
			omcid_mib_touch(mib, OMCID_CHG_NONE, me->class_id, me->instance, bit);
		} else if (omcid_me_update(ctx, mib, me, local, bit) != OMCI_MR_OK) {   /* commits the image on success */
			return -EIO;             /* stock2 returns the update handler's own error */
		}
		omcid_mib_event(mib, OMCID_CHG_SET, me->class_id, me->instance, bit);   /*@ TASKS #632 N1.0: B4 */
		if ((omcid_class_avc_mask(me->class_id) & upd & bit) && !(suppress_avc & bit))
			return omcid_avc_send(ctx, me, attr);
		return 0;
	}
}

/* ======================================================================== ARC */
int omcid_arc_interval_set(struct omci_ctx *ctx, struct me *me, u8 interval)
{
	const struct alarm_class *c;
	const struct me_attr *ai;
	struct alarm_rec *r;
	u8 arc;
	if (!ctx || !me)
		return -EINVAL;
	c = class_info(me->class_id);
	if (!c || !c->arc || !(c->prop & OMCID_ME_PROP_HAS_ARC))
		return -EINVAL;              /* no ARC context (stock2 would dereference NULL — never called for those) */
	ai = attr_find(me->cls, c->arci);
	if (!ai || ai->size != 1 || !attr_u8(me, c->arc, &arc))
		return -EINVAL;
	r = rec_of(ctx, me);
	if (!r)
		return -ENOENT;
	r->arc_armed = 0;                   /*@ stock2 @0x4291e0-0x4291f4: remove the old timer, id = 0 */
	r->arc_deadline = 0;
	/*@ stock2 @0x429210-0x42923e: ARC == 1 and (interval - 1) & 0xff < 254, i.e. 1..254 -> a timer of interval * 60000 ms
	 * (= 4.5.0 `*data > 0 && *data != 255`); 0 and 255 arm nothing */
	if (arc == OMCID_ARC_ENABLED && (u8)(interval - 1u) < 254u) {
		r->arc_armed = 1;
		r->arc_deadline = g_now + (u64)interval * 60000u;
	}
	arc_note(r);
	me->data[ai->offset] = interval;    /*@ stock2 @0x42924e-0x429270: store the ARC interval */
	return 0;
}

/*@ ARC expiry (stock2 arc_interval_exp_timeout_handler @0x428f00): find the ME, write ARC = 0 through the internal write
 * (me_attr_write @0x428f5e) — which AVCs the ARC attribute. CORRECTED vs 4.5.0: 4.5.0 then called avc_send AGAIN
 * (omci_alarm.c:242), a duplicate AVC; stock2 has no second call (the handler's only calls after the write are
 * me_unlock / mib_unlock / dbg_out @0x428f6e-0x428f7c). */
static void arc_expire(struct omci_ctx *ctx, struct me *me)
{
	const struct alarm_class *c = class_info(me->class_id);
	u8 off = OMCID_ARC_DISABLED;
	if (c && c->arc)
		(void)omcid_attr_write(ctx, me, c->arc, &off, 1, 0);
}

/* ======================================================================== Get all alarms (ONU-Data 11 / 12) */
/* the snapshot emptied (stock2 list_clear): its grown entries given back */ /*@ W874 */
static void snapshot_clear(void)
{
	for (u32 i = 0; i < g_copy_n; i++)
		((struct alarm_copy_ent *)omcid_pool_at(&g_copy, i))->used = false;
	g_copy_n = 0;
	g_copy_deadline = 0;
	omcid_pool_trim(&g_copy);
}

u16 omcid_alarm_snapshot(struct omci_ctx *ctx, struct mib *mib, u8 mode)
{
	u32 n = 0;
	struct alarm_copy_ent *e;
	if (!mib)
		return 0;
	/*@ stock2 @0x41ff9a-0x41ffaa: an existing snapshot's timer is removed and the list cleared */
	snapshot_clear();
	/*@ every class in class-array order, every instance in list order (stock2 @0x41ffb8-0x420046: ctx+16 + 12*i, 100
	 * entries; me->next at +60) — ours: the MIB's class array, sorted by class id, instances sorted */
	for (u32 i = 0; i < mib->nclass; i++) {
		for (int node = mib->classes[i].head; node >= 0; node = mib_node_at(mib, (u32)node)->next) {
			struct me *me = &mib_node_at(mib, (u32)node)->me;
			const struct alarm_rec *r;
			if (mode == OMCID_GAA_MODE_NO_ARC) {
				/*@ stock2 @0x41ffca-0x41ffea: an ME with an ARC context whose ARC reads 1 is skipped. The read is
				 * me_attr_get 0x40ad70 (@0x41ffd8) — the WHOLE ME's getters run (ANI-G: BOSA RX / GTC status / BOSA
				 * TX; a PPTP UNI: LAN_PORT_CFG_GET), its error = not skipped (#375 2026-10-14, the differential
				 * fuzzer's GetAllAlarms mode 1: stock2 five driver reads, ours the stored byte) */
				const struct alarm_class *c = class_info(me->class_id);
				u8 arc = 0;
				if (c && c->arc && (c->prop & OMCID_ME_PROP_HAS_ARC) &&
				    omcid_me_attr_get(ctx, mib, me, c->arc, &arc, 1) == 0 && arc == OMCID_ARC_ENABLED)
					continue;
			}
			if (!has_bitmap(me))
				continue;       /*@ stock2 @0x41ffc4: no alarm bitmap */
			if (omcid_persona_class_denied(me->class_id))   /* request-mutant:gaa_denied */
				continue;       /* (part O10b: a class the OLT holds no copy of is listed by no Get all alarms) */
			if (omcid_present_internal(me))
				continue;       /*@ (W1440 S4c: an engine-internal QoS instance is no instance of the OLT's) */
			if (omcid_class_prop(me->class_id) & OMCID_ME_PROP_PM)
				continue;       /*@ stock2 @0x41ffec 0x40fe60 (prop & 24): PM classes (TCAs) excluded */
			r = rec_peek(ctx, me);
			if (!r || bitmap_empty(r->bitmap))
				continue;       /*@ stock2 @0x41fff4 is_alarm_bitmap_empty */
			if (n >= omcid_pool_cap(&g_copy) && omcid_pool_grow(&g_copy) != 0)
				continue;       /*@ stock2's failed entry malloc: that ME is skipped (@0x420006 -> 0x420039) */
			e = omcid_pool_at(&g_copy, n);
			e->class_id = me->class_id;
			e->instance = me->instance;
			memcpy(e->bitmap, r->bitmap, OMCID_ALARM_BITMAP_SIZE);
			e->used = true;
			n++;
		}
	}
	g_copy_n = n;
	g_seq = 0;                      /*@ stock2 @0x420090-0x420092: ctx+1216 = 0 (= 4.5.0) */
	g_copy_deadline = g_now + OMCID_ALARM_COPY_TIMEOUT_MS;   /*@ stock2 @0x4200a8 armed even for an empty list */
	return (u16)n;
}

u32 omcid_alarm_snapshot_count(void) { return g_copy_n; }

u32 omcid_alarm_snapshot_read(struct omci_ctx *ctx, u16 seq, u32 per, u8 *out, u32 cap)
{
	u32 start, k = 0;
	(void)ctx;
	if (!out || !per)
		return 0;
	if (g_copy_n == 0)
		return 0;                       /*@ stock2 @0x41fca0-0x41fcb2: "Get all alarms next timeout", nothing written */
	start = (u32)seq * per;             /*@ stock2 @0x41fc92 mult */
	for (u32 i = start; i < g_copy_n && i < start + per; i++, k++) {
		u8 *o = out + k * OMCID_ALARM_REC_SIZE;
		if ((k + 1u) * OMCID_ALARM_REC_SIZE > cap)
			break;
		/*@ stock2 @0x41fce6-0x41fd06: bitmap at +4, class at +0, instance at +2 (big-endian) */
		const struct alarm_copy_ent *e = omcid_pool_at(&g_copy, i);
		set_be16(o, e->class_id);
		set_be16(o + 2, e->instance);
		memcpy(o + 4, e->bitmap, OMCID_ALARM_BITMAP_SIZE);
	}
	/*@ stock2 @0x41fd28-0x41fd54: the cleanup timer is removed and re-armed for 60 s on EVERY next with a live list,
	 * matched or not (4.5.0 re-armed only on a match) */
	g_copy_deadline = g_now + OMCID_ALARM_COPY_TIMEOUT_MS;
	return k;
}

enum omci_result omcid_alarm_action_get_all_alarms(struct omci_ctx *ctx, struct mib *mib, struct me *me,
						   const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 mode;
	u16 n;
	(void)me;
	if (!req || !rsp)
		return OMCI_MR_PROC_ERR;
	if (!req->extended) {
		mode = req->content_len ? req->content[0] : 0;   /*@ stock2 @0x41ff4a: mode = message byte 8 */
	} else {
		/*@ stock2 @0x41ff50-0x41ff86: the extended content length must be exactly 1 (mode at byte 10); otherwise the
		 * response length is 0 and the handler fails (-9) — no snapshot, the sequence number untouched */
		if (req->content_len != 1)
			return OMCI_MR_PARAM_ERR;
		mode = req->content[0];
	}
	n = omcid_alarm_snapshot(ctx, mib, mode);
	if (!req->extended) {
		omci_rsp_put_be16(rsp, n);      /*@ stock2 @0x420050-0x420088: bytes 8..9 = the ME count */
	} else {
		/*@ stock2 @0x42005c-0x420088: content length 2, the number of next commands = ceil(n / 61) */
		u16 cmds = (u16)((n + OMCID_ALARM_NEXT_PER_EXT - 1u) / OMCID_ALARM_NEXT_PER_EXT);
		omci_rsp_put_be16(rsp, cmds);
	}
	return OMCI_MR_OK;
}

enum omci_result omcid_alarm_action_get_all_alarms_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
							const struct omci_msg *req, struct omci_rsp *rsp)
{
	static u8 out[OMCID_ALARM_NEXT_PER_EXT * OMCID_ALARM_REC_SIZE];
	u16 seq;
	u32 k;
	(void)mib; (void)me;
	if (!req || !rsp)
		return OMCI_MR_PROC_ERR;
	/*@ the command sequence number: baseline bytes 8..9, extended 10..11 (stock2 @0x41feb8 / @0x41fee4). INFERENCE
	 * (hardening): a request too short to carry it is answered like an expired snapshot; stock2 reads the bytes
	 * regardless of the length. */
	if (req->content_len < 2)
		return OMCI_MR_OK;              /* baseline: 32 zero bytes (the codec pads); extended: length 0 */
	seq = (u16)((u32)req->content[0] << 8 | req->content[1]);
	if (!req->extended) {
		/*@ one 32-byte record, or nothing written (the content stays zero) — stock2 @0x41feb6-0x41fede */
		k = omcid_alarm_snapshot_read(ctx, seq, 1, out, OMCID_ALARM_REC_SIZE);
		if (k)
			omci_rsp_put_bytes(rsp, out, OMCID_ALARM_REC_SIZE);
	} else {
		/*@ up to 61 records; content length = records * 32 (stock2 @0x41fee2-0x41ff12) */
		k = omcid_alarm_snapshot_read(ctx, seq, OMCID_ALARM_NEXT_PER_EXT, out, sizeof out);
		omci_rsp_put_bytes(rsp, out, k * OMCID_ALARM_REC_SIZE);
	}
	return OMCI_MR_OK;
}

/*@ ======================================================================== driver events (stock2 @0x4339e0 + @0x408890) */
/*@ UNI index u is on LAN port lport: stock2's uni count @0x4333a8 and uni2port @0x4333b0 — the driver's port map, ctx->portmap,
 * through its one reader omci_api_lport2port (W906, #658: until then this group kept a copy pushed at start and the PM group
 * another, never set) */
static bool uni_on(struct omci_ctx *ctx, u8 u, u8 lport)
{
	u8 port;
	return omci_api_lport2port(ctx, u, &port) == OMCI_API_SUCCESS && port == lport;
}

/*@ the PPTP-Ethernet-UNI MEs of LAN port lport: every UNI index whose LAN port matches (stock2 @0x433e3c-0x433f04, the
 * uni count @0x4333a8, uni2port @0x4333b0) -> the ME id the mapper holds for that UNI index (type 27 = our
 * OMCI_MAP_PPTPETHUNI, @0x434f40) */
typedef void (*uni_fn)(struct omci_ctx *ctx, struct me *me, const void *arg);
static void for_each_uni(struct omci_ctx *ctx, u8 lport, uni_fn fn, const void *arg)
{
	for (u8 u = 0; u < ctx->portmap.cnt_lport; u++) {
		u32 id = 0;
		struct me *me;
		if (!uni_on(ctx, u, lport))
			continue;
		if (omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &id, u) != OMCI_API_SUCCESS)
			continue;       /*@ stock2 @0x433e72: "Can't get lport #%d id on link state event" -> next UNI */
		me = mib_me_find(ctx->mib, 11, (u16)id);
		if (!me)
			continue;       /*@ stock2 event_cb @0x408a5a: mib_me_find failed -> skip */
		fn(ctx, me, arg);
	}
}

struct link_arg { u8 up, cfg; u16 quiet; };
static void link_apply(struct omci_ctx *ctx, struct me *me, const void *arg)
{
	const struct link_arg *l = arg;
	if (omcid_attr_write(ctx, me, 7, &l->cfg, 1, l->quiet) < 0)
		return;
	(void)omcid_alarm_set(ctx, me, 0, !l->up);
}

/* Configuration ind by the port's speed in Mbit/s (0: none of these) */
static u8 link_cfg(u32 speed, bool half)
{
	u8 c = speed == 10u ? 1u : speed == 100u ? 2u : speed == 1000u || speed == 2500u ? 3u : 0u;
	return c && half ? (u8)(c | 0x10u) : c;
}

static struct { bool wait; u64 due; u32 speed; bool half; } g_link[4];

void omcid_alarm_link_read(struct omci_ctx *ctx, u8 port, u32 status, u32 duplex)
{
	static const u16 mbit[] = { 0, 0, 10, 100, 1000, 2500 };
	if (status >= 2u)
		omcid_qos_port_speed(ctx, port, status);
	if (port >= ARRAY_LEN(g_link))
		return;
	g_link[port].speed = status < ARRAY_LEN(mbit) ? mbit[status] : 0;
	g_link[port].half = duplex == 2u;
	g_link[port].wait = g_link[port].speed != 0;      /* (down: the event of its coming up will say so) */
	g_link[port].due = 0;
}

static void link_live(struct omci_ctx *ctx, struct me *me, const void *arg)
{
	(void)ctx;
	if (omcid_persona_row_per_unit(11, me->instance, 7))
		*(bool *)(uintptr_t)arg = true;
}

static void link_tick(struct omci_ctx *ctx, u64 now_ms)
{
	if (!ctx || !ctx->mib)
		return;
	for (u8 p = 0; p < ARRAY_LEN(g_link); p++) {
		struct link_arg l = { 1, 0, 0x0200u };
		bool live = false;
		if (!g_link[p].wait)
			continue;
		mib_lock(ctx->mib);
		if (!g_link[p].due) {
			for_each_uni(ctx, p, link_live, &live);
			g_link[p].due = now_ms + (live ? 0u : OMCID_LINK_SETTLE_MS);
		}
		if (now_ms >= g_link[p].due) {
			g_link[p].wait = false;
			l.cfg = link_cfg(g_link[p].speed, g_link[p].half);
			for_each_uni(ctx, p, link_apply, &l);
		}
		mib_unlock(ctx->mib);
	}
}

static void init_apply(struct omci_ctx *ctx, struct me *me, const void *arg)
{
	/*@ stock2 event_cb type 9 @0x408b06-0x408ad2: Operational state (attr 6) <- 0 enabled when initialised, 1 disabled */
	u8 op = *(const u8 *)arg ? 0u : 1u;
	(void)omcid_attr_write(ctx, me, 6, &op, 1, 0);
}

/*@ ---- the PLOAM state change (driver event 3) — coverage wave S1, 2026-10-15 ------------------------------------------
 * DATA (mips16_dis, stock2 md5 5a40144b): the event thread's arm for driver event 3 (@0x433bea, jump table 0x433b08 slot 2)
 * posts internal event 2 with event[8] = payload word 0 (@0x433bf0-0x433c08, the driver's CURRENT state) and event[4] =
 * payload word 1 (@0x433c0c-0x433c24, the PREVIOUS state); the driver's payload is {current, previous, ms} (W762 §1.3,
 * oracle onu_gtc_ds_handle). event_cb @0x408890 case 2 (@0x4088fe-0x4089d6, 0x408b82):
 *   (1) current < 8 and bit current of 0x87 (O0 O1 O2 O7) -> msg_fifo_flush (named, not cited: stock2's own receive FIFO;
 *       ours has none — one loop handles each frame as it comes; FRAMEWORK, slice S3's row);
 *   (2) current == 7 (emergency stop) and previous != 0: a pending O7 timer (ctx+1568) removed (0x410544), then a 2000-ms
 *       one added (timeout_event_add 0x41045c, `li a2,2000` @0x40897a) with handler 0x406768 and record word 0 = 1 — the
 *       timeout thread (timeout_thread_main; ours keeps its own deadline on this group's tick) calls handler(ctx,
 *       &record), and 0x406768 = ploam_emergency_stop_state(ctx, word != 0);
 *       current == 7 with previous == 0 returns at once (@0x408932);
 *   (3) current == 2 and previous == 7 (leaving O7): ploam_emergency_stop_state(ctx, 0) (@0x408992);
 *   (4) then, previous == 5 and current != 5 (leaving O5): under the MIB lock, every ME 310 instance through
 *       mib_walk_by_class(ctx, 310, 0x406450) -> mcc_port_reset(ctx, me->instance) (0x406450: `lhu a1,4(a1)`).
 * ploam_emergency_stop_state @0x4066e4 (ctx, state): the omci_api's latched state (api+15185, 0x432110; set at api init
 * from GTC_CFG_GET — ours ctx->run.emerg_stop) equal -> 0; else "fw_setenv ploam_emergency_stop_state 1|0" through the
 * usock shell (0x4339a0; a failure -> -1, the latch unchanged), then the latch set (0x43211c). onu.sh read that variable
 * at the next boot (falcon_ploam_emergency_stop_state_get -> gtccs): a unit the OLT disabled stays disabled.
 * OMCID-FIX(o7 latch not in the env) (TASKS #632 (b), user 2026-10-27): ours writes the same value at the same moment into OUR
 * file (the equipment group's estop_set hook: omng_estop.h OMNG_ESTOP_PATH), which config_onu boot hands gtccs at the next
 * start — never the U-Boot env (U-Boot itself never reads the variable; a factory reset clears the file).
 * OMCID-FIX(o7 timer on leave): stock2 leaves the 2-s timer armed when the ONU leaves O7 before it fires, so the timer
 * then writes 1 AFTER the leave wrote 0 — an ONU the OLT re-enabled within 2 s boots in O7 next time. Ours drops the
 * pending timer when it leaves O7 (current 2, previous 7). */
static u64 g_o7_deadline;   /* stock2 ctx+1568 (the timeout id); 0 = none. Absolute ms on this group's tick clock */

static int emergency_stop_state(struct omci_ctx *ctx, u8 state)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	if (ctx->run.emerg_stop == state)
		return 0;                                           /*@ @0x4066fe: already that state */
	if (h && h->estop_set && h->estop_set(h->user, state) != 0)
		return -1;                                          /*@ "%s command failed, ret=%d" @0x406722 */
	ctx->run.emerg_stop = state;                                /* 0x43211c */
	return 0;
}

static void ploam_state_change(struct omci_ctx *ctx, u32 cur, u32 prev)
{
	if (cur == 7u) {
		if (prev == 0u)
			return;
		g_o7_deadline = g_now + 2000u;                      /* re-armed: the old one removed first (0x410544) */
	} else if (cur == 2u && prev == 7u) {
		g_o7_deadline = 0;                                  /*@ OMCID-FIX(o7 timer on leave) */
		(void)emergency_stop_state(ctx, 0);                 /* "PLOAM O7 leave handling failed" is only logged */
	}
	if (prev == 5u && cur != 5u && ctx->mib) {
		struct mib *mib = ctx->mib;
		mib_lock(mib);
		for (struct me *me = mib_me_next(mib, 310, NULL); me; me = mib_me_next(mib, 310, me))
			(void)omci_mcc_port_reset(ctx, me->instance);   /* 0x406450; "MSCD walk failed" only logged */
		mib_unlock(mib);
	}
}

static void ploam_o7_tick(struct omci_ctx *ctx, u64 now_ms)
{
	if (!g_o7_deadline || now_ms < g_o7_deadline || !ctx)
		return;
	g_o7_deadline = 0;
	(void)emergency_stop_state(ctx, 1);                         /* 0x406768 with record word 1 */
}

int omcid_alarm_onu_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len)
{
	if (!ctx || !ctx->mib)
		return -EINVAL;
	switch (id) {
	case OMCID_ONU_EV_ALARM: {
		/*@ stock2 @0x433b32-0x433b96: word 0 = 0 -> ANI-G alarm 3 (SD), 1 -> alarm 2 (SF), anything else -> "ONU ALARM
		 * #%u (0x%x)" printed and dropped; word 1 != 0 = active; class 263 instance 0x8001; -> omci_me_alarm_set */
		u32 kind;
		if (!data || len < 8)
			return 1;
		kind = get_be32(data);
		if (kind > 1)
			return 1;
		mib_lock(ctx->mib);
		(void)omcid_alarm_set_by_id(ctx, 263, OMCID_ANIG_INSTANCE, kind == 0 ? 3 : 2, get_be32(data + 4) != 0);
		mib_unlock(ctx->mib);
		return 1;
	}
	case OMCID_ONU_EV_LINK_STATE_CHANGE: {
		/*@ stock2 @0x433cbc-0x433f04 (payload = OUR struct onu_link_state {port, old, new, speed, duplex}):
		 * FIO_LAN_PORT_CFG_GET(port) first — a failure drops the event (@0x433d26); up = new != 0; when up, the
		 * Configuration ind = speed {1:1, 2:2, 4:3, 5:3, else 0} (@0x433d96 jump table; 2.5 G reported as GbE — a stock
		 * quirk kept) | 0x10 when duplex == 2 (HALF, @0x433ddc); down -> 0 */
		u8 cfgbuf[OMCID_LAN_PORT_CFG_SIZE];
		struct link_arg l;
		u32 port, speed;
		if (!data || len < 20)
			return 1;
		port = get_be32(data);
		memset(cfgbuf, 0, sizeof cfgbuf);
		{
			/*@ the request word: the port as a native u32 at buffer offset 0 (stock2 @0x433d14-0x433d16
			 * `zeb a0; sw a0,32(sp)`, a3 = sp+32, size 52 @0x433d10) */
			u32 w = (u32)(u8)port;
			memcpy(cfgbuf, &w, sizeof w);
		}
		/*@ the result is used only as a gate (the 52 bytes it returns are never read again — @0x433d26) */
		if (omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_GET, cfgbuf, sizeof cfgbuf) != 0)
			return 1;
		l.up = get_be32(data + 8) != 0;
		l.cfg = 0;
		l.quiet = 0;
		if (port < ARRAY_LEN(g_link))
			g_link[port].wait = false;
		if (l.up) {
			speed = get_be32(data + 12);
			switch (speed) {
			case 1: l.cfg = 1; break;
			case 2: l.cfg = 2; break;
			case 4: case 5: l.cfg = 3; break;
			default: l.cfg = 0; break;
			}
			if (get_be32(data + 16) == 2)
				l.cfg |= 0x10;
		}
		mib_lock(ctx->mib);
		if (l.up)
			omcid_qos_port_speed(ctx, (u8)port, get_be32(data + 12));
		for_each_uni(ctx, (u8)port, link_apply, &l);
		mib_unlock(ctx->mib);
		return 1;
	}
	case OMCID_ONU_EV_LAN_PORT_INIT: {
		/*@ stock2 @0x433f06-0x43400c: payload {port, flag}; initialised = flag != 0 */
		u8 init;
		if (!data || len < 8)
			return 1;
		init = get_be32(data + 4) != 0;
		mib_lock(ctx->mib);
		for_each_uni(ctx, (u8)get_be32(data), init_apply, &init);
		mib_unlock(ctx->mib);
		return 1;
	}
	case OMCID_ONU_EV_LAN_LOOP_DETECT: {
		/*@ stock2 @0x434030-0x4340fe: lport = payload word 0, low byte; for every UNI index (count @0x4333a8) whose LAN
		 * port (uni2port @0x4333b0) is lport, the ME id map 27 holds for it (@0x4340a8; a miss -> the next UNI) is
		 * posted as internal event 10 -> event_cb @0x408b54 -> ME 65528's handler @0x428318(ctx, 0, id) (omcid_me_loopdet.c) */
		u8 lport;
		if (!data || len < 4)
			return 1;
		lport = (u8)get_be32(data);
		for (u8 u = 0; u < ctx->portmap.cnt_lport; u++) {
			u32 uni_id = 0;
			if (!uni_on(ctx, u, lport) || omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &uni_id, u) != OMCI_API_SUCCESS)
				continue;
			(void)omcid_loopdet_event(ctx, 0, (u16)uni_id);
		}
		return 1;
	}
	case OMCID_ONU_EV_PLOAM_STATE:
		/*@ stock2 @0x433bea -> event_cb case 2 (ploam_state_change above): payload {current, previous, ms} */
		if (!data || len < 8)
			return 1;
		omcid_api_ev_session(get_be32(data), get_be32(data + 4));   /*@ TASKS #632 N1.0: session.state */
		ploam_state_change(ctx, get_be32(data), get_be32(data + 4));
		return 1;
	default:
		/* 4 (OMCI), 14 (15-min interval end) belong to other subsystems */
		return 0;
	}
}

int omcid_alarm_optic_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len)
{
	u32 code;
	bool active;
	u16 cls = 263, inst = OMCID_ANIG_INSTANCE;
	u8 alarm;
	if (!ctx || !ctx->mib)
		return -EINVAL;
	if (id != OMCID_OPTIC_EV_ALARM)
		return 0;                       /*@ stock2 @0x4341a6 `cmpi v0,4` -> any other element is ignored */
	if (!data || len < 8)
		return 1;
	code = get_be32(data);
	active = get_be32(data + 4) != 0;       /*@ stock2 @0x434218-0x434224 */
	/*@ stock2 @0x4341ac-0x434208 (jump table @0x4341c0 over code - 5 < 8). Codes: OUR driver's 7.5.1 alarm id space
	 * (drv_optic_common.h OPTIC_ALARM_*): 5 temp yellow, 6 temp red, 7 bias overload, 8/9 TX high/low, 10/11 RX high/low,
	 * 12 LOS */
	switch (code) {
	case 5: cls = 256; inst = OMCID_ONUG_INSTANCE; alarm = 8; break;   /* ONU-G temperature yellow */
	case 6: cls = 256; inst = OMCID_ONUG_INSTANCE; alarm = 9; break;   /* ONU-G temperature red */
	case 7: alarm = 6; break;    /* ANI-G laser bias current */
	case 8: alarm = 5; break;    /* ANI-G high transmit optical power */
	case 9: alarm = 4; break;    /* ANI-G low transmit optical power */
	case 10: alarm = 1; break;   /* ANI-G high received optical power */
	case 11: alarm = 0; break;   /* ANI-G low received optical power */
	default:
		/*@ 12 (LOS) jumps straight to the loop tail @0x43426e — no alarm; 1, 3, 13, 14 and the rest print "GOI ALARM #%u
		 * (0x%x)" @0x434232 and are dropped */
		return 1;
	}
	if ((code == 8 || code == 9) && omci_api_ani_g_tx_alarm_held(code, active))
		return 1;                       /* measured against limits that are not this laser's yet */
	mib_lock(ctx->mib);
	{
		/* the low-Rx bit's change, for its observer (omcid_rxlow_hook_set): the bit read before and after the set */
		struct me *me = cls == 263 && alarm == 0 && g_rxlow ? mib_me_find(ctx->mib, cls, inst) : NULL;
		bool was = false, now = false;
		if (me)
			(void)omcid_alarm_get(ctx, me, alarm, &was);
		(void)omcid_alarm_set_by_id(ctx, cls, inst, alarm, active);
		if (me)
			(void)omcid_alarm_get(ctx, me, alarm, &now);
		mib_unlock(ctx->mib);
		if (me && was != now)
			g_rxlow(ctx, now);
	}
	return 1;
}

/* ======================================================================== timers */
void omcid_alarm_tick(struct omci_ctx *ctx, u64 now_ms)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	g_now = now_ms;
	if (g_copy_deadline && now_ms >= g_copy_deadline) {
		/*@ stock2 alarm_copy_clean_timeout_handle @0x41fc1c: list_clear, timeout id = 0 */
		snapshot_clear();
	}
	omcid_loopdet_tick(ctx, now_ms);   /* ME 65528's send / recovery timers (omcid_me_loopdet.c) */
	link_tick(ctx, now_ms);            /* the LAN port's link after a MIB build */
	ploam_o7_tick(ctx, now_ms);        /* the PLOAM O7-entry timer (driver event 3) */
	omcid_powershed_tick(ctx, now_ms); /* ME 133's shedding / restore timers (omcid_powershed.c) */
	omcid_pots_tick(ctx, now_ms);      /* ME 53's Administrative state 2 -> 1 (omcid_me_pots.c) */
	if (!mib)
		return;
	for (u32 i = 0; i < mib_node_cap(mib); i++) {
		struct mib_node *n = mib_node_at(mib, i);
		struct alarm_rec *r = node_rec(n);
		struct me *me = &n->me;
		if (!r->arc_armed || now_ms < r->arc_deadline)
			continue;
		r->arc_armed = 0;
		r->arc_deadline = 0;
		arc_drop(r);
		if (!n->used || !(me->flags & OMCI_ME_F_ALARM))
			continue;   /*@ the ME is gone (stock2 @0x428f42: mib_me_find fails -> nothing) */
		mib_lock(mib);
		arc_expire(ctx, me);
		mib_unlock(mib);
	}
}

u64 omcid_alarm_next_deadline(void)
{
	u64 d = g_copy_deadline, ld = omcid_loopdet_next_deadline();
	for (u32 i = 0; i < omcid_pool_cap(&g_arc); i++) {
		const struct arc_ent *e = omcid_pool_at(&g_arc, i);
		if (e->used && (!d || e->due < d))
			d = e->due;
	}
	if (ld && (!d || ld < d))
		d = ld;
	if (g_o7_deadline && (!d || g_o7_deadline < d))
		d = g_o7_deadline;
	for (u32 p = 0; p < ARRAY_LEN(g_link); p++)
		if (g_link[p].wait && g_link[p].due && (!d || g_link[p].due < d))
			d = g_link[p].due;
	ld = omcid_powershed_next_deadline();
	if (ld && (!d || ld < d))
		d = ld;
	ld = omcid_pots_next_deadline();
	if (ld && (!d || ld < d))
		d = ld;
	return d;
}

/* ======================================================================== the group: no classes, a reset hook */
static void alarm_reset(struct omci_ctx *ctx)
{
	/* every per-ME record dies with its ME (the OMCI_ME_F_ALARM bit is gone with the memset, the record with its MIB node);
	 * drop the ARC timers */
	memset(g_arc_base, 0, sizeof g_arc_base);
	omcid_pool_release(&g_arc);
	g_ext = false;                      /*@ stock2 mib_reset @0x40c6f8: ctx+4420 = 10 (baseline) */
	if (!ctx) {
		/* MIB build = daemon start: everything empty */
		g_seq = 0;
		snapshot_clear();
		/*@ (the processing switch is NOT touched — stock2's ctx+1872 is 0 from omci_init's memset to omci_processing_enable,
		 * and no MIB create / reset writes it; TASKS #634: an in-process re-registration switches it off for its teardown and
		 * build, as during a start, and this hook re-enabled it in the middle of the build) */
		g_now = 0;
		memset(g_link, 0, sizeof g_link);
		g_o7_deadline = 0;
		omcid_powershed_reset();    /* ME 133's AC-power timers (the same) */
		/*@ (the UNI -> LAN-port map is NOT reset here: it is omci_api_init's — stock2 keeps the port map in its api ctx
		 * (api+15173, @0x432772), which no MIB create touches — and omci_api_init_seq sets it BEFORE every MIB build, so
		 * resetting it here threw the driver's port map away at every start; TASKS #634) */
	}
	/* MIB-Reset (ctx set): the alarm sequence number and the Get-all-alarms snapshot survive — stock2's mib_reset
	 * touches neither ctx+1216 nor the ctx+1312 list (4.5.0 omci_mib.c mib_reset has no alarm_seq_num / alarm_copy
	 * reference either; the snapshot is dropped by its own 60-s timer). */
}

static const struct omcid_group alarm_group = { "alarm", NULL, 0, NULL, 0, alarm_reset };
OMCID_GROUP(alarm_group);
