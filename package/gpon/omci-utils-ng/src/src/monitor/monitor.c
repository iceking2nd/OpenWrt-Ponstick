/* SPDX-License-Identifier: GPL-2.0-only */
/*@ monitor.c — OUR /usr/libexec/omci-ng/monitor ("unified_monitor"; stock2's sat in the vendor directory), the omng applet that replaced stock2's.
 *
 * omci-utils-ng, W476 (2026-09-25). Contract: the SHIPPED stock2 ELF (md5 272e9bf3…), as measured by W467
 * (port_scoping/omci_utils/SPEC_CONFIG_ONU_MONITOR.md §4) and re-measured by W476 (IMPL_MONITOR.md). User decisions
 * D1/D2 (DECISIONS.md) are applied. Design and every deliberate difference: port_scoping/omci_utils/IMPL_MONITOR.md.
 *
 * SHAPE: one foreground process for procd (no argv, prints nothing, never exits except after issuing a reboot or on
 * SIGTERM). One timerfd (1 s) drives an struct evloop; there is no sleep() in the steady state and no process spawned per
 * tick: the driver is read with ioctls on long-lived fds of /dev/onu0 and /dev/optic0, the kernel log from
 * /dev/kmsg, UCI and the U-Boot env natively. Processes are spawned (execve with an argv vector, never a shell
 * string) only for: `ubus call omcid me.get` (the OLT type's two reads, until it is known, at most 30 attempts per process,
 * as stock's omci_pipe meadg), ping (only with the LCT option on), an env write (only when a value CHANGES: this program's
 * own `--env-write`, W1363), the reboot paths (`ubus call omcid cli` for stock's `omci_pipe meas 256 0 6 1` before a
 * COP reboot — W914), and the Connection assistant's `omci_assist auto` at the module's own repair's wakes (W1462 AO: aw_tick).
 *
 * STOCK CADENCE KEPT: a "tick" is 1 s, or 2 s when the LOS check is active and finds the signal present (stock's
 * `sleep(1)` before its edge re-read); the O5 block runs every 5 ticks, LCT/FIFO/COP every 15, all of them at tick 0.
 * Options counted in checks (totalrebootwait, total_lct_wait) therefore keep their stock wall-clock meaning.
 */
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "arena/arena.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "evloop/evloop.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include "gpon/pon_hal.h"
#include "ucf/ucf.h"
#include "uenv/uenv.h"
#include <string.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/timerfd.h>
#include "mon_core.h"
#include "omng_status.h"
#include "omng_lct.h"
#include "omng_mac_home.h"   /* THE MAC rule: the restore writes each MAC into its home (N3) */
#include "omng_cmdline.h"
#include "omng_ubus.h"
#include "omng_env.h"
#include "omng_reboot.h"
#include "omng_single.h"
#include "../common/omng_paths.h"

/* THE SINGLE MTD SWITCH of the monitor's env write: 1 in the shipped program (src/monitor/tool.mk OMNG_FL_monitor), 0 in
 * every test build — omng_env.h's guard writes a char-device env only with it on */ /*@ W1363 */
#ifndef MONITOR_MTD_WRITE
#error "MONITOR_MTD_WRITE is the monitor's single MTD-write switch; set it (0 or 1) in src/monitor/tool.mk"
#endif

#define MON_VERSION "omci-utils-ng monitor 1.3+image"   /* 1.2: gpon.onu.fifo_overflow_action; 1.3: stuck check per omcid instance + "answers no OMCI" */ /*@ #465; W757 */

/* ------------------------------------------------------------------------------------------- paths / ABI */
#define P_GPON_CONF "/etc/config/gpon"
#define P_GPON_DELTA "/tmp/.uci/gpon"
#define P_STATUS OMNG_STATUS_DIR "/monitor.json"            /* STATUS_SCHEMA.md */
#define P_REBOOTTRYNUM "/tmp/reboottrynum"
#define P_OLTSTATUS1 "/tmp/oltstatus1"
#define P_OLTSTATUS2 "/tmp/oltstatus2"
#define P_KMSG "/dev/kmsg"
#define P_ONE_CLICK "/tmp/log/one_click"
#define P_ONE_CLICK_DST "/root/one_click"
/* the OLT type's two reads ask omcid's ubus `me.get` (STATUS_SCHEMA "omcid ubus API")
 * — the attribute's bytes as `raw` hex, meadg's own core (omcid_cli.h "THE SHARED CORE"); until then an
 * `omci_pipe meadg` child each. No -t: the job's own bound (6 s) ends it. */ /*@ W908 (#658, one way) */
#define B_UBUS "/bin/ubus"
#define B_DEBUG OMNG_BIN_DEBUG
/* the env write runs in a child — the INSTALLED program's monitor applet (`--env-write`), whatever binary this process is;
 * so THIS process's MTD switch and installed-program check gate the start of that child (env_child_may_write) */ /*@ W1363; W1368 */
#define B_ENVW OMNG_BIN_MONITOR
#define P_ONU_STATUS "/proc/driver/onu/status"      /* mod_onu's "OMCI downstream = N" */ /*@ TASKS #583 */
#define B_CONFIG_ONU OMNG_BIN_CONFIG_ONU   /* `omcid_restart_process`: omcid's PROCESS restart */ /*@ TASKS #620 */

/* optic BOSA ioctls (OPTIC_BOSA_MAGIC 207): our port's drv_optic_bosa_interface.h, identical to the 7.5.1 ids */
#define FIO_BOSA_TX_ENABLE MIPS_IO(207, 6)                       /* 0x2000cf06 */
#define FIO_BOSA_RX_STATUS_GET MIPS_IOR(207, 12, 32)             /* 0x4020cf0c */
#define FIO_BOSA_TX_STATUS_GET MIPS_IOR(207, 13, 24)             /* 0x4018cf0d */
/* LAN (LAN_MAGIC 7): drv_onu_abi751_tables.c GE(0x80040705 / 0x80040706) */
#define FIO_LAN_PORT_ENABLE MIPS_IOW(7, 5, 4)
#define FIO_LAN_PORT_DISABLE MIPS_IOW(7, 6, 4)
/*@ PSM (PSM_MAGIC 8): oracle mod_onu psm_func_tbl entry 2 (.rodata 0x1be50) = { 0x40080802, in 0, out 8,
 * psm_fsm_state_get@0x3f8f8 }; the handler returns { ctrl+0x13570 (state_curr), ctrl+0x13574 (state_prev) } under the
 * PSM lock. The FSM dispatches its state handlers on that word (@0x4008c, table .rodata 0x1bff0) and switches the laser
 * off on entry to state 6 WATCH (@0x4075c) and 4 ASLEEP (@0x40af4), AFTER the state store (@0x40168): a TX-off read
 * followed by this read always sees the power-save state (W492, F6). */
#define FIO_PSM_FSM_STATE_GET MIPS_IOR(8, 2, 8)
_Static_assert(FIO_PSM_FSM_STATE_GET == 0x40080802u, "psm fsm state get id");
_Static_assert(FIO_BOSA_RX_STATUS_GET == 0x4020cf0cu && FIO_BOSA_TX_STATUS_GET == 0x4018cf0du, "bosa ids");
_Static_assert(FIO_BOSA_TX_ENABLE == 0x2000cf06u, "bosa tx enable id");
_Static_assert(FIO_LAN_PORT_ENABLE == 0x80040705u && FIO_LAN_PORT_DISABLE == 0x80040706u, "lan port ids");

struct bosa_rx {                  /* struct optic_bosa_rx_status, 32 B packed */
	u32 rx_enable, meas_power_1490_rssi;
	u16 meas_voltage_1490_rssi, meas_current_1490_rssi, meas_voltage_1550_rf, meas_voltage_1550_rssi;
	u32 loss_of_signal, loss_of_lock, power_threshold_high, power_threshold_low;
} __attribute__((packed));
struct bosa_tx {                  /* struct optic_bosa_tx_status, 24 B packed */
	u32 tx_enable;
	u16 bias_current, modulation_current;
	u32 power;
	u16 laser_threshold, slope_efficiency;
	u32 power_threshold_high, power_threshold_low;
} __attribute__((packed));
_Static_assert(sizeof(struct bosa_rx) == 32 && sizeof(struct bosa_tx) == 24, "bosa status sizes");
_Static_assert(__builtin_offsetof(struct bosa_rx, loss_of_signal) == 16, "loss_of_signal at +0x10");

/* The test build (monitor_sim) overrides this weak hook to shrink the monitor second; the shipped build has none. */
__attribute__((weak)) void mon_sim_hook(u32 *tick_ms);
__attribute__((weak)) void mon_sim_hook(u32 *tick_ms) { (void)tick_ms; }

/* ---------------------------------------------------------------------------------------------- state */
#define MAX_JOBS 4
struct job;
typedef void (*job_done_fn)(struct job *j, int status);
struct job {
	bool on;
	int pid, fd, timer;
	u32 len;
	job_done_fn done;
	char out[4096];
};
struct fsig { u64 ino; s64 size; s32 mt; u32 mtn; bool exists; };

static struct {
	struct mon_cfg cfg;
	u32 tick_ms;
	u64 t0;
	struct evloop loop;
	int tfd;
	int onu_fd, optic_fd;
	bool onu_err_logged, optic_err_logged, onu_ioerr_logged, optic_ioerr_logged;
	struct fsig sig_conf, sig_delta;
	bool cfg_read;                             /* the gpon file was read at least once (M.cfg holds the user's options) */ /*@ #574 */
	bool cfg_retry;                            /* the last read failed transiently (a lock): retried at the next tick */ /*@ #574 */
	int cfg_err;                               /* the last read's error (0 = read): one line per new failure */ /*@ #574 */
	/* tick emulation */
	u32 tick;
	bool mid;
	int optic_logflag, omcid_logflag;
	bool vlandebug_live;
	/* LOS / TX */
	int los_prev, los_now;
	bool los_ignored_logged;
	u32 los_ignored_at;
	struct mon_los los;
	struct mon_tx tx;
	struct bosa_rx rx; bool rx_ok;
	struct bosa_tx txs; bool txs_ok;
	struct gpon_ploam_state ploam; bool ploam_ok;
	u32 psm[2]; bool psm_ok;                   /* state_curr, state_prev (FIO_PSM_FSM_STATE_GET) */
	/* vlanexec (O5) block */
	char last_state;
	int vlan_logflag, rebootwaitnum, reboottrynum, offline_log_count;
	u32 totalizerflag;                         /* stock's counter, never read (N4: unsigned, no overflow UB) */
	bool retry_unknown_logged;
	bool line_off_logged;                      /* "the line is down by gpon.onu.line" said once per off period */
	int collectflag, olt_retry, olt_logflag;
	char olt_type[64], olt_45[64];
	bool olt_busy;
	bool env_checked;
	u32 o5_since_env;
	u32 env_backoff, env_retry_at;             /* F8: a failed reboottry reset waits 60 s, doubling to 1 h */
	/* monitomcid block */
	int lctwaitnum, lcttrynum;
	bool lct_busy, lct_lost1, lct_ip_logged, cop_logged;
	int lct_timer;
	bool lct_port_off;                         /* F4: LAN port 0 is disabled by US (published, so a new instance repairs it) */
	s32 cop_err; bool cop_ok;
	/* kernel log counts, one scan per second at most. F10: one persistent /dev/kmsg reader reads only NEW records and
	 * remembers the sequence numbers of the matching ones (ks); a fresh reader's first record tells which of them the
	 * ring has since dropped, so the counts stay whole-ring counts (stock's `dmesg | grep -c`) at O(new records). */
	struct mon_kcount kc;                      /* the counts (fifo_overflow, fsm_o5, ploam_lost) */
	bool kc_ok;
	u32 kc_at;
	bool kmsg_fallback_logged, kseq_full_logged;
	int kfd;
	int kfd_old;                               /* the rewound reader for the oldest sequence (-1 = not open) */ /*@ D3 */
	bool kfd_old_failed;                       /* its rewind failed once: fresh readers from then on */
	struct mon_kcount kfeed;                   /* the persistent reader's line state (kmsg mode, ks attached) */
	struct mon_kseq ks;
	/* env / status */
	char env_reboottry[32], env_rebootcause[32];
	bool env_known;
	u32 env_writes;
	u32 env_failures;                          /* F8: env writes that failed (each may have erased first) */
	char last_env_write[64];
	u32 spawns;
	char last_action[64];
	struct job jobs[MAX_JOBS];
	/*@ FIFO overflow action (TASKS #465, Q7): the lines counted toward the next action are those AFTER the last one */
	bool fifo_marked;                          /* fifo_mark_seq is valid */
	u32 fifo_mark_seq;                         /* FIFO records up to this /dev/kmsg sequence number are handled */
	u32 fifo_base;                             /* the same without sequence numbers: the whole-ring count at the mark */
	bool fifo_busy, fifo_restarted, fifo_wait_logged, fifo_bad_logged;
	u32 fifo_restart_at;                       /* monitor seconds of the last omcid restart */
	/* omcid stuck: the verdict (mon_core.c), its instance and its action */ /*@ TASKS #583, W740; W757 */
	struct mon_stuck stk;
	/*@ W1462 AO: the module's own repair's wake (mon_core.h mon_aw) and its one running check */
	struct mon_aw aw;
	bool aw_busy;
	bool stk_restart;                          /* the running config_onu job is the stuck restart */
	bool stk_wait_logged, stk_drv_logged;
	int stk_pid;                               /* the omcid process omcid.json names, while it runs (0 = none) */ /*@ W757 */
	u32 stk_gen;                               /* bumped when that process changes (never 0) */ /*@ W757 */
} M;

static char g_cli[GPON_CLI_BUF];

static u32 now_s(void) { return (u32)((mono_ms() - M.t0) / M.tick_ms); }
static void msleep_s(u32 s) { mono_sleep_ms(s * M.tick_ms); }
static void do_sync(void) { sync(); }

static void set_action(const char *a)
{
	snprintf(M.last_action, sizeof M.last_action, "%s@%u", a, now_s());
}

/* Scratch memory for the rare, bulky operations (config load, env read, uci commit): mapped on demand and returned,
 * so the steady-state footprint stays small. */
static void *scratch_get(u32 len)
{
	void *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return p == MAP_FAILED ? NULL : p;
}
static void scratch_put(void *p, u32 len) { if (p) munmap(p, len); }

/* ---------------------------------------------------------------------------------------------- logging */
#define LOG(pri, ...) slog(pri, __VA_ARGS__)

static void dbg_cmd(const char *const argv[])
{
	/* stock shell_run_cmd: "[<progname> cmd] executing: '<cmd>'" at LOG_DEBUG while vlandebug is live */
	if (!(M.cfg.vlandebug && M.vlandebug_live)) return;
	char b[256];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	for (int i = 0; argv[i]; i++) { if (i) sb_putc(&sb, ' '); sb_puts(&sb, argv[i]); }
	LOG(LOG_DEBUG, "[monitor cmd] executing: '%s'", b);
}

/* ---------------------------------------------------------------------------------------------- config */
static void fsig_get(const char *path, struct fsig *s)
{
	struct stat st;
	memset(s, 0, sizeof *s);
	if (stat(path, &st) == 0) {
		s->exists = true; s->ino = st.st_ino; s->size = st.st_size; s->mt = st.st_mtim.tv_sec; s->mtn = st.st_mtim.tv_nsec;
	}
}
static bool fsig_eq(const struct fsig *a, const struct fsig *b) { return memcmp(a, b, sizeof *a) == 0; }

#define CONF_ARENA (128 * 1024)                  /* the first arena of a commit (restore_network) */
static int cfg_load(void)
{
	struct ucf_big b = { 0 };
	struct arena a;
	ucf_pkg p;
	int r = ucf_load_grow(&p, &a, "gpon", NULL, &b);
	if (r == 0) {
		struct mon_cfg c;
		mon_cfg_from_uci(&c, &p);
		M.cfg = c;
		if (M.cfg_err) LOG(LOG_NOTICE, "[unified_monitor] /etc/config/gpon read again: its settings apply");
		M.cfg_read = true;
	} else {
		if (!M.cfg_read) mon_cfg_defaults(&M.cfg);
		if (r != M.cfg_err)
			LOG(LOG_ERR, "[unified_monitor] cannot read /etc/config/gpon (error %d): %s", -r,
			    M.cfg_read ? "the settings read before stay in force" : "the built-in defaults apply until it can be read");
	}
	ucf_big_free(&b);
	M.cfg_err = r;
	return r;
}

static int spawn_wait(const char *const argv[], u32 timeout_s);
/* force: whatever the file's signature says · applied: config_onu's reload is behind it (SIGHUP) */
static void cfg_maybe_reload(bool force, bool applied)
{
	struct fsig a, b;
	fsig_get(P_GPON_CONF, &a);
	fsig_get(P_GPON_DELTA, &b);
	if (!force && !M.cfg_retry && fsig_eq(&a, &M.sig_conf) && fsig_eq(&b, &M.sig_delta)) return;
	M.sig_conf = a;
	M.sig_delta = b;
	bool tx_was = M.cfg.txstatus;
	int r = cfg_load();
	M.cfg_retry = r == -ETIMEDOUT || r == -EINTR;
	/* the PON line is held down because the settings could not be used at the start, and the file changed: config_onu applies it as a
	 * saved change once it can be used (an editor announces nothing). Not when such an
	 * apply is behind this reload: each would then ask for the next one, without end */
	if (!applied && access(OMNG_LINE_HOLD_SETTINGS, F_OK) == 0) {
		static const char *const argv[] = { OMNG_BIN_CONFIG_ONU, "settings_again", NULL };
		(void)spawn_wait(argv, 20);
	}
	if (r != 0 && M.cfg_read) return;                 /* nothing changed: the options in force stay as they are */
	if (M.cfg.txstatus && !tx_was) {                  /* TX not watched until now: its history is unknown */
		u32 att = M.tx.attempts;
		mon_tx_init(&M.tx);
		M.tx.attempts = att;
	}
	M.vlandebug_live = M.cfg.vlandebug;           /* as a restart would: stock re-reads vlandebug only at start */
	M.optic_logflag = M.omcid_logflag = 0;
}

/* ---------------------------------------------------------------------------------------------- driver */
static int drv_fd(bool optic)
{
	int *fd = optic ? &M.optic_fd : &M.onu_fd;
	bool *logged = optic ? &M.optic_err_logged : &M.onu_err_logged;
	if (*fd >= 0) return *fd;
	int r = gpon_open(optic ? GPON_OPTIC : GPON_ONU);
	if (r < 0) {
		if (!*logged) LOG(LOG_WARNING, "[unified_monitor] cannot open %s (%d), retrying every tick",
				  optic ? GPON_OPTIC_DEV : GPON_ONU_DEV, r);
		*logged = true;
		return -1;
	}
	if (*logged) LOG(LOG_NOTICE, "[unified_monitor] %s is open", optic ? GPON_OPTIC_DEV : GPON_ONU_DEV);
	*logged = false;
	*fd = r;
	return r;
}

/* an ioctl that fails at the syscall level (no driver behind the node, wrong ABI): logged once per device */
static void drv_ioctl_failed(bool optic, u32 req, int r)
{
	bool *l = optic ? &M.optic_ioerr_logged : &M.onu_ioerr_logged;
	if (!*l) LOG(LOG_WARNING, "[unified_monitor] %s ioctl 0x%08x failed (%d); retrying every tick",
		     optic ? GPON_OPTIC_DEV : GPON_ONU_DEV, req, r);
	*l = true;
}

/* typed call through the fio_exchange envelope: 0 = OK, else the driver's error code or -errno */
static int drv_typed(bool optic, u32 req, void *data, u32 len)
{
	if (pon_hal_is_active()) {
		if (!optic && req == FIO_PSM_FSM_STATE_GET) {
			memset(data, 0, len);
			return 0;
		}
		int r = pon_hal_typed_ioctl(optic ? GPON_OPTIC : GPON_ONU, req, data, len);
		if (r < 0) { drv_ioctl_failed(optic, req, r); return r; }
		/* The emulated typed API uses network byte order, including
		 * on little-endian Saturn. Convert only at the native reader. */
		if (r == 0 && req == FIO_BOSA_RX_STATUS_GET) {
			struct bosa_rx *rx = data;
			rx->rx_enable = ntohl(rx->rx_enable);
			rx->meas_power_1490_rssi = ntohl(rx->meas_power_1490_rssi);
			rx->loss_of_signal = ntohl(rx->loss_of_signal);
			rx->loss_of_lock = ntohl(rx->loss_of_lock);
		} else if (r == 0 && req == FIO_BOSA_TX_STATUS_GET) {
			struct bosa_tx *tx = data;
			tx->tx_enable = ntohl(tx->tx_enable);
			tx->bias_current = ntohs(tx->bias_current);
			tx->modulation_current = ntohs(tx->modulation_current);
			tx->slope_efficiency = ntohs(tx->slope_efficiency);
		}
		(optic ? &M.optic_ioerr_logged : &M.onu_ioerr_logged)[0] = false;
		return r;
	}
	int fd = drv_fd(optic);
	if (fd < 0) return -ENODEV;
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	if (r < 0) r = -errno;
	if (r < 0) { drv_ioctl_failed(optic, req, r); return r; }
	(optic ? &M.optic_ioerr_logged : &M.onu_ioerr_logged)[0] = false;
	return x.error;
}

static bool rx_read(void) { M.rx_ok = drv_typed(true, FIO_BOSA_RX_STATUS_GET, &M.rx, sizeof M.rx) == 0; return M.rx_ok; }
static bool txs_read(void) { M.txs_ok = drv_typed(true, FIO_BOSA_TX_STATUS_GET, &M.txs, sizeof M.txs) == 0; return M.txs_ok; }
static bool ploam_read(void)
{
	if (pon_hal_is_active()) {
		int r = pon_hal_typed_ioctl(GPON_ONU, GPON_FIO_PLOAM_STATE_GET, &M.ploam, sizeof M.ploam);
		if (r < 0 && r > -4096) drv_ioctl_failed(false, GPON_FIO_PLOAM_STATE_GET, r);
		if (r == 0) {
			M.ploam.curr_state = ntohl(M.ploam.curr_state);
			M.ploam.previous_state = ntohl(M.ploam.previous_state);
			M.ploam.elapsed_msec = ntohl(M.ploam.elapsed_msec);
		}
		M.ploam_ok = r == 0 && M.ploam.curr_state <= 9;
		return M.ploam_ok;
	}
	int fd = drv_fd(false);
	int r = fd >= 0 ? gpon_onu_ploam_state(fd, &M.ploam) : -ENODEV;
	if (fd >= 0 && r < 0 && r > -4096) drv_ioctl_failed(false, GPON_FIO_PLOAM_STATE_GET, r);
	M.ploam_ok = r == 0 && M.ploam.curr_state <= 9;
	return M.ploam_ok;
}
static bool psm_read(void)
{
	M.psm_ok = drv_typed(false, FIO_PSM_FSM_STATE_GET, M.psm, sizeof M.psm) == 0 && M.psm[0] <= 10;
	return M.psm_ok;
}
static long onu_cli(const char *cmd)
{
	if (pon_hal_is_active()) {
		(void)cmd;
		memcpy(g_cli, "errorcode=-1\n", 14);
		return 13;
	}
	int fd = drv_fd(false);
	if (fd < 0) return -ENODEV;
	return gpon_cli(fd, GPON_ONU, cmd, g_cli, sizeof g_cli);
}

/* ---------------------------------------------------------------------------------------------- files */
static int file_put(const char *path, const char *s)
{
	int r = io_replace_file(path, s, strlen(s), -1);
	if (r) LOG(LOG_WARNING, "[unified_monitor] cannot write %s (%d)", path, r);
	return r;
}

static bool file_get(const char *path, char *buf, u32 cap)
{
	long n = io_read_file(path, buf, cap);
	if (n == -EFBIG) { buf[cap - 1] = 0; return true; }  /* stock reads the first cap-1 bytes */
	if (n < 0) { buf[0] = 0; return false; }
	return true;
}

/* `cp /tmp/log/one_click /root 2>/dev/null`: streaming copy, silent when the source is missing */
static void copy_one_click(void)
{
	int in = open(P_ONE_CLICK, O_RDONLY | O_CLOEXEC, 0);
	if (in < 0) return;
	int out = open(P_ONE_CLICK_DST, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (out >= 0) {
		char b[4096];
		long n;
		while ((n = read(in, b, sizeof b)) > 0 || (n < 0 && errno == EINTR))
			if (n > 0 && io_write_all(out, b, (size_t)n) < 0) break;
		fsync(out);
		close(out);
	}
	close(in);
}

/* ---------------------------------------------------------------------------------------------- spawning */
/* How long a program the monitor runs may take: WALL-CLOCK seconds, never M.tick_ms-scaled. M.tick_ms is the length
 * of one MONITOR second (its tick, its waits and windows): 1000 in the shipped binary, shorter only on monitor_sim's fast
 * sandbox clock (MON_SIM_TICK_MS) — and a fake clock speeds up the monitor, never the programs it starts. At the sandbox's
 * 20-ms tick the env write's 30-s bound was 600 ms of real time: on a loaded host "fw_setenv rebootcause failed (-145)"
 * (ETIMEDOUT) and the cause was never written. Shipped: the same bounds as before (tick 1000). The reboot sequence's own
 * bounds follow the same rule (omng_reboot.c child_ms). */ /*@ W808 */
static int child_ms(u32 s) { return (int)(s * 1000u); }

static int spawn_wait(const char *const argv[], u32 timeout_s)
{
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	dbg_cmd(argv);
	int pid = proc_spawn(argv, NULL, &io, NULL);
	if (pid < 0) return pid;
	M.spawns++;
	return proc_wait(pid, child_ms(timeout_s));
}

static long spawn_capture(const char *const argv[], char *buf, u32 cap, u32 timeout_s)
{
	int st = 0;
	dbg_cmd(argv);
	long n = proc_capture(argv, buf, cap, child_ms(timeout_s), &st);
	if (n != -ENOENT) M.spawns++;
	if (n >= 0 && !(WIFEXITED(st) && WEXITSTATUS(st) == 0)) return -EIO;
	return n;
}

static void job_finish(struct job *j, bool timed_out)
{
	evloop_del_fd(&M.loop, j->fd);
	close(j->fd);
	evloop_timer_cancel(&M.loop, j->timer);
	if (timed_out) kill(j->pid, SIGTERM);
	int st = proc_wait(j->pid, timed_out ? 500 : 2000);
	j->on = false;
	j->out[j->len] = 0;
	j->done(j, timed_out ? -ETIMEDOUT : st);
}

/* read what the child's pipe holds now into j->out (past its room: read and dropped); the last read's result: 0 = EOF,
 * -EAGAIN = nothing more now, another -errno = an error */
static long job_drain(struct job *j)
{
	for (;;) {
		char tmp[256];
		u32 room = (u32)sizeof j->out - 1 - j->len;
		long n = room ? read(j->fd, j->out + j->len, room) : read(j->fd, tmp, sizeof tmp);
		if (n < 0) n = -errno;   /* the drain branch was musl's read already, so its EAGAIN read as an end (-1) */ /*@ W833 */
		if (n > 0) { if (room) j->len += (u32)n; continue; }
		if (n == -EINTR) continue;
		return n;
	}
}

static void job_fd_cb(void *ctx, int fd, short rev)
{
	struct job *j = ctx;
	(void)fd;
	long n = job_drain(j);
	if (n == -EAGAIN && !(rev & (POLLHUP | POLLERR))) return;
	job_finish(j, false);                               /* EOF, error, or hang-up with nothing left */
}

static void job_timeout_cb(void *ctx, int id)
{
	struct job *j = ctx;
	(void)id;
	if (j->on) job_finish(j, true);
}

/* Start argv asynchronously; `done` gets the wait status (>= 0) or -errno, with the stdout in j->out.
 * Returns 0 = started (done runs later), < 0 = not started (done never runs), 1 = the loop could not take the job
 * after the spawn, so it was finished at once and done HAS run (N5: the caller must not mark itself busy). */
static int job_start_full(const char *const argv[], const char *const envp[], u32 timeout_s, job_done_fn done, bool wait_on_fail);
static int job_start_ex(const char *const argv[], u32 timeout_s, job_done_fn done, bool wait_on_fail)
{
	return job_start_full(argv, NULL, timeout_s, done, wait_on_fail);
}
static int job_start(const char *const argv[], u32 timeout_s, job_done_fn done)
{
	return job_start_full(argv, NULL, timeout_s, done, false);
}

/* wait_on_fail: when the loop cannot take the job, WAIT for the child (up to timeout_s, then TERM/KILL as proc_wait
 * does) instead of killing it at once — for a child that must not be interrupted (an env write). envp: the child's environment
 * (NULL = proc_spawn's minimal one, PATH only) */
static int job_start_full(const char *const argv[], const char *const envp[], u32 timeout_s, job_done_fn done, bool wait_on_fail)
{
	struct job *j = NULL;
	for (int i = 0; i < MAX_JOBS; i++) if (!M.jobs[i].on) { j = &M.jobs[i]; break; }
	if (!j) return -EBUSY;
	int p[2];
	int r = pipe2(p, O_CLOEXEC | O_NONBLOCK);
	if (r < 0) r = -errno;
	if (r) return r;
	struct proc_io io = { PROC_NULL, p[1], PROC_NULL };
	dbg_cmd(argv);
	int pid = proc_spawn(argv, envp, &io, NULL);
	close(p[1]);
	if (pid < 0) { close(p[0]); return pid; }
	M.spawns++;
	j->on = true; j->pid = pid; j->fd = p[0]; j->len = 0; j->done = done;
	r = evloop_add_fd(&M.loop, p[0], POLLIN, job_fd_cb, j);
	j->timer = evloop_timer(&M.loop, (u32)child_ms(timeout_s), 0, job_timeout_cb, j);
	if ((r < 0 || j->timer < 0) && wait_on_fail) {
		if (r >= 0) evloop_del_fd(&M.loop, j->fd);
		if (j->timer >= 0) evloop_timer_cancel(&M.loop, j->timer);
		int st = proc_wait(j->pid, child_ms(timeout_s));   /* the pipe stays open: its line is read once it has exited */
		(void)job_drain(j);
		close(j->fd);
		j->on = false;
		j->out[j->len] = 0;
		j->done(j, st);
		return 1;
	}
	if (r < 0 || j->timer < 0) { job_finish(j, true); return 1; }
	return 0;
}

static void env_job_settle(void);

static void jobs_kill_all(void)
{
	env_job_settle();                                     /* an env write in flight finishes; it is never killed mid-write */
	for (int i = 0; i < MAX_JOBS; i++) {
		struct job *j = &M.jobs[i];
		if (!j->on) continue;
		evloop_del_fd(&M.loop, j->fd);
		close(j->fd);
		kill(j->pid, SIGTERM);
		proc_wait(j->pid, 300);
		j->on = false;
	}
}

/* ---------------------------------------------------------------------------------------------- U-Boot env */
/*@ READ natively (uenv: same lock as fw_printenv, never writes), and compare FIRST: only the variables whose value CHANGES are
 * written (#395 — stock2's 2018.03 fw_setenv rewrote mtd1 even for an unchanged value, W467 §4.4).
 * WRITE (W1363, TASKS #792 X3): in a CHILD — `/usr/sbin/omng`'s monitor applet at its installed path, `monitor --env-write NAME
 * VALUE …`, posix_spawn'ed through the job slots like every child, so the loop never waits on a sector erase (D3) — which runs
 * omng_env.h's ONE write sequence (omng_uenv_write: the credential guard, the simulation, the tripwire, the MTD guard, the
 * env-safety verdict and the write, config_onu's and sfp_i2c's too) and prints one result line for this process to count and
 * log. Until W1363 it was the image's own fw_setenv (a W476 choice made while the in-process MTD write had not run on
 * hardware: IMPL_MONITOR.md §3 item 6), outside that sequence.
 * W1368: the child is the INSTALLED program, whose own MTD guard passes on the unit whatever process started it — so THIS
 * process, the one that decides to write, runs omng_env.h 7. (the guard config_onu runs before its sfp_i2c children) with its
 * own MONITOR_MTD_WRITE before it starts any child: a monitor that may not write mtd1 (a test build, a copy under /tmp)
 * starts none. And the child is the monitor's own interface, not a generic writer: it takes only the names of MON_ENV below
 * (the ONE table the callers name their variables by), ethaddr only with the value the restore writes. */
/* THE monitor's U-Boot variables: a caller names a variable by its row; `--env-write` refuses any other name — and for
 * a row with `only` any other value — before the env is opened. keep_mac: written only where the STORED value is not a MAC
 * (per-unit factory data is never destroyed: F13-equivalent) — decided by the write sequence on its own read under its lock
 * (omng_env.h keep_mac), never by a read of ours before it. */ /*@ W1368 */
enum mon_ev { EV_REBOOTTRY, EV_REBOOTCAUSE, EV_IPADDR, EV_NETMASK, EV_GATEWAYIP, EV_ETHADDR, EV_N };
static const struct mon_envvar { const char *name, *only; bool keep_mac; } MON_ENV[EV_N] = {
	[EV_REBOOTTRY] = { "reboottry", NULL, false },
	[EV_REBOOTCAUSE] = { "rebootcause", NULL, false },
	[EV_IPADDR] = { "ipaddr", NULL, false },
	[EV_NETMASK] = { "netmask", NULL, false },
	[EV_GATEWAYIP] = { "gatewayip", NULL, false },
	[EV_ETHADDR] = { "ethaddr", "ac:9a:96:00:00:00", true },      /* stock's restore value (vendor MAC) */
};

static int mon_env_row(const char *name)
{
	for (int i = 0; i < EV_N; i++) if (str_eq(name, MON_ENV[i].name)) return i;
	return -1;
}

/*@ r626 D4: through omng_env (the shared open: images mapped for the read and unmapped after, /var/lock created first) */
static int env_read(const char *const *names, char vals[][128], bool *present, u32 n)
{
	struct omng_uenv x = { .mem = NULL };
	int r = omng_uenv_open(&x, NULL, NULL, 0, false, OMNG_UENV_RT_LOCK, NULL);
	if (r == 0) {
		for (u32 i = 0; i < n; i++) {
			const char *v = uenv_getvar(&x.e, names[i]);
			present[i] = v != NULL;
			strlcpy(vals[i], v ? v : "", 128);
		}
	}
	omng_uenv_release(&x);
	return r;
}

static void env_note_known(const char *name, const char *val)
{
	if (str_eq(name, MON_ENV[EV_REBOOTTRY].name)) strlcpy(M.env_reboottry, val, sizeof M.env_reboottry);
	if (str_eq(name, MON_ENV[EV_REBOOTCAUSE].name)) strlcpy(M.env_rebootcause, val, sizeof M.env_rebootcause);
}

/*@ The env as it is, against the wanted values: idx[] = the variables that CHANGE (*nc of them); *kept = the keep_mac rows whose
 * stored value is a MAC — omng_env_is_mac, the write sequence's own rule, here only so that no child is started for a value
 * the write would keep (the write decides again on its own read). 0, or -errno when the env is unreadable — nothing is
 * written then. Every rule of the write itself (the credential guard above all, W523) is the child's, under its own lock. */
static int env_check(const u8 *ev, const char *const *vals, u32 n, u32 idx[8], u32 *nc, u32 *kept)
{
	const char *names[8];
	char cur[8][128];
	bool pres[8];
	*nc = *kept = 0;
	if (n > 8) return -EINVAL;
	for (u32 i = 0; i < n; i++) names[i] = MON_ENV[ev[i]].name;
	int r = env_read(names, cur, pres, n);
	if (r) {
		LOG(LOG_ERR, "[unified_monitor] U-Boot env unreadable (%d): not writing %s", r, names[0]);
		return r;
	}
	for (u32 i = 0; i < n; i++) {
		env_note_known(names[i], cur[i]);
		if (MON_ENV[ev[i]].keep_mac && pres[i] && omng_env_is_mac(cur[i])) {
			*kept |= 1u << i;
			continue;
		}
		/*@ a delete ("" — W861's gatewayip) of an absent variable is no change: nothing to write */
		if (vals[i][0] ? !pres[i] || !str_eq(cur[i], vals[i]) : pres[i]) idx[(*nc)++] = i;
	}
	return 0;
}

static const char *mtd_text(int v)
{
	switch (v) {
	/* constant-folded: the shipped monitor (switch = 1) carries no copy of this text — test-monitor-gates asserts it */
	case OMNG_MTD_SWITCH: return MONITOR_MTD_WRITE ? "" : "this build has MTD writes disabled";
	case OMNG_MTD_EXE: return "not running as " OMNG_PROGRAM_PATH;
	case OMNG_MTD_NOTMTD: return "it is not an /dev/mtdN device";
	default: return "it is not the uboot_env partition";
	}
}

/* may THIS monitor start an env write child at all? omng_env.h 7. with its own switch ("(deleted)" accepted: the running
 * daemon after an in-place upgrade). 0, or -EPERM logged as a refusal (not counted: nothing was written, no child started). */ /*@ W1368 */
static int env_child_may_write(const char *first)
{
	char dev[96];
	int g = omng_env_child_guard(MONITOR_MTD_WRITE, true, dev, sizeof dev);
	if (g == OMNG_MTD_OK) return 0;
	if (dev[0])
		LOG(LOG_ERR, "[unified_monitor] U-Boot env not written (%s): this monitor may not write %s (%s)", first, dev,
		    mtd_text(g));
	else
		LOG(LOG_ERR, "[unified_monitor] U-Boot env not written (%s): /etc/fw_env.config cannot be read to show it is not "
		    "an MTD (%s)", first, mtd_text(g));
	return -EPERM;
}

/* every write's first step, the batch's and the asynchronous single variable's: the compare-first read, then — something to
 * write — whether this monitor may start the child at all. 0 with *nc > 0 = start it; 0 with *nc == 0 = nothing to write;
 * < 0 = unreadable or refused (logged; nothing started, nothing counted). */
static int env_plan(const u8 *ev, const char *const *vals, u32 n, u32 idx[8], u32 *nc, u32 *kept)
{
	int r = env_check(ev, vals, n, idx, nc, kept);
	if (r || !*nc) return r;
	return env_child_may_write(MON_ENV[ev[idx[0]]].name);
}

/* the child's command line for the nc changed variables idx[]: argv[] (room for 2 + 2 x 8 + 1) */
static void envw_argv(const char *argv[], const u8 *ev, const char *const *vals, const u32 *idx, u32 nc)
{
	u32 k = 0;
	argv[k++] = B_ENVW;
	argv[k++] = "--env-write";
	for (u32 i = 0; i < nc; i++) {
		argv[k++] = MON_ENV[ev[idx[i]]].name;
		argv[k++] = vals[idx[i]];
	}
	argv[k] = NULL;
}

/*@ The child's result: `st` (a wait status, or -errno) and its one stdout line (env_write_child)
 *   envw <ok|refused|failed> <reason> rc=<n> written=<0|1> at=<i> mtd=<verdict> kept=<hex> text=<rest of the line>
 * W1368: the outcome is the line's FIRST word, from a fixed set — omng_env.h's ONE classification: ok (written, or nothing to
 * write), refused (nothing written, the flash untouched), failed (the flash may have been touched); every number comes before
 * the one free text, which is last, so no variable name, path or sentence can shift a field. Only `failed` (and a child that
 * gave no readable line: it may have died mid-write) is counted in env_failures; a child that could not even be STARTED
 * (`started` false: no pipe, no program, the spawn refused — W1373) touched nothing and is logged with its cause, like a
 * refusal, never counted. Logged in this program's words; *kept (may be NULL) |= the batch bits whose stored MAC the write
 * kept. Returns nc, or -errno. */
static int env_written(const u8 *ev, const char *const *vals, const u32 *idx, u32 nc, bool started, int st, const char *out,
		       u32 *kept)
{
	char res[16] = "", why[16] = "", text[200] = "";
	int rc = 0, wr = 0, mtd = 0, pos = 0;
	unsigned at = 0, kp = 0;
	const char *first = MON_ENV[ev[idx[0]]].name;
	if (!started) {                                   /* nothing ran: the flash untouched — not a failure */ /*@ F8 */
		LOG(LOG_ERR, "[unified_monitor] U-Boot env not written: the write could not be started (%d) (%s)", st, first);
		return st < 0 ? st : -EIO;
	}
	bool parsed = out && sscanf(out, "envw %15s %15s rc=%d written=%d at=%u mtd=%d kept=%x text=%n", res, why, &rc, &wr, &at,
				    &mtd, &kp, &pos) == 7 && pos > 0;
	if (parsed) {
		strlcpy(text, out + pos, sizeof text);
		text[strcspn(text, "\n")] = 0;
		for (u32 b = 0; b < nc && b < 8; b++)
			if (kept && ((kp >> b) & 1u)) *kept |= 1u << idx[b];
	}
	bool exited0 = st >= 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0;
	if (parsed && str_eq(res, "ok") && exited0) {
		if (wr) {                                     /* one env write = one mtd1 write */
			M.env_writes++;
			snprintf(M.last_env_write, sizeof M.last_env_write, "%s%s@%u", first, nc > 1 ? "+" : "", now_s());
		}
		for (u32 i = 0; i < nc; i++) if (!((kp >> i) & 1u)) env_note_known(MON_ENV[ev[idx[i]]].name, vals[idx[i]]);
		return (int)nc;
	}
	if (parsed && str_eq(res, "refused")) {           /* refused before anything was written: not a failure */ /*@ F8 */
		int e = rc < 0 ? rc : -EPERM;
		if (str_eq(why, "unreadable"))
			LOG(LOG_ERR, "[unified_monitor] U-Boot env unreadable (%d): not writing %s", rc, first);
		else if (str_eq(why, "guard"))
			/*@ W523 credential guard (omng_envguard.h): never DELETE a present nPassword / nSerial / goi_config / ethaddr */
			LOG(LOG_ERR, "[unified_monitor] U-Boot env not written: it would delete %s (credential guard)",
			    at < nc ? MON_ENV[ev[idx[at]]].name : first);
		else if (str_eq(why, "fit"))
			LOG(LOG_ERR, "[unified_monitor] U-Boot env not written: the new values do not fit (%d) (%s)", rc, first);
		else if (str_eq(why, "tripwire"))
			LOG(LOG_ERR, "[unified_monitor] U-Boot env not written: %s would change (tripwire)", text);
		else if (str_eq(why, "mtd"))
			LOG(LOG_ERR, "[unified_monitor] U-Boot env on %s not written: %s", text, mtd_text(mtd));
		else if (str_eq(why, "unsafe"))
			/*@ 2026-10-17 (omng_envsafe.h): not the copy U-Boot boots, or not where /etc/fw_env.config says (a non-Huawei
			 * stick's layout) */
			LOG(LOG_ERR, "[unified_monitor] U-Boot env not written: %s (%s)", text, first);
		else
			LOG(LOG_ERR, "[unified_monitor] U-Boot env not written: it cannot be written (%d) (%s)", rc, first);
		return e;
	}
	/* counted, because a write that fails after touching the flash has still written mtd1 — and so is a
	 * child that gave no readable line (it may have died mid-write); a child never started returned above */ /*@ F8 (W490); #395 */
	int e = parsed && rc < 0 ? rc : st < 0 ? st : -EIO;
	M.env_failures++;
	LOG(LOG_ERR, "[unified_monitor] U-Boot env write of %s failed (%d)", first, e);
	return e;
}

/* Returns the number of variables written (0 = all unchanged), or -errno. Never writes when the env is unreadable, and starts
 * no child when this monitor may not write (env_child_may_write). Synchronous: a write still in flight from env_set1_async is
 * finished first (one writer at a time, in order). *kept (may be NULL): the batch bits whose stored MAC is kept. */
static int env_set(const u8 *ev, const char *const *vals, u32 n, u32 *kept)
{
	u32 idx[8], nc = 0, k0 = 0;
	env_job_settle();
	int r = env_plan(ev, vals, n, idx, &nc, &k0);
	if (kept) *kept = k0;
	if (r || !nc) return r;
	const char *argv[2 + 2 * 8 + 1];
	char out[512];
	int st = INT_MIN;                 /* proc_capture_ex leaves *status untouched when nothing ran (no pipe, the spawn) */
	envw_argv(argv, ev, vals, idx, nc);
	dbg_cmd(argv);
	long c = proc_capture_ex(argv, NULL, PROC_INHERIT, out, sizeof out, child_ms(30), &st, NULL);
	bool started = st != INT_MIN;
	if (started) M.spawns++;
	if (c < 0) {                      /* started: st is the wait's -errno already; not started: the spawn's */
		st = (int)c;
		out[0] = 0;
	}
	return env_written(ev, vals, idx, nc, started, st, out, kept);
}

static int env_set1(u8 ev, const char *val)
{
	const u8 e[1] = { ev };
	const char *v[1] = { val };
	return env_set(e, v, 1, NULL);
}

/*@ D3 (r626, W715 P9a): ONE variable written WITHOUT blocking the tick. The env is read and compared at once (as env_set
 * does: the same env_plan); a change runs the env write child as a job of the event
 * loop, so the 1-s LOS sampler keeps its cadence through the NOR sector erase (0.5-2 s) — before r626 the LOS check skipped
 * those seconds, and the restore gesture reads a gap in its confirmation as "not observed" (F1). The result reaches `done`
 * exactly as env_set's return value would: number written, or -errno. Returns that value at once when nothing had to be
 * started (0 = unchanged, < 0 = refused/failed), or 1 = started (`done` runs later — or has run already if the loop could not
 * take the job). Every synchronous env_set, every reboot path and a stop wait for a write in flight (env_job_settle). */
typedef void (*env_done_fn)(int r);
static struct {
	struct job *j;                                        /* the job in flight, or NULL */
	u8 ev;
	char val[128];
	env_done_fn done;
	u64 deadline_ms;                                      /* the same 30-s bound as the synchronous write */
} EJ;

static void env_job_done(struct job *j, int status)
{
	const u8 e[1] = { EJ.ev };
	const char *v[1] = { EJ.val };
	u32 idx[1] = { 0 };
	EJ.j = NULL;
	int r = env_written(e, v, idx, 1, true, status, j->out, NULL);
	if (EJ.done) EJ.done(r);
}

static void env_job_settle(void)
{
	struct job *j = EJ.j;
	if (!j || !j->on) return;
	u64 now = mono_ms();
	evloop_del_fd(&M.loop, j->fd);
	evloop_timer_cancel(&M.loop, j->timer);
	/* the pipe stays open until the child has exited: it prints its result line just before (a closed pipe would kill it
	 * with SIGPIPE mid-report), and the line is read after */
	int st = proc_wait(j->pid, EJ.deadline_ms > now ? (int)(EJ.deadline_ms - now) : 0);
	(void)job_drain(j);
	close(j->fd);
	j->on = false;
	j->out[j->len] = 0;
	j->done(j, st);
}

static int env_set1_async(u8 ev, const char *val, env_done_fn done)
{
	const u8 e[1] = { ev };
	const char *v[1] = { val };
	u32 idx[8], nc = 0, kept;
	env_job_settle();
	if (strlen(val) >= sizeof EJ.val) return env_set1(ev, val);
	int r = env_plan(e, v, 1, idx, &nc, &kept);
	if (r || !nc) return r;
	EJ.ev = ev;
	strlcpy(EJ.val, val, sizeof EJ.val);
	EJ.done = done;
	const char *argv[2 + 2 + 1];
	const char *ev1[1] = { EJ.val };
	u32 i0[1] = { 0 };
	envw_argv(argv, e, ev1, i0, 1);
	int slot = -1;
	for (int i = 0; i < MAX_JOBS; i++) if (!M.jobs[i].on) { slot = i; break; }
	if (slot < 0) {                                       /*@ every job slot busy: the synchronous write, as before r626 */
		EJ.done = NULL;
		return env_set1(ev, val);
	}
	EJ.j = &M.jobs[slot];                                 /* job_start takes the first free slot: this one */
	EJ.deadline_ms = mono_ms() + (u64)child_ms(30);
	r = job_start_ex(argv, 30, env_job_done, true);
	if (r < 0) {                                          /* not started (no program, no pipe): done never runs */
		EJ.j = NULL;
		EJ.done = NULL;
		return env_written(e, v, idx, nc, false, r, NULL, NULL);
	}
	return 1;                                             /* started; or r == 1: finished at once and done has run */
}

/* the child's one stdout line (env_written); a free text's control characters are printed as '?' (a variable name holds any
 * byte but '=' and NUL) */
static int envw_report(const char *res, const char *why, int rc, bool written, u32 at, int mtd, u32 kept, const char *text)
{
	char t[200], line[320];
	u32 i = 0;
	for (; text && text[i] && i < sizeof t - 1; i++) t[i] = (unsigned char)text[i] < 0x20 || text[i] == 0x7f ? '?' : text[i];
	t[i] = 0;
	int l = snprintf(line, sizeof line, "envw %s %s rc=%d written=%d at=%u mtd=%d kept=%x text=%s\n", res, why, rc,
			 written ? 1 : 0, at, mtd, kept, t);
	if (l > 0) io_write_all(1, line, (size_t)l < sizeof line ? (size_t)l : sizeof line - 1);
	return str_eq(res, "ok") ? 0 : 1;
}

/*@ `monitor --env-write NAME VALUE [NAME VALUE …]` (W1363): THE env write of this program, in the child env_set /
 * env_set1_async start — omng_env.h's write sequence on an env opened here, locked (uenv's own 10-s wait, as the read). W1368:
 * the monitor's own interface — only MON_ENV's names, ethaddr only with the restore's value, anything else refused before the
 * env is opened; ethaddr written only where the stored value is not a MAC (keep_mac, decided by the sequence). The monitor is
 * a long-running daemon: "/usr/sbin/omng (deleted)" (an in-place upgrade of the file) is accepted by the MTD guard, as for
 * sfp_i2c's. Prints one line for the parent (env_written) and exits 0 when the sequence ended without a refusal or a failure
 * (written or nothing to write), 1 otherwise, 2 on a usage error. Never a credential's value on the line. */
static int env_write_child(int argc, char **argv)
{
	const char *names[8], *vals[8];
	u32 k = 0, keep = 0;
	if (argc < 2 || argc % 2 || argc / 2 > 8) {
		dprintf(2, "monitor: --env-write takes 1 to 8 NAME VALUE pairs\n");
		return 2;
	}
	for (int i = 0; i < argc; i += 2) {
		int row = mon_env_row(argv[i]);
		if (row < 0 || (MON_ENV[row].only && !str_eq(argv[i + 1], MON_ENV[row].only))) {
			dprintf(2, "monitor: --env-write: %s %s; nothing written\n", argv[i],
				row < 0 ? "is not a variable the monitor writes" : "takes only the value the monitor writes");
			return envw_report("refused", row < 0 ? "name" : "value", -EPERM, false, k, 0, 0, argv[i]);
		}
		if (MON_ENV[row].keep_mac) keep |= 1u << k;
		names[k] = argv[i];
		vals[k++] = argv[i + 1];
	}
	struct omng_uenv x = { .mem = NULL, .lockfd = -1 };
	struct omng_uenv_wr w = { .mtd_switch = MONITOR_MTD_WRITE, .accept_deleted = true, .keep_mac = keep };
	int r = omng_uenv_open(&x, NULL, NULL, MONITOR_MTD_WRITE ? UENV_ALLOW_MTD_WRITE : 0, true, OMNG_UENV_RT_LOCK, NULL);
	int ret;
	if (r) {
		ret = envw_report("refused", "unreadable", r, false, 0, 0, 0, "");
	} else {
		static const char *const why[] = { [OMNG_UENV_WR_OK] = "written", [OMNG_UENV_WR_GUARD] = "guard",
			[OMNG_UENV_WR_FIT] = "fit", [OMNG_UENV_WR_TRIPWIRE] = "tripwire", [OMNG_UENV_WR_MTD] = "mtd",
			[OMNG_UENV_WR_UNSAFE] = "unsafe", [OMNG_UENV_WR_WRITE] = "write", [OMNG_UENV_WR_REFUSED] = "device" };
		static const char *const out[] = { [OMNG_UENV_OUT_OK] = "ok", [OMNG_UENV_OUT_REFUSED] = "refused",
			[OMNG_UENV_OUT_FAILED] = "failed" };
		r = omng_uenv_write(&x, names, vals, k, &w);
		int o = omng_uenv_wr_outcome(&w);
		const char *res = r && o == OMNG_UENV_OUT_OK ? "failed" : out[o];   /* a code without a step: never "ok" */
		const char *wy = (u32)w.step < ARRAY_LEN(why) && why[w.step] ? why[w.step] : "write";
		if (w.step == OMNG_UENV_WR_OK && !w.written) wy = "unchanged";
		const char *text = w.step == OMNG_UENV_WR_TRIPWIRE ? w.var : w.step == OMNG_UENV_WR_MTD && w.mtd_path ? w.mtd_path
				   : w.step == OMNG_UENV_WR_UNSAFE ? w.why : "";
		ret = envw_report(res, wy, r, w.written, w.step == OMNG_UENV_WR_GUARD ? w.idx[w.at] : 0, w.mtd_verdict, w.kept, text);
	}
	omng_uenv_release(&x);
	return ret;
}

/* ---------------------------------------------------------------------------------------------- kernel log */
/* `dmesg | grep -c PATTERN` for the three patterns. /dev/kmsg: a new reader starts at the oldest record still in the
 * ring (= what dmesg shows) and gets one record per read(), EAGAIN at the end; EPIPE when records it had not read yet
 * were overwritten (it is moved on to the oldest one left). Falls back to the `dmesg` applet (argv, no shell) if
 * /dev/kmsg cannot be opened. Buffer: the kernel formats a record into 8192 bytes at most (3.10 devkmsg_user.buf,
 * 6.12 CONSOLE_EXT_LOG_MAX), so no record is too large for it. */
#define KMSG_BUF 8192
static char g_kbuf[KMSG_BUF];

/* read every record `fd` has not returned yet into k (guarded: a ring rewritten faster than we read cannot pin us) */
static void kmsg_drain(int fd, struct mon_kcount *k)
{
	for (int guard = 0; guard < 100000; guard++) {
		long n = read(fd, g_kbuf, sizeof g_kbuf);
		if (n < 0) n = -errno;
		if (n > 0) { mon_kcount_feed(k, g_kbuf, (u32)n); continue; }
		if (n == -EINTR || n == -EPIPE) continue;   /* EPIPE: records overwritten under us, go on */
		break;                                              /* 0 (file) or EAGAIN (kmsg): end of the ring */
	}
}

/* the whole ring through a fresh reader (the pre-F10 method; also the fallback when the record store overflowed) */
static bool kmsg_full(void)
{
	int fd = open(P_KMSG, O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	if (fd < 0) return false;
	mon_kcount_init(&M.kc);
	M.kc.kmsg = true;
	kmsg_drain(fd, &M.kc);
	close(fd);
	mon_kcount_end(&M.kc);
	return true;
}

/*@ F10: the sequence number of the oldest record in the ring = the first record of a fresh reader. D3 (r626, W715 P9c):
 * a second persistent reader rewound with lseek(SEEK_SET) — /dev/kmsg's "move to the first record still in the ring"
 * (3.5+, so stock2's 3.10 as well) — then one read: 2 syscalls instead of open/read/close. If the rewind fails the reader
 * is closed and the fresh-reader method of before is used for that scan. */
static bool kmsg_oldest(u32 *seq)
{
	long n;
	if (M.kfd_old >= 0 && lseek(M.kfd_old, 0, SEEK_SET) < 0) { close(M.kfd_old); M.kfd_old = -1; M.kfd_old_failed = true; }
	if (M.kfd_old < 0 && !M.kfd_old_failed) M.kfd_old = open(P_KMSG, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (M.kfd_old >= 0) {
		do n = read(M.kfd_old, g_kbuf, sizeof g_kbuf); while (n < 0 && (errno == EINTR || errno == EPIPE));
	} else {
		int fd = open(P_KMSG, O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0);
		if (fd < 0) return false;
		do n = read(fd, g_kbuf, sizeof g_kbuf); while (n < 0 && (errno == EINTR || errno == EPIPE));
		close(fd);
	}
	return n > 0 && mon_kmsg_seq(g_kbuf, (u32)n, seq);
}

static void kmsg_scan(void)
{
	u32 t = now_s();
	if (M.kc_ok && M.kc_at == t) return;
	M.kc_ok = false;
	if (M.kfd < 0) {                                      /* first scan: the persistent reader reads the whole ring once */
		M.kfd = open(P_KMSG, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (M.kfd < 0) M.kfd = -errno;                    /* logged below as the reason */
		mon_kseq_init(&M.ks);
		mon_kcount_init(&M.kfeed);
		M.kfeed.kmsg = true;
		M.kfeed.ks = &M.ks;
	}
	if (M.kfd >= 0) {
		u32 oldest;
		kmsg_drain(M.kfd, &M.kfeed);                  /* only the records added since the previous scan */
		if (!M.ks.overflow && kmsg_oldest(&oldest)) {
			mon_kseq_retire(&M.ks, oldest);
			mon_kcount_init(&M.kc);
			mon_kseq_counts(&M.ks, &M.kc.fifo_overflow, &M.kc.fsm_o5, &M.kc.ploam_lost);
			M.kc_ok = true;
		} else {
			if (M.ks.overflow && !M.kseq_full_logged)
				LOG(LOG_NOTICE, "[unified_monitor] more than %u matching kernel log records: counting the whole ring "
				    "at every scan", MON_KSEQ_CAP);
			M.kseq_full_logged = M.ks.overflow;
			M.kc_ok = kmsg_full();
		}
	} else {
		u32 cap = 512 * 1024;
		char *buf = scratch_get(cap);
		if (!M.kmsg_fallback_logged) LOG(LOG_NOTICE, "[unified_monitor] %s unavailable (%d), using dmesg", P_KMSG, M.kfd);
		M.kmsg_fallback_logged = true;
		M.kfd = -1;
		if (buf) {
			const char *argv[] = { "dmesg", NULL };
			long n = spawn_capture(argv, buf, cap, 10);
			if (n >= 0 || n == -ENOBUFS) {
				mon_kcount_init(&M.kc);           /* dmesg text: every line counts (N1) */
				mon_kcount_feed(&M.kc, buf, (u32)strlen(buf));
				mon_kcount_end(&M.kc);
				M.kc_ok = true;
			}
			scratch_put(buf, cap);
		}
	}
	M.kc_at = t;
}

/* ---------------------------------------------------------------------------------------------- LAN port 0 */
static void status_write(bool force);

/* the LCT restart disables LAN port 0 (the SFP host lane) for 5 s. Whoever ends that window — the timer,
 * SIGTERM/SIGINT (procd stop or reload), a reboot path, a loop failure, or a NEW instance finding the previous one's
 * `lct_port_off` in monitor.json (SIGKILL, crash) — re-enables it. Enabling an enabled port is harmless. */ /*@ F4 (W490) */
static void lct_port_enable(const char *why)
{
	if (!M.lct_port_off) return;
	if (M.lct_timer >= 0) { evloop_timer_cancel(&M.loop, M.lct_timer); M.lct_timer = -1; }
	u32 idx = 0;
	int r = drv_typed(false, FIO_LAN_PORT_ENABLE, &idx, 4);
	if (r) LOG(LOG_WARNING, "[monitomcid] lan_port_enable 0 failed (%d)", r);
	else if (why) LOG(LOG_NOTICE, "[monitomcid] LAN port 0 re-enabled (%s)", why);
	M.lct_port_off = r != 0;                              /* a failure stays published: the next instance retries */
	M.lct_busy = false;
}

/* ---------------------------------------------------------------------------------------------- reboot paths */
/*@ F9 (W490): the reason is in monitor.json BEFORE the reboot is issued.
 * N12 (W619, user 2026-09-27: "the reboot must be clean, we are not vandals") + TASKS #543 (W637): stock ran `reboot -f`
 * (reboot(2) at once: no service stopped, nothing unmounted). Ours starts the shared reboot (omng_reboot.h) in a DETACHED
 * process: sync, procd's watchdog feeding stopped (the SoC watchdog then resets the board within its timeout whatever
 * happens), busybox `reboot` without -f (procd stops every service and unmounts first), sysrq-b 20 s later if procd's halt
 * has not killed that process by then. The monitor itself then stays alive, doing nothing: SIGTERM and SIGINT back to their
 * default action (procd's shutdown kills this process like every other), SIGHUP ignored (a `monitor reload` in that window
 * must not start a second instance that would monitor, and maybe reboot, again). If the unit is still up
 * OMNG_REBOOT_RETRY_AFTER_S later it runs the same sequence itself, then exits 0 (stock: exit(0) after `reboot -f`). The cause
 * the env already holds (reboottry/rebootcause, written before this call) survives the clean path: config_onu's stop (K15
 * `config_onu init`) consumes the cause only once per boot (config_onu F16).
 * action = the status document's last_action code; text = the plain reason the reboot process logs and writes to the kernel log
 * ("omci-ng: reboot requested by monitomcid: <text>", the one line that survives the reboot — TASKS #661, W937). */
static _Noreturn void reboot_now(const char *action, const char *text)
{
	set_action(action);
	lct_port_enable("reboot");
	status_write(true);
	jobs_kill_all();
	signal(SIGTERM, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGHUP, SIG_IGN);
	do_sync();
	int r = omng_reboot_start("monitomcid", text, 0, M.tick_ms);
	if (r == 0) {
		LOG(LOG_NOTICE, "[monitomcid] reboot started (%s)", action);
		msleep_s(OMNG_REBOOT_RETRY_AFTER_S);
		LOG(LOG_ERR, "[monitomcid] the unit is still up %u s after the reboot started: running it again", OMNG_REBOOT_RETRY_AFTER_S);
	} else {
		LOG(LOG_ERR, "[monitomcid] could not start the reboot process (%d): running it here", r);
	}
	omng_reboot_run("monitomcid", text, 0, M.tick_ms);
	_exit(0);
}

static void debug_and_copy(void)
{
	const char *argv[] = { B_DEBUG, NULL };
	spawn_wait(argv, 120);
	copy_one_click();
}

static void reboottry_fn(void)
{
	if (M.reboottrynum >= M.cfg.totalreboottry) return;
	if (M.cfg.rebootlog) debug_and_copy();
	M.reboottrynum++;
	char n[16];
	snprintf(n, sizeof n, "%d", M.reboottrynum);
	static const u8 ev[] = { EV_REBOOTTRY, EV_REBOOTCAUSE };
	const char *vals[] = { n, "1" };
	env_set(ev, vals, 2, NULL);
	reboot_now("reboot-not-o5", "the PON link did not reach operation (O5) within the reboot wait (gpon.onu.tryreboot)");
}

static void fifo_reboot(u32 count)
{
	LOG(LOG_EMERG, "[monitomcid] CRITICAL: FIFO[device] overflow count %u, rebooting...", count);
	if (M.cfg.rebootlog) debug_and_copy();
	env_set1(EV_REBOOTCAUSE, "2");
	do_sync();
	msleep_s(1);
	reboot_now("reboot-fifo-overflow", "the OMCI message queue from the driver overflowed "
		   "(gpon.onu.fifo_overflow_action=reboot)");
}

static void cop_reboot(s32 err)
{
	LOG(LOG_ERR, "[monitomcid] copreboot triggered: errorcode %d", err);
	debug_and_copy();
	/*@ stock: `omci_pipe meas 256 0 6 1` (ONU-G alarm 6 on). W914 (TASKS #658 D3, omcid's ONE transport): the same request is
	 * omcid's `cli` method, called as the OLT-type reads call me.get — one process, no omci_pipe in between */
	const char *argv[] = { B_UBUS, "call", "omcid", "cli", "{\"line\":\"meas 256 0 6 1\\n\"}", NULL };
	spawn_wait(argv, 10);
	msleep_s(10);
	env_set1(EV_REBOOTCAUSE, "4");
	do_sync();
	char text[96];
	snprintf(text, sizeof text, "the packet engine reported error %d (gpon.onu.cop_reboot)", (int)err);
	reboot_now("reboot-cop", text);
}

/*@ the restore's MACs (N3, #CLONE-DELTA(MAC one home)): each interface of ours with a MAC setting (lct, host: omng_mac_home.h
 * OMNG_MAC_IFACES) gets the unit's MAC for its port — omng_mac_unit: this boot's ethaddr= on the kernel command line + the port's
 * offset, the vendor base when that ethaddr is no usable MAC (W908, #658, one way: until then /lib/falcon.sh's falcon_mac_get
 * ran in a shell) — written into the MAC's ONE HOME: the `config device` section netifd uses for the interface's netdev
 * (omng_mac_home_find), without one the interface's own macaddr, which netifd reads then. Decided on /etc/config/network as read
 * under the commit's lock, both interfaces in ONE commit. On an HGU (/etc/config/.hgu: no LCT — stock's falcon_default_lct_get
 * gave falcon_mac_get nothing to derive) the LCT's MAC is left as it is (N11: never deleted because no MAC was derived). */
struct rm_job { const char *eth; bool hgu; };

static const char *const RESTORE_LCT[2] = { OMNG_LCT_DEFAULT_ADDR, OMNG_LCT_DEFAULT_MASK };

static int restore_net_edit(ucf_pkg *p, void *ctx)
{
	struct rm_job *j = ctx;
	int n = 0;
	if (!j->hgu && ucf_find_sec(p, "lct")) {
		int r = ucf_set(p, "lct", "ipaddr", RESTORE_LCT[0]);
		if (r < 0)
			return r;
		n += r;
		r = ucf_set(p, "lct", "netmask", RESTORE_LCT[1]);
		if (r < 0)
			return r;
		n += r;
		r = ucf_delete(p, "lct", "gateway");
		if (r < 0 && r != -ENOENT)
			return r;
		n += r > 0 ? r : 0;
	}
	for (u32 k = 0; k < OMNG_MAC_IFACES_N; k++) {
		const struct omng_mac_iface *f = &OMNG_MAC_IFACES[k];
		char nd[64], sec[24], mac[18];
		unsigned char m[6];
		if (j->hgu && str_eq(f->iface, "lct"))
			continue;
		omng_mac_iface_netdev(omng_ucf_get, p, f->iface, nd, sizeof nd);
		int idx = omng_mac_home_find(omng_ucf_get, p, nd, NULL);
		if (idx >= 0)
			snprintf(sec, sizeof sec, "@device[%d]", idx);
		else if (ucf_find_sec(p, f->iface))
			strlcpy(sec, f->iface, sizeof sec);
		else
			continue;                                  /* no such interface: nothing has its MAC */
		(void)omng_mac_unit(j->eth, f->offset, m);
		omng_mac_fmt(m, mac, false);
		int r = ucf_set(p, sec, "macaddr", mac);
		if (r < 0)
			return r;
		n += r;
	}
	return n;
}

static void restore_network(const char *cmdline_eth, bool hgu)
{
	/* the commit's arena grows like the reads' (a commit holds ~4 copies of the package's largest value: ucf.h);
	 * ucf_commit_edit writes nothing before its export succeeded, so a retry starts from the same file */ /*@ #574 */
	struct ucf_big b = { 0 };
	struct rm_job j = { cmdline_eth, hgu };
	bool ch;
	int r = -ENOMEM;
	while (ucf_grow(&b.arena, &b.arena_cap, NULL, CONF_ARENA, UCF_ARENA_MAX)) {
		struct arena a;
		arena_init(&a, b.arena, b.arena_cap);
		r = ucf_commit_edit("network", restore_net_edit, &j, NULL, &a, &ch);
		if (r >= 0 || !(a.failed || r == -ENOMEM || r == -ENOBUFS)) break;
	}
	if (r) LOG(LOG_WARNING, "[monit_optic] the restore's LCT address and MAC addresses not saved (%d)", r);
	if (hgu) LOG(LOG_WARNING, "[monit_optic] no LCT on this unit (HGU): its MAC left unchanged");
	ucf_big_free(&b);
}

/*@ the restore's env batch (its own function: envguard_mon runs exactly it). W861 (DEVIATIONS §G "LCT gateway"): the LCT address
 * of every reset to defaults (src/common/omng_lct.h, the user's Q2) and NO gateway ("" = deleted) — stock wrote 192.168.1.10 and
 * Huawei's 192.168.2.0, the network address of another subnet. F13-equivalent (orchestrator 2026-09-25; config_onu's
 * `factoryreset` rule): per-unit factory data is never destroyed — ethaddr gets stock's ac:9a:96:00:00:00 only where the
 * stored value is not a MAC, which the WRITE decides on its own read under its lock (MON_ENV keep_mac, W1368): never a read of
 * ours before it, which another writer could change, or which could fail and pass for "no MAC". Returns env_set's result. */
static int restore_env(void)
{
	static const u8 ev[] = { EV_IPADDR, EV_NETMASK, EV_GATEWAYIP, EV_ETHADDR };
	const char *vals[] = { RESTORE_LCT[0], RESTORE_LCT[1], "", MON_ENV[EV_ETHADDR].only };
	u32 kept = 0;
	int r = env_set(ev, vals, ARRAY_LEN(ev), &kept);
	if (kept & (1u << 3))
		LOG(LOG_NOTICE, "[monit_optic] Restore keeps this unit's ethaddr.");   /* N7: no MAC in syslog */ /*@ D12 */
	return r;
}

static void do_restore(void)
{
	LOG(LOG_NOTICE, "[monit_optic] Restoring default settings and rebooting ...");
	(void)restore_env();
	static char cl[4096];
	char eth[64];
	if (io_read_file("/proc/cmdline", cl, sizeof cl) < 0) cl[0] = 0;
	(void)omng_cmdline_get(cl, "ethaddr", eth, sizeof eth);
	restore_network(eth, access("/etc/config/.hgu", F_OK) == 0);
	explicit_bzero(eth, sizeof eth);
	const char *pw[] = { "passwd", "-d", "root", NULL };
	spawn_wait(pw, 15);
	do_sync();
	reboot_now("restore-defaults", "default settings restored after repeated losses of the fibre signal (gpon.onu.los_restore)");
}

/* ---------------------------------------------------------------------------------------------- per-second */
static void los_handle(void)
{
	u32 t = now_s();
	u32 r = mon_los_step(&M.los, t, M.los_prev, M.los_now, M.cfg.los_restore, M.cfg.los_window_s, MON_LOS_CONFIRM_S);
	if ((r & MON_LA_IGNORED) && (!M.los_ignored_logged || t - M.los_ignored_at > M.cfg.los_window_s)) {
		LOG(LOG_NOTICE, "[monit_optic] %d signal losses within %u s; restoring default settings is off "
		    "(gpon.onu.los_restore), nothing done", MON_LOS_EVENTS, M.cfg.los_window_s);
		M.los_ignored_logged = true;                    /* at most once per window: a flapping fibre is not a log flood */
		M.los_ignored_at = t;
	}
	if (r & MON_LA_ARMED)
		LOG(LOG_NOTICE, "[monit_optic] %d signal losses within %u s: default settings will be restored and the "
		    "module rebooted once the signal has been back for %u s; unplug the fibre again to cancel",
		    MON_LOS_EVENTS, M.cfg.los_window_s, MON_LOS_CONFIRM_S);
	if (r & MON_LA_CONFIRMING)
		LOG(LOG_NOTICE, "[monit_optic] signal back: restoring default settings in %u s unless it is lost again",
		    MON_LOS_CONFIRM_S);
	if ((r & MON_LA_CANCEL) && (r & MON_LA_UNKNOWN))
		LOG(LOG_NOTICE, "[monit_optic] signal state not read every second during the confirmation: restore cancelled");
	if (r & MON_LA_CANCEL) LOG(LOG_NOTICE, "[monit_optic] Cancelling restore default settings ...");
	if (r & MON_LA_EXPIRED)
		LOG(LOG_NOTICE, "[monit_optic] signal not back within %u s of the first loss: restore cancelled",
		    M.cfg.los_window_s);
	if (r & MON_LA_RESTORE) do_restore();
}

/* the LOS check switched off (disable_sigstatus) CANCELS an armed or confirming gesture; it never pauses it */ /*@ F1 (W490) */
static void los_off(void)
{
	if (mon_los_off(&M.los) & MON_LA_CANCEL) {
		LOG(LOG_NOTICE, "[monit_optic] LOS check switched off (gpon.onu.disable_sigstatus): restore cancelled");
		LOG(LOG_NOTICE, "[monit_optic] Cancelling restore default settings ...");
	}
}

/*@ D2 + F6/F11 (W492): gated by enable_txstatus (stock2's monitor re-enabled TX at every tick with it set, SPEC §4.2).
 * A TX-off period is classified once (mon_core.h): only an off period the DRIVER started (O7 or a power-save laser-off
 * state) is ever undone, and only after that cause has ended; a disable nobody explains is deliberate and is kept. */
static const char *tx_guard(void)
{
	if (!M.cfg.txstatus) return "off";
	switch (M.tx.last) {
	case MON_TXD_ON: return "tx_on";
	case MON_TXD_HOLD:
		return M.tx.cause == MON_TXC_HOLD_START ? "hold_start" : M.tx.cause == MON_TXC_HOLD_UNKNOWN ? "hold_unknown"
												: "hold_deliberate";
	case MON_TXD_O7: return "wait_o7";
	case MON_TXD_PSM: return "wait_psm";
	case MON_TXD_UNKNOWN_STATE: return "wait_state";
	case MON_TXD_BACKOFF: case MON_TXD_ENABLE: return "reenabling";
	default: return "tx_unknown";
	}
}

static void tx_block(void)
{
	int st = -1, ps = -1;
	int tx = M.txs_ok ? (M.txs.tx_enable != 0) : -1;
	if (tx == 0) {                                        /* TX first, then the states (the drivers store them first) */
		st = ploam_read() ? (int)M.ploam.curr_state : -1;
		ps = psm_read() ? (int)M.psm[0] : -1;
	}
	enum mon_txd prev = M.tx.last;
	enum mon_txd d = mon_tx_decide(&M.tx, now_s(), tx, st, ps);
	bool changed = d != prev;
	switch (d) {
	case MON_TXD_ENABLE: {
		int r = drv_typed(true, FIO_BOSA_TX_ENABLE, NULL, 0);
		LOG(LOG_NOTICE, "[monit_optic] optic tx disabled detected, re-renabled tx ...");
		if (r) LOG(LOG_WARNING, "[monit_optic] tx enable failed (%d) in O%d", r, st);
		set_action("tx-reenable");
		break;
	}
	case MON_TXD_HOLD:
		if (!changed) break;
		if (M.tx.cause == MON_TXC_HOLD_START)
			LOG(LOG_NOTICE, "[monit_optic] optic tx is off and has not been on since the monitor started: not "
			    "re-enabling (a laser switched off on purpose is never switched back on)");
		else if (M.tx.cause == MON_TXC_HOLD_UNKNOWN)
			LOG(LOG_NOTICE, "[monit_optic] optic tx switched off while the PLOAM or power-save state was unreadable: "
			    "treated as deliberate, not re-enabling");
		else
			LOG(LOG_NOTICE, "[monit_optic] optic tx switched off in O%d, not by the OLT (O7) or power saving: "
			    "treated as deliberate, not re-enabling", st);
		set_action("tx-hold");
		break;
	case MON_TXD_O7:
		if (changed) LOG(LOG_NOTICE, "[monit_optic] optic tx disabled in O7 (emergency stop by the OLT): not re-enabling");
		break;
	case MON_TXD_PSM:
		if (changed)
			LOG(LOG_NOTICE, "[monit_optic] optic tx off in power-save state %d (the driver's own sleep): not re-enabling", ps);
		break;
	case MON_TXD_UNKNOWN_STATE:
		if (changed) LOG(LOG_WARNING, "[monit_optic] optic tx disabled but the PLOAM or power-save state is unreadable: not re-enabling");
		break;
	default:
		break;
	}
}

/* --- vlanexec: O5 / not-O5 --- */
static void olt_done45(struct job *j, int status);

/* one attribute's bytes as hex (lowercase, no separators: me.get's `raw`), "" when omcid answered none (no such ME / attribute,
 * not running). As stock with omci_pipe's, the child's exit status is not read: only the answer counts. */
static void olt_attr(const struct job *j, char *out, u32 cap)
{
	if (omng_json_member_str(j->out, "raw", out, cap) < 0) out[0] = 0;
}

static void olt_done131(struct job *j, int status)
{
	(void)status;
	olt_attr(j, M.olt_type, sizeof M.olt_type);
	if (!M.olt_type[0]) strlcpy(M.olt_type, "20202020", sizeof M.olt_type);
	const char *argv[] = { B_UBUS, "call", "omcid", "me.get", "{\"class\":45,\"inst\":1,\"attrs\":[1]}", NULL };
	if (job_start(argv, 6, olt_done45) < 0) olt_done45(j, -EBUSY);
}

static void olt_done45(struct job *j, int status)
{
	M.olt_busy = false;
	if (status == -EBUSY) M.olt_45[0] = 0;
	else olt_attr(j, M.olt_45, sizeof M.olt_45);
	/*@ (W978: stock2's /tmp/collect "olt type:<hex>" file is no longer written — nothing reads it, here or in stock2's own
	 *  rootfs: only stock2's monitor names it, as its writer. The OLT type stays in monitor.json's olt_vendor.) */
	if (!str_eq(M.olt_type, "20202020") && M.olt_45[0]) {
		M.olt_retry = 30;
	} else {
		if (M.olt_logflag < 5)
			LOG(LOG_NOTICE, "[vlanexec_monitor] olt type and spanning tree not detected, waiting ...");
		++M.olt_retry;
	}
	if (M.olt_type[0] && !str_eq(M.olt_type, "20202020")) M.collectflag = 2;
}

static void olttype_start(void)
{
	if (M.olt_busy || M.olt_retry >= 30) return;
	M.olt_logflag = M.vlan_logflag;
	const char *argv[] = { B_UBUS, "call", "omcid", "me.get", "{\"class\":131,\"inst\":0,\"attrs\":[1]}", NULL };
	M.olt_busy = true;                                   /* before: a synchronous completion (N5) clears it itself */
	if (job_start(argv, 6, olt_done131) < 0) {
		M.olt_busy = false;
		M.olt_retry++;                                 /* N3: a missing ubus counts as a try (bounded at 30) */
	}
}

/* the monitor is the only reader and writer of /tmp/oltstatus1|2 (stock2's rootfs and our image:
 * no other program names them), so the value it last read or wrote is kept and the file is not read back every O5
 * check. The file must still EXIST: one access() per check, and a missing file drops the kept value — the code below
 * then runs exactly as before (create "0", read it, compare, rewrite). */ /*@ D3 (r626, W715 P9b) */
struct oltst { bool known; s32 last; };
static struct oltst g_olt1, g_olt2;

static void oltstatus(const char *path, struct oltst *k, bool create, u32 cur, const char *what)
{
	char b[32];
	if (k->known && access(path, 0) != 0) k->known = false;
	if (!k->known) {
		if (create && access(path, 0) != 0) file_put(path, "0");
		if (!file_get(path, b, sizeof b)) strlcpy(b, "0", sizeof b);
		mon_trim(b);
		k->last = mon_atoi(b);
		k->known = true;
	}
	s32 last = k->last;
	if ((s64)cur > (s64)last) {
		if (M.vlan_logflag < 5) LOG(LOG_NOTICE, "[vlanexec_monitor] %s detected ...", what);
		M.totalizerflag++;                             /* stock: incremented, never read */
	}
	if ((s64)cur != (s64)last) {
		snprintf(b, sizeof b, "%u", cur);
		if (file_put(path, b) == 0) k->last = mon_atoi(b);   /* what the file now says, as the next read would see it */
		else k->known = false;                               /* not written: the next check reads the file again */
	}
}

#define ENV_BACKOFF_MIN 60u                           /* F8: first retry of a failed reboottry reset after 60 s */
#define ENV_BACKOFF_MAX 3600u                         /*     doubling to one hour */
/* the result of a reboottry reset (env_set's return value), at once or when the asynchronous write ends */
static void reboottry_result(int r)
{
	if (r < 0) {
		M.env_backoff = M.env_backoff ? MIN(M.env_backoff * 2, ENV_BACKOFF_MAX) : ENV_BACKOFF_MIN;
		M.env_retry_at = now_s() + M.env_backoff;
		LOG(LOG_WARNING, "[vlanexec_monitor] reboottry reset failed (%d); next try in %u s", r, M.env_backoff);
		return;
	}
	M.env_backoff = 0;
	M.env_checked = true;
	M.o5_since_env = 0;
}

static void reboottry_reset(void)
{
	/* stock: `fw_setenv reboottry 0` on EVERY O5 check (~every 10 s, an mtd1 erase each on stock2). Here: read the
	 * env on entry to O5 and every MON_ENV_RECHECK_CHECKS checks after, write only when the value is not "0".
	 * a FAILED attempt backs off (60 s doubling to 1 h) instead of retrying at every O5 check.
	 * the write runs beside the tick (env_set1_async); while it is in flight nothing is started again. */ /*@ F8 (W490); D3 (r626) */
	u32 t = now_s();
	if (EJ.j) return;
	if (M.env_backoff && (s32)(t - M.env_retry_at) < 0) return;
	if (M.env_checked && ++M.o5_since_env < MON_ENV_RECHECK_CHECKS) return;
	int r = env_set1_async(EV_REBOOTTRY, "0", reboottry_result);
	if (r != 1) reboottry_result(r);
}

/* the owner's PON line switch as mod_onu holds it (its module parameter pon_line): true only when it reads "off" —
 * absent (an older driver) or unreadable is "on", the reboot rule's own behaviour */
static bool line_off_now(void)
{
	char b[8];
	long n = io_read_file("/sys/module/mod_onu/parameters/pon_line", b, sizeof b - 1);
	if (n <= 0) return false;
	b[n] = 0;
	return str_startswith(b, "off");
}

static void o5_block(void)
{
	char state = ploam_read() ? (char)('0' + M.ploam.curr_state) : 0;
	char sigstate = M.los_now >= 0 ? (char)('0' + M.los_now) : 0;
	if (state != M.last_state) {
		M.vlan_logflag = 0;
		M.last_state = state;
		if (state == '5') { LOG(LOG_NOTICE, "[vlanexec_monitor] ONU reached O5 state..."); M.env_checked = false; }
	}
	if (state != '5') {
		M.vlan_logflag = 0;
		/* stock reads an unreadable driver as "not O5, signal present" and counts it toward the
		 * tryreboot reboot. Here an unknown PLOAM state or LOS is NEUTRAL: no wait counted, none reset, no reboot. An
		 * ioctl the driver cannot answer (ENOTTY: an ABI mismatch, a module not loaded) says nothing about the PON
		 * link, and rebooting on it could reset a unit that is in service. */ /*@ F5 (W490/W492) */
		if (!state || !sigstate) {
			if (!M.retry_unknown_logged && M.cfg.tryreboot)
				LOG(LOG_NOTICE, "[vlanexec_monitor] PLOAM state or LOS unreadable: not counted toward a reboot");
			M.retry_unknown_logged = true;
			return;
		}
		M.retry_unknown_logged = false;
		if (line_off_now()) {
			if (!M.line_off_logged && M.cfg.tryreboot)
				LOG(LOG_NOTICE, "[vlanexec_monitor] the PON line is taken down by the setting gpon.onu.line: not counted toward "
				    "a reboot");
			M.line_off_logged = true;
			return;
		}
		M.line_off_logged = false;
		s32 total_wait = M.cfg.totalrebootwait, total_try = M.cfg.totalreboottry;
		bool en = M.cfg.tryreboot;
		if (en && total_wait > 0 && total_try > 0 && sigstate != '1' && M.reboottrynum < total_try) {
			if (M.rebootwaitnum >= total_wait) {
				LOG(LOG_NOTICE, "[vlanexec_monitor] reboot try enabled, total rebootwait times reached, rebooting ...");
				reboottry_fn();
			} else {
				LOG(LOG_NOTICE, "[vlanexec_monitor] reboot try enabled, current reboot wait times: %d, waiting for reboot ...",
				    M.rebootwaitnum);
				M.rebootwaitnum++;
			}
		} else if (M.offline_log_count < 1) {
			if (sigstate == '1')
				LOG(LOG_NOTICE, "[vlanexec_monitor] current loss_of_signal state: %c, waiting ...", sigstate);
			else if (!en || total_wait <= 0 || total_try <= 0)
				LOG(LOG_NOTICE, "[vlanexec_monitor] reboot try not enabled or params not set, waiting ...");
			else
				LOG(LOG_NOTICE, "[vlanexec_monitor] reboot try limit reached, giving up ...");
			M.offline_log_count++;
		}
		return;
	}
	M.rebootwaitnum = 0;
	reboottry_reset();
	if (M.vlan_logflag >= 5) M.vlandebug_live = false;
	kmsg_scan();
	if (M.kc_ok) {                                        /* stock: a failed dmesg reads as 0; we skip instead */
		oltstatus(P_OLTSTATUS1, &g_olt1, true, M.kc.fsm_o5, "FSM O5");
		oltstatus(P_OLTSTATUS2, &g_olt2, false, M.kc.ploam_lost, "PLOAM Rx - message lost");
	}
	if (M.collectflag < 2) olttype_start();
	if (M.vlan_logflag < 5) M.vlan_logflag++;
}

/* --- monitomcid: LCT, FIFO, COP --- */
static void lct_enable_cb(void *ctx, int id)
{
	(void)ctx; (void)id;
	M.lct_timer = -1;                                     /* fired: the slot is free, nothing to cancel */
	lct_port_enable(NULL);
	M.lct_busy = false;
}

static void lctrestart(void)
{
	if (M.lcttrynum < M.cfg.total_lct_try) {
		u32 idx = 0;
		int r = drv_typed(false, FIO_LAN_PORT_DISABLE, &idx, 4);
		if (r) LOG(LOG_WARNING, "[monitomcid] lan_port_disable 0 failed (%d)", r);
		set_action("lct-restart");
		M.lcttrynum++;
		M.lctwaitnum = 0;
		M.lct_busy = true;                              /* until the port is back up */
		M.lct_port_off = true;                          /* F4: published at once, before the 5-s window */
		M.lct_timer = evloop_timer(&M.loop, 5 * M.tick_ms, 0, lct_enable_cb, NULL);
		if (M.lct_timer < 0) lct_enable_cb(NULL, 0);
		else status_write(true);
	} else {
		LOG(LOG_NOTICE, "[monitomcid] LCT restart limit %d reached, giving up.", M.lcttrynum);
	}
}

static void lct_ping2_done(struct job *j, int status)
{
	(void)status;
	bool lost2 = mon_ping_all_lost(j->out);
	M.lct_busy = false;
	if (M.lct_lost1 && lost2) {
		if (M.lctwaitnum < M.cfg.total_lct_wait) {
			LOG(LOG_NOTICE, "[monitomcid] LCT link error, wait count: %d", M.lctwaitnum);
			M.lctwaitnum++;
		} else {
			LOG(LOG_WARNING, "[monitomcid] LCT timeout, restarting port...");
			lctrestart();
		}
	} else {
		M.lctwaitnum = 0;
	}
}

static void lct_ping1_done(struct job *j, int status)
{
	(void)status;
	M.lct_lost1 = mon_ping_all_lost(j->out);
	const char *argv[] = { "ping", "-W", "1", "-c", "3", M.cfg.trackip2, NULL };
	if (job_start(argv, 8, lct_ping2_done) < 0) M.lct_busy = false;   /* 1: ping2_done already cleared it */
}

static void lct_block(void)
{
	if (!M.cfg.lct_restart_try || M.cfg.total_lct_wait <= 0) return;
	if (!M.cfg.trackip1[0] || !M.cfg.trackip2[0]) return;
	if (M.lct_busy) return;
	if (!mon_ipv4_ok(M.cfg.trackip1) || !mon_ipv4_ok(M.cfg.trackip2)) {
		if (!M.lct_ip_logged) LOG(LOG_WARNING, "[monitomcid] trackip1/trackip2 is not an IPv4 address: LCT check skipped");
		M.lct_ip_logged = true;
		return;
	}
	const char *argv[] = { "ping", "-W", "1", "-c", "3", M.cfg.trackip1, NULL };
	M.lct_busy = true;                                    /* before: a synchronous completion (N5) manages it itself */
	if (job_start(argv, 8, lct_ping1_done) < 0) M.lct_busy = false;
}

static void cop_block(void)
{
	s32 err;
	long n = onu_cli("gpetr 10 1");
	M.cop_ok = n >= 0 && mon_cli_errorcode(g_cli, &err);
	if (!M.cop_ok) return;
	M.cop_err = err;
	/*@ Stock's `onu` exits 255 unless the reply starts "errorcode=0" (W476, measured), so stock's copreboot returns
	 * before its threshold for EVERY non-zero errorcode: it never reboots. That stays the default; the intended
	 * action (errorcode < -4000 -> reboot) is opt-in: gpon.onu.cop_reboot=1. */
	if (err >= MON_COP_THRESHOLD) return;
	if (!M.cfg.cop_reboot) {
		if (!M.cop_logged)
			LOG(LOG_NOTICE, "[monitomcid] gpetr 10 1 errorcode %d; rebooting on it is off (gpon.onu.cop_reboot)", err);
		M.cop_logged = true;
		return;
	}
	cop_reboot(err);
}

/*@ ---- gpon.onu.fifo_overflow_action (TASKS #465, user decision Q7; IMPL_MONITOR.md §12) -----------------
 * The line names the FIFO "device" only: every per-open-handle event FIFO of mod_onu carries that name, so the line
 * cannot say WHICH subscriber stopped reading (IMPL_STATUS_HUB §9.3). The subscribers are omcid and omci_ngd; omci_ngd
 * guards itself (its stall guardian suspends its handles within ~0.2 s, its own trip after an overflow), so a count
 * above the threshold is attributed to omcid, the one without a guard, and `restart` restarts the omcid PROCESS through
 * `config_onu omcid_restart_process` (TASKS #620: a hung omcid never answers `ubus call omcid reregister`, so this stays a
 * process restart — `/etc/init.d/omcid.sh restart`; the new omcid switches the PON line off and on before it builds its MIB,
 * so the ONU re-registers by itself, and the old one's exit leaves the host link on). Stock reboots the unit — which restarts
 * omcid too — so the restart is never less than stock does for omcid, at the cost of the OMCI session instead of ~75 s.
 * Only NEW lines count (after the last action): the old ones stay in the kernel ring, which a reboot would have cleared.
 * At most one restart per MON_FIFO_RESTART_GAP_S; `log` logs each episode once. */
static u32 fifo_new(void)
{
	if (M.kfd >= 0 && !M.ks.overflow)
		return M.fifo_marked ? mon_kseq_count_after(&M.ks, MON_KP_FIFO, M.fifo_mark_seq) : M.kc.fifo_overflow;
	if (M.kc.fifo_overflow < M.fifo_base) M.fifo_base = M.kc.fifo_overflow;   /* records left the ring meanwhile */
	return M.kc.fifo_overflow - M.fifo_base;
}

/* every FIFO line counted so far is handled */
static void fifo_mark(void)
{
	u32 s;
	if (M.kfd >= 0 && !M.ks.overflow && mon_kseq_last(&M.ks, MON_KP_FIFO, &s)) {
		M.fifo_marked = true;
		M.fifo_mark_seq = s;
	}
	if (M.kc_ok) M.fifo_base = M.kc.fifo_overflow;
}

static void fifo_restart_done(struct job *j, int status)
{
	(void)j;
	M.fifo_busy = false;
	int code = status >= 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
	kmsg_scan();                                          /* the stalled instance's lines, up to now, are handled */
	fifo_mark();
	if (code == 0) LOG(LOG_NOTICE, "[monitomcid] omcid restarted after the FIFO overflow");
	else if (code == 1) LOG(LOG_NOTICE, "[monitomcid] omcid is not running: the FIFO overflow lines were not its; "
				   "nothing restarted");
	else LOG(LOG_WARNING, "[monitomcid] omcid restart after the FIFO overflow failed (config_onu omcid_restart_process "
		 "%s %d)", status >= 0 ? "exit" : "error", status >= 0 ? code : status);
}

static void fifo_restart(u32 n)
{
	u32 t = now_s();
	if (M.fifo_busy) return;
	if (M.fifo_restarted && t - M.fifo_restart_at < MON_FIFO_RESTART_GAP_S) {
		if (!M.fifo_wait_logged)
			LOG(LOG_NOTICE, "[monitomcid] FIFO[device] overflow: %u new lines; omcid was restarted %u s ago, the next "
			    "restart is allowed in %u s", n, t - M.fifo_restart_at, MON_FIFO_RESTART_GAP_S - (t - M.fifo_restart_at));
		M.fifo_wait_logged = true;
		return;
	}
	LOG(LOG_WARNING, "[monitomcid] FIFO[device] overflow: %u new lines, an event subscriber stopped reading; "
	    "restarting omcid (gpon.onu.fifo_overflow_action=restart)", n);
	M.fifo_busy = true;
	M.fifo_restarted = true;
	M.fifo_restart_at = t;
	M.fifo_wait_logged = false;
	set_action("restart-omcid-fifo");
	const char *argv[] = { B_CONFIG_ONU, "omcid_restart_process", "monitor-fifo_overflow", NULL };
	int r = job_start(argv, 120, fifo_restart_done);
	if (r < 0) {
		M.fifo_busy = false;
		LOG(LOG_WARNING, "[monitomcid] cannot run %s (%d): omcid not restarted", B_CONFIG_ONU, r);
		fifo_mark();
	}
}

static void fifo_check(void)
{
	if (M.cfg.fifo_action_bad && !M.fifo_bad_logged)
		LOG(LOG_WARNING, "[monitomcid] gpon.onu.fifo_overflow_action is not restart, reboot or log: using restart");
	M.fifo_bad_logged = M.cfg.fifo_action_bad;
	u32 n = fifo_new();
	if (n <= MON_FIFO_THRESHOLD) return;
	if (M.cfg.fifo_action == MON_FIFO_REBOOT) fifo_reboot(M.kc.fifo_overflow);        /* stock */
	if (M.cfg.fifo_action == MON_FIFO_LOG) {
		LOG(LOG_WARNING, "[monitomcid] FIFO[device] overflow: %u new lines; no action (gpon.onu.fifo_overflow_action=log)",
		    n);
		set_action("fifo-overflow-logged");
		fifo_mark();
		return;
	}
	fifo_restart(n);
}

/*@ ---- omcid stuck (TASKS #583, W740; W757; the verdict is mon_core.c's mon_stuck_*) ----------------------------------
 * The same condition as the FIFO overflow (omcid takes no OMCI from the OLT), seen MINUTES earlier: the driver's frame count
 * moves, omcid's own count of the OMCI it took does not. Its action is gpon.onu.fifo_overflow_action's, through the same
 * restart (config_onu, "monitor-omcid_stuck") and the same MON_FIFO_RESTART_GAP_S. Inputs, every tick in EVERY PLOAM state
 * (W757): OUR omcid's status document /var/run/omci-ng/omcid.json — its `omci` counts and its pid (TASKS #632 step 3, W830:
 * until then lib_hook's stats page, which omci_ngd created, and a /proc scan for the pid); one readlink of /proc/<pid>/exe per
 * tick (the document names an omcid that RUNS); and, in O5 only, /proc/driver/onu/status once the count has stood still for
 * MON_STUCK_READ_S, then every MON_STUCK_READ_S. omcid rewrites the document within a second of a change (omcid_main.c
 * doc_tick: at most once a second while OMCI flows), so a hung omcid — stopped, blocked, spinning outside its loop — leaves it
 * standing, while a slow one keeps moving it. Read whole every tick (~4 KB, open/read/close): no mapping, no process. */
#define B_OMCID OMNG_BIN_OMCID

/* true while `pid` is an omcid: /proc/<pid>/exe resolves to B_OMCID (or that binary replaced under it, "… (deleted)").
 * False once it has exited — a zombie's exe no longer resolves, a reaped pid has no directory, a reused pid names another
 * program. (config_onu's omcid_pid_is, the same test.) */
static bool stk_omcid_is(int pid)
{
	char p[48], exe[64];
	snprintf(p, sizeof p, "/proc/%d/exe", pid);
	long l = readlink(p, exe, sizeof exe - 1);
	if (l <= 0) return false;
	exe[l] = 0;
	return str_eq(exe, B_OMCID) || str_eq(exe, B_OMCID " (deleted)");
}

/* omcid.json -> the counts and the pid it names (false: no document, not OUR omcid's, or without `omci` — an older omcid) */
static bool stk_doc(struct mon_stuck_in *in, s32 *pid)
{
	static char b[OMNG_OMCID_DOC_MAX];                          /* omcid.json's bound (omng_status.h) */
	long n = io_read_file(OMNG_OMCID_DOC, b, sizeof b);
	if (n <= 0) return false;                                   /* (-EFBIG: larger than omcid ever writes — not read) */
	return mon_stuck_doc(b, (u32)n, in, pid);
}

/* "OMCI downstream = N" (mod_onu onu_proc_status_get, a signed %d of a u32 counter: read back as u32) */
static bool stk_driver(u32 *v)
{
	static char b[8192];
	int fd = open(P_ONU_STATUS, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) {
		char rxbuf[32];
		u64 val = 0;
		long rn = io_read_file("/sys/class/net/gem-omci/statistics/rx_packets", rxbuf, sizeof rxbuf);
		if (rn > 0 && parse_u64_full(rxbuf, 10, &val) == 0) {
			if (v) *v = (u32)val;
			return true;
		}
		return false;
	}
	long n = 0, r;
	while (n < (long)sizeof b - 1 && ((r = read(fd, b + n, sizeof b - 1 - (size_t)n)) > 0 || (r < 0 && errno == EINTR)))
		if (r > 0) n += r;
	close(fd);
	b[n > 0 ? n : 0] = 0;
	return mon_onu_status_omci_down(b, v);                 /* (mon_core.c: the parse the stuck probe shares) */
}

static void stuck_restart_done(struct job *j, int status)
{
	(void)j;
	M.fifo_busy = false;
	M.stk_restart = false;
	int code = status >= 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
	kmsg_scan();                                          /* the stuck instance's overflow lines, if any, are handled */
	fifo_mark();
	if (code == 0) LOG(LOG_NOTICE, "[monitomcid] omcid restarted: it had stopped taking the OLT's OMCI messages");
	else if (code == 1) LOG(LOG_NOTICE, "[monitomcid] omcid is not running: nothing restarted");
	else LOG(LOG_WARNING, "[monitomcid] omcid restart failed (config_onu omcid_restart_process %s %d)",
		 status >= 0 ? "exit" : "error", status >= 0 ? code : status);
}

/* the verdict's action; false = not taken now (the restart gap or a running restart): ask again at the next read.
 * head/what: verdict A "takes no OMCI" / "<n> messages from the OLT reached the driver in <s> s, none reached omcid";
 * verdict B "answers no OMCI" / "omcid read <n> requests from the OLT and answered none in <s> s" */ /*@ W757 */
static bool stuck_act(const char *head, const char *what)
{
	if (M.cfg.fifo_action == MON_FIFO_LOG) {
		LOG(LOG_WARNING, "[monitomcid] omcid %s: %s; no action (gpon.onu.fifo_overflow_action=log)", head, what);
		set_action("omcid-stuck-logged");
		return true;
	}
	if (M.cfg.fifo_action == MON_FIFO_REBOOT) {
		LOG(LOG_EMERG, "[monitomcid] CRITICAL: omcid %s (%s), rebooting...", head, what);
		if (M.cfg.rebootlog) debug_and_copy();
		env_set1(EV_REBOOTCAUSE, "2");                 /* stock's FIFO-overflow cause: the same condition */
		do_sync();
		msleep_s(1);
		reboot_now("reboot-omcid-stuck", "omcid stopped handling the OLT's OMCI messages (gpon.onu.fifo_overflow_action=reboot)");
		return true;
	}
	u32 t = now_s();
	if (M.fifo_busy) return false;
	if (M.fifo_restarted && t - M.fifo_restart_at < MON_FIFO_RESTART_GAP_S) {
		if (!M.stk_wait_logged)
			LOG(LOG_NOTICE, "[monitomcid] omcid %s (%s); omcid was restarted %u s ago, the next restart is allowed in %u s",
			    head, what, t - M.fifo_restart_at, MON_FIFO_RESTART_GAP_S - (t - M.fifo_restart_at));
		M.stk_wait_logged = true;
		return false;
	}
	LOG(LOG_WARNING, "[monitomcid] omcid %s: %s; restarting omcid (gpon.onu.fifo_overflow_action=restart)", head, what);
	M.fifo_busy = true;
	M.stk_restart = true;
	M.fifo_restarted = true;
	M.fifo_restart_at = t;
	M.stk_wait_logged = false;
	M.fifo_wait_logged = false;
	set_action("restart-omcid-stuck");
	const char *argv[] = { B_CONFIG_ONU, "omcid_restart_process", "monitor-omcid_stuck", NULL };
	int r = job_start(argv, 120, stuck_restart_done);
	if (r < 0) {
		M.fifo_busy = false;
		M.stk_restart = false;
		LOG(LOG_WARNING, "[monitomcid] cannot run %s (%d): omcid not restarted", B_CONFIG_ONU, r);
	}
	return true;
}

static void stk_bump(void)
{
	if (++M.stk_gen == 0) M.stk_gen = 1;
}

static void stuck_check(void)
{
	struct mon_stuck_in in = { 0, 0, 0, 0, 0 };
	u32 drv;
	s32 dpid = 0;
	char what[128];
	bool o5 = M.ploam_ok && M.ploam.curr_state == 5;
	bool page = stk_doc(&in, &dpid);                        /* every state — O5 only gates the verdicts */ /*@ W757 */
	u32 t = now_s();
	/*@ W757: the instance = the omcid the document names, while that process runs. TASKS #632 step 3: a NEW omcid (a crash's
	 * respawn, a restart) writes its own document with its own pid at its start and counts from 0, so its episodes start
	 * over from its first count (the state reset below: the next look is a first look); a document whose omcid is gone names
	 * no instance (0), which no verdict follows */
	int pid = page && dpid > 0 && stk_omcid_is((int)dpid) ? (int)dpid : 0;
	if (pid != M.stk_pid) {
		M.stk_pid = pid;
		stk_bump();
		memset(&M.stk, 0, sizeof M.stk);
	}
	enum mon_stk k = mon_stuck_page(&M.stk, t, o5, page, M.stk_pid ? M.stk_gen : 0u, page ? &in : NULL);
	if (k == MON_STK_DEAF) {                                /*@ W757 verdict B: reads the OLT's requests, answers none */
		snprintf(what, sizeof what, "omcid read %u requests from the OLT and answered none in %u s", M.stk.rq_n,
			    t - M.stk.rs_since);
		if (!stuck_act("answers no OMCI", what))
			M.stk.fired_b = false;                /* not acted on: the verdict stands at the next step */
		return;
	}
	if (k != MON_STK_READ) return;
	if (!stk_driver(&drv)) {
		if (!M.stk_drv_logged) LOG(LOG_WARNING, "[monitomcid] cannot read the OMCI count in %s: the omcid stuck check is off "
					   "until it can", P_ONU_STATUS);
		M.stk_drv_logged = true;
		return;
	}
	M.stk_drv_logged = false;
	if (!mon_stuck_drv(&M.stk, t, drv)) return;
	snprintf(what, sizeof what, "%u messages from the OLT reached the driver in %u s, none reached omcid", M.stk.drv_n,
		    t - M.stk.pg_since);
	if (!stuck_act("takes no OMCI", what))
		M.stk.fired = false;                          /* not acted on: the verdict stands at the next read */
}

/*@ ---------------------------------------------------------------------------------------------- the module's own repair
 * W1462 AO (part A, CODES.md §9): WAKE the Connection assistant's `omci_assist auto` — which alone decides, by its diagnosis, whether
 * the module repairs the line itself (the OLT's deactivation loop on a Huawei OLT: the OMCC version it presents) — at the wakes
 * mon_aw_step gives (a deactivation loop starting; once per O5 that holds a minute). A background run (OMNG_MEM_BACKGROUND=1: it
 * does not run on a unit short of memory, mem_admit.uc (4)); one at a time; nothing when the firmware has no assistant. The PLOAM
 * state is read each second for it (one ioctl on the long-lived handle): an O5 session of 1-7 s is seen whole */
static void aw_done(struct job *j, int status)
{
	M.aw_busy = false;
	char *nl = strchr(j->out, '\n');
	if (nl) *nl = 0;
	LOG(LOG_INFO, "[monitor] the module's own repair check ended (%s %d): %.200s",
	    status >= 0 && WIFEXITED(status) ? "exit" : "status", status >= 0 && WIFEXITED(status) ? WEXITSTATUS(status) : status, j->out);
}
static void aw_tick(void)
{
	static const char *const env[] = { "PATH=" PROC_PATH, "OMNG_MEM_BACKGROUND=1", NULL };
	static const char *const argv[] = { OMNG_BIN_OMCI_ASSIST, "auto", NULL };
	int st = ploam_read() ? (int)M.ploam.curr_state : -1;
	int w = mon_aw_step(&M.aw, now_s(), st);
	if (w == MON_AW_NONE || M.aw_busy || access(OMNG_BIN_OMCI_ASSIST, X_OK) != 0)
		return;
	if (job_start_full(argv, env, 150, aw_done, false) == 0)
		M.aw_busy = true;
}

static void block15(void)
{
	if (M.omcid_logflag < 5) M.omcid_logflag++; else M.vlandebug_live = false;
	lct_block();
	kmsg_scan();
	if (M.kc_ok) fifo_check();
	cop_block();
}

/* ---------------------------------------------------------------------------------------------- status */
/*@ /var/run/omci-ng/monitor.json (STATUS_SCHEMA.md §monitor): the common envelope + a "monitor" section, WRITTEN only
 * when it changed (F2, W490): the `tick` phase counter is left out of the comparison (it advances every tick), and the
 * raw analog words (rx_power_raw, tx_bias_raw, tx_mod_raw — measured values that move on every read on a unit with
 * light) count as a change at most every STATUS_LIVE_S, as sfp_i2c publishes its live DDM numbers. Everything else is
 * written at once. A value the monitor could not read is null.
 * D1 (r626, W715 P1): the decision is taken every tick (stock cadence) on the document's INPUTS, not on its text: each
 * tick fills `struct st_in` with exactly the values the document prints (each one normalised to what is printed: a
 * flag as 0/1, a value behind an unread getter as 0, a string as its bytes up to the NUL) and compares it, BYTE for
 * byte, with the inputs of the document on disk. The text is rendered only when it will be written. Two inputs are
 * equal exactly when the two documents (tick aside) are — the sandbox build re-renders every tick and checks that
 * against the old body comparison (mon_sim_status_check; check.py: "D1"). Before r626 the whole document was rendered
 * every tick and two CRC-32 passes decided (~35 k instructions per second for a document that rarely changes). */
#define STATUS_CAP 2048u
#define STATUS_LIVE_S 5u
static char st_doc[STATUS_CAP + 64], st_last[STATUS_CAP];
static struct omng_pub st_pub = { .path = P_STATUS, .last = st_last, .cap = sizeof st_last };

struct st_core {                                       /* every printed value but the tick and the live words */
	u32 ploam_cur, ploam_prev;
	u32 los_total, los_in_window, los_window_s;
	u32 tx_attempts;
	u32 kc_o5, kc_lost, kc_fifo;
	s32 cop_err;
	s32 trynum, waitnum, lcttry;
	u32 env_writes, env_failures, spawns;
	u8 ploam_ok, rx_ok, rx_los, txs_ok, tx_en, ck_sig, ck_tx, ck_cop, kc_ok, cop_ok, env, lct_off;
	char restore[8], guard[16];
	char olt[sizeof M.olt_type], env_rt[sizeof M.env_reboottry], env_rc[sizeof M.env_rebootcause];
	char last_env_write[sizeof M.last_env_write], last_action[sizeof M.last_action];
};
struct st_live { u32 rx_power, tx_bias, tx_mod; };
struct st_in { struct st_core core; struct st_live live; };
_Static_assert(sizeof(struct st_core) % 4 == 0 && sizeof(struct st_live) % 4 == 0, "st_same compares words");

/* a == b for two input blocks, a word at a time (musl's memcmp goes byte by byte: ~4x the instructions here) */
typedef u32 __attribute__((may_alias)) st_word;          /* read through another type: no strict-aliasing reordering */
static bool st_same(const void *a, const void *b, u32 len)
{
	const st_word *x = a, *y = b;
	u32 d = 0;
	for (u32 i = 0; i < len / 4; i++) d |= x[i] ^ y[i];
	return d == 0;
}
static struct { bool valid; struct st_in in; u32 at; } st_cmp;   /* the inputs of the document on disk */

/* TEST hooks (monitor_sim, mon_sim.c): the shipped build has only these empty defaults. When the hook answers true,
 * every tick also renders and hands the body to mon_sim_status_check with the decision taken from the inputs. */
__attribute__((weak)) bool mon_sim_status_verify(void);
__attribute__((weak)) bool mon_sim_status_verify(void) { return false; }
__attribute__((weak)) void mon_sim_status_check(const char *body, u32 len, const u32 *span, u32 nspan, u32 now, bool force,
						bool decided, int result);
__attribute__((weak)) void mon_sim_status_check(const char *body, u32 len, const u32 *span, u32 nspan, u32 now, bool force,
						bool decided, int result)
{
	(void)body; (void)len; (void)span; (void)nspan; (void)now; (void)force; (void)decided; (void)result;
}

static const char *los_restore_name(void)
{
	static const char *const lst[] = { "idle", "armed", "confirm" };
	return M.cfg.los_restore ? lst[M.los.st] : "off";
}

static bool st_env_known(void) { return M.env_known || M.env_reboottry[0] || M.env_rebootcause[0]; }

static void st_inputs(struct st_in *in, u32 t)
{
	struct st_core *c = &in->core;
	memset(in, 0, sizeof *in);                       /* padding and string tails: the comparison is memcmp */
	c->ploam_ok = M.ploam_ok;
	if (M.ploam_ok) { c->ploam_cur = M.ploam.curr_state; c->ploam_prev = M.ploam.previous_state; }
	c->rx_ok = M.rx_ok;
	if (M.rx_ok) { c->rx_los = M.rx.loss_of_signal != 0; in->live.rx_power = M.rx.meas_power_1490_rssi; }
	c->txs_ok = M.txs_ok;
	if (M.txs_ok) {
		c->tx_en = M.txs.tx_enable != 0;
		in->live.tx_bias = M.txs.bias_current;
		in->live.tx_mod = M.txs.modulation_current;
	}
	c->ck_sig = M.cfg.sigstatus; c->ck_tx = M.cfg.txstatus; c->ck_cop = M.cfg.cop_reboot;
	c->los_total = M.los.total;
	c->los_in_window = mon_los_in_window(&M.los, t, M.cfg.los_window_s);
	c->los_window_s = M.cfg.los_window_s;
	strlcpy(c->restore, los_restore_name(), sizeof c->restore);
	c->tx_attempts = M.tx.attempts;
	strlcpy(c->guard, tx_guard(), sizeof c->guard);
	c->kc_ok = M.kc_ok;
	if (M.kc_ok) { c->kc_o5 = M.kc.fsm_o5; c->kc_lost = M.kc.ploam_lost; c->kc_fifo = M.kc.fifo_overflow; }
	c->cop_ok = M.cop_ok;
	if (M.cop_ok) c->cop_err = M.cop_err;
	strlcpy(c->olt, M.collectflag >= 2 ? M.olt_type : "", sizeof c->olt);
	c->trynum = M.reboottrynum; c->waitnum = M.rebootwaitnum;
	c->env = st_env_known();
	if (c->env) {
		strlcpy(c->env_rt, M.env_reboottry, sizeof c->env_rt);
		strlcpy(c->env_rc, M.env_rebootcause, sizeof c->env_rc);
	}
	c->lcttry = M.lcttrynum; c->lct_off = M.lct_port_off;
	c->env_writes = M.env_writes; c->env_failures = M.env_failures; c->spawns = M.spawns;
	strlcpy(c->last_env_write, M.last_env_write, sizeof c->last_env_write);
	strlcpy(c->last_action, M.last_action, sizeof c->last_action);
}

static void jstr_or_null(strbuf *sb, bool have, const char *s)
{
	if (have) omng_json_str(sb, s);
	else sb_puts(sb, "null");
}

/* The document body from M (no envelope tail). span[] receives, in body order, the byte ranges [a, b) of the tick, of
 * rx_power_raw and of tx_bias_raw..tx_mod_raw (for the test hook); returns how many pairs it filled. */
static u32 status_render(strbuf *sb, u32 t, u32 span[6])
{
	u32 n = 0;
	sb_init(sb, st_doc, sizeof st_doc);
	omng_env_open(sb, "monitor", MON_VERSION, getpid());
	sb_puts(sb, ",\"monitor\":{\"tick\":");
	span[n++] = sb->len; sb_printf(sb, "%u", M.tick); span[n++] = sb->len;
	sb_puts(sb, ",\"ploam\":{");
	if (M.ploam_ok) sb_printf(sb, "\"state\":%u,\"previous\":%u}", M.ploam.curr_state, M.ploam.previous_state);
	else sb_puts(sb, "\"state\":null,\"previous\":null}");
	sb_puts(sb, ",\"optic\":{\"los\":");
	if (M.rx_ok) {
		sb_printf(sb, "%s,\"rx_power_raw\":", M.rx.loss_of_signal ? "true" : "false");
		span[n++] = sb->len; sb_printf(sb, "%u", M.rx.meas_power_1490_rssi); span[n++] = sb->len;
	} else sb_puts(sb, "null,\"rx_power_raw\":null");
	if (M.txs_ok) {
		sb_printf(sb, ",\"tx_enable\":%s,\"tx_bias_raw\":", M.txs.tx_enable ? "true" : "false");
		span[n++] = sb->len;
		sb_printf(sb, "%u,\"tx_mod_raw\":%u", M.txs.bias_current, M.txs.modulation_current);
		span[n++] = sb->len;
		sb_putc(sb, '}');
	} else sb_puts(sb, ",\"tx_enable\":null,\"tx_bias_raw\":null,\"tx_mod_raw\":null}");
	sb_printf(sb, ",\"checks\":{\"sigstatus\":%s,\"txstatus\":%s,\"cop_reboot\":%s}",
		     M.cfg.sigstatus ? "true" : "false", M.cfg.txstatus ? "true" : "false", M.cfg.cop_reboot ? "true" : "false");
	sb_printf(sb, ",\"los\":{\"edges\":%u,\"edges_window\":%u,\"restore\":\"%s\",\"window_s\":%u,"
		     "\"restore_address\":\"%s\",\"restore_netmask\":\"%s\"}",
		     M.los.total, mon_los_in_window(&M.los, t, M.cfg.los_window_s), los_restore_name(), M.cfg.los_window_s,
		     RESTORE_LCT[0], RESTORE_LCT[1]);
	sb_printf(sb, ",\"tx_reenables\":%u,\"tx_guard\":\"%s\",\"kmsg\":", M.tx.attempts, tx_guard());
	if (M.kc_ok) sb_printf(sb, "{\"fsm_o5\":%u,\"ploam_lost\":%u,\"fifo_overflow\":%u}", M.kc.fsm_o5,
				  M.kc.ploam_lost, M.kc.fifo_overflow);
	else sb_puts(sb, "null");
	if (M.cop_ok) sb_printf(sb, ",\"cop_errorcode\":%d", M.cop_err);
	else sb_puts(sb, ",\"cop_errorcode\":null");
	sb_puts(sb, ",\"olt_vendor\":");
	omng_json_str(sb, M.collectflag >= 2 ? M.olt_type : "");
	sb_printf(sb, ",\"reboot\":{\"trynum\":%d,\"waitnum\":%d,\"env_reboottry\":", M.reboottrynum, M.rebootwaitnum);
	bool env = st_env_known();
	jstr_or_null(sb, env, M.env_reboottry);
	sb_puts(sb, ",\"env_rebootcause\":");
	jstr_or_null(sb, env, M.env_rebootcause);
	sb_printf(sb, "},\"lct_restarts\":%d,\"lct_port_off\":%s,\"env_writes\":%u,\"env_failures\":%u,\"last_env_write\":",
		     M.lcttrynum, M.lct_port_off ? "true" : "false", M.env_writes, M.env_failures);
	omng_json_str(sb, M.last_env_write);
	sb_printf(sb, ",\"spawns\":%u,\"last_action\":", M.spawns);
	omng_json_str(sb, M.last_action);
	sb_putc(sb, '}');
	return n / 2;
}

static void status_write(bool force)
{
	struct st_in in;
	strbuf sb;
	u32 span[6];
	u32 nspan = 0;
	u32 t = now_s();
	st_inputs(&in, t);
	/* F2: core changed -> at once; only the live words changed -> at most every STATUS_LIVE_S */
	bool write = force || !st_cmp.valid || !st_same(&in.core, &st_cmp.in.core, sizeof in.core) ||
		     (!st_same(&in.live, &st_cmp.in.live, sizeof in.live) && t - st_cmp.at >= STATUS_LIVE_S);
	bool verify = mon_sim_status_verify();
	if (!write && !verify) return;
	nspan = status_render(&sb, t, span);
	if (!write) { mon_sim_status_check(sb.buf, sb.len, span, nspan, t, force, false, 0); return; }
	int r = omng_publish(&st_pub, &sb, true);           /* an overflowed body: counted, nothing written, retried next tick */
	if (r == 1) {
		st_cmp.valid = true; st_cmp.in = in; st_cmp.at = t;
	} else if (sb_ok(&sb)) {
		st_cmp.valid = false;                             /* the write failed: retry at the next tick */
	}
	if (verify) mon_sim_status_check(sb.buf, sb.len, span, nspan, t, force, true, r);
}

/* The value after `"key":` in a document we wrote ourselves: an unsigned number, or a JSON string (only our own
 * escapes: \" \\ \u00XX). false if absent or malformed. */
static bool json_get(const char *doc, const char *key, char *out, u32 cap)
{
	char pat[40];
	const char *p;
	u32 n = 0;
	snprintf(pat, sizeof pat, "\"%s\":", key);
	p = strstr(doc, pat);
	if (!p || !cap) return false;
	p += strlen(pat);
	if (*p != '"') {
		while (*p >= '0' && *p <= '9' && n + 1 < cap) out[n++] = *p++;
		out[n] = 0;
		return n > 0;
	}
	for (p++; *p && *p != '"' && n + 1 < cap; p++) {
		if (*p == '\\') {
			p++;
			if (*p == 'u' && p[1] == '0' && p[2] == '0' && p[3] && p[4]) {
				int hi = p[3] <= '9' ? p[3] - '0' : p[3] - 'a' + 10, lo = p[4] <= '9' ? p[4] - '0' : p[4] - 'a' + 10;
				out[n++] = (char)(hi << 4 | lo);
				p += 4;
				continue;
			}
			if (!*p) break;
		}
		out[n++] = *p;
	}
	out[n] = 0;
	return *p == '"';
}

/*@ env_writes counts THIS BOOT (W467 §9): /var/run and /tmp are tmpfs, so a status file left by a previous instance
 * (procd respawn) belongs to this boot and its counter is carried over from monitor.json. (W908, D2 #658: the pre-#452
 * /tmp/gpon_monitor.status, which only an in-place package upgrade from an image that old could leave, is not read.) */
static void status_resume(void)
{
	char b[STATUS_CAP + 64], v[64];
	u32 n;
	if (file_get(P_STATUS, b, sizeof b)) {
		if (json_get(b, "env_writes", v, sizeof v) && parse_u32_full(v, 10, &n) == 0) M.env_writes = n;
		if (json_get(b, "env_failures", v, sizeof v) && parse_u32_full(v, 10, &n) == 0) M.env_failures = n;
		if (json_get(b, "last_env_write", v, sizeof v)) strlcpy(M.last_env_write, v, sizeof M.last_env_write);
		M.lct_port_off = strstr(b, "\"lct_port_off\":true") != NULL;   /* F4: the previous instance's window */
	}
}

/* ---------------------------------------------------------------------------------------------- the tick */
static void finish_tick(void)
{
	txs_read();                                           /* a getter: feeds the status file even when txstatus is off */
	if (M.cfg.txstatus) tx_block();
	if (M.tick % 5 == 0) o5_block();
	if (M.tick % 15 == 0) block15();
	stuck_check();
	aw_tick();
	M.tick = (M.tick + 1) % 60;
	status_write(false);
}

static void on_second(void)
{
	cfg_maybe_reload(false, false);
	M.los_now = rx_read() ? (M.rx.loss_of_signal ? 1 : 0) : -1;
	if (M.cfg.sigstatus) los_handle();
	else los_off();                                       /* F1: switched off = cancelled, never paused */
	M.los_prev = M.los_now;
	if (!M.mid) {
		if (M.optic_logflag < 5) M.optic_logflag++; else M.vlandebug_live = false;
		if (M.cfg.sigstatus && M.los_now == 0) { M.mid = true; return; }  /* stock: sleep(1) + re-read */
	}
	M.mid = false;
	finish_tick();
}

static void tfd_cb(void *ctx, int fd, short rev)
{
	u64 exp;
	(void)ctx; (void)rev;
	if (read(fd, &exp, sizeof exp) != (long)sizeof exp) return;
	on_second();                                          /* after a stall: one step, never a burst */
}

static void timer_cb(void *ctx, int id) { (void)ctx; (void)id; on_second(); }

static void sig_cb(void *ctx, int sig)
{
	(void)ctx;
	if (sig == SIGHUP) { LOG(LOG_NOTICE, "[unified_monitor] SIGHUP: reloading gpon config"); cfg_maybe_reload(true, true); return; }
	LOG(LOG_NOTICE, "[unified_monitor] stopping (signal %d)", sig);
	/*@ F4: the host lane FIRST (one ioctl), as reboot_now does: jobs_kill_all waits for an env write in flight (up to its 30-s
	 * deadline), longer than procd's 5-s term_timeout, and a SIGKILL inside that wait left LAN port 0 disabled until the next
	 * monitor started (W1033 R4 #2) */
	lct_port_enable("stopping");
	jobs_kill_all();
	set_action("stopped");
	status_write(true);
	_exit(0);
}

/*@ W855: the command line. The daemon takes no option (procd starts it bare, /etc/init.d/monitor); until W855 every argument
 * was ignored, so `monitor --help` started a second watchdog beside procd's. */
static const char mon_usage[] =
	"usage: monitor\n"
	"The GPON watchdog: started by /etc/init.d/monitor, it takes no options. Once a second it reads the\n"
	"PLOAM state, loss of signal and the laser's transmit status, writes " P_STATUS "\n"
	"and acts as the monitor options in /etc/config/gpon say. Only one runs at a time: a second start is\n"
	"refused. To restart it: /etc/init.d/monitor restart\n"
	"  -h, --help   show this text\n"
	"  --env-write NAME VALUE ...   (internal) the monitor's own U-Boot environment write, which it runs as a child:\n"
	"               only the variables the monitor writes; an empty VALUE deletes. Exit 0 = written or nothing to\n"
	"               write, 1 = refused or failed\n";
#define P_LOCK OMNG_SINGLE_DIR "/monitor.lock"

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc > 1) {
		if (!strcmp(argv[1], "--env-write")) return env_write_child(argc - 2, argv + 2);
		if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) {
			dprintf(1, "%s", mon_usage);
			return 0;
		}
		dprintf(2, "monitor: unknown argument '%s' (it takes none)\n%s", argv[1], mon_usage);
		return 2;
	}
	const char *lock_why;
	int lock_fd = omng_single_take("monitor", P_LOCK, &lock_why);
	if (lock_fd == -1) {
		slog_open("unified_monitor", SLOG_PID, LOG_DAEMON);
		LOG(LOG_WARNING, "[unified_monitor] another monitor is already running; this second start exits");
		return 1;
	}
	memset(&M, 0, sizeof M);
	M.tick_ms = 1000;
	mon_sim_hook(&M.tick_ms);
	M.t0 = mono_ms();
	st_pub.t0_ms = M.t0;
	st_pub.uptime_div_ms = M.tick_ms;                     /* 1000 in the shipped build */
	M.onu_fd = M.optic_fd = M.tfd = M.lct_timer = M.kfd = M.kfd_old = -1;
	M.los_prev = M.los_now = -1;
	M.aw.prev = -1;
	mon_los_init(&M.los);
	mon_tx_init(&M.tx);
	slog_open("unified_monitor", SLOG_PID, LOG_DAEMON);
	signal(SIGPIPE, SIG_IGN);
	static const int sigs[] = { SIGHUP, SIGTERM, SIGINT };
	selfpipe_install(sigs, ARRAY_LEN(sigs));
	evloop_init(&M.loop);
	evloop_on_signal(&M.loop, sig_cb, NULL);

	cfg_maybe_reload(true, false);
	status_resume();
	lct_port_enable("left disabled by the previous monitor");   /* F4: a SIGKILLed or crashed instance's window */
	char b[128];
	file_get(P_REBOOTTRYNUM, b, sizeof b);
	mon_trim(b);
	M.reboottrynum = b[0] ? mon_atoi(b) : 0;
	{
		const char *names[] = { MON_ENV[EV_REBOOTTRY].name, MON_ENV[EV_REBOOTCAUSE].name };
		char vals[2][128];
		bool pres[2];
		if (env_read(names, vals, pres, 2) == 0) {
			strlcpy(M.env_reboottry, vals[0], sizeof M.env_reboottry);
			strlcpy(M.env_rebootcause, vals[1], sizeof M.env_rebootcause);
			M.env_known = true;
		}
	}
	if (lock_fd == -2)
		LOG(LOG_WARNING, "[unified_monitor] cannot take %s (%s): a second monitor would not be refused", P_LOCK, lock_why);
	LOG(LOG_INFO, "[unified_monitor] Daemon started successfully (O5 monitoring, Optic tracking).");
	LOG(LOG_INFO, "[unified_monitor] %s: sigstatus=%s txstatus=%s los_restore=%s(%us) tryreboot=%s lct=%s cop_reboot=%s",
	    MON_VERSION, M.cfg.sigstatus ? "on" : "off", M.cfg.txstatus ? "on" : "off", M.cfg.los_restore ? "on" : "off",
	    M.cfg.los_window_s, M.cfg.tryreboot ? "on" : "off", M.cfg.lct_restart_try ? "on" : "off",
	    M.cfg.cop_reboot ? "on" : "off");
	static const char *const fifo_act[] = { "restart", "reboot", "log" };
	LOG(LOG_INFO, "[unified_monitor] fifo_overflow_action=%s%s", fifo_act[M.cfg.fifo_action],
	    M.cfg.fifo_action_bad ? " (the configured value is unknown)" : "");

	M.tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
	if (M.tfd >= 0 && mono_timerfd_arm_ms(M.tfd, M.tick_ms, M.tick_ms) == 0) {
		evloop_add_fd(&M.loop, M.tfd, POLLIN, tfd_cb, NULL);
	} else {                                              /* timerfd is optional in a kernel config */
		if (M.tfd >= 0) close(M.tfd);
		M.tfd = -1;
		evloop_timer(&M.loop, M.tick_ms, M.tick_ms, timer_cb, NULL);
	}
	on_second();                                          /* tick 0 runs at once, as stock's loop does */
	int r = evloop_run(&M.loop);
	LOG(LOG_ERR, "[unified_monitor] event loop failed (%d)", r);
	lct_port_enable("exiting");
	status_write(true);
	return 1;
}
