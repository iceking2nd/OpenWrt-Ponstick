/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_config.c — TASKS #619: omcid configures itself (omcid_config.c) and the MIB transform stage (omcid_mibfile.c).
 * The whole-corpus proof against the r653 init script is `make test-mib_build_equiv`; these are the unit checks of each
 * decision (a table stands in for libuci / fw_printenv / stat) and of the status document's shape (§24). */
#include "omcid_test.h"
#include "omcid_uni.h"   /* r684 part IH1: omcid_iphost_me */
#include "omcid_config.h"
#include "omcid_equip.h"   /* OMCID_ENV_ABSENT */
#include "omcid_rbjson.h"  /* the section as the file holds it */ /*@ W906 */
#include "str/str.h"
#include <string.h>

struct kv { const char *k, *v; };
struct tio {
	const struct kv *uci, *env;
	const char *const *files;
	const char *netifd;          /* netifd's device of lct (NULL = netifd does not answer) */ /*@ W1035 */
	u32 netifd_asked;
};

static long t_uci(void *user, const char *path, char *out, u32 cap)
{
	const struct tio *t = (const struct tio *)user;
	for (const struct kv *p = t->uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}

static int t_env(void *user, const char *name, char *out, u32 cap)
{
	const struct tio *t = (const struct tio *)user;
	for (const struct kv *p = t->env; p && p->k; p++)
		if (str_eq(p->k, name)) {
			strlcpy(out, p->v, cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}

static bool t_file(void *user, const char *path)
{
	const struct tio *t = (const struct tio *)user;
	for (const char *const *f = t->files; f && *f; f++)
		if (str_eq(*f, path))
			return true;
	return false;
}

static int t_netifd(void *user, char *out, u32 cap)
{
	struct tio *t = (struct tio *)user;
	t->netifd_asked++;
	if (!t->netifd)
		return -1;
	strlcpy(out, t->netifd, cap);
	return 0;
}

static struct tio g_t;   /*@ the last resolve's inputs (W1035: netifd's answer, set by the caller first) */
static void resolve(struct omcid_cfg *c, u32 given, const struct kv *uci, const struct kv *env, const char *const *files)
{
	struct omcid_cfg_io io = { &g_t, t_uci, t_env, t_file, t_netifd, 0 };
	g_t.uci = uci;
	g_t.env = env;
	g_t.files = files;
	g_t.netifd_asked = 0;
	omcid_cfg_resolve(c, given, &io);
}

/* the option words, space-joined */
static const char *words(const struct omcid_cfg *c)
{
	static char b[512];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	for (int i = 0; i < c->argc; i++)
		sb_printf(&sb, "%s%s", i ? " " : "", c->argv[i]);
	return b;
}

static void t_cfg_defaults(void)
{
	static struct omcid_cfg c;
	static const struct kv none[] = { { NULL, NULL } };
	resolve(&c, 0, none, none, NULL);
	expect(c.from_uci, "cfg: no -p = the UCI start");
	expect(str_eq(words(&c), "-d 3 -p /etc/mibs/data_1g_8q_us1280_ds512.ini -o 160 -i 0 -l /tmp/log/omcid_debug"),
	       "cfg: nothing configured = omcid.sh's default argv (no -g without an LCT device)");
	expect(c.tmpl_src == OMCID_SRC_AUTO && !c.xf.active && c.xf.slot == -1, "cfg: auto PPTP template, no transform");
	resolve(&c, OMCID_OPT_P | OMCID_OPT_O, none, none, NULL);
	expect(!c.from_uci && c.argc == 0 && c.tmpl_src == OMCID_SRC_ARGV && c.omcc_src == OMCID_SRC_ARGV,
	       "cfg: -p on the command line = stock2's argv start, nothing read");
}
OMCID_UTEST(t_cfg_defaults);

static void t_cfg_phases(void)
{
	static struct omcid_cfg c;
	static const struct kv env1[] = { { "mib_file", "data_2g_8q.ini=x" }, { "omci_iop_mask", "0x10" }, { NULL, NULL } };
	static const struct kv uci1[] = { { "gpon.onu.mib_file", "voice_1g_4q.ini" }, 
					  { "gpon.onu.omcc_version", "176" }, { "network.lct.device", "lct2" },
					  { "gpon.onu.omci_log_level", " 0 " }, { "gpon.onu.omci_log_to_console", "0" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=7" }, { NULL, NULL } };
	static const char *const files1[] = { "/etc/mibs/data_2g_8q.ini", NULL };
	static const char *const files0[] = { NULL };
	static const struct kv noenv[] = { { NULL, NULL } };
	/*@ W1189 (TASKS #734): the U-Boot variables mib_file and omci_iop_mask are no longer read — the options alone are the
	 * owner's home of the template and the mask (until r680 the variables won, omcid.sh's rule) */
	resolve(&c, 0, uci1, env1, files1);
	expect(str_eq(words(&c), "-d 0 -p /etc/mibs/voice_1g_4q.ini -o 176 -i 7 -g3 -l /tmp/log/omcid_debug"),
	       "cfg: the U-Boot variables mib_file and omci_iop_mask are NOT read (the options alone: uci's template, -i 7); lct2 -> "
	       "-g3; level 0; console '0' = the file (TASKS #774: omcid.sh's `[ -n ]` took '0' as the console)");
	expect(c.tmpl_src == OMCID_SRC_UCI && c.iop_src == OMCID_SRC_UCI && c.lct_src == OMCID_SRC_UCI &&
	       c.dbg_src == OMCID_SRC_UCI && c.log_src == OMCID_SRC_UCI && c.omcc_src == OMCID_SRC_UCI, "cfg: the sources");
	resolve(&c, 0, noenv, env1, files1);
	expect(strstr(words(&c), "-p /etc/mibs/data_1g_8q_us1280_ds512.ini -o 160 -i 0 ") && c.tmpl_src == OMCID_SRC_AUTO &&
	       c.iop_src == OMCID_SRC_DEFAULT,
	       "cfg: with no option the two U-Boot variables change nothing (the automatic template, -i 0)");
	resolve(&c, 0, uci1, env1, files0);
	expect(str_eq(c.tmpl, "/etc/mibs/voice_1g_4q.ini") && c.tmpl_src == OMCID_SRC_UCI,
	       "cfg: uci's mib_file is taken with no test that the file exists");
	resolve(&c, OMCID_OPT_I | OMCID_OPT_D | OMCID_OPT_G, uci1, noenv, files0);
	expect(str_eq(words(&c), "-p /etc/mibs/voice_1g_4q.ini -o 176 -l /tmp/log/omcid_debug") && c.iop_src == OMCID_SRC_ARGV,
	       "cfg: a key given on the command line is not resolved (it overrides)");
	{
		/*@ TASKS #774, OMCID-FIX(log console flag): '1' alone is the console; a value outside the key's 0|1 form is the
		 * default (the file, source default) */
		static const struct kv u1[] = { { "gpon.onu.omci_log_to_console", " 1 " }, { NULL, NULL } };
		static const struct kv uy[] = { { "gpon.onu.omci_log_to_console", "yes" }, { NULL, NULL } };
		resolve(&c, 0, u1, noenv, files0);
		expect(strstr(words(&c), "-l /dev/console") && c.log_src == OMCID_SRC_UCI, "cfg: console '1' = /dev/console");
		resolve(&c, 0, uy, noenv, files0);
		expect(strstr(words(&c), "-l /tmp/log/omcid_debug") && c.log_src == OMCID_SRC_DEFAULT,
		       "cfg: console 'yes' (outside 0|1) = the file, source default");
	}
	{
		static const struct kv u[] = { { "gpon.onu.mib_file", "auto.ini" }, { "gpon.onu.uni_type", "VeIp" },
					       { "gpon.onu.veip_layout", "PRX126" }, { "gpon.onu.omci_log_level", "3 4" },
					       { "network.lct.device", "lct8" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		expect(str_eq(words(&c), "-d 3 -p /etc/mibs/data_1v_8q.ini -o 160 -i 0 -g9 -l /tmp/log/omcid_debug"),
		       "cfg: auto.ini = auto; veip any case; two words = level 3; device lct8 -> -g9");
		expect(c.xf.prx126 && c.xf.slot == 14 && c.xf.active, "cfg: prx126 on the auto VEIP template, slot 14");
		expect(c.dbg_bad && str_eq(c.dbg_raw, "3 4") && c.dbg_src == OMCID_SRC_DEFAULT, "cfg: '3 4' is a refused level text");
	}
	/*@ W1035: -g's device is THE LCT device rule (gk_lct_device, config_onu's LAN_PORT filter reads the same) — netifd's own
	 * answer when the configuration has the interface, else network.lct.device, else the first word of network.lct.ifname
	 * (W906 to W1035: .device only — a restored archive naming lct by ifname built no LCT ME: no -g) */
	{
		static const struct kv ifn[] = { { "network.lct", "interface" }, { "network.lct.ifname", "lct0" }, { NULL, NULL } };
		static const struct kv ifn2[] = { { "network.lct", "interface" }, { "network.lct.ifname", "lct1 eth0" }, { NULL, NULL } };
		static const struct kv both[] = { { "network.lct", "interface" }, { "network.lct.device", "lct0" },
						  { "network.lct.ifname", "lct2" }, { NULL, NULL } };
		static const struct kv nosec[] = { { "network.lct.device", "lct0" }, { NULL, NULL } };
		g_t.netifd = NULL;
		resolve(&c, 0, ifn, noenv, files0);
		expect(c.lct_dev_set && str_eq(c.lct_dev, "lct0") && strstr(words(&c), " -g1 ") && g_t.netifd_asked == 1,
		       "cfg lct: netifd silent, network.lct.ifname alone -> its device lct0, -g1");
		resolve(&c, 0, ifn2, noenv, files0);
		expect(str_eq(c.lct_dev, "lct1") && strstr(words(&c), " -g2 "), "cfg lct: an ifname list -> its first word (lct1, -g2)");
		resolve(&c, 0, both, noenv, files0);
		expect(str_eq(c.lct_dev, "lct0") && strstr(words(&c), " -g1 "), "cfg lct: .device beats .ifname (netifd's precedence)");
		{
			static const struct kv empty[] = { { "network.lct", "interface" }, { "network.lct.device", "" },
							   { "network.lct.ifname", "lct0" }, { NULL, NULL } };
			resolve(&c, 0, empty, noenv, files0);
			expect(!c.lct_dev_set && !strstr(words(&c), " -g"),
			       "cfg lct: an EMPTY .device still beats .ifname (netifd's interface.c; r653's `device || ifname` alike): no -g");
		}
		g_t.netifd = "lct3";
		resolve(&c, 0, both, noenv, files0);
		expect(str_eq(c.lct_dev, "lct3") && strstr(words(&c), " -g4 ") && c.lct_src == OMCID_SRC_UCI,
		       "cfg lct: netifd's own device beats the configuration (lct3, -g4)");
		resolve(&c, 0, nosec, noenv, files0);
		expect(g_t.netifd_asked == 0 && str_eq(c.lct_dev, "lct0") && strstr(words(&c), " -g1 "),
		       "cfg lct: no network.lct section -> netifd not asked; .device read as before");
		g_t.netifd = NULL;
	}
	/*@ W855: ONE range 0..4 (omcid_dbg_level_set's): 4 is a level, 5 / 7 / 42 / abc are not — the default -d 3, the text kept
	 * for the start's log line and the status (until W855 5..7 were passed on as -d 5..7, which omcid then ignored) */
	{
		static const char *const bad[] = { "5", "7", "42", "abc", " 9 ", "-1" };
		/* the text as read has its blanks at either end dropped (" 9 " is kept as "9") */ /*@ W1036 (gpon_keys.h BLANKS) */
		static const char *const raw[] = { "5", "7", "42", "abc", "9", "-1" };
		static struct kv u[] = { { "gpon.onu.omci_log_level", NULL }, { NULL, NULL } };
		u[0].v = "4";
		resolve(&c, 0, u, noenv, files0);
		expect(strstr(words(&c), "-d 4 ") && !c.dbg_bad && c.dbg_src == OMCID_SRC_UCI, "cfg: level 4 is a level");
		for (u32 i = 0; i < ARRAY_LEN(bad); i++) {
			u[0].v = bad[i];
			resolve(&c, 0, u, noenv, files0);
			expect(strstr(words(&c), "-d 3 ") && c.dbg_bad && c.dbg_src == OMCID_SRC_DEFAULT && str_eq(c.dbg_raw, raw[i]),
			       "cfg: a stored level text that is not 0-4 -> the default -d 3, refused (W855)");
		}
		expect(omcid_log_level_parse(" 0 ") == 0 && omcid_log_level_parse("4") == 4 && omcid_log_level_parse("5") == -1 &&
		       omcid_log_level_parse("") == -1 && omcid_log_level_parse("04") == 4 && omcid_log_level_parse("+1") == -1,
		       "cfg: omcid_log_level_parse = THE validator's level (W1334 part O5c: \"04\" is 4, as the page takes it; \"+1\" no "
		       "level)");
	}
	{
		static const struct kv u[] = { { "gpon.onu.mib_file", "data_1v_8q.ini" }, { "gpon.onu.uni_type", "veip" },
					       { "gpon.onu.veip_layout", "prx126" }, { "gpon.onu.pon_slot", "0x0a" },
					       { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		expect(!c.xf.prx126 && c.xf.slot == 10, "cfg: an explicit mib_file wins over the layout; pon_slot 0x0a = 10");
	}
	{
		static const struct kv u[] = { { "gpon.onu.pon_slot", "256" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		expect(c.slot_bad && c.xf.slot == -1 && !c.xf.active, "cfg: pon_slot 256 is ignored (logged), not truncated");
	}
	{	/*@ OMCID-FIX(pon slot decimal), NOSY-3 F1: a leading zero is decimal, never octal; "08" is a slot, not a silent no-op */
		static const struct kv u[] = { { "gpon.onu.pon_slot", "010" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		expect(!c.slot_bad && c.xf.slot == 10, "cfg: pon_slot 010 = slot 10 (decimal), not 8 (octal)");
	}
	{
		static const struct kv u[] = { { "gpon.onu.pon_slot", "08" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		expect(!c.slot_bad && c.xf.slot == 8, "cfg: pon_slot 08 = slot 8 (was refused silently as bad octal)");
	}
}
OMCID_UTEST(t_cfg_phases);

/* the identity resolver (omcid_config.h "the identity") — each case is a r657 mechanism's decision: config_onu's
 * EEPROM write (trimmed, fits, no byte after a 0x00, not old format), 7b.1 / 7b.3, and the shipped answer rules (the RAW
 * text, a first byte != 0, pad). The whole-wire proof against r657's own code is `make test-ident-matrix`. */ /*@ TASKS #621 */
static void t_cfg_identity(void)
{
	static struct omcid_cfg c;
	static const struct kv noenv[] = { { NULL, NULL } };
	static const struct kv u[] = { { "gpon.onu.vendor_id", "\\x41BCDE" }, { "gpon.onu.ont_version", "CC4.A" },
				       { "gpon.onu.equipment_id", "X\\0Y" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=1" }, { NULL, NULL } };
	static const struct kv u2[] = { { "gpon.onu.ont_version", "CC4.A\\0" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=1" }, { NULL, NULL } };
	static const struct kv ok[] = { { "gpon.onu.vendor_id", " HWTC " }, { "gpon.onu.equipment_id", "HG8240H5\\0\\0" },
					{ "gpon.onu.ont_version", "168D.A" }, { NULL, NULL } };
	static const struct kv empty[] = { { "gpon.onu.vendor_id", "" }, { "gpon.onu.equipment_id", "\\0" }, { NULL, NULL } };
	/* an option of blanks alone trims to no value — the module's own (until then SPGA / SPGMAC) */ /*@ W1334 part O5c */
	static const struct kv blanks[] = { { "gpon.onu.vendor_id", "   " }, { "gpon.onu.equipment_id", " \t " }, { NULL, NULL } };
	static const struct kv old[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.mib_customized", "1" }, { NULL, NULL } };
	static const struct kv stock[] = { { "gpon.onu.vendor_id", "HWTC" },
					   { "gpon.onu.equipment_id", "MA5671A-G1\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0" },
					   { "gpon.onu.ont_version", "CC4.A00000000" }, { NULL, NULL } };
	static const struct kv pad[] = { { "gpon.onu.equipment_id", " MOD\\0" }, { "gpon.onu.ont_version", "V1" },
					 { "gpon.onu.ident_pad", "space" }, { "gpon.onu.vendor_id", "ZTEG" }, { NULL, NULL } };
	static const struct kv pad0[] = { { "gpon.onu.ont_version", "\\0V1" }, { "gpon.onu.equipment_id", "\\0M" }, { NULL, NULL } };
	/* a text typed with its own blanks keeps them; the TM option is the custom profile's cell 256.4 */ /*@ W1334 §5.6 (part O2) */
	static const struct kv padown[] = { { "gpon.onu.equipment_id", "MOD\\x20\\x20" }, { NULL, NULL } };
	static const struct kv tm[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.cell", "256.4=1" },
					{ NULL, NULL } };
	static const struct kv tmx[] = { { "gpon.onu.tm_option", "1" }, { NULL, NULL } };
	static const struct kv all[] = { { "gpon.onu.vendor_id", "ALCL" },
					 { "gpon.onu.ont_version", "3FE5" }, { "gpon.onu.equipment_id", "G-010S-P" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=all" }, { NULL, NULL } };
	static const struct kv allpart[] = { { "gpon.onu.ont_version", "3FE5" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=all" }, { NULL, NULL } };
	/* a typed software version applies (the on / off option that gated it is gone) */ /*@ W1189 (R3) */
	static const struct kv sw[] = { { "gpon.onu.omcid_version", "V5R019" }, { NULL, NULL } };
	static const struct kv sw2[] = { { "gpon.onu.omcid_version2", "W2" }, { NULL, NULL } };
	static const struct kv swoff[] = { { "gpon.onu.omcid_version", "\\0V5R019" }, { NULL, NULL } };
	resolve(&c, 0, u, noenv, NULL);
	expect(c.id.on && c.id.vendor_src == OMCID_ID_REFUSED, "ident: a vendor id decoding past 4 bytes is not written (the "
	       "EEPROM's, as config_onu refused it)");
	expect(c.id.equip_src == OMCID_ID_REFUSED, "ident: a byte after a 0x00 is not written (sfp_i2c -s takes a C string)");
	expect(c.id.version_set && !memcmp(c.id.version, "CC4.A\0", 6) && !t_card(&c.id, 6, 4),
	       "ident: cp_hw_ver_sync with the stock text CC4.A: no ME 6 version (7b.3)");
	expect(c.id.card_word == OMCID_ME6_VERSION && c.id.tm == -1 && !c.id.sw_set[0] && !c.id.sw_set[1], "ident: the other attributes keep their sources");
	resolve(&c, 0, u2, noenv, NULL);
	expect(t_card(&c.id, 6, 4) && !memcmp(t_card(&c.id, 6, 4), "CC4.A\0", 6), "ident: CC4.A\\0 is not the text CC4.A (7b.3)");
	resolve(&c, 0, ok, noenv, NULL);
	expect(c.id.vendor_src == OMCID_ID_CONFIG && !memcmp(c.id.vendor, "HWTC", 4), "ident: the vendor id TRIMMED (co_uci_get)");
	expect(c.id.equip_src == OMCID_ID_CONFIG && !memcmp(c.id.equip, "HG8240H5\0\0\0\0", 12),
	       "ident: trailing \\0 padding is fine");
	expect(c.xf.ident && c.xf.active && c.xf.id == &c.id, "ident: the transform stage carries it");
	resolve(&c, 0, empty, noenv, NULL);
	expect(c.id.vendor_src == OMCID_ID_EEPROM && c.id.equip_src == OMCID_ID_REFUSED && !c.xf.ident &&
	       c.prof.label_bad[OMCID_PL_EQUIP] && !c.prof.label_bad[OMCID_PL_VENDOR],
	       "ident: an empty vendor id is no value -> the module's own (the EEPROM's, W1334 part O5c: no SPGA of the option's); an "
	       "equipment id of zero bytes only is no value (W1334 §5.6 C2): refused, named, the EEPROM's");
	resolve(&c, 0, blanks, noenv, NULL);
	expect(c.id.vendor_src == OMCID_ID_EEPROM && c.id.equip_src == OMCID_ID_EEPROM && !c.xf.ident &&
	       !c.prof.label_bad[OMCID_PL_VENDOR] && !c.prof.label_bad[OMCID_PL_EQUIP],
	       "ident: a vendor id / equipment id of blanks alone is no value -> the module's own (the EEPROM's), refused by nobody "
	       "(W1334 part O5c: the option's meaning \"empty = the module's own\"; until then SPGA / SPGMAC)");
	resolve(&c, 0, noenv, noenv, NULL);
	expect(c.id.vendor_src == OMCID_ID_EEPROM && c.id.equip_src == OMCID_ID_EEPROM && !c.id.version_set && !c.xf.ident,
	       "ident: absent -> the EEPROM / the template (stock2's)");
	/*@ #658 D2 (W908): a pre-D17 ("old format") file is applied as it is — by config_onu and here */
	resolve(&c, 0, old, noenv, NULL);
	expect(c.id.vendor_src == OMCID_ID_CONFIG && !memcmp(c.id.vendor, "ALCL", 4) && c.id.equip_src == OMCID_ID_EEPROM,
	       "ident: mib_customized present: the vendor id applied as it is (no old format)");
	resolve(&c, 0, stock, noenv, NULL);
	expect(c.id.vendor_src == OMCID_ID_CONFIG && !memcmp(c.id.vendor, "HWTC", 4) && c.id.equip_src == OMCID_ID_CONFIG &&
	       !memcmp(c.id.equip, "MA5671A-G1\0\0\0\0\0\0\0\0\0\0", 20) && c.id.version_set &&
	       !memcmp(c.id.version, "CC4.A00000000\0", 14),
	       "ident: stock's default triple (mangled version) applied as it is (no old format)");
	resolve(&c, 0, pad, noenv, NULL);
	expect(!c.id.equip_pad && c.id.equip_src == OMCID_ID_CONFIG && !memcmp(c.id.equip, "MOD\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 20) &&
	       c.id.version_set && !memcmp(c.id.version, "V1\0\0\0\0\0\0\0\0\0\0\0\0", 14),
	       "ident: gpon.onu.ident_pad is read no more (W1334 §5.6): the texts keep their own bytes, nul-filled (the equipment id's "
	       "blanks at either end dropped, W1036) — a model's padding is t_persona_resolve_r3's");
	expect(c.id.vendor_src == OMCID_ID_CONFIG && !memcmp(c.id.vendor, "ZTEG", 4), "ident: the vendor id is never padded");
	resolve(&c, 0, padown, noenv, NULL);
	expect(!c.id.equip_pad && c.id.equip_src == OMCID_ID_CONFIG && !memcmp(c.id.equip, "MOD  \0", 6),
	       "ident: a text typed with its own blanks (\\x20) presents them");
	resolve(&c, 0, pad0, noenv, NULL);
	expect(!c.id.version_set && c.prof.label_bad[OMCID_PL_VERSION] && !c.id.equip_pad && c.id.equip_src == OMCID_ID_REFUSED &&
	       c.prof.label_bad[OMCID_PL_EQUIP],
	       "ident: a text with a 0x00 before its last byte is no value (W1334 §5.6 C2, THE validator): refused, named, the next "
	       "layer's (the template's version, the EEPROM's equipment id)");
	resolve(&c, 0, tm, noenv, NULL);
	expect(c.id.tm == 1 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_PROFILE && c.prof.profile,
	       "ident: the custom profile's cell 256.4=1 is the TM option presented (W1334 §5.6)");
	resolve(&c, 0, tmx, noenv, NULL);
	expect(c.id.tm == -1 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_MODULE,
	       "ident: gpon.onu.tm_option is read no more (W1334 §5.6): the template's TM option");
	resolve(&c, 0, all, noenv, NULL);
	expect(c.id.card_word == OMCID_ME6_ALL && t_card(&c.id, 6, 9) && t_card(&c.id, 6, 4) && !memcmp(t_card(&c.id, 6, 5), "ALCL", 4) &&
	       !memcmp(t_card(&c.id, 6, 9), "G-010S-P\0", 9) && !memcmp(t_card(&c.id, 6, 4), "3FE5\0", 5),
	       "ident: cp_hw_ver_sync all: ME 6 attrs 4 / 5 / 9");
	resolve(&c, 0, allpart, noenv, NULL);
	expect(t_card(&c.id, 6, 4) && !t_card(&c.id, 6, 9) && !t_card(&c.id, 6, 5), "ident: all with the version alone in force: the version only (W1446 IDR: each kind whose text is in force)");
	resolve(&c, 0, sw, noenv, NULL);
	expect(c.id.sw_set[0] && c.id.sw_set[1] && !memcmp(c.id.sw[1], "V5R019\0", 7), "ident: omcid_version -> both images");
	resolve(&c, 0, sw2, noenv, NULL);
	expect(!c.id.sw_set[0] && c.id.sw_set[1] && !memcmp(c.id.sw[1], "W2\0\0\0\0\0\0\0\0\0\0\0\0", 14),
	       "ident: omcid_version2 alone -> image 1 (its own bytes: no padding option)");
	resolve(&c, 0, swoff, noenv, NULL);
	expect(!c.id.sw_set[0] && !c.id.sw_set[1] && c.prof.label_bad[OMCID_PL_SW0],
	       "ident: a software version decoding to a first byte 0 is not one: refused, the env's versions");
	resolve(&c, OMCID_OPT_P, u, noenv, NULL);
	expect(!c.id.on && !c.xf.ident, "ident: the argv start (-p): nothing of it (stock2's sources)");
}
OMCID_UTEST(t_cfg_identity);

/* the LOID pair UCI first — each case is the r657 chain's decision (config_onu's trimmed read, sfp_i2c's 24 / 12-
 * byte field, a byte >= 0x80 = a clear that `-g` never mirrors, omcid's env read stopping at a newline). The wire proof against
 * r657 is `make test-ident-matrix` (the LOID cases). */ /*@ D37 (W804) */
static void t_cfg_loid(void)
{
	static struct omcid_cfg c;
	static const struct kv noenv[] = { { NULL, NULL } };
	static const struct kv pair[] = { { "gpon.onu.omci_loid", "UCILOID" }, { "gpon.onu.omci_lpwd", "UCIPW" }, { NULL, NULL } };
	static const struct kv trim[] = { { "gpon.onu.omci_loid", " \tLOID-T \r\n" }, { NULL, NULL } };
	static const struct kv lng[] = { { "gpon.onu.omci_loid", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123" },
					 { "gpon.onu.omci_lpwd", "pw0123456789xyz" }, { NULL, NULL } };
	static const struct kv blank[] = { { "gpon.onu.omci_loid", "   " }, { NULL, NULL } };
	static const struct kv utf8[] = { { "gpon.onu.omci_loid", "LOID\xc3\xa9" }, { "gpon.onu.omci_lpwd", "pw" }, { NULL, NULL } };
	static const struct kv utf8late[] = { { "gpon.onu.omci_lpwd", "ABCDEFGHIJKL\xc3\xa9" }, { NULL, NULL } };
	static const struct kv esc[] = { { "gpon.onu.omci_loid", "AB\\x41C\\0" }, { NULL, NULL } };
	static const struct kv nl[] = { { "gpon.onu.omci_loid", "AB\nCD" }, { NULL, NULL } };
	char out[32];
	resolve(&c, 0, noenv, noenv, NULL);
	expect(c.id.cred_src[0] == OMCID_CRED_ENV && c.id.cred_src[1] == OMCID_CRED_ENV &&
	       !omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) && !omcid_ident_cred(&c.id, "omci_lpwd", out, sizeof out),
	       "loid: absent -> the env (stock2's source; a host-written LOID keeps reaching the OLT)");
	resolve(&c, 0, pair, noenv, NULL);
	expect(c.id.cred_src[0] == OMCID_CRED_CONFIG && omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) &&
	       str_eq(out, "UCILOID") && omcid_ident_cred(&c.id, "omci_lpwd", out, sizeof out) && str_eq(out, "UCIPW"),
	       "loid: set -> the configured LOID and password (D37: UCI first)");
	expect(!omcid_ident_cred(&c.id, "omci_iop_mask", out, sizeof out) && !omcid_ident_cred(NULL, "omci_loid", out, sizeof out),
	       "loid: only the two names, only with an identity");
	resolve(&c, 0, trim, noenv, NULL);
	expect(omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) && str_eq(out, "LOID-T"),
	       "loid: trimmed as config_onu reads it (co_uci_get)");
	resolve(&c, 0, lng, noenv, NULL);
	expect(omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) && str_eq(out, "ABCDEFGHIJKLMNOPQRSTUVWX") &&
	       omcid_ident_cred(&c.id, "omci_lpwd", out, sizeof out) && str_eq(out, "pw0123456789"),
	       "loid: cut to the EEPROM fields, 24 / 12 bytes (sfp_field_fill)");
	resolve(&c, 0, blank, noenv, NULL);
	expect(c.id.cred_src[0] == OMCID_CRED_ENV, "loid: blank once trimmed -> the env (config_onu writes nothing)");
	resolve(&c, 0, utf8, noenv, NULL);
	expect(c.id.cred_src[0] == OMCID_CRED_REFUSED && !omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) &&
	       c.id.cred_src[1] == OMCID_CRED_CONFIG,
	       "loid: a byte >= 0x80 in the field -> REFUSED, the env (sfp_i2c: a clear, `-g` mirrors nothing)");
	resolve(&c, 0, utf8late, noenv, NULL);
	expect(c.id.cred_src[1] == OMCID_CRED_CONFIG && omcid_ident_cred(&c.id, "omci_lpwd", out, sizeof out) &&
	       str_eq(out, "ABCDEFGHIJKL"), "loid: a byte >= 0x80 past the field never reaches it");
	resolve(&c, 0, esc, noenv, NULL);
	expect(omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) && str_eq(out, "AB\\x41C\\0"),
	       "loid: no identity-grammar decode (sfp_i2c -s writes the text as it is)");
	resolve(&c, 0, nl, noenv, NULL);
	expect(omcid_ident_cred(&c.id, "omci_loid", out, sizeof out) && str_eq(out, "AB"),
	       "loid: a newline ends it (omcid's env read, stock2 sscanf %64[^\\n])");
	resolve(&c, OMCID_OPT_P, pair, noenv, NULL);
	expect(!omcid_ident_cred(&c.id, "omci_loid", out, sizeof out), "loid: the argv start (-p): the env only (stock2)");
}
OMCID_UTEST(t_cfg_loid);

/* an attribute's bytes in an ME's data (the class's own layout) */
static const u8 *attr_at(const struct me *me, u8 n)
{
	for (u8 i = 0; me && me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == n)
			return me->data + me->cls->attrs[i].offset;
	return NULL;
}

static struct omcid_mib_xform g_xf;
static const char *g_xtext;
static struct omcid_mibfile_res g_xres;
static int xf_load(struct omci_ctx *ctx, struct mib *mib)
{
	return omcid_mibfile_load_x(ctx, mib, g_xtext, (u32)strlen(g_xtext), &g_xres, &g_xf);
}

/* r684 part IH1: the load, then ME 134/0 held out of the upload — a build whose upload decision moves after an IP host's init */
static int xf_load_hide0(struct omci_ctx *ctx, struct mib *mib)
{
	int rc = xf_load(ctx, mib);
	struct me *h = mib_me_find(mib, 134, 0);
	if (h)
		h->flags |= OMCI_ME_F_NO_UPLOAD;
	return rc;
}

/* the stage on a short template: the slot, the 277 related port, prx126, identity, ME 6 version, and the edit log */
static void t_cfg_xform(void)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static struct cap cap;
	struct omcid_mib_xform *xfp = &g_xf;
	static const char tmpl[] =
		"256 0 HWTC 0000000000000 00000000 2 0 0 0 0\n"
		"6 0xff01 47 1 \"        \" \"              \" ALCL 0 1 0 \"                    \" 0 0 0 0 0\n"
		"11 0x0101 0 0 0 0x00 0 1 0 2000 0 0xffff 0 0 0 0 0\n"
		"329 0x0102 0 0 \\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0 0 0xffff\n"
		"277 0x0001 1 0 0 60000 0xffff 0x01020003 0xff42 0x01 0x01 0x00000000 0xffff 0xffff "
		"\\x15\\x56\\x15\\x56\\x15\\x56\\x15\\x56 \\x00\\x00 15 3\n";
	const u8 *a;
	struct me *me;
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	ctx.portmap.cnt_lport = 4;   /* omci_api_init_seq's port map (the PPTP init maps its port through it) */
	for (u8 i = 0; i < 4; i++)
		ctx.portmap.map[i] = i;
	static struct omcid_ident id;
	memset(xfp, 0, sizeof *xfp);
	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = -1;
	id.version_set = true;
	memcpy(id.version, "168D.A\0\0\0\0\0\0\0\0", 14);
	t_card_set(&id, 6, 4, "V9", 2);
	xfp->active = true;
	xfp->slot = 14;
	xfp->prx126 = true;
	xfp->ident = true;
	xfp->id = &id;
	g_xtext = tmpl;
	ctx.run.tmpl_load = xf_load;
	if (mib_init_ex(&ctx, &m) != 0 || g_xres.err != 0)
		SAY("  xform load: line %u: %s\n", g_xres.err_line, g_xres.msg);
	expect(g_xres.err == 0 && g_xres.created == 5, "xform: the template loads (mib_init_ex, the daemon's path)");
	expect(mib_me_find(&m, 6, 0x010e) && !mib_me_find(&m, 6, 0xff01), "xform: ME 6 0xff01 -> 0x010e");
	expect(mib_me_find(&m, 11, 0x0e01) && mib_me_find(&m, 329, 0x0e02), "xform: ME 11 / 329 0x01PP -> 0x0ePP");
	a = attr_at(mib_me_find(&m, 277, 0x0001), 6);
	expect(a && a[0] == 0x0e && a[1] == 0x02 && a[3] == 0x03, "xform: ME 277 related port 0x01020003 -> 0x0e020003");
	a = attr_at(mib_me_find(&m, 329, 0x0e02), 4);
	expect(a && a[0] == 0xff && a[1] == 0xff, "xform: prx126 VEIP TCP/UDP pointer 0xffff");
	a = attr_at(mib_me_find(&m, 256, 0), 2);
	expect(a && !memcmp(a, "168D.A\0", 7), "xform: ONU-G version");
	me = mib_me_find(&m, 6, 0x010e);
	a = attr_at(me, 4);
	expect(me && me->data[0] == 47 && a && !memcmp(a, "V9\0", 3), "xform: the moved circuit pack: data kept, version set");
	expect(xfp->builds == 1 && xfp->nedit == 7 && !xfp->edit_trunc, "xform: the edit log of this build (7 edits)");
	{
		u32 moves = 0, idents = 0, values = 0;
		for (u32 i = 0; i < xfp->nedit; i++) {
			moves += xfp->edit[i].kind == OMCID_XF_EDIT_MOVE;
			idents += xfp->edit[i].kind == OMCID_XF_EDIT_IDENT;
			values += xfp->edit[i].kind == OMCID_XF_EDIT_VALUE;
		}
		expect(moves == 3 && idents == 2 && values == 2, "xform: 3 moves (6, 11, 329), 2 identity (256/2, 6/4), 2 values");
	}
	/* a MIB reset rebuilds through the stage again: the same MIB, a fresh log */
	expect(mib_reset_ex(&ctx, &m, true) == 0 && xfp->builds == 2 && xfp->nedit == 7 && mib_me_find(&m, 11, 0x0e01),
	       "xform: a MIB reset rebuilds through the stage (builds 2, the same edits)");
	/* the pipe's `mec` path is never transformed */
	{
		char line[] = "11 0x0102 0 0 0 0x00 0 1 0 2000 0 0xffff 0 0 0 0 0";
		u16 cls = 0, inst = 0;
		u32 fl = 0;
		u8 data[OMCID_ME_DATA_MAX];
		expect(omcid_mibfile_line(&ctx, &m, line, NULL, &cls, &inst, &fl, data) == 1 && inst == 0x0102,
		       "xform: mec (omcid_mibfile_line) keeps the id it is given");
	}
}
OMCID_UTEST(t_cfg_xform);

/* the status documents' members: well-formed and carrying what the readers take (the schema: test-omcid-json) */
/*@ the configuration's members, the member `persona` and the member `owner` as one JSON object — what `ubus call omcid status`
 * answers (W1408, W1419 P1: the daemon's document, omcid.json, then the identity's, persona.json, then the owner's settings,
 * owner.json; omcid_config.h omcid_doc_members) — through the builder the files are written with (omcid_rbjson.c) */
static void render(strbuf *sb, const struct omcid_cfg *c, const struct omcid_opts *o, const struct omcid_doc_state *st)
{
	static const struct omcid_doc_env e = { .pid = 1 };
	struct omcid_rbjson j;
	const struct omcid_rb_ops *rb;
	sb_putc(sb, '{');
	rb = omcid_rbjson_init(&j, sb, false);
	omcid_doc_members(rb, OMCID_DOC_DAEMON, c, o, st, &e);
	omcid_doc_members(rb, OMCID_DOC_PERSONA, c, o, st, &e);
	omcid_doc_members(rb, OMCID_DOC_OWNER, c, o, st, &e);
	sb_putc(sb, '}');
}

static void t_cfg_render(void)
{
	static struct omcid_cfg c;
	static struct omcid_opts o;
	static char buf[32768];
	static const struct kv noenv[] = { { NULL, NULL } };
	static const struct kv u[] = { { "network.lct.device", "lct0" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=0x10" }, { NULL, NULL } };
	struct omcid_doc_state st = { .loaded = 1, .mes = 111 };
	char *argv[OMCID_CFG_ARGV_MAX + 1];
	strbuf sb;
	resolve(&c, 0, u, noenv, NULL);
	argv[0] = (char *)"omcid";
	for (int i = 0; i < c.argc; i++)
		argv[i + 1] = (char *)c.argv[i];
	expect(omcid_opts_parse(&o, c.argc + 1, argv, NULL) == 0 && o.iop_mask == 0x10 && o.lct_port == 1,
	       "render: the words parse (-i 0x10, -g1)");
	sb_init(&sb, buf, sizeof buf);
	render(&sb, &c, &o, &st);
	expect(!sb.overflow && buf[0] == '{' && buf[sb.len - 1] == '}', "render: one object");
	expect(strstr(buf, "\"template\":\"data_1g_8q_us1280_ds512.ini\"") != NULL, "render: mib.template (the rules' mib.file)");
	expect(strstr(buf, "\"iop_mask\":{\"value\":16,\"source\":\"uci\"") != NULL, "render: iop_mask value + source");
	expect(strstr(buf, "\"lct\":{\"port\":1,\"device\":\"lct0\",\"source\":\"uci\"}") != NULL, "render: lct");
	expect(strstr(buf, "\"config\":\"uci\"") != NULL && strstr(buf, "\"mes\":111") != NULL, "render: config + mes");
}
OMCID_UTEST(t_cfg_render);

/* omcid's option readers refuse what the option registry refuses (gpon_keys.c gk_check / gk_num)
 * — a refused value is named (the log line, omcid.json `rejected`) and the next source or the default is used, never an exit;
 * ONE number grammar for gpon.onu.omci_iop_mask / the U-Boot omci_iop_mask / pon_slot (decimal, or hex after 0x; a leading 0
 * is decimal); a blank at either end is dropped, never part of the value */ /*@ W1036 (R2 #2, R5 #3, R2 #8) */
static void msg_say(void *user, const char *line)
{
	sb_printf((strbuf *)user, "%s\n", line);
}

static void t_cfg_registry(void)
{
	static struct omcid_cfg c;
	static struct omcid_opts o;
	static char buf[32768], msg[2048];
	static const struct kv noenv[] = { { NULL, NULL } };
	static const char *const files0[] = { NULL };
	char *argv[OMCID_CFG_ARGV_MAX + 1];
	struct omcid_doc_state st = { .loaded = 1, .mes = 1 };
	strbuf sb;
	/* the OMCC version: a text omcid's -o would have exited on, and a number omcid does not know -> 160, named */
	static const char *const omcc_bad[] = { "abc", "160x", "999", "0xA0", "+160", "-1" };
	static struct kv uo[] = { { "gpon.onu.omcc_version", NULL }, { NULL, NULL } };
	for (u32 i = 0; i < ARRAY_LEN(omcc_bad); i++) {
		uo[0].v = omcc_bad[i];
		resolve(&c, 0, uo, noenv, files0);
		expect(strstr(words(&c), "-o 160 ") && c.omcc_bad && str_eq(c.omcc_raw, omcc_bad[i]) && c.omcc_src == OMCID_SRC_DEFAULT,
		       "registry: an omcc_version the registry refuses -> -o 160, named (W1036)");
		argv[0] = (char *)"omcid";
		for (int k = 0; k < c.argc; k++)
			argv[k + 1] = (char *)c.argv[k];
		expect(omcid_opts_parse(&o, c.argc + 1, argv, NULL) == 0 && o.omcc == 160,
		       "registry: the start goes on with 160 (stock2's -o exited on a non-number)");
	}
	uo[0].v = " 176 ";
	resolve(&c, 0, uo, noenv, files0);
	expect(strstr(words(&c), "-o 176 ") && !c.omcc_bad && c.omcc_src == OMCID_SRC_UCI, "registry: ' 176 ' is 176 (blanks dropped)");
	/*@ the IOP mask: one grammar; the word is the number in decimal. W1189: the U-Boot variable omci_iop_mask is no longer
	 * read (rows 10-12: whatever it holds, the item alone decides). W1334 §5.6 (part O3): the mask is the custom profile's
	 * item iop_mask (gpon.onu.omci_iop_mask is read no more) — a list item holds no blank, so " 7 " and "7 8" of the option
	 * are "007" and "7.8" here */
	static const struct { const char *env, *uci, *want; bool be, bu; u8 src; } iop[] = {
		{ NULL, "010", "-i 10 ", false, false, OMCID_SRC_UCI },         /* %i read it as 8 (octal) */
		{ NULL, "08", "-i 8 ", false, false, OMCID_SRC_UCI },           /* %i read it as 0 */
		{ NULL, "0x05", "-i 5 ", false, false, OMCID_SRC_UCI },         /* the validator refused the form the help shows */
		{ NULL, "0xffffffff", "-i 4294967295 ", false, false, OMCID_SRC_UCI },
		{ NULL, "007", "-i 7 ", false, false, OMCID_SRC_UCI },
		{ NULL, "0x100000000", "-i 0 ", false, true, OMCID_SRC_DEFAULT },
		{ NULL, "4294967296", "-i 0 ", false, true, OMCID_SRC_DEFAULT },
		{ NULL, "-1", "-i 0 ", false, true, OMCID_SRC_DEFAULT },
		{ NULL, "0x", "-i 0 ", false, true, OMCID_SRC_DEFAULT },
		{ NULL, "7.8", "-i 0 ", false, true, OMCID_SRC_DEFAULT },
		{ "zz", "5", "-i 5 ", false, false, OMCID_SRC_UCI },
		{ "010", "5", "-i 5 ", false, false, OMCID_SRC_UCI },
		{ "16", "yy", "-i 0 ", false, true, OMCID_SRC_DEFAULT },
	};
	for (u32 i = 0; i < ARRAY_LEN(iop); i++) {
		static struct kv u[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", NULL },
					 { NULL, NULL } }, e[] = { { "omci_iop_mask", NULL }, { NULL, NULL } };
		static char item[48];
		snprintf(item, sizeof item, "iop_mask=%s", iop[i].uci);
		u[2].v = item;
		e[0].v = iop[i].env;
		resolve(&c, 0, u, iop[i].env ? e : noenv, files0);
		expect(strstr(words(&c), iop[i].want) && !iop[i].be &&
		       (c.prof.rows[OMNG_PROW_POLICY].state[0] == OMCID_CS_REFUSED) == iop[i].bu && c.iop_src == iop[i].src,
		       "registry: the IOP mask's one grammar (W1036; the custom profile's item iop_mask)");
		if (i == 12) {
			sb_init(&sb, msg, sizeof msg);
			omcid_cfg_log(&c, msg_say, &sb);
			expect(!strstr(msg, "U-Boot") && strstr(msg, "gpon.u_t.policy: item 0 is refused: ") && !strstr(msg, "iop_mask=yy"),
			       "registry: one line names the refused item by its list and place, never quoting it (W1419 P1)");
			argv[0] = (char *)"omcid";
			for (int k = 0; k < c.argc; k++)
				argv[k + 1] = (char *)c.argv[k];
			(void)omcid_opts_parse(&o, c.argc + 1, argv, NULL);
			sb_init(&sb, buf, sizeof buf);
			render(&sb, &c, &o, &st);
			expect(strstr(buf, "\"iop_mask\":{\"value\":0,\"source\":\"default\"}") != NULL,
			       "registry: the document's iop_mask is the mask used and its source (the refused item is owner.json's)");
		}
	}
	/* the PON slot reads with the same grammar (GKF_NUM 0..255) */
	{
		static struct kv u[] = { { "gpon.onu.pon_slot", NULL }, { NULL, NULL } };
		static const struct { const char *v; int slot; } ps[] = { { "0x0e", 14 }, { "010", 10 }, { " 3 ", 3 }, { "0x100", -1 },
									   { "256", -1 }, { "x", -1 }, { "+3", -1 } };
		for (u32 i = 0; i < ARRAY_LEN(ps); i++) {
			u[0].v = ps[i].v;
			resolve(&c, 0, u, noenv, files0);
			expect(c.xf.slot == ps[i].slot && c.slot_bad == (ps[i].slot < 0), "registry: pon_slot's grammar = gk_num's");
		}
	}
	uo[0].v = "abc";
	resolve(&c, 0, uo, noenv, files0);
	sb_init(&sb, msg, sizeof msg);
	omcid_cfg_log(&c, msg_say, &sb);
	expect(strstr(msg, "gpon.onu.omcc_version is not an OMCC version") && !strstr(msg, "abc") && strstr(msg, "as if empty") &&
	       strstr(msg, "130 (0x82)"), "registry: the OMCC line names the option (never the refused text: W1419 P1), that it is "
	       "ignored, and what the stock firmware sent (TASKS #707)");
	argv[0] = (char *)"omcid";
	for (int k = 0; k < c.argc; k++)
		argv[k + 1] = (char *)c.argv[k];
	(void)omcid_opts_parse(&o, c.argc + 1, argv, NULL);
	sb_init(&sb, buf, sizeof buf);
	render(&sb, &c, &o, &st);
	expect(strstr(buf, "\"omcc_version\":{\"value\":160,\"source\":\"default\",\"rejected\":\"it is not an OMCC version: ") != NULL &&
	       !strstr(buf, "abc") &&
	       omcid_test_cell_in_force(buf, "omcc", "\"value\":\"160\",\"hex\":\"a0\",\"from\":\"module\"") &&
	       strstr(buf, "\"uci\":\"gpon.onu.omcc_version\",\"n\":null,\"class\":\"diagnostic\",\"value\":null,"
			   "\"field\":\"omcc\",\"state\":\"refused\"") != NULL,
	       "registry: omcc_version.rejected in the document — THE validator's words, the text quoted nowhere (W1334 part O5c); "
	       "the row omcc in force = the one omcid runs (no persona, no stack: TASKS #707), the refused text a refused change of owner.json, "
	       "named, not quoted (W1419 P1)");
	/* no document quotes a text THE validator refuses — omcid.json's identity texts are null where
	 * refused, as read where taken; a refused log level is named in the validator's words */ /*@ W1334 part O5c (W1422 L5) */
	{
		static const struct kv ur[] = { { "gpon.onu.vendor_id", "\\x41BCDE" }, { "gpon.onu.equipment_id", "X\\0Y" },
						{ "gpon.onu.ont_version", "CC4.A" }, { "gpon.onu.omci_log_level", "abc" }, { NULL, NULL } };
		resolve(&c, 0, ur, noenv, files0);
		argv[0] = (char *)"omcid";
		for (int k = 0; k < c.argc; k++)
			argv[k + 1] = (char *)c.argv[k];
		(void)omcid_opts_parse(&o, c.argc + 1, argv, NULL);
		sb_init(&sb, buf, sizeof buf);
		render(&sb, &c, &o, &st);
		expect(c.id.vendor_src == OMCID_ID_REFUSED && c.dbg_bad &&
		       strstr(buf, "\"identity\":{\"vendor_id\":null,\"ont_version\":\"CC4.A\",\"equipment_id\":null,") != NULL &&
		       strstr(buf, "\"level_rejected\":\"it is not a number from 0 to 4\"") != NULL && !strstr(buf, "BCDE") &&
		       !strstr(buf, "X\\\\0Y") && !strstr(buf, "abc"),
		       "ident: omcid.json quotes a unit's identity text only where THE validator takes it (the refused vendor id and "
		       "equipment id null, the ONT version as read); the refused log level named by the validator's words (W1334 part O5c)");
	}
	/* a template name THE validator refuses — a path — is no value: named, not loaded */ /*@ W1334 part O5c (W1422 L12) */
	{
		static const struct kv up[] = { { "gpon.onu.mib_file", "../mibs/x.ini" }, { NULL, NULL } };
		resolve(&c, 0, up, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(c.mib_bad && c.tmpl_src == OMCID_SRC_AUTO && strstr(words(&c), "-p /etc/mibs/data_1g_8q_us1280_ds512.ini ") &&
		       strstr(msg, "gpon.onu.mib_file is not the name of a file of /etc/mibs: not applied") && !strstr(msg, "x.ini"),
		       "registry: a template name that is a path is refused — named in the log (never quoted), the automatic template "
		       "loaded (W1334 part O5c: one grammar, the validator's)");
	}
}
OMCID_UTEST(t_cfg_registry);

/* every option of the owner's that omcid refuses is said ONCE in the start's log — named by its option, in the
 * validator's words (owner.json changes[].why), never with the stored text — with or without a custom profile; an option with
 * a line of its own (the template, the PON slot, the IP hosts, the OMCC version) keeps that one line; a taken one says nothing.
 * Every refused text below carries the marker ZQX, which no line may hold */ /*@ W1334 part RL1 */
static u32 occurs(const char *s, const char *what)
{
	u32 n = 0;
	for (const char *p = s; (p = strstr(p, what)); p += strlen(what))
		n++;
	return n;
}

static bool said_refused(const char *msg, const char *uci)
{
	char want[320], why[200];
	gk_refused_words(uci, why, sizeof why);
	snprintf(want, sizeof want, "[omcid] %s is refused: %s\n", uci, why);
	return occurs(msg, want) == 1 && occurs(msg, uci) == 1;
}

static void t_cfg_refused_option(void)
{
	static struct omcid_cfg c;
	static char msg[4096];
	static const struct kv noenv[] = { { NULL, NULL } };
	static const char *const files0[] = { NULL };
	strbuf sb;
	{
		static const struct kv u[] = { { "gpon.onu.ont_version", "ZQX\\D9" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(!c.prof.profile && said_refused(msg, "gpon.onu.ont_version"),
		       "refused option: a refused ONT version without a custom profile — one line, the option and the validator's words");
		expect(!strstr(msg, "ZQX"), "refused option: the refused text is in no line");
	}
	{
		static const struct kv u[] = { { "gpon.onu.vendor_id", "ZQXV\\D" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					       { "gpon.u_t.policy", "iop_mask=ZQX" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(c.prof.profile && said_refused(msg, "gpon.onu.vendor_id") &&
		       occurs(msg, "[omcid] gpon.u_t.policy: item 0 is refused: ") == 1 && !strstr(msg, "ZQX"),
		       "refused option: with a custom profile — the option's line once, the refused item's line as before, no text");
	}
	{
		static const struct kv u[] = { { "gpon.onu.vendor_id", "ABCD" }, { "gpon.onu.ont_version", "168D.A" },
					       { "gpon.onu.equipment_id", "HG8240H5" }, { "gpon.onu.omcid_version", "V1R1" },
					       { "gpon.onu.uni_type", "veip" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(!strstr(msg, "is refused"), "refused option: options the validator takes say nothing");
	}
	{
		static const struct kv u[] = { { "gpon.onu.mib_file", "../ZQX.ini" }, { "gpon.onu.pon_slot", "ZQX" },
					       { "gpon.onu.ip_hosts", "+3ZQX" }, { "gpon.onu.omcc_version", "ZQX" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(c.mib_bad && c.slot_bad && c.ip_hosts_bad && c.omcc_bad && occurs(msg, "gpon.onu.mib_file") == 1 &&
		       occurs(msg, "gpon.onu.pon_slot") == 1 && occurs(msg, "gpon.onu.ip_hosts") == 1 &&
		       occurs(msg, "gpon.onu.omcc_version") == 1 && !strstr(msg, "is refused") && !strstr(msg, "ZQX"),
		       "refused option: an option with a line of its own is said once, on that line");
	}
	{
		static const struct kv u[] = { { "gpon.onu.uni_type", "ZQXU" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(said_refused(msg, "gpon.onu.uni_type") && !strstr(msg, "ZQX"),
		       "refused option: a refused port type — one line, the validator's words");
	}
	{
		static const struct kv u[] = { { "gpon.onu.omcid_version2", "ZQX\\x0" }, { NULL, NULL } };
		resolve(&c, 0, u, noenv, files0);
		sb_init(&sb, msg, sizeof msg);
		omcid_cfg_log(&c, msg_say, &sb);
		expect(said_refused(msg, "gpon.onu.omcid_version2") && !strstr(msg, "ZQX"),
		       "refused option: a refused image 1 software version — one line, the validator's words");
	}
}
OMCID_UTEST(t_cfg_refused_option);

/*@ TASKS #666 — OMCID-FIX(mib build fallback): the configuration a start falls back to when the MIB cannot be built from the
 * one it resolved — the shipped defaults (every gpon option and U-Boot override ignored), the LCT port and the log settings
 * kept — and the document's mib_fallback (null, or what failed and what runs) */
static void t_cfg_fallback(void)
{
	static struct omcid_cfg c, d;
	static struct omcid_opts o;
	static char buf[32768];
	static const struct kv none[] = { { NULL, NULL } };
	/*@ (W1189: the boot loader's variables omcid still reads are the serial's — its maker code selects the stack; a made-up
	 * serial of Huawei's code) */
	static const struct kv env[] = { { "nSerial", "HWTC0000B002" }, { NULL, NULL } };
	static const struct kv u[] = { { "gpon.onu.mib_file", "voice_1g_4q.ini" }, { "gpon.onu.omcc_version", "128" },
				       { "gpon.onu.uni_type", "veip" },
				       { "gpon.onu.pon_slot", "3" }, { "gpon.onu.vendor_id", "ABCD" }, { "gpon.onu.ip_hosts", "3" },
				       { "network.lct.device", "lct0" }, { "gpon.onu.omci_log_level", "1" },
				       { "gpon.onu.omci_log_to_console", "1" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=7" }, { NULL, NULL } };
	static const char *const files[] = { "/etc/mibs/data_2g_8q.ini", NULL };
	struct omcid_doc_state st = { .loaded = 1, .mes = 90 };
	static struct tio t;
	struct omcid_cfg_io io = { &t, t_uci, t_env, t_file, t_netifd, 0 };
	strbuf sb;
	t.uci = u;
	t.env = env;
	t.files = files;
	t.netifd = NULL;
	omcid_cfg_resolve_fallback(&c, 0, &io);
	resolve(&d, 0, none, none, files);
	expect(str_eq(words(&c), "-d 1 -p /etc/mibs/data_1g_8q_us1280_ds512.ini -o 160 -i 0 -g1 -l /dev/console"),
	       "mib build fallback: the shipped defaults (auto PPTP template, -o 160, -i 0) with the LCT port and the log kept");
	expect(c.from_uci && c.tmpl_src == OMCID_SRC_AUTO && !c.xf.active && !c.xf.ident && c.xf.slot == -1 && !c.xf.ip_hosts &&
	       c.id.vendor_src == OMCID_ID_CONFIG && !c.prof.base && !c.prof.nanswer && c.lct_src == OMCID_SRC_UCI,
	       "mib build fallback: no transform, no base, no owner's row, while preserving user identity labels");
	expect(!c.prof.family && c.prof.family_by == OMCID_FAM_NONE && !c.serial_prefix[0] && c.id.omcc < 0 &&
	       c.prof.unsupported == OMCID_UNSUP_DEFAULT,
	       "mib build fallback: no boot loader variable is read — the serial's maker code selects no stack (the default "
	       "answers, no OMCC version of a stack's presented)");
	expect(str_eq(words(&d), "-d 3 -p /etc/mibs/data_1g_8q_us1280_ds512.ini -o 160 -i 0 -l /tmp/log/omcid_debug") &&
	       str_eq(d.tmpl, c.tmpl), "mib build fallback: the same MIB inputs as an empty configuration");
	{
		/* the fallback keeps the LCT device by THE rule — the legacy ifname, and netifd's own answer */ /*@ W1035 */
		static const struct kv li[] = { { "network.lct", "interface" }, { "network.lct.ifname", "lct0" }, { NULL, NULL } };
		t.uci = li;
		omcid_cfg_resolve_fallback(&d, 0, &io);
		expect(strstr(words(&d), " -g1 ") != NULL, "cfg lct: the fallback keeps an ifname-only LCT (-g1)");
		t.netifd = "lct2";
		omcid_cfg_resolve_fallback(&d, 0, &io);
		expect(strstr(words(&d), " -g3 ") != NULL, "cfg lct: the fallback asks netifd as the start does (-g3)");
		t.netifd = NULL;
		t.uci = u;
	}
	resolve(&c, 0, u, env, files);
	expect(c.prof.family && str_eq(c.prof.family->name, "huawei") && c.prof.family_by == OMCID_FAM_SERIAL,
	       "mib build fallback: (the control) the same variables through the start's own resolve select the Huawei stack");
	sb_init(&sb, buf, sizeof buf);
	memset(&o, 0, sizeof o);
	render(&sb, &c, &o, &st);
	expect(!sb.overflow && strstr(buf, "\"mib_fallback\":null") != NULL, "mib build fallback: none in force -> null");
	st.fb_have = true;
	st.fb_when = "reload";
	st.fb_running = "previous";
	st.fb_mono_s = 77;
	st.fb_rc = -7;
	st.fb_line = 15;
	strlcpy(st.fb_error, "Managed Entity 256@0 creation error -7", sizeof st.fb_error);
	strlcpy(st.fb_template, "data_1g_8q.ini", sizeof st.fb_template);
	st.fb_omcc = 128;
	sb_init(&sb, buf, sizeof buf);
	render(&sb, &c, &o, &st);
	expect(!sb.overflow && strstr(buf, "\"mib_fallback\":{\"when\":\"reload\",\"running\":\"previous\",\"mono_s\":77,\"rc\":-7,"
				      "\"line\":15,\"error\":\"Managed Entity 256@0 creation error -7\",\"template\":"
				      "\"data_1g_8q.ini\",\"omcc\":128}") != NULL,
	       "mib build fallback: the document says what failed (rc, line, message, template, OMCC) and what runs");
	st.fb_line = 0;
	st.fb_error[0] = 0;
	sb_init(&sb, buf, sizeof buf);
	render(&sb, &c, &o, &st);
	expect(strstr(buf, "\"line\":null,\"error\":null") != NULL, "mib build fallback: no line, no message -> null");
}
OMCID_UTEST(t_cfg_fallback);

/* gpon.onu.ip_hosts — the reader (decimal 1..10; 1 / unset = none added; anything else ignored), the
 * loader (instances 1.. N-1 after the last line, the template's own kept, NO_IF, uploaded, zero image, ADD edits, a
 * template without instance 0 gets none, a MIB reset rebuilds them) and the status document */ /*@ W866 (TASKS #633 MT1) */
static void t_cfg_ip_hosts(void)
{
	static struct omcid_cfg c;
	static struct mib m;
	static struct omci_ctx ctx;
	static struct cap cap;
	static const struct kv noenv[] = { { NULL, NULL } };
	static const struct { const char *v; u8 want; bool bad; } rd[] = {
		{ "3", 3, false }, { "10", 10, false }, { "2", 2, false }, { " 4 ", 4, false }, { "1", 0, false }, { "", 0, false },
		{ "0", 0, true }, { "11", 0, true }, { "abc", 0, true }, { "3x", 0, true }, { "-2", 0, true }, { "0x3", 0, true },
		/* one judge — THE validator refuses "+3" (until then omcid ran 3 while owner.json said refused) */ /*@ W1334 part O5c */
		{ "+3", 0, true } };
	expect(gk_row("gpon.onu.ip_hosts") && gk_row("gpon.onu.ip_hosts")->hi == OMCID_IP_HOSTS_MAX,
	       "ip_hosts: the option's range (gpon_keys.h) is the transform's array bound OMCID_IP_HOSTS_MAX");
	struct kv u[2] = { { "gpon.onu.ip_hosts", NULL }, { NULL, NULL } };
	struct omcid_mib_xform *xfp = &g_xf;
	static char buf[32768];
	struct omcid_opts o;
	struct omcid_doc_state st = { .loaded = 1, .mes = 3 };
	strbuf sb;
	u32 adds = 0, ok = 0;
	for (u32 i = 0; i < ARRAY_LEN(rd); i++) {
		u[0].v = rd[i].v;
		resolve(&c, 0, u, noenv, NULL);
		if (c.xf.ip_hosts == rd[i].want && c.ip_hosts_bad == rd[i].bad && c.xf.active == (rd[i].want != 0))
			ok++;
		else
			SAY("  ip_hosts '%s': %u bad %d active %d\n", rd[i].v, c.xf.ip_hosts, c.ip_hosts_bad, c.xf.active);
	}
	expect(ok == ARRAY_LEN(rd), "ip_hosts: the reader (2..10 add, 1 / empty none, anything else ignored)");
	resolve(&c, 0, noenv, noenv, NULL);
	expect(!c.xf.ip_hosts && !c.ip_hosts_bad && !c.xf.active, "ip_hosts: unset = no transform at all (today's MIB)");

	/* the loader */
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	memset(xfp, 0, sizeof *xfp);
	xfp->active = true;
	xfp->slot = -1;
	xfp->ip_hosts = 4;
	g_xtext = "134 0\n134 2\n133 0 0 7200 0 600 0 0 0 0 0 0\n";
	ctx.run.tmpl_load = xf_load;
	expect(mib_init_ex(&ctx, &m) == 0 && g_xres.err == 0 && g_xres.created == 5,
	       "ip_hosts 4: the template's 3 MEs + 2 added (instance 2 is the template's)");
	for (u16 k = 0; k < 4; k++) {
		const struct me *me = mib_me_find(&m, 134, k);
		bool added = k == 1 || k == 3;
		if (me && !!(me->flags & OMCI_ME_F_NO_IF) == added && !(me->flags & OMCI_ME_F_NO_UPLOAD))
			adds++;
	}
	expect(adds == 4 && !mib_me_find(&m, 134, 4), "ip_hosts 4: 134/0-3, the added 1 and 3 NO_IF, every one uploaded, no 134/4");
	expect(xfp->nedit == 2 && xfp->edit[0].kind == OMCID_XF_EDIT_ADD && xfp->edit[0].to == 1 &&
	       xfp->edit[1].kind == OMCID_XF_EDIT_ADD && xfp->edit[1].to == 3 && !xfp->ip_hosts_no_base,
	       "ip_hosts 4: two ADD edits (1, 3)");
	expect(mib_reset_ex(&ctx, &m, true) == 0 && xfp->builds == 2 && xfp->nedit == 2 && mib_me_find(&m, 134, 3) &&
	       (mib_me_find(&m, 134, 3)->flags & OMCI_ME_F_NO_IF), "ip_hosts: a MIB reset rebuilds them");
	/* the maximum */
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	ctx.run.tmpl_load = xf_load;   /* (cap_ctx clears the context) */
	xfp->ip_hosts = OMCID_IP_HOSTS_MAX;
	g_xtext = "134 0\n";
	expect(mib_init_ex(&ctx, &m) == 0 && g_xres.created == OMCID_IP_HOSTS_MAX && mib_me_find(&m, 134, 9) &&
	       !mib_me_find(&m, 134, 10) && xfp->nedit == 9, "ip_hosts 10: instances 0-9");
	/* no instance 0 in the template: none */
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	ctx.run.tmpl_load = xf_load;
	xfp->ip_hosts = 3;
	g_xtext = "133 0 0 7200 0 600 0 0 0 0 0 0\n";
	expect(mib_init_ex(&ctx, &m) == 0 && g_xres.created == 1 && !mib_me_find(&m, 134, 1) && xfp->ip_hosts_no_base &&
	       xfp->nedit == 0, "ip_hosts: a template with no IP host gets none (said: ip_hosts_no_base)");
	/* r684 part IH1: the count is of IP hosts SHOWN, from THE IP host (omcid_me_uni.c) — under a MIB that shows IP
	 * host 1 alone (the PTIN-family models) ip_hosts 3 adds 0 and 2 (three shown, 1 still the module's); a module IP host the
	 * upload leaves out (a hidden line, the only one) gets none */ /*@ TASKS #825 */
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	ctx.run.tmpl_load = xf_load;
	xfp->ip_hosts = 3;
	g_xtext = "134 1\n";
	expect(mib_init_ex(&ctx, &m) == 0 && g_xres.created == 3 && mib_me_find(&m, 134, 0) && mib_me_find(&m, 134, 2) &&
	       !mib_me_find(&m, 134, 3) && (mib_me_find(&m, 134, 0)->flags & OMCI_ME_F_NO_IF) &&
	       !(mib_me_find(&m, 134, 1)->flags & OMCI_ME_F_NO_IF) && xfp->nedit == 2 && xfp->edit[0].to == 0 &&
	       xfp->edit[1].to == 2 && omcid_iphost_me(&m) == mib_me_find(&m, 134, 1),
	       "ip_hosts 3 under a template showing IP host 1: 0 and 2 added (NO_IF), three shown, 1 bound");
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	ctx.run.tmpl_load = xf_load;
	g_xtext = "? 134 0\n";
	expect(mib_init_ex(&ctx, &m) == 0 && g_xres.created == 1 && !mib_me_find(&m, 134, 1) && xfp->ip_hosts_no_base &&
	       xfp->nedit == 0, "ip_hosts: the module's IP host hidden from the upload -> none added (said: ip_hosts_no_base)");
	/* the end of the build settles THE IP host over the whole MIB: an instance its init claimed that the rest of the build hid
	 * from the upload (here the loader's hook hides it after the lines) gives way to the shown one */
	memset(&m, 0, sizeof m);
	cap_ctx(&ctx, &m, &cap);
	omcid_omcc_set(&ctx, 160);
	ctx.run.tmpl_load = xf_load_hide0;
	xfp->ip_hosts = 0;
	g_xtext = "134 0\n134 1\n";
	expect(mib_init_ex(&ctx, &m) == 0 && omcid_iphost_me(&m) == mib_me_find(&m, 134, 1),
	       "iphost settle: 134/0 claimed at its init, hidden later in the build -> the build's end binds the shown 134/1");

	/* the document: the count, the ignored flag, the added list, the transform name */
	u[0].v = "3";
	resolve(&c, 0, u, noenv, NULL);
	c.xf.nedit = 2;
	c.xf.edit[0] = (struct omcid_xf_edit){ .kind = OMCID_XF_EDIT_ADD, .cls = 134, .from = 1, .to = 1 };
	c.xf.edit[1] = (struct omcid_xf_edit){ .kind = OMCID_XF_EDIT_ADD, .cls = 134, .from = 2, .to = 2 };
	memset(&o, 0, sizeof o);
	sb_init(&sb, buf, sizeof buf);
	render(&sb, &c, &o, &st);
	expect(!sb.overflow && strstr(buf, "\"transforms\":[\"ip_hosts\"]") &&
	       omcid_test_cell_in_force(buf, "shape.pon_slot", "\"value\":null") &&
	       omcid_test_cell_in_force(buf, "shape.ip_hosts", "\"value\":\"3\"") &&
	       strstr(buf, "\"added\":[{\"class\":134,\"instance\":1},{\"class\":134,\"instance\":2}]"),
	       "ip_hosts: the document (transforms, persona.cells[] row shape.ip_hosts, mib.edits.added)");
	/* r684 part IH2: the decision line names the instances added by their numbers ("instances added: 0" read as instance 0) */
	{
		static char ml[2048];
		strbuf ms;
		static const char *const want[] = {
			"[omcid] Patching MIB: ip_hosts=3 (IP host config data added as instances 1 and 2)\n",
			"[omcid] Patching MIB: ip_hosts=3 (IP host config data added as instance 1)\n",
			"[omcid] ip_hosts=3: no IP host config data instance added\n",
		};
		for (u32 k = 0; k < 3; k++) {
			c.xf.nedit = 2 - k;
			sb_init(&ms, ml, sizeof ml);
			omcid_cfg_log(&c, msg_say, &ms);
			expect(!ms.overflow && strstr(ml, want[k]) && !strstr(ml, "instances added"),
			       k == 0 ? "ip_hosts: the decision line names the two instances added" :
			       k == 1 ? "ip_hosts: the decision line names the one instance added" :
				        "ip_hosts: the decision line says none was added");
		}
		c.xf.edit[2] = (struct omcid_xf_edit){ .kind = OMCID_XF_EDIT_ADD, .cls = 134, .from = 4, .to = 4 };
		c.xf.edit[0].to = 0;
		c.xf.nedit = 3;
		sb_init(&ms, ml, sizeof ml);
		omcid_cfg_log(&c, msg_say, &ms);
		expect(strstr(ml, "(IP host config data added as instances 0, 2 and 4)\n") != NULL,
		       "ip_hosts: the decision line names three instances added");
		c.xf.nedit = 2;
		c.xf.edit[0].to = 1;
	}
	u[0].v = "12";
	resolve(&c, 0, u, noenv, NULL);
	sb_init(&sb, buf, sizeof buf);
	render(&sb, &c, &o, &st);
	expect(!sb.overflow && strstr(buf, "\"transforms\":[]") && omcid_test_cell_in_force(buf, "shape.pon_slot", "\"value\":null") &&
	       omcid_test_cell_in_force(buf, "shape.ip_hosts", "\"value\":\"1\"") &&
	       strstr(buf, "\"value\":null,\"field\":\"shape.ip_hosts\",\"state\":\"refused\"") &&
	       strstr(buf, "\"added\":[]"), "ip_hosts: an ignored value in the document (a refused change, the template's one host)");
}
OMCID_UTEST(t_cfg_ip_hosts);

/* gpon.onu.power_saving as omcid reads it: `olt` alone follows the OLT; absent, empty, `never` and every text THE validator
 * refuses run never (the default), a refused one marked */ /*@ TASKS #884 */
static void t_cfg_power_saving(void)
{
	static struct omcid_cfg c;
	static const struct kv noenv[] = { { NULL, NULL } };
	static const struct { const char *v; bool olt, bad; } rd[] = {
		{ NULL, false, false }, { "", false, false }, { "never", false, false }, { "olt", true, false }, { " olt ", true, false },
		{ "OLT", false, true }, { "Never", false, true }, { "always", false, true }, { "1", false, true },
		{ "olt                    x", false, true } };
	struct kv u[2] = { { "gpon.onu.power_saving", NULL }, { NULL, NULL } };
	u32 ok = 0;
	for (u32 i = 0; i < ARRAY_LEN(rd); i++) {
		u[0].v = rd[i].v;
		resolve(&c, 0, rd[i].v ? u : noenv, noenv, NULL);
		if (c.ps_olt == rd[i].olt && c.ps_bad == rd[i].bad)
			ok++;
		else
			SAY("  power_saving '%s': olt %d bad %d\n", rd[i].v ? rd[i].v : "(absent)", c.ps_olt, c.ps_bad);
	}
	expect(ok == ARRAY_LEN(rd), "power saving: the reader (olt follows the OLT; absent, empty, never and a refused text stay awake)");
}
OMCID_UTEST(t_cfg_power_saving);
