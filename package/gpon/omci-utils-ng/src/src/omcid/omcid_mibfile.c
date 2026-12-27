/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_mibfile.c — the MIB TEMPLATE loader (PURE tier): stock2's cfg->mib_on_reset (0x4037b4) and its line parser
 * (0x403cf4), with the tokenizer (0x403c70) and the escape decoder (inline @0x403ea0). TASKS #375 framework layer.
 *
 * WHAT STOCK2 DOES (DATA, md5-5a40144b omcid, decoded 2026-10-13):
 *  file      fopen(-p path, default "/etc/mib.ini"); fgets(buf, 1024) per line (a line > 1023 bytes is read as several
 *            "lines"; the line counter counts reads); the FIRST line whose parse returns non-zero ends the load and is
 *            mib_on_reset's result (0x403808). No section headers ("[...]" is a token like any other — 4.5.0-8311's
 *            [section] support is NOT in stock2).
 *  comment   the first '#' anywhere (even inside quotes) ends the line (0x403cfc).
 *  short     strlen < 2 -> skipped; a trailing "\n" then a "\r" before it are cut.
 *  tokens    space-separated; a token starting with ' or " runs to the SAME quote (spaces kept, no escapes of the
 *            quote); tokens are cut in place. A missing class or instance token -> the line is skipped (0).
 *  prefix    the FIRST CHARACTER of the first token: '*' -> create flags 0 (inactive: "Managed Entity isn't active"),
 *            '?' -> 0x4001 (active + never uploaded), anything else -> 0x4000; '*'/'?' consume the whole first token
 *            (so "*11 0x101" reads class 0x101).
 *  ids       class = (u16)strtol(tok, 0, 0); instance = (u16)strtoul(tok, 0, 0); class|instance == 0 -> skipped.
 *  class     not in the MIB -> "Pass non-supported Managed Entity with id=%u (line %d)", skipped (0).
 *  attrs     attribute k = the k-th following token, k <= 16, the image is a zeroed 376-byte buffer:
 *              the attribute's OMCC mask lacks the current version bit -> "Attribute #%u: version mask (0x%x) not
 *              supported" and STOP reading attributes (the ME is still created); an attribute the class does not have
 *              (mask 0 / size lookup -7) -> stop the same way;
 *              decode escapes in place: \0 NUL, \s space, \xHH byte, a trailing lone '\' ends the token; any other
 *              \c, or a decoded token reaching 255 bytes -> "Can't parse token '%s' on line %u", the load FAILS (-1);
 *              PTR/BF/SINT/UINT/ENUM: size 1/2/4 = strtoul(tok,0,0) stored big-endian, size 8 = strtoull; any other
 *              size -> "Invalid Managed Entity ... size", FAIL (-1); STR: memcpy(size) from the decoded token;
 *              TBL -> "Managed Entities with tableattribute could not be created!", FAIL (-1).
 *  create    mib_me_create(ctx, flags, class, instance, image, suppress 0xffff) (0x40737c -> 0x40be20); an error
 *            (e.g. the instance already exists, an init/update failure) -> "Managed Entity %u@%u creation error %d",
 *            the load FAILS with it. (Ours then names the attributes the class's validator refused: say_create.)
 * OMCID-FIX(short string token): for a STR attribute stock2 copies `size` bytes from the decoded token's position in the
 *  1024-byte line buffer — a token shorter than size - 1 brings in the rest of the line (the next tokens' raw text) or
 *  stale bytes of an earlier, longer line. We copy the decoded token and zero-fill. No shipped template differs: a scan
 *  of stock2's 37 etc/mibs files with the same tokenizer finds no STR token shorter than its attribute (DATA, scratch
 *  strcheck.py: 0 issues). The ASCII copy of a non-string-looking STR value is faithful (OLT-G attr 4 "0x0000…" is
 *  uploaded as the bytes "0x000000000000" by stock2 — harness final_pptp.json upload row 18).
 *
 * THE TRANSFORM STAGE (TASKS #619, DECISIONS D34, 2026-10-15; omcid_config.h): omcid_mibfile_load_x runs a parsed line
 *  (class, instance, the image, how many attributes the line stored) through the configured transforms BEFORE
 *  mib_me_create_ex — omcid.sh's Phase 7b (identity, VEIP prx126, pon_slot, ME 6 version), which until r653 rewrote the
 *  template TEXT with sed / awk into /tmp/omcid_mib.ini. Every shipped template x every option gives the same MEs, bytes
 *  and MIB-upload stream as the r653 working copy (`make test-mib_build_equiv`). The stage acts on the PARSED values: a
 *  line written in another form than the shipped templates' (a decimal instance id, several blanks, a quoted id) is
 *  transformed as the loader reads it, where omcid.sh's patterns matched only the literal form (DEVIATIONS §G "OUR omcid
 *  configures itself"). The command pipe's `mec` (omcid_mibfile_line) is never transformed.
 * THE MODEL'S ROWS (W1334 §5.3 THE MECHANISM "The build", part M2; omcid_library.h THE COMPILED ROWS): under a running model
 *  whose rows are compiled, omcid_mibfile_load_x loads the template text it is handed — the shape in force's: the module's or
 *  the owner's named one, every line of an engine-owned class and of a class no statement in force decodes, the others the
 *  model's (omcid_persona_inst_line: the line's class read before its parse), and of a class DECODED IN ITS IDS ALONE (part M9)
 *  the lines whose id, read after the transform stage, a row in force gives (omcid_persona_inst_line_at) — or the model's own
 *  text whole where it is the shape; then the model's generated texts of the evidence classes in force, their sections read in
 *  the model's mode, a line of a class the module gives skipped (an engine-owned row's; a class in its ids alone has none). One build, one edit log, the added instances after the last line. A model without rows:
 *  the template alone, every line (as before). A line of the generated texts is a ROW'S INSTANCE: the class entry's defaults
 *  are laid into its image at the attributes the row does not name, before the transform stage and its making (THE CLASS'S
 *  INITIAL IMAGE, W1334 §5.3, part M4b: omcid_persona_row_image) — a line holds the row's bytes and never a default.
 * THE ADDED INSTANCES (W866, TASKS #633 MT1; omcid_config.h "ip_hosts"): after the template's last line, gpon.onu.ip_hosts
 *  N >= 2 makes the MIB show the OLT N IP host config data (ME 134) instances: those the build already shows, then instances
 *  of the lowest numbers the MIB does not hold — an image of zeros, the create flags of a plain line (active, uploaded) +
 *  OMCID_MECREATE_NO_IF (no interface, omcid_me_uni.c) — until N are shown (0 .. N-1 where the module's IP host is instance 0;
 *  under a model that shows the OLT IP host 1 alone, 0 and 2 .. N-1: r684 part IH1 — it counted from instance 0 until then,
 *  which such a model holds hidden or not at all). None when the module's IP host (THE IP host's rule, omcid_me_uni.c) is not
 *  shown or there is none (OMCID-FIX(one ip host)). Each is logged as an ADD edit (status `mib.edits.added`). A creation error fails the load like a
 *  line's would. OMCID-FIX(ip hosts option): stock2 has no such option; its MIB holds the template's ME 134 lines only.
 */
#include "omcid.h"
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx) */
#include "omcid_config.h"  /* the transform stage's configuration and its edit log */
#include "omcid_uni.h"     /* r684 part IH1: THE IP host (the module's, which ip_hosts counts from) */
#include "omcid_persona.h" /* the persona's circuit-pack vendor */ /*@ TASKS #687 */
#include "omcid_present.h"   /*@ W1440 S3: the ANI-side card pair at the stated id */
#include "omcid_olt.h"     /* the base's mode in force (its text's sections) */ /*@ W1344 */
#include "base/base.h"
#include "omng_mibtok.h"   /*@ the line reader, the cut, the tokenizer (0x403c70) and the escape decoder (0x403ea0-0x403f6e): ONE
                            * home, the profile applet's scan reads a template with them too (W1334 P1c, P1d) */
#include <string.h>
#include <stdio.h>

/* C strtoul/strtoull/strtol with base 0 (uClibc semantics): leading white space, one sign, 0x / 0 prefixes, the
 * first invalid character ends it, no digits = 0, overflow clamps (unsigned: all ones; signed: LONG_MAX / LONG_MIN). */
static u64 c_strto(const char *s, u32 bits, bool is_signed)
{
	u64 v = 0, lim = bits >= 64 ? ~0ull : ((1ull << bits) - 1);
	u32 base = 10;
	bool neg = false, ovf = false;
	while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
		s++;
	if (*s == '+' || *s == '-')
		neg = *s++ == '-';
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && hex_digit(s[2]) >= 0) {
		base = 16;
		s += 2;
	} else if (s[0] == '0') {
		base = 8;
	}
	for (;;) {
		int d = hex_digit(*s);
		if (d < 0 || (u32)d >= base)
			break;
		if (v > (lim - (u64)d) / base)
			ovf = true;
		else
			v = v * base + (u64)d;
		s++;
	}
	if (is_signed) {
		u64 smax = lim >> 1;
		if (ovf || v > smax + (neg ? 1 : 0))
			return neg ? (smax + 1) & lim : smax;   /* LONG_MIN / LONG_MAX */
		return neg ? (0 - v) & lim : v;
	}
	if (ovf)
		return lim;
	return neg ? (0 - v) & lim : v;
}

static void say(struct omcid_mibfile_res *res, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void say(struct omcid_mibfile_res *res, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(res->msg, sizeof res->msg, fmt, ap);
	va_end(ap);
}

/*@ OMCID-FIX(creation names refused attributes)
 * W1334 part M12: a creation the load stops at — the class, the instance, the error (stock2's words) and, when its class's
 * validator refused the image, the attributes it refused (struct mib create_refused, OMCI order: bit 15 = attribute 1); `why`
 * follows them */
static void say_create(struct omcid_mibfile_res *res, const struct mib *m, u16 cls_id, u16 inst, int err, const char *why)
{
	char at[96] = "";   /* (all sixteen: 87 characters) */
	u32 n = 0;
	for (u8 a = 1; a <= 16 && n < sizeof at; a++)
		if (m->create_refused & (u16)(0x8000u >> (a - 1)))
			n += (u32)snprintf(at + n, sizeof at - n, "%s%u", n ? ", " : ": its class refuses attribute(s) ", (unsigned)a);
	say(res, "[omcid] Managed Entity %u@%u creation error %d%s%s", cls_id, inst, err, at, why);
}

static const struct me_attr *class_attr(const struct me_class *cls, u8 n)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static void put_be(u8 *p, u64 v, u32 size)
{
	for (u32 i = 0; i < size; i++)
		p[i] = (u8)(v >> (8 * (size - 1 - i)));
}

/* st persists across the lines of one load, as stock2's tokenizer statics do (a line whose first token is empty then
 * continues from the previous line's `end` — faithful, harmless: such a line resolves to class/instance 0, skipped).
 * The parse half: 1 = a line to create (*cls_out, *inst_out, *flags_out, data = the image), 0 = skipped, <0 = the load
 * fails. The command pipe's `mec` runs the same half on its argument (omcid_mibfile_line). */
static int line_image(struct omci_ctx *ctx, struct mib *m, struct omng_mibtok_state *st, char *buf, u32 line,
		      struct omcid_mibfile_res *res, u16 *cls_out, u16 *inst_out, u32 *flags_out, u8 *data, u32 *nstored)
{
	u32 flags, len, attr;
	u16 cls_id, inst;
	u32 inst_full;
	const struct me_class *cls;
	const struct omcid_model_class *mc;
	char *tok;
	(void)ctx;

	OMNG_MIBTOK_CUT(buf, len);
	if (len < 2)
		return 0;

	tok = omng_mibtok_next(st, buf);
	if (!tok)
		return 0;
	if (*tok == '*' || *tok == '?') {
		flags = *tok == '*' ? 0u : OMCID_MECREATE_ACTIVE | OMCID_MECREATE_HIDDEN;
		tok = omng_mibtok_next(st, NULL);
		if (!tok)
			return 0;
	} else {
		flags = OMCID_MECREATE_ACTIVE;
	}
	cls_id = (u16)c_strto(tok, 32, true);
	tok = omng_mibtok_next(st, NULL);
	if (!tok)
		return 0;
	inst_full = (u32)c_strto(tok, 32, false);
	inst = (u16)inst_full;
	if ((u16)((u32)cls_id | inst_full) == 0)   /*@ `or s1,v0; zeh s1; beqz` @0x403d8c */
		return 0;
	if (!(flags & OMCID_MECREATE_ACTIVE)) {
		res->inactive++;
		say(res, "[omcid] Managed Entity isn't active: class_id=%u instance_id=%u (line %d)", cls_id, inst, (int)line);
	}
	/*@ stock2 0x40803c omci_me_is_supported (@0x403db4): the class lookup 0x40be04 alone, 0 or -8 */
	cls = mib_class_lookup(m, cls_id);
	if (!cls) {
		res->unsupported++;
		say(res, "[omcid] Pass non-supported Managed Entity with id=%u (line %d)", cls_id, (int)line);
		return 0;
	}
	mc = omcid_model_of(cls);
	memset(data, 0, OMCID_ME_DATA_MAX);
	attr = 1;
	tok = omng_mibtok_next(st, NULL);
	while (tok) {
		/*@ per attribute, stock2 asks the record (each getter: omcid_cli.c attr_info's table): the version mask
		 * (stock2 0x407714 omci_me_attr_version_get @0x403df4), the size, the image offset (stock2 0x407c0c
		 * omci_me_attr_offset_get @0x403e62: the entry's word +8, -7 when the attribute is absent) and the format
		 * (stock2 0x407b6c omci_me_attr_type_get @0x403e7a) — here the model row's omcc_mask / size / fmt and the
		 * class's me_attr offset */
		const struct me_attr *at = class_attr(cls, (u8)attr);
		const struct omcid_model_attr *ma = omcid_model_attr(mc, (u8)attr);
		/* an attribute the stock ONT in force has at an OMCC version where stock2's record
		 * leaves it out (its class fact `present`) is loaded from the template, as the MIB upload sends it (omcid_mib.c
		 * me_copy honours the same fact) */ /*@ TASKS #748 (W1189, the GR241) */
		const struct omcid_lib_class *oem = omcid_persona_class_fact((u16)cls_id);
		u32 omask = ma ? ma->omcc_mask : (at ? 0xffffu : 0u);
		u32 fmt, dlen = 0;
		if (!(omask & omcid_omcc_mask(m->ctx)) && !(oem && attr <= 16 && (oem->present & omci_attr_bit((u8)attr)))) {
			say(res, "[omcid] Attribute #%u:  version mask (0x%x) not supported %u@%u (line %d)",
			    attr, omask, cls_id, inst, (int)line);
			break;
		}
		if (!at) {
			say(res, "[omcid] Can't get attribute #%u size of %u@%u (line %d)", attr, cls_id, inst, (int)line);
			break;
		}
		fmt = ma ? ma->fmt : (at->size == 1 || at->size == 2 || at->size == 4 || at->size == 8 ? OMCID_FMT_UINT
												   : OMCID_FMT_STR);
		if (omng_mibtok_decode(tok, &dlen)) {
			say(res, "[omcid] Can't parse token '%s' on line %u", tok, line);
			return -1;
		}
		if (at->offset + at->size > OMCID_ME_DATA_MAX)
			return -1;   /* cannot happen: gen_model.py bounds every class to 376 B */
		switch (fmt) {
		case OMCID_FMT_PTR:
		case OMCID_FMT_BF:
		case OMCID_FMT_SINT:
		case OMCID_FMT_UINT:
		case OMCID_FMT_ENUM:
			if (at->size == 1 || at->size == 2 || at->size == 4) {
				put_be(data + at->offset, c_strto(tok, 32, false), at->size);
			} else if (at->size == 8) {
				put_be(data + at->offset, c_strto(tok, 64, false), 8);
			} else {
				say(res, "[omcid] Invalid Managed Entity %u@%uattribute #%u size = %u", cls_id, inst, attr,
				    (u32)at->size);
				return -1;
			}
			break;
		case OMCID_FMT_STR:
			/*@ OMCID-FIX(short string token): the decoded token, zero-filled to size (see the file head) */
			memcpy(data + at->offset, tok, dlen < at->size ? dlen : at->size);
			break;
		case OMCID_FMT_TBL:
			say(res, "[omcid] Managed Entities with tableattribute could not be created!");
			return -1;
		default:
			say(res, "[omcid] Unknow ME attribute!");
			return -1;
		}
		attr++;
		tok = omng_mibtok_next(st, NULL);
		if (attr == 17)
			break;
	}
	*cls_out = cls_id;
	*inst_out = inst;
	*flags_out = flags;
	*nstored = attr - 1;   /* the attributes the line stored (the loop stops at the first it cannot) */
	return 1;
}

/*@ ---- the transform stage (TASKS #619; omcid_config.h) ---- */
static void xf_log(struct omcid_mib_xform *xf, u8 kind, u16 cls, u16 from, u16 to, u8 attr, const u8 *b, u32 len);

/* 0, or the failed creation's error (the load fails with it) */ /*@ W866 (the file head, "THE ADDED INSTANCES") */
static int xf_ip_hosts(struct omci_ctx *ctx, struct mib *m, struct omcid_mibfile_res *res, struct omcid_mib_xform *xf)
{
	static u8 zero[OMCID_ME_DATA_MAX];
	const struct me *own;
	u32 shown = 0;
	xf->ip_hosts_no_base = false;
	if (!xf->ip_hosts)
		return 0;
	own = omcid_iphost_pick(m);
	if (!own || !omcid_me_uploaded(m, own)) {
		xf->ip_hosts_no_base = true;   /* the OLT is shown no IP host of the module's: none added (logged by omcid_cfg_log, in the
						* status) */
		return 0;
	}
	for (const struct me *me = mib_me_next(m, 134, NULL); me; me = mib_me_next(m, 134, me))
		shown += omcid_me_uploaded(m, me) ? 1u : 0u;
	for (u16 k = 0; shown < xf->ip_hosts && k < OMCID_IP_HOSTS_MAX; k++) {
		int err = 0;
		struct me *me;
		if (mib_me_find(m, 134, k))
			continue;              /* the template's own line for it stands */
		me = mib_me_create_ex(ctx, m, 134, k, OMCID_MECREATE_ACTIVE | OMCID_MECREATE_NO_IF, zero, &err);
		if (!me) {
			say_create(res, m, 134u, k, err, " (gpon.onu.ip_hosts)");
			return err ? err : -1;
		}
		res->created++;
		xf_log(xf, OMCID_XF_EDIT_ADD, 134, k, k, 0, NULL, 0);
		if (!omcid_me_uploaded(m, me))
			break;                 /* (an instance the model in force holds out of the upload: another adds nothing) */
		shown++;
	}
	return 0;
}

static void xf_log(struct omcid_mib_xform *xf, u8 kind, u16 cls, u16 from, u16 to, u8 attr, const u8 *b, u32 len)
{
	struct omcid_xf_edit *e;
	if (xf->nedit >= OMCID_XF_EDIT_MAX) {
		xf->edit_trunc = true;
		return;
	}
	e = &xf->edit[xf->nedit++];
	memset(e, 0, sizeof *e);
	e->kind = kind;
	e->cls = cls;
	e->from = from;
	e->to = to;
	e->attr = attr;
	e->len = (u8)(len > sizeof e->bytes ? sizeof e->bytes : len);
	if (b)
		memcpy(e->bytes, b, e->len);
}

/* attribute `attr` := v[0..n) when the line stored it (attr <= nstored) and its bytes differ; logged as `kind` */
static void xf_set(struct omcid_mib_xform *xf, const struct me_class *cls, u16 cls_id, u16 inst, u8 *data, u32 nstored,
		   u8 attr, const u8 *v, u32 n, u8 kind)
{
	const struct me_attr *at = class_attr(cls, attr);
	if (!at || attr > nstored || at->size != n || at->offset + n > OMCID_ME_DATA_MAX)
		return;
	if (memcmp(data + at->offset, v, n) == 0)
		return;
	memcpy(data + at->offset, v, n);
	xf_log(xf, kind, cls_id, inst, inst, attr, v, n);
}

/* the UNI-side MEs whose id is slot then port (omcid.sh mib_slot_patch: ME 11, 264, 329 + the ALU per-UNI MEs) */
static bool xf_slot_port(u16 c)
{
	return c == 11 || c == 264 || c == 329 || c == 65297 || c == 65301 || c == 65305 || c == 65306;
}

/*@ one line through the transform stage. own: the line is the SHAPE'S TEMPLATE'S — the module's, the owner's named one, a
 * model's own text: the module's own instances (W1334 §5.3 THE ENGINE-OWNED CLASSES "THE SLOT MOVES THE MODULE'S OWN
 * INSTANCES", part M14 (i)) — the slot move acts on it; a line of the model's GENERATED text (a row's instance: its id is the
 * stock ONT's as decoded) takes the identity's edits alone, so the edit log holds no move and no value edit of a row's instance
 * (until M14 the slot moved a row's cardholder onto another row's: the MIB build failed). The VEIP layout's edit is of class 329,
 * an engine-owned class whose generated lines the build never lays (omcid_persona_inst_line): the template's lines alone */
static void xform_line(struct omcid_mib_xform *xf, const struct me_class *cls, u16 cls_id, u16 *inst, u8 *data, u32 nstored,
		       bool own)
{
	u16 in = *inst, out = in;
	if (own && xf->slot >= 0) {   /* persona-mutant:xf_own_slot */
		u16 ss = (u16)xf->slot;
		/*@ G.988 §9.1.5 / §9.1.6: the UNI's cardholder / circuit pack 0xXX01 -> 0x01SS (ANI 0x0180, POTS 0x0106 kept) */
		if ((cls_id == 5 || cls_id == 6) && (in & 0xffu) == 0x01u)
			out = (u16)(0x0100u | ss);
		/* every port of slot 1 0x01PP -> 0xSSPP (POTS UNI-G 0x06PP kept) */ /*@ §9.5.1 / §9.5.5 / §9.12.1 */
		else if (xf_slot_port(cls_id) && (in >> 8) == 0x01u)
			out = (u16)(ss << 8 | (in & 0xffu));
		if (out != in)
			xf_log(xf, OMCID_XF_EDIT_MOVE, cls_id, in, out, 0, NULL, 0);
		/* a priority queue's related port (attribute 6) 0x01PPqqqq -> 0xSSPPqqqq (upstream 0x80.. kept) */ /*@ §9.2.10 */
		if (cls_id == 277) {
			const struct me_attr *at = class_attr(cls, 6);
			if (at && at->size == 4 && nstored >= 6 && data[at->offset] == 0x01u) {
				u8 v[4];
				memcpy(v, data + at->offset, 4);
				v[0] = (u8)ss;
				xf_set(xf, cls, cls_id, out, data, nstored, 6, v, 4, OMCID_XF_EDIT_VALUE);
			}
		}
	}
	*inst = out;
	if (xf->prx126 && cls_id == 329) {   /* (a template's line alone: a generated 329 line is never laid — engine-owned) */
		/* the 8311 / PRX126 VEIP: its TCP/UDP pointer (attribute 4) is the null pointer 0xffff */
		static const u8 nullp[2] = { 0xff, 0xff };
		xf_set(xf, cls, cls_id, out, data, nstored, 4, nullp, 2, OMCID_XF_EDIT_VALUE);
	}
	/*@ the identity (TASKS #621, omcid_config.h): ONU-G 256/0 vendor id + version, ONU2-G 257/0 equipment id, every circuit
	 * pack's version / vendor id / equipment id — the bytes the OLT reads (the inits write the same where stock2 reads the
	 * EEPROM, omcid_me_equip.c). OMCID-FIX(identity from uci): stock2 takes them from the EEPROM and the template */
	if (xf->ident && xf->id) {
		const struct omcid_ident *id = xf->id;
		if (cls_id == 256 && in == 0) {
			if (id->vendor_src == OMCID_ID_CONFIG)
				xf_set(xf, cls, cls_id, out, data, nstored, 1, id->vendor, sizeof id->vendor, OMCID_XF_EDIT_IDENT);
			if (id->version_set)
				xf_set(xf, cls, cls_id, out, data, nstored, 2, id->version, sizeof id->version, OMCID_XF_EDIT_IDENT);
		}
		if (cls_id == 257 && in == 0 && (id->equip_src == OMCID_ID_CONFIG || id->equip_pad))
			xf_set(xf, cls, cls_id, out, data, nstored, 1, id->equip, sizeof id->equip, OMCID_XF_EDIT_IDENT);
		if (cls_id == 6 && !(id->card_laid & (1u << gk_ucell_kind_of(6, 5)))) {
			/*@ the vendor id stock2's init reads with ONU-G's — TASKS #687: the persona's OEM keeps the template's on its circuit
			 * packs (the FGW6: BRCM) */
			if (id->vendor_src == OMCID_ID_CONFIG && !omcid_persona_quirk(OMCID_PQ_CP_VENDOR_FROM_MIB))
				xf_set(xf, cls, cls_id, out, data, nstored, 5, id->vendor, 4, OMCID_XF_EDIT_IDENT);
		}
		if (cls_id == 5 || cls_id == 6) {
			/*@ W1446 IDR: THE CARD-IDENTITY DERIVATION (omcid_config.h card_src) — every kind of the class the identity lays, over
			 * the line's value (7b.3's version and r657's me6-identity are its presets 1 and all) */
			unsigned kc, ka, kw;
			for (u32 i = 0; i < 6u && gk_ucell_kind(i, &kc, &ka, &kw); i++)
				if (kc == cls_id && (id->card_laid & (1u << i)))
					xf_set(xf, cls, cls_id, out, data, nstored, (u8)ka, id->card_val[i], kw, OMCID_XF_EDIT_IDENT);
		}
	}
}

/*@ filt (load_text's): 2 the line is the model's generated text's (a row's instance): THE CLASS'S INITIAL IMAGE (W1334 §5.3,
 * part M4b, moment (b)) — the class entry's defaults into the line's image at the attributes the row does not name, before the
 * transform stage and the instance's making (its class's init then runs on that image: omcid_persona.c); 1 the template of the
 * shape in force under a model with rows: a line of a class in its ids alone is laid only where a row in force gives its id,
 * read AFTER the transform (part M9: omcid_persona_inst_line_at) — a line not laid leaves no edit in the transform's log */
static int parse_line(struct omci_ctx *ctx, struct mib *m, struct omng_mibtok_state *st, char *buf, u32 line,
		      struct omcid_mibfile_res *res, struct omcid_mib_xform *xf, int filt)
{
	u8 data[OMCID_ME_DATA_MAX];
	u16 cls_id = 0, inst = 0;
	u32 flags = 0, nstored = 0, nedit = xf ? xf->nedit : 0u;
	bool trunc = xf && xf->edit_trunc;
	int err = 0, rc = line_image(ctx, m, st, buf, line, res, &cls_id, &inst, &flags, data, &nstored);
	if (rc <= 0)
		return rc;
	if (filt == 2)
		omcid_persona_row_image(mib_class_lookup(m, cls_id), cls_id, inst, data);   /* persona-mutant:image_row */
	/*@ OMCID-FIX(mib transform stage): stock2 creates the file's lines as written; ours transforms them (UCI start) */
	if (xf && xf->active)
		xform_line(xf, mib_class_lookup(m, cls_id), cls_id, &inst, data, nstored, filt != 2);
	/*@ W1440 S3 (design §2.7, the M25 way: the engine's instance IS at the stated id, no conversion): under a model with rows the
	 * module's ANI-side card pair — the template's cardholder / circuit pack line of a PON plug-in type (0x0180) — is laid at the
	 * id the model's rows state for a card of a PON type (omcid_present_ani_id: a class in its ids alone, a row in force; none =
	 * where it stands). Nothing reads the template's ANI-side id (grep of src/, tools/ and the pages: a comment alone) */
	if (filt == 1 && (cls_id == 5 || cls_id == 6)) {
		const struct me_attr *t = class_attr(mib_class_lookup(m, cls_id), 1);
		int ani = t && nstored >= 1 && omcid_present_pon_type(data[t->offset]) ? omcid_present_ani_id() : -1;
		if (ani >= 0)
			inst = (u16)ani;
	}
	if (filt == 1 && !omcid_persona_inst_line_at(m, cls_id, inst)) {   /* persona-mutant:alone_line_at */
		if (xf) {
			xf->nedit = nedit;
			xf->edit_trunc = trunc;
		}
		return 0;
	}
	/* the line laid at an id a row in force gives takes that row's upload statement */ /*@ W1435 §3.2 (part M32 (3)) */
	if (filt == 1 && omcid_persona_row_hides(cls_id, inst))   /* persona-mutant:row_hides_laid */
		flags |= OMCID_MECREATE_HIDDEN;
	if (!mib_me_create_ex(ctx, m, cls_id, inst, flags, data, &err)) {
		say_create(res, m, cls_id, inst, err, "");
		return err ? err : -1;
	}
	res->created++;
	return 0;
}

int omcid_mibfile_line(struct omci_ctx *ctx, struct mib *m, char *line, struct omcid_mibfile_res *res, u16 *cls,
		       u16 *inst, u32 *flags, u8 *data)
{
	struct omcid_mibfile_res dummy;
	struct omng_mibtok_state st;
	u32 nstored = 0;
	if (!res)
		res = &dummy;
	memset(res, 0, sizeof *res);
	st.end = line;
	st.real_end = line;
	return line_image(ctx, m, &st, line, 0, res, cls, inst, flags, data, &nstored);
}

int omcid_mibfile_load(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res)
{
	return omcid_mibfile_load_x(ctx, m, text, len, res, NULL);
}

int omcid_mibfile_section(const char *line, u32 len, const struct omcid_persona *p, int mode)
{
	const char *e = memchr(line, ']', len), *q = line + 1, *w;
	u32 nid = 0;
	bool any = false;
	if (!len || line[0] != '[' || !e)
		return -1;
	for (const char *t = e + 1; t < line + len; t++)
		if (*t != ' ' && *t != '\t' && *t != '\r' && *t != '\n')
			return -1;   /* nothing after the header */
	while (q < e && *q == ' ')
		q++;
	w = q;
	while (q < e && *q != ' ')
		q++;
	if ((u32)(q - w) == 6u && !memcmp(w, "common", 6)) {
		while (q < e && *q == ' ')
			q++;
		return q == e ? 1 : -1;
	}
	if ((u32)(q - w) != 4u || memcmp(w, "mode", 4))
		return -1;
	for (;;) {
		bool known = false;
		while (q < e && *q == ' ')
			q++;
		if (q >= e)
			break;
		w = q;
		while (q < e && *q != ' ')
			q++;
		if (++nid > 8u)
			return -1;
		for (u8 k = 0; p && k < p->nmodes; k++)
			if (strlen(p->modes[k].name) == (size_t)(q - w) && !memcmp(p->modes[k].name, w, (size_t)(q - w))) {
				known = true;
				any = any || (int)k == mode;
			}
		if (!known)
			return -1;
	}
	return nid ? (any ? 1 : 0) : -1;   /* persona-mutant:mode_section */
}

/* the class a line names — its first token, after a '*' / '?' token of its own or in front (stock2's prefix
 * consumes the whole first token) — read without the tokenizer's state; -1 = none the build can judge (an empty, comment or
 * quoted line: the loader reads it as it always did) */ /*@ W1334 part M2 */
static long line_class(const char *buf)
{
	char tok[16];
	u32 n = 0;
	const char *p = buf;
	while (*p == ' ')
		p++;
	if (*p == '*' || *p == '?') {
		while (*p && *p != ' ' && *p != '\n' && *p != '\r')
			p++;
		while (*p == ' ')
			p++;
	}
	if (!*p || *p == '#' || *p == '\n' || *p == '\r' || *p == '\'' || *p == '"')
		return -1;
	while (*p && *p != ' ' && *p != '#' && *p != '\n' && *p != '\r' && n < sizeof tok - 1)
		tok[n++] = *p++;
	tok[n] = 0;
	return (long)(u16)c_strto(tok, 32, true);
}

/*@ ONE text's lines (the loader's loop): sp / mode = the persona whose modes its section headers name and the mode they are read
 * in; filt (W1334 part M2, omcid_persona_inst_line): 0 every line, 1 the template of the shape in force under a model with
 * rows, 2 the model's generated text */
static int load_text(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res,
		     struct omcid_mib_xform *xf, const struct omcid_persona *sp, int mode, int filt)
{
	static char buf[OMNG_MIBTOK_LINE_CAP];   /* stock2's fgets buffer: one per daemon (single-threaded loader) */
	struct omng_mibtok_state st;
	u32 pos = 0;
	int use = 1;
	st.end = buf;                /* stock2's statics start NULL; any pointer at the buffer start is equivalent here */
	st.real_end = buf;
	while (pos < len) {
		u32 n;
		int rc;
		OMNG_MIBTOK_GETLINE(text, len, pos, buf, n);
		res->lines++;
		/*@ OMCID-FIX(template mode sections): stock2 reads a '[' line as class 0 (skipped) and loads every line after it; a
		 * persona's text holds the OEM's templates per mode (the Sercomm FGS202's two, W1325 §2.3) */
		if (buf[0] == '[') {
			use = omcid_mibfile_section(buf, n, sp, mode);
			if (use < 0) {
				say(res, "[omcid] Unknown MIB section '%.*s' on line %u", (int)(strcspn(buf, "\r\n") < 40u ?
				    strcspn(buf, "\r\n") : 40u), buf, res->lines);
				res->err = -1;
				res->err_line = res->lines;
				return -1;
			}
			res->sections++;
			continue;
		}
		if (!use) {
			res->mode_skipped++;
			continue;
		}
		if (filt) {   /* a class the other text gives (the module's template / the model's lines) */ /*@ W1334 part M2 */
			long c = line_class(buf);
			if (c >= 0 && !omcid_persona_inst_line((u16)c, filt == 2))
				continue;
		}
		rc = parse_line(ctx, m, &st, buf, res->lines, res, xf, filt);
		if (rc) {
			res->err = rc;
			res->err_line = res->lines;
			return rc;
		}
	}
	return 0;
}

int omcid_mibfile_load_x(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res,
			 struct omcid_mib_xform *xf)
{
	struct omcid_mibfile_res dummy;
	const struct omcid_persona *b = omcid_persona_get();
	bool rows = b && b->inst;
	int rc;
	if (!res)
		res = &dummy;
	memset(res, 0, sizeof *res);
	if (xf) {                    /* the edit log is the LAST build's */
		xf->builds++;
		xf->nedit = 0;
		xf->edit_trunc = false;
	}
	rc = load_text(ctx, m, text, len, res, xf, NULL, omcid_mode_of(NULL), rows ? 1 : 0);
	for (u8 k = 0; !rc && rows && k < 2u; k++) {
		u32 tl = 0;
		const char *t = omcid_persona_inst_text(k ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL, &tl);   /* persona-mutant:inst_build_rows */
		if (t)
			rc = load_text(ctx, m, t, tl, res, xf, b, omcid_mode_of(b), 2);
	}
	if (!rc && xf && xf->active) {
		rc = xf_ip_hosts(ctx, m, res, xf);   /* after the last line (err_line 0: no line stopped it) */ /*@ W866 */
		if (rc)
			res->err = rc;
	}
	return rc;
}

