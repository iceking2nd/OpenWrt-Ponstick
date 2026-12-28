/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test.h — what every omcid unit-test file shares (TASKS #375, 2026-10-13 refactor).
 *
 * omcid_test.c holds main() and defines these helpers; a handler group's tests live in their OWN
 * test/omcid_test_<group>.c and register with OMCID_UTEST(fn), so a group never edits omcid_test.c. main runs the
 * skeleton/group-1/group-2 tests in their fixed order, then every registered test in link order. Each test must build
 * its own ctx + MIB (cap_ctx) — no test may depend on another having run.
 */
#ifndef OMCID_TEST_H
#define OMCID_TEST_H
#include "omcid.h"
#include "base/base.h"
#include "omcid_library.h"   /* omcid_test_lib_load's reader / lister types */
#include <sys/socket.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

extern int fails, checks;
void expect(int cond, const char *name);


/* ---- the dev_issue capture shim (no device) --------------------------------------------------------------------
 * The handlers drive omci_api_* -> omci_api_issue -> ctx->dev_issue; here that hook records each {cmd,size,struct
 * bytes} so a test asserts the EXACT driver ioctl a handler would issue. With `fake` set the shim also acts as the
 * driver's GPE table store: TABLE_ENTRY_SET keeps a row's 32 data bytes under (id, index), TABLE_ENTRY_GET hands them
 * back (zeros for a row never written), GEM_PORT_GET answers gem_port_index from `bind`. Captured events are the
 * REQUEST bytes (copied before the fake answers). Reading a captured struct back with a native cast is endian-faithful
 * on host AND mips (the omci_api layer builds structs with native writes). */
struct cap_ev { u32 cmd; u32 size; u8 buf[96]; u8 dev; };   /* 96: the 84-B gpe_table_entry (buf stays 4-aligned); dev: CAP_ONU / CAP_OPTIC */
enum { CAP_ONU = 0, CAP_OPTIC = 1 };
struct fake_row { u32 id, idx; u32 data[8]; bool used; };
struct gpix_bind { u32 gem_port_id, gpix; };
struct cap {
	u32 n;                       /* events stored (first ARRAY_LEN(ev)) */
	u32 total;                   /* events issued */
	struct cap_ev ev[96];
	bool fake;
	struct fake_row rows[512];
	struct gpix_bind bind[8];
	u32 nbind;
};

struct fake_row *fake_row(struct cap *c, u32 id, u32 idx, bool create);
int cap_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
int cap_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);   /* records dev = CAP_OPTIC; no fake */
void cap_ctx(struct omci_ctx *ctx, struct mib *mib, struct cap *c);
/*@ the driver's port map (FIO_ONU_PORTMAP_GET, ctx->portmap) a test runs with: n UNI indices, map[u] = the LAN port of UNI u;
 * map NULL = the identity (the live unit's {4, 0 1 2 3}) */
void portmap_set(struct omci_ctx *ctx, u8 n, const u8 *map);
int mk_req(u8 *buf, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content, u32 clen);
int xfer(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst,
	 const u8 *content, u32 clen, u8 *rsp, struct omci_msg *r);
const struct gpe_table_entry *ev_tbl(const struct cap *c, u32 i);
u32 rowget(struct cap *c, u32 id, u32 idx, u32 w, u32 shift, u32 mask);
u32 row_egress(struct cap *c, u32 bridge_idx, u32 slot);
void mk_gem_pair(struct omci_ctx *ctx, struct mib *mib, struct cap *cap, u16 inst, u16 port_id, u32 gpix);
void msbp_content(u8 *c, u8 learning, u8 port_bridging, u16 prio, u8 depth, u32 aging);
void mbpcd_content(u8 *c, u16 bridge, u8 tp_type, u16 tp_ptr, u8 depth);
void d1pm_content(u8 *c, u16 tp_ptr, const u16 itp[8], u8 unmarked, u8 dflt, u8 tp_type);

/*@ ---- omcid_test_cli.c's daemon environment, for the ubus API's test (omcid_test_api.c, TASKS #632 N1.0): the template's
 * MIB built as the harness's daemon builds it; req = one command-pipe request, the reply returned */
bool omcid_test_cli_env(const char *tmpl);
bool omcid_test_cli_env_text(const char *text, u32 len, u32 omcc);   /* a template TEXT (a persona's) */ /*@ TASKS #687 */
bool omcid_test_cli_env_omcc(const char *tmpl, u32 omcc);            /* a fixture template at another OMCC */ /*@ TASKS #736 */
/* THE BY-NAME BUILD — the daemon's MIB as a unit builds it from its settings: `uci` (key, value, …, NULL) read
 * by THE resolve (omcid_cfg_resolve over the library current: the tests' = the shipped one; no U-Boot variable, so no serial),
 * the profile it resolves put in force, `kept` (NULL = none; else the line the kept OLT file holds — 36 hex digits, a space, the
 * event) read at the build through the daemon's own hook (the mode in force), and the template the resolve names (-p): the
 * base's own text, or a module template (its fixture under mibs/), at the OMCC version the resolve runs. c = the caller's (the
 * resolved configuration, read after). false = no build (said by a check). Never a hand-made profile: a state no unit reaches
 * (a model's shape in force on another template) is not built. _end: the MIB, the profile and the hook gone */ /*@ W1334 part M34 */
struct omcid_cfg;
bool omcid_test_cli_env_byname(struct omcid_cfg *c, const char *const *uci, const char *kept);
void omcid_test_cli_resolve_byname(struct omcid_cfg *c, const char *const *uci);   /* (the resolve alone: nothing built or set) */
void omcid_test_cli_env_byname_end(void);
/* THE persona library as it ships (build/personas.json — `make library`: the source of src/presets/ — models, devices,
 * engines, labels — compiled by lib_dist.py, format 3 — and the templates of src/presets/persona/, read through the loader
 * the daemon runs: the build's validator), current before any test; OMCID_TEST_LIBRARY names another file,
 * OMCID_TEST_TEMPLATES another template directory (with its final /). The file reader the tests hand the loader (the
 * daemon's io_read_file contract) */ /*@ W1091 */
struct omcid_library;
struct omcid_persona;
struct omcid_rb_ops;
/* THE PROFILE IN FORCE of a test that names a device and / or a stack directly — the profile the two
 * give with no owner's change (omcid_profile_of, the device as the identity chooses it: its held facts stay held), set as the
 * running one. Each call keeps the other half; (NULL, NULL) = the module's own answers (the default policy) */ /*@ W1189 (omcid_profile.h) */
void omcid_test_persona_set(const struct omcid_persona *d);
void omcid_test_stack_set(const struct omcid_persona *s);
/*@ W1344: THIS SESSION'S OLT-G ROW of m (ME 131 instance 0, made when absent): attribute 1 = vendor (NULL = the init's four
 * spaces), attribute 3 = version (NULL = kept) — what the OLT's identity readers see (omcid_olt.h omcid_olt_row: the class
 * variants, ME 84 / 171 / 309, the change of OLT). Writes the bytes only: no Set, no update handler */
void omcid_test_olt_row(struct mib *m, const char *vendor, const u8 *version);
/* ... with the owner's rows of one option over them (kind = enum omng_prow_kind; text = the option's list joined by one
 * space, static storage; NULL = none) */
void omcid_test_rows_set(int kind, const char *text);
/* the `persona` member of a status document for the running profile (a configuration with nothing else in it) into rb */
void omcid_test_persona_render(const struct omcid_rb_ops *rb);
/* does the persona.cells[] row `id` of a rendered persona document (its text) hold `needle` in its in_force half
 * (`"value":"on"`, `"from":"model"`) — the shape, the answer rule and the Dying Gasp rule have no other carrier */ /*@ W1334 part O9 */
bool omcid_test_cell_in_force(const char *doc, const char *id, const char *needle);
long omcid_test_lib_read(void *user, const char *path, char *buf, u32 cap);
/*@ W1440 S1: the synthetic library's text (src/presets/test/compiled/personas.json, or a planted copy of it) in buf with the
 * evidence of synth_rows and synth_slot provisional instead of model, in place — both BY NAME ONLY, so a pick by name applies
 * their provisional rows (only a model the identity never chooses consents). The compiled library keeps them AUTOMATIC (the debt
 * shape, an automatic model holding provisional rows: the identity tests run on it as it is, and lib_dist.py's selftest plants
 * on it). false when an entry is not there (or buf has no room): the entries found are flipped, buf stays one text */
bool omcid_test_syn_by_name(char *buf, size_t cap);
/*@ W1440 S4c: synth_rows BY NAME, its compiled rows document with `from` replaced by `to` (from NULL: as shipped), its MIB built on
 * the module's VEIP template (tmpl_text NULL) or on the template text tmpl_text (tlen bytes) -> the MIB, NULL = it did not build;
 * _end: the module's own MIB again, the synthetic library as shipped */
struct mib *omcid_test_rows_planted(const char *from, const char *to, const char *tmpl_text, u32 tlen);
/*@ (W1446 ED1: and from2 replaced by to2 — a text line beside a row) */
struct mib *omcid_test_rows_planted2(const char *from, const char *to, const char *from2, const char *to2, const char *tmpl_text,
				     u32 tlen);
void omcid_test_rows_planted_end(void);
/* the tests' device shorthand (entry and model members in one object) laid out as library format 4, in place (a text in
 * format 4 already, or no JSON object, unchanged): the new length, or -EFBIG */ /*@ W1372 */
long omcid_test_fmt4(char *buf, u32 cap);
/* a policy's ITEMS as bits, in THE vocabulary's order (common/profile_fields.h PROFILE_POLICY: each
 * slot's words but its first, then the behaviours — TQ_*) — and a policy compared slot by slot (uc / ai / gu / tw: each slot's
 * word, beh: the behaviours on) */ /*@ W1372 (W1334 §5.5; part O3) */
u32 omcid_test_pol_words(const struct omcid_policy *pol);
bool omcid_test_pol(const struct omcid_policy *pol, u8 uc, u8 ai, u8 gu, u8 tw, u32 beh);
/* a persona's cell as the tests read it — its value as a number (-1 = no value), its value as the text an
 * owner's option takes (omng_ident_render; NULL = no value — one of four rotating buffers), its evidence (-1 = no cell) */ /*@ W1382 (W1334 §5.5) */
int omcid_test_cnum(const struct omcid_persona *p, const char *coord);
const char *omcid_test_ctext(const struct omcid_persona *p, const char *coord);
int omcid_test_cev(const struct omcid_persona *p, const char *coord);
/* d is a LABEL DEVICE — an entry of labels.json (the product's own definition: gen_labels.py writes the file,
 * lib_dist.py lower_label compiles each entry into a model of its identity cells alone), read by name from the source beside the
 * templates the tests read; never guessed from a device's shape (a provisional ROWS model without a match is no label device) */ /*@ W1334 part T29 */
bool omcid_test_label_device(const struct omcid_persona *d);
#define TQ_UNKNOWN_CLASS_4 0x1u
#define TQ_UNKNOWN_CLASS_0 0x2u          /*@ (W1334 C5) */
#define TQ_CREATE_UNKNOWN_DEFAULT 0x4u   /*@ (W1334 C5: create_unknown_class's words but its first) */
#define TQ_CREATE_UNKNOWN_4 0x8u
#define TQ_CREATE_UNKNOWN_0 0x10u
#define TQ_ABSENT_INST_5 0x20u
#define TQ_ABSENT_ACTION_2 0x40u
#define TQ_GET_UNDEF_1 0x80u
#define TQ_GET_UNDEF_3 0x100u
#define TQ_GET_UNDEF_9_BARE 0x200u
#define TQ_GET_UNDEF_9_MASKS 0x400u
#define TQ_TBL_GET_WITH_OTHERS 0x800u
#define TQ_EVTOCD_TPID_8100 0x1000u
#define TQ_CP_VENDOR_FROM_MIB 0x2000u
#define TQ_CP_TYPE_ANY 0x4000u
#define TQ_DYN_PWR_LATER 0x8000u
#define TQ_ANIG_TEST_ANY 0x10000u
#define TQ_EXT_PM_ANY_PARENT 0x20000u
#define TQ_VLAN_TAG_ANY_MODE 0x40000u
#define TQ_ITEMS 20u   /* the items: 12 slot words but each slot's first, 8 behaviours */
const char *omcid_test_lib_file(void);
const char *omcid_test_lib_tmpl(void);
const struct omcid_library *omcid_test_library(void);   /* the shipped one (loaded at the start) */
/* a profile's in-force state is kept per SLOT (a layer, top down, and an evidence class). The tests name
 * the slot by the layer's ROLE: T_DEV / T_DEV_HELD = the model layer's confirmed / provisional statements, T_STK / T_STK_HELD
 * = the family layer's (OMCID_SLOTS = the role is no layer: never in force, no why) */ /*@ W1372 (W1334 §5.5) */
struct omcid_profile;
u32 omcid_test_slot(const struct omcid_profile *p, u8 kind, bool prov);
u8  omcid_test_why(const struct omcid_profile *p, u32 slot, u8 fact);
#define T_DEV(p)      omcid_test_slot((p), 0, false)
#define T_DEV_HELD(p) omcid_test_slot((p), 0, true)
#define T_STK(p)      omcid_test_slot((p), 1, false)
#define T_STK_HELD(p) omcid_test_slot((p), 1, true)

/* every other library a test makes goes through THE loader too (omcid_library_refresh, the daemon's): the shipped text
 * `text` (NULL = the tests' shipped file) and the local profiles of local_dir through ls / rd (NULL = none; rd NULL = the disk:
 * the templates). The result is CURRENT (a refresh makes it so) and cached; the same inputs give the same library again.
 * omcid_test_lib_base: the tests' library current again (the cache keeps the others: a configuration may still point into one);
 * omcid_test_lib_sweep: that, and every other library freed (the daemon's sweep with the tests' library alone live). */ /*@ W1218 */
const struct omcid_library *omcid_test_lib_load(const char *text, const char *local_dir, omcid_lib_read_fn rd,
						omcid_lib_list_fn ls);
void omcid_test_lib_base(void);
void omcid_test_lib_sweep(void);
const struct omcid_mibfile_res *omcid_test_cli_tmpl_res(void);   /* the last template load's result */
void omcid_test_cli_env_end(void);
void omcid_test_cli_serial(const u8 *sn);   /* the driver's GTC serial number (8 bytes; NULL = zeros) */ /*@ W813 */
struct mib *omcid_test_cli_mib(void);
struct omci_ctx *omcid_test_cli_ctx(void);
const char *omcid_test_cli_req(const char *req);
/* the OMCI frames the harness's device was handed (alarms, AVCs, answers) since the last reset — the first 16 —,
 * frame i and its length (NULL past them) */ /*@ W1334 part O6j */
void omcid_test_cli_tx_reset(void);
u32 omcid_test_cli_tx_n(void);
const u8 *omcid_test_cli_tx(u32 i, u32 *len);

/*@ ---- omcid_test_mcast.c's exception frame (W1150: the TV document's test joins with it): an 8-B exception header (index 23)
 * on LAN `port`, Ethernet with `tag` (0 = untagged), IPv4 with a router alert, the IGMP message ig (n bytes) into f (2048 B);
 * up = from the LAN. Returns the frame's length */
u32 omcid_test_igmp_frame(u8 *f, u8 port, bool up, u16 cvid, u16 tag, u32 src, u32 dst, const u8 *ig, u32 n);
/* ... and its MLD frame: IPv6 from fe80::20 (bytes 8 + 14 + 8 .. 23 of f) with a hop-by-hop router alert to dst16, the ICMPv6
 * message m (n bytes) */
u32 omcid_test_mld_frame(u8 *f, u8 port, bool up, const u8 *dst16, const u8 *m, u32 n);

/* ---- self-registering tests: OMCID_UTEST(t_foo); in a group's test file (same mechanism as OMCID_GROUP) ---- */
struct omcid_utest { const char *name; void (*fn)(void); };
#define OMCID_UTEST(f) \
	static const struct omcid_utest omcid_utest_rec_##f = { #f, f }; \
	static const struct omcid_utest *const omcid_utest_ref_##f \
	__attribute__((used, section("omcid_utests"), aligned(sizeof(void *)))) = &omcid_utest_rec_##f

/*@ W1446 IDR: the card-identity derivation an identity lays — kind (cls, attr)'s bytes, NULL = not laid; _set lays one (a test's
 * hand-made identity) */
#include "../omcid_config.h"
static inline const u8 *t_card(const struct omcid_ident *id, unsigned cls, unsigned attr)
{
	int k = gk_ucell_kind_of(cls, attr);
	return k >= 0 && (id->card_laid & (1u << k)) ? id->card_val[k] : NULL;
}
static inline void t_card_set(struct omcid_ident *id, unsigned cls, unsigned attr, const char *b, u32 n)
{
	int k = gk_ucell_kind_of(cls, attr);
	if (k < 0)
		return;
	memset(id->card_val[k], 0, sizeof id->card_val[k]);
	memcpy(id->card_val[k], b, n);
	id->card_laid |= (u16)(1u << k);
}
#endif
