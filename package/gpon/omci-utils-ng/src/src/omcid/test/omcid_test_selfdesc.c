/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_selfdesc.c — the self-description MEs (omcid_me_selfdesc.c): 287 OMCI (the transient instance 0, its two
 * tables, instance != 0) and 288 Managed entity / 289 Attribute (the on-demand instances, the getters, the table copies
 * 0x41b950 / 0x410e70, the 289 non-table Get that always fails on stock2). Expected values: omcid_me_selfdesc.c's stock2
 * citations and omcid_selfdesc_tbl.c (DATA). */
#include "omcid_test.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "base/base.h"
#include <string.h>

static void t_selfdesc_287(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct cap cap;
	static u8 rsp[OMCI_FRAME_MAX];
	u8 c[4], tbl[512];
	struct omci_msg r;
	u32 n, sz;
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	omci_tbl_copy_reset();
	(void)mib_init_ex(&ctx, &m);
	cap.n = cap.total = 0;
	expect(mib_me_find(&m, 287, 0) == NULL, "287: no MIB instance (stock2: served from a transient ME)");
	n = omcid_selfdesc_me_type_table(&m, tbl, sizeof tbl);
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &m, 1, OMCI_ACT_GET, 287, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x8000, "287/0 Get attr 1: answered OK (transient instance 0)");
	sz = (u32)r.content[3] << 24 | (u32)r.content[4] << 16 | (u32)r.content[5] << 8 | r.content[6];
	expect(sz == n && n >= 180 && n % 2 == 0, "287/0 Get attr 1: the table size = 2 x the classes (stock2: 200 incl. 157 twice)");
	set_be16(c, 0x8000);
	set_be16(c + 2, 0);
	expect(xfer(&ctx, &m, 2, OMCI_ACT_GET_NEXT, 287, 0, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       memcmp(r.content + 3, tbl, 29) == 0, "287/0 Get-next seq 0: the first 29 bytes of the ME type table");
	expect(get_be16(tbl) == omcid_vendor_class_order[0], "287: rows in stock2's class-table order (0x44f670)");
	set_be16(c, 0x4000);
	expect(xfer(&ctx, &m, 3, OMCI_ACT_GET, 287, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[6] == 22, "287/0 Get attr 2: 22 message types (stock2 0x41f9c4)");
	set_be16(c, 0x4000);
	set_be16(c + 2, 0);
	expect(xfer(&ctx, &m, 4, OMCI_ACT_GET_NEXT, 287, 0, c, 4, rsp, &r) == 0 && r.content[3] == 4 && r.content[4] == 6 &&
	       r.content[5] == 8 && r.content[6] == 9 && r.content[7] == 11 && r.content[24] == 28,
	       "287/0 Get-next attr 2: 4, 6, 8, 9, 11 .. 28");
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &m, 5, OMCI_ACT_GET, 287, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "287/1: unknown instance (OMCID-FIX selfdesc instance assert — stock2 aborts)");
	expect(xfer(&ctx, &m, 6, OMCI_ACT_SET, 287, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_NOT_SUPPORTED,
	       "287/0 Set: not supported (the record has Get / Get-next only)");
	expect(mib_me_find(&m, 287, 0) == NULL && cap.total == 0, "287: still no MIB instance, no driver call");
}

OMCID_UTEST(t_selfdesc_287);

/*@ ================================================================== ME 288 Managed entity / ME 289 Attribute (#375 §0 item 7) */
static u32 rsz(const struct omci_msg *r) { return (u32)r->content[3] << 24 | (u32)r->content[4] << 16 | (u32)r->content[5] << 8 | r->content[6]; }

static void sd_env(struct omci_ctx *ctx, struct mib *m, struct cap *cap)
{
	cap_ctx(ctx, m, cap);
	omcid_omcc_set(ctx, 160);
	omci_tbl_copy_reset();
	(void)mib_init_ex(ctx, m);
	cap->n = cap->total = 0;
}

/* a table attribute's whole copy through Get + Get-next (baseline, 29-byte slices) into out; returns its size */
static u32 sd_table(struct omci_ctx *ctx, struct mib *m, u16 cls, u16 inst, u16 mask, u8 *out, u32 cap)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 c[4];
	u32 sz, got = 0;
	set_be16(c, mask);
	if (xfer(ctx, m, 0x80, OMCI_ACT_GET, cls, inst, c, 2, rsp, &r) != 0 || r.content[0] != OMCI_MR_OK)
		return 0xffffffffu;
	sz = rsz(&r);
	for (u16 seq = 0; got < sz && got < cap; seq++) {
		u32 k = sz - got < 29 ? sz - got : 29;
		set_be16(c, mask);
		set_be16(c + 2, seq);
		if (xfer(ctx, m, 0x81, OMCI_ACT_GET_NEXT, cls, inst, c, 4, rsp, &r) != 0 || r.content[0] != OMCI_MR_OK)
			return 0xfffffffeu;
		memcpy(out + got, r.content + 3, k);
		got += k;
	}
	return sz;
}

static void t_selfdesc_288(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct cap cap;
	static u8 rsp[OMCI_FRAME_MAX];
	u8 c[4], t[512], mt[512];
	struct omci_msg r;
	u32 sz, n;
	sd_env(&ctx, &m, &cap);
	expect(mib_me_find(&m, 288, 65528) == NULL, "288: no MIB instance (transient, msg_handle 0x409708)");

	/* name (record name, NUL-padded), then access + actions + support */
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &m, 1, OMCI_ACT_GET, 288, 65528, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       memcmp(r.content + 3, "ONU Loop Detection\0\0\0\0\0\0\0", 25) == 0, "288/65528 name: 'ONU Loop Detection' (record +0x62c)");
	set_be16(c, 0x2000 | 0x0400 | 0x0100);
	expect(xfer(&ctx, &m, 2, OMCI_ACT_GET, 288, 65528, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[3] == 1 && get_be16(r.content + 4) == 0 && get_be16(r.content + 6) == 0x0350 && r.content[8] == 1,
	       "288/65528 access 1, actions 0x00000350 (Create/Delete/Set/Get: record +0x588), support 1");

	/* tables: attributes (6 rows: (i << 12) | 0xff8), alarms {0..3}, AVCs (none) */
	sz = sd_table(&ctx, &m, 288, 65528, 0x4000, t, sizeof t);
	expect(sz == 12 && get_be16(t) == 0x0ff8 && get_be16(t + 2) == 0x1ff8 && get_be16(t + 10) == 0x5ff8,
	       "288/65528 attributes table: 6 rows (i << 12) | (class & 0xfff) (@0x41ba10)");
	sz = sd_table(&ctx, &m, 288, 65528, 0x1000, t, sizeof t);
	expect(sz == 4 && t[0] == 0 && t[1] == 1 && t[2] == 2 && t[3] == 3, "288/65528 alarms table {0, 1, 2, 3} (record +0x64c)");
	sz = sd_table(&ctx, &m, 288, 11, 0x0800, t, sizeof t);
	expect(sz == 3 && t[0] == 2 && t[1] == 6 && t[2] == 12, "288/11 AVCs table: the AVC attributes 2, 6, 12 (prop bit 0x8)");
	sz = sd_table(&ctx, &m, 288, 11, 0x1000, t, sizeof t);
	expect(sz == 1 && t[0] == 0, "288/11 alarms table {0}");
	/*@ the one-attribute class: OMCID-FIX(selfdesc attr table one) */
	sz = sd_table(&ctx, &m, 288, 272, 0x4000, t, sizeof t);
	expect(sz == 2 && get_be16(t) == 272, "288/272 attributes table: its one attribute (stock2: empty — OMCID-FIX)");
	/*@ 287 / 288 / 289 themselves: no record lookup -> empty attribute table (@0x41b96a) */
	set_be16(c, 0x4000);
	expect(xfer(&ctx, &m, 3, OMCI_ACT_GET, 288, 289, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && rsz(&r) == 0,
	       "288/289 attributes table: empty (no record lookup for the self-description classes)");
	/* instances: 287 -> {0}; 288 -> the ME type table; ONU-G -> its instance 0 */
	sz = sd_table(&ctx, &m, 288, 287, 0x0200, t, sizeof t);
	expect(sz == 2 && get_be16(t) == 0, "288/287 instances table {0}");
	n = omcid_selfdesc_me_type_table(&m, mt, sizeof mt);
	sz = sd_table(&ctx, &m, 288, 288, 0x0200, t, sizeof t);
	expect(sz == n && memcmp(t, mt, n) == 0, "288/288 instances table = the ME type table (the class ids)");
	sz = sd_table(&ctx, &m, 288, 256, 0x0200, t, sizeof t);
	expect(sz == 2 && get_be16(t) == 0, "288/256 instances table: ONU-G 0");
	sz = sd_table(&ctx, &m, 288, 289, 0x0200, t, sizeof t);
	expect(sz != 0 && sz < 0xfffffffeu && sz % 2 == 0, "288/289 instances table: the attribute ids of the classes with an ME");

	/* an instance that is no class id -> unknown instance (OMCID-FIX selfdesc instance assert: stock2 aborts) */
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &m, 4, OMCI_ACT_GET, 288, 0x9999, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "288/0x9999: unknown instance");
	expect(cap.total == 0 && mib_me_find(&m, 288, 65528) == NULL, "288: no driver call, still no MIB instance");
}
OMCID_UTEST(t_selfdesc_288);

static void t_selfdesc_289(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct cap cap;
	static u8 rsp[OMCI_FRAME_MAX];
	u8 c[4], t[64];
	struct omci_msg r;
	u32 sz;
	sd_env(&ctx, &m, &cap);

	/* PPTP Ethernet UNI attr 4 (Ethernet loopback config, ENUM {0, 3}): instance (3 << 12) | 11 — the nibble is 0-based */
	sz = sd_table(&ctx, &m, 289, 0x300b, 0x0100, t, sizeof t);
	expect(sz == 4 && get_be16(t) == 0 && get_be16(t + 2) == 3, "289/0x300b code points {0, 3} (descriptor +52, @0x410f04)");
	/* a UINT attribute (attr 8 Max frame size): no code points -> ATTR_FAILED, the attribute in the execution mask */
	set_be16(c, 0x0100);
	expect(xfer(&ctx, &m, 1, OMCI_ACT_GET, 289, 0x700b, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 30) == 0x0100, "289/0x700b code points: not an ENUM -> result 9 (@0x410ec4)");
	/* every non-table Get fails (one of the limit / bit-field getters always does): result 9, mask 0, exec = requested */
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &m, 2, OMCI_ACT_GET, 289, 0x300b, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 1) == 0 && get_be16(r.content + 30) == 0x8000,
	       "289 Get name -> result 9, exec 0x8000 (lower/upper/bit-field getters: one -7 fails the whole read)");
	set_be16(c, 0x0080 | 0x1000);
	expect(xfer(&ctx, &m, 3, OMCI_ACT_GET, 289, 0x700b, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 30) == 0x1080, "289 Get format + support of a UINT -> result 9, both in exec");
	set_be16(c, 0xc000);
	expect(xfer(&ctx, &m, 4, OMCI_ACT_GET, 289, 0x300b, c, 2, rsp, &r) == 0 && get_be16(r.content + 30) == 0x8000,
	       "289 Get name + size: the size does not fit the 25-byte budget -> not read (@0x429b50), only the name in exec");
	/* instances: a class id >= 4096 cannot be described; an attribute the class lacks -> unknown instance */
	set_be16(c, 0x8000);
	expect(xfer(&ctx, &m, 5, OMCI_ACT_GET, 289, 0xf00b, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "289/0xf00b (ME 11 attr 16 — none): unknown instance (stock2 @0x4098e3)");
	expect(xfer(&ctx, &m, 6, OMCI_ACT_GET, 289, 0x0abc, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "289/0x0abc (no class 0xabc): unknown instance");
	expect(cap.total == 0, "289: no driver call");
}
OMCID_UTEST(t_selfdesc_289);
