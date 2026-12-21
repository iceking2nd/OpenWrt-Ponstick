/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_alarm.c — the alarm group's tests: alarms, AVCs, ARC, Get-all-alarms, the driver-event map.
 * Every expectation is stock2's behaviour as decoded in omcid_alarm.c (the VA is cited there). Each test builds its own
 * ctx + MIB (env()); the classes the alarm module acts on but that this worktree does not register (ANI-G 263, PPTP
 * Ethernet UNI 11, Ethernet PMHD 24) are inserted into that MIB from model-derived test tables — or the registered
 * class is used when another group provides it (same model offsets). The outbound seam is captured (ncap). */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omng_mem.h"      /* OMNG_MEM_FLOOR_KB (t_w874_mib) */
#include "omcid_rows.h"    /* omcid_rows_mem_set (t_w874_mib) */
#include "omcid_alarm.h"
#include "omcid_uni.h"      /* struct lan_port_cfg_751: the init scenario's LAN port (lan_issue) */
#include "crc32/crc32.h"
#include <string.h>
#include <errno.h>

/* ---- the outbound-notification capture --------------------------------------------------------------------- */
#define NCAP_MAX 64u
static struct {
	u32 n;                       /* frames issued */
	int rc;                      /* what the hook returns */
	u32 len[NCAP_MAX];
	u8  f[NCAP_MAX][OMCI_FRAME_MAX];
} ncap;

static int ncap_hook(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	if (ncap.n < NCAP_MAX) {
		ncap.len[ncap.n] = len;
		memcpy(ncap.f[ncap.n], frame, len < OMCI_FRAME_MAX ? len : OMCI_FRAME_MAX);
	}
	ncap.n++;
	return ncap.rc;
}

/* the last captured frame */
static const u8 *last(void) { return ncap.n && ncap.n <= NCAP_MAX ? ncap.f[ncap.n - 1] : NULL; }
static u32 last_len(void) { return ncap.n && ncap.n <= NCAP_MAX ? ncap.len[ncap.n - 1] : 0; }

/* ---- test classes (attribute {number, size, offset, R, W} from omci-utils-ng/src/omcid/me_desc/omcid751_me.json) ---- */
static const struct me_attr t_anig_attrs[] = {
	{  1, 1,  0, 1, 0, "SR indication" },          {  2, 2,  1, 1, 0, "Total T-CONT number" },
	{  3, 2,  3, 1, 1, "GEM block length" },       {  4, 1,  5, 1, 0, "Piggyback DBA reporting" },
	{  5, 1,  6, 1, 0, "Whole ONT DBA reporting" },{  6, 1,  7, 1, 1, "SF threshold" },
	{  7, 1,  8, 1, 1, "SD threshold" },           {  8, 1,  9, 1, 1, "ARC" },
	{  9, 1, 10, 1, 1, "ARC interval" },           { 10, 2, 11, 1, 0, "Optical signal level" },
	{ 11, 1, 13, 1, 1, "Lower optical threshold" },{ 12, 1, 14, 1, 1, "Upper optical threshold" },
	{ 13, 2, 15, 1, 0, "ONT response time" },      { 14, 2, 17, 1, 0, "Transmit optical level" },
	{ 15, 1, 19, 1, 1, "Lower transmit power thr" },{ 16, 1, 20, 1, 1, "Upper transmit power thr" },
};
static const struct me_attr t_pptp_attrs[] = {
	{  1, 1,  0, 1, 1, "Expected type" },          {  2, 1,  1, 1, 0, "Sensed type" },
	{  3, 1,  2, 1, 1, "Auto detection config" },  {  4, 1,  3, 1, 1, "Ethernet loopback config" },
	{  5, 1,  4, 1, 1, "Administrative state" },   {  6, 1,  5, 1, 0, "Operational state" },
	{  7, 1,  6, 1, 0, "Configuration ind" },      {  8, 2,  7, 1, 1, "Max frame size" },
	{  9, 1,  9, 1, 1, "DTE or DCE ind" },         { 10, 2, 10, 1, 1, "Pause time" },
	{ 11, 1, 12, 1, 1, "Bridged or IP ind" },      { 12, 1, 13, 1, 1, "ARC" },
	{ 13, 1, 14, 1, 1, "ARC interval" },           { 14, 1, 15, 1, 1, "PPPoE filter" },
	{ 15, 1, 16, 1, 1, "Power control" },
};
static const struct me_attr t_pmhd_attrs[] = {
	{ 1, 1, 0, 1, 0, "Interval end time" }, { 2, 2, 1, 1, 1, "Threshold data 1/2 id" }, { 3, 4, 3, 1, 0, "FCS errors" },
};
static const struct me_class t_anig = {
	.class_id = 263, .name = "ANI-G(test)", .attrs = t_anig_attrs, .nattr = (u8)ARRAY_LEN(t_anig_attrs),
	.data_size = 21, .actions = { [OMCI_ACT_GET] = omci_generic_get },
};
static const struct me_class t_pptp = {
	.class_id = 11, .name = "PPTP-Eth-UNI(test)", .attrs = t_pptp_attrs, .nattr = (u8)ARRAY_LEN(t_pptp_attrs),
	.data_size = 17, .actions = { [OMCI_ACT_GET] = omci_generic_get },
};
static const struct me_class t_pmhd = {
	.class_id = 24, .name = "Ethernet-PMHD(test)", .attrs = t_pmhd_attrs, .nattr = (u8)ARRAY_LEN(t_pmhd_attrs),
	.data_size = 7, .actions = { [OMCI_ACT_GET] = omci_generic_get },
};

/* insert cls into this MIB's class array (sorted) unless a group already registered that class id */
static void ensure_class(struct mib *m, const struct me_class *cls)
{
	u32 at = 0;
	if (mib_class_lookup(m, cls->class_id) || m->nclass >= OMCID_MIB_CLASSES)
		return;
	while (at < m->nclass && m->classes[at].class_id < cls->class_id)
		at++;
	for (u32 i = m->nclass; i > at; i--)
		m->classes[i] = m->classes[i - 1];
	m->classes[at].class_id = cls->class_id;
	m->classes[at].cls = cls;
	m->classes[at].head = -1;
	m->nclass++;
}

static struct mib g_mib;
static struct omci_ctx g_ctx;
static struct cap g_cap;
#define T0 1000u   /* the test clock's origin (ms) */

static void env(void)
{
	mib_init(&g_mib);                     /* runs every group's reset hook with ctx NULL: the alarm state is empty */
	cap_ctx(&g_ctx, &g_mib, &g_cap);
	portmap_set(&g_ctx, OMCID_GPE_MAX_UNI, NULL);   /* the driver's map the link events read (omci_api_init_seq's) */
	ensure_class(&g_mib, &t_anig);
	ensure_class(&g_mib, &t_pptp);
	ensure_class(&g_mib, &t_pmhd);
	memset(&ncap, 0, sizeof ncap);
	omcid_notify_hook_set(ncap_hook);
	omcid_alarm_tick(&g_ctx, T0);
}

static struct me *mk(u16 cls, u16 inst)
{
	struct me *me = mib_me_find(&g_mib, cls, inst);
	return me ? me : mib_me_create(&g_mib, cls, inst, NULL);
}


/* build an extended (0x0B) request into buf; returns its length */
static u32 mk_ext(u8 *buf, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content, u16 clen)
{
	u32 crc;
	set_be16(buf, tci);
	buf[2] = (u8)(action | OMCI_MT_AR);
	buf[3] = OMCI_DEV_EXTENDED;
	set_be16(buf + 4, cls);
	set_be16(buf + 6, inst);
	set_be16(buf + 8, clen);
	if (clen)
		memcpy(buf + 10, content, clen);
	crc = crc32_aal5(buf, 10u + clen);
	buf[10 + clen] = (u8)(crc >> 24); buf[11 + clen] = (u8)(crc >> 16);
	buf[12 + clen] = (u8)(crc >> 8);  buf[13 + clen] = (u8)crc;
	return 14u + clen;
}

/* run one action handler on a wire request; the finalized response is parsed into *rm (its MIC re-validated) */
static u8 g_rspbuf[OMCI_FRAME_MAX];
static u32 run_action(me_action_fn fn, struct me *me, const u8 *req, u32 len, struct omci_msg *rm)
{
	static struct omci_rsp r;
	struct omci_msg m;
	u32 n = 0;
	if (omci_parse(req, len, &m) != 0)
		return 0;
	omci_rsp_start(&r, &m);
	(void)fn(&g_ctx, &g_mib, me, &m, &r);
	if (omci_rsp_finalize(&r, g_rspbuf, sizeof g_rspbuf, &n) != 0)
		return 0;
	if (omci_parse(g_rspbuf, n, rm) != 0)
		return 0;
	return n;
}

/* an OLT Set of the attributes in mask, carrying vals[0..n) in attribute order, through the daemon's own path (msg_handle: the
 * class's validate, the store, its update — each ARC class's update re-runs arc_interval_set itself). Like the OLT's, a Set
 * that changes nothing runs no update (stock2's is_data_updated, dp_set). Returns the answer's result (0xff: no answer).
 * until then the tests drove a test-only "ARC Set action" no class table used, after storing the values by
 * hand. */ /*@ W906 (W901 F5) */
static u8 olt_set(struct me *me, u16 mask, const u8 *vals, u32 n)
{
	static u16 tci = 0x0400;
	u8 q[OMCI_BASELINE_LEN], c[OMCI_BASELINE_CONTENT], rsp[OMCI_FRAME_MAX];
	struct omci_msg rm;
	u32 len;
	if (n + 2u > sizeof c)
		return 0xff;
	set_be16(c, mask);
	memcpy(c + 2, vals, n);
	(void)mk_req(q, tci++, OMCI_ACT_SET, me->class_id, me->instance, c, 2u + n);
	len = (u32)msg_handle(&g_ctx, &g_mib, q, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	if (!len || omci_parse(rsp, len, &rm) != 0)
		return 0xff;
	return rm.content[0];
}

static u32 gaa(u8 mode, bool ext, struct omci_msg *rm)
{
	u8 q[OMCI_FRAME_MAX];
	u32 len;
	if (ext)
		len = mk_ext(q, 0x0101, OMCI_ACT_GET_ALL_ALARMS, 2, 0, &mode, 1);
	else
		len = (u32)mk_req(q, 0x0101, OMCI_ACT_GET_ALL_ALARMS, 2, 0, &mode, 1);
	return run_action(omcid_alarm_action_get_all_alarms, mib_me_find(&g_mib, 2, 0), q, len, rm);
}

static u32 gaa_next(u16 seq, bool ext, struct omci_msg *rm)
{
	u8 q[OMCI_FRAME_MAX], c[2];
	u32 len;
	set_be16(c, seq);
	if (ext)
		len = mk_ext(q, 0x0102, OMCI_ACT_GET_ALL_ALARMS_NEXT, 2, 0, c, 2);
	else
		len = (u32)mk_req(q, 0x0102, OMCI_ACT_GET_ALL_ALARMS_NEXT, 2, 0, c, 2);
	return run_action(omcid_alarm_action_get_all_alarms_next, mib_me_find(&g_mib, 2, 0), q, len, rm);
}

static void ev_words(u8 *b, u32 n, const u32 *w)
{
	for (u32 i = 0; i < n; i++) {
		b[4 * i] = (u8)(w[i] >> 24); b[4 * i + 1] = (u8)(w[i] >> 16);
		b[4 * i + 2] = (u8)(w[i] >> 8); b[4 * i + 3] = (u8)w[i];
	}
}

static bool alarm_on(struct me *me, u8 a)
{
	bool on = false;
	return omcid_alarm_get(&g_ctx, me, a, &on) == 0 && on;
}

/* ============================================================================================ the Alarm message */
static void t_alarm_baseline(void)
{
	struct me *ani;
	struct omci_msg m;
	const u8 *f;
	env();
	ani = mk(263, 0x8001);
	expect(ani != NULL, "alarm: ANI-G 0x8001 created");
	expect(omcid_alarm_set(&g_ctx, ani, 3, true) == 0 && ncap.n == 1, "alarm: raising SD (3) sends one frame");
	f = last();
	expect(f && last_len() == OMCI_BASELINE_LEN && omci_parse(f, last_len(), &m) == 0,
	       "alarm: a 48-byte baseline frame whose MIC validates");
	expect(f && get_be16(f) == 0 && f[2] == OMCID_MT_ALARM && f[3] == OMCI_DEV_BASELINE &&
	       get_be16(f + 4) == 263 && get_be16(f + 6) == 0x8001, "alarm: TCI 0, MT 0x10 (no AR/AK/DB), dev 0x0A, 263/0x8001");
	expect(f && f[8] == 0x10, "alarm: alarm 3 = bit 0x10 of bitmap byte 0 (MSB first)");
	{
		bool zero = true;
		for (u32 i = 9; f && i < 39; i++)
			if (f[i])
				zero = false;
		expect(zero, "alarm: the rest of the bitmap and bytes 36..38 are zero");
	}
	expect(f && f[39] == 1, "alarm: the sequence number (1) is byte 39");
	expect(f && get_be32(f + 40) == 0x28, "alarm: the baseline trailer 00 00 00 28");
	expect(omcid_alarm_set(&g_ctx, ani, 3, true) == 0 && ncap.n == 1, "alarm: the same state again sends nothing");
	expect(omcid_alarm_set(&g_ctx, ani, 0, true) == 0 && ncap.n == 2 && last()[8] == 0x90 && last()[39] == 2,
	       "alarm: a second alarm carries the whole bitmap (0x90), seq 2");
	expect(omcid_alarm_set(&g_ctx, ani, 3, false) == 0 && ncap.n == 3 && last()[8] == 0x80 && last()[39] == 3,
	       "alarm: a clear is reported with the bit gone, seq 3");
	expect(omcid_alarm_set(&g_ctx, ani, 223, true) == 0 && last()[8 + 27] == 0x01, "alarm: alarm 223 = byte 27 bit 0");
	expect(omcid_alarm_set(&g_ctx, ani, 224, true) == -ERANGE && ncap.n == 4, "alarm: alarm 224 is out of range");
	expect(alarm_on(ani, 0) && !alarm_on(ani, 3) && alarm_on(ani, 223), "alarm: omcid_alarm_get reads the bitmap");
	expect(omcid_alarm_set(&g_ctx, mib_me_find(&g_mib, 257, 0), 0, true) == -EINVAL && ncap.n == 4,
	       "alarm: a class without an alarm bitmap (ONU2-G) is refused, nothing sent");
	expect(omcid_alarm_set_by_id(&g_ctx, 263, 0x8002, 0, true) == -ENOENT, "alarm: by-id on an absent instance");
	ncap.rc = -EIO;
	expect(omcid_alarm_set(&g_ctx, ani, 5, true) == -EIO, "alarm: the seam's error is returned");
	ncap.rc = 0;
	expect(g_mib.lock.depth == 0, "alarm: no MIB lock left held");
}

static void t_alarm_seq_wrap(void)
{
	struct me *ani;
	u8 seen0 = 0;
	env();
	ani = mk(263, 0x8001);
	for (u32 i = 0; i < 255; i++)
		(void)omcid_alarm_set(&g_ctx, ani, 0, (i & 1u) == 0);
	expect(omcid_alarm_seq_get() == 255, "seq: 255 notifications -> 255");
	(void)omcid_alarm_set(&g_ctx, ani, 1, true);
	expect(omcid_alarm_seq_get() == 1, "seq: 255 wraps to 1, never 0");
	for (u32 i = 0; i < NCAP_MAX && i < ncap.n; i++)
		if (ncap.f[i][39] == 0)
			seen0++;
	expect(seen0 == 0, "seq: no alarm frame carries sequence number 0");
	omcid_alarm_seq_reset();
	expect(omcid_alarm_seq_get() == 0, "seq: alarm_seq_num_reset -> 0");
}

static void t_alarm_extended(void)
{
	struct me *ani;
	struct omci_msg m;
	const u8 *f;
	u8 q[OMCI_FRAME_MAX], rsp[OMCI_FRAME_MAX];
	env();
	ani = mk(263, 0x8001);
	expect(!omcid_notify_extended(), "ext: a fresh MIB notifies in baseline");
	memset(&m, 0, sizeof m);
	m.dev_id = OMCI_DEV_EXTENDED; m.extended = true; m.content_len = 1967;
	omcid_notify_rx(&m);
	expect(!omcid_notify_extended(), "ext: an extended request of length 1967 does not latch (stock2 sltiu 1967)");
	m.content_len = 1966;
	omcid_notify_rx(&m);
	expect(omcid_notify_extended(), "ext: an extended request latches the extended format");
	m.dev_id = OMCI_DEV_BASELINE; m.extended = false; m.content_len = 32;
	omcid_notify_rx(&m);
	expect(omcid_notify_extended(), "ext: a later baseline request does not unlatch it");
	(void)omcid_alarm_set(&g_ctx, ani, 2, true);
	f = last();
	expect(f && last_len() == 10u + 29u + 4u && f[3] == OMCI_DEV_EXTENDED && get_be16(f + 8) == 29,
	       "ext: the Alarm is extended, content length 29");
	expect(f && f[10] == 0x20 && f[38] == 1, "ext: bitmap from byte 10, seq at byte 38");
	expect(f && omci_parse(f, last_len(), &m) == 0 && m.extended, "ext: its MIC validates");
	/*@ MIB-Reset through the dispatcher: the format latch goes back to baseline at EVERY reset (stock2 @0x40c6f8); the
	 * MIB is rebuilt — the reset hooks run, the MEs re-made — only when it changed (data sync != 0, @0x40c72c) */
	mib_data_sync_set(&g_mib, 1);
	(void)mk_req(q, 0x0005, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);
	expect(msg_handle(&g_ctx, &g_mib, q, OMCI_BASELINE_LEN, rsp, sizeof rsp) == OMCI_BASELINE_LEN, "ext: MIB-Reset ok");
	expect(!omcid_notify_extended(), "ext: MIB-Reset returns notifications to baseline");
	expect(omcid_alarm_seq_get() == 1, "ext: MIB-Reset keeps the alarm sequence number (stock2 mib_reset)");
	ani = mk(263, 0x8001);
	expect(!alarm_on(ani, 2), "ext: the re-created ANI-G starts with an empty bitmap");
	(void)omcid_alarm_set(&g_ctx, ani, 2, true);
	expect(last_len() == OMCI_BASELINE_LEN && last()[39] == 2, "ext: next alarm baseline, seq 2");
}

/* ============================================================================================ AVC + internal write */
static void t_avc(void)
{
	struct me *u, *onug;
	const u8 *f;
	u8 v;
	struct omci_msg m;
	env();
	u = mk(11, 0x0101);
	v = 1;
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0) == 0 && ncap.n == 1 && u->data[5] == 1,
	       "avc: an internal op-state change is stored and announced");
	f = last();
	expect(f && last_len() == OMCI_BASELINE_LEN && f[2] == OMCID_MT_AVC && f[3] == OMCI_DEV_BASELINE &&
	       get_be16(f) == 0 && get_be16(f + 4) == 11 && get_be16(f + 6) == 0x0101, "avc: MT 0x11, TCI 0, 11/0x0101, baseline");
	expect(f && get_be16(f + 8) == 0x0400 && f[10] == 1 && f[11] == 0 && f[39] == 0, "avc: mask 0x0400 (attr 6), value at 10");
	expect(f && omci_parse(f, last_len(), &m) == 0, "avc: its MIC validates");
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0) == 0 && ncap.n == 1, "avc: an unchanged value sends nothing");
	v = 3;
	expect(omcid_attr_write(&g_ctx, u, 7, &v, 1, 0) == 0 && ncap.n == 1 && u->data[6] == 3,
	       "avc: a non-AVC attribute (7 Configuration ind) is stored silently");
	v = 0;
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0x0400) == 0 && ncap.n == 1 && u->data[5] == 0,
	       "avc: suppress_avc covering the attribute stores without an AVC");
	expect(omcid_attr_write(&g_ctx, u, 8, &v, 1, 0) == -EINVAL, "avc: a size mismatch is refused");
	expect(omcid_attr_write(&g_ctx, u, 17, &v, 1, 0) == -EINVAL, "avc: attribute 17 is refused");
	omcid_notify_enable(false);
	v = 1;
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0) == 0 && ncap.n == 1 && u->data[5] == 1,
	       "avc: processing disabled -> stored, no AVC");
	expect(omcid_alarm_set(&g_ctx, u, 0, true) == 0 && ncap.n == 2 && last()[2] == OMCID_MT_ALARM,
	       "avc: processing disabled does NOT gate the Alarm");
	omcid_notify_enable(true);
	/* extended AVC */
	memset(&m, 0, sizeof m);
	m.dev_id = OMCI_DEV_EXTENDED; m.extended = true; m.content_len = 2;
	omcid_notify_rx(&m);
	v = 0;
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0) == 0 && ncap.n == 3, "avc: extended AVC sent");
	f = last();
	expect(f && last_len() == 10u + 3u + 4u && f[3] == OMCI_DEV_EXTENDED && get_be16(f + 8) == 3 &&
	       get_be16(f + 10) == 0x0400 && f[12] == 0, "avc: extended length = size + 2, mask at 10, value at 12");
	/* ONU-G (base class) op state = attr 8 -> mask 0x0100 */
	onug = mib_me_find(&g_mib, 256, 0);
	v = (u8)(onug ? onug->data[30] ^ 1u : 0u);   /* a change from whatever the base init stored */
	/*@ the AVC's mask only: an INACTIVE ME, so the write runs omci_hook "update" instead of ONU-G's update (no product path
	 * writes ONU-G's op state internally; W923 made the internal write run the class's update as stock2's me_data_write) */
	if (onug)
		onug->flags |= OMCI_ME_F_INACTIVE;
	expect(onug && omcid_attr_write(&g_ctx, onug, 8, &v, 1, 0) == 0 && ncap.n == 4 && get_be16(last() + 10) == 0x0100,
	       "avc: ONU-G attr 8 -> mask 0x0100");
	if (onug)
		onug->flags &= ~OMCI_ME_F_INACTIVE;
	expect(omcid_avc_send(&g_ctx, onug, 14) == -EINVAL, "avc: an attribute the class lacks is refused");
}

static void t_suppress(void)
{
	struct me *u;
	u8 v = 1;
	struct omci_msg r;
	env();
	u = mk(11, 0x0101);
	u->data[4] = 1;                      /* Administrative state = 1 (locked) */
	expect(omcid_alarm_me_suppressed(u), "suppress: admin state 1 -> suppressed");
	expect(omcid_alarm_set(&g_ctx, u, 0, true) == 0 && ncap.n == 0 && alarm_on(u, 0),
	       "suppress: a locked ME's alarm is kept in the bitmap, not sent");
	expect(omcid_alarm_seq_get() == 1, "suppress: ... but it consumed a sequence number (stock quirk, kept)");
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0) == 0 && ncap.n == 0 && u->data[5] == 1,
	       "suppress: a locked ME's AVC is not sent");
	expect(gaa(0, false, &r) && get_be16(r.content) == 1, "suppress: Get all alarms still reports the locked ME");
	u->data[4] = 0;
	expect(omcid_alarm_set(&g_ctx, u, 1, true) == 0 && ncap.n == 1 && last()[39] == 1 && last()[8] == 0xC0,
	       "suppress: unlocked -> the next alarm carries both bits, seq 1 (the snapshot reset it)");
	u->flags |= OMCI_ME_F_NO_UPLOAD;      /* as mib_me_create_ex sets it for OMCID_MECREATE_HIDDEN */
	expect(omcid_alarm_set(&g_ctx, u, 2, true) == 0 && ncap.n == 1, "suppress: a hidden (NO_UPLOAD) ME sends no alarm");
	v = 0;
	expect(omcid_attr_write(&g_ctx, u, 6, &v, 1, 0) == 0 && ncap.n == 1, "suppress: ... and no AVC");
	u->flags &= ~OMCI_ME_F_NO_UPLOAD;
	expect(omcid_alarm_set(&g_ctx, u, 2, false) == 0 && ncap.n == 2, "suppress: un-hidden -> sent again");
	expect(!omcid_alarm_me_suppressed(mib_me_find(&g_mib, 256, 0)), "suppress: ONU-G unlocked by default");
	mib_me_find(&g_mib, 256, 0)->data[29] = 1;
	expect(omcid_alarm_me_suppressed(mib_me_find(&g_mib, 256, 0)), "suppress: ONU-G admin (attr 7, offset 29) = 1");
}

/* ============================================================================================ ARC */
static void t_arc(void)
{
	struct me *ani;
	struct omci_msg r;
	const u8 *f;
	env();
	ani = mk(263, 0x8001);
	ani->data[10] = 2;                   /* ARC interval = 2 min (stored) */
	expect(olt_set(ani, 0x0100, (const u8[]){ 1 }, 1) == OMCI_MR_OK && ani->data[9] == 1,
	       "arc: the OLT's Set of ARC = 1 answers OK, stored");
	expect(omcid_alarm_next_deadline() == T0 + 120000u, "arc: the timer is interval * 60000 ms");
	expect(omcid_alarm_set(&g_ctx, ani, 0, true) == 0 && ncap.n == 0 && alarm_on(ani, 0),
	       "arc: under ARC a raise is recorded, not sent");
	expect(omcid_alarm_seq_get() == 0, "arc: an ARC-suppressed raise consumes no sequence number");
	expect(gaa(OMCID_GAA_MODE_NO_ARC, false, &r) && get_be16(r.content) == 0, "arc: GAA mode 1 skips the ARC-enabled ME");
	expect(gaa(OMCID_GAA_MODE_ALL, false, &r) && get_be16(r.content) == 1, "arc: GAA mode 0 reports it");
	expect(omcid_alarm_set(&g_ctx, ani, 0, false) == 0 && ncap.n == 1 && last()[2] == OMCID_MT_ALARM,
	       "arc: a CLEAR under ARC is reported (stock2 takes no ARC branch on a clear)");
	(void)omcid_alarm_set(&g_ctx, ani, 0, true);
	expect(ncap.n == 1, "arc: re-raise still suppressed");
	omcid_alarm_tick(&g_ctx, T0 + 119999u);
	expect(ncap.n == 1 && ani->data[9] == 1, "arc: nothing before the deadline");
	omcid_alarm_tick(&g_ctx, T0 + 120000u);
	expect(ani->data[9] == 0, "arc: on expiry ARC is written 0");
	expect(ncap.n == 2, "arc: ... with exactly ONE AVC (4.5.0 sent two)");
	f = last();
	expect(f && f[2] == OMCID_MT_AVC && get_be16(f + 8) == 0x0100 && f[10] == 0, "arc: the AVC is attr 8 = 0");
	expect(omcid_alarm_next_deadline() == 0, "arc: the ARC timer is gone (and the GAA snapshot timer expired)");
	expect(omcid_alarm_set(&g_ctx, ani, 1, true) == 0 && ncap.n == 3 && last()[2] == OMCID_MT_ALARM,
	       "arc: after expiry alarms are reported again");
	/* ARC = 1 with interval 0: the next raise switches ARC off (AVC) and is still not sent */
	expect(olt_set(ani, 0x0180, (const u8[]){ 1, 0 }, 2) == OMCI_MR_OK, "arc: interval 0 accepted");
	expect(omcid_alarm_set(&g_ctx, ani, 4, true) == 0 && ncap.n == 4 && last()[2] == OMCID_MT_AVC &&
	       ani->data[9] == 0 && alarm_on(ani, 4), "arc: interval 0 -> ARC cleared + AVC, the alarm itself not sent");
	/* interval 255 = forever: no timer */
	omcid_alarm_tick(&g_ctx, T0 + 200000u);
	(void)olt_set(ani, 0x0180, (const u8[]){ 1, 255 }, 2);
	omcid_alarm_tick(&g_ctx, T0 + 200000u + 255u * 60000u * 2u);
	expect(ani->data[9] == 1, "arc: interval 255 never expires");
	/* re-arm restarts; ARC 0 drops the timer */
	omcid_alarm_tick(&g_ctx, 5000000u);
	(void)olt_set(ani, 0x0080, (const u8[]){ 3 }, 1);
	expect(omcid_alarm_next_deadline() == 5000000u + 180000u, "arc: a re-Set restarts the timer from now");
	omcid_alarm_tick(&g_ctx, 5001000u);
	expect(olt_set(ani, 0x0080, (const u8[]){ 3 }, 1) == OMCI_MR_OK && omcid_alarm_next_deadline() == 5000000u + 180000u,
	       "arc: the same interval Set again changes nothing: no update, the timer is not restarted (is_data_updated)");
	expect(olt_set(ani, 0x0400, (const u8[]){ 5 }, 1) == OMCI_MR_OK &&
	       omcid_alarm_next_deadline() == 5000000u + 180000u,
	       "arc: a Set not touching ARC/interval (SF threshold) leaves the timer");
	(void)olt_set(ani, 0x0100, (const u8[]){ 0 }, 1);
	omcid_alarm_tick(&g_ctx, 9000000u);
	expect(ani->data[10] == 3 && ani->data[9] == 0, "arc: ARC 0 drops the timer, keeps the interval");
	expect(omcid_arc_interval_set(&g_ctx, mib_me_find(&g_mib, 256, 0), 5) == -EINVAL,
	       "arc: a class without an ARC context (ONU-G) is refused");
	/* an OLT Set carrying new ARC / ARC-interval values */
	{
		static const u8 v[2] = { 1, 5 };
		omcid_alarm_tick(&g_ctx, 10000000u);
		expect(olt_set(ani, 0x0180, v, 2) == OMCI_MR_OK, "arc: the OLT's Set of ARC / interval answers OK");
		expect(ani->data[9] == 1 && ani->data[10] == 5 && omcid_alarm_next_deadline() == 10000000u + 300000u,
		       "arc: the Set stored ARC/interval and armed 5 min");
		expect(ncap.n == 4, "arc: an OLT Set sends no AVC");
	}
	/* PPTP Ethernet UNI uses attrs 12/13 (its update reaches its LAN port through map 27, as the template's init made it) */
	{
		struct me *u = mk(11, 0x0101);
		u64 due;
		(void)omci_map_explicit(&g_ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
		u->data[14] = 1;
		omcid_alarm_tick(&g_ctx, 20000000u);
		expect(olt_set(u, 0x0010, (const u8[]){ 1 }, 1) == OMCI_MR_OK && u->data[13] == 1 &&
		       omcid_alarm_next_deadline() <= 20000000u + 60000u, "arc: PPTP-Eth-UNI ARC = attr 12, interval attr 13");
		due = omcid_alarm_next_deadline();
		omcid_alarm_tick(&g_ctx, 20000000u + 1000u);
		expect(olt_set(u, 0x0100, (const u8[]){ 0x05, 0xdc }, 2) == OMCI_MR_OK && omcid_alarm_next_deadline() == due,
		       "arc: PPTP mask bit 0x0100 (attr 8, Max frame size) is not its ARC: the timer left");
	}
	expect(g_mib.lock.depth == 0, "arc: no MIB lock left held");
}

/* ============================================================================================ Get all alarms */
static void t_gaa_baseline(void)
{
	struct me *ani, *u1, *u2, *pm;
	struct omci_msg r;
	env();
	ani = mk(263, 0x8001);
	u2 = mk(11, 0x0102);
	u1 = mk(11, 0x0101);
	pm = mk(24, 1);
	(void)mk(11, 0x0103);                /* an ME with an empty bitmap */
	(void)omcid_alarm_set(&g_ctx, ani, 0, true);
	(void)omcid_alarm_set(&g_ctx, u2, 0, true);
	(void)omcid_alarm_set(&g_ctx, u1, 0, true);
	(void)omcid_alarm_set(&g_ctx, u1, 9, true);
	(void)omcid_alarm_set(&g_ctx, pm, 1, true);
	expect(omcid_alarm_seq_get() == 4, "gaa: four alarm notifications (the TCA does not count)");
	expect(gaa(0, false, &r) == OMCI_BASELINE_LEN && r.action == OMCI_ACT_GET_ALL_ALARMS && r.class_id == 2,
	       "gaa: the response is a baseline Get-all-alarms response on ONU-Data");
	expect(get_be16(r.content) == 3, "gaa: count 3 — empty bitmaps and the PM class (TCA) excluded");
	expect(omcid_alarm_seq_get() == 0, "gaa: the alarm sequence number is reset to 0");
	expect(gaa_next(0, false, &r) == OMCI_BASELINE_LEN && get_be16(r.content) == 11 && get_be16(r.content + 2) == 0x0101 &&
	       r.content[4] == 0x80 && r.content[5] == 0x40, "gaa: next 0 = 11/0x0101 (class, instance, bitmap)");
	expect(gaa_next(1, false, &r) && get_be16(r.content) == 11 && get_be16(r.content + 2) == 0x0102, "gaa: next 1 = 11/0x0102");
	expect(gaa_next(2, false, &r) && get_be16(r.content) == 263 && get_be16(r.content + 2) == 0x8001 && r.content[4] == 0x80,
	       "gaa: next 2 = 263/0x8001 (class order)");
	{
		bool zero = true;
		expect(gaa_next(3, false, &r) == OMCI_BASELINE_LEN, "gaa: next past the end answers");
		for (u32 i = 0; i < 32; i++)
			if (r.content[i])
				zero = false;
		expect(zero, "gaa: ... with an all-zero record");
	}
	/* the snapshot is frozen */
	(void)omcid_alarm_set(&g_ctx, ani, 0, false);
	expect(last()[39] == 1, "gaa: the first alarm after GAA carries seq 1");
	expect(gaa_next(2, false, &r) && r.content[4] == 0x80, "gaa: a later change does not alter the snapshot");
	/* the 60-s cleanup, re-armed by every next */
	omcid_alarm_tick(&g_ctx, T0 + 59999u);
	expect(gaa_next(0, false, &r) && get_be16(r.content) == 11, "gaa: alive at 59.999 s (and re-armed)");
	omcid_alarm_tick(&g_ctx, T0 + 59999u + 59999u);
	expect(omcid_alarm_snapshot_count() == 3, "gaa: the next re-armed the cleanup");
	omcid_alarm_tick(&g_ctx, T0 + 59999u + 60000u);
	expect(omcid_alarm_snapshot_count() == 0, "gaa: 60 s after the last next the snapshot is gone");
	expect(gaa_next(0, false, &r) && get_be16(r.content) == 0 && get_be16(r.content + 2) == 0, "gaa: then next answers zeros");
	/* a new GAA replaces the old snapshot */
	expect(gaa(0, false, &r) && get_be16(r.content) == 2, "gaa: a new GAA latches the current state (2)");
	expect(g_mib.lock.depth == 0, "gaa: no MIB lock left held");
}

static void t_gaa_extended(void)
{
	struct omci_msg r;
	u8 seq_before;
	env();
	for (u16 i = 0; i < 62; i++) {
		struct me *u = mk(11, (u16)(0x0200 + i));
		(void)omcid_alarm_set(&g_ctx, u, 0, true);
	}
	expect(gaa(0, true, &r) == 10u + 2u + 4u && r.extended && r.content_len == 2 && get_be16(r.content) == 2,
	       "gaa-ext: 62 MEs -> length 2, ceil(62/61) = 2 next commands");
	expect(omcid_alarm_snapshot_count() == 62, "gaa-ext: the snapshot holds every ME");
	expect(gaa_next(0, true, &r) && r.content_len == 61u * 32u, "gaa-ext: next 0 = 61 records (1952 bytes)");
	expect(get_be16(r.content) == 11 && get_be16(r.content + 2) == 0x0200 && r.content[4] == 0x80 &&
	       get_be16(r.content + 60 * 32 + 2) == 0x0200 + 60, "gaa-ext: records in instance order, 32 bytes each");
	expect(gaa_next(1, true, &r) && r.content_len == 32 && get_be16(r.content + 2) == 0x0200 + 61,
	       "gaa-ext: next 1 = the 62nd record");
	expect(gaa_next(2, true, &r) && r.content_len == 0, "gaa-ext: next 2 = length 0");
	/* a malformed extended GAA (content length != 1): length 0, no snapshot change, seq untouched */
	(void)omcid_alarm_set(&g_ctx, mib_me_find(&g_mib, 11, 0x0200), 1, true);
	seq_before = omcid_alarm_seq_get();
	{
		u8 q[OMCI_FRAME_MAX], c[2] = { 0, 0 };
		u32 len = mk_ext(q, 0x0103, OMCI_ACT_GET_ALL_ALARMS, 2, 0, c, 2);
		expect(run_action(omcid_alarm_action_get_all_alarms, mib_me_find(&g_mib, 2, 0), q, len, &r) &&
		       r.content_len == 0, "gaa-ext: content length 2 -> response length 0");
	}
	expect(omcid_alarm_seq_get() == seq_before && seq_before != 0, "gaa-ext: ... and the seq is not reset");
	expect(omcid_alarm_snapshot_count() == 62, "gaa-ext: ... and the snapshot is untouched");
	/* baseline next after an extended GAA still reads one record */
	expect(gaa_next(5, false, &r) && get_be16(r.content + 2) == 0x0205, "gaa-ext: a baseline next reads record 5");
}

/* ============================================================================================ driver events */
static void t_events_optic(void)
{
	struct me *ani, *onug;
	u8 b[8];
	u32 w[2];
	static const struct { u32 code; u16 cls; u8 alarm; } map[] = {
		{ 5, 256, 8 }, { 6, 256, 9 }, { 7, 263, 6 }, { 8, 263, 5 }, { 9, 263, 4 }, { 10, 263, 1 }, { 11, 263, 0 },
	};
	env();
	ani = mk(263, 0x8001);
	onug = mib_me_find(&g_mib, 256, 0);
	for (u32 i = 0; i < ARRAY_LEN(map); i++) {
		struct me *t = map[i].cls == 256 ? onug : ani;
		u32 before = ncap.n;
		w[0] = map[i].code; w[1] = 1;
		ev_words(b, 2, w);
		expect(omcid_alarm_optic_event(&g_ctx, OMCID_OPTIC_EV_ALARM, b, 8) == 1 && alarm_on(t, map[i].alarm) &&
		       ncap.n == before + 1 && get_be16(last() + 4) == map[i].cls, "optic: code -> class/alarm raised and sent");
		w[1] = 0;
		ev_words(b, 2, w);
		(void)omcid_alarm_optic_event(&g_ctx, OMCID_OPTIC_EV_ALARM, b, 8);
		expect(!alarm_on(t, map[i].alarm) && ncap.n == before + 2, "optic: val 0 clears it");
	}
	w[1] = 1;
	for (u32 code = 0; code < 20; code++) {
		u32 before = ncap.n;
		if (code >= 5 && code <= 11)
			continue;
		w[0] = code;
		ev_words(b, 2, w);
		expect(omcid_alarm_optic_event(&g_ctx, OMCID_OPTIC_EV_ALARM, b, 8) == 1 && ncap.n == before,
		       "optic: codes outside 5..11 (incl. 12 LOS) raise nothing");
	}
	w[0] = 11;
	ev_words(b, 2, w);
	expect(omcid_alarm_optic_event(&g_ctx, 8, b, 8) == 0 && !alarm_on(ani, 0), "optic: a non-alarm element is not ours");
	expect(omcid_alarm_optic_event(&g_ctx, OMCID_OPTIC_EV_ALARM, b, 4) == 1 && !alarm_on(ani, 0),
	       "optic: a short payload is dropped");
	{
		/* no ANI-G instance: the event is consumed, nothing raised */
		env();
		w[0] = 11; w[1] = 1;
		ev_words(b, 2, w);
		expect(omcid_alarm_optic_event(&g_ctx, OMCID_OPTIC_EV_ALARM, b, 8) == 1 && ncap.n == 0,
		       "optic: no ANI-G 0x8001 -> nothing");
	}
	expect(g_mib.lock.depth == 0, "optic: no MIB lock left held");
}

static void t_events_onu_alarm(void)
{
	struct me *ani;
	u8 b[8];
	u32 w[2];
	env();
	ani = mk(263, 0x8001);
	w[0] = 0; w[1] = 1; ev_words(b, 2, w);
	expect(omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_ALARM, b, 8) == 1 && alarm_on(ani, 3) && !alarm_on(ani, 2),
	       "onu-ev 18: kind 0 -> ANI-G alarm 3 (SD)");
	w[0] = 1; ev_words(b, 2, w);
	expect(omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_ALARM, b, 8) == 1 && alarm_on(ani, 2),
	       "onu-ev 18: kind 1 -> ANI-G alarm 2 (SF)");
	w[1] = 0; ev_words(b, 2, w);
	(void)omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_ALARM, b, 8);
	expect(!alarm_on(ani, 2) && alarm_on(ani, 3), "onu-ev 18: active 0 clears SF only");
	w[0] = 2; w[1] = 1; ev_words(b, 2, w);
	{
		u32 before = ncap.n;
		expect(omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_ALARM, b, 8) == 1 && ncap.n == before,
		       "onu-ev 18: an unknown kind is dropped");
	}
	expect(omcid_alarm_onu_event(&g_ctx, 4, b, 8) == 0 && omcid_alarm_onu_event(&g_ctx, 14, b, 8) == 0,
	       "onu-ev: 4/14 are not this module's (3, the PLOAM state, is: omcid_test_ploam.c)");
	expect(omcid_alarm_onu_event(&g_ctx, 21, b, 1) == 1,
	       "onu-ev 21 (loop detect) is consumed here for ME 65528 (a short payload is dropped; omcid_test_loopdet.c)");
}

static int fail_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	(void)ctx; (void)cmd; (void)data; (void)size;
	return -EIO;
}

/*@ the LAN port's configured mode FIO_LAN_PORT_CFG_GET answers (0 OFF, 15 TBI_PHY): the PPTP UNI's attribute-6 getter derives the
 * Operational state from it (omci_api_pptp_ethernet_uni_oper_state_get, stock2 @0x43f6b4: OFF -> 1, else 0), and an AVC reads its
 * value through the ME's getters (omcid_avc_send, stock2 me_attr_get @0x40ad70) */
static u32 g_lan_mode;
static int lan_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_LAN_PORT_CFG_GET && size >= sizeof(struct lan_port_cfg_751))
		((struct lan_port_cfg_751 *)data)->mode = g_lan_mode;
	return rc;
}

static void link_ev(u32 port, u32 nw, u32 speed, u32 duplex)
{
	u8 b[20];
	u32 w[5] = { port, nw ? 0u : 1u, nw, speed, duplex };
	ev_words(b, 5, w);
	(void)omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_LINK_STATE_CHANGE, b, 20);
}

static void t_events_link(void)
{
	struct me *u;
	u32 w0;
	env();
	u = mk(11, 0x0101);
	expect(omci_map_explicit(&g_ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0) == OMCI_API_SUCCESS, "link: UNI 0 -> ME 0x0101");
	link_ev(0, 1, 4, 1);
	/*@ the gate's read, then the Configuration-ind write's whole-ME read (stock2 me_attr_write @0x40b1d8 -> me_data_read
	 * 0x40ab28: the Sensed-type getter @0x421df0, Expected type 0, and the Operational-state getter @0x421d94 — one
	 * FIO_LAN_PORT_CFG_GET each, W923); the alarm is already clear, so no ARC read follows */
	expect(g_cap.n == 3 && g_cap.ev[0].cmd == OMCID_IOC_LAN_PORT_CFG_GET && g_cap.ev[0].size == 52 &&
	       g_cap.ev[0].dev == CAP_ONU && g_cap.ev[1].cmd == OMCID_IOC_LAN_PORT_CFG_GET &&
	       g_cap.ev[2].cmd == OMCID_IOC_LAN_PORT_CFG_GET, "link: FIO_LAN_PORT_CFG_GET 0xc0340704, 52 B, on /dev/onu0 (+ the write's getters)");
	memcpy(&w0, g_cap.ev[0].buf, 4);
	expect(w0 == 0, "link: the request word is the port (native u32)");
	expect(u->data[6] == 3 && !alarm_on(u, 0) && ncap.n == 0, "link: up 1G full -> Configuration ind 3, no alarm");
	link_ev(0, 0, 4, 1);
	expect(u->data[6] == 0 && alarm_on(u, 0) && ncap.n == 1 && last()[2] == OMCID_MT_ALARM && last()[8] == 0x80,
	       "link: down -> config 0 and LAN-LOS (alarm 0) raised + sent");
	link_ev(0, 1, 2, 2);
	expect(u->data[6] == 0x12 && !alarm_on(u, 0) && ncap.n == 2, "link: up 100M half -> 0x12, alarm cleared + sent");
	link_ev(0, 1, 1, 1);
	expect(u->data[6] == 0x01, "link: 10M -> 1");
	link_ev(0, 1, 3, 1);
	expect(u->data[6] == 0x00, "link: speed 3 (200M) -> 0");
	link_ev(0, 1, 5, 1);
	expect(u->data[6] == 0x03, "link: 2.5G -> 3 (stock reports GbE)");
	link_ev(0, 1, OMCID_LAN_SPEED_10000, 1);
	expect(u->data[6] == 0x04 && !alarm_on(u, 0), "link: 10G (OMCID_LAN_SPEED_10000, the PRX300 host link) -> 4");
	link_ev(0, 1, OMCID_LAN_SPEED_10000, 2);
	expect(u->data[6] == 0x04, "link: 10G half -> 0x14, not a code point: refused by the validate (0x04 kept)");
	link_ev(0, 1, 6, 1);
	expect(u->data[6] == 0x00, "link: speed 6 (the driver's UNKNOWN) -> 0, as before");
	link_ev(0, 1, 5, 1);
	expect(u->data[6] == 0x03, "link: back to 2.5G -> 3 (the state the cases below start from)");
	link_ev(0, 1, 0, 2);
	/*@ 0x10 is not among Configuration ind's code points (0 1 2 3 17 18 19): stock2's me_data_write runs the class validate
	 * (@0x40b06a, default_me_validate 0x42a980) and refuses the write (-7 @0x40b092), so nothing is stored and the event's
	 * alarm step is skipped (event_cb @0x408a34: alarm only after a successful write) — W923 */
	expect(u->data[6] == 0x03 && !alarm_on(u, 0), "link: unknown speed, half -> 0x10 refused by the validate (0x03 kept)");
	link_ev(0, 0, 5, 2);
	expect(u->data[6] == 0x00, "link: down ignores speed/duplex");
	link_ev(1, 1, 4, 1);
	expect(u->data[6] == 0x00 && alarm_on(u, 0), "link: another port (no UNI) changes nothing");
	g_ctx.dev_issue = fail_issue;
	link_ev(0, 1, 4, 1);
	expect(u->data[6] == 0x00 && alarm_on(u, 0), "link: a failing LAN_PORT_CFG_GET drops the event");
	g_ctx.dev_issue = cap_issue;
	{
		u8 lan[1] = { 2 };
		portmap_set(&g_ctx, 1, lan);                 /* the driver says: one UNI, on LAN port 2 */
		link_ev(0, 1, 4, 1);
		expect(u->data[6] == 0x00 && alarm_on(u, 0), "link: UNI 0 now on LAN 2 -> port 0 no longer matches");
		link_ev(2, 1, 4, 1);
		expect(u->data[6] == 0x03 && !alarm_on(u, 0), "link: ... port 2 does");
		/*@ TASKS #634: the map is omci_api_init's (set before every MIB build): the MIB build's group reset (ctx NULL) and the
		 * teardown's (ctx given, omcid_mib.c) keep it — W906: it is the driver's, ctx->portmap */
		omcid_groups_reset(NULL);
		omcid_groups_reset(&g_ctx);
		/* (the teardown also empties every mapper — stock2 omci_api_mapper_reset — and the rebuild's PPTP init makes map 27
		 * again: done here by hand, so that only the port map is under test) */
		(void)omci_map_explicit(&g_ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
		link_ev(2, 0, 4, 1);
		expect(u->data[6] == 0x00 && alarm_on(u, 0), "link: the UNI map survives the MIB build's reset (port 2 still UNI 0)");
		portmap_set(&g_ctx, OMCID_GPE_MAX_UNI, NULL);   /* the identity map again, for the tests after this one */
		link_ev(0, 1, 4, 1);
	}
	{
		u8 b[8];
		u32 w[2] = { 2, 0 };
		ev_words(b, 2, w);
		expect(omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_LINK_STATE_CHANGE, b, 8) == 1 && u->data[6] == 0x03,
		       "link: a short payload is dropped");
	}
	expect(g_mib.lock.depth == 0, "link: no MIB lock left held");
}

static void t_events_link_init(void)
{
	struct me *u;
	u8 b[8];
	u32 w[2];
	env();
	g_ctx.dev_issue = lan_issue;        /* the driver's LAN port: configured (TBI_PHY) unless a step says OFF */
	g_lan_mode = 15;
	u = mk(11, 0x0101);
	(void)omci_map_explicit(&g_ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	w[0] = 0; w[1] = 1; ev_words(b, 2, w);
	expect(omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_LAN_PORT_INIT, b, 8) == 1 && u->data[5] == 0 && ncap.n == 0,
	       "init: initialised -> op state 0 (unchanged, no AVC)");
	g_lan_mode = 0;                     /* the port the driver reports uninitialised is OFF */
	w[1] = 0; ev_words(b, 2, w);
	(void)omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_LAN_PORT_INIT, b, 8);
	expect(u->data[5] == 1 && ncap.n == 1 && last()[2] == OMCID_MT_AVC && get_be16(last() + 8) == 0x0400 && last()[10] == 1,
	       "init: uninitialised -> op state 1 disabled, AVC attr 6");
	g_lan_mode = 15;
	w[1] = 7; ev_words(b, 2, w);
	(void)omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_LAN_PORT_INIT, b, 8);
	expect(u->data[5] == 0 && ncap.n == 2 && last()[10] == 0, "init: any non-zero flag = initialised -> 0, AVC");
	/*@ W906 (W901 F6): the AVC's value is the getter's, i.e. the driver's configured mode, not the flag — an "uninitialised"
	 * event on a port the driver still reports configured stores 1, and the AVC (read through the getters, stock2's
	 * me_attr_get) reports 0 and leaves 0 stored. Until W906 this test ran with no driver port map: the getter could not
	 * reach the port and the stored flag value went out — a state the daemon (whose map omci_api_init_seq always reads)
	 * never has */
	w[1] = 0; ev_words(b, 2, w);
	(void)omcid_alarm_onu_event(&g_ctx, OMCID_ONU_EV_LAN_PORT_INIT, b, 8);
	expect(u->data[5] == 0 && ncap.n == 3 && last()[10] == 0,
	       "init: uninitialised on a configured port -> the AVC carries the driver's op state (0), 0 stored");
	g_ctx.dev_issue = cap_issue;
}

/*@ ============================================================================================ W923: me_alarm_set's ARC reads */
/* how many of the captured driver calls since `from` were `cmd` */
static u32 cap_count(u32 from, u32 cmd)
{
	u32 k = 0;
	for (u32 i = from; i < g_cap.n && i < ARRAY_LEN(g_cap.ev); i++)
		k += g_cap.ev[i].cmd == cmd;
	return k;
}

/*@ stock2 me_alarm_set @0x40b2bc: a RAISE on an ME with an ARC context reads ARC (@0x40b336) then ARC interval (@0x40b34e)
 * through me_attr_get 0x40ad70 — two whole-ME reads, every getter (a PPTP UNI: the Sensed-type @0x421df0 and Operational-state
 * @0x421d94 getters, one FIO_LAN_PORT_CFG_GET each); a clear reads nothing (@0x40b318). ARC on with interval 0: ARC := 0
 * through me_attr_write 0x40b1d8 (@0x40b382) = me_data_write with the class's update (the PPTP update acts on ARC, 0x421bbc:
 * the LAN port re-provisioned) and the ARC AVC; the alarm itself not sent. (cli_xdiff `meas 11 257 0 1`: stock2 four
 * FIO_LAN_PORT_CFG_GET, ours none until W923.) */
static void t_w923_arc_reads(void)
{
	struct me *u;
	u32 from, frames;
	env();
	g_ctx.dev_issue = lan_issue;
	g_lan_mode = 15;
	u = mk(11, 0x0101);
	(void)omci_map_explicit(&g_ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	from = g_cap.n;
	expect(omcid_alarm_set(&g_ctx, u, 0, true) == 0 && ncap.n == 1 && last()[2] == OMCID_MT_ALARM,
	       "w923 arc: a PPTP UNI raise (ARC off) sends the alarm");
	expect(cap_count(from, OMCID_IOC_LAN_PORT_CFG_GET) == 4 && g_cap.n - from == 4,
	       "w923 arc: ... after ARC and ARC interval read through the getters (4 x FIO_LAN_PORT_CFG_GET, nothing else)");
	from = g_cap.n;
	expect(omcid_alarm_set(&g_ctx, u, 0, false) == 0 && ncap.n == 2 && g_cap.n == from,
	       "w923 arc: a clear reads no ARC (no driver call)");
	u->data[13] = 1;                    /* ARC on, interval 0 */
	u->data[14] = 0;
	from = g_cap.n;
	frames = ncap.n;
	expect(omcid_alarm_set(&g_ctx, u, 1, true) == 0 && alarm_on(u, 1) && u->data[13] == 0,
	       "w923 arc: ARC on, interval 0 -> ARC switched off, the bit kept");
	expect(ncap.n == frames + 1 && last()[2] == OMCID_MT_AVC && get_be16(last() + 8) == 0x0010 && last()[10] == 0,
	       "w923 arc: ... one AVC of ARC (0), no alarm frame");
	expect(cap_count(from, OMCID_IOC_LAN_PORT_CFG_SET) == 1 && cap_count(from, OMCID_IOC_LAN_PORT_CFG_GET) >= 8,
	       "w923 arc: ... the ARC write ran the PPTP update (FIO_LAN_PORT_CFG_SET) after the whole-ME reads");
	g_ctx.dev_issue = cap_issue;
}

/* ============================================================================================ TCA (PM classes) */
static void t_tca(void)
{
	struct me *pm;
	env();
	pm = mk(24, 1);
	(void)omcid_alarm_set(&g_ctx, mk(263, 0x8001), 0, true);   /* an ordinary alarm first: seq 1 */
	expect(omcid_alarm_set(&g_ctx, pm, 1, true) == 0 && ncap.n == 2, "tca: a PM-class raise sends one frame");
	expect(last()[2] == OMCID_MT_ALARM && last()[8] == 0x40 && last()[39] == 0,
	       "tca: only that bit, sequence number 0 (not the running seq 1)");
	expect(omcid_alarm_seq_get() == 1, "tca: the alarm sequence number is untouched");
	expect(omcid_alarm_set(&g_ctx, pm, 2, true) == 0 && last()[8] == 0x20, "tca: a second TCA carries only its own bit");
	expect(omcid_alarm_set(&g_ctx, pm, 1, false) == 0 && ncap.n == 4 && last()[8] == 0 && last()[39] == 0,
	       "tca: OMCID-FIX(tca clear bit) a clear carries the bit cleared (stock2 set it)");
	expect(alarm_on(pm, 2) && !alarm_on(pm, 1), "tca: the ME's own bitmap tracks both");
}

/* ============================================================================================ lifetimes */
static void t_lifecycle(void)
{
	struct me *u, *ani;
	env();
	u = mk(11, 0x0101);
	(void)omcid_alarm_set(&g_ctx, u, 0, true);
	u->flags |= OMCI_ME_F_NO_UPLOAD;      /* as mib_me_create_ex sets it for OMCID_MECREATE_HIDDEN */
	expect(alarm_on(u, 0), "life: alarm set");
	expect(mib_me_delete(&g_mib, 11, 0x0101) == OMCI_MR_OK, "life: ME deleted");
	u = mk(11, 0x0101);
	expect(u && !alarm_on(u, 0), "life: the re-created instance starts with an empty bitmap");
	{
		u32 before = ncap.n;
		(void)omcid_alarm_set(&g_ctx, u, 1, true);
		expect(ncap.n == before + 1, "life: ... and is not hidden any more");
	}
	ani = mk(263, 0x8001);
	(void)olt_set(ani, 0x0180, (const u8[]){ 1, 1 }, 2);
	expect(mib_me_delete(&g_mib, 263, 0x8001) == OMCI_MR_OK, "life: ARC-armed ANI-G deleted");
	{
		u32 before = ncap.n;
		omcid_alarm_tick(&g_ctx, T0 + 60000u);
		expect(ncap.n == before, "life: a deleted ME's ARC timer fires nothing");
		ani = mk(263, 0x8001);
		ani->data[9] = 1;
		omcid_alarm_tick(&g_ctx, T0 + 120000u);
		expect(ani->data[9] == 1 && ncap.n == before, "life: ... nor against the re-created instance");
	}
	expect(omcid_notify_issue(&g_ctx, (const u8 *)"x", 1) == 0 && ncap.n > 0, "life: the seam is the hook");
	omcid_notify_hook_set(NULL);
	expect(omcid_notify_issue(&g_ctx, (const u8 *)"x", 1) == 0, "life: no hook -> dropped, 0");
	omcid_notify_hook_set(ncap_hook);
}

OMCID_UTEST(t_alarm_baseline);
OMCID_UTEST(t_alarm_seq_wrap);
OMCID_UTEST(t_alarm_extended);
OMCID_UTEST(t_avc);
OMCID_UTEST(t_suppress);
OMCID_UTEST(t_arc);
OMCID_UTEST(t_gaa_baseline);
OMCID_UTEST(t_gaa_extended);
OMCID_UTEST(t_events_optic);
OMCID_UTEST(t_events_onu_alarm);
OMCID_UTEST(t_events_link);
OMCID_UTEST(t_events_link_init);
OMCID_UTEST(t_w923_arc_reads);
OMCID_UTEST(t_tca);
OMCID_UTEST(t_lifecycle);

/*@ ===================================================== W874: the MIB past OMCID_MIB_POOL MEs (and its upload, alarms, ARC)
 * stock2's mib_me_create mallocs every ME (64 B @0x40bf00 + data @0x40bf86) with no count limit; ours held 512 nodes, 1,024
 * upload entries and 512 alarm records / Get-all-alarms entries. Every check here is named "w874 mib" (the mutants' group). */
static long w874_kb = -1;
static long w874_mem(void *user) { (void)user; return w874_kb; }

static void t_w874_mib(void)
{
	struct me *u, *last = NULL;
	struct omci_msg r;
	u32 made = 0, n0;
	int node;
	env();
	omcid_rows_mem_set(NULL, NULL);
	n0 = g_mib.me_count;
	for (u32 k = 0; k < 1100; k++)
		if ((last = mk(11, (u16)(0x1000 + k))))
			made++;
	expect(made == 1100 && g_mib.me_count == n0 + 1100 && mib_me_find(&g_mib, 11, 0x1000 + 1099) == last,
	       "w874 mib: 1,100 MEs created past the 512 static nodes, each found");
	node = mib_me_node(&g_mib, last);
	expect(node >= (int)OMCID_MIB_POOL && mib_nodes_grown(&g_mib) > 0 && mib_node_at(&g_mib, (u32)node) &&
	       &mib_node_at(&g_mib, (u32)node)->me == last, "w874 mib: the last one lives in a grown node, indexed past the static part");
	{   /* list order across the static / grown boundary */
		u32 seen = 0, bad = 0;
		u16 prev = 0;
		for (struct me *m = mib_me_next(&g_mib, 11, NULL); m; m = mib_me_next(&g_mib, 11, m)) {
			bad += seen && m->instance <= prev;
			prev = m->instance;
			seen++;
		}
		expect(seen == 1100 && bad == 0, "w874 mib: the class list walks all 1,100 in instance order");
	}
	/* an alarm on the grown node: recorded in the node, in the Get-all-alarms snapshot past the 512 static entries */
	for (u32 k = 0; k < 600; k++)
		(void)omcid_alarm_set(&g_ctx, mib_me_find(&g_mib, 11, (u16)(0x1000 + 500 + k)), 0, true);
	expect(alarm_on(last, 0) && !alarm_on(mib_me_find(&g_mib, 11, 0x1000 + 499), 0),
	       "w874 mib: an alarm raised on an ME in a grown node is recorded");
	expect(gaa(OMCID_GAA_MODE_ALL, false, &r) && get_be16(r.content) == 600 && omcid_alarm_snapshot_count() == 600,
	       "w874 mib: Get all alarms counts 600 (the snapshot past its 512 static entries)");
	expect(gaa_next(599, false, &r) && get_be16(r.content) == 11 && get_be16(r.content + 2) == 0x1000 + 1099 && r.content[4] == 0x80,
	       "w874 mib: Get all alarms next 599 = the grown node's ME");
	/* ARC on a grown node: armed, due, expired */
	omcid_alarm_tick(&g_ctx, T0 + 70000u);   /* past the Get-all-alarms snapshot's 60-s timer: no other deadline left */
	expect(omcid_alarm_next_deadline() == 0, "w874 mib: no timer pending before the ARC");
	u = mib_me_find(&g_mib, 11, 0x1000 + 1098);
	/*@ the expiry's ARC write runs the PPTP update (W923: stock2 me_data_write), which needs the UNI's map-27 entry, as every
	 * real PPTP UNI has from its init */
	(void)omci_map_explicit(&g_ctx, OMCI_MAP_PPTPETHUNI, 0x1000 + 1098, 0);
	u->data[13] = 1;                    /* ARC on, interval 1 min: what the PPTP update does after the OLT's Set (t_arc) */
	expect(omcid_arc_interval_set(&g_ctx, u, 1) == 0 && omcid_alarm_next_deadline() == T0 + 70000u + 60000u,
	       "w874 mib: ARC armed on a grown node (its deadline seen)");
	omcid_alarm_tick(&g_ctx, T0 + 200000u);
	expect(u->data[13] == 0, "w874 mib: the grown node's ARC expires (ARC written 0)");
	/* the upload: more than the 1,024 static entries */
	expect(mib_copy_latch(&g_mib) > OMCID_MIB_COPY_MAX && mib_copy_at(&g_mib, g_mib.copy_num - 1u) &&
	       !g_mib.copy_failed, "w874 mib: the MIB-upload snapshot holds more than its 1,024 static entries");
	{
		u32 seen = 0;
		for (u32 i = 0; i < g_mib.copy_num; i++) {
			const struct mib_copy_entry *e = mib_copy_at(&g_mib, i);
			seen += e && e->class_id == 11 && e->instance == 0x1000 + 1099;
		}
		expect(seen >= 1, "w874 mib: the snapshot's last ME is in it");
	}
	/* the floor: a node growth refused (the Create's 6, DEVICE_BUSY), nothing created; unreadable -> admitted */
	omcid_rows_mem_set(w874_mem, NULL);
	w874_kb = (long)OMNG_MEM_FLOOR_KB;
	{
		enum omci_result why = OMCI_MR_OK;
		u32 k = 0;
		struct me *m;
		for (k = 0; k < 4000 && (m = mib_me_create(&g_mib, 11, (u16)(0x3000 + k), &why)); k++)
			;
		expect(k < 4000 && why == OMCI_MR_DEVICE_BUSY && !mib_me_find(&g_mib, 11, (u16)(0x3000 + k)),
		       "w874 mib: under the floor the ME past the held chunk is refused with DEVICE_BUSY (stock2's -4 -> 6)");
		w874_kb = -1;
		expect(mib_me_create(&g_mib, 11, (u16)(0x3000 + k), NULL) != NULL, "w874 mib: MemAvailable unreadable -> admitted");
	}
	omcid_rows_mem_set(NULL, NULL);
	/* the give-back: a MIB rebuild (destroy) returns every grown node */
	mib_reset(&g_mib);
	expect(mib_nodes_grown(&g_mib) == 0 && !mib_me_find(&g_mib, 11, 0x1000 + 1099), "w874 mib: a MIB reset gives every grown node back");
	mib_free(&g_mib);
}
OMCID_UTEST(t_w874_mib);
