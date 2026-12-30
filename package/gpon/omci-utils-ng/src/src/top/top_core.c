/* SPDX-License-Identifier: GPL-2.0-only */
/*@ top_core.c — the SHARED batch engine of the vendor gtop/otop programs (TASKS #589, W761 §5/§6/§10/§12.5).
 * See top.h for the full DATA/INFERENCE header. Byte-identity (stdout/stderr/exit/ioctl-stream/files) with the shipped
 * uClibc gtop/otop is proven on the PROC-group + -h + -v + invalid-option cases by omci-utils-ng/tools/vendor_exec_diff.
 * The formatted (ioctl + float) groups each have a formatter (otop's six, #589); a group with neither prints a loud stub. */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include "gpon/pon_hal.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include "top.h"
#include "../common/omng_build.h"

/* a proc-file group, the vendor's linux_file_read (top.h: at most TOP_PROC_MAX_BYTES read, at most TOP_PROC_MAX_LINES
 * lines, a trailing line with no '\n' dropped, a NUL ends the parse, the 25,000th line replaced by TOP_PROC_MORE), streamed
 * through a 64 KiB window: every complete line is written as it is found. A missing file prints nothing (the vendor's
 * fopen fails -> 0 lines). Residual: one line longer than the window is written in pieces as it arrives, so if that
 * very line then turns out to be the unterminated last one, the one a NUL cuts, or the 25,000th, its first part is already
 * out where the vendor (holding the whole file in a 25 MB buffer) would print nothing / the marker. /proc/driver lines are
 * under 1 KiB. */ /*@ W917 */
static char g_procbuf[64u * 1024u];

static void top_cat_proc(const struct top_ctx *c, int outfd, const char *proc)
{
	char path[256];
	strbuf sb;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "%s/%s", c->procdir, proc);
	if (!sb_ok(&sb))
		return;
	int fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0)
		return;
	u32 total = 0, lines = 0;
	size_t have = 0;                        /* bytes held: the current line's start .. what was read */
	int done = 0;
	while (!done) {
		if (have == sizeof g_procbuf) {         /* one line fills the window: write it as it comes (residual) */
			io_write_all(outfd, g_procbuf, have);
			have = 0;
		}
		u32 want = (u32)(sizeof g_procbuf - have);
		if (want > TOP_PROC_MAX_BYTES - total)
			want = TOP_PROC_MAX_BYTES - total;
		if (want == 0)
			break;                          /* the vendor's fread size: the rest of the file is never read */
		long n = read(fd, g_procbuf + have, want);
		if (n < 0) n = -errno;
		if (n <= 0)
			break;
		total += (u32)n;
		size_t scan = have, out = 0;            /* out = the end of the last complete line in the window */
		have += (size_t)n;
		for (; scan < have; scan++) {
			if (g_procbuf[scan] == 0) {             /* NUL: the parse ends, its line is dropped */
				done = 1;
				break;
			}
			if (g_procbuf[scan] != '\n')
				continue;
			if (++lines == TOP_PROC_MAX_LINES) {    /* the 25,000th line: the marker instead, and no more */
				io_write_all(outfd, g_procbuf, out);
				io_write_all(outfd, TOP_PROC_MORE "\n", sizeof TOP_PROC_MORE);
				out = 0;
				done = 1;
				break;
			}
			out = scan + 1;
		}
		if (out) {
			io_write_all(outfd, g_procbuf, out);
			memmove(g_procbuf, g_procbuf + out, have - out);
			have -= out;
		}
	}
	close(fd);
}

/*@ the tool's open check (gtop: CAPABILITY_GET into c->cap, retained for the GPE-capability / FW-status groups, which read
 * it instead of fetching — DATA: their table_get returns a constant). The vendor's messages, each its own line: the
 * open() failure and the check failure differ (gtop_device_open @0x4011ac). */
static int top_device_open(struct top_ctx *c)
{
	if (pon_hal_is_active() && c->dev && strcmp(c->dev, "/dev/optic0") == 0) {
		c->fd = -2;
		return 0;
	}
	c->fd = open(c->dev, O_RDWR, 0644);   /* vendor: open(dev, O_RDWR, 0644) — no O_CLOEXEC, as the vendor (syscall_lint ledger) */
	if (c->fd < 0) {
		dprintf(2, "%s\n", c->open_fail_msg);
		return -1;
	}
	if (c->open_check && c->open_check(c) != 0) {
		dprintf(2, "%s\n", c->cap_fail_msg ? c->cap_fail_msg : c->open_fail_msg);
		return -1;
	}
	return 0;
}

/*@ the vendor's activity_check @0x4030f0: the tool's hook, and on its failure "ERROR: activity check failed\n" to the
 * same stream. 0 = the page may be fetched and written. */
static int top_activity(const struct top_ctx *c, int fd)
{
#ifndef TOP_MUTANT_NO_HDR_IOCTL
	if (c->activity_check && c->activity_check(c, fd) != 0) {
		static const char msg[] = "ERROR: activity check failed\n";
		io_write_all(fd, msg, sizeof msg - 1);
		return -1;
	}
#endif  /* MUTANT: drop the per-group check (gtop: its SCE_STATUS_GET) -> the gtop ioctl-stream axis MUST diverge */ /*@ W761 §11.5 */
	return 0;
}

/* top_select_group: strlen(arg)==1 -> a prefix-0 row whose key == arg[0]; strlen>1 -> an exact name strcmp (any
 * prefix). Returns the row index, or -1 for no match (DATA: gtop 0x403ee4). */
static int top_select_group(const struct top_ctx *c, const char *arg)
{
	int one = (arg[0] != 0 && arg[1] == 0);
	for (int i = 0; i < c->ngroups; i++) {
		const struct top_group *g = &c->groups[i];
		if (one) {
			if (g->prefix == 0 && (u32)(unsigned char)arg[0] == g->key)
				return i;
		} else {
			if (strcmp(g->name, arg) == 0)
				return i;
		}
	}
	return -1;
}

/*@ cnt_select @0x403274: the selected group changes — the old one's on_leave, then the new one's on_enter (only gtop's FW
 * perfmeter has them: its sampler thread). -1 = none (the Help page). The vendor selects the -g group while it parses the
 * options (top_select_group @0x403ee4), with the device already open; ours after the open (W855 reads options first). */
static int g_top_sel = -1;

static void top_select(const struct top_ctx *c, int idx)
{
	int old = g_top_sel;
	if (old == idx)
		return;
	if (old >= 0 && c->groups[old].leave)
		c->groups[old].leave(c);
	g_top_sel = idx;
	if (idx >= 0 && c->groups[idx].enter)
		c->groups[idx].enter(c);
}

/* write JUST the group body to outfd (no "Page: <name>\n" frame): the /proc dump, the formatter, or the loud stub.
 * Shared by batch (top_dump_group) and the interactive UI (which captures it to build the scrollable line window). */
static void top_emit_body(const struct top_ctx *c, int outfd, int idx)
{
	const struct top_group *g = &c->groups[idx];
	if (g->proc) {
		top_cat_proc(c, outfd, g->proc);
	} else if (g->fmt) {
		g->fmt(c, outfd);
	} else {
		/* a group with neither a /proc file nor a formatter (none in either table today) keeps a loud notice */
		char line[128];
		strbuf sb;
		sb_init(&sb, line, sizeof line);
		sb_printf(&sb, "%s: not available in this version\n", g->name);
		io_write_all(outfd, sb_str(&sb), sb.len);
	}
}

/*@ write one group's dump to outfd: "Page: <name>\n", then the body (the vendor's table_write @0x402fec). */
static void top_dump_group(const struct top_ctx *c, int outfd, int idx)
{
	const struct top_group *g = &c->groups[idx];
	char line[256];
	strbuf sb;

	sb_init(&sb, line, sizeof line);
#ifndef TOP_MUTANT_PAGE_NOSPACE
	sb_printf(&sb, "Page: %s\n", g->name);
#else
	sb_printf(&sb, "Page:%s\n", g->name);   /* MUTANT: the stdout axis MUST diverge */ /*@ W761 §11.5 */
#endif
	io_write_all(outfd, sb_str(&sb), sb.len);

	top_emit_body(c, outfd, idx);
}

/*@ every group into fd, each after its activity check and followed by an empty line — a failed check ends the dump (its
 * message is the last thing in fd). DATA: top_batch's loop @0x403de6-0x403e1a and Ctrl-A's @0x403adc-0x403b1a are the
 * same loop: table_write, then fputc('\n') (until W917 ours wrote no empty line: vexd gtop.activity.batch_all). */
static void top_dump_all(const struct top_ctx *c, int fd)
{
	for (int i = 0; i < c->ngroups; i++) {
		if (top_activity(c, fd) != 0)
			break;
		top_dump_group(c, fd, i);
		io_write_all(fd, "\n", 1);
	}
}

static void top_batch(const struct top_ctx *c, int group_sel)
{
	if (group_sel >= 0) {
		if (top_activity(c, 2) == 0)            /*@ -g: the check's messages go to stderr (DATA @0x403d7c) */
			top_dump_group(c, 1, group_sel);
		return;
	}
	/* no -g: every group -> /tmp/gtop.txt, then a stdout line (DATA: top_batch, both tools) */
	int fd = open("/tmp/gtop.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) fd = -errno;
	if (fd < 0) {
		dprintf(2, "Can't save dump to /tmp/gtop.txt\n");     /*@ stderr (DATA @0x403dda; ours said it on stdout until W917) */
		return;
	}
	top_dump_all(c, fd);
	close(fd);
	dprintf(1, "Saved dump to /tmp/gtop.txt\n");
}

static const char *top_basename(const char *a0)
{
	const char *s = strrchr(a0, '/');
	return s ? s + 1 : a0;
}

/*@ -v, and -h's first line: which build of omci-utils-ng this is (src/common/omng_build.h). The vendor printed "%s V7.5.1.0
 * (compiled on Mar 21 2022 …)", true of its binary only (DEVIATIONS §G "top tools command line") */
static void top_version_fd(const char *prog, int fd)
{
	const char *rec = omng_build_record();
	if (rec)
		dprintf(fd, "%s, part of %s\n", prog, rec);
	else
		dprintf(fd, "%s, part of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n", prog);
}

static void top_version(const struct top_ctx *c, const char *prog)
{
	(void)c;
	top_version_fd(prog, 1);
}

static void top_usage_fd(const struct top_ctx *c, const char *prog, int fd)
{
	top_version_fd(prog, fd);
	dprintf(fd, "Usage: %s [options]\n", prog);
	io_write_all(fd, c->usage_tail, strlen(c->usage_tail));
}

static void top_usage(const struct top_ctx *c, const char *prog)
{
	top_usage_fd(c, prog, 1);
}

/*@ W855: a usage error names what was wrong, prints the usage on stderr and exits 2 (the vendor exited 0 silently on an
 * unknown option, an option with no value and -r; an invalid -d/-g printed "Invalid value for option" and exited 0) */
static int top_bad(const struct top_ctx *c, const char *prog, const char *what, const char *arg)
{
	dprintf(2, "%s: %s '%s'\n", prog, what, arg);
	top_usage_fd(c, prog, 2);
	return 2;
}

/* parse a non-negative decimal (vendor atoi); returns the value, 0 on a non-digit lead (which -d treats as invalid) */
static int top_atoi(const char *s)
{
	int v = 0;
	while (*s >= '0' && *s <= '9')
		v = v * 10 + (*s++ - '0');
	return v;
}

/* match a long option name that may carry an "=value" tail (getopt_long syntax) */
static int top_long_is(const char *n, const char *name)
{
	while (*name) {
		if (*n != *name)
			return 0;
		n++;
		name++;
	}
	return *n == 0 || *n == '=';
}

/*@ ==================================================================================================================
 * The INTERACTIVE tty UI (TASKS #589, W761 §12.5). Shared by otop and gtop — the vendor's libtop/top_linux.c loop.
 *
 * DATA — decoded from the MIPS16 ELFs (port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/
 * {otop,gtop}) AND captured end-to-end under qemu+pty (the exact method cases/{otop,gtop}.py now verify against):
 *   · main dispatch (otop 0x400fc0, batch==1 -> top_batch @0x404724; else console-start 0x404808 + loop 0x4045a8 +
 *     restore 0x404854). top_init seeds delay=1000.
 *   · console-start installs SIGINT/SIGSEGV/SIGWINCH handlers, reads the window size, hides the cursor; restore shows
 *     the cursor and puts the termios back.
 *   · size = ioctl(0, TIOCGWINSZ=0x40087468) -> ws_row@0, ws_col@2; vendor defaults col=120 row=38 when zero.
 *   · cbreak = tcgetattr(0) then c_lflag &= ~0x17b (ISIG|ICANON|ECHO|ECHOE|ECHOK|ECHONL|IEXTEN), tcsetattr; so a key
 *     is a raw byte and Ctrl-C does NOT raise SIGINT (see the BUG FIX note below).
 *   · a key = read(0,1 byte); ESC '[' <b> -> a virtual code (Up=259 Right=260 Down=261 Home=262 PgDn=338 PgUp=339
 *     End=360). (vendor getkey 0x403b30 / 0x404b60; W917: 258 is Down — console_getch below.)
 *   · the per-frame draw (captured byte-exact): ESC[?25l once; then per row ESC[<r>;1H, row 1 = ESC[4m<name>ESC[K
 *     ESC[0m (underlined group name); then (ui_redraw @0x4032d8, W917) from the page's top line every SHOWN line at the
 *     next row as console_addstr writes it — screen-width chunks with '\n' between, so a long line WRAPS — + ESC[K, the
 *     row advancing by lines_num (@0x4030d0: ceil(length / COLS), 1 for an empty line) while the next row is above the
 *     last one; past the page's end ESC[<r>;1HESC[K per row; row H = ESC[K"Press ? or Ctrl-h for help"
 *     then ESC[H;<col>H<status> with status = "%-30s<20 spaces>Delay: %ums  %3d%%" (header fmt @0x406db0) placed at
 *     col = COLS - strlen(status) (measured 80->11, 120->51, 160->91). ESC[?25h on exit.
 *   · a key (console_getch, gtop @0x4041a0 — W917): a byte; ESC '[' then 'A' Up, 'B' Down, 'C' / 'D' Right / Left (no
 *     action), '1' / '4' / '5' / '6' + one more byte = Home / End / PgUp / PgDn; ESC followed by anything else, and ESC '['
 *     with any other byte, is key 0 (= redraw only); the byte after it is consumed.
 *   · the key dispatcher (gtop ui_process_key @0x4035a8): Ctrl-X(24)=quit; Ctrl-E(5)/Down / Up/Ctrl-Y(25) = the next /
 *     previous shown line (Down never onto the page's last line); Ctrl-D(4)/PgDn / Ctrl-U(21)/PgUp = over rows - 2 screen
 *     ROWS of shown lines (PgDn does nothing when the last line comes first, PgUp ends at line 0); Home = the first shown
 *     line; End = back from the last line until rows - 2 rows are used (nothing when the page fits); the top line is
 *     kept PER GROUP (the vendor's per-group state; W917); '/'(47)=filter; Enter(10)=drop
 *     the pending group-key prefix; key 0 = redraw; Ctrl-W(23)=save the page; Ctrl-A(1)=save every page; any other =
 *     first the TOOL's keys (@0x403b50: the hook top_init stored — gtop_custom_key, Ctrl-R / Ctrl-V / Ctrl-B, W917),
 *     then a group key (0x404510: match a prefix-0 row by key, or set a pending prefix for a c/l/p/t row).
 *   · Ctrl-W (@0x4039ae): gettimeofday; "/tmp/%lu_%lu_%s.txt" (seconds, MICROseconds, the group name) gets the page as
 *     table_write writes it ("Page: <name>\n" + the rows ALREADY fetched, no new fetch); then ESC[2J, the message "Saved
 *     to '<file>'. Press any key to continue..." (or "Can't save counters to '<file>'. Press any key to continue...") on the
 *     last row + ESC[K, a key is read and dropped, ESC[2J, a redraw. Ctrl-A (@0x403a58): ESC[2J, "Fetching all
 *     counters..." on the last row, then every page into "/tmp/%lu_%lu.txt" exactly as `-b` writes /tmp/gtop.txt, then
 *     the same message / key / clear (notify @0x403234: move, addstr, clrtoeol, refresh, readkey).
 *   · '/' (@0x403656): the cursor shown (ESC[?25h); the prompt "/" + the CURRENT filter on the last row + ESC[K, redrawn
 *     per key; Enter (10 / 13) or Ctrl-D ends it, 8 / 127 delete the last byte, 32..126 append, any other key is dropped;
 *     the cursor hidden again; the top line becomes the nearest matching line ABOVE the old top (prev_line_get @0x403568),
 *     else the first matching one (first_line_get @0x403520); a redraw, no fetch. A line is shown when it contains the
 *     filter (is_filtered @0x4032b8: strstr).
 *   · group=-1 (no -g) and '?' show the Help page: the fixed key legend + the group table in two columns (help col fmt
 *     @0x406fc4/0x406ff0), byte-identical to `-b -g '?'` (gtop) / the captured otop help.
 *
 * BUG FIX (DEVIATIONS §G, "fix bugs never copy them"): the vendor legend promises "Ctrl-x, Ctrl-c  Exit program",
 * but cbreak clears ISIG so Ctrl-C arrives as byte 3, and the dispatcher has NO case for 3 -> Ctrl-C does nothing.
 * We honour the legend: byte 3 (Ctrl-C) ALSO quits. No caller runs these tools without -b, so nothing relies on the
 * old dead key. (Marker TOP-UI-CTRLC-QUIT; verified ours-side, not cross-compared since the vendor diverges here.)
 * The same legend line and the footer promise "Ctrl-h for help", and the vendor's dispatcher has no case for byte 8
 * either: ours shows the Help page on it (marker TOP-UI-CTRLH-HELP). The vendor's filter appends to a 1000-byte buffer
 * with no length check (gtop @0x40374a); ours stops at 999 bytes (marker TOP-UI-FILTER-BOUND). After Ctrl-A the vendor
 * redraws the page from the shared table its fetch-every-group loop just overwrote — other groups' rows under the page's
 * title until the next refresh — ; ours redraws the page it holds (marker TOP-UI-SAVEALL-REDRAW; vexd
 * gtop.ui.save_all.redraw_declared shows the vendor's stale frame).
 *
 * VERIFICATION (a live refresh loop is not byte-diffable — CLAUDE.md): ONE FRAME = group body (the -b-verified
 * formatter) + screen chrome. cases/{otop,gtop}.py run BOTH the vendor ELF and ours under a pty and compare the first
 * frame with the volatile Delay/progress status field masked (chrome), assert the frame body equals the -b body for
 * that group (data reuse), and drive a scripted switch-group + quit sequence (transitions). */

#define TTY_TCGETS      0x540du
#define TTY_TCSETS      0x540eu
#define TTY_TIOCGWINSZ  0x40087468u
#define TTY_LFLAG_OFF   0x17bu          /* ISIG|ICANON|ECHO|ECHOE|ECHOK|ECHONL|IEXTEN (vendor cbreak mask) */
#define TTY_CLR_OFF     12u             /* c_lflag byte offset in struct termios (first four u32 are the flags) */

/*@ the vendor's virtual key codes, 255 + N (console_getch @0x4041a0) */
enum { KEY_DOWN = 258, KEY_UP = 259, KEY_LEFT = 260, KEY_RIGHT = 261, KEY_HOME = 262, KEY_PGDN = 338, KEY_PGUP = 339,
       KEY_END = 360 };

enum { ACT_NONE = 0, ACT_REDRAW, ACT_REFETCH, ACT_QUIT };

static unsigned char g_tty_saved[64];
static int g_tty_saved_valid;
static volatile int g_tty_winch;

/* the current page's body: the scratch file the page was written into, MAPPED (tmpfs pages, no copy and no cap of ours —
 * a proc page holds up to the vendor's TOP_PROC_MAX_LINES lines), and its line index */
static const char *g_tty_body;
static size_t g_tty_body_len;
static u32  g_tty_line_off[TOP_PROC_MAX_LINES]; /* line starts within g_tty_body */
static u32  g_tty_line_len[TOP_PROC_MAX_LINES]; /* line lengths (sans '\n') */
static char g_tty_frame[320u * 1024u];          /* one assembled frame, written in a single io_write_all */

static void tty_restore_termios(void)
{
	if (g_tty_saved_valid)
		ioctl(0, TTY_TCSETS, g_tty_saved);
}

/* SIGINT/SIGTERM/SIGSEGV: put the terminal back (show cursor, restore cooked mode) before the process ends, so a
 * crash or stray signal never leaves the user's shell in raw/no-echo mode (vendor's crash-safety handler). */
static void tty_sig_exit(int s)
{
	static const char restore[] = "\x1b[?25h\x1b[0m";  /* ours (a signal may land mid-frame, inside an attribute) */
	write(1, restore, sizeof restore - 1);              /* the length was a literal 9 — "ESC[0" cut short */ /*@ W858 */
	tty_restore_termios();
	_exit(128 + s);
}

static void tty_sig_winch(int s) { (void)s; g_tty_winch = 1; }

static void tty_sigsetup(void)
{
	sigaction(SIGINT, &(struct sigaction){ .sa_handler = tty_sig_exit, .sa_flags = SA_RESTART }, NULL);
	sigaction(SIGTERM, &(struct sigaction){ .sa_handler = tty_sig_exit, .sa_flags = SA_RESTART }, NULL);
	sigaction(SIGSEGV, &(struct sigaction){ .sa_handler = tty_sig_exit }, NULL);
	sigaction(SIGWINCH, &(struct sigaction){ .sa_handler = tty_sig_winch, .sa_flags = SA_RESTART }, NULL);
}

static void tty_get_size(int *rows, int *cols)
{
	unsigned char ws[8];
	memset(ws, 0, sizeof ws);
	*rows = 38;
	*cols = 120;                                    /* vendor defaults when the ioctl fails / returns zero */
	if (ioctl(0, TTY_TIOCGWINSZ, ws) == 0) {
		u32 r = ((u32)ws[0] << 8) | ws[1];      /* ws_row (native u16; MIPS is big-endian) */
		u32 col = ((u32)ws[2] << 8) | ws[3];    /* ws_col */
		if (r)
			*rows = (int)r;
		if (col)
			*cols = (int)col;
	}
}

static void tty_set_cbreak(void)
{
	unsigned char t[64];
	memset(t, 0, sizeof t);
	if (ioctl(0, TTY_TCGETS, t) != 0)
		return;                                 /* not a tty (e.g. piped): leave the line discipline alone */
	memcpy(g_tty_saved, t, sizeof g_tty_saved);
	g_tty_saved_valid = 1;
	u32 lflag = ((u32)t[TTY_CLR_OFF] << 24) | ((u32)t[TTY_CLR_OFF + 1] << 16) |
		    ((u32)t[TTY_CLR_OFF + 2] << 8) | t[TTY_CLR_OFF + 3];
	lflag &= ~TTY_LFLAG_OFF;
	t[TTY_CLR_OFF] = (unsigned char)(lflag >> 24);
	t[TTY_CLR_OFF + 1] = (unsigned char)(lflag >> 16);
	t[TTY_CLR_OFF + 2] = (unsigned char)(lflag >> 8);
	t[TTY_CLR_OFF + 3] = (unsigned char)lflag;
	ioctl(0, TTY_TCSETS, t);
}

/*@ read one key (console_getch @0x4041a0): a raw byte, a KEY_* code for an ESC[ sequence, 0 for any other ESC sequence. Blocks
 * until a byte is available (the caller polls first). Returns -1 when stdin ends before the first byte. */
static int tty_getkey(void)
{
	unsigned char b;
	if (read(0, &b, 1) <= 0)
		return -1;
	if (b != 27)
		return b;
	if (read(0, &b, 1) <= 0 || b != '[')
		return 0;
	if (read(0, &b, 1) <= 0)
		return 0;
	switch (b) {
	case 'A': return KEY_UP;
	case 'B': return KEY_DOWN;
	case 'C': return KEY_RIGHT;
	case 'D': return KEY_LEFT;
	case '1': (void)read(0, &b, 1); return KEY_HOME;   /* ESC[1~: the vendor reads the next byte, whatever it is */
	case '4': (void)read(0, &b, 1); return KEY_END;
	case '5': (void)read(0, &b, 1); return KEY_PGUP;
	case '6': (void)read(0, &b, 1); return KEY_PGDN;
	default:  return 0;
	}
}

/* Build the Help body (group=-1 / '?'): the fixed key legend + the group table in two columns. Byte-identical to the
 * vendor's `-b -g '?'` output for gtop (GTOP_HELP_BODY) and to the captured otop help. The leading "?  Help" entry is
 * synthetic for a tool whose table has no prefix-0 '?' row (otop); gtop's table already carries '?' at row 0. */
static void tty_help_body(const struct top_ctx *c, int fd)
{
	static const char legend[] =
		" \n"
		" Up, Ctrl-y      Scroll up                     Pg up, Ctrl-u   Scroll page up\n"
		" Down, Ctrl-e    Scroll down                   Pg down, Ctrl-d Scroll page down\n"
		" Home            Jump to first line            End             Jump to last line\n"
		" /               Define filter                 Enter           Drop group key\n"
		" \n"
		" Ctrl-w          Write selected (current page) counters to file /tmp/<Date>_<Time>_<Group>.txt\n"
		" Ctrl-a          Dump all pages to file /tmp/<Date>_<Time>.txt\n"
		"\n"
		" Ctrl-x, Ctrl-c  Exit program\n"
		"\n";
	io_write_all(fd, legend, sizeof legend - 1);

	/* assemble the entry list: prepend a synthetic '?'->"Help" unless the table already has a prefix-0 '?' row */
	int have_help = 0;
	for (int i = 0; i < c->ngroups; i++)
		if (c->groups[i].prefix == 0 && c->groups[i].key == '?')
			have_help = 1;
	int total = c->ngroups + (have_help ? 0 : 1);

	char lk[8], rk[8], line[160];
	strbuf sb;
	for (int i = 0; i < total; i += 2) {
		const struct top_group *lg, *rg;
		if (have_help) {
			lg = &c->groups[i];
			rg = (i + 1 < total) ? &c->groups[i + 1] : 0;
		} else {
			static const struct top_group help_row = { 0, '?', "Help", 0, 0, 0, 0 };
			lg = (i == 0) ? &help_row : &c->groups[i - 1];
			rg = (i + 1 < total) ? &c->groups[i] : 0;   /* i+1 maps to groups[i] */
		}
		/* keyfield: "<key>" for a prefix-0 row, "<prefix>-<key>" otherwise */
		if (lg->prefix) snprintf(lk, sizeof lk, "%c-%c", (char)lg->prefix, (char)lg->key);
		else            snprintf(lk, sizeof lk, "%c", (char)lg->key);
		sb_init(&sb, line, sizeof line);
		if (rg) {
			if (rg->prefix) snprintf(rk, sizeof rk, "%c-%c", (char)rg->prefix, (char)rg->key);
			else            snprintf(rk, sizeof rk, "%c", (char)rg->key);
			sb_printf(&sb, " %-3s             %-30s%-3s             %s\n", lk, lg->name, rk, rg->name);
		} else {
			sb_printf(&sb, " %-3s             %s\n", lk, lg->name);
		}
		io_write_all(fd, sb_str(&sb), sb.len);
	}
}

/*@ fetch the current page into the mapped body and index its lines: the tool's activity check first (the vendor's
 * ui_redraw @0x4032d8 runs it on every fetch, the Help page — gtop's group 0 — included), then the body (the -b-verified
 * formatter / proc dump, or the Help page). Returns the number of lines, or -1 when the activity check failed: its
 * messages went to stderr and the previous page stays on screen (the vendor returns before drawing). */
static int tty_capture_body(const struct top_ctx *c, int cur, int scratch_fd)
{
	if (top_activity(c, 2) != 0)
		return -1;
	if (g_tty_body) {
		munmap((void *)g_tty_body, g_tty_body_len);
		g_tty_body = 0;
		g_tty_body_len = 0;
	}
	ftruncate(scratch_fd, 0);
	lseek(scratch_fd, 0, SEEK_SET);
	if (cur < 0)
		tty_help_body(c, scratch_fd);
	else
		top_emit_body(c, scratch_fd, cur);
	off_t end = lseek(scratch_fd, 0, SEEK_END);
	if (end <= 0)
		return 0;
	void *m = mmap(NULL, (size_t)end, PROT_READ, MAP_SHARED, scratch_fd, 0);
	if (m == MAP_FAILED)
		return 0;
	g_tty_body = m;
	g_tty_body_len = (size_t)end;
	int nl = 0;
	u32 start = 0;
	const int cap = (int)(sizeof g_tty_line_off / sizeof g_tty_line_off[0]);
	for (u32 i = 0; i < (u32)end && nl < cap; i++) {
		if (g_tty_body[i] == '\n') {
			g_tty_line_off[nl] = start;
			g_tty_line_len[nl] = i - start;
			nl++;
			start = i + 1;
		}
	}
	/* a trailing partial line (no '\n') — formatters end in '\n' and top_cat_proc drops it, so this is rare */
	if (start < (u32)end && nl < cap) {
		g_tty_line_off[nl] = start;
		g_tty_line_len[nl] = (u32)end - start;
		nl++;
	}
	return nl;
}

/*@ the filter (top.h / the '/' key): a line is shown when it contains it (is_filtered @0x4032b8: strstr) */
#define TTY_FILTER_CAP 1000u            /* the vendor's filter buffer (ctx+44 .. ctx+1043) */
static char g_tty_filter[TTY_FILTER_CAP];

static int tty_shown(int i)
{
	return !g_tty_filter[0] ||
	       memmem(g_tty_body + g_tty_line_off[i], g_tty_line_len[i], g_tty_filter, strlen(g_tty_filter)) != NULL;
}

/*@ lines_num @0x4030d0: the screen rows a line takes — ceil(length / columns), 1 for an empty line */
static int tty_rows_of(int i, int cols)
{
	u32 n = g_tty_line_len[i], w = cols > 0 ? (u32)cols : 120u;
	return n ? (int)((n + w - 1u) / w) : 1;
}

/* the frame is written through g_tty_frame, flushed when full (a wrapped line has no length bound) */
static size_t g_fr_len;

static void fr_put(const char *d, size_t n)
{
	if (g_fr_len + n > sizeof g_tty_frame) {
		io_write_all(1, g_tty_frame, g_fr_len);
		g_fr_len = 0;
		if (n > sizeof g_tty_frame) {
			io_write_all(1, d, n);
			return;
		}
	}
	memcpy(g_tty_frame + g_fr_len, d, n);
	g_fr_len += n;
}

static void fr_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void fr_printf(const char *fmt, ...)
{
	char t[256];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(t, sizeof t, fmt, ap);
	va_end(ap);
	if (n > 0)
		fr_put(t, (size_t)n < sizeof t ? (size_t)n : sizeof t - 1);
}

/*@ one frame (ui_redraw @0x4032d8): the underlined title; from the page's top line, every SHOWN line at the next row, written
 * as console_addstr writes it (screen-width chunks, '\n' between) and the row cleared after it, the row advancing by the
 * rows the line takes (a filtered line takes none); while the next row is above the last one; past the page's end every
 * row cleared; then the footer and the status line. */
static void tty_draw(const struct top_ctx *c, int cur, int nlines, int top, int rows, int cols, int pct)
{
	const char *name = (cur < 0) ? "Help" : c->groups[cur].name;
	size_t w = cols > 0 ? (size_t)cols : 120u;
	g_fr_len = 0;
	fr_printf("\x1b[1;1H\x1b[4m%s\x1b[K\x1b[0m", name);    /* row 1: underlined group name */
	int row = 1;                                            /* 0-based, as the vendor's */
	for (int li = top; row + 1 < rows; li++) {
		if (li >= nlines) {
			fr_printf("\x1b[%d;1H\x1b[K", row + 1);
			row++;
			continue;
		}
		if (!tty_shown(li))
			continue;
		fr_printf("\x1b[%d;1H", row + 1);
		const char *t = g_tty_body + g_tty_line_off[li];
		size_t n = g_tty_line_len[li];
		while (n) {
			size_t k = n < w ? n : w;
			fr_put(t, k);
			t += k;
			n -= k;
			if (n)
				fr_put("\n", 1);
		}
		fr_put("\x1b[K", 3);
		row += tty_rows_of(li, cols);
	}
	fr_printf("\x1b[%d;1H\x1b[KPress ? or Ctrl-h for help", rows);
	char st[128];
	int n = snprintf(st, sizeof st, "%-30s                    Delay: %ums  %3d%%", name, c->delay_ms, pct);
	int col = cols - n;                             /* DATA: measured col = COLS - strlen(status) */
	if (col < 1)
		col = 1;
	fr_printf("\x1b[%d;%dH%s", rows, col, st);
	io_write_all(1, g_tty_frame, g_fr_len);
	g_fr_len = 0;
}

/*@ first_line_get @0x403520: the first shown line, else 0 */
static int tty_first_shown(int nlines)
{
	for (int i = 0; i < nlines; i++)
		if (tty_shown(i))
			return i;
	return 0;
}

/*@ prev_line_get @0x403568: the nearest shown line strictly above i, else -1 */
static int tty_prev_shown(int i)
{
	for (i--; i >= 0; i--)
		if (tty_shown(i))
			return i;
	return -1;
}

/*@ map a dispatched key to an action, updating the selection / scroll / filter state. `*cur` is the group index
 * (-1 = Help), `*top` the page's top LINE (an index into the page, filtered or not — the vendor's per-group state, which
 * the caller keeps per group), `*pending` the group-key prefix. The scroll keys are ui_process_key's (@0x4035a8): */
static int tty_dispatch(const struct top_ctx *c, int key, int *cur, int *top, char *pending, int nlines, int rows,
			int cols)
{
	int s, budget = rows - 2;
	switch (key) {
#ifndef TOP_MUTANT_NO_QUIT
	case 24:            /* Ctrl-X */
	case 3:             /* Ctrl-C — BUG FIX: honour the legend (TOP-UI-CTRLC-QUIT) */
		return ACT_QUIT;
#endif  /* MUTANT: Ctrl-X / Ctrl-C ignored -> the vexd quit row MUST FAIL at any host load */ /*@ W858 */
	case KEY_UP: case 25:            /*@ Up / Ctrl-Y (@0x40387e): the shown line above */
		s = tty_prev_shown(*top);
		if (s >= 0) *top = s;
		return ACT_REDRAW;
	case KEY_DOWN: case 5:           /*@ Down / Ctrl-E (@0x403830): the next shown line, never the page's last one */
		for (s = *top + 1; s < nlines - 1; s++)
			if (tty_shown(s)) { *top = s; break; }
		return ACT_REDRAW;
	case KEY_PGUP: case 21:          /*@ PgUp / Ctrl-U (@0x403922): back over a screen's rows (rows - 2), else line 0 */
		for (s = *top - 1; ; s--) {
			if (s < 1) { *top = 0; break; }
			if (!tty_shown(s)) continue;
			budget -= tty_rows_of(s, cols);
			if (budget < 1) { *top = s; break; }
		}
		return ACT_REDRAW;
	case KEY_PGDN: case 4:           /*@ PgDn / Ctrl-D (@0x4038a2): forward over a screen's rows; nothing if the page's
	                                  * last line comes first */
		for (s = *top + 1; s < nlines - 1; s++) {
			if (!tty_shown(s)) continue;
			budget -= tty_rows_of(s, cols);
			if (budget < 1) { *top = s; break; }
		}
		return ACT_REDRAW;
	case KEY_HOME:                   /*@ Home (@0x4037b8): the first shown line */
		*top = tty_first_shown(nlines);
		return ACT_REDRAW;
	case KEY_END:                    /*@ End (@0x40363c): from the last line back, the line where a screen's rows run out;
	                                  * nothing if the whole page fits */
		for (s = nlines - 1; s >= 0; s--) {
			if (!tty_shown(s)) continue;
			if (budget < 1) { *top = s; break; }
			budget -= tty_rows_of(s, cols);
			if (budget < 1) { *top = s; break; }
		}
		return ACT_REDRAW;
	case 10:                         /* Enter: drop the pending group-key prefix */
		*pending = 0;
		return ACT_REDRAW;
	case 0:                          /* an ESC sequence the reader does not know: a redraw (ui_process_key returns 1) */
		return ACT_REDRAW;
	case 23:                         /* Ctrl-W: save current page (handled by the caller) */
		return 'w';
	case 1:                          /* Ctrl-A: save all pages (handled by the caller) */
		return 'a';
	case '?': case 8:                /* '?' / Ctrl-H: Help (byte 8: TOP-UI-CTRLH-HELP, the legend's promise) */
		*cur = -1; *pending = 0;
		return ACT_REFETCH;
	case '/':                        /* filter entry (handled by the caller) */
		return '/';
	default:
		break;
	}
	/*@ a key the switch does not know goes to the tool's own keys first (the vendor's default arm @0x403b50: the hook,
	 * and only when it returns nonzero the group-key lookup). Handled = no redraw (ui_process_key returns 0). */
#ifndef TOP_MUTANT_NO_CUSTOM_KEY
	if (c->custom_key && c->custom_key(c, key) == 0)
		return ACT_NONE;
#endif  /* MUTANT: the tool's keys never asked -> vexd gtop.keys.mutant_caught */ /*@ W917 */
	if (key < 0 || key > 255)
		return ACT_NONE;
	/* a group key: resolve against the table, honouring a pending c/l/p/t prefix (vendor 0x404510); each group keeps its
	 * own top line (the vendor's per-group state) */
	char k = (char)key;
	if (*pending) {
		for (int i = 0; i < c->ngroups; i++)
			if ((u32)(unsigned char)*pending == c->groups[i].prefix &&
			    (u32)(unsigned char)k == c->groups[i].key) {
				*cur = i; *pending = 0;
				return ACT_REFETCH;
			}
		*pending = 0;           /* no match under the prefix: drop it and retry k as a fresh key below */
	}
	for (int i = 0; i < c->ngroups; i++)
		if (c->groups[i].prefix == 0 && (u32)(unsigned char)k == c->groups[i].key) {
			*cur = i; *pending = 0;
			return ACT_REFETCH;
		}
	for (int i = 0; i < c->ngroups; i++)
		if ((u32)(unsigned char)k == c->groups[i].prefix) {
			*pending = k;   /* a prefix key: wait for the second key */
			return ACT_NONE;
		}
	return ACT_NONE;            /* unknown key: ignore (vendor does nothing) */
}

/*@ console_addstr @0x40429c: the text in screen-width chunks, a '\n' between two chunks (none after the last) */
static void tty_addstr(int cols, const char *t)
{
	size_t n = strlen(t), w = cols > 0 ? (size_t)cols : 120u;
	while (n) {
		size_t k = n < w ? n : w;
		io_write_all(1, t, k);
		t += k;
		n -= k;
		if (n)
			io_write_all(1, "\n", 1);
	}
}

static void tty_move_last_row(int rows)
{
	char m[24];
	strbuf sb;
	sb_init(&sb, m, sizeof m);
	sb_printf(&sb, "\x1b[%d;1H", rows);
	io_write_all(1, sb_str(&sb), sb.len);
}

static void tty_clear(void) { io_write_all(1, "\x1b[2J", 4); }

/*@ notify @0x403234: the message on the last row, the rest of the row cleared, and a key read and dropped */
static void tty_notify(int rows, int cols, const char *msg)
{
	tty_move_last_row(rows);
	tty_addstr(cols, msg);
	io_write_all(1, "\x1b[K", 3);
	(void)tty_getkey();
}

/*@ Ctrl-W / Ctrl-A (vendor @0x4039ae / @0x403a58; top.h's header bullets): the file, then the message, a key, a clear. */
static void tty_save(const struct top_ctx *c, int cur, int all, int rows, int cols)
{
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	unsigned long sec = (unsigned long)ts.tv_sec, usec = (unsigned long)(ts.tv_nsec / 1000);
	const char *nm = (cur < 0) ? "Help" : c->groups[cur].name;
	char path[192], msg[320];
	strbuf sb;
	sb_init(&sb, path, sizeof path);
	if (all)
		sb_printf(&sb, "/tmp/%lu_%lu.txt", sec, usec);
	else
		sb_printf(&sb, "/tmp/%lu_%lu_%s.txt", sec, usec, nm);
	if (all) {
		tty_clear();
		tty_move_last_row(rows);
		tty_addstr(cols, "Fetching all counters...");
	}
	int fd = sb_ok(&sb) ? open(sb_str(&sb), O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
	if (fd < 0) fd = -errno;
	if (fd >= 0) {
		if (all) {
			top_dump_all(c, fd);
		} else {
			/* table_write over what the page already holds: "Page: <name>" and the rows, no new fetch */
			char hdr[256];
			strbuf hb;
			sb_init(&hb, hdr, sizeof hdr);
			sb_printf(&hb, "Page: %s\n", nm);
			io_write_all(fd, sb_str(&hb), hb.len);
			if (g_tty_body && g_tty_body_len)
				io_write_all(fd, g_tty_body, g_tty_body_len);
		}
		close(fd);
	}
	sb_init(&sb, msg, sizeof msg);
	sb_printf(&sb, fd >= 0 ? "Saved to '%s'. Press any key to continue..." : "Can't save counters to '%s'. Press any key to continue...",
		  path);
	tty_clear();
	tty_notify(rows, cols, sb_str(&sb));
	tty_clear();
	/* the caller redraws the page it holds (TOP-UI-SAVEALL-REDRAW: the vendor's table is stale here after Ctrl-A) */
}

/*@ the '/' filter (@0x403656): edits the CURRENT filter in place; ends on Enter / Ctrl-D */
static void tty_read_filter(int rows, int cols, char *buf)
{
	io_write_all(1, "\x1b[?25h", 6);                       /* curs_set(1) */
	for (;;) {
		u32 n = (u32)strlen(buf);
		tty_move_last_row(rows);
		tty_addstr(cols, "/");
		tty_addstr(cols, buf);
		io_write_all(1, "\x1b[K", 3);
		while (io_poll_one(0, POLLIN, (u64)-1) <= 0)
			;
		int k = tty_getkey();
		if (k < 0 || k == 10 || k == 4 || k == 13)
			break;
		if (k == 8 || k == 127) {
			if (n)
				buf[n - 1] = 0;
		} else if (k >= 32 && k < 127 && n + 1 < TTY_FILTER_CAP) {   /* TOP-UI-FILTER-BOUND: the vendor has no bound */
			buf[n] = (char)k;
			buf[n + 1] = 0;
		}
	}
	io_write_all(1, "\x1b[?25l", 6);                       /* curs_set(0) */
}

/* the interactive loop (vendor 0x4045a8). start_group = the -g index, or -1 for the Help page. */
static int top_interactive(struct top_ctx *c, int start_group)
{
	int rows, cols;
	tty_get_size(&rows, &cols);
	tty_set_cbreak();
	tty_sigsetup();
	io_write_all(1, "\x1b[?25l", 6);                        /* hide cursor */

	int scratch = open("/tmp/.omng_top_frame", O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (scratch < 0) scratch = -errno;
	if (scratch >= 0)
		unlink("/tmp/.omng_top_frame");               /* anonymous scratch: no file left behind */

	int cur = start_group;
	char pending = 0;
	static int tops[1u + 256u];                  /* each group's top line (index cur + 1; the vendor's per-group state) */
	int nlines = 0;
	if (c->ngroups > 256)
		return 1;

	for (;;) {
		if (g_tty_winch) { g_tty_winch = 0; tty_get_size(&rows, &cols); }
		top_select(c, cur);             /* a group key changed the page: leave / enter hooks (ui_process_key's cnt_select) */

		/* a failed activity check keeps the previous page and draws nothing (the vendor's ui_redraw returns) */
		int got = (scratch >= 0) ? tty_capture_body(c, cur, scratch) : 0;
		if (got >= 0)
			nlines = got;
		int *top = &tops[cur + 1];

		u64 fetch_start = mono_ms();
		u64 deadline = fetch_start + (c->delay_ms ? c->delay_ms : 1000u);
		if (got >= 0)
			tty_draw(c, cur, nlines, *top, rows, cols, 0);

		int refetch = 0;
		while (!refetch) {
			u64 now = mono_ms();
			if (now >= deadline) { refetch = 1; break; }       /* delay elapsed: re-fetch + redraw */
			u64 step = now + 100; if (step > deadline) step = deadline;
			int r = io_poll_one(0, POLLIN, step);
			if (r <= 0)
				continue;                                   /* timeout/EINTR: keep waiting */
			int key = tty_getkey();
			if (key < 0) { refetch = 1; break; }
			int pct = (int)((mono_ms() - fetch_start) * 100u / (c->delay_ms ? c->delay_ms : 1000u));
			if (pct > 99) pct = 99;
			int act = tty_dispatch(c, key, &cur, top, &pending, nlines, rows, cols);
			if (act == ACT_QUIT)
				goto done;
			if (act == ACT_REFETCH) { refetch = 1; break; }
			if (act == '/') {
				/* the new top: the nearest shown line above the old top, else the first shown one */
				tty_read_filter(rows, cols, g_tty_filter);
				int s = tty_prev_shown(*top);
				*top = s >= 0 ? s : tty_first_shown(nlines);
				tty_draw(c, cur, nlines, *top, rows, cols, pct);
				continue;
			}
			if (act == 'w' || act == 'a') {
				tty_save(c, cur, act == 'a', rows, cols);
				tty_draw(c, cur, nlines, *top, rows, cols, pct);
				continue;
			}
			if (act == ACT_REDRAW)
				tty_draw(c, cur, nlines, *top, rows, cols, pct);
		}
	}
done:
	/*@ show the cursor and leave two lines, as the vendor does (DATA, W858: its pty capture ends "ESC[?25h\r\n\r\n").
	 * Until W858 this wrote "ESC[?25hESC[0m" with a literal length of 9: an "ESC[0" cut short (the terminal took the
	 * shell prompt's first byte as the end of that sequence) and no newline (the prompt landed on the status line). */
	static const char bye[] = "\x1b[?25h\n\n";
	io_write_all(1, bye, sizeof bye - 1);
	tty_restore_termios();
	if (g_tty_body)
		munmap((void *)g_tty_body, g_tty_body_len);
	if (scratch >= 0)
		close(scratch);
	return 0;
}

int top_main(struct top_ctx *c, int argc, char **argv)
{
	const char *prog = top_basename(argv[0]);
	int batch = 0, group = -1;

	if (!c->delay_ms)
		c->delay_ms = 1000;             /* vendor top_init default; -d/--delay overrides (DATA) */

	/* the options are read BEFORE the device is opened (the vendor opened it first — gtop's CAPABILITY ioctl was
	 * issued even for -h/-v — so `otop --help` needed a driver); -h/-v exit at once, a usage error exits 2 naming it */ /*@ W855 */
	for (int i = 1; i < argc; i++) {
		char *a = argv[i];
		const char *val;
		if (a[0] != '-' || a[1] == 0)
			continue;                       /* a positional word (getopt permutes it away): ignored by top */
		if (a[1] == '-') {                      /* long option */
			char *n = a + 2;
			char *eq;
			if (n[0] == 0)
				break;                  /* "--" ends options */
			eq = n;
			while (*eq && *eq != '=')
				eq++;
			if (top_long_is(n, "help")) { top_usage(c, prog); return 0; }
			if (top_long_is(n, "version")) { top_version(c, prog); return 0; }
			if (top_long_is(n, "batch")) { batch = 1; continue; }
			if (top_long_is(n, "delay") || top_long_is(n, "group") || top_long_is(n, "remote-ip")) {
				if (*eq == '=')
					val = eq + 1;
				else if (i + 1 < argc)
					val = argv[++i];
				else
					return top_bad(c, prog, "this option needs a value:", a);
				if (top_long_is(n, "delay")) {
					if (top_atoi(val) == 0) return top_bad(c, prog, "--delay takes milliseconds 1 or more, not", val);
					c->delay_ms = (u32)top_atoi(val);
				} else if (top_long_is(n, "group")) {
					group = top_select_group(c, val);
					if (group < 0) return top_bad(c, prog, "no such group:", val);
				} else {
					/* --remote-ip: the vendor's main switch has no case for it (it exited 0, doing nothing) */
					return top_bad(c, prog, "a remote device is not supported here:", a);
				}
				continue;
			}
			return top_bad(c, prog, "unknown option", a);
		}
		/* short cluster */
		for (char *p = a + 1; *p; p++) {
			char o = *p;
			if (o == 'h') { top_usage(c, prog); return 0; }
			if (o == 'v') { top_version(c, prog); return 0; }
			if (o == 'b') { batch = 1; continue; }
			if (o == 'd' || o == 'g' || o == 'r') {
				char opt[3] = { '-', o, 0 };
				if (p[1])
					val = p + 1;            /* attached: -gX */
				else if (i + 1 < argc)
					val = argv[++i];        /* separate: -g X */
				else
					return top_bad(c, prog, "this option needs a value:", opt);
				if (o == 'd') {
					if (top_atoi(val) == 0) return top_bad(c, prog, "-d takes milliseconds 1 or more, not", val);
					c->delay_ms = (u32)top_atoi(val);
				} else if (o == 'g') {
					group = top_select_group(c, val);
					if (group < 0) return top_bad(c, prog, "no such group:", val);
				} else {
					return top_bad(c, prog, "a remote device is not supported here:", opt);
				}
				break;                          /* the option argument consumed the rest of the cluster */
			}
			{
				char opt[3] = { '-', o, 0 };
				return top_bad(c, prog, "unknown option", opt);
			}
		}
	}

	/* the device (and gtop's CAPABILITY ioctl) after the options; it prints its own failure message */
	if (top_device_open(c) < 0)
		return 1;
	top_select(c, group);                   /* the -g group's on_enter (the vendor: while parsing -g, the device open) */

	if (batch)
		top_batch(c, group);
	else
		top_interactive(c, group);      /* the live tty UI; group==-1 -> the Help page */ /*@ W761 §12.5 */

	/*@ leave the page before its descriptor closes: gtop's FW perfmeter sampler thread is joined here (W1433 AU4, APP-04 — the
	 * vendor never leaves at exit, so its thread still issued ioctls on the closed descriptor until the process ended) */
	top_select(c, -1);
	if (c->fd >= 0)
		close(c->fd);
	return 0;
}
