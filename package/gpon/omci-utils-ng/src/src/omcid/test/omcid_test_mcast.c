/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_mcast.c — the multicast group (281 / 309 / 65531 / 310 / 311), its omci_api layer and the MCC.
 *
 * Every test builds its own ctx + MIB (mfix) and drives msg_handle with real OMCI frames, or the MCC with real exception
 * frames (an 8-byte exception header + Ethernet + IPv4/IPv6 + IGMP/MLD built byte by byte below). The driver is the shared
 * capture shim (its fake GPE table store) WRAPPED by mc_issue, which models the ioctls this group adds (ext-VLAN entries, the
 * FID allocator, the meter, the SCE constants, the GEM port GET/SET) and logs the multicast verbs with their whole struct.
 * The exception path's send is a recorder (the seam). Expected values were derived BY HAND from the decoded stock2 code (the
 * VA at each site in the sources), not by running the code under test.
 */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omcid_mcast.h"
#include "omcid_cli.h"     /* the dump's collector (t_mc_309_rows) */
#include "omng_mem.h"      /* OMNG_MEM_FLOOR_KB (t_mc_309_rows) */
#include "omcid_vlan.h"
#include "omcid_qos.h"
#include "omcid_equip.h"
#include "omcid_alarm.h"   /* the driver-event switch (event 3, the PLOAM state change) */
#include "omcid_persona.h" /* the class fact in force (t_request_310_preview) */
#include "omcid_library.h" /* the shipped library's devices (t_request_310_preview) */
#include "crc32/crc32.h"
#include "json/json.h"     /* whether a compiled table document defines 310.7 */ /*@ W1334 part T21 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

/*@ the groups the MCC holds on LAN port `port`, read through the core's own reader (omci_mcc_groups_each, the TV overview's):
 * W1200 removed omci_mcc_port_groups, a counter no product code called (the r680 review's Minor 11) */
struct mcc_pg { u8 port; u32 n; };
static void mcc_pg_one(const struct omci_mcc_group_info *g, void *user)
{
	struct mcc_pg *c = user;
	c->n += g->port == c->port;
}
static u32 mcc_port_groups(u8 port)
{
	struct mcc_pg c = { port, 0 };
	(void)omci_mcc_groups_each(mcc_pg_one, &c);
	return c.n;
}

/* ================================================================================== the fake driver additions */
struct mlog { u32 cmd; u32 size; u8 b[208]; };
static struct mfake {
	struct cap cap;
	u8 ev[OMCID_EXT_VLAN_ENTRIES][OMCID_EXT_VLAN_BUF];
	u32 sce[44];
	struct gpe_meter_cfg meter;
	struct mlog log[256];
	u32 n;
	u32 fail_cmd;
	u32 gem_dir;                  /* data_direction the fake GEM_PORT_GET answers */
	struct gpe_gem_port gem_set;  /* the last GEM_PORT_SET */
	u32 sent;                     /* frames the MCC re-injected */
	u8 last[2048];
	u32 last_len;
	u64 now;
} M;

static bool logged(u32 cmd)
{
	switch (cmd) {
	case OMCID_IOC_GPE_IPV4_MC_PORT_ADD: case OMCID_IOC_GPE_IPV4_MC_PORT_DELETE:
	case OMCID_IOC_GPE_IPV6_MC_PORT_ADD: case OMCID_IOC_GPE_IPV6_MC_PORT_DELETE:
	case OMCID_IOC_GPE_IPV4_MC_FILTER_ADD: case OMCID_IOC_GPE_IPV6_MC_FILTER_ADD:
	case OMCID_IOC_GPE_VLAN_FID_ADD: case OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET:
	case OMCID_IOC_GPE_METER_CREATE: case OMCID_IOC_GPE_METER_CFG_SET: case OMCID_IOC_GPE_METER_CFG_GET:
	case OMCID_IOC_GPE_METER_DELETE:
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET: case OMCID_IOC_GPE_SCE_CONSTANTS_SET:
	case OMCID_IOC_GPE_EXT_VLAN_GET: case OMCID_IOC_GPE_EXT_VLAN_SET:
	case OMCID_IOC_GPE_GEM_PORT_GET: case OMCID_IOC_GPE_GEM_PORT_SET:
		return true;
	default:
		return false;
	}
}

static int mc_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	if (M.fail_cmd && cmd == M.fail_cmd)
		return -5;
	if (!logged(cmd))
		return cap_issue(ctx, cmd, data, size);
	if (M.n < ARRAY_LEN(M.log)) {
		M.log[M.n].cmd = cmd;
		M.log[M.n].size = size;
		memcpy(M.log[M.n].b, data, size < 208 ? size : 208);
	}
	M.n++;
	switch (cmd) {
	case OMCID_IOC_GPE_EXT_VLAN_GET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES) {
			u32 idx = w[0];
			memcpy(data, M.ev[idx], 1042);
			w[0] = idx;
		}
		break;
	case OMCID_IOC_GPE_EXT_VLAN_SET:
		if (w[0] < OMCID_EXT_VLAN_ENTRIES)
			memcpy(M.ev[w[0]], data, 1042);
		break;
	case OMCID_IOC_GPE_VLAN_FID_ADD:
		w[0] = (w[0] & 0xffu) + 0x10u;        /* a recognisable FID: vid + 16 */
		break;
	case OMCID_IOC_GPE_METER_CREATE:
		w[0] = 9;
		break;
	case OMCID_IOC_GPE_METER_CFG_SET:
		memcpy(&M.meter, data, sizeof M.meter);
		break;
	case OMCID_IOC_GPE_METER_CFG_GET:
		memcpy(data, &M.meter, sizeof M.meter);
		break;
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET: memcpy(data, M.sce, 176); break;
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET: memcpy(M.sce, data, 176); break;
	case OMCID_IOC_GPE_GEM_PORT_GET: {
		struct gpe_gem_port *g = (struct gpe_gem_port *)data;
		for (u32 i = 0; i < M.cap.nbind; i++)
			if (M.cap.bind[i].gem_port_id == g->gem_port_id)
				g->gem_port_index = M.cap.bind[i].gpix;
		g->data_direction = M.gem_dir;
		break;
	}
	case OMCID_IOC_GPE_GEM_PORT_SET:
		memcpy(&M.gem_set, data, sizeof M.gem_set);
		break;
	default:
		break;
	}
	return 0;
}

static int mc_send(void *user, const u8 *f, u32 len)
{
	(void)user;
	M.sent++;
	M.last_len = len;
	memcpy(M.last, f, len < sizeof M.last ? len : sizeof M.last);
	return 0;
}
static u64 mc_now(void *user) { (void)user; return M.now; }

static u32 count_cmd(u32 cmd)
{
	u32 c = 0;
	for (u32 i = 0; i < M.n && i < ARRAY_LEN(M.log); i++)
		c += M.log[i].cmd == cmd;
	return c;
}
/* the k-th (0-based) logged request of cmd, NULL if none */
static const struct mlog *nth(u32 cmd, u32 k)
{
	for (u32 i = 0; i < M.n && i < ARRAY_LEN(M.log); i++)
		if (M.log[i].cmd == cmd && k-- == 0)
			return &M.log[i];
	return NULL;
}
static u32 lw(const struct mlog *l, u32 off) { u32 v; memcpy(&v, l->b + off, 4); return v; }
static u32 evw(u32 idx, u32 off) { u32 v; memcpy(&v, M.ev[idx] + off, 4); return v; }
static u32 ev_num(u32 idx) { u16 v; memcpy(&v, M.ev[idx] + EV_OFF_NUM_VALID, 2); return v; }

static void mfix(struct omci_ctx *ctx, struct mib *mib)
{
	struct omci_mcc_io io = { NULL, mc_send, mc_now };
	memset(&M, 0, sizeof M);
	M.now = 1000;
	M.gem_dir = 3;
	mib_init(mib);              /* the group resets (ctx NULL) empty every multicast state */
	cap_ctx(ctx, mib, &M.cap);
	M.cap.fake = true;
	ctx->dev_issue = mc_issue;
	omci_tbl_clock_set(NULL);
	omcid_omcc_version_set(0xA0);
	(void)omci_mcc_init(ctx, &io);
}

/* ------------------------------------------------------------------------------------------- OMCI frames == */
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

static u8 rsp_buf[OMCI_FRAME_MAX];
/* a baseline request -> its result byte (255 = no answer) */
static u8 act(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen)
{
	struct omci_msg r;
	if (xfer(ctx, mib, 0x100, action, cls, inst, c, clen, rsp_buf, &r) != 0)
		return 255;
	return r.content[0];
}
static u8 act_ext(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen,
		  struct omci_msg *r)
{
	if (xfer_ext(ctx, mib, 0x200, action, cls, inst, c, clen, rsp_buf, r) != 0)
		return 255;
	return r->content[0];
}
/* a baseline Get of one table attribute -> its size (0xffffffff = failed) */
static u32 tbl_size(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u8 attr)
{
	u8 c[2];
	struct omci_msg r;
	set_be16(c, omci_attr_bit(attr));
	if (xfer(ctx, mib, 0x300, OMCI_ACT_GET, cls, inst, c, 2, rsp_buf, &r) != 0 || r.content[0] != 0)
		return 0xffffffffu;
	return (u32)r.content[3] << 24 | (u32)r.content[4] << 16 | (u32)r.content[5] << 8 | r.content[6];
}
/* extended Get-Next chunk 0 of a table attribute into out (n bytes); the response's result */
static u8 tbl_rows(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u8 attr, u8 *out, u32 n)
{
	u8 c[4];
	struct omci_msg r;
	set_be16(c, omci_attr_bit(attr));
	set_be16(c + 2, 0);
	if (act_ext(ctx, mib, OMCI_ACT_GET_NEXT, cls, inst, c, 4, &r) != 0)
		return 1;
	if (r.content_len < 3 + n)
		return 1;
	memcpy(out, r.content + 3, n);
	return 0;
}

/* ------------------------------------------------------------------------------------- MIB scaffolding == */
/* a bridge port ME 47 the MIB knows: bridge id ptr, TP type, TP ptr (the record group 2's Create leaves) */
static void mk_bp47(struct mib *mib, u16 inst, u16 bridge, u8 tp, u16 ptr)
{
	struct me *m = mib_me_create(mib, 47, inst, NULL);
	if (!m)
		return;
	set_be16(m->data, bridge);
	m->data[3] = tp;
	set_be16(m->data + 4, ptr);
}

/* 309 Create content: attrs 1-6, 10-13, 16 in number order (1+1+1+2+1+4 + 1+4+4+4 + 3 = 26 B) */
static void mop_content(u8 *c, u8 ver, u16 us_tci, u8 us_ctrl, u32 rate, u8 ds_ctrl, u16 ds_tci)
{
	memset(c, 0, 26);
	c[0] = ver; c[1] = 0; c[2] = 0;
	set_be16(c + 3, us_tci); c[5] = us_ctrl; set_be32(c + 6, rate);
	c[10] = 2;                    /* robustness */
	set_be32(c + 11, 0x0a000001u);   /* querier */
	set_be32(c + 15, 125);           /* query interval, s */
	set_be32(c + 19, 100);           /* query max response time, 0.1 s */
	c[23] = ds_ctrl; set_be16(c + 24, ds_tci);
}

/* a DACL / SACL row of 309 (24 B): control (op | key), GEM port, ANI VID, source, dest start, dest end, imputed BW */
static void acl_row(u8 *r, u8 op, u16 key, u16 vid, u32 src, u32 ds, u32 de, u32 ibw)
{
	memset(r, 0, 24);
	r[0] = (u8)(op | ((key >> 8) & 0x3f)); r[1] = (u8)key;
	set_be16(r + 2, 0x0101); set_be16(r + 4, vid);
	set_be32(r + 6, src); set_be32(r + 10, ds); set_be32(r + 14, de); set_be32(r + 18, ibw);
}

static u8 set_row(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u8 attr, const u8 *row, u32 rlen)
{
	u8 c[64];
	struct omci_msg r;
	set_be16(c, omci_attr_bit(attr));
	memcpy(c + 2, row, rlen);
	return act_ext(ctx, mib, OMCI_ACT_SET, cls, inst, c, 2 + rlen, &r);
}

/* the ANI exception meter omci_api_start creates, then ME 309 `inst` (IGMP version ver) */
static u8 mk_mop(struct omci_ctx *ctx, struct mib *mib, u16 inst, u8 ver, u8 us_ctrl, u32 rate, u8 ds_ctrl, u16 ds_tci)
{
	u8 c[32];
	mop_content(c, ver, 0x0064, us_ctrl, rate, ds_ctrl, ds_tci);
	return act(ctx, mib, OMCI_ACT_CREATE, 309, inst, c, 26);
}

/* 310 Create content: attrs 1-5 (1 + 2 + 2 + 4 + 1 = 10 B) */
static u8 mk_msc(struct omci_ctx *ctx, struct mib *mib, u16 inst, u16 mop, u16 maxgrp, u32 maxbw, u8 enf)
{
	u8 c[10];
	c[0] = 0; set_be16(c + 1, mop); set_be16(c + 3, maxgrp); set_be32(c + 5, maxbw); c[9] = enf;
	return act(ctx, mib, OMCI_ACT_CREATE, 310, inst, c, 10);
}

/* ------------------------------------------------------------------------------------ exception frames == */
static u16 csum(const u8 *p, u32 n)
{
	u32 s = 0;
	for (u32 i = 0; i + 1 < n; i += 2)
		s += (u32)p[i] << 8 | p[i + 1];
	while (s >> 16)
		s = (s & 0xffffu) + (s >> 16);
	return (u16)~s;
}

/* 8-B exception header (index 23, 8-byte form), Ethernet with `tag` (0 = untagged), IPv4 (IHL 6 with a router alert) and
 * the IGMP message `ig` (n bytes). up = from the LAN (header byte 3 bits 7..6 clear); the client VID valid bit + VID. */
static u32 mk_igmp(u8 *f, u8 port, bool up, u16 cvid, u16 tag, u32 src, u32 dst, const u8 *ig, u32 n)
{
	u8 *e, *ip;
	u32 l2 = tag ? 18u : 14u;
	memset(f, 0, 2048);
	f[1] = (u8)(port << 6);
	f[3] = (u8)((up ? 0x00 : 0x80) | 0x20 | 23);
	if (cvid) {
		f[4] = (u8)(0x80 | ((cvid >> 8) & 15));
		f[5] = (u8)cvid;
	}
	f[7] = (u8)(l2 - 2);
	e = f + 8;
	e[0] = 0x01; e[1] = 0x00; e[2] = 0x5e;
	e[6] = 0x02; e[11] = 0x01;
	if (tag) {
		set_be16(e + 12, 0x8100);
		set_be16(e + 14, tag);
	}
	set_be16(e + l2 - 2, 0x0800);
	ip = e + l2;
	ip[0] = 0x46; ip[8] = 1; ip[9] = 2;
	set_be16(ip + 2, (u16)(24 + n));
	set_be32(ip + 12, src);
	set_be32(ip + 16, dst);
	ip[20] = 0x94; ip[21] = 0x04;
	set_be16(ip + 10, csum(ip, 24));
	memcpy(ip + 24, ig, n);
	return 8 + l2 + 24 + n;
}

/* the same frame for another group's test (omcid_test.h) */ /*@ W1150 */
u32 omcid_test_igmp_frame(u8 *f, u8 port, bool up, u16 cvid, u16 tag, u32 src, u32 dst, const u8 *ig, u32 n)
{
	return mk_igmp(f, port, up, cvid, tag, src, dst, ig, n);
}

static u32 igmp2(u8 *f, u8 type, u8 port, u32 src, u32 grp, u32 dst)
{
	u8 ig[8] = { type, 100, 0, 0, 0, 0, 0, 0 };
	set_be32(ig + 4, grp);
	return mk_igmp(f, port, type != 0x11, 0, 0, src, dst, ig, 8);
}

#define IP4(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

/* a bench: bridge 0x0001 (index 2) with UNI bridge ports for LAN 0 and 1 (ME 47 0x0101 / 0x0102) */
static void bench(struct omci_ctx *ctx, struct mib *mib)
{
	mk_bp47(mib, 0x0101, 0x0001, 1, 0x0101);
	mk_bp47(mib, 0x0102, 0x0001, 1, 0x0102);
	(void)omci_map_explicit(ctx, OMCI_MAP_MACBRIDGE, 0x0001, 2);
}

/* =============================================================================================== tests == */
static void t_mc_api_281(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u32 ctp = 0;
	mfix(&ctx, &mib);
	expect(omci_api_multicast_gem_interworking_tp_update(&ctx, 0x0501, 0x0201) == 0, "281 api: update maps the IWTP");
	expect(omci_mcast_map22_get(0x0501, &ctp) == 0 && ctp == 0x0201, "281 api: map 22 holds the CTP");
	expect(omci_api_multicast_gem_interworking_tp_update(&ctx, 0x0501, 0x0201) == 0, "281 api: same CTP again -> 0");
	expect(omci_api_multicast_gem_interworking_tp_update(&ctx, 0x0501, 0x0202) == 0 &&
	       omci_mcast_map22_get(0x0501, &ctp) == 0 && ctp == 0x0202, "281 api: a new CTP re-pins (OMCID-FIX mc iwtp ctp remap)");
	expect(omci_api_multicast_gem_interworking_tp_update(&ctx, 0x0502, 0x0202) != 0, "281 api: a CTP already taken -> error");
	M.n = 0;
	M.cap.n = 0;
	expect(omci_api_multicast_gem_interworking_tp_mc_addr_add(&ctx, 0x0501, 1, 0, 1, 2) == 0 && M.n == 0 && M.cap.n == 0,
	       "281 api: the address-table add issues nothing (a 7.5.1 debug print)");
	expect(omci_api_multicast_gem_interworking_tp_destroy(&ctx, 0x0501) == 0 && omci_mcast_map22_get(0x0501, &ctp) != 0,
	       "281 api: destroy unmaps");
	expect(omci_api_multicast_gem_interworking_tp_destroy(&ctx, 0x0501) == 0, "281 api: destroy of an unmapped id -> 0");
}
OMCID_UTEST(t_mc_api_281);

static void t_mc_meter(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	const struct mlog *l;
	mfix(&ctx, &mib);
	expect(omci_api_ani_exception_meter_rate_update(&ctx, 50) == -3, "meter: rate update before the create -> -3");
	expect(omci_api_ani_exception_meter_create(&ctx) == 0, "meter: create");
	l = nth(OMCID_IOC_GPE_METER_CFG_SET, 0);
	expect(l && lw(l, 0) == 9 && lw(l, 4) == 320000 && lw(l, 8) == 320000 && lw(l, 12) == 240000 && lw(l, 16) == 240000 &&
	       lw(l, 20) == 0 && lw(l, 24) == 2, "meter: CFG_SET {9, 320000, 320000, 240000, 240000, 0, mode 2}");
	expect(M.sce[15] == 9 && M.sce[16] == 1, "meter: SCE ani_exception_meter_id 9, enable 1");
	expect(omci_api_ani_exception_meter_create(&ctx) == -3, "meter: a second create -> -3 (exists)");
	M.n = 0;
	expect(omci_api_ani_exception_meter_rate_update(&ctx, 40) == 0 && count_cmd(OMCID_IOC_GPE_METER_CFG_SET) == 0,
	       "meter: a rate not above 40 changes nothing");
	expect(omci_api_ani_exception_meter_rate_update(&ctx, 50) == 0 && M.meter.cir == 400000 && M.meter.pir == 400000 &&
	       M.meter.cbs == 240000 && M.meter.mode == 2, "meter: rate 50 -> cir/pir 400000, the rest kept");
	expect(omci_api_ani_exception_meter_rate_update(&ctx, 45) == 0 && M.meter.cir == 400000, "meter: only grows");
	expect(omci_api_ani_exception_meter_rate_update(&ctx, 500) == 0 && M.meter.cir == 880000, "meter: 500 clamps to 110 pps");
	expect(omci_api_ani_exception_meter_reset(&ctx) == 0 && M.meter.cir == 320000 && M.meter.pir == 320000,
	       "meter: MIB reset restores 320000");
	expect(omci_api_ani_exception_meter_rate_update(&ctx, 41) == 0 && M.meter.cir == 328000, "meter: after reset 41 > 40 applies");
}
OMCID_UTEST(t_mc_meter);

/*@ OMCID-FIX(exception meter create cleanup) — an outside review, 2026-11-29: each step after FIO_GPE_METER_CREATE that fails (the
 * CFG_SET, the constants' GET or SET) deletes the meter the create made, so the next start's adopt — which finds
 * ani_exception_enable clear — makes one meter, not one more beside a lost one. Mutant: the delete removed (stock2's shape) */
static void t_mc_meter_fail(void)
{
	static const u32 step[3] = { OMCID_IOC_GPE_METER_CFG_SET, OMCID_IOC_GPE_SCE_CONSTANTS_GET, OMCID_IOC_GPE_SCE_CONSTANTS_SET };
	for (u32 k = 0; k < 3; k++) {
		struct mib mib;
		struct omci_ctx ctx;
		const struct mlog *l;
		mfix(&ctx, &mib);
		M.fail_cmd = step[k];
		expect(omci_api_ani_exception_meter_create(&ctx) != 0 && !omci_api_ani_exception_meter_avail(NULL),
		       "meter fail: a failed step -> its error, nothing recorded");
		l = nth(OMCID_IOC_GPE_METER_DELETE, 0);
		expect(count_cmd(OMCID_IOC_GPE_METER_CREATE) == 1 && count_cmd(OMCID_IOC_GPE_METER_DELETE) == 1 && l && lw(l, 0) == 9,
		       "meter fail: the meter the create made is deleted");
		M.fail_cmd = 0;
		expect(omci_api_ani_exception_meter_adopt(&ctx) == 0 && omci_api_ani_exception_meter_avail(NULL) &&
		       count_cmd(OMCID_IOC_GPE_METER_CREATE) == 2 && count_cmd(OMCID_IOC_GPE_METER_DELETE) == 1 && M.sce[16] == 1,
		       "meter fail: the next start's adopt makes ONE meter, the lost one already gone");
	}
	/* (a create whose every step answers keeps its meter: no delete) */
	{
		struct mib mib;
		struct omci_ctx ctx;
		mfix(&ctx, &mib);
		expect(omci_api_ani_exception_meter_create(&ctx) == 0 && count_cmd(OMCID_IOC_GPE_METER_DELETE) == 0,
		       "meter fail: a create that succeeds deletes nothing");
	}
}
OMCID_UTEST(t_mc_meter_fail);

static void t_mc_ext_vlan(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u32 us = 99, ds = 99;
	mfix(&ctx, &mib);
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0101, 1, 1, 0x0064, 2, 0x2065) == 0, "MC ext-VLAN: set");
	expect(omci_api_ext_vlan_idx_get(&ctx, 0x01350101u, 0, &us) == 0 && omci_api_ext_vlan_idx_get(&ctx, 0x01350101u, 1, &ds) == 0 &&
	       us != ds, "MC ext-VLAN: one US and one DS entry for key 309<<16|me");
	/*@ rules: byte 3 = 1 / 2 / 4, byte 4 = 0xa0 (@0x43df0a-0x43df28) */
	expect(evw(us, EV_OFF_RULE(0)) == 1 && evw(us, EV_OFF_RULE(0) + 4) == 0xa0000000u && evw(us, EV_OFF_RULE(1)) == 2 &&
	       evw(us, EV_OFF_RULE(2)) == 4 && ev_num(us) == 3, "MC ext-VLAN: US rules + 3 valid");
	/*@ US control 1 template (@0x48e18c): ff00ffff06000101 / ...06000001 / ...06000000 with TCI 0x0064 (PCP 0, VID 100):
	 * byte1 = 6 << 1, byte2 = 100 >> 4, byte3 = (100 & 15) << 4 | 0, byte4 = flags | 0x80, byte7 = 0x0f */
	expect(evw(us, EV_OFF_TREAT(0)) == 0x000c0640u && evw(us, EV_OFF_TREAT(0) + 4) == 0x8600000fu &&
	       evw(us, EV_OFF_TREAT(1) + 4) == 0x8400000fu && evw(us, EV_OFF_TREAT(2) + 4) == 0x8000000fu,
	       "MC ext-VLAN: US treatments from the template + TCI");
	/*@ DS control 2 (@0x48e0fc) with TCI 0x2065: PCP 1, VID 101 -> byte3 0x51 */
	expect(evw(ds, EV_OFF_TREAT(0)) == 0x000c0651u && evw(ds, EV_OFF_TREAT(2) + 4) == 0x8000000fu,
	       "MC ext-VLAN: DS treatments");
	expect(evw(us, EV_OFF_OUT_TPID) == 0x81008100u && evw(ds, EV_OFF_OUT_TPID) == 0x81008100u, "MC ext-VLAN: TPIDs 0x8100");
	expect(rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 1 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == ds &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 3, 31, 1) == 1 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 6, 0x7f) == us,
	       "MC ext-VLAN: LAN port 1 egress (DS) / ingress (US) enable + index");
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0101, 1, 0, 0, 8, 0) == OMCI_API_ERROR, "MC ext-VLAN: DS control 8 -> -1");
	/*@ TASKS #740 (OMCID-FIX(tv choice)): US control 4 is ours — the outer tag stripped: the DS control 1 template (@0x48e0e4,
	 * 0f00000000000101 / ...0101 / ...0100: priority 15 = no tag added) in the US set, the same treatments the DS set gets for
	 * control 1; 5 and up stay refused as stock2 refuses 4 */
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0101, 1, 0, 0, 1, 0) == 0 &&
	       omci_api_mcast_ext_vlan_set(&ctx, 0x0101, 1, OMCID_MC_US_STRIP, 0, 0, 0) == 0 && ev_num(us) == 3 &&
	       evw(us, EV_OFF_TREAT(0)) == 0x0000000fu && evw(us, EV_OFF_TREAT(0) + 4) == 0x8600000fu &&
	       evw(us, EV_OFF_TREAT(1) + 4) == 0x8600000fu && evw(us, EV_OFF_TREAT(2) + 4) == 0x8200000fu &&
	       evw(us, EV_OFF_TREAT(2)) == evw(ds, EV_OFF_TREAT(2)) && evw(us, EV_OFF_TREAT(1) + 4) == evw(ds, EV_OFF_TREAT(1) + 4),
	       "MC ext-VLAN: US control 4 (ours) = the strip template, as the DS set's control 1");
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0101, 1, 5, 0, 0, 0) == OMCI_API_ERROR, "MC ext-VLAN: US control 5 -> -1");
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0101, 1, 0, 0, 1, 0) == 0 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 3, 31, 1) == 0,
	       "MC ext-VLAN: US control 0 -> ingress written disabled");
	expect(omci_api_mcast_ext_vlan_clear(&ctx, 0x0101, 1) == 0 && !(evw(us, EV_OFF_W1) >> 31) && !(evw(ds, EV_OFF_W1) >> 31) &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0, "MC ext-VLAN: clear deletes both entries + the LAN fields");
	expect(omci_api_ext_vlan_idx_release(&ctx, 0x01350101u, 0, &us) == OMCI_API_NOT_FOUND, "MC ext-VLAN: the maps are empty again");
}
OMCID_UTEST(t_mc_ext_vlan);

static void t_mc_281_me(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct me *ctp;
	struct omci_msg r;
	u8 c[32], row[24], got[24];
	u32 m22 = 0;
	mfix(&ctx, &mib);
	memset(c, 0, sizeof c);
	set_be16(c, 0x0201); c[2] = 0;      /* CTP 0x0201 (absent), option 0 */
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 281, 0x0501, c, 11) == OMCI_MR_PARAM_ERR && get_be16(rsp_buf + 9) == 0x8000,
	       "281: a missing GEM CTP fails attribute 1 (validate @0x41c2fc)");
	ctp = mib_me_create(&mib, 268, 0x0201, NULL);
	set_be16(ctp->data, 0x0fa0);        /* GEM port id 4000 */
	c[2] = 2;
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 281, 0x0501, c, 11) == OMCI_MR_PARAM_ERR, "281: interworking option 2 refused");
	c[2] = 0;
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 281, 0x0501, c, 11) == OMCI_MR_OK, "281: create");
	expect(omci_mcast_map22_get(0x0501, &m22) == 0 && m22 == 0x0201, "281: create maps the IWTP (update mask 0)");
	/* an IPv4 address row: GEM 4000, secondary 0, 239.1.1.0 - 239.1.1.255 */
	set_be16(c, 0x0080); set_be16(c + 2, 0x0fa0); set_be16(c + 4, 0); set_be32(c + 6, IP4(239, 1, 1, 0)); set_be32(c + 10, IP4(239, 1, 1, 255));
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_OK && omci_mcast_mgi(0x0501)->n4 == 1, "281: IPv4 row added");
	set_be16(c + 4, 1);
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_OK && omci_mcast_mgi(0x0501)->n4 == 2,
	       "281: a second secondary index appends");
	expect(tbl_size(&ctx, &mib, 281, 0x0501, 9) == 24, "281: Get attr 9 -> 2 x 12");
	expect(tbl_rows(&ctx, &mib, 281, 0x0501, 9, got, 12) == 0 && get_be16(got) == 0x0fa0 && get_be32(got + 4) == IP4(239, 1, 1, 0),
	       "281: Get-Next returns the row as received");
	set_be32(c + 6, 0); set_be32(c + 10, 0);
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_OK && omci_mcast_mgi(0x0501)->n4 == 1,
	       "281: start = stop = 0 deletes that (GEM, index)");
	/*@ framework merge 2026-10-14: a TABLE attribute always counts as changed (stock2 is_data_updated @0x40af90: prop & 0x40
	 * -> the bit set without a compare), so the re-sent delete reaches mgi_update, finds nothing (-14) and the Set
	 * answers 3 — it is not skipped */
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_PARAM_ERR && omci_mcast_mgi(0x0501)->n4 == 1,
	       "281: an identical delete re-sent reaches the update (table attrs always 'changed') and fails: result 3");
	set_be16(c + 4, 7);
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_PARAM_ERR, "281: deleting a missing row -> -14 -> PARAM_ERR");
	/* IPv6 rows ride the extended Set-table */
	memset(row, 0, 24);
	set_be16(row, 0x0fa0); set_be32(row + 4, 1); set_be32(row + 8, 9); row[12] = 0xff; row[13] = 0x3e;
	set_be16(c, 0x0040); memcpy(c + 2, row, 24);
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET_TABLE, 281, 0x0501, c, 26, &r) == OMCI_MR_OK && omci_mcast_mgi(0x0501)->n6 == 1,
	       "281: IPv6 row via Set-table");
	memset(row + 4, 0, 20);
	memcpy(c + 2, row, 24);
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET_TABLE, 281, 0x0501, c, 26, &r) == OMCI_MR_OK && omci_mcast_mgi(0x0501)->n6 == 0,
	       "281: an all-zero IPv6 range deletes");
	/* attribute 6: GEM port 4000 -> gpix 12, DS + US rows valid -> enabled (0) */
	M.cap.bind[0].gem_port_id = 0x0fa0; M.cap.bind[0].gpix = 12; M.cap.nbind = 1;
	fake_row(&M.cap, OMCID_GPE_TBL_DS_GEM_PORT, 12, true)->data[3] = 1u << 31;
	fake_row(&M.cap, OMCID_GPE_TBL_US_GEM_PORT, 12, true)->data[1] = 0;
	set_be16(c, omci_attr_bit(6));
	expect(act(&ctx, &mib, OMCI_ACT_GET, 281, 0x0501, c, 2) == OMCI_MR_OK && rsp_buf[8 + 3] == 1, "281: US row invalid -> disabled (1)");
	fake_row(&M.cap, OMCID_GPE_TBL_US_GEM_PORT, 12, true)->data[1] = 1u << 31;
	expect(act(&ctx, &mib, OMCI_ACT_GET, 281, 0x0501, c, 2) == OMCI_MR_OK && rsp_buf[8 + 3] == 0, "281: both rows valid -> enabled (0)");
	M.gem_dir = 2;
	fake_row(&M.cap, OMCID_GPE_TBL_US_GEM_PORT, 12, true)->data[1] = 0;
	expect(act(&ctx, &mib, OMCI_ACT_GET, 281, 0x0501, c, 2) == OMCI_MR_OK && rsp_buf[8 + 3] == 0, "281: a DS-only port ignores the US row");
	(void)mib_me_delete(&mib, 268, 0x0201);
	expect(act(&ctx, &mib, OMCI_ACT_GET, 281, 0x0501, c, 2) == OMCI_MR_ATTR_FAILED, "281: no CTP -> the hook fails (result 9)");
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 281, 0x0501, NULL, 0) == OMCI_MR_OK && omci_mcast_map22_get(0x0501, &m22) != 0 &&
	       !omci_mcast_mgi(0x0501), "281: delete destroys");
}
OMCID_UTEST(t_mc_281_me);

static void t_mc_309_acl(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 row[24], got[48];
	mfix(&ctx, &mib);
	expect(mk_mop(&ctx, &mib, 0x0001, 2, 0, 0, 0, 0) == OMCI_MR_PROC_ERR && !mib_me_find(&mib, 309, 1),
	       "309: create without the ANI exception meter fails (rate update -3 -> -13)");
	(void)omci_api_ani_exception_meter_create(&ctx);
	expect(mk_mop(&ctx, &mib, 0x0001, 4, 0, 0, 0, 0) == OMCI_MR_PARAM_ERR, "309: IGMP version 4 refused");
	M.sce[4] = 7;
	expect(mk_mop(&ctx, &mib, 0x0001, 2, 0, 0, 0, 0) == OMCI_MR_OK, "309: create");
	expect(M.sce[4] == 1, "309: create, no DACL row (a non-ALCL OLT) -> VLAN-unaware MCC (SCE vlan_unaware_l3_mc 1; "
	       "OMCID-FIX(mcc unaware without dacl) — stock2 0)");
	expect(omci_mcast_mop(1)->timer, "309: create (attrs 4/5/16) arms the refresh timer");
	acl_row(row, 0x40, 1, 0, 0, IP4(239, 1, 1, 0), IP4(239, 1, 1, 255), 5000);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 1 && omci_mcast_mop(1)->rows_d == 1,
	       "309: DACL row 1 added");
	expect(M.sce[4] == 0, "309: the first DACL row -> VLAN-aware MCC (SCE 0)");
	acl_row(row, 0x40, 2, 10, 0, IP4(239, 2, 0, 0), IP4(239, 2, 0, 9), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 2, "309: DACL row 2 added");
	acl_row(row, 0x40, 2, 11, 0, IP4(239, 2, 0, 0), IP4(239, 2, 0, 9), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 2 &&
	       get_be16(omci_mcast_mop(1)->d[1].part[0] + 4) == 11, "309: the same key replaces");
	expect(tbl_size(&ctx, &mib, 309, 1, 7) == 48, "309: Get DACL -> rows x 24");
	expect(tbl_rows(&ctx, &mib, 309, 1, 7, got, 48) == 0 && got[0] == 0x00 && got[1] == 1 && get_be32(got + 18) == 5000 &&
	       got[22] == 0 && got[23] == 0 && get_be16(got + 24 + 4) == 11, "309: Get-Next rows (control bits cleared, 22..23 zero)");
	acl_row(row, 0x40, 3, 0, 0, IP4(239, 3, 0, 9), IP4(239, 3, 0, 1), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_PARAM_ERR && omci_mcast_mop(1)->nd == 2,
	       "309: start > stop -> \"DACL range invalid\"");
	acl_row(row, 0x80, 9, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_PARAM_ERR, "309: delete of a missing key -> PARAM_ERR");
	acl_row(row, 0x80, 1, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 1 &&
	       omci_mcast_mop(1)->d[0].part[0][1] == 2, "309: delete by key");
	acl_row(row, 0x00, 4, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_PARAM_ERR, "309: op 0 -> PARAM_ERR");
	acl_row(row, 0x40, 5, 0, 0, IP4(232, 0, 0, 1), IP4(232, 0, 0, 1), 0);
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->ns == 1, "309: SACL row");
	acl_row(row, 0xc0, 0, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 0 && omci_mcast_mop(1)->rows_d == 0 &&
	       omci_mcast_mop(1)->ns == 1, "309: clear empties the DACL only");
	expect(M.sce[4] == 1, "309: the DACL emptied (a SACL row left) -> VLAN-unaware again");
	/* OMCC 0x300: the row part (byte 0 bits 5..3) — three parts of key 6 make one node */
	omcid_omcc_version_set(0xA1);
	acl_row(row, 0x40, 6, 0, 0, IP4(0, 0, 0, 1), IP4(0, 0, 0, 2), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK, "309 ext: part 0");
	acl_row(row, 0x40, 6 | 0x0800, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK, "309 ext: part 1");
	acl_row(row, 0x40, 6 | 0x1000, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 1 && omci_mcast_mop(1)->rows_d == 3,
	       "309 ext: part 2 -> one node, three rows");
	acl_row(row, 0x40, 6 | 0x1800, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_PARAM_ERR, "309 ext: part 3 -> \"row ID unhandled\"");
	expect(tbl_size(&ctx, &mib, 309, 1, 7) == 72, "309 ext: Get -> 3 rows");
	acl_row(row, 0x80, 6, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(1)->nd == 0 && omci_mcast_mop(1)->rows_d == 0,
	       "309 ext: delete by the 10-bit key drops the node");
	omcid_omcc_version_set(0xA0);
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 309, 1, NULL, 0) == OMCI_MR_OK && !omci_mcast_mop(1) && M.sce[4] == 1,
	       "309: deleting the last profile -> VLAN-unaware MCC again");
}
OMCID_UTEST(t_mc_309_acl);

static void t_mc_65531(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 c[64], row[30];
	struct omci_msg r;
	const struct omci_emop_inst *in;
	mfix(&ctx, &mib);
	(void)omci_api_ani_exception_meter_create(&ctx);
	mop_content(c, 2, 0, 0, 0, 0, 0);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 65531, 7, c, 14) == OMCI_MR_OK, "65531: create (attrs 1-6, 10, 12, 13, 16)");
	/* a row: control (op 0x40, part 1 = bits 5..4, key 3), the rest marker bytes */
	memset(row, 0, 30);
	row[0] = 0x40 | 0x10; row[1] = 3; row[29] = 0x5a;
	expect(set_row(&ctx, &mib, 65531, 7, 7, row, 30) == OMCI_MR_OK, "65531: DACL row");
	in = omci_mcast_emop(7);
	expect(in->nd == 1 && in->d[0].part[0][0] == 0x00 && in->d[0].part[0][1] == 3 && in->d[0].part[2][0] == 0x20 &&
	       in->d[0].part[3][0] == 0x30 && in->d[0].part[1][0] == 0x10 && in->d[0].part[1][29] == 0x5a,
	       "65531: a new node presets the four part ids + key and stores the row in part 1");
	row[29] = 0x6b;
	expect(set_row(&ctx, &mib, 65531, 7, 7, row, 30) == OMCI_MR_OK && in->nd == 1 && in->d[0].part[1][29] == 0x6b,
	       "65531: the same part + key overwrites");
	expect(tbl_size(&ctx, &mib, 65531, 7, 7) == 120, "65531: Get DACL -> nodes x 120");
	row[0] = 0x80 | 0x10; row[1] = 4;
	expect(set_row(&ctx, &mib, 65531, 7, 7, row, 30) == OMCI_MR_PARAM_ERR, "65531: delete of a missing key");
	row[1] = 3;
	expect(set_row(&ctx, &mib, 65531, 7, 7, row, 30) == OMCI_MR_OK && in->nd == 0, "65531: delete");
	/*@ the DACL / SACL `else if` (@0x41e584): a Set naming both applies the DACL row only */
	set_be16(c, 0x0300);
	memset(c + 2, 0, 60);
	c[2] = 0x40; c[3] = 1; c[32] = 0x40; c[33] = 2;
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 65531, 7, c, 62, &r) == OMCI_MR_OK && in->nd == 1 && in->ns == 0,
	       "65531: DACL else-if SACL");
	/*@ OMCID-FIX(emop refresh class): the refresh timer belongs to the 65531 instance */
	expect(in->timer, "65531: the refresh timer is armed on the 65531 instance");
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 65531, 7, NULL, 0) == OMCI_MR_OK && !omci_mcast_emop(7), "65531: delete");
}
OMCID_UTEST(t_mc_65531);

/* 310 + 309 + ME 47 on LAN 1 */
static void mk_sub(struct omci_ctx *ctx, struct mib *mib, u8 us_ctrl, u32 rate, u8 unauth)
{
	struct me *m;
	bench(ctx, mib);
	(void)omci_api_ani_exception_meter_create(ctx);
	(void)mk_mop(ctx, mib, 0x0001, 2, us_ctrl, rate, 0, 0);
	m = mib_me_find(mib, 309, 1);
	if (m)
		m->data[MOP_D_UNAUTH] = unauth;
	(void)mk_msc(ctx, mib, 0x0102, 0x0001, 0, 0, 0);
}

static void t_mc_310(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 c[24], got[20];
	struct omci_msg r;
	u32 us = 99;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	expect(mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK, "310: create with no profile yet");
	expect(omci_mcast_msc(0x0102)->lan == 1, "310: LAN port = uni2lan(TP ptr 0x0102)");
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 310, 0x0102, NULL, 0) == OMCI_MR_OK, "310: delete");
	mk_bp47(&mib, 0x0201, 0x0001, 5, 0x0001);
	expect(mk_msc(&ctx, &mib, 0x0201, 0x0001, 0, 0, 0) == OMCI_MR_PROC_ERR && !mib_me_find(&mib, 310, 0x0201),
	       "310: a TP type 5 bridge port -> \"invalid connection\"");
	c[0] = 1; set_be16(c + 1, 1); set_be16(c + 3, 0); set_be32(c + 5, 0); c[9] = 0;
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 310, 0x0102, c, 10) == OMCI_MR_PROC_ERR, "310: ME type 1 -> -1");
	c[0] = 2;
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 310, 0x0102, c, 10) == OMCI_MR_PARAM_ERR && get_be16(rsp_buf + 9) == 0x8000,
	       "310: ME type 2 fails attribute 1 (validate)");
	c[0] = 0;
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 311, 0x0909, c, 1) == OMCI_MR_PARAM_ERR && !mib_me_find(&mib, 311, 0x0909),
	       "311: no ME 47 of the instance -> refused with 3 (mib_me_find's -11, the create worker 0x429d4a)");
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 311, 0x0102, c, 1) == OMCI_MR_OK, "311: create on bridge port 0x0102");
	(void)omci_api_ani_exception_meter_create(&ctx);
	(void)mk_mop(&ctx, &mib, 0x0001, 2, 1, 0, 0, 0);
	c[0] = 0x00; c[1] = 0x02; c[2] = 2;   /* Set attr 15 (unauthorised join behaviour) = 2 */
	expect(act(&ctx, &mib, OMCI_ACT_SET, 309, 1, c, 3) == OMCI_MR_PARAM_ERR && get_be16(rsp_buf + 11) == 0x0002,
	       "309: unauthorised-join behaviour 2 refused");
	M.n = 0;
	expect(mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK, "310: create with profile 1 (US control 1)");
	expect(omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 0, &us) == 0 && ev_num(us) == 3 &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 3, 31, 1) == 1, "310: the profile's US control programs LAN 1's MC ext-VLAN");
	/*@ the service package table: a row (key 1, VID 100, max groups 3, max BW 0, MOP ptr 1). Attribute 6's OMCC mask is
	 * 0x300 in stock2's record: at its launch default (-o 160, bit 0x80) the Set front refuses it with 9 (record+0x658 word 0 —
	 * the Set core @0x429e5a) and a Get answers 1. OMCID-FIX(me310 a6 at any omcc) (W1060; W955 F6): valid at every OMCC
	 * version — the Get answers the table the ONU holds and a Set keeps its row (sudo's ALCL OLT at 0xA0, r674) */
	expect(tbl_size(&ctx, &mib, 310, 0x0102, 6) == 0, "310: Get of attr 6 at OMCC 0xA0 -> 0, size 0 (the empty table, not 1)");
	memset(c, 0, 22);
	set_be16(c, 0x0400); c[2] = 0x40; c[3] = 1; set_be16(c + 4, 100); set_be16(c + 6, 3); set_be16(c + 12, 1);
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_OK && omci_mcast_msc(0x0102)->n == 1 &&
	       get_be16(omci_mcast_msc(0x0102)->pkg[0] + 10) == 1, "310: attr 6 at OMCC 0xA0 -> 0, the row kept (stock2: 9)");
	expect(tbl_size(&ctx, &mib, 310, 0x0102, 6) == 20, "310: Get of attr 6 at OMCC 0xA0 -> 1 x 20");
	/*@ W1135 (TASKS #726 A1, sudo r677: `get me:310.257.6` answered -14 on the rows his OLT had set): the owner's read-out
	 * (meadg / me.get / mib.dump / the agent) asks the OLT path's rule, omcid_attr_valid — attribute 6 valid and its row in
	 * the dump; attribute 7 refused -14 by both at 0xA0 */
	{
		struct omcid_mer *rec = omcid_mer_scratch();
		bool a6 = false, a7 = false;
		u32 tlen6 = 0;
		expect(omcid_core_attr_check(&ctx, &mib, 310, 0x0102, 6) == 0 && omcid_core_attr_check(&ctx, &mib, 310, 0x0102, 7) == -14,
		       "310: read-out of attr 6 at OMCC 0xA0 -> valid (the OLT's rule), attr 7 -> -14 (gated for both)");
		expect(omcid_mer_collect(&ctx, &mib, 310, 0x0102, 0, 0xFFFFu, true, rec) == 0, "310: read-out: the dump collects the ME");
		for (u8 k = 0; k < rec->nattr; k++) {
			a6 |= rec->at[k].n == 6;
			a7 |= rec->at[k].n == 7;
			if (rec->at[k].n == 6)
				tlen6 = rec->at[k].tlen;
		}
		expect(a6 && !a7 && tlen6 == 20, "310: read-out: the dump carries attr 6 with its row (20 B), not attr 7");
		expect(omcid_me_valid_mask(&mib, mib_me_find(&mib, 310, 0x0102)->cls) & 0x0400u,
		       "310: read-out: the OLT path's mask and the read-out agree on attr 6");
	}
	c[2] = 0x80;
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_OK && omci_mcast_msc(0x0102)->n == 0,
	       "310: the row deleted at OMCC 0xA0");
	/*@ attribute 7 Allowed preview groups table (TASKS #629, 8.19.3's record: OMCC mask 0xf00 = 0x300 here): still gated */
	set_be16(c, 0x0200);
	expect(act(&ctx, &mib, OMCI_ACT_GET, 310, 0x0102, c, 2) == OMCI_MR_ATTR_FAILED,
	       "310: Get of attr 7 at OMCC 0xA0 -> 9 (OMCC-gated: G.988's answer with no persona, stock2 1 — TASKS #686)");
	memset(c, 0, 24);
	set_be16(c, 0x0200); c[2] = 0x40; c[3] = 1;
	expect(act(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 24) == OMCI_MR_ATTR_FAILED, "310: Set of attr 7 at OMCC 0xA0 -> 9");
	ctx.omcc_mask = 0x200u;
	/*@ OMCID-FIX(msc preview table): at 0xA2 the Get answers the empty table (8.19.3's tbl_copy fails it, -20 -> 9) and a Set
	 * of a 22-byte row is accepted and kept nowhere (8.19.3's update acts on 0x400 only) */
	expect(tbl_size(&ctx, &mib, 310, 0x0102, 7) == 0, "310: Get of attr 7 at OMCC 0xA2 -> 0, size 0 (empty table)");
	memset(c, 0, 24);
	set_be16(c, 0x0200); c[2] = 0x40; c[3] = 1; set_be16(c + 4, 100);
	expect(act(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 24) == OMCI_MR_OK && omci_mcast_msc(0x0102)->n == 0 &&
	       tbl_size(&ctx, &mib, 310, 0x0102, 7) == 0 && tbl_size(&ctx, &mib, 310, 0x0102, 6) == 0,
	       "310: Set of an attr 7 row -> 0, no row kept (attr 7 still 0 B, attr 6's table untouched)");
	memset(c, 0, 22);
	set_be16(c, 0x0400); c[2] = 0x40; c[3] = 1; set_be16(c + 4, 100); set_be16(c + 6, 3); set_be16(c + 12, 1); c[14] = 0xee;
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_OK && omci_mcast_msc(0x0102)->n == 1,
	       "310: service package row added");
	expect(tbl_size(&ctx, &mib, 310, 0x0102, 6) == 20, "310: Get -> 1 x 20");
	expect(tbl_rows(&ctx, &mib, 310, 0x0102, 6, got, 20) == 0 && get_be16(got + 2) == 100 && got[14] == 0,
	       "310: Get-Next works (OMCID-FIX msc get next), bytes 12..19 zero");
	c[2] = 0x80; c[3] = 2;
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_PARAM_ERR, "310: delete of a missing key");
	c[2] = 0x80; c[3] = 1;
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_OK && omci_mcast_msc(0x0102)->n == 0,
	       "310: delete");
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 310, 0x0102, NULL, 0) == OMCI_MR_OK &&
	       omci_api_ext_vlan_idx_release(&ctx, 0x01350102u, 0, &us) == OMCI_API_NOT_FOUND &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 3, 31, 1) == 0, "310: delete clears the MC ext-VLAN");
	/*@ the shutdown's ZTE leg (stock2 @0x41f0b2 -> 0x443d48): a ZTE (ME 65282) DS entry of the subscriber, key 0xff02 << 16 |
	 * me_id in map 40, is unmapped and deleted, and the LAN port's EGRESS MC ext-VLAN pair is written (0, 0) */
	{
		u32 zi = 99, after = 0;
		expect(mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK, "310: re-created");
		expect(omci_api_ext_vlan_idx_get(&ctx, 0xff020102u, 1, &zi) == 0 &&
		       omci_api_lan_port_ext_vlan_mc_egress_set(&ctx, 1, 1, (u8)zi) == 0 &&
		       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 1 &&
		       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == (zi & 0x7f),
		       "310: a ZTE DS MC ext-VLAN entry on LAN 1's egress pair (the fixture)");
		expect(act(&ctx, &mib, OMCI_ACT_DELETE, 310, 0x0102, NULL, 0) == OMCI_MR_OK &&
		       omci_api_ext_vlan_idx_release(&ctx, 0xff020102u, 1, &after) == OMCI_API_NOT_FOUND &&
		       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0 &&
		       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == 0,
		       "310: delete releases the ZTE DS entry and zeroes LAN 1's egress pair");
	}
}
OMCID_UTEST(t_mc_310);

/* the OLT's three requests of ME 310 #0x0102 attribute 7 (Allowed preview groups table) on the bench of t_mc_310: a Get (its
 * result, attribute mask, the table's size, optional and execution masks), a Get-next of row 0 after it (result) and a Set of one
 * 22-byte row (result, execution mask) — the frames' own bytes */
struct preview_ans {
	u8 get, next, set;
	u16 get_mask, get_opt, get_exec, set_exec;
	u32 size;
};
static struct preview_ans preview_ask(struct omci_ctx *ctx, struct mib *mib)
{
	struct preview_ans a;
	struct omci_msg r;
	u8 c[24];
	memset(&a, 0xff, sizeof a);
	set_be16(c, 0x0200);
	if (xfer(ctx, mib, 0x300, OMCI_ACT_GET, 310, 0x0102, c, 2, rsp_buf, &r) == 0) {
		a.get = r.content[0];
		a.get_mask = get_be16(r.content + 1);
		a.size = get_be32(r.content + 3);
		a.get_opt = get_be16(r.content + 28);
		a.get_exec = get_be16(r.content + 30);
	}
	set_be16(c + 2, 0);
	a.next = act(ctx, mib, OMCI_ACT_GET_NEXT, 310, 0x0102, c, 4);
	memset(c, 0, sizeof c);
	set_be16(c, 0x0200); c[2] = 0x40; c[3] = 1; set_be16(c + 4, 100);
	if (xfer(ctx, mib, 0x301, OMCI_ACT_SET, 310, 0x0102, c, 24, rsp_buf, &r) == 0) {
		a.set = r.content[0];
		a.set_exec = get_be16(r.content + 3);
	}
	return a;
}

/* does the device's compiled table document (build/oem_tables/<sha256>.json beside the library — read HERE, by
 * JSON, not by the loader) name attribute n of class cls in an entry not stated unknown? 1 yes, 0 no, -1 not read (never a pass) */ /*@ W1334 part T21 */
static int prev_doc_names(const struct omcid_persona *d, u16 cls, u8 n)
{
	static char buf[OMCID_LIB_TABLE_TEXT_MAX + 1u];
	const char *lf = omcid_test_lib_file(), *sl = strrchr(lf, '/');
	char path[512];
	int k = snprintf(path, sizeof path, "%.*soem_tables/", sl ? (int)(sl - lf + 1) : 0, lf);
	struct jv doc, cl, x, at, y;
	struct jit it, jt;
	long len;
	for (u32 b = 0; b < 32u; b++)
		k += snprintf(path + k, sizeof path - (size_t)k, "%02x", d->oem_sha[b]);
	snprintf(path + k, sizeof path - (size_t)k, ".json");
	len = omcid_test_lib_read(NULL, path, buf, sizeof buf);
	if (len <= 0 || !jv_strict(buf, (u32)len, 32, true, &doc) || !jv_get(doc, "classes", &cl) || !jit_start(cl, &it))
		return -1;
	while (jit_next(&it, NULL, &x)) {
		if (jv_get_s64(x, "class", -1) != cls || (jv_get(x, "known", &y) && jv_is(y, 'f')) || !jv_get(x, "attrs", &at) ||
		    !jit_start(at, &jt))
			continue;
		while (jit_next(&jt, NULL, &y))
			if (jv_get_s64(y, "n", 0) == n)
				return 1;
	}
	return 0;
}

/*@ W1334 part M4d — ME 310 attribute 7 under EVERY device built on a shipped table document whose document defines it (a RW
 * table of 22-byte rows — the OEM's ONT has it; W1334 part T21: which documents ship and how many is READ from the library, and
 * whether a document defines 310.7 from the document itself — a landing edits no line here). The generator restates 310 with it (one view of the
 * module's class: lib_dist.omcid_model), so the restatement PRESENTS it (omcid_library.c one_class: `present`, valid at every
 * OMCC version — omcid_mib.c attr_valid_in): at the module's default OMCC 0xA0 the OLT's Get answers the empty table (0, mask
 * 0x0200, size 0 — OMCID-FIX(msc preview table)'s copy), a Set of a row 0 (accepted, kept nowhere), a Get-next of row 0 3 (an
 * empty table has no row 0). THE CONTROL, the same bench with no device: attribute 7 is OMCC-gated at 0xA0 — Get 9, Set 9 (as
 * t_mc_310), Get-next 3. THE MUTANT is a library compiled with the old reader (stock2's model alone: 310.7 left out of every
 * restatement, the loader marks it ABSENT): run with OMCID_TEST_LIBRARY = such a library, every device answers its
 * undefined-attribute rule to the Get and 9 to the Set, and this test fails (logged per device below). Named t_request_ (the
 * OLT's request read by the model's class table: make test-omcid-request runs it); it lives here for t_mc_310's bench */
static void t_request_310_preview(void)
{
	const struct omcid_library *lib = omcid_test_library();
	u32 ndev = 0, nok = 0, nid = 0, nmeas = 0, nnot = 0, nunread = 0;
	char t[300];
	struct mib mib;
	struct omci_ctx ctx;
	struct preview_ans a;
	for (u32 k = 0; lib && k < lib->ndev; k++) {
		const struct omcid_persona *d = &lib->p[k];
		const struct omcid_lib_class *lc;
		bool ok, seen = false;
		int names;
		if (!d->oem_id)
			continue;
		ndev++;
		for (u32 i = 0; i < k; i++)   /* (the documents counted as the library names them: a device's first naming) */
			seen |= lib->p[i].oem_id && !strcmp(lib->p[i].oem_id, d->oem_id);
		nid += !seen;
		names = prev_doc_names(d, 310, 7);
		if (names <= 0) {
			nunread += names < 0;
			nnot += names == 0;
			SAY("  310.7 under %s (%s): %s\n", d->name, d->oem_id, names < 0 ? "its compiled document NOT READ" :
			    "its document defines no 310.7 — not judged here");
			continue;
		}
		nmeas++;
		omcid_test_persona_set(d);
		mfix(&ctx, &mib);
		bench(&ctx, &mib);
		lc = omcid_persona_class_fact(310);
		ok = mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK && lc && (lc->present & 0x0200u) &&
		     !(lc->absent & 0x0200u);
		a = preview_ask(&ctx, &mib);
		ok = ok && a.get == OMCI_MR_OK && a.get_mask == 0x0200u && a.size == 0 && a.next == OMCI_MR_PARAM_ERR &&
		     a.set == OMCI_MR_OK && a.set_exec == 0;
		nok += ok;
		SAY("  310.7 under %s (%s): fact present %d absent %d; Get %u mask 0x%04x size %u opt 0x%04x exec 0x%04x; Get-next %u; "
		    "Set %u exec 0x%04x\n", d->name, d->oem_id, lc ? !!(lc->present & 0x0200u) : -1, lc ? !!(lc->absent & 0x0200u) : -1,
		    a.get, a.get_mask, a.size, a.get_opt, a.get_exec, a.next, a.set, a.set_exec);
	}
	omcid_test_persona_set(NULL);
	snprintf(t, sizeof t, "310.7: under each of the %u devices built on a shipped table document that defines it (of %u devices "
		 "on %u documents, as the library holds them; %u not defining it) the restatement presents it — Get 0 (the empty "
		 "table), Set 0, Get-next of row 0 3", nmeas, ndev, nid, nnot);
	expect(nid >= 1 && nmeas >= 1 && !nunread && nok == nmeas, t);
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	(void)mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0);
	a = preview_ask(&ctx, &mib);
	SAY("  310.7 with no device: Get %u mask 0x%04x opt 0x%04x exec 0x%04x; Get-next %u; Set %u exec 0x%04x\n", a.get, a.get_mask,
	    a.get_opt, a.get_exec, a.next, a.set, a.set_exec);
	expect(a.get == OMCI_MR_ATTR_FAILED && a.next == OMCI_MR_PARAM_ERR && a.set == OMCI_MR_ATTR_FAILED,
	       "310.7: the control — with no device, OMCC-gated at 0xA0: Get 9, Get-next 3, Set 9 (the probe tells the answers apart)");
}
OMCID_UTEST(t_request_310_preview);

/* ---------------------------------------------------------------------- ZTE ME 65282 (stock2 0x428768 .. 0x4438f0) == */
/*@ the DS translation entry of 0x4438f0 by hand (DATA: the templates @0x4901fc / @0x4901e4 and the byte stores
 * @0x443a9e-0x443ba8 / @0x443bee-0x443ce2; the values below were computed BY HAND from those, not by running the code) */
static void t_zte_api(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u32 zi = 99, k;
	const u8 rows[8] = { 0x00, 0x64, 0x00, 0xc8,   /* filt 100, treatment VID 200 */
			     0x0f, 0xff, 0x12, 0x34 }; /* filt 0xfff, treatment VID 0x234 (0x1234 & 0xfff) */
	mfix(&ctx, &mib);
	/*@ control 0 (or 3): the egress pair (0, 0) only, no index taken (@0x443916-0x44392c) */
	(void)omci_api_lan_port_ext_vlan_mc_egress_set(&ctx, 1, 1, 5);
	M.n = 0;
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 0, 0, rows) == 0 &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == 0 &&
	       count_cmd(OMCID_IOC_GPE_EXT_VLAN_GET) == 0 &&
	       omci_api_ext_vlan_idx_release(&ctx, 0xff020102u, 1, &zi) == OMCI_API_NOT_FOUND,
	       "ZTE DS: control 0 -> LAN 1 egress pair (0, 0), no ext-VLAN entry");
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 3, 0, rows) == 0 && count_cmd(OMCID_IOC_GPE_EXT_VLAN_GET) == 0,
	       "ZTE DS: control 3 -> the same egress-only arm");
	/* control 1, no rows: the two single rules of template 0x4901fc (filt 0, VID 0, prio 15, flags 0x06) */
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 1, 0, rows) == 0 &&
	       omci_api_ext_vlan_idx_get(&ctx, 0xff020102u, 1, &zi) == 0, "ZTE DS: control 1 -> entry of key 0xff02<<16|me, dir DS");
	expect(ev_num(zi) == 2 && evw(zi, EV_OFF_RULE(0)) == 0x00000002u && evw(zi, EV_OFF_RULE(0) + 4) == 0x80000000u &&
	       evw(zi, EV_OFF_RULE(1)) == 0x00000004u && evw(zi, EV_OFF_TREAT(0)) == 0x0000000fu &&
	       evw(zi, EV_OFF_TREAT(0) + 4) == 0x0600000fu && evw(zi, EV_OFF_TREAT(1) + 4) == 0x0600000fu &&
	       evw(zi, EV_OFF_OUT_TPID) == 0x81008100u, "ZTE DS: control 1 -> 2 rules {r3 2 / 4, r4 0x80}, treatments 0x0f / 0x0600000f");
	expect(rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 1 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == zi,
	       "ZTE DS: LAN 1 egress pair (1, index) (@0x443d14 -> 0x44650c)");
	/* control 2, two rows: template 0x4901e4 — both entries per row (entry 0: VID 0xffff -> the row's, entry 1: byte 3 = 1) */
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 2, 2, rows) == 0 && ev_num(zi) == 4,
	       "ZTE DS: control 2, 2 rows -> 4 rules (2 entries x 2 rows), same index");
	expect(evw(zi, EV_OFF_RULE(0)) == 0x000c8002u && evw(zi, EV_OFF_RULE(1)) == 0x01ffe002u &&
	       evw(zi, EV_OFF_RULE(2)) == 0x000c9004u && evw(zi, EV_OFF_RULE(3)) == 0x01fff004u &&
	       evw(zi, EV_OFF_RULE(3) + 4) == 0x80000000u, "ZTE DS: rule filt = row word 0 (b0 bit 0 / b1 / b2 7..5), entry 1 sets b2 bit 4");
	expect(evw(zi, EV_OFF_TREAT(0)) == 0x00020c89u && evw(zi, EV_OFF_TREAT(1)) == 0x00022349u &&
	       evw(zi, EV_OFF_TREAT(0) + 4) == 0x0600000fu && evw(zi, EV_OFF_TREAT(2)) == 0x00020c89u &&
	       evw(zi, EV_OFF_TREAT(2) + 4) == 0x0200000fu, "ZTE DS: treatment VID = row word 1 & 0xfff, prio 9, sel 1, flags per entry");
	/*@ the bounds after the GET (@0x4439b8-0x4439c2): n >= 7, or max_vlans < 2n -> -1, nothing SET */
	M.n = 0;
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 2, 7, rows) == OMCI_API_ERROR &&
	       count_cmd(OMCID_IOC_GPE_EXT_VLAN_GET) == 1 && count_cmd(OMCID_IOC_GPE_EXT_VLAN_SET) == 0,
	       "ZTE DS: 7 rows -> -1 after the GET, no SET");
	k = 3;
	memcpy(M.ev[zi] + EV_OFF_MAX_VLANS, &k, 4);
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 2, 2, rows) == OMCI_API_ERROR &&
	       omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 1, 1, rows) == 0,
	       "ZTE DS: max_vlans 3 < 2 x 2 rows -> -1; 2 x 1 fits (control 1 still writes its 2 single rules)");
	/* driver errors: the GET's / SET's code returned as is; an index that cannot be taken -> -1 */
	M.fail_cmd = OMCID_IOC_GPE_EXT_VLAN_GET;
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 1, 0, rows) == -5, "ZTE DS: GET error -> its code");
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0103, 1, 1, 0, rows) == OMCI_API_ERROR,
	       "ZTE DS: a new key whose index cannot be created -> -1 (ExtVLAN index get failed)");
	M.fail_cmd = OMCID_IOC_GPE_EXT_VLAN_SET;
	(void)omci_api_lan_port_ext_vlan_mc_egress_set(&ctx, 1, 0, 0);
	expect(omci_api_mcast_zte_ext_vlan_set(&ctx, 0x0102, 1, 1, 0, rows) == -5 &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0, "ZTE DS: SET error -> its code, the egress pair untouched");
	M.fail_cmd = 0;
}
OMCID_UTEST(t_zte_api);

/* ME 65282 Create / Set: content of attrs 1-3 (26 B) */
static void zte_content(u8 *c, u8 ctrl, u8 n, const u8 *rows)
{
	memset(c, 0, 26);
	c[0] = ctrl;
	c[1] = n;
	if (rows)
		memcpy(c + 2, rows, 4u * n);
}

static void t_zte_me(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 c[32];
	u32 us = 99, ds = 99, zi = 99;
	const u8 rows[4] = { 0x00, 0x64, 0x00, 0xc8 };
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	(void)omci_api_ani_exception_meter_create(&ctx);
	(void)mk_mop(&ctx, &mib, 0x0001, 2, 1, 0, 2, 0x2065);   /* US control 1, DS control 2 */
	expect(mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK &&
	       omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &ds) == 0 && ev_num(ds) == 3,
	       "65282: (no ZTE ME yet) the 310 programs the profile's DS control");
	M.now += 1000;
	omci_mcc_tick(&ctx);   /* the 309 Create's own refresh timer (attr 16 in its mask) out of the way */
	/* the default validate (attr 1 ENUM {0, 1, 2}, attr 2 0..6): refused before the ME exists */
	zte_content(c, 3, 0, NULL);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 65282, 1, c, 26) == OMCI_MR_PARAM_ERR && get_be16(rsp_buf + 9) == 0x8000 &&
	       !mib_me_find(&mib, 65282, 1), "65282: control mode 3 -> 3, exec 0x8000");
	zte_content(c, 2, 7, NULL);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 65282, 1, c, 26) == OMCI_MR_PARAM_ERR && get_be16(rsp_buf + 9) == 0x4000,
	       "65282: 7 translation entries -> 3, exec 0x4000");
	/* Create: no driver call, the 1-s timer armed (update 0x4286a0 through the init's me_data_write) */
	M.n = 0;
	M.cap.n = M.cap.total = 0;
	zte_content(c, 2, 1, rows);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 65282, 1, c, 26) == OMCI_MR_OK && M.n == 0 && M.cap.total == 0 &&
	       omci_mcast_timers_next() == (s64)(M.now + 1000), "65282: Create -> 0, nothing issued, a timer due in 1000 ms");
	M.now += 999;
	omci_mcc_tick(&ctx);
	expect(M.n == 0, "65282: nothing before the due time");
	M.now += 1;
	omci_mcc_tick(&ctx);
	expect(omci_mcast_timers_next() < 0, "65282: the timer is spent");
	expect(count_cmd(OMCID_IOC_GPE_EXT_VLAN_SET) == 3,
	       "65282: the refresh SETs the US MC rules, the new ZTE entry (create) and its rules — no DS MC rules (zeroed, @0x41eea2)");
	/* the refresh: 310's update with an empty mask — the MC ext-VLAN with the DS control zeroed, then the ZTE DS entry */
	expect(omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 0, &us) == 0 && ev_num(us) == 3 &&
	       omci_api_ext_vlan_idx_get(&ctx, 0xff020102u, 1, &zi) == 0 && ev_num(zi) == 2 &&
	       evw(zi, EV_OFF_RULE(0)) == 0x000c8002u && evw(zi, EV_OFF_TREAT(0)) == 0x00020c89u,
	       "65282: the timer refreshes 310 -> the ZTE DS translation (1 row x 2 entries) on key 0xff02<<16|0x0102");
	expect(rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 1 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == zi &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 3, 31, 1) == 1 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 6, 0x7f) == us,
	       "65282: LAN 1 egress = the ZTE entry, ingress = the US MC entry");
	/* a Set that changes a value re-arms; an unchanged one does not (is_data_updated 0x40af44) */
	zte_content(c + 2, 1, 1, rows);
	set_be16(c, 0x8000);
	expect(act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3) == OMCI_MR_OK && omci_mcast_timers_next() == (s64)(M.now + 1000),
	       "65282: Set control mode 1 -> the timer re-armed");
	M.now += 500;
	expect(act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3) == OMCI_MR_OK && omci_mcast_timers_next() == (s64)(M.now + 500),
	       "65282: the same value again -> not re-armed");
	{
		u8 t3[26];
		set_be16(t3, 0x2000);
		memset(t3 + 2, 0, 24);
		t3[3] = 0x65; t3[5] = 0xc9;   /*@ a changed table while the timer is pending: removed + added (@0x4286c2 / @0x4286ee) */
		expect(act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, t3, 26) == OMCI_MR_OK &&
		       omci_mcast_timers_next() == (s64)(M.now + 1000), "65282: a change while pending -> due 1000 ms from now");
	}
	M.now += 1000;
	omci_mcc_tick(&ctx);
	expect(ev_num(zi) == 2 && evw(zi, EV_OFF_RULE(0)) == 0x00000002u, "65282: control 1 -> the two single rules");
	/* control 0: the egress pair (0, 0), the ZTE entry left as it was */
	c[2] = 0;
	(void)act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3);
	M.now += 1000;
	omci_mcc_tick(&ctx);
	{
		u32 z2 = 98;
		expect(rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0 &&
		       omci_api_ext_vlan_idx_get(&ctx, 0xff020102u, 1, &z2) == 0 && z2 == zi,
		       "65282: control 0 -> LAN 1 egress pair (0, 0), the entry stays mapped");
	}
	/*@ the walk stops at the first refresh that fails (mib_walk_by_class `bnez s1` @0x40c61c): a second subscriber 0x0101 is
	 * refreshed first (instance order); with every SET failing only ITS ext-VLAN GET happens */
	expect(mk_msc(&ctx, &mib, 0x0101, 0x0001, 0, 0, 0) == OMCI_MR_OK, "65282: a second 310 (0x0101)");
	c[2] = 2;
	(void)act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3);
	M.n = 0;
	M.fail_cmd = OMCID_IOC_GPE_EXT_VLAN_SET;
	M.now += 1000;
	omci_mcc_tick(&ctx);
	M.fail_cmd = 0;
	expect(count_cmd(OMCID_IOC_GPE_EXT_VLAN_GET) == 1, "65282: the first failing 310 refresh stops the walk (one GET)");
	/* an INACTIVE 310 is not updated (omci_hook "update", answering 0) and the walk goes on */
	mib_me_find(&mib, 310, 0x0101)->flags |= OMCI_ME_F_INACTIVE;
	(void)act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3);   /* unchanged -> no timer */
	c[2] = 1;
	(void)act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3);
	M.n = 0;
	M.now += 1000;
	omci_mcc_tick(&ctx);
	expect(count_cmd(OMCID_IOC_GPE_EXT_VLAN_GET) == 2, "65282: an inactive 310 is skipped, 0x0102 refreshed (MC US + ZTE GETs)");
	/* Delete: the pending timer dropped (shutdown 0x42871c); nothing fires */
	c[2] = 2;
	(void)act(&ctx, &mib, OMCI_ACT_SET, 65282, 1, c, 3);
	expect(omci_mcast_timers_next() >= 0 && act(&ctx, &mib, OMCI_ACT_DELETE, 65282, 1, NULL, 0) == OMCI_MR_OK &&
	       !mib_me_find(&mib, 65282, 1) && omci_mcast_timers_next() < 0, "65282: Delete -> no ME, no timer");
	/* without the ZTE ME the 310 refresh programs the profile's DS control again (a 309 Set's refresh) */
	M.n = 0;
	set_be16(c, 0x0001); c[2] = 2; set_be16(c + 3, 0x2066);   /* 309 attr 16 = DS control 2, TCI 0x2066 */
	expect(act(&ctx, &mib, OMCI_ACT_SET, 309, 1, c, 5) == OMCI_MR_OK, "65282: Set 309 attr 16 (the refresh timer)");
	M.now += 1000;
	omci_mcc_tick(&ctx);
	expect(omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &ds) == 0 && ev_num(ds) == 3 &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == ds, "65282: gone -> 310 programs the DS control again");
}
OMCID_UTEST(t_zte_me);

/* an ext-VLAN entry's rules, treatments and count equal another's (the index word aside) */
static bool ev_same(u32 a, u32 b)
{
	return !memcmp(M.ev[a] + EV_OFF_RULE(0), M.ev[b] + EV_OFF_RULE(0), EV_OFF_NUM_VALID + 2u - EV_OFF_RULE(0));
}

/* #CLONE-DELTA(owner multicast VLAN) (user 2026-11-11, the 19.07 firmware's mvlan / mvlansource as its vlan.sh wrote them):
 * gpon.onu.mcast_vlan on a subscriber whose profile passes the multicast as the OLT sends it (DS control 0) — "A" is the DS
 * control 4 rules with VID A, "A:M" the same rules and the profile's DACL row 0 {the multicast GEM port, VID M, any source,
 * 224.0.1.0-239.255.255.255}, and unset again the OLT's own: no DS rules, the egress pair off (the row stays, as vlan.sh's) */
static void t_mc_owner_vlan(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct me *ctp, *mgi;
	const struct omci_mop_inst *mi;
	u32 ds = 99, d2 = 99, ref = 99;
	const u8 want[24] = { 0x00, 0x00, 0x0f, 0xa1, 0x0f, 0xa0, 0, 0, 0, 0, 0xe0, 0x00, 0x01, 0x00, 0xef, 0xff, 0xff, 0xff };
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	(void)omci_api_ani_exception_meter_create(&ctx);
	(void)mk_mop(&ctx, &mib, 0x0001, 2, 1, 0, 0, 0);   /* US control 1, DS control 0 */
	expect(mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0,
	       "owner mc: the OLT's DS control 0 -> no DS rules, the egress pair off");
	/* "45": every multicast VID as 45 = an OLT's DS control 4 (replace the VID) with VID 45 */
	omci_mcast_owner_vlan_set(&ctx, &mib, 45, -1, 0);
	expect(omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &ds) == 0 && ev_num(ds) == 3 &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 1 && rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == ds,
	       "owner mc 45: the DS rules programmed, the egress pair on them");
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0777, 1, 0, 0, 4, 45) == 0 && omci_api_ext_vlan_idx_get(&ctx, 0x01350777u, 1, &ref) == 0 &&
	       ref != ds && ev_same(ds, ref), "owner mc 45: the rules of DS control 4, VID 45");
	/* the same value again: nothing issued */
	M.n = 0;
	omci_mcast_owner_vlan_set(&ctx, &mib, 45, -1, 0);
	expect(M.n == 0, "owner mc 45 again: nothing issued");
	/* "45:4000" before any multicast GEM TP: the rules of "45", no DACL row (vlan.sh found no "Multicast GEM TP" either) */
	omci_mcast_owner_vlan_set(&ctx, &mib, 45, -1, 4000);
	mi = omci_mcast_mop(0x0001);
	expect(mi && mi->nd == 0 && omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &d2) == 0 && ev_same(d2, ref),
	       "owner mc 45:4000, no ME 281: the DS control 4 rules of VID 45, no DACL row");
	/* with the multicast GEM IW TP (ME 281 -> ME 268, GEM port 4001): the next 310 update writes vlan.sh's row 0 */
	ctp = mib_me_create(&mib, 268, 0x0201, NULL);
	set_be16(ctp->data, 0x0fa1);
	mgi = mib_me_create(&mib, 281, 0x0501, NULL);
	set_be16(mgi->data + MGI_D_CTP, 0x0201);
	omci_mcast_owner_vlan_set(&ctx, &mib, 45, -1, 0);
	omci_mcast_owner_vlan_set(&ctx, &mib, 45, -1, 4000);
	mi = omci_mcast_mop(0x0001);
	expect(mi && mi->nd == 1 && mi->d[0].have[0] && !memcmp(mi->d[0].part[0], want, sizeof want),
	       "owner mc 45:4000: DACL row 0 = {GEM port 4001, VID 4000, any source, 224.0.1.0-239.255.255.255}");
	expect(omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &d2) == 0 && ev_same(d2, ref) &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 1, "owner mc 45:4000: the DS control 4 rules of VID 45 as well");
	/* "43@5": DS control 3 with full TCI ((5 << 13) | 43) */
	omci_mcast_owner_vlan_set(&ctx, &mib, 43, 5, 0);
	expect(omci_api_mcast_ext_vlan_set(&ctx, 0x0778, 1, 0, 0, 3, (u16)((5u << 13) | 43u)) == 0 &&
	       omci_api_ext_vlan_idx_get(&ctx, 0x01350778u, 1, &ref) == 0 &&
	       omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &d2) == 0 && ev_same(d2, ref),
	       "owner mc 43@5: the rules of DS control 3 with PCP 5 and VID 43");
	/* unset: the OLT's DS control 0 again (the egress pair off); the row stays, as vlan.sh's did */
	omci_mcast_owner_vlan_set(&ctx, &mib, 0, -1, 0);
	expect(rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 4, 27, 1) == 0 && omci_mcast_mop(0x0001)->nd == 1,
	       "owner mc unset: the egress pair off again, the DACL row kept");
	/* kept for an ME 310 to come: a subscriber created after the setting gets it at once */
	omci_mcast_owner_vlan_set(&ctx, NULL, 45, -1, 0);
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 310, 0x0102, NULL, 0) == OMCI_MR_OK &&
	       mk_msc(&ctx, &mib, 0x0102, 0x0001, 0, 0, 0) == OMCI_MR_OK &&
	       omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 1, &ds) == 0 && ev_num(ds) == 3 &&
	       rowget(&M.cap, OMCID_GPE_TBL_LAN_PORT, 1, 2, 19, 0x7f) == ds, "owner mc: a 310 created later gets the setting");
	omci_mcast_owner_vlan_set(&ctx, &mib, 0, -1, 0);
	omci_mcast_owner_igmp_ver_set(2);
	expect(omci_mcast_owner_igmp_ver_get() == 2, "owner igmp_version set/get");
	omci_mcast_owner_igmp_ver_set(0);
}
OMCID_UTEST(t_mc_owner_vlan);

/* ---------------------------------------------------------------------------------------- the MCC (packets) == */
static void t_mcc_init(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	const struct mlog *l;
	mfix(&ctx, &mib);
	l = nth(OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET, 0);
	expect(l && l->size == 20 && lw(l, 0) == 23 && lw(l, 4) == 176 && lw(l, 8) == 0, "MCC init: exception queue {23, 176, 0, 0, 0}");
	expect(M.sce[4] == 1, "MCC init: VLAN mode 0 -> SCE vlan_unaware_l3_mc 1");
	expect(omci_mcc_vlan_mode_set(&ctx, 2) == OMCI_API_NOT_FOUND, "MCC: VLAN mode 2 -> -2");
}
OMCID_UTEST(t_mcc_init);

static void t_mcc_igmpv2(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	const struct mlog *l;
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && M.sent == 1 && M.last_len == n && memcmp(M.last, f, n) == 0,
	       "IGMPv2 join (no ME 310): processed and re-injected unchanged");
	expect(mcc_port_groups(0) == 1, "IGMPv2 join: the group is held on LAN 0");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0);
	expect(l && l->size == 192 && lw(l, 0) == 1 && lw(l, 4) == 0 && lw(l, 8) == 2 && lw(l, 12) == 1 && lw(l, 16) == 1 &&
	       get_be32(l->b + 20) == IP4(239, 1, 1, 5) && lw(l, 24) == 0 && lw(l, 28) == 0,
	       "IGMPv2 join: filter {1, fid 0, bridge index 2, port map 1, igmp, 239.1.1.5, EXCLUDE, 0 sources}");
	l = nth(OMCID_IOC_GPE_IPV4_MC_PORT_ADD, 0);
	expect(l && l->size == 20 && lw(l, 0) == 2 && lw(l, 4) == 0 && lw(l, 8) == 0 && lw(l, 12) == 1 &&
	       get_be32(l->b + 16) == IP4(239, 1, 1, 5), "IGMPv2 join: the report's destination forwarded up (dir 2)");
	/* a second LAN joins the same group: one filter for both ports */
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 21), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1, "IGMPv2 join on LAN 1");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 1);
	expect(l && lw(l, 12) == 3, "IGMPv2: the bridge's two ports aggregate (port map 3)");
	/* leave from LAN 0 */
	n = igmp2(f, 0x17, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(224, 0, 0, 2));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 0 && mcc_port_groups(1) == 1, "IGMPv2 leave");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 2);
	expect(l && lw(l, 12) == 2, "IGMPv2 leave: the filter keeps LAN 1 only");
	n = igmp2(f, 0x17, 1, IP4(192, 168, 1, 21), IP4(239, 1, 1, 5), IP4(224, 0, 0, 2));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 0, "IGMPv2 leave of the last port");
	l = nth(OMCID_IOC_GPE_IPV4_MC_PORT_DELETE, 0);
	expect(l && lw(l, 0) == 0 && lw(l, 8) == 1 && get_be32(l->b + 16) == IP4(239, 1, 1, 5),
	       "IGMPv2 leave: no group left -> the port entry removed (dir 0)");
	/* blocked / malformed */
	n = igmp2(f, 0x12, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 0, "IGMPv1 report: blocked (not re-injected)");
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	f[8 + 14 + 10] ^= 1;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "a bad IPv4 checksum drops");
	f[8 + 14 + 10] ^= 1;
	f[3] = 0x20 | 22;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "exception index 22 drops");
	f[3] = 0x80 | 0x20 | 23;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "a report coming DOWN is blocked");
}
OMCID_UTEST(t_mcc_igmpv2);

/* gpon.onu.mc_vlan "x" — the router's joins on its LAN port are neither processed nor
 * passed on, the groups it joined there are left (the forwarding entry removed), another LAN port is untouched, and switched off
 * the router's next join works as before */ /*@ W1437 (OMCID-FIX(owner turns the tv off)) */
static void t_mcc_tv_block(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	const struct mlog *l;
	u32 n, sent;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1, "tv off: fixture — the router joined a channel on LAN 0");
	omci_mcc_tv_block_set(&ctx, true, 0);
	l = nth(OMCID_IOC_GPE_IPV4_MC_PORT_DELETE, 0);
	expect(mcc_port_groups(0) == 0 && l && lw(l, 0) == 0 && get_be32(l->b + 16) == IP4(239, 1, 1, 5),
	       "tv off: switched on, the router's group is left and its forwarding entry removed (dir 0)");
	sent = M.sent;
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 6), IP4(239, 1, 1, 6));
	expect(omci_mcc_rx(&ctx, f, n) == 0 && M.sent == sent && mcc_port_groups(0) == 0,
	       "tv off: a join from the router's LAN is not passed on and makes no group");
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 21), IP4(239, 1, 1, 6), IP4(239, 1, 1, 6));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 1, "tv off: another LAN's join is processed as before");
	omci_mcc_tv_block_set(&ctx, false, 0);
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1, "tv off: switched off, the router's join works again");
}
OMCID_UTEST(t_mcc_tv_block);

/*@ the PLOAM state change (driver event 3) leaving O5 (stock2 event_cb case 2 @0x4089a4-0x4089d4: previous 5, current not
 * 5 -> mib_walk_by_class(310, 0x406450) -> mcc_port_reset(ctx, me->instance)): a subscriber's joined groups are dropped.
 * Coverage wave S1, 2026-10-15; the arm lives in omcid_alarm.c's driver-event switch. */
static void t_mcc_ploam_leave_o5(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	enum omci_result why;
	u8 b[12] = { 0 };
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1, "ploam O5 leave: fixture — a group on LAN 0");
	expect(mib_me_create(&mib, 310, 0x0101, &why) != NULL, "ploam O5 leave: an ME 310 on the bridge port of LAN 0");
	b[3] = 5; b[7] = 4;                                        /* current 5, previous 4: entering O5 */
	expect(omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_PLOAM_STATE, b, sizeof b) == 1 && mcc_port_groups(0) == 1, "ploam O4->O5: nothing reset");
	b[3] = 5; b[7] = 5;
	expect(omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_PLOAM_STATE, b, sizeof b) == 1 && mcc_port_groups(0) == 1, "ploam O5->O5: nothing reset");
	b[3] = 2; b[7] = 5;                                        /* current 2, previous 5: leaving O5 */
	expect(omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_PLOAM_STATE, b, sizeof b) == 1 && mcc_port_groups(0) == 0,
	       "ploam O5->O2: every ME 310's MCC port reset (0x406450 -> mcc_port_reset), the group gone");
	expect(mib.lock.depth == 0, "ploam O5 leave: no MIB lock left held");
}
OMCID_UTEST(t_mcc_ploam_leave_o5);

static void t_mcc_query_aging(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	n = igmp2(f, 0x16, 0, IP4(192, 168, 1, 20), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	(void)omci_mcc_rx(&ctx, f, n);
	M.n = 0;
	n = igmp2(f, 0x11, 0, IP4(10, 0, 0, 1), 0, IP4(224, 0, 0, 1));
	expect(omci_mcc_rx(&ctx, f, n) == 1, "general query (down): accepted and re-injected");
	expect(count_cmd(OMCID_IOC_GPE_IPV4_MC_PORT_ADD) == 4 && lw(nth(OMCID_IOC_GPE_IPV4_MC_PORT_ADD, 3), 0) == 1 &&
	       lw(nth(OMCID_IOC_GPE_IPV4_MC_PORT_ADD, 3), 8) == 3, "general query: 224.0.0.1 forwarded down to LAN 0..3 (dir 1)");
	/* GMI = 2 x 125 s + MRT (code 100 = 10 s) = 260 s */
	expect(omci_mcc_next_due_ms() == (s64)(1000 + 260000), "query: the group's aging timer = now + 260 s");
	M.now = 1000 + 259999;
	omci_mcc_tick(&ctx);
	expect(mcc_port_groups(0) == 1, "aging: not yet");
	M.now = 1000 + 260000;
	omci_mcc_tick(&ctx);
	expect(mcc_port_groups(0) == 0 && count_cmd(OMCID_IOC_GPE_IPV4_MC_PORT_DELETE) == 1, "aging: the group expires, port entry removed");
	/* a query going UP is blocked */
	n = igmp2(f, 0x11, 0, IP4(10, 0, 0, 1), 0, IP4(224, 0, 0, 1));
	f[3] = 0x20 | 23;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "a query from the LAN side is blocked");
}
OMCID_UTEST(t_mcc_query_aging);

static void t_mcc_igmpv3(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	u8 ig[8 + 16];
	const struct mlog *l;
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	memset(ig, 0, sizeof ig);
	ig[0] = 0x22; set_be16(ig + 6, 1);
	ig[8] = 1; set_be16(ig + 10, 2);       /* MODE_IS_INCLUDE, 2 sources */
	set_be32(ig + 12, IP4(232, 1, 1, 1)); set_be32(ig + 16, IP4(10, 1, 1, 1)); set_be32(ig + 20, IP4(10, 1, 1, 2));
	n = mk_igmp(f, 0, true, 0, 0, IP4(192, 168, 1, 20), IP4(224, 0, 0, 22), ig, 24);
	expect(omci_mcc_rx(&ctx, f, n) == 1, "IGMPv3 INCLUDE {2 sources}");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0);
	expect(l && lw(l, 24) == 1 && lw(l, 28) == 2 && lw(l, 32) == 1 && get_be32(l->b + 36) == IP4(10, 1, 1, 1) &&
	       lw(l, 52) == 1 && get_be32(l->b + 56) == IP4(10, 1, 1, 2), "IGMPv3: INCLUDE filter, 2 sources on port mask 1");
	l = nth(OMCID_IOC_GPE_IPV4_MC_PORT_ADD, 0);
	expect(l && get_be32(l->b + 16) == IP4(224, 0, 0, 22), "IGMPv3: 224.0.0.22 forwarded up");
	/* two clients EXCLUDE {S1, S2} and EXCLUDE {S2, S3} of one group: the group blocks only S2 (RFC 3376 intersection) */
	ig[8] = 2; set_be16(ig + 10, 2);
	set_be32(ig + 12, IP4(232, 9, 9, 9)); set_be32(ig + 16, IP4(10, 1, 1, 1)); set_be32(ig + 20, IP4(10, 1, 1, 2));
	n = mk_igmp(f, 0, true, 0, 0, IP4(192, 168, 1, 20), IP4(224, 0, 0, 22), ig, 24);
	(void)omci_mcc_rx(&ctx, f, n);
	set_be32(ig + 16, IP4(10, 1, 1, 2)); set_be32(ig + 20, IP4(10, 1, 1, 3));
	n = mk_igmp(f, 0, true, 0, 0, IP4(192, 168, 1, 21), IP4(224, 0, 0, 22), ig, 24);
	(void)omci_mcc_rx(&ctx, f, n);
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 2);
	expect(l && get_be32(l->b + 20) == IP4(232, 9, 9, 9) && lw(l, 24) == 0 && lw(l, 28) == 1 && get_be32(l->b + 36) == IP4(10, 1, 1, 2),
	       "IGMPv3: two EXCLUDE clients -> the filter excludes their common source only");
	ig[8] = 1; set_be16(ig + 10, 2);
	set_be32(ig + 12, IP4(232, 1, 1, 1)); set_be32(ig + 16, IP4(10, 1, 1, 1)); set_be32(ig + 20, IP4(10, 1, 1, 2));
	/*@ a record that runs past the message: OMCID-FIX(igmp payload len) drops it */
	set_be16(ig + 10, 3);
	n = mk_igmp(f, 0, true, 0, 0, IP4(192, 168, 1, 20), IP4(224, 0, 0, 22), ig, 24);
	expect(omci_mcc_rx(&ctx, f, n) == 0, "IGMPv3: a record past the message end drops the report");
	/* ALLOW without sources -> the record is refused -> the packet dropped */
	ig[8] = 5; set_be16(ig + 10, 0);
	n = mk_igmp(f, 0, true, 0, 0, IP4(192, 168, 1, 20), IP4(224, 0, 0, 22), ig, 12 + 4);
	expect(omci_mcc_rx(&ctx, f, n) == 0, "IGMPv3: ALLOW with no source drops");
}
OMCID_UTEST(t_mcc_igmpv3);

/* an MLD frame: exception header (port, up), Ethernet, IPv6 (hop-by-hop router alert 0 + PadN), the ICMPv6 message `m` (n
 * bytes, the IPv6 payload length counting n) followed by `extra` stale bytes in the frame */
static u32 mk_mld(u8 *f, u8 port, bool up, const u8 *dst16, const u8 *m, u32 n, u32 extra)
{
	u8 *e, *ip;
	memset(f, 0, 2048);
	f[1] = (u8)(port << 6);
	f[3] = (u8)((up ? 0x00 : 0x80) | 0x20 | 23);
	f[7] = 12;
	e = f + 8;
	set_be16(e + 12, 0x86dd);
	ip = e + 14;
	ip[0] = 0x60; ip[6] = 0; ip[7] = 1;
	set_be16(ip + 4, (u16)(8 + n));
	ip[8] = 0xfe; ip[9] = 0x80; ip[23] = 0x20;
	memcpy(ip + 24, dst16, 16);
	ip[40] = 58; ip[41] = 0; ip[42] = 5; ip[43] = 2; ip[46] = 1;
	memcpy(ip + 48, m, n + extra);
	return 8 + 14 + 48 + n + extra;
}

/* the same frame for another group's test (omcid_test.h) */ /*@ W1150 */
u32 omcid_test_mld_frame(u8 *f, u8 port, bool up, const u8 *dst16, const u8 *m, u32 n)
{
	return mk_mld(f, port, up, dst16, m, n, 0);
}

/* an MLDv2 report of one record (type rt, no source) for the group grp16 */
static u32 mldv2(u8 *f, u8 port, u8 rt, const u8 *grp16)
{
	static const u8 dst[16] = { 0xff, 0x02, [15] = 0x16 };
	u8 m[28];
	memset(m, 0, sizeof m);
	m[0] = 143; set_be16(m + 6, 1);
	m[8] = rt;
	memcpy(m + 12, grp16, 16);
	return mk_mld(f, port, true, dst, m, 28, 0);
}

static void t_mcc_mld(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	static const u8 grp[16] = { 0xff, 0x3e, [15] = 0x42 }, all[16] = { 0xff, 0x02, [15] = 0x01 };
	const struct mlog *l;
	u8 m[26];
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	n = mldv2(f, 0, 4, grp);
	expect(omci_mcc_rx(&ctx, f, n) == 1, "MLDv2 join via hop-by-hop router alert");
	l = nth(OMCID_IOC_GPE_IPV6_MC_FILTER_ADD, 0);
	expect(l && l->size == 204 && lw(l, 12) == 1 && l->b[20] == 0xff && l->b[21] == 0x3e && l->b[35] == 0x42 && lw(l, 36) == 0,
	       "MLDv2: IPv6 filter (204 B) for ff3e::42, EXCLUDE");
	l = nth(OMCID_IOC_GPE_IPV6_MC_PORT_ADD, 0);
	expect(l && l->size == 32 && lw(l, 0) == 2 && l->b[16] == 0xff && l->b[17] == 0x02 && l->b[31] == 0x16,
	       "MLDv2: ff02::16 forwarded up (32-B port entry)");
	/* an MLDv1 query (24 B) is version 4 (OMCID-FIX mld query version): GMI = 2 x 125 s + MRD 1 s. Two stale bytes follow
	 * the message (QRV 7, QQIC 1 where an MLDv2 query keeps them) — read as MLDv2 the GMI would be 7 s + 1 s. */
	memset(m, 0, sizeof m);
	m[0] = 130; set_be16(m + 4, 1000);
	m[24] = 7; m[25] = 1;
	n = mk_mld(f, 0, false, all, m, 24, 2);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && omci_mcc_next_due_ms() == (s64)(1000 + 251000), "MLDv1 query: 2 x 125 s + 1 s");
}
OMCID_UTEST(t_mcc_mld);

/*@ OMCID-FIX(mld ext header step) — REVIEW_UNTRUSTED_INPUT F5: stock's step (u8)((len + 1) << 3) is 0 for a length byte of 31
 * (63, …, 255) and its walk spins for ever (zeb loop @0x430d74, its own MCC thread); ours, on the daemon's one loop, would stop
 * OMCI too. Ours uses the RFC 8200 length ((len + 1) × 8, never 0) and drops a header that runs past the frame; a valid chain
 * is walked to the MLD message. With the (u8) step restored the first case never returns. */
static void t_mcc_ext_step0(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	static const u8 dst[16] = { 0xff, 0x02, [15] = 0x16 };
	u8 m[28];
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	memset(m, 0, sizeof m);
	m[0] = 143;
	/* destination options (60) after the hop-by-hop, length 31: the walk's step is 0 */
	n = mk_mld(f, 0, true, dst, m, 28, 0);
	f[8 + 14 + 40] = 60; f[8 + 14 + 42] = 0; f[8 + 14 + 43] = 0;   /* HBH: next header 60, no router alert */
	f[8 + 14 + 48] = 60; f[8 + 14 + 49] = 31;                    /* the 60 header: next 60, length 31 */
	expect(omci_mcc_rx(&ctx, f, n) == 0, "IPv6 ext header length 31 (step 0) in the walk: dropped, the call returns");
	f[8 + 14 + 49] = 255;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "IPv6 ext header length 255 (step 0): dropped");
	/* the hop-by-hop header itself with length 31 */
	n = mk_mld(f, 0, true, dst, m, 28, 0);
	f[8 + 14 + 41] = 31;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "hop-by-hop length 31 (step 0): dropped");
	/* control: length 30 (248 B) runs past this frame too: dropped, returns */
	n = mk_mld(f, 0, true, dst, m, 28, 0);
	f[8 + 14 + 40] = 60; f[8 + 14 + 42] = 0; f[8 + 14 + 43] = 0;
	f[8 + 14 + 48] = 60; f[8 + 14 + 49] = 30;
	expect(omci_mcc_rx(&ctx, f, n) == 0, "control: a 248-byte header past the frame: dropped, returns");
	/* a VALID chain: hop-by-hop (no router alert) -> destination options (length 0 = 8 B) -> ICMPv6 (58): the walk reaches the
	 * MLDv2 report and it is processed (the destination-options header shifts the message by 8 bytes) */
	{
		static const u8 grp[16] = { 0xff, 0x3e, [15] = 0x43 };
		u8 *ip;
		memset(m, 0, sizeof m);
		m[0] = 143; set_be16(m + 6, 1); m[8] = 4; memcpy(m + 12, grp, 16);
		n = mk_mld(f, 0, true, dst, m, 28, 0);
		ip = f + 8 + 14;
		memmove(ip + 56, ip + 48, 28);               /* the MLD message moves 8 bytes down */
		ip[40] = 60; ip[42] = 0; ip[43] = 0;            /* HBH: next header 60, no router alert */
		memset(ip + 48, 0, 8); ip[48] = 58; ip[49] = 0;   /* destination options: next 58, length 0 (8 B) */
		set_be16(ip + 4, (u16)(16 + 28));
		n += 8;
		expect(omci_mcc_rx(&ctx, f, n) == 1, "a valid HBH -> destination options -> MLDv2 chain is walked and processed");
	}
}
OMCID_UTEST(t_mcc_ext_step0);

static void t_mcc_restricted(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	u8 row[24], got[24], c[2];
	u32 n;
	mfix(&ctx, &mib);
	mk_sub(&ctx, &mib, 0, 0, 0);
	(void)mib_me_create(&mib, 311, 0x0102, NULL);
	acl_row(row, 0x40, 1, 0, 0, IP4(239, 1, 1, 0), IP4(239, 1, 1, 255), 4000);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK, "restricted: DACL 239.1.1.0/24, ibw 4000");
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 30), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 1, "restricted: an allowed join passes");
	set_be16(c, omci_attr_bit(3));
	expect(act(&ctx, &mib, OMCI_ACT_GET, 311, 0x0102, c, 2) == OMCI_MR_OK && get_be32(rsp_buf + 11) == 1, "311: join counter 1");
	set_be16(c, omci_attr_bit(2));
	expect(act(&ctx, &mib, OMCI_ACT_GET, 311, 0x0102, c, 2) == OMCI_MR_OK && get_be32(rsp_buf + 11) == 4000, "311: current BW = 4000");
	expect(tbl_size(&ctx, &mib, 311, 0x0102, 5) == 24, "311: one IPv4 active group");
	expect(tbl_rows(&ctx, &mib, 311, 0x0102, 5, got, 24) == 0 && get_be32(got + 6) == IP4(239, 1, 1, 5) && get_be32(got + 10) == 4000 &&
	       get_be32(got + 14) == IP4(192, 168, 1, 30) && get_be32(got + 2) == 0 && got[22] == 0 && got[23] == 0,
	       "311: row {vlan 0, no source (EXCLUDE), 239.1.1.5, 4000, client, 0} (OMCID-FIX agl reserved)");
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 30), IP4(239, 9, 9, 9), IP4(239, 9, 9, 9));
	expect(omci_mcc_rx(&ctx, f, n) == 0 && mcc_port_groups(1) == 1, "restricted: an unlisted group is dropped");
	mib_me_find(&mib, 309, 1)->data[MOP_D_UNAUTH] = 1;
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 1, "restricted: unauthorised-join pass -> re-injected, no group");
	/* the DACL row removed: its groups go (OMCID-FIX acl fwd rem client) */
	acl_row(row, 0x80, 1, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && mcc_port_groups(1) == 0,
	       "restricted: deleting the DACL row removes its group");
}
OMCID_UTEST(t_mcc_restricted);

static void t_mcc_rate_limit(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	u32 n;
	mfix(&ctx, &mib);
	mk_sub(&ctx, &mib, 0, 1, 1);           /* rate 1 / s, unauthorised joins pass */
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 30), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 1, "rate: the first report passes");
	expect(omci_mcc_rx(&ctx, f, n) == 0, "rate: a second within the second is dropped");
	M.now += 1001;
	expect(omci_mcc_rx(&ctx, f, n) == 1, "rate: the window restarts after 1 s");
}
OMCID_UTEST(t_mcc_rate_limit);

static void t_mc_sacl_static(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 row[24];
	const struct mlog *l;
	mfix(&ctx, &mib);
	mk_sub(&ctx, &mib, 0, 0, 0);
	acl_row(row, 0x40, 1, 0, 0, IP4(232, 0, 0, 1), IP4(232, 0, 0, 3), 0);
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK && mcc_port_groups(1) == 0,
	       "SACL: a SACL row alone creates no flow (the 310 refresh does)");
	M.now += 1000;
	omci_mcc_tick(&ctx);
	expect(mcc_port_groups(1) == 3, "SACL: the 1-s refresh applies 232.0.0.1..3 as static flows");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0);
	expect(l && lw(l, 24) == 0 && lw(l, 12) == 2 && get_be32(l->b + 20) == IP4(232, 0, 0, 1), "SACL: an EXCLUDE (any source) filter on LAN 1");
	acl_row(row, 0x80, 1, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK && mcc_port_groups(1) == 0,
	       "SACL: deleting the row removes the static groups");
}
OMCID_UTEST(t_mc_sacl_static);

static void t_mc_reset(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	u32 n, us = 99;
	mfix(&ctx, &mib);
	mk_sub(&ctx, &mib, 1, 0, 1);
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 30), IP4(239, 1, 1, 5), IP4(239, 1, 1, 5));
	(void)omci_mcc_rx(&ctx, f, n);
	(void)omci_api_ani_exception_meter_rate_update(&ctx, 60);
	expect(mcc_port_groups(1) == 1 && omci_api_ext_vlan_idx_get(&ctx, 0x01350102u, 0, &us) == 0, "reset: set up");
	M.n = 0;
	expect(act(&ctx, &mib, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0) == OMCI_MR_OK, "reset: MIB reset");
	expect(mcc_port_groups(1) == 0 && count_cmd(OMCID_IOC_GPE_IPV4_MC_PORT_DELETE) == 1, "reset: groups removed from the hardware");
	expect(!(evw(us, EV_OFF_W1) >> 31), "reset: the MC ext-VLAN entry deleted");
	expect(M.meter.cir == 320000, "reset: the ANI exception meter restored");
	expect(!omci_mcast_msc(0x0102) && !omci_mcast_mop(1), "reset: the ME state dropped");
}
OMCID_UTEST(t_mc_reset);

/* the bridge group's TP type 6 leg and the VLAN group's association type 6 (maps 22 + 19) */
static void t_mc_legs(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	mfix(&ctx, &mib);
	(void)omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGE, 0x0001, 2);
	ctx.api.bridge[2].valid = 1;
	ctx.api.bridge[2].learning_ind = 1;   /* the bridge learns: only the TP 6 leg turns it off */
	(void)omci_qos_map_explicit(&ctx, QOS_MAP_GEMCTP, 0x0201, (4000u << 16) | 12u);
	M.cap.bind[0].gem_port_id = 4000; M.cap.bind[0].gpix = 12; M.cap.nbind = 1;
	expect(omci_api_mac_bridge_port_config_data_update(&ctx, 0x0301, 0x0001, 1, 6, 0x0501, 0xffff, 0xffff, 0, 1, 0) == 0 &&
	       count_cmd(OMCID_IOC_GPE_GEM_PORT_SET) == 0, "bridge tp 6: no map-22 entry -> \"CTP missing\", nothing set");
	(void)omci_api_multicast_gem_interworking_tp_update(&ctx, 0x0501, 0x0201);
	expect(omci_api_mac_bridge_port_config_data_update(&ctx, 0x0302, 0x0001, 1, 6, 0x0501, 0xffff, 0xffff, 0, 1, 0) == 0 &&
	       count_cmd(OMCID_IOC_GPE_GEM_PORT_SET) == 1 && M.gem_set.gem_port_id == 4000 && M.gem_set.gem_port_is_mc == 1,
	       "bridge tp 6: GEM port 4000 set multicast");
	{
		u32 bp = 0;
		(void)omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0302, &bp);
		expect(rowget(&M.cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TP_TYPE) == 3 &&
		       rowget(&M.cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TP_POINTER) == 12 &&
		       rowget(&M.cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_LEARNING_EN) == 0,
		       "bridge tp 6: the port points at gpix 12, learning off");
	}
	expect(omci_api_ext_vlan_cfg_data_update(&ctx, 6, 0x0401, 0x0501, 0x8100, 0x8100, (const u8 *)"\0\0\0\0\0\0\0\0\0\0\0\0"
						 "\0\0\0\0\0\0\0\0\0\0\0\0", 0) == 0 &&
	       rowget(&M.cap, OMCID_GPE_TBL_US_GEM_PORT, 12, USG_EXT_VLAN_ENABLE) == 1,
	       "VLAN assoc 6: the multicast IWTP resolves through maps 22 + 19 to gpix 12");
}
OMCID_UTEST(t_mc_legs);

/* a 65531 profile: its SACL's IPv4 range (OMCID-FIX emop range ipv4) and its IPv6 DACL match (OMCID-FIX emop ipv6 range msb) */
static u8 emop_row(struct omci_ctx *ctx, struct mib *mib, u8 attr, u8 part, u16 key, const u8 *addr16, u16 vid)
{
	u8 row[30];
	memset(row, 0, 30);
	row[0] = (u8)(0x40 | (part << 4) | ((key >> 8) & 1)); row[1] = (u8)key;
	if (part == 0)
		set_be16(row + 4, vid);
	else if (addr16)
		memcpy(row + 2, addr16, 16);
	return set_row(ctx, mib, 65531, 1, attr, row, 30);
}

static void t_mc_65531_flows(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	u8 c[32], s4[16] = { [15] = 0 }, e4[16] = { [15] = 0 };
	static const u8 lo6[16] = { 0xff, 0x3e, [12] = 0, 0, 0, 0x00 }, hi6[16] = { 0xff, 0x3e, [15] = 0xff };
	static const u8 in6[16] = { 0xff, 0x3e, [15] = 0x42 }, other6[16] = { 0xff, 0x3f, [15] = 0x42 };
	u32 n;
	mfix(&ctx, &mib);
	bench(&ctx, &mib);
	omcid_omcc_version_set(0xA1);
	(void)omci_api_ani_exception_meter_create(&ctx);
	mop_content(c, 17, 0, 0, 0, 0, 0);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 65531, 1, c, 14) == OMCI_MR_OK, "65531 flows: profile (MLDv2)");
	expect(mk_msc(&ctx, &mib, 0x0102, 1, 0, 0, 0) == OMCI_MR_OK, "65531 flows: subscriber on LAN 1");
	set_be32(s4 + 12, IP4(232, 0, 0, 1));
	set_be32(e4 + 12, IP4(232, 0, 0, 2));
	expect(emop_row(&ctx, &mib, 8, 0, 1, NULL, 0) == 0 && emop_row(&ctx, &mib, 8, 1, 1, s4, 0) == 0 &&
	       emop_row(&ctx, &mib, 8, 2, 1, e4, 0) == 0, "65531 flows: SACL 232.0.0.1 - 232.0.0.2");
	M.now += 1000;
	omci_mcc_tick(&ctx);
	expect(mcc_port_groups(1) == 2, "65531 flows: the IPv4 SACL range -> 2 static groups (not 0.0.0.0)");
	expect(emop_row(&ctx, &mib, 7, 0, 2, NULL, 0) == 0 && emop_row(&ctx, &mib, 7, 1, 2, lo6, 0) == 0 &&
	       emop_row(&ctx, &mib, 7, 2, 2, hi6, 0) == 0, "65531 flows: DACL ff3e::0 - ff3e::ff");
	n = mldv2(f, 1, 4, in6);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 3, "65531 flows: ff3e::42 joins");
	n = mldv2(f, 1, 4, other6);
	expect(omci_mcc_rx(&ctx, f, n) == 0 && mcc_port_groups(1) == 3, "65531 flows: ff3f::42 (same low bits) is refused");
	{   /* the TV document's channel test reads the same rows (omci_mcc_acl_covers) — static and dynamic */ /*@ TASKS #750 */
		const struct me *prof = mib_me_find(&mib, 65531, 1);
		static const u8 s1[16] = { 232, 0, 0, 1 }, s3[16] = { 232, 0, 0, 3 };
		expect(prof && omci_mcc_acl_covers(prof, s1) == 1 && omci_mcc_acl_covers(prof, s3) == 0,
		       "tv acl 65531: 232.0.0.1 inside the SACL range, 232.0.0.3 outside");
		expect(prof && omci_mcc_acl_covers(prof, in6) == 1 && omci_mcc_acl_covers(prof, other6) == 0,
		       "tv acl 65531: ff3e::42 inside the DACL range, ff3f::42 outside");
		expect(omci_mcc_acl_covers(NULL, s1) == -1, "tv acl 65531: no profile -> no list");
	}
	omcid_omcc_version_set(0xA0);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 4,
	       "65531 flows: without OMCC 0x300 an MLD report is unrestricted (port_me_get -11)");
}
OMCID_UTEST(t_mc_65531_flows);

/*@ ===================================================================== TASKS #648 (2), W871: the ACL tables have no row bound
 * stock2 mallocs a node per row key with no limit (309 @0x41d6ba / @0x41d5ca, 65531 @0x41e3de) and a Get's copy of rows x 24 B
 * (@0x41d1b4); ours grows each list (and a large copy) in omcid_rows.h's mappings under the memory floor. sudo's CIG / Nokia OLT
 * sent 446 DACL rows (keys 0-474) and the 64-node pool refused 382 of them (result 3). Every check here is named "309 rows" /
 * "65531 rows" (the mutants' group). */
static long mem_kb_val;
static long fake_mem_kb(void *user) { (void)user; return mem_kb_val; }
static u32 grp_of(u32 k) { return 0xE0002701u + k; }   /* sudo's rows: key k -> 224.0.39.(1 + k), one group per row */

/* every byte of a table attribute through extended Get-Next chunks (1963 B each) into out; the bytes read */
static u32 tbl_all(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u8 attr, u8 *out, u32 cap)
{
	u32 got = 0;
	for (u16 seq = 0; got < cap; seq++) {
		u8 c[4];
		struct omci_msg r;
		set_be16(c, omci_attr_bit(attr));
		set_be16(c + 2, seq);
		if (act_ext(ctx, mib, OMCI_ACT_GET_NEXT, cls, inst, c, 4, &r) != 0 || r.content_len < 4)
			break;
		if (got + (r.content_len - 3u) > cap)
			break;
		memcpy(out + got, r.content + 3, r.content_len - 3u);
		got += r.content_len - 3u;
	}
	return got;
}

static void t_mc_309_rows(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048], all[16384];
	u8 row[24];
	u32 nok = 0, n, base, cap, refused0, bad = 0;
	u8 r65 = 255;
	const struct omci_mop_inst *in;
	struct omcid_mer *rec;
	mfix(&ctx, &mib);
	omcid_rows_mem_set(NULL, NULL);
	mk_sub(&ctx, &mib, 0, 0, 0);
	(void)mib_me_create(&mib, 311, 0x0102, NULL);
	base = (u32)omcid_rows_mapped();
	for (u32 k = 0; k < 446; k++) {
		u8 rc;
		acl_row(row, 0x40, (u16)k, 99, 0, grp_of(k), grp_of(k), 0x00652a70u);
		rc = set_row(&ctx, &mib, 309, 1, 7, row, 24);
		nok += rc == OMCI_MR_OK;
		if (k == 64)
			r65 = rc;
	}
	in = omci_mcast_mop(1);
	expect(r65 == OMCI_MR_OK, "309 rows: DACL row 65 (key 64) accepted — the old 64-node pool refused it with 3");
	expect(nok == 446 && in && in->nd == 446 && in->rows_d == 446,
	       "309 rows: 446 DACL rows (sudo's OLT's count) accepted, 446 nodes / 446 rows held");
	expect(in && in->dmem.bytes >= 446u * sizeof(struct omci_mop_node) && omcid_rows_mapped() == base + in->dmem.bytes,
	       "309 rows: the DACL lives in one mapping of at least 446 nodes, counted by the store");
	expect(tbl_size(&ctx, &mib, 309, 1, 7) == 446u * 24u, "309 rows: Get DACL -> 446 x 24 = 10,704 B (the copy past 4,096 B)");
	n = tbl_all(&ctx, &mib, 309, 1, 7, all, 446u * 24u);
	for (u32 k = 0; k < 446 && n == 446u * 24u; k++) {
		const u8 *g = all + 24u * k;
		bad += !((u16)((g[0] & 0x3fu) << 8 | g[1]) == k && get_be16(g + 4) == 99 && get_be32(g + 10) == grp_of(k) &&
			 get_be32(g + 14) == grp_of(k) && get_be32(g + 18) == 0x00652a70u && g[22] == 0 && g[23] == 0);
	}
	expect(n == 446u * 24u && bad == 0, "309 rows: extended Get-Next returns all 446 rows in key order, as set");
	rec = omcid_mer_scratch();
	expect(omcid_mer_collect(&ctx, &mib, 309, 1, 0, 0xFFFFu, true, rec) == 0, "309 rows: the dump collects the ME");
	for (u32 i = 0; i < rec->nattr; i++)
		if (rec->at[i].n == 7)
			expect(rec->at[i].kind == OMCID_MER_ROWS && rec->at[i].tlen == 446u * 24u,
			       "309 rows: the dump's DACL holds all 446 rows (OMCID-FIX(dump table bytes))");
	/*@ W935: the record's table bytes are per ME. Until W935 each collect appended to the record for the daemon's life, so the
	 * 7th read of this 10,704-B DACL (6 x 10,704 = 64,224 of 65,536 used) answered "table get error" — sudo's MIB page */
	{
		u32 full = 0;
		for (u32 k = 0; k < 12; k++) {
			bool ok = omcid_mer_collect(&ctx, &mib, 309, 1, 0, 0xFFFFu, true, rec) == 0 && rec->tlen == 446u * 24u;
			for (u32 i = 0; ok && i < rec->nattr; i++)
				if (rec->at[i].n == 7)
					ok = rec->at[i].kind == OMCID_MER_ROWS && rec->at[i].toff == 0 && rec->at[i].tlen == 446u * 24u;
			full += ok;
		}
		expect(full == 12, "309 rows: 12 reads in a row (128 KiB of rows) each hold all 446 rows from the record's start (W935)");
	}
	/* a join of the group of row 300 (key 299) from LAN 1: the ACL row is there, the group is joined */
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 30), grp_of(299), grp_of(299));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(1) == 1,
	       "309 rows: a join of row 300's group (224.0.40.44) passes the DACL and is held");
	n = igmp2(f, 0x16, 1, IP4(192, 168, 1, 30), grp_of(500), grp_of(500));
	expect(omci_mcc_rx(&ctx, f, n) == 0 && mcc_port_groups(1) == 1, "309 rows: a group no row lists is still refused");
	/* THE MEMORY FLOOR: fill the mapping, then a growth under OMNG_MEM_FLOOR_KB + its size is refused like stock2's failed malloc */
	cap = in->dmem.bytes / (u32)sizeof(struct omci_mop_node);
	for (u32 k = in->nd; k < cap; k++) {
		acl_row(row, 0x40, (u16)k, 99, 0, grp_of(k), grp_of(k), 0);
		(void)set_row(&ctx, &mib, 309, 1, 7, row, 24);
	}
	expect(in->nd == cap && in->nd < OMCID_MOP_KEYS, "309 rows: the DACL filled to its mapping's capacity (no growth yet)");
	refused0 = omcid_rows_refused();
	omcid_rows_mem_set(fake_mem_kb, NULL);
	mem_kb_val = (long)OMNG_MEM_FLOOR_KB;
	acl_row(row, 0x40, (u16)cap, 99, 0, grp_of(cap), grp_of(cap), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_PARAM_ERR && in->nd == cap && omcid_rows_refused() == refused0 + 1u,
	       "309 rows: under the floor (MemAvailable = OMNG_MEM_FLOOR_KB) the next row is refused (3), nothing held");
	acl_row(row, 0x40, 5, 77, 0, grp_of(5), grp_of(5), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && get_be16(in->d[5].part[0] + 4) == 77,
	       "309 rows: under the floor a row of an existing key still replaces (no growth)");
	mem_kb_val = -1;
	acl_row(row, 0x40, (u16)cap, 99, 0, grp_of(cap), grp_of(cap), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && in->nd == cap + 1u,
	       "309 rows: MemAvailable unreadable -> admitted (stock2's malloc asks nothing either)");
	mem_kb_val = (long)OMNG_MEM_FLOOR_KB + 64L * 1024L;
	acl_row(row, 0x40, (u16)(cap + 1u), 99, 0, grp_of(cap + 1u), grp_of(cap + 1u), 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && in->nd == cap + 2u,
	       "309 rows: above the floor + the growth -> admitted");
	omcid_rows_mem_set(NULL, NULL);
	/* the memory given back: Clear (0xC0) unmaps the DACL; a delete of a list's last row unmaps the SACL */
	n = in->dmem.bytes;
	base = (u32)omcid_rows_mapped();
	acl_row(row, 0xc0, 0, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 7, row, 24) == OMCI_MR_OK && in->nd == 0 && in->dmem.bytes == 0 && !in->d &&
	       omcid_rows_mapped() == base - n && mcc_port_groups(1) == 0,
	       "309 rows: Clear empties the DACL, removes its group and gives the mapping back");
	acl_row(row, 0x40, 3, 0, 0, IP4(232, 0, 0, 1), IP4(232, 0, 0, 1), 0);
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK && in->ns == 1 && in->smem.bytes > 0, "309 rows: a SACL row mapped");
	acl_row(row, 0x80, 3, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK && in->ns == 0 && in->smem.bytes == 0 && !in->s,
	       "309 rows: deleting the SACL's last row gives its mapping back");
	acl_row(row, 0x40, 7, 0, 0, IP4(239, 0, 0, 1), IP4(239, 0, 0, 1), 0);
	(void)set_row(&ctx, &mib, 309, 1, 7, row, 24);
	base = (u32)omcid_rows_mapped();
	n = in->dmem.bytes;
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 309, 1, NULL, 0) == OMCI_MR_OK && !omci_mcast_mop(1) &&
	       omcid_rows_mapped() == base - n, "309 rows: deleting the ME gives its lists' mappings back");
	omci_tbl_copy_reset();
}
OMCID_UTEST(t_mc_309_rows);

/* 65531: 600 rows of keys 0..599 — the 9-bit key wraps at 512, so the list holds 512 nodes (the key space bounds the table) */
static void t_mc_65531_rows(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 c[64], row[30];
	u32 nok = 0;
	const struct omci_emop_inst *in;
	mfix(&ctx, &mib);
	omcid_rows_mem_set(NULL, NULL);
	(void)omci_api_ani_exception_meter_create(&ctx);
	mop_content(c, 2, 0, 0, 0, 0, 0);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 65531, 7, c, 14) == OMCI_MR_OK, "65531 rows: create");
	for (u32 k = 0; k < 600; k++) {
		memset(row, 0, 30);
		row[0] = (u8)(0x40 | ((k >> 8) & 1u)); row[1] = (u8)k; row[28] = (u8)(k >> 8); row[29] = (u8)k;
		nok += set_row(&ctx, &mib, 65531, 7, 7, row, 30) == OMCI_MR_OK;
	}
	in = omci_mcast_emop(7);
	expect(nok == 600 && in && in->nd == OMCID_EMOP_KEYS && in->d[64].part[0][28] == 2 && in->d[64].part[0][29] == 64 &&
	       in->d[100].part[0][28] == 0 && in->d[100].part[0][29] == 100 && in->d[511].part[0][28] == 1,
	       "65531 rows: 600 rows accepted; keys 512..599 replace keys 0..87 (key 576 in node 64) — 512 nodes, row 65 held");
	expect(tbl_size(&ctx, &mib, 65531, 7, 7) == OMCID_EMOP_KEYS * 120u, "65531 rows: Get DACL -> 512 x 120 = 61,440 B");
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 65531, 7, NULL, 0) == OMCI_MR_OK && !omci_mcast_emop(7), "65531 rows: delete");
	omci_tbl_copy_reset();
}
OMCID_UTEST(t_mc_65531_rows);

/*@ =========================================================== W874 (TASKS #648 (4)): the multicast group's other pools
 * stock2 mallocs each ME's internal data (281 60 B, 309 52 B, 65531, 310 36 B) and one node per table row (281 IPv4 20 B /
 * IPv6 32 B, 310 28 B) with no count limit; ours had static pools of 8 instances per class, 64 / 32 address rows per ME 281 and
 * 16 package rows per ME 310. Each check here is named "w874 mc" (the mutants' group, cli_mutants.py). */
static void t_w874_mc_inst(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 c[32];
	u32 ok281 = 0, ok309 = 0, ok65531 = 0, ok310 = 0;
	mfix(&ctx, &mib);
	omcid_rows_mem_set(NULL, NULL);
	bench(&ctx, &mib);
	(void)omci_api_ani_exception_meter_create(&ctx);
	for (u16 k = 0; k < OMCID_MC_INST_BASE + 4u; k++) {
		struct me *ctp = mib_me_create(&mib, 268, (u16)(0x0201 + k), NULL);
		if (ctp)
			set_be16(ctp->data, (u16)(0x0fa0 + k));
		memset(c, 0, sizeof c);
		set_be16(c, (u16)(0x0201 + k));
		ok281 += act(&ctx, &mib, OMCI_ACT_CREATE, 281, (u16)(0x0501 + k), c, 11) == OMCI_MR_OK;
		ok309 += mk_mop(&ctx, &mib, (u16)(0x0011 + k), 2, 0, 0, 0, 0) == OMCI_MR_OK;
		mop_content(c, 2, 0, 0, 0, 0, 0);
		ok65531 += act(&ctx, &mib, OMCI_ACT_CREATE, 65531, (u16)(0x0031 + k), c, 14) == OMCI_MR_OK;
		mk_bp47(&mib, (u16)(0x0111 + k), 0x0001, 1, 0x0101);
		ok310 += mk_msc(&ctx, &mib, (u16)(0x0111 + k), (u16)(0x0011 + k), 0, 0, 0) == OMCI_MR_OK;
	}
	expect(ok281 == OMCID_MC_INST_BASE + 4u && omci_mcast_mgi(0x0501 + OMCID_MC_INST_BASE) && omci_mcast_mgi(0x0501 + 11),
	       "w874 mc: 12 ME 281 instances (the 9th past the old 8) created, each with its state");
	expect(ok309 == OMCID_MC_INST_BASE + 4u && omci_mcast_mop(0x0011 + OMCID_MC_INST_BASE) && omci_mcast_mop(0x0011 + 11),
	       "w874 mc: 12 ME 309 instances created");
	expect(ok65531 == OMCID_MC_INST_BASE + 4u && omci_mcast_emop(0x0031 + OMCID_MC_INST_BASE) && omci_mcast_emop(0x0031 + 11),
	       "w874 mc: 12 ME 65531 instances created");
	expect(ok310 == OMCID_MC_INST_BASE + 4u && omci_mcast_msc(0x0111 + OMCID_MC_INST_BASE) &&
	       omci_mcast_msc(0x0111 + 11)->lan == 0, "w874 mc: 12 ME 310 instances created, the 12th on LAN 0 (its TP 0x0101)");
	{
		u32 m22 = 0;
		expect(omci_mcast_map22_get(0x0501 + 11, &m22) == 0 && m22 == 0x0201 + 11,
		       "w874 mc: map 22 holds the 12th multicast IWTP (the cap was 32 then 33rd failed; now 256)");
	}
	/* the memory floor: a 13th of each refused like stock2's failed malloc of its internal data (-4 -> the Create's 6) once the
	 * static part is full and a chunk would cross the floor; MemAvailable unreadable -> admitted */
	omcid_rows_mem_set(fake_mem_kb, NULL);
	mem_kb_val = 0;
	{
		u32 made = 0;
		u8 rc = OMCI_MR_OK;
		u16 k;
		for (k = 0; k < 400 && rc == OMCI_MR_OK; k++)   /* the held chunk fills, then the next one would cross the floor */
			if ((rc = mk_mop(&ctx, &mib, (u16)(0x0100 + k), 2, 0, 0, 0, 0)) == OMCI_MR_OK)
				made++;
		expect(rc == OMCI_MR_DEVICE_BUSY && !mib_me_find(&mib, 309, (u16)(0x0100 + k - 1u)) && made > 0,
		       "w874 mc: under the floor the 309 Create past the held chunk answers 6 (stock2's -4), no ME left");
	}
	omcid_rows_mem_set(NULL, NULL);
	mem_kb_val = -1;
	/* 0xffff: stock2's 281 init answers -12 -> 3 (was 1) */
	memset(c, 0, sizeof c);
	set_be16(c, 0x0201);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 281, 0xffff, c, 11) == OMCI_MR_PARAM_ERR, "w874 mc: ME 281 instance 0xffff -> 3 (-12)");
	mib_init(&mib);   /* the MIB build gives every grown instance chunk back */
	expect(!omci_mcast_mop(0x0011 + 11) && !omci_mcast_msc(0x0111 + 11), "w874 mc: a MIB build drops every instance");
	omci_tbl_copy_reset();
}
OMCID_UTEST(t_w874_mc_inst);

static void t_w874_mc_rows(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *ctp;
	u8 c[64], row[24];
	static u8 all[8192];
	u32 ok4 = 0, ok6 = 0, okp = 0, n, bad = 0;
	const struct omci_mgi_inst *g;
	const struct omci_msc_inst *ms;
	mfix(&ctx, &mib);
	omcid_rows_mem_set(NULL, NULL);
	ctx.omcc_mask = 0x200u;   /* OMCC 0xA2: 310's attribute 6 (and 281's IPv6 table) are OMCC-gated (t_mc_310) */
	ctp = mib_me_create(&mib, 268, 0x0201, NULL);
	set_be16(ctp->data, 0x0fa0);
	memset(c, 0, sizeof c);
	set_be16(c, 0x0201);
	expect(act(&ctx, &mib, OMCI_ACT_CREATE, 281, 0x0501, c, 11) == OMCI_MR_OK, "w874 mc: 281 create");
	/* 400 IPv4 rows (secondary index k): the old pool held 64; 400 x 12 = 4,800 B is past the static 4,096-B copy */
	for (u32 k = 0; k < 400; k++) {
		set_be16(c, 0x0080); set_be16(c + 2, 0x0fa0); set_be16(c + 4, (u16)k);
		set_be32(c + 6, IP4(239, 1, (u8)k, 0)); set_be32(c + 10, IP4(239, 1, (u8)k, 255));
		ok4 += act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_OK;
	}
	/* 50 IPv6 rows (Set-table, secondary index k): the old pool held 32 */
	for (u32 k = 0; k < 50; k++) {
		memset(row, 0, 24);
		set_be16(row, 0x0fa0); set_be16(row + 2, (u16)k); set_be32(row + 4, 1); set_be32(row + 8, 9); row[12] = 0xff; row[13] = 0x3e;
		set_be16(c, 0x0040); memcpy(c + 2, row, 24);
		ok6 += act_ext(&ctx, &mib, OMCI_ACT_SET_TABLE, 281, 0x0501, c, 26, &r) == OMCI_MR_OK;
	}
	g = omci_mcast_mgi(0x0501);
	expect(ok4 == 400 && g && g->n4 == 400, "w874 mc: 281 holds 400 IPv4 rows (row 65 past the old 64)");
	expect(ok6 == 50 && g && g->n6 == 50, "w874 mc: 281 holds 50 IPv6 rows (row 33 past the old 32)");
	{
		u32 g0 = count_cmd(OMCID_IOC_GPE_GEM_PORT_GET);
		expect(tbl_size(&ctx, &mib, 281, 0x0501, 9) == 4800u, "w874 mc: Get attr 9 -> 400 x 12 = 4,800 B (the copy past 4,096 B)");
		expect(count_cmd(OMCID_IOC_GPE_GEM_PORT_GET) == g0,
		       "w874 mc: a Get of a 281 TABLE attribute runs no attribute getter (no op-state GEM_PORT_GET, stock2's table path)");
	}
	{   /*@ the MIB-upload snapshot runs every getter of every ME (stock2 me_data_read @0x40b9c6): 281's op-state read once */
		u32 g0 = count_cmd(OMCID_IOC_GPE_GEM_PORT_GET);
		(void)mib_copy_ex(&ctx, &mib);
		expect(count_cmd(OMCID_IOC_GPE_GEM_PORT_GET) == g0 + 1u,
		       "w874 mc: the MIB upload reads ME 281's op-state (attribute 6's get handler @0x41bed0), as stock2's");
	}
	expect(tbl_size(&ctx, &mib, 281, 0x0501, 10) == 1200u, "w874 mc: Get attr 10 -> 50 x 24 = 1,200 B");
	n = tbl_all(&ctx, &mib, 281, 0x0501, 9, all, 4800u);
	for (u32 k = 0; k < 400 && n == 4800u; k++)
		bad += !(get_be16(all + 12 * k) == 0x0fa0 && get_be16(all + 12 * k + 2) == k && get_be32(all + 12 * k + 4) == IP4(239, 1, (u8)k, 0));
	expect(n == 4800u && bad == 0, "w874 mc: every IPv4 row read back in list order, as set");
	/* the delete of (GEM, index 64) leaves 99; the IPv6 table cleared row by row gives its mapping back */
	set_be16(c, 0x0080); set_be16(c + 2, 0x0fa0); set_be16(c + 4, 64); set_be32(c + 6, 0); set_be32(c + 10, 0);
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_OK && g->n4 == 399, "w874 mc: a 281 IPv4 delete -> 399 rows");
	for (u32 k = 0; k < 50; k++) {
		memset(row, 0, 24);
		set_be16(row, 0x0fa0); set_be16(row + 2, (u16)k);
		set_be16(c, 0x0040); memcpy(c + 2, row, 24);
		(void)act_ext(&ctx, &mib, OMCI_ACT_SET_TABLE, 281, 0x0501, c, 26, &r);
	}
	expect(g->n6 == 0 && g->v6mem.bytes == 0 && !g->v6, "w874 mc: the IPv6 list emptied gives its mapping back");
	/* the floor: a new IPv4 row needing a growth is refused (3), an existing key still replaces */
	omcid_rows_mem_set(fake_mem_kb, NULL);
	mem_kb_val = (long)OMNG_MEM_FLOOR_KB;
	for (u32 k = 400; k < 4000 && g->n4 * 12u < g->v4mem.bytes; k++) {   /* fill the mapping first */
		set_be16(c, 0x0080); set_be16(c + 2, 0x0fa0); set_be16(c + 4, (u16)k);
		set_be32(c + 6, IP4(239, 2, 0, 0)); set_be32(c + 10, IP4(239, 2, 0, 1));
		(void)act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14);
	}
	n = g->n4;
	set_be16(c + 4, 9000); set_be32(c + 6, IP4(239, 3, 0, 0)); set_be32(c + 10, IP4(239, 3, 0, 1));
	expect(act(&ctx, &mib, OMCI_ACT_SET, 281, 0x0501, c, 14) == OMCI_MR_PARAM_ERR && g->n4 == n,
	       "w874 mc: under the floor the 281 row past the mapping is refused (3), nothing held");
	omcid_rows_mem_set(NULL, NULL);
	expect(act(&ctx, &mib, OMCI_ACT_DELETE, 281, 0x0501, NULL, 0) == OMCI_MR_OK && !omci_mcast_mgi(0x0501),
	       "w874 mc: 281 delete");
	/* 310: 300 package rows (keys 0..299) — the old pool held 16; Get = 300 x 20 = 6,000 B, past the static 4,096-B copy */
	mk_sub(&ctx, &mib, 0, 0, 0);
	for (u32 k = 0; k < 300; k++) {
		memset(c, 0, sizeof c);
		set_be16(c, 0x0400);
		c[2] = (u8)(0x40 | ((k >> 8) & 3)); c[3] = (u8)k;   /* set, key k */
		set_be16(c + 4, (u16)(100 + k)); set_be16(c + 6, 4); set_be32(c + 8, 1000); set_be16(c + 12, 0x0001);
		okp += act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_OK;
	}
	ms = omci_mcast_msc(0x0102);
	expect(okp == 300 && ms && ms->n == 300, "w874 mc: 310 holds 300 package rows (row 17 past the old 16)");
	expect(tbl_size(&ctx, &mib, 310, 0x0102, 6) == 6000u, "w874 mc: Get 310 attr 6 -> 300 x 20 = 6,000 B (the copy past 4,096 B)");
	n = tbl_all(&ctx, &mib, 310, 0x0102, 6, all, 6000u);
	bad = 0;
	for (u32 k = 0; k < 300 && n == 6000u; k++)
		bad += !((u16)((all[20 * k] & 3u) << 8 | all[20 * k + 1]) == k && get_be16(all + 20 * k + 2) == 100 + k);
	expect(n == 6000u && bad == 0, "w874 mc: every package row read back, as set");
	memset(c, 0, sizeof c);
	set_be16(c, 0x0400); c[2] = 0xc0;
	expect(act_ext(&ctx, &mib, OMCI_ACT_SET, 310, 0x0102, c, 22, &r) == OMCI_MR_OK && ms->n == 0 && ms->pkgmem.bytes == 0,
	       "w874 mc: 310 Clear empties the table and gives its mapping back");
	omci_tbl_copy_reset();
}
OMCID_UTEST(t_w874_mc_rows);

/* the MCC's entities: a SACL range of 300 addresses -> 300 static groups on the port (stock2: a malloc'd group per address; ours
 * had 256 groups) */
static void t_w874_mcc_groups(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 row[24];
	mfix(&ctx, &mib);
	omcid_rows_mem_set(NULL, NULL);
	mk_sub(&ctx, &mib, 0, 0, 0);
	acl_row(row, 0x40, 1, 0, 0, IP4(232, 0, 0, 1), IP4(232, 0, 1, 44), 0);   /* 300 addresses */
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK, "w874 mc: a SACL row of 300 addresses");
	M.now += 1000;
	omci_mcc_tick(&ctx);
	expect(mcc_port_groups(1) == 300, "w874 mc: the refresh applies all 300 static groups (the 257th past the old pool)");
	{   /* ME 311 on the same bridge port: its IPv4 active group list is 300 x 24 = 7,200 B — past the static 4,096-B copy */
		u8 c1 = 0;
		expect(act(&ctx, &mib, OMCI_ACT_CREATE, 311, 0x0102, &c1, 1) == OMCI_MR_OK &&
		       tbl_size(&ctx, &mib, 311, 0x0102, 5) == 300u * 24u,
		       "w874 mc: ME 311's active group list of the port: 300 x 24 = 7,200 B (msm_need)");
	}
	acl_row(row, 0x80, 1, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 1, 8, row, 24) == OMCI_MR_OK && mcc_port_groups(1) == 0,
	       "w874 mc: deleting the row removes the 300 groups");
	omci_tbl_copy_reset();
}
OMCID_UTEST(t_w874_mcc_groups);

/*@ =========================================================== W1138 (TASKS #728): sudo's r677 multicast provisioning, a join
 * The OLT's own frames from tester_logs/2026-11-06_r677_sudo_nokia/run-omci_trace.scrubbed.txt (#442-#590; the Nokia ISAM at
 * OMCC 0xA0): the UNI bridge port 0x0101 (TP type 1 -> LAN 0) and the multicast one 0x110a (TP type 6 -> ME 281 0x0001 -> CTP
 * 0x07ff, GEM port 2047) on bridge 0x0101; ME 309 0x0101 IGMPv3, US TCI 0 / control 0, rate 15, DS control 1, unauthorised
 * joins forwarded (attr 15 = 1), its DACL rows as recorded (GEM 2047, ANI VID 99, any source, one group each); ME 310 0x0101
 * {max 22 groups, 25,500,000 B/s, enforced} whose default profile the OLT then sets to 0 and whose three package rows (UNI VID
 * 100 / 0 / 4096) all name 0x0101 (#558-#565). ME 281's IPv4 address table (#444) is masked in every report of his — the
 * variants below are what the code does with each kind of row. An ALCL OLT puts the MCC in VLAN-UNAWARE mode, so the filter
 * row's FID is 0 (an OLT of another vendor: AWARE, the FID of the DACL row's ANI VID 99 — case d). Expected values by hand from the MCC's steps (omcid_mcc.c
 * rec_process: profile -> whitelist -> restrict -> ME 281 table -> flow / group -> filter row). */
static const char *const nokia_dacl[] = {   /*@ trace #570-#588: the first ten rows as sent */
	"400007ff006300000000e0002701e000270100652a700000", "400107ff006300000000e0002702e000270200652a700000",
	"400207ff006300000000e0002703e000270300652a700000", "400307ff006300000000e0002704e000270400652a700000",
	"400407ff006300000000e0002706e000270600652a700000", "400507ff006300000000e0002707e000270700652a700000",
	"400607ff006300000000e0002708e000270800652a700000", "400707ff006300000000e0002709e000270900652a700000",
	"400807ff006300000000e000270ee000270e00652a700000", "400907ff006300000000e0002715e000271500652a700000",
};
static const char *const nokia_pkg[] = {    /*@ trace #560 / #562 / #564: UNI VID 100, 0, 4096 -> MOP 0x0101 */
	"4000006400000000000001010000000000000000", "4001000000000000000001010000000000000000",
	"4002100000000000000001010000000000000000",
};
static void nokia_hex(u8 *out, const char *h, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		unsigned v = 0;
		(void)sscanf(h + 2 * i, "%2x", &v);
		out[i] = (u8)v;
	}
}
/* an IGMPv3 report of one record (type rt, no source) for grp, from LAN `port`, untagged; cvid 0 = no client VID in the
 * exception header (p_cvid -> 4096) */
static u32 igmp3(u8 *f, u8 port, u16 cvid, u8 rt, u32 grp)
{
	u8 ig[16];
	memset(ig, 0, sizeof ig);
	ig[0] = 0x22; set_be16(ig + 6, 1);
	ig[8] = rt; set_be32(ig + 12, grp);
	return mk_igmp(f, port, true, cvid, 0, IP4(192, 168, 1, 2), IP4(224, 0, 0, 22), ig, 16);
}
static void nokia_r677_ex(struct omci_ctx *ctx, struct mib *mib, bool pkg_rows)
{
	struct me *ctp;
	u8 c[32], row[24];
	(void)omci_map_explicit(ctx, OMCI_MAP_MACBRIDGE, 0x0101, 0);
	mk_bp47(mib, 0x0101, 0x0101, 1, 0x0101);
	ctp = mib_me_create(mib, 268, 0x07ff, NULL);
	if (ctp)
		set_be16(ctp->data, 2047);
	memset(c, 0, sizeof c);
	set_be16(c, 0x07ff);
	expect(act(ctx, mib, OMCI_ACT_CREATE, 281, 0x0001, c, 11) == OMCI_MR_OK, "nokia r677: ME 281 0x0001 on CTP 0x07ff (#442)");
	mk_bp47(mib, 0x110a, 0x0101, 6, 0x0001);
	(void)omci_api_ani_exception_meter_create(ctx);
	omcid_test_olt_row(mib, "ALCL", NULL);   /*@ his OLT-G vendor (masked in the trace; corpus_labels.json: ALCL) — the MCC's
						     * VLAN mode is UNAWARE for an ALCL OLT (mop_create_common, stock2 @0x41ce6c) */
	mop_content(c, 3, 0, 0, 15, 0, 0);
	expect(act(ctx, mib, OMCI_ACT_CREATE, 309, 0x0101, c, 26) == OMCI_MR_OK, "nokia r677: ME 309 0x0101 IGMPv3 (#462)");
	c[0] = 0x00; c[1] = 0x02; c[2] = 1;                       /*@ attr 15 = 1 (#466) */
	(void)act(ctx, mib, OMCI_ACT_SET, 309, 0x0101, c, 3);
	c[0] = 0x00; c[1] = 0x01; c[2] = 1; c[3] = 0; c[4] = 0;   /* attr 16 = 01 0000 */ /*@ #546 */
	(void)act(ctx, mib, OMCI_ACT_SET, 309, 0x0101, c, 5);
	for (u32 i = 0; i < ARRAY_LEN(nokia_dacl); i++) {
		nokia_hex(row, nokia_dacl[i], 24);
		expect(set_row(ctx, mib, 309, 0x0101, 7, row, 24) == OMCI_MR_OK, "nokia r677: a recorded DACL row");
	}
	expect(mk_msc(ctx, mib, 0x0101, 0x0101, 22, 25500000u, 1) == OMCI_MR_OK, "nokia r677: ME 310 0x0101 (#468)");
	c[0] = 0x40; c[1] = 0x00; c[2] = 0; c[3] = 0;              /* attr 2 = 0x0000 */ /*@ #558 */
	(void)act(ctx, mib, OMCI_ACT_SET, 310, 0x0101, c, 4);
	for (u32 i = 0; pkg_rows && i < ARRAY_LEN(nokia_pkg); i++) {
		nokia_hex(row, nokia_pkg[i], 20);
		expect(set_row(ctx, mib, 310, 0x0101, 6, row, 20) == OMCI_MR_OK, "nokia r677: a recorded service package row");
	}
	c[0] = 0;
	(void)act(ctx, mib, OMCI_ACT_CREATE, 311, 0x0101, c, 1);
}
static void nokia_r677(struct omci_ctx *ctx, struct mib *mib) { nokia_r677_ex(ctx, mib, true); }
/*@ the IPv4 address table row of ME 281 0x0001 (#444's shape: GEM port, secondary index, range) */
static u8 mgi_row(struct omci_ctx *ctx, struct mib *mib, u16 gem, u16 sec, u32 start, u32 stop)
{
	u8 c[14];
	set_be16(c, 0x0080); set_be16(c + 2, gem); set_be16(c + 4, sec); set_be32(c + 6, start); set_be32(c + 10, stop);
	return act(ctx, mib, OMCI_ACT_SET, 281, 0x0001, c, 14);
}
static void t_mcc_nokia_r677(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	const struct mlog *l;
	u32 n;
	/* (a) no ME 281 address row: an untagged join of a listed channel — no client VID (4096) and VID 100 alike */
	for (u32 v = 0; v < 2; v++) {
		u16 cvid = v ? 100 : 0;
		char nm[160];
		mfix(&ctx, &mib);
		nokia_r677(&ctx, &mib);
		M.n = 0;
		n = igmp3(f, 0, cvid, 4, IP4(224, 0, 39, 1));          /* CHANGE_TO_EXCLUDE {} = join */
		snprintf(nm, sizeof nm, "nokia r677: an IGMPv3 join of 224.0.39.1 (client VID %s) holds the group on LAN 0",
			 v ? "100" : "none");
		expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1, nm);
		l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0);
		snprintf(nm, sizeof nm, "nokia r677: ... and writes its filter row {fid 0, bridge 0, port map 1, 224.0.39.1, EXCLUDE "
			 "none} (client VID %s)", v ? "100" : "none");
		expect(l && lw(l, 4) == 0 && lw(l, 8) == 0 && lw(l, 12) == 1 && get_be32(l->b + 20) == IP4(224, 0, 39, 1) &&
		       lw(l, 24) == 0 && lw(l, 28) == 0, nm);
		/*@ the read-out (meg / me.get / the agent / the logger's MIB) of ME 311 shows the core's counters LIVE, as stock2's
		 * me_data_read runs the record's attribute 2 / 3 / 4 get hooks (W1138) — no OLT Get of 311 has run here */
		if (v == 0) {
			static u8 d[OMCID_ME_DATA_MAX];
			struct me *msm = mib_me_find(&mib, 311, 0x0101);
			if (msm)
				omcid_me_data_read(&ctx, &mib, msm, d);
			expect(msm && get_be32(d + MSM_D_JOINS) == 1 && get_be32(d + MSM_D_CURBW) == 0x00652a70u &&
			       get_be32(msm->data + MSM_D_JOINS) == 0,
			       "nokia r677: the read-out of ME 311 shows join counter 1 and the group's imputed bandwidth, live (the "
			       "stored copy still 0: no OLT Get)");
		}
		/* a group the DACL does not list: unauthorised, forwarded to the OLT (attr 15 = 1), no group */
		n = igmp3(f, 0, cvid, 4, IP4(239, 1, 2, 3));
		expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1,
		       "nokia r677: an unlisted group is re-injected (unauthorised joins forwarded) and holds no group");
	}
	/* (b) a whole-range ME 281 row on GEM 2047 restricts nothing the DACL allows */
	mfix(&ctx, &mib);
	nokia_r677(&ctx, &mib);
	expect(mgi_row(&ctx, &mib, 2047, 0, IP4(224, 0, 0, 0), IP4(239, 255, 255, 255)) == OMCI_MR_OK,
	       "nokia r677: ME 281 row {GEM 2047, 224.0.0.0 - 239.255.255.255}");
	n = igmp3(f, 0, 0, 4, IP4(224, 0, 39, 2));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1 && count_cmd(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD) == 1,
	       "nokia r677: with the whole-range ME 281 row the join holds its group and writes the filter row");
	/* (c) an ME 281 row whose range or GEM port does not cover the channel: the record is skipped SILENTLY — the report is
	 * still re-injected (no unauthorised / discarded record), no group, no filter row: from outside, a join that reached
	 * the core looks like one that never came */
	mfix(&ctx, &mib);
	nokia_r677(&ctx, &mib);
	(void)mgi_row(&ctx, &mib, 4095, 0, IP4(224, 0, 0, 0), IP4(239, 255, 255, 255));
	n = igmp3(f, 0, 0, 4, IP4(224, 0, 39, 3));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 0 && count_cmd(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD) == 0,
	       "nokia r677: an ME 281 row on another GEM port -> the join is re-injected, no group, no filter row");
	/*@ (e) stock2's shape of the same session: at its OMCC 160 it refuses the three attribute-6 Sets (9, omcid_exec_diff on
	 * this recording: frames 278-280), so ME 310 has no package row and its default profile is the 0x0000 the OLT set —
	 * no profile: the record fails (-11, rec_process) and the report is NOT re-injected (stock2 mcc_pkt_receive's "packet
	 * process failed"): on this line stock2 drops every join at the stick, the OLT never sees one. Ours keeps the rows
	 * (OMCID-FIX(me310 a6 at any omcc), case a). */
	mfix(&ctx, &mib);
	nokia_r677_ex(&ctx, &mib, false);
	n = igmp3(f, 0, 0, 4, IP4(224, 0, 39, 5));
	expect(omci_mcc_rx(&ctx, f, n) == 0 && mcc_port_groups(0) == 0 && M.sent == 0,
	       "nokia r677, stock2's shape (no package row, default profile 0): the join is dropped, not re-injected, no group");
	/* (d) the same provisioning from a non-ALCL OLT: VLAN-AWARE, the filter row in the FID of VID 99 (the fake: VID + 16) */
	mfix(&ctx, &mib);
	nokia_r677(&ctx, &mib);
	omcid_test_olt_row(&mib, "\0\0\0\0", NULL);
	(void)omci_mcc_vlan_mode_set(&ctx, OMCI_MCC_VLAN_AWARE);   /* what mop_create_common picks for a non-ALCL OLT with DACL rows */
	n = igmp3(f, 0, 0, 4, IP4(224, 0, 39, 4));
	expect(omci_mcc_rx(&ctx, f, n) == 1 && (l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0)) != NULL && lw(l, 4) == 99u + 16u,
	       "nokia r677 (non-ALCL OLT): VLAN-aware, the filter row in the FID of the DACL's ANI VID 99");
}
OMCID_UTEST(t_mcc_nokia_r677);

/*@ ============================================ W1451 TV (OMCID-FIX(mcc unaware without dacl)): MEO's PTIN profile, a router join
 * The OLT's own provisioning from tester_logs/2026-12-04_r696_notjones/run-omci_trace.scrubbed.txt (#663-#1014; the same
 * multicast set-up as his r679 session, 2026-11-10_r679_notjones_ptin_tv #511-#859): the UNI bridge port 0x0003 (bridge 0x0002,
 * TP type 1 -> PPTP 0x0101, LAN 0); ME 309 0x0003 IGMPv2 created bare, then Set mask 0xf801: immediate leave, upstream TCI 0x0328
 * (VID 808) control 3 (replace the VID), downstream 04 000c (replace the VID with 12); NO dynamic ACL row (attribute 7 never
 * written); ME 310 0x0003 -> 309 0x0003, no limits; the multicast GEM 4095 (CTP / ME 281 0x003a) on bridge port 0xffff of the same
 * bridge, its ME 84 admitting VID 12 only. The OLT is PTIN (not ALCL), IOP mask 0 — his r696 omcid.json. The router's IGMPv2
 * report reaches the core with the outer VID 808 (his r696 tv.json watching[].vid 808: the upstream re-tag 12 -> 808).
 * DATA (his r696 report): the row went under FID(808) (gpe_fidass: 808 alone), the TV on VLAN 12 found none — 18,563,499 frames
 * in, as many discarded at the multicast bridge port. His r679 session ran UNAWARE (IOP 0x01): the row under FID 0, 816,984
 * frames to the router. (a) the rule: no DACL row -> UNAWARE, the row under FID 0 — the r679 calls; (b) a DACL row naming the
 * stream's VLAN 12 -> AWARE, the row in that VLAN's FID; (c) the row cleared -> UNAWARE again. */
static void ptin_808(struct omci_ctx *ctx, struct mib *mib)
{
	struct me *ctp;
	u8 c[32];
	(void)omci_map_explicit(ctx, OMCI_MAP_MACBRIDGE, 0x0002, 1);
	mk_bp47(mib, 0x0003, 0x0002, 1, 0x0101);
	ctp = mib_me_create(mib, 268, 0x003a, NULL);
	if (ctp)
		set_be16(ctp->data, 4095);
	memset(c, 0, sizeof c);
	set_be16(c, 0x003a);
	c[2] = 1;
	expect(act(ctx, mib, OMCI_ACT_CREATE, 281, 0x003a, c, 11) == OMCI_MR_OK, "ptin 808/12: ME 281 0x003a on CTP 0x003a (#991)");
	mk_bp47(mib, 0xffff, 0x0002, 6, 0x003a);
	(void)omci_api_ani_exception_meter_create(ctx);
	omcid_test_olt_row(mib, "PTIN", NULL);
	mop_content(c, 2, 0, 0, 0, 0, 0);
	c[2] = 1;
	expect(act(ctx, mib, OMCI_ACT_CREATE, 309, 0x0003, c, 26) == OMCI_MR_OK, "ptin 808/12: ME 309 0x0003 IGMPv2 (#669)");
	expect(mk_msc(ctx, mib, 0x0003, 0x0003, 0, 0, 0) == OMCI_MR_OK, "ptin 808/12: ME 310 0x0003 (#671)");
	/* #1013: Set 309 mask 0xf801 — attrs 1-5 and 16 */
	c[0] = 0xf8; c[1] = 0x01;
	c[2] = 2; c[3] = 0; c[4] = 1; set_be16(c + 5, 0x0328); c[7] = 3;
	c[8] = 4; set_be16(c + 9, 0x000c);
	expect(act(ctx, mib, OMCI_ACT_SET, 309, 0x0003, c, 11) == OMCI_MR_OK, "ptin 808/12: Set 309 mask 0xf801 (#1013)");
}
static void t_mcc_ptin_808(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	const struct mlog *l;
	u8 row[24], ig[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
	u32 n;
	/* (a) */
	mfix(&ctx, &mib);
	ptin_808(&ctx, &mib);
	expect(M.sce[4] == 1, "ptin 808/12: no dynamic ACL row on a PTIN OLT -> VLAN-unaware MCC (SCE vlan_unaware_l3_mc 1)");
	set_be32(ig + 4, IP4(239, 2, 3, 4));
	n = mk_igmp(f, 0, true, 0, 808, IP4(192, 168, 1, 2), IP4(239, 2, 3, 4), ig, 8);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1, "ptin 808/12: the router's join (outer VID 808) holds the group");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0);
	expect(l && lw(l, 4) == 0,
	       "ptin 808/12: the filter row under FID 0 (r679's call; r696 wrote it under FID(808), which the TV on VLAN 12 never meets)");
	/* (b) */
	mfix(&ctx, &mib);
	ptin_808(&ctx, &mib);
	acl_row(row, 0x40, 1, 12, 0, IP4(239, 0, 0, 0), IP4(239, 255, 255, 255), 0);
	set_be16(row + 2, 4095);
	expect(set_row(&ctx, &mib, 309, 0x0003, 7, row, 24) == OMCI_MR_OK && M.sce[4] == 0,
	       "ptin 808/12: a dynamic ACL row (ANI VID 12) -> VLAN-aware MCC (SCE 0)");
	n = mk_igmp(f, 0, true, 0, 808, IP4(192, 168, 1, 2), IP4(239, 2, 3, 4), ig, 8);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && (l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0)) != NULL && lw(l, 4) == 12u + 16u,
	       "ptin 808/12 with a DACL row: the filter row in the FID of the row's ANI VID 12 (the fake: VID + 16), not 808's");
	/* (c) */
	acl_row(row, 0xc0, 0, 0, 0, 0, 0, 0);
	expect(set_row(&ctx, &mib, 309, 0x0003, 7, row, 24) == OMCI_MR_OK && omci_mcast_mop(3)->nd == 0 && M.sce[4] == 1,
	       "ptin 808/12: the DACL cleared -> VLAN-unaware again");
}
OMCID_UTEST(t_mcc_ptin_808);

/* Owner synthetic DACL (mc_vlan='A[@P]:M') on a Huawei OLT whose ME 309 sends no DACL:
 * mop_owner_dacl() must follow up with mcc_mode_follow(ctx) so MCC switches to VLAN-AWARE and
 * installs the filter row under FID(M), while still respecting IOP mask 0x01 (UNAWARE). */
static void t_mcc_owner_dacl_mode(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static u8 f[2048];
	const struct mlog *l;
	u8 ig[8] = { 0x16, 100, 0, 0, 0, 0, 0, 0 };
	u32 n;

	/* (a) IOP mask 0, HWTC OLT with empty ME 309 DACL + owner mc_vlan 43@4:40 -> VLAN-AWARE, FID(40) */
	mfix(&ctx, &mib);
	omci_mcast_owner_vlan_set(&ctx, &mib, 43, 4, 40);
	ptin_808(&ctx, &mib);
	omcid_test_olt_row(&mib, "HWTC", NULL);
	expect(omci_mcast_mop(3) && omci_mcast_mop(3)->nd == 1 && M.sce[4] == 0 &&
	       omci_mcc_vlan_mode_get() == OMCI_MCC_VLAN_AWARE,
	       "owner dacl A:M (iop=0): synthetic DACL switches MCC to VLAN-AWARE (SCE vlan_unaware_l3_mc 0)");
	set_be32(ig + 4, IP4(239, 49, 1, 2));
	n = mk_igmp(f, 0, true, 0, 43, IP4(192, 168, 1, 2), IP4(239, 49, 1, 2), ig, 8);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && mcc_port_groups(0) == 1,
	       "owner dacl A:M (iop=0): IGMPv2 join accepted");
	l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0);
	expect(l && lw(l, 4) == 40u + 16u,
	       "owner dacl A:M (iop=0): filter row uses FID(40) (fake VID + 16), not FID 0");

	/* (b) IOP mask 0x01 keeps VLAN-UNAWARE even with synthetic DACL -> FID 0 */
	mfix(&ctx, &mib);
	ctx.iop_mask = 0x01u;
	omci_mcast_owner_vlan_set(&ctx, &mib, 43, 4, 40);
	ptin_808(&ctx, &mib);
	expect(omci_mcast_mop(3) && omci_mcast_mop(3)->nd == 1 && M.sce[4] == 1 &&
	       omci_mcc_vlan_mode_get() == OMCI_MCC_VLAN_UNAWARE,
	       "owner dacl A:M (iop=1): IOP mask 0x01 keeps MCC VLAN-UNAWARE (SCE vlan_unaware_l3_mc 1)");
	n = mk_igmp(f, 0, true, 0, 43, IP4(192, 168, 1, 2), IP4(239, 49, 1, 2), ig, 8);
	expect(omci_mcc_rx(&ctx, f, n) == 1 && (l = nth(OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, 0)) != NULL && lw(l, 4) == 0,
	       "owner dacl A:M (iop=1): filter row uses FID 0");

	omci_mcast_owner_vlan_set(&ctx, &mib, 0, -1, 0);
}
OMCID_UTEST(t_mcc_owner_dacl_mode);

#if !defined(__mips__)
/*@ =================================================================== W871: sudo's RECORDED DACL session through OUR ME 309
 * OMCID_MOP_RECORDINGS=<trace>[:<trace>…] (make test-omcid-mop-rows: sudo's scrubbed B trace, port_scoping/tester_logs/
 * 2026-10-22_sudo_cig/, no identity value in it). Every ME 309 attribute-7 Set the OLT sent (its 24-byte row) is paired by TCI
 * with the answer the unit gave on the OLT (r657's omcid, the 64-node pool), then played through OUR ME 309 in the order sent
 * (one profile, created as the OLT did, IGMP version 3, US rate 15). Checks "309 recorded": the recording's refusals are exactly
 * its rows with a key past the 64th distinct one (W868's finding, re-derived from the recording); ours accepts every row; the
 * table read back is every row as sent. One table row per trace on stderr; a trace with no DACL row is BROKEN PROBE (a FAIL
 * here; the make target counts the rows). */
struct mrow { u16 tci; u8 row[24]; int rec; };   /* rec = the recorded result, -1 none */
static struct mrow g_mrows[4096];

static int hexrow(const char *h, u8 *out)
{
	for (u32 i = 0; i < 24; i++) {
		unsigned v;
		if (sscanf(h + 2 * i, "%2x", &v) != 1)
			return -1;
		out[i] = (u8)v;
	}
	return 0;
}

static u32 mop_parse(const char *path, u32 *unpaired, bool *ok)
{
	FILE *f = fopen(path, "r");
	char line[1024];
	u32 n = 0, seq, t, last_seq = 0;
	bool have_last = false, want_row = false;
	unsigned tci;
	*unpaired = 0;
	*ok = f != NULL;
	if (!f)
		return 0;
	while (fgets(line, sizeof line, f)) {
		if (line[0] == '#' && sscanf(line, "#%u t=%us", &seq, &t) == 2) {
			const char *p = strstr(line, "tci=0x");
			want_row = false;
			if (have_last && seq <= last_seq)
				continue;                     /* a record already read (overlapping windows) */
			have_last = true;
			last_seq = seq;
			if (!p || sscanf(p, "tci=0x%x", &tci) != 1 || !strstr(line, "class 309 (Multicast operations profile)"))
				continue;
			if (strstr(line, " down OLT>ONU ") && strstr(line, "Set request") && strstr(line, "mask 0x0200")) {
				want_row = n < ARRAY_LEN(g_mrows);
			} else if (strstr(line, " up ONU>OLT ") && strstr(line, "Set response")) {
				const char *r = strstr(line, " result ");
				for (u32 i = n; i-- > 0;)
					if (g_mrows[i].tci == (u16)tci && g_mrows[i].rec < 0) {
						g_mrows[i].rec = r ? atoi(r + 8) : -1;
						break;
					}
			}
			continue;
		}
		if (want_row) {
			const char *h = strstr(line, "attr 7 Dynamic access control list table = ");
			want_row = false;
			if (h && hexrow(h + strlen("attr 7 Dynamic access control list table = "), g_mrows[n].row) == 0) {
				g_mrows[n].tci = (u16)tci;
				g_mrows[n].rec = -1;
				n++;
			}
		}
	}
	fclose(f);
	for (u32 i = 0; i < n; i++)
		*unpaired += g_mrows[i].rec < 0;
	return n;
}

static void t_mc_309_recorded(void)
{
	const char *list = getenv("OMCID_MOP_RECORDINGS");
	char paths[4096], *save = NULL, nm[400];
	static u8 all[4096u * 24u];
	if (!list || !*list)
		return;
	strlcpy(paths, list, sizeof paths);
	SAY("309 recorded | trace | DACL rows | distinct keys | recorded 0 / 3 / other (unpaired) | recorded refusals = the keys past "
	    "the 64th | ours 0 | Get bytes | read back\n");
	for (char *p = strtok_r(paths, ":", &save); p; p = strtok_r(NULL, ":", &save)) {
		const char *base = strrchr(p, '/') ? strrchr(p, '/') + 1 : p;
		struct mib mib;
		struct omci_ctx ctx;
		u32 n, unp, r0 = 0, r3 = 0, rx = 0, ours = 0, nkeys = 0, got, mism = 0, bad_split = 0;
		static u16 keys[4096];
		bool ok;
		n = mop_parse(p, &unp, &ok);
		snprintf(nm, sizeof nm, "309 recorded: %s opens and holds ME 309 DACL rows with their recorded answers", base);
		expect(ok && n > 0 && unp == 0, nm);
		if (!ok || !n)
			continue;
		mfix(&ctx, &mib);
		omcid_rows_mem_set(NULL, NULL);
		(void)omci_api_ani_exception_meter_create(&ctx);
		expect(mk_mop(&ctx, &mib, 0x0101, 3, 0, 15, 0, 0) == OMCI_MR_OK, "309 recorded: the profile 0x0101 (IGMPv3, rate 15)");
		for (u32 i = 0; i < n; i++) {
			const u8 *row = g_mrows[i].row;
			u16 key = (u16)((row[0] & 0x3fu) << 8 | row[1]);
			u32 k;
			for (k = 0; k < nkeys && keys[k] != key; k++)
				;
			if (k == nkeys)
				keys[nkeys++] = key;
			r0 += g_mrows[i].rec == 0;
			r3 += g_mrows[i].rec == 3;
			rx += g_mrows[i].rec != 0 && g_mrows[i].rec != 3;
			/* the old pool: a row of a key that is not among the first 64 distinct keys was refused */
			bad_split += (g_mrows[i].rec == 3) != (k >= 64u);
			ours += set_row(&ctx, &mib, 309, 0x0101, 7, row, 24) == OMCI_MR_OK;
		}
		got = tbl_size(&ctx, &mib, 309, 0x0101, 7);
		if (got == nkeys * 24u && got <= sizeof all && tbl_all(&ctx, &mib, 309, 0x0101, 7, all, got) == got) {
			/* the table holds each key's LAST row, in the order its key first came; control bits cleared, 22..23 zero */
			for (u32 k = 0; k < nkeys; k++) {
				const u8 *want = NULL, *g = all + 24u * k;
				for (u32 i = 0; i < n; i++)
					if ((u16)((g_mrows[i].row[0] & 0x3fu) << 8 | g_mrows[i].row[1]) == keys[k])
						want = g_mrows[i].row;
				mism += !want || g[0] != (want[0] & 0x3fu) || memcmp(g + 1, want + 1, 21) != 0 || g[22] || g[23];
			}
		} else {
			mism = nkeys ? nkeys : 1u;
		}
		SAY("309 recorded | %s | %u | %u | %u / %u / %u (%u) | %s | %u | %u | %u of %u\n", base, n, nkeys, r0, r3, rx, unp,
		    bad_split == 0 ? "yes" : "NO", ours, got, nkeys - (mism > nkeys ? nkeys : mism), nkeys);
		snprintf(nm, sizeof nm, "309 recorded: %s — the recording refused %u of %u rows (3), exactly the rows whose key is past "
			 "the 64th distinct one (the old 64-node pool)", base, r3, n);
		expect(r3 > 0 && rx == 0 && bad_split == 0, nm);
		snprintf(nm, sizeof nm, "309 recorded: %s — ours accepts all %u rows", base, n);
		expect(ours == n, nm);
		snprintf(nm, sizeof nm, "309 recorded: %s — Get DACL = %u keys x 24 B, every row read back as sent", base, nkeys);
		expect(got == nkeys * 24u && mism == 0, nm);
		(void)act(&ctx, &mib, OMCI_ACT_DELETE, 309, 0x0101, NULL, 0);
		omci_tbl_copy_reset();
	}
}
OMCID_UTEST(t_mc_309_recorded);
#endif
