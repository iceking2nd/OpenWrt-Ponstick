/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_mib.c — the framework layer's tests (TASKS #375 items 1-4): the generated model + fallback classes, the
 * MIB template loader, stock2's MIB reset / LCT / snapshot / upload (baseline + extended), the startup ioctl stream,
 * the option parser, ANI-G's BOSA RMW, the transport helpers.
 *
 * THE STOCK2 REFERENCES (DATA, both tracked fixtures):
 *  · fixtures/mibs/<name>.ini — three of stock2's own templates (unpacked/stock2/rootfs/etc/mibs, byte copies);
 *  · fixtures/stock2_upload_{pptp,veip}.txt — the MIB-upload stream stock2's omcid sent under qemu for the first two
 *    (the omcid_exec_diff harness, phase 1); t_startup_stream embeds that run's startup ioctl rows.
 * Every test builds its own ctx + MIB. Files are read relative to omci-utils-ng/ (make's working directory).
 * Optional corpus: OMCID_STOCK2_MIBS=<stock2 etc/mibs dir> loads EVERY template (else reported SKIPPED, not passed).
 */
#include "omcid_test.h"
#include "omcid_sec.h"
#include "omcid_equip.h"   /* the OMCC store, ANI-G (263) */
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx) */
#include "omcid_uni.h"     /* struct lan_port_cfg_751 (the harness LAN fixture) */
#include "omcid_swimage.h" /* the ME 7 boot snapshot (t_fw_tmpl_inits) */
#include "omcid_misc.h"    /* the ME 65530 env read (t_fw_tmpl_inits) */
#include "omcid_mcast.h"   /* the ANI exception meter (t_fw_mib_reset, t_fw_startup_stream) */
#include "omcid_mcc.h"     /* omci_mcc_init (t_fw_startup_stream) */
#include "omcid_alarm.h"   /* the notification-format latch (t_fw_dispatch_rules) */
#include "str/str.h"
#include "crc32/crc32.h"
#include "io/io.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <dirent.h>

#define FIX "src/omcid/test/fixtures/"

/* ------------------------------------------------------------------------------------------- file helpers */
static long read_file(const char *path, char *buf, u32 cap)
{
#if defined(__mips__)
	return io_read_file(path, buf, cap);
#else
	FILE *f = fopen(path, "rb");
	size_t n;
	if (!f)
		return -1;
	n = fread(buf, 1, cap - 1, f);
	fclose(f);
	buf[n] = 0;
	return (long)n;
#endif
}

static const char *env_get(const char *name)
{
#if defined(__mips__)
	return getenv(name);
#else
	return getenv(name);
#endif
}

/* ------------------------------------------------------------------------------------------- the recording shim
 * dev_issue_fd: records {fd, cmd, size, request bytes}; answers READ-direction requests like the harness's fake device
 * (zeros) plus its fixtures (capability 256 256 1 0 88 2594 4; portmap {4, 0 1 2 3}); optional state for SCE constants,
 * the TX status slope, a meter id, a line-enable answer and one injected failure. */
struct rec_ev { int fd; u32 cmd, size; u8 buf[256]; bool null_data; };
struct rec {
	u32 n, total;
	struct rec_ev ev[768];
	u16 slope;
	u32 meter_id;
	u32 line_enable;
	bool sce_state;
	u32 sce[44];
	u32 fail_cmd;
	int fail_rc;
	u32 hooks;
	u8 nports;          /* the port map's LAN ports (0 = the harness's 4) */
	char hook_what[4][12];
	u16 hook_cls[4], hook_inst[4];
};

static int rec_issue(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	struct rec *r = (struct rec *)ctx->dev_user;
	if (r->n < ARRAY_LEN(r->ev)) {
		struct rec_ev *e = &r->ev[r->n++];
		u32 k = size > sizeof e->buf ? (u32)sizeof e->buf : size;
		e->fd = fd;
		e->cmd = cmd;
		e->size = size;
		e->null_data = data == NULL;
		memset(e->buf, 0, sizeof e->buf);
		if (data && k)
			memcpy(e->buf, data, k);
	}
	r->total++;
	if (r->fail_cmd && cmd == r->fail_cmd)
		return r->fail_rc;
	if (data && size && ((cmd >> 29) & 2u)) {          /* a READ direction: the driver writes the reply */
		u32 *w = (u32 *)data;
		u8 *b = (u8 *)data;
		u32 in0 = size >= 4 ? w[0] : 0;                  /* an _IOWR's input index */
		memset(data, 0, size);
		if (cmd == OMCID_IOC_GPE_CAPABILITY_GET) {
			w[0] = 256; w[1] = 256; w[2] = 1; w[3] = 0; w[4] = 88; w[5] = 2594; w[6] = 4;
		} else if (cmd == OMCID_IOC_ONU_PORTMAP_GET) {
			b[0] = r->nports ? r->nports : 4;
			for (u8 i = 0; i < b[0] && i < 11; i++)
				b[1 + i] = i;
		} else if (cmd == OMCID_IOC_BOSA_TX_STATUS_GET) {
			b[14] = (u8)(r->slope >> 8); b[15] = (u8)r->slope;
		} else if (cmd == OMCID_IOC_GPE_METER_CREATE) {
			w[0] = r->meter_id;
		} else if (cmd == OMCID_IOC_ONU_LINE_ENABLE_GET) {
			w[0] = r->line_enable;
		} else if (cmd == OMCID_IOC_GPE_SCE_CONSTANTS_GET && r->sce_state) {
			memcpy(data, r->sce, sizeof r->sce);
		} else if (cmd == OMCID_IOC_LAN_PORT_CFG_GET && in0 == 0 && size >= sizeof(struct lan_port_cfg_751)) {
			/*@ the harness's port-0 fixture = stock2's `onu lanpcg 0` on the spare (omcid_exec_diff.py IOR_FIXTURES):
			 * zeros = "not configured" and stock2 hides ME 11 0x0101 */
			struct lan_port_cfg_751 *l = (struct lan_port_cfg_751 *)data;
			l->index = 0; l->uni_port_en = 1; l->mdio_dev_addr = -1; l->gmux_mode = 4; l->mode = 15;
			l->duplex_mode = 1; l->flow_control_mode = 4; l->speed_mode = 5; l->max_frame_size = 2000;
			l->lpi_enable = 1; l->autoneg_mode = 3;
		} else if (cmd == OMCID_IOC_GPE_METER_CFG_GET) {
			for (u32 i = 1; i < 7; i++)
				w[i] = 0x100 + i;
		}
	}
	if (cmd == OMCID_IOC_GPE_SCE_CONSTANTS_SET && r->sce_state && data)
		memcpy(r->sce, data, sizeof r->sce);
	return 0;
}

static int rec_issue_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return rec_issue(ctx, OMCID_FD_ONU, cmd, data, size);
}

static int rec_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return rec_issue(ctx, OMCID_FD_OPTIC, cmd, data, size);
}

static void rec_hook(struct omci_ctx *ctx, const char *what, u16 class_id, u16 instance)
{
	struct rec *r = (struct rec *)ctx->dev_user;
	if (r->hooks < 4) {
		strlcpy(r->hook_what[r->hooks], what, sizeof r->hook_what[0]);
		r->hook_cls[r->hooks] = class_id;
		r->hook_inst[r->hooks] = instance;
	}
	r->hooks++;
}

/* a ctx wired to the recorder with stock2's run defaults; omcc as -o, lct as -g (0xFF none) */
static void rec_ctx(struct omci_ctx *ctx, struct mib *mib, struct rec *r, u32 omcc, u8 lct)
{
	memset(ctx, 0, sizeof *ctx);
	memset(r, 0, sizeof *r);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
	ctx->mib = mib;
	ctx->dev_issue = rec_issue_onu;
	ctx->dev_issue_optic = rec_issue_optic;
	ctx->dev_issue_fd = rec_issue;
	ctx->dev_user = r;
	omcid_run_defaults(ctx);
	omcid_omcc_set(ctx, omcc);
	ctx->run.lct_port = lct;
	ctx->run.hook = rec_hook;
}

/* the template a test loads at every MIB rebuild (ctx->run.tmpl_load) */
static const char *g_tmpl;
static u32 g_tmpl_len;
static struct omcid_mibfile_res g_tmpl_res;
static int tmpl_from_text(struct omci_ctx *ctx, struct mib *mib)
{
	return omcid_mibfile_load(ctx, mib, g_tmpl, g_tmpl_len, &g_tmpl_res);
}

static char g_file[65536];
static bool load_fixture(const char *name)
{
	char path[160];
	long n;
	snprintf(path, sizeof path, FIX "%s", name);
	n = read_file(path, g_file, sizeof g_file);
	expect(n > 0, "fixture file readable (run from omci-utils-ng/)");
	g_tmpl = g_file;
	g_tmpl_len = n > 0 ? (u32)n : 0;
	return n > 0;
}

/* one baseline request through msg_handle into *r; returns the response length */
static int req_b(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen,
		 u8 *rsp, struct omci_msg *r)
{
	u8 req[OMCI_BASELINE_LEN];
	int n;
	mk_req(req, tci, action, cls, inst, c, clen);
	n = msg_handle(ctx, mib, req, OMCI_BASELINE_LEN, rsp, OMCI_FRAME_MAX);
	if (n > 0)
		(void)omci_parse(rsp, (u32)n, r);
	return n;
}

/* an extended (0x0B) request with a MIC */
static int req_x(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst, const u8 *c, u16 clen,
		 u8 *rsp, struct omci_msg *r)
{
	u8 req[64];
	u32 crc;
	int n;
	memset(req, 0, sizeof req);
	set_be16(req, tci);
	req[2] = (u8)(action | OMCI_MT_AR);
	req[3] = OMCI_DEV_EXTENDED;
	set_be16(req + 4, cls);
	set_be16(req + 6, inst);
	set_be16(req + 8, clen);
	if (clen)
		memcpy(req + 10, c, clen);
	crc = crc32_aal5(req, 10u + clen);
	req[10 + clen] = (u8)(crc >> 24); req[11 + clen] = (u8)(crc >> 16);
	req[12 + clen] = (u8)(crc >> 8); req[13 + clen] = (u8)crc;
	n = msg_handle(ctx, mib, req, 14u + clen, rsp, OMCI_FRAME_MAX);
	if (n > 0)
		(void)omci_parse(rsp, (u32)n, r);
	return n;
}

/* ======================================================================== the model + fallback classes (item 2) */
/* the first model class that is STILL a fallback (no group registers it) whose stock2 action slots include every bit of
 * `need` and none of `none` (bit a = action a): handler groups keep landing, so the fallback tests never name a class */
static const struct omcid_model_class *fb_pick(u32 need, u32 none)
{
	for (u32 i = 0; i < omcid_model_nclasses; i++) {
		const struct omcid_model_class *mc = &omcid_model_classes[i];
		if (omci_me_class_find(mc->class_id) || (mc->stock_actions & need) != need || (mc->stock_actions & none))
			continue;
		if ((need & (1u << OMCI_ACT_CREATE)) && !(mc->fallback->attrs[0].writable && (mc->fallback->sbc_mask & 0x8000u)))
			continue;   /* the CRUD test writes attribute 1: it must be set-by-create and writable */
		return mc;
	}
	return NULL;
}

static void t_fw_model(void)
{
	u32 sorted = 1, cum = 1, sizes = 1;
	static struct mib m;
	expect(omcid_model_nclasses == 99, "model: 99 classes (stock2's distinct class set)");
	for (u32 i = 1; i < omcid_model_nclasses; i++)
		sorted &= omcid_model_classes[i - 1].class_id < omcid_model_classes[i].class_id;
	expect(sorted, "model: sorted by class id");
	for (u32 i = 0; i < omcid_model_nclasses; i++) {
		const struct omcid_model_class *mc = &omcid_model_classes[i];
		const struct me_class *fb = mc->fallback;
		u32 off = 0, sum = 0;
		for (u8 a = 0; a < fb->nattr; a++) {
			cum &= fb->attrs[a].offset == off && fb->attrs[a].number == mc->attrs[a].n &&
			       fb->attrs[a].size == mc->attrs[a].size;
			off += fb->attrs[a].size;
			sum += mc->attrs[a].size;
		}
		sizes &= sum == mc->data_size && fb->data_size == mc->data_size && mc->data_size <= OMCID_ME_DATA_MAX;
		expect(omcid_model_find(mc->class_id) == mc, "model: find() returns the class");
	}
	expect(cum, "fallback: attribute offsets are the cumulative sizes, numbers/sizes = the model");
	expect(sizes, "model: attribute sizes sum to stock2's data size (<= 376)");
	expect(omcid_model_find(999) == NULL && omcid_class_resolve(999) == NULL, "model: 999 is not a stock2 class");
	expect(omcid_class_resolve(262) == omci_me_class_find(262) && omcid_class_resolve(262) != NULL,
	       "resolve: a group's class wins (262 T-CONT, group 1)");
	{
		const struct omcid_model_class *fb = fb_pick(0x350u, 0);
		expect(fb && omcid_class_resolve(fb->class_id) == fb->fallback, "resolve: a class no group has falls back to the model");
	}
	expect(omcid_vendor_class_order_n == 100 && omcid_vendor_class_order[12] == 157 && omcid_vendor_class_order[50] == 157,
	       "stock2 class-table order: 100 entries, 157 listed twice");
	mib_init(&m);
	expect(m.nclass >= omcid_model_nclasses, "MIB: every model class registered");
	{
		const struct omcid_model_class *fb = fb_pick(0x350u, 0);
		expect(fb && mib_class_lookup(&m, fb->class_id) == fb->fallback, "MIB: a class no group has is registered as its fallback");
	}
	expect(mib_class_lookup(&m, 45) == omci_me_class_find(45), "MIB: 45 registered as group 2's class");
}

/* every handler group's class agrees with the model: attribute set, sizes, R/W, data size, and — for a class with a Create
 * handler — the set-by-create mask. KNOWN disagreements (reported to the orchestrator; not this file's to fix) are
 * tolerated at EXACTLY the recorded value, so any other disagreement, or a different wrong value, still fails:
 *   133 (equip)     attr 11 "Shedding status" writable 0; stock2's record has W (model prop 0x01b) — a Set of it is
 *                   answered 9 (attribute failed) where stock2 accepts it. */
static const struct { u16 cls; char what; u8 attr; u16 have, want; } group_known[] = {
	{ 133, 'W', 11, 0, 1 },
};

static bool group_known_ok(u16 cls, char what, u8 attr, u16 have, u16 want)
{
	for (u32 i = 0; i < ARRAY_LEN(group_known); i++)
		if (group_known[i].cls == cls && group_known[i].what == what && group_known[i].attr == attr &&
		    group_known[i].have == have && group_known[i].want == want) {
			SAY("  class %u: %c%u %#x vs the model's %#x — KNOWN, reported\n", cls, what, attr, have, want);
			return true;
		}
	SAY("  class %u: %c%u %#x vs the model's %#x\n", cls, what, attr, have, want);
	return false;
}

static void t_fw_group_consistency(void)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->nclasses; i++) {
			const struct me_class *c = grp->classes[i];
			const struct omcid_model_class *mc = omcid_model_find(c->class_id);
			bool ok = mc != NULL;
			u16 sbc = 0, sum = 0;
			if (c->class_id == OMCID_ME_ENHANCED_SEC_CTRL) {
				/* ME 332 is a later-G.988 class gated by omci_psk, absent from stock2's model. */
				expect(!mc, "group class == model: ME 332 has no stock2 model record");
				continue;
			}
			if (c->persona_gated) {
				/* a persona capability is a class stock2 lacks — no model record by design (its layout is the OEM's) */ /*@ W1303 */
				expect(!mc, "group class == model: a persona capability has no stock2 model record");
				continue;
			}
			if (ok) {
				ok = c->nattr == mc->nattr;
				for (u8 a = 0; ok && a < c->nattr; a++) {
					const struct me_attr *at = &c->attrs[a];
					const struct omcid_model_attr *ma = omcid_model_attr(mc, at->number);
					bool r = (ma->prop & OMCID_AP_RD) != 0, w = (ma->prop & OMCID_AP_WR) != 0;
					ok = ma && ma->size == at->size;
					/* a TABLE attribute's R too: the Get (the table framework's included) reads the MODEL's word
					 * (omcid_attr_shown), so a group's word is held equal to it here and nowhere else */
					if (ok && (at->readable != 0) != r)
						ok = group_known_ok(c->class_id, 'R', at->number, at->readable, r);
					if (ok && (at->writable != 0) != w)
						ok = group_known_ok(c->class_id, 'W', at->number, at->writable, w);
					if (ma && (ma->prop & OMCID_AP_SBC))
						sbc |= (u16)(0x8000u >> (at->number - 1));
					sum = (u16)(sum + at->size);
				}
				ok = ok && c->data_size == mc->data_size && sum == mc->data_size;
				if (ok && c->actions[OMCI_ACT_CREATE] && c->sbc_mask != sbc)
					ok = group_known_ok(c->class_id, 'S', 0, c->sbc_mask, sbc);
			}
			if (!ok)
				SAY("  class %u (%s, group %s) disagrees with the model\n", c->class_id, c->name, grp->name);
			expect(ok, "group class == model (attrs, sizes, R/W, data size, set-by-create of a creatable class)");
		}
	}
}

/* a store-only class answers as stock2's record allows (the classes are picked among those still falling back) */
static void t_fw_fallback_actions(void)
{
	static struct mib m;
	u8 rsp[OMCI_FRAME_MAX], c[OMCI_BASELINE_CONTENT];
	struct omci_msg r;
	const struct omcid_model_class *crud = fb_pick(0x350u, 0), *nocr = fb_pick(1u << OMCI_ACT_GET, 1u << OMCI_ACT_CREATE),
		*getonly = fb_pick(1u << OMCI_ACT_GET, (1u << OMCI_ACT_CREATE) | (1u << OMCI_ACT_SET) | (1u << OMCI_ACT_DELETE));
	mib_init(&m);
	expect(crud && nocr && getonly, "fallback classes for the three shapes exist (Create/Set/Get/Delete, no Create, Get only)");
	if (crud) {
		const struct me_class *fc = crud->fallback;
		u16 id = crud->class_id;
		u8 a1 = fc->attrs[0].size;
		u32 k = 0;
		SAY("  fallback CRUD class %u (%s)\n", id, fc->name);
		memset(c, 0, sizeof c);
		for (u8 i = 0; i < fc->nattr && k < sizeof c; i++)   /* the set-by-create attributes in order; attr 1 = 0x01.. */
			if (fc->sbc_mask & (0x8000u >> (fc->attrs[i].number - 1))) {
				if (i == 0)
					memset(c, 0x01, a1);   /* inside default_me_validate's limits (148 attr 1: 0..3) */
				k += fc->attrs[i].size;
			}
		memset(c, 0x5A, a1);
		expect(req_b(NULL, &m, 9, OMCI_ACT_CREATE, id, 7, c, k < sizeof c ? k : sizeof c, rsp, &r) > 0 &&
		       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 1) == 0x8000 && !mib_me_find(&m, id, 7),
		       "fallback: Create with attr 1 outside default_me_validate's limits -> 3 + its bit, no ME (stock2: the "
		       "difffuzz replay, Create 148 attr 1 = 0x5A -> 3)");
		memset(c, 0x01, a1);
		expect(req_b(NULL, &m, 1, OMCI_ACT_CREATE, id, 7, c, k < sizeof c ? k : sizeof c, rsp, &r) > 0 &&
		       r.content[0] == OMCI_MR_OK && mib_me_find(&m, id, 7) && mib_me_find(&m, id, 7)->data[0] == 0x01,
		       "fallback: Create -> 0, the set-by-create attribute 1 stored");
		expect(mib_data_sync_get(&m) == 1, "fallback: Create bumped the data sync");
		memset(c, 0, sizeof c);
		set_be16(c, 0x8000);
		memset(c + 2, 0x02, a1);
		expect(req_b(NULL, &m, 2, OMCI_ACT_SET, id, 7, c, 2u + a1, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK,
		       "fallback: Set attr 1 -> 0");
		set_be16(c, 0x8000);
		expect(req_b(NULL, &m, 3, OMCI_ACT_GET, id, 7, c, 2, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK &&
		       r.content[3] == 0x02 && r.content[2 + a1] == 0x02, "fallback: Get returns the stored attribute");
		expect(req_b(NULL, &m, 4, OMCI_ACT_DELETE, id, 7, NULL, 0, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK &&
		       !mib_me_find(&m, id, 7), "fallback: Delete");
	}
	memset(c, 0, sizeof c);
	if (nocr)
		expect(req_b(NULL, &m, 5, OMCI_ACT_CREATE, nocr->class_id, 7, c, 0, rsp, &r) > 0 &&
		       r.content[0] == OMCI_MR_NOT_SUPPORTED, "fallback: no Create slot in stock2 -> NOT_SUPPORTED");
	if (getonly) {
		expect(mib_me_create(&m, getonly->class_id, 1, NULL) != NULL, "fallback (Get only): instance made directly");
		set_be16(c, 0x8000);
		expect(req_b(NULL, &m, 6, OMCI_ACT_SET, getonly->class_id, 1, c, 3, rsp, &r) > 0 &&
		       r.content[0] == OMCI_MR_NOT_SUPPORTED, "fallback: stock2 answers Get only -> Set NOT_SUPPORTED");
	}
	expect(req_b(NULL, &m, 7, OMCI_ACT_GET, 999, 0, c, 2, rsp, &r) > 0 && r.content[0] == OMCI_MR_UNKNOWN_ME,
	       "class 999 (not stock2's) -> UNKNOWN_ME");
}

/* ======================================================================== the template loader (item 1) */
static int load_text(struct omci_ctx *ctx, struct mib *m, const char *t, struct omcid_mibfile_res *res)
{
	return omcid_mibfile_load(ctx, m, t, (u32)strlen(t), res);
}

static void t_fw_mibfile_syntax(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	struct omcid_mibfile_res res;
	struct me *me;
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	(void)mib_init_ex(&ctx, &m);   /* no template: the base singletons */
	(void)mib_me_delete(&m, 256, 0);
	(void)mib_me_delete(&m, 257, 0);
	/* comment / #0 suffix / escapes / quotes / radix */
	expect(load_text(&ctx, &m,
			 "# a comment line\n"
			 "\n"
			 "256 0 HWTC CC4.A\\0\\0\\0\\0\\0\\0\\0\\0 00000000 2 0 0 0 0 #0 ignored 7 7 7\n"
			 "257 0 'MA 5671A' 0xa0 0314 1 1 64 64 1 64 0 0x007f 0 24 48\r\n"
			 "131 0 \"    \" \\s\\x41\\x42 \"              \" 0x0000000000000000000000000000\n",
			 &res) == 0, "syntax: the lines load");
	expect(res.created == 3 && res.lines == 5, "syntax: 3 MEs created, 5 lines read");
	me = mib_me_find(&m, 256, 0);
	expect(me && memcmp(me->data, "HWTC", 4) == 0 && memcmp(me->data + 4, "CC4.A\0\0\0\0\0\0\0\0\0", 14) == 0 &&
	       me->data[26] == 2 && me->data[31] == 0, "ONU-G: \\0 escapes, the #0 tail is a comment");
	me = mib_me_find(&m, 257, 0);
	expect(me && memcmp(me->data, "MA 5671A\0", 9) == 0 && me->data[20] == 0xa0,
	       "ONU2-G: a quoted token keeps its space; 0xa0 hex");
	expect(me && me->data[21] == 0x00 && me->data[22] == 0xcc, "ONU2-G: 0314 is OCTAL (204) stored big-endian");
	expect(me && me->data[38] == 0 && me->data[39] == 24 && me->data[40] == 0 && me->data[41] == 48, "ONU2-G: u16 BE");
	me = mib_me_find(&m, 131, 0);
	{
		bool tail0 = me != NULL;
		for (u32 k = 7; me && k < 4 + 20; k++)
			tail0 = tail0 && me->data[k] == 0;
		expect(me && memcmp(me->data + 4, " AB", 3) == 0 && tail0,
		       "OLT-G attr 2 (20 B): \\s and \\xHH, a short STR token zero-filled to its size (OMCID-FIX short string token)");
	}
	expect(me && memcmp(me->data + 38, "0x000000000000", 14) == 0,
	       "OLT-G attr 4: a STR attribute takes the token's ASCII (stock2 uploads \"0x0000…\")");

	/* the first-token prefixes: '?' hidden, '*' inactive (hook, zero data), "*11" eats the class token */
	rc.hooks = 0;
	expect(load_text(&ctx, &m, "? 264 0x0101 0x1000 1 2 4\n* 264 0x0102 1 2 3 4\n*264 0x0103 7 7\n", &res) == 0,
	       "prefixes: loaded (the '?' line valid for UNI-G's limits; the '*' line is never validated)");
	me = mib_me_find(&m, 264, 0x0101);
	expect(me && (me->flags & OMCI_ME_F_NO_UPLOAD) && !(me->flags & OMCI_ME_F_INACTIVE) && me->data[0] == 0x10 &&
	       me->data[1] == 0 && me->data[2] == 1, "'?': active (attr 1 = 0x1000, attr 2 = 1), never uploaded");
	me = mib_me_find(&m, 264, 0x0102);
	expect(me && (me->flags & OMCI_ME_F_INACTIVE) && me->data[0] == 0 && me->data[1] == 0,
	       "'*': inactive, the init (which stores the image) skipped -> zero data");
	expect(rc.hooks == 1 && str_eq(rc.hook_what[0], "init") && rc.hook_cls[0] == 264 && rc.hook_inst[0] == 0x0102,
	       "'*': omci_hook init 264 258 called, once (the '?' ME ran its init handler, no hook)");
	expect(mib_me_find(&m, 0x0103, 7) == NULL && res.unsupported == 1 && res.inactive == 2,
	       "\"*264 0x0103\": the prefix eats the whole token, class 0x0103 is not stock2's -> skipped");

	/* class|instance 0, missing instance token, an unsupported class: skipped, the load goes on */
	expect(load_text(&ctx, &m, "0 0 1 2\n5\n141 0 1 2 3\n137 1 0x0a000001\n280 1 0x0a000001\n", &res) == 0 &&
	       res.created == 2 && res.unsupported == 1,
	       "skips: 0 0, a lone class, class 141 (not in stock2) -> two MEs (137, 280)");
	me = mib_me_find(&m, 137, 1);
	expect(me && me->data[0] == 0x00 && me->data[1] == 0x01, "137 attr 1 (2 bytes): strtoul truncated to its low 16 bits");
	me = mib_me_find(&m, 280, 1);
	expect(me && me->data[0] == 0x0a && me->data[1] == 0 && me->data[2] == 0 && me->data[3] == 0x01,
	       "280 attr 1 (CIR, 4 bytes): big-endian");

	/* an 8-byte int (ME 336 attr 8) = strtoull */
	expect(load_text(&ctx, &m, "336 0 0x3 0x0 0 0 0 0 0 0x0102030405060708\n", &res) == 0, "336 loads");
	me = mib_me_find(&m, 336, 0);
	expect(me && me->data[16] == 1 && me->data[23] == 8, "336 attr 8: 8-byte value big-endian (strtoull)");
}

static void t_fw_mibfile_errors(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	struct omcid_mibfile_res res;
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	(void)mib_init_ex(&ctx, &m);
	/* a duplicate instance: "creation error -10", the load STOPS there (stock2 0x403808) */
	expect(load_text(&ctx, &m, "137 1 1\n137 1 2\n137 2 3\n", &res) == -10 && res.err_line == 2 && res.created == 1,
	       "duplicate instance -> -10 at line 2, nothing after it");
	expect(mib_me_find(&m, 137, 2) == NULL, "... line 3 was not read");
	/* a bad escape: "Can't parse token", -1 */
	expect(load_text(&ctx, &m, "137 3 \\q\n137 4 1\n", &res) == -1 && res.err_line == 1 && !mib_me_find(&m, 137, 4),
	       "bad escape \\q -> -1, the load stops");
	/* a table attribute in a line: -1 (ME 49 attr 1 is a table) */
	expect(load_text(&ctx, &m, "49 1 0x0102030405060708\n", &res) == -1 && !mib_me_find(&m, 49, 1),
	       "a table attribute -> -1 (\"Managed Entities with tableattribute could not be created!\")");
	/* a token decoding to 255 bytes -> -1 */
	{
		static char line[400];
		u32 k = 0;
		k += (u32)snprintf(line, sizeof line, "137 5 ");
		for (u32 i = 0; i < 255; i++)
			line[k++] = 'A';
		line[k++] = '\n';
		line[k] = 0;
		expect(load_text(&ctx, &m, line, &res) == -1, "a 255-byte token -> -1");
		line[6 + 254] = '\n';
		line[6 + 255] = 0;
		expect(load_text(&ctx, &m, line, &res) == 0, "a 254-byte token loads");
	}
	/* an attribute the OMCC version lacks ends the attributes, the ME is still created (ONU-G attr 10 at 0xA0) */
	(void)mib_me_delete(&m, 256, 0);
	/* (attr 5 "deprecated" must be 0: the equipment group's ONU-G validate = stock2's record limits, 0x420754) */
	expect(load_text(&ctx, &m, "256 0 ABCD v s 1 0 1 1 1 1 LOID pw 1 0x1234\n", &res) == 0 && res.created == 1,
	       "ONU-G with 13 attrs at OMCC 0xA0 loads");
	{
		const struct me *g = mib_me_find(&m, 256, 0);
		expect(g && g->data[31] == 1 && g->data[32] == 0 && g->data[69] == 0,
		       "attr 9 stored; attr 10 (mask 0x300) and after not");
	}
	/*@ a value the class's validate refuses: creation error -7, the load stops there (stock2 me_data_write @0x40b092) */
	(void)mib_me_delete(&m, 256, 0);
	expect(load_text(&ctx, &m, "256 0 ABCD v s 1 1\n137 77 1\n", &res) == -7 && res.err_line == 1 && !mib_me_find(&m, 256, 0) &&
	       !mib_me_find(&m, 137, 77), "ONU-G attr 5 = 1 (limit 0..0) -> -7 at line 1, nothing after it");
	/* the message names what the class's validator refused —
	 * and only then: an init that fails otherwise (the LCT UNI without its PPTP, -1) and an existing instance keep stock2's words */ /*@ W1334 part M12 (the omcid fix "creation names refused attributes") */
	expect(!strcmp(res.msg, "[omcid] Managed Entity 256@0 creation error -7: its class refuses attribute(s) 5"),
	       "refused attributes: ONU-G attribute 5 named in the load's message");
	expect(load_text(&ctx, &m, "263 0x8002 1 8 48 0 0 0 0 0 0 0 0xff 0xff 0 0 0x81 0x81\n", &res) == -7 &&
	       !strcmp(res.msg, "[omcid] Managed Entity 263@32770 creation error -7: its class refuses attribute(s) 6, 7"),
	       "refused attributes: ANI-G attributes 6 and 7 (SF / SD 0: limits 3..8, 4..10) named");
	expect(load_text(&ctx, &m, "137 300 1\n137 300 1\n", &res) == -10 &&
	       !strcmp(res.msg, "[omcid] Managed Entity 137@300 creation error -10"),
	       "refused attributes: none named for an existing instance");
	(void)mib_me_delete(&m, 137, 300);
	expect(load_text(&ctx, &m, "83 9\n", &res) == -1 && !strcmp(res.msg, "[omcid] Managed Entity 83@9 creation error -1"),
	       "refused attributes: none named where the init fails without its validator (the LCT UNI, no PPTP 9)");
	/* a line over 1023 bytes is two fgets reads (two "lines") */
	{
		static char big[1200];
		u32 k = (u32)snprintf(big, sizeof big, "137 9 1");
		while (k < 1100)
			big[k++] = ' ';
		memcpy(big + k, "137 10 2\n", 9);
		big[k + 9] = 0;
		expect(load_text(&ctx, &m, big, &res) == 0 && res.lines == 2 && mib_me_find(&m, 137, 9) &&
		       mib_me_find(&m, 137, 10), "a 1109-byte line is read as two (fgets 1024): both MEs");
	}
}

/* every stock2 template (optional corpus) loads to the end with the fixtures' ctx */
static void t_fw_mibfile_corpus(void)
{
	const char *dir = env_get("OMCID_STOCK2_MIBS");
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	u32 files = 0, fails0 = fails, maxc = 0, maxme = 0;
	if (!dir || !*dir) {
		SAY("t_fw_mibfile_corpus: SKIPPED (set OMCID_STOCK2_MIBS=<stock2 etc/mibs>)\n");
		return;
	}
#if defined(__mips__)
	{
		static char ents[8192] __attribute__((aligned(8)));
		int fd = open(dir, O_RDONLY | O_DIRECTORY, 0);
		long n;
		if (fd < 0) {
			expect(0, "corpus dir opens");
			return;
		}
		while ((n = posix_getdents(fd, ents, sizeof ents, 0)) > 0) {
			for (long o = 0; o + 19 < n;) {
				u16 rl;   /* linux_dirent64.d_reclen: NATIVE byte order (big-endian on the target) */
				const char *nm = ents + o + 19;
				char path[256];
				memcpy(&rl, ents + o + 16, sizeof rl);
				if (rl == 0)
					break;
				o += rl;
#else
	{
		DIR *dd = opendir(dir);
		struct dirent *de;
		if (!dd) {
			expect(0, "corpus dir opens");
			return;
		}
		while ((de = readdir(dd))) {
			{
				const char *nm = de->d_name;
				char path[256];
#endif
				struct omcid_mibfile_res res;
				long fl;
				u32 l = (u32)strlen(nm);
				if (l < 5 || strcmp(nm + l - 4, ".ini") != 0)
					continue;
				snprintf(path, sizeof path, "%s/%s", dir, nm);
				fl = read_file(path, g_file, sizeof g_file);
				rec_ctx(&ctx, &m, &rc, 160, 1);
				g_tmpl = g_file;
				g_tmpl_len = fl > 0 ? (u32)fl : 0;
				ctx.run.tmpl_load = tmpl_from_text;
				{
					int ir;
					/* the daemon's order: omci_api_init (capability + the port map the priority queues map
					 * their related port through) before mib_create */
					rc.nports = 8;   /* data_8g_4q describes 8 LAN ports */
					(void)omci_api_init_seq(&ctx);
					ir = fl > 0 ? mib_init_ex(&ctx, &m) : -1;
					if (ir != 0 || g_tmpl_res.err != 0)
						SAY("  corpus %s: rc %d, line %u: %s\n", nm, ir, g_tmpl_res.err_line, g_tmpl_res.msg);
					expect(fl > 0 && ir == 0 && g_tmpl_res.err == 0, "corpus: a template loads to the end");
				}
				expect(!m.copy_failed && (m.copy_num > 0 || g_tmpl_res.created == 0), "corpus: a whole snapshot was taken");
				if (m.copy_num > maxc)
					maxc = m.copy_num;
				if (m.me_count > maxme)
					maxme = m.me_count;
				(void)res;
				files++;
			}
		}
#if defined(__mips__)
		close(fd);
#else
		closedir(dd);
#endif
	}
	SAY("t_fw_mibfile_corpus: %u templates, %d failures; largest: %u MEs, %u upload entries (cap %u)\n", files,
	    fails - fails0, maxme, maxc, OMCID_MIB_COPY_MAX);
	expect(files >= 30, "corpus: >= 30 templates read");
}

/* ======================================================================== MIB-Upload vs stock2 (items 1+4) */
/*@ the uploaded VALUES are compared for every class but software image (7): its version / committed / active / valid
 * attributes come from the U-Boot env and the image (stock2 sw-image init 0x441ad8, deferred: no omcid code reads them
 * yet). DATA: the per-class value diff of 2026-10-13, after the UNI group's merge. */
static bool value_class(u16 c)
{
	return c != 7;
}

/* an ENVIRONMENT-dependent attribute's bytes in one upload entry are not compared: ONU2-G (257) attr 10 SysUpTime (time;
 * the harness marks it VOLATILE too) and IP host config data (134) attr 2 MAC address (the harness host's interface MAC,
 * read by the UNI group's get hook). Returns the attribute's offset inside the entry's 26 value bytes, or -1. */
static int volatile_at(u16 cls, u16 mask, u32 *len)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	u8 va = cls == 257 ? 10 : cls == 134 ? 2 : 0;
	u32 off = 0;
	if (!va || !mc)
		return -1;
	for (u8 n = 1; n <= 16; n++) {
		const struct omcid_model_attr *ma = omcid_model_attr(mc, n);
		if (!(mask & (0x8000u >> (n - 1))) || !ma)
			continue;
		if (n == va) {
			*len = ma->size;
			return (int)off;
		}
		off += ma->size;
	}
	return -1;
}

/* the harness's device: /dev/sfp_eeprom absent -> stock2's EEPROM reads fail -> the defaults "SPGA" / "SPGMAC" (DATA:
 * its uploaded ONU-G vendor id, ONU2-G equipment id and circuit-pack vendor id) */
static int sfp_absent(void *user, u32 dev, u32 cmd, void *payload, u32 size)
{
	(void)user; (void)dev; (void)cmd; (void)payload; (void)size;
	return -1;
}

static int hexb(char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; }

static void upload_vs_stock2(const char *tmpl, const char *stream, const char *tag)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	static char exp[65536];
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	long n;
	u32 rows = 0, cnt = 0, mism_id = 0, mism_val = 0, valcmp = 0;
	char *p;
	if (!load_fixture(tmpl))
		return;
	n = read_file(stream, exp, sizeof exp);
	expect(n > 0, "upload fixture readable");
	if (n <= 0)
		return;
	rec_ctx(&ctx, &m, &rc, 160, 1);                  /* the harness: -o 160 -g1 */
	ctx.run.tmpl_load = tmpl_from_text;
	{
		static struct omcid_equip_hooks h;
		memset(&h, 0, sizeof h);
		h.sfp_ioctl = sfp_absent;
		omcid_equip_hooks_set(&h);
	}
	expect(omci_api_init_seq(&ctx) == 0, "init seq (capability + portmap fixtures)");
	expect(mib_init_ex(&ctx, &m) == 0 && g_tmpl_res.err == 0, "the stock2 template loads");
	expect(req_b(&ctx, &m, 0x10, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) > 0, "MIB upload answered");
	for (p = exp; *p;) {
		char *eol = strchr(p, '\n');
		if (eol)
			*eol = 0;
		if (str_startswith(p, "count ")) {
			u32 v = 0;
			for (const char *q = p + 6; *q >= '0' && *q <= '9'; q++)
				v = v * 10 + (u32)(*q - '0');
			cnt = v;
		} else if (*p >= '0' && *p <= '9') {
			u32 cls = 0, inst = 0, mask = 0;
			const char *q = p;
			while (*q >= '0' && *q <= '9') cls = cls * 10 + (u32)(*q++ - '0');
			q++;
			while (*q >= '0' && *q <= '9') inst = inst * 10 + (u32)(*q++ - '0');
			q++;
			while (*q >= '0' && *q <= '9') mask = mask * 10 + (u32)(*q++ - '0');
			q++;
			set_be16(c, (u16)rows);
			req_b(&ctx, &m, (u16)(0x100 + rows), OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r);
			if (get_be16(r.content) != cls || get_be16(r.content + 2) != inst || get_be16(r.content + 4) != mask) {
				if (mism_id < 5)
					SAY("  %s row %u: stock2 %u@0x%x mask 0x%04x, ours %u@0x%x mask 0x%04x\n", tag, rows, cls,
					    inst, mask, get_be16(r.content), get_be16(r.content + 2), get_be16(r.content + 4));
				mism_id++;
			} else if (value_class((u16)cls)) {
				bool same = true;
				u32 vlen = 0;
				int vo = volatile_at((u16)cls, (u16)mask, &vlen);
				for (u32 k = 0; k < 26; k++)
					if (vo < 0 || k < (u32)vo || k >= (u32)vo + vlen)
						same = same && r.content[6 + k] == (u8)(hexb(q[2 * k]) << 4 | hexb(q[2 * k + 1]));
				valcmp++;
				if (!same) {
					if (mism_val < 5)
						SAY("  %s row %u (%u@0x%x): values differ\n", tag, rows, cls, inst);
					mism_val++;
				}
			}
			rows++;
		}
		if (!eol)
			break;
		p = eol + 1;
	}
	SAY("  %s: %u rows, %u value rows compared\n", tag, rows, valcmp);
	expect(rows > 100 && rows == cnt, "fixture: the stream is complete");
	expect(m.copy_num == cnt, "upload count == stock2's (ME 347 hidden by its own init at OMCC 0xA0, 0x418a1a)");
	expect(mism_id == 0, "every upload-next (class, instance, mask) == stock2's, in order");
	expect(mism_val == 0 && valcmp > 150, "upload-next VALUES == stock2's (every class but 7; SysUpTime / MAC masked)");
	omcid_equip_hooks_set(NULL);
}

static void t_fw_upload_vs_stock2(void)
{
	upload_vs_stock2("mibs/data_1g_8q_us1280_ds512.ini", FIX "stock2_upload_pptp.txt", "pptp");
	upload_vs_stock2("mibs/data_1v_8q.ini", FIX "stock2_upload_veip.txt", "veip");
}

/* extended (0x0B) MIB upload: the count of extended upload-nexts, ME records packed into 1966 bytes; the records
 * re-assemble the baseline snapshot exactly */
static void t_fw_upload_extended(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	u32 ent = 0, msgs, total = 0;
	bool ok = true;
	if (!load_fixture("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	rec_ctx(&ctx, &m, &rc, 160, 1);
	ctx.run.tmpl_load = tmpl_from_text;
	(void)omci_api_init_seq(&ctx);
	(void)mib_init_ex(&ctx, &m);
	expect(req_x(&ctx, &m, 0x20, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) > 0 && r.extended &&
	       r.content_len == 2, "extended MIB upload: content length 2");
	msgs = get_be16(r.content);
	expect(msgs == m.copy_num_ext && msgs >= 2, "extended MIB upload: the extended command count");
	for (u32 s = 0; s < msgs; s++) {
		u32 o = 0;
		set_be16(c, (u16)s);
		req_x(&ctx, &m, (u16)(0x21 + s), OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r);
		ok = ok && r.extended && r.content_len <= OMCID_EXT_UPLOAD_BUDGET && r.content_len > 0;
		while (o + 8 <= r.content_len) {
			u16 alen = get_be16(r.content + o), cls = get_be16(r.content + o + 2),
			    inst = get_be16(r.content + o + 4), mask = get_be16(r.content + o + 6);
			u16 m2 = 0;
			u32 v = o + 8;
			while (ent < m.copy_num && m.copy[ent].class_id == cls && m.copy[ent].instance == inst) {
				ok = ok && memcmp(r.content + v, m.copy[ent].values, m.copy[ent].nvalues) == 0;
				v += m.copy[ent].nvalues;
				m2 |= m.copy[ent].attr_mask;
				ent++;
			}
			ok = ok && m2 == mask && v == o + 8 + alen;
			o = v;
		}
		ok = ok && o == r.content_len;
		total += r.content_len;
	}
	expect(ok && ent == m.copy_num, "extended upload-nexts re-assemble the whole snapshot, record by record");
	set_be16(c, (u16)msgs);
	expect(req_x(&ctx, &m, 0x60, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r) > 0 && r.content_len == 0,
	       "an extended upload-next past the last -> length 0");
	expect(req_x(&ctx, &m, 0x61, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 && r.content_len == 1 &&
	       r.content[0] == 0, "extended MIB reset: content length 1, result 0");
	(void)total;
}

/* the snapshot's exclusions and the extended packing boundary (mib_copy 0x40bc9c / mib_me_copy 0x40b998, DATA) */
static void t_fw_copy_rules(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	static u8 out[OMCI_FRAME_MAX];
	bool pm = false, w242 = false;
	expect((omcid_model_find(24)->flags & OMCID_MP_PM) && (omcid_model_find(135)->flags & OMCID_MP_PM_INTERNAL),
	       "precondition: 24 is a PM class, 135 PM-internal (model flags)");
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	g_tmpl = "2 0 0\n24 1\n135 1\n242 1\n280 1 1 2 3 4 1 2 3 0\n";   /* 280: ENUMs inside default_me_validate's code points */
	g_tmpl_len = (u32)strlen(g_tmpl);
	ctx.run.tmpl_load = tmpl_from_text;
	expect(mib_init_ex(&ctx, &m) == 0 && g_tmpl_res.created == 5, "copy rules: 5 MEs");
	for (u32 i = 0; i < m.copy_num; i++) {
		pm = pm || m.copy[i].class_id == 24 || m.copy[i].class_id == 135;
		if (m.copy[i].class_id == 242)
			w242 = m.copy[i].attr_mask == 0 && m.copy[i].nvalues == 0;
	}
	expect(!pm, "PM and PM-internal classes are not in the snapshot (0x40fe60: prop & 0x18)");
	expect(w242 && m.copy_num == 3 && !m.copy_failed,
	       "242's only attribute (30 B) cannot fit one upload-next: skipped, the ME uploads as one empty entry");
	/* the extended rule "rem - size < 1" with G.988 A.2.16 8-byte record headers:
	 * 137 (4+8=12)*3 + 157 (376+8=384)*5 = 36 + 1920 = 1956 bytes in msg 0, 280 (20+8=28) in msg 1 */
	g_tmpl = "137 1 1 1\n137 2\n137 3\n157 1\n157 2\n157 3\n157 4\n157 5\n280 1\n";
	g_tmpl_len = (u32)strlen(g_tmpl);
	expect(mib_init_ex(&ctx, &m) == 0 && m.copy_num == 3 + 5 * 15 + 1, "boundary MIB: 79 baseline entries");
	expect(m.copy_num_ext == 2, "1984 bytes of G.988 extended records: 2 extended upload-nexts");
	expect(mib_upload_next_ext(&m, 0, out, sizeof out) == 1956 && mib_upload_next_ext(&m, 1, out, sizeof out) == 28 &&
	       get_be16(out) == 20 && get_be16(out + 2) == 280, "message 0 = 1956 bytes, message 1 = the 280 record (28)");
	expect(mib_upload_next_ext(&m, 2, out, sizeof out) == 0, "message 2: none");
}

/* the 60-s snapshot timeout (0x41fbc8) and the AK rule */
static u64 g_now;
static u64 fake_now(void) { return g_now; }
static void t_fw_upload_timeout(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	ctx.run.now_ms = fake_now;
	g_now = 1000;
	(void)mib_init_ex(&ctx, &m);
	expect(req_b(&ctx, &m, 1, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) > 0 && get_be16(r.content) == 5 &&
	       m.copy_expire_ms == 61000, "upload arms the 60-s timeout");
	g_now = 50000;
	set_be16(c, 1);
	req_b(&ctx, &m, 2, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r);
	expect(m.copy_expire_ms == 110000 && get_be16(r.content) == 256, "upload-next re-arms it");
	expect(!mib_copy_expire(&m, 109999) && mib_copy_expire(&m, 110000) && m.copy_num == 0, "it fires at 60 s");
	set_be16(c, 0);
	expect(req_b(&ctx, &m, 3, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r) > 0 && get_be16(r.content) == 0 &&
	       get_be16(r.content + 2) == 0, "after the timeout upload-next answers an empty entry");
	expect(req_b(&ctx, &m, 4, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) > 0 && get_be16(r.content) == 0,
	       "data sync 0 + no snapshot: the upload is not re-taken, count 0 (stock2 @0x41fdd2)");
	/* a request with AR clear gets a response without AK: not sent */
	{
		u8 req[OMCI_BASELINE_LEN];
		int n;
		set_be16(c, 0x8000);
		omci_frame_baseline(req, 9, OMCI_ACT_GET, 2, 0, c, 2);
		n = msg_handle(&ctx, &m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
		expect(n > 0 && !omci_rsp_wants_reply(rsp, (u32)n), "AR clear -> no AK -> no reply (stock2 @0x409a8e)");
		mk_req(req, 9, OMCI_ACT_GET, 2, 0, c, 2);
		n = msg_handle(&ctx, &m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
		expect(n > 0 && omci_rsp_wants_reply(rsp, (u32)n), "AR set -> AK -> reply");
	}
	/*@ data sync 0 but NO snapshot (it timed out): a MIB reset rebuilds (stock2 @0x40c75c: copy.num == 0) */
	expect(mib_me_create(&m, 280, 0x77, NULL) != NULL && m.copy_num == 0 && mib_data_sync_get(&m) == 0,
	       "a marker ME, no snapshot, data sync 0");
	expect(req_b(&ctx, &m, 10, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK &&
	       !mib_me_find(&m, 280, 0x77) && m.copy_num == 5, "MIB reset with an empty snapshot rebuilds");
}

/* ======================================================================== reset / LCT / startup (item 3) */
/* the index of mib_destroy's api tail in a recorded stream (FIO_GPE_FWD_TABLES_CLEANUP; the MEs' shutdowns precede it) */
static u32 tail_at(const struct rec *rc)
{
	for (u32 i = 0; i < rc->n; i++)
		if (rc->ev[i].cmd == OMCID_IOC_GPE_FWD_TABLES_CLEANUP)
			return i;
	return rc->n;
}

static void t_fw_reset_semantics(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	const struct omcid_model_class *fb = fb_pick(0x350u, 0);
	u16 fbc = fb ? fb->class_id : 0;
	u8 rsp[OMCI_FRAME_MAX], c[OMCI_BASELINE_CONTENT];
	struct omci_msg r;
	u32 f;
	if (!load_fixture("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	rec_ctx(&ctx, &m, &rc, 160, 1);
	ctx.run.tmpl_load = tmpl_from_text;
	(void)omci_api_init_seq(&ctx);
	expect(mib_init_ex(&ctx, &m) == 0 && omci_api_start(&ctx) == 0, "startup");
	expect(omci_api_ani_exception_meter_create(&ctx) == -3,
	       "omci_api_start created the ANI exception meter (a second create: exists — the multicast group's state)");
	expect(omci_api_start(&ctx) == 3, "omci_api_start again (line down): the meter exists -> 3, stock2's s1 (@0x432f4a)");
	/* an OLT MIB reset of the fresh MIB: data sync 0, snapshot present -> nothing (harness: "time spent 0 ms") */
	expect(fb != NULL && mib_me_create(&m, fbc, 0x55, NULL) != NULL, "a marker ME (a fallback class) made behind the MIB's back");
	rc.n = rc.total = 0;
	expect(req_b(&ctx, &m, 1, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK,
	       "MIB reset (seq 0) -> 0");
	expect(rc.total == 0 && mib_me_find(&m, fbc, 0x55), "seq 0 + snapshot: no rebuild, no ioctl (stock2 @0x40c75c)");
	/* after a provisioning change (seq 1) the reset rebuilds: the MEs' shutdowns, the api tail, the template again, seq 0 */
	memset(c, 0, sizeof c);
	expect(req_b(&ctx, &m, 2, OMCI_ACT_CREATE, fbc, 0x56, c, sizeof c, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK &&
	       mib_data_sync_get(&m) == 1, "an OLT Create bumped the data sync");
	rc.n = rc.total = 0;
	expect(req_b(&ctx, &m, 3, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK,
	       "MIB reset (seq 1) -> 0");
	expect(!mib_me_find(&m, fbc, 0x55) && !mib_me_find(&m, fbc, 0x56) && mib_me_find(&m, 263, 0x8001) &&
	       mib_data_sync_get(&m) == 0, "rebuilt from the template, data sync 0");
	f = tail_at(&rc);
	expect(f + 5 < rc.n && rc.ev[f].null_data && rc.ev[f + 1].cmd == OMCID_IOC_GPE_METER_CFG_GET &&
	       rc.ev[f + 2].cmd == OMCID_IOC_GPE_METER_CFG_SET && rc.ev[f + 3].cmd == OMCID_IOC_GPE_SCE_CONSTANTS_GET,
	       "the api tail (after the MEs' shutdowns): FWD_TABLES_CLEANUP (no data), ANI meter GET + SET, SCE constants GET");
	if (f + 5 < rc.n) {
		const u32 *w = (const u32 *)rc.ev[f + 2].buf;
		bool gtc = false;
		expect(w[0] == rc.meter_id && w[1] == 0x4e200 && w[2] == 0x4e200 && w[3] == 0x103 &&
		       w[4] == 0x104 && w[5] == 0x05 && w[6] == 0x06,
		       "ANI meter reset: rates back to 0x4e200, w3/w4 as read, w5/w6 their low BYTES (stock2 sb)");
		for (u32 i = f + 4; i < rc.n; i++)
			gtc = gtc || rc.ev[i].cmd == OMCID_IOC_GTC_CFG_SET;
		expect(gtc, "then the template again (ANI-G's GTC RMW among it)");
	}
	/* a UXC meter in the SCE constants is deleted by the tail */
	rc.sce_state = true;
	memset(rc.sce, 0, sizeof rc.sce);
	rc.sce[29] = 0x1234;   /* uxc_meter_id: the byte 0x34 */
	rc.sce[30] = 1;        /* uxc_meter_enable */
	rc.n = rc.total = 0;
	(void)mib_destroy_ex(&ctx, &m);
	f = tail_at(&rc);
	expect(rc.n == f + 6 && rc.ev[f + 4].cmd == OMCID_IOC_GPE_METER_DELETE && *(const u32 *)rc.ev[f + 4].buf == 0x34 &&
	       rc.ev[f + 5].cmd == OMCID_IOC_GPE_SCE_CONSTANTS_SET && rc.sce[29] == 0 && rc.sce[30] == 0,
	       "UXC meter enabled -> METER_DELETE {id byte} + SCE SET with uxc id/enable cleared");
	/*@ an id with enable 0 is left alone (stock2 0x432308 tests the ENABLE word @0x78) */
	rc.sce[29] = 0x1234;
	rc.sce[30] = 0;
	rc.n = rc.total = 0;
	(void)mib_destroy_ex(&ctx, &m);
	expect(rc.n == 4 && rc.ev[3].cmd == OMCID_IOC_GPE_SCE_CONSTANTS_GET && rc.sce[29] == 0x1234,
	       "UXC enable 0 (an id present) -> no METER_DELETE, no SCE SET");
	/* a failing meter step fails the reset without a reload: result 1 (mib_init_ex's ctx-less group reset forgets the
	 * meter — the multicast group's state; stock2 builds its MIB once, before omci_api_start — so it is made again) */
	(void)mib_init_ex(&ctx, &m);
	expect(omci_api_ani_exception_meter_create(&ctx) == 0, "the ANI exception meter again");
	mib_data_sync_set(&m, 5);
	rc.fail_cmd = OMCID_IOC_GPE_METER_CFG_GET;
	rc.fail_rc = -1;
	expect(req_b(&ctx, &m, 4, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "ANI meter reset failing -> -13 -> the MIB reset answers 1");
	rc.fail_cmd = 0;
	/* ... and leaves an empty MIB: ONU data is gone, so the next MIB reset answers UNKNOWN_ME_INST (5) — stock2's
	 * msg_handle checks the instance first (faithful; INFERENCE: only a daemon restart recovers, reported) */
	expect(m.me_count == 0 && req_b(&ctx, &m, 6, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 &&
	       r.content[0] == OMCI_MR_UNKNOWN_ME_INST, "after a failed destroy: empty MIB, MIB reset -> 5");
	/* a template that cannot load: result 1, the MEs created before the bad line stay */
	(void)mib_init_ex(&ctx, &m);
	g_tmpl = "2 0 0\n137 1 1\n137 1 1\n";
	g_tmpl_len = (u32)strlen(g_tmpl);
	mib_data_sync_set(&m, 7);
	expect(req_b(&ctx, &m, 7, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "a duplicate in the template -> result 1");
	expect(mib_me_find(&m, 137, 1) && m.me_count == 2, "... the MIB keeps what loaded before the bad line");
	expect(m.copy_num == 2, "... and the snapshot is taken anyway (stock2 @0x40c7b6 runs after mib_on_reset)");
}

static void t_fw_lct(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	const char *t = "11 0x0101 0\n11 0x0102 0\n";
	g_tmpl = t;
	g_tmpl_len = (u32)strlen(t);
	rec_ctx(&ctx, &m, &rc, 160, 1);
	ctx.run.tmpl_load = tmpl_from_text;
	(void)omci_api_init_seq(&ctx);           /* portmap {4, 0 1 2 3} */
	(void)mib_init_ex(&ctx, &m);
	expect(mib_me_find(&m, 83, 0x0101) != NULL && mib_me_find(&m, 83, 0x0102) == NULL,
	       "-g1: LAN port 0 = UNI 0 -> low byte 1 -> ME 83 at the ME 11 0x0101 the template made");
	/* the walker keeps the LAST match (0x40b704). Two MEs 11 with one low byte cannot both pass the UNI group's init
	 * (one LAN port, one PPTP map entry — stock2's own init fails the same way), so they are made directly here */
	{
		static struct mib m2;
		static struct omci_ctx c2;
		static struct rec r2;
		rec_ctx(&c2, &m2, &r2, 160, 1);
		(void)omci_api_init_seq(&c2);
		(void)mib_init_ex(&c2, &m2);
		expect(mib_me_create(&m2, 11, 0x0101, NULL) && mib_me_create(&m2, 11, 0x0201, NULL) &&
		       mib_lct_create(&c2, &m2) == 0 && mib_me_find(&m2, 83, 0x0201) && !mib_me_find(&m2, 83, 0x0101),
		       "the LAST ME 11 whose low byte matches (0x0201, not 0x0101) gets ME 83");
	}
	ctx.run.lct_port = 2;
	mib_data_sync_set(&m, 1);
	(void)mib_reset_ex(&ctx, &m, false);
	expect(mib_me_find(&m, 83, 0x0102) == NULL && mib_me_find(&m, 11, 0x0102) != NULL,
	       "-g2 -> NO ME 83: PPTP 0x0102 is hidden (LAN port 1 unconfigured here) and there is no VEIP 0x0102 -> the "
	       "LCT init's -16 (stock2 @0x4222c6), as stock2's own MIB build");
	ctx.run.lct_port = 9;
	(void)mib_reset_ex(&ctx, &m, true);
	expect(mib_me_next(&m, 83, NULL) == NULL && mib_lct_create(&ctx, &m) == -1, "-g9: no LAN port 8 -> no LCT ME");
	ctx.run.lct_port = 0;
	expect(mib_lct_create(&ctx, &m) == -1, "-g0 -> -1");
	ctx.run.lct_port = 0xFF;
	(void)mib_reset_ex(&ctx, &m, true);
	expect(mib_me_next(&m, 83, NULL) == NULL, "no -g: no LCT ME");
	ctx.run.lct_port = 1;
	ctx.portmap.map[0] = 3; ctx.portmap.map[3] = 0;   /* LAN port 0 is UNI index 3 -> low byte 4 */
	g_tmpl = "11 0x0104 0\n";
	g_tmpl_len = (u32)strlen(g_tmpl);
	(void)mib_reset_ex(&ctx, &m, true);
	expect(mib_me_find(&m, 83, 0x0104) != NULL, "the UNI index comes from the port map");
	{
		u8 rsp[OMCI_FRAME_MAX];
		struct omci_msg r;
		bool seen = false;
		req_b(&ctx, &m, 1, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
		for (u32 i = 0; i < m.copy_num; i++)
			seen = seen || m.copy[i].class_id == 83;
		expect(!seen, "ME 83 (class NO_UPLOAD) is not in the snapshot");
	}
}

/*@ the template path of the classes whose stock2 init is not the default one (framework, 2026-10-14 — omcid_exec_diff phase 2
 * found a template-made ME 7 answering zeros): ME 7 0/1 take the BOOT values (the harness's sh.map env + /proc/mtd naming
 * image1 -> image 0 runs; the expected bytes are stock2's own Get replies on that run, k17 / k18 of the r604 recording:
 * "V8R017C00S201" 1 1 1 and "6BA1896SPE2C05" 0 0 1), whatever the template line holds; ME 65530 patches the template image
 * with the LOID / password read from the env (stock2 0x427554); a LOID read that fails drops the ME. */
static const char *const tie_env[][2] = {
	{ "image0_is_valid", "1" }, { "image1_is_valid", "1" }, { "committed_image", "0" },
	{ "image0_version", "V8R017C00S201" }, { "image1_version", "6BA1896SPE2C05" },
};
static int tie_env_get(void *user, const char *name, char *buf, u32 cap)
{
	(void)user;
	for (u32 i = 0; i < ARRAY_LEN(tie_env); i++)
		if (strcmp(tie_env[i][0], name) == 0) {
			strlcpy(buf, tie_env[i][1], cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}
static long tie_mtd(void *user, char *buf, u32 cap)
{
	static const char t[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\n"
				"mtd2: 00740000 00010000 \"linux\"\nmtd5: 00800000 00010000 \"image1\"\n";
	(void)user;
	strlcpy(buf, t, cap);
	return (long)strlen(buf);
}
static int tie_loid_rc;
static int tie_loid(const char *name, char *out, u32 len)
{
	if (strcmp(name, "omci_loid") == 0) {
		if (tie_loid_rc)
			return tie_loid_rc;
		strlcpy(out, "LOID-7", len);
		return 0;
	}
	if (strcmp(name, "omci_lpwd") == 0) {
		strlcpy(out, "pw", len);
		return 0;
	}
	return -16;
}
static void t_fw_tmpl_inits(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	static const u8 v0[14] = "V8R017C00S201", v1[14] = { '6','B','A','1','8','9','6','S','P','E','2','C','0','5' };
	struct omcid_equip_hooks h;
	struct omcid_swimage_hooks sh;
	struct me *i0, *i1, *l;
	const char *t = "7 0\n7 1\n"
			"65530 0 CTC\\0 \\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0 "
			"\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0 0\n";
	memset(&h, 0, sizeof h);
	memset(&sh, 0, sizeof sh);
	h.env_get = tie_env_get;
	sh.proc_mtd = tie_mtd;
	omcid_swimage_config_reset();
	omcid_equip_hooks_set(&h);
	omcid_swimage_hooks_set(&sh);
	omcid_misc_set_uboot_get(tie_loid);
	tie_loid_rc = 0;
	g_tmpl = t;
	g_tmpl_len = (u32)strlen(t);
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	ctx.run.tmpl_load = tmpl_from_text;
	(void)mib_init_ex(&ctx, &m);
	i0 = mib_me_find(&m, 7, 0);
	i1 = mib_me_find(&m, 7, 1);
	expect(i0 && memcmp(i0->data, v0, 14) == 0 && i0->data[14] == 1 && i0->data[15] == 1 && i0->data[16] == 1,
	       "template ME 7 0: the boot values (stock2's k17 reply: V8R017C00S201, committed, active, valid)");
	expect(i1 && memcmp(i1->data, v1, 14) == 0 && i1->data[14] == 0 && i1->data[15] == 0 && i1->data[16] == 1,
	       "template ME 7 1: the boot values (stock2's k18: 6BA1896SPE2C05, 0, 0, 1)");
	l = mib_me_find(&m, 65530, 0);
	expect(l && memcmp(l->data, "CTC", 3) == 0 && memcmp(l->data + 4, "LOID-7", 7) == 0 &&
	       memcmp(l->data + 28, "pw", 3) == 0, "template ME 65530: the template image patched with the env LOID / password");
	expect(l && !(l->flags & OMCI_ME_F_NO_UPLOAD), "ME 65530 stays in the upload (misc's init-failed bit no longer 0x100)");
	tie_loid_rc = -5;
	(void)mib_reset_ex(&ctx, &m, true);
	expect(mib_me_find(&m, 65530, 0) == NULL && mib_me_find(&m, 7, 0) != NULL,
	       "a LOID env read failing (not -16) fails ME 65530's template init: no ME (stock2 @0x4275a8)");
	omcid_misc_set_uboot_get(NULL);
	omcid_equip_hooks_set(NULL);
	omcid_swimage_config_reset();
}

/*@ the dispatcher's own rules, each a mutation survivor of 2026-10-14 made to bite:
 *   Create on an existing instance -> 7, nothing touched (stock2 create_handle_helper @0x429c34);
 *   a handler's OMCI_RESULT_NO_REPLY -> no response at all (ME 7 Download Section with AR clear, 0x42374e);
 *   an accepted extended request latches the extended notification format (msg_handle @0x409600-0x409636);
 *   a UNI Get runs the PPTP getters once per requested attribute (get_handle_helper 0x429aec);
 *   misc's init-failed flag does not hide an ME from the MIB upload. */
static int lan_cfg_gets(const struct rec *rc)
{
	int n = 0;
	for (u32 i = 0; i < rc->n; i++)
		n += rc->ev[i].cmd == OMCID_IOC_LAN_PORT_CFG_GET;
	return n;
}
static int tdm_loid_fail(const char *name, char *out, u32 len)
{
	(void)name; (void)out; (void)len;
	return -5;
}
static void t_fw_dispatch_rules(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	static u8 rsp[OMCI_FRAME_MAX];
	const struct omcid_model_class *fb = fb_pick(0x350u, 0);
	u8 c[OMCI_BASELINE_CONTENT], req[OMCI_BASELINE_LEN];
	struct omci_msg r;
	struct me *x, *l;
	int n;
	g_tmpl = "2 0 0\n7 0\n7 1\n11 0x0101 0\n";
	g_tmpl_len = (u32)strlen(g_tmpl);
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	ctx.run.tmpl_load = tmpl_from_text;
	(void)omci_api_init_seq(&ctx);
	(void)mib_init_ex(&ctx, &m);
	/* Create twice */
	memset(c, 0, sizeof c);
	c[0] = 0x01;   /* inside default_me_validate's limits (the fallback CRUD class 148's attr 1: 0..3) */
	expect(fb && req_b(&ctx, &m, 1, OMCI_ACT_CREATE, fb->class_id, 0x77, c, sizeof c, rsp, &r) > 0 &&
	       r.content[0] == OMCI_MR_OK, "dispatch: an OLT Create");
	x = fb ? mib_me_find(&m, fb->class_id, 0x77) : NULL;
	c[0] = 0x02;
	expect(x && req_b(&ctx, &m, 2, OMCI_ACT_CREATE, fb->class_id, 0x77, c, sizeof c, rsp, &r) > 0 &&
	       r.content[0] == OMCI_MR_INSTANCE_EXISTS && x->data[0] == 0x01,
	       "dispatch: Create on an existing instance -> 7, the ME untouched (stock2 @0x429c34)");
	/* a Download Section without AR: the handler declines, msg_handle returns 0 (nothing sent) */
	memset(c, 0, sizeof c);
	expect(omci_frame_baseline(req, 0x0303, 20 /* Download Section, AR clear */, 7, 0, c, sizeof c) == OMCI_BASELINE_LEN &&
	       msg_handle(&ctx, &m, req, OMCI_BASELINE_LEN, rsp, OMCI_FRAME_MAX) == 0,
	       "dispatch: ME 7 Download Section with AR clear -> no response (OMCI_RESULT_NO_REPLY)");
	/* the extended-format latch */
	omcid_notify_format_reset();
	set_be16(c, 0x8000);
	n = req_x(&ctx, &m, 4, OMCI_ACT_GET, 2, 0, c, 2, rsp, &r);
	expect(n > 0 && omcid_notify_extended(), "dispatch: an extended Get latches the extended notification format");
	omcid_notify_format_reset();
	/* a UNI Get of 2 attributes (sensed type + oper state): the PPTP getters run twice */
	rc.n = rc.total = 0;
	set_be16(c, 0x4400);
	expect(req_b(&ctx, &m, 5, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK, "UNI Get 11 attrs 2 + 6");
	n = lan_cfg_gets(&rc);
	rc.n = rc.total = 0;
	set_be16(c, 0x0400);
	(void)req_b(&ctx, &m, 6, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r);
	expect(n > 0 && n == 2 * lan_cfg_gets(&rc),
	       "UNI Get of 2 attributes = twice the getter reads of a 1-attribute Get (every getter per attribute, 0x429aec)");
	/* misc's init-failed flag (a LOID read failing on the legacy path) must not hide the ME */
	omcid_misc_set_uboot_get(tdm_loid_fail);
	l = mib_me_create(&m, 65530, 9, NULL);
	expect(l && !(l->flags & OMCI_ME_F_NO_UPLOAD), "misc's init-failed flag is not the upload-hiding bit (0x100)");
	omcid_misc_set_uboot_get(NULL);
}

/*@ the startup stream == stock2's (DATA: fixtures/stock2_startup_pptp.txt = the harness's final_pptp.json startup_ioctls,
 * 608 ioctls; the template data_1g_8q_us1280_ds512.ini, -o 160 -g1). Ours must be EXACTLY stock2's rows minus the
 * declared GAPS below — same order, same device, same request id — so a gap row that starts being issued, a row we stop
 * issuing, or anything extra fails. The gaps are the rows the merged groups do not issue yet (ranges = DATA, the alignment
 * of 2026-10-14; rows 39 and 58-78 closed by link-after-init + me_attr_get (omcid_mib.c), 398-405 by the LCT group
 * (omcid_me_lct.c), 606-608 by mcc_init (the multicast group's omci_mcc_init)):
 *   (none since TASKS #622, 2026-10-15: row 6, FIO_ONU_TEST_MODE_SET "omci_download_enable=1", is issued by ours in ME 7's
 *   default PRETEND mode — the ME 7 group reads the driver's download windows; REFUSE mode's "=0" is checked below.)
 * Payloads (request bytes) are compared on the big-endian build only (the MIPS run: the bytes the driver sees; the host's
 * native words are little-endian): exact for _IOW, and for _IOWR every byte stock2 passed must be ours unless ours is 0 —
 * stock2 hands those GETs a stack struct it never cleared (DATA: pointer-like bytes); the test-mode string (0x8020010b)
 * is compared up to its NUL (stock2's tail is stack too). */
#define STARTUP_FIX FIX "stock2_startup_pptp.txt"
static const struct { u16 lo, hi; } startup_gaps[] = { { 0xffff, 0xffff } };   /* no gap: every stock2 row */
struct srow { u16 row; u8 optic; u32 req; u32 size; u16 nin; u8 in[176]; };
static struct srow g_srows[640];
static char g_sfile[98304];

static u32 hexval(const char *p, const char **end)
{
	u32 v = 0;
	if (p[0] == '0' && p[1] == 'x')
		p += 2;
	for (; (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'); p++)
		v = v << 4 | (u32)hexb(*p);
	*end = p;
	return v;
}

static u32 load_startup_rows(void)
{
	long n = read_file(STARTUP_FIX, g_sfile, sizeof g_sfile);
	u32 cnt = 0;
	char *p = g_sfile;
	if (n <= 0)
		return 0;
	while (*p && cnt < ARRAY_LEN(g_srows)) {
		char *eol = strchr(p, '\n');
		const char *q = p, *e;
		if (eol)
			*eol = 0;
		if (*p >= '0' && *p <= '9') {
			struct srow *r = &g_srows[cnt++];
			u32 v = 0;
			while (*q >= '0' && *q <= '9') v = v * 10 + (u32)(*q++ - '0');
			r->row = (u16)v;
			q++;
			r->optic = q[0] == 'o' && q[1] == 'p';
			while (*q && *q != ' ') q++;
			r->req = hexval(q + 1, &e);
			q = e + 1;
			v = 0;
			while (*q >= '0' && *q <= '9') v = v * 10 + (u32)(*q++ - '0');
			r->size = v;
			q++;
			r->nin = 0;
			if (*q != '-')
				for (; q[0] && q[1] && r->nin < sizeof r->in; q += 2)
					r->in[r->nin++] = (u8)(hexb(q[0]) << 4 | hexb(q[1]));
		}
		if (!eol)
			break;
		p = eol + 1;
	}
	return cnt;
}

/* a native u32 the code under test stored (its own byte order) */
static u32 nat32(const u8 *p)
{
	u32 v;
	memcpy(&v, p, 4);
	return v;
}

static bool startup_in_gap(u16 row)
{
	for (u32 i = 0; i < ARRAY_LEN(startup_gaps); i++)
		if (row >= startup_gaps[i].lo && row <= startup_gaps[i].hi)
			return true;
	return false;
}

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
/*@ W1151, OMCID-FIX(driver shapers kept): stock2's one TOKEN_BUCKET_SHAPER_CREATE of index 64 (the driver's own host-path shaper)
 * is ours at 67, its scheduler input unchanged; counted, and the count asserted (exactly one such row) */
static u32 g_tbs_moved;
static bool startup_tbs_moved(const struct srow *s, const struct rec_ev *e)
{
	static const u8 stock2_idx[4] = { 0, 0, 0, 64 }, ours_idx[4] = { 0, 0, 0, 67 };
	if (s->req != OMCID_IOC_GPE_TBS_CREATE || s->nin < 8 || e->size < 8 || memcmp(s->in, stock2_idx, 4) ||
	    memcmp(e->buf, ours_idx, 4) || memcmp(s->in + 4, e->buf + 4, 4))
		return false;
	g_tbs_moved++;
	return true;
}

static bool startup_payload_ok(const struct srow *s, const struct rec_ev *e)
{
	u32 n = s->nin < e->size ? s->nin : e->size;
	if (n > sizeof e->buf)
		n = sizeof e->buf;
	if (startup_tbs_moved(s, e))
		return true;
	if (s->req == OMCID_IOC_ONU_TEST_MODE_SET) {
		for (u32 i = 0; i < n; i++) {
			if (e->buf[i] != s->in[i])
				return false;
			if (!s->in[i])
				break;
		}
		return true;
	}
	for (u32 i = 0; i < n; i++)
		if (e->buf[i] != s->in[i] && !((s->req >> 30) == 3u && e->buf[i] == 0))
			return false;
	return true;
}
#endif

static void t_fw_startup_stream(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	u32 rows = load_startup_rows(), want = 0, bad = 0, pay = 0, sce_set[4], nset = 0;
	expect(rows == 608, "fixture: stock2's 608 startup ioctls");
	if (!rows || !load_fixture("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	rec_ctx(&ctx, &m, &rc, 160, 1);
	ctx.run.tmpl_load = tmpl_from_text;
	expect(omci_api_init_seq(&ctx) == 0, "omci_api_init's ioctls");
	expect(mib_init_ex(&ctx, &m) == 0, "mib_create");
	expect(omci_api_start(&ctx) == 0, "omci_api_start");
	expect(omci_mcc_init(&ctx, NULL) == 0, "mcc_init (the multicast group's omci_mcc_init; no socket)");
	if (env_get("OMCID_TEST_DUMP_STARTUP")) {   /* diagnostic: our stream, one line per ioctl (fd, cmd, first 64 B) */
		for (u32 i = 0; i < rc.n; i++) {
			char hex[160];
			u32 k = rc.ev[i].size < 64 ? rc.ev[i].size : 64, o = 0;
			for (u32 j = 0; j < k && o + 3 < sizeof hex; j++)
				o += (u32)snprintf(hex + o, sizeof hex - o, "%02x", rc.ev[i].buf[j]);
			hex[o] = 0;
			SAY("DUMP %u fd=%d req=0x%08x size=%u in=%s\n", i, rc.ev[i].fd, rc.ev[i].cmd, rc.ev[i].size, hex);
		}
	}
	for (u32 r = 0; r < rows; r++) {
		const struct srow *s = &g_srows[r];
		const struct rec_ev *e;
		bool optic;
		if (startup_in_gap(s->row))
			continue;
		if (want >= rc.n) {
			if (bad++ < 5)
				SAY("  startup: stock2 row %u 0x%08x — ours ended at %u\n", s->row, s->req, rc.n);
			want++;
			continue;
		}
		e = &rc.ev[want++];
		optic = e->fd == OMCID_FD_OPTIC || e->fd == OMCID_FD_OPTIC_EV;
		if (e->cmd != s->req || optic != (s->optic != 0)) {
			if (bad++ < 5)
				SAY("  startup #%u: stock2 row %u %s 0x%08x, ours %s 0x%08x\n", want - 1, s->row, s->optic ? "optic" : "onu",
				    s->req, optic ? "optic" : "onu", e->cmd);
			continue;
		}
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
		if (!startup_payload_ok(s, e)) {
			if (pay++ < 5)
				SAY("  startup #%u (stock2 row %u, 0x%08x): request bytes differ\n", want - 1, s->row, s->req);
		}
#endif
	}
	expect(bad == 0 && rc.total == want, "startup: stock2's 608 rows minus the declared gaps, in order (device + request id)");
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	expect(pay == 0, "startup: request bytes == stock2's (big-endian build; the _IOWR stack bytes excepted)");
	expect(g_tbs_moved == 1, "tbs driver kept: startup: stock2's one shaper create of index 64 is ours at 67 (input 0x3f kept)");
#else
	(void)pay;
	SAY("t_fw_startup_stream: request-byte compare SKIPPED on this little-endian host (it runs in the MIPS build)\n");
#endif
	/* the SCE constants words the 64-byte payload compare does not reach: omci_api_start's two SETs, then mcc_init's */
	for (u32 i = 0; i < rc.n; i++)
		if (rc.ev[i].cmd == OMCID_IOC_GPE_SCE_CONSTANTS_SET && nset < ARRAY_LEN(sce_set))
			sce_set[nset++] = i;
	expect(nset == 3, "three SCE SETs: omci_api_start's two, mcc_init's");
	if (nset == 3) {
		const struct rec_ev *s1 = &rc.ev[sce_set[0]], *s2 = &rc.ev[sce_set[1]], *s3 = &rc.ev[sce_set[2]];
		expect(nat32(s1->buf + 60) == 0 && nat32(s1->buf + 64) == 1,
		       "SCE SET #1: ani_exception_meter_id = the created id (0), ani_exception_enable 1");
		expect(nat32(s2->buf + 80) == 1 && nat32(s2->buf + 96) == 1,
		       "SCE SET #2: meter_l2_only_enable 1, common_ip_handling_en 1 at OMCC 0xA0 (mask & 0x300 == 0)");
		expect(nat32(s3->buf + 16) == 1 && sce_set[2] == rc.n - 1 && rc.ev[rc.n - 3].cmd == OMCID_IOC_GPE_EXC_QUEUE_CFG_SET &&
		       nat32(rc.ev[rc.n - 3].buf) == 23 && nat32(rc.ev[rc.n - 3].buf + 4) == 176,
		       "mcc_init: EXCEPTION_QUEUE_CFG_SET {23, 176}, then SCE vlan_unaware_l3_mc @0x10 = 1 (the stream's last call)");
	}
	expect(ctx.run.cap[0] == 256 && ctx.run.cap[6] == 4 && ctx.portmap.cnt_lport == 4 && !ctx.run.emerg_stop,
	       "omci_api_init kept the capability words and the port map");
	/*@ an already-enabled line (TASKS #634; stock2 stops after LINE_ENABLE_GET): no bring-up step — the ANI exception meter
	 * the SCE constants name is re-configured as the create does and recorded, then the SCE IP-handling pair re-applied */
	rc.n = rc.total = 0;
	rc.line_enable = 1;
	rc.sce_state = true;
	memset(rc.sce, 0, sizeof rc.sce);
	rc.sce[15] = 7;
	rc.sce[16] = 1;
	{
		static const u32 want_cmd[] = { OMCID_IOC_GPE_SCE_VERSION_GET, OMCID_IOC_ONU_LINE_ENABLE_GET,
						OMCID_IOC_GPE_SCE_CONSTANTS_GET, OMCID_IOC_GPE_METER_CFG_GET,
						OMCID_IOC_GPE_METER_CFG_SET, OMCID_IOC_GPE_SCE_CONSTANTS_GET,
						OMCID_IOC_GPE_SCE_CONSTANTS_SET };
		u32 idx = 0;
		bool ok = omci_api_start(&ctx) == 0, same = rc.n == ARRAY_LEN(want_cmd);
		for (u32 i = 0; same && i < rc.n; i++)
			same = rc.ev[i].cmd == want_cmd[i];
		expect(ok && same, "line already enabled: SCE version, line get, then ONLY the meter adoption + the SCE IP pair (#634)");
		expect(same && nat32(rc.ev[3].buf) == 7 && nat32(rc.ev[4].buf) == 7 && nat32(rc.ev[4].buf + 4) == 320000 &&
		       nat32(rc.ev[4].buf + 8) == 320000 && nat32(rc.ev[4].buf + 12) == 240000 && nat32(rc.ev[4].buf + 16) == 240000 &&
		       nat32(rc.ev[4].buf + 20) == 0 && nat32(rc.ev[4].buf + 24) == 2,
		       "line already enabled: meter 7 (the SCE's) configured as the create does, no METER_CREATE");
		expect(omci_api_ani_exception_meter_avail(&idx) && idx == 7 && rc.sce[24] == 1 && rc.sce[20] == 1,
		       "line already enabled: the meter recorded (7), common_ip_handling_en / meter_l2_only_enable 1 at OMCC 0xA0");
	}
	rc.sce_state = false;
	/* an optic event-enable failure fails omci_api_init */
	rc.fail_cmd = OMCID_IOC_OPTIC_EVENT_SET;
	rc.fail_rc = -5;
	expect(omci_api_init_seq(&ctx) == -1, "FIO_OPTIC_EVENT_SET failing -> omci_api_init fails");
	rc.fail_cmd = 0;
	rc.n = rc.total = 0;
	{
		/*@ TASKS #622: PRETEND (the default) issues stock2's "=1" on the onu event fd; REFUSE issues "=0" — the driver keeps
		 * the flag across omcid restarts, so REFUSE switches it off explicitly (OMCID-FIX(swdl refuse test mode off)) */
		u32 tm = 0, at = 0;
		expect(omci_api_init_seq(&ctx) == 0, "omci_api_init again");
		for (u32 i = 0; i < rc.n; i++)
			if (rc.ev[i].cmd == OMCID_IOC_ONU_TEST_MODE_SET) {
				tm++;
				at = i;
			}
		expect(tm == 1 && rc.ev[at].fd == OMCID_FD_ONU_EV && rc.ev[at].size == 32 &&
		       strcmp((const char *)rc.ev[at].buf, "omci_download_enable=1") == 0,
		       "PRETEND: one FIO_ONU_TEST_MODE_SET \"omci_download_enable=1\" on the onu event fd (stock2 0x4343ac)");
		omcid_swimage_mode_set(OMCID_SWDL_REFUSE);
		rc.n = rc.total = 0;
		tm = 0;
		expect(omci_api_init_seq(&ctx) == 0, "omci_api_init in REFUSE mode");
		for (u32 i = 0; i < rc.n; i++)
			if (rc.ev[i].cmd == OMCID_IOC_ONU_TEST_MODE_SET) {
				tm++;
				at = i;
			}
		expect(tm == 1 && strcmp((const char *)rc.ev[at].buf, "omci_download_enable=0") == 0,
		       "REFUSE: one FIO_ONU_TEST_MODE_SET \"omci_download_enable=0\" (OMCID-FIX swdl refuse test mode off)");
		omcid_swimage_mode_set(OMCID_SWDL_PRETEND);
	}
}

/* ======================================================================== options + OMCC (item 3) */
static void t_fw_opts(void)
{
	struct omcid_opts o;
	char buf[2048];
	strbuf sb;
	char *const shipped[] = { "omcid", "-d", "3", "-p", "/etc/mibs/data_1v_8q.ini", "-o", "160", "-i", "0", "-g1", "-l",
				  "/tmp/log/omcid_debug", NULL };
	char *const quirks[] = { "omcid", "-o", "0xA0", "-i", "0x10", "-g", "300", "-ct", "-m", "5", "stray", "-q", NULL };
	char *const longs[] = { "omcid", "--omcc", "161", "--config-path=/x.ini", "--lct-port", "2", NULL };
	char *const help[] = { "omcid", "-h", NULL };
	char *const bad[] = { "omcid", "-o", "x", NULL };
	sb_init(&sb, buf, sizeof buf);
	expect(omcid_opts_parse(&o, 12, shipped, &sb) == 0, "omcid.sh's argv parses");
	expect(o.dbg_level == 3 && str_eq(o.mib_path, "/etc/mibs/data_1v_8q.ini") && o.omcc == 160 && o.iop_mask == 0 &&
	       o.lct_port == 1 && str_eq(o.log_path, "/tmp/log/omcid_debug") && !o.console,
	       "omcid.sh's argv: -d 3 -p … -o 160 -i 0 -g1 -l …");
	expect(strstr(buf, "[omcid] Use OMCC version 0xa0") && strstr(buf, "[omcid] Use IOP option mask 0x00000000") &&
	       strstr(buf, "[omcid] Use LAN 0 as LCT debug port"), "stock2's three option prints");
	sb_init(&sb, buf, sizeof buf);
	expect(omcid_opts_parse(&o, 12, quirks, &sb) == 0, "quirks parse");
	expect(o.omcc == 0, "-o 0xA0 = 0 (sscanf %u reads the \"0\")");
	expect(o.iop_mask == 16, "-i 0x10 = 16 (%i)");
	expect(o.lct_port == 44, "-g 300 -> the byte 44 (no range check)");
	expect(o.console && o.trace, "-ct clustered");
	expect(strstr(buf, "invalid option -- 'q'") != NULL, "an unknown option is reported and ignored");
	expect(omcid_opts_parse(&o, 6, longs, NULL) == 0 && o.omcc == 161 && str_eq(o.mib_path, "/x.ini") &&
	       o.lct_port == 2, "OMCID-FIX(long options): --omcc / --config-path= / --lct-port work");
	expect(omcid_opts_parse(&o, 2, help, NULL) == 1 && omcid_opts_parse(&o, 3, bad, NULL) == 1,
	       "-h and a bad value -> exit (status 0)");
	expect(omcid_opts_parse(&o, 1, help, NULL) == 0 && o.lct_port == 0xFF && o.omcc == 0 && o.dbg_level == -1 &&
	       o.mib_path == NULL, "defaults: lct 0xFF, omcc 0, mib path NULL (= /etc/mib.ini)");
	{
		/*@ OMCID-FIX(version text): -v names omci-utils-ng's build, never stock2's banner or its Huawei version constants */
		char *const ver[] = { "omcid", "-v", NULL };
		omcid_opts_build_record("omci-utils-ng 1.0-r21 from git 0123456789ab (tree ba9876543210)");
		sb_init(&sb, buf, sizeof buf);
		expect(omcid_opts_parse(&o, 2, ver, &sb) == 1 &&
		       str_eq(buf, "omcid, the OMCI daemon of omci-utils-ng 1.0-r21 from git 0123456789ab (tree ba9876543210)\n"),
		       "-v: the build record, one line, exit (status 0)");
		omcid_opts_build_record(NULL);
		sb_init(&sb, buf, sizeof buf);
		expect(omcid_opts_parse(&o, 2, ver, &sb) == 1 && strstr(buf, "no build record") && !strstr(buf, "7.5.1") &&
		       !strstr(buf, "6BA1896SPE2C05"), "-v without a build record says so; no vendor version");
		sb_init(&sb, buf, sizeof buf);
		expect(omcid_opts_parse(&o, 2, help, &sb) == 1 && !strstr(buf, "compiled on") && strstr(buf, "omci-utils-ng"),
		       "-h's first line names omci-utils-ng, not stock2's banner");
	}
}

static void t_fw_omcc(void)
{
	static struct omci_ctx ctx;
	static const struct { u32 o; u8 ver; u32 bit; } k[] = {
		{ 0xA0, 0xA0, 0x80 }, { 0xB2, 0xB2, 0x200 }, { 0xA3, 0xA3, 0x200 }, { 0xB4, 0xB4, 0x200 }, { 0x86, 0x86, 0x40 },
		{ 0x96, 0x96, 0x40 }, { 0x80, 0x80, 0x40 }, { 0x81, 0x81, 0x40 },   /*@ OMCID-FIX(omcc 80 and 81) */
		{ 0, 0x82, 4 }, { 0xA5, 0x82, 4 }, { 0x87, 0x82, 4 }, { 0x1A0, 0x82, 4 }, { 0x10000A0, 0x82, 4 },
	};
	u32 bad = 0;
	memset(&ctx, 0, sizeof ctx);
	for (u32 i = 0; i < ARRAY_LEN(k); i++) {
		omcid_omcc_set(&ctx, k[i].o);
		if (omcid_omcc_version() != k[i].ver || omcid_omcc_bit() != k[i].bit || ctx.omcc_mask != k[i].bit ||
		    omcid_omcc_mask(&ctx) != k[i].bit) {
			SAY("  -o %u: version 0x%x bit 0x%x ctx 0x%x\n", k[i].o, omcid_omcc_version(), omcid_omcc_bit(), ctx.omcc_mask);
			bad++;
		}
	}
	expect(bad == 0, "omcid_omcc_set: 0xA0 -> bit 7, 0xB2 -> 9, 0xA3/0xB4 -> 9 (OMCID-FIX(omcc a3 and later)), 0x86/0x96 -> 6, "
	       "0x80/0x81 -> 6 (omcc 80 and 81), "
	       "unknown / 0 / > 255 -> 0x82 + 4; "
	       "the equipment store and ctx->omcc_mask agree");
	omcid_omcc_set(&ctx, OMCID_OMCC_DEFAULT);
	expect(omcid_omcc_version() == 0xA0, "back to the launch default");
}

/*@ OMCID-FIX(omcc a3 and later), BEHAVIOUR: at every G.988 OMCC version the template's attributes load, the MIB upload
 * carries them and ONU2-G attribute 2 reports the configured version. With stock2's mapping (0xA3/0xA4/0xB3/0xB4 -> bits
 * 10/11) the loader stopped at attribute 1 of every line ("version mask not supported"), so each row here failed. */
static void t_fw_omcc_later(void)
{
	static const u32 vers[] = { 160, 162, 163, 164, 176, 179, 180 };
	u32 bad = 0;
	for (u32 i = 0; i < ARRAY_LEN(vers); i++) {
		static struct mib m;
		static struct omci_ctx ctx;
		static struct rec rc;
		struct omcid_mibfile_res res;
		struct me *g, *td;
		u8 rsp[OMCI_FRAME_MAX], c[2];
		struct omci_msg r;
		bool ok;
		rec_ctx(&ctx, &m, &rc, vers[i], 0xFF);
		(void)mib_init_ex(&ctx, &m);
		(void)mib_me_delete(&m, 256, 0);
		(void)mib_me_delete(&m, 257, 0);
		ok = load_text(&ctx, &m,
			       "256 0 HWTC CC4.A\\0\\0\\0\\0\\0\\0\\0\\0 00000000 2 0 0 0 0\n"
			       "257 0 'MA 5671A' 0xa0 0314 1 1 64 64 1 64 0 0x007f 0 24 48\n"
			       "280 1 1000 2000 3000 4000 1 0 0 1\n", &res) == 0 && res.created == 3;
		g = mib_me_find(&m, 256, 0);
		td = mib_me_find(&m, 280, 1);
		ok = ok && g && memcmp(g->data, "HWTC", 4) == 0 && td && td->data[11] == (3000 & 0xff) &&
		     td->data[15] == (4000 & 0xff) && td->data[19] == 1;      /* 280 attrs 3/4/8 (OMCC mask 0x3fc) */
		set_be16(c, 0x4000);                                          /* ONU2-G attr 2 */
		ok = ok && req_b(&ctx, &m, 1, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r) > 0 && r.content[0] == OMCI_MR_OK &&
		     r.content[3] == (u8)vers[i];
		ok = ok && req_b(&ctx, &m, 2, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) > 0 && get_be16(r.content) > 0;
		set_be16(c, 0);
		ok = ok && req_b(&ctx, &m, 3, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r) > 0 && get_be16(r.content + 4) != 0;
		if (!ok) {
			SAY("  -o %u: the template, the Get or the upload lost its attributes\n", vers[i]);
			bad++;
		}
	}
	expect(bad == 0, "OMCID-FIX(omcc a3 and later): 160/162/163/164/176/179/180 — the template loads every attribute "
	       "(ME 280's 0x3fc ones too), ONU2-G attr 2 = the configured version, the upload's first row carries a mask");
	{
		static struct omci_ctx ctx;
		memset(&ctx, 0, sizeof ctx);
		omcid_omcc_set(&ctx, OMCID_OMCC_DEFAULT);
	}
}

/*@ OMCID-FIX(omcc 80 and 81) (TASKS #666, W945 Q1): every OMCC version omcid knows (the 18 LuCI / the assistant accept) builds the
 * MIB from every template with an ONU-G line, and ONU2-G attribute 2 answers the configured version. With stock2's mapping
 * 0x80 / 0x81 (128 / 129) failed every shipped template at the ONU-G line (-7: attr 4 = 2 needs a bit in 0x3fc) and omcid never
 * started. Templates: the three fixtures, or OMCID_OMCC_TEMPLATES (paths, ':'-separated — `make test-omcid-omcc` hands it every
 * shipped one); OMCID_OMCC_VALUES (decimal, ','-separated — the persona library's `omcc` values) adds versions that must load the same
 * way (an unknown one would be reported as 0x82: it fails here). */
static u32 omcc80_template(const char *path, const u32 *vers, u32 nv, u32 *used)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	u32 bad = 0;
	long fl = read_file(path, g_file, sizeof g_file);
	bool has_onug;
	if (fl <= 0) {
		SAY("  omcc 80 and 81: %s unreadable\n", path);
		return 1;
	}
	has_onug = strncmp(g_file, "256 ", 4) == 0 || strstr(g_file, "\n256 ") != NULL;
	if (!has_onug) {
		SAY("  omcc 80 and 81: %s has no ONU-G line: not a template of its own (skipped)\n", path);
		return 0;
	}
	(*used)++;
	for (u32 i = 0; i < nv; i++) {
		u8 rsp[OMCI_FRAME_MAX], c[2];
		struct omci_msg r;
		const struct me *g;
		int ir, a2;
		bool ok;
		memset(&r, 0, sizeof r);
		rec_ctx(&ctx, &m, &rc, vers[i], 1);
		rc.nports = 8;   /* data_8g_4q describes 8 LAN ports */
		g_tmpl = g_file;
		g_tmpl_len = (u32)fl;
		ctx.run.tmpl_load = tmpl_from_text;
		(void)omci_api_init_seq(&ctx);
		ir = mib_init_ex(&ctx, &m);
		ok = ir == 0 && g_tmpl_res.err == 0;
		g = mib_me_find(&m, 256, 0);
		ok = ok && g && g->data[26] == 2;       /* the template's traffic management option, kept */
		set_be16(c, 0x4000);                    /* ONU2-G attr 2 */
		a2 = -1;
		if (ok && req_b(&ctx, &m, 1, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r) > 0 && r.content && r.content[0] == OMCI_MR_OK)
			a2 = r.content[3];
		ok = ok && a2 == (int)vers[i];
		if (!ok) {
			SAY("  omcc 80 and 81: -o %u on %s: build rc %d (line %u: %s), ONU2-G attr 2 = %d\n", vers[i], path, ir,
			    g_tmpl_res.err_line, g_tmpl_res.msg, a2);
			bad++;
		}
	}
	return bad;
}

static void t_fw_omcc_80(void)
{
	static const char *const fix[] = { FIX "mibs/data_1g_8q_us1280_ds512.ini", FIX "mibs/data_1v_8q.ini",
					   FIX "mibs/alu_voice_4g_8q.ini" };
	static char list[16384], vals[1024];
	u32 vers[64], nv = 0, files = 0, bad = 0, used = 0;
	const char *tl = env_get("OMCID_OMCC_TEMPLATES"), *vl = env_get("OMCID_OMCC_VALUES");
	for (u32 v = 0; v < 0x100u && nv < ARRAY_LEN(vers); v++)
		if (omcid_omcc_known(v))
			vers[nv++] = v;
	expect(nv == 18, "omcc 80 and 81: the 18 known versions listed");
	if (vl && *vl) {
		char *p = vals, *t;
		strlcpy(vals, vl, sizeof vals);
		while ((t = strsep(&p, ",")) && nv < ARRAY_LEN(vers))
			if (*t)
				vers[nv++] = (u32)strtoul(t, NULL, 10);
	}
	if (tl && *tl) {
		char *p = list, *t;
		strlcpy(list, tl, sizeof list);
		while ((t = strsep(&p, ":")))
			if (*t) {
				bad += omcc80_template(t, vers, nv, &used);
				files++;
			}
	} else {
		for (u32 i = 0; i < ARRAY_LEN(fix); i++, files++)
			bad += omcc80_template(fix[i], vers, nv, &used);
	}
	SAY("omcc 80 and 81: %u template(s) (%u with an ONU-G line) x %u version(s), %u failure(s)\n", files, used, nv, bad);
	expect(used > 0 && bad == 0, "omcc 80 and 81: every known OMCC version (128 and 129 too) x every template with an ONU-G "
	       "line builds the MIB (ONU-G attr 4 = 2 kept) and ONU2-G attr 2 answers the configured version");
	{
		static struct omci_ctx ctx;
		memset(&ctx, 0, sizeof ctx);
		omcid_omcc_set(&ctx, OMCID_OMCC_DEFAULT);
	}
}

/*@ TASKS #690 (W1284, DEVIATIONS §G "OLT-G time of day"): the MIB build hands FIO_GPE_TOD_SYNC_SET the OLT-G line's attribute 4
 * (omcid_me_equip.c olt_g_update -> omci_api_olt_g_update). 7.5.1's gpe_tod_sync_set @0x27c84 takes binary words — multiframe
 * count @0 (< 0x40000000), seconds @4, nanoseconds @0xc, pico offset @0x10 — and tod_reload_update @0x66e3c programs them into
 * the ToD reload registers. Attribute 4 is a string-format attribute, so stock2's token 0x0000000000000000000000000000 (13 of its
 * templates) reached the driver as the TEXT "0x000000000000": multiframe 0x30783030, seconds / nanoseconds 0x30303030. Every
 * shipped template must hand the driver the zero time (all 20 bytes: the shim's GET answers a zero pico offset); the control —
 * the old line — must be seen as text, or the check measures nothing. Templates: OMCID_OMCC_TEMPLATES (`make test-omcid-omcc`
 * hands it every shipped one); without it the two lines alone. A template without an OLT-G line is skipped and counted. */
static int tod_build(const char *text, u32 len, u8 set[OMCID_SZ_TOD_SYNC], u32 *nset)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	int ir;
	rec_ctx(&ctx, &m, &rc, 160, 1);
	rc.nports = 8;
	g_tmpl = text;
	g_tmpl_len = len;
	ctx.run.tmpl_load = tmpl_from_text;
	(void)omci_api_init_seq(&ctx);
	ir = mib_init_ex(&ctx, &m);
	*nset = 0;
	memset(set, 0xa5, OMCID_SZ_TOD_SYNC);
	for (u32 i = 0; i < rc.n; i++)
		if (rc.ev[i].cmd == OMCID_IOC_GPE_TOD_SYNC_SET && rc.ev[i].size == OMCID_SZ_TOD_SYNC && !(*nset)++)
			memcpy(set, rc.ev[i].buf, OMCID_SZ_TOD_SYNC);
	return ir == 0 && g_tmpl_res.err == 0 ? 0 : -1;
}

static bool tod_zero(const u8 *set)
{
	for (u32 i = 0; i < OMCID_SZ_TOD_SYNC; i++)
		if (set[i])
			return false;
	return true;
}

static void t_tod_template(void)
{
	static const char old_line[] = "131 0 \"    \" \"                    \" \"              \" 0x0000000000000000000000000000\n";
	static const char new_line[] = "131 0 \"    \" \"                    \" \"              \"\n";
	static char list[16384];
	const char *tl = env_get("OMCID_OMCC_TEMPLATES");
	u8 set[OMCID_SZ_TOD_SYNC];
	u32 nset, files = 0, with = 0, bad = 0;
	int ir = tod_build(old_line, (u32)strlen(old_line), set, &nset);
	expect(ir == 0 && nset == 1 && get_be32(set) == 0x30783030u && get_be32(set + 4) == 0x30303030u &&
	       get_be32(set + 12) == 0x30303030u,
	       "tod control: the old OLT-G line hands FIO_GPE_TOD_SYNC_SET the text \"0x00…\" (multiframe 0x30783030, seconds "
	       "and nanoseconds 0x30303030) — the check sees it");
	ir = tod_build(new_line, (u32)strlen(new_line), set, &nset);
	expect(ir == 0 && nset == 1 && tod_zero(set), "tod: an OLT-G line ending at attribute 3 hands the driver the zero time");
	if (tl && *tl) {
		char *p = list, *t;
		strlcpy(list, tl, sizeof list);
		while ((t = strsep(&p, ":")))
			if (*t) {
				long fl = read_file(t, g_file, sizeof g_file);
				files++;
				if (fl <= 0) {
					SAY("  tod: %s unreadable\n", t);
					bad++;
					continue;
				}
				if (strncmp(g_file, "131 ", 4) != 0 && !strstr(g_file, "\n131 "))
					continue;   /* no OLT-G line: nothing reaches the ToD */
				with++;
				ir = tod_build(g_file, (u32)fl, set, &nset);
				if (ir != 0 || nset != 1 || !tod_zero(set)) {
					SAY("  tod: %s: build rc %d (line %u: %s), %u TOD_SYNC_SET, first %08x %08x %08x %08x %08x\n", t, ir,
					    g_tmpl_res.err_line, g_tmpl_res.msg, nset, get_be32(set), get_be32(set + 4), get_be32(set + 8),
					    get_be32(set + 12), get_be32(set + 16));
					bad++;
				}
			}
		SAY("tod: %u template(s) (%u with an OLT-G line), %u failure(s)\n", files, with, bad);
		expect(with > 0 && bad == 0, "tod: every shipped template with an OLT-G line hands FIO_GPE_TOD_SYNC_SET the zero time "
		       "(TASKS #690)");
	}
	{
		static struct omci_ctx ctx;
		memset(&ctx, 0, sizeof ctx);
		omcid_omcc_set(&ctx, OMCID_OMCC_DEFAULT);
	}
}

/* ======================================================================== ANI-G's BOSA RMW (orchestrator) */
static void t_fw_anig(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	expect(omcid_conv_tx_threshold(0x81, 6713, true) == 10901 && omcid_conv_tx_threshold(0x81, 6713, false) == 486,
	       "TX current thresholds at the defaults (0x81) with slope 6713 = 10901 / 486 (W630 §8 F4 bench values)");
	expect(omcid_conv_tx_threshold(0x81, 7128, true) == 10267 && omcid_conv_tx_threshold(0x81, 7128, false) == 458,
	       "slope 7128 -> 10267 / 458 (the live unit's stock values, drv_optic_bosa_interface.h)");
	expect(omcid_conv_tx_threshold(0x81, 0, true) == 0xffff, "slope 0 -> 0xffff (the harness's TX SET)");
	expect(omcid_conv_rx_threshold(255, true) == 41448 && omcid_conv_rx_threshold(255, false) == 65,
	       "RX power thresholds at the default (255): 0xa1e8 / 65");
	/* the sequence, with a real slope: through the template's ANI-G line (group equip's 263) */
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	rc.slope = 6713;
	g_tmpl = "263 0x8001 1 8 48 0 0 5 9 0 0 0 0xff 0xff 0 0 0x81 0x81\n";
	g_tmpl_len = (u32)strlen(g_tmpl);
	ctx.run.tmpl_load = tmpl_from_text;
	expect(mib_init_ex(&ctx, &m) == 0 && mib_me_find(&m, 263, 0x8001), "ANI-G from a template line");
	{
		const struct rec_ev *e = NULL;
		for (u32 i = 0; i + 8 < rc.n && !e; i++)
			if (rc.ev[i].cmd == OMCID_IOC_GTC_CFG_GET && rc.ev[i + 1].cmd == OMCID_IOC_GTC_CFG_SET)
				e = &rc.ev[i];
		expect(e != NULL, "ANI-G's update ran at the template line (GTC GET + SET found)");
		if (e) {
			expect(get_be32(e[1].buf + 4) == 5 && get_be32(e[1].buf + 8) == 9, "GTC RMW: sf 5, sd 9 (big-endian)");
			expect(e[2].cmd == OMCID_IOC_GPE_CFG_GET && e[3].cmd == OMCID_IOC_GPE_CFG_SET && get_be32(e[3].buf) == 48,
			       "GPE RMW: GEM block length 48");
			expect(e[4].cmd == OMCID_IOC_BOSA_TX_CFG_GET && e[4].fd == OMCID_FD_OPTIC &&
			       e[5].cmd == OMCID_IOC_BOSA_RX_CFG_GET && e[6].cmd == OMCID_IOC_BOSA_RX_CFG_SET && e[6].size == 22,
			       "BOSA TX GET, RX GET, RX SET (22 B) on optic0");
			expect(get_be32(e[6].buf + 14) == 0xa1e8 && get_be32(e[6].buf + 18) == 0x41,
			       "RX SET: power_threshold_high 0xa1e8, _low 0x41");
			expect(e[7].cmd == OMCID_IOC_BOSA_TX_STATUS_GET && e[8].cmd == OMCID_IOC_BOSA_TX_CFG_SET && e[8].size == 34 &&
			       get_be16(e[8].buf + 30) == 10901 && get_be16(e[8].buf + 32) == 486,
			       "TX SET: current_threshold_high 10901, _low 486 (34 B) — the slope the BOSA status reported");
		}
	}
	/* a GPE GET failure restores the GTC config only (OMCID-FIX: equip's "ani-g gpe restore", ours earlier) */
	rc.n = 0;
	rc.fail_cmd = OMCID_IOC_GPE_CFG_GET;
	rc.fail_rc = -1;
	expect(omci_api_ani_g_update(&ctx, 0x8001, 48, 5, 9, 0xff, 0xff, 0x81, 0x81) == -1 && rc.n == 4 &&
	       rc.ev[3].cmd == OMCID_IOC_GTC_CFG_SET, "GPE GET failing: GTC restored, no GPE SET of unread data");
	rc.fail_cmd = OMCID_IOC_GPE_CFG_SET;
	rc.n = 0;
	expect(omci_api_ani_g_update(&ctx, 0x8001, 48, 5, 9, 0xff, 0xff, 0x81, 0x81) == -1 && rc.n == 6 &&
	       rc.ev[4].cmd == OMCID_IOC_GTC_CFG_SET && rc.ev[5].cmd == OMCID_IOC_GPE_CFG_SET,
	       "GPE SET failing: GTC and GPE restored (stock2 @0x435c8e)");
	rc.fail_cmd = 0;
}

/* ======================================================================== the hook dispatch + change test (item 3/4) */
static u32 h_upd_old, h_upd_ex, h_val_ex, h_shut_old, h_shut_ex;
static u16 h_mask, h_exec_fail;
static enum omci_result h_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib; (void)me;
	h_upd_old++;
	return OMCI_MR_OK;
}
static u8 h_staged0, h_old0;
static enum omci_result h_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 mask)
{
	(void)ctx; (void)mib;
	h_upd_ex++;
	h_mask = mask;
	h_staged0 = new_data[0];
	h_old0 = me->data[0];
	return OMCI_MR_OK;
}
static enum omci_result h_validate_ex(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)ctx; (void)mib; (void)me; (void)data;
	h_val_ex++;
	*exec = h_exec_fail;
	return OMCI_MR_OK;
}
static void h_shutdown(struct mib *mib, struct me *me) { (void)mib; (void)me; h_shut_old++; }
static void h_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me) { (void)ctx; (void)mib; (void)me; h_shut_ex++; }

static void t_fw_hooks(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct rec rc;
	static struct me_class tc;
	struct me *me;
	u8 img[20], cand[20];
	int err = 0;
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	(void)mib_init_ex(&ctx, &m);
	tc = *omcid_model_find(280)->fallback;             /* a test class: 280's layout, every hook ours */
	tc.update = h_update; tc.update_ex = h_update_ex; tc.validate_ex = h_validate_ex;
	tc.shutdown = h_shutdown; tc.shutdown_ex = h_shutdown_ex;
	for (u32 i = 0; i < m.nclass; i++)
		if (m.classes[i].class_id == 280)
			m.classes[i].cls = &tc;
	h_upd_old = h_upd_ex = h_val_ex = h_shut_old = h_shut_ex = 0;
	h_exec_fail = 0;
	for (u32 i = 0; i < sizeof img; i++)
		img[i] = (u8)(i + 1);
	/* the template path: validate then update ALWAYS run, _ex preferred, the mask = every attribute at this OMCC */
	me = mib_me_create_ex(&ctx, &m, 280, 1, OMCID_MECREATE_ACTIVE, img, &err);
	expect(me && err == 0 && memcmp(me->data, img, sizeof img) == 0, "template create: the image stored");
	expect(h_val_ex == 1 && h_upd_ex == 1 && h_upd_old == 0 && h_mask == 0xFF00 && h_mask == omcid_me_valid_mask(&m, &tc),
	       "template create: validate_ex + update_ex (not update), attr mask = all 8 attributes (0xFF00)");
	expect(h_staged0 == 1 && h_old0 == 0, "update_ex sees the STAGED image while me->data is still the old (zero) one");
	/* no image at all ("280 2"): stock2 still updates, with zeros */
	expect(mib_me_create_ex(&ctx, &m, 280, 2, OMCID_MECREATE_ACTIVE, NULL, &err) && h_upd_ex == 2,
	       "an attribute-less line still runs update (default_me_init: is_data_updated = all while initialising)");
	/* a validate exec bit -> -7, the ME dropped, its shutdown run (it was active) */
	h_exec_fail = 0x4000;
	expect(!mib_me_create_ex(&ctx, &m, 280, 3, OMCID_MECREATE_ACTIVE, img, &err) && err == -7 && h_shut_ex == 1 &&
	       h_upd_ex == 2 && !mib_me_find(&m, 280, 3), "validate exec bit -> -7, no update, shutdown_ex, ME dropped");
	h_exec_fail = 0;
	/* an inactive ('*') ME: no validate, no update; its delete runs no shutdown */
	expect(mib_me_create_ex(&ctx, &m, 280, 4, 0, img, &err) && h_val_ex == 3 && h_upd_ex == 2, "'*': no hooks");
	expect(mib_me_delete(&m, 280, 4) == OMCI_MR_OK && h_shut_ex == 1, "'*' delete: no shutdown handler");
	expect(rc.hooks == 2 && str_eq(rc.hook_what[0], "init") && str_eq(rc.hook_what[1], "shutdown") &&
	       rc.hook_cls[1] == 280 && rc.hook_inst[1] == 4, "'*' create/delete: omci_hook init, then shutdown (0x40c232)");
	/* a class whose stock2 record has no shutdown handler (131 OLT-G) skips the hook too (0x40c202) */
	expect(omcid_model_find(131)->stock_shutdown == 0 && omcid_model_find(280)->stock_shutdown == 1,
	       "model: 131 has no stock2 shutdown handler, 280 has one");
	expect(mib_me_create_ex(&ctx, &m, 131, 9, 0, NULL, &err) && mib_me_delete(&m, 131, 9) == OMCI_MR_OK && rc.hooks == 3,
	       "'*' 131: init hook, NO shutdown hook");
	/* the old forms when no _ex */
	tc.update_ex = NULL;
	expect(mib_me_create_ex(&ctx, &m, 280, 5, OMCID_MECREATE_ACTIVE, img, &err) && h_upd_old == 1 && h_upd_ex == 2,
	       "no update_ex: the old update runs");
	expect(mib_me_delete(&m, 280, 5) == OMCI_MR_OK && h_shut_ex == 2 && h_shut_old == 0, "delete: shutdown_ex preferred");
	tc.shutdown_ex = NULL;
	expect(mib_me_delete(&m, 280, 2) == OMCI_MR_OK && h_shut_old == 1, "no shutdown_ex: the old shutdown runs");
	/* the MIB rebuild drops every ACTIVE ME through its shutdown */
	tc.shutdown_ex = h_shutdown_ex;
	(void)mib_destroy_ex(&ctx, &m);
	expect(h_shut_ex == 3 && !mib_me_find(&m, 280, 1), "MIB destroy: 280@1 shut down via shutdown_ex");

	/* omcid_me_changed (stock2 is_data_updated 0x40af44, initialised ME): memcmp per requested attribute */
	me = mib_me_create_ex(&ctx, &m, 280, 6, OMCID_MECREATE_ACTIVE, img, &err);
	memcpy(cand, img, sizeof cand);
	expect(me && omcid_me_changed(me, cand, 0xFF00) == 0, "changed: identical data -> 0 (stock2 answers OK, no update)");
	cand[5] ^= 1;    /* PIR (attr 2) */
	cand[19] ^= 1;   /* meter type (attr 8) */
	expect(me && omcid_me_changed(me, cand, 0xFF00) == 0x4100, "changed: PIR + meter type -> 0x4100");
	expect(me && omcid_me_changed(me, cand, 0x8000) == 0, "changed: only the requested attributes count");
	{
		static struct me t49;
		memset(&t49, 0, sizeof t49);
		t49.cls = omcid_model_find(49)->fallback;
		t49.class_id = 49;
		expect(omcid_me_changed(&t49, t49.data, 0x8000) == 0x8000, "changed: a TABLE attribute always counts (49 attr 1)");
	}
	/* ANI-G from an attribute-less template line: the init validates the ALL-ZERO image (is_data_updated = all while
	 * initialising) and ANI-G's limits refuse SF/SD 0 (attrs 6/7: 3..8 / 4..10) -> creation error -7, no driver call —
	 * what stock2 does with that line (its default init runs the same validate, 0x40b06e) */
	rec_ctx(&ctx, &m, &rc, 160, 0xFF);
	g_tmpl = "263 0x8001\n";
	g_tmpl_len = (u32)strlen(g_tmpl);
	ctx.run.tmpl_load = tmpl_from_text;
	{
		bool gtc = false;
		expect(mib_init_ex(&ctx, &m) == -7 && !mib_me_find(&m, 263, 0x8001), "\"263 0x8001\" alone: -7, no ANI-G");
		for (u32 i = 0; i < rc.n; i++)
			gtc = gtc || rc.ev[i].cmd == OMCID_IOC_GTC_CFG_SET;
		expect(!gtc, "... and no ANI-G update ran");
	}
}

/* ======================================================================== transport helpers */
static void t_fw_transport(void)
{
	u8 f[OMCI_FRAME_MAX];
	struct omci_msg m;
	expect(omci_frame_baseline(f, 1, OMCI_ACT_GET | OMCI_MT_AK, 2, 0, NULL, 0) == OMCI_BASELINE_LEN &&
	       omci_tx_wire_len(f, OMCI_BASELINE_LEN) == 44, "baseline TX: 44 bytes (40 + trailer, no MIC)");
	memset(f, 0, sizeof f);
	f[3] = OMCI_DEV_EXTENDED;
	set_be16(f + 8, 5);
	expect(omci_tx_wire_len(f, 19) == 15 && omci_tx_wire_len(f, 14) == 0, "extended TX: 10 + content, no MIC");
	set_be16(f + 8, 1975);
	expect(omci_tx_wire_len(f, OMCI_FRAME_MAX) == 10 + 1966, "extended TX: content capped at 1966 (stock2 0x409d50)");
	f[3] = 0x0C;
	expect(omci_tx_wire_len(f, 48) == 0, "unknown device id: not sendable");
	/* extended receive: length >= 1967 dropped, MIC only flagged, short frame dropped */
	f[3] = OMCI_DEV_EXTENDED;
	set_be16(f + 8, 1967);
	expect(omci_parse(f, OMCI_FRAME_MAX, &m) == -EBADMSG, "extended length 1967 -> dropped (\"too long\")");
	set_be16(f + 8, 4);
	expect(omci_parse(f, 13, &m) == -EBADMSG, "OMCID-FIX(short extended frame): 13 < 10 + 4 -> dropped");
	expect(omci_parse(f, 14, &m) == 0 && m.content_len == 4 && !m.mic_bad, "10 + 4, no MIC bytes: parsed, not flagged");
	expect(omci_parse(f, 18, &m) == 0 && m.mic_bad, "a wrong extended MIC: parsed, flagged");
	f[3] = OMCI_DEV_BASELINE;
	expect(omci_parse(f, 39, &m) == -EBADMSG && omci_parse(f, 40, &m) == 0 && !m.mic_bad,
	       "OMCID-FIX(short baseline frame): < 40 dropped; 40 (no MIC) parsed");
}
/*@ ======================================================================== the class walk (W1218, W1215 P3)
 * mib_me_next steps from prev's own node when prev is a live linked ME of the class, and walks from the head otherwise. Its
 * answer must be the one it always gave — the first instance of the class above prev->instance, read at the call — whatever
 * the caller's loop body did: nothing, deleting prev, deleting prev and creating an ME that takes its node (same class: linked
 * at another place; another class), deleting the next one. Two classes of 400 and 200 instances (past the 512 static nodes:
 * grown nodes walked too), created in a scattered order; the reference is a presence map of each class. */
#define WALK_SPAN 2048u
static bool walk_a[WALK_SPAN], walk_b[WALK_SPAN];
static int walk_ref(const bool *present, int after)
{
	for (u32 i = (u32)(after + 1); i < WALK_SPAN; i++)
		if (present[i])
			return (int)i;
	return -1;
}
static bool walk_is(const struct me *got, const bool *present, int after)
{
	int want = walk_ref(present, after);
	return want < 0 ? got == NULL : got != NULL && got->instance == (u16)want;
}

static u32 walk_count(const bool *present)
{
	u32 n = 0;
	for (u32 i = 0; i < WALK_SPAN; i++)
		n += present[i];
	return n;
}

static void t_fw_walk(void)
{
	static struct mib m;
	enum { A = 268, B = 277 };
	u32 n, bad, steps;
	struct me *p;
	mib_init(&m);
	omcid_rows_mem_set(NULL, NULL);
	memset(walk_a, 0, sizeof walk_a);
	memset(walk_b, 0, sizeof walk_b);
	expect(!mib_me_next(&m, A, NULL) && !mib_me_next(&m, B, NULL), "walk: classes 268 and 277 start empty");
	bad = 0;
	for (u32 i = 0; i < 400; i++) {   /* i * 977 mod 2048: a bijection (977 is odd), so 400 distinct, scattered instances */
		u16 inst = (u16)((i * 977u) % WALK_SPAN);
		bad += !mib_me_create(&m, A, inst, NULL);
		walk_a[inst] = true;
	}
	for (u32 i = 0; i < 200; i++) {
		u16 inst = (u16)((i * 1231u) % WALK_SPAN);
		bad += !mib_me_create(&m, B, inst, NULL);
		walk_b[inst] = true;
	}
	expect(!bad && mib_nodes_grown(&m) > 0, "walk: 400 + 200 MEs made, past the static nodes");
	/* a plain walk: every instance once, in order */
	n = bad = 0;
	for (p = mib_me_next(&m, A, NULL), bad += !walk_is(p, walk_a, -1); p; n++) {
		int at = p->instance;
		p = mib_me_next(&m, A, p);
		bad += !walk_is(p, walk_a, at);
	}
	expect(!bad && n == 400, "walk: a plain walk of 400 visits each in instance order");
	/* the body deletes prev and creates an ME of the SAME class 1000 above it. No node is free before the delete, so the new
	 * ME takes prev's node: the next step reads the new instance and goes on above it, as the walk from the head did */
	n = bad = steps = 0;
	for (p = mib_me_next(&m, A, NULL); p && steps < 4096u; steps++) {
		u16 old = p->instance, up = (u16)(old + 1000u);
		if (old % 2u == 0 && up < WALK_SPAN && !walk_a[up]) {
			bad += mib_me_delete(&m, A, old) != OMCI_MR_OK;
			walk_a[old] = false;
			bad += !mib_me_create(&m, A, up, NULL);
			walk_a[up] = true;
			n += p->instance == up;   /* the node reused (what the case is about) */
		}
		{
			int at = p->instance;
			p = mib_me_next(&m, A, p);
			bad += !walk_is(p, walk_a, at);
		}
	}
	expect(!bad && n > 0 && steps < 4096u, "walk: prev deleted and its node taken by a new ME of the class — the next step is the "
	       "first instance above the new one, as before");
	/* the same with an ME of ANOTHER class taking prev's node: the walk of A reads prev's (now B's) instance */
	n = bad = steps = 0;
	for (p = mib_me_next(&m, A, NULL); p && steps < 4096u; steps++) {
		u16 old = p->instance;
		if (old % 5u == 1 && !walk_b[old]) {
			bad += mib_me_delete(&m, A, old) != OMCI_MR_OK;
			walk_a[old] = false;
			bad += !mib_me_create(&m, B, old, NULL);
			walk_b[old] = true;
			n += p->class_id == B;
		}
		{
			int at = p->instance;
			p = mib_me_next(&m, A, p);
			bad += !walk_is(p, walk_a, at);
		}
	}
	expect(!bad && n > 0, "walk: prev deleted and its node taken by another class's ME — the walk of the class goes on above it");
	/* the body deletes prev (every third), nothing created: the walk goes on from where it was */
	n = bad = 0;
	steps = walk_count(walk_a);
	for (p = mib_me_next(&m, A, NULL); p; n++) {
		if (n % 3u == 0) {
			bad += mib_me_delete(&m, A, p->instance) != OMCI_MR_OK;
			walk_a[p->instance] = false;
		}
		{
			int at = p->instance;   /* (a deleted node keeps its bytes: the walk from the head reads them too) */
			p = mib_me_next(&m, A, p);
			bad += !walk_is(p, walk_a, at);
		}
	}
	expect(!bad && n == steps && walk_count(walk_a) < steps, "walk: deleting prev in the body — every instance still visited once, "
	       "in order");
	/* the body deletes the NEXT instance: never visited */
	n = bad = 0;
	for (p = mib_me_next(&m, A, NULL); p; n++) {
		int nx = walk_ref(walk_a, p->instance), at = p->instance;
		if (nx >= 0 && n % 4u == 0) {
			bad += mib_me_delete(&m, A, (u16)nx) != OMCI_MR_OK;
			walk_a[nx] = false;
		}
		p = mib_me_next(&m, A, p);
		bad += !walk_is(p, walk_a, at);
	}
	expect(!bad && n == walk_count(walk_a), "walk: deleting the next instance in the body — it is skipped");
	/* prev of another class, or a copy outside the MIB: the first instance above its instance */
	bad = n = 0;
	for (struct me *b = mib_me_next(&m, B, NULL); b; b = mib_me_next(&m, B, b), n++) {
		struct me copy = *b;
		bad += !walk_is(mib_me_next(&m, A, b), walk_a, b->instance) + !walk_is(mib_me_next(&m, A, &copy), walk_a, b->instance);
	}
	expect(!bad && n == walk_count(walk_b), "walk: prev an ME of another class, or a copy of one — the first instance above it");
	mib_free(&m);
}
#undef WALK_SPAN

OMCID_UTEST(t_fw_walk);
OMCID_UTEST(t_fw_model);
OMCID_UTEST(t_fw_group_consistency);
OMCID_UTEST(t_fw_fallback_actions);
OMCID_UTEST(t_fw_mibfile_syntax);
OMCID_UTEST(t_fw_mibfile_errors);
OMCID_UTEST(t_fw_mibfile_corpus);
OMCID_UTEST(t_fw_upload_vs_stock2);
OMCID_UTEST(t_fw_upload_extended);
OMCID_UTEST(t_fw_upload_timeout);
OMCID_UTEST(t_fw_copy_rules);
OMCID_UTEST(t_fw_reset_semantics);
OMCID_UTEST(t_fw_lct);
OMCID_UTEST(t_fw_tmpl_inits);
OMCID_UTEST(t_fw_dispatch_rules);
OMCID_UTEST(t_fw_startup_stream);
OMCID_UTEST(t_fw_opts);
OMCID_UTEST(t_fw_omcc);
OMCID_UTEST(t_fw_omcc_later);
OMCID_UTEST(t_fw_omcc_80);
OMCID_UTEST(t_tod_template);
OMCID_UTEST(t_fw_anig);
OMCID_UTEST(t_fw_transport);
OMCID_UTEST(t_fw_hooks);
