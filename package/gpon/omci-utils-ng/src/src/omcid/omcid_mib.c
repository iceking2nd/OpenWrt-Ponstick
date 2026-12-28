/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_mib.c — the managed-entity database (PURE tier): a class array -> a per-class sorted instance list, the
 * ONU-Data(2) MIB-data-sync counter, stock2's MIB reset / destroy / LCT ME, and the MIB-Upload snapshot.
 *
 * DATA (stock2 omcid md5 5a40144b, decoded 2026-10-13 — the framework agent of TASKS #375):
 *   mib_create 0x40c83c   registers all 100 class-table entries (sorted by class id, qsort @0x40ca7a), then
 *                         mib_reset(force=1) @0x40caa4; a failed reset fails omci_init (the daemon exits).
 *   mib_reset  0x40c6cc   rebuilds iff force || data-sync != 0 || the snapshot is empty (@0x40c72c-0x40c75c);
 *                         rebuild = mib_destroy, seq clear, cfg->mib_on_reset (the template, @0x40c776), the LCT ME when
 *                         -g was given (@0x40c782, failure only logged), mib_copy under the list lock (@0x40c7b6).
 *                         Returns mib_on_reset's result. ctx+1256 (in progress) set/cleared, never read; ctx+4420 = 10.
 *   mib_destroy 0x40c2f0  deletes every ME class by class in the me_def table order (0x44f670), then the omci_api
 *                         tail: mapper reset, FIO_GPE_FWD_TABLES_CLEANUP, ANI-exception-meter reset, UXC meter delete.
 *   mib_lct_create 0x40c63c  ME 83 at the ME 11 instance whose low byte is (UNI index + 1) of the UNI mapped to LAN
 *                         port (-g - 1); create flags 0x4000, no init data.
 *   mib_copy 0x40bc9c + mib_me_copy 0x40b998: see mib_copy_ex.
 *   seq inc/clear/get 0x40c3c8/0x40c444/0x40c4b8: the data sync is ONU data (2,0) data[0]; ++ wraps 255 -> 1.
 * INFERENCE (our shape): a static node pool (no heap — the tools' convention); the data sync lives in struct mib and is mirrored
 * into ONU data's data[0] for the snapshot (one source of truth: mib->mib_data_sync).
 */
#include "omcid.h"
#include "omcid_overlay.h"   /* the MIB upload is the OLT's view */ /*@ TASKS #672; W973 */
#include "omcid_cli.h"   /* omcid_dbg_mib_reset: the debug levels around a MIB reset */
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx): the one OMCC bit (ctx->omcc_mask) */
#include "omcid_table.h"   /* struct omci_tbl_class: a class's table attributes and its staged-data update */
#include "omcid_equip.h"   /* omcid_equip_volatile_read: the equipment classes' get handlers */
#include "omcid_uni.h"     /* omcid_uni_refresh_me: the UNI classes' get handlers */
#include "omcid_alarm.h"   /* omcid_notify_format_reset: the ONE notification-format latch (ctx+4420) */
#include "omcid_ubusapi.h" /*@ TASKS #632 N1.0: the generation pair (omcid_mib_built / omcid_mib_touch) and the ME origin */
#include "omcid_pool.h"     /* the nodes and upload entries past the static parts */ /*@ W874 */
#include "omcid_persona.h"
#include "omcid_sec.h"  /* a persona's classes register first */ /*@ TASKS #687 */
#include "omcid_profile.h"  /* the upload plan in force (the model layer, its evidence slot) */ /*@ W1440 part S2 */
#include "omcid_present.h"  /*@ W1440 S3: the presentation table, built with the MIB */
#include "omcid_olt.h"      /* the modes fixed at each build */ /*@ W1344 */
#include "omcid_library.h"  /* the loader's bounds the class table holds */ /*@ W1334 part M33 */
#include "omcid_oltreq.h"   /* omcid_oltreq_log: a class the table could not hold is said */
#include "base/base.h"
#include <stddef.h>
#include <string.h>
#include <stdlib.h>   /*@ realloc: the plan snapshot's tags (W1440 S4c) */
#include <sys/socket.h>

/*@ ---- the node pool -------------------------------------------------------------------------------------- *
 * W874 (port_scoping/a4_specs/W874_omcid_bounds.md §3.1): stock2's mib_me_create mallocs every ME (64 B @0x40bf00 + its data
 * @0x40bf86; a failure -> -4, the create worker's 6) with NO count limit (DATA: no compare of an ME count in 0x40be20-0x40c0c0).
 * Ours: the static pool[] of struct mib (OMCID_MIB_POOL nodes — every MIB that fitted before fits in the same memory and its
 * template build is never refused), then nodes in omcid_pool.h chunks that never move (struct me pointers are held everywhere),
 * each admitted under the memory floor; a refused one = stock2's failed malloc. The same for the MIB-upload snapshot past its
 * static OMCID_MIB_COPY_MAX entries (stock2: a list entry malloc'd per entry, @0x40ba60), in a mapping (entries are read by
 * index, never by pointer across a call).
 * OMCID-FIX(mib nodes under the memory floor): where stock2's malloc grows until it fails, ours stops a growth that would take
 * the unit under OMNG_MEM_FLOOR_KB.
 * The growth bookkeeping lives HERE, keyed by the MIB's address, not in struct mib: mib_init_ex memsets the struct (a stack
 * MIB in a test is garbage before it), so a pointer kept inside it could not be trusted to give the chunks back. */
#define MIBX_N 8u   /* MIBs with grown parts at the same time (the daemon has one; the tests a few) — a 9th is refused (-4) */
static struct mibx {
	const struct mib *m;
	struct omcid_pool nodes;     /* node OMCID_MIB_POOL + i = element i */
	struct omcid_rows copies;    /* upload entry OMCID_MIB_COPY_MAX + i = element i */
} g_mibx[MIBX_N];

static struct mibx *mibx(const struct mib *m, bool make)
{
	struct mibx *fr = NULL;
	for (u32 i = 0; i < MIBX_N; i++) {
		if (g_mibx[i].m == m)
			return &g_mibx[i];
		if (!g_mibx[i].m && !fr)
			fr = &g_mibx[i];
	}
	if (!make || !fr)
		return NULL;
	memset(fr, 0, sizeof *fr);
	fr->m = m;
	fr->nodes = (struct omcid_pool)OMCID_POOL_CHUNKS(struct mib_node, used, "MIB: an ME");
	return fr;
}

/* the registry entry dropped once it holds nothing */
static void mibx_tidy(struct mibx *x)
{
	if (x && !omcid_pool_chunks(&x->nodes) && !x->copies.bytes)
		memset(x, 0, sizeof *x);
}

/* every grown part of m given back (the build's memset, mib_free) */
static void mibx_release(const struct mib *m)
{
	struct mibx *x = mibx(m, false);
	if (!x)
		return;
	omcid_pool_release(&x->nodes);
	omcid_rows_free(&x->copies);
	memset(x, 0, sizeof *x);
}

static struct mib_node *nd(const struct mib *m, int n)
{
	const struct mibx *x;
	if ((u32)n < OMCID_MIB_POOL)
		return (struct mib_node *)&m->pool[n];
	x = mibx(m, false);
	return x ? omcid_pool_at(&x->nodes, (u32)n - OMCID_MIB_POOL) : NULL;
}

u32 mib_node_cap(const struct mib *m)
{
	const struct mibx *x = mibx(m, false);
	return OMCID_MIB_POOL + (x ? omcid_pool_cap(&x->nodes) : 0u);
}

struct mib_node *mib_node_at(struct mib *m, u32 n)
{
	return n < mib_node_cap(m) ? nd(m, (int)n) : NULL;
}

int mib_me_node(const struct mib *m, const struct me *me)
{
	const u8 *p = (const u8 *)me, *b = (const u8 *)m->pool;
	const struct mibx *x;
	int i;
	if (!me)
		return -1;
	if (p >= b && p < b + sizeof m->pool) {
		size_t off = (size_t)(p - b);
		i = off % sizeof m->pool[0] == offsetof(struct mib_node, me) ? (int)(off / sizeof m->pool[0]) : -1;
		return i >= 0 && m->pool[i].used ? i : -1;
	}
	x = mibx(m, false);
	if (!x)
		return -1;
	i = omcid_pool_index(&x->nodes, p - offsetof(struct mib_node, me));
	return i >= 0 && nd(m, (int)OMCID_MIB_POOL + i)->used ? (int)OMCID_MIB_POOL + i : -1;
}

u32 mib_nodes_grown(const struct mib *m)
{
	const struct mibx *x = mibx(m, false);
	return x ? omcid_pool_cap(&x->nodes) : 0u;
}

void mib_free(struct mib *m)
{
	mibx_release(m);
}

/*@ the lowest free node, as a scan from 0 finds it: m->pool_free_lo holds "every static node below it is used" (0 after the
 * build's memset; pool_free lowers it, a take raises it), so the scan starts there (W1218, W1215 P6 — a MIB build was n²/2
 * node visits). A taken node is "allocated, not linked" (MIB_NODE_UNLINKED) until me_link gives it its place. */
static int pool_alloc(struct mib *m)
{
	struct mibx *x;
	struct mib_node *e;
	u32 i;
	for (i = m->pool_free_lo; i < OMCID_MIB_POOL; i++)
		if (!m->pool[i].used) {
			m->pool[i].used = true;
			m->pool[i].next = MIB_NODE_UNLINKED;
			m->pool_free_lo = i + 1u;
			return (int)i;
		}
	m->pool_free_lo = OMCID_MIB_POOL;
	x = mibx(m, true);
	if (!x || !(e = omcid_pool_take(&x->nodes, &i))) {   /*@ OMCID-FIX(mib nodes under the memory floor) */
		mibx_tidy(x);
		return -1;
	}
	e->used = true;
	e->next = MIB_NODE_UNLINKED;
	return (int)(OMCID_MIB_POOL + i);
}

/* a node given back. Its chunk is NOT unmapped here: a caller may still read the struct me it just deleted (harmless in a
 * static pool, a fault in an unmapped page) — trailing chunks with no ME are given back when the MIB is destroyed
 * (mib_destroy_ex, i.e. at every MIB reset and rebuild) and by mib_free / the next build. */
static void pool_free(struct mib *m, int n)
{
	nd(m, n)->used = false;
	if ((u32)n < m->pool_free_lo)
		m->pool_free_lo = (u32)n;
}

/* the grown node chunks no ME uses given back (after a destroy) */
static void pool_trim(struct mib *m)
{
	struct mibx *x = mibx(m, false);
	if (!x)
		return;
	omcid_pool_trim(&x->nodes);
	mibx_tidy(x);
}

/*@ classes[] is sorted by class id with no duplicate (mib_register_class, its only writer, inserts in order and keeps the first
 * registration): a binary search, as omcid_model_find (W1218, W1215 P2) */
static struct mib_class *class_slot(struct mib *m, u16 class_id)
{
	u32 lo = 0, hi = m->nclass;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2u;
		u16 c = m->classes[mid].class_id;
		if (c == class_id)
			return &m->classes[mid];
		if (c < class_id)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return NULL;
}

const struct me_class *mib_class_lookup(struct mib *m, u16 class_id)
{
	struct mib_class *c = class_slot(m, class_id);
	return c ? c->cls : NULL;
}

const struct omcid_model_class *omcid_model_of(const struct me_class *cls)
{
	const struct omcid_lib_class *lib = cls && cls->attrs ? omcid_persona_lib_of(cls) : NULL;
	/* a persona's class of its own has no model row; a DERIVED class is omcid's class with the OEM's attributes
	 * appended: omcid's model stays its model (what its handlers drive) */ /*@ W1342 */
	if (!cls || (lib && !lib->added))   /* persona-mutant:derived_model */
		return NULL;
	return omcid_model_find(cls->class_id);
}

bool mib_class_repoint(struct mib *m, u16 class_id, const struct me_class *cls)
{
	struct mib_class *c = class_slot(m, class_id);
	if (!c || !cls || cls->class_id != class_id)
		return false;
	c->cls = cls;
	return true;
}

/* ---- data sync (DATA: seq inc 0x40c3c8 — 255 -> 1, 0 -> 1; clear 0x40c444) ------------------------------------ */
u8 mib_data_sync_get(const struct mib *m) { return m->mib_data_sync; }

void mib_data_sync_set(struct mib *m, u8 v)
{
	struct me *od;
	m->mib_data_sync = v;
	od = mib_me_find(m, 2, 0);
	if (od)
		od->data[0] = v;   /* ONU data attr 1 = the counter (the snapshot and a Get read the same byte) */
}

void mib_data_sync_bump(struct mib *m)
{
	mib_data_sync_set(m, m->mib_data_sync == 255u ? 1u : (u8)(m->mib_data_sync + 1u));  /* wrap 1..255, skip 0 */
}

#define SYNC_IDLE_MS 6000u

static u64 sync_now(const struct omci_ctx *ctx) { return ctx && ctx->run.now_ms ? ctx->run.now_ms() : 0; }

static bool sync_waits(const struct omci_ctx *ctx, const struct mib *m)
{
	return m->sync_write_ms && omcid_persona_quirk(OMCID_PQ_SYNC_WHEN_IDLE) && sync_now(ctx) - m->sync_write_ms < SYNC_IDLE_MS;
}

u8 mib_data_sync_shown(const struct omci_ctx *ctx, const struct mib *m)
{
	return sync_waits(ctx, m) ? m->sync_shown : m->mib_data_sync;
}

void mib_data_sync_write(const struct omci_ctx *ctx, struct mib *m, u8 action)
{
	if (action != OMCI_ACT_CREATE && action != OMCI_ACT_DELETE && action != OMCI_ACT_SET)
		return;
	if (!sync_waits(ctx, m))
		m->sync_shown = m->mib_data_sync;
	m->sync_write_ms = sync_now(ctx);
}

void mib_data_sync_at_once(struct mib *m)
{
	mib_data_sync_bump(m);
	m->sync_shown = m->sync_shown == 255u ? 1u : (u8)(m->sync_shown + 1u);
}

/* ---- the lock: a depth counter that checks lock and unlock pair up; it does not keep two threads apart ---- */
void mib_lock(struct mib *m)   { m->lock.depth++; }
void mib_unlock(struct mib *m) { if (m->lock.depth > 0) m->lock.depth--; }

/* ---- find / create / delete ------------------------------------------------------------------------------- */
struct me *mib_me_find(struct mib *m, u16 class_id, u16 instance)
{
	struct mib_class *c = class_slot(m, class_id);
	if (!c)
		return NULL;
	for (int n = c->head; n >= 0; n = nd(m, n)->next) {
		if (nd(m, n)->me.instance == instance)
			return &nd(m, n)->me;
		if (nd(m, n)->me.instance > instance)
			break;   /* sorted: past it */
	}
	return NULL;
}

/*@ a zeroed ME in a pool node, NOT yet in its class list (-1 + why: INSTANCE_EXISTS / DEVICE_BUSY when the pool is full).
 * stock2's mib_me_create links the ME only after its init succeeded (DATA @0x40c02e-0x40c050: me+28 = 1, then the sorted
 * insert into the class list): during its own init an ME is invisible to every find and walk — which is why, e.g., a
 * circuit pack's init that re-runs the PPTP update does not see that circuit pack (the startup stream's GTC serial-number
 * reads count on it). */
static int me_alloc_node(struct mib *m, struct mib_class *c, u16 instance, enum omci_result *why)
{
	int node, cur;
	struct me *me;
	for (cur = c->head; cur >= 0; cur = nd(m, cur)->next) {
		if (nd(m, cur)->me.instance == instance) {
			if (why) *why = OMCI_MR_INSTANCE_EXISTS;
			return -1;
		}
		if (nd(m, cur)->me.instance > instance)
			break;
	}
	node = pool_alloc(m);
	if (node < 0) {
		if (why) *why = OMCI_MR_DEVICE_BUSY;   /* out of instance storage */
		return -1;
	}
	me = &nd(m, node)->me;
	memset(me, 0, sizeof *me);
	me->class_id = c->class_id;
	me->instance = instance;
	me->cls = c->cls;
	me->origin = m->origin;   /*@ TASKS #632 N1.0: who made it (the MIB's origin of the moment) */
	if (why) *why = OMCI_MR_OK;
	return node;
}

/* the sorted insert of an allocated node into its class list */
static void me_link(struct mib *m, struct mib_class *c, int node)
{
	int prev = -1, cur;
	u16 instance = nd(m, node)->me.instance;
	for (cur = c->head; cur >= 0; prev = cur, cur = nd(m, cur)->next)
		if (nd(m, cur)->me.instance > instance)
			break;
	if (prev < 0) {
		nd(m, node)->next = c->head;
		c->head = node;
	} else {
		nd(m, node)->next = nd(m, prev)->next;
		nd(m, prev)->next = node;
	}
	m->me_count++;
}

/* allocate + link a zeroed ME (no init hook). why: OK / UNKNOWN_ME / INSTANCE_EXISTS / DEVICE_BUSY (pool full). */
static struct me *me_alloc(struct mib *m, struct mib_class *c, u16 instance, enum omci_result *why)
{
	int node = me_alloc_node(m, c, instance, why);
	if (node < 0)
		return NULL;
	me_link(m, c, node);
	return &nd(m, node)->me;
}

/* unlink + free without the shutdown hook */
static void me_free(struct mib *m, struct mib_class *c, int prev, int cur)
{
	if (prev < 0)
		c->head = nd(m, cur)->next;
	else
		nd(m, prev)->next = nd(m, cur)->next;
	pool_free(m, cur);
	m->me_count--;
}

struct me *mib_me_create(struct mib *m, u16 class_id, u16 instance, enum omci_result *why)
{
	struct mib_class *c = class_slot(m, class_id);
	struct me *me;
	if (!c) {
		if (why) *why = OMCI_MR_UNKNOWN_ME;
		return NULL;
	}
	me = me_alloc(m, c, instance, why);
	if (me && c->cls && c->cls->init)
		c->cls->init(m, me);
	return me;
}

enum omci_result mib_me_delete(struct mib *m, u16 class_id, u16 instance)
{
	return mib_me_delete_ex(m->ctx, m, class_id, instance);
}

/* the same with an explicit context for the shutdown hooks (a MIB built ctx-less by mib_init, a group's teardown) */
enum omci_result mib_me_delete_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance)
{
	struct mib_class *c = class_slot(m, class_id);
	int prev = -1, cur;
	if (!c)
		return OMCI_MR_UNKNOWN_ME;
	for (cur = c->head; cur >= 0; prev = cur, cur = nd(m, cur)->next) {
		if (nd(m, cur)->me.instance == instance) {
			struct me *me = &nd(m, cur)->me;
			/* stock2 mib_me_delete 0x40c1fc: a class WITHOUT a shutdown handler (record +0x604 == 0) skips both arms;
			 * else an ACTIVE ME runs the handler (its error only logged), an INACTIVE ('*') one omci_hook "shutdown"
			 * ("skip shutdown handler"). The context is the one the MIB was built with (NULL for mib_init: no hook). */
			if (!ctx)
				ctx = m->ctx;
			if (!(me->flags & OMCI_ME_F_INACTIVE)) {
				omcid_me_shutdown(ctx, m, me);
			} else {
				const struct omcid_model_class *mc = omcid_model_of(me->cls);
				bool has = mc ? mc->stock_shutdown != 0
					      : (me->cls && (me->cls->shutdown || me->cls->shutdown_ex));
				if (has && ctx && ctx->run.hook)
					ctx->run.hook(ctx, "shutdown", class_id, instance);
			}
			me_free(m, c, prev, cur);
			omcid_accept_rows_gone(class_id, instance);   /* the rows the store kept of it go with it */ /*@ W1334 part M33 (D4) */
			/*@ W1334 §5.3 THE MECHANISM "`parent`" (part M3a): a companion the model's rows make beside this parent goes
			 * with it, unless another parent of its row still gives it (omcid_persona.c THE COMPANIONS A ROW MAKES) */
			omcid_persona_companions_gone(ctx, m, class_id, instance);   /* persona-mutant:inst_companion_kept */
			return OMCI_MR_OK;
		}
		if (nd(m, cur)->me.instance > instance)
			break;
	}
	return OMCI_MR_UNKNOWN_ME_INST;
}

/* drop an instance WITHOUT its shutdown hook or omci_hook: a Create the class refused BEFORE stock2 would have made the ME.
 * stock2's create worker validates the parsed data first (0x429c9e-0x429caa) and calls mib_me_create (0x40be20) only on
 * success, so a refused Create never reaches a shutdown handler; ours creates the instance in the dispatcher first. An
 * init / update failure INSIDE mib_me_create runs the shutdown (0x40c0a6): that is mib_me_delete. */
enum omci_result mib_me_discard(struct mib *m, u16 class_id, u16 instance)
{
	struct mib_class *c = class_slot(m, class_id);
	int prev = -1, cur;
	if (!c)
		return OMCI_MR_UNKNOWN_ME;
	for (cur = c->head; cur >= 0; prev = cur, cur = nd(m, cur)->next) {
		if (nd(m, cur)->me.instance == instance) {
			me_free(m, c, prev, cur);
			return OMCI_MR_OK;
		}
		if (nd(m, cur)->me.instance > instance)
			break;
	}
	return OMCI_MR_UNKNOWN_ME_INST;
}

/*@ the first instance of the class above prev's (prev NULL: the first one). W1218 (W1215 P3): when prev is a live node LINKED in
 * this class's list, that is its successor — one step instead of a walk from the head (a class walk was n²/2 node visits).
 * Anything else keeps the walk from the head, the answer it always gave: prev deleted inside the caller's loop (its node free,
 * or taken again by a create not yet linked — MIB_NODE_UNLINKED), a node of another class, or a struct me outside this MIB.
 * A live linked node of the class has, in the sorted list, exactly the instances above its own after it. */
struct me *mib_me_next(struct mib *m, u16 class_id, const struct me *prev)
{
	struct mib_class *c = class_slot(m, class_id);
	int at;
	if (!c)
		return NULL;
	at = mib_me_node(m, prev);
	if (at >= 0 && nd(m, at)->me.class_id == class_id && nd(m, at)->next != MIB_NODE_UNLINKED) {
		int n = nd(m, at)->next;
		return n >= 0 ? &nd(m, n)->me : NULL;
	}
	for (int n = c->head; n >= 0; n = nd(m, n)->next)
		if (!prev || nd(m, n)->me.instance > prev->instance)
			return &nd(m, n)->me;   /* the list is sorted by instance: the first one past prev */
	return NULL;
}

/* ---- the hook dispatchers (orchestrator item 3): the _ex form when the class has one ------------------------- */
/*@ stock2 me_update(ctx, me, data, mask) + the commit (me_data_write @0x40afd8; the Set core @0x429ff2-0x42a03e): the
 * hook sees the STAGED data with me->data still the old image, and the memcpy follows its success only. update_ex and
 * the table framework's tbl->update have that shape; the old update(ctx, mib, me) reads me->data, so for it the commit
 * comes first. new_data NULL = me->data is already current (nothing to commit). */
static enum omci_result me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask);

/*@ TASKS #632 N1.0: bump site B5 (omcid_ubusapi.h) — a successful update may have stored, whoever ran it (inside a frame or
 * a write core it is one more bump of an operation already counted; the ifup listener and power shedding have no other) */
enum omci_result omcid_me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask)
{
	u16 held = me->held;
	enum omci_result r;
	if (new_data)
		me->held &= (u16)~attr_mask;
	r = me_update(ctx, mib, me, new_data, attr_mask);
	if (r != OMCI_MR_OK)
		me->held = held;
	if (r == OMCI_MR_OK && mib)
		omcid_mib_touch(mib, OMCID_CHG_NONE, me->class_id, me->instance, attr_mask);
	return r;
}

static enum omci_result me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask)
{
	const struct me_class *cls = me->cls;
	const u8 *d = new_data ? new_data : me->data;
	const struct omcid_lib_class *lib;
	u16 ds;
	enum omci_result r;
	if (!cls)
		return OMCI_MR_OK;
	ds = cls->data_size < OMCID_ME_DATA_MAX ? cls->data_size : (u16)OMCID_ME_DATA_MAX;
	/* a DERIVED class's appended attributes (the OEM's, omcid's class lacks them) are stored, never driven: the class's
	 * update never sees their bits, and a write of nothing else is stored without it */ /*@ W1342 */
	lib = cls->attrs ? omcid_persona_lib_of(cls) : NULL;
	if (lib && (attr_mask & lib->added)) {
		attr_mask &= (u16)~lib->added;
		if (!attr_mask) {
			if (new_data && new_data != me->data)
				memcpy(me->data, new_data, ds);
			return OMCI_MR_OK;
		}
	}
	if (cls->update_ex || (cls->tbl && cls->tbl->update)) {
		if (cls->update_ex)
			r = cls->update_ex(ctx, mib, me, d, attr_mask);
		else
			r = cls->tbl->update(ctx, mib, me, d, attr_mask) ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
		if (r == OMCI_MR_OK && new_data && new_data != me->data)
			memcpy(me->data, new_data, ds);
		return r;
	}
	if (new_data && new_data != me->data) {
		/*@ the old update reads me->data, so the image goes in first — and comes back out when the update fails:
		 * stock2's me_data_write stores the image only AFTER a successful update (DATA: the update's error returns
		 * @0x40b0ec before the memcpy @0x40b10c), so a refused Set / meads leaves the ME as it was (2026-10-14: the
		 * command pipe's `meads 47 1 1 00 05` (bridge 5 missing) stored the bad pointer and broke every later write) */
		u8 old[OMCID_ME_DATA_MAX];   /* on the stack: an update may itself update another ME */
		memcpy(old, me->data, ds);
		memcpy(me->data, new_data, ds);
		r = cls->update ? cls->update(ctx, mib, me) : OMCI_MR_OK;
		if (r != OMCI_MR_OK)
			memcpy(me->data, old, ds);
		return r;
	}
	return cls->update ? cls->update(ctx, mib, me) : OMCI_MR_OK;
}

enum omci_result omcid_me_validate(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
				   u16 *exec_mask)
{
	const struct me_class *cls = me->cls;
	if (!cls)
		return OMCI_MR_OK;
	if (cls->validate_ex)
		return cls->validate_ex(ctx, mib, me, data, exec_mask);
	return omcid_class_validate(cls) ? omcid_class_validate(cls)(mib, me, data, exec_mask) : OMCI_MR_OK;
}

void omcid_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const struct me_class *cls = me->cls;
	if (!cls)
		return;
	if (cls->shutdown_ex)
		cls->shutdown_ex(ctx, mib, me);
	else if (cls->shutdown)
		cls->shutdown(mib, me);
}

/* stock2 me_refresh 0x40b6a0 = me_attr_refresh(ctx, me, every valid attribute) 0x40b620 (DATA): an ACTIVE ME re-runs its
 * update on its OWN data; an inactive one calls omci_hook("update") and answers 0. What a lock/unlock walk does to the UNIs. */
enum omci_result omcid_me_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (me->flags & OMCI_ME_F_INACTIVE) {
		if (ctx && ctx->run.hook)
			ctx->run.hook(ctx, "update", me->class_id, me->instance);
		return OMCI_MR_OK;
	}
	return omcid_me_update(ctx, mib, me, NULL, omcid_me_drive_mask(mib, me->cls));
}

u16 omcid_me_hold(const struct mib *mib, struct me *me, u16 shuts)
{
	if (mib && mib->reset_in_progress && !(me->flags & OMCI_ME_F_INITIALIZED))
		me->held = shuts;   /* the build's own creation (one from the command line is somebody's word: driven) */
	return me->held;
}

static const struct me_attr *cls_attr(const struct me_class *cls, u8 n);

/* stock2 me_attr_get 0x40ad70 -> me_attr_read_with_interval 0x40acc0 (DATA): me_data_read 0x40ab28 of the WHOLE ME — every
 * attribute's get handler runs (the equipment group's getters, the UNI group's refresh, a class's data_read) — then the one
 * attribute is copied out. Returns 0, -1 (no such attribute / size mismatch: stock2 asserts attr_size == buff_size). */
int omcid_me_attr_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 size)
{
	const struct me_class *cls = me->cls;
	u8 data[OMCID_ME_DATA_MAX];
	if (!cls)
		return -1;
	for (u8 i = 0; i < cls->nattr; i++) {
		const struct me_attr *at = &cls->attrs[i];
		if (at->number != attr)
			continue;
		if (at->size != size)
			return -1;
		omcid_me_data_read(ctx, mib, me, data);
		memcpy(out, data + at->offset, size);
		return 0;
	}
	return -1;
}

/*@ stock2 me_data_read 0x40ab28 (DATA): the WHOLE ME into data (OMCID_ME_DATA_MAX bytes) through every getter — the UNI
 * group's refresh, the equipment group's volatile reads, a class's data_read. omcid_me_attr_get is this + one attribute;
 * the command pipe's meg / mda / meads read the whole image the same way (2026-10-14: extracted, no behaviour change).
 * THE ACCESSOR (W1334 part M6, §5.3 THE BINDING "A companion"): one of the TWO places a class's getters run from (the other is
 * the upload's me_copy, below) — after them the model's bytes of a module-made companion a row in force gives are laid over
 * what the module's code computed (omcid_persona.c THE MODULE'S OWN COMPANIONS, omcid_persona_companion_present), so a getter
 * added to such a class later is covered with no line of its own. Returns the class getter's error (stock2 me_data_read's;
 * the upload does not test it, a Get fails that attribute: omcid_me_getters_get) */
int omcid_me_data_read(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 *data)
{
	const struct me_class *cls = me->cls;
	int rc = 0;
	if (ctx)
		omcid_uni_refresh_me(ctx, mib, me);
	memcpy(data, me->data, OMCID_ME_DATA_MAX);
	if (!cls)
		return 0;
	(void)omcid_equip_volatile_read(ctx, me, data, 0xFFFFu, false);
	if (cls->data_read)
		rc = cls->data_read(ctx, mib, me, data);
	omcid_persona_companion_present(mib, me, data);   /* persona-mutant:inst_module_accessor */
	return rc;
}

/*@ stock2 get_handle_helper 0x429aec (DATA): for every requested attribute, in number order, while the reply has room (`sltu`
 * @0x429b50: the first attribute whose size would pass the value budget ends the loop; an attribute the class lacks is size
 * 0 and still read — omcid_get_read_count) ONE me_attr_read_with_interval 0x40acc0 = a whole-ME read through every getter
 * (THE ACCESSOR, above), into a copy (stock2 never stores a getter's value); a read that fails fails ITS attribute (@0x429b6a-
 * 0x429b74: the execution mask, no value, the offset not advanced) — the answer by the generic core (omci_generic_get_failed).
 * Until W1334 part M6 this loop was ME 46's own (omcid_me_bridge.c mbcd_get, #375 2026-10-14: the bridge-port walks a Get
 * costs) and ran its getter beside the accessor */
enum omci_result omcid_me_getters_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp)
{
	struct me tmp;
	u16 mask, failed = 0;
	u32 used = 0, max;
	if (req->content_len < 2 || !me->cls)
		return omci_generic_get(ctx, mib, me, req, rsp);
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	tmp = *me;
	for (u8 a = 1; a <= 16; a++) {
		const struct me_attr *at = cls_attr(me->cls, a);
		if (!(mask & (u16)(0x8000u >> (a - 1))))
			continue;
		if (at && used + at->size > max)   /* an attribute the class lacks: size 0, still read (omcid_get_read_count) */
			break;
		if (omcid_me_data_read(ctx, mib, me, tmp.data) != 0)
			failed |= (u16)(0x8000u >> (a - 1));
		else
			used += at ? at->size : 0u;
	}
	return omci_generic_get_failed(ctx, mib, &tmp, req, rsp, failed);
}

/*@ stock2 get_handle_helper 0x429aec (DATA): for every requested attribute, in number order, while the reply still has room
 * (`sltu` @0x429b50: the first attribute whose size would pass the value budget ends the loop) one
 * me_attr_read_with_interval 0x40acc0 = a me_data_read 0x40ab28 of the WHOLE ME — so a Get of N attributes runs every
 * getter of the ME N times (a Get of ONU-G attrs 1+2 reads the GTC serial number twice: omcid_exec_diff --hand, k1). The
 * number of whole-ME reads a Get of `mask` costs. An attribute the class lacks costs one too: its descriptor is all zero,
 * size 0, so it always fits and the read runs (DATA, 2026-10-15: the live end state's Get 341 attr 7 — stock2's class has
 * 6 — one GTC + GEM counter pair, answer 1; the earlier INFERENCE "skipped" was wrong. Ours has attribute 7 since TASKS #629). */
u32 omcid_get_read_count(const struct me *me, u16 mask, bool extended)
{
	u32 n = 0, used = 0;
	if (!me || !me->cls)
		return 0;
	for (u8 a = 1; a <= 16; a++) {
		const struct me_attr *at = NULL;
		if (!(mask & (0x8000u >> (a - 1))))
			continue;
		for (u8 i = 0; i < me->cls->nattr; i++)
			if (me->cls->attrs[i].number == a)
				at = &me->cls->attrs[i];
		if (at && !extended && used + at->size > OMCI_BASELINE_GET_VALUES_MAX)
			break;
		used += at ? at->size : 0u;
		n++;
	}
	return n;
}

/*@ THE attribute-validity rule (W1135, TASKS #726 A1): is attribute n of class class_id valid at the session's OMCC version?
 * ONE function for every path that decides it — the OLT's Get / Set / Get-next (omcid_me_valid_mask below: the Get
 * pre-check, omci_tbl_get_attr, the Set front) AND the owner's read-out (omcid_cli.c attr_info: meg / mda / meadg / meads,
 * the ubus API's me.get and mib.dump, the agent). Until W1135 the read-out tested the model's OMCC mask alone, so an
 * attribute an OMCID-FIX below opens for the OLT answered -14 "not_valid" there (sudo r677: `get me:310.257.6` -14 on the
 * rows his OLT had set). An attribute the model does not carry is valid (stock2's record has no mask for it).
 * Stock2's own rule is the OMCC mask (mib_create @0x40c91e); the exceptions are ours: */
static bool drive_valid_in(const struct omci_ctx *ctx, const struct omcid_model_class *mc, u16 class_id, u8 n);
/* the stock ONT's own facts come first — an attribute its class LACKS (class fact `absent`, or left out of its
 * restatement) is undefined for the OLT and the owner's read-out, one its class HAS (`present`, the restatement's set) is
 * defined at every OMCC version; any other attribute keeps the rule below. lc = the class fact in force (NULL = none) */ /*@ W1297 */
static bool attr_valid_in(const struct omci_ctx *ctx, const struct omcid_model_class *mc, const struct omcid_lib_class *lc,
			  u16 class_id, u8 n)
{
	if (lc && (lc->absent & omci_attr_bit(n)))
		return false;
	if (lc && (lc->present & omci_attr_bit(n)))
		return true;
	return drive_valid_in(ctx, mc, class_id, n);
}

/* the module's own rule (stock2's OMCC mask + the OMCID-FIX exceptions below), what an ME's init and refresh DRIVE whatever the
 * stock ONT presents (omcid_me_drive_mask) */
static bool drive_valid_in(const struct omci_ctx *ctx, const struct omcid_model_class *mc, u16 class_id, u8 n)
{
	const struct omcid_model_attr *ma = omcid_model_attr(mc, n);
	if (!ma || (ma->omcc_mask & omcid_omcc_mask(ctx)))
		return true;
	/*@ ONU-G attributes 10-12 valid at every OMCC version — OMCID-FIX(onu-g logical at any omcc), omcid_me_equip.c (Get /
	 * Set and the read-out; the MIB upload's own OMCC test, me_copy below, is stock2's) */
	if (class_id == 256 && n >= 10 && n <= 12 && omcid_onu_g_logical_any_omcc())
		return true;
	/*@ OMCID-FIX(me310 a6 at any omcc) — ME 310 attribute 6 (Multicast service package table) valid at every OMCC version:
	 * stock2's record gives it OMCC mask 0x300 (0xA1 / 0xA2 only), so at the default -o 160 a Get answered 1 and a Set 9. G.988
	 * 9.3.28 makes it a plain R/W table, and the Nokia (ALCL) OLTs run it at 0xA0: they Get it, and when the Get succeeds they
	 * move the subscriber's profile into its rows (attribute 2 set to null) and Set them. Get and Set must agree: W975 opened the
	 * Get alone and sudo's r674 OLT then nulled attribute 2 and had its three row Sets refused — no profile, no IPTV (W1060).
	 * The rows are stock2's own msp_tbl_entry_set (omcid_me_mcast.c msc_pkg_set). Attribute 7 keeps its gate: the G-010G-R's
	 * libmib lists it (AllowPreGrpTable, RW), but that table format carries no OMCC version, so it says nothing about 0xA0
	 * (W1135), and no recorded OLT has sent it. */
	if (class_id == 310 && n == 6)
		return true;
	return false;
}

bool omcid_attr_valid(const struct omci_ctx *ctx, u16 class_id, u8 n)
{
	const struct me_class *pc = omcid_persona_class(class_id);
	return attr_valid_in(ctx, pc ? omcid_model_of(pc) : omcid_model_find(class_id), omcid_persona_class_fact(class_id),
			     class_id, n);
}

/*@ W1342 (W1334 step 2, TASKS #782, W1306 A1 / S1): THE ONE ACCESSOR of what the OLT is SHOWN of attribute n of class cls —
 * the fact of the class entry in force (omcid_persona_class_fact: the profile's, the owner's persona_attr rows over it) where
 * the profile states the class, else omcid's class (the model's properties; a class with no model row, its me_attr flags):
 *   defined        the attribute exists for the OLT and is supported: valid (THE validity rule above) and not stock2's "not
 *                  supported" (prop 0x100) unless the OEM's class has it (`present`)
 *   readable       the OLT may read it (the model's R or the OEM's: rd_on, unless the OEM's word says it may not: rd_off)
 *   writable       the OLT may write it (the model's W, the OEM's wr_on / wr_off over it)
 *   held           (W1334 part M31 (1b)) the stock ONT's record holds it unsupported: absent for the OLT (defined and
 *                  uploaded false), kept by the module — a Get's answer sends no byte of it, the owner's read-out reads it
 *   set_by_create  the OLT sets it by create: a Create's content carries it (the model's S, the OEM's sbc_on / sbc_off over
 *                  it; never an attribute the OEM's class lacks — `absent`: no Create of the stock ONT carries one — but one
 *                  its record HOLDS unsupported, W1334 part M31: the stock ONT parses a Create over every set-by-create
 *                  attribute its record registers, whatever its support word, so the content keeps its place)
 *   uploaded       the MIB upload carries it (stock2's me_copy rule: not a table, not "no upload", supported, readable, at the
 *                  session's OMCC version unless `present`; never an attribute the OEM's class lacks or leaves out:
 *                  absent / not_uploaded) — read off the entry the ME's class IS (a persona class: the one it was created
 *                  under), else the fact in force
 *   n 0            the CLASS's own entry: `uploaded` = its MEs enter the MIB upload — the MODULE's rule (W1334 §5.2.1 F1):
 *                  stock2's class flags (no upload, PM, internal PM) for a class omcid models, restated or derived
 *                  included; a class of the profile's own is uploaded. Which instances an OEM's upload carries is its
 *                  tables' fact about its instances (step 3); every other member false
 * Its ONLY callers for these properties: the Get pre-checks and the not-supported test (omcid_me_base.c, omcid_me_pm.c,
 * omcid_table.c), the Set permission (omcid_set_perm), the MIB upload (me_copy, mib_copy_ex), the default policy's and a
 * promiscuous device's Get masks, the owner's read-out (omcid_cli.c), an AVC's attribute (W1334 part O6j: omcid_alarm.c
 * omcid_avc_send — one not `defined` is never announced), and THE CREATE'S LAYOUT (W1334 C1: omcid_me_datapath.c
 * dp_sbc_layout — the parse of a Create's content, the set-by-create refusals, a Create's update masks, the owner's mec). What
 * the DRIVER is handed of an ME's attributes stays omcid's model and the OMCID-FIXes (omcid_me_drive_mask) —
 * tools/attr_shown_lint.py */
void omcid_attr_shown(const struct mib *mib, const struct me_class *cls, u8 n, struct omcid_attr_shown *out)
{
	const struct omcid_model_class *mc;
	const struct omcid_model_attr *ma;
	const struct omcid_lib_class *lc, *lu;
	const struct me_attr *at = NULL;
	u16 bit, prop;
	bool supported;
	memset(out, 0, sizeof *out);
	if (!cls || n > 16)
		return;
	mc = omcid_model_of(cls);
	lc = omcid_persona_class_fact(cls->class_id);
	if (n == 0) {
		/*@ W1334 §5.2.1 F1: the MODULE's rule — step 2 changes which attributes of an uploaded instance are shown, never which
		 * instances are uploaded (a stated class put the module's own LCT 83 and remote-debug 158 into the upload) */
		out->uploaded = !(mc && (mc->flags & (OMCID_MP_NO_UPLOAD | OMCID_MP_PM | OMCID_MP_PM_INTERNAL)));   /* persona-mutant:shown_class_upload */
		return;
	}
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			at = &cls->attrs[i];
	if (!at)
		return;
	lu = omcid_persona_lib_of(cls) ? omcid_persona_lib_of(cls) : lc;
	bit = omci_attr_bit(n);
	ma = omcid_model_attr(mc, n);
	prop = ma ? ma->prop : (u16)((at->readable ? OMCID_AP_RD : 0u) | (at->writable ? OMCID_AP_WR : 0u) |
				     ((cls->sbc_mask & bit) ? OMCID_AP_SBC : 0u));
	supported = !(prop & OMCID_AP_NOT_SUPP) || (lc && (lc->present & bit));   /* persona-mutant:shown_supported */
	out->defined = supported && (!mib || attr_valid_in(mib->ctx, mc, lc, cls->class_id, n));
	out->readable = ((prop & OMCID_AP_RD) || (lc && (lc->rd_on & bit))) && !(lc && (lc->rd_off & bit));   /* persona-mutant:shown_readable */
	out->writable = ((prop & OMCID_AP_WR) || (lc && (lc->wr_on & bit))) && !(lc && (lc->wr_off & bit));   /* persona-mutant:shown_writable */
	out->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));   /* persona-mutant:shown_sbc */
	/*@ (W1334 C1b: a restatement words only the attributes the OEM's class HAS; one it lacks keeps no S of omcid's — CIG's 280
	 * has attributes 1 / 2 alone, so its Create carries 8 bytes, never omcid's 1-8. W1334 part M31 (W1434 §1.1): one it HOLDS
	 * under a support word outside its stack's defined ones — `unsupported`, absent for the OLT's Get, Set and upload — keeps
	 * its S: the Huawei ME 268's attribute 3, one byte of every Create) */
	out->set_by_create = out->set_by_create && !(lc && (lc->absent & ~lc->unsupported & bit));   /* request-mutant:sbc_absent */
	/*@ (W1334 part M31 (1b): held — the readers that must not send or hide it as absent ask this: a Get's answer carries no byte
	 * of it, the owner's read-out reads it as the module's) */
	out->held = lc && (lc->unsupported & bit);
	out->uploaded = !(prop & (OMCID_AP_TABLE | OMCID_AP_NO_UPLOAD)) && !(cls->tbl && (cls->tbl->tbl_mask & bit)) &&
			(!(prop & OMCID_AP_NOT_SUPP) || (lu && (lu->present & bit))) &&
			((prop & OMCID_AP_RD) || (lu && (lu->rd_on & bit))) && !(lu && (lu->rd_off & bit)) &&   /* persona-mutant:shown_upload_rd */
			(((ma ? ma->omcc_mask : 0xffffu) & omcid_omcc_mask(mib ? mib->ctx : NULL)) || (lu && (lu->present & bit))) &&
			!(lu && ((lu->absent | lu->not_uploaded) & bit));   /* persona-mutant:shown_uploaded */
}

/*@ every attribute the class has that is valid at the MIB's OMCC version (omcid_attr_valid); the model class and the class fact
 * looked up once (W1218, W1215 P4 — it was once per attribute; the lookup's answer does not change inside the loop) */
u16 omcid_me_valid_mask(const struct mib *mib, const struct me_class *cls)
{
	const struct omcid_model_class *mc;
	const struct omcid_lib_class *lc;
	u16 mask = 0;
	if (!cls)
		return 0;
	mc = omcid_model_of(cls);
	lc = omcid_persona_class_fact(cls->class_id);
	for (u8 i = 0; i < cls->nattr; i++)
		if (attr_valid_in(mib->ctx, mc, lc, cls->class_id, cls->attrs[i].number))
			mask |= (u16)(0x8000u >> (cls->attrs[i].number - 1));
	return mask;
}

u16 omcid_me_drive_mask(const struct mib *mib, const struct me_class *cls)
{
	const struct omcid_model_class *mc;
	const struct omcid_lib_class *lib;
	u16 mask = 0;
	if (!cls)
		return 0;
	mc = omcid_model_of(cls);
	lib = omcid_persona_lib_of(cls);
	for (u8 i = 0; i < cls->nattr; i++)
		if (!(lib && (lib->added & omci_attr_bit(cls->attrs[i].number))) &&   /* a derived class's are never driven */ /*@ W1342 */
		    drive_valid_in(mib->ctx, mc, cls->class_id, cls->attrs[i].number))
			mask |= (u16)(0x8000u >> (cls->attrs[i].number - 1));
	return mask;
}

/* An attribute the hardware does not follow yet (omcid_me_hold) counts too: the stored value written again must reach it */
u16 omcid_me_changed(const struct me *me, const u8 *data, u16 attr_mask)
{
	const struct me_class *cls = me->cls;
	const struct omcid_model_class *mc;
	u16 upd = 0;
	if (!cls)
		return 0;
	mc = omcid_model_of(cls);
	for (u8 i = 0; i < cls->nattr; i++) {
		const struct me_attr *at = &cls->attrs[i];
		const struct omcid_model_attr *ma = omcid_model_attr(mc, at->number);
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if (!(attr_mask & bit))
			continue;
		if ((ma && (ma->prop & OMCID_AP_TABLE)) || (cls->tbl && (cls->tbl->tbl_mask & bit)) || (me->held & bit) ||
		    memcmp(data + at->offset, me->data + at->offset, at->size))
			upd |= bit;
	}
	return upd;
}

/*@ stock2 default_me_init 0x42ade0 -> me_data_write 0x40afd8 on a fresh ME: data = init_data (zeros if none); an ME in
 * its init is ALWAYS "updated" (is_data_updated returns ~inv_mask while me+28 is 0 — DATA 0x40af4a-0x40af62), so the
 * validate (exec mask & attr mask -> -7 INVALID_ME_ATTR @0x40b092; here PARAM_ERR) and the update (its failure is the
 * error) ALWAYS run, all-zero image included; the update sees the staged image and the commit follows it
 * (omcid_me_update). The ME is dropped on any error. */
enum omci_result mib_me_default_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	static const u8 zero[OMCID_ME_DATA_MAX];
	const struct me_class *cls = me->cls;
	const u8 *img = init_data ? init_data : zero;
	u16 mask;
	if (!cls)
		return OMCI_MR_OK;
	mask = omcid_me_drive_mask(mib, cls);   /* what the init drives is the module's rule, whatever the stock ONT presents */ /*@ W1297 */
	{
		u16 exec = 0;
		enum omci_result v = omcid_me_validate(ctx, mib, me, img, &exec);
		if (exec & mask) {
			mib->refusing = me;   /* the creation names the attributes (mib_me_create_ex) */ /*@ W1334 part M12 */
			mib->refused_exec = (u16)(exec & mask);
			return OMCI_MR_PARAM_ERR;
		}
		(void)v;   /*@ stock2 tests only the exec mask after validate (@0x40b06e) */
	}
	return omcid_me_update(ctx, mib, me, img, mask);   /* the commit (memcpy of the image) is the dispatcher's */
}

enum omci_result mib_me_init_patched(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data,
				     me_init_fn patch)
{
	const struct me_class *cls = me->cls;
	u16 ds = cls ? (cls->data_size < OMCID_ME_DATA_MAX ? cls->data_size : (u16)OMCID_ME_DATA_MAX) : 0;
	if (init_data)
		memcpy(me->data, init_data, ds);
	if (patch)
		patch(mib, me);
	return mib_me_default_init(ctx, mib, me, me->data);   /* validate + update the patched image (no second commit) */
}

struct me *mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
			    const u8 *init_data, int *err)
{
	struct mib_class *c = class_slot(m, class_id);
	enum omci_result why = OMCI_MR_OK;
	struct me *me;
	int node;
	if (err)
		*err = 0;
	m->create_refused = 0;   /* set again below when THIS creation's validator refuses */ /*@ W1334 part M12 */
	m->refusing = NULL;
	if (!c) {
		if (err) *err = -8;          /* OMCI_ERROR_ME_NOT_SUPPORTED (class_entry_find 0x40b7a0) */
		return NULL;
	}
	node = me_alloc_node(m, c, instance, &why);
	if (node < 0) {
		if (err) *err = why == OMCI_MR_INSTANCE_EXISTS ? -10 : -4;   /*@ ME_EXISTS @0x40be9c / MEMORY */
		return NULL;
	}
	me = &nd(m, node)->me;
	if (flags & OMCID_MECREATE_HIDDEN)
		me->flags |= OMCI_ME_F_NO_UPLOAD;
	if (flags & OMCID_MECREATE_NO_IF)
		me->flags |= OMCI_ME_F_NO_IF;   /* before the init, which reads it (omcid_me_uni.c iph_ifname) */ /*@ W866 */
	if (!(flags & OMCID_MECREATE_ACTIVE)) {
		/*@ stock2 @0x40c016: no init handler, omci_hook(ctx, "init", class, instance). The init handler is what
		 * stores the template image, so an inactive ME keeps all-zero data (faithful quirk; no shipped template
		 * has a '*' line — DATA, census of stock2's etc/mibs) */
		me->flags |= OMCI_ME_F_INACTIVE | OMCI_ME_F_INITIALIZED;   /*@ me+28 = 1 on this path too (@0x40c02a) */
		if (ctx && ctx->run.hook)
			ctx->run.hook(ctx, "init", class_id, instance);
		me_link(m, c, node);
		return me;
	}
	if (me->cls) {
		/*@ the class's own template-path init (init_ex), else stock2's default_me_init. A legacy init(mib, me) is NOT
		 * run here: its stock2 counterpart may use the template image (OLT-G 0x41f618: the image, or blanks without one;
		 * ME 336 0x427054: the image, -3 without one) or patch it (ME 7 0x422f68 ignores it; LOID 0x427554 patches it) —
		 * a class whose template-path init differs from the default carries an init_ex (ME 7, 65530: 2026-10-14, found
		 * by omcid_exec_diff phase 2 — a template-made ME 7 kept the template's zeros). */
		enum omci_result r = me->cls->init_ex ? me->cls->init_ex(ctx, m, me, init_data)
						      : mib_me_default_init(ctx, m, me, init_data);
		if (r != OMCI_MR_OK) {
			/* the attributes THIS ME's validator refused — the record is keyed by the ME, so another
			 * ME's refusal (one the init created) is never named here — read before the shutdown and stored after it */ /*@ W1334 part M12 */
			u16 refused = m->refusing == me && r == OMCI_MR_PARAM_ERR ? m->refused_exec : 0;
			/*@ stock2 remove_lock path (@0x40c0a6): the shutdown handler runs for an ACTIVE ME, then it is freed
			 * (it never reached the class list) */
			omcid_me_shutdown(ctx ? ctx : m->ctx, m, me);
			pool_free(m, node);
			m->create_refused = refused;
			m->refusing = NULL;
			if (err) *err = r == OMCI_MR_PARAM_ERR ? -7 : -1;
			return NULL;
		}
	}
	me->flags |= OMCI_ME_F_INITIALIZED;   /*@ me+28 = 1 (@0x40c02e), the groups' "init done" test */
	me_link(m, c, node);   /*@ initialised, now visible (@0x40c030-0x40c050) */
	return me;
}

/* ---- register classes ---------------------------------------------------------------------------------------- */
/* NO MODEL THE LOADER ADMITS CAN COST THE MODULE A CLASS — the table holds a model's every class entry (one
 * table document's and the model's own, each possibly a number omcid lacks) beside the module's own */ /*@ W1334 part M33 (D3) */
_Static_assert(OMCID_MIB_CLASSES >= OMCID_LIB_TABLE_CLASSES_MAX + OMCID_LIB_CLASSES_MAX + OMCID_MODULE_CLASSES_MAX,
	       "the MIB's class table holds a model's every class beside the module's own");

/*@ sorted insert by class id (stock2 qsorts its class array, @0x40ca7a); a duplicate keeps the FIRST registration. -1 = the table is
 * full: the class is NOT registered (its caller says so — never silent) */
static int mib_register_class(struct mib *m, const struct me_class *cls)
{
	u32 at = 0;
	if (!cls)
		return 0;
	while (at < m->nclass && m->classes[at].class_id < cls->class_id)
		at++;
	if (at < m->nclass && m->classes[at].class_id == cls->class_id)
		return 0;
	if (m->nclass >= OMCID_MIB_CLASSES)   /* persona-mutant:class_table_full */
		return -1;
	for (u32 i = m->nclass; i > at; i--)
		m->classes[i] = m->classes[i - 1];
	m->classes[at].class_id = cls->class_id;
	m->classes[at].cls = cls;
	m->classes[at].head = -1;
	m->nclass++;
	return 0;
}

/*@ every handler group's classes first (they win), then the model fallback of every other stock2 class: the MIB holds
 * stock2's whole class set (its 99 distinct classes) whatever groups have landed. TASKS #687 (W1064): under a persona its
 * classes come FIRST — a sink class's store-only stand-in in place of the group's, and the OEM's classes omcid lacks
 * (omcid_persona.h); none without one */
static void mib_register_classes(struct mib *m)
{
	const struct me_class *pc;
	u32 lost = 0;
	m->nclass = 0;
	omcid_olt_build(m);         /* the live MIB, and the modes fixed on the kept OLT (before any class is picked) */ /*@ W1344 */
	omcid_persona_mib_bind();   /* the base these classes come from stays live until the next build */ /*@ W1310 */
	for (u32 i = 0; (pc = omcid_persona_class_at(i)) != NULL; i++) {
		/* An enabled ME 332 uses the real handler, never a persona's store-only stand-in. */
		if (pc->class_id == OMCID_ME_ENHANCED_SEC_CTRL && omcid_sec_enabled())
			continue;
		lost += mib_register_class(m, pc) != 0;
	}
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->nclasses; i++) {
			if (grp->classes[i]->class_id == OMCID_ME_ENHANCED_SEC_CTRL) {
				/* the handler while enhanced security control is on; with it off, still where the persona in force
				 * states ME 332 — its template line, rows and upload plan register nothing of their own (the library
				 * reads them as a restatement of this class), so the class would be missing from the MIB the stock
				 * ONT uploads. A store then: the handler runs no authentication step (omcid_me_sec.c sec_set) */
				if (omcid_sec_enabled() || omcid_persona_names_class(OMCID_ME_ENHANCED_SEC_CTRL))
					lost += mib_register_class(m, grp->classes[i]) != 0;
				continue;
			}
			if (!grp->classes[i]->persona_gated || omcid_persona_states(grp->classes[i]->class_id))   /* a capability */ /*@ W1303 */
				lost += mib_register_class(m, omcid_class_variant(grp->classes[i])) != 0;   /* ME 336's OMCC 0xA4 / 0xB4 layout */
		}
	}
	for (u32 i = 0; i < omcid_model_nclasses; i++)
		lost += mib_register_class(m, omcid_model_classes[i].fallback) != 0;
	/*@ (W1334 part M33: unreachable by the bound above for every model the loader admits — said if it ever is) */
	m->nclass_lost = lost;
	if (lost)
		omcid_oltreq_log(OMCID_LOG_ERR, "[omcid] The managed-entity class table is full (%u classes): %u classes were not "
				 "registered, and requests naming them are answered as for an unknown class.", (unsigned)OMCID_MIB_CLASSES,
				 (unsigned)lost);
}

/*@ no template: the handler groups' default singletons stand in (base: ONU-Data(2), ONU-G(256), ONU2-G(257)); a persona
 * capability's come with the template's too (mib_create_capabilities) */
static void mib_create_defaults(struct mib *m)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->ndefault; i++) {
			u16 id = grp->default_ids[i];
			if (id == OMCID_ME_ENHANCED_SEC_CTRL && !omcid_sec_enabled())
				continue;
			if (!omcid_class_is_capability(id))
				mib_me_create(m, id, 0, NULL);
		}
	}
}

/* a persona capability the MIB registered (its class stated by the persona in force) gets its default instance after the
 * template, the ONU's own (the stock ONT creates it itself: Nokia's ONT3Gpon at omciMgr's start); a template that holds it keeps
 * its own */ /*@ W1303 */
static void mib_create_capabilities(struct omci_ctx *ctx, struct mib *m)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->ndefault; i++) {
			u16 id = grp->default_ids[i];
			int err = 0;
			/* (ME 332's instance 0: the module's own while enhanced security control is on; off, only where a row of
			 * the persona in force holds it — the stock ONT has it — never for a model that says it makes none) */
			if ((omcid_class_is_capability(id) ||
			     (id == OMCID_ME_ENHANCED_SEC_CTRL &&
			      (omcid_sec_enabled() || omcid_persona_row_gives(OMCID_ME_ENHANCED_SEC_CTRL, 0)))) &&
			    mib_class_lookup(m, id) && !mib_me_find(m, id, 0))
				(void)mib_me_create_ex(ctx, m, id, 0, OMCID_MECREATE_ACTIVE, NULL, &err);
		}
	}
}

/* ---- destroy / LCT / reset (DATA: see the file head) --------------------------------------------------------- */
/* every ME of one class; mib_me_delete_ex runs each one's shutdown (or omci_hook) under ctx */
static void class_drop_all(struct omci_ctx *ctx, struct mib *m, struct mib_class *c)
{
	while (c->head >= 0) {
		struct me *me = &nd(m, c->head)->me;
		(void)mib_me_delete_ex(ctx, m, me->class_id, me->instance);
	}
}

int mib_destroy_ex(struct omci_ctx *ctx, struct mib *m)
{
	/* the shutdown hooks run under the caller's context — the ones that delete a child (45 -> 46, 47 -> 79/48/49/50,
	 * 302 -> 303/304) reach it through m->ctx, so it is the caller's for the walk (as the dispatcher does) */
	struct omci_ctx *prev = m->ctx;
	if (ctx)
		m->ctx = ctx;
	m->teardown = true;   /* r684 part IH2: every ME's shutdown below runs as the MIB's teardown, never as a single Delete */
	/* stock2's class-table order (a class it lists twice is simply empty the second time) */
	for (u32 i = 0; i < omcid_vendor_class_order_n; i++) {
		struct mib_class *c = class_slot(m, omcid_vendor_class_order[i]);
		if (c)
			class_drop_all(ctx, m, c);
	}
	/* a group class stock2 does not have (none today): after them, ascending */
	for (u32 i = 0; i < m->nclass; i++)
		class_drop_all(ctx, m, &m->classes[i]);
	m->teardown = false;
	m->ctx = prev;
	pool_trim(m);   /* every ME gone — the grown node chunks given back */ /*@ W874 */
	/* the groups' private state (the base group's hook is omci_api_mapper_reset = stock2's first api-tail step) */
	omcid_groups_reset(ctx);
	return ctx ? omci_api_mib_destroy_tail(ctx) : 0;
}

/* the LCT ME (DATA 0x40c63c, the walker callback 0x40b704): lct_port 0 -> -1; find the UNI index i whose LAN port
 * (portmap) is lct_port - 1; the LAST ME 11 instance (ascending) whose low byte is (i + 1) & 0xff gets an ME 83 */
int mib_lct_create(struct omci_ctx *ctx, struct mib *m)
{
	u8 lct, n, i;
	int inst = -1, err = 0;
	struct me *me = NULL;
	if (!ctx)
		return -1;
	lct = ctx->run.lct_port;
	if (lct == 0)
		return -1;
	n = ctx->portmap.cnt_lport;
	for (i = 0; i < n; i++) {
		if (i >= sizeof ctx->portmap.map)
			return -1;   /*@ OMCID-FIX(lct portmap bound): stock2 uni2port 0x4333b0 reads map[i] for any i < count */
		if (ctx->portmap.map[i] == (u8)(lct - 1))
			break;
	}
	if (i == n)
		return -1;
	for (me = mib_me_next(m, 11, NULL); me; me = mib_me_next(m, 11, me))
		if ((me->instance & 0xffu) == (u8)(i + 1))
			inst = me->instance;
	if (inst < 0) {
		for (me = mib_me_next(m, 329, NULL); me; me = mib_me_next(m, 329, me))
			if ((me->instance & 0xffu) == (u8)(i + 1))
				inst = me->instance;
	}
	if (inst < 0)
		return -1;
	(void)mib_me_create_ex(ctx, m, 83, (u16)inst, OMCID_MECREATE_ACTIVE, NULL, &err);
	return err;
}

int mib_reset_ex(struct omci_ctx *ctx, struct mib *m, bool force)
{
	int rc = 0;
	omcid_notify_format_reset();   /*@ stock2 sb 10 -> ctx+4420 @0x40c6fa, before the rebuild decision */
	/*@ TASKS #632 N1.0: every MIB reset is noted (mib.state last_reset / quiet_ms), rebuilt or not */
	omcid_mib_reset_noted(m, ctx && ctx->run.now_ms ? ctx->run.now_ms() : 0);
	m->reset_in_progress = true;
	omcid_retx_clear();            /* stock2 0x40c704 -> 0x40940c: both retransmission slots invalid, whatever follows */
	omcid_dbg_mib_reset();         /*@ stock2 @0x40c70a / @0x40c7de: the debug levels saved and restored (omcid_cli.c) */
	if (force || m->mib_data_sync != 0 || m->copy_num == 0) {
		rc = mib_destroy_ex(ctx, m);
		if (rc == 0) {
			struct me *od;
			u8 org;
			omcid_accept_reset();   /* what the default policy stored for the OLT goes with its MIB */ /*@ TASKS #689 (W1066) */
			omcid_persona_record_reset();   /*@ W1140 F2: and the record of what was kept / refused for it */
			omcid_olt_build(m);     /* each MIB build fixes the modes on the kept OLT (the classes, the template) */ /*@ W1344 */
			mib_data_sync_set(m, 0);
			m->sync_write_ms = 0;
			m->copy_num = 0;
			m->copy_expire_ms = 0;
			/*@ W1299 F2: a class the dispatcher re-pointed to an OLT's entry goes back to the build's (its ONU-created
			 * entry: the template's instances are made under it — the G-010G-R's 65308 EFM row) */
			for (u32 i = 0; i < m->nclass; i++) {
				const struct me_class *b = omcid_persona_class_build(m->classes[i].class_id);
				if (b)
					m->classes[i].cls = b;
			}
			org = omcid_mib_origin(m, OMCID_ORIGIN_TEMPLATE);   /*@ TASKS #632 N1.0: the template's MEs */
			if (ctx && ctx->run.tmpl_load)
				rc = ctx->run.tmpl_load(ctx, m);
			else
				mib_create_defaults(m);
			od = mib_me_find(m, 2, 0);
			if (od)
				m->mib_data_sync = od->data[0];   /* the template's ONU data line ("2 0 0") */
			(void)omcid_mib_origin(m, OMCID_ORIGIN_ONU);           /* the LCT ME is the ONU's own */
			mib_create_capabilities(ctx, m);                       /* so is a persona capability's */ /*@ W1303 */
			if (ctx && ctx->run.lct_port != 0xFFu)
				(void)mib_lct_create(ctx, m);     /* stock2 only logs "LCT create failed" */
			/*@ W1334 §5.3 THE MECHANISM "`parent`" (part M3a): the companions the model's rows make beside every parent the
			 * build left — the shape's UNI, the template's and the model's instances, the capabilities, the LCT ME — the
			 * ONU's own, made as its template's lines are (omcid_persona.c THE COMPANIONS A ROW MAKES) */
			if (ctx)
				omcid_persona_companions_build(ctx, m);
			omcid_present_build(ctx, m);   /*@ W1440 S3: the presentation table — after the template and the companions, emptied with the MIB */
			/*@ r684 part IH1 (TASKS #825), OMCID-FIX(one ip host): THE IP HOST settled over the whole MIB the build left */
			omcid_iphost_settle(ctx, m);
			(void)omcid_mib_origin(m, org);
			(void)mib_copy_ex(ctx, m);
			omcid_mib_built(m);   /*@ TASKS #632 N1.0: bump site B2 — a new gen, seq 0, the mib.reset event */
		}
	} else {
		omcid_mib_reset_kept(m);   /*@ TASKS #632 N2.7: the reset ran, the MIB kept — mib.reset {rebuilt: false} */
	}
	m->reset_hint = 0;
	m->reset_in_progress = false;
	return rc;
}

int mib_init_ex(struct omci_ctx *ctx, struct mib *m)
{
	/* the memset is also stock2's mib_copy_init 0x40bc0c (DATA: omci_init clears the snapshot's 48 B at ctx+1260 — count,
	 * extended count, timeout id — and inits its list at ctx+1268): copy_num, copy_num_ext and copy_expire_ms start 0 */
	u32 gen = m->gen;
	mibx_release(m);   /* a previous build's grown parts (by address: nothing is read from the struct itself) */ /*@ W874 */
	memset(m, 0, sizeof *m);
	/*@ TASKS #632 N1.0: gen never goes back — the first build is the start's, a later one a re-registration's (omcid_reload.c
	 * rebuilds through here) */
	m->gen = gen;
	m->reset_hint = gen ? OMCID_RESET_BY_REREGISTER : OMCID_RESET_BY_START;
	m->ctx = ctx;
	omcid_groups_reset(NULL);   /* drop every group's private state (ctx-held state is already empty at build) */
	mib_register_classes(m);
	return mib_reset_ex(ctx, m, true);
}

void mib_init(struct mib *m)
{
	(void)mib_init_ex(NULL, m);
}

void mib_reset(struct mib *m)
{
	(void)mib_reset_ex(NULL, m, true);
}

/*@ ---- the MIB-Upload snapshot ----------------------------------------------------------------------------------
 * mib_me_copy 0x40b998 (per ME, DATA):
 *   data = me_data_read (the volatile get handlers: our cls->data_read); entry = none; sum = 0
 *   for attr 1..16 that exists: skip if prop & 0x160 (NOT_SUPPORTED | TABLE | NO_UPLOAD), if !(prop & RD), if the
 *   attribute's OMCC mask lacks the current version bit (0x4086a0 @0x40ba10);
 *     sum + size <= 26 -> (open an entry if none) else: sum == 0 -> skip (cannot fit alone) / else close the entry
 *     (len = sum, ME total += sum, count++) and open a new one; then a still-not-fitting attribute -> "can't fit"
 *     -1 (aborts the WHOLE snapshot); copy, mask |= 1 << (16 - n), sum += size
 *   end: close the open entry, or (no attribute at all) add one empty entry {class, inst, mask 0}.
 * mib_copy 0x40bc9c: for every class (ascending), every instance: skip class NO_UPLOAD, ME flags bit 0 ('?'), class
 * PM|PM_INTERNAL (0x40fe60: prop & 0x18); after each ME: v = its value bytes + 6; if rem - v < 1 a new extended
 * upload-next starts (count_ext++, rem = 1966); rem -= v. */
/*@ upload entry i: the static copy[] first, then the grown mapping (W874; NULL past what is held) */
static struct mib_copy_entry *cp(const struct mib *m, u32 i)
{
	const struct mibx *x;
	if (i < OMCID_MIB_COPY_MAX)
		return (struct mib_copy_entry *)&m->copy[i];
	x = mibx(m, false);
	i -= OMCID_MIB_COPY_MAX;
	return x && (u64)(i + 1u) * sizeof(struct mib_copy_entry) <= x->copies.bytes ? (struct mib_copy_entry *)x->copies.p + i : NULL;
}

/* the grown upload entries given back (the snapshot cleared) */
static void copy_trim(struct mib *m)
{
	struct mibx *x = mibx(m, false);
	if (!x)
		return;
	omcid_rows_free(&x->copies);
	mibx_tidy(x);
}

/* THE END OF A SNAPSHOT'S COPY (rc: 0 = every ME the MIB uploads is in it). A copy that stopped half-way leaves NO snapshot: a part
 * of the MIB served as the whole would tell the OLT that the rest does not exist. The next upload copies again (copy_failed).
 * Said once until a copy succeeds: an OLT that gets no answer asks again */
static int copy_end(struct mib *m, int rc)
{
	if (rc) {
		m->copy_num = 0;
		m->copy_num_ext = 0;
		copy_trim(m);
		if (!m->copy_failed)
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The MIB could not be copied for the OLT's upload (%d): MIB uploads "
					 "are not answered until a copy succeeds.", rc);
	}
	m->copy_failed = rc != 0;
	return rc;
}

static int copy_new_at(struct mib *m, u16 cls, u16 inst)
{
	struct mib_copy_entry *e;
	if (m->copy_num >= OMCID_MIB_COPY_MAX) {
		/*@ stock2 mallocs each entry (list_entry_alloc; a failure -> OMCI_ERROR_MEMORY -4 @0x40ba60) with no count limit:
		 * ours grows the entries past copy[] in one mapping under the memory floor (W874)
		 * OMCID-FIX(mib nodes under the memory floor) */
		struct mibx *x = mibx(m, true);
		u32 need = (m->copy_num - OMCID_MIB_COPY_MAX + 1u) * (u32)sizeof(struct mib_copy_entry);
		if (!x || omcid_rows_fit(&x->copies, need, "MIB upload: an entry") != 0) {
			mibx_tidy(x);
			return -4;
		}
	}
	e = cp(m, m->copy_num);
	memset(e, 0, sizeof *e);
	e->class_id = cls;
	e->instance = inst;
	return (int)m->copy_num;
}

static const struct me_attr *cls_attr(const struct me_class *cls, u8 n)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

/*@ THE BYTES AN ME UPLOADS (data, OMCID_ME_DATA_MAX): its image as the OLT sees it, after its get handlers — one place, for
 * today's packing (me_copy) and a plan's (W1440 part S2: plan_copy) */
static void me_image(struct omci_ctx *ctx, struct mib *m, const struct me *me, u8 *data)
{
	const struct me_class *cls = me->cls;
	memcpy(data, me->data, OMCID_ME_DATA_MAX);
	omcid_overlay_olt_image(me, data);   /* the OLT's own values, never the overlay's */ /*@ TASKS #672; W973 */
	if (me->class_id == 2)
		data[0] = mib_data_sync_shown(ctx, m);
	(void)omcid_equip_volatile_read(ctx, me, data, 0xFFFFu, true);
	if (cls && cls->data_read)
		(void)cls->data_read(ctx, m, me, data);
	/* THE ACCESSOR's second place — the model's bytes of a module-made companion laid after the getters, as in
	 * omcid_me_data_read (omcid_persona.c THE MODULE'S OWN COMPANIONS) */ /*@ W1334 part M6 */
	omcid_persona_companion_present(m, me, data);   /* persona-mutant:inst_module_upload */
	omcid_present_over_upload(m, me, data);   /*@ W1443 SV: the model's values on an instance the module holds (the upload's) */
	omcid_present_marker_upload(m, me, data);   /*@ W1444 UM: a T-CONT's "no Alloc-ID" marker while it is unassigned */
}

/*@ today's packing of ONE instance (class cls_id, id inst, layout cls) from its image data — an ME's (me_copy) or, W1440 S3J, a
 * shown instance's (omcid_present.h: its image, no getter) */
static int img_copy(struct mib *m, u16 cls_id, u16 inst, const struct me_class *cls, const u8 *data, u32 *total)
{
	int cur = -1;
	u32 sum = 0;
	*total = 0;
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = cls_attr(cls, n);
		struct omcid_attr_shown sh;
		if (!at)
			continue;
		/*@ W1342: THE accessor (omcid_attr_shown): stock2's per-attribute rule (not supported / table / no upload, readable, the
		 * session's OMCC version — TASKS #748: unless the stock ONT uploads it at this version, the G-010G-R's ONU-G 10-12)
		 * with the stock ONT's facts over it (TASKS #736 / W1297: an attribute its class lacks — the G-010G-R's cardholder 6-9
		 * — or has and leaves out of its upload — the FGW6's ONU2-G 14) */
		omcid_attr_shown(m, cls, n, &sh);
		if (!sh.uploaded)
			continue;
		if (sum + at->size <= OMCID_MIB_COPY_VALUES) {
			if (cur < 0 && (cur = copy_new_at(m, cls_id, inst)) < 0)
				return cur;
		} else {
			if (sum == 0)
				continue;   /*@ bigger than one upload-next on its own: never uploaded (stock2 @0x40ba20) */
			cp(m, (u32)cur)->nvalues = (u8)sum;
			*total += sum;
			m->copy_num++;
			if ((cur = copy_new_at(m, cls_id, inst)) < 0)
				return cur;
			sum = 0;
		}
		if (sum + at->size > OMCID_MIB_COPY_VALUES)
			return -1;      /*@ "can't fit attribute #%u upload data for %u@%u" @0x40baa8 */
		memcpy(cp(m, (u32)cur)->values + sum, data + at->offset, at->size);
		cp(m, (u32)cur)->attr_mask |= (u16)(0x8000u >> (n - 1));
		sum += at->size;
	}
	if (cur >= 0) {
		cp(m, (u32)cur)->nvalues = (u8)sum;
		*total += sum;
	} else if (copy_new_at(m, cls_id, inst) < 0) {
		return -4;
	}
	m->copy_num++;
	return 0;
}

static int me_copy(struct omci_ctx *ctx, struct mib *m, const struct me *me, u32 *total)
{
	u8 data[OMCID_ME_DATA_MAX];
	me_image(ctx, m, me, data);
	return img_copy(m, me->class_id, me->instance, me->cls, data, total);
}

/* r684 part IH1: WHETHER AN ME IS IN THE MIB UPLOAD — the snapshot's own tests (mib_copy_ex below), in ONE place, so
 * that what decides "the OLT is shown it" for the IP host (omcid_me_uni.c THE IP HOST) is the upload's own decision.
 * omcid_me_upload_held: the tests on the ME itself (its class's entry aside) */ /*@ TASKS #825 */
bool omcid_me_upload_held(struct mib *m, const struct me *me)
{
	if (me->flags & OMCI_ME_F_NO_UPLOAD)
		return true;
	if (omcid_persona_class_denied(me->class_id) && !omcid_persona_mib_alone(me->class_id))
		return true;   /* the answer word holds a class out of the upload only where the model in
				* force gives it no instance (sudo r682: 48 / 79 under the G-010G-R's text) — a class its rows
				* state or its not_decoded names is uploaded. A class registered for the MIB alone (part M2) is
				* one a row in force states (or not_created names: no instance), so class_denied already uploads
				* every instance of it: the second test is implied */ /*@ W1293, W1334 part C6 */
	if (omcid_persona_companion_hidden(m, me))   /* persona-mutant:inst_hidden_uploaded */
		return true;   /*... and so is a companion of the module's alone, at the instance (no row in
				* force gives it, its class decoded: omcid_persona.c THE MODULE'S OWN COMPANIONS) */ /*@ W1334 part M3b */
	return omcid_overlay_is_local(me->class_id, me->instance);   /* a LOCAL instance of the overlay (and the
								      * children of a local ME 47) */ /*@ TASKS #672 */
}

bool omcid_me_uploaded(struct mib *m, const struct me *me)
{
	struct omcid_attr_shown cs;
	omcid_attr_shown(m, me->cls, 0, &cs);   /* the class's own entry through THE accessor */ /*@ W1342 */
	return cs.uploaded && !omcid_me_upload_held(m, me);
}

/*@ ---- W1440 §2.8-2.9 (part S2): THE UPLOAD PLAN — the OEM's record list, walked in its order -----------------------------
 * The plan IN FORCE: the base's model states one holding in the mode in force (its modes; none = every mode) whose evidence is
 * in force for the instances kind — as a row of that evidence is (omcid_profile.h R6 (A): held while provisional on a model an
 * identity applies, whoever chose it — W1440 S1 —, set aside by the owner's -model.instances). NULL = none: the snapshot is today's walk, byte for byte */
static const struct omcid_upload_plan *plan_in_force(void)
{
	const struct omcid_persona *d = omcid_persona_get();
	const struct omcid_profile *p = omcid_profile_get();
	int l = omcid_prof_role(p, OMCID_PK_MODEL), k;
	if (!d || !d->inst || !d->inst->nplans || l < 0)
		return NULL;
	k = omcid_mode_of(d);
	for (u32 i = 0; i < d->inst->nplans; i++) {
		const struct omcid_upload_plan *pl = &d->inst->plans[i];
		if ((!pl->modes || (k >= 0 && k < 8 && (pl->modes >> k & 1u))) &&
		    omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)l, pl->evidence))
			return pl;
	}
	return NULL;
}

/* a record of the plan names (cls, inst) — whatever its kind, and whether or not the MIB holds the instance */
/* ONE plan record of an ME the MIB uploads, from its image: one entry of the record's mask, the attributes in their order — a
 * VALUES record's stated bytes at its attributes (an upload-only value: the OEM uploads another value than it answers to a Get),
 * the image's elsewhere. An attribute the class registered under the model lacks is left out of the entry (the compile checked
 * the mask against the layout it reads: lib_dist.py upload_compile); a record past 26 bytes fails the snapshot, as stock2's
 * "can't fit" does */
static int plan_copy(struct mib *m, u16 cls_id, u16 inst, const struct me_class *cls, const u8 *data,
		     const struct omcid_upload_rec *r)
{
	struct mib_copy_entry *e;
	int cur = copy_new_at(m, cls_id, inst);
	u32 sum = 0;
	if (cur < 0)
		return cur;
	e = cp(m, (u32)cur);
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = (r->mask & omci_attr_bit(n)) ? cls_attr(cls, n) : NULL;
		const u8 *v;
		if (!at)
			continue;
		v = data + at->offset;
		for (u32 q = 0; r->kind == OMCID_UPR_VALUES && q + 2u <= r->len; q += 2u + r->body[q + 1u])
			if (r->body[q] == n && r->body[q + 1u] == at->size)
				v = r->body + q + 2u;
		if (sum + at->size > OMCID_MIB_COPY_VALUES)
			return -1;
		memcpy(e->values + sum, v, at->size);
		e->attr_mask |= omci_attr_bit(n);
		sum += at->size;
	}
	e->nvalues = (u8)sum;
	m->copy_num++;
	return 0;
}

/* the snapshot's extended-message count (copy_num_ext) over its entries: an ME's consecutive entries are one record of
 * (their values + 8) bytes per ITU-T G.988 A.2.16 (2-byte attr_len + class + instance + mask + values), a record that
 * would leave fewer than 1 byte of the budget opens a message — read off the entries as mib_upload_next_ext reads them */
static void copy_ext_count(struct mib *m)
{
	s32 rem = 0;
	m->copy_num_ext = 0;
	for (u32 i = 0; i < m->copy_num;) {
		u16 cls = cp(m, i)->class_id, inst = cp(m, i)->instance;
		s32 v = 8;
		while (i < m->copy_num && cp(m, i)->class_id == cls && cp(m, i)->instance == inst)
			v += cp(m, i++)->nvalues;
		if (rem - v < 1) {
			m->copy_num_ext++;
			rem = OMCID_EXT_UPLOAD_BUDGET;
		}
		rem -= v;
	}
}

/*@ W1440 S3J (the join): a SHOWN instance of the presentation table (omcid_present.h) is uploaded as an ME is — not `hidden` (its
 * upload statement, decided once at the table's build: its row's, and for a class not engine-owned the module's class rule through
 * THE accessor — omcid_present.c; W1441 BR: the OEM's LCT 83 follows its row, never stock2's flag for the module's own LCT), and
 * none of the ME's own tests holding it (omcid_me_upload_held: an instance of the table is never a LOCAL overlay one nor a
 * module-made companion) */
static bool shown_uploaded(struct mib *m, const struct omcid_present_ent *e)
{
	if (e->kind != OMCID_PRESENT_SHOWN || e->hidden)
		return false;
	return !omcid_me_upload_held(m, &e->me);
}

/*@ W1440 S4c (omcid_present.h THE UPLOAD): the snapshot entries [first, copy_num) of engine instance me into the OLT's space — a
 * bound entity's shown id and image, every pointer value of THE POINTER TABLE converted (nothing while no binding is in force) */
static void snap_out(struct mib *m, const struct me *me, u32 first)
{
	if (!omcid_present_active())
		return;
	for (u32 i = first; i < m->copy_num; i++)
		omcid_present_snap(m, me, cp(m, i)->attr_mask, cp(m, i)->values, cp(m, i)->nvalues, &cp(m, i)->instance);
}

/*@ W1440 S4c: the snapshot entries [first, copy_num) — one presented class's — into the OLT's order: instance ascending, an
 * instance's entries kept in their order (stable) */
static void copy_sort(struct mib *m, u32 first)
{
	for (u32 i = first + 1u; i < m->copy_num; i++)
		for (u32 k = i; k > first && cp(m, k - 1u)->instance > cp(m, k)->instance; k--) {
			struct mib_copy_entry t = *cp(m, k - 1u);
			*cp(m, k - 1u) = *cp(m, k);
			*cp(m, k) = t;
		}
}

/* one instance of the class-ordered walk (the snapshot without a plan): rem counts the extended messages as the walk always did,
 * per instance (G.988 A.2.16: 2-byte attr_len + 6-byte ME header + attribute values) */
static int walk_one(struct mib *m, u32 total, s32 *rem)
{
	s32 v = (s32)total + 8;
	if (*rem - v < 1) {
		m->copy_num_ext++;
		*rem = OMCID_EXT_UPLOAD_BUDGET;
	}
	*rem -= v;
	return 0;
}

/*@ THE CLASS-ORDERED WALK (stock2 mib_copy 0x40bc9c): every class ascending, every instance ascending — the MIB's MEs it uploads
 * and (W1440 S3J) the presentation table's shown instances, each in its class's place in instance order (a class the MIB does
 * not register: before the next class it does) — the snapshot WITHOUT a plan (under one: mib_copy_plan) */
static int walk_classes(struct omci_ctx *ctx, struct mib *m, s32 *rem)
{
	u32 j = 0, nt = omcid_present_count();
	for (u32 i = 0; i <= m->nclass; i++) {
		struct mib_class *c = i < m->nclass ? &m->classes[i] : NULL;
		struct omcid_attr_shown cs;
		int node;
		for (; j < nt && (!c || omcid_present_at(j)->me.class_id < c->class_id); j++) {
			const struct omcid_present_ent *e = omcid_present_at(j);
			u32 total;
			int rc;
			if (!shown_uploaded(m, e))
				continue;
			if ((rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)) != 0)
				return rc;
			(void)walk_one(m, total, rem);
		}
		if (!c)
			break;
		/* the class's own entry through THE accessor — stock2's class flags (no upload, PM) unless the profile
		 * states the class */ /*@ W1342 */
		omcid_attr_shown(m, c->cls, 0, &cs);
		if (omcid_present_class_on(c->class_id)) {
			/*@ W1440 S4c: A PRESENTED QoS CLASS — its engine instances in the engine's order, so that every getter runs as
			 * without the model (an engine-internal instance's too, its image dropped: the driver stream stays the
			 * template's — the plan IS the template), the bound ones packed into the OLT's space (snap_out); then its QoS
			 * entities shown alone; then the class's records into the OLT's order, shown ids ascending (copy_sort) */
			u32 c0 = m->copy_num;
			for (node = c->head; node >= 0; node = nd(m, node)->next) {
				struct me *me = &nd(m, node)->me;
				u32 total = 0, f0 = m->copy_num;
				int rc;
				if (!cs.uploaded)
					continue;
				if (omcid_present_internal(me)) {
					u8 d[OMCID_ME_DATA_MAX];
					if (ctx)
						omcid_uni_refresh_me(ctx, m, me);
					me_image(ctx, m, me, d);
					continue;
				}
				if (omcid_me_upload_held(m, me))
					continue;
				if (ctx)
					omcid_uni_refresh_me(ctx, m, me);
				if ((rc = me_copy(ctx, m, me, &total)) != 0)
					return rc;
				snap_out(m, me, f0);
				(void)walk_one(m, total, rem);
			}
			for (; j < nt && omcid_present_at(j)->me.class_id == c->class_id; j++) {
				const struct omcid_present_ent *e = omcid_present_at(j);
				u32 total = 0;
				int rc;
				if (!shown_uploaded(m, e))
					continue;
				if ((rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)) != 0)
					return rc;
				(void)walk_one(m, total, rem);
			}
			copy_sort(m, c0);
			continue;
		}
		for (node = c->head;;) {
			struct me *me = node >= 0 ? &nd(m, node)->me : NULL;
			const struct omcid_present_ent *e = j < nt && omcid_present_at(j)->me.class_id == c->class_id ?
							    omcid_present_at(j) : NULL;
			u32 total = 0;
			int rc;
			if (!me && !e)
				break;
			if (e && (!me || e->me.instance < me->instance)) {
				j++;
				if (!shown_uploaded(m, e))
					continue;
				if ((rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)) != 0)
					return rc;
				(void)walk_one(m, total, rem);
				continue;
			}
			node = nd(m, node)->next;
			if (!cs.uploaded || omcid_me_upload_held(m, me))
				continue;   /* r684 part IH1: the ME's own tests, one place (above) */
			/*@ the get handlers stock2 runs per ME inside the walk (me_data_read @0x40b9c6), in its order: the UNI group's
			 * write their live values into me.data (its design), the equipment group's into me_copy's copy */
			if (ctx)
				omcid_uni_refresh_me(ctx, m, me);
			{
				u32 f0 = m->copy_num;
				if ((rc = me_copy(ctx, m, me, &total)) != 0)
					return rc;
				snap_out(m, me, f0);   /*@ (W1440 S4c: a GEM port network CTP's pointers as the OLT reads them) */
			}
			(void)walk_one(m, total, rem);
		}
	}
	return 0;
}

/*@ THE SNAPSHOT UNDER A PLAN (pl): its records in the OEM's order — a RAW record its bytes whatever the MIB holds; any other the
 * ME the MIB uploads at its (class, instance — the OLT's id: a bound QoS entity's engine instance, W1440 S4c) packed as the
 * record says; a record whose instance the MIB does not upload (absent, held, local) is skipped — then every ME the MIB uploads
 * that no record names, classes ascending, each by today's packing: an OLT uploads after provisioning too, and what it created
 * must be there (W1440 §2.9; INFERENCE, the recordings hold no upload after provisioning: the gr141dg three are each taken from an
 * MIB of no OLT instance — W1426 §5.1).
 * W1440 S4c: THE GETTERS RUN IN THE TEMPLATE'S ORDER — the MIB is walked as without a plan (classes ascending, each instance in
 * its order; an engine-internal QoS instance's getters too, its image dropped), each ME's image read ONCE and packed into every
 * record naming it (else into today's packing, the tail), every entry TAGGED with its place — its record's index, the tail by
 * (class, the OLT's id) — and the snapshot then sorted by tag: the OEM's order, while the driver stream at start is the module's
 * own (the plan IS the template: no request moves) */
static u64 *g_ptag;
static u32 g_ptag_cap;
static bool ptag_set(struct mib *m, u32 first, u64 tag)
{
	if (m->copy_num > g_ptag_cap) {
		u32 cap = m->copy_num + 64u;
		u64 *t = realloc(g_ptag, cap * sizeof *t);
		if (!t)
			return false;
		g_ptag = t;
		g_ptag_cap = cap;
	}
	for (u32 i = first; i < m->copy_num; i++)
		g_ptag[i] = tag;
	return true;
}
#define PTAG_TAIL(cls, inst) (0x100000000ull | (u64)(cls) << 16 | (u64)(inst))

int mib_copy_plan(struct omci_ctx *ctx, struct mib *m, const struct omcid_upload_plan *pl)
{
	u8 data[OMCID_ME_DATA_MAX];
	int rc = 0;
	m->copy_num = 0;
	m->copy_num_ext = 0;
	m->copy_expire_ms = 0;
	for (u32 i = 0; i < pl->nrecs && !rc; i++) {   /* the RAW records */
		const struct omcid_upload_rec *r = &pl->recs[i];
		int cur;
		if (r->kind != OMCID_UPR_RAW)
			continue;
		if ((cur = copy_new_at(m, r->cls, r->inst)) < 0) {
			rc = cur;
			break;
		}
		memcpy(cp(m, (u32)cur)->values, r->body, r->len);
		cp(m, (u32)cur)->attr_mask = r->mask;
		cp(m, (u32)cur)->nvalues = r->len;
		m->copy_num++;
		rc = ptag_set(m, m->copy_num - 1u, i) ? 0 : -4;
	}
	/*@ the presentation table's SHOWN instances (W1440 S3J: packed from their images — no getter, nothing driven) */
	for (u32 j = 0; !rc && omcid_present_at(j); j++) {
		const struct omcid_present_ent *e = omcid_present_at(j);
		bool named = false;
		if (!shown_uploaded(m, e))
			continue;
		for (u32 i = 0; i < pl->nrecs && !rc; i++) {
			const struct omcid_upload_rec *r = &pl->recs[i];
			u32 f0 = m->copy_num;
			if (r->cls != e->me.class_id || r->inst != e->me.instance)
				continue;
			named = true;   /* (a RAW record of it names it too: its bytes stand there, the instance is not uploaded twice) */
			if (r->kind != OMCID_UPR_RAW && !(rc = plan_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, r)))
				rc = ptag_set(m, f0, i) ? 0 : -4;
		}
		if (!named && !rc) {
			u32 f0 = m->copy_num, total = 0;
			if (!(rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)))
				rc = ptag_set(m, f0, PTAG_TAIL(e->me.class_id, e->me.instance)) ? 0 : -4;
		}
	}
	/* the MIB's MEs in the template's order */
	for (u32 k = 0; !rc && k < m->nclass; k++) {
		struct mib_class *c = &m->classes[k];
		struct omcid_attr_shown cs;
		omcid_attr_shown(m, c->cls, 0, &cs);
		for (int node = c->head; !rc && node >= 0; node = nd(m, node)->next) {
			struct me *me = &nd(m, node)->me;
			u16 shown = omcid_present_shown_id(me->class_id, me->instance);
			bool named = false;
			if (omcid_present_internal(me)) {
				if (cs.uploaded) {   /* (its getters, as without the model; its image dropped) */
					if (ctx)
						omcid_uni_refresh_me(ctx, m, me);
					me_image(ctx, m, me, data);
				}
				continue;
			}
			if (!omcid_me_uploaded(m, me))
				continue;
			if (ctx)
				omcid_uni_refresh_me(ctx, m, me);
			me_image(ctx, m, me, data);
			for (u32 i = 0; i < pl->nrecs && !rc; i++) {
				const struct omcid_upload_rec *r = &pl->recs[i];
				u32 f0 = m->copy_num;
				if (r->cls != me->class_id || r->inst != shown)
					continue;
				named = true;   /* (a RAW record names it too) */
				if (r->kind != OMCID_UPR_RAW && !(rc = plan_copy(m, me->class_id, me->instance, me->cls, data, r))) {
					snap_out(m, me, f0);   /* (a bound entity's record at its shown id, in its shown image) */
					rc = ptag_set(m, f0, i) ? 0 : -4;
				}
			}
			if (!named && !rc) {
				u32 f0 = m->copy_num, total = 0;
				if (!(rc = img_copy(m, me->class_id, me->instance, me->cls, data, &total))) {
					snap_out(m, me, f0);
					rc = ptag_set(m, f0, PTAG_TAIL(me->class_id, shown)) ? 0 : -4;
				}
			}
		}
	}
	if (rc)
		return copy_end(m, rc);
	for (u32 i = 1; i < m->copy_num; i++)   /* (stable: an ME's entries keep their order) */
		for (u32 k = i; k > 0 && g_ptag[k - 1u] > g_ptag[k]; k--) {
			struct mib_copy_entry t = *cp(m, k - 1u);
			u64 tt = g_ptag[k - 1u];
			*cp(m, k - 1u) = *cp(m, k);
			*cp(m, k) = t;
			g_ptag[k - 1u] = g_ptag[k];
			g_ptag[k] = tt;
		}
	copy_ext_count(m);
	return copy_end(m, 0);
}

int mib_copy_ex(struct omci_ctx *ctx, struct mib *m)
{
	s32 rem = 0;
	int rc;
	const struct omcid_upload_plan *pl = plan_in_force();
	omcid_present_upload_begin(ctx);   /*@ W1443 EA2: the snapshot carries the engine's ONU-ID as the default allocation's T-CONT's */
	if (pl) {
		rc = mib_copy_plan(ctx, m, pl);   /* the OEM's record list (none: the walk below, byte for byte) */ /*@ W1440 part S2 */
		omcid_present_upload_end();
		return rc;
	}
	m->copy_num = 0;
	m->copy_num_ext = 0;
	m->copy_expire_ms = 0;
	rc = walk_classes(ctx, m, &rem);
	if (!rc && omcid_present_active())
		copy_ext_count(m);
	omcid_present_upload_end();
	return copy_end(m, rc);
}

u32 mib_copy_latch(struct mib *m)
{
	(void)mib_copy_ex(NULL, m);
	return m->copy_num;
}

const struct mib_copy_entry *mib_copy_at(const struct mib *m, u32 index)
{
	return index < m->copy_num ? cp(m, index) : NULL;
}

void mib_copy_arm(struct omci_ctx *ctx, struct mib *m)
{
	m->copy_expire_ms = ctx && ctx->run.now_ms ? ctx->run.now_ms() + OMCID_COPY_TIMEOUT_MS : 0;
}

/* stock2 mib_copy_clean_timeout_handle 0x41fbc8: clear the list, timeout id 0, count 0 (the extended count is left) */
bool mib_copy_expire(struct mib *m, u64 now_ms)
{
	if (!m->copy_expire_ms || now_ms < m->copy_expire_ms)
		return false;
	m->copy_num = 0;
	m->copy_expire_ms = 0;
	copy_trim(m);   /* the grown entries given back with the snapshot */ /*@ W874 */
	return true;
}

/* extended upload-next (ITU-T G.988 A.2.16): the snapshot's consecutive entries of one ME form ONE reported ME record:
 * {attr_len(2), class(2), instance(2), OR of their masks(2), their values concatenated}; records are packed into
 * messages of OMCID_EXT_UPLOAD_BUDGET bytes (a record starts a new message when rem - size < 1); message seq's records
 * are written and its length (1966 - rem) returned; past the last message 0. */
u32 mib_upload_next_ext(const struct mib *m, u16 seq, u8 *out, u32 cap)
{
	s32 rem = OMCID_EXT_UPLOAD_BUDGET;
	u32 msg = 0, o = 0, i = 0;
	if (m->copy_num == 0)
		return 0;
	while (i < m->copy_num) {
		u16 cls = cp(m, i)->class_id, inst = cp(m, i)->instance;
		u32 j = i, sum = 0;
		s32 size;
		while (j < m->copy_num && cp(m, j)->class_id == cls && cp(m, j)->instance == inst)
			sum += cp(m, j++)->nvalues;
		size = (s32)sum + 8;
		if (rem - size < 1) {
			if (msg == seq)
				return (u32)(OMCID_EXT_UPLOAD_BUDGET - rem);
			msg++;
			rem = OMCID_EXT_UPLOAD_BUDGET;
		}
		rem -= size;
		if (msg == seq && o + (u32)size <= cap) {
			u16 mask = 0;
			u32 vo = o + 8;
			for (u32 k = i; k < j; k++) {
				memcpy(out + vo, cp(m, k)->values, cp(m, k)->nvalues);
				vo += cp(m, k)->nvalues;
				mask |= cp(m, k)->attr_mask;
			}
			out[o]     = (u8)(sum >> 8);  out[o + 1] = (u8)sum;
			out[o + 2] = (u8)(cls >> 8);  out[o + 3] = (u8)cls;
			out[o + 4] = (u8)(inst >> 8); out[o + 5] = (u8)inst;
			out[o + 6] = (u8)(mask >> 8); out[o + 7] = (u8)mask;
			o += (u32)size;
		}
		i = j;
	}
	return msg == seq ? (u32)(OMCID_EXT_UPLOAD_BUDGET - rem) : 0;
}
