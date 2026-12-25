/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_startup.c — the daemon's command line and its startup / MIB-reset driver ioctls (PURE tier: every ioctl goes
 * through omci_api_issue_fd, so the unit test sees the exact stream). TASKS #375 framework layer.
 *
 * STOCK2 ORDER (DATA: main 0x403450 -> omci_init 0x408370; confirmed against the harness's qemu run of stock2,
 * WHARNESS1 final_pptp.json startup_ioctls — the first seven entries are exactly omci_api_init's, then mib_create's):
 *   main        signal(INT/TERM), cfg memset, lct = 0xFF, getopt (0x403930), signal(SEGV/PIPE), omci_init(cfg)
 *   omci_init   ctx: OMCC version/mask (0x408318), msg pool, alarm/mib/tbl copy, msg fifo, timeouts,
 *               omci_api_init 0x432538: open onu0, optic0, onu0, optic0 (blocking ×2, then the two event fds);
 *                 sw-image init (0x441ad8: fw_printenv popen — DEFERRED, no ioctl);
 *                 FIO_GPE_CAPABILITY_GET (28 B)  -> "Can't retrieve driver's capabilities" on error
 *                 FIO_ONU_PORTMAP_GET (12 B)     -> "LAN portmap get failed" / "Can't retrieve ONU LAN mapping"
 *                 FIO_GTC_CFG_GET (58 B)         -> emerg stop = word @0x2c != 0
 *                 timer init; event start 0x43433c (below); mapper reset; ubus init/start (DEFERRED: ubus)
 *               omci_api OMCC store (0x4334a4), mib_create (0x40c83c: classes + mib_reset(force) -> mib_destroy's api
 *               tail: FWD_TABLES_CLEANUP, SCE_CONSTANTS_GET for the UXC check — harness entries 8, 9), omci_api_start
 *               0x432bd0 (below), core/action threads, pm_init (the PM group's tick), processing enable, mcc_init
 *               0x42bcac = the multicast group's omci_mcc_init (omcid_mcc.h; its exception queue 23/176 + SCE
 *               vlan_unaware_l3_mc are the startup stream's rows 606-608), which the daemon runs through
 *               omci_mcc_sys_open (the "exc" AF_PACKET socket, omcid_sys_mcc.c).
 *   event start 0x43433c: on the onu EVENT fd: FIO_ONU_EVENT_ENABLE_SET 0x00346018, FIO_GPE_OMCI_MT_ENABLE_SET
 *               0xffffffff (results ignored); on the optic event fd FIO_OPTIC_EVENT_SET 1 (an error fails init);
 *               FIO_ONU_TEST_MODE_SET "omci_download_enable=1" (32 B, result ignored) — ours issues it in the ME 7
 *               group's PRETEND mode and "=0" in its REFUSE mode (TASKS #622: omci_api_event_start).
 */
#include "omcid.h"
#include "omcid_equip.h"   /* the OMCC store (omcid_omcc_version_set) */
#include "omcid_vlan.h"    /* omci_api_sce_common_ip_handling = stock2 0x446ba0 */
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx) */
#include "omcid_uni.h"     /* omci_api_uni_portmap_init */
#include "omcid_swimage.h" /* the ME 7 group's mode: the startup's download test-mode row */ /*@ TASKS #622 */
#include "omcid_mcast.h"   /* the ANI exception meter (the multicast group owns its state: ME 309/65531 rate updates) */
#include "omcid_config.h"  /* OMCID_OPT_*: the keys given on the command line */ /*@ TASKS #619 */
#include "omcid_persona.h" /* a failed driver request marks the RESOURCE REFUSAL's cause */ /*@ W1079 */
#include "../common/omng_build.h" /* OMNG_BUILD_RECORD: -v's line */
#include "str/str.h"
#include <string.h>

/* ================================================================================================= options */
/*@ OMCID-FIX(version text): stock2's banner (pool 0x4493a8, "OMCI daemon v7.5.1 (compiled on Oct 18 2023 09:02:27)") and its
 * -v lines described the vendor's program; this daemon is omci-utils-ng's (a tester read the old -v as ours, 2026-10-23) */
static const char help_text[] = "omcid, the OMCI daemon of omci-utils-ng\n";

/* the build record the daemon hands in (omcid_opts_build_record): the omci-utils-ng package's first SOURCE line */
static const char *g_build_record;

void omcid_opts_build_record(const char *rec)
{
	g_build_record = rec;
}
static const char help_opts[] =
	"\nOptions:\n"
	"-l, --log                            Specify log file\n"
	"-o, --omcc                           Select OMCC version\n"
	"-p, --config-path                    Specify custom config path\n"
	"-c, --console                        Start console\n"
	"-t, --trace-ioctl                    Trace onu driver ioctls\n"
	"-d, --debug_level <number>           Default debug level for all modules\n"
	"                                     (0 - max level .. 4 - no output)\n"
	"-i, --iop-mask                       IOP option mask\n"
	"-g, --lct-port                       Specify UNI index to be used as local debug port (1..4)\n"
	"-m, --model                          Specify ONU layout model\n"
	"-h, --help                           Print help (this message) and exit\n"
	"-v, --version                        Print version information and exit\n";   /* DATA: pool 0x44940c (%u %u = 0, 4) */

/* sscanf conversions of stock2's option arms: "%u" (-o, -g), "%i" (-i), "%d" (-d), "%1024s" (-p, -l). A conversion
 * that matches nothing fails ("Invalid value for argument"). %u / %i / %d all take one sign and wrap like strtoul. */
static bool scan_num(const char *s, u32 base, u32 *out)
{
	u64 v = 0;
	bool neg = false, any = false;
	while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
		s++;
	if (*s == '+' || *s == '-')
		neg = *s++ == '-';
	if (base == 0) {
		if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
			base = 16;
			s += 2;
		} else if (s[0] == '0') {
			base = 8;
		} else {
			base = 10;
		}
	}
	for (;; s++) {
		u32 d;
		if (*s >= '0' && *s <= '9') d = (u32)(*s - '0');
		else if (*s >= 'a' && *s <= 'f') d = (u32)(*s - 'a' + 10);
		else if (*s >= 'A' && *s <= 'F') d = (u32)(*s - 'A' + 10);
		else break;
		if (d >= base)
			break;
		v = v * base + d;
		if (v > 0xffffffffull)
			v = 0xffffffffull;
		any = true;
	}
	if (!any)
		return false;
	*out = neg ? (u32)(0u - (u32)v) : (u32)v;
	return true;
}

static int bad(strbuf *out, const char *what, char opt)
{
	if (out)
		sb_printf(out, "[omcid] %s value for argument '-%c'\n", what, opt);
	return 1;
}

/* one option arm (stock2 jump table 0x403964). Returns 0 = go on, 1 = exit. */
static int opt_arm(struct omcid_opts *o, char c, const char *arg, strbuf *out)
{
	u32 v = 0;
	switch (c) {
	case 'h':
		if (out) {
			sb_puts(out, help_text);
			sb_puts(out, "Usage: omcid [options]\n");
			sb_puts(out, help_opts);
		}
		return 1;
	case 'v':
		/*@ stock2 0x4039b6 -> 0x406b10 printed its banner 0x44d29c and the compiled-in software / internal version 0x44d2d4
		 * ("OMCI daemon v7.5.1(compiled on Oct 18 2023 09:02:23)", "software_Version=6BA1896SPE2C05, internal_version
		 * =1620-00802-05-00-000D-01", CRLF): true of stock2's binary only. Ours prints which build of omci-utils-ng it is —
		 * OMCID-FIX(version text). The software version the OLT reads is ME 7's (`omci_pipe meg 7 0`), not printed here. */
		if (out) {
			if (g_build_record && *g_build_record)
				sb_printf(out, "omcid, the OMCI daemon of %s\n", g_build_record);
			else
				sb_puts(out, "omcid, the OMCI daemon of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n");
		}
		return 1;
	case 'c':
		o->console = true;
		return 0;
	case 't':   /* DATA: slot 17 = the default arm — accepted, no effect */
	case 'm':   /* DATA: slot 10 = the default arm — its argument is consumed, nothing stored */
		if (c == 't')
			o->trace = true;
		return 0;
	case 'd':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		/* one range (omcid_config.h OMCID_LOG_LEVEL_MAX). stock2 stored any number and its setter ignored 5 and up,
		 * so the level in force was the modules' start table while -d said otherwise; here such a -d is IGNORED and said
		 * (the status then reads null = no level given, which is what is in force) */ /*@ W855 */
		if (v > OMCID_LOG_LEVEL_MAX) {
			if (out) sb_printf(out, "omcid: -d %u is not a level 0-%d: ignored\n", v, OMCID_LOG_LEVEL_MAX);
			o->given |= OMCID_OPT_D;
			return 0;
		}
		o->dbg_level = (int)v;
		o->given |= OMCID_OPT_D;
		return 0;
	case 'l':
		if (!arg) return bad(out, "Missing", c);
		if (!*arg) return bad(out, "Invalid", c);
		o->log_path = arg;   /* opened by the daemon (omcid_main.c log_target_open: never an exit); stock2 fopen(.., "w") here, "Can't open log file" -> exit */
		o->given |= OMCID_OPT_L;
		return 0;
	case 'o':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use OMCC version 0x%02x\n", v);
		/* ours: a value stock2's mapping does not know is reported to the OLT as 0x82 (its default arm, kept) — said once,
		 * where the choice is printed, instead of silently (LuCI and the assistant accept only the known ones) */
		if (out && !omcid_omcc_known(v))
			sb_printf(out, "[omcid] OMCC version %u is not one omcid knows (128-134, 150, 160-164, 176-180): "
				     "the OLT is told 0x82\n", v);
		o->omcc = v;
		o->given |= OMCID_OPT_O;
		return 0;
	case 'p':
		if (!arg) return bad(out, "Missing", c);
		if (!*arg) return bad(out, "Invalid", c);
		o->mib_path = arg;
		o->given |= OMCID_OPT_P;
		return 0;
	case 'i':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 0, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use IOP option mask 0x%08X\n", v);
		o->iop_mask = v;
		o->given |= OMCID_OPT_I;
		return 0;
	case 'g':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use LAN %d as LCT debug port\n", (int)(v - 1));
		o->lct_port = (u8)v;   /*@ DATA: sb @0x403b26 — no range check in stock2 */
		o->given |= OMCID_OPT_G;
		return 0;
	default:
		return 0;
	}
}

static bool opt_has_arg(char c) { return c == 'o' || c == 'p' || c == 'l' || c == 'd' || c == 'i' || c == 'g' || c == 'm'; }

/*@ the short options (stock2 optstring "hvo:p:ctl:d:i:g:m:", pool 0x449cc0) with POSIX getopt rules, plus the long
 * forms. OMCID-FIX(long options): stock2's struct option table (0x4a2660) stores each `val` as 'x' << 24 and has no
 * terminator — a long option is consumed and IGNORED (getopt returns 0x6f000000 for --omcc, outside the jump table) and
 * an unknown --name reads past the table into the CLI command array. We map --omcc/--config-path/--console/
 * --trace-ioctl/--log/--debug_level/--iop-mask/--lct-port/--model/--help/--version to their short arms. Our init
 * scripts pass short options only (omcid.sh: -d -p -o -i [-g] -l), so the shipped path is unchanged. */
int omcid_opts_parse(struct omcid_opts *o, int argc, char *const argv[], strbuf *out)
{
	static const struct { const char *name; char c; } longs[] = {
		{ "omcc", 'o' }, { "config-path", 'p' }, { "help", 'h' }, { "version", 'v' }, { "console", 'c' },
		{ "trace-ioctl", 't' }, { "log", 'l' }, { "debug_level", 'd' }, { "iop-mask", 'i' }, { "lct-port", 'g' },
		{ "model", 'm' },
	};
	memset(o, 0, sizeof *o);
	o->lct_port = 0xFF;     /*@ DATA: sb -1 -> cfg+28 @0x40348a */
	o->dbg_level = -1;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!a || a[0] != '-' || !a[1])
			continue;    /* a non-option: GNU getopt permutes it away; stock2 ignores it */
		if (a[1] == '-') {
			const char *nm = a + 2, *eq;
			char c = 0;
			u32 nl;
			if (!*nm)
				break;   /* "--": end of options */
			eq = strchr(nm, '=');
			nl = eq ? (u32)(eq - nm) : (u32)strlen(nm);
			for (u32 k = 0; k < ARRAY_LEN(longs); k++)
				if (strlen(longs[k].name) == nl && memcmp(longs[k].name, nm, nl) == 0)
					c = longs[k].c;
			if (!c) {
				if (out) sb_printf(out, "omcid: unrecognized option '%s'\n", a);
				continue;
			}
			if (opt_has_arg(c)) {
				const char *arg = eq ? eq + 1 : (i + 1 < argc ? argv[++i] : NULL);
				if (opt_arm(o, c, arg, out))
					return 1;
			} else if (opt_arm(o, c, NULL, out)) {
				return 1;
			}
			continue;
		}
		for (const char *p = a + 1; *p; p++) {
			char c = *p;
			if (!strchr("hvopctldigm", c)) {
				if (out) sb_printf(out, "omcid: invalid option -- '%c'\n", c);
				continue;   /* getopt's '?' falls in the default arm */
			}
			if (opt_has_arg(c)) {
				const char *arg = p[1] ? p + 1 : (i + 1 < argc ? argv[++i] : NULL);
				if (!arg) {
					if (out) sb_printf(out, "omcid: option requires an argument -- '%c'\n", c);
					break;   /* getopt returns '?' (ignored) */
				}
				if (opt_arm(o, c, arg, out))
					return 1;
				break;
			}
			if (opt_arm(o, c, NULL, out))
				return 1;
		}
	}
	return 0;
}

/* ================================================================================================= OMCC version */
/*@ DATA 0x408318 (ctx) = 0x4334a4 (api), the mapping in omcid_omcc_version_set (omcid_me_equip.c): 0xA0-0xA4 and
 * 0xB0-0xB4 -> 1 << ((v & 15) + 7); 0x80-0x86 -> 1 << (v & 15); 0x96 -> 1 << 6; anything else -> version 0x82, bit 4.
 * stock2 compares the u32 -o value (sltiu); every value > 255 falls in its default arm, so it is handed over as 0.
 * 0xA3/0xA4/0xB3/0xB4: stock2 gives bits 10/11, which no attribute mask has (0x3ff max) — every attribute "not
 * supported", the OLT cannot provision the ONU; ours gives them 0xA2's bit (OMCID-FIX(omcc a3 and later), omcid_me_equip.c).
 * 0x80/0x81: stock2's bits 1/2 lie outside 0x3fc, so no shipped template's ONU-G line (traffic management option 2) loads and
 * omcid never starts; ours gives them 0x86's bit 0x040 and still reports 0x80/0x81 (OMCID-FIX(omcc 80 and 81), omcid_me_equip.c). */
void omcid_omcc_set(struct omci_ctx *ctx, u32 omcc)
{
	omcid_omcc_version_set(omcc > 0xffu ? 0u : (u8)omcc);
	ctx->omcc_mask = omcid_omcc_bit();
}

void omcid_run_defaults(struct omci_ctx *ctx)
{
	ctx->run.lct_port = 0xFF;
}

/* ================================================================================================= ioctls */
int omci_api_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	static u32 none;   /* the per-device seams copy `size` bytes from data: never hand them NULL (FWD_TABLES_CLEANUP) */
	if (ctx && ctx->dev_issue_fd) {
		int rc = ctx->dev_issue_fd(ctx, fd, cmd, data, size);   /* the daemon: NULL reaches dev_ctl as stock2's does */
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);   /*@ W1079 (omci_api_issue's rule) */
		return rc;
	}
	if (!data)
		data = &none;
	if (fd == OMCID_FD_OPTIC || fd == OMCID_FD_OPTIC_EV)
		return omci_api_issue_optic(ctx, cmd, data, size);
	return omci_api_issue(ctx, cmd, data, size);
}

int omci_api_event_start(struct omci_ctx *ctx)
{
	u32 mask = OMCID_EVENT_MASK, mt = 0xffffffffu, one = 1;
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_EVENT_ENABLE, &mask, 4);
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_GPE_OMCI_MT_ENABLE_SET, &mt, 4);
	if (omci_api_issue_fd(ctx, OMCID_FD_OPTIC_EV, OMCID_IOC_OPTIC_EVENT_SET, &one, 4))
		return -1;
	/*@ stock2 issues FIO_ONU_TEST_MODE_SET "omci_download_enable=1" here (pool 0x43442c; 32 bytes, result ignored): mod_onu
	 * then keeps every AR = 0 Download Section itself and publishes each window in /proc/driver/onu/gpe_omci_dl_data (ours
	 * since 999zzzzy9 / 999zzzzgg, W425). TASKS #622 (D36): in PRETEND mode (the default) ours issues the same row —
	 * the ME 7 group reads the windows there (omcid_me_swimage.c). The driver keeps the flag across omcid restarts, so
	 * REFUSE mode issues it too, switched OFF: every section then reaches omcid, as #375's read-only ME 7 expects.
	 * OMCID-FIX(swdl refuse test mode off): REFUSE's row carries "=0" where stock2's carries "=1". */
	{
		char tm[32];
		bool on = omcid_swimage_mode() == OMCID_SWDL_PRETEND;
		int rc;
		memset(tm, 0, sizeof tm);
		strlcpy(tm, on ? "omci_download_enable=1" : "omci_download_enable=0", sizeof tm);
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_ONU_TEST_MODE_SET, tm, sizeof tm);
		omcid_swimage_test_mode_note(on, rc);
	}
	return 0;
}

int omci_api_init_seq(struct omci_ctx *ctx)
{
	u32 cap[7], gtc[15];
	memset(cap, 0, sizeof cap);
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_CAPABILITY_GET, cap, 28))
		return -1;   /* "Can't retrieve driver's capabilities" */
	memcpy(ctx->run.cap, cap, sizeof cap);
	if (omci_api_uni_portmap_init(ctx))  /*@ the UNI group's (ONE) PORTMAP_GET into ctx->portmap (api+15173 @0x432772) */
		return -1;   /* "LAN portmap get failed" + "Can't retrieve ONU LAN mapping" */
	memset(gtc, 0, sizeof gtc);
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_CFG_GET, gtc, 58))
		return -1;   /* "Can't retrieve PLOAM emerg stop state" */
	ctx->run.emerg_stop = gtc[11] != 0;   /*@ DATA: lw 76(sp) = cfg + 0x2c @0x4327d2 */
	if (omci_api_event_start(ctx))
		return -1;   /* "Can't start event handling" */
	omci_api_mapper_reset(ctx);           /* 0x434aa8 (no ioctl) */
	return 0;
}

/*@ omci_api_start with the PON line ALREADY enabled (TASKS #634, W802 — the state audit is port_scoping/a4_specs/
 * W802_634_rereg_state.md): an in-process re-registration's build (omcid_reload.c step 8) or a start that is not the boot's
 * first (omio_start_cycle switched the line off and on before it). stock2 returns 0 there and skips every step below; the
 * driver objects they made at the boot's first start all outlive the process (the LL modules, the exception and egress
 * queue rows, egress port 68: no other omcid writer, mod_onu keeps them), but two pieces do not end as a fresh start
 * leaves them:
 *   - the ANI exception meter's RECORD (the multicast group's, emptied by every MIB build): re-established from the driver
 *     (omci_api_ani_exception_meter_adopt; OMCID-FIX(start adopts the exception meter) in omcid_api_mcast.c) — without it
 *     every ME 309 / 65531 Create answers 1 until the next boot (W801 D1);
 *   - the SCE common-IP-handling pair, which the start derives from the OMCC version (a re-registration key) and ME 171's
 *     init sets with IOP option 0x20: re-applied for the OMCC version now, as the fresh start's last step does.
 * Each step's failure is returned, as the fresh start's would be (the re-registration then skips the multicast core's
 * re-init; a process start fails as stock2's does on a meter step). */
int omci_api_start_resume(struct omci_ctx *ctx)
{
	int rc = omci_api_ani_exception_meter_adopt(ctx);
	if (rc)
		return rc == -3 ? 3 : rc;
	return omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));
}

/* omci_api_start 0x432bd0 (DATA, every step's struct contents from the sw/sh stores before each dev_ctl; matched one for
 * one by harness startup_ioctls 556-605). Returns 0 or the failing step's result. The remote-device arm (api+5196) does
 * not exist for us (always local). */
int omci_api_start(struct omci_ctx *ctx)
{
	static const u32 exq[6][3] = { { 15, 180, 1 }, { 19, 176, 0 }, { 28, 176, 0 }, { 0, 176, 0 }, { 22, 181, 1 },
				       { 21, 176, 0 } };   /*@ @0x432cb2-0x432d7c */
	u32 fw[2], le, ll[13], ex[5], q[16], port[6];
	int rc;

	fw[0] = fw[1] = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_VERSION_GET, fw, 8))
		return -1;                                   /* "Can't retrieve firmware version" */
	le = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_GET, &le, 4) == 0 && le == 1)
		return omci_api_start_resume(ctx);           /*@ already up: stock2 returns 0 here (0x432c4c) — TASKS #634 below */
	for (u32 i = 0; i < 13; i++)
		ll[i] = 1;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_LL_MODULES_ENABLE, ll, 52);
	if (rc)
		return rc;
	if (ctx->run.before_line)
		ctx->run.before_line(ctx);
	le = 1;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_SET, &le, 4);
	if (rc)
		return rc;
	if (ctx->run.now_ms)
		ctx->run.line_ms = ctx->run.now_ms();
	for (u32 i = 0; i < 6; i++) {
		ex[0] = exq[i][0]; ex[1] = exq[i][1]; ex[2] = exq[i][2]; ex[3] = 0; ex[4] = 0;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EXC_QUEUE_CFG_SET, ex, 20);
		if (rc)
			return rc;
	}
	memset(q, 0, sizeof q);   /* stock reuses one stack struct (uninitialised the first time); the driver reads w0 */
	for (u32 i = 0; i < 8; i++) {
		q[0] = 160 + i;      /*@ 127 + 33 + i @0x432d8c */
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET, q, 64);
		if (rc)
			return rc;   /* "Egress queue %u cfg get failed" */
		q[3] = 0; q[5] = 0; q[4] = 0;
		q[7] = 40;
		q[6] = 128; q[8] = 128; q[9] = 128; q[10] = 128; q[11] = 128; q[12] = 128;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET, q, 64);
		if (rc)
			return rc;   /* "Egress queue %u cfg set failed" */
	}
	memset(port, 0, sizeof port);
	port[0] = 68;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_PORT_CFG_GET, port, 24);
	if (rc)
		return rc;
	port[2] = port[3] = port[4] = port[5] = 128;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_PORT_CFG_SET, port, 24);
	if (rc)
		return rc;
	for (u32 i = 0; i < 8; i++) {
		q[0] = 176 + i;      /*@ 127 + 49 + i @0x432ebc */
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET, q, 64);
		if (rc)
			return rc;
		q[3] = 512;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET, q, 64);
		if (rc)
			return rc;
	}
	/*@ the ANI exception meter (@0x432f2e-0x432fe6: METER_CREATE, METER_CFG_SET {id, 0x4e200, 0x4e200, 0x3a980, 0x3a980,
	 * 0, 2}, SCE ani_exception_meter_id / _enable) — the multicast group's omci_api_ani_exception_meter_create, whose
	 * state ME 309/65531's rate updates read (merge 2026-10-14: one owner; this file had an inline copy). An existing meter
	 * is stock2's s1 = 3 (@0x432f4a: positive), the helper's -3. */
	rc = omci_api_ani_exception_meter_create(ctx);
	if (rc)
		return rc == -3 ? 3 : rc;
	/*@ 0x446ba0(api, (OMCC mask & 0x300) == 0): meter_l2_only_enable @0x50 = 1, common_ip_handling_en @0x60 = flag —
	 * the VLAN group's omci_api_sce_common_ip_handling IS 0x446ba0 (its ME 171 init calls it with IOP 0x20) */
	return omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));
}

/*@ mib_destroy's api tail (DATA 0x40c346-0x40c39e), after the mapper reset (the groups' reset hooks):
 *   FIO_GPE_FWD_TABLES_CLEANUP (no data; result ignored)
 *   the ANI exception meter reset 0x432124 — only when omci_api_start created it: METER_CFG_GET {id} then METER_CFG_SET
 *     with words 1 and 2 back to 0x4e200 (the rest as read), cbs := 40; "no meter" is 4 = success
 *   the UXC meter delete 0x432308: SCE_CONSTANTS_GET; uxc_meter_enable (@0x78) 0 -> 4 = success; else METER_DELETE
 *     {uxc_meter_id byte} and SCE_CONSTANTS_SET with uxc id and enable cleared
 *   a meter step failing with anything but 0/4 -> -13 (OMCI_ERROR_DRV); the MIB reset then fails without a reload. */
int omci_api_mib_destroy_tail(struct omci_ctx *ctx)
{
	u32 sce[44];
	int rc;
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_FWD_TABLES_CLEANUP, NULL, 0);
	/*@ the ANI exception meter reset 0x432124 at its stock2 place (the multicast group's helper and state; merge 2026-10-14:
	 * it ran it from its group reset, BEFORE the cleanup above — moved here, the group no longer calls it) */
	rc = omci_api_ani_exception_meter_reset(ctx);
	if (rc != 0 && rc != 4)
		return -13;          /* "DRV ERR(%d) ANI exception meter reset failed" */
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, OMCID_SCE_CONSTANTS_SIZE);
	if (rc == 0 && sce[30] != 0) {
		u32 mid = sce[29] & 0xffu;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_METER_DELETE, &mid, 4);
		if (rc == 0) {
			sce[29] = 0;
			sce[30] = 0;
			rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce,
					       OMCID_SCE_CONSTANTS_SIZE);
		}
	}
	if (rc != 0 && rc != 4)
		return -13;          /* "DRV ERR(%d) UXC meter delete failed" */
	return 0;
}
