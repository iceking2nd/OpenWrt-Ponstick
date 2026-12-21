/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_vlan.c — the VLAN handler group (171 / 84 / 78) and the table-attribute framework.
 *
 * Every test builds its own ctx + MIB (cap_ctx + mib_init) and drives msg_handle with real OMCI frames. The driver is the
 * shared capture shim (omcid_test.h; its `fake` GPE table store) WRAPPED by vlan_issue, which also models the driver ioctls
 * this group adds: the ext-VLAN entries (GET answers what SET stored, all 1042 bytes), the tagging-filter CREATE (hands out
 * indices from 7) / DELETE, the custom Ethertype, parser and SCE constants. The expected rule/treatment words were derived
 * BY HAND from the decoded stock2 tables (rule numbers named at each site), not by running the code under test.
 */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omng_mem.h"      /* OMNG_MEM_FLOOR_KB (t_w874_vlan) */
#include "omcid_rows.h"    /* omcid_rows_mem_set (t_w874_vlan) */
#include "omcid_equip.h"
#include "omcid_vlan.h"
#include "omcid_uni.h"   /* the VEIP map (association 10) */
#include "omcid_persona.h"
#include "omcid_present.h"
#include "crc32/crc32.h"
#include <string.h>

/* ================================================================================== the fake driver additions */
struct vreq { u32 cmd; u32 size; u32 w[8]; };
static struct vfake {
	struct cap cap;
	u8 ev[OMCID_EXT_VLAN_ENTRIES][OMCID_EXT_VLAN_BUF];
	u32 tf_next;
	u32 custom[8];
	u32 parser[5];
	u32 sce[44];
	u32 n;                 /* group ioctls seen (not table entries) */
	struct vreq log[512];
	u32 tf_create[16][70]; /* the last CREATE requests */
	u32 ncreate;
	u32 fail_cmd;          /* an ioctl id to fail with -5 (0 = none) */
} V;

static int vlan_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	if (V.fail_cmd && cmd == V.fail_cmd)
		return -5;
	switch (cmd) {
	case OMCID_IOC_GPE_EXT_VLAN_GET:
	case OMCID_IOC_GPE_EXT_VLAN_SET:
	case OMCID_IOC_GPE_TAGGING_FILTER_CREATE:
	case OMCID_IOC_GPE_TAGGING_FILTER_DELETE:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET:
	case OMCID_IOC_GPE_PARSER_CFG_GET:
	case OMCID_IOC_GPE_PARSER_CFG_SET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET:
		if (V.n < ARRAY_LEN(V.log)) {
			V.log[V.n].cmd = cmd;
			V.log[V.n].size = size;
			memcpy(V.log[V.n].w, data, size < 32 ? size : 32);
		}
		V.n++;
		break;
	default:
		return cap_issue(ctx, cmd, data, size);
	}
	switch (cmd) {
	case OMCID_IOC_GPE_EXT_VLAN_GET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES) {
			u32 idx = w[0];
			memcpy(data, V.ev[idx], 1042);
			w[0] = idx;
		}
		break;
	case OMCID_IOC_GPE_EXT_VLAN_SET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES)
			memcpy(V.ev[w[0]], data, 1042);
		break;
	case OMCID_IOC_GPE_TAGGING_FILTER_CREATE:
		if (V.ncreate < ARRAY_LEN(V.tf_create))
			memcpy(V.tf_create[V.ncreate], data, 280);
		V.ncreate++;
		w[0] = V.tf_next++;
		break;
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET: memcpy(data, V.custom, 32); break;
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET: memcpy(V.custom, data, 32); break;
	case OMCID_IOC_GPE_PARSER_CFG_GET:     memcpy(data, V.parser, 20); break;
	case OMCID_IOC_GPE_PARSER_CFG_SET:     memcpy(V.parser, data, 20); break;
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET:  memcpy(data, V.sce, 176); break;
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET:  memcpy(V.sce, data, 176); break;
	default: break;
	}
	return 0;
}

/* the ext-VLAN entry `idx` as the fake driver holds it (native words, the omcid_api_vlan.c struct layout) */
static u32 evw(u32 idx, u32 off) { u32 v; memcpy(&v, V.ev[idx] + off, 4); return v; }
static u32 ev_num(u32 idx) { u16 v; memcpy(&v, V.ev[idx] + EV_OFF_NUM_VALID, 2); return v; }
static u32 ev_r(u32 idx, u32 i, u32 w) { return evw(idx, EV_OFF_RULE(i) + 4 * w); }
static u32 ev_t(u32 idx, u32 i, u32 w) { return evw(idx, EV_OFF_TREAT(i) + 4 * w); }
static u32 count_cmd(u32 cmd)
{
	u32 c = 0;
	for (u32 i = 0; i < V.n && i < ARRAY_LEN(V.log); i++)
		c += V.log[i].cmd == cmd;
	return c;
}

static void vfix(struct omci_ctx *ctx, struct mib *mib)
{
	memset(&V, 0, sizeof V);
	V.tf_next = 7;
	mib_init(mib);
	cap_ctx(ctx, mib, &V.cap);
	V.cap.fake = true;
	ctx->dev_issue = vlan_issue;
	omcid_omcc_version_set(0xa0);    /* the IOP mask is ctx->iop_mask: 0 in cap_ctx's ctx */
	omci_tbl_clock_set(NULL);
}

/* a bridge port ME 47 `inst` the MIB knows (OMCI TP type `tp`), mapped to bridge-port row `bp` whose GPE tp_type / pointer
 * are `gtp` / `ptr` — the state group 2's ME 47 Create leaves, seeded directly */
static void mk_bport(struct omci_ctx *ctx, struct mib *mib, u16 inst, u8 tp, u32 bp, u32 gtp, u32 ptr)
{
	struct me *me = mib_me_create(mib, 47, inst, NULL);
	struct fake_row *r = fake_row(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, true);
	struct gpe_table_entry e;
	if (me)
		me->data[3] = tp;
	(void)omci_map_explicit(ctx, OMCI_MAP_MACBRIDGEPORT, inst, bp);
	memset(&e, 0, sizeof e);
	gte_set(&e, BP_TP_TYPE, gtp);
	gte_set(&e, BP_TP_POINTER, ptr);
	memcpy(r->data, e.data, sizeof r->data);
}

/* an extended request (device id 0x0B): header, 2-byte content length, content, CRC-32 MIC over all before it */
static int mk_ext(u8 *buf, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content, u32 clen)
{
	u32 crc;
	set_be16(buf, tci);
	buf[2] = (u8)(action | OMCI_MT_AR);
	buf[3] = OMCI_DEV_EXTENDED;
	set_be16(buf + 4, cls);
	set_be16(buf + 6, inst);
	set_be16(buf + 8, (u16)clen);
	if (clen)
		memcpy(buf + 10, content, clen);
	crc = crc32_aal5(buf, 10 + clen);
	buf[10 + clen] = (u8)(crc >> 24);
	buf[11 + clen] = (u8)(crc >> 16);
	buf[12 + clen] = (u8)(crc >> 8);
	buf[13 + clen] = (u8)crc;
	return (int)(14 + clen);
}

static int xfer_ext(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content,
		    u32 clen, u8 *rsp, struct omci_msg *r)
{
	static u8 req[OMCI_FRAME_MAX];
	int n = mk_ext(req, tci, action, cls, inst, content, clen);
	n = msg_handle(ctx, mib, req, (u32)n, rsp, OMCI_FRAME_MAX);
	if (n <= 0)
		return -1;
	return omci_parse(rsp, (u32)n, r);
}

/* RX VLAN table rows (G.988 9.3.13 attribute 6), as 4 big-endian words */
static void row(u8 *p, u32 w0, u32 w1, u32 w2, u32 w3)
{
	const u32 w[4] = { w0, w1, w2, w3 };
	for (u32 i = 0; i < 4; i++) {
		p[4 * i] = (u8)(w[i] >> 24);
		p[4 * i + 1] = (u8)(w[i] >> 16);
		p[4 * i + 2] = (u8)(w[i] >> 8);
		p[4 * i + 3] = (u8)w[i];
	}
}
/* single-tagged VID v, any priority -> no treatment (rule 28 = 1.19 "Do not modify anything if tag is C") */
static void row_pass(u8 *p, u32 vid) { row(p, 0xf8000000u, 0x80000000u | vid << 15, 0x000f0000u, 0x000f0000u); }
/* untagged + Ethertype 1 (IPv4) -> drop (rule 3 = 0.4 "Drop all (non-default flow)": a US action, no DS reverse) */
static void row_drop_ipv4(u8 *p) { row(p, 0xf8000000u, 0xf8000001u, 0xc00f0000u, 0x000f0000u); }
/* the delete form of a row: its 8 filter bytes + treatment remove 3 / prio 15 / VID 0x1fff / TPID 7 (twice) */
static void row_delete(u8 *p, const u8 *key)
{
	static const u8 del[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
	memmove(p, key, 8);
	memcpy(p + 8, del, 8);
}
#define EV_OFF_EVT0 EV_OFF_OUT_TPID   /* extended_vlan_tbl word 0 (output << 16 | input) */

/* ME 171 Create content: association type, associated ME ptr (the set-by-create attributes 1 and 7) */
static u8 ev171_create(struct omci_ctx *ctx, struct mib *mib, u16 inst, u8 assoc, u16 ptr)
{
	u8 c[3], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	c[0] = assoc;
	set_be16(c + 1, ptr);
	if (xfer(ctx, mib, 0x7101, OMCI_ACT_CREATE, 171, inst, c, 3, rsp, &r) != 0)
		return 0xff;
	return r.content[0];
}

static u8 ev171_set_row(struct omci_ctx *ctx, struct mib *mib, u16 inst, const u8 *row16)
{
	u8 c[18], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	set_be16(c, 0x0400);
	memcpy(c + 2, row16, 16);
	if (xfer(ctx, mib, 0x7102, OMCI_ACT_SET, 171, inst, c, 18, rsp, &r) != 0)
		return 0xff;
	return r.content[0];
}

/* the hand-derived rule / treatment words (stock2 action_add bit packing over the decoded maps):
 *   d0 untagged default (rule 0 = 0.1): US: zero|def, tb 15 tpid 4, ta 15 tpid 4, both tags not generated
 *   d1 single-tagged default (rule 10 = 1.1): one|def, tb/ta 15, inner not generated
 *   d2 double-tagged default (rule 43 = 2.1): two|def, tb/ta 15
 *   B  VID 100 pass (rule 28 = 1.19): one, outer VID filter 100 enabled, tb/ta 15, inner not generated */
#define R0_D0 0x00000001u
#define R0_D1 0x00000002u
#define R0_D2 0x00000004u
#define R1_DEF 0xa0000000u
#define T0_D0_US 0x0008000fu
#define T1_D0_US 0x8608000fu
#define T1_D0_DS 0x8600000fu
#define T1_D1 0x8400000fu
#define T1_D2 0x8000000fu
#define R0_VID(v) ((u32)(v) << 13 | 0x1000u | 2u)
#define R1_ND 0x80000000u

/* ============================================================================================== the tests */

/* 171 Create (association 0 = a bridge port on LAN 2): the US/DS ext-VLAN entries, their TPIDs, the parser, the LAN-port
 * row, and the three default rules in both directions */
static void t_vlan171_create(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u32 pc3;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	expect(ev171_create(&ctx, &mib, 0x0201, 0, 0x0201) == OMCI_MR_OK, "171 create: result 0");
	expect(mib_me_find(&mib, 171, 0x0201) != NULL, "171 create: instance kept");
	expect((evw(0, EV_OFF_W1) >> 31) == 1 && ((evw(0, EV_OFF_W1) >> 16) & 0x3fff) == 0 && evw(0, EV_OFF_MAX_VLANS) == 64,
	       "171 create: US ext-VLAN 0 valid, rule pointer 0, 64 rules");
	expect((evw(1, EV_OFF_W1) >> 31) == 1 && ((evw(1, EV_OFF_W1) >> 16) & 0x3fff) == 64,
	       "171 create: DS ext-VLAN 1 valid, rule pointer 64");
	memcpy(&pc3, (u8 *)V.parser + 12, 4);
	expect(count_cmd(OMCID_IOC_GPE_PARSER_CFG_SET) == 1 && pc3 == 0x8100,
	       "171 create: parser tpid[3] = the input TPID, unset (0) -> 0x8100 (OMCID-FIX(tpid unset))");
	expect(rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 2, LP_EXT_VLAN_ENABLE_EGRESS) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 2, LP_EXT_VLAN_INDEX_EGRESS) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 2, LP_EXT_VLAN_ENABLE_INGRESS) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 2, LP_EXT_VLAN_INDEX_INGRESS) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 2, LP_EXT_VLAN_INCREMENTAL) == 1,
	       "171 create: LAN 2 ext-VLAN egress 1 / ingress 0, both enabled, incremental");
	expect(ev_num(0) == 3 && ev_num(1) == 3, "171 create: 3 default rules each direction");
	expect(ev_r(0, 0, 0) == R0_D0 && ev_r(0, 0, 1) == R1_DEF && ev_t(0, 0, 0) == T0_D0_US && ev_t(0, 0, 1) == T1_D0_US,
	       "171 create: US rule 0 = the untagged default (TPID treatment 4 from the US map)");
	expect(ev_r(0, 1, 0) == R0_D1 && ev_t(0, 1, 1) == T1_D1 && ev_r(0, 2, 0) == R0_D2 && ev_t(0, 2, 1) == T1_D2,
	       "171 create: US rules 1/2 = the single- and double-tagged defaults");
	expect(ev_r(1, 0, 0) == R0_D0 && ev_t(1, 0, 0) == 0xfu && ev_t(1, 0, 1) == T1_D0_DS,
	       "171 create: DS untagged default without the US TPID rewrite");
	expect(ctx.api.dscp[0].ref == 2, "171 create: one DSCP profile reference per direction");
}
OMCID_UTEST(t_vlan171_create);

/* 171 validate: a missing association target / type 11 -> PARAM_ERR with attrs 1+7; DS mode 9 on a Set -> attr 5 */
static void t_vlan171_validate(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[3], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	c[0] = 0; set_be16(c + 1, 0x0999);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 171, 0x0201, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x8200 && !mib_me_find(&mib, 171, 0x0201), "171 validate: missing bridge port -> 3, 0x8200");
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	c[0] = 11; set_be16(c + 1, 0x0201);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 171, 0x0201, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x8200, "171 validate: association type 11 -> 3, 0x8200");
	expect(ev171_create(&ctx, &mib, 0x0201, 0, 0x0201) == OMCI_MR_OK, "171 validate: a valid create");
	{
		u8 s[3];
		set_be16(s, 0x0800); s[2] = 9;
		expect(xfer(&ctx, &mib, 3, OMCI_ACT_SET, 171, 0x0201, s, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
		       get_be16(r.content + 3) == 0x0800, "171 validate: DS mode 9 -> 3, exec 0x0800");
		s[2] = 8;
		expect(xfer(&ctx, &mib, 4, OMCI_ACT_SET, 171, 0x0201, s, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
		       "171 validate: DS mode 8 accepted (7.5.1's 0..8, not 4.5.0's 0..1)");
	}
}
OMCID_UTEST(t_vlan171_validate);

/* a row Set: the generic (non-HWTC/ALCL) arm sorts the non-default rows in front of the defaults */
static void t_vlan171_rows(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 b[16], c2[16];
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	row_pass(c2, 200);
	row_pass(b, 100);
	expect(ev171_set_row(&ctx, &mib, 0x0201, c2) == OMCI_MR_OK, "171 rows: set VID 200 row");
	expect(ev171_set_row(&ctx, &mib, 0x0201, b) == OMCI_MR_OK, "171 rows: set VID 100 row");
	expect(ev_num(0) == 5 && ev_num(1) == 5, "171 rows: 2 rows + 3 defaults per direction");
	expect(ev_r(0, 0, 0) == R0_VID(100) && ev_r(0, 0, 1) == R1_ND && ev_t(0, 0, 0) == 0xfu && ev_t(0, 0, 1) == T1_D1,
	       "171 rows: generic arm sorted: rule 0 = VID 100 (rule 1.19 action)");
	expect(ev_r(0, 1, 0) == R0_VID(200) && ev_r(0, 2, 0) == R0_D0 && ev_r(1, 1, 0) == R0_VID(200),
	       "171 rows: VID 200 next, then the defaults (US and DS)");
	/*@ the same row again: a TABLE attribute always counts as changed (stock2 is_data_updated @0x40af90: record prop & 0x40
	 * -> the bit set without a memcmp — framework merge 2026-10-13), so the update runs again: result 0, the rules as
	 * they were (the row replaces itself) */
	{
		u32 before = V.n;
		expect(ev171_set_row(&ctx, &mib, 0x0201, b) == OMCI_MR_OK && V.n > before && ev_num(0) == 5 && ev_num(1) == 5 &&
		       ev_r(0, 0, 0) == R0_VID(100) && ev_r(0, 1, 0) == R0_VID(200),
		       "171 rows: the same row re-sent reaches the update (TABLE attr), rules unchanged");
	}
	/* the same filter with a don't-care outer VID (0 instead of 4096): the key compare 0x415944 masks it -> overridden */
	row(b, 0xf0000000u, 0x80000000u | 100u << 15, 0x000f0000u, 0x000f0000u);
	expect(ev171_set_row(&ctx, &mib, 0x0201, b) == OMCI_MR_OK && ev_num(0) == 5,
	       "171 rows: a single-tagged filter differing only in the outer VID overrides the row (masked key)");
	/*@ drop all untagged (rule 2 = 0.3, the untagged default's key): the default overridden in place; its DS rule comes from
	 * rule 0.1 (a rule N.3 takes N.1's reverse when DS mode < 5, @0x439cbe) */
	row(b, 0xf0000000u, 0xf0000000u, 0xc00f0000u, 0x000f0000u);   /* untagged, VIDs 0: the untagged arm masks them */
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	expect(ev_num(0) == 5 && ev_num(1) == 5 && ev_r(0, 2, 0) == R0_D0 && ev_t(0, 2, 1) == 0x8708000fu &&
	       ev_r(1, 2, 0) == R0_D0 && ev_t(1, 2, 1) == T1_D0_DS,
	       "171 rows: untagged drop: US discard (0x8708000f), DS = rule 0.1's do-nothing");
}
OMCID_UTEST(t_vlan171_rows);

/* HWTC: replace semantics, a non-default row inserted at the HEAD (list order, no sort) */
static void t_vlan171_hwtc(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 b[16], c2[16], b2[16];
	vfix(&ctx, &mib);
	omcid_test_olt_row(&mib, "HWTC", NULL);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	row_pass(b, 100);
	row_pass(c2, 200);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	(void)ev171_set_row(&ctx, &mib, 0x0201, c2);
	expect(ev_r(0, 0, 0) == R0_VID(200) && ev_r(0, 1, 0) == R0_VID(100) && ev_r(0, 2, 0) == R0_D0,
	       "171 hwtc: the newest row first (head insertion), no sort");
	/* the same filter, a new treatment (rule 1.17: remove 1, push VID 300 prio 0): the old row replaced, the new at head */
	row(b2, 0xf8000000u, 0x80320000u, 0x400f0000u, 300u << 3);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b2);
	/* rule 26's US map puts the new tag in tag B: tagb VID = the row's inner treatment VID (-18), prio = -17 (0) */
	expect(ev_num(0) == 5 && ev_t(0, 0, 0) == (300u << 4) && ev_r(0, 1, 0) == R0_VID(200),
	       "171 hwtc: replace = remove + head insert (the VID 300 push first, VID 200 second)");
}
OMCID_UTEST(t_vlan171_hwtc);

/* ALCL: the IOP passthrough (priority-tagged VID 0) DS rule in front of the single-tagged default's DS rule */
static void t_vlan171_alcl(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	vfix(&ctx, &mib);
	omcid_test_olt_row(&mib, "ALCL", NULL);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	expect(ev_num(0) == 3 && ev_num(1) == 4, "171 alcl: 3 US rules, 4 DS rules (one IOP rule)");
	expect(ev_r(1, 1, 0) == 0x1002u && ev_r(1, 1, 1) == R1_ND && ev_t(1, 1, 0) == 0xfu && ev_t(1, 1, 1) == 0x8600000fu,
	       "171 alcl: DS rule 1 = the IOP VID-0 passthrough (the action @0x45d514)");
	expect(ev_r(1, 2, 0) == R0_D1 && ev_r(1, 0, 0) == R0_D0, "171 alcl: the defaults around it");
}
OMCID_UTEST(t_vlan171_alcl);

/*@ OMCID-FIX(extvlan delete): a row with no DS reverse shifts the DS rule numbers; a delete must not hit another rule */
static void t_vlan171_delete_fix(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 a[16], b[16], d[16];
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	row_drop_ipv4(a);
	row_pass(b, 100);
	(void)ev171_set_row(&ctx, &mib, 0x0201, a);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	expect(ev_num(0) == 5 && ev_num(1) == 4, "171 delete: 5 US rules, 4 DS (the drop row has no DS reverse)");
	expect(V.custom[1] == 0x0800u, "171 delete: the drop row's IPv4 Ethertype registered in custom ety1");
	row_delete(d, a);
	expect(ev171_set_row(&ctx, &mib, 0x0201, d) == OMCI_MR_OK, "171 delete: the delete row accepted");
	expect(ev_num(0) == 4 && ev_r(0, 0, 0) == R0_VID(100) && ev_r(0, 1, 0) == R0_D0,
	       "171 delete: US = VID 100 + the 3 defaults");
	expect(ev_num(1) == 4 && ev_r(1, 0, 0) == R0_VID(100) && ev_r(1, 1, 0) == R0_D0 && ev_r(1, 2, 0) == R0_D1,
	       "171 delete: DS keeps all 4 rules (stock would drop DS rule 1, the untagged default)");
	row_delete(d, b);
	(void)ev171_set_row(&ctx, &mib, 0x0201, d);
	expect(ev_num(0) == 3 && ev_num(1) == 3 && ev_r(1, 0, 0) == R0_D0, "171 delete: the second delete leaves the defaults");
	/* a default row is never deleted; an unknown row -> success, no change */
	row_delete(d, b);
	expect(ev171_set_row(&ctx, &mib, 0x0201, d) == OMCI_MR_OK && ev_num(0) == 3,
	       "171 delete: a row not in the table -> 0, nothing removed (stock2, not 4.5.0's INVALID_VAL)");
}
OMCID_UTEST(t_vlan171_delete_fix);

/* Get (table attribute 6) + Get-Next, baseline and extended; the copy, its chunks, its 60-s timeout and the 5-slot store */
static u64 fake_now;
static u64 fake_clock(void) { return fake_now; }

static void t_vlan_table_getnext(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[4], rsp[OMCI_FRAME_MAX], b[16];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	row_pass(b, 100);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	/* baseline Get of attr 6 (+ attr 1, which the table path drops from the mask) */
	set_be16(c, 0x8400);
	expect(xfer(&ctx, &mib, 0x10, OMCI_ACT_GET, 171, 0x0201, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x0400 && get_be16(r.content + 3) == 0 && get_be16(r.content + 5) == 64 &&
	       get_be16(r.content + 28) == 0 && get_be16(r.content + 30) == 0,
	       "tbl get: result 0, mask = the table bit only, size 64 (4 rows), opt/exec 0");
	set_be16(c, 0x0400); set_be16(c + 2, 0);
	expect(xfer(&ctx, &mib, 0x11, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x0400 && memcmp(r.content + 3, b, 16) == 0 && r.content[19] == 0xf8,
	       "tbl getnext: seq 0 = 29 bytes: the VID 100 row (idx 0), then the untagged default");
	set_be16(c + 2, 2);
	expect(xfer(&ctx, &mib, 0x12, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[3] == 0 && r.content[6] == 0x0f && r.content[8] == 0 && r.content[9] == 0,
	       "tbl getnext: seq 2 = the last 6 bytes (offset 58: the double-tagged default's 00 00 00 0f 00 00)");
	set_be16(c + 2, 3);
	expect(xfer(&ctx, &mib, 0x13, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "tbl getnext: past the end -> 3");
	set_be16(c, 0x0600); set_be16(c + 2, 0);
	expect(xfer(&ctx, &mib, 0x14, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "tbl getnext: two attributes -> 3");
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &mib, 0x15, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "tbl getnext: an attribute without a copy -> 3");
	/* extended: the whole 64-byte table in one chunk; length = 3 + 64 */
	set_be16(c, 0x0400); set_be16(c + 2, 0);
	expect(xfer_ext(&ctx, &mib, 0x16, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content_len == 67 &&
	       r.content[0] == OMCI_MR_OK && memcmp(r.content + 3, b, 16) == 0, "tbl getnext ext: 3 + 64 bytes");
	expect(xfer_ext(&ctx, &mib, 0x17, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 2, rsp, &r) == 0 && r.content_len == 1 &&
	       r.content[0] == OMCI_MR_PROC_ERR, "tbl getnext ext: content < 4 -> length 1, result 1");
	/* extended Get: result, mask, opt, exec, size; length 11 */
	set_be16(c, 0x0400);
	expect(xfer_ext(&ctx, &mib, 0x18, OMCI_ACT_GET, 171, 0x0201, c, 2, rsp, &r) == 0 && r.content_len == 11 &&
	       get_be16(r.content + 1) == 0x0400 && get_be16(r.content + 7) == 0 && get_be16(r.content + 9) == 64, "tbl get ext: length 11");
	/* the 60-s timeout, re-armed by every Get-Next */
	omci_tbl_clock_set(fake_clock);
	fake_now = 1000;
	set_be16(c, 0x0400);
	(void)xfer(&ctx, &mib, 0x20, OMCI_ACT_GET, 171, 0x0201, c, 2, rsp, &r);
	fake_now = 1000 + 59999;
	set_be16(c + 2, 0);
	expect(xfer(&ctx, &mib, 0x21, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "tbl timeout: live at 59.999 s");
	fake_now += 59999;
	expect(xfer(&ctx, &mib, 0x22, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "tbl timeout: re-armed by the Get-Next");
	fake_now += 60000;
	expect(xfer(&ctx, &mib, 0x23, OMCI_ACT_GET_NEXT, 171, 0x0201, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "tbl timeout: expired after 60 s -> 3");
	omci_tbl_clock_set(NULL);
}
OMCID_UTEST(t_vlan_table_getnext);

/*@ the 5-slot copy store: a sixth table evicts the first valid copy (stock2 empty_get @0x409b94) */
static void t_vlan_table_slots(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[4], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	for (u16 i = 1; i <= 6; i++)
		expect(ev171_create(&ctx, &mib, i, 0, 0x0201) == OMCI_MR_OK, "tbl slots: create");
	set_be16(c, 0x0400); set_be16(c + 2, 0);
	for (u16 i = 1; i <= 6; i++)
		(void)xfer(&ctx, &mib, i, OMCI_ACT_GET, 171, i, c, 2, rsp, &r);
	expect(xfer(&ctx, &mib, 0x31, OMCI_ACT_GET_NEXT, 171, 1, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "tbl slots: the first copy evicted by the sixth");
	expect(xfer(&ctx, &mib, 0x32, OMCI_ACT_GET_NEXT, 171, 6, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       xfer(&ctx, &mib, 0x33, OMCI_ACT_GET_NEXT, 171, 2, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "tbl slots: the others live");
}
OMCID_UTEST(t_vlan_table_slots);

/* Set-table (29): extended only, one table attribute, whole rows, each through the update */
static void t_vlan_set_table(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[2 + 33], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	set_be16(c, 0x0400);
	row_pass(c + 2, 100);
	row_pass(c + 18, 200);
	expect(xfer_ext(&ctx, &mib, 1, OMCI_ACT_SET_TABLE, 171, 0x0201, c, 34, rsp, &r) == 0 && r.content_len == 1 &&
	       r.content[0] == OMCI_MR_OK && ev_num(0) == 5, "set-table: two rows applied, length-1 response");
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_SET_TABLE, 171, 0x0201, c, 18, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_NOT_SUPPORTED, "set-table: baseline -> 2");
	expect(xfer_ext(&ctx, &mib, 3, OMCI_ACT_SET_TABLE, 171, 0x0201, c, 33, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PROC_ERR, "set-table: a partial row -> 1");
	set_be16(c, 0x0600);
	expect(xfer_ext(&ctx, &mib, 4, OMCI_ACT_SET_TABLE, 171, 0x0201, c, 18, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR, "set-table: two attributes -> 3");
	set_be16(c, 0x8000);
	expect(xfer_ext(&ctx, &mib, 5, OMCI_ACT_SET_TABLE, 171, 0x0201, c, 3, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR, "set-table: a non-table attribute -> 3");
}
OMCID_UTEST(t_vlan_set_table);

/*@ OMCID-FIX(extvlan dscp ref): repeated cfg Sets do not pile up DSCP references; Delete releases them */
static void t_vlan171_dscp_ref(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 s[26], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	set_be16(s, 0x0100);                 /* attr 8 DSCP map: a non-zero map -> a new profile */
	memset(s + 2, 0x24, 24);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 171, 0x0201, s, 26, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "dscp: set a DSCP map");
	expect(ctx.api.dscp[0].ref == 0 && ctx.api.dscp[1].ref == 2, "dscp: the old profile released, the new one held x2");
	expect((evw(0, EV_OFF_W1) & 7) == 1 && (evw(1, EV_OFF_W1) & 7) == 1, "dscp: both entries point at profile 1");
	set_be16(s, 0x2000); set_be16(s + 2, 0x8100);   /* attr 3 input TPID: the same map again */
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_SET, 171, 0x0201, s, 4, rsp, &r);
	expect(ctx.api.dscp[1].ref == 2, "dscp: an unchanged map keeps 2 references (stock: 4)");
	expect((evw(0, EV_OFF_EVT0) & 0xffff) == 0x8100 && (evw(1, EV_OFF_EVT0) >> 16) == 0x8100,
	       "dscp: input TPID on US, output on DS (swapped)");
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_DELETE, 171, 0x0201, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "dscp: delete");
	expect(ctx.api.dscp[1].ref == 0 && (evw(0, EV_OFF_W1) >> 31) == 0 && (evw(1, EV_OFF_W1) >> 31) == 0,
	       "dscp: delete released both and invalidated both entries");
}
OMCID_UTEST(t_vlan171_dscp_ref);

/*@ OMCID-FIX(tpid unset) (W1439 part TP): an ME 171 whose input / output TPID the OLT never Sets (G.988 9.3.13 attributes 3 / 4,
 * not set by create) — the household line's stream of 2026-12-01. The hardware gets 0x8100 for each unset TPID: both
 * directions' tables (DS swaps input / output) and the parser's fourth slot; the OLT reads back the MIB's own 0. A TPID the OLT
 * does Set (0x88a8) reaches the hardware unchanged, half by half. The ME 78 merge's freshly opened set (a direction its mode
 * leaves 0) carries 0x8100 too. Every check is named "tpid unset: …" */
static u32 tpid_pc3(void) { u32 v; memcpy(&v, (u8 *)V.parser + 12, 4); return v; }
static bool tpid_get(struct omci_ctx *ctx, struct mib *mib, u16 tci, u16 in, u16 out)
{
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	set_be16(c, 0x3000);
	return xfer(ctx, mib, tci, OMCI_ACT_GET, 171, 0x0201, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x3000 && get_be16(r.content + 3) == in && get_be16(r.content + 5) == out;
}
static void t_vlan171_tpid_unset(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 b[16], s[4], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u32 idx = 0;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	expect(ev171_create(&ctx, &mib, 0x0201, 0, 0x0201) == OMCI_MR_OK, "tpid unset: create (attributes 3 / 4 not named)");
	row_pass(b, 12);
	expect(ev171_set_row(&ctx, &mib, 0x0201, b) == OMCI_MR_OK && ev_num(0) == 4 && ev_num(1) == 4,
	       "tpid unset: a VID 12 row taken in both directions");
	expect(evw(0, EV_OFF_EVT0) == 0x81008100u && evw(1, EV_OFF_EVT0) == 0x81008100u,
	       "tpid unset: never Set -> the US and DS tables' input / output TPID 0x8100 / 0x8100 (stock2: 0 / 0)");
	expect(tpid_pc3() == 0x8100u, "tpid unset: never Set -> the parser's fourth TPID 0x8100 (stock2: 0)");
	expect(tpid_get(&ctx, &mib, 0x11, 0x0000, 0x0000), "tpid unset: a Get of 3 / 4 still answers the MIB's 0 / 0");
	set_be16(s, 0x2000);
	set_be16(s + 2, 0x88a8);
	expect(xfer(&ctx, &mib, 0x12, OMCI_ACT_SET, 171, 0x0201, s, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "tpid unset: the OLT Sets the input TPID 0x88a8");
	expect(evw(0, EV_OFF_EVT0) == 0x810088a8u && evw(1, EV_OFF_EVT0) == 0x88a88100u && tpid_pc3() == 0x88a8u,
	       "tpid unset: input 0x88a8 unchanged (US input, DS output, the parser), the unset output still 0x8100");
	expect(tpid_get(&ctx, &mib, 0x13, 0x88a8, 0x0000), "tpid unset: a Get answers 0x88a8 / 0");
	set_be16(s, 0x1000);
	expect(xfer(&ctx, &mib, 0x14, OMCI_ACT_SET, 171, 0x0201, s, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       evw(0, EV_OFF_EVT0) == 0x88a888a8u && evw(1, EV_OFF_EVT0) == 0x88a888a8u && tpid_pc3() == 0x88a8u &&
	       tpid_get(&ctx, &mib, 0x15, 0x88a8, 0x88a8),
	       "tpid unset: both Set 0x88a8 -> 0x88a8 / 0x88a8 in both tables, the parser and the Get");
	expect(omci_api_ext_vlan_rules_open(&ctx, 0x004e0777u, 1, 1, &idx) == 0 && (evw(idx, EV_OFF_W1) >> 31) == 1 &&
	       evw(idx, EV_OFF_EVT0) == 0x81008100u,
	       "tpid unset: the ME 78 merge's freshly opened set -> 0x8100 / 0x8100");
}
OMCID_UTEST(t_vlan171_tpid_unset);

/*@ OMCID-FIX(ds idx uninit): a GEM IWTP association with DS mode 1 writes the DS GEM row disabled, index 0 */
static void t_vlan171_gem_ds1(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[3], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	(void)mib_me_create(&mib, 266, 0x0501, NULL);
	(void)omci_map_explicit(&ctx, OMCI_MAP_GEMITP_GPIX, 0x0501, 9);
	c[0] = 5; set_be16(c + 1, 0x0501);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 171, 0x0501, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "gem: create on a GEM IWTP");
	expect(rowget(&V.cap, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EXT_VLAN_ENABLE) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_EXT_VLAN_ENABLE) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_EXT_VLAN_INDEX) == 1, "gem: DS mode 0 -> both rows enabled");
	{
		u8 s[3];
		set_be16(s, 0x0800); s[2] = 1;
		(void)xfer(&ctx, &mib, 2, OMCI_ACT_SET, 171, 0x0501, s, 3, rsp, &r);
	}
	expect(rowget(&V.cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_EXT_VLAN_ENABLE) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_EXT_VLAN_INDEX) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_US_GEM_PORT, 9, USG_EXT_VLAN_ENABLE) == 1,
	       "gem: DS mode 1 -> the DS GEM row disabled, index 0 (stock: enabled, a stack index)");
	{
		u8 b[16];
		row_pass(b, 100);
		(void)ev171_set_row(&ctx, &mib, 0x0501, b);
		expect(ev_num(0) == 4 && ev_num(1) == 3, "gem: DS mode 1 programs US rules only (filter2action @0x43914c)");
	}
}

/*@ the DS map's per-mode field selection (@0x439cf8-0x439d66) and mode 8's discard */
static void t_vlan_ds_modes(void)
{
	const u32 f[EVF_NUM] = { 15, 4096, 0, 8, 100, 0, 0, 0, 15, 0, 0, 15, 0, 0 };
	u8 ds[EVA_SIZE], us[EVA_SIZE];
	(void)omci_api_ext_vlan_filter2action(NULL, 0, f, ds, us);
	expect(ds[EVA_VALID] && ds[EVA_O_VID_EN] == 1 && ds[EVA_O_VID + 1] == 100 && !ds[EVA_DISCARD],
	       "ds modes: mode 0 matches the VID");
	(void)omci_api_ext_vlan_filter2action(NULL, 4, f, ds, us);
	expect(ds[EVA_VALID] && ds[EVA_O_VID_EN] == 0 && ds[EVA_O_VID + 1] == 0, "ds modes: mode 4 (priority only) drops the VID");
	(void)omci_api_ext_vlan_filter2action(NULL, 3, f, ds, us);
	expect(ds[EVA_O_VID_EN] == 1, "ds modes: mode 3 (VID only) keeps it");
	(void)omci_api_ext_vlan_filter2action(NULL, 8, f, ds, us);
	expect(ds[EVA_DISCARD] == 1 && us[EVA_DISCARD] == 0, "ds modes: mode 8 discards downstream");
	(void)omci_api_ext_vlan_filter2action(NULL, 1, f, ds, us);
	expect(!ds[EVA_VALID] && us[EVA_VALID], "ds modes: mode 1 has no DS action");
}
OMCID_UTEST(t_vlan_ds_modes);
OMCID_UTEST(t_vlan171_gem_ds1);

/*@ =========================================================================== W874: ME 171 without an instance / row bound
 * stock2 mallocs the 40-B internal per ME (@0x41582c) and a 32-B node per row (@0x415c4e …) with no count limit; ours held 16
 * instances and 128 rows each. Every check here is named "w874 171" (the mutants' group). */
static long w874_mem_kb = -1;
static long w874_mem(void *user) { (void)user; return w874_mem_kb; }
/* a row whose filter matches no rule of the table (outer and inner priority 9 — neither a tag nor a default): accepted and
 * kept, programs nothing — the rows a hardware bound cannot refuse */
static void row_norule(u8 *p, u32 k) { row(p, 0x90000000u | (k & 0x1fffu) << 15, 0x90000000u, 0x000f0000u, 0x000f0000u); }

static void t_w874_vlan(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[4], rsp[OMCI_FRAME_MAX], b[16];
	struct omci_msg r;
	u32 nok = 0, got = 0, bad = 0, cap;
	static u8 all[8192];
	vfix(&ctx, &mib);
	omcid_rows_mem_set(NULL, NULL);
	/*@ the instances: the 9th Create fails at its ext-VLAN entry (16 entries in all, 2 per Create — stock2's `sltiu 961` on index x
	 * 64 @0x439f22), before the 16-instance table — the bound the table never reaches */
	for (u16 k = 0; k < 9; k++) {
		u8 cc[3];
		(void)mib_me_create(&mib, 266, (u16)(0x0501 + k), NULL);
		(void)omci_map_explicit(&ctx, OMCI_MAP_GEMITP_GPIX, (u16)(0x0501 + k), (u32)(9 + k));
		cc[0] = 5; set_be16(cc + 1, (u16)(0x0501 + k));
		nok += xfer(&ctx, &mib, (u16)(1 + k), OMCI_ACT_CREATE, 171, (u16)(0x0501 + k), cc, 3, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_OK;
	}
	expect(nok == 8 && r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&mib, 171, 0x0509),
	       "w874 171: 8 instances, the 9th refused at its ext-VLAN entry (1) — the hardware's 16 entries, not our table");
#define W874_EV 0x0508   /* the 8th instance */
	/* 300 rows on one instance: the old table held 128 (3 defaults + 125) */
	nok = 0;
	for (u32 k = 0; k < 300; k++) {
		row_norule(b, k + 1);
		nok += ev171_set_row(&ctx, &mib, W874_EV, b) == OMCI_MR_OK;
	}
	expect(nok == 300, "w874 171: 300 rows accepted (row 126 past the old 128 with the 3 defaults)");
	set_be16(c, 0x0400);
	expect(xfer(&ctx, &mib, 0x31, OMCI_ACT_GET, 171, W874_EV, c, 2, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_OK &&
	       ((u32)r.content[3] << 24 | (u32)r.content[4] << 16 | (u32)r.content[5] << 8 | r.content[6]) == 303u * 16u,
	       "w874 171: Get attr 6 -> 303 x 16 = 4,848 B (the copy past 4,096 B)");
	for (u16 seq = 0; got < 303u * 16u; seq++) {
		set_be16(c, 0x0400); set_be16(c + 2, seq);
		if (xfer_ext(&ctx, &mib, (u16)(0x40 + seq), OMCI_ACT_GET_NEXT, 171, W874_EV, c, 4, rsp, &r) != 0 ||
		    r.content_len < 4 || got + r.content_len - 3u > sizeof all)
			break;
		memcpy(all + got, r.content + 3, r.content_len - 3u);
		got += r.content_len - 3u;
	}
	for (u32 k = 0; k < 303 && got == 303u * 16u; k++)
		bad += (all[16 * k] & 0xf0) != 0x90 && (all[16 * k] & 0xf0) != 0xf0 && (all[16 * k] & 0xf0) != 0xe0;
	expect(got == 303u * 16u && bad == 0, "w874 171: every row read back by extended Get-Next");
	/* the memory floor: fill the mapping, then the row needing a growth is refused (3 — stock2's -4), nothing held */
	omcid_rows_mem_set(w874_mem, NULL);
	w874_mem_kb = (long)OMNG_MEM_FLOOR_KB;
	cap = 0;
	for (u32 k = 300; k < 4000; k++) {
		u8 rc;
		row_norule(b, k + 1);
		rc = ev171_set_row(&ctx, &mib, W874_EV, b);
		if (rc != OMCI_MR_OK) {
			expect(rc == OMCI_MR_PARAM_ERR || rc == OMCI_MR_PROC_ERR,
			       "w874 171: under the floor the row past the mapping is refused (the Set fails)");
			cap = k;
			break;
		}
	}
	expect(cap > 300, "w874 171: the floor refuses a growth of the table, not a row that fits");
	w874_mem_kb = -1;
	row_norule(b, cap + 1);
	expect(ev171_set_row(&ctx, &mib, W874_EV, b) == OMCI_MR_OK,
	       "w874 171: MemAvailable unreadable -> the growth admitted");
	omcid_rows_mem_set(NULL, NULL);
	expect(xfer(&ctx, &mib, 0x32, OMCI_ACT_DELETE, 171, W874_EV, NULL, 0, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_OK && !mib_me_find(&mib, 171, W874_EV), "w874 171: delete");
	/*@ the custom Ethertype registration hands the driver 32 bytes, as stock2 (W871 §6 (b); W874 §4) */
	{
		u32 sz = 0;
		V.n = 0;
		row_drop_ipv4(b);
		(void)ev171_set_row(&ctx, &mib, 0x0501, b);
		for (u32 i = 0; i < V.n && i < ARRAY_LEN(V.log); i++)
			if (V.log[i].cmd == OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET)
				sz = V.log[i].size;
		expect(V.custom[1] == 0x0800u && sz == 32u, "w874 171: FIO_GPE_EXT_VLAN_CUSTOM_SET exchanges 32 B (stock2's length)");
	}
	omci_tbl_copy_reset();
#undef W874_EV
}
OMCID_UTEST(t_w874_vlan);

/*@ association 10 (VEIP): the VEIP -> LAN map is stock2's map 30, kept by the UNI group (omci_api_veip_create @0x43fa50); the
 * cfg update resolves it there (@0x438dd4). #375 phase 3: anime4000 VEIP's Create ME 171 answered 1 on ours (a stub map that
 * never matched), 0 on stock2 */
static void t_vlan171_veip(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static const u8 dscp[24];
	vfix(&ctx, &mib);
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 10, 0x0701, 0x0e01, 0x8100, 0x8100, dscp, 0) == OMCI_API_NOT_FOUND,
	       "veip: an unmapped VEIP -> not found (stock2's map miss)");
	expect(omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, 0x0e01, 1) == 0, "test: VEIP 0x0e01 -> LAN 1 (map 30)");
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 10, 0x0701, 0x0e01, 0x8100, 0x8100, dscp, 0) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 1, LP_EXT_VLAN_ENABLE_INGRESS) == 1,
	       "veip: the VEIP's LAN 1 row gets the ext-VLAN binding");
	(void)omci_api_ext_vlan_cfg_data_destroy(&ctx, 0x0701);
	(void)omcid_uni_map_id_remove(OMCID_UNI_MAP_VEIP, 0x0e01);
}
OMCID_UTEST(t_vlan171_veip);

/*@ map 41's index uniqueness (7.5.1 explicit_map @0x434ac0): a second ME 171 on the same LAN port (IP host -> LAN 4) fails.
 * At the api: ME 134 / 11 / 329 (the association classes that use map 41) belong to groups not in this tree, so no ME 171
 * of those types passes validation here. */
static void t_vlan171_lan_unique(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static const u8 dscp[24];
	vfix(&ctx, &mib);
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 3, 0x0601, 0, 0x8100, 0x8100, dscp, 0) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_EXT_VLAN_ENABLE_INGRESS) == 1, "lan: IP host -> LAN 4");
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 3, 0x0602, 0, 0x8100, 0x8100, dscp, 0) == OMCI_API_ERROR,
	       "lan: a second ME 171 on LAN 4 is refused (its LAN already mapped)");
	expect(omci_api_ext_vlan_cfg_data_destroy(&ctx, 0x0601) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_EXT_VLAN_ENABLE_INGRESS) == 0, "lan: destroy clears LAN 4");
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 3, 0x0602, 0, 0x8100, 0x8100, dscp, 0) == 0,
	       "lan: once freed, LAN 4 maps to the second ME");
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 7, 0x0603, 0, 0, 0, dscp, 0) == OMCI_API_ERROR,
	       "lan: association types 7/8/9 -> -1 (\"Unsupported Association Type\")");
}
OMCID_UTEST(t_vlan171_lan_unique);

/* ============================================================================================== ME 84 ===== */
/* ME 84 Create (all three set-by-create attributes) or Set (the attributes in `mask`, in attribute order) */
static u8 vt84(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u16 *tci, u8 n, u8 op, u16 mask)
{
	u8 c[2 + 26], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u32 k = 0;
	if (action == OMCI_ACT_SET) {
		set_be16(c, mask);
		k = 2;
	} else {
		mask = 0xe000;
	}
	if (mask & 0x8000) {
		memset(c + k, 0, 24);
		for (u32 i = 0; i < n && i < 12; i++)
			set_be16(c + k + 2 * i, tci[i]);
		k += 24;
	}
	if (mask & 0x4000)
		c[k++] = op;
	if (mask & 0x2000)
		c[k++] = n;
	if (xfer(ctx, mib, 0x8400, action, 84, inst, c, k, rsp, &r) != 0)
		return 0xff;
	return r.content[0];
}

static void t_vlan84(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static const u16 t2[] = { 0x2064, 0x00c8 }, t3[] = { 0x0064, 0x00c8, 0x012c };
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0301, 1, 6, 0, 1);
	expect(vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0301, t2, 2, 0x10, 0) == OMCI_MR_OK, "84 create: result 0");
	expect(V.ncreate == 1 && V.tf_create[0][1] == 2 && V.tf_create[0][2] == 100 && V.tf_create[0][3] == 200 &&
	       V.tf_create[0][66] == 0xfff && V.tf_create[0][67] == 1 && V.tf_create[0][68] == 0 && V.tf_create[0][69] == 0,
	       "84 create: CREATE count 2, TCIs & 0xfff, mask 0xfff, op 0x10 (table A 0x100fff38): pass_on_match");
	expect(rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_FILTER_INGRESS) == 7 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_INGRESS_EN) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_FILTER_EGRESS) == 7 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_EGRESS_EN) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_INGRESS_UNTAGGED_DROP) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_EGRESS_UNTAGGED_DROP) == 1,
	       "84 create: bridge port 6 filters 7 both directions, untagged dropped");
	expect(vt84(&ctx, &mib, OMCI_ACT_SET, 0x0301, t3, 3, 0x10, 0xa000) == OMCI_MR_OK &&
	       count_cmd(OMCID_IOC_GPE_TAGGING_FILTER_DELETE) == 1 && V.ncreate == 2 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_FILTER_EGRESS) == 8,
	       "84 set: a new list = DELETE (filter 7) + CREATE (filter 8)");
	{
		u32 before = V.n;
		expect(vt84(&ctx, &mib, OMCI_ACT_SET, 0x0301, t3, 0, 0x10, 0x2000) == OMCI_MR_OK && V.n == before &&
		       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_EGRESS_EN) == 1 &&
		       mib_me_find(&mib, 84, 0x0301)->data[25] == 0,
		       "84 set: 0 entries -> success, NO ioctl, the old filter stays (stock2, W723) while the MIB says 0");
	}
	expect(xfer(&ctx, &mib, 9, OMCI_ACT_DELETE, 84, 0x0301, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       count_cmd(OMCID_IOC_GPE_TAGGING_FILTER_DELETE) == 2 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_EGRESS_EN) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_INGRESS_EN) == 0,
	       "84 delete: enables cleared, filter 8 deleted");
	expect(vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0399, t2, 2, 0x10, 0) == OMCI_MR_PARAM_ERR,
	       "84 create: no ME 47 -> refused with 3 (the init returns mib_me_find's -11; the create worker 0x429d4a)");
}
OMCID_UTEST(t_vlan84);

/*@ a MIB reset tears ME 84 down through its shutdown, at its place in stock2's mib_destroy (class order: 84 before 47, both
 * before the api tail's FIO_GPE_FWD_TABLES_CLEANUP) — #375 2026-10-14: the teardown was the VLAN group's reset hook,
 * run AFTER every class (the bridge port already gone) */
static void t_vlan84_reset(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static const u16 t2[] = { 0x2064, 0x00c8 };
	u32 del = 0, tail = 0;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0301, 1, 6, 0, 1);
	expect(vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0301, t2, 2, 0x10, 0) == OMCI_MR_OK, "84 reset: create");
	V.n = 0;
	(void)mib_reset_ex(&ctx, &mib, true);
	/* the api tail's UXC meter step reads the SCE constants (omci_api_mib_destroy_tail): the first such read marks it */
	for (u32 i = 0; i < V.n && i < ARRAY_LEN(V.log); i++) {
		if (V.log[i].cmd == OMCID_IOC_GPE_TAGGING_FILTER_DELETE && !del)
			del = i + 1;
		if (V.log[i].cmd == OMCID_IOC_GPE_SCE_CONSTANTS_GET && !tail)
			tail = i + 1;
	}
	expect(del && tail && del < tail, "84 reset: the filter deleted by 84's shutdown, before the api tail");
	expect(rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_EGRESS_EN) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 6, BP_TAGGING_INGRESS_EN) == 0,
	       "84 reset: the bridge port's tagging enables cleared (the port still mapped when 84 went)");
	expect(!mib_me_find(&mib, 84, 0x0301), "84 reset: the ME is gone");
}
OMCID_UTEST(t_vlan84_reset);

/* ME 84 vendor / version / port-side variants */
static void t_vlan84_variants(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static const u16 t1[] = { 0x0064 }, t0[] = { 0x0000 };
	vfix(&ctx, &mib);
	omcid_test_olt_row(&mib, "ALCL", NULL);
	mk_bport(&ctx, &mib, 0x0301, 5, 6, 3, 9);       /* ALCL arm: TP type 5 (GEM IWTP) */
	(void)vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0301, t1, 1, 0x10, 0);
	expect(V.tf_create[0][1] == 2 && V.tf_create[0][2] == 100 && V.tf_create[0][3] == 0,
	       "84 alcl: a TCI 0 appended on a TP type 5 port");
	mk_bport(&ctx, &mib, 0x0302, 3, 7, 2, 1);       /* TP type 3, TCI 0 already listed; ANI-side GPE row (tp_type 2) */
	omcid_omcc_version_set(0x82);              /* table B: op 0x10 = 0x100fff30 -> egress only */
	(void)vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0302, t0, 1, 0x10, 0);
	expect(V.tf_create[1][1] == 1, "84 alcl: no second TCI 0");
	expect(rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 7, BP_TAGGING_INGRESS_EN) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_BRIDGE_PORT, 7, BP_TAGGING_EGRESS_EN) == 0,
	       "84 table B: egress-only, swapped to ingress on an ANI-side port");
	/*@ stock2: 0x80 has no bit in 1020, so operations >= 0x15 were refused; OMCID-FIX(omcc 80 and 81) gives 0x80 0x86's bit
	 * (inside 1020): no OMCC version omcid accepts lacks it now, and the op is taken as at 0x82-0x86 */
	omcid_omcc_version_set(0x80);
	mk_bport(&ctx, &mib, 0x0303, 1, 8, 0, 1);
	expect(vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0303, t1, 1, 0x15, 0) == OMCI_MR_OK,
	       "84 validate: op 0x15 under OMCC 0x80 -> 0 (omcc 80 and 81; stock2 3)");
	expect(vt84(&ctx, &mib, OMCI_ACT_DELETE, 0x0303, NULL, 0, 0, 0) == OMCI_MR_OK, "84: the 0x0303 filter deleted again");
	{
		static const u16 t12[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
		expect(vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0303, t12, 13, 0x10, 0) == OMCI_MR_PARAM_ERR,
		       "84 validate: 13 entries -> 3");
	}
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);   /* the store is process-wide: leave the launch default for later tests */
}
OMCID_UTEST(t_vlan84_variants);

/* ============================================================================================== ME 78 ===== */
static void t_vlan78(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	u8 c[7], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0711, 1, 4, 0, 3);      /* association 3: a bridge port on LAN 3 */
	c[0] = 1; set_be16(c + 1, 0x2064); c[3] = 1; c[4] = 3; set_be16(c + 5, 0x0711);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 78, 0x0701, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "78 create: US mode 1, DS mode 1, a bridge port");
	expect(ev_num(0) == 1 && evw(0, EV_OFF_EVT0) == 0x81008100u && (ev_r(0, 0, 0) & 3) == 3 &&
	       ev_r(0, 0, 1) == 0x20000000u && ev_t(0, 0, 0) == 0xfu && ev_t(0, 0, 1) == 0x06080641u,
	       "78 us mode 1: one default rule, add tag VID 100 prio 1 TPID 0x8100 (0x06080641)");
	expect(ev_num(1) == 3 && ev_r(1, 2, 0) == 4u && ev_t(1, 0, 1) == 0x0600000fu && ev_t(1, 2, 1) == 0x0200000fu,
	       "78 ds mode 1: 3 rules, the double-tagged one keeps the inner tag");
	expect(rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 3, LP_EXT_VLAN_INDEX_EGRESS) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 3, LP_EXT_VLAN_ENABLE_EGRESS) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 3, LP_EXT_VLAN_INDEX_INGRESS) == 0,
	       "78: LAN 3 ext-VLAN egress 1 / ingress 0");
	/*@ 7.5.1 GETs and modifies the entry: a stale "inner not generated" bit on the double-tagged DS treatment is cleared
	 * (`li v0,5; neg; and` @0x4430ae), and US mode 2 ORs its rule bits over mode 1's */
	{
		u32 t;
		u8 s[3];
		memcpy(&t, V.ev[1] + EV_OFF_TREAT(2) + 4, 4);
		t |= 1u << 26;
		memcpy(V.ev[1] + EV_OFF_TREAT(2) + 4, &t, 4);
		set_be16(s, 0x8000); s[2] = 2;
		expect(xfer(&ctx, &mib, 5, OMCI_ACT_SET, 78, 0x0701, s, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       ev_t(1, 2, 1) == 0x0200000fu && ev_num(0) == 2 && (ev_r(0, 0, 0) & 3) == 3 && (ev_r(0, 1, 0) & 2) == 2 &&
		       ev_t(0, 1, 1) == 0x04080641u, "78 set us mode 2: rule 0 keeps mode 1's bits; DS stale bit 26 cleared");
	}
	c[4] = 3; set_be16(c + 5, 0x0799);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 78, 0x0702, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x1800, "78 validate: a missing bridge port -> 3, 0x1800");
	c[4] = 11; set_be16(c + 5, 0x0e01);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 78, 0x0703, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "78 validate: a missing VEIP passes validation (7.5.1 quirk), the VEIP map then misses -> 1");
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_DELETE, 78, 0x0701, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       (evw(0, EV_OFF_W1) >> 31) == 0 && (evw(1, EV_OFF_W1) >> 31) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 3, LP_EXT_VLAN_ENABLE_EGRESS) == 0, "78 delete: entries + LAN 3 cleared");
	/*@ at the api: IP host (association 1) -> LAN 4; DS mode 0 leaves the egress index 0 (OMCID-FIX(ds idx uninit) twin) */
	expect(omci_api_vlan_tagging_operation_conf_data_update(&ctx, 0x0720, 2, 0x0064, 0, 1, 0) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_EXT_VLAN_ENABLE_INGRESS) == 1 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_EXT_VLAN_ENABLE_EGRESS) == 0 &&
	       rowget(&V.cap, OMCID_GPE_TBL_LAN_PORT, 4, LP_EXT_VLAN_INDEX_EGRESS) == 0,
	       "78 api: IP host -> LAN 4, US only");
}
OMCID_UTEST(t_vlan78);

/*@ HN8145X6N's ME 78 (lib/omci_module/libomci_l2_shell.so OMCI_ME_VlanTagCreate @0x22c7c): the operation modes are not range
 * checked (15 accepted), association types other than 0 / 4 / 10 are stored without a driver call, a shown-only PPTP UNI at
 * the same id is an association the OLT sees, and a missing PPTP UNI answers 3 with mask 0x1800 */
static void t_vlan78_huawei(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	u8 c[7], rsp[OMCI_FRAME_MAX], g[2];
	struct omcid_present_ent pe;
	const struct omcid_persona *p = omcid_persona_find("huawei_hn8145x6n");
	vfix(&ctx, &mib);
	omcid_test_persona_set(p);
	expect(p && omcid_persona_quirk(OMCID_PQ_VLAN_TAG_ANY_MODE), "78 huawei: the HN8145X6N model takes vlan_tag_any_mode");
	omcid_present_reset();
	memset(&pe, 0, sizeof pe);
	pe.kind = OMCID_PRESENT_SHOWN;
	pe.me.class_id = 11;
	pe.me.instance = 0x0102;
	expect(omcid_present_add(&pe) == 0, "78 huawei: shown-only PPTP UNI 0x0102 presented");
	c[0] = 15; set_be16(c + 1, 1); c[3] = 15; c[4] = 0; set_be16(c + 5, 0);
	V.n = 0;
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 78, 0x0102, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "78 huawei: US/DS mode 15 on a shown-only PPTP UNI -> 0");
	expect(V.n == 0, "78 huawei: mode 15 / shown-only stores the attributes and drives nothing");
	set_be16(g, 0x8000);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_GET, 78, 0x0102, g, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[3] == 15, "78 huawei: the stored mode 15 reads back");
	c[4] = 0; set_be16(c + 5, 0);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 78, 0x0103, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x1800, "78 huawei: association type 0 without a PPTP UNI -> 3, 0x1800");
	c[4] = 3; set_be16(c + 5, 0x0799);
	V.n = 0;
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_CREATE, 78, 0x0104, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       V.n == 0, "78 huawei: association type 3 is stored with no association check and no driver call");
	(void)mib_me_create(&mib, 11, 0x0101, NULL);
	omci_map_explicit(&ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	c[0] = 15; set_be16(c + 1, 1); c[3] = 15; c[4] = 0; set_be16(c + 5, 0);
	V.n = 0;
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 78, 0x0101, c, 7, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       V.n == 0, "78 huawei: mode 15 on the engine PPTP UNI is stored without an ext-VLAN driver call");
	omcid_present_reset();
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_vlan78_huawei);

/* MIB-Reset tears the group's driver state down (stock mib_destroy -> every me_shutdown) */
static void t_vlan_mib_reset(void)
{
	static struct mib mib;
	struct omci_ctx ctx;
	static const u16 t1[] = { 0x0064 };
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	vfix(&ctx, &mib);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	(void)vt84(&ctx, &mib, OMCI_ACT_CREATE, 0x0201, t1, 1, 0x10, 0);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "reset: MIB reset");
	expect((evw(0, EV_OFF_W1) >> 31) == 0 && (evw(1, EV_OFF_W1) >> 31) == 0 &&
	       count_cmd(OMCID_IOC_GPE_TAGGING_FILTER_DELETE) == 1, "reset: ext-VLAN entries deleted, the filter deleted");
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	expect(ev171_create(&ctx, &mib, 0x0201, 0, 0x0201) == OMCI_MR_OK && ((evw(0, EV_OFF_W1) >> 16) & 0x3fff) == 0,
	       "reset: a re-created ME 171 gets ext-VLAN entry 0 again");
}
OMCID_UTEST(t_vlan_mib_reset);

/* the rule matcher on its own: one match, the two failure codes */
static void t_vlan_find_rule(void)
{
	u32 f[EVF_NUM] = { 15, 4096, 0, 8, 100, 0, 0, 0, 15, 0, 0, 15, 0, 0 };
	expect(omci_api_ext_vlan_find_rule(f) == 28, "find_rule: VID 100 pass = rule 28 (1.19)");
	f[EVF_T_REMOVE] = 2;
	expect(omci_api_ext_vlan_find_rule(f) == -1, "find_rule: no rule -> -1");
	f[EVF_T_REMOVE] = 3; f[EVF_O_PRIO] = 15; f[EVF_I_PRIO] = 15; f[EVF_I_VID] = 4096; f[EVF_ETYPE] = 1;
	expect(omci_api_ext_vlan_find_rule(f) == 3, "find_rule: untagged IPv4 drop = rule 3 (0.4)");
	f[EVF_T_O_PRIO] = 0; f[EVF_T_I_PRIO] = 0;
	expect(omci_api_ext_vlan_find_rule(f) == 3, "find_rule: a drop row's treatment fields are not compared (@0x43976c)");
	/*@ OMCID-FIX(ety slot): code 5 (EAPOL, G.988 3/2020) matches like 1-4 (stock2's matcher stops at 4); 6-15 match nothing */
	f[EVF_ETYPE] = 5;
	expect(omci_api_ext_vlan_find_rule(f) == 3, "ety slot: find_rule: untagged EAPOL (code 5) drop = rule 3 (0.4)");
	f[EVF_ETYPE] = 6;
	expect(omci_api_ext_vlan_find_rule(f) == -1, "ety slot: find_rule: a reserved code (6) matches no rule");
	{
		u32 g[EVF_NUM] = { 15, 4096, 0, 8, 100, 0, 5, 0, 15, 0, 0, 15, 0, 0 };
		expect(omci_api_ext_vlan_find_rule(g) == 28, "ety slot: find_rule: VID 100 pass with code 5 = rule 28 (1.19, pattern -42)");
	}
}
OMCID_UTEST(t_vlan_find_rule);

/*@ OMCID-FIX(ety slot) (TASKS #703): a rule's flag ETYn compares custom Ethertype word 0x300 + n (the 7.5.1 driver's own
 * labels, W1103), so code n's value goes in slot n whatever order the codes arrive in (stock2: the first empty slot) — the
 * other words as the driver holds them (word 0x300, the 0xFFFF upper halves tse5.bin seeds, the spares); code 5 = 0x888E;
 * a slot holding another value refuses the rule. The seed is tse5.bin's, with a non-zero word 0x300, slot-5 mask and spares
 * so a write of anything but slot n's low half shows. */
static void row_drop_ety(u8 *p, u32 code) { row(p, 0xf8000000u, 0xf8000000u | code, 0xc00f0000u, 0x000f0000u); }
static u32 us_ety_rules(u32 n)
{
	u32 c = 0;
	for (u32 i = 0; i < ev_num(0) && i < OMCID_EXT_VLAN_RULES; i++)
		c += (ev_r(0, i, 1) >> (20 + n)) & 1u;   /* rule word 1 bits 21-25 = ETY1-5 */
	return c;
}
static void t_vlan171_ety_slot(void)
{
	static struct mib mib;
	static const u32 seed[8] = { 0x81000003u, 0xffff0000u, 0xffff0000u, 0xffff0000u, 0xffff0000u, 0xfff00000u, 0xabcd5678u,
				     0x11112222u };
	struct omci_ctx ctx;
	u8 b[16];
	u32 sets;
	vfix(&ctx, &mib);
	memcpy(V.custom, seed, sizeof seed);
	mk_bport(&ctx, &mib, 0x0201, 1, 5, 0, 2);
	(void)ev171_create(&ctx, &mib, 0x0201, 0, 0x0201);
	row_drop_ety(b, 4);
	expect(ev171_set_row(&ctx, &mib, 0x0201, b) == OMCI_MR_OK, "ety slot: an IPv6 (code 4) drop row accepted");
	expect(V.custom[4] == 0xffff86ddu && V.custom[1] == 0xffff0000u,
	       "ety slot: the first Ethertype registered (code 4) lands in slot 4, not in the first empty slot (1)");
	row_drop_ety(b, 2);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	row_drop_ety(b, 5);
	expect(ev171_set_row(&ctx, &mib, 0x0201, b) == OMCI_MR_OK, "ety slot: an EAPOL (code 5) drop row accepted");
	row_drop_ety(b, 1);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	expect(V.custom[1] == 0xffff0800u && V.custom[2] == 0xffff8863u && V.custom[4] == 0xffff86ddu,
	       "ety slot: codes 1, 2 and 4 each in their own slot, registered out of order");
	expect(V.custom[3] == seed[3], "ety slot: slot 3 (no code-3 row) untouched");
	expect(V.custom[5] == 0xfff0888eu, "ety slot: code 5 = 0x888E (EAPOL) in slot 5, its mask kept");
	expect(V.custom[0] == seed[0] && V.custom[6] == seed[6] && V.custom[7] == seed[7],
	       "ety slot: word 0x300 (TPID / XTRUE / DEF RULE) and the spares as read back");
	expect(us_ety_rules(1) == 1 && us_ety_rules(2) == 1 && us_ety_rules(4) == 1 && us_ety_rules(5) == 1 && us_ety_rules(3) == 0,
	       "ety slot: one US rule per code, each with its own flag ETYn (ETY5 for EAPOL)");
	sets = count_cmd(OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET);
	row_pass(b, 100);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	expect(count_cmd(OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET) == sets,
	       "ety slot: every value already in its slot -> the re-program issues no CUSTOM_SET");
	V.custom[3] = 0xffff1234u;
	row_drop_ety(b, 3);
	(void)ev171_set_row(&ctx, &mib, 0x0201, b);
	expect(V.custom[3] == 0xffff1234u && us_ety_rules(3) == 0,
	       "ety slot: slot 3 holding another Ethertype -> the code-3 rule refused, the slot kept");
}
OMCID_UTEST(t_vlan171_ety_slot);
