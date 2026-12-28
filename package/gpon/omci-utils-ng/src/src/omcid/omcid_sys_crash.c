/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_sys_crash.c — a crash inside OUR omcid FAILS FAST, with evidence (W756), and the omcid after it cycles the PON line
 * (V13 (a)). TASKS #632 step 3 (W830): moved VERBATIM out of lib_hook's src/omci_io/omio_crash.c — built there with OMIO_INPROC +
 * OMIO_FAILFAST for our omcid since TASKS #608 — when src/omci_io/ was deleted; the .so's half (the signal() / sigaction()
 * exports that interposed the VENDOR omcid's handlers, the dlsym lookups) went with lib_hook.so. Our omcid installs no handler
 * for the five crash signals itself, so nothing is interposed or recorded: omio_crash_init() — from omio_init(), first thing in
 * omcid's main (omcid_sys_hook.c) — installs OUR handler with sigaction, and omio_start_cycle (omcid's main, after its
 * options, before it opens a device) runs the line cycle. Its lines start `omcid: ` (W906, #658: `lib_hook: ` until then — the
 * library is gone; no program parses the prefix, the crash test's grammar moved with it); the driver's CLI ioctl is a plain
 * ioctl (not an OMCI id: never routed through the hook).
 *
 * WHY (port_scoping/a4_specs/W755 §2, W756 §1): stock2's omcid registers signal(SIGSEGV, 0x403bb1), a handler that fprintf's
 * one line and then sleep(10000)s. A thread that faults inside malloc/realloc therefore parks for ever HOLDING uClibc's single
 * __malloc_lock: every other omcid thread that allocates blocks behind it, and omcid is alive but deaf until something outside
 * restarts it (the live unit, 2026-10-09: ~3 minutes, the monitor's FIFO-overflow backstop).
 *
 * OUR HANDLER (failfast): strictly async-signal-safe — system calls (musl's async-signal-safe functions) and our own pure code
 * only: no allocation, no stdio, no lock. It writes ONE line on fd 2 (omcid's stderr: procd's log, omcid.sh `stderr 1`):
 *   omcid: fatal signal 11 (SIGSEGV) code 1 addr 0x00000000 pc 0x… (omcid+0x…) ra 0x… (libc.so+0x…) sp 0x…
 *             tid N pid N; dying by the signal
 * (lib_hook.so's line also named the vendor program's own handler — "the program's handler 0x00403bb1 not run" — which its
 * interposed signal() had recorded; omcid installs none, so that clause went with the library: W906)
 * (pc and ra mapped through /proc/self/maps: name + file offset, `?` when no mapping holds them; a signal another process sent
 * — si_code <= 0 — names the sender instead of an address), the same text (after `mono_s=<CLOCK_MONOTONIC s>`) into
 * OMIO_CRASH_PATH, then SIG_DFL + re-raise: the process dies BY THAT SIGNAL (procd respawns it; a core if a core limit is set).
 * Two threads crashing at once: the second waits at most ~1 s for the first to end the process, then ends it itself — never
 * parked. A fault inside the handler itself meets the signal blocked and the kernel kills the process with it (force_sig).
 *
 * THE RESPAWN (W756 §4): a fresh omcid at O5 is never provisioned by the OLT unless the ONU re-activates (config_onu.c
 * omcid_restart_run, TASKS #494: "O5, but no internet"). config_onu's restart therefore cycles the PON line between the old
 * omcid's exit and the new one's start; procd's respawn does not. So omio_crash_init(), in the NEXT omcid (before its main —
 * the old one is gone: procd reaps before it respawns), consumes the crash marker and does what config_onu does at that point:
 * if the line is enabled (`onuleg`), the line off — omng_line_leave, the one deliberate leave of the line (FIO_ONU_LINE_ENABLE_SET
 * 0 read back; no Dying_Gasp: a re-registration never sends one, TASKS #688 / W1107) — 200 ms,
 * `onules 1` through the driver's CLI ioctl, one log line. Not when config_onu began a restart within OMIO_CRASH_RESTART_SLACK_S of the crash (it cycles the line itself:
 * TASKS #584's crash of a DYING omcid), nor when the line is off or unreadable (config_onu leaves those alone too).
 *
 * The source marker for DEVIATIONS.md §G: OMIO-FAILFAST. Tests: src/omcid/hooktest/crash_inproc.py (make test-omcid-hook-crash):
 * the static fake AND the real omcid.
 */
#define _GNU_SOURCE            /* gettid */
#include "omcid_hook.h"
#include "base/base.h"
#include "str/str.h"
#include "gpon/gpon.h"
#include "../common/omng_line.h"   /* the cycle's off half is the one leave of the line */ /*@ TASKS #688 */
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>

#define CLI_IOCTL ioctl          /* in-process: the driver (cli() tests the sign only) */

/* ---- the kernel's context (MIPS o32), from linux-6.12.94 arch/mips/include/uapi/asm/ — offsets MEASURED with the cross gcc
 * over those headers: struct ucontext {uc_mcontext 24}, struct sigcontext {sc_pc 8 (u64), sc_regs 16 (u64 ×
 * 32)} ⇒ pc at 32, sp ($29) at 272, ra ($31) at 288 of the ucontext the kernel hands an SA_SIGINFO handler (musl
 * passes it through unchanged). The siginfo is musl's siginfo_t (si_addr of a fault and si_pid of a sender share
 * offset 12; MIPS swaps si_code and si_errno, which musl's MIPS header follows). ----
 * the handler's system calls are musl's (sigaction, read, write, open, access, rename, clock_gettime,
 * nanosleep, getpid, gettid, sigprocmask, _exit; tgkill through syscall()) — every one async-signal-safe, none locks or
 * allocates. Until then they were raw o32 syscalls (rt_mips.h), a remnant of lib_hook.so, which ran inside the vendor's
 * uClibc omcid; and the raw sigaction hid our handler from musl's table, which posix_spawn resets in a child. */ /*@ W756 §3; TASKS #608 (2), W833 */
#define UC_PC 32u
#define UC_SP 272u
#define UC_RA 288u

#define OMIO_CRASH_PATH    "/var/run/omci-ng/omcid_crash"
#define OMIO_CRASH_LAST    "/var/run/omci-ng/omcid_crash.last"
/* config_onu.c OMCID_MARKER ("mono_s=<CLOCK_MONOTONIC s>\n", written before it stops omcid) and OMCID_EXIT_WAIT_MS (15 s:
 * procd's SIGTERM, its SIGKILL 5 s later, a margin): a crash within this many seconds AFTER that marker is a dying omcid's */
#define OMIO_RESTART_MARKER "/var/run/omci-ng/omcid_restart"
#define OMIO_CRASH_RESTART_SLACK_S 20
#define OMIO_REREG_GAP_MS 200      /* config_onu.c: "the OLT misses the ONU's bursts (LOSi takes < 1 ms)" */
#define OMIO_START_DOC "/var/run/omci-ng/omcid.json"   /* omcid's status document: an omcid ran in this boot */

/* the crash set */ /*@ W756 §2 */
static const u8 crash_sig[] = { 11, 10, 4, 8, 6 };
static const char *const crash_name[] = { "SIGSEGV", "SIGBUS", "SIGILL", "SIGFPE", "SIGABRT" };
#define NCRASH (sizeof crash_sig / sizeof crash_sig[0])


static int crash_index(int sig)
{
	u32 i;
	for (i = 0; i < NCRASH; i++)
		if (crash_sig[i] == (u32)sig) return (int)i;
	return -1;
}



/* ---- the line (async-signal-safe: our own formatting into a static buffer) ---- */
struct sb { char *p; u32 n, cap; };
static void put(struct sb *b, const char *s)
{
	while (*s && b->n + 1u < b->cap) b->p[b->n++] = *s++;
}
static void putn(struct sb *b, const char *s, u32 len)
{
	while (len-- && *s && b->n + 1u < b->cap) b->p[b->n++] = *s++;
}
static void putx(struct sb *b, u32 v)
{
	char t[11];
	int i;
	t[0] = '0';
	t[1] = 'x';
	for (i = 0; i < 8; i++) t[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15u];
	t[10] = 0;
	put(b, t);
}
static void putxs(struct sb *b, u32 v)            /* 0x without leading zeros (an offset) */
{
	char t[11];
	int i = 10, k;
	t[10] = 0;
	do t[--i] = "0123456789abcdef"[v & 15u]; while ((v >>= 4) && i > 2);
	t[--i] = 'x';
	t[--i] = '0';
	for (k = 0; t[i + k]; k++) t[k] = t[i + k];
	t[k] = 0;
	put(b, t);
}
static void putd(struct sb *b, s32 v)
{
	char t[12];
	int i = 11;
	u32 u = v < 0 ? 0u - (u32)v : (u32)v;
	t[11] = 0;
	do t[--i] = (char)('0' + u % 10u); while ((u /= 10u) && i > 1);
	if (v < 0) t[--i] = '-';
	put(b, t + i);
}

/* ---- /proc/self/maps: the mapping holding each address, its name (basename of the path) and the file offset ---- */
struct mres {
	u32 addr;
	u32 off;
	bool found;
	char name[48];
};
static char mbuf[1024];

static bool hexnum(const char **pp, const char *e, u32 *v)
{
	const char *p = *pp;
	u32 x = 0;
	bool any = false;
	while (p < e) {
		char c = *p;
		u32 d;
		if (c >= '0' && c <= '9') d = (u32)(c - '0');
		else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
		else break;
		x = x << 4 | d;
		any = true;
		p++;
	}
	*pp = p;
	*v = x;
	return any;
}

/* one line "start-end perms offset dev inode [path]" */
static void maps_line(const char *s, u32 len, struct mres *r, u32 nr)
{
	const char *p = s, *e = s + len, *name;
	u32 lo, hi, off, i, f;
	if (!hexnum(&p, e, &lo) || p >= e || *p != '-') return;
	p++;
	if (!hexnum(&p, e, &hi)) return;
	for (f = 0; f < 2u; f++) {                         /* past " perms", to the offset */
		while (p < e && *p == ' ') p++;
		if (f == 0) while (p < e && *p != ' ') p++;
	}
	if (!hexnum(&p, e, &off)) return;
	for (f = 0; f < 2u; f++) {                         /* past " dev" and " inode" */
		while (p < e && *p == ' ') p++;
		while (p < e && *p != ' ') p++;
	}
	while (p < e && *p == ' ') p++;
	name = p;
	for (; p < e; p++)
		if (*p == '/') name = p + 1;
	for (i = 0; i < nr; i++) {
		u32 k = 0;
		if (r[i].found || r[i].addr < lo || r[i].addr >= hi) continue;
		r[i].found = true;
		r[i].off = r[i].addr - lo + off;
		while (name + k < e && k + 1u < sizeof r[i].name) {
			r[i].name[k] = name[k];
			k++;
		}
		if (!k) {
			const char *a = "[anon]";
			while (a[k] && k + 1u < sizeof r[i].name) { r[i].name[k] = a[k]; k++; }
		}
		r[i].name[k] = 0;
	}
}

static void maps_lookup(struct mres *r, u32 nr)
{
	int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	u32 len = 0, rounds = 0;
	bool skip = false;                                 /* inside a line longer than the buffer: its tail is dropped */
	if (fd < 0) return;
	while (rounds++ < 4096u) {
		long got = read(fd, mbuf + len, sizeof mbuf - len);
		u32 i, start = 0;
		if (got <= 0) {
			if (len && !skip) maps_line(mbuf, len, r, nr);
			break;
		}
		len += (u32)got;
		for (i = 0; i < len; i++)
			if (mbuf[i] == '\n') {
				if (!skip) maps_line(mbuf + start, i - start, r, nr);
				skip = false;
				start = i + 1;
			}
		if (start == 0 && len == sizeof mbuf) {    /* no newline in a full buffer: the line's head holds what we parse */
			if (!skip) maps_line(mbuf, len, r, nr);
			skip = true;
			len = 0;
			continue;
		}
		for (i = start; i < len; i++) mbuf[i - start] = mbuf[i];
		len -= start;
	}
	close(fd);
}

static void put_where(struct sb *b, const struct mres *m)
{
	put(b, " (");
	if (m->found) {
		put(b, m->name);
		put(b, "+");
		putxs(b, m->off);
	} else {
		put(b, "?");
	}
	put(b, ")");
}

static u32 ucw(const void *uc, u32 off)            /* the low 32 bits of one u64 register slot of the sigcontext */
{
	typedef u64 u64a __attribute__((may_alias));
	return (u32)*(const u64a *)(const void *)((const u8 *)uc + off);
}

static char line[400];
static char mark[440];
static u32 crash_busy;

static u32 mono_now(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
	return (u32)ts.tv_sec;
}

/* dying BY the signal: default disposition, the signal re-sent to this thread, then unblocked (it is blocked while its handler
 * runs) — delivered on the way out of that system call. exit_group only if that ever returned. */
static __attribute__((noreturn)) void die_by(int sig)
{
	sigset_t set;
	sigaction(sig, &(struct sigaction){ .sa_handler = SIG_DFL }, NULL);
	sigemptyset(&set);
	sigaddset(&set, sig);
	syscall(SYS_tgkill, getpid(), gettid(), sig);
	sigprocmask(SIG_UNBLOCK, &set, NULL);
	for (;;) _exit(128 + sig);
}

static void failfast(int sig, siginfo_t *si, void *uc)
{
	int k = crash_index(sig);
	if (__sync_lock_test_and_set(&crash_busy, 1u)) {
		/* another thread is writing its line and ends the process within milliseconds: wait for that, at most ~1 s */
		struct timespec ts = { 0, 20 * 1000 * 1000 };
		u32 i;
		for (i = 0; i < 50u; i++) nanosleep(&ts, NULL);
		die_by(sig);
	}
	struct sb b = { line, 0, sizeof line };
	struct mres m[2];
	u32 pc = uc ? ucw(uc, UC_PC) : 0, ra = uc ? ucw(uc, UC_RA) : 0, sp = uc ? ucw(uc, UC_SP) : 0;
	memset(m, 0, sizeof m);
	m[0].addr = pc & ~1u;                              /* bit 0 = the MIPS16 ISA mode of a MIPS16 epc / return address */
	m[1].addr = ra & ~1u;
	maps_lookup(m, 2);
	put(&b, "omcid: fatal signal ");
	putd(&b, sig);
	put(&b, k >= 0 ? " (" : "");
	put(&b, k >= 0 ? crash_name[k] : "");
	put(&b, k >= 0 ? ")" : "");
	put(&b, " code ");
	putd(&b, si ? si->si_code : 0);
	if (si && si->si_code > 0) {                       /* raised by the kernel: a fault address */
		put(&b, " addr ");
		putx(&b, (u32)(uintptr_t)si->si_addr);
	} else if (si) {                                   /* sent by a process (kill, tgkill, abort's raise) */
		put(&b, " from pid ");
		putd(&b, (s32)si->si_pid);
	}
	put(&b, " pc ");
	putx(&b, pc);
	put_where(&b, &m[0]);
	put(&b, " ra ");
	putx(&b, ra);
	put_where(&b, &m[1]);
	put(&b, " sp ");
	putx(&b, sp);
	put(&b, " tid ");
	putd(&b, (s32)gettid());
	put(&b, " pid ");
	putd(&b, (s32)getpid());
	put(&b, "; dying by the signal\n");
	if (b.n + 1u >= b.cap) line[b.n - 1] = '\n';       /* a truncated line still ends the record */
	(void)!write(2, line, b.n);
	{
		/* the marker the next omcid reads (and keeps as .last): the CLOCK_MONOTONIC second, then the same line */
		struct sb mb = { mark, 0, sizeof mark };
		int fd;
		put(&mb, "mono_s=");
		putd(&mb, (s32)mono_now());
		put(&mb, "\n");
		putn(&mb, line, b.n);
		fd = open(OMIO_CRASH_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
		if (fd < 0) fd = -errno;
		if (fd >= 0) {
			(void)!write(fd, mark, mb.n);
			close(fd);
		}
	}
	die_by(sig);
}

/* ours for crash signal index k (idempotent): every signal blocked while it runs, SA_SIGINFO for the siginfo and the context */
static void install_ours(u32 k)
{
	struct sigaction a;
	memset(&a, 0, sizeof a);
	a.sa_flags = SA_SIGINFO;
	a.sa_sigaction = failfast;
	sigfillset(&a.sa_mask);                            /* musl's: every signal but its own 32-34, which it never raises here */
	(void)sigaction(crash_sig[k], &a, NULL);
}


/* ---- the respawn: re-registration (config_onu.c omcid_restart_run's line cycle, for the omcid procd started after a crash) ---- */
static void say(const char *a, const char *b)
{
	struct sb s = { line, 0, sizeof line };
	put(&s, "omcid: ");
	put(&s, a);
	put(&s, b);
	put(&s, "\n");
	(void)!write(2, line, s.n);
}

static bool mono_of(const char *path, u32 *out)       /* "mono_s=<n>" at the start of the file */
{
	char t[40];
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0);
	if (fd < 0) fd = -errno;
	long n;
	u32 v = 0, i;
	if (fd < 0) return false;
	n = read(fd, t, sizeof t - 1);
	close(fd);
	if (n < 8) return false;
	t[n] = 0;
	if (!str_startswith(t, "mono_s=")) return false;
	for (i = 7; t[i] >= '0' && t[i] <= '9' && i < 17u; i++) v = v * 10u + (u32)(t[i] - '0');
	if (i == 7) return false;
	*out = v;
	return true;
}

/* one driver CLI command, exactly as gpon_cli / config_onu's co_onu_cli: 1 = "errorcode=0", 0 = another reply, -1 = no reply */
static int cli(int fd, char *buf, const char *cmd)
{
	u32 n = (u32)strlen(cmd);
	struct gpon_exchange x;
	memcpy(buf, cmd, n + 1);
	x.error = -1;
	x.length = n;
	x.p_data = buf;
	if (CLI_IOCTL(fd, GPON_FIO_ONU_CLI, &x) < 0 || x.error != 0 || x.length == 0 || x.length > GPON_CLI_BUF) return -1;
	buf[x.length - 1] = 0;
	buf[GPON_CLI_BUF - 1] = 0;
	return str_startswith(buf, "errorcode=0") && !(buf[11] >= '0' && buf[11] <= '9') ? 1 : 0;
}

/* config_onu.c line_state: "onuleg " -> enable=1 / 0, -1 unknown */
static int line_state(int fd, char *buf)
{
	const char *e;
	if (cli(fd, buf, "onuleg ") != 1) return -1;
	e = strstr(buf, "enable=");
	if (!e || e[7] < '0' || e[7] > '9') return -1;
	return e[7] != '0';
}

/*@ TASKS #672 (3): the cycle's off half is THE leave (src/common/omng_line.h omng_line_leave: FIO_ONU_LINE_ENABLE_SET 0, read
 * back), its typed ioctls on this handle; no Dying_Gasp — a re-registration never sends one (TASKS #688, W1107: the line is back
 * within a second). The read and the switch-on stay the driver's CLI (config_onu's commands) */
static int lc_ioctl(void *user, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	if (CLI_IOCTL(*(int *)user, req, &x) < 0) return -errno;
	return x.error;
}


/* the line cycle itself: OMIO_LC_* */
enum { OMIO_LC_CYCLED = 1, OMIO_LC_NOT_ENABLED, OMIO_LC_UNREADABLE, OMIO_LC_NOT_OFF, OMIO_LC_NOT_ON, OMIO_LC_NO_DEV,
       OMIO_LC_NO_MEM };
static int line_cycle(void)
{
	int fd, rc;
	char *buf;
	struct timespec gap = { 0, OMIO_REREG_GAP_MS * 1000 * 1000 };
	fd = open(GPON_ONU_DEV, O_RDWR | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	if (fd < 0) return OMIO_LC_NO_DEV;
	buf = mmap(NULL, GPON_CLI_BUF, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		close(fd);
		return OMIO_LC_NO_MEM;
	}
	int st = line_state(fd, buf);
	if (st != 1) {
		rc = st == 0 ? OMIO_LC_NOT_ENABLED : OMIO_LC_UNREADABLE;
	} else {
		const struct omng_line_ops lo = { lc_ioctl, &fd };
		struct omng_line_res lr;
		(void)omng_line_leave(&lo, &lr);
		bool down = lr.line_asked && lr.line_off, up;
		if (down) nanosleep(&gap, NULL);
		up = cli(fd, buf, "onules 1") == 1;
		if (!up || line_state(fd, buf) != 1) {         /* never leave the ONU off the PON */
			nanosleep(&gap, NULL);
			up = cli(fd, buf, "onules 1") == 1 && line_state(fd, buf) == 1;
		}
		rc = !up ? OMIO_LC_NOT_ON : !down ? OMIO_LC_NOT_OFF : OMIO_LC_CYCLED;
	}
	munmap(buf, GPON_CLI_BUF);
	close(fd);
	return rc;
}

/* the crash case's evidence line for a line_cycle result (the texts crash.py / crash_inproc.py assert) */
static void say_crash(int rc)
{
	switch (rc) {
	case OMIO_LC_NO_DEV:
		say("the previous omcid died by a fatal signal; " GPON_ONU_DEV " cannot be opened: ",
		    "the ONU does not re-register (the OLT may not set this omcid up)");
		break;
	case OMIO_LC_NO_MEM:
		say("the previous omcid died by a fatal signal; no memory for the driver CLI: ", "the ONU does not re-register");
		break;
	case OMIO_LC_NOT_ENABLED:
		say("the previous omcid died by a fatal signal; ", "the PON line is not enabled: left alone");
		break;
	case OMIO_LC_UNREADABLE:
		say("the previous omcid died by a fatal signal; ", "the PON line's state cannot be read: left alone");
		break;
	case OMIO_LC_NOT_ON:
		say("the previous omcid died by a fatal signal; switching the PON line back on FAILED: ", "the ONU is off the PON");
		break;
	case OMIO_LC_NOT_OFF:
		say("the previous omcid died by a fatal signal; the PON line could not be switched off: ",
		    "the ONU does not re-register (the OLT may not set this omcid up)");
		break;
	default:
		say("the previous omcid died by a fatal signal; the PON line was switched off and on before this omcid ",
		    "starts: the ONU re-registers with the OLT, which sets it up again");
		break;
	}
}

/* the crash marker: consumed FIRST (whatever follows, the next start does not take the same crash again). 1 = there was
 * one (*crash_s its mono_s when readable, *crash_t whether it was), 0 = none, -1 = present but not consumable (logged) */
static int crash_consume(u32 *crash_s, bool *crash_t)
{
	if (access(OMIO_CRASH_PATH, F_OK) != 0) return 0;   /* the normal start: no crash before it (1 syscall) */
	*crash_t = mono_of(OMIO_CRASH_PATH, crash_s);
	if (rename(OMIO_CRASH_PATH, OMIO_CRASH_LAST) != 0) {
		say("the previous omcid died by a fatal signal, but its marker cannot be consumed: ",
		    "the PON line is left alone (no re-registration)");
		return -1;
	}
	return 1;
}

/*@ OUR omcid (TASKS #620, DESIGN_NATIVE_CONFIG R6): ANY start that is not the boot's first re-registers by itself — a
 * respawn after a crash as before (W756 §4), and now also a start after an exit (the monitor's process restart of a hung
 * omcid, `/etc/init.d/omcid.sh restart`, a `quit` on the pipe): its MIB starts empty, and an OLT provisions an ONU only
 * when it re-activates on the PON ("O5, but no internet", TASKS #494). Called by omcid's main AFTER its options (so
 * `omcid -h` / `-v` never touch the line or the marker) and BEFORE it opens a device: the line is ON again before the
 * start sequence needs it (LESSONS F.57). Not the first start = omcid's status document (/var/run/omci-ng/omcid.json, RAM,
 * written at every start) exists, or a crash marker was consumed. The boot's first omcid finds the line not enabled
 * (omci_api_start enables it) and is never cycled. No config_onu exception any more: config_onu restarts no omcid since
 * #620. The crash case keeps its evidence line; the plain restart's line is the caller's (omcid_main.c, syslog).
 * Returns OMIO_START_* (omio_hook.h). */
int omio_start_cycle(bool *crashed)
{
	u32 crash_s = 0;
	bool crash_t = false;
	int c = crash_consume(&crash_s, &crash_t);
	if (crashed) *crashed = c != 0;
	if (c < 0) return OMIO_START_MARKER_STUCK;
	if (c == 0 && access(OMIO_START_DOC, F_OK) != 0) return OMIO_START_FIRST;
	int rc = line_cycle();
	if (c == 1) say_crash(rc);
	return rc;
}

void omio_crash_init(void);
void omio_crash_init(void)
{
	u32 k;
	for (k = 0; k < NCRASH; k++)
		install_ours(k);
}
