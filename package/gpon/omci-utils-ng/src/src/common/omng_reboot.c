/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_reboot.c — the ONE way an omci-utils-ng program reboots the unit. The sequence and why each step
 * is there: omng_reboot.h. Linked by monitor, config_onu, unit_env and the applet `omng reboot_unit` (one copy in omng:
 * src/omng/tool.mk OMNG_SHARED).
 *
 * TEST BUILDS ONLY (-DOMNG_REBOOT_TEST_HOOKS, never in a shipped program): the two programs are run as $OMNG_REBOOT_BIN/ubus
 * and $OMNG_REBOOT_BIN/reboot and the trigger is $OMNG_REBOOT_SYSRQ; with either variable unset that step is SKIPPED (logged),
 * so a test build run outside a chroot can never reach the host's own `reboot` or /proc/sysrq-trigger; the line leave (step 2c)
 * reads omcid's identity document (persona.json) from $OMNG_REBOOT_PERSONA_DOC, and with it unset the leave is SKIPPED (logged)
 * too. */ /*@ TASKS #543, W637 */
#include "base/base.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <syslog.h>
#include <sys/wait.h>
#include "omng_reboot.h"
#include "omng_paths.h"

#define SYSRQ_TRIGGER "/proc/sysrq-trigger"
#define KMSG "/dev/kmsg"

static void say(int sev, const char *who, const char *fmt, ...) ATTR_PRINTF(3, 4);
static void say(int sev, const char *who, const char *fmt, ...)
{
	char m[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(m, sizeof m, fmt, ap);
	va_end(ap);
	slog(LOG_DAEMON | sev, "%s: %s", who, m);
}

#ifdef OMNG_REBOOT_TEST_HOOKS
static bool prog(const char *name, char *out, u32 cap)
{
	const char *d = getenv("OMNG_REBOOT_BIN");
	if (!d || d[0] != '/') return false;
	return snprintf(out, cap, "%s/%s", d, name) < (int)cap;   /* a cut path is refused, never run */ /*@ W753 */
}
static const char *trigger(void) { return getenv("OMNG_REBOOT_SYSRQ"); }
static const char *kmsg(void) { return getenv("OMNG_REBOOT_KMSG"); }
#else
static bool prog(const char *name, char *out, u32 cap) { strlcpy(out, name, cap); return true; }
static const char *trigger(void) { return SYSRQ_TRIGGER; }
static const char *kmsg(void) { return KMSG; }
#endif

/*@ How long a program this sequence runs (ubus, reboot) may take: WALL-CLOCK seconds, never tick_ms-scaled. tick_ms is the
 * length of one second of THIS sequence's own waits (the delay, the sysrq-b grace): 1000 in every shipped caller, shorter
 * only on the monitor's fast sandbox clock — and a fake clock speeds up our sleeps, never the programs we start. W808
 * (r658's bless): at the monitor sandbox's 20-ms tick the 10-s ubus bound was 200 ms of real time, so a stub `ubus` that
 * answered later on a loaded host read as "could not stop procd's watchdog feeding (ubus: -145)" — ETIMEDOUT. On the unit
 * (tick 1000) the bounds are what they always were. */
static int child_ms(u32 s) { return (int)(s * 1000u); }

/* step 4: 1 = procd answered "stopped", 0 = it answered something else (offline: no watchdog open), -1 = no answer */
static int watchdog_stop(const char *who)
{
	char p[160], out[512];
	if (!prog("ubus", p, sizeof p)) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_BIN (or its path does not fit)"); return -1; }
	char t[8];
	snprintf(t, sizeof t, "%u", OMNG_REBOOT_UBUS_TIMEOUT_S);
	const char *argv[] = { p, "-t", t, "call", "system", "watchdog", "{\"stop\":true}", NULL };
	int st = 0;
	long n = proc_capture(argv, out, sizeof out, child_ms(OMNG_REBOOT_UBUS_TIMEOUT_S + 5), &st);
	if (n < 0 && n != -ENOBUFS) {
		say(LOG_ERR, who, "reboot: could not stop procd's watchdog feeding (ubus: %d); relying on reboot and sysrq-b", (int)n);
		return -1;
	}
	if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		say(LOG_ERR, who, "reboot: could not stop procd's watchdog feeding (ubus exit %d); relying on reboot and sysrq-b",
		    WIFEXITED(st) ? WEXITSTATUS(st) : -1);
		return -1;
	}
	if (strstr(out, "\"stopped\"")) {
		say(LOG_NOTICE, who, "reboot: watchdog feeding stopped; the hardware resets the board within its timeout");
		return 1;
	}
	say(LOG_ERR, who, "reboot: procd's watchdog is not running (%s); relying on reboot and sysrq-b",
	    strstr(out, "\"offline\"") ? "offline" : "no status");
	return 0;
}

static void clean_reboot(const char *who)
{
	char p[160];
	if (!prog("reboot", p, sizeof p)) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_BIN (or its path does not fit)"); return; }
	const char *argv[] = { p, NULL };                    /* busybox: sync + kill(1, SIGTERM) -> procd's orderly shutdown */
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int pid = proc_spawn(argv, NULL, &io, NULL);
	int r = pid < 0 ? pid : proc_wait(pid, child_ms(30));
	if (r < 0 || !WIFEXITED(r) || WEXITSTATUS(r) != 0)
		say(LOG_ERR, who, "reboot: `reboot` failed (%d)", r < 0 ? r : WIFEXITED(r) ? WEXITSTATUS(r) : -1);
}

static int sysrq_b(const char *who)
{
	const char *t = trigger();
	if (!t || !*t) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_SYSRQ"); return -ENOENT; }
	int fd = open(t, O_WRONLY | O_CLOEXEC, 0);  /* never O_CREAT: a missing trigger is an error, not a file */
	if (fd < 0) return -errno;
	long w = write(fd, "b", 1);
	if (w < 0) w = -errno;
	close(fd);
	return w == 1 ? 0 : w < 0 ? (int)w : -EIO;
}

/* step 2b: the requester in the KERNEL log. Only the kernel log survives a reboot (the previous boot's console
 * is kept in pstore, and the logger's BUILD.txt carries it), so after an unexplained reboot this line is what names who asked:
 * "omci-ng: reboot requested by <who>: <why>" at priority notice (5; the console prints every level: ignore_loglevel). Syslog
 * (the line above it) is lost with the reboot. O_APPEND: on the unit a no-op (a character device), in a sandbox whose dev/kmsg
 * is a regular file the monitor also reads, the line goes after its records instead of over them. A failure is logged, never
 * a reason to stop: the reboot matters more than its note. */ /*@ TASKS #661, W937 */
static void kmsg_put(const char *who, char *m, int n, const char *what)
{
	const char *k = kmsg();
	if (!k || !*k) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_KMSG"); return; }
	if (n < 0) return;
	if (n >= 256) n = 255;                              /* a cut reason still ends its record (below) */
	for (int i = 3; i < n - 1; i++)                     /* one record: a control character in who / why is a space */
		if ((unsigned char)m[i] < 0x20 || m[i] == 0x7f) m[i] = ' ';
	m[n - 1] = '\n';
	int fd = open(k, O_WRONLY | O_APPEND | O_CLOEXEC, 0);  /* never O_CREAT: a missing /dev/kmsg is an error, not a file */
	long w = fd < 0 ? -errno : write(fd, m, (size_t)n);
	if (w < 0 && fd >= 0) w = -errno;
	if (fd >= 0) close(fd);
	if (w != n) say(LOG_ERR, who, "reboot: the %s could not be written to the kernel log (%ld)", what, w);
}

static void kmsg_note(const char *who, const char *why)
{
	char m[256];
	int n = snprintf(m, sizeof m, "<5>omci-ng: reboot requested by %s: %s\n", who, why && *why ? why : "no reason given");
	kmsg_put(who, m, n, "requester");
}

/* A clean reboot ends in the driver's own goodbye to the OLT; sysrq-b does not come by there. In a program of its own: a driver
 * that hangs must not keep the reset from happening. */
static void goodbye(const char *who)
{
	char p[160];
	if (!prog("sh", p, sizeof p)) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_BIN (or its path does not fit)"); return; }
	const char *argv[] = { p, "-c", "echo now > " OMNG_GOODBYE_PARAM, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int pid = proc_spawn(argv, NULL, &io, NULL);
	int r = pid < 0 ? pid : proc_wait(pid, child_ms(OMNG_REBOOT_GOODBYE_S));
	if (r < 0) say(LOG_ERR, who, "reboot: the OLT could not be told (%d)", r);
}

void omng_reboot_run(const char *who, const char *why, u32 delay_s, u32 tick_ms)
{
	if (!tick_ms) tick_ms = 1000;
	for (u32 i = 0; i < delay_s; i++) mono_sleep_ms(tick_ms);   /* per second: delay_s * tick_ms would overflow a u32 */
	say(LOG_NOTICE, who, "rebooting (%s)", why);
	kmsg_note(who, why);                                  /* step 2b */
	sync();
	watchdog_stop(who);                                   /* step 4 (test-reboot's mutant m1 deletes this line) */
	clean_reboot(who);                                    /* step 5 */
	mono_sleep_ms(OMNG_REBOOT_SYSRQ_AFTER_S * tick_ms);
	say(LOG_ERR, who, "reboot: the clean reboot did not complete within %u s: sysrq-b", OMNG_REBOOT_SYSRQ_AFTER_S);
	sync();
	goodbye(who);
	int r = -ENOENT;
	r = sysrq_b(who);                                     /* step 7 (mutant m2 deletes this line) */
	if (r) say(LOG_ERR, who, "reboot: sysrq-b failed (%d); only the hardware watchdog is left", r);
	mono_sleep_ms(5 * tick_ms);                            /* sysrq-b does not return on the unit */
	say(LOG_ERR, who, "reboot: the unit is still up after sysrq-b");
}

/* the detached process: own session, no inherited fd (the caller's pipes, locks, sockets), stdio on /dev/null, every
 * signal at its default except SIGHUP (ignored) and nothing blocked */
static void detach(void)
{
	slog_close();
	for (int fd = 0; fd < 1024; fd++) close(fd);
	int n = open("/dev/null", O_RDWR, 0);
	if (n == 0) { dup2(0, 1); dup2(0, 2); }
	setsid();
	for (int s = 1; s < 32; s++)                          /* SIGKILL / SIGSTOP (MIPS 9 / 23) refuse it: harmless */
		signal(s, s == SIGHUP ? SIG_IGN : SIG_DFL);
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
}

/*@ A FORK, deliberately (tools/no_fork_check.py LEDGER, W1038): the child runs OUR sequence, no program is started by it; every
 * caller is single-threaded (a threaded one — the EEPROM monitor inside omci_ngd — spawns `omng reboot_unit` instead, which comes
 * here in its own one-shot process), and the one resident caller, the monitor, calls it as its last act: the unit goes down
 * within the watchdog's 25-30 s, so the copy-on-write class of the live PON drops cannot matter, and a recovery reboot that
 * forks needs no file from the flash (an exec would). The double fork makes init the reset process's parent. */
int omng_reboot_start(const char *who, const char *why, u32 delay_s, u32 tick_ms)
{
	char w[48], y[160];                                   /* copies: the child must not depend on the caller's memory */
	strlcpy(w, who ? who : "omng", sizeof w);
	strlcpy(y, why ? why : "", sizeof y);
	int pid = fork();
	if (pid < 0) return -errno;
	if (pid == 0) {                                       /* intermediate: exits at once, so the reset process is init's */
		int gc = fork();
		if (gc == 0) {
			detach();
			omng_reboot_run(w, y, delay_s, tick_ms);
			_exit(1);
		}
		_exit(gc < 0 ? 1 : 0);
	}
	int st = proc_wait(pid, 10000);
	if (st < 0) return st;
	return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -EAGAIN;
}
