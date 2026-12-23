/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_table.c — the table-attribute framework (PURE tier, host + mips) — TASKS #375, built with the VLAN group.
 *
 * Re-derived from STOCK2's omcid (md5 5a40144b, MIPS16e, base 0x400000); every VA below was read with
 * port_scoping/scripts/mips16_dis.py. 4.5.0 (external_repos/MrLenin_8311-lantiq-firmware/omcid/gpon_omci_onu-4.5.0/src/
 * omci_me_handlers.c get_action_handle / get_next_action_handle, omci_core.c me_tbl_copy_empty_get / me_tbl_copy_find) is
 * the structural reference; where stock2 differs it is followed and the site says CORRECTED.
 *
 *   Get 0x42a44c: pre-check 0x429630 (each requested attribute: absent -> exec bit; unreadable -> exec; OMCC-version check
 *     0x4086a0; the FIRST table attribute is THE table attribute, a second one -> exec) then, with a table attribute, the
 *     table get 0x429808 (no tbl_copy -> result 9 + exec = that bit; copy slot 0x409b94 busy -> result 6; tbl_copy (class
 *     +0x610) fails -> result 9 + exec = bit; 60 s timeout armed; result 0, mask = the table bit ONLY, value = the u32 size).
 *     Baseline: result@8, mask@9, size@11, opt@36, exec@38. Extended: result@10, mask@11, opt@13, exec@15, size@17, length 11.
 *     CORRECTED vs 4.5.0: the response mask is the table bit alone while the pre-check's exec/opt masks stay in the frame
 *     (4.5.0 returned at the table attribute with exec only on failure).
 *   Get-Next 0x42a6f0 -> 0x429944: exactly one attribute (else result 3), its copy must exist and be live (else 3), chunk
 *     seq * budget (29 baseline / 1963 extended), a zero or over-long chunk -> 3, the timeout re-armed. Baseline: result@8,
 *     the request mask echoed @9, data @11. Extended: content length < 4 -> result 1 / length 1; else result@10, mask@11,
 *     data @13, length = 3 + the data length — see OMCID-FIX(getnext ext len).
 *   Set-table 0x42a380 -> 0x42a288: baseline -> result 2; extended content < 2 -> result 1; exactly one attribute that exists
 *     and is a table (else 3), payload a whole number of rows (else 1), each row through me_attr_write 0x40b1d8 (a failing
 *     row -> 3, the earlier rows stay applied); response length 1 = the result.
 *   Set 0x42a154 -> core 0x429e24 (W723 §3.1 + 4.5.0 set_action_handle): absent/read-only attribute -> 9 + exec = mask;
 *     short content -> 1; nothing changed -> 0 WITHOUT the update; validate rc -> 1, a requested attribute rejected -> 3 +
 *     exec, another rejected -> 1; update rc -> 3 + exec = mask, MIB unchanged; else commit, 0. Response result@8, opt@9,
 *     exec@11 (group 1's dp_set layout).
 */
#include "omcid_table.h"
#include "omcid_rows.h"
#include "omcid_persona.h"   /* the persona OEM's answer to a Get with a table attribute and others */ /*@ TASKS #687 */
#include "base/base.h"
#include <stdio.h>
#include <string.h>

/* ============================================================================================ the copy store == */
/*@ DATA (stock2 timeout handler @0x429a6c and Get @0x42988c): a copy entry is {u16 class @0, u16 instance @2, u32 attr @4,
 * void *data @8, u32 data_size @12, u8 free_data @16, u32 timeout_id @20, u8 valid @24}; the timeout clears data, valid and
 * timeout_id but keeps the key. Ours keeps the data in-place (no heap) and the timeout as an expiry time. */
struct tbl_copy {
	u16 class_id;
	u16 instance;
	u8  attr;
	bool valid;
	bool armed;                  /* the 60-s timeout is pending (stock2: timeout_id @20 != 0) */
	u32 size;
	u64 expires;
	u8  *buf;                    /* the copy: data, or big's mapping */
	struct omcid_rows big;       /* a copy larger than data[] (the class's `need`), given back when the slot
	                              * expires, is reset or holds a copy that fits data[] again */ /*@ TASKS #648 (2) */
	u8  data[OMCID_TBL_COPY_MAX];
};
static struct tbl_copy copies[OMCID_TBL_COPY_NUM];
static u64 (*tbl_now)(void);

void omci_tbl_clock_set(u64 (*now_ms)(void)) { tbl_now = now_ms; }

/*@ stock2 0x409394 tbl_copy_init (omci_init @0x408488): memset(ctx+1348, 0, 164) — the five 28-byte copy entries
 * (1348..1487) and the lock word block, then the copies' lock initialised at ctx+1488. Ours: the array zeroed at the
 * MIB build (the vlan group's reset with no ctx); the lock is the framework's (one loop) */
void omci_tbl_copy_reset(void)
{
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM; i++)
		omcid_rows_free(&copies[i].big);
	memset(copies, 0, sizeof copies);
}

/*@ the lazy form of stock's 60-s timeout event (handler 0x429a6c): the copy its key finds (0x409cdd: keyed AND valid) turns
 * invalid, data freed, timeout id 0, the key kept (DATA: @0x429ab0-0x429aca). Only a copy whose timeout is PENDING expires: a
 * slot handed out without one — a failed copy in a slot that held no pending timeout (W878) — stays valid until it is
 * reused or evicted, as in stock2. */
static void tbl_expire(void)
{
	u64 now;
	if (!tbl_now)
		return;
	now = tbl_now();
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM; i++)
		if (copies[i].valid && copies[i].armed && now >= copies[i].expires) {
			copies[i].valid = false;
			copies[i].armed = false;
			copies[i].size = 0;
			omcid_rows_free(&copies[i].big);
		}
}

/*@ the timeout (re-)armed: stock2 removes the pending one (0x410545) and adds 60000 ms (0x41045d) — Get @0x4298c0-0x4298e6,
 * Get-Next @0x4299f8-0x429a1c, each on its success arm only */
static void tbl_arm(struct tbl_copy *c)
{
	c->armed = tbl_now != NULL;
	c->expires = tbl_now ? tbl_now() + OMCID_TBL_COPY_TIMEOUT_MS : 0;
}

/*@ stock2 me_tbl_copy_empty_get @0x409b94 (= 4.5.0 omci_core.c l.1127-1220; re-read W878): three walks of the 5 entries
 * (28 B each from ctx+1348, `cmpi v0,5` @0x409c0e / @0x409c56 / @0x409cbc) — the slot already keyed (class @1348, instance
 * @1350, attr @1352; valid or not) is reused, its pending timeout LEFT armed (no remove on that arm, @0x409bea-0x409c0a); else
 * the first invalid one (valid @1372 == 0 — its timeout id is already 0); else the first valid one, its timeout removed
 * (0x410545 @0x409c7a). Each sets the key, size 0, data freed, valid 1. Never fails with 5 slots (the -4 tail @0x409cc2 is
 * unreachable). Nothing else in stock2 touches the entries but tbl_copy_init 0x409394 at omci_init: a Delete or a MIB reset
 * leaves them (DATA: the only readers of ctx+1348..1487 are 0x409b94 / 0x409cdc, W878 §1). */
static struct tbl_copy *tbl_slot(u16 class_id, u16 instance, u8 attr)
{
	struct tbl_copy *c = NULL;
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)
		if (copies[i].class_id == class_id && copies[i].instance == instance && copies[i].attr == attr)
			c = &copies[i];
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)
		if (!copies[i].valid)
			c = &copies[i];   /* (its timeout is not pending: only tbl_expire makes a slot invalid, and it disarms) */
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)
		if (copies[i].valid) {
			c = &copies[i];
			c->armed = false;   /* evicted: its timeout removed */
		}
	if (c) {
		c->class_id = class_id;
		c->instance = instance;
		c->attr = attr;
		c->size = 0;
		c->valid = true;
	}
	return c;
}

/* the buffer a copy of `need` bytes is made in: the slot's static data when it fits (a mapping the slot held is given back),
 * else its mapping grown to need under the memory floor (omcid_rows.h); NULL = refused. *cap = the buffer's size. */
static u8 *copy_buf(struct tbl_copy *c, u32 need, u32 *cap)
{
	char what[40];
	if (need <= sizeof c->data) {
		omcid_rows_free(&c->big);
		*cap = sizeof c->data;
		return c->data;
	}
	snprintf(what, sizeof what, "ME %u 0x%04x attribute %u copy", (unsigned)c->class_id, (unsigned)c->instance,
		 (unsigned)c->attr);
	if (omcid_rows_fit(&c->big, need, what) != 0)
		return NULL;
	*cap = c->big.bytes;
	return c->big.p;
}

/*@ stock2 me_tbl_copy_find @0x409cdc (= 4.5.0 l.1222-1251): the keyed slot, only while valid */
static struct tbl_copy *tbl_find(u16 class_id, u16 instance, u8 attr)
{
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM; i++)
		if (copies[i].class_id == class_id && copies[i].instance == instance && copies[i].attr == attr)
			return copies[i].valid ? &copies[i] : NULL;
	return NULL;
}

const struct me_attr *omci_tbl_attr(const struct me_class *cls, u8 number)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == number)
			return &cls->attrs[i];
	return NULL;
}


static void put32(struct omci_rsp *rsp, u32 v)
{
	omci_rsp_put_be16(rsp, (u16)(v >> 16));
	omci_rsp_put_be16(rsp, (u16)v);
}

/*@ the extended "short request" answer every handler here shares (DATA: Get @0x42a5c0, Get-Next @0x42a784, Set-table
 * @0x42a3d4: content length 1, result 1) */
static enum omci_result short_ext(struct omci_rsp *rsp)
{
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
	return OMCI_MR_PROC_ERR;
}

/* ======================================================================================================= Get == */
/*@ the table attribute stock2's Get takes the TABLE path for (the pre-check 0x429630 below: the first valid, readable, supported
 * table attribute of the mask), 0 = none — then 0x42a44c calls 0x429808 and NO attribute getter runs (DATA: `beqz v1` @0x42a4c0
 * on the pre-check's table attribute; get_handle_helper 0x429aec @0x42a578 only on the other arm). For the classes whose Get
 * hook would otherwise read the driver (ME 281's op-state, W874). */
u8 omci_tbl_get_attr(struct mib *mib, const struct me *me, u16 mask)
{
	const struct me_class *cls = me->cls;
	const u16 valid = mib ? omcid_me_valid_mask(mib, cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = omci_attr_bit(n);
		const struct me_attr *at;
		struct omcid_attr_shown sh;
		if (!(mask & bit))
			continue;
		at = omci_tbl_attr(cls, n);
		if (!at || !(valid & bit))
			continue;
		omcid_attr_shown(mib, cls, n, &sh);   /* what the OLT is shown */ /*@ W1342; TASKS #782 */
		if (!sh.defined || !sh.readable)
			continue;
		if (cls->tbl && (cls->tbl->tbl_mask & bit))
			return n;
	}
	return 0;
}

enum omci_result omci_tbl_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct me_class *cls = me->cls;
	u16 mask, exec = 0, opt = 0, mask_rsp = 0;
	u8 tattr = 0, result = OMCI_MR_OK;
	u32 size = 0, cap = 0;

	if (req->extended && req->content_len < 2)
		return short_ext(rsp);
	if (req->content_len < 2)
		return OMCI_MR_PARAM_ERR;
	mask = get_be16(req->content);
	/*@ the pre-check (DATA: 0x429630): an attribute the validity getter 0x40ac94 refuses — absent, not supported (prop
	 * 0x100) or outside the session's OMCC version (0x4086a0: 310's service package table has mask 0x300, so at stock2's
	 * default -o 160 a Get of it answers 1; ours makes it valid at every version, OMCID-FIX(me310 a6 at any omcc) in
	 * omcid_me_valid_mask) — or one not readable is flagged and is never the table attribute (@0x429656 / @0x4296b0); with no
	 * table attribute left the non-table core answers (omci_generic_get, the same pre-check) */
	const u16 valid = mib ? omcid_me_valid_mask(mib, cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = omci_attr_bit(n);
		const struct me_attr *at;
		struct omcid_attr_shown sh;
		if (!(mask & bit))
			continue;
		at = omci_tbl_attr(cls, n);
		if (at && (valid & bit))
			omcid_attr_shown(mib, cls, n, &sh);   /* what the OLT is shown */ /*@ W1342; TASKS #782 */
		if (!at || !(valid & bit) || !sh.defined || !sh.readable) {
			exec |= bit;
			continue;
		}
		if (cls->tbl && (cls->tbl->tbl_mask & bit)) {
			if (tattr == 0)
				tattr = n;
			else
				exec |= bit;   /*@ a second table attribute (DATA: @0x4296a8 bnez -> 0x4296b0) */
		}
	}
	if (tattr == 0)
		return omci_generic_get(ctx, mib, me, req, rsp);   /* the non-table core 0x429aec is the base group's */

	/* the table get (DATA: 0x429808) */
	tbl_expire();
	if (!cls->tbl->copy) {
		result = OMCI_MR_ATTR_FAILED;
		exec = omci_attr_bit(tattr);
	} else {
		struct tbl_copy *c = tbl_slot(me->class_id, me->instance, tattr);
		if (!c) {
			result = OMCI_MR_DEVICE_BUSY;   /*@ unreachable with 5 slots (stock: result 6 @0x42986a) */
		} else if (!(c->buf = copy_buf(c, cls->tbl->need ? cls->tbl->need(ctx, me, tattr) : 0u, &cap)) ||
			   cls->tbl->copy(ctx, mib, me, tattr, c->buf, cap, &c->size) != OMCI_MR_OK || c->size > cap) {
			/*@ (no buffer: stock2's tbl_copy malloc failure, -4 @0x41d1cc -> the same result 9). The slot STAYS valid
			 * with size 0 and its timeout as empty_get left it — no remove, no add on this arm (@0x4298a4-0x4298bc ->
			 * 0x429877): a Get-Next of it answers 3 (size 0), and it is evicted as a valid copy (W878) */
			c->size = 0;
			result = OMCI_MR_ATTR_FAILED;
			exec = omci_attr_bit(tattr);
		} else {
			tbl_arm(c);
			mask_rsp = omci_attr_bit(tattr);
			size = c->size;
		}
	}
	/*@ TASKS #687 (W1064): the persona's OEM answers a Get naming the table attribute AND others with every one, in attribute
	 * order, the table's size (4 bytes) in its place — the FGW6's Get 171 mask 0x4400 (W1062 #771): result 0, mask 0x4400,
	 * attribute 2 then the size. stock2's (here, without a persona): the table attribute alone, the others dropped */
	if (result == OMCI_MR_OK && !req->extended && omcid_persona_slot(OMCID_POL_TABLE_WITH_OTHERS) == OMCID_TW_ALL &&
	    (mask & (u16)~mask_rsp & (u16)~exec)) {
		u8 vals[OMCI_BASELINE_GET_VALUES_MAX];
		u32 nv = 0;
		u16 am = 0;
		for (u8 n = 1; n <= 16; n++) {
			u16 bit = omci_attr_bit(n);
			const struct me_attr *at = omci_tbl_attr(cls, n);
			u32 sz = n == tattr ? 4u : at ? at->size : 0u;
			if (!(mask & bit) || (exec & bit) || !at || nv + sz > sizeof vals)
				continue;
			if (n == tattr) {
				vals[nv] = (u8)(size >> 24);
				vals[nv + 1] = (u8)(size >> 16);
				vals[nv + 2] = (u8)(size >> 8);
				vals[nv + 3] = (u8)size;
			} else {
				memcpy(vals + nv, me->data + at->offset, sz);
			}
			nv += sz;
			am |= bit;
		}
		omci_rsp_put_u8(rsp, result);
		omci_rsp_put_be16(rsp, am);
		omci_rsp_put_bytes(rsp, vals, nv);
		{
			static const u8 zero[OMCI_BASELINE_GET_VALUES_MAX];
			omci_rsp_put_bytes(rsp, zero, OMCI_BASELINE_GET_VALUES_MAX - nv);
		}
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		return (enum omci_result)result;
	}
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, mask_rsp);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		put32(rsp, size);
	} else {
		static const u8 zero[21];
		put32(rsp, size);
		omci_rsp_put_bytes(rsp, zero, sizeof zero);   /*@ values 7..27 (stock memset rsp+15, 21 @0x42a4c8) */
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
	return (enum omci_result)result;
}

/* ================================================================================================== Get-Next == */
enum omci_result omci_tbl_get_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask, seq;
	u8 attr = 0, result = OMCI_MR_OK;
	u32 cap = req->extended ? OMCID_TBL_NEXT_EXTENDED : OMCID_TBL_NEXT_BASELINE;
	u32 size = 0;
	const u8 *src = NULL;
	struct tbl_copy *c;
	(void)ctx; (void)mib;

	if (req->content_len < 4) {
		if (req->extended)
			return short_ext(rsp);
		return OMCI_MR_PARAM_ERR;   /* unreachable: a baseline content is 32 bytes */
	}
	mask = get_be16(req->content);
	seq = get_be16(req->content + 2);
	/*@ exactly one attribute (DATA: the 1..16 scan @0x42996e-0x4299a4: a second set bit or none -> result 3) */
	for (u8 n = 1; n <= 16; n++)
		if (mask & omci_attr_bit(n)) {
			if (attr) {
				attr = 0xff;
				break;
			}
			attr = n;
		}
	tbl_expire();
	c = (attr && attr != 0xff) ? tbl_find(me->class_id, me->instance, attr) : NULL;
	if (!c) {
		result = OMCI_MR_PARAM_ERR;
	} else {
		/*@ DATA @0x4299c0-0x4299dc: offset = seq * budget; a full chunk when it fits, else the remainder, which must be
		 * 1..budget (an offset at or past the end leaves 0 or wraps — both refused). u64 so a large seq cannot wrap. */
		u64 off = (u64)seq * cap;
		if (off + cap <= c->size)
			size = cap;
		else if (off < c->size)
			size = (u32)(c->size - off);
		if (size == 0) {
			result = OMCI_MR_PARAM_ERR;
		} else {
			src = c->buf + off;
			tbl_arm(c);   /*@ the timeout re-armed (DATA: remove @0x4299fa, add @0x429a1c) */
		}
	}
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, mask);   /*@ the request mask echoed (DATA: sb rsp+9/10 @0x42a76e / @0x42a7d6) */
	if (src)
		omci_rsp_put_bytes(rsp, src, size);
	/*@ OMCID-FIX(getnext ext len) — a stock2 defect NOT copied: on the extended path the helper reports the copy's TOTAL
	 * size, not the chunk it copied (`lw v0,12(v0)` = data_size @0x4299f2, stored through the size pointer), and the
	 * handler frames 3 + that (@0x42a7da-0x42a7ee). For a table up to 1963 bytes the two are equal (every table this omcid
	 * serves today); a longer one would claim more bytes than the chunk and send the stale rest of the buffer. Ours frames
	 * 3 + the chunk. Baseline is a fixed frame either way. (A DEVIATIONS §G row is due when our omcid ships.) */
	return (enum omci_result)result;
}

/* ======================================================================================================= Set == */
static void set_rsp(struct omci_rsp *rsp, u8 result, u16 exec)
{
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, 0);      /* optional-attribute mask: no class here declares an unsupported optional attribute */
	omci_rsp_put_be16(rsp, exec);
}

/* stage the attributes named by mask from values (vlen bytes) over a copy of me->data; DATA shape 4.5.0 me_data_fetch */
static bool stage_values(const struct me *me, u16 mask, const u8 *values, u32 vlen, u8 *stage)
{
	u32 cur = 0;
	memcpy(stage, me->data, OMCID_ME_DATA_MAX);
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at;
		if (!(mask & omci_attr_bit(n)))
			continue;
		at = omci_tbl_attr(me->cls, n);
		if (!at || cur + at->size > vlen)
			return false;
		memcpy(stage + at->offset, values + cur, at->size);
		cur += at->size;
	}
	return true;
}

/* validate + update + commit, shared by Set and each Set-table row. Returns the result byte; *exec = the execution mask. */
static u8 apply(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *stage, u16 mask, u16 *exec, bool skip_same,
		u16 *vexec)
{
	const struct me_class *cls = me->cls;
	u16 held = me->held;
	*exec = 0;
	/*@ DATA: is_data_updated false -> result 0, no me_update (@0x429f40-0x429f60). The framework's omcid_me_changed is that
	 * function (0x40af44): a TABLE attribute always counts as changed (@0x40af90) — a re-sent identical row still reaches
	 * the update (framework merge 2026-10-13; this loop had memcmp'd table attributes too) */
	if (skip_same && omcid_me_changed(me, stage, mask) == 0)
		return OMCI_MR_OK;
	/*@ DATA (2026-10-14): the Set core tests the validate's return (rc -> 1, @0x429f76) and then only the REQUESTED
	 * attributes of its execution mask (@0x429f8c-0x429f94); a Set-table row's me_data_write ignores the return and tests
	 * the row's attribute the same way (@0x40b06e-0x40b076). An attribute outside the mask failing is not an error (the
	 * 4.5.0 CMD_ERROR for it, which this kept, is not stock2's) */
	if (omcid_class_validate(cls)) {
		u16 v = 0;
		if (omcid_class_validate(cls)(mib, me, stage, &v) != OMCI_MR_OK && skip_same)
			return OMCI_MR_PROC_ERR;
		if (v & mask) {
			*exec = (u16)(v & mask);
			if (vexec)
				*vexec = v;     /* the validate's whole execution mask (the Set answer's optional mask) */
			return OMCI_MR_PARAM_ERR;
		}
	}
	me->held &= (u16)~mask;
	/* me_update with the staged image: a class's update_ex (the framework hook, omcid.h) or the table framework's own */
	if (cls->update_ex ? cls->update_ex(ctx, mib, me, stage, mask) != OMCI_MR_OK
			   : (cls->tbl && cls->tbl->update && cls->tbl->update(ctx, mib, me, stage, mask) != 0)) {
		me->held = held;
		*exec = mask;
		return OMCI_MR_PARAM_ERR;
	}
	memcpy(me->data, stage, OMCID_ME_DATA_MAX);
	return OMCI_MR_OK;
}

enum omci_result omci_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, exec = 0, vexec = 0xFFFFu;
	u8 result;
	enum omci_result r;

	/*@ the length and permission checks first, over every requested attribute (the shared front, omcid_me_base.c: class
	 * masks @+0x658 tested @0x429e5a..: invalid, not supported, not writable -> 9 with exec = the whole mask) */
	if (!omcid_set_perm(mib, me, req, rsp, &mask, &r))
		return r;
	if (!stage_values(me, mask, req->content + 2, (u32)req->content_len - 2u, stage)) {
		set_rsp(rsp, OMCI_MR_PROC_ERR, 0);   /*@ DATA: the fetch 0x40a9d4 failing -> result 1 (@0x429f1e) */
		return OMCI_MR_PROC_ERR;
	}
	result = apply(ctx, mib, me, stage, mask, &exec, true, &vexec);
	/*@ a validate refusal answers opt = ~(its execution mask) & the not-supported mask (@0x429f9a-0x429fb0); otherwise 0 */
	omcid_set_rsp(rsp, (enum omci_result)result, result == OMCI_MR_PARAM_ERR ? (u16)(~vexec & omcid_me_nsup_mask(mib, me->cls)) : 0,
		      exec);
	if (result == OMCI_MR_OK)
		mib_data_sync_bump(mib);   /* 4.5.0 action thread l.818-822: a successful Create/Delete/Set bumps the sync */
	return (enum omci_result)result;
}

/* ================================================================================================= Set-table == */
enum omci_result omci_tbl_set_table(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct me_attr *at;
	u16 mask, exec;
	u8 attr = 0, result = OMCI_MR_OK;
	u32 left, size;
	const u8 *row;

	if (!req->extended) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_NOT_SUPPORTED);   /*@ DATA: baseline -> result 2 (@0x42a3c2) */
		return OMCI_MR_NOT_SUPPORTED;
	}
	if (req->content_len < 2)
		return short_ext(rsp);
	mask = get_be16(req->content);
	/*@ exactly one attribute (DATA: the LSB-first scan @0x42a2aa-0x42a2ca; two set bits or none -> attribute 0) */
	for (u8 n = 1; n <= 16; n++)
		if (mask & omci_attr_bit(n)) {
			if (attr) {
				attr = 0;
				break;
			}
			attr = n;
		}
	at = attr ? omci_tbl_attr(me->cls, attr) : NULL;
	if (!at || !me->cls->tbl || !(me->cls->tbl->tbl_mask & omci_attr_bit(attr)) || at->size == 0) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);   /*@ DATA: absent or not a table -> result 3 (@0x42a2d8/0x42a2f6) */
		return OMCI_MR_PARAM_ERR;
	}
	size = (u32)req->content_len - 2u;
	if (size > OMCID_TBL_SET_TABLE_MAX)
		size = OMCID_TBL_SET_TABLE_MAX;
	if (size % at->size) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);    /* DATA: "Received malformed SET table message", result 1 */
		return OMCI_MR_PROC_ERR;
	}
	/*@ each row through me_attr_write (DATA: 0x40b1d8 per row @0x42a340; a failure -> result 3 and the loop stops, the
	 * earlier rows applied). INFERENCE: me_attr_write = the staged validate + update + commit of that one attribute (its
	 * body 0x40afd8 was not re-decoded); the data-sync is not bumped for action 29 (4.5.0 bumps for 4/6/8 only). */
	for (left = size, row = req->content + 2; left; left -= at->size, row += at->size) {
		u8 stage[OMCID_ME_DATA_MAX];
		memcpy(stage, me->data, sizeof stage);
		memcpy(stage + at->offset, row, at->size);
		if (apply(ctx, mib, me, stage, omci_attr_bit(attr), &exec, false, NULL) != OMCI_MR_OK) {
			result = OMCI_MR_PARAM_ERR;
			break;
		}
	}
	omci_rsp_put_u8(rsp, result);
	return (enum omci_result)result;
}
