/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_ngd.c — the companion daemon of OUR omcid. W478, 2026-09-25; TASKS #632 N2.3 (W821, 2026-10-19); N2.7 (W828, 2026-10-20).
 *
 *   omci_ngd              run in the foreground (procd supervises it; never daemonises)
 *   omci_ngd --prepare    create /var/run/omci-ng/ (the directory every omci-ng document lives in), exit. The init script runs
 *                         this synchronously BEFORE procd starts the daemon and omcid. (TASKS #632 N2.6: the OMCI recording is
 *                         omcid's own log; W832: the OMCI counters are omcid's own memory — lib_hook's stats page, which this
 *                         created, is gone.)
 *
 * TASKS #632 N2.7 (DESIGN_N2 §2.9 / §3.8, DESIGN_N1 §7.1): ITS OWN DYNAMIC musl PROGRAM, linking OpenWrt's libubus / libubox
 * (ngd_ubus.c) — out of the static `omng` multicall (a daemon pays the dynamic start once: DESIGN_OMNG_492 §1's reason for one
 * static program holds for the tools exec'd per call, not for this). It is a SUBSCRIBER of omcid's ubus object: its MIB
 * resets and the OLT's identity arrive as notifications.
 *
 * What it does (IMPL_OMCI_NGD.md has the measurements and the difference table):
 *   · omcid as its ubus object `omcid` shows it (ngd_ubus.h): libubus's auto-subscription follows the object (a new object = a
 *     new omcid process: its pid read once from omcid.json); the events — mib.reset (by the OLT), olt.identity (from the OLT) —
 *     feed ngd.json's state / olt (TASKS #672: the five that fed the deleted compatibility engine are not subscribed). The
 *     connection is retried every NGD_UB_RETRY_MS while ubusd is not there; a lost one is shut down and retried.
 *   · the OMCI recording: omcid's own log (/var/run/omci-ng/omci.log, src/common/omci_log.h) — read here, never written:
 *     ngd.json's `trace` section shows its header (present, records written, recording on).
 *   · /var/run/omci-ng/ngd.json (STATUS_SCHEMA.md §7): what it knows of omcid + the OLT-G identity + the recording's header + the
 *     ubus connection, at most every NGD_PUB_MIN_MS and only when its content changed; SIGUSR1 writes it at once. (W1224: the
 *     members whose data moved to omcid or went with the engine are removed, no longer written as constants.)
 *   · driver events (task #452 step 2d): its OWN handles on /dev/onu0 and /dev/optic0 with its own event masks
 *     (ngd_drv.c; omcid's handle, mask and FIFO are untouched — each open() has its own FIFO). ONU FIFO drained at once
 *     on POLLIN (<= NGD_EV_DRAIN_MAX per wake-up), the optic one at most every NGD_EV_OPTIC_MIN_MS (its BOSA servo tick
 *     arrives ~18 times a second). Decoded into bounded rings (ngd_ev.c) and published in
 *     /var/run/omci-ng/events.json with the same rules as ngd.json. A missing device or a failed ioctl = "not
 *     subscribed", one log line, a silent retry every NGD_EV_RETRY_MS.
 *   · the overflow guard (W490 X1): an overflow of OUR ONU handle makes the 7.5.1 driver print the line stock's monitor
 *     reboots on. A separate process (the stall guardian: since W892 the static omng applet ngd_guard, exec'd with the two
 *     handles — before, a fork of this daemon) suspends them when the daemon stops reading; an overflow the daemon sees
 *     pauses the ONU events, and the second one in a boot gives them up.
 *   · the "live" sampler (TASKS #498 phases 1 + 1b, ngd_live.h): /proc, typed getters and oracle-classed CLI verbs on its
 *     OWN device handles, sampled in process — FAST (1 s) while the object's `live` method is called (a page polling rpcd's
 *     live_get), SLOW (60 s) always — into rings the `live` method renders at the call; live_now.json (the newest FAST
 *     sample) and live_inv.json stay files for rpcd's status() and the logger (W900: the tail / ring / SLOW JSONs, their index
 *     and the live.want heartbeat are retired). It runs at the END of a wake-up, after the driver drains. omcid's
 *     mib.reset by the OLT rescans the shapers (W650).
 *   · TASKS #657 C1 + C3 (W895, STATUS_SCHEMA §34): its OWN ubus object `omci_ngd` on the same connection (ngd_ubus.c, ngd_api.c):
 *     `status` / `events` / `inventory` hand out ngd.json / events.json / live_inv.json's text byte for byte with a version,
 *     `live` the samples a caller lacks rendered from the rings at the call (paged; the call is the FAST heartbeat), `publish`
 *     = SIGUSR2; each new entry of events.json's rings is an event. Every file above is still written as before.
 *   · (the engine — E5, W685: ticks of the compatibility engine on events — is deleted, TASKS #672, and its ngd.json object with
 *     it, W1224.)
 *   · TASKS #701 (W1097, ngd_drop.h): THE DROP RECORDER — on every exit from O5 and every drop of the host link, one record of the
 *     rings (the timeline, PLOAM both ways, alarms, link, optic states), omcid's OMCI log and the 5-s / minute samples from 60 s
 *     before to 120 s after, frozen apart from every ring (/var/run/omci-ng/drops.bin, NGD_DROP_N records, the oldest replaced)
 *     and published as drops.json (STATUS_SCHEMA §40). The scan runs after every drained element (a ring cannot lap it); the
 *     OMCI pull and the document come after the drains of a wake-up (W490 X1).
 *
 *   · THE SUPERVISOR (TASKS #657 C6, W933; DESIGN_657 §2 "Consolidation", W885 §7.5): two former daemons run here as MODULES,
 *     each on its own thread with its own state and loop (ngd_mod.h) — the EEPROM monitor (`sfp_i2c -a` until then:
 *     src/sfp_i2c/sfp_daemon.c; it keeps its 1-s DDM deadline whatever this loop does) and ocal's pipe server (src/ocal). They
 *     start right after this daemon's lock (never two monitors); what were their signals are the methods sfp_reload /
 *     sfp_debug / sfp_peek of the object (SIGHUP / SIGUSR1 / SIGUSR2 to the old process), this daemon's SIGTERM stops the
 *     monitor first (its pending env saves are flushed, NGD_MOD_STOP_MS; the init script's stop waits for this process to
 *     exit and the shutdown runs it at K05 — W1038), and a monitor that ended is started again after NGD_MOD_RESPAWN_MS,
 *     procd's rule for the old instance (more than NGD_MOD_RESPAWN_MAX ends each within NGD_MOD_RESPAWN_WINDOW_MS: given
 *     up for the boot, logged). ocal has no restart (its procd instance had none): a client's `quit` ends it alone, as it
 *     ended the vendor's ocal process — never this daemon (W1436). A module's detached children are its loop's
 *     to reap — and this loop's while the module is not running (ngd_mod_reap_idle, W1038). Children are reaped by pid (reap()), never
 *     waitpid(-1): a module's own children are its own (the monitor's hand-over and reboot, ocal's fw_setenv).
 *
 * Build variants (tool.mk): the drop-in (absolute paths, NGD_MODULES: the supervisor), and NGD_SANDBOX (tests only), which
 * chdir()s to $OMCI_NGD_ROOT and uses every path relative to it (its ubusd socket ./var/run/ubus/ubus.sock included) and hosts
 * no module (each has its own sandbox on the same module host).
 */
#include "ngd.h"
#include "ngd_ev.h"
#include "ngd_drv.h"
#include "gpon/pon_hal.h"
#include "ngd_live.h"
#include "ngd_ubus.h"              /*@ TASKS #632 N2.7: omcid's events (libubus) */
#include "ngd_api.h"               /*@ TASKS #657 C1 + C3 (W895): the object omci_ngd — versions and events */
#include "ngd_drop.h"              /* the drop recorder (drops.json, drops.bin) */ /*@ TASKS #701 (W1097) */
#include "omci_log.h"              /*@ TASKS #632 N2.6: omcid's log, read for ngd.json `trace` */
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "evloop/evloop.h"
#include "slog/slog.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/types.h>
#include <sys/syscall.h>              /* memfd_create (the guardian page) */ /*@ W892 */
#include <time.h>                     /* CLOCK_REALTIME for the drop records' wall times */ /*@ TASKS #701 */
extern char **environ;                 /* POSIX: the program declares it (musl: <unistd.h> only with _GNU_SOURCE) */
#include "ngd_mod.h"                   /*@ TASKS #657 C6 (W933): the module host */

/* ---- paths ---- */
#ifdef NGD_SANDBOX
#define ROOT "."
#else
#define ROOT ""
#endif
static const char P_dir[] = ROOT NGD_DIR;
static const char P_state[] = ROOT NGD_STATE_PATH;
static const char P_lock[] = ROOT NGD_LOCK_PATH;
static const char P_gpon[] = ROOT NGD_GPON_PATH;
static const char P_trace[] = ROOT OLOG_PATH;      /*@ TASKS #632 N2.6: omcid's log, READ only (ngd.json `trace`) */
static const char P_json[] = ROOT NGD_JSON_PATH;
static const char P_events[] = ROOT NGD_EVENTS_PATH;
static const char P_ovf[] = ROOT NGD_OVF_PATH;
/*@ TASKS #632 N2.7: omcid's status document — read once per new omcid object (its pid, its detect.down_seen) — and ubusd's
 * socket (NULL: libubus's default /var/run/ubus/ubus.sock; the sandbox's is under its root) */
static const char P_omcid_doc[] = ROOT OMNG_OMCID_DOC;   /*@ TASKS #632 N2.3: omcid's status document — its pid and its `olt` (omng_status.h: its path and bound) */
#ifdef NGD_SANDBOX
static const char P_ubus[] = "./var/run/ubus/ubus.sock";
#define UBUS_SOCK P_ubus
#else
#define UBUS_SOCK NULL
#endif

/* ---- daemon state ---- */
static struct ngd_state st;
static bool st_dirty;                     /* the instance / the OLT changed: write at the end of this wake-up */
static bool st_lazy;                      /* counters only: write at the next 2 s tick */
static char gbuf[NGD_GPON_MAX + 1];
static u32 trace_on = 1u;                 /* gpon.onu.omci_record as last parsed (1 until a gpon file was read): what ngd.json
                                           * shows for `trace.enabled` while omcid has made no log yet */
static char json_doc[NGD_JSON_CAP + 64], json_last[NGD_JSON_CAP];
static struct omng_pub pub = { .path = P_json, .last = json_last, .cap = sizeof json_last };
static u64 pub_next_ms;                   /* no ngd.json write before this (NGD_PUB_MIN_MS after the last one) */
static s32 my_pid;
/* the inputs of the last rendering: an unchanged set is not even rendered */
static struct { struct ngd_state st; u32 tr[3]; bool valid; struct ngd_ub_view ub; } jkey;
/* driver events (step 2d) */
static struct ngd_ev evm;                 /* the decoded model (rings, counters) */
static int dev_fd[2] = { -1, -1 };        /* our own /dev/onu0, /dev/optic0 handles */
#ifndef NGD_SANDBOX
static u32 prx_ploam_cur;
static bool prx_ploam_known;
#endif
static bool dev_logged[2];                /* the one "not subscribed" line was written */
static u64 sub_next_ms;                   /* next subscription attempt while a device is not subscribed */
static u64 optic_next_ms;                 /* the optic fd is not polled before this */
static u8 onu_buf[NGD_ONU_READ_BUF] __attribute__((aligned(8)));
static u8 opt_buf[NGD_OPTIC_READ_BUF] __attribute__((aligned(8)));
static char ev_doc[NGD_EV_JSON_CAP + 64];
/*@ no copy kept: a rendering always differs (daemon.wakes). ROOT-ONLY (W1038, omng_status.h): the PLOAM ring's `credential`
 * holds the PLOAM password and the Encryption_Key fragments (class secret) */
static struct omng_pub ev_pub = { .path = P_events, .mode = OMNG_STATUS_MODE_SECRET };
static u64 ev_pub_next_ms;
static u64 ev_last_ms;                    /* r626: the last rendering (a counters-only change waits NGD_EV_LAZY_MS from it) */
/* what the `status` / `events` methods hand out — the newest rendering's body (still in json_doc /
 * ev_doc: nothing else writes them) + the envelope tail its write closed it with (omng_pub.tail) = the file's bytes (after a
 * write that failed: what the file would hold); seq = ngd_api_seq of that text. ok false: the rendering overflowed */ /*@ W895 (TASKS #657 C1 + C3) */
struct srv_doc { u64 seq; u32 len; bool ok; };
static struct srv_doc srv_ngd, srv_ev;
static struct ngd_api_ann ann;            /* the material-change events (ngd_api.h) */
/*@ the stall guardian (W892: the omng applet ngd_guard, exec'd — ngd.h "The stall guardian"): the page shared with it, its
 * descriptor (CLOEXEC: only the guardian receives it), and the guardian's pid */
static struct ngd_guard *guard;
static int guard_fd = -1;
static int guard_pid;
static const char P_guard[] = ROOT NGD_GUARD_PROG;
/* the drop recorder — its store (drops.bin, mapped MAP_SHARED: a restart keeps the records), its document */ /*@ TASKS #701 (W1097) */
static const char P_drops[] = ROOT NGD_DROP_PATH;
static const char P_dropbin[] = ROOT NGD_DROP_BIN;
static struct ngd_drop drop;
static struct ngd_drop_store drop_mem;    /* only when drops.bin cannot be mapped (then a restart loses the records; logged) */
static char drop_doc[NGD_DROP_JSON_CAP + 64];
static struct omng_pub drop_pub = { .path = P_drops };   /* 0644: no field of it is secret (no serial, no credential) */
static u64 drop_pub_next_ms;
static const char P_guard_page[] = ROOT NGD_DIR "/.ngd_guard.page";   /* a kernel without memfd: an unlinked tmpfs file */
static void guard_kill(void);
/* the daemon's own overflow trip: episodes this boot (NGD_OVF_PATH), and the ONU re-enable time after a trip */
static u32 ovf_count;
static u64 ovf_resume_ms;                 /* 0 = not tripped */
/* the moment of the previous ONU drain (its reads): an overflow flag on a read says elements were dropped since then */ /*@ W1288 */
static u64 onu_drain_ms;
/*@ TASKS #632 N2.7: the ubus connection (ngd_ubus.h) — retried every NGD_UB_RETRY_MS while down; a new omcid object's pid is read
 * from omcid.json at the loop's next step (omcid_pending), and the first look only learns what is there (nothing is logged) */
#ifdef NGD_SANDBOX
#define NGD_UB_RETRY_MS 500u
#else
#define NGD_UB_RETRY_MS 2000u
#endif
static u64 ub_next_ms;
static bool ub_logged_down, omcid_pending, omcid_looked;
static struct ngd_ub_view ubv;             /* what ngd.json `ubus` shows (ngd_ub_counts at each publication) */

static struct {
	bool have, missing;
	u32 dev, size_lo, mt_s, mt_ns;
	u64 ino;
	s64 size;
} gkey;

/* ================================================================================== logging (rate-limited) */
static u32 log_tokens = 20, log_dropped;
static u64 log_refill_ms;

static void ngd_log(int pri, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void ngd_log(int pri, const char *fmt, ...)
{
	va_list ap;
	u64 now = mono_ms();
	while (now - log_refill_ms >= 3000u && log_tokens < 20) {
		log_tokens++;
		log_refill_ms += 3000u;
	}
	if (log_tokens >= 20) log_refill_ms = now;
	if (!log_tokens) {
		log_dropped++;
		return;
	}
	log_tokens--;
	if (log_dropped) {
		slog(LOG_DAEMON | LOG_WARNING, "%u log lines suppressed", log_dropped);
		log_dropped = 0;
	}
	va_start(ap, fmt);
	vslog(LOG_DAEMON | pri, fmt, ap);
	va_end(ap);
}

/*@ ================================================================================== the modules (TASKS #657 C6, W933) */
#define NGD_MOD_STOP_MS 10000u              /*@ the monitor's stop: its flush — the env lock waited up to SFP_STOP_LOCK_MS (3 s), the
                                               write (a 64-KiB erase + program, 1-3 s), a hand-over waited up to 3 s — inside
                                               the init script's term_timeout (12 s), which its service_stopped waits out (13 s,
                                               omci_ngd.init: the stop is synchronous since W1038) */
#define NGD_MOD_RESPAWN_MS 5000u            /* procd's respawn_timeout for the old instance (procd.sh: 3600 / 5 / 5) */
#define NGD_MOD_RESPAWN_MAX 5u              /* procd's respawn_retry */
#define NGD_MOD_RESPAWN_WINDOW_MS 3600000u  /* procd's respawn_threshold: a run shorter than this counts as a crash */
#ifdef NGD_MODULES
int sfp_daemon(int ctl);                    /* src/sfp_i2c/sfp_daemon.c */
void sio_reap(void);                        /* src/sfp_i2c/sfp_io_rt.c: the monitor's detached children */
int ocal_module_run(int ctl);               /* src/ocal/ocal_cli.c */
enum { MOD_SFP, MOD_OCAL, MOD__N };
static struct ngd_mod mods[MOD__N] = {
	[MOD_SFP] = { .name = "sfp_i2c", .run = sfp_daemon, .to_log = true, .stoppable = true, .reap = sio_reap },
	[MOD_OCAL] = { .name = "ocal", .run = ocal_module_run, .to_log = true },
};
#else
enum { MOD_SFP, MOD__N };
static struct ngd_mod mods[MOD__N];          /* NGD_SANDBOX: no module (never started) */
#endif
static struct {
	u64 started_ms, restart_ms;            /* the monitor's last start; its next start (0 = none due) */
	u32 crashes;                           /* ends within the window, in a row (procd's respawn_count) */
	bool given_up;
} modst;

static void mod_start(int i)
{
	int r = ngd_mod_start(&mods[i]);
	if (r) ngd_log(LOG_ERR, "cannot start %s inside omci_ngd (error %d)", mods[i].name, r);
	if (i == MOD_SFP) modst.started_ms = mono_ms();
}

static void mods_start(void)
{
#ifdef NGD_MODULES
	ngd_mod_process_init();
	if (pon_hal_is_active()) {
		mod_start(MOD_SFP); /* PRX300 runs SFP EEPROM monitor; PMD calibration is in hardware */
		return;
	}
	for (int i = 0; i < MOD__N; i++) mod_start(i);
#endif
}

/* a module whose loop returned (its done pipe): the monitor is started again as procd started the old instance; ocal is not */
static void mods_check(u64 now)
{
	for (int i = 0; i < MOD__N; i++) {
		struct ngd_mod *m = &mods[i];
		if (!m->started || ngd_mod_running(m)) continue;
		u8 b;
		while (read(m->done_fd[0], &b, 1) == 1) {}
		if (!m->stoppable) {                          /* ocal: /dev/optic0 did not open, or a client sent `quit` */
			ngd_log(LOG_ERR, "%s ended (code %d); it is not started again", m->name, m->rc);
			ngd_mod_release(m);                       /* not started any more: never read, polled or logged again */
			continue;
		}
		int rc = ngd_mod_stop(m, 0);                  /* joins it (its loop has returned) */
		modst.crashes = now - modst.started_ms < NGD_MOD_RESPAWN_WINDOW_MS ? modst.crashes + 1 : 0;
		if (modst.crashes > NGD_MOD_RESPAWN_MAX) {
			modst.given_up = true;
			ngd_log(LOG_ERR, "%s ended %u times within an hour (code %d); it is not started again until omci_ngd restarts",
				m->name, modst.crashes, rc);
			continue;
		}
		ngd_log(LOG_WARNING, "%s ended (code %d); starting it again in %u s", m->name, rc, NGD_MOD_RESPAWN_MS / 1000u);
		modst.restart_ms = now + NGD_MOD_RESPAWN_MS;
	}
	if (modst.restart_ms && now >= modst.restart_ms) {
		modst.restart_ms = 0;
		mod_start(MOD_SFP);
	}
	for (int i = 0; i < MOD__N; i++) ngd_mod_reap_idle(&mods[i]);   /* a stopped module's children (ngd_mod.h) */ /*@ W1038 */
}

/* the monitor first at the stop: its flush of pending env saves is the part that must not be lost */
static void mods_stop(void)
{
	int r = ngd_mod_stop(&mods[MOD_SFP], NGD_MOD_STOP_MS);
	if (r == -ETIMEDOUT) ngd_log(LOG_ERR, "%s did not stop within %u s", mods[MOD_SFP].name, NGD_MOD_STOP_MS / 1000u);
}

/* the last act: ocal writes the boot loader's environment (its calibration status) on threads of this process and has no stop
 * of its own, and the end of the process would cut such a write between two of its steps. Its writers hold this lock for all of
 * the write: it is taken here, for good, inside what is left of the stop's time (the init script's term_timeout is 12 s) */
static void mods_env_done(u64 t0)
{
#ifdef NGD_MODULES
	int fd = open("/var/lock/fw_printenv.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	u64 past = mono_ms() - t0;
	if (fd >= 0) (void)io_flock_timeout(fd, LOCK_EX, past < NGD_MOD_STOP_MS + 1000u ? (u32)(NGD_MOD_STOP_MS + 1000u - past) : 0);
#else
	(void)t0;
#endif
}

/* ================================================================================== files */
static int ensure_dir(const char *path)
{
	char b[128];
	size_t n = strlcpy(b, path, sizeof b);
	struct stat s;
	if (n >= sizeof b) return -ENAMETOOLONG;
	for (size_t i = 1; i <= n; i++) {
		if (b[i] != '/' && b[i] != 0) continue;
		char c = b[i];
		b[i] = 0;
		if (!(b[0] == '.' && b[1] == 0)) {
			int r = mkdir(b, 0755);
			if (r < 0) r = -errno;
			if (r && r != -EEXIST) return r;
		}
		b[i] = c;
	}
	if (stat(path, &s)) return -ENOENT;
	return S_ISDIR(s.st_mode) ? 0 : -ENOTDIR;
}

static void state_write(void)
{
	char b[512];
	u32 n = ngd_state_format(&st, b, sizeof b);
	if (n && io_replace_file(P_state, b, n, 0644) == 0) st_dirty = st_lazy = false;
}

static void state_restore(void)
{
	char b[512];
	long n = io_read_file(P_state, b, sizeof b);
	if (n > 0) ngd_state_parse(&st, b, (size_t)n);
}

/* ================================================================================== the clock */
static u32 mono_s(void)
{
	return (u32)(mono_ms() / 1000u);
}

/*@ ================================================================================== the OMCI recording (TASKS #632 N2.6)
 * omcid's own log: its header as the writer left it (a read of 64 bytes, once per look at ngd.json: every wake-up once
 * NGD_PUB_MIN_MS has passed since the last write — the header is part of what decides whether the document changed, so a look
 * that skipped it would publish a recording's progress later; W1218 kept it, W1215 P5); 0 = read, < 0 = none (missing, short,
 * not a format-3 log) */
static int log_peek(u32 *records, u32 *enabled)
{
	struct olog_hdr h;
	int fd = open(P_trace, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0);
	if (fd < 0) fd = -errno;
	long n;
	if (fd < 0) return fd;
	n = io_read_full(fd, &h, sizeof h);
	close(fd);
	if (n != (long)sizeof h || h.magic != OLOG_MAGIC || h.version != OLOG_VERSION) return -EINVAL;
	*records = h.head;
	*enabled = h.enabled != 0u;
	return 0;
}

/* ================================================================================== ngd.json */
static void ub_view(void)
{
	struct ngd_ub_counts c;
	ngd_ub_counts(&c);
	memset(&ubv, 0, sizeof ubv);
	ubv.up = c.up;
	ubv.subscribed = c.subscribed;
	ubv.connects = c.connects;
	ubv.lost = c.lost;
	ubv.sync_timeouts = c.sync_timeouts;
	ubv.objects = c.objects;
	ubv.removed = c.removed;
	ubv.bad = c.bad;
	/* ngd.json's event counters: the two events subscribed (mib.reset, olt.identity) */
	for (u32 i = 0; i < NGD_UB_EVENTS; i++)
		ubv.events[i] = c.events[NGD_UB_MIB_RESET + i];
}

static void srv_update(struct srv_doc *d, const strbuf *sb, const struct omng_pub *p, int r)
{
	if (r == -ENOBUFS) {                                /* no text (an overflow): nothing to hand out until the next one */
		d->ok = false;
		return;
	}
	if (r == 0 && d->ok) return;                        /* the body as written before, under the same tail: unchanged */
	d->len = sb->len;
	d->seq = ngd_api_seq(sb->buf, sb->len, p->tail, p->tail_len);
	d->ok = true;
}

static void json_publish(bool force)
{
	strbuf sb;
	struct ngd_json_in in = { &st, my_pid, 0, 0, 0, &ubv };
	int r;
	in.trace_enabled = trace_on;                        /* (no log yet: the setting omcid applies) */
	if (log_peek(&in.trace_records, &in.trace_enabled) == 0)
		in.trace_present = 1;
	ub_view();
	if (!force && jkey.valid && !memcmp(&jkey.st, &st, sizeof st) &&
	    jkey.tr[0] == in.trace_present && jkey.tr[1] == in.trace_records && jkey.tr[2] == in.trace_enabled &&
	    !memcmp(&jkey.ub, &ubv, sizeof ubv))
		return;                                         /* nothing the document shows has changed */
	jkey.ub = ubv;
	jkey.tr[0] = in.trace_present;
	jkey.tr[1] = in.trace_records;
	jkey.tr[2] = in.trace_enabled;
	jkey.st = st;
	jkey.valid = true;
	sb_init(&sb, json_doc, sizeof json_doc);
	ngd_json_body(&sb, &in);
	evm.dmn.renders[NGD_DOC_NGD]++;
	r = omng_publish(&pub, &sb, force);
	srv_update(&srv_ngd, &sb, &pub, r);                 /*@ W895 */
	if (r == 1) evm.dmn.writes[NGD_DOC_NGD]++;
	if (r == 1) pub_next_ms = mono_ms() + NGD_PUB_MIN_MS;
	else if (r < 0) {
		jkey.valid = false;                             /* retry at the next wake-up */
		if (pub.failures == 1) ngd_log(LOG_ERR, "cannot write %s (%d)", P_json, r);
	}
}

/* ================================================================================== driver events (step 2d) */
static const char *const dev_name[2] = { "onu", "optic" };

static struct ngd_ev_dev *dev_model(int d) { return d == NGD_DEV_OPTIC ? &evm.opt : &evm.onu; }

/* Close our handle (if any) and record why: "not subscribed". One log line per device while it stays down: the
 * first failure, and again only after it had been subscribed. */
static void dev_down(int d, int err, const char *what)
{
	struct ngd_ev_dev *s = dev_model(d);
	bool was = s->subscribed;
	if (dev_fd[d] >= 0) {
		guard_kill();                   /* ⛔ first: the guardian holds this handle too; the driver releases the
		                                 * handle (and stops cloning into it) only when BOTH have closed it */
		ngd_drv_close(dev_fd[d]);
		dev_fd[d] = -1;
	}
	if (was) ngd_ev_gap_open(&evm, (u32)d, NGD_GAP_UNSUBSCRIBED, mono_ms());   /* until the next subscription */ /*@ W1288 */
	s->subscribed = false;
	s->error = err;
	s->has_error = true;
	evm.dirty = true;
	if (!dev_logged[d] || was) {
		ngd_log(LOG_NOTICE, "%s events not subscribed (%s: %d); retrying every %u s", dev_name[d], what, err,
			NGD_EV_RETRY_MS / 1000u);
		dev_logged[d] = true;
	}
	sub_next_ms = mono_ms() + NGD_EV_RETRY_MS;
}

static void guard_ensure(void);

/* the optic getters, ONCE per subscription (on this handle, after the enable: an event queued meanwhile is drained
 * after the seed and wins). A healthy laser posts no state / TX event after start-up, so without this the optics rows
 * stay null for the whole boot. */ /*@ W629 */
static void optic_seed(int fd, u64 now)
{
	static struct ngd_opt_seed sd;
	struct { u32 req; u8 *buf; u32 len; bool *ok; } g[] = {
		{ NGD_FIO_GOI_EXT_STATUS_GET, sd.ext, sizeof sd.ext, &sd.ext_ok },
		{ NGD_FIO_CAL_LASER_AGE_GET, sd.age, sizeof sd.age, &sd.age_ok },
		{ NGD_FIO_BOSA_LOOPMODE_GET, sd.loop, sizeof sd.loop, &sd.loop_ok },
		{ NGD_FIO_OPTIC_PIN_CFG_GET, sd.pin, sizeof sd.pin, &sd.pin_ok },
	};
	memset(&sd, 0, sizeof sd);
	for (u32 i = 0; i < ARRAY_LEN(g); i++) {
		int r = ngd_drv_typed(fd, g[i].req, g[i].buf, g[i].len);
		*g[i].ok = r == 0;
		if (r && !sd.err) sd.err = r;
	}
	ngd_ev_seed_optic(&evm, now, &sd);
	if (sd.err) ngd_log(LOG_NOTICE, "optic: a seeding getter failed (%d): those optics fields wait for an event", (int)sd.err);
}

static void subscribe(u64 now)
{
	bool changed = false;
	for (int d = 0; d < 2; d++) {
		struct ngd_ev_dev *s = dev_model(d);
		u32 want = d == NGD_DEV_ONU ? NGD_ONU_EV_MASK : 1u, got = 0;
		int fd, r;
		if (dev_fd[d] >= 0) continue;
		if (d == NGD_DEV_ONU && evm.ovf_blocked) {
			if (!s->has_error) { s->error = -EOVERFLOW; s->has_error = true; evm.dirty = true; }
			continue;
		}
		fd = ngd_drv_open(d);
		if (fd < 0) { dev_down(d, fd, "open"); continue; }
		dev_fd[d] = fd;
		r = ngd_drv_enable(d, fd, want);
		if (r) { dev_down(d, r, "enable"); continue; }
		r = ngd_drv_mask(d, fd, &got);
		if (r || got != want) { dev_down(d, r ? r : -EPROTO, "mask read back"); continue; }
		s->subscribed = true;
		s->has_error = false;
		s->since_ms = now;
		ngd_ev_gap_close(&evm, (u32)d, now);       /* an unsubscribed (or given-up) window ends here */ /*@ W1288 */
		if (d == NGD_DEV_ONU) onu_drain_ms = now;
		s->mask = got;
		s->last_overflow = false;
		evm.dirty = true;
		if (d == NGD_DEV_ONU) {
			u32 ps[3];
			if (ngd_drv_ploam_state(fd, ps) == 0) {
				ngd_ev_seed_state(&evm, now, ps[0], ps[1], ps[2]);
#ifndef NGD_SANDBOX
				if (pon_hal_is_active()) {
					prx_ploam_cur = ps[0];
					prx_ploam_known = true;
				}
#endif
			}
		} else {
			optic_next_ms = 0;
			optic_seed(fd, now);
		}
		ngd_log(LOG_INFO, "%s events subscribed (%s 0x%x)", dev_name[d], d == NGD_DEV_ONU ? "mask" : "enable", got);
		changed = true;
	}
	if (changed) {
		guard_kill();                   /* the running guardian does not hold the new handle: start a new one */
		guard_ensure();
	}
}

/*@ ================================================================================== the stall guardian (W490 X1)
 * An overflow of OUR ONU handle makes the 7.5.1 driver print "FIFO[device] overflow" once per lost event (oracle
 * onu_worker_thread @0x1fb74-0x1fbc8), and stock's monitor (ours too) reboots the unit above 25 such lines. A live
 * daemon drains at once (rate x latency: IMPL_STATUS_HUB.md §9.3); a daemon that does not read (SIGSTOP, a blocked
 * syscall, a bug) cannot. So a SEPARATE PROCESS, holding the handles and nothing else, watches the daemon's heartbeat and,
 * after NGD_EV_STALL_MS without one, stops the drivers cloning into our handles (ngd_drv_suspend: ONU mask 0 deletes
 * the handle's FIFO; optic disable). The daemon, back, re-enables them and counts the suspension. The guardian dies with
 * the daemon (PR_SET_PDEATHSIG), and every path that closes a handle kills it first. No guardian = no subscription.
 * W892 (TASKS #657 C4, W885 §7.3): the guardian is the static omng applet `ngd_guard` (ngd_guard.c: its loop is the one this
 * file forked until then, line for line), started with posix_spawn — the handles and the guardian page passed as numbered
 * descriptors whose FD_CLOEXEC is cleared in the child only (musl: a dup2 file action onto the same descriptor). posix_spawn
 * returns once the child has exec'd, and reports an exec failure (a missing program) as its error: guard_ensure then gives
 * the handles up, as a failed fork did. A guardian that EXITS before it set `ready` could not start either (reap()). */
static int guard_page(void)
{
	void *p;
	int fd = (int)syscall(SYS_memfd_create, "omci_ngd_guard", 1u /* MFD_CLOEXEC */);
	if (fd < 0) {
		/*@ a kernel without memfd_create (< 3.17: stock2's 3.10, where IMPL_STATUS_HUB §9.8's bench procedure runs this
		 * daemon): an unlinked file in the tmpfs document directory */
		fd = open(P_guard_page, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
		if (fd < 0) return -errno;
		unlink(P_guard_page);
	}
	if (ftruncate(fd, NGD_GUARD_PAGE) < 0) {
		int e = -errno;
		close(fd);
		return e;
	}
	p = mmap(NULL, NGD_GUARD_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) {
		int e = -errno;
		close(fd);
		return e;
	}
	guard = p;
	guard_fd = fd;
	__atomic_store_n(&guard->magic, NGD_GUARD_MAGIC, __ATOMIC_RELEASE);
	return 0;
}

static int guard_start(void)
{
	char a_par[16], a_page[16], a_fd[2][16];
	const char *argv[12];
	int keep[3];
	u32 n = 0, nk = 0;
	int r;
	if (!guard && (r = guard_page()) != 0) return r;
	if (guard_fd > (int)NGD_GUARD_FD_MAX) return -EMFILE;
	__atomic_store_n(&guard->beat_ms, (u32)mono_ms(), __ATOMIC_RELAXED);
	__atomic_store_n(&guard->suspended, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&guard->ready, 0u, __ATOMIC_RELEASE);
	snprintf(a_par, sizeof a_par, "%d", (int)getpid());
	snprintf(a_page, sizeof a_page, "%d", guard_fd);
	argv[n++] = P_guard;                                      /* omng dispatches on argv[0]'s basename, then the applet */
	argv[n++] = "ngd_guard";
	argv[n++] = "--parent";
	argv[n++] = a_par;
	argv[n++] = "--page";
	argv[n++] = a_page;
	keep[nk++] = guard_fd;                                    /* kept across the exec at the same numbers (proc_opt.keep) */
	for (int d = 0; d < 2; d++) {
		if (dev_fd[d] < 0) continue;
		if (dev_fd[d] > (int)NGD_GUARD_FD_MAX) return -EMFILE;
		snprintf(a_fd[d], sizeof a_fd[d], "%d", dev_fd[d]);
		argv[n++] = d == NGD_DEV_ONU ? "--onu" : "--optic";
		argv[n++] = a_fd[d];
		keep[nk++] = dev_fd[d];
	}
	argv[n] = NULL;
	/* through proc_spawn, the one start — the guardian begins with no signal blocked and every signal at its
	 * default, whatever this process ignores (until then a direct posix_spawn without attributes) */ /*@ TASKS #673 */
	struct proc_opt opt = { .keep = keep, .nkeep = nk };
	int pid = proc_spawn(argv, (const char *const *)environ, NULL, &opt);
	if (pid < 0) return pid;
	guard_pid = pid;
	evm.guard_running = true;
	evm.guard_starts++;
	evm.dirty = true;
	return 0;
}

static void guard_kill(void)
{
	int status;
	if (guard_pid <= 0) return;
	kill(guard_pid, SIGKILL);
	while (waitpid(guard_pid, &status, 0) < 0 && errno == EINTR) {}
	guard_pid = 0;
	evm.guard_running = false;
	evm.dirty = true;
}

/* a subscribed handle always has a guardian; if none can be started, the handles are given up (fail safe) */
static void guard_ensure(void)
{
	int r;
	if (guard_pid > 0 || (dev_fd[0] < 0 && dev_fd[1] < 0)) return;
	r = guard_start();
	if (r == 0) return;
	ngd_log(LOG_ERR, "cannot start the event guardian (%d): events not subscribed", r);
	for (int d = 0; d < 2; d++)
		if (dev_fd[d] >= 0) dev_down(d, r, "guardian");
}

/* at every wake-up, first: the heartbeat, and the re-enable after a suspension */
static void guard_beat(u64 now)
{
	if (!guard) return;
	__atomic_store_n(&guard->beat_ms, (u32)now, __ATOMIC_RELAXED);
	if (!__atomic_load_n(&guard->suspended, __ATOMIC_ACQUIRE)) return;
	u32 gone = (u32)now - __atomic_load_n(&guard->suspended_at, __ATOMIC_RELAXED);
	/* the suspension is a gap of every handle it held (before the re-enable: one that fails then opens its own) */ /*@ W1288 */
	for (int d = 0; d < 2; d++)
		if (dev_fd[d] >= 0) ngd_ev_gap_add(&evm, (u32)d, NGD_GAP_STALL, now > gone ? now - gone : 0, now);
	for (int d = 0; d < 2; d++) {
		if (dev_fd[d] < 0 || (d == NGD_DEV_ONU && ovf_resume_ms)) continue;   /* a tripped ONU waits its cooldown */
		int r = ngd_drv_enable(d, dev_fd[d], d == NGD_DEV_ONU ? NGD_ONU_EV_MASK : 1u);
		if (r) dev_down(d, r, "re-enable after a stall");
	}
	evm.onu.last_overflow = false;
	__atomic_store_n(&guard->suspended, 0u, __ATOMIC_RELEASE);
	evm.suspends++;
	evm.suspended_ms += gone;
	evm.dirty = true;
	ngd_log(LOG_WARNING, "event handles were suspended for %u ms (omci_ngd did not read for %u ms): events of that time "
		"are missing from events.json; omcid's own queue is not affected", gone, gone + NGD_EV_STALL_MS);
}

/* The daemon saw the ONU driver's overflow flag: events of OUR copy were lost, and on the 7.5.1 driver each loss
 * printed a "FIFO[device] overflow" line. Stop the clones at once (mask 0); re-enable after a cooldown; after
 * NGD_EV_OVF_MAX episodes in this boot (the count survives a daemon restart: NGD_OVF_PATH is in /var/run) give the
 * ONU handle up until the next boot. */
static void ovf_trip(u64 now)
{
	char b[11];
	if (dev_fd[NGD_DEV_ONU] < 0) return;
	ngd_drv_suspend(NGD_DEV_ONU, dev_fd[NGD_DEV_ONU]);
	ovf_count++;
	ngd_udec(ovf_count, b);
	io_replace_file(P_ovf, b, strlen(b), 0644);
	evm.ovf_trips = ovf_count;
	evm.dirty = true;
	if (ovf_count >= NGD_EV_OVF_MAX) {
		evm.ovf_blocked = true;
		ovf_resume_ms = 0;
		ngd_log(LOG_ERR, "onu event FIFO overflowed %u times this boot: onu events given up until reboot", ovf_count);
		dev_down(NGD_DEV_ONU, -EOVERFLOW, "overflow cap");
		return;
	}
	ovf_resume_ms = now + NGD_EV_OVF_COOLDOWN_MS;
	if (!ovf_resume_ms) ovf_resume_ms = 1;
	ngd_log(LOG_WARNING, "onu event FIFO overflowed (episode %u of %u allowed this boot): onu events paused for %u s",
		ovf_count, NGD_EV_OVF_MAX, NGD_EV_OVF_COOLDOWN_MS / 1000u);
}

static void ovf_restore(void)
{
	char b[16];
	long n = io_read_file(P_ovf, b, sizeof b - 1);
	u32 v = 0;
	if (n <= 0) return;
	b[n] = 0;
	if (parse_u32_full(b, 10, &v) == 0) ovf_count = v;
	evm.ovf_trips = ovf_count;
	evm.ovf_blocked = ovf_count >= NGD_EV_OVF_MAX;
}

static void ovf_tick(u64 now)
{
	if (!ovf_resume_ms || now < ovf_resume_ms) return;
	ovf_resume_ms = 0;
	if (dev_fd[NGD_DEV_ONU] < 0) return;
	int r = ngd_drv_enable(NGD_DEV_ONU, dev_fd[NGD_DEV_ONU], NGD_ONU_EV_MASK);
	if (r) { dev_down(NGD_DEV_ONU, r, "re-enable after an overflow"); return; }
	evm.onu.last_overflow = false;
	ngd_ev_gap_close(&evm, NGD_DEV_ONU, now);       /* the overflow's window ends with the pause */ /*@ W1288 */
	onu_drain_ms = now;
	ngd_log(LOG_NOTICE, "onu events resumed after the overflow pause");
}

/* ================================================================================== the drop recorder
 * CLOCK_REALTIME - CLOCK_MONOTONIC in ms: a drop record's wall times (ngd_drop.h) */ /*@ TASKS #701, W1097 */
static s64 drop_wall_off(void)
{
	struct timespec r, m;
	clock_gettime(CLOCK_REALTIME, &r);
	clock_gettime(CLOCK_MONOTONIC, &m);
	return ((s64)r.tv_sec * 1000 + r.tv_nsec / 1000000) - ((s64)m.tv_sec * 1000 + m.tv_nsec / 1000000);
}

/* the neighbours' pseudonym table (ngd_ev.h struct ngd_nb) — the one an earlier omci_ngd of this boot left in
 * NGD_NB_PATH (tmpfs: per boot), else a fresh one with a random key; written back (0600) whenever it named a new neighbour, so
 * that a restart keeps every letter of the boot. Without a random key the table still works (letters by order; its tags are
 * only ever compared on the unit) and the daemon says so. */ /*@ TASKS #786 */
static const char P_nb[] = ROOT NGD_NB_PATH;
static u32 nb_saved = ~0u;                /* the count NGD_NB_PATH holds (~0 = not written yet) */
static void nb_save(void)
{
	int r = io_replace_file(P_nb, &evm.nb, sizeof evm.nb, 0600);
	if (r < 0) ngd_log(LOG_WARNING, "neighbours: %s cannot be written (%s): a restart renames them", P_nb, strerror(-r));
	nb_saved = evm.nb.n;                  /* (a failure is said once per new neighbour, not retried at every drain) */
}
static void nb_open(void)
{
	struct ngd_nb t;
	char b[sizeof t + 1];                 /* io_read_file keeps a byte for its terminator */
	u8 key[32] = { 0 };               /* no random key: an all-zero one, never stack bytes (the warning below says so) */
	long n = io_read_file(P_nb, b, sizeof b);
	if (n == (long)sizeof t) memcpy(&t, b, sizeof t);
	explicit_bzero(b, sizeof b);
	if (n == (long)sizeof t && ngd_nb_valid(&t)) {
		evm.nb = t;
		nb_saved = t.n;
		explicit_bzero(&t, sizeof t);
		return;
	}
	explicit_bzero(&t, sizeof t);
	int r = io_random(key, sizeof key);
	if (r < 0) ngd_log(LOG_WARNING, "neighbours: no random key (%s): their names still follow the order they were seen", strerror(-r));
	ngd_nb_init(&evm.nb, key);
	explicit_bzero(key, sizeof key);
	nb_save();
}

/* the store: drops.bin of this boot attached where it is, else a new one (a temp file formatted, renamed into place), else memory */
static void drop_open(u64 now)
{
	struct stat sb;
	char tmp[sizeof P_dropbin + 8];
	u32 len = (u32)sizeof(struct ngd_drop_store);
	int fd = open(P_dropbin, O_RDWR | O_CLOEXEC | O_NOFOLLOW), nfd;
	void *p;
	if (fd >= 0 && fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) && sb.st_size == (off_t)len) {
		p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (p != MAP_FAILED) {
			if (ngd_drop_attach(&drop, p, &evm, now)) {
				close(fd);
				ngd_log(LOG_INFO, "drops: %u record(s) kept from the previous start", ((struct ngd_drop_store *)p)->recorded);
				return;
			}
			munmap(p, len);
		}
	}
	if (fd >= 0) close(fd);
	snprintf(tmp, sizeof tmp, "%s.tmp", P_dropbin);
	nfd = open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
	p = NULL;
	if (nfd >= 0 && ftruncate(nfd, len) == 0) {
		p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, nfd, 0);
		if (p == MAP_FAILED) p = NULL;
	}
	if (nfd >= 0) close(nfd);
	if (p && rename(tmp, P_dropbin) == 0) {
		ngd_drop_format(p, now);
		(void)ngd_drop_attach(&drop, p, &evm, now);
		return;
	}
	if (p) munmap(p, len);
	unlink(tmp);
	ngd_drop_format(&drop_mem, now);
	(void)ngd_drop_attach(&drop, &drop_mem, &evm, now);
	ngd_log(LOG_WARNING, "drops: %s cannot be made: drop records are not kept across a restart", P_dropbin);
}

/* omcid's log into the open record (at most every NGD_DROP_OMCI_PULL_MS; force: its close, its opening) — mapped read-only, never
 * copied (ngd_drop_omci follows the log's reader protocol record by record) */
static void drop_pull(u64 now, bool force)
{
	struct stat sb;
	void *p;
	int fd;
	if (!ngd_drop_open_rec(&drop) || (!force && now < drop.omci_next_ms)) return;
	drop.omci_next_ms = now + NGD_DROP_OMCI_PULL_MS;
	fd = open(P_trace, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0);
	if (fd < 0) return;                               /* no log (omcid not started, recording off): nothing to take */
	if (fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) && sb.st_size >= (off_t)OLOG_HDR_BYTES && sb.st_size <= (off_t)(16u << 20)) {
		p = mmap(NULL, (size_t)sb.st_size, PROT_READ, MAP_SHARED, fd, 0);
		if (p != MAP_FAILED) {
			(void)ngd_drop_omci(&drop, p, (u64)sb.st_size);
			munmap(p, (size_t)sb.st_size);
		}
	}
	close(fd);
}

/* drops.json: rendered when a record changed (at most every NGD_PUB_MIN_MS), never while MemAvailable is under the floor (the
 * record waits in the store: omng_mem.h); force (SIGUSR1, the start, the stop): now, the floor included */
static void drops_publish(bool force)
{
	strbuf sb;
	u64 now = mono_ms();
	int r;
	if (!force && (!drop.changed || drop.mem_low || now < drop_pub_next_ms)) return;
	sb_init(&sb, drop_doc, sizeof drop_doc);
	ngd_drop_json_body(&sb, &drop, NGD_VERSION, my_pid, now, drop_wall_off());
	r = omng_publish(&drop_pub, &sb, true);
	drop_pub_next_ms = now + NGD_PUB_MIN_MS;
	if (r >= 0) drop.changed = false;
	else if (drop_pub.failures == 1) ngd_log(LOG_ERR, "cannot write %s (%d)", P_drops, r);
}

/* the start of a wake-up, before the drains: a record whose window ended takes its last OMCI and closes (then a trigger in this
 * wake-up's drains opens a new one) */
static void drop_close_check(u64 now)
{
	if (!ngd_drop_close_due(&drop, now)) return;
	drop_pull(now, true);
	ngd_drop_close(&drop, now, drop_wall_off());
	ngd_log(LOG_INFO, "drops: record %u closed", drop.s->recorded);
}

/* the sampler's samples (ngd_live_set_drop) */
static void drop_sample(u32 kind, u64 t_ms, const s32 *v)
{
	ngd_drop_sample(&drop, kind, t_ms, v);
}

/* after every SLOW sample, the Rx-dip rule over the 24-h ring (ngd_ev.h "THE RX DIP") — an observation:
 * events.json rx_dips[] and one log line, nothing else */ /*@ TASKS #878 (W1460 H2) */
static void slow_sample(const struct ngd_live_ring *R, u32 c_rx, u32 c_state)
{
	const struct ngd_ev_dip *e;
	if (!ngd_ev_rx_dip(&evm, R, c_rx, c_state)) return;
	e = &evm.dip[(evm.dip_n - 1u) % NGD_DIP_N];
	ngd_log(LOG_NOTICE, "optic: received light %u nW is more than 1.5 dB under its mean of %u nW (%u in-service minutes)",
		e->rx_nw, e->mean_nw, e->samples);
}

/*@ Drain one device: at most NGD_EV_DRAIN_MAX elements (a longer backlog wakes poll again at once). Every element is
 * wiped after its decode: no FIFO byte outlives the call — a PLOAM Password / Encryption_Key is kept only in its ring
 * entry, marked secret (ngd_ev.h, TASKS #521). */
static void drain_dev(int d, u64 now)
{
	struct ngd_ev_dev *s = dev_model(d);
	u8 *buf = d == NGD_DEV_ONU ? onu_buf : opt_buf;
	u32 cap = d == NGD_DEV_ONU ? sizeof onu_buf : sizeof opt_buf;
	for (u32 k = 0; k < NGD_EV_DRAIN_MAX && dev_fd[d] >= 0; k++) {
		bool ovf = false;
		u32 eps = s->overflows;
		long n = ngd_drv_read(d, dev_fd[d], buf, cap, &ovf);
		if (n == -EINTR) continue;
		if (n == 0) break;
		if (n < 0) { dev_down(d, (int)n, "read"); break; }
		if (d == NGD_DEV_ONU) ngd_ev_onu(&evm, now, buf, (u32)n, ovf);
		else ngd_ev_optic(&evm, now, buf, (u32)n);
		explicit_bzero(buf, (size_t)n);
		ngd_drop_scan(&drop, &evm, now, drop_wall_off());   /* before the next element can lap a ring */ /*@ TASKS #701 */
		if (evm.nb.n != nb_saved) nb_save();               /* a neighbour named for the first time */ /*@ TASKS #786 */
		if (s->overflows != eps) {                /* stop the clones (and the driver's lines) before anything else */
			/* the driver dropped elements between the previous drain and this read (its flag counts none);
			 * the window stays open through the pause ovf_trip starts — closed by ovf_tick's re-enable */ /*@ W1288 */
			ngd_ev_gap_open(&evm, NGD_DEV_ONU, NGD_GAP_OVERFLOW, onu_drain_ms ? onu_drain_ms : s->since_ms);
			ovf_trip(now);
			break;
		}
	}
	if (d == NGD_DEV_ONU && dev_fd[d] >= 0 && !ovf_resume_ms) onu_drain_ms = now;
	if (d == NGD_DEV_OPTIC) optic_next_ms = now + NGD_EV_OPTIC_MIN_MS;
	else if (guard)                               /* after the reads — the guardian's evidence that we READ */ /*@ W1144 */
		__atomic_store_n(&guard->drained, __atomic_load_n(&guard->drained, __ATOMIC_RELAXED) + 1u, __ATOMIC_RELEASE);
}

static void pon_hal_ev_poll(u64 now)
{
#ifndef NGD_SANDBOX
	u32 pst = 0;
	if (!pon_hal_is_active() || !evm.onu.subscribed)
		return;
	if (pon_hal_ploam_state_get(&pst, NULL, NULL) != 0)
		return;
	if (!prx_ploam_known) {
		ngd_ev_seed_state(&evm, now, pst, 0u, 0u);
		prx_ploam_cur = pst;
		prx_ploam_known = true;
		return;
	}
	if (pst != prx_ploam_cur) {
		u8 el[20];
		set_be32(el, NGD_ONU_EV_STATE);
		set_be32(el + 4, 12u);
		set_be32(el + 8, pst);
		set_be32(el + 12, prx_ploam_cur);
		set_be32(el + 16, 0u);
		prx_ploam_cur = pst;
		ngd_ev_onu(&evm, now, el, sizeof el, false);
		ngd_drop_scan(&drop, &evm, now, drop_wall_off());
	}
#else
	(void)now;
#endif
}

/*@ The live sampler's yield (TASKS #498, ngd_live_set_yield): between two 8 KiB chunks of a live file, the heartbeat and a
 * pending ONU FIFO — the same two steps a wake-up starts with — so a long write never holds a driver element. */
static void live_yield(void)
{
	u64 now = mono_ms();
	struct pollfd p = { dev_fd[NGD_DEV_ONU], POLLIN, 0 };
	guard_beat(now);
	if (dev_fd[NGD_DEV_ONU] >= 0 && poll(&p, 1, 0) > 0 && (p.revents & POLLIN)) drain_dev(NGD_DEV_ONU, now);
}

/*@ ================================================================================== the wake-up's parts (r626, W713 F6/P6)
 * r621 (fibre, UP kernel): ONE wake-up took 4,147 ms during the boot storm and the guardian suspended the event handles for
 * 647 ms — the heartbeat was taken only at the START of a wake-up, and nothing recorded where the time went. Now every part of
 * a wake-up ends in wake_phase(): its time is measured (the longest part is the wake-up's attribution), and once
 * NGD_YIELD_MS have passed since the last heartbeat the loop yields as the live writer does between 8 KiB chunks — the
 * heartbeat and a pending ONU element — so a long wake-up made of parts never reads as a stall. wake_end() publishes the
 * duration (events.json daemon: wake_last_ms, wake_max_ms + its part and time, wake_slow) and logs one NGD_WAKE_SLOW_MS or
 * longer. */
#define NGD_YIELD_MS 20u
static u64 wk_t0, ph_t0, yield_t;
static u32 ph_max_ms;
static const char *ph_max;

#ifdef NGD_SANDBOX
static u32 sbx_phase_ms;                  /* TEST BUILD ONLY: ./wake.delay (ms) makes every part of a wake-up that slow */
static u32 sbx_react_ms;                  /* TEST BUILD ONLY:./react.delay (ms, read once at start) between poll's
                                           * return and the heartbeat of every wake-up — a daemon that reads every element that
                                           * late, inside the grace (events_sbx.py ev_guard_race) */ /*@ W1144 */
static u32 sbx_ms(const char *path)
{
	char b[16];
	long n = io_read_file(path, b, sizeof b - 1);
	u32 v = 0;
	if (n <= 0) return 0;
	b[n] = 0;
	while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == ' ')) b[--n] = 0;
	return parse_u32_full(b, 10, &v) == 0 && v <= 10000u ? v : 0;
}
#endif

static void wake_begin(u64 now)
{
	wk_t0 = ph_t0 = yield_t = now;
	ph_max_ms = 0;
	ph_max = "drain";
#ifdef NGD_SANDBOX
	sbx_phase_ms = sbx_ms("./wake.delay");
	{	/* TEST BUILD ONLY:./block.delay (ms) blocks THIS wake-up once, in one system call, before the drains — the
		 * daemon alive but not reading (events_sbx.py ev_blocked: the guardian must suspend as for a SIGSTOP); the file is
		 * removed first, so it acts once */ /*@ W892 */
		u32 b = sbx_ms("./block.delay");
		if (b) {
			unlink("./block.delay");
			mono_sleep_ms(b);
		}
	}
#endif
}

static void wake_phase(const char *name)
{
	u64 now;
	u32 d;
#ifdef NGD_SANDBOX
	if (sbx_phase_ms) mono_sleep_ms(sbx_phase_ms);
#endif
	now = mono_ms();
	d = (u32)(now - ph_t0);
	if (d >= ph_max_ms) {
		ph_max_ms = d;
		ph_max = name;
	}
	if (now - yield_t >= NGD_YIELD_MS) {
		live_yield();
		now = mono_ms();
		yield_t = now;
	}
	ph_t0 = now;
}

static void wake_end(void)
{
	u32 d = (u32)(mono_ms() - wk_t0);
	struct ngd_ev_daemon *w = &evm.dmn;
	w->wake_last_ms = d;
	if (d > w->wake_max_ms) {                         /* refreshed with the next rendering (a slow one makes it due) */
		w->wake_max_ms = d;
		w->wake_max_phase = ph_max;
		w->wake_max_phase_ms = ph_max_ms;
		w->wake_max_at_ms = wk_t0;
	}
	if (d >= NGD_WAKE_SLOW_MS) {
		w->wake_slow++;
		evm.lazy = true;                              /* a counter (the log line below says it at once) */
		ngd_log(LOG_NOTICE, "a wake-up took %u ms (its longest part: %s, %u ms)", d, ph_max, ph_max_ms);
	}
}

/*@ (r626's spawn worker thread — W713 F6/P6b: a child's exec on its own thread, the loop beating and draining meanwhile — and the
 * children's nice value started only the engine tick: both are gone with the engine, TASKS #672, and events.json's daemon.spawn*
 * / child_nice with them, W1224.) */

/*@ events.json: rendered only when the model changed (or forced), and then written — r626 (W713 P5): the rendering carries
 * daemon.wakes, which moves at every wake-up, so two renderings always differ and the CRC-32 compare that used to decide
 * "unchanged" (a quarter of a rendering's cost) found nothing any more. WHEN is the caller's: a material change at most every NGD_PUB_MIN_MS, a
 * counters-only one (evm.lazy, r626 W713 P3) NGD_EV_LAZY_MS after the last rendering (NGD_PUB_MIN_MS while a page watches),
 * and at once (docs_flush) on SIGUSR2; SIGUSR1 forces. */
static void events_publish(bool force)
{
	strbuf sb;
	int r;
	if (!force && !evm.dirty && !evm.lazy) return;
	evm.dmn.renders[NGD_DOC_EVENTS]++;                  /* (this rendering included) */
	sb_init(&sb, ev_doc, sizeof ev_doc);
	ngd_ev_json_body(&sb, &evm, NGD_VERSION, my_pid);
	evm.dirty = evm.lazy = false;
	ev_last_ms = mono_ms();
	r = omng_publish(&ev_pub, &sb, true);
	srv_update(&srv_ev, &sb, &ev_pub, r);               /*@ W895 */
	ev_pub_next_ms = mono_ms() + NGD_PUB_MIN_MS;
	if (r == 1) {
		evm.dmn.writes[NGD_DOC_EVENTS]++;
	} else if (r < 0) {
		evm.dirty = true;                               /* retry after the rate-limit gap */
		if (ev_pub.failures == 1) ngd_log(LOG_ERR, "cannot write %s (%d)", P_events, r);
	}
}

/*@ r626 (W713 P3): when a counters-only change of events.json is due */
static u64 ev_lazy_due(void)
{
	return ev_last_ms + (ngd_live_watched() ? NGD_PUB_MIN_MS : NGD_EV_LAZY_MS);
}

/* Every document as it is NOW, without the rate limits (each still rendered only when something it shows moved, and written
 * only when it differs): on SIGUSR2 — a reader such as the logger asking for current documents without SIGUSR1's live dump.
 */
static void docs_flush(void)
{
	json_publish(false);
	events_publish(false);
	drops_publish(false);
}

/*@ ================================================================================== the object omci_ngd (W895)
 * TASKS #657 C1 + C3 (W886 §4.2-§4.3; ngd_ubus.h, ngd_api.h; STATUS_SCHEMA §34). Every answer is made at the call from what
 * the daemon holds — no file is read. `status` hands out ngd.json's last publication; `events` first takes the step the loop
 * would take for events.json at this moment (its own dirty / lazy rule: the write the loop makes later in this wake-up, made
 * now — never one more), then hands out its text; both with R1's version; `publish` = SIGUSR2 (both documents now, each
 * written only when it differs); `live` / `inventory` are the sampler's (ngd_live_sys.c). */
static bool events_due(u64 now)
{
	return (evm.dirty && now >= ev_pub_next_ms) || (evm.lazy && now >= MAX(ev_lazy_due(), ev_pub_next_ms));
}

static int api_doc(const struct srv_doc *d, const char *body, const struct omng_pub *p, const struct ngd_ub_call *c,
		   const struct ngd_ub_rb *rb)
{
	void *u = rb->u;
	if (!d->ok) {
		rb->boolean(u, "ok", false);
		rb->str(u, "error", "no_document");
		return 0;
	}
	rb->boolean(u, "ok", true);
	rb->u64(u, "seq", d->seq);
	if (c->have_seq && c->seq == d->seq) {
		rb->boolean(u, "unchanged", true);
		return 0;
	}
	if (rb->text_open(u, "doc") < 0 || rb->text_put(u, body, d->len) < 0 || rb->text_put(u, p->tail, p->tail_len) < 0) {
		rb->text_abort(u);
		return (int)NGD_UB_ERR;
	}
	rb->text_close(u);
	return 0;
}

static int api_call(const struct ngd_ub_call *c, const struct ngd_ub_rb *rb)
{
	u64 now = mono_ms();
	switch (c->method) {
	case NGD_UB_M_LIVE:
		return ngd_live_api_live(c, rb);
	case NGD_UB_M_INVENTORY:
		return ngd_live_api_inventory(c, rb);
	case NGD_UB_M_STATUS:
		/* the last publication: the loop renders ngd.json at the end of every wake-up once its gap passed, and its step reads
		 * omci.log's header — taken here per call it would be a read the loop does not make */
		return api_doc(&srv_ngd, json_doc, &pub, c, rb);
	case NGD_UB_M_EVENTS:
		if (events_due(now)) events_publish(false);     /* the loop's own rule for events.json, now */
		return api_doc(&srv_ev, ev_doc, &ev_pub, c, rb);
	case NGD_UB_M_PUBLISH: {
		struct ngd_ub_counts k;
		void *u = rb->u;
		u32 calls = 0;
		docs_flush();
		ngd_ub_counts(&k);
		for (u32 i = 0; i < NGD_UB_M__N; i++) calls += k.calls[i];
		rb->boolean(u, "ok", srv_ngd.ok && srv_ev.ok);
		rb->u64(u, "status_seq", srv_ngd.seq);
		rb->u64(u, "events_seq", srv_ev.seq);
		rb->u32(u, "inv_seq", ngd_live_inv_seq());
		rb->u32(u, "ev", ann.ev);
		rb->u32(u, "ev_sent", ann.sent);
		rb->u32(u, "ev_undelivered", ann.undelivered);
		rb->u32(u, "ev_lost", ann.lost);
		rb->u32(u, "calls", calls);
		rb->u32(u, "bad_args", k.bad_args);
		rb->u32(u, "reply_dropped", k.reply_dropped);
		rb->u32(u, "reply_fail", k.reply_fail);
		return 0;
	}
	case NGD_UB_M_SFP_RELOAD:
	case NGD_UB_M_SFP_DEBUG:
	case NGD_UB_M_SFP_PEEK: {
		/* the EEPROM monitor's old process signals — SIGHUP (an sfp_eeprom commit: re-read its settings, apply the A0
		 * fields), SIGUSR1 (debug output on / off), SIGUSR2 (one debug dump, then ten host-write passes) */ /*@ W933 */
		int sig = c->method == NGD_UB_M_SFP_RELOAD ? SIGHUP : c->method == NGD_UB_M_SFP_DEBUG ? SIGUSR1 : SIGUSR2;
		int r = ngd_mod_signal(&mods[MOD_SFP], sig);
		rb->boolean(rb->u, "ok", r == 0);
		if (r) rb->str(rb->u, "error", r == -EPIPE ? "the EEPROM monitor is not running" : "the EEPROM monitor is busy");
		return 0;
	}
	default:
		return (int)NGD_UB_ERR;
	}
}

/* the events' way out (ngd_api.h): the libubus side */
static bool sk_subscribed(void *u) { (void)u; return ngd_ub_ev_subscribed(); }
static const struct ngd_ub_rb *sk_begin(void *u) { (void)u; return ngd_ub_ev_begin(); }
static int sk_send(void *u, const char *type) { (void)u; return ngd_ub_ev_send(type); }
static const struct ngd_api_evsink ev_sink = { NULL, sk_subscribed, sk_begin, sk_send };

/* ================================================================================== /etc/config/gpon */
static long gpon_read(struct stat *s)
{
	int fd = open(P_gpon, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	long n;
	if (fd < 0) return fd;
	if (fstat(fd, s)) { close(fd); return -EIO; }
	n = io_read_full(fd, gbuf, NGD_GPON_MAX);
	close(fd);
	if (n < 0) return n;
	gbuf[n] = 0;
	if ((u64)s->st_size > NGD_GPON_MAX)
		ngd_log(LOG_WARNING, "%s is %lld bytes; parsed the first %u", P_gpon, (long long)s->st_size, NGD_GPON_MAX);
	return n;
}

static bool key_differs(const struct stat *s)
{
	return !gkey.have || gkey.dev != s->st_dev || gkey.ino != s->st_ino || gkey.size != s->st_size ||
	       gkey.mt_s != (u32)s->st_mtim.tv_sec || gkey.mt_ns != (u32)s->st_mtim.tv_nsec;
}

static void key_store(const struct stat *s)
{
	gkey.have = true;
	gkey.dev = s->st_dev;
	gkey.ino = s->st_ino;
	gkey.size = s->st_size;
	gkey.mt_s = (u32)s->st_mtim.tv_sec;
	gkey.mt_ns = s->st_mtim.tv_nsec;
}

/*@ Returns true when the config was (re)parsed. A missing or unreadable file keeps the last config (Wake did too:
 * his stat() failure skipped the reload). */
static bool gpon_check(bool force)
{
	struct stat s;
	int r = stat(P_gpon, &s);
	if (r < 0) r = -errno;
	if (r) {
		if (!gkey.missing) ngd_log(LOG_WARNING, "%s: %d; keeping the last config", P_gpon, r);
		gkey.missing = true;
		return false;
	}
	gkey.missing = false;
	if (!force && !key_differs(&s)) return false;
	long n = gpon_read(&s);
	if (n < 0) {
		ngd_log(LOG_WARNING, "read %s: %ld; keeping the last config", P_gpon, n);
		return false;
	}
	key_store(&s);
	trace_on = ngd_trace_enabled(gbuf, (size_t)n);                   /* gpon.onu.omci_record: the one option read here */
	return true;
}

static void cfg_refresh(bool force)
{
	(void)gpon_check(force);
}

/* ================================================================================== children */
/*@ W933: by pid — the guardian is this daemon's only child (the engine tick was the other until TASKS #672); a module's children
 * (the EEPROM monitor's hand-over and reboot sequence, ocal's fw_setenv) are waited for by the module itself */
static long reap_one(int *status)
{
	long w;
	if (guard_pid <= 0)
		return 0;
	while ((w = waitpid(guard_pid, status, WNOHANG)) < 0 && errno == EINTR) {}
	return w > 0 ? w : 0;
}

static void reap(void)
{
	for (u32 k = 0; k < 32u; k++) {
		int status = 0;
		long w = reap_one(&status);
		if (w <= 0) return;                       /* none of ours exited */
		if (w == guard_pid) {                     /* restarted by guard_ensure at the end of this wake-up */
			guard_pid = 0;
			evm.guard_running = false;
			evm.dirty = true;
			if (guard && !__atomic_load_n(&guard->ready, __ATOMIC_ACQUIRE)) {
				/*@ W892: it ended before it was set up (a usage error, an unmappable or foreign page; W1436: or a signal —
				 * a crash at its start, the OOM killer; our own kills never come here, guard_kill waits for them):
				 * restarting it at once could fail the same way at every wake-up — give the handles up, as a failed
				 * start does; the subscription is retried every NGD_EV_RETRY_MS, a new guardian with it */
				if (WIFSIGNALED(status))
					ngd_log(LOG_ERR, "cannot start the event guardian (it was killed by signal %d): events not subscribed",
						WTERMSIG(status));
				else
					ngd_log(LOG_ERR, "cannot start the event guardian (it exited with code %d): events not subscribed",
						WEXITSTATUS(status));
				for (int d = 0; d < 2; d++)
					if (dev_fd[d] >= 0) dev_down(d, -ECHILD, "guardian");
				continue;
			}
			ngd_log(LOG_WARNING, "the event guardian (pid %ld) ended with status 0x%x; restarting it", w, (u32)status);
			continue;
		}
		if (WIFSIGNALED(status) || WEXITSTATUS(status))
			ngd_log(LOG_NOTICE, "child pid %ld ended with status 0x%x", w, (u32)status);
	}
}

/* ================================================================================== omcid, as its events show it */
/*@ TASKS #632 N2.7 (W828; DESIGN_N2 §2.9): what omcid's documents and the stats page told this daemon at its 2-s look (N2.3-N2.6) —
 * and lib_hook's datagrams before — comes as the events of omcid's ubus object (ngd_ubus.h), each at its moment:
 *   · a new omcid process — a new `omcid` object (UP): its pid from omcid.json, once (the instance count; the provider has
 *     talked to it when its `detect.down_seen` says so);
 *   · the OLT's MIB reset — mib.reset by "olt": ngd.json state.resets, the shaper rescan (W650);
 *   · the OLT's identity — olt.identity from the OLT (origin "olt"): ngd.json olt.
 * (TASKS #672: omci.provisioned / omci.refused / omci.stall / recipe.run / policy.loaded fed the deleted engine; not subscribed.)
 * The handler only records (it runs inside libubus's dispatch); nothing here calls libubus. */
static void on_omcid(const struct ngd_ub_ev *e)
{
	u32 r = ngd_omcid_event(&st, e, mono_s());
	if (r & NGD_OE_UP)
		omcid_pending = true;                    /* omcid.json read at the loop's next step (omcid_look) */
	if (r & NGD_OE_DOWN)
		ngd_log(LOG_INFO, "omcid's ubus object went away (omcid ended); waiting for the next one");
	if (r & NGD_OE_RESET) {
		st_lazy = true;
		ngd_live_shaper_rescan();                /* the OLT provisions the queues / shapers after a MIB reset */ /*@ W650 */
	}
	if (r & NGD_OE_STATE)
		st_dirty = true;
}

static void ub_log(int prio, const char *msg)
{
	ngd_log(prio, "%s", msg);
}

/* a new omcid object: its pid from omcid.json (written at omcid's start, before it connects to ubusd). A document that cannot be
 * read yet is tried again at the next 2-s check */
static void omcid_look(void)
{
	static char doc[OMNG_OMCID_DOC_MAX];
	struct ngd_omcid_facts f;
	long n;
	if (!omcid_pending)
		return;
	n = io_read_file(P_omcid_doc, doc, sizeof doc);
	if (n <= 0 || !ngd_omcid_facts_parse(doc, (size_t)n, &f))
		return;
	omcid_pending = false;
	if (ngd_state_instance(&st, f.pid)) {
		if (omcid_looked)
			ngd_log(LOG_INFO, "omcid instance %u (pid %u)", st.instances, st.last_pid);
		st_dirty = true;
	}
	omcid_looked = true;
}

/* the connection: connected once, re-connected after a loss every NGD_UB_RETRY_MS (one log line while it stays down) */
static void ub_tick(u64 now)
{
	int r;
	if (ngd_ub_fd() >= 0 || now < ub_next_ms)
		return;
	r = ngd_ub_connect();
	if (r == 0) {
		if (ub_logged_down)
			ngd_log(LOG_INFO, "connected to ubusd again: following omcid's events");
		ub_logged_down = false;
		return;
	}
	/* a ubusd that does not answer held this loop NGD_UB_SYNC_MS: the next try waits 5 retry periods, so a wedged ubusd costs at
	 * most a fifth of the loop's time (the heartbeat and the drains run between the tries) */
	ub_next_ms = mono_ms() + (r == -3 ? 5u * NGD_UB_RETRY_MS : NGD_UB_RETRY_MS);
	if (!ub_logged_down)
		ngd_log(LOG_NOTICE, "ubusd is not reachable: omcid's events wait (retrying every %u s)",
			(NGD_UB_RETRY_MS + 999u) / 1000u);
	ub_logged_down = true;
}

/* ================================================================================== main */
static int run(void)
{
	static const int sigs[] = { SIGTERM, SIGINT, SIGQUIT, SIGHUP, SIGCHLD, SIGUSR1, SIGUSR2 };
	struct pollfd pf[5];
	int lock_fd, r, rc = 0;
	bool quit = false;
	u64 next_check;

	r = selfpipe_install(sigs, ARRAY_LEN(sigs));
	if (r) { ngd_log(LOG_ERR, "signals: %d", r); return 1; }
	r = ensure_dir(P_dir);
	if (r) { ngd_log(LOG_ERR, "mkdir %s: %d", P_dir, r); return 1; }
	(void)gpon_check(true);
	lock_fd = open(P_lock, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB)) {
		ngd_log(LOG_ERR, "another omci_ngd holds %s; exiting", P_lock);
		return 1;
	}
	mods_start();                                     /* the EEPROM monitor and ocal, at once (never two of them: the lock) */ /*@ W933 */
	state_restore();
	ngd_log(LOG_INFO, "ready: omcid instances seen %u, MIB resets %u", st.instances, st.resets);
	state_write();
	pub.t0_ms = mono_ms();
	my_pid = getpid();
	/*@ TASKS #632 N2.7: omcid's events — after the signal handlers (uloop_init installs its own only where none is set), before
	 * the first document (it shows the connection) */
	ngd_ub_setup(UBUS_SOCK, on_omcid, ub_log);
	ub_tick(mono_ms());
	omcid_look();                                     /* the omcid there now (no log line at this first look) */
	omcid_looked = true;                              /* from here a new omcid process is news (logged) */
	json_publish(true);                               /* the document exists from the start */
	ngd_ev_init(&evm);
	nb_open();                                        /* before the first PLOAM can name a neighbour */ /*@ TASKS #786 */
	ovf_restore();
	/* an ONU handle an earlier omci_ngd of this boot gave up (the overflow cap) is not read for the rest of the boot */ /*@ W1288 */
	if (evm.ovf_blocked) ngd_ev_gap_open(&evm, NGD_DEV_ONU, NGD_GAP_OVERFLOW, mono_ms());
	subscribe(mono_ms());
	events_publish(true);
	drop_open(mono_ms());                             /* after the subscription (its cursors start at the rings' counts) */ /*@ TASKS #701 */
	drops_publish(true);
	ngd_live_set_drop(drop_sample);                   /* before begin: the 5-s read's first sample goes to the recorder */
	ngd_live_set_slow(slow_sample);                   /* the Rx-dip rule at every SLOW sample */ /*@ TASKS #878 */
	ngd_live_begin(mono_ms(), my_pid, ngd_log);
	ngd_live_set_yield(live_yield);                   /* after begin: its first writes run before the loop's first drain */
	/* the object omci_ngd — now that every document it hands out exists; the events start from
	 * the rings as they are now (the first look only takes the marks) */ /*@ W895 (TASKS #657 C1 + C3) */
	ngd_ub_serve(api_call);
	ngd_api_announce(&ann, &evm, ngd_live_inv_seq(), &ev_sink);
	next_check = mono_ms() + NGD_CHECK_MS;
#ifdef NGD_SANDBOX
	sbx_react_ms = sbx_ms("./react.delay");
#endif

	while (!quit) {
		u64 now = mono_ms(), wake = next_check;
		bool force = false, dump = false, flush = false;
		u32 npf = 1;
		int ix_dev[2] = { -1, -1 }, ix_ub = -1;
		pf[0].fd = selfpipe_fd(); pf[0].events = POLLIN; pf[0].revents = 0;
		if (ngd_mod_done_fd(&mods[MOD_SFP]) >= 0) {   /* the monitor's end wakes this loop (no poll of it otherwise) */ /*@ W933 */
			pf[npf].fd = ngd_mod_done_fd(&mods[MOD_SFP]); pf[npf].events = POLLIN; pf[npf].revents = 0;
			npf++;
		}
		if (modst.restart_ms && modst.restart_ms < wake) wake = modst.restart_ms;
		for (int d = 0; d < 2; d++) {
			if (dev_fd[d] < 0) {
				if (sub_next_ms < wake) wake = sub_next_ms;
				continue;
			}
			if (d == NGD_DEV_OPTIC && now < optic_next_ms) {   /* throttled: wake up for it, do not poll it */
				if (optic_next_ms < wake) wake = optic_next_ms;
				continue;
			}
			ix_dev[d] = (int)npf;
			pf[npf].fd = dev_fd[d]; pf[npf].events = POLLIN; pf[npf].revents = 0;
			npf++;
		}
		if (ngd_ub_fd() >= 0) {                       /*@ TASKS #632 N2.7: omcid's events */
			ix_ub = (int)npf;
			pf[npf].fd = ngd_ub_fd(); pf[npf].events = POLLIN; pf[npf].revents = 0;
			npf++;
		} else if (ub_next_ms < wake) {
			wake = ub_next_ms;                        /* the next connection attempt */
		}
		if (evm.dirty && ev_pub_next_ms < wake) wake = ev_pub_next_ms;
		if (evm.lazy && !evm.dirty) {                 /* r626: counters only */
			u64 lz = MAX(ev_lazy_due(), ev_pub_next_ms);
			if (lz < wake) wake = lz;
		}
		if (ovf_resume_ms && ovf_resume_ms < wake) wake = ovf_resume_ms;
		if (ngd_drop_next(&drop) < wake) wake = ngd_drop_next(&drop);   /* the open record's end */ /*@ TASKS #701 */
		if (drop.changed && !drop.mem_low && drop_pub_next_ms < wake) wake = drop_pub_next_ms;
		{
			u64 ld = ngd_live_next();                 /* the sampler's next FAST / SLOW tick */ /*@ TASKS #498 */
			if (ld < wake) wake = ld;
		}
		r = poll(pf, npf, wake > now ? (int)MIN(wake - now, 0x7fffffffu) : 0);
		if (r < 0) r = -errno;
#ifdef NGD_SANDBOX
		if (sbx_react_ms) mono_sleep_ms(sbx_react_ms);
#endif
		evm.dmn.wakes++;
		/*@ ⛔ FIRST, before any other work (W490 X1): the heartbeat (and the re-enable after a stall), then the driver
		 * FIFOs. Nothing that can take time runs between the wake-up and the ONU drain. */
		now = mono_ms();
		guard_beat(now);
		wake_begin(now);
		drop_close_check(now);                            /* a due close before the drains (no slow work: a pull of
		                                                   * the mapped log, once per record) */ /*@ TASKS #701 */
		for (int d = 0; d < 2; d++) {
			short ev = ix_dev[d] >= 0 ? pf[ix_dev[d]].revents : 0;
			if (ev & POLLIN) drain_dev(d, now);
			else if ((ev & (POLLERR | POLLHUP | POLLNVAL)) && dev_fd[d] >= 0) dev_down(d, -EIO, "poll");
		}
		ovf_tick(now);
		if (r < 0 && r != -EINTR) {
			ngd_log(LOG_ERR, "poll: %d", r);
			mono_sleep_ms(100);                         /* never a busy loop, even on a persistent error */
		}
		for (u32 k = 0; k < 16; k++) {
			int sig = selfpipe_next();
			if (!sig) break;
			if (sig == SIGTERM || sig == SIGINT || sig == SIGQUIT) quit = true;
			else if (sig == SIGHUP) force = true;
			else if (sig == SIGUSR1) dump = true;
			else if (sig == SIGUSR2) flush = true;   /* r626: the documents now, no live dump */
		}
		wake_phase("drain");
		reap();                                           /* every wake-up: a lost SIGCHLD never leaves a zombie */
		wake_phase("reap");
		if (quit) break;
		mods_check(mono_ms());                            /* a module that ended; the monitor's due restart */ /*@ W933 */
		/*@ TASKS #632 N2.7: omcid's events (after the drains: nothing slow before the ONU FIFO), then a connection attempt when
		 * there is none (bounded: ngd_ubus.h NGD_UB_SYNC_MS) */
		if (ix_ub >= 0 && (pf[ix_ub].revents || ngd_ub_fd() >= 0) &&
		    ngd_ub_service(pf[ix_ub].revents & (POLLIN | POLLERR | POLLHUP)) < 0) {
			ub_next_ms = mono_ms() + NGD_UB_RETRY_MS;
			ngd_log(LOG_NOTICE, "the connection to ubusd was lost; retrying every %u s", (NGD_UB_RETRY_MS + 999u) / 1000u);
			ub_logged_down = true;
		}
		ub_tick(mono_ms());
		omcid_look();
		wake_phase("ubus");
		now = mono_ms();
		if (force || now >= next_check) {
			cfg_refresh(force);
#ifdef NGD_MODULES
			if (force && pon_hal_is_active())
				(void)ngd_mod_signal(&mods[MOD_SFP], SIGHUP);
#endif
			ngd_ub_retry_obj();                       /* W895: the object, when this connection could not add it */
			next_check = now + NGD_CHECK_MS;
			if (st_lazy) st_dirty = true;
			pon_hal_ev_poll(now);
			ngd_ev_tick(&evm, now);
#ifdef NGD_SANDBOX
			{	/*@ TEST BUILD ONLY: ./looks counts the 2-s looks (integ.py looks_after; the stats page's clock word,
				 * which this look rewrote until TASKS #632 W832, was the sandbox's marker) */
				static u32 looks;
				char lb[16];
				int ln = snprintf(lb, sizeof lb, "%u\n", ++looks);
				(void)io_replace_file("./looks", lb, (size_t)ln, 0644);
			}
#endif
			wake_phase("check");
		}
		if ((dev_fd[0] < 0 || dev_fd[1] < 0) && now >= sub_next_ms) subscribe(now);
		guard_ensure();                                   /* a subscribed handle always has its guardian */
		wake_phase("subscribe");
		if (st_dirty) state_write();
		if (dump) json_publish(true);                     /* "dump now": at once, whatever the rate limit */
		else if (mono_ms() >= pub_next_ms) json_publish(false);
		wake_phase("ngd.json");
		if (dump) events_publish(true);
		else if (evm.dirty && mono_ms() >= ev_pub_next_ms) events_publish(false);
		else if (evm.lazy && mono_ms() >= MAX(ev_lazy_due(), ev_pub_next_ms)) events_publish(false);
		if (flush && !dump) docs_flush();
		wake_phase("events.json");
		drop_pull(mono_ms(), false);                      /* the open record's OMCI, then its document */ /*@ TASKS #701 */
		drops_publish(dump);
		wake_phase("drops");
		/*@ TASKS #498: the live sampler LAST — every drain of this wake-up is done (W490 X1). A driver element that
		 * arrives while it samples wakes the next poll at once (POLLIN is level-triggered). */
		ngd_live_tick(mono_ms(), dump);
		/* the material changes of this wake-up (the drains' ring entries, the SLOW tick's inventory)
		 * as the object's events — nothing is built while nobody subscribes */ /*@ W895 (TASKS #657 C3) */
		ngd_api_announce(&ann, &evm, ngd_live_inv_seq(), &ev_sink);
		wake_phase("live");
		wake_end();
	}
	u64 stop_t0 = mono_ms();
	mods_stop();                                      /* first — the EEPROM monitor's pending env saves */
	if (st_dirty || st_lazy) state_write();
	json_publish(false);
	events_publish(false);
	drops_publish(true);                              /* the store keeps the records; the document says so too */ /*@ TASKS #701 */
	guard_kill();
	for (int d = 0; d < 2; d++) ngd_drv_close(dev_fd[d]);
	mods_env_done(stop_t0);
	ngd_log(LOG_INFO, "exiting");
	return rc;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	umask(022);
#ifdef NGD_SANDBOX
	/* TEST BUILD ONLY: every path is relative to $OMCI_NGD_ROOT (must be absolute and exist). */
	const char *root = getenv("OMCI_NGD_ROOT");
	if (!root || root[0] != '/' || chdir(root)) {
		io_write_str(2, "omci_ngd(sandbox): OMCI_NGD_ROOT must name an existing absolute directory\n");
		return 2;
	}
	slog_open("omci_ngd", SLOG_PID | SLOG_STDERR, LOG_DAEMON);
	slog_set_socket("./dev/log");
#else
	slog_open("omci_ngd", SLOG_PID, LOG_DAEMON);
#endif
	log_refill_ms = mono_ms();
	if (argc == 1) return run();
	bool help = argc == 2 && (str_eq(argv[1], "--help") || str_eq(argv[1], "-h"));
	int fd = help ? 1 : 2;
	if (!help) {
		io_write_str(2, "omci_ngd: unknown argument '");
		io_write_str(2, argv[1]);
		io_write_str(2, argc > 2 ? "' (or too many arguments)\n" : "'\n");
	}
	io_write_str(fd, "usage: omci_ngd\n"
			 "  (no argument)  run in the foreground: ngd.json and events.json (omcid's events, the driver events),\n"
			 "                 the live samples, the EEPROM monitor and the calibration server\n");
	return help ? 0 : 2;
}
