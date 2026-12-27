/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gpon_keys.c — THE option validator (W1023): one function every writer and the bring-up call, over the option table's form
 * columns (gpon_keys.h GPON_KEYS[]: kind, lo, hi, arg; the instance and its lookups are gpon_keys_table.c). Why one: a writer that refuses nothing hands the reader a value it then refuses where nobody
 * sees it — `omng agent try` accepted uvlan=banana and 99999 and the refusal appeared only after the apply, in the Service Map
 * (W1022 50, 51); an out-of-range rogue repeat count made the bring-up's gtc_cfg_set fail as a whole, so the PLOAM password was
 * never set and one ERR line was the only sign (W1020 O3). Where a reader has a grammar of its own this file CALLS that
 * grammar instead of restating it: the identity texts (omng_ident.h), the local intent (omng_intent.c, omcid's own parser), the
 * GPON serial and the PLOAM password (config_onu co_pure.c, what the boot hands the driver), the OMCC versions (co_omcc_known, the
 * list omcid's MIB build uses), the SFP A0h fields and bit rate (sfp_img.c, what the EEPROM monitor writes), the owner's identity
 * rows (omng_prof_rows.h: the library loader's and omcid's resolver's one grammar, W1189 §1.3). PURE. */
#include "gpon_keys.h"
#include "omng_ident.h"
#include "omng_intent.h"
#include "omng_prof_rows.h"
#include "profile_fields.h"   /* the custom profile's cells and policy rows */ /*@ W1334 §5.6 */
#include "../config_onu/co_pure.h"
#include "../sfp_i2c/sfp_img.h"
#include "base/base.h"
#include "str/str.h"
#include "omng_mac_home.h"   /* omng_netdev_rule: netifd's netdev rule (N3) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t gk_tsv_text(const char *s, char *out, size_t cap)
{
	size_t n = 0;
	if (!s || !*s)
		s = "-";
	for (; *s; s++) {
		const char *e = *s == '\\' ? "\\\\" : *s == '\n' ? "\\n" : *s == '\f' ? "\\f" : *s == '\t' ? "\\t" : *s == '\r' ? "\\r" : NULL;
		size_t l = e ? 2u : 1u;
		if (n + l >= cap) {
			if (cap)
				out[0] = 0;
			return 0;
		}
		memcpy(out + n, e ? e : s, l);
		n += l;
	}
	out[n] = 0;
	return n;
}

static bool secret_key(const char *key)
{
	const struct gpon_key *k = gk_row(key);
	return k && ((k->flags & GK_SECRET) || k->kind == GKF_UCELL);   /*@ (W1446 ED1: the unit's own card values: never quoted either) */
}

/*@ the values of an enum, and of a flag (W1280: "0|1", or its own arg — gpon.onu.disable_rx_los_status takes "1" only) */
static const char *enum_arg(const struct gpon_key *f)
{
	return f->kind == GKF_FLAG && !f->arg ? "0|1" : f->arg;
}

/* a decimal number, digits only (no sign, no blank, no leading '+'), within lo..hi */
static bool dec_in(const char *s, unsigned lo, unsigned hi)
{
	unsigned long long x = 0;
	if (!*s)
		return false;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return false;
		x = x * 10u + (unsigned)(*s - '0');
		if (x > 0xffffffffull)
			return false;
	}
	return x >= lo && x <= hi;
}

/* THE LCT device rule (gpon_keys.h gk_lct_device): netifd's rule for an interface's netdev, which the MAC home rule uses for
 * every interface (omng_mac_home.h omng_netdev_rule — one implementation) */
void gk_lct_device(char *out, size_t cap, const char *netifd_dev, const char *device, const char *ifname)
{
	omng_netdev_rule(out, cap, netifd_dev, device, ifname);
}

/*@ THE number grammar of the options omcid reads as a mask or an id (GKF_NUM; gk_num in gpon_keys.h) — the row grammar's own
 * (omng_prof_rows.c omng_num_parse: a custom profile's policy item takes a value of a `num:` form, W1334 §5.6), so one text */
bool gk_num(const char *s, unsigned *out)
{
	return omng_num_parse(s, out);
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

/* the word of list ("a|b") that v names — in any case when anycase (GKF_ENUM lo 1) — or NULL; *len its length */
static const char *enum_find(const char *list, const char *v, bool anycase, size_t *len)
{
	size_t n = strlen(v);
	for (const char *p = list; p && *p;) {
		const char *e = strchr(p, '|');
		size_t l = e ? (size_t)(e - p) : strlen(p), k = 0;
		while (l == n && k < n && (anycase ? lower(p[k]) == lower(v[k]) : p[k] == v[k]))
			k++;
		if (l == n && k == n) {
			*len = l;
			return p;
		}
		p = e ? e + 1 : NULL;
	}
	return NULL;
}

static bool enum_has(const char *list, const char *v, bool anycase)
{
	size_t l;
	return enum_find(list, v, anycase, &l) != NULL;
}

/*@ a GKF_ENUM row read in any case (W1334 part O5c: the port type and the VEIP layout) */
static bool any_case(const struct gpon_key *f)
{
	return f && f->kind == GKF_ENUM && f->lo;
}

static bool printable(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7e)
			return false;
	return true;
}

static bool ipv4(const char *s, bool prefix_ok)
{
	unsigned part = 0, n = 0, digits = 0;
	for (;; s++) {
		if (*s >= '0' && *s <= '9') {
			if (digits && part == 0)
				return false;                   /* no leading zero */
			part = part * 10u + (unsigned)(*s - '0');
			if (part > 255 || ++digits > 3)
				return false;
			continue;
		}
		if (!digits)
			return false;
		n++;
		if (*s == '.' && n < 4) {
			part = digits = 0;
			continue;
		}
		if (n != 4)
			return false;
		if (!*s)
			return true;
		return *s == '/' && prefix_ok && dec_in(s + 1, 0, 32) && strlen(s + 1) <= 2;
	}
}

static bool is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool safe_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("._@:+=%,/^-", c);
}

/* ---- GKF_PERSONA: the installed library's device names, as the program learned them (gpon_keys.h) ---- */ /*@ W1153 */
static char g_pdev[GK_PERSONA_LIST_MAX];
static bool g_pdev_set;

bool gk_persona_name_ok(const char *s)
{
	if (!s || !s[0] || strlen(s) > 24 || !(s[0] >= 'a' && s[0] <= 'z') || !strcmp(s, "auto") || !strcmp(s, "generic"))
		return false;
	if (s[0] == 'u' && s[1] == '_')
		return false;   /* the prefix of a custom profile section — reserved, no library device is named so */ /*@ W1334 §5.6 */
	for (const char *q = s; *q; q++)
		if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_'))
			return false;
	return true;
}

/* a '|' separated list of library names -> buf (cap bytes); NULL = none known (*set false) */
static bool names_set(char *buf, size_t cap, bool *set, const char *list)
{
	char one[32];
	*set = false;
	buf[0] = 0;
	if (!list)
		return true;
	if (strlen(list) >= cap)
		return false;
	for (const char *p = list; *p;) {
		const char *e = strchr(p, '|');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l >= sizeof one)
			return false;
		memcpy(one, p, l);
		one[l] = 0;
		if (!gk_persona_name_ok(one))
			return false;
		p = e ? e + 1 : p + l;
		if (e && !*p)
			return false;   /* a trailing '|' */
	}
	memcpy(buf, list, strlen(list) + 1);
	*set = true;
	return true;
}

bool gk_persona_devices_set(const char *list) { return names_set(g_pdev, sizeof g_pdev, &g_pdev_set, list); }
const char *gk_persona_devices(void) { return g_pdev_set ? g_pdev : NULL; }

/* ---- the devices' former names ("OLD=NEW|…"; gpon_keys.h) ---- */
static char g_pwas[1024];
bool gk_persona_former_set(const char *list)
{
	g_pwas[0] = 0;
	if (!list)
		return true;
	if (strlen(list) >= sizeof g_pwas)
		return false;
	memcpy(g_pwas, list, strlen(list) + 1);
	return true;
}
const char *gk_persona_now(const char *name)
{
	static char now[32];
	size_t n = name ? strlen(name) : 0;
	for (const char *p = g_pwas; n && *p;) {
		const char *e = strchr(p, '|');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l > n + 1 && l - n - 1 < sizeof now && !memcmp(p, name, n) && p[n] == '=') {
			memcpy(now, p + n + 1, l - n - 1);
			now[l - n - 1] = 0;
			return now;
		}
		p += e ? l + 1 : l;
	}
	return name;
}
/* `omcid --library-names` -> the list (gpon_keys.h) */
bool gk_library_names_set(const char *text)
{
	static char dev[GK_PERSONA_LIST_MAX], was[sizeof g_pwas];
	strbuf d, w;
	(void)gk_persona_devices_set(NULL);
	(void)gk_persona_former_set(NULL);
	if (!text)
		return false;
	sb_init(&d, dev, sizeof dev);
	sb_init(&w, was, sizeof was);
	for (const char *p = text; *p;) {
		const char *e = strchr(p, '\n');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		char one[32];
		if (l > 4 && p[0] == 'w' && p[1] == ' ' && memchr(p + 2, ' ', l - 2)) {   /* "w OLD NEW" */
			const char *s = memchr(p + 2, ' ', l - 2);
			sb_printf(&w, "%s%.*s=%.*s", w.len ? "|" : "", (int)(s - p - 2), p + 2, (int)(p + l - s - 1), s + 1);
			p = e ? e + 1 : p + l;
			continue;
		}
		if (l < 3 || p[1] != ' ' || p[0] != 'd' || l - 2 >= sizeof one)
			return false;
		memcpy(one, p + 2, l - 2);
		one[l - 2] = 0;
		if (d.len)   /* (each name is judged where the list is set, below: names_set) */
			sb_putc(&d, '|');
		sb_puts(&d, one);
		p = e ? e + 1 : p + l;
	}
	if (!sb_ok(&d) || !gk_persona_devices_set(dev)) {
		(void)gk_persona_devices_set(NULL);
		return false;
	}
	(void)gk_persona_former_set(sb_ok(&w) && w.len ? was : NULL);
	return true;
}

bool gk_needs_library(const char *key, const char *value)
{
	const struct gpon_key *f = gk_row(key);
	return f && f->kind == GKF_PERSONA && value && value[0] && strcmp(value, "auto") && strcmp(value, "generic");
}

/*@ ---- GKF_PROW (W1189): a list of the owner's rows — the row kind its arg names, and the words a row of that kind may name
 * (W1334 §5.6: arg "fact" = the custom profile's switches, +LAYER.KIND — OMNG_PROW_SWITCH) */
static int prow_kind(const struct gpon_key *f)
{
	static const char *const K[] = { "answer", "attr", "class", "fact" };
	static const int V[] = { OMNG_PROW_ANSWER, OMNG_PROW_ATTR, OMNG_PROW_CLASS, OMNG_PROW_SWITCH };
	for (u32 i = 0; f->arg && i < ARRAY_LEN(K); i++)
		if (!strcmp(f->arg, K[i]))
			return V[i];
	return -1;
}

static const char *const *prow_words(int k)
{
	return k == OMNG_PROW_ANSWER ? omng_prow_action_words() : NULL;
}

static void put_words(strbuf *sb, const char *const *w, const char *sep)
{
	for (u32 i = 0; w && w[i]; i++) {
		if (i)
			sb_puts(sb, sep);
		sb_puts(sb, w[i]);
	}
}

/* a library name list ('|' separated) in words: ", " separated */
static void put_names(strbuf *sb, const char *list)
{
	for (const char *p = list; *p; p++) {
		if (*p == '|')
			sb_puts(sb, ", ");
		else
			sb_putc(sb, *p);
	}
}

unsigned gk_list_max(const struct gpon_key *f)
{
	return f && (f->kind == GKF_PROW || f->kind == GKF_PCELL || f->kind == GKF_PPOLICY || f->kind == GKF_UCELL) ? f->hi : 0u;
}

/*@ ---- W1334 §5.6: the custom profile's cells (GKF_PCELL) and its form per coordinate ---- */
bool gk_cell_form(const char *coord, char *out, size_t cap, bool *common)
{
	if (cap)
		out[0] = 0;
	for (size_t i = 0; coord && i < PROFILE_FIELDS_N; i++) {
		const struct profile_field *f = &PROFILE_FIELDS[i];
		if (!f->cell || strcmp(f->cell, coord))
			continue;
		if (common)
			*common = f->common;
		if (f->form)
			snprintf(out, cap, "%s", f->form);
		else
			gk_form_spec(gk_row(f->uci), out, cap);
		return cap && out[0];
	}
	return false;
}

/* one item of a custom profile's `list cell`: COORD=VALUE, COORD a cell row that is not common (C1: those six are set on the
 * unit itself), VALUE in that row's form (THE validator by form) — never empty. true, or false + why (plain words) */
static bool pcell_item(const char *item, char *why, size_t cap)
{
	static char form[GK_PERSONA_LIST_MAX + 64];
	char coord[24], fw[240];
	const char *eq = strchr(item, '=');
	bool common = false;
	if (!eq || eq == item || (size_t)(eq - item) >= sizeof coord) {
		snprintf(why, cap, "a cell is written COORD=VALUE, COORD a cell of the identity (257.3, 7.0.5)");
		return false;
	}
	memcpy(coord, item, (size_t)(eq - item));
	coord[eq - item] = 0;
	if (!gk_cell_form(coord, form, sizeof form, &common)) {
		snprintf(why, cap, "%s is not a cell of the identity", coord);
		return false;
	}
	if (common) {
		snprintf(why, cap, "%s is set on the unit itself (What the OLT sees), not in a profile", coord);
		return false;
	}
	if (!eq[1]) {
		snprintf(why, cap, "its VALUE is missing (leave the item out to use the model's)");
		return false;
	}
	if (gk_form_check(coord, form, eq + 1, fw, sizeof fw) != GK_OK) {
		snprintf(why, cap, "%s", fw);
		return false;
	}
	return true;
}

/*@ ---- W1446 ED1 (4), TASKS #871: THE UNIT'S OWN CARD VALUES (GKF_UCELL; gpon_keys.h gk_ucell_parse) ---- */
static const struct { unsigned char cls, attr, width; } UCELL_KIND[GK_UCELL_KINDS] = {
	{ 5, 4, 20 }, { 5, 5, 20 },                    /* cardholder: expected / actual equipment id */
	{ 6, 3, 8 }, { 6, 4, 14 }, { 6, 5, 4 }, { 6, 9, 20 },   /* circuit pack: serial number, version, vendor id, equipment id */
};

unsigned gk_ucell_width(unsigned cls, unsigned attr)
{
	for (unsigned i = 0; i < GK_UCELL_KINDS; i++)
		if (UCELL_KIND[i].cls == cls && UCELL_KIND[i].attr == attr)
			return UCELL_KIND[i].width;
	return 0;
}

bool gk_ucell_kind(unsigned i, unsigned *cls, unsigned *attr, unsigned *width)
{
	if (i >= GK_UCELL_KINDS)
		return false;
	*cls = UCELL_KIND[i].cls;
	*attr = UCELL_KIND[i].attr;
	*width = UCELL_KIND[i].width;
	return true;
}

/*@ W1446 IDR: the card-identity sources (gpon_keys.h gk_card_src) */
static const char *const CARD_SRC[GK_CS__N] = { NULL, "serial", "serial_vendor", "ont_version", "equipment_id", "vendor_id", "mac",
						 "empty" };

const char *gk_card_src_word(unsigned s) { return s < GK_CS__N ? CARD_SRC[s] : NULL; }

int gk_card_src_of(const char *w)
{
	for (unsigned s = 1; w && s < GK_CS__N; s++)
		if (!strcmp(CARD_SRC[s], w))
			return (int)s;
	return -1;
}

bool gk_card_src_fits(unsigned s, unsigned width)
{
	switch (s) {
	case GK_CS_SERIAL: return width == 8u;
	case GK_CS_SERIAL_VENDOR: return width >= 4u;
	case GK_CS_MAC: return width >= 6u;
	case GK_CS_ONT_VERSION: case GK_CS_EQUIPMENT_ID: case GK_CS_VENDOR_ID: case GK_CS_EMPTY: return width > 0u;
	default: return false;
	}
}

int gk_ucell_kind_of(unsigned cls, unsigned attr)
{
	for (unsigned i = 0; i < GK_UCELL_KINDS; i++)
		if (UCELL_KIND[i].cls == cls && UCELL_KIND[i].attr == attr)
			return (int)i;
	return -1;
}

/* a decimal number 0..max, digits only, at most 5 of them: true + *v and *s past it */
static bool ucell_num(const char **s, unsigned max, unsigned *v)
{
	const char *p = *s;
	unsigned n = 0, d = 0;
	while (*p >= '0' && *p <= '9' && d < 6) {
		n = n * 10u + (unsigned)(*p++ - '0');
		d++;
	}
	if (!d || d > 5 || n > max)
		return false;
	*v = n;
	*s = p;
	return true;
}

bool gk_ucell_parse(const char *item, struct gk_ucell *out, char *why, size_t cap)
{
	const char *p = item, *v;
	unsigned cls, inst, attr, w;
	size_t n;
	if (cap)
		why[0] = 0;
	memset(out, 0, sizeof *out);
	if (!ucell_num(&p, 65535u, &cls) || *p++ != '.' || !ucell_num(&p, 65535u, &inst) || *p++ != '.' ||
	    !ucell_num(&p, 16u, &attr) || *p != '=') {
		snprintf(why, cap, "a card value is written CLASS.INSTANCE.ATTR=VALUE (6.257.3=…), decimal numbers");
		return false;
	}
	if (!(w = gk_ucell_width(cls, attr))) {
		snprintf(why, cap, "%u.%u is no attribute of the card identity (5.4, 5.5, 6.3, 6.4, 6.5, 6.9)", cls, attr);
		return false;
	}
	v = p + 1;
	n = strlen(v);
	if (!n) {
		snprintf(why, cap, "its VALUE is missing (leave the item out: the model's own value is shown)");
		return false;
	}
	/* the identity grammar's own rules (as GKF_IDENT): printable, no blank (a list item: written \x20), no quote, every backslash
	 * an escape — and the bytes within the field (a zero byte anywhere: a card's serial is bytes, no C string) */
	if (!printable(v) || strchr(v, ' ') || strchr(v, '\'')) {
		snprintf(why, cap, "its VALUE holds a blank or a quote (write a blank \\x20) or a character that is not printable");
		return false;
	}
	for (const char *b = v; (b = strchr(b, '\\')); b++)
		if (!(b[1] == '0' || (b[1] == 'x' && is_hex(b[2]) && is_hex(b[3])))) {
			snprintf(why, cap, "a backslash that starts neither \\0 nor \\xHH");
			return false;
		}
	if (!omng_ident_fits(v, w)) {   /* (trailing \0 past the field: padding, as GKF_IDENT takes it) */
		snprintf(why, cap, "%u.%u.%u holds %u bytes at most", cls, inst, attr, w);
		return false;
	}
	(void)omng_ident_decode(v, out->b, w);
	out->cls = (unsigned short)cls;
	out->inst = (unsigned short)inst;
	out->attr = (unsigned char)attr;
	out->len = (unsigned char)w;
	return true;
}

/* the item's identity a list names at most once (gpon_keys.h gk_list_item_id) */
bool gk_list_item_id(const struct gpon_key *f, const char *item, char *id, size_t cap)
{
	struct omng_prow r;
	const char *eq;
	if (!f || !item || !cap)
		return false;
	id[0] = 0;
	if (f->kind == GKF_PCELL) {
		eq = strchr(item, '=');
		if (!eq || (size_t)(eq - item) >= cap)
			return false;
		snprintf(id, cap, "%.*s", (int)(eq - item), item);
		return true;
	}
	if (f->kind == GKF_UCELL) {   /*@ (W1446 ED1: the coordinate, as numbers: 6.0257.3 is 6.257.3) */
		struct gk_ucell c;
		char w[160];
		if (!gk_ucell_parse(item, &c, w, sizeof w))
			return false;
		snprintf(id, cap, "%u.%u.%u", c.cls, c.inst, c.attr);
		return true;
	}
	if (f->kind == GKF_PPOLICY && omng_prow_parse(OMNG_PROW_POLICY, item, &r, NULL, 0)) {
		snprintf(id, cap, "%s", PROFILE_POLICY[r.word].name);
		return true;
	}
	if (f->kind == GKF_PROW && prow_kind(f) == OMNG_PROW_SWITCH && omng_prow_parse(OMNG_PROW_SWITCH, item, &r, NULL, 0)) {
		snprintf(id, cap, "%s.%s", omng_prow_layer_words()[r.scope], omng_prow_switch_kind(&r));
		return true;
	}
	return false;
}

unsigned gk_list_items(const char *value)
{
	unsigned n = 0;
	for (const char *p = value; p && *p;) {
		p += strspn(p, " ");
		if (!*p)
			break;
		n++;
		p += strcspn(p, " ");
	}
	return n;
}

void gk_format_text(const struct gpon_key *f, char *out, size_t cap)
{
	if (!cap)
		return;
	out[0] = 0;
	if (!f)
		return;
	switch (f->kind) {
	case GKF_UINT: snprintf(out, cap, "a number from %u to %u", f->lo, f->hi); break;
	case GKF_NUM: snprintf(out, cap, "a number from %u to %u (decimal, or hex after 0x)", f->lo, f->hi); break;
	case GKF_ENUM: case GKF_FLAG: {
		const char *ea = enum_arg(f);
		char t[128];
		size_t k = 0;
		for (const char *p = ea; p && *p && k + 3 < sizeof t; p++) {
			if (*p == '|') { t[k++] = ','; t[k++] = ' '; }
			else t[k++] = *p;
		}
		t[k] = 0;
		snprintf(out, cap, strchr(ea, '|') ? "one of: %s%s" : "%s%s", t, any_case(f) ? " (in any case)" : "");
		break;
	}
	case GKF_WORD: snprintf(out, cap, "one word (no space)"); break;
	case GKF_TEXT: snprintf(out, cap, "printable text, up to %u characters", f->hi); break;
	case GKF_SAFE: snprintf(out, cap, "up to %u letters, digits or . _ @ : + = %% , / ^ -", f->hi); break;
	case GKF_FILE: snprintf(out, cap, "a file name of up to %u characters, without /", f->hi); break;
	case GKF_IDENT: snprintf(out, cap, f->lo ? "text for a %u-byte field (\\0 = a zero byte, \\xHH = any byte), not zero bytes only" :
				 "text for a %u-byte field (\\0 = a zero byte, \\xHH = any byte)", f->hi); break;
	case GKF_PCELL: snprintf(out, cap, "up to %u items, each COORD=VALUE (COORD a cell of the identity that is not set on the unit "
				 "itself, each at most once; VALUE in that cell's form, a blank written \\x20)", f->hi); break;
	case GKF_PPOLICY: snprintf(out, cap, "up to %u items, each NAME=WORD (NAME a row of the answer policy, each at most once; WORD "
				   "one of its words, or a number in its range)", f->hi); break;
	case GKF_UCELL: snprintf(out, cap, "up to %u items, each CLASS.INSTANCE.ATTR=VALUE (a card value: 5.4 or 5.5, 20 bytes; 6.3, 8; 6.4, 14; "
				 "6.5, 4; 6.9, 20 — each coordinate at most once; VALUE in the identity grammar, a blank written \\x20)", f->hi); break;
	case GKF_HEX: snprintf(out, cap, "exactly %u bytes as %u hex digits", f->hi, 2u * f->hi); break;
	case GKF_SERIAL: snprintf(out, cap, "4 letters and 8 hex digits, or 16 hex digits"); break;
	case GKF_PLOAM: snprintf(out, cap, "up to 10 printable characters (text) or 20 hex digits (hex)"); break;
	case GKF_OMCC: snprintf(out, cap, "an OMCC version: 128-134, 150, 160-164 or 176-180"); break;
	case GKF_UVLAN: snprintf(out, cap, "a VLAN from 0 to 4094, or u"); break;
	case GKF_MCVLAN: snprintf(out, cap, "a VLAN from 0 to 4094 (optionally @0-7 for PCP and :1-4094 for OLT source VLAN), u, or x"); break;
	case GKF_TVLAN: snprintf(out, cap, "pairs router:operator[@priority], outer.operator:operator, router:operator.router, u:operator.inner or x:operator, comma separated, at most 16"); break;
	case GKF_MGMT: snprintf(out, cap, "a VLAN from 1 to 4094"); break;
	case GKF_MCAST: snprintf(out, cap, "a VLAN from 1 to 4094, or router[@0-7]:operator (e.g. 43@5:40)"); break;
	case GKF_IPV4: snprintf(out, cap, f->lo ? "an IPv4 address, optionally /prefix" : "an IPv4 address"); break;
	case GKF_MAC: snprintf(out, cap, "a unicast MAC address (six hex pairs, colon separated)"); break;
	case GKF_A0: snprintf(out, cap, f->lo == SFP_A0V_OUI ? "three hex bytes xx:xx:xx" : f->lo == SFP_A0V_DATE ?
			      "YYMMDD and an optional 1-2 character lot code" : "up to %u printable characters, not starting with a space",
			      f->lo == SFP_A0V_REV ? 4u : 16u); break;
	case GKF_BR: snprintf(out, cap, "a number from 1 to 255, or factory"); break;
	case GKF_PERSONA: {
		/*@ (lo 1: a custom profile's section name too, W1334 §5.6) */
		const char *prof = f->lo ? ", or a custom profile's name (u_ and 1 to 22 of a-z, 0-9, _)" : "";
		if (g_pdev_set && g_pdev[0]) {
			strbuf sb;
			sb_init(&sb, out, (u32)cap);
			sb_puts(&sb, "auto, generic, or a device of the persona library: ");
			put_names(&sb, g_pdev);
			sb_puts(&sb, prof);
		} else {
			snprintf(out, cap, g_pdev_set ? "auto or generic (the persona library has no device)%s" :
				 "auto or generic (no persona library could be read)%s", prof);
		}
		break;
	}
	case GKF_PROW: {
		strbuf sb;
		int k = prow_kind(f);
		sb_init(&sb, out, (u32)cap);
		sb_printf(&sb, "up to %u items, each ", f->hi);
		if (k == OMNG_PROW_ANSWER) {
			sb_puts(&sb, "CLASS.ACTION[.INSTANCE][/MASK]=RESULT (CLASS and INSTANCE 0-65535, ACTION one of: ");
			put_words(&sb, prow_words(k), ", ");
			sb_puts(&sb, "; MASK the request's attribute mask 0x0001-0xffff, for set, get, get_next, get_current_data and "
				"set_table only; RESULT 0-7 or 9)");
		} else if (k == OMNG_PROW_ATTR) {
			sb_puts(&sb, "CLASS.N=r, rw, absent or present (CLASS 0-65535, N 1-16)");
		} else if (k == OMNG_PROW_CLASS) {
			sb_puts(&sb, "CLASS=absent or present (CLASS 0-65535)");
		} else if (k == OMNG_PROW_SWITCH) {
			const char *w;
			sb_puts(&sb, "+LAYER.KIND or -LAYER.KIND, each pair at most once (LAYER model or family, KIND one of: ");
			for (unsigned i = 0; (w = omng_prow_switch_word(i)); i++)
				sb_printf(&sb, "%s%s", i ? ", " : "", w);
			sb_putc(&sb, ')');
		}
		break;
	}
	}
}

void gk_form_spec(const struct gpon_key *f, char *out, size_t cap)
{
	strbuf sb;
	if (!cap)
		return;
	out[0] = 0;
	if (!f)
		return;
	sb_init(&sb, out, (u32)cap);
	switch (f->kind) {
	case GKF_UINT: sb_printf(&sb, "uint:%u:%u", f->lo, f->hi); break;
	case GKF_NUM: sb_printf(&sb, "num:%u:%u", f->lo, f->hi); break;
	case GKF_ENUM: case GKF_FLAG: sb_printf(&sb, "%s:%s", any_case(f) ? "enumi" : "enum", enum_arg(f) ? enum_arg(f) : ""); break;
	case GKF_WORD: sb_puts(&sb, "word"); break;
	case GKF_TEXT: sb_printf(&sb, "text:%u", f->hi); break;
	case GKF_SAFE: sb_printf(&sb, "safe:%u", f->hi); break;
	case GKF_FILE: sb_printf(&sb, "file:%u", f->hi); break;
	case GKF_IDENT: sb_printf(&sb, f->lo ? "ident:%u:1" : "ident:%u", f->hi); break;   /*@ (W1334 §5.6 C2: :1 = never zero bytes only) */
	/* the custom profile's cells and policy — the most items, then every COORD (NAME) with the form of its value,
	 * ';' separated: COORD=FORM (a policy row with words: NAME=enum:WORDS), so the page's validator reads them all here */ /*@ W1334 §5.6 */
	case GKF_PCELL: {
		static char cf[GK_PERSONA_LIST_MAX + 64];
		u32 n = 0;
		sb_printf(&sb, "pcell:%u:", f->hi);
		for (size_t i = 0; i < PROFILE_FIELDS_N; i++) {
			bool common = false;
			if (!PROFILE_FIELDS[i].cell || !gk_cell_form(PROFILE_FIELDS[i].cell, cf, sizeof cf, &common) || common)
				continue;
			sb_printf(&sb, "%s%s=%s", n++ ? ";" : "", PROFILE_FIELDS[i].cell, cf);
		}
		break;
	}
	case GKF_UCELL: {   /*@ W1446 ED1: every coordinate kind, its field's width in the identity form */
		unsigned c, a, w;
		sb_printf(&sb, "ucell:%u:", f->hi);
		for (unsigned i = 0; gk_ucell_kind(i, &c, &a, &w); i++)
			sb_printf(&sb, "%s%u.%u=ident:%u", i ? ";" : "", c, a, w);
		break;
	}
	case GKF_PPOLICY:
		sb_printf(&sb, "ppolicy:%u:", f->hi);
		for (u32 i = 0; i < PP__N; i++)
			sb_printf(&sb, "%s%s=%s%s", i ? ";" : "", PROFILE_POLICY[i].name, PROFILE_POLICY[i].words ? "enum:" : "",
				  PROFILE_POLICY[i].words ? PROFILE_POLICY[i].words : PROFILE_POLICY[i].form ? PROFILE_POLICY[i].form : "");
		break;
	case GKF_HEX: sb_printf(&sb, "hex:%u", f->hi); break;
	case GKF_SERIAL: sb_puts(&sb, "serial"); break;
	case GKF_PLOAM: sb_printf(&sb, "ploam:%u", (unsigned)CO_PLOAM_LEN); break;
	case GKF_OMCC:
		sb_puts(&sb, "omcc:");
		for (u32 v = 0, n = 0; v <= 255; v++)
			if (co_omcc_known(v))
				sb_printf(&sb, n++ ? ",%u" : "%u", v);
		break;
	case GKF_UVLAN: sb_printf(&sb, "uvlan:0:%u", OMCID_INTENT_VID_MAX); break;
	/*@ TASKS #740 + A[@P]:M + W1437 x: mcvlan accepts 0..4094[@0-7][:1-4094], u, or x */
	case GKF_MCVLAN: sb_printf(&sb, "mcvlan:0:%u:x", OMCID_INTENT_VID_MAX); break;
	case GKF_TVLAN: sb_printf(&sb, "tvlan:0:%u:%u:%u", OMCID_INTENT_VID_MAX, OMCID_INTENT_PCP_MAX, OMCID_INTENT_TR_MAX); break;
	case GKF_MGMT: sb_printf(&sb, "mgmt:%u:%u", OMCID_INTENT_MGMT_MIN, OMCID_INTENT_VID_MAX); break;
	case GKF_MCAST: sb_printf(&sb, "mcast:%u:%u", OMCID_INTENT_MGMT_MIN, OMCID_INTENT_VID_MAX); break;
	case GKF_IPV4: sb_puts(&sb, f->lo ? "ipv4:prefix" : "ipv4"); break;
	case GKF_MAC: sb_puts(&sb, "mac"); break;
	case GKF_A0:
		sb_printf(&sb, "a0:%s:%u", f->lo == SFP_A0V_OUI ? "oui" : f->lo == SFP_A0V_DATE ? "date" : "text",
			  f->lo < SFP_A0V_N ? sfp_a0v_fields[f->lo].len : 0u);
		break;
	case GKF_BR: sb_printf(&sb, "br:%u:%u", SFP_BR_MIN, SFP_BR_MAX); break;
	/* the two words + the installed library's device names, as an enum (LuCI's validator has the kind already) */ /*@ W1153 */
	case GKF_PERSONA: sb_printf(&sb, "enum:auto|generic%s%s", g_pdev_set && g_pdev[0] ? "|" : "", g_pdev_set ? g_pdev : ""); break;
	/* the row kind, the most items, the words a row of that kind may name (omng_prof_rows.h) */ /*@ W1189 */
	case GKF_PROW: {
		const char *const *w = prow_words(prow_kind(f));
		sb_printf(&sb, "prow:%s:%u", f->arg ? f->arg : "", f->hi);
		if (w) {
			sb_putc(&sb, ':');
			put_words(&sb, w, "|");
		}
		if (prow_kind(f) == OMNG_PROW_SWITCH) {   /* the KINDs, then the LAYERs (prow:fact:MAX:KINDS:LAYERS) */ /*@ W1334 §5.6 */
			const char *s;
			sb_putc(&sb, ':');
			for (unsigned i = 0; (s = omng_prow_switch_word(i)); i++)
				sb_printf(&sb, "%s%s", i ? "|" : "", s);
			sb_putc(&sb, ':');
			put_words(&sb, omng_prow_layer_words(), "|");
		}
		break;
	}
	}
	if (!sb_ok(&sb))
		out[0] = 0;
}

static int refuse(char *why, size_t cap, const char *key, const char *value, const char *reason)
{
	if (cap) {
		if (secret_key(key) || !value)
			snprintf(why, cap, "%s: %s", key, reason);
		else
			snprintf(why, cap, "%s: \"%.48s\" is %s", key, value, reason);
	}
	return GK_REFUSED;
}

static int check_row(const struct gpon_key *f, const char *key, const char *value, gk_get_fn get, void *u, char *why,
		     size_t cap);

int gk_check(const char *key, const char *value, gk_get_fn get, void *u, char *why, size_t cap)
{
	const struct gpon_key *f = gk_row(key);
	if (cap)
		why[0] = 0;
	if (!f) {
		if (cap)
			snprintf(why, cap, "%s: not an option this module knows", key ? key : "(no key)");
		return GK_UNKNOWN;
	}
	return check_row(f, key, value, get, u, why, cap);
}

/* a form of a cell (gk_form_spec's grammar: the kinds a cell's form has) as the row it stands for: true + *t */
static bool form_key(const char *name, const char *form, struct gpon_key *t)
{
	static const struct { const char *name; enum gk_kind kind; u8 nums; } K[] = {
		{ "uint", GKF_UINT, 2 }, { "num", GKF_NUM, 2 }, { "enum", GKF_ENUM, 0 }, { "enumi", GKF_ENUM, 0 }, { "ident", GKF_IDENT, 1 },
		{ "omcc", GKF_OMCC, 0 }, { "hex", GKF_HEX, 1 } };
	const char *c = form ? strchr(form, ':') : NULL;
	size_t kl = c ? (size_t)(c - form) : (form ? strlen(form) : 0);
	memset(t, 0, sizeof *t);
	t->key = name;
	for (u32 i = 0; form && i < ARRAY_LEN(K); i++) {
		unsigned a = 0, b = 0;
		if (strlen(K[i].name) != kl || strncmp(form, K[i].name, kl))
			continue;
		t->kind = K[i].kind;
		if (K[i].nums == 2 && !(c && sscanf(c + 1, "%u:%u", &a, &b) == 2))
			return false;
		if (K[i].nums == 1 && !(c && sscanf(c + 1, "%u", &b) == 1))
			return false;
		/*@ (ident:N:1 — W1334 §5.6 C2: never zero bytes only — the flag after the size) */
		if (K[i].kind == GKF_IDENT && c && strchr(c + 1, ':') && !(sscanf(c + 1, "%u:%u", &b, &a) == 2 && a == 1))
			return false;
		t->lo = a;
		t->hi = b;
		if (t->kind == GKF_ENUM) {
			t->arg = c ? c + 1 : "";
			t->lo = kl == 5u;   /*@ (enumi: the words in any case — W1334 part O5c) */
		}
		return true;
	}
	return false;
}

int gk_form_check(const char *name, const char *form, const char *value, char *why, size_t cap)
{
	struct gpon_key t;
	if (cap)
		why[0] = 0;
	if (form_key(name, form, &t))
		return check_row(&t, name, value, NULL, NULL, why, cap);
	if (cap)
		snprintf(why, cap, "%s: %s is not a form this validator takes", name ? name : "(no name)", form ? form : "(no form)");
	return GK_UNKNOWN;
}

void gk_form_text(const char *form, char *out, size_t cap)
{
	struct gpon_key t;
	if (!cap)
		return;
	out[0] = 0;
	if (form_key(NULL, form, &t))
		gk_format_text(&t, out, cap);
}

/*@ THE WALK OF A ROW LIST'S VALUE (GKF_PROW, GKF_PCELL, GKF_PPOLICY) — gk_check's and gk_check_items' one copy. W1189: one item,
 * or items separated by ONE space (a C reader's view of a list); each item through THE row grammar (omng_prof_rows.h), and at most
 * hi of them. W1334 §5.6: a custom profile's cells (each COORD=VALUE by its cell's form, pcell_item) and policy items (THE row
 * grammar's POLICY kind), and — in those two and the switches — every COORD, NAME or LAYER.KIND at most once (gk_list_item_id:
 * the LATER item is refused). No cb (gk_check): the first refusal returns, why = its reason. With cb (part O5b, gk_check_items):
 * every item is reported in its order and the walk goes on (an item its grammar refuses names no COORD / NAME / LAYER.KIND); a
 * fault of the value as a whole — a blank at either end, an empty item, a kind the validator does not know — and the count are
 * reported with no item (that fault ends the walk) */
static int list_walk(const struct gpon_key *f, const char *key, const char *value, gk_item_fn cb, void *u, char *why, size_t cap)
{
	int k = f->kind == GKF_PPOLICY ? OMNG_PROW_POLICY : f->kind == GKF_PCELL ? -2 : f->kind == GKF_UCELL ? -3 : prow_kind(f);
	unsigned n = 0, nid = 0;
	int rc = GK_OK;
	char ids[48][24], lw[320];   /* (a list's most: 32, GKF_UCELL 48) */
	char *w = cb ? lw : why;
	size_t wc = cb ? sizeof lw : cap, most = f->kind == GKF_PCELL || f->kind == GKF_UCELL ? GK_PCELL_ITEM_MAX : GK_PROW_ITEM_MAX;
#define LW_REFUSED(item_, len_) do { \
		if (!cb) \
			return GK_REFUSED; \
		if (rc == GK_OK && cap) \
			snprintf(why, cap, "%s", lw); \
		rc = GK_REFUSED; \
		cb(u, (item_), (len_), GK_REFUSED, lw); \
	} while (0)
	if (cap)
		why[0] = 0;
	if (k == -1) {
		(void)refuse(w, wc, key, NULL, "a list of a kind the validator does not know");
		LW_REFUSED(NULL, 0);
		return rc;
	}
	if (!printable(value) || value[0] == ' ' || value[strlen(value) - 1] == ' ') {
		(void)refuse(w, wc, key, value, "not rows separated by one space");
		LW_REFUSED(NULL, 0);
		return rc;
	}
	for (const char *p = value; *p;) {
		size_t l = strcspn(p, " ");
		char item[GK_PCELL_ITEM_MAX + 1], pw[200], id[24];
		struct omng_prow row;
		bool dup = false;
		if (!l) {
			(void)refuse(w, wc, key, value, "not rows separated by one space (an empty item)");
			LW_REFUSED(NULL, 0);
			return rc;
		}
		if (l > most) {
			(void)refuse(w, wc, key, NULL, "a row longer than any row of its kind");
			LW_REFUSED(p, l);
		} else {
			memcpy(item, p, l);
			item[l] = 0;
			pw[0] = 0;
			struct gk_ucell uc;
			if (k == -3 ? !gk_ucell_parse(item, &uc, pw, sizeof pw) : k == -2 ? !pcell_item(item, pw, sizeof pw) :
			    !omng_prow_parse((enum omng_prow_kind)k, item, &row, pw, sizeof pw)) {
				if (wc && k == -3)   /*@ (W1446 ED1: a card value is the unit's own — never quoted, its reason alone) */
					snprintf(w, wc, "%s: an item is refused: %s", key, pw);
				else if (wc)
					snprintf(w, wc, "%s: the row \"%.48s\" is refused: %s", key, item, pw[0] ? pw : "not a row of this list");
				LW_REFUSED(p, l);
			} else if (n < ARRAY_LEN(ids) && gk_list_item_id(f, item, id, sizeof id)) {   /* (the first 48: a list's most) */
				for (unsigned j = 0; j < nid && !dup; j++)
					dup = !strcmp(ids[j], id);
				if (dup) {
					if (wc)
						snprintf(w, wc, "%s: %s is named twice (at most once in a list)", key, id);
					LW_REFUSED(p, l);
				} else {
					memcpy(ids[nid++], id, sizeof id);   /* (nid <= n < 48) */
					if (cb)
						cb(u, p, l, GK_OK, NULL);
				}
			} else if (cb) {
				cb(u, p, l, GK_OK, NULL);
			}
		}
		n++;
		p += l;
		if (*p)
			p++;
	}
	if (n > f->hi) {
		if (wc)
			snprintf(w, wc, "%s: %u rows, at most %u", key, n, f->hi);
		LW_REFUSED(NULL, 0);
	}
#undef LW_REFUSED
	return rc;
}

int gk_check_items(const char *key, const char *value, gk_item_fn cb, void *u)
{
	const struct gpon_key *f = gk_row(key);
	char why[320];
	if (!cb || !gk_list_max(f))
		return GK_UNKNOWN;
	if (!value || !*value)
		return GK_OK;                       /* empty: the option's default (no item) */
	return list_walk(f, key, value, cb, u, why, sizeof why);
}

static int check_row(const struct gpon_key *f, const char *key, const char *value, gk_get_fn get, void *u, char *why,
		     size_t cap)
{
	char fmt[160], r[200];
	if (!value || !*value)
		return GK_OK;                       /* empty: the option's default */
	gk_format_text(f, fmt, sizeof fmt);
	snprintf(r, sizeof r, "not %s", fmt);
	switch (f->kind) {
	case GKF_UINT:
		return dec_in(value, f->lo, f->hi) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_NUM: {
		unsigned v;
		return gk_num(value, &v) && v >= f->lo && v <= f->hi ? GK_OK : refuse(why, cap, key, value, r);
	}
	case GKF_ENUM: case GKF_FLAG:
		return enum_has(enum_arg(f), value, any_case(f)) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_WORD:
		if (!printable(value) || strpbrk(value, " \t"))
			return refuse(why, cap, key, value, r);
		return GK_OK;
	case GKF_TEXT:
		return printable(value) && strlen(value) <= f->hi ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_SAFE:
		for (const char *p = value; *p; p++)
			if (!safe_char(*p))
				return refuse(why, cap, key, value, r);
		return strlen(value) <= f->hi ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_FILE: {
		/* the template step's own form — every name of a file of its directory its field holds (a blank inside
		 * one too: the page lists the directory as it is); never a path ('/', '.', '..') */ /*@ W1334 part O5c */
		size_t n = strlen(value);
		if (!printable(value) || strchr(value, '/') || value[0] == ' ' || value[n - 1] == ' ' || !strcmp(value, ".") ||
		    !strcmp(value, "..") || n > f->hi)
			return refuse(why, cap, key, value, r);
		return GK_OK;
	}
	case GKF_IDENT: {
		/* the identity grammar's own rules (omng_ident.h; LuCI's vIdent): printable, no blank at either end, no quote, every
		 * backslash an escape, the bytes fit the field, a 0x00 only as trailing padding */
		u8 b[64];
		size_t n = strlen(value);
		if (!printable(value) || value[0] == ' ' || value[n - 1] == ' ' || strchr(value, '\''))
			return refuse(why, cap, key, value, r);
		for (const char *p = value; (p = strchr(p, '\\')); p++)
			if (!(p[1] == '0' || (p[1] == 'x' && is_hex(p[2]) && is_hex(p[3]))))
				return refuse(why, cap, key, value, "a backslash that starts neither \\0 nor \\xHH");
		if (!omng_ident_fits(value, f->hi))
			return refuse(why, cap, key, value, r);
		memset(b, 0, sizeof b);
		(void)omng_ident_decode(value, b, f->hi < sizeof b ? f->hi : (u32)sizeof b);
		if (!omng_ident_tail_zero(b, f->hi))
			return refuse(why, cap, key, value, "a \\0 that is not trailing padding");
		/*@ W1334 §5.6 C2 (lo 1, the common cells' options): no value is "not set" — the option removed is; a text that decodes
		 * to zero bytes only (its first byte 0x00: the trailing-padding rule above makes the rest 0x00 too) is refused */
		return f->lo && !b[0] ? refuse(why, cap, key, value, "zero bytes only: remove the option to send the model's value") : GK_OK;
	}
	case GKF_SERIAL: {
		char out[CO_SN_TEXT_LEN];
		return co_sn_config(value, out) == CO_ID_SET ? GK_OK : refuse(why, cap, key, value, r);
	}
	case GKF_PLOAM: {
		u8 b[CO_PLOAM_LEN];
		const char *fm = get ? get(u, "gpon.onu.ploam_password_fmt") : NULL;
		int rc = co_ploam_bytes(fm ? fm : "", value, b);
		explicit_bzero(b, sizeof b);
		return rc >= 0 ? GK_OK : refuse(why, cap, key, NULL, co_ploam_error(rc));
	}
	case GKF_OMCC:
		/* the refusal names what the stock firmware sent for any other code (co_pure.h CO_OMCC_STOCK_ELSE) */ /*@ TASKS #707 */
		snprintf(r, sizeof r, "not %s (%s)", fmt, CO_OMCC_STOCK_ELSE);
		return dec_in(value, 0, 255) && co_omcc_known((u32)strtoul(value, NULL, 10)) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_UVLAN: case GKF_TVLAN: case GKF_MGMT: case GKF_MCVLAN: case GKF_MCAST: {
		static struct omcid_intent in;      /* (1.4 KB: not on a module thread's stack) */
		int rc = omcid_svc_intent_parse(f->kind == GKF_UVLAN ? value : NULL, f->kind == GKF_TVLAN ? value : NULL,
						f->kind == GKF_MGMT ? value : NULL, &in);
		if (f->kind == GKF_MCVLAN)
			rc = omcid_svc_intent_parse_mc(value, &in);   /* TASKS #740 (in: the empty intent the call above left) */
		else if (f->kind == GKF_MCAST)
			rc = omcid_intent_mcast_parse(value, &in);
		if (rc == 0)
			return GK_OK;
		if (in.n_ref) {
			char t[160];
			snprintf(t, sizeof t, "\"%s\" is %s", in.ref[0].text, in.ref[0].why);
			if (cap)
				snprintf(why, cap, "%s: %s", key, t);
			return GK_REFUSED;
		}
		return refuse(why, cap, key, value, r);
	}
	case GKF_IPV4:
		return ipv4(value, f->lo != 0) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_MAC: {
		/* N5: every GKF_MAC row is a netdev's unicast address (gpon_keys.h: network.host_dev / lct0_dev and their two fallback
		 * rows), so the form and what omng_mac_check refuses — all zeros, a group (multicast / broadcast) address: netifd hands
		 * such a value on and mod_onu_netdev ignores it silently (drv_onu_netdev.c set_mac_address's two early-outs), a
		 * setting that does nothing */
		unsigned char m[6];
		const int mr = omng_mac_check(value, m);
		char t[256];
		if (mr == OMNG_MAC_OK)
			return GK_OK;
		if (mr != OMNG_MAC_ZERO && mr != OMNG_MAC_MULTICAST && mr != OMNG_MAC_BROADCAST)
			return refuse(why, cap, key, value, r);
		snprintf(t, sizeof t, "%s, %s", omng_mac_why(mr), r);
		return refuse(why, cap, key, value, t);
	}
	case GKF_A0: {
		u8 b[SFP_A0V_MAXLEN];
		int rc = sfp_a0v_parse(f->lo, value, b);
		return rc >= 0 ? GK_OK : refuse(why, cap, key, value, sfp_a0v_error(rc));
	}
	case GKF_BR: {
		u8 v;
		return sfp_br_parse(value, &v) != SFP_BR_SRC_INVALID ? GK_OK : refuse(why, cap, key, value, r);
	}
	case GKF_PERSONA:
		/*@ W1153: the two words, or a name of the list the program set (the installed library's devices). W1334 §5.6 (lo 1:
		 * gpon.onu.persona): any well-formed custom profile section's name too — whether the section exists is the resolver's
		 * to say (omcid names it and comes up on the model the identity chooses), never the validator's: no UCI read here */
		if (!strcmp(value, "auto") || !strcmp(value, "generic"))
			return GK_OK;
		if (f->lo && gk_profile_section(value, strlen(value)))
			return GK_OK;
		return gk_persona_name_ok(value) && g_pdev_set && enum_has(g_pdev, gk_persona_now(value), false) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_HEX: {
		/* exactly hi bytes as 2 * hi hex digits (a software image's hash, 7.I.6) */ /*@ W1334 §5.5 */
		if (strlen(value) != 2u * f->hi)
			return refuse(why, cap, key, value, r);
		for (const char *p = value; *p; p++)
			if (!is_hex(*p))
				return refuse(why, cap, key, value, r);
		return GK_OK;
	}
	case GKF_PROW: case GKF_PCELL: case GKF_PPOLICY: case GKF_UCELL:
		return list_walk(f, key, value, NULL, NULL, why, cap);   /* (THE walk of a list: list_walk, above) */
	}
	return refuse(why, cap, key, value, "of a kind the validator does not know");
}

/*@ ---- W1334 §5.6 THE COMPARISON behind persona.overrides[] (C3): an owner's value against the model's, by MEANING ---- */
static bool hex_text_eq(const char *a, const char *b)
{
	for (; *a && *b; a++, b++) {
		char x = (char)(*a >= 'A' && *a <= 'F' ? *a + 32 : *a), y = (char)(*b >= 'A' && *b <= 'F' ? *b + 32 : *b);
		if (x != y)
			return false;
	}
	return !*a && !*b;
}

static bool digits(const char *s)
{
	if (!*s)
		return false;
	for (; *s; s++)
		if (*s < '0' || *s > '9')
			return false;
	return true;
}

bool gk_form_same(const char *form, const char *a, const char *b)
{
	const char *c = form ? strchr(form, ':') : NULL;
	size_t kl = c ? (size_t)(c - form) : (form ? strlen(form) : 0);
	unsigned x, y, n = 0;
	if (!a || !b)
		return false;
	if (form && ((kl == 4 && !strncmp(form, "uint", 4)) || (kl == 4 && !strncmp(form, "omcc", 4)))) {
		/* decimal digits: a leading 0 is no other number (dec_in) — compared as digits, no overflow */
		if (!digits(a) || !digits(b))
			return !strcmp(a, b);
		while (a[0] == '0' && a[1])
			a++;
		while (b[0] == '0' && b[1])
			b++;
		return !strcmp(a, b);
	}
	if (form && kl == 3 && !strncmp(form, "num", 3))
		return gk_num(a, &x) && gk_num(b, &y) ? x == y : !strcmp(a, b);   /* 0x10 = 16 = 016 */
	if (form && kl == 3 && !strncmp(form, "hex", 3))
		return hex_text_eq(a, b);                                         /* the digits' case is no meaning */
	if (form && kl == 5 && !strncmp(form, "ident", 5) && c && sscanf(c + 1, "%u", &n) == 1 && n && n <= 64) {
		/* the bytes the field holds: the identity grammar decoded, the rest 0x00 (\x41 = A; a trailing \0 is the padding the
		 * grammar adds anyway). A text that does not fit compares by its spelling */
		u8 ba[64], bb[64];
		if (!omng_ident_fits(a, n) || !omng_ident_fits(b, n))
			return !strcmp(a, b);
		(void)omng_ident_decode(a, ba, n);
		(void)omng_ident_decode(b, bb, n);
		return !memcmp(ba, bb, n);
	}
	if (form && c && kl == 5 && !strncmp(form, "enumi", 5)) {   /* the word in any case */ /*@ W1334 part O5c */
		size_t la, lb;
		const char *wa = enum_find(c + 1, a, true, &la), *wb = enum_find(c + 1, b, true, &lb);
		return wa && wb ? wa == wb : !strcmp(a, b);
	}
	return !strcmp(a, b);   /* enum, text, file, …: the spelling is the meaning */
}

void gk_refused_words(const char *key, char *out, size_t cap)
{
	char words[160];
	gk_format_text(gk_row(key), words, sizeof words);
	if (cap)
		snprintf(out, cap, "it is not %s", words[0] ? words : "a value this option takes");
}

bool gk_enum_word(const char *key, const char *value, char *out, size_t cap)
{
	const struct gpon_key *f = gk_row(key);
	const char *w;
	size_t l;
	if (cap)
		out[0] = 0;
	if (!f || f->kind != GKF_ENUM || !value || !value[0] || !(w = enum_find(f->arg, value, any_case(f), &l)) || l >= cap)
		return false;
	memcpy(out, w, l);
	out[l] = 0;
	return true;
}

int gk_compare(const char *form, const struct gk_cmp_side *owner, const struct gk_cmp_side *model)
{
	if (!owner || (!owner->value && !owner->hex))
		return GK_CMP_NONE;
	if (!model || (!model->value && !model->hex))
		return GK_CMP_DIFFERS;
	if (owner->hex && model->hex)
		return hex_text_eq(owner->hex, model->hex) ? GK_CMP_SAME : GK_CMP_DIFFERS;
	if (owner->value && model->value)
		return gk_form_same(form, owner->value, model->value) ? GK_CMP_SAME : GK_CMP_DIFFERS;
	return GK_CMP_DIFFERS;
}
