/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_cli.c — the command pipe (omcid_cli.c) and the ubus interface listener (omcid_ifevent.c), host + mips.
 *
 * THE REFERENCE (DATA): test/fixtures/cli/stock2_cli_pptp.txt — stock2's own replies, captured by test/cli_xdiff.py
 * --golden-out with stock2's omcid running in the omcid_exec_diff chroot (the PPTP template, -o 160 -g1, the harness's
 * driver fixtures) — every request of that script, in order, through ONE daemon. This test builds the same MIB the way
 * the harness's startup does (the capability / port map / LAN port 0 fixtures, the image env, /proc/mtd, no EEPROM, the
 * "host" netdev's MAC) and replays the SAME script through omcid_cli_request, comparing every reply byte for byte.
 * A request whose reply depends on what the harness's chroot and this test cannot share is listed in SKIP with why.
 * Files are read relative to omci-utils-ng/ (make's working directory).
 */
#include "omcid_test.h"
#include "omcid_cli.h"
#include "omcid_sec.h"     /* ME 332 (the dump layout test) */
#include "omcid_equip.h"
#include "omcid_uni.h"
#include "omcid_swimage.h"
#include "omcid_misc.h"
#include "omcid_alarm.h"
#include "omcid_powershed.h"   /* acoff / acon (coverage wave S1) */
#include "omcid_pm.h"          /* ie: the interval end time */
#include "omcid_table.h"
#include "omcid_vlan.h"    /* the VLAN tagging filter ioctls (mec 84) */
#include "omcid_qos.h"     /* omcid_iop_isset (ims) */
#include "omcid_config.h"  /* the by-name build: THE resolve, the template it names */ /*@ W1334 part M34 */
#include "omcid_olt.h"     /* … the kept OLT record's hook */
#include "omcid_persona.h" /* … the base's own text */
#include "omcid_profile.h" /* … the profile it resolves, in force */
#include "str/str.h"
#include "io/io.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if !defined(__mips__)
#include <stdio.h>
#endif

#define FIX "src/omcid/test/fixtures/"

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

/* ------------------------------------------------------------------------------------- the harness's device */
struct crec {
	u32 total;
	u32 tx;              /* OMCI frames sent (alarm / AVC / responses) */
	u8 frames[16][64];   /* the first 16, as the driver gets them (omci_tx_wire_len bytes) */
	u32 flen[16];
	u32 nframes;
	u32 tf_create, tf_delete, tf_count, tf_tci0;   /* VLAN tagging filter CREATE / DELETE, the last CREATE's count + TCI 0 */
	u8 held[16][64];     /*@ TASKS #632 N2.4: the answers held (an rmr frame with an injection id, omcid_core_set_held) */
	u32 hlen[16];
	u32 nheld;
};
static struct crec g_rec;
/* the GTC serial number the harness's driver answers (FIO_GTC_SERIAL_NUMBER_GET); zeros unless a test plants one */ /*@ W813 */
static u8 g_sn[8];
static bool g_sn_set;
void omcid_test_cli_serial(const u8 *sn)
{
	g_sn_set = sn != NULL;
	if (sn)
		memcpy(g_sn, sn, 8);
}

static int notify_rec(struct omci_ctx *ctx, const u8 *frame, u32 len);
static int crec_issue(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	(void)ctx; (void)fd;
	g_rec.total++;
	if (cmd == OMCID_IOC_GPE_TAGGING_FILTER_CREATE && data && size >= 12) {
		const u32 *w = (const u32 *)data;              /* {index, count, tci[64], ...} as the daemon hands it over */
		g_rec.tf_create++;
		g_rec.tf_count = w[1];
		g_rec.tf_tci0 = w[2];
	} else if (cmd == OMCID_IOC_GPE_TAGGING_FILTER_DELETE) {
		g_rec.tf_delete++;
	} else if (cmd == OMCID_IOC_OMCI_SEND && data && size >= 4) {
		/* rms (raw_message_send): the exchange {u32 count, the wire bytes} — the frame the driver sends upstream */
		const u8 *b = (const u8 *)data;
		u32 n = (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
		if (n + 4u <= size)
			(void)notify_rec(ctx, b + 4, n);
	}
	if (data && size && ((cmd >> 29) & 2u)) {          /* a READ: the harness's fixtures, zeros otherwise */
		u32 *w = (u32 *)data;
		u8 *b = (u8 *)data;
		u32 in0 = size >= 4 ? w[0] : 0;
		memset(data, 0, size);
		if (cmd == OMCID_IOC_GTC_SERIAL_NUMBER_GET && g_sn_set && size >= 8) {
			memcpy(b, g_sn, 8);
		} else if (cmd == OMCID_IOC_GPE_CAPABILITY_GET) {
			w[0] = 256; w[1] = 256; w[2] = 1; w[3] = 0; w[4] = 88; w[5] = 2594; w[6] = 4;
		} else if (cmd == OMCID_IOC_ONU_PORTMAP_GET) {
			b[0] = 4;
			for (u8 i = 0; i < 4; i++)
				b[1 + i] = i;
		} else if (cmd == OMCID_IOC_LAN_PORT_CFG_GET && in0 == 0 && size >= sizeof(struct lan_port_cfg_751)) {
			struct lan_port_cfg_751 *l = (struct lan_port_cfg_751 *)data;
			l->index = 0; l->uni_port_en = 1; l->mdio_dev_addr = -1; l->gmux_mode = 4; l->mode = 15;
			l->duplex_mode = 1; l->flow_control_mode = 4; l->speed_mode = 5; l->max_frame_size = 2000;
			l->lpi_enable = 1; l->autoneg_mode = 3;
		}
	}
	return 0;
}
static int crec_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return crec_issue(ctx, 0, cmd, data, size); }
static int crec_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return crec_issue(ctx, 1, cmd, data, size); }

static int notify_rec(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	u32 w = omci_tx_wire_len(frame, len);
	(void)ctx;
	if (g_rec.nframes < ARRAY_LEN(g_rec.frames)) {
		if (w > sizeof g_rec.frames[0])
			w = sizeof g_rec.frames[0];
		memcpy(g_rec.frames[g_rec.nframes], frame, w);
		g_rec.flen[g_rec.nframes] = w;
		g_rec.nframes++;
	}
	g_rec.tx++;
	return 0;
}

/*@ TASKS #632 N2.4: OMCID-FIX(rmr injection answers held) — the answer to an rmr frame with an injection id is handed here, not sent */
static void held_rec(const u8 *wire, u32 len)
{
	if (g_rec.nheld < ARRAY_LEN(g_rec.held)) {
		if (len > sizeof g_rec.held[0])
			len = sizeof g_rec.held[0];
		memcpy(g_rec.held[g_rec.nheld], wire, len);
		g_rec.hlen[g_rec.nheld] = len;
		g_rec.nheld++;
	}
}

/* the harness's env (omcid_exec_diff.py SH_MAP), /proc/mtd (PROC_MTD), no /dev/sfp_eeprom (open fails) */
static const char *const cenv[][2] = {
	{ "image0_is_valid", "1" }, { "image1_is_valid", "1" }, { "committed_image", "0" },
	{ "image0_version", "V8R017C00S201" }, { "image1_version", "6BA1896SPE2C05" },
};
static int c_env_get(void *user, const char *name, char *buf, u32 cap)
{
	(void)user;
	for (u32 i = 0; i < ARRAY_LEN(cenv); i++)
		if (strcmp(cenv[i][0], name) == 0) {
			strlcpy(buf, cenv[i][1], cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}
static int c_misc_env(const char *name, char *out, u32 len) { return c_env_get(NULL, name, out, len); }
static long c_mtd(void *user, char *buf, u32 cap)
{
	static const char t[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 "
				"\"uboot_env\"\nmtd2: 00740000 00010000 \"linux\"\nmtd3: 001e0000 00010000 \"kernel\"\nmtd4: "
				"00560000 00010000 \"rootfs\"\nmtd5: 00080000 00010000 \"rootfs_data\"\nmtd6: 00800000 00010000 \"image1\"\n";
	(void)user;
	strlcpy(buf, t, cap);
	return (long)strlen(buf);
}
static int c_sfp(void *user, u32 dev, u32 cmd, void *payload, u32 size)
{
	(void)user; (void)dev; (void)cmd; (void)payload; (void)size;
	return -1;
}
/* the chroot's netns: "host" is a dummy with stock2's MAC, no address; no uci program; no resolv.conf / route lines */
static long c_uci(void *user, const char *path, char *out, u32 cap) { (void)user; (void)path; (void)cap; out[0] = 0; return -1; }
static int c_hw(void *user, const char *ifname, u8 mac[6])
{
	static const u8 host[6] = { 0xac, 0x9a, 0x96, 0x00, 0x02, 0x00 };
	(void)user;
	if (!str_eq(ifname, "host"))
		return -1;
	memcpy(mac, host, 6);
	return 0;
}
static u8 g_addr[2][4];   /* an address the ifevent test gives "host" (0 = none) */
static int c_addr4(void *user, const char *ifname, int netmask, u8 out[4])
{
	(void)user;
	if (!str_eq(ifname, "host") || !g_addr[0][0])
		return -1;
	memcpy(out, g_addr[netmask ? 1 : 0], 4);
	return 0;
}
static int c_ll6(void *user, const char *ifname, u8 out[16]) { (void)user; (void)ifname; (void)out; return -1; }
static long c_rd(void *user, const char *path, char *buf, u32 cap) { (void)user; (void)path; (void)buf; (void)cap; return -1; }

static char g_file[65536];
static const char *g_tmpl;
static u32 g_tmpl_len;
static struct omcid_mibfile_res g_tres;   /* the last template load's result (omcid_test_cli_tmpl_res) */ /*@ TASKS #687 */
static int tmpl_from_text(struct omci_ctx *ctx, struct mib *mib)
{
	memset(&g_tres, 0, sizeof g_tres);
	return omcid_mibfile_load(ctx, mib, g_tmpl, g_tmpl_len, &g_tres);
}

/* the rmr receive path: the daemon's own (omcid_main.c frame_in = omcid_core_rx: handled at once, or queued while
 * `pe 0` holds frames; the reply when AR asked for one) — and the loop's drain after every request */
static int rx_frame(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len)
{
	return omcid_core_rx(ctx, mib, frame, len, notify_rec, NULL);
}

static struct mib g_m;
static struct omci_ctx g_ctx;

/* script_api.txt's swiu image (the @put both daemons read): bytes (i * 7 + 3) % 251, 1500 of them */
#define SWIU_IMG_LEN 1500u
static bool g_swiu_present = true;
static long swiu_size(const char *path)
{
	if (!g_swiu_present)
		return -1;
	if (str_eq(path, "/tmp/swiu3.img"))
		return 5000;                                   /* three windows (unit test only) */
	return str_eq(path, "/tmp/swiu.img") ? (long)SWIU_IMG_LEN : -1;
}
static long swiu_read(const char *path, u32 off, u8 *buf, u32 n)
{
	long size = swiu_size(path);
	u32 k = 0;
	if (size < 0)
		return -1;
	for (; k < n && off + k < (u32)size; k++)
		buf[k] = (u8)(((off + k) * 7u + 3u) % 251u);
	return (long)k;
}
static const struct omcid_cli_file_ops swiu_files = { swiu_size, swiu_read };

/* what a command prints on the daemon's stdout (almd's table, swiu's "fct_ret") */
static char g_stdout[16384];
static u32 g_stdout_n;
static void stdout_rec(const char *text, u32 len)
{
	if (g_stdout_n + len < sizeof g_stdout) {
		memcpy(g_stdout + g_stdout_n, text, len);
		g_stdout_n += len;
		g_stdout[g_stdout_n] = 0;
	}
}

/* the harness's daemon: -o 160 -g1, the PPTP template, the startup's init sequence */
/*@ the daemon environment on a template FILE (tmpl, a fixture path) or on a template TEXT (text / tlen: a persona's, TASKS
 * #687), at OMCC version omcc */
static bool cli_env_at(const char *tmpl, const char *text, u32 tlen, u32 omcc)
{
	static struct omcid_equip_hooks h;
	static struct omcid_swimage_hooks sh;
	static const struct omcid_uni_host host = { .uci_get = c_uci, .if_hwaddr = c_hw,
						    .if_addr4 = c_addr4, .if_ll6 = c_ll6, .read_file = c_rd };
	char path[160];
	long n;
	if (text) {
		n = tlen < sizeof g_file ? (long)tlen : -1;
		if (n > 0)
			memcpy(g_file, text, (size_t)n);
	} else {
		snprintf(path, sizeof path, FIX "%s", tmpl);
		n = read_file(path, g_file, sizeof g_file);
	}
	expect(n > 0, "cli: the template fixture is readable (run from omci-utils-ng/)");
	if (n <= 0)
		return false;
	g_tmpl = g_file;
	g_tmpl_len = (u32)n;
	memset(&g_rec, 0, sizeof g_rec);
	memset(&g_ctx, 0, sizeof g_ctx);
	memset(g_addr, 0, sizeof g_addr);
	g_ctx.onu_fd = g_ctx.onu_fd_nfc = g_ctx.optic_fd = g_ctx.optic_fd_nfc = -1;
	g_ctx.mib = &g_m;
	g_ctx.dev_issue = crec_onu;
	g_ctx.dev_issue_optic = crec_optic;
	g_ctx.dev_issue_fd = crec_issue;
	omcid_run_defaults(&g_ctx);
	omcid_omcc_set(&g_ctx, omcc);
	g_ctx.run.lct_port = 1;
	g_ctx.run.tmpl_load = tmpl_from_text;
	memset(&h, 0, sizeof h);
	memset(&sh, 0, sizeof sh);
	h.env_get = c_env_get;
	h.sfp_ioctl = c_sfp;
	sh.proc_mtd = c_mtd;
	omcid_swimage_config_reset();
	omcid_equip_hooks_set(&h);
	omcid_swimage_hooks_set(&sh);
	(void)omcid_swimage_boot_read();
	omcid_misc_set_uboot_get(c_misc_env);
	omcid_uni_host_set(&host);
	omcid_notify_hook_set(notify_rec);
	omcid_core_set_held(held_rec);
	omcid_notify_enable(true);
	omcid_cli_reset();
	omcid_core_reset();
	g_stdout_n = 0;
	g_stdout[0] = 0;
	g_swiu_present = true;
	omcid_cli_set_stdout(stdout_rec);
	omcid_cli_set_file_ops(&swiu_files);
	omcid_cli_set_rx(rx_frame);
	omci_tbl_copy_reset();
	expect(omci_api_init_seq(&g_ctx) == 0, "cli: the init sequence");
	expect(mib_init_ex(&g_ctx, &g_m) == 0, "cli: the template MIB");
	(void)omci_api_start(&g_ctx);
	return true;
}

static bool cli_env(const char *tmpl) { return cli_env_at(tmpl, NULL, 0, 160); }

static void cli_env_end(void)
{
	omcid_cli_set_rx(NULL);
	omcid_cli_set_stdout(NULL);
	omcid_cli_set_file_ops(NULL);
	omcid_core_reset();
	omcid_notify_enable(true);
	omcid_uni_host_set(NULL);
	omcid_misc_set_uboot_get(NULL);
	omcid_equip_hooks_set(NULL);
	omcid_swimage_config_reset();
	omcid_notify_hook_set(NULL);
	omcid_core_set_held(NULL);
}

/* one request (the `cli` method's line; the pipe's bytes in stock2's captures) -> the reply in out */
static char g_reqbuf[OMCI_CLI_LINE_MAX + 2];
static char g_out[1u << 20];
static u32 cli(const char *req, u32 len)
{
	strbuf sb;
	memcpy(g_reqbuf, req, len);
	sb_init(&sb, g_out, sizeof g_out);
	omcid_cli_request(&g_ctx, &g_m, g_reqbuf, len, &sb);
	(void)omcid_core_drain(&g_ctx, &g_m, notify_rec, NULL);   /* the daemon's loop runs it after the CLI service */
	return sb.len;
}

static u32 cli_s(const char *req) { return cli(req, (u32)strlen(req)); }
static bool reply_is(const char *want) { return str_eq(g_out, want); }

/* ============================================================================ the golden replay (DATA) */
static char g_golden[96 * 1024];

static int hexn(char ch)
{
	if (ch >= '0' && ch <= '9') return ch - '0';
	if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
	return -1;
}

/*@ a failed meag: stock2 printed its stack byte as "active=" (OMCID-FIX(meag active uninit), cli_xdiff's MEAGA); the
 * golden reply is rewritten in place to the "active=0" ours prints — only for that exact shape. true = rewritten. */
static bool meag_stack_byte(const char *req, u32 qlen, char *rep, long rlen)
{
	static char fixed[64];
	const char *a;
	if (qlen < 5 || !(str_startswith(req, "meag ") || str_startswith(req, "managed_entity_alarm_get ")) || rlen <= 0 ||
	    rlen >= (long)sizeof fixed || !str_startswith(rep, "errorcode=-"))
		return false;
	memcpy(fixed, rep, (size_t)rlen);
	fixed[rlen] = 0;
	a = strstr(fixed, " active=");
	if (!a || fixed[rlen - 1] != '\n' || fixed[rlen - 2] != ' ')
		return false;
	memcpy(rep, fixed, (size_t)(a - fixed));
	memcpy(rep + (a - fixed), " active=0 \n", 12);
	return true;
}

/*@ TASKS #629 (OMCID-FIX gem ctp key ring / msc preview table / gem ctp pmhd key errors): ours's classes 268, 310 and 341
 * carry one attribute more than stock2's (8.19.3's records, omcid819_later.json), and 347 too (TASKS #736: G.988's attribute
 * 15, Relay agent options — OMCID-FIX(ipv6 host relay options)), so a class dump (`cda`) prints one line
 * more after each class's last stock2 line. The golden reply is copied to `out` with each line inserted only right after
 * the exact last line stock2 printed for that class; any other shape is not rewritten (and then differs). true = out holds
 * the rewritten reply (*olen its length). */
static char g_later[48 * 1024];
static bool later_attr_lines(const char *req, u32 qlen, const char *rep, long rlen, char *out, long *olen)
{
	static const struct { const char *after, *line; } ins[] = {
		{ "\n 8 Traffic desc prof ptr DS      2b PTR  RWS-O------\nClass ID    = 272",
		  " 9 Encryption key ring           1b UINT RWS-O------\n" },
		{ "\n 5 Service package table        20b TBL  RW--OUTP-E-\nClass ID    = 311",
		  " 6 Allowed preview Gr.          22b TBL  RW--OUTP-E-\n" },
		{ "\n 5 Transmitted payload bytes     8b UINT R----------\nClass ID    = 343",
		  " 6 Encryption key errors         4b UINT R----------\n" },
		{ "\n13 Curr on-link prfx tbl        26b TBL  R----UTP-E-\nClass ID    = 349",   /* G.988's attribute 15 */ /*@ TASKS #736 */
		  "14 Relay agent options           2b UINT RW--O------\n" },
	};
	long n = rlen;
	if (qlen != 4 || memcmp(req, "cda\n", 4) != 0 || n <= 0 || n >= (long)sizeof g_later - 256)
		return false;
	memcpy(out, rep, (size_t)n);
	out[n] = 0;
	for (u32 i = 0; i < ARRAY_LEN(ins); i++) {
		const char *a = strstr(out, ins[i].after);
		u32 at, ll = (u32)strlen(ins[i].line);
		if (!a)
			return false;
		at = (u32)(strstr(a, "\nClass ID") - out) + 1u;   /* the start of the next class's header line */
		memmove(out + at + ll, out + at, (size_t)(n - at) + 1u);
		memcpy(out + at, ins[i].line, ll);
		n += ll;
	}
	*olen = n;
	return true;
}

/*@ W1135 (TASKS #726 A1): ONE attribute-validity rule (omcid_attr_valid) for the OLT path and the read-out. The read-out of
 * ONU-G now shows attributes 10-12 at the harness's -o 160 as the OLT's Get answers them (OMCID-FIX(onu-g logical at any
 * omcc)); stock2's pipe printed -14 / nothing. The golden reply is copied to `out` rewritten to ours for exactly two shapes —
 * `meadg 256 0 10` (stock2 "errorcode=-14": the harness's env holds no LOID, so ours is 24 zero bytes) and a `meg 256 0…`
 * dump (the three attribute blocks inserted after ONU-G's attribute 8, stock2's last); any other shape is not rewritten
 * (and then differs). true = out holds the rewritten reply (*olen its length). */
static bool readout_lines(const char *req, u32 qlen, const char *rep, long rlen, char *out, long *olen)
{
	static const char sep[] = "-------------------------------------------------------------------------------\n";
	static const char after[] = " 8 ONU survival time             1b UINT R--------E-\n   0x00 (0)\n";
	char blk[1024];
	strbuf b;
	const char *a;
	long at, n;
	if (qlen == 15 && memcmp(req, "meadg 256 0 10\n", 15) == 0 && rlen == 14 && memcmp(rep, "errorcode=-14\n", 14) == 0) {
		sb_init(&b, out, 512);
		sb_puts(&b, "errorcode=0 attr_data=");
		for (u32 i = 0; i < 24; i++)
			sb_puts(&b, "00 ");
		sb_putc(&b, '\n');
		*olen = (long)strlen(out);
		return true;
	}
	if (qlen < 10 || memcmp(req, "meg 256 0", 9) != 0 || rlen <= 0 || rlen >= (long)sizeof g_later - (long)sizeof blk ||
	    !(a = strstr(rep, after)) || (a - rep) + (long)(sizeof after - 1) + (long)(sizeof sep - 1) > rlen ||
	    memcmp(a + sizeof after - 1, sep, sizeof sep - 1) != 0)
		return false;
	sb_init(&b, blk, sizeof blk);
	sb_puts(&b, " 9 Logical ONU ID               24b STR  R--A---P---\n  ");
	for (u32 i = 0; i < 24; i++)
		sb_puts(&b, " 0x00");
	sb_puts(&b, " \n   ");
	for (u32 i = 0; i < 24; i++)
		sb_puts(&b, "\\x00");
	sb_putc(&b, '\n');
	sb_puts(&b, sep);
	sb_puts(&b, "10 Logical password             12b STR  R--A---P---\n  ");
	for (u32 i = 0; i < 12; i++)
		sb_puts(&b, " 0x00");
	sb_puts(&b, " \n   ");
	for (u32 i = 0; i < 12; i++)
		sb_puts(&b, "\\x00");
	sb_putc(&b, '\n');
	sb_puts(&b, sep);
	sb_puts(&b, "11 Credentials status            1b ENUM RW---------\n   0x00 (0)\n");
	sb_puts(&b, sep);
	at = (long)(a - rep) + (long)(sizeof after - 1) + (long)(sizeof sep - 1);
	n = (long)strlen(blk);
	memcpy(out, rep, (size_t)at);
	memcpy(out + at, blk, (size_t)n);
	memcpy(out + at + n, rep + at, (size_t)(rlen - at));
	*olen = rlen + n;
	out[*olen] = 0;
	return true;
}

/* the frames one step sent upstream vs the golden's #tx lines after it; p is advanced past them */
static bool tx_match(char **pp, const char *end, u32 *nwant)
{
	char *p = *pp;
	u32 want = 0;
	bool ok = true;
	while (p < end && str_startswith(p, "#tx ")) {
		u32 b = 0;
		p += 4;
		while (hexn(p[0]) >= 0 && hexn(p[1]) >= 0) {
			u8 v = (u8)(hexn(p[0]) << 4 | hexn(p[1]));
			if (want >= g_rec.nframes || b >= g_rec.flen[want] || g_rec.frames[want][b] != v)
				ok = false;
			b++;
			p += 2;
		}
		if (want < g_rec.nframes && b != g_rec.flen[want])
			ok = false;
		while (p < end && *p != '\n')
			p++;
		p++;
		want++;
	}
	*pp = p;
	*nwant = want;
	return ok && want == g_rec.nframes;
}

/* every step of a golden file: the request (hex) through omcid_cli_request on a MIB built as the harness built stock2's,
 * the reply compared byte for byte, the OMCI frames the step sent compared with its #tx lines */
static void replay_golden(const char *file, u32 want_steps, u32 want_tx, u32 want_held)
{
	static char req[8192];
	char path[160];
	long n;
	u32 steps = 0, same = 0, tx_same = 0, tx_steps = 0, held_steps = 0;
	char *p, *end;
	snprintf(path, sizeof path, FIX "cli/%s", file);
	n = read_file(path, g_golden, sizeof g_golden);
	expect(n > 0, "cli golden: the stock2 capture is readable");
	if (n <= 0 || !cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)omcid_dbg_level_set(3);   /* the harness starts stock2 with -d 3 (omcid_exec_diff), as omcid.sh does */
	p = g_golden;
	end = g_golden + n;
	while (p < end && str_startswith(p, "### ")) {
		long rlen = 0;
		bool neg = false, txok;
		u32 qlen = 0, got, want = 0;
		char *rep;
		p += 4;
		if (*p == '-') {
			neg = true;
			p++;
		}
		while (*p >= '0' && *p <= '9')
			rlen = rlen * 10 + (*p++ - '0');
		if (neg)
			rlen = -rlen;
		p++;
		while (hexn(p[0]) >= 0 && hexn(p[1]) >= 0 && qlen < sizeof req) {
			req[qlen++] = (char)(hexn(p[0]) << 4 | hexn(p[1]));
			p += 2;
		}
		while (p < end && *p != '\n')
			p++;
		p++;
		rep = p;
		if (rlen >= 0)
			p += rlen + 1;
		g_rec.nframes = 0;
		g_rec.nheld = 0;
		got = cli(req, qlen);
		steps++;
		if (meag_stack_byte(req, qlen, rep, rlen))
			rlen = (long)strlen(rep);                     /*@ OMCID-FIX(meag active uninit): compare with active=0 */
		/*@ OMCID-FIX(swdl stored whatever the format) (W1451 FWB): stock2's store refused swiu's non-uImage file (End 6, then 1:
		 * errorcode=-9); ours stores it as the original ONT does (the CRC and the size decide): errorcode=0. Image 1 only: image 0 is
		 * the running one, its Start is refused as before */
		if (qlen > 7 && !memcmp(req, "swiu 1 ", 7) && rlen == 13 && !memcmp(rep, "errorcode=-9\n", 13)) {
			rep = (char *)"errorcode=0\n";
			rlen = 12;
		}
		{
			long r2 = 0;
			if (later_attr_lines(req, qlen, rep, rlen, g_later, &r2)) {   /* 268/310/341's added line */ /*@ TASKS #629 */
				rep = g_later;
				rlen = r2;
			}
			else if (readout_lines(req, qlen, rep, rlen, g_later, &r2)) {   /* ONU-G 10-12 in the read-out */ /*@ W1135 */
				rep = g_later;
				rlen = r2;
			}
		}
		if (rlen >= 0 && got == (u32)rlen && memcmp(g_out, rep, (size_t)rlen) == 0) {
			same++;
		} else {
			u32 k = 0;
			while (k < got && k < (u32)(rlen > 0 ? rlen : 0) && g_out[k] == rep[k])
				k++;
			SAY("  cli golden %s: step %u (%.*s): reply differs at byte %u (ours %u B, stock2 %ld B): ours ...%.60s / "
			    "stock2 ...%.60s\n", file, steps, (int)(qlen > 40 ? 40 : qlen), req, k, got, rlen, g_out + k,
			    rlen >= 0 ? rep + k : "(none)");
		}
		/*@ TASKS #632 N2.4 — OMCID-FIX(rmr injection answers held): stock2 SENT the answer to an rmr frame with an injection id
		 * (lib_hook's K40 held it under stock2's omcid); ours holds it itself — it must be exactly the frame stock2 sent, handed
		 * to the recording instead of the driver, and nothing else of the step may be held */
		if (g_rec.nheld) {
			if (g_rec.nframes == 0 && qlen > 10 && !memcmp(req, "rmr ", 4)) {
				for (u32 k = 0; k < g_rec.nheld; k++) {
					memcpy(g_rec.frames[k], g_rec.held[k], g_rec.hlen[k]);
					g_rec.flen[k] = g_rec.hlen[k];
				}
				g_rec.nframes = g_rec.nheld;
				held_steps++;
			} else {
				SAY("  cli golden %s: step %u (%.*s): %u answers held, not an rmr injection\n", file, steps,
				    (int)(qlen > 40 ? 40 : qlen), req, g_rec.nheld);
				held_steps += 1000u;
			}
		}
		txok = tx_match(&p, end, &want);
		if (want || g_rec.nframes) {
			tx_steps++;
			if (txok)
				tx_same++;
			else
				SAY("  cli golden %s: step %u (%.*s): %u frames sent, stock2 sent %u (or a byte differs)\n", file, steps,
				    (int)(qlen > 40 ? 40 : qlen), req, g_rec.nframes, want);
		}
	}
	SAY("  cli golden %s: %u of %u replies equal to stock2's byte for byte; %u of %u steps' upstream frames equal\n",
	    file, same, steps, tx_same, tx_steps);
	expect(steps == want_steps, "cli golden: every step of the capture was replayed");
	expect(same == steps, "cli golden: every reply equals stock2's, byte for byte");
	expect(tx_steps == want_tx && tx_same == tx_steps,
	       "cli golden: every frame a step sent upstream equals stock2's (meas alarms, rmr responses, meads AVCs)");
	expect(held_steps == want_held, "cli golden: the rmr injection ids' answers held, each one stock2's frame (N2.4)");
	cli_env_end();
}

static void t_cli_golden(void)
{
	replay_golden("stock2_cli_pptp.txt", 148, 13, 3);   /*@ the consumers' commands + vlan_injector's writes (N2.4: its three
							    * ME 171 template answers held); W923: meas on ME 11 / 263 (+7 steps, +7 frames) */
	replay_golden("stock2_cli_s1.txt", 119, 2, 0);   /* coverage wave S1: the record getters, class dumps, levels,
	                                                  * versions, rms (2 frames sent), what / quit usage */
	replay_golden("stock2_cli_api.txt", 64, 8, 0);   /* slice S2: the API commands (iop mask, msg pool / FIFO, pe, fe,
	                                                    * asnr, mr, aas / ac, meag, almd, swiu), `help` */
	replay_golden("stock2_cli_parse.txt", 68, 1, 0);  /* the parsers, the request rules, meads' AVC, med / mec vs the sync,
	                                                  * meads' validation, the pins test/cli_mutants.py asked for */
}
OMCID_UTEST(t_cli_golden);

/* ===================================================================== what the golden cannot show by itself */
/* lib_cli's request rules beyond the captured ones: a NUL ends the request (its buffer is a C string), a blank-only
 * line is no command, a request of several commands answers them in order in ONE reply, an unknown word answers and the
 * next line still runs, a long name works as the short one */
static void t_cli_protocol(void)
{
	static const char nul_req[] = "meadg 2 0 1\0meadg 256 0 1\n";
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)cli(nul_req, sizeof nul_req - 1u);
	expect(reply_is("errorcode=0 attr_data=00 \n"), "cli: a NUL ends the request (the second command never runs)");
	(void)cli_s(" \t \n\t\n");
	expect(reply_is(""), "cli: blank lines are no command: an empty reply");
	(void)cli_s("atg\nmng\nbogus\natg\n");
	expect(reply_is("errorcode=0 action_timeout=900 \nerrorcode=0 num=0 \nerrorcode=-1 (unknown command)\n"
			"errorcode=0 action_timeout=900 \n"), "cli: four commands, four answers in order, one reply");
	(void)cli_s("msg_num_get\naction_timeout_get\n");
	expect(reply_is("errorcode=0 num=0 \nerrorcode=0 action_timeout=900 \n"), "cli: the long names (omci_simulate's)");
	(void)cli_s("action_timeout_set 10000\natg\nats 900\n");
	expect(reply_is("errorcode=0 \nerrorcode=0 action_timeout=10000 \nerrorcode=0 \n"),
	       "cli: ats stores, atg reports (omci_simulate's save / set / restore)");
	expect(omcid_cli_action_timeout() == 900, "cli: the action timeout back at 900");
	(void)cli_s("meg 2 0 1 2 3 4\n");
	expect(str_startswith(g_out, "Class ID    = 2 (ONU data)\n"), "cli: meg ignores words past its three");
	(void)cli_s("med 2 0 9\n");
	expect(reply_is("errorcode=0 \n") && !mib_me_find(&g_m, 2, 0), "cli: med deletes ANY ME (ONU data too), extra words ignored");
	cli_env_end();
}
OMCID_UTEST(t_cli_protocol);

/* a driver whose FIO_ONU_VERSION_GET fails (vig's "n/a" arm, 0x406dec) */
static int fail_version(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (cmd == 0x41e00104u)
		return -1;
	return crec_onu(ctx, cmd, data, size);
}

/*@ the coverage wave's commands (slice S1, 2026-10-15) where the golden cannot speak: the OMCID-FIXes (stock2 prints a
 * stack word / closes an XML table twice / reads an unset byte), the XML dumps' shape, quit, and the levels' -d path */
static void t_cli_s1(void)
{
	u32 n;
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	/*@ OMCID-FIX(cli uninit outputs) */
	(void)cli_s("cpg 3\nmeaog 256 17\nmeaog 3 1\nmeasg 256 17\nmeavg 256 17\nmeapg 256 14\nmeatg 256 14\n");
	expect(reply_is("errorcode=-8 me_prop=0 \nerrorcode=-7 attr_offset=0 \nerrorcode=-8 attr_offset=0 \n"
			"errorcode=-7 attr_size=0 \nerrorcode=-7 mask=0 \nerrorcode=-7 attr_prop=0 \nerrorcode=-7 attr_type=0 \n"),
	       "cli s1: OMCID-FIX(cli uninit outputs): an error answers value 0 (stock2: an untouched stack word)");
	(void)cli_s("rms 80 03 49 0b 00 02 00 00 00 04 01 02 03 04\nrms 00 01 02\n");
	expect(reply_is("errorcode=0\nerrorcode=-1\n"),
	       "cli s1: OMCID-FIX(cli uninit outputs): rms of < 4 bytes reads byte 3 as 0 -> -1 (stock2 reused the last frame's)");
	/*@ the XML dumps: well-formed and closed once (OMCID-FIX(mdx table close)) */
	n = cli_s("mdx\n");
	expect(n > 1000 && str_startswith(g_out, "<mib><me class_id=\"2\" name=\"ONU data\" instance_id=\"0\" upload=\"yes\" "
					   "alarms=\"-\">\n\t<attribute name=\"MIB data sync\" size=\"1\" pos=\"0\" type=\"UINT\"  "
					   "r=\"x\" w=\"x\" values=\"0x00\"/>\n</me>\n") &&
	       strstr(g_out, "\"/>\n\"/>") == NULL && str_eq(g_out + n - 6, "</mib>"),
	       "cli s1: mdx = <mib> + one <me> per ME, every element closed once, </mib>");
	expect(strstr(g_out, "name=\"Reply table\" size=\"1\" pos=\"2\" type=\"TBL\"  r=\"x\" upload=\"x\" table=\"x\" "
				"no_swap=\"x\" values=\"\"/>\n</me>") != NULL,
	       "cli s1: OMCID-FIX(mdx table close): ME 158's empty Reply table closes once (stock2: `\"/>` twice)");
	n = cli_s("cdx\n");
	expect(str_startswith(g_out, "<classes><class id=\"2\" class_name=\"ONU data\" review=\"x\">\n\t<attribute attr_name="
				    "\"MIB data sync\" size=\"1\" pos=\"0\" type=\"UINT\"  r=\"x\" w=\"x\"/>\n</class>\n") &&
	       str_eq(g_out + n - 10, "</classes>"), "cli s1: cdx = <classes> + one <class> per class slot + </classes>");
	/* the class slots: 100, class 157 twice (the me_def table) */
	(void)cli_s("cda\n");
	{
		u32 heads = 0, k157 = 0;
		for (const char *p = g_out; (p = strstr(p, "Class ID    = ")) != NULL; p++) {
			heads++;
			if (str_startswith(p, "Class ID    = 157 "))
				k157++;
		}
		expect(heads == 100 && k157 == 2 && str_eq(g_out + strlen(g_out) - 12, "errorcode=0\n"),
		       "cli s1: cda dumps 100 class slots, 157 twice, errorcode=0");
	}
	/* -d (stock2 0x4039e6 -> omci_dbg_level_set): every module, the VoIP row stays OFF */
	expect(omcid_dbg_level_set(5) == -2 && omcid_dbg_level_set(1) == 0, "cli s1: omci_dbg_level_set: 5 -> -2, 1 -> 0");
	(void)cli_s("dmlg 3\ndmlg 9\ndmlg 8\n");
	expect(reply_is("errorcode=0 level=1 \nerrorcode=0 level=4 \nerrorcode=0 level=1 \n"), "cli s1: -d 1 -> every module 1, VoIP 4");
	(void)cli_s("dmls 8 0\ndmlg 8\n");
	expect(reply_is("errorcode=0 \nerrorcode=0 level=1 \n"), "cli s1: IFXOS level 0 is stored as 1 (0x406e56)");
	/* ie 0x405b40 -> pm_interval_end 0x40f810: the interval end time := the byte (300 -> 44) */
	(void)cli_s("ie 3\n");
	expect(reply_is("errorcode=0 \n") && omcid_pm_interval_end_time() == 3, "cli s1: ie 3 -> the interval end time 3");
	(void)cli_s("ie 300\nie\n");
	expect(omcid_pm_interval_end_time() == 44 && str_startswith(g_out, "errorcode=0 \nLong Form: interval_end\n"),
	       "cli s1: ie 300 -> 44 (%bu); ie without its argument -> the usage");
	/* vig with a failing FIO_ONU_VERSION_GET: onu_version AND omci_api_version "n/a" (0x406dec-0x406dfc) */
	g_ctx.dev_issue = fail_version;
	(void)cli_s("vig\n");
	g_ctx.dev_issue = crec_onu;
	expect(reply_is("errorcode=0 omci_version=\"7.5.1\" ifxos_version=\"1.6.6\" onu_version=\"n/a\" "
			"firmware_version=\"n/a\" omci_api_version=\"n/a\" \n"), "cli s1: vig, version ioctl failed -> both n/a");
	/* what / quit */
	(void)cli_s("what x y\n");
	expect(reply_is("CLI Library, Version 2.7.2.\n"), "cli s1: what ignores its arguments");
	expect(!omcid_cli_quit_requested(), "cli s1: no quit yet");
	(void)cli_s("quit -h\n");
	expect(!omcid_cli_quit_requested() && str_startswith(g_out, "Long Form: Quit\n"), "cli s1: quit -h is only the usage");
	(void)cli_s("quit\natg\n");
	expect(omcid_cli_quit_requested() && reply_is(""), "cli s1: quit -> the daemon's quit flag, no reply, nothing after it runs");
	omcid_cli_reset();
	expect(!omcid_cli_quit_requested(), "cli s1: reset clears the quit flag");
	/*@ mib_reset 0x40c6cc's level save / restore: without -d (MIBRS 4, row 2 = 1, the api level 2) a reset leaves the api
	 * level at row 2's 1 (@0x40c7de); with MIBRS not OFF nothing happens */
	(void)cli_s("dmlg 2\n");
	expect(reply_is("errorcode=0 level=2 \n"), "cli s1: the api level starts at 2 (.data 0x4a2b14)");
	(void)mib_reset_ex(&g_ctx, &g_m, false);
	(void)cli_s("dmlg 2\ndmlg 7\n");
	expect(reply_is("errorcode=0 level=1 \nerrorcode=0 level=4 \n"), "cli s1: a MIB reset with MIBRS OFF: the api level := row 2");
	(void)cli_s("dmls 7 3\ndmls 2 0\n");
	(void)mib_reset_ex(&g_ctx, &g_m, false);
	(void)cli_s("dmlg 2\n");
	expect(reply_is("errorcode=0 level=0 \n"), "cli s1: MIBRS not OFF: the reset leaves the levels alone");
	cli_env_end();
}
OMCID_UTEST(t_cli_s1);

/* acoff / acon (0x405120 / 0x405150 -> ME 133's 0x420fb4 / 0x420f14 and their timers 0x420e20 / 0x420c44, omcid_powershed.c)
 * on the PPTP template: ME 133 0 (data shedding 7200 s, restore 0 s), circuit pack 0xff01 of type 47, PPTP 0x0101 */
static void t_cli_power_shedding(void)
{
	const u64 t0 = 1000;
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	omcid_alarm_tick(&g_ctx, t0);
	(void)cli_s("acoff\n");
	expect(reply_is("errorcode=0\n") && omcid_powershed_next_deadline() == t0 + 7200000u,
	       "power: acoff -> a data-shedding timer of 7200 x 1000 ms (0x420ffc-0x421010)");
	omcid_alarm_tick(&g_ctx, t0 + 7199999u);
	(void)cli_s("meadg 11 257 5\n");
	expect(reply_is("errorcode=0 attr_data=00 \n"), "power: nothing shed before the interval");
	omcid_alarm_tick(&g_ctx, t0 + 7200000u);
	(void)cli_s("meadg 11 257 5\nmeadg 133 0 11\n");
	expect(reply_is("errorcode=0 attr_data=01 \nerrorcode=0 attr_data=80 00 \n"),
	       "power: the shedding timer locks the PPTP (attr 5) and sets Shedding status bit 0x8000 (0x420e20 / 0x420d04)");
	(void)cli_s("acon\n");
	expect(reply_is("errorcode=0\n") && omcid_powershed_next_deadline() == t0 + 7200000u,
	       "power: acon -> a restore timer of 0 x 1000 ms (0x420f60)");
	omcid_alarm_tick(&g_ctx, t0 + 7200000u);
	(void)cli_s("meadg 11 257 5\nmeadg 133 0 11\n");
	expect(reply_is("errorcode=0 attr_data=00 \nerrorcode=0 attr_data=00 00 \n") && omcid_powershed_next_deadline() == 0,
	       "power: the restore timer unlocks the PPTP and clears the Shedding status (0x420c44)");
	/* the circuit pack's Power shed override bit for the UNI (bit -instance & 31 = 31 for 0x0101) keeps it unlocked */
	(void)cli_s("meads 6 65281 14 80 00 00 00\nmeads 133 0 2 00 01\nacoff\n");
	omcid_alarm_tick(&g_ctx, t0 + 7200000u);
	(void)cli_s("meadg 11 257 5\nmeadg 133 0 11\n");
	expect(reply_is("errorcode=0 attr_data=00 \nerrorcode=0 attr_data=80 00 \n"),
	       "power: shedding overridden for the UNI (0x420d90), the status still set; interval 1 = 0 ms");
	(void)cli_s("meads 133 0 2 00 00\nacoff\n");
	expect(omcid_powershed_next_deadline() == 0, "power: interval 0 -> no timer (@0x420ffe)");
	(void)cli_s("acoff -h\n");
	expect(str_startswith(g_out, "Long Form: ac_power_off\n"), "power: acoff -h -> the usage");
	omcid_powershed_reset();
	cli_env_end();
}
OMCID_UTEST(t_cli_power_shedding);

/* the parsers: cli_sscanf's C strtol on a 32-bit long (base 0), the 16-bit truncation, and rmr / meads' hex words */
static void t_cli_parse(void)
{
	static char big[8192];
	strbuf sb;
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)cli_s("meadg 99999999999 0 1\n");                  /* LONG_MAX -> (short) -1 -> class 65535 */
	expect(reply_is("errorcode=-8\n"), "cli: an overflowing class clamps to LONG_MAX -> 0xffff (unknown)");
	(void)cli_s("meadg 0x100000002 0 1\n");                  /* clamps too: not 2 */
	expect(reply_is("errorcode=-8\n"), "cli: a 33-bit hex class clamps, it is not cut to 2");
	(void)cli_s("meadg 02 0 1\n");                           /* octal 2 */
	expect(reply_is("errorcode=0 attr_data=00 \n"), "cli: a leading 0 is octal (02 = 2)");
	(void)cli_s("meadg 010 0 1\n");                          /* octal 8 -> class 8 (not in the MIB) */
	expect(reply_is("errorcode=-8\n"), "cli: 010 is class 8, not 10");
	(void)cli_s("meadg 65538 0 1\n");                        /* (short) 65538 = 2 */
	expect(reply_is("errorcode=0 attr_data=00 \n"), "cli: 65538 is class 2 (the 16-bit cut)");
	(void)cli_s("meadg +2 0 1\n");
	expect(reply_is("errorcode=0 attr_data=00 \n"), "cli: a + sign");
	(void)cli_s("meadg 0x 0 1\n");                           /* "0x" without a digit: 0, then "x" parses as nothing */
	expect(reply_is("errorcode=-8\n"), "cli: \"0x\" alone is 0");
	(void)cli_s("meads 2 0 1 0x7\n");
	(void)cli_s("meadg 2 0 1\n");
	expect(reply_is("errorcode=0 attr_data=07 \n"), "cli: a meads word takes 0x");
	(void)cli_s("meads 2 0 1 1ff\n");                        /* strtol 0x1ff -> the byte 0xff */
	(void)cli_s("meadg 2 0 1\n");
	expect(reply_is("errorcode=0 attr_data=ff \n"), "cli: a meads word is cut to its low byte");
	(void)cli_s("meads 2 0 1 -1\n");
	(void)cli_s("meadg 2 0 1\n");
	expect(reply_is("errorcode=0 attr_data=ff \n"), "cli: -1 is the byte 0xff");
	(void)cli_s("meads 2 0 1\t05\n");                        /* a tab does not separate the value words */
	expect(reply_is("errorcode=-14\n"), "cli: only a space separates meads' words (a tab: no value word -> -14)");
	(void)cli_s("meads 2 0 1 05 06\n");
	expect(reply_is("errorcode=-14\n"), "cli: two bytes for a 1-byte attribute -> -14");
	(void)cli_s("meads 2 0 1\n");
	expect(reply_is("errorcode=-14\n"), "cli: no value -> -14");
	/* rmr: at most 1976 bytes; one more is "Parse error: too long command!" with no newline */
	sb_init(&sb, big, sizeof big);
	sb_puts(&sb, "rmr");
	for (u32 i = 0; i < 1977u; i++)
		sb_puts(&sb, " 00");
	sb_putc(&sb, '\n');
	(void)cli(big, sb.len);
	expect(reply_is("Parse error: too long command!"), "cli: rmr of 1977 bytes -> the parse error, no newline");
	sb.len -= 4;                                             /* 1976 bytes */
	big[sb.len++] = '\n';
	(void)cli(big, sb.len);
	expect(reply_is("errorcode=0\n"), "cli: rmr of 1976 bytes is taken");
	cli_env_end();
}
OMCID_UTEST(t_cli_parse);

/* mda: every ME's dump in md's order, NO legend (stock2 0x404da8), "errorcode=0" at the end */
static void t_cli_mda(void)
{
	u32 n, count = 0, legend = 0;
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	n = cli_s("mda\n");
	for (const char *q = g_out; (q = strstr(q, "Class ID    = ")) != NULL; q++)
		count++;
	for (const char *q = g_out; (q = strstr(q, "R - Readable")) != NULL; q++)
		legend++;
	expect(count == g_m.me_count, "cli: mda dumps every ME of the MIB");
	expect(legend == 0, "cli: mda prints no legend");
	expect(n > 12 && str_eq(g_out + n - 12, "errorcode=0\n"), "cli: mda ends with errorcode=0");
	expect(n > 200000u, "cli: mda of the PPTP MIB is ~240 KB (stock2's: 245,922 B — the daemon's reply buffer must hold it)");
	/* its first ME = meg 2 0's dump without the legend */
	{
		static char first[1024];
		u32 k = (u32)(strstr(g_out + 1, "Class ID    = ") - g_out);
		memcpy(first, g_out, k);
		first[k] = 0;
		(void)cli_s("meg 2 0\n");
		expect(str_startswith(g_out, first) && str_startswith(g_out + k, omcid_cli_legend),
		       "cli: mda's ME block = meg's, the legend left out");
	}
	cli_env_end();
}
OMCID_UTEST(t_cli_mda);

/* meads sends an AVC for a changed AVC attribute (me_data_write's loop, suppress mask 1: attr 16 only); an unchanged
 * value sends nothing; ME 2's data sync written by meads IS the counter (vlan_injector's rewind) */
static void t_cli_meads_effects(void)
{
	u8 sync;
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	g_rec.nframes = 0;
	(void)cli_s("meads 11 257 12 01\n");                     /* PPTP UNI attr 12 ARC: writable, AVC (mask 0x4410) */
	expect(reply_is("errorcode=0\n") && g_rec.nframes == 1 && g_rec.frames[0][2] == 0x11 &&
	       g_rec.frames[0][4] == 0x00 && g_rec.frames[0][5] == 11 && g_rec.frames[0][8] == 0x00 &&
	       g_rec.frames[0][9] == 0x10 && g_rec.frames[0][10] == 1, "cli: meads of an AVC attribute -> one AVC (ME 11 attr 12)");
	g_rec.nframes = 0;
	(void)cli_s("meads 11 257 12 01\n");
	expect(reply_is("errorcode=0\n") && g_rec.nframes == 0, "cli: the same value again -> no AVC (unchanged)");
	sync = mib_data_sync_get(&g_m);
	(void)cli_s("meads 2 0 1 2a\n");
	expect(mib_data_sync_get(&g_m) == 0x2a, "cli: meads 2 0 1 moves the MIB data sync counter itself");
	(void)cli_s("mec 45 7\n");
	expect(reply_is("errorcode=0\n") && mib_data_sync_get(&g_m) == 0x2a,
	       "cli: mec does not move the data sync (an OLT Create would)");
	(void)cli_s("med 45 7\n");
	expect(reply_is("errorcode=0 \n") && mib_data_sync_get(&g_m) == 0x2a && !mib_me_find(&g_m, 46, 7),
	       "cli: med neither (and ME 45's child 46 went with it)");
	(void)sync;
	cli_env_end();
}
OMCID_UTEST(t_cli_meads_effects);

/*@ mec 84 = stock2's ME 84 me_init @0x424c20: the hardware filter programmed from the template image, the image never stored.
 * DATA (test/cli_xdiff.py --ioctl, script_pptp.txt): stock2 issued VLAN_TAGGING_FILTER_CREATE count 1, TCI 0x078 (the STR
 * token "0x0064" is ASCII: '0' 'x' = 0x3078, masked by forward operation 16's 0x0fff) for `mec 84 1 0x0064 16 1`, its
 * `meg 84 1` read zeros, and `med 84 1` issued VLAN_TAGGING_FILTER_DELETE */
static void t_cli_mec_84(void)
{
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)cli_s("mec 45 1\n");
	(void)cli_s("mec 47 1 1 1 1 257 0 1 01 1 1\n");
	g_rec.tf_create = g_rec.tf_delete = 0;
	(void)cli_s("mec 84 1 0x0064 16 1\n");
	expect(reply_is("errorcode=0\n") && g_rec.tf_create == 1 && g_rec.tf_count == 1 && g_rec.tf_tci0 == 0x078,
	       "cli: mec 84 programs the filter from the template image (stock2: CREATE count 1, TCI 0x078)");
	{
		struct me *me = mib_me_find(&g_m, 84, 1);
		u32 nz = 0;
		for (u32 i = 0; me && i < OMCID_ME_DATA_MAX; i++)
			nz += me->data[i] != 0;
		expect(me && nz == 0, "cli: mec 84 stores no attribute (stock2's meg 84 1 reads zeros)");
	}
	(void)cli_s("med 84 1\n");
	expect(reply_is("errorcode=0 \n") && g_rec.tf_delete == 1, "cli: med 84 deletes the programmed filter (stock2: DELETE)");
	cli_env_end();
}
OMCID_UTEST(t_cli_mec_84);

/* ================================================================ the ubus listener (omcid_ifevent.c) */
/*@ (2026-10-14) libubus delivers the event: sysglue/ubus_glue.c runs blobmsg_parse with stock2's policy {interface: STRING,
 * action: STRING} and hands the two strings (NULL = absent or not a string) to omcid_ubus_iface_event — what is tested here
 * is stock2's own handling of them (the wire codec these checks used to drive is gone with the hand-written client). */
static void t_ubus_event(void)
{
	char ifn[17];
	bool up = false;
	expect(omcid_ubus_iface_event("network.interface", "host", "ifup", ifn, sizeof ifn, &up) && str_eq(ifn, "host") && up,
	       "ubus: network.interface {host, ifup} -> host up");
	expect(omcid_ubus_iface_event("network.interface", "host", "ifdown", ifn, sizeof ifn, &up) && !up,
	       "ubus: ifdown -> down (stock2 queues it; the handler ignores it)");
	expect(omcid_ubus_iface_event("network.interface", "host", "ifupdate", ifn, sizeof ifn, &up) && !up,
	       "ubus: any action but \"ifup\" is down");
	expect(!omcid_ubus_iface_event("network.wireless", "host", "ifup", ifn, sizeof ifn, &up), "ubus: another event id -> nothing");
	expect(!omcid_ubus_iface_event("network.interface", NULL, "ifup", ifn, sizeof ifn, &up), "ubus: no interface -> nothing");
	expect(!omcid_ubus_iface_event("network.interface", "host", NULL, ifn, sizeof ifn, &up), "ubus: no action -> nothing");
	expect(!omcid_ubus_iface_event(NULL, "host", "ifup", ifn, sizeof ifn, &up), "ubus: no event type -> nothing");
	{
		char wide[64];   /* a buffer wider than the node: the cut is the node's 16, not the caller's capacity */
		expect(omcid_ubus_iface_event("network.interface", "abcdefghijklmnopqrstuvwxyz", "ifup", wide, sizeof wide, &up) &&
		       str_eq(wide, "abcdefghijklmnop"), "ubus: the name is cut at 16 (the queue node's strncpy)");
	}
	{
		char narrow[5];
		expect(omcid_ubus_iface_event("network.interface", "abcdefgh", "ifup", narrow, sizeof narrow, &up) &&
		       str_eq(narrow, "abcd"), "ubus: a narrower buffer is never overrun");
	}
}
OMCID_UTEST(t_ubus_event);

/*@ the effect, with the AVC frames stock2 sent in the harness (test/cli_xdiff.py, a "host" netdev at 192.0.2.5/24 and an
 * ifup event — DATA, 2026-10-14) */
static void t_ifevent(void)
{
	static const u8 avc9[] = { 0x00, 0x00, 0x11, 0x0a, 0x00, 0x86, 0x00, 0x00, 0x00, 0x80, 0xc0, 0x00, 0x02, 0x05 };
	static const u8 avc10[] = { 0x00, 0x00, 0x11, 0x0a, 0x00, 0x86, 0x00, 0x00, 0x00, 0x40, 0xff, 0xff, 0xff, 0x00 };
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 0,
	       "ifevent: DHCP off (attribute 1 bit 0 clear) -> nothing");
	(void)cli_s("meads 134 0 1 01\n");
	expect(reply_is("errorcode=0\n"), "ifevent: the OLT's DHCP choice (meads 134 0 1 01)");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 0,
	       "ifevent: DHCP, no address yet -> every attribute still the init zeros: nothing");
	g_addr[0][0] = 192; g_addr[0][1] = 0; g_addr[0][2] = 2; g_addr[0][3] = 5;
	g_addr[1][0] = 255; g_addr[1][1] = 255; g_addr[1][2] = 255; g_addr[1][3] = 0;
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", false) == 0 && g_rec.nframes == 0, "ifevent: ifdown -> nothing");
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 2, "ifevent: ifup with an address -> two AVCs");
	expect(g_rec.flen[0] == 44 && memcmp(g_rec.frames[0], avc9, sizeof avc9) == 0 && g_rec.frames[0][43] == 0x28,
	       "ifevent: AVC 1 = attr 9 Current address 192.0.2.5, stock2's bytes");
	expect(g_rec.flen[1] == 44 && memcmp(g_rec.frames[1], avc10, sizeof avc10) == 0,
	       "ifevent: AVC 2 = attr 10 Current mask 255.255.255.0, stock2's bytes");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 0,
	       "ifevent: the same address again -> nothing (compared with the stored value, not the last read)");
	(void)cli_s("meg 134 0\n");                              /* a read refreshes our image: the baseline must not move */
	g_addr[0][3] = 9;
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 1 && g_rec.frames[0][9] == 0x80 &&
	       g_rec.frames[0][13] == 9, "ifevent: a new address -> one AVC (attr 9 only; the mask is unchanged)");
	/* DHCP switched off with an address up: the static attributes are the OLT's, nothing announced (stock2, s4: 0 tx) */
	(void)cli_s("meads 134 0 1 00\n");
	g_addr[0][3] = 77;
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 0,
	       "ifevent: DHCP off with a new address -> nothing");
	(void)cli_s("meads 134 0 1 01\n");
	g_addr[0][3] = 33;
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "host", true) == 0 && g_rec.nframes >= 1 && g_rec.frames[0][13] == 33,
	       "ifevent: host's ifup (stock2's key) refreshes too: the address read since DHCP came back on is announced");
	g_rec.nframes = 0;
	g_addr[0][3] = 34;
	expect(omcid_ifevent(&g_ctx, &g_m, "host", true) == 0 && g_rec.nframes == 1 && g_rec.frames[0][13] == 34,
	       "ifevent: host's ifup again with a new address -> one AVC");
	expect(omcid_ifevent(&g_ctx, &g_m, "lan", true) == -16, "ifevent: lan -> no ME (instance 1 has no interface, OMCID-FIX(ip host via netifd))");
	expect(omcid_ifevent(&g_ctx, &g_m, "wan", true) == -16, "ifevent: another interface -> -16, nothing");
	/* a MIB reset rebuilds ME 134: its stored attributes are the init zeros again */
	(void)mib_reset_ex(&g_ctx, &g_m, true);
	(void)cli_s("meads 134 0 1 01\n");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 2,
	       "ifevent: after a MIB reset the baseline is the rebuilt ME's (both announced again)");
	cli_env_end();
}
OMCID_UTEST(t_ifevent);

/*@ the REAL flow: the OLT turns DHCP on with an OMCI Set (not meads) while the address is already up, then a MIB reset and
 * the Set again; then meads with an address up. Every count is stock2's in test/cli_xdiff.py (2026-10-14, the same steps
 * with @netns / @ubus / rmr on stock2's daemon and ours: 23 of 23 steps equal, the AVC frames byte for byte). */
static void rx_hex(const char *hex)
{
	static u8 f[40];
	u32 n = 0;
	memset(f, 0, sizeof f);
	while (hex[0] && hex[1] && n < sizeof f) {
		f[n++] = (u8)(hexn(hex[0]) << 4 | hexn(hex[1]));
		hex += 2;
		while (*hex == ' ')
			hex++;
	}
	rx_frame(&g_ctx, &g_m, f, sizeof f);
}

static void t_ifevent_olt_flow(void)
{
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	g_addr[0][0] = 192; g_addr[0][1] = 0; g_addr[0][2] = 2; g_addr[0][3] = 5;
	g_addr[1][0] = 255; g_addr[1][1] = 255; g_addr[1][2] = 255; g_addr[1][3] = 0;
	g_rec.nframes = 0;
	rx_hex("b401 48 0a 0086 0000 8000 01");                  /* Set ME 134 attr 1 = DHCP, the address already up */
	expect(g_rec.nframes == 1, "ifevent flow: the OLT's Set answered (1 frame, stock2's count)");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 2,
	       "ifevent flow: the Set stored no current address -> the first ifup announces both (stock2: 2)");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 0, "ifevent flow: the second ifup -> nothing");
	rx_hex("b402 4f 0a 0002 0000");                          /* MIB reset */
	rx_hex("b403 48 0a 0086 0000 8000 01");                  /* the Set again */
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 2,
	       "ifevent flow: after the OLT's MIB reset the rebuilt ME announces both again (stock2: 2)");
	rx_hex("b404 4f 0a 0002 0000");                          /* MIB reset: DHCP off again */
	(void)cli_s("meads 134 0 1 01\n");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 2,
	       "ifevent flow: DHCP by meads with the address up -> both announced (stock2: 2)");
	(void)cli_s("meads 134 0 1 00\n");
	g_addr[0][3] = 6;
	(void)cli_s("meads 134 0 1 01\n");
	g_rec.nframes = 0;
	expect(omcid_ifevent(&g_ctx, &g_m, "omci_host", true) == 0 && g_rec.nframes == 2,
	       "ifevent flow: DHCP off, a new address, DHCP on by meads -> both announced (stock2: 2)");
	cli_env_end();
}
OMCID_UTEST(t_ifevent_olt_flow);


/*@ ======================================= slice S2 (2026-10-15): the API commands, beyond the stock2_cli_api.txt golden */
static u32 count_ioctl_frames(u32 cmd);
static u32 g_win_sets;
static int crec_win(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	if (cmd == 0x9f040477u) {                          /* FIO_GPE_OMCI_WINDOW_SET: {u32 len; bytes} in 7940 B */
		g_win_sets++;
		expect(size == 7940u && data && ((const u32 *)data)[0] <= 2048u, "swiu: the window set's struct (len <= 2048)");
	}
	return crec_issue(ctx, fd, cmd, data, size);
}
static int crec_win_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return crec_win(ctx, 0, cmd, data, size); }
static u32 count_ioctl_frames(u32 cmd) { (void)cmd; return g_win_sets; }

/* the iop mask is the LIVE one (omcid_iop_isset reads it); mps / mng follow the FIFO and the retransmission cache */
static void t_cli_api_state(void)
{
	static u8 fr[48];
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)cli_s("ims 0x22 0\n");
	expect(omcid_iop_isset(&g_ctx, 0x20) && omcid_iop_isset(&g_ctx, 0x02), "ims: the set bits reach omcid_iop_isset");
	(void)cli_s("ims 0 0x2\n");
	expect(!omcid_iop_isset(&g_ctx, 0x02) && omcid_iop_isset(&g_ctx, 0x20), "ims: the clear bits leave it");
	(void)cli_s("img\n");
	expect(reply_is("errorcode=0 iop_mask=32 \n"), "img: the mask");
	/* pe 0: frames wait (FIFO of 256, then -15), in order; pe 1 drains them */
	(void)cli_s("pe 0\n");
	memset(fr, 0, sizeof fr);
	fr[2] = 0x08; fr[3] = 0x0a; fr[4] = 0x00; fr[5] = 0x85;            /* Set (AR 0) ME 133 attr 3 */
	fr[8] = 0x20; fr[11] = 7;
	for (u32 i = 0; i < 256u; i++) {
		fr[1] = (u8)i;
		expect(omcid_core_rx(&g_ctx, &g_m, fr, 40, notify_rec, NULL) == 0 || i != 0u, "pe 0: a frame is queued");
	}
	expect(omcid_core_queued() == 256u, "pe 0: 256 frames wait");
	(void)cli_s("rmr 00 ff 08 0a 00 85 00 00 20 00 00 08 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00\n");
	expect(reply_is("errorcode=-15\n"), "rmr: the 257th frame -> the FIFO's -15 (msg_fifo_put @0x40e806)");
	(void)cli_s("mng\nmps\n");
	expect(reply_is("errorcode=0 num=256 \nerrorcode=0 size=256 \n"), "mng / mps: 256 queued, none cached yet");
	(void)cli_s("meadg 133 0 3\n");
	expect(reply_is("errorcode=0 attr_data=00 00 \n"), "pe 0: nothing ran yet");
	(void)cli_s("pe 1\n");
	expect(omcid_core_queued() == 0, "pe 1: the FIFO drained");
	(void)cli_s("meadg 133 0 3\n");
	expect(reply_is("errorcode=0 attr_data=00 07 \n"), "pe 1: the queued Sets ran in order");
	cli_env_end();
}
OMCID_UTEST(t_cli_api_state);

/*@ the FIFO's byte bound (OMCID-FIX(rx queue bytes)): extended frames fill 128 KiB before 256 elements -> -4 */
static void t_cli_api_rxq_bytes(void)
{
	static u8 ext[1976];
	u32 n = 0;
	int rc = 0;
	omcid_core_reset();
	omcid_notify_enable(false);
	memset(ext, 0, sizeof ext);
	while (n < 256u && (rc = omcid_core_queue(ext, sizeof ext)) == 0)
		n++;
	expect(rc == -4 && n == (128u * 1024u) / (sizeof ext + 2u), "rx queue: 1976-byte frames hit the byte ring: -4");
	expect(omcid_core_queue(ext, 1977) == -2, "rx queue: a frame over 1976 bytes -> -2");
	omcid_core_reset();
	omcid_notify_enable(true);
}
OMCID_UTEST(t_cli_api_rxq_bytes);

/*@ failsafe: a baseline request msg_handle fails is answered with the header only (result 0), AK = the request's AR;
 * an extended one keeps msg_handle's response; a bad device id gets nothing (OMCID-FIX(failsafe stale buffer)) */
static void t_cli_api_failsafe(void)
{
	static u8 fr[64];
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)cli_s("fe 1\n");
	expect(omcid_core_failsafe(), "fe 1: failsafe on");
	memset(fr, 0, sizeof fr);
	fr[0] = 0x12; fr[1] = 0x34; fr[2] = 0x49; fr[3] = 0x0a; fr[4] = 0x03; fr[5] = 0xe7;   /* Get, unknown class 999 */
	fr[8] = 0x80;
	g_rec.nframes = 0;
	(void)omcid_core_rx(&g_ctx, &g_m, fr, 40, notify_rec, NULL);
	expect(g_rec.nframes == 1 && g_rec.frames[0][2] == 0x29 && g_rec.frames[0][8] == 0,
	       "failsafe: the unknown class answers result 0, AK set");
	fr[1] = 0x35;
	fr[3] = 0x0c;                                      /* a device id that is neither */
	g_rec.nframes = 0;
	(void)omcid_core_rx(&g_ctx, &g_m, fr, 40, notify_rec, NULL);
	expect(g_rec.nframes == 0, "failsafe: a bad device id gets no reply (OMCID-FIX(failsafe stale buffer))");
	fr[1] = 0x36;
	fr[3] = 0x0a;
	fr[2] = 0x09;                                      /* AR 0: no reply even in failsafe */
	g_rec.nframes = 0;
	(void)omcid_core_rx(&g_ctx, &g_m, fr, 40, notify_rec, NULL);
	expect(g_rec.nframes == 0, "failsafe: AR 0 -> no reply");
	(void)cli_s("fe 0\n");
	fr[1] = 0x37;
	fr[2] = 0x49;
	g_rec.nframes = 0;
	(void)omcid_core_rx(&g_ctx, &g_m, fr, 40, notify_rec, NULL);
	expect(g_rec.nframes == 1 && g_rec.frames[0][8] == OMCI_MR_UNKNOWN_ME, "fe 0: the unknown class answers 4 again");
	cli_env_end();
}
OMCID_UTEST(t_cli_api_failsafe);

/* swiu end to end on a 3-window image: three window sets, the End answered 6 then 1 (-9), and the paths the golden has
 * one window of; the 255-byte path bound; nothing written anywhere but the driver's window */
static void t_cli_api_swiu(void)
{
	char req[400];
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	g_ctx.dev_issue = crec_win_onu;
	g_win_sets = 0;
	(void)cli_s("meadg 7 1 4\n");
	expect(reply_is("errorcode=0 attr_data=01 \n"), "swiu: image 1 valid before the upgrade (the env)");
	(void)cli_s("swiu 1 0 0 /tmp/swiu.img\n");
	expect(reply_is("errorcode=0\n") && count_ioctl_frames(0) == 1,
	       "swiu: one window, then End busy -> 0 (W1451: stored whatever the format) -> 0");
	{
		u32 st = 9, bytes = 0, size = 0;
		expect(omcid_swimage_dl_state(1, &st, &bytes, &size) && st == 0 && bytes == SWIU_IMG_LEN && size == SWIU_IMG_LEN,
		       "swiu: the window's bytes reached the Download Section (all 1500 counted against the Start's size)");
	}
	g_win_sets = 0;
	(void)cli_s("swiu 1 0 0 /tmp/swiu3.img\n");
	expect(reply_is("errorcode=0\n") && count_ioctl_frames(0) == 3, "swiu: 5000 bytes = three window sets, then 0 (stored)");
	expect(strstr(g_stdout, "fct_ret=4\n") != NULL, "swiu: fct_ret on the daemon's stdout");
	g_swiu_present = false;
	(void)cli_s("swiu 1 0 0 /tmp/swiu.img\n");
	expect(reply_is("errorcode=-1\n"), "swiu: a missing file -> -1 (`li v0,1; neg` @0x408f54)");
	g_swiu_present = true;
	(void)cli_s("swiu 1 0\n");
	expect(str_startswith(g_out, "Long Form: sw_image_upgrade"), "swiu: three words -> the usage");
	strlcpy(req, "swiu 1 0 0 /", sizeof req);
	for (u32 i = 0; i < 260u; i++)
		strlcat(req, "a", sizeof req);
	strlcat(req, "\n", sizeof req);
	(void)cli_s(req);
	expect(str_startswith(g_out, "Long Form: sw_image_upgrade"), "swiu: a path over 255 bytes does not count (OMCID-FIX(swiu path bound))");
	(void)cli_s("swiu 0 1 1 /tmp/swiu.img\n");
	expect(reply_is("errorcode=-9\n"), "swiu: the committed image's Start answers 3 -> -9");
	cli_env_end();
}
OMCID_UTEST(t_cli_api_swiu);

/* ac / aas / meag codes, almd's table on stdout */
static void t_cli_api_codes(void)
{
	if (!cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	(void)cli_s("ac 256 0 1\n");
	expect(reply_is("errorcode=-1 \n"), "ac: an attribute without 'A' -> -1");
	(void)cli_s("ac 11 257 6\nac 11 257 17\nac 999 0 1\n");
	expect(reply_is("errorcode=0 \nerrorcode=-7 \nerrorcode=-11 \n"), "ac: AVC sent / bad attribute / no ME");
	(void)cli_s("aas 256 0 0\naas 256 0 17\naas 999 0 1\n");
	expect(reply_is("errorcode=-7 \nerrorcode=-7 \nerrorcode=-11 \n"), "aas: attributes 0 / 17, no ME");
	(void)cli_s("meag 256 0 224\nmeag 2 0 1\nmeag 999 0 1\n");
	expect(reply_is("errorcode=-2 active=0 \nerrorcode=-3 active=0 \nerrorcode=-11 active=0 \n"),
	       "meag: the error codes, active=0 (OMCID-FIX(meag active uninit))");
	g_stdout_n = 0;
	g_stdout[0] = 0;
	(void)cli_s("almd\n");
	expect(reply_is("errorcode=0 \n"), "almd: errorcode=0 on the pipe");
	expect(str_startswith(g_stdout, omcid_cli_almd_rule) && strstr(g_stdout, omcid_cli_almd_head) != NULL,
	       "almd: the rule and the heading on stdout");
	expect(strstr(g_stdout, "| 0x01 MAC Bridge Port -> IDX") != NULL || strstr(g_stdout, "| 0x0a MAC Bridge -> IDX") != NULL ||
	       g_ctx.api.map[OMCI_MAP_MACBRIDGE].n == 0, "almd: a bridge pair, named from stock2's table, when one is mapped");
	cli_env_end();
}
OMCID_UTEST(t_cli_api_codes);

/* the MIB page (src/mib/mib.uc) judges a dumped class by its `layout`: 0 = no row of omcid's table (me751.json, generated from
 * the model's own sources) describes it, so the page takes meg's headers and reports nothing. ME 332 is omcid's own class
 * (omcid_me_sec.c), outside the model: layout 0 — the page reported "class 332 is not in omcid's table (me751.json)" while it
 * was layout 1. A model class (ONU-G) stays 1 */
static void t_cli_dump_layout_outside_model(void)
{
	struct mib *mib = calloc(1, sizeof *mib);
	struct omci_ctx ctx;
	struct omcid_mer *rec = omcid_mer_scratch();
	expect(mib != NULL, "dump layout: mib alloc");
	if (!mib)
		return;
	omcid_sec_psk_set("10001234");    /* (ME 332's instance 0 is made with a PSK) */
	omcid_ident_set(NULL);
	memset(&ctx, 0, sizeof ctx);
	ctx.mib = mib;
	mib_init_ex(&ctx, mib);
	expect(mib_me_find(mib, OMCID_ME_ENHANCED_SEC_CTRL, 0) != NULL && omcid_model_find(OMCID_ME_ENHANCED_SEC_CTRL) == NULL,
	       "dump layout: ME 332 instance 0 exists and has no model row");
	expect(omcid_mer_collect(&ctx, mib, OMCID_ME_ENHANCED_SEC_CTRL, 0, 0, 0xFFFFu, false, rec) == 0 && rec->layout == 0,
	       "dump layout: ME 332 (omcid's own class, outside the model) -> layout 0");
	expect(omcid_mer_collect(&ctx, mib, 256, 0, 0, 0xFFFFu, false, rec) == 0 && rec->layout == 1,
	       "dump layout: ONU-G (a model class) -> layout 1");
	omcid_sec_psk_set(NULL);
	mib_free(mib);
	free(mib);
}
OMCID_UTEST(t_cli_dump_layout_outside_model);



/*@ TASKS #632 N1.0: the ubus API's unit test (omcid_test_api.c) runs in this file's daemon environment */
bool omcid_test_cli_env(const char *tmpl) { return cli_env(tmpl); }
bool omcid_test_cli_env_omcc(const char *tmpl, u32 omcc) { return cli_env_at(tmpl, NULL, 0, omcc); }
bool omcid_test_cli_env_text(const char *text, u32 len, u32 omcc) { return cli_env_at(NULL, text, len, omcc); }

/* THE BY-NAME BUILD (omcid_test.h) — the settings resolved by THE resolve, the kept OLT record read at the build
 * through the daemon's own hook, the template the resolve names (-p) */ /*@ W1334 part M34 */
static const char *const *g_bn_uci;
static const char *g_bn_kept;
static long bn_uci(void *u, const char *path, char *out, u32 cap)
{
	(void)u;
	for (const char *const *k = g_bn_uci; k && k[0]; k += 2)
		if (!strcmp(k[0], path))
			return (long)strlcpy(out, k[1], cap);
	return -1;
}
static int bn_env(void *u, const char *name, char *out, u32 cap)
{
	(void)u; (void)name; (void)out; (void)cap;
	return -1;   /* (no U-Boot variable: no serial — the device is chosen by its name alone) */
}
static bool bn_file(void *u, const char *path)
{
	(void)u; (void)path;
	return false;
}
static long bn_load(void *u, char *buf, u32 cap)
{
	size_t n = g_bn_kept ? strlen(g_bn_kept) : 0;
	(void)u;
	if (!n)
		return -ENOENT;   /* (no record: no OLT kept) */
	if (n > cap)
		return -EFBIG;
	memcpy(buf, g_bn_kept, n);
	return (long)n;
}
static int bn_store(void *u, const char *line, u32 len)
{
	(void)u; (void)line; (void)len;
	return 0;
}
static void bn_rereg(void *u, const char *line)
{
	(void)u; (void)line;
}
static u64 bn_now(void *u)
{
	(void)u;
	return 0;
}
static const struct omcid_olt_hooks BN_HOOKS = { NULL, bn_load, bn_store, bn_rereg, bn_now };

void omcid_test_cli_resolve_byname(struct omcid_cfg *c, const char *const *uci)
{
	const struct omcid_cfg_io io = { NULL, bn_uci, bn_env, bn_file, NULL, 0 };
	g_bn_uci = uci;
	omcid_cfg_resolve(c, 0, &io);
}

bool omcid_test_cli_env_byname(struct omcid_cfg *c, const char *const *uci, const char *kept)
{
	static const char mibs[] = OMCID_CFG_MIBS;
	char path[96];
	g_bn_kept = kept;
	omcid_olt_reset();
	omcid_olt_hooks_set(&BN_HOOKS);
	omcid_test_cli_resolve_byname(c, uci);
	omcid_profile_set(&c->prof);
	if (c->tmpl_src == OMCID_SRC_PERSONA) {
		u32 tl = 0;
		const char *t = omcid_persona_template(c->tmpl, &tl);
		expect(t && tl, "by name: the template the resolve names is the base's own text, and it is there");
		return t && tl && cli_env_at(NULL, t, tl, c->prof.omcc_run);
	}
	if (strncmp(c->tmpl, mibs, sizeof mibs - 1u) || strlen(c->tmpl + sizeof mibs - 1u) + 6u > sizeof path) {
		expect(0, "by name: the template the resolve names is a module template (" OMCID_CFG_MIBS "...)");
		return false;
	}
	snprintf(path, sizeof path, "mibs/%s", c->tmpl + sizeof mibs - 1u);
	return cli_env_at(path, NULL, 0, c->prof.omcc_run);
}

void omcid_test_cli_env_byname_end(void)
{
	cli_env_end();
	omcid_profile_set(NULL);
	omcid_olt_hooks_set(NULL);
	omcid_olt_reset();
	g_bn_uci = NULL;
	g_bn_kept = NULL;
}

const struct omcid_mibfile_res *omcid_test_cli_tmpl_res(void) { return &g_tres; }
void omcid_test_cli_env_end(void) { cli_env_end(); }
struct mib *omcid_test_cli_mib(void) { return &g_m; }
struct omci_ctx *omcid_test_cli_ctx(void) { return &g_ctx; }
const char *omcid_test_cli_req(const char *req)
{
	(void)cli_s(req);
	return g_out;
}
/* the OMCI frames the harness's device was handed since the last reset (the first 16) */ /*@ W1334 part O6j */
void omcid_test_cli_tx_reset(void) { g_rec.nframes = 0; }
u32 omcid_test_cli_tx_n(void) { return g_rec.nframes; }
const u8 *omcid_test_cli_tx(u32 i, u32 *len)
{
	if (i >= g_rec.nframes)
		return NULL;
	*len = g_rec.flen[i];
	return g_rec.frames[i];
}
