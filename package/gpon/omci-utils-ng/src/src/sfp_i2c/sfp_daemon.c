/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sfp_daemon.c — the SFF-8472 monitoring daemon, stock's `sfp_i2c -a` (stock fn_4029e4 and callees; SPEC §4). Since TASKS #657
 * C6 (W933) a MODULE of omci_ngd (src/omci_ngd/ngd_mod.h): its own thread and poll loop, its signals as bytes on the host's
 * control pipe (sfp_daemon's `ctl`; omci_ngd's methods sfp_reload / sfp_debug / sfp_peek send SIGHUP / SIGUSR1 / SIGUSR2,
 * its stop SIGTERM), its stdout / stderr lines its log lines under the tag sfp_i2c (slog_thread); the sandbox build runs
 * `sfp_i2c -a` on the same host.
 *
 * Same start-up sequence, driver calls, EEPROM bytes, DDM formulas (bit-exact: C float in stock's operation order, the
 * float code of sfp_flt.h — TASKS #617), alarm/warning flags, host-command semantics and console lines as stock
 * (the start line's "%f" is musl's — sfp_flt.h, SFP-MUSL-FLOAT). Structural differences (IMPL §5):
 *   · ONE thread and one poll() loop: the three stock worker threads (ToD, serial, dying gasp) run inline — each is
 *     a handful of ioctls; the DDM pass runs on a 1 s deadline instead of after every select() wake-up;
 *   · the onu fd is not polled (stock put it in the read set without ever consuming it: a readable onu fd would
 *     have spun the loop);
 *   · signals arrive as bytes on the module host's control pipe (W933; the runtime's self-pipe until then; same set: USR1
 *     toggle, USR2 peek, INT/QUIT/TERM stop; TRAP/PIPE ignored by the host); HUP, which stock ignores, re-reads
 *     allow_host_boot_env (TASKS #465: an sfp_eeprom commit — omci_ngd's sfp_reload since W933, /etc/init.d/gpon reload and
 *     sfp_eeprom.sh's before —
 *     sends it on an sfp_eeprom commit, so the D6 switch applies without a restart; the daemon still survives a hangup),
 *     applies sfp_eeprom.default.a0_source first (W1244: sfp_i2c.c sfp_a0_source_live — the A0h address moved on this
 *     boot's record), then the sfp_eeprom a0_* A0h vendor fields (IO4, W680: a0v_live — EEPROM at once, stored through D7) and
 *     re-reads the status identity;
 *   · D7: host-write image saves are coalesced — at most one env write per 30 s, after a 1 s settle, skipped when
 *     the image equals the stored one outside the bytes the unit itself rewrites (sfp_a2_volatile), flushed on stop
 *     (omci_ngd's SIGTERM; every orderly reboot waits for it — omci_ngd.init's K05 stop is synchronous, W1038) and before
 *     a self-reboot (A2[229]); a host write that touches only those bytes does not make the image dirty (W488 F7);
 *     the dying-gasp command's nDyingGaspEnable write goes through the same deadline (W488 F8); a save the env could
 *     not be READ for stays pending and is retried (W488 F1); W922 (TASKS #657 D2 step 3, `#CLONE-DELTA(one identity
 *     store)`): a stored A2 image whose identity fields a host write changed is handed to config_onu as a settings change
 *     (`config_onu host_identity <fields>`, flush_saves → sio_handover; the A2 identity bytes are a view of /etc/config/gpon);
 *   · D6: a host command that would write `asc0`/`preboot` (A2[230] ToD, A2[245]@0x70 serial) leaves the env alone
 *     unless /etc/config/sfp_eeprom `option allow_host_boot_env '1'`; the driver side still runs; one log line;
 *   · D8: a host-write save from an unloaded EEPROM is refused (sfp_region_loaded: a loaded unit whose stored
 *     thresholds are zero is NOT "unloaded" — W488 F3); the warning is rate-limited;
 *   · the status file (§9) /var/run/omci-ng/sfp_i2c.json (STATUS_SCHEMA.md: the common omci-ng/1 envelope + an
 *     "sfp_i2c" section), rewritten atomically only when its bytes change; the live DDM numbers at most every 5 s;
 *     `thresholds_restored` (D31) reports the boot-time factory-threshold restore of this boot's `-d yes`; `thresholds`
 *     (TASKS #545, W646) the A2[0..39] alarm/warning table the host reads, decoded; `host_reads` and `vpe1` (TASKS #546,
 *     W652) what the host READ (the oracle ioctl rd_get, drained once per DDM pass — stock never issues it) and the EEPROM
 *     engine's counters (/proc/driver/sfp_i2c/stats, sampled at the status cadence) — sfp_rd.h; `identity.vendor_oui` and
 *     `identity_original` (IO4, W680: the A0 vendor fields before the first a0_* change, /etc/omci-ng/sfp_a0_original);
 *     `br_nominal` (TASKS #623, SFP-BR-LANE: A0h byte 12 as the host reads it, the stored byte, where it comes from — the
 *     per-boot record of `-d yes` / br_live). SIGHUP also re-derives A0h byte 12 into the EEPROM (br_live), never the env;
 *     D7's A0 saves store the stored byte 12 (sfp_br_unapply);
 *   · SFP-WP (TASKS #624): sfp_eeprom.default.write_protect, at start and on SIGHUP (wp_sync): '1' puts the Lantiq SDK's
 *     write-protect set into the driver's wp[] when it is not there, '0' lifts it when it is (a set made by hand with
 *     `sfp_i2c -p` is left alone); our EEPROM engine refuses the host's writes to protected bits, so a refused write never
 *     reaches the EEPROM and D7 can never store it. Status `write_protect` (what the driver holds, read back with the
 *     oracle's wp_mask_get, and the engine's refusal counter). Never a flash write.
 *   · TASKS #893 b (sfp_chipw.c): on a board whose OWN chip answers the router at A0h (the engine's A0h bank off) the a0_* fields
 *     go into that chip at the SIGHUP — only while sfp_eeprom.default.chip_write is '1' — and the emulated A0h is left alone; a
 *     chip write that did not finish (its journal) is completed at start; status `chip_write`. */
#include "sfp_i2c.h"
#include "sfp_dev.h"
#include "sfp_env.h"
#include "omng_env.h"
#include "sfp_flt.h"
#include "sfp_io.h"
#include "gpon/prx300.h"
#include "gpon/saturn.h"
#include "sfp_rd.h"
#include "sfp_chip.h"     /* the board's own chip: its write and the status object */ /*@ TASKS #893 b */
#include "io/io.h"
#include "ucf/ucf.h"
#include "omng_status.h"
#include "gpon_keys.h"   /* gk_flag, THE flag truth rule */ /*@ W1280 */
#include "omng_gpio.h"
#include <stdio.h>     /* snprintf "%f" (sfp_flt.h) */
#include "str/str.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "ucf/ucf.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <syslog.h>
#include <sys/stat.h>

#define SFP_STATUS_VERSION "omci-utils-ng sfp_i2c 1.7"   /*@ 1.7: chip_write (TASKS #893 b); 1.6: write_protect (TASKS #624); 1.5: br_nominal (TASKS #623); 1.2: `thresholds` (TASKS #545, W646); 1.3: `host_reads`, `vpe1` (#546, W652); 1.4: identity.vendor_oui, identity_original (IO4, W680) */


/*@ optic / onu ioctls (7.5.1 literal words; SPEC §2.5) */
#define FIO_OPTIC_EVENT_SET 0x8004dc01u
#define FIO_OPTIC_EVENT_FIFO 0x4010dc00u
#define FIO_BOSA_TX_DISABLE 0x2000cf07u
#define FIO_BOSA_TX_ENABLE 0x2000cf06u
#define FIO_MM_LASER_TEMPERATURE_GET 0x4002cb03u
#define FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET 0x4004cb0au
#define FIO_BOSA_TX_STATUS_GET 0x4018cf0du
#define FIO_BERT_STATUS_GET 0x400ccd05u
#define FIO_BOSA_RX_STATUS_GET 0x4020cf0cu
#define FIO_BOSA_TX_FAULT_PIN_INPUT 0x2000cf14u
#define FIO_BOSA_TX_FAULT_PIN_OUTPUT 0x2000cf13u
#define FIO_PLOAM_STATE_GET 0x400c0604u
#define GPE_TOD_INIT 0x800c0425u
#define GPE_TOD_PIN_CFG_GET 0x4014046cu
#define GPE_TOD_PIN_CFG_SET 0x8014046bu
#define ONU_ASC0_PIN_CFG_SET 0x8004010fu
#define GTC_DYING_GASP_CFG_GET 0x40140308u
#define GTC_DYING_GASP_CFG_SET 0x80140307u
#define LAN_PORT_DISABLE 0x80040706u
#define LAN_PORT_ENABLE 0x80040705u

#define PREBOOT_100 "gpio set 3;gpio intput 100;gpio input 105;gpio input 106;gpio input 107;gpio input 108"
#define PREBOOT_2 "gpio set 3;gpio input 2;gpio input 105;gpio input 106;gpio input 107;gpio input 108"
#define SAVE_SETTLE_MS 1000u
#define SAVE_MIN_GAP_MS 30000u
#define SFP_STOP_LOCK_MS 3000u         /* the env lock at the stop: one other writer's erase + program (1-3 s, sfp_env.h) */
#define D8_LOG_GAP_MS 3600000u         /*@ one D8 warning per instance per hour (+ the suppressed count) */
#define DDM_FAIL_NULL 5u               /* F15: consecutive failed DDM passes after which the status DDM is null */
#define STATUS_PATH OMNG_STATUS_DIR "/sfp_i2c.json"

struct hcmd { u8 byte, val; char action[20]; u32 at; };
static struct {
	int optic, onu;
	float slope, offset;
	u16 thr[4][5];
	u16 txp_prev;                  /* 0x417470, initial 1 */
	u32 ploam;
	u8 addr[2];
	bool quiet;                    /* 0x417474: 1 = no per-pass print; SIGUSR1 toggles */
	bool print_once;               /* 0x4177a8 (SIGUSR2) */
	int verbose;                   /* 0x4177a0: passes with the host-write dump (SIGUSR2 sets 10) */
	bool tod_inited;               /* 0x4176b0 */
	bool run;
	bool allow_boot_env;           /*@ D6 */
	/* dirty[0] A0 image, [1] A2 image, [2] nDyingGaspEnable (value dg_pending) */ /*@ D7 */
	bool dirty[3];
	bool wr_bad[2];                /* the last host-write flag read of the minor failed (SFP-01: out of the poll set) */
	u8 dg_pending;
	u64 due, last_flush;
	/* status */
	u16 ddm[5];
	u16 alarms, warnings;
	bool ddm_valid;
	u32 ddm_fail;                  /* consecutive failed DDM passes */ /*@ F15 */
	u8 b110;                       /* F2: shadow of A2[110], kept by every write the daemon makes to it */
	bool b110_valid;
	bool processing_ok;            /* F16: the doorbell's result, not a constant */
	bool tail_dirty;               /* an event changed the status TAIL: publish at the next DDM pass (<= 1/s) */
	u32 host_writes, last_hw_at;
	char last_hw[16];
	struct hcmd cmds[8];
	u32 ncmd;
	u8 a0id[128], a2id[256];
	bool id_valid;
	u8 a0orig[96];                 /* IO4: the record of the A0 vendor fields before the first a0_* change */
	bool a0orig_valid;
	bool thr_rest, thr_rest_stored;  /* a `-d yes` of this boot restored the factory thresholds (read at start) */ /*@ D31 */
	struct sfp_br br;              /* SFP-BR-LANE: this boot's run record (read at start, rewritten on SIGHUP) */ /*@ #623 */
	bool br_valid;
	u32 thr_rest_at;
	int pid;
	struct sfp_rd_minor rd[2];     /* the read-presence drains, A0 / A2 */ /*@ W652 */
	struct sfp_vpe1_track vpe1;    /* /proc/driver/sfp_i2c/stats, the engine's counters */ /*@ W652 */
	struct sfp_engine engine;      /* where the engine runs (the same view's `engine:` line) */ /*@ #535 */
	bool have_engine;
	bool wp_on;                    /* SFP-WP: sfp_eeprom.default.write_protect is '1' (read at start and on SIGHUP) */ /*@ #624 */
	u8 wp[2][256];                 /* SFP-WP: the driver's wp[] per minor, read back after every change (nr 10) */
	bool wp_valid[2];
	bool wp_cnt_have;              /* SFP-WP: the engine's wp_refused as last published (a change rebuilds the tail) */
	u32 wp_cnt;
	u64 snap_at;                   /* when env sfp_snapshot is next compared with what the module serves (sfp_i2c.c
	                                * sfp_snapshot_sync; 0 = nothing waits): SFP_SNAP_SETTLE_MS after the LAST event that can change
	                                * it — the start, a reload, a published identity field that moved — so a run of them is one look */ /*@ W1455 part EE2b */
	struct sfp_chip_view chip;     /* the status `chip_write`: refreshed at start, on SIGHUP and after a write; its driver lines at every
	                               * stats sample (vpe1_sample: the same read) */ /*@ TASKS #893 b */
	u64 now;                       /* monotonic ms, read ONCE per loop iteration */
	u64 t0;
} D;

static void msleep(u32 ms) { mono_sleep_ms(ms); }
static u32 uptime_s(void) { return (u32)(mono_ms() / 1000); }

/* ------------------------------------------------------------------------------------ DDM (fn_4026b8) */
static int ddm_measure(u16 out[5])
{
	u8 b[32];
	int r = dev_fio(D.optic, FIO_MM_LASER_TEMPERATURE_GET, b, 2);
	if (r) return r;
	out[0] = sfp_ddm_temp((u16)(b[0] << 8 | b[1]), D.slope, D.offset);      /* the formulas: sfp_flt.h */ /*@ TASKS #617 */
	r = dev_fio(D.optic, FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET, b, 4);
	if (r == -4802) out[1] = 0x80e8;
	else if (r) return r;
	else out[1] = sfp_ddm_vcc((u16)(b[2] << 8 | b[3]));
	u8 tx[24];
	r = dev_fio(D.optic, FIO_BOSA_TX_STATUS_GET, tx, 24);
	if (r) return r;
	u32 tx_enable = (u32)tx[0] << 24 | (u32)tx[1] << 16 | (u32)tx[2] << 8 | tx[3];
	u32 bias = (u32)(tx[4] << 8 | tx[5]), mod = (u32)(tx[6] << 8 | tx[7]);
	u32 thr = (u32)(tx[12] << 8 | tx[13]), slope = (u32)(tx[14] << 8 | tx[15]);
	out[2] = sfp_ddm_bias(bias);
	u8 bert[12];
	r = dev_fio(D.optic, FIO_BERT_STATUS_GET, bert, 12);
	if (r) return r;
	u32 bert_enable = (u32)bert[0] << 24 | (u32)bert[1] << 16 | (u32)bert[2] << 8 | bert[3];
	if (tx_enable == 1) {
		if (bert_enable == 1 || D.ploam - 3 < 3) D.txp_prev = sfp_ddm_txp(slope, bias, mod, thr);
	} else if (tx_enable == 0) D.txp_prev = 1;
	out[3] = D.txp_prev;
	r = dev_fio(D.optic, FIO_BOSA_RX_STATUS_GET, b, 32);
	if (r) return r;
	{
		u32 rssi = (u32)b[4] << 24 | (u32)b[5] << 16 | (u32)b[6] << 8 | b[7];
		u16 v = sfp_ddm_rx(rssi);
		out[4] = v ? v : 1;
	}
	return 0;
}

/* fn_4028e8 */
static void ddm_pass(void)
{
	u16 v[5] = { 0, 0, 0, 0, 0 };
	if (ddm_measure(v)) {                       /* stock: A2[96..117] freeze; the status stops calling it current */
		if (++D.ddm_fail >= DDM_FAIL_NULL) D.ddm_valid = false;
		return;
	}
	D.ddm_fail = 0;
	u8 be[10];
	for (int i = 0; i < 5; i++) { be[2 * i] = (u8)(v[i] >> 8); be[2 * i + 1] = (u8)v[i]; }
	dev_set(1, be, 10, 96);
	if (dev_masked8(1, 110, 0, 1) == 0) D.b110 &= (u8)~1u;
	u16 al = sfp_ddm_flags(D.thr, 0, v);
	dev_set16(1, 112, al);
	u16 wa = sfp_ddm_flags(D.thr, 1, v);
	dev_set16(1, 116, wa);
	memcpy(D.ddm, v, sizeof v);
	D.alarms = al;
	D.warnings = wa;
	D.ddm_valid = true;
	if (!D.print_once && D.quiet) return;
	sfp_print_values("Realtime Values", false, v);
	if (al) OUT("Alarms:  \t0x%04X\n", al);
	if (wa) OUT("Warnings:\t0x%04X\n", wa);
	D.print_once = false;
}

/* fn_402330: one optic event per readiness */
static void optic_event(void)
{
	u8 e[16];
	if (dev_fio(D.optic, FIO_OPTIC_EVENT_FIFO, e, 16) < 0) return;
	u32 type = (u32)e[0] << 24 | (u32)e[1] << 16 | (u32)e[2] << 8 | e[3];
	u32 w2 = (u32)e[8] << 24 | (u32)e[9] << 16 | (u32)e[10] << 8 | e[11];
	u32 w3 = (u32)e[12] << 24 | (u32)e[13] << 16 | (u32)e[14] << 8 | e[15];
	int r;
	u8 bit = 0, on = 0;
	if (type == 7) {
		bit = 0x80; on = w2 ? 0x80 : 0;
		r = dev_masked8(1, 110, on, bit);
		if (r) OUT("EEPROM(1) location 110/0x8 set failed, ret=%d\n", r);
	} else if (type == 8) {
		bit = 4; on = w2 ? 4 : 0;
		r = dev_masked8(1, 110, on, bit);
		if (r) OUT("EEPROM(1) location 110/0x4 set failed, ret=%d\n", r);
	} else if (type == 4 && w2 == 12) {
		bit = 2; on = w3 ? 2 : 0;
		r = dev_masked8(1, 110, on, bit);
		if (r) OUT("EEPROM(1) location 110/0x2 set failed, ret=%d\n", r);
	} else return;
	if (!r) D.b110 = (u8)((D.b110 & ~bit) | on);     /* F2: the status follows RX_LOS / TX_FAULT / TX_DISABLE */
}

/* ------------------------------------------------------------------------------------ env helpers */
/*@ fn_4020f4: nDyingGaspEnable as a byte (0xff when absent); *st (may be NULL) = env_get's result: 0 found,
 * ENV_ABSENT, ENV_UNREADABLE (W488 F1: the callers then leave the byte alone instead of writing "absent") */
static u8 env_dg(int *st)
{
	char v[ENV_V];
	env_invalidate();
	int g = env_get("nDyingGaspEnable", v, sizeof v);
	if (st) *st = g;
	return g == 0 ? (u8)sfp_strtoul(v, 0, 0) : 0xff;
}
/* 1 = the env holds exactly `want`, 0 = it does not (or the key is absent), -1 = the env is unreadable */
static int env_is(const char *name, const char *want)
{
	char v[ENV_V];
	int g = env_get(name, v, sizeof v);
	return g == ENV_UNREADABLE ? -1 : (g == 0 && str_eq(v, want));
}
static void note_cmd(u8 byte, u8 val, const char *action)
{
	struct hcmd *c = &D.cmds[D.ncmd++ % 8];
	c->byte = byte; c->val = val; c->at = uptime_s();
	strlcpy(c->action, action, sizeof c->action);
	slog(LOG_NOTICE, "host command A2[%u] = 0x%02x: %s", byte, val, action);
}
/* the boot-environment writes of the ToD / serial host commands */ /*@ D6 */
static int boot_env(const char *const *n, const char *const *v, u32 k, u8 byte)
{
	if (!D.allow_boot_env) {
		/* F13: count (and log) only the keys that would really change; an unreadable env counts them all */
		u32 would = 0;
		env_invalidate();
		for (u32 i = 0; i < k; i++) {
			if (env_is(n[i], v[i]) == 1) continue;
			env_count_refused(n[i]);
			would++;
		}
		env_invalidate();                       /*@ r626 D4: unmapped again until the next read */
		if (would)
			slog(LOG_WARNING, "host command A2[%u]: U-Boot env not changed (%u of %s … would have been "
				  "written; enable with sfp_eeprom.default.allow_host_boot_env=1)", byte, would, n[0]);
		return 0;
	}
	return env_set(n, v, k, "host command", 0);
}

/* ------------------------------------------------------------------------------------ host commands */
static void save_mark(int minor)
{
	u64 now = mono_ms();
	if (!D.dirty[0] && !D.dirty[1] && !D.dirty[2]) {
		u64 a = now + SAVE_SETTLE_MS, b = D.last_flush ? D.last_flush + SAVE_MIN_GAP_MS : 0;
		D.due = a > b ? a : b;
	}
	D.dirty[minor] = true;
}

static void a2_reset(void)                      /* fn_404a9c */
{
	u8 sn[8];
	memset(sn, 0, sizeof sn);
	dev_get(1, sn, 8, 233);
	dev_set(1, sfp_default_a2 + 128, 128, 128);
	dev_set(1, sn, 8, 233);
	msleep(1);
	save_mark(1);                               /* stock saved here and now */ /*@ D7 */
}

static void flush_saves(const char *why);

static void cmd_227(u8 val)                     /* fn_40263c */
{
	if (val == 1) { note_cmd(227, val, "a2-reset"); a2_reset(); return; }
	if (val == 2) {
		note_cmd(227, val, "lan-bounce");
		for (int n = 3; n; n--) {
			u8 b = 0xff;
			dev_set8(1, 227, 0);
			msleep(1);
			dev_get8(1, 227, &b);
			if (!b) break;
		}
		u32 zero = 0;
		if (dev_fio(D.onu, LAN_PORT_DISABLE, &zero, 4) == 0) dev_fio(D.onu, LAN_PORT_ENABLE, &zero, 4);
		return;
	}
	dev_set8(1, 227, 0);
}

static void cmd_229(u8 val)                     /* fn_40261c: A2[229] = 1 reboots the stick */
{
	if (val != 1) return;
	note_cmd(229, val, "reboot");
	flush_saves("before reboot");               /*@ D7 */
	msleep(10);
	/* stock: kill(1, SIGTERM) alone; ours: the shared reboot (omng_reboot.h) — clean `reboot`, procd's watchdog
	 * feeding stopped first, sysrq-b 20 s later — because a plain request has left this board up */ /*@ TASKS #543 */
	int r = sio_reboot("the host wrote the reboot command to the EEPROM (A2h byte 229)");
	if (r < 0) slog(LOG_ERR, "host command A2[229]: the reboot could not be started (%d)", r);
}

static int cmd_230(u8 val)                      /* fn_402130: ToD / 1PPS */
{
	u32 cfg[5];
	u8 raw[20];
	note_cmd(230, val, (val & 1) ? "tod-on" : "tod-off");
	if (dev_fio(D.onu, GPE_TOD_PIN_CFG_GET, raw, 20)) return -1;
	for (int i = 0; i < 5; i++) cfg[i] = (u32)raw[4 * i] << 24 | (u32)raw[4 * i + 1] << 16 | (u32)raw[4 * i + 2] << 8 | raw[4 * i + 3];
	int r;
	static const char *const n4[5] = { "preboot", "tx_fault_pin", "isTod_init", "asc0", "is1PPS_mode" };
	const char *v5[5];
	if (val & 1) {
		r = dev_fio(D.optic, FIO_BOSA_TX_FAULT_PIN_INPUT, 0, 0);
		if (r) { OUT("%s ioctl failed, ret=%d\n", "FIO_BOSA_TX_FAULT_PIN_INPUT", r); return r; }
		cfg[1] = 3;
		/*@ stock: system("echo 2 > /sys/class/gpio/export") + system("echo in > …/gpio2/direction") — SoC pin 2 by its number on
		 * the fixed GPIO bases. #CLONE-DELTA(gpio base) (TASKS #550, DEVIATIONS §G): the banks register at dynamic bases
		 * (kernel patch 916), so both take the gpiolib number omng_gpio.h gives; none (no bank holds pin 2) = the direction
		 * write fails, as stock's failed echo did. On fixed bases: "2", as before. */
		long g2 = omng_gpio_num(2);
		char num[16], dir[64];
		snprintf(num, sizeof num, "%ld\n", g2);
		snprintf(dir, sizeof dir, "/sys/class/gpio/gpio%ld/direction", g2);
		if (g2 >= 0) sio_write_file("/sys/class/gpio/export", num);
		if (g2 < 0 || sio_write_file(dir, "in\n")) ERR("system() error.\n");
		v5[0] = PREBOOT_2; v5[1] = "255"; v5[2] = "true"; v5[3] = "0";
	} else {
		r = dev_fio(D.optic, FIO_BOSA_TX_FAULT_PIN_OUTPUT, 0, 0);
		if (r) { OUT("%s ioctl failed, ret=%d\n", "FIO_BOSA_TX_FAULT_PIN_OUTPUT", r); return r; }
		v5[0] = PREBOOT_100; v5[1] = "2"; v5[2] = "false"; v5[3] = "1";
		cfg[1] = 0;
	}
	cfg[0] = (val & 2) ? 2 : 0;
	v5[4] = (val & 2) ? "true" : "false";
	/*@ stock: 4 fw_setenv, gpe_tod_init (first time, ToD on), then is1PPS_mode — ONE batch here (D6 gate) */
	boot_env(n4, v5, 5, 230);
	if ((val & 1) && !D.tod_inited) {
		u32 ti[3] = { 4095, 100, 1 };
		if (dev_fio(D.onu, GPE_TOD_INIT, ti, 12)) return -1;
		D.tod_inited = true;
	}
	for (int i = 0; i < 5; i++) { raw[4 * i] = (u8)(cfg[i] >> 24); raw[4 * i + 1] = (u8)(cfg[i] >> 16); raw[4 * i + 2] = (u8)(cfg[i] >> 8); raw[4 * i + 3] = (u8)cfg[i]; }
	if (dev_fio(D.onu, GPE_TOD_PIN_CFG_SET, raw, 20)) return -1;
	u32 three = 3;
	return dev_fio(D.onu, ONU_ASC0_PIN_CFG_SET, &three, 4) ? -1 : 0;
}

static void cmd_245(u8 val)                     /* fn_401fc0: serial console / RX_LOS pin */
{
	static const char *const n3[3] = { "preboot", "asc0", "tx_fault_pin" };
	const char *v3[3];
	note_cmd(245, val, (val & 1) ? "serial-on" : "serial-off");
	if (val & 1) { v3[0] = PREBOOT_100; v3[1] = "1"; v3[2] = "2"; }
	else { v3[0] = PREBOOT_2; v3[1] = "0"; v3[2] = "255"; }
	boot_env(n3, v3, 3, 245);
}

static void cmd_231(u8 val)                     /* fn_4024c0: dying gasp */
{
	u8 raw[20];
	note_cmd(231, val, val == 1 ? "dying-gasp-on" : val == 0 ? "dying-gasp-off" : "dying-gasp-?");
	if (dev_fio(D.onu, GTC_DYING_GASP_CFG_GET, raw, 20)) {
		memset(raw, 0, sizeof raw);
		raw[3] = 1;
	}
	int r;
	if (val == 1) {
		raw[0] = raw[1] = raw[2] = 0; raw[3] = 1;
		r = dev_fio(D.onu, GTC_DYING_GASP_CFG_SET, raw, 20);
		if (r) OUT("Couldn't enable dying gasp ret=%d", r);
	} else if (val == 0) {
		raw[0] = raw[1] = raw[2] = raw[3] = 0;
		r = dev_fio(D.onu, GTC_DYING_GASP_CFG_SET, raw, 20);
		if (r) OUT("Couldn't disable dying gasp ret=%d", r);
	} else OUT("neither enable nor disable dying gasp");
	/*@ F8: stock wrote nDyingGaspEnable at once on every change (a host toggling A2[231] wore mtd1 at the loop's
	 * rate). The driver cfg_set above stays immediate; the env value goes through D7's dirty/deadline machinery
	 * with the image saves (one write per 30 s at most, flushed on stop and before a self-reboot, skipped when the
	 * env already holds it). Only the NEXT daemon start reads it back (dyinggaspOnInitializing). */
	if (val == 1 || val == 0) {
		D.dg_pending = val;
		save_mark(2);
		return;
	}
	int st = 0;
	u8 env = D.dirty[2] ? D.dg_pending : env_dg(&st);   /* what the env holds, or is about to */
	env_invalidate();                                   /*@ r626 D4: unmapped again until the next read */
	if (st == ENV_UNREADABLE) {
		slog(LOG_ERR, "host command A2[231] = 0x%02x: A2[231] not restored (the U-Boot environment is "
			  "unreadable)", val);
		return;
	}
	dev_set8(1, 231, env);
}

/* fn_404910: the EEPROMs the host wrote (readable fds) */
static const u8 cb_bytes[5] = { 227, 229, 230, 245, 231 };
/* an A2 byte that is a host COMMAND under the page A2[127] selects (its callback runs): 227 and 229-231 on page 0, 245 on 0x70 */
static bool cmd_byte(u32 byte, u8 page)
{
	return page == 0 ? byte == 227 || (byte >= 229 && byte <= 231) : page == 0x70 && byte == 245;
}
/*@ F7: only a flagged byte OUTSIDE what the unit itself rewrites (A0: any; A2: !sfp_a2_volatile, or >= 128 — upper
 * half / other pages) makes the image dirty and the status identity stale; page select / live-byte traffic costs
 * neither an env load nor a D8 line. Returns whether the identity copies must be re-read. */
static bool host_writes(const bool readable[2])
{
	bool printed = false, refresh = false;
	for (int m = 0; m < 2; m++) {
		if (!readable[m]) continue;
		u8 fl[256];
		int e = dev_wr_get(m, fl);
		/* poll reported the descriptor but its flags cannot be read: the main loop leaves it out of the poll set until
		 * the next DDM pass (one retry a second, never a spin); said once per minor */
		D.wr_bad[m] = e != 0;
		if (e) {
			static bool logged[2];
			if (!logged[m]) slog(LOG_ERR, "EEPROM %d: the host-write flags cannot be read (error %d); checked again "
					     "once a second", m, e);
			logged[m] = true;
			continue;
		}
		D.host_writes++;
		D.last_hw_at = uptime_s();
		D.tail_dirty = true;
		u8 page = 0;
		if (m == 1) dev_get8(1, 127, &page);
		/* SFP-CMD-SAVE: a command byte is no stored byte; stock2 instead skipped the WHOLE A2 save of a pass that held one, so
		 * the other A2 bytes the host wrote beside it were lost at the next boot */
		bool nonvol = false;
		for (int i = 0; i < 256; i++) {
			if (!fl[i]) continue;
			if ((m == 0 || i >= 128 || !sfp_a2_volatile((u32)i)) && !(m == 1 && cmd_byte((u32)i, page))) nonvol = true;
			if (m == 1 && i == 110) refresh = true;         /* host soft TX disable: re-read the A2[110] shadow */
		}
		if (nonvol) refresh = true;
		for (int i = 0; i < 256; i++) if (fl[i]) { snprintf(D.last_hw, sizeof D.last_hw, "A%c:%d", m ? '2' : '0', i); break; }
		if (D.verbose) {
			for (int i = 0; i < 256; i++) {
				if (!fl[i]) continue;
				if (!printed) { OUT("Check %s EEPROM[%u]:", "WR", (u32)m); printed = true; }
				u8 b = 0;
				dev_get8(m, (u32)i, &b);
				OUT(" [0x%02X]=0x%02X", (u32)i, b);
			}
			if (printed) OUT("\n");
		}
		if (m == 1) {
			for (int k = 0; k < 5; k++) {
				u32 byte = cb_bytes[k];
				if (!fl[byte] || !cmd_byte(byte, page)) continue;
				u32 idx = (page & 0x70) ? byte + (((u32)page & 0xf) + 1) * 128 : byte;
				u8 val = 0;
				dev_get8(1, idx, &val);
				switch (byte) {
				case 227: cmd_227(val); break;
				case 229: cmd_229(val); break;
				case 230: cmd_230(val); break;
				case 245: cmd_245(val); break;
				case 231: cmd_231(val); break;
				}
				refresh = true;
			}
		}
		if (nonvol) save_mark(m);
	}
	return refresh;
}

/*@ TASKS #546 PHASE 2 (W652): once per DDM pass, drain BOTH read-presence bitmaps (the oracle ioctl rd_get, 0xc2845307 —
 * clear-on-read, like wr_get, but it leaves write_pending and so poll() alone) and fold them into the status buckets
 * (sfp_rd.h). Stock never issues it; the sandbox differential declares the two calls per pass (sbx_diff.py W652). The clock is
 * read only when a drain saw a bit (an idle pass reads none: `last_seen_s` is the only time this publishes). */
static void host_reads_drain(void)
{
	for (int m = 0; m < 2; m++) {
		u8 fl[256];
		int r = dev_rd_get(m, fl);
		bool any = false;
		if (r == 0) for (int i = 0; i < 256 && !any; i++) any = fl[i] != 0;
		sfp_rd_account(&D.rd[m], m, r, fl, any ? uptime_s() : 0);
	}
}

/* /proc/driver/sfp_i2c/stats, at the status cadence (status_tick, only when a document is about to be built) */ /*@ W652 */
static void vpe1_sample(void)
{
	static char buf[2048];                                        /* the TC engine's view with the census: ~900 bytes */
	long n = sio_read_vpe1_stats(buf, sizeof buf);
	sfp_vpe1_update(&D.vpe1, n, buf, mono_ms());
	D.have_engine = n > 0 && sfp_engine_parse(buf, &D.engine) == 0;
	{                                                             /* the driver's chip_wp / chip_write lines, from the same read: */
		struct sfp_chip_stats cs;                                 /* a change rebuilds the tail */ /*@ TASKS #893 b */
		sfp_chip_stats_parse(n > 0 ? buf : "", &cs);
		if (memcmp(&cs, &D.chip.st, sizeof cs)) { D.chip.st = cs; D.tail_dirty = true; }
	}
	struct sfp_census c;                                          /*@ W1298 F7: the banks as the engine answers now — from the */
	if (n > 0 && (sfp_census_parse(buf, &c), c.have_bank)) {     /* same read (one view read per status document) */
		D.addr[0] = c.bank[0];
		D.addr[1] = c.bank[1];
	}
}

/*@ ------------------------------------------------------------------------------------ D7 flush */
/*@ D8 refusal: counted every time, logged once per instance per D8_LOG_GAP_MS with the number suppressed (F3) */
static void d8_refused(int m, const char *key, const char *why)
{
	static bool logged[2];
	static u64 at[2];
	static u32 quiet[2];
	env_count_refused(key);
	u64 now = mono_ms();
	if (logged[m] && now - at[m] < D8_LOG_GAP_MS) { quiet[m]++; return; }
	slog(LOG_WARNING, "%s not saved (%s): EEPROM %d was never loaded; %u earlier refusal(s) not logged",
		  key, why, m, quiet[m]);
	logged[m] = true;
	at[m] = now;
	quiet[m] = 0;
}

/*@ ONE env_update for everything dirty: both images (masked compare under the write's own lock and read — one env
 * load, not one per image plus one for the write: W488 F9) and the pending nDyingGaspEnable (exact compare). */
static void flush_saves(const char *why)
{
	if (!D.dirty[0] && !D.dirty[1] && !D.dirty[2]) return;
	static u8 img[2][SFP_IMG];
	static char enc[2][SFP_ENC_MAX];
	const char *names[3], *vals[3];
	struct sfp_same c = { { -1, -1, -1, -1 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } };
	bool took[3] = { false, false, false };
	u32 k = 0;
	for (int m = 0; m < 2; m++) {
		if (!D.dirty[m]) continue;
		memset(img[m], 0, SFP_IMG);
		if (dev_get(m, img[m], SFP_IMG, 0)) {
			/* SFP-09: the host's write stays pending and is read again at the next due time, never dropped */
			OUT("Reading EEPROM %d info Error\n", m);
			D.due = mono_ms() + SAVE_MIN_GAP_MS;
			continue;
		}
		if (m == 0) {
			memcpy(D.a0id, img[0], sizeof D.a0id);
			sfp_br_unapply(img[0]);             /* SFP-BR-LANE: the stored A0 keeps its own byte 12 */ /*@ #623 */
		} else { memcpy(D.a2id, img[1], sizeof D.a2id); D.b110 = D.a2id[110]; }
		const char *key = m ? "sfp_a2_info" : "sfp_a0_low_128";
		if (!sfp_region_loaded(m, img[m])) { d8_refused(m, key, why); D.dirty[m] = false; continue; }
		if (!sfp_encode(enc[m], sizeof enc[m], key, img[m], SFP_IMG)) {
			OUT("Base64 encoding error\n");
			D.dirty[m] = false;
			continue;
		}
		names[k] = key;
		vals[k] = enc[m];
		c.minor[k] = (s8)m;
		c.img[k] = img[m];
		took[m] = true;
		k++;
	}
	if (D.dirty[2]) {
		names[k] = "nDyingGaspEnable";
		vals[k] = D.dg_pending ? "1" : "0";
		took[2] = true;
		k++;
	}
	if (!k) return;
	bool w = false;
	int r = env_update(names, vals, k, why, &w, sfp_same_image, &c);
	/* an unreadable env is not "absent" — keep the save pending and retry later. Same for -ESTALE (uenv,
	 * a copy's path no longer names the object it read; NOTHING was written). Any other write error leaves the
	 * OLD values selected by both readers (uenv contract) and is counted in env.failures; it is not retried (a
	 * persistent failure would erase a sector every 30 s). */ /*@ F1; W493 */
	if (r == ENV_EUNREADABLE || r == -ESTALE) {
		D.due = mono_ms() + SAVE_MIN_GAP_MS;
		return;
	}
	for (int i = 0; i < 3; i++) if (took[i]) D.dirty[i] = false;
	if (w) D.last_flush = mono_ms();
	D.tail_dirty = true;
	/*@ W922 (TASKS #657 D2 step 3, DEVIATIONS §G "one store per identity value"): the A2 identity fields are a VIEW of
	 * /etc/config/gpon (config_onu writes them); a HOST write that changed one — now stored — is a user change, like a LuCI save:
	 * config_onu takes the stored field into the configuration, its env anchor and the running ONU (`host_identity`). Until
	 * W922 it lasted until the next start, whose `config_onu init` wrote the configured value back over it */
	for (u32 k2 = 0; r == 0 && w && k2 < k; k2++) {
		if (c.minor[k2] != 1 || !c.ident[k2]) continue;
		char fields[96];
		sfp_ident_names(c.ident[k2], fields, sizeof fields);
		/* the save of a host write: detached; before a reboot / at the daemon's stop: waited for (3 s), so the change is in
		 * /etc/config/gpon before the system goes down */
		int h = sio_handover(fields, str_eq(why, "host write") ? 0 : 3000);
		if (h) slog(LOG_ERR, "the router changed %s in the EEPROM: handing it to config_onu failed (error %d); the next start "
				    "puts the configured value back", fields, h);
		else slog(LOG_NOTICE, "the router changed %s in the EEPROM: handed to config_onu as a settings change", fields);
	}
}

/* ------------------------------------------------------------------------------------ status */ /*@ §9 */
/*@ EEPROM BYTES, not text — deliberately not omng_status.c's omng_json_strn (W908 F-Q): that one stops at a NUL and reads
 * UTF-8; an SFF-8472 field is fixed-width ASCII whose interior NUL / 0xff bytes the document shows as \u00XX each — BYTES CARRIED
 * AS CHARACTERS (each byte the character of its number); a C reader takes them back with lib/json jv_bytes (W1334 part M7 (a0):
 * src/profile/profile.c, the credential scan's A0h serial), never jv_str, which reads TEXT */
static void json_esc(strbuf *sb, const u8 *p, u32 end)
{
	sb_putc(sb, '"');
	for (u32 i = 0; i < end; i++) {
		u8 c = p[i];
		if (c == '"' || c == '\\') sb_printf(sb, "\\%c", c);
		else if (c >= 0x20 && c < 0x7f) sb_putc(sb, (char)c);
		else sb_printf(sb, "\\u%04x", c);
	}
	sb_putc(sb, '"');
}
static void json_str(strbuf *sb, const u8 *p, u32 n)
{
	u32 end = n;
	while (end && (p[end - 1] == ' ' || p[end - 1] == 0 || p[end - 1] == 0xff)) end--;
	json_esc(sb, p, end);
}
/*@ The status document (STATUS_SCHEMA.md §sfp_i2c) = TAIL (the envelope head, identity, host writes/commands, env
 * counters, policy: changes only on EVENTS, rebuilt only when `force`) + HEAD (ploam, DDM, flags: may change every
 * pass; formatted without printf) + the envelope times (appended only when the file is written). The file is replaced
 * only if TAIL+HEAD changed — never a rename of an identical document. Called on events (host writes/commands, saves,
 * start/stop), when ploam/alarm/warning state changes, and otherwise at most every STATUS_DDM_PASSES passes (5 s) for
 * the live DDM numbers (status_tick) — a LuCI status point, not a control path. Cost model (bench 2026-09-25):
 * rebuilding the whole document with printf every second was the bulk of a ~6x-stock idle CPU. Every key is always
 * present: a value the daemon has not read yet is null. */
/* what a bank answers the router (sfp_i2c_tc.h: 0xFF off, 0x80 | address listening, else the address served) */
static const char *bank_word(u8 a)
{
	return a == 0xFF ? "off" : (a & 0x80) ? "not decided yet (the router has not read)" : "served";
}

/*@ Atomic replace for a TMPFS file: omng_status_write_mode (fixed temp name + rename, no fsync; the directory is created if
 * it is missing) — 5 syscalls. ROOT-ONLY (W1038, omng_status.h): identity.gpon_sn is class secret (D38) */
static void status_write(const char *buf, u32 len)
{
	(void)omng_status_write_mode(STATUS_PATH, buf, len, OMNG_STATUS_MODE_SECRET);
}

/* null, or the boot-time restore of the factory thresholds (sfp_i2c.c thr_restore): when (monotonic s, the
 * envelope's updated_s clock) and whether the env write succeeded (false = this boot only; the next boot retries) */ /*@ D31 */
static void thr_restored_put(strbuf *sb)
{
	if (!D.thr_rest) sb_puts(sb, "  \"thresholds_restored\": null,\n");
	else sb_printf(sb, "  \"thresholds_restored\": { \"at_s\": %u, \"stored\": %s },\n", D.thr_rest_at,
			  D.thr_rest_stored ? "true" : "false");
}

/*@ TASKS #545 (W646): null, or A2[0..39] — the SFF-8472 alarm/warning thresholds the HOST reads — from the A2 identity copy
 * (D.a2id: read at start, after every host write that can change a status field and at every publish — identity_follow, #681 —
 * so a host write into 0..39 is seen at once, another process's within one publish). flag_table_current: the daemon's own alarm/warning flags (A2[112..117], every pass) compare against D.thr, the table
 * read ONCE at start (stock fn_403860's cadence) — false when the two differ (a host write since start, or a failed start read). */
static void thresholds_put(strbuf *sb)
{
	static char t[2048];
	if (!D.id_valid || !sfp_fmt_thresholds(t, sizeof t, D.a2id)) { sb_puts(sb, "  \"thresholds\": null,\n"); return; }
	bool same = true;
	for (int q = 0; q < 5; q++)
		for (int k = 0; k < 4; k++)
			if (D.thr[k][q] != (u16)(D.a2id[q * 8 + k * 2] << 8 | D.a2id[q * 8 + k * 2 + 1])) same = false;
	sb_puts(sb, "  \"thresholds\": { \"flag_table_current\": ");
	sb_puts(sb, same ? "true, " : "false, ");
	sb_puts(sb, t);
	sb_puts(sb, " },\n");
}

/* IO4: the A0 vendor OUI (A0[37..39]) as "XX:XX:XX" — never padding-trimmed: 00:00:00 is SFF-8472's "unspecified" */ /*@ W680 */
static void oui_put(strbuf *sb, const u8 *a0)
{
	char t[12];
	sfp_a0v_render(SFP_A0V_OUI, a0, t, sizeof t);
	sb_printf(sb, ", \"vendor_oui\": \"%s\"", t);
}
/* IO4: null, or the A0 vendor fields as they were before the first change made from the sfp_eeprom a0_* options (the record
 * /etc/omci-ng/sfp_a0_original, read at start and after every SIGHUP) — what the page offers to go back to */
static void identity_original_put(strbuf *sb)
{
	if (!D.a0orig_valid) { sb_puts(sb, "  \"identity_original\": null,\n"); return; }
	sb_puts(sb, "  \"identity_original\": { \"vendor\": ");
	json_str(sb, D.a0orig + 20, 16);
	oui_put(sb, D.a0orig);
	sb_puts(sb, ", \"part_number\": ");
	json_str(sb, D.a0orig + 40, 16);
	sb_puts(sb, ", \"revision\": ");
	json_str(sb, D.a0orig + 56, 4);
	sb_puts(sb, ", \"vendor_sn\": ");
	json_str(sb, D.a0orig + 68, 16);
	sb_puts(sb, ", \"date_code\": ");
	json_str(sb, D.a0orig + 84, 8);
	sb_puts(sb, " },\n");
}

/* SFP-BR-LANE: null (no record this boot: `-d yes` skipped A0, or an older one ran), or A0h byte 12 as the host reads it
 * NOW (the live identity copy), the stored image's byte 12, where the value comes from and the lane mode it was derived from */ /*@ #623 */
static void br_put(strbuf *sb)
{
	if (!D.br_valid || !D.id_valid) { sb_puts(sb, "  \"br_nominal\": null,\n"); return; }
	sb_printf(sb, "  \"br_nominal\": { \"value\": %u, \"stored\": %u, \"source\": \"%s\", \"lane_mode\": ", D.a0id[SFP_BR_OFF],
		     D.br.base[SFP_BR_OFF], sfp_br_src_text(D.br.src));
	if (D.br.lane < 0) sb_puts(sb, "null },\n");
	else sb_printf(sb, "%d },\n", D.br.lane);
}

static void wp_put(strbuf *sb);                 /* SFP-WP, with wp_sync below */ /*@ #624 */

/* `"chip_write": { … },` (tail): writing the board's own EEPROM chip — what this board allows, the switch, the driver's last write,
 * the journal (sfp_chip.h) */ /*@ TASKS #893 b */
static void chip_put(strbuf *sb)
{
	char t[384];
	u32 n = sfp_chip_fmt(t, sizeof t, &D.chip);
	sb_puts(sb, "  ");
	sb_puts(sb, n ? t : "\"chip_write\": null");
	sb_puts(sb, ",\n");
}

static void status_publish(bool force)
{
	/*@ the tail's 4608 (was 3072 before W646's thresholds, ~1.5 KB of them): the largest tail measured by the sandbox +
	 * the thresholds keeps > 1 KB spare; a tail that does not fit is not published at all (sb_ok). The head's 1792 (768
	 * before W652): ~430 B of DDM/flags + host_reads (<= ~640 B at every counter's maximum) + vpe1 (<= ~260 B). */
	#define HEAD_MAX 1792u
	static char doc[4608 + HEAD_MAX + 64], last_head[HEAD_MAX];
	static u32 tail_len, last_head_len;
	static bool tail_valid, tail_new;
	char n1[24];
	strbuf sb;
	if (force || !tail_valid) {
		struct env_stats es;
		env_stats_read(&es);
		sb_init(&sb, doc, 4608);
		omng_env_open(&sb, "sfp_i2c", SFP_STATUS_VERSION, D.pid);
		sb_puts(&sb, ",\n\"sfp_i2c\":{\n");
		if (D.id_valid) {
			sb_printf(&sb, "  \"thresholds_zero\": %s,\n", sfp_thresholds_zero(D.a2id) ? "true" : "false");
			thr_restored_put(&sb);
			thresholds_put(&sb);
			sb_puts(&sb, "  \"identity\": { \"vendor\": ");
			json_str(&sb, D.a0id + 20, 16);
			oui_put(&sb, D.a0id);                   /* IO4: additive */
			sb_puts(&sb, ", \"part_number\": ");
			json_str(&sb, D.a0id + 40, 16);
			sb_puts(&sb, ", \"revision\": ");
			json_str(&sb, D.a0id + 56, 4);
			sb_puts(&sb, ", \"vendor_sn\": ");
			json_str(&sb, D.a0id + 68, 16);
			sb_puts(&sb, ", \"date_code\": ");
			json_str(&sb, D.a0id + 84, 8);
			const u8 *sn = D.a2id + 233;
			if (memcmp(sn, sfp_default_a2 + 233, 8) && sn[0] >= 0x20 && sn[0] < 0x7f) {
				char t[16];                     /* F5: a host-written '"' or '\\' must not break the JSON */
				int tl = snprintf(t, sizeof t, "%c%c%c%c%02X%02X%02X%02X", sn[0],
						     sn[1] >= 0x20 && sn[1] < 0x7f ? sn[1] : '?', sn[2] >= 0x20 && sn[2] < 0x7f ? sn[2] : '?',
						     sn[3] >= 0x20 && sn[3] < 0x7f ? sn[3] : '?', sn[4], sn[5], sn[6], sn[7]);
				sb_puts(&sb, ", \"gpon_sn\": ");
				json_esc(&sb, (const u8 *)t, (u32)tl);
			} else sb_puts(&sb, ", \"gpon_sn\": null");
			sb_printf(&sb, ", \"auth_mode\": %u },\n", D.a2id[232]);   /* LOID / passwords: never published */
			identity_original_put(&sb);
			br_put(&sb);
			sb_printf(&sb, "  \"tod\": { \"enabled\": %s, \"pps\": %s }, \"dying_gasp\": { \"a2\": %u },\n",
				     (D.a2id[230] & 1) ? "true" : "false", (D.a2id[230] & 2) ? "true" : "false", D.a2id[231]);
		} else {
			sb_puts(&sb, "  \"thresholds_zero\": null,\n");
			thr_restored_put(&sb);
			thresholds_put(&sb);
			sb_puts(&sb, "  \"identity\": null,\n");
			identity_original_put(&sb);
			br_put(&sb);
			sb_puts(&sb, "  \"tod\": null, \"dying_gasp\": null,\n");
		}
		sb_printf(&sb, "  \"host_writes\": { \"count\": %u, \"last\": \"%s\", \"last_at\": %u },\n", D.host_writes,
			     D.last_hw, D.last_hw_at);
		sb_puts(&sb, "  \"host_commands\": [");
		u32 first = D.ncmd > 8 ? D.ncmd - 8 : 0;
		for (u32 i = first; i < D.ncmd; i++) {
			const struct hcmd *c = &D.cmds[i % 8];
			sb_printf(&sb, "%s{ \"byte\": %u, \"value\": %u, \"action\": \"%s\", \"at\": %u }", i > first ? ", " : "",
				     c->byte, c->val, c->action, c->at);
		}
		sb_printf(&sb, "],\n  \"env\": { \"writes\": %u, \"refused\": %u, \"failures\": %u, \"last_key\": \"%s\", "
			     "\"last_at\": %u, \"pending_save\": %s },\n", es.writes, es.refused, es.failures, es.last_key,
			     es.last_at, (D.dirty[0] || D.dirty[1] || D.dirty[2]) ? "true" : "false");
		sb_printf(&sb, "  \"policy\": { \"allow_host_boot_env\": %s, \"save_min_gap_s\": %u },\n",
			     D.allow_boot_env ? "true" : "false", SAVE_MIN_GAP_MS / 1000);
		wp_put(&sb);                                /*@ SFP-WP (#624) */
		chip_put(&sb);                              /*@ TASKS #893 b */
		if (!sb_ok(&sb)) return;
		tail_len = sb.len;
		tail_valid = tail_new = true;
	}
	/* the head: a plain appender (strbuf's per-call bookkeeping was the largest idle item after the printf rebuild) */
	char *head = doc + tail_len, *w = head;
	#define PS(str) do { for (const char *q_ = (str); *q_; ) *w++ = *q_++; } while (0)
	#define PU(v) do { char t_[11]; int n_ = 0; u32 v_ = (v); do t_[n_++] = (char)('0' + v_ % 10); while ((v_ /= 10)); \
			   while (n_) *w++ = t_[--n_]; } while (0)
	PS("  \"status_period_s\": 5,\n  \"eeprom_addr\": ["); PU(D.addr[0]); PS(", "); PU(D.addr[1]);
	/*@ W1298 §8 D1: each bank in words — a listening bank (0x80 | address) has not decided yet: the router has not read it */
	PS("], \"eeprom_state\": [\""); PS(bank_word(D.addr[0])); PS("\", \""); PS(bank_word(D.addr[1]));
	PS("\"], \"processing\": "); PS(D.processing_ok ? "true" : "false");
	PS(", \"ploam_state\": "); PU(D.ploam);
	/* F2: A2[110] from the shadow the daemon keeps on every write it makes there (start, DDM, optic events) and
	 * re-reads after host writes — in the HEAD, so RX_LOS / TX_FAULT reach the file without a tail rebuild */
	if (D.b110_valid) {
		u8 b = D.b110;
		PS(",\n  \"a2_110\": { \"raw\": "); PU(b);
		PS(", \"data_not_ready\": "); PS((b & 1) ? "true" : "false");
		PS(", \"rx_los\": "); PS((b & 2) ? "true" : "false");
		PS(", \"tx_fault\": "); PS((b & 4) ? "true" : "false");
		PS(", \"tx_disable_state\": "); PS((b & 0x80) ? "true" : "false"); PS(" }");
	} else PS(",\n  \"a2_110\": null");
	if (D.ddm_valid) {
		const u16 *v = D.ddm;
		PS(",\n  \"ddm\": { \"raw\": [");
		for (int k = 0; k < 5; k++) { if (k) PS(", "); PU(v[k]); }
		PS("], \"temp_c\": "); sfp_fmt_temp(n1, sizeof n1, v[0]); PS(n1);
		PS(", \"vcc_v\": "); sfp_fmt_1e4(n1, sizeof n1, v[1]); PS(n1);
		PS(", \"bias_ma\": "); sfp_fmt_1e4(n1, sizeof n1, (u32)v[2] * 20u); PS(n1);
		PS(", \"tx_mw\": "); sfp_fmt_1e4(n1, sizeof n1, v[3]); PS(n1);
		PS(", \"rx_mw\": "); sfp_fmt_1e4(n1, sizeof n1, v[4]); PS(n1);
		PS(" },\n  \"alarm_flags\": "); PU(D.alarms);
		PS(", \"warning_flags\": "); PU(D.warnings);
	} else {
		PS(",\n  \"ddm\": null,\n  \"alarm_flags\": null, \"warning_flags\": null");
	}
	/* the host-read buckets and VPE1's counters (sfp_rd.c formats both, bounded; a part that does not fit is null —
	 * never at the sizes these counters can reach, the 64-byte margin is for the fallbacks and the closing brace) */ /*@ W652 */
	{
		char *end = head + HEAD_MAX - 64;
		u32 n;
		PS(",\n  ");
		n = w < end ? sfp_rd_fmt(w, (u32)(end - w), D.rd) : 0;
		if (n) w += n; else PS("\"host_reads\": null");
		PS(",\n  ");
		n = w < end ? sfp_vpe1_fmt(w, (u32)(end - w), &D.vpe1) : 0;
		if (n) w += n; else PS("\"vpe1\": null");
		PS(",\n  ");
		n = w < end ? sfp_engine_fmt(w, (u32)(end - w), &D.engine, D.have_engine) : 0;
		if (n) w += n; else PS("\"engine\": null");
	}
	PS("\n}");
	u32 hl = (u32)(w - head);                 /* <= ~1500 bytes: inside the HEAD_MAX reserved after the tail */
	if (!tail_new && hl == last_head_len && !memcmp(last_head, head, hl)) return;         /* same bytes */
	if (hl <= sizeof last_head) { memcpy(last_head, head, hl); last_head_len = hl; }
	tail_new = false;
	/* the envelope times, only now that the file is written: one clock read per write, none per pass */
	u64 now = mono_ms();
	PS(",\"uptime_s\":"); PU((u32)((now - D.t0) / 1000u));
	PS(",\"updated_s\":"); PU((u32)(now / 1000u));
	PS("}\n");
	#undef PS
	#undef PU
	status_write(doc, (u32)(w - doc));
}

static void sat_sanitize_a2(u8 a2[256])
{
	/* MACOM M02180 A2h[128..255] is standard user EEPROM (0xff), not Lantiq's ToD/dying-gasp/auth registers. */
	memset(a2 + 128, 0, 128);
	memset(a2 + 233, 0xff, 8);
}

static void identity_take(const u8 *a0, const u8 *a2)
{
	memcpy(D.a0id, a0, sizeof D.a0id);
	memcpy(D.a2id, a2, sizeof D.a2id);
	D.id_valid = true;
	D.b110 = D.a2id[110];
	D.b110_valid = true;
}

static void identity_refresh(void)
{
	static u8 a0[sizeof D.a0id], a2[sizeof D.a2id];
	if (dev_get(0, a0, sizeof a0, 0) >= 0 && dev_get(1, a2, sizeof a2, 0) >= 0) {
		if (saturn_is_active())
			sat_sanitize_a2(a2);
		identity_take(a0, a2);
	}
}

/*@ TASKS #681 (W1047 F1): the published identity follows the EEPROM, whoever wrote it. A host write refreshes it at once
 * (host_writes); a write by another PROCESS — the sfp_i2c CLI's `-i N -s V` / `-X` (config_onu's credential set and clear,
 * W1036's auth-mode byte, sfp_img.c sfp_pw_write_mode) — raises no driver event, so the copy was stale until a SIGHUP or a
 * restart and "auth_mode" read the start value. So every publish re-reads the two identity regions (2 ioctls per document,
 * <= 1 per 5 s idle; the sandbox prices them, sbx_diff chk_idle) and a published field that moved — A0 0..127, A2's thresholds
 * 0..39 and 230..240 (ToD, dying gasp, auth mode, GPON SN) — rebuilds the tail in THIS publish. The writer applies the byte's
 * rule; the daemon only reports the EEPROM. true = a published field changed. */
static bool identity_follow(void)
{
	static u8 a0[sizeof D.a0id], a2[sizeof D.a2id];
	if (dev_get(0, a0, sizeof a0, 0) < 0 || dev_get(1, a2, sizeof a2, 0) < 0) return false;
	if (saturn_is_active())
		sat_sanitize_a2(a2);
	if (D.id_valid && !memcmp(a0, D.a0id, sizeof a0) && !memcmp(a2, D.a2id, 40) && !memcmp(a2 + 230, D.a2id + 230, 11))
		return false;
	identity_take(a0, a2);
	return true;
}

/*@ after each DDM pass. A change of PLOAM state / alarm / warning flags / A2[110] / DDM validity is published at once,
 * unless another change was published in the last STATUS_DDM_PASSES passes — then it waits for the periodic write
 * (<= 5 s). So a flag flapping every pass (RX power sitting on a threshold) costs one write per 5 passes, not one per
 * pass (W488 F6), and the change test compares the fields themselves (F14: alarms << 8 ^ warnings overlapped). The
 * head carries all of them, so no tail rebuild; the tail is rebuilt only after an event (tail_dirty). Otherwise the
 * live DDM numbers at most every STATUS_DDM_PASSES passes (bench 2026-09-25: a per-second rebuild+rename cost ~6x
 * stock's idle CPU). */
#define STATUS_DDM_PASSES 5u                  /* = 5 s at the idle cadence of 1 pass/s */
static void status_tick(void)
{
	static bool have;
	static u32 ploam, quiet = STATUS_DDM_PASSES, since_change = STATUS_DDM_PASSES;
	static u16 al, wa;
	static u8 b110;
	static bool b110v, ddmv;
	bool changed = !have || ploam != D.ploam || al != D.alarms || wa != D.warnings || b110 != D.b110 ||
		       b110v != D.b110_valid || ddmv != D.ddm_valid;
	if (changed) {
		have = true;
		ploam = D.ploam; al = D.alarms; wa = D.warnings; b110 = D.b110; b110v = D.b110_valid; ddmv = D.ddm_valid;
	}
	quiet++;
	since_change++;
	bool pub = D.tail_dirty || quiet >= STATUS_DDM_PASSES;
	if (changed && since_change >= STATUS_DDM_PASSES) { pub = true; since_change = 0; }
	if (!pub) return;
	quiet = 0;
	vpe1_sample();                                /* <= once per publish (5 s idle), never per pass */ /*@ W652 */
	{                                             /* SFP-WP: a new refusal count rebuilds the tail */ /*@ #624 */
		bool h = D.vpe1.state == 1 && D.vpe1.cur.have_wp;
		u32 c = h ? D.vpe1.cur.wp_refused : 0;
		if (h != D.wp_cnt_have || c != D.wp_cnt) D.tail_dirty = true;
		D.wp_cnt_have = h;
		D.wp_cnt = c;
	}
	if (identity_follow()) {                    /* a CLI write (no driver event) is published in this document */ /*@ #681 */
		D.tail_dirty = true;
		if (!saturn_is_active() && !prx300_is_active())
			D.snap_at = D.now + SFP_SNAP_SETTLE_MS;   /*@ W1455 EE2b: what the module answers before the next boot's load may move */
	}
	if (!saturn_is_active() && !prx300_is_active() && D.snap_at && D.now >= D.snap_at && D.processing_ok) {   /*@ W1455 EE2b: settled: one look, a write only on a change */
		int r = sfp_snapshot_sync(D.addr);        /* the banks as the engine answers now (vpe1_sample, above) */
		D.snap_at = r < 0 ? D.now + SFP_SNAP_SETTLE_MS : 0;   /* the env or the EEPROM not readable now: again after the same
								       * wait. A write that failed is not (sfp_snapshot_sync) */
	}
	bool force = D.tail_dirty;
	D.tail_dirty = false;
	status_publish(force);
}


/* ------------------------------------------------------------------------------------ main loop */

/*@ D6: /etc/config/sfp_eeprom `option allow_host_boot_env` (read at start and on SIGHUP): '1' allows — gk_flag, the option
 * table's one flag rule (W1280, TASKS #777 R3). The words true / on / yes that this reader also took until W1280 are refused by
 * the option's form (0|1) for every writer, LuCI included; a hand-written one now reads as off, like any other refused value */
static bool allow_boot_env_read(void)
{
	char v[8];
	return gk_flag("sfp_eeprom.default.allow_host_boot_env",
		       ucf_get_str("sfp_eeprom.default.allow_host_boot_env", v, sizeof v) >= 0 ? v : NULL);
}

/*@ IO4 (W680): on SIGHUP (omci_ngd's sfp_reload: an sfp_eeprom commit, i.e. LuCI's Save & Apply) the configured A0 vendor
 * fields go into the EEPROM at once and into the stored image through D7's save (settle 1 s, <= 1 env write per 30 s, the
 * masked compare: a write only when the stored image differs). A field already presented is left alone; when the EEPROM
 * already presents every configured field but the STORED image does not (an earlier save that failed), the save is
 * re-armed. An unloaded A0 (D8) is not touched: the next boot load (`-d yes`) applies the options. */
static void a0v_live(void)
{
	static u8 img[SFP_IMG], st[SFP_IMG];
	u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], before[96];
	char names[128];
	u32 refused = 0, set = sfp_a0v_config(want, &refused, false);
	if (!set) return;
	/* the engine's A0h bank is off: the board's own chip answers the router, so the fields can only reach the router in that chip —
	 * written there when sfp_eeprom.default.chip_write is 1 (sfp_chipw.c); the emulated A0h, which nobody reads, is left */ /*@ TASKS #893 b */
	if (sfp_chip_answers()) {
		sfp_chip_a0v(want, set, false);
		explicit_bzero(want, sizeof want);
		return;
	}
	memset(img, 0, sizeof img);
	if (dev_get(0, img, SFP_IMG, 0) < 0) { slog(LOG_ERR, "SIGHUP: A0 vendor fields not applied (EEPROM 0 read failed)"); return; }
	if (!sfp_region_loaded(0, img)) {
		slog(LOG_WARNING, "SIGHUP: A0 vendor fields not applied: EEPROM 0 was never loaded; the next boot load "
			  "applies them");
		return;
	}
	memcpy(before, img, sizeof before);
	sfp_br_unapply(before);                     /* SFP-BR-LANE: the record holds the stored byte 12, not the derived one */ /*@ #623 */
	u32 ch = sfp_a0v_apply(img, want, set);
	if (ch) {
		sfp_a0v_record(before);
		sfp_a0v_names(names, sizeof names, ch);
		int r = dev_set(0, img, 96, 0);
		if (r) slog(LOG_ERR, "SIGHUP: A0 vendor fields (%s) NOT set: writing the EEPROM failed (ret=%d)", names, r);
		else {
			save_mark(0);
			slog(LOG_NOTICE, "SIGHUP: A0 vendor fields set from sfp_eeprom: %s (the host reads them when it next reads "
				  "A0h; stored within %u s)", names, SAVE_MIN_GAP_MS / 1000);
		}
	} else {
		memset(st, 0, sizeof st);
		st[0] = 0xff;
		/*@ r626 D4: a FRESH read (before r626 this compared against whatever snapshot an earlier read had left —
		 * the start-up one when nothing read the env since), released after */
		env_invalidate();
		int got = sfp_env_image(0, st, false, 0);
		env_invalidate();
		if (got == 1 && sfp_a0v_apply(st, want, set)) {
			save_mark(0);
			slog(LOG_NOTICE, "SIGHUP: the EEPROM presents the configured A0 vendor fields, the stored image does not: "
				  "saving it");
		}
	}
	explicit_bzero(want, sizeof want);
	explicit_bzero(st, sizeof st);
}

/* the board's own chip at the monitor's start: ONE ordinary attempt (the SIGHUP's chip branch), only while chip_write is 1 — so a
 * write that ended with the chip holding its old content (no journal kept) is tried again once per start, never in a loop */ /*@ TASKS #893 b */
static void chip_start_attempt(void)
{
	u8 want[SFP_A0V_N][SFP_A0V_MAXLEN];
	u32 refused = 0, set;
	if (!sfp_chip_armed() || !sfp_chip_answers()) return;
	set = sfp_a0v_config(want, &refused, false);
	if (set) sfp_chip_a0v(want, set, true);
	explicit_bzero(want, sizeof want);
}

/*@ SFP-BR-LANE (TASKS #623; sfp_i2c.c br_boot is the boot half): on SIGHUP (an sfp_eeprom commit) A0h byte 12 is derived
 * again from sfp_eeprom.default.a0_br_nominal and env sgmii_mode (a fresh read, which also gives the stored A0 = the base) —
 * into the EEPROM only, CC_BASE with it; the run record is rewritten, so the D7 saves keep storing the stored byte 12. An
 * unloaded A0 (D8) or an unreadable env: nothing changes. `factory` puts the stored byte (and CC_BASE) back. */
static void br_live(void)
{
	static u8 img[SFP_IMG], st[SFP_IMG];
	struct sfp_br b;
	memset(&b, 0, sizeof b);
	if (dev_get(0, img, SFP_IMG, 0) < 0 || !sfp_region_loaded(0, img)) return;
	u8 ovr = 0;
	b.src = sfp_br_config(&ovr, false);
	memset(st, 0, sizeof st);
	st[0] = 0xff;
	env_invalidate();
	b.lane = b.src == SFP_BR_SRC_LANE ? sfp_br_lane_env() : -1;
	int got = b.src == SFP_BR_SRC_LANE && b.lane < 0 ? -1 : sfp_env_image(0, st, false, 0);
	env_invalidate();
	if (got < 0) {
		slog(LOG_ERR, "SIGHUP: EEPROM bit rate left at %u MBd: the U-Boot environment could not be read",
			  (u32)img[SFP_BR_OFF] * 100u);
		return;
	}
	if (got) sfp_cc_fix(st, 0, 0);   /* SFP-CC: the base is the stored image as the boot load SERVED it (correct sums), so
					   * `factory` never puts a stored wrong CC_BASE back into the EEPROM */
	memcpy(b.base, got ? st : sfp_default_a0, sizeof b.base);
	u8 want = sfp_br_want(b.src, ovr, b.lane, b.base), was = img[SFP_BR_OFF];
	if (sfp_br_put(img, want, b.base)) {
		int r = dev_set(0, img, 64, 0);
		if (r) {
			slog(LOG_ERR, "SIGHUP: EEPROM bit rate NOT set to %u MBd: writing the EEPROM failed (error %d)",
				  (u32)want * 100u, r);
			img[SFP_BR_OFF] = was;
		} else {
			slog(LOG_NOTICE, "SIGHUP: EEPROM bit rate %u -> %u MBd %s (the router reads it at its next EEPROM read)",
				  (u32)was * 100u, (u32)want * 100u, sfp_br_why(b.src, b.lane));
		}
	}
	b.value = img[SFP_BR_OFF];
	b.applied = b.value != b.base[SFP_BR_OFF];
	sfp_br_run_write(&b);
	D.br = b;
	D.br_valid = true;
}

/* SFP-WP: read both minors' wp[] back (the oracle ioctl wp_mask_get, nr 10 — no stock userland issues it) */ /*@ TASKS #624 */
static void wp_read(void)
{
	for (int m = 0; m < 2; m++) D.wp_valid[m] = dev_wp_get(m, D.wp[m]) == 0;
}

/* SFP-WP: the option -> the driver. '1': the SDK set into every minor that does not hold it (also when the read-back failed);
 * '0': the SDK set lifted (0..127 cleared) from every minor that holds it exactly — so a daemon restart or SIGHUP after the
 * option went to '0' ends the protection, while a set someone made by hand (`sfp_i2c -p`, not the SDK's) stays. At start with
 * '0' on a fresh boot this is two read-backs and nothing else (the module's init zeroed wp[]). */
static void wp_sync(const char *why)
{
	bool was = D.wp_on, changed = false;
	D.wp_on = sfp_wp_config(false) == 1;
	wp_read();
	for (int m = 0; m < 2; m++) {
		bool has = D.wp_valid[m] && sfp_wp_has_sdk(m, D.wp[m]);
		int r = 0;
		if (D.wp_on && !has) { r = sfp_wp_apply_sdk(m); changed = true; }
		else if (!D.wp_on && has) { r = dev_wp_range(m, false, 0, SFP_WP_SDK_END); changed = true; }
		if (r) slog(LOG_ERR, "%s: write protection of EEPROM %d NOT %s (error %d)", why, m,
				 D.wp_on ? "set" : "lifted", r);
	}
	if (changed) wp_read();
	if (changed || was != D.wp_on || !strcmp(why, "SIGHUP"))
		slog(LOG_NOTICE, "%s: write protection %s%s (sfp_eeprom.default.write_protect)", why,
			  D.wp_on ? "ON: the host cannot change A0h 0-127, A2h 0-127 or A2h 110 bits 7/2/1/0" : "off",
			  changed ? "" : ", unchanged");
	D.tail_dirty = true;
}

/* SFP-WP: `"write_protect": { enabled, sdk_set, ranges: { a0, a2 }, more, host_writes_refused },` (tail) */
static void wp_put(strbuf *sb)
{
	static char t[2][1024];
	bool more[2] = { false, false };
	u32 n[2] = { 0, 0 };
	for (int m = 0; m < 2; m++) if (D.wp_valid[m]) n[m] = sfp_wp_runs_fmt(t[m], sizeof t[m], D.wp[m], &more[m]);
	sb_printf(sb, "  \"write_protect\": { \"enabled\": %s, \"sdk_set\": %s, \"ranges\": { \"a0\": %s, \"a2\": %s }, "
		     "\"more\": %s, \"host_writes_refused\": ", D.wp_on ? "true" : "false",
		     !(D.wp_valid[0] && D.wp_valid[1]) ? "null" :
		     sfp_wp_has_sdk(0, D.wp[0]) && sfp_wp_has_sdk(1, D.wp[1]) ? "true" : "false",
		     n[0] ? t[0] : "null", n[1] ? t[1] : "null", more[0] || more[1] ? "true" : "false");
	if (D.vpe1.state == 1 && D.vpe1.cur.have_wp) sb_printf(sb, "%u },\n", D.vpe1.cur.wp_refused);
	else sb_puts(sb, "null },\n");
}

static void on_signal(int sig)
{
	if (sig == SIGHUP) {                                           /* stock ignored it */
		omng_env_failed_forget();                                 /* the owner's Save & Apply: the env's flash is tried again */
		bool was = D.allow_boot_env;
		D.allow_boot_env = allow_boot_env_read();
		D.tail_dirty = true;                                      /* the status "policy" follows at the next pass */
		slog(LOG_INFO, "SIGHUP: host boot-env writes %s%s (sfp_eeprom.default.allow_host_boot_env re-read)",
			  D.allow_boot_env ? "ALLOWED" : "refused", was == D.allow_boot_env ? ", unchanged" : "");
		int a0 = sfp_a0_source_live();                            /* the A0h source switch, at once */ /*@ W1244 (SFP-A0-SRC) */
		if (a0 >= 0) D.addr[0] = (u8)a0;
		a0v_live();                                               /* IO4 */
		br_live();                                                /*@ SFP-BR-LANE (#623) */
		wp_sync("SIGHUP");                                        /*@ SFP-WP (#624) */
		sfp_chip_view_get(&D.chip);                               /* after a0v_live's write, if any */ /*@ TASKS #893 b */
		D.snap_at = mono_ms() + SFP_SNAP_SETTLE_MS;               /*@ W1455 EE2b: the reload may change what is served */
		/*@ TASKS #716: no identity re-read here — tail_dirty makes the next pass publish, and every publish re-reads the
		 * identity (identity_follow, #681), so a re-read here changed nothing a document shows */
		D.a0orig_valid = sfp_a0v_original(D.a0orig);
	} else if (sig == SIGUSR1) D.quiet = !D.quiet;                 /* fn_4029c0 */
	else if (sig == SIGUSR2) { D.print_once = true; D.verbose = 10; } /* fn_4029a0 */
	else D.run = false;                                               /* fn_401f70 + fn_4029d0 (stock then ignored the signal:
	                                                                   * the host's — a later stop byte changes nothing here) */
}

#define PRX_PHYS_A0_PATH "/sys/bus/i2c/devices/0-0050/eeprom"
#define PRX_PHYS_A2_PATH "/sys/bus/i2c/devices/0-0051/eeprom"
#define PRX_PHYS_A0_ALT  "/sys/bus/i2c/devices/0-004e/eeprom"
#define PRX_PHYS_A2_ALT  "/sys/bus/i2c/devices/0-004f/eeprom"

static u8 prx_a0_factory[256];
static bool prx_a0_factory_ok;
static bool prx_phys_a0_seeded;
static bool prx_hide_rx_los = true;

static int prx_read_sys(const char *path, u8 *buf, u32 len, u32 off)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return -1;
	u32 got = 0;
	while (got < len) {
		ssize_t r = pread(fd, buf + got, len - got, (off_t)(off + got));
		if (r < 0) {
			if (errno == EINTR) continue;
			close(fd);
			return -1;
		}
		if (r == 0) break;
		got += (u32)r;
	}
	close(fd);
	return got == len ? 0 : -1;
}

static bool prx_hide_rx_los_read(void)
{
	char v[16];
	if (ucf_get_str("gpon.onu.disable_rx_los_status", v, sizeof v) == 0 && str_eq(v, "0"))
		return false;
	return true;
}

static void prx_apply_config(const char *why)
{
	u8 img[256], base[64], cur[96];
	u8 want[SFP_A0V_N][SFP_A0V_MAXLEN];
	u32 refused = 0, set;
	u8 ovr = 0;
	int src;
	u8 want_br;

	prx_hide_rx_los = prx_hide_rx_los_read();

	if (prx_a0_factory_ok) {
		memcpy(img, prx_a0_factory, sizeof img);
	} else {
		memset(img, 0, sizeof img);
		(void)dev_get(0, img, sizeof img, 0);
	}
	sfp_cc_fix(img, 0, NULL);
	memcpy(base, img, sizeof base);

	memset(want, 0, sizeof want);
	set = sfp_a0v_config(want, &refused, false);
	if (set)
		(void)sfp_a0v_apply(img, want, set);

	src = sfp_br_config(&ovr, false);
	want_br = (src == SFP_BR_SRC_OVERRIDE) ? ovr : base[SFP_BR_OFF];
	(void)sfp_br_put(img, want_br, base);

	memset(&D.br, 0, sizeof D.br);
	D.br.src = src;
	D.br.lane = -1;
	memcpy(D.br.base, base, sizeof D.br.base);
	D.br.value = img[SFP_BR_OFF];
	D.br.applied = (D.br.value != base[SFP_BR_OFF]);
	D.br_valid = true;

	if (dev_get(0, cur, sizeof cur, 0) < 0 || memcmp(cur, img, sizeof cur) != 0) {
		int r = dev_set(0, img, 96, 0);
		if (r) slog(LOG_ERR, "%s: failed to update ACA A0h EEPROM (ret=%d)", why, r);
		else slog(LOG_NOTICE, "%s: updated ACA A0h EEPROM from sfp_eeprom config (BR=%u00 MBd)", why, (unsigned)img[SFP_BR_OFF]);
	}

	wp_sync(why);
	identity_refresh();
	D.tail_dirty = true;
	explicit_bzero(want, sizeof want);
}

static int prx_read_phys_a0(u8 *buf, u32 len, u32 off)
{
	if (prx_read_sys(PRX_PHYS_A0_PATH, buf, len, off) == 0)
		return 0;
	return prx_read_sys(PRX_PHYS_A0_ALT, buf, len, off);
}

static int prx_read_phys_a2(u8 *buf, u32 len, u32 off)
{
	if (prx_read_sys(PRX_PHYS_A2_PATH, buf, len, off) == 0)
		return 0;
	return prx_read_sys(PRX_PHYS_A2_ALT, buf, len, off);
}

static void prx_ddm_pass(void)
{
	u32 pst = 0;
	u8 b[24];

	if (prx300_ploam_state_get(&pst, NULL, NULL) == 0)
		D.ploam = pst;

	int rc = prx_read_phys_a2(b, sizeof b, 96u);
	if (rc != 0) {
		prx300_at24_ensure_bound();
		rc = prx_read_phys_a2(b, sizeof b, 96u);
	}
	if (rc == 0) {
		if (!prx_phys_a0_seeded && prx_read_phys_a0(prx_a0_factory, sizeof prx_a0_factory, 0u) == 0) {
			u8 phys_a2[96], cur_a2[40];
			prx_a0_factory_ok = true;
			prx_phys_a0_seeded = true;
			memcpy(D.a0orig, prx_a0_factory, sizeof D.a0orig);
			D.a0orig_valid = true;
			if (prx_read_phys_a2(phys_a2, sizeof phys_a2, 0u) == 0) {
				if (dev_get(1, cur_a2, sizeof cur_a2, 0u) < 0 || sfp_thresholds_zero(cur_a2))
					(void)dev_set(1, phys_a2, sizeof phys_a2, 0u);
			}
			sfp_read_thresholds(D.thr);
			prx_apply_config("at24_late_bind");
		}
		u16 al = (u16)(b[16] << 8 | b[17]);
		u16 wa = (u16)(b[20] << 8 | b[21]);
		u8 st110 = (u8)(b[14] & 0x87u);

		if (prx_hide_rx_los)
			st110 &= (u8)~0x02u;

		(void)dev_set(1, b, 10, 96);
		if (dev_masked8(1, 110, st110, 0x87u) == 0) {
			D.b110 = (u8)((D.b110 & ~0x87u) | st110);
			D.b110_valid = true;
		}
		(void)dev_set(1, b + 16, 2, 112);
		(void)dev_set(1, b + 20, 2, 116);

		for (int i = 0; i < 5; i++)
			D.ddm[i] = (u16)(b[2 * i] << 8 | b[2 * i + 1]);
		D.alarms = al;
		D.warnings = wa;
		D.ddm_valid = true;
		D.ddm_fail = 0;

		if (!D.quiet || D.print_once) {
			sfp_print_values("Realtime Values", false, D.ddm);
			if (al) OUT("Alarms:  \t0x%04X\n", al);
			if (wa) OUT("Warnings:\t0x%04X\n", wa);
			D.print_once = false;
		}
	} else {
		if (++D.ddm_fail >= DDM_FAIL_NULL)
			D.ddm_valid = false;
	}
	status_tick();
}

static int prx300_sfp_daemon(int ctl)
{
	u8 phys_a2[96], cur_a2[40];
	struct pollfd pf[1];
	u64 last_ddm;
	bool due = true;

	memset(&D, 0, sizeof D);
	D.optic = -1;
	D.onu = -1;
	D.quiet = true;
	D.run = true;
	D.vpe1.state = -1;
	D.t0 = mono_ms();
	D.pid = getpid();

	mkdir("/var/run", 0755);
	mkdir(OMNG_STATUS_DIR, 0755);

	prx300_at24_ensure_bound();
	prx_phys_a0_seeded = (prx_read_phys_a0(prx_a0_factory, sizeof prx_a0_factory, 0u) == 0);
	prx_a0_factory_ok = prx_phys_a0_seeded;
	if (!prx_a0_factory_ok && dev_get(0, prx_a0_factory, sizeof prx_a0_factory, 0u) >= 0)
		prx_a0_factory_ok = true;
	if (prx_a0_factory_ok) {
		memcpy(D.a0orig, prx_a0_factory, sizeof D.a0orig);
		D.a0orig_valid = true;
	}

	if (prx_read_phys_a2(phys_a2, sizeof phys_a2, 0u) == 0) {
		if (dev_get(1, cur_a2, sizeof cur_a2, 0u) < 0 || sfp_thresholds_zero(cur_a2))
			(void)dev_set(1, phys_a2, sizeof phys_a2, 0u);
	}

	for (int m = 0; m < 2; m++) {
		if (dev_addr_get(m, &D.addr[m]) != 0 || D.addr[m] == 0u)
			D.addr[m] = (m == 0) ? 0x50u : 0x51u;
	}
	sfp_read_thresholds(D.thr);
	D.processing_ok = (dev_processing(1) == 0);

	prx_apply_config("start");
	prx_ddm_pass();

	D.now = mono_ms();
	last_ddm = D.now;
	due = false;
	pf[0].fd = ctl;
	pf[0].events = POLLIN;
	pf[0].revents = 0;

	slog(LOG_INFO, "PRX300 SFP EEPROM monitoring started (A0@0x%02X A2@0x%02X)", D.addr[0], D.addr[1]);

	while (D.run) {
		if (due) {
			prx_ddm_pass();
			sio_reap();
			last_ddm = D.now;
			due = false;
		}
		u64 elapsed = D.now - last_ddm;
		int tmo = elapsed >= 1000u ? 0 : (int)(1000u - elapsed);
		int k = sio_poll(pf, 1, tmo);
		D.now = mono_ms();
		if (k > 0 && pf[0].revents) {
			u8 b[16];
			long nr;
			while ((nr = read(ctl, b, sizeof b)) > 0) {
				for (long i = 0; i < nr; i++) {
					if (b[i] == SIGHUP) {
						prx_apply_config("SIGHUP");
						due = true;
					} else if (b[i] == SIGUSR1) {
						D.quiet = !D.quiet;
					} else if (b[i] == SIGUSR2) {
						D.print_once = true;
						due = true;
					} else {
						D.run = false;
					}
				}
			}
			if (nr == 0)
				D.run = false;
		}
		if (D.now - last_ddm >= 1000u)
			due = true;
	}

	status_publish(true);
	dev_close_all();
	slog(LOG_INFO, "PRX300 SFP EEPROM monitoring stopped");
	return 0;
}

static u8 sat_a0_factory[256];
static bool sat_a0_factory_ok;
static bool sat_a0_factory_saved;

static int sat_dir_sync(void)
{
	int fd = open(SFP_CHIP_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	int r = fsync(fd) ? -errno : 0;
	close(fd);
	return r;
}

static bool sat_load_factory_a0(void)
{
	u8 buf[256];
	static const char *const paths[] = { SFP_CHIP_ORIGINAL, "/etc/omci-ng/factory_a0_backup.bin" };

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		int fd = open(paths[i], O_RDONLY | O_CLOEXEC);
		if (fd >= 0) {
			ssize_t n = read(fd, buf, sizeof buf);
			close(fd);
			if (n == (ssize_t)sizeof buf && buf[0] == 0x03u && buf[1] == 0x04u) {
				memcpy(sat_a0_factory, buf, sizeof sat_a0_factory);
				sat_a0_factory_ok = true;
				sat_a0_factory_saved = (i == 0);
				memcpy(D.a0orig, sat_a0_factory, sizeof D.a0orig);
				D.a0orig_valid = true;
				return true;
			}
		}
	}

	if (saturn_i2c_eeprom_read(0, 0, buf, sizeof buf) == 0 &&
	    buf[0] == 0x03u && buf[1] == 0x04u) {
		memcpy(sat_a0_factory, buf, sizeof sat_a0_factory);
		sat_a0_factory_ok = true;
		if (sfp_a0v_original(D.a0orig))
			D.a0orig_valid = true;
		else {
			memcpy(D.a0orig, sat_a0_factory, sizeof D.a0orig);
			D.a0orig_valid = true;
		}
		return true;
	}
	return false;
}

static int sat_save_factory_a0(void)
{
	struct stat st;
	if (sat_a0_factory_saved)
		return 0;
	if (!sat_a0_factory_ok)
		return -1;
	if (stat(SFP_CHIP_ORIGINAL, &st) == 0 && st.st_size == 256) {
		sat_a0_factory_saved = true;
		sfp_a0v_record(sat_a0_factory);
		return 0;
	}
	mkdir(SFP_CHIP_DIR, 0755);
	int r = io_replace_file(SFP_CHIP_ORIGINAL, sat_a0_factory, sizeof sat_a0_factory, 0600);
	if (!r)
		r = sat_dir_sync();
	if (r) {
		slog(LOG_ERR, "Saturn A0h factory backup %s could not be saved (error %d): refusing hardware EEPROM write",
		     SFP_CHIP_ORIGINAL, r);
		return r;
	}
	sat_a0_factory_saved = true;
	sfp_a0v_record(sat_a0_factory);
	slog(LOG_NOTICE, "Saturn A0h factory EEPROM backed up to %s", SFP_CHIP_ORIGINAL);
	return 0;
}

static void sat_apply_config(const char *why)
{
	u8 cur[96], img[96], base[64];
	u8 want[SFP_A0V_N][SFP_A0V_MAXLEN];
	char compat[24] = "";
	u32 refused = 0, set;
	u8 ovr = 0, want_br;
	int src;

	if (saturn_i2c_eeprom_read(0, 0, cur, sizeof cur) != 0) {
		slog(LOG_WARNING, "%s: failed to read Saturn A0h EEPROM over /dev/i2c-0", why);
		return;
	}
	if (!sat_a0_factory_ok)
		(void)sat_load_factory_a0();

	memcpy(img, sat_a0_factory_ok ? sat_a0_factory : cur, sizeof img);
	sfp_cc_fix(img, 0, NULL);
	memcpy(base, img, sizeof base);

	if (ucf_get_str("sfp_eeprom.default.a0_compat", compat, sizeof compat) == 0 && compat[0]) {
		if (str_eq(compat, "10gbase_lr") || str_eq(compat, "intel_x710")) {
			img[0x02] = 0x07u; /* LC connector */
			img[0x03] = 0x20u; /* 10GBASE-LR */
			img[0x24] = 0x00u; /* Clear extended compliance (Nokia 0x02 = 100G/25G SR rejected by X710) */
			img[0x0c] = 0x67u; /* 10300 MBd (10GBASE-R) */
		}
		if (str_eq(compat, "intel_x710")) {
			memcpy(img + 0x14, "INTEL CORP      ", 16);
			img[0x25] = 0x00u;
			img[0x26] = 0x1bu;
			img[0x27] = 0x21u;
			memcpy(img + 0x28, "FTLX1471D3BCV-IT", 16);
			img[0x3c] = 0x05u; /* 1310 nm */
			img[0x3d] = 0x1eu;
		}
	}

	memset(want, 0, sizeof want);
	set = sfp_a0v_config(want, &refused, false);
	if (set)
		(void)sfp_a0v_apply(img, want, set);

	src = sfp_br_config(&ovr, false);
	if (src == SFP_BR_SRC_OVERRIDE) {
		want_br = ovr;
		(void)sfp_br_put(img, want_br, base);
	}
	sfp_cc_fix(img, 0, NULL);

	if (memcmp(cur, img, sizeof cur) != 0) {
		if (!sat_a0_factory_ok || cur[0] != 0x03u || cur[1] != 0x04u ||
		    img[0] != 0x03u || img[1] != 0x04u) {
			slog(LOG_ERR, "%s: refusing to write Saturn A0h EEPROM (invalid SFF-8472 header)", why);
		} else if (sat_save_factory_a0() == 0) {
			int nw = saturn_i2c_a0_write(img, cur, sizeof img);
			if (nw < 0) {
				slog(LOG_ERR, "%s: failed to write Saturn A0h EEPROM (ret=%d)", why, nw);
			} else {
				memcpy(cur, img, sizeof cur);
				slog(LOG_NOTICE, "%s: updated Saturn A0h EEPROM (%d bytes written, compat=%s, BR=%u00 MBd)",
				     why, nw, compat[0] ? compat : "factory", (unsigned)cur[SFP_BR_OFF]);
			}
		}
	}

	memset(&D.br, 0, sizeof D.br);
	D.br.src = (src == SFP_BR_SRC_OVERRIDE) ? SFP_BR_SRC_OVERRIDE : SFP_BR_SRC_FACTORY;
	D.br.lane = -1;
	memcpy(D.br.base, base, sizeof D.br.base);
	D.br.value = cur[SFP_BR_OFF];
	D.br.applied = (D.br.value != base[SFP_BR_OFF]);
	D.br_valid = true;

	if (sat_a0_factory_ok) {
		memcpy(D.a0orig, sat_a0_factory, sizeof D.a0orig);
		D.a0orig_valid = true;
	}

	identity_refresh();
	D.tail_dirty = true;
	explicit_bzero(want, sizeof want);
}

static void sat_ddm_pass(void)
{
	u32 pst = 0;
	u8 b[24];

	if (saturn_ploam_state_get(&pst, NULL, NULL) == 0)
		D.ploam = pst;

	if (saturn_i2c_eeprom_read(1, 96u, b, sizeof b) == 0) {
		if (!sat_a0_factory_ok && sat_load_factory_a0()) {
			(void)sfp_read_thresholds(D.thr);
			sat_apply_config("i2c_late_ready");
		}
		for (int i = 0; i < 5; i++)
			D.ddm[i] = (u16)(b[2 * i] << 8 | b[2 * i + 1]);
		D.b110 = b[14];
		D.b110_valid = true;
		D.alarms = (u16)(b[16] << 8 | b[17]);
		D.warnings = (u16)(b[20] << 8 | b[21]);
		D.ddm_valid = true;
		D.ddm_fail = 0;

		if (!D.quiet || D.print_once) {
			sfp_print_values("Realtime Values", false, D.ddm);
			if (D.alarms) OUT("Alarms:  \t0x%04X\n", D.alarms);
			if (D.warnings) OUT("Warnings:\t0x%04X\n", D.warnings);
			D.print_once = false;
		}
	} else {
		if (++D.ddm_fail >= DDM_FAIL_NULL)
			D.ddm_valid = false;
	}
	status_tick();
}

static int saturn_sfp_daemon(int ctl)
{
	struct pollfd pf[1];
	u64 last_ddm;
	bool due = true;

	memset(&D, 0, sizeof D);
	D.optic = -1;
	D.onu = -1;
	D.quiet = true;
	D.run = true;
	D.vpe1.state = -1;
	D.t0 = mono_ms();
	D.pid = getpid();
	D.addr[0] = 0x50u;
	D.addr[1] = 0x51u;
	D.processing_ok = true;

	mkdir("/var/run", 0755);
	mkdir(OMNG_STATUS_DIR, 0755);

	(void)sat_load_factory_a0();
	(void)sfp_read_thresholds(D.thr);
	sat_apply_config("start");
	sat_ddm_pass();

	D.now = mono_ms();
	last_ddm = D.now;
	due = false;
	pf[0].fd = ctl;
	pf[0].events = POLLIN;
	pf[0].revents = 0;

	slog(LOG_INFO, "Saturn SFP EEPROM monitoring started (i2c-0 A0@0x%02X A2@0x%02X)", D.addr[0], D.addr[1]);

	while (D.run) {
		if (due) {
			sat_ddm_pass();
			sio_reap();
			last_ddm = D.now;
			due = false;
		}
		u64 elapsed = D.now - last_ddm;
		int tmo = elapsed >= 1000u ? 0 : (int)(1000u - elapsed);
		int k = sio_poll(pf, 1, tmo);
		D.now = mono_ms();
		if (k > 0 && pf[0].revents) {
			u8 b[16];
			long nr;
			while ((nr = read(ctl, b, sizeof b)) > 0) {
				for (long i = 0; i < nr; i++) {
					if (b[i] == SIGHUP) {
						sat_apply_config("SIGHUP");
						due = true;
					} else if (b[i] == SIGUSR1) {
						D.quiet = !D.quiet;
					} else if (b[i] == SIGUSR2) {
						D.print_once = true;
						due = true;
					} else {
						D.run = false;
					}
				}
			}
			if (nr == 0)
				D.run = false;
		}
		if (D.now - last_ddm >= 1000u)
			due = true;
	}

	status_publish(true);
	dev_close_all();
	slog(LOG_INFO, "Saturn SFP EEPROM monitoring stopped");
	return 0;
}

int sfp_daemon(int ctl)
{
	if (saturn_is_active())
		return saturn_sfp_daemon(ctl);
	if (prx300_is_active())
		return prx300_sfp_daemon(ctl);
	env_lock_wait_ms(ENV_LOCK_WAIT_CLI_MS);       /* W933: the start-up's env reads wait as the verbs do (the process's main set it) */
	D.quiet = true;
	D.txp_prev = 1;
	D.slope = 0x1.d79a6cp-1f;                                         /* 0.9211f  (bits 0x3f6bcd36) */
	D.offset = 0x1.18865ap+1f;                                        /* 2.1916f  (bits 0x400c432d) */
	D.run = true;
	D.vpe1.state = -1;                                                /* null until the first sample */ /*@ W652 */
	D.t0 = mono_ms();
	D.pid = getpid();
	D.allow_boot_env = allow_boot_env_read();
	/*@ W1298 §8 B2: the monitor OWNS the EEPROM's set-up — the boot's early step only does it sooner. The driver says A2h was never
	 * loaded (the early step disabled, or it ran and loaded nothing): the set-up runs HERE, where the early step's would have been
	 * — before the addresses are read and before the start's own A2h writes (a load after them would overwrite them); nothing
	 * loaded again -> processing stays off (an empty EEPROM is never served). W1307 F-A3: and FIRST — before the optic and ONU
	 * devices are opened, so a monitor that cannot open them (a driver missing or failed) has still set up what the router reads */
	bool load_ok = true;
	if (sfp_load_needed()) {
		slog(LOG_NOTICE, "the module EEPROM was not set up at boot: setting it up now");
		load_ok = sfp_eeprom_load() == 0;
		if (!load_ok)
			slog(LOG_ERR, "EEPROM processing NOT enabled: the module EEPROM could not be loaded (the router reads nothing)");
	}
	D.optic = sio_open("/dev/optic0");
	D.onu = D.optic < 0 ? -1 : sio_open("/dev/onu0");
	if (D.onu < 0) {
		/*@ W1307 R-7: the monitor cannot run (a driver missing or failed) — what the router reads is still served: processing
		 * on for a loaded EEPROM (normally enabled below, after the start's own A2h writes) */
		if (load_ok && dev_processing(1) == 0)
			slog(LOG_WARNING, "the EEPROM monitor cannot open the optic / ONU devices: EEPROM processing enabled without it");
		if (D.optic >= 0) sio_close(D.optic);
		return -1;
	}
	u32 one = 1;
	int r = dev_fio(D.optic, FIO_OPTIC_EVENT_SET, &one, 4);
	if (r) OUT("FIO_OPTIC_EVENT_SET ioctl failed, ret=%d\n", r);
	/*@ The BOSA TX off/on pulse is stock's start sequence and stock starts the daemon ONCE per boot. Under procd with
	 * respawn (D21, our image) a crash restarts us in ANY PLOAM state — O7 included, where the pulse would turn the laser
	 * predriver back on and mask the rogue IRQ enables (W545 F2, W538 H5). So: once per boot, marked in /var/run (tmpfs). */
	mkdir("/var/run", 0755);
	mkdir(OMNG_STATUS_DIR, 0755);
	int mk = open(OMNG_STATUS_DIR "/sfp_i2c.txpulse", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (mk >= 0) {
		close(mk);
		r = dev_fio(D.optic, FIO_BOSA_TX_DISABLE, 0, 0);
		if (r) OUT("%s ioctl failed, ret=%d\n", "FIO_BOSA_TX_DISABLE", r);
		r = dev_fio(D.optic, FIO_BOSA_TX_ENABLE, 0, 0);
		if (r) OUT("%s ioctl failed, ret=%d\n", "FIO_BOSA_TX_ENABLE", r);
	} else {
		slog(LOG_NOTICE, "restarted: BOSA TX left as it is (the start pulse runs once per boot)");
	}
	for (int m = 0; m < 2; m++) {
		r = dev_addr_get(m, &D.addr[m]);
		if (r) ERR("EEPROM %d addr get failed, ret=%d\n", m, r);
	}
	OUT("Start status monitoring for I2C EEPROM[%d]@0x%02X EEPROM[%d]@0x%02X\n", 0, D.addr[0], 1, D.addr[1]);  /* F17 */
	if (dev_set16(1, 110, 0x100) == 0) { D.b110 = 0x01; D.b110_valid = true; }
	dev_set16(1, 126, 0);
	dev_set8(1, 227, 0);
	dev_set8(1, 229, 0);
	/* "dyinggaspOnInitializing" (fn_4025c8): a thread in stock, started before the addr_gets; its env read makes its
	 * A2[231] write land after A2[229] (DATA: the stock ioctl log, dm_start) — run inline at that point */
	{
		int st;
		u8 v = env_dg(&st);
		if (st == ENV_UNREADABLE)                       /* F1: leave what -d yes loaded, never "absent" (0xff) */
			slog(LOG_ERR, "start: A2[231], A2[230], A2[373] and the temperature calibration are not taken "
				  "from the U-Boot environment (unreadable)");
		else if (st != 0) dev_set8(1, 231, 0xff);
		else if (v == 1) dev_set8(1, 231, 1);
		else {
			dev_set8(1, 231, 0);
			if (v) {
				const char *n1[1] = { "nDyingGaspEnable" }, *v1[1] = { "0" };
				env_set(n1, v1, 1, "daemon start", 0);
			}
		}
	}
	{
		char s[ENV_V], o[ENV_V];                   /* the snapshot env_dg just took (one env load at start) */
		sfp_snapshot_note_stored();               /* the stored sfp_snapshot, from the same read */ /*@ W1455 part EE2 */
		if (env_get("temp_slope", s, sizeof s) == 0 && env_get("temp_offset", o, sizeof o) == 0) {
			D.slope = (float)sfp_strtod(s, 0);                /* SFP-MUSL-FLOAT: musl strtod (correctly rounded) */
			D.offset = (float)sfp_strtod(o, 0);
		}
		char a[64], b[64];
		snprintf(a, sizeof a, "%f", (double)D.slope);         /* SFP-MUSL-FLOAT: musl "%f" (exact rounding) */
		snprintf(b, sizeof b, "%f", (double)D.offset);
		OUT("Start status monitoring for I2C: slope %s, offset %s\n", a, b);
	}
	{
		int a = env_is("asc0", "1"), t0 = env_is("isTod_init", "true"), t1 = env_is("is1PPS_mode", "true");
		if (a >= 0) dev_set8(1, 373, (u8)a);
		if (t0 >= 0 && t1 >= 0) dev_set8(1, 230, (u8)(t0 | t1 << 1));
	}
	env_invalidate();      /*@ r626 D4: the start-up snapshot is done with — its images are unmapped (every later read reloads) */
	int sfp[2] = { dev_sfp_fd(0), dev_sfp_fd(1) };
	sfp_read_thresholds(D.thr);
	D.processing_ok = load_ok && dev_processing(1) == 0;
	D.snap_at = D.processing_ok ? mono_ms() + SFP_SNAP_SETTLE_MS : 0;   /*@ W1455 EE2b: the start's own changes settle first */
	identity_refresh();
	D.a0orig_valid = sfp_a0v_original(D.a0orig);                     /* IO4 */
	D.thr_rest = sfp_thr_restored(&D.thr_rest_at, &D.thr_rest_stored);    /* this boot's -d yes left a marker */ /*@ D31 */
	D.br_valid = sfp_br_run(&D.br);                                    /* SFP-BR-LANE: this boot's -d yes record */ /*@ #623 */
	wp_sync("start");                                                  /*@ SFP-WP (#624) */
	sfp_chip_start(false);           /* the board's own chip: a write that did not finish is completed (or reported) */ /*@ TASKS #893 b */
	chip_start_attempt();
	sfp_chip_view_get(&D.chip);
	env_lock_wait_ms(ENV_LOCK_WAIT_LOOP_MS);                          /* F1: inside the loop a wait stalls the DDM */
	slog(LOG_INFO, "monitoring started (host boot-env writes %s)", D.allow_boot_env ? "ALLOWED" : "refused");

	/* the poll set is built once; only an EEPROM descriptor whose flags read failed leaves it until the next DDM pass */
	struct pollfd p[4];
	u32 n = 0;
	p[n].fd = D.optic; p[n].events = POLLIN; n++;
	int ix0 = -1, ix1 = -1;
	if (sfp[0] >= 0) { ix0 = (int)n; p[n].fd = sfp[0]; p[n].events = POLLIN; n++; }
	if (sfp[1] >= 0) { ix1 = (int)n; p[n].fd = sfp[1]; p[n].events = POLLIN; n++; }
	int ixs = (int)n;                                                  /* the host's control pipe (ngd_mod.h) */ /*@ W933 */
	p[n].fd = ctl; p[n].events = POLLIN; n++;
	/* Stock's cadence (fn_4029e4, DATA): a DDM pass, then select() with a fixed 1000 ms timeout, forever — one pass
	 * per second at idle, and an extra one after every wake-up. Ours: a pass after every TIMEOUT (idle: exactly
	 * stock's 1/s, and no clock read at all), after a signal (like stock's EINTR), and after an event wake-up only if
	 * >= 1 s passed since the last pass (the clock is read on wake-ups only). */
	D.now = mono_ms();
	u64 last_ddm = 0;
	bool due = true, clock_logged = false;
	while (D.run) {
		if (due) {
			u8 st[12];
			if (dev_fio(D.onu, FIO_PLOAM_STATE_GET, st, 12) == 0)
				D.ploam = (u32)st[0] << 24 | (u32)st[1] << 16 | (u32)st[2] << 8 | st[3];
			ddm_pass();
			host_reads_drain();                     /*@ W652 */
			status_tick();
			sio_reap();                             /* the detached children that exited */ /*@ TASKS #673 */
			if (ix0 >= 0) p[ix0].fd = sfp[0];       /* SFP-01: a descriptor left out after a failed read is back */
			if (ix1 >= 0) p[ix1].fd = sfp[1];
			last_ddm = D.now;
			due = false;
		}
		bool dirty = D.dirty[0] || D.dirty[1] || D.dirty[2];
		if (dirty && D.now >= D.due) {
			flush_saves("host write");
			dirty = D.dirty[0] || D.dirty[1] || D.dirty[2];     /* still pending when the env was unreadable */
		}
		int tmo = 1000;
		if (dirty) {
			u64 left = D.due > D.now ? D.due - D.now : 0;
			if (left < (u64)tmo) tmo = (int)left;
		}
		int k = sio_poll(p, n, tmo);
		if (k == 0 && tmo == 1000) { D.now += 1000; due = true; continue; }   /* idle: no clock read */
		D.now = mono_ms();
		if (mono_error() && !clock_logged) {        /* mono_ms fails closed: every deadline passes at once */
			clock_logged = true;
			slog(LOG_ERR, "monotonic clock unreadable (error %d): saves flush at once, status times are "
				  "meaningless", mono_error());
		}
		bool dev_ready = false;
		if (k > 0) {
			if (p[ixs].revents) {
				u8 b[16];
				long nr;
				while ((nr = read(ctl, b, sizeof b)) > 0)
					for (long i = 0; i < nr; i++) on_signal(b[i]);
				if (nr == 0) D.run = false;     /* the host closed the pipe: stop (flush, publish) */
				due = true;                     /* stock: select() returns EINTR and the loop runs a pass */
			}
			if (p[0].revents & (POLLIN | POLLERR | POLLHUP)) { optic_event(); dev_ready = true; }
			bool rd[2] = { ix0 >= 0 && (p[ix0].revents & (POLLIN | POLLERR | POLLHUP)),
				       ix1 >= 0 && (p[ix1].revents & (POLLIN | POLLERR | POLLHUP)) };
			if (rd[0] || rd[1]) {
				dev_ready = true;
				if (host_writes(rd)) identity_refresh();       /* F7: only when a status field can have changed */
				if (rd[0] && D.wr_bad[0]) p[ix0].fd = -1;     /* SFP-01: poll ignores it until the next pass */
				if (rd[1] && D.wr_bad[1]) p[ix1].fd = -1;
			}
		}
		if (D.now - last_ddm >= 1000) due = true;
		/* F11: stock decrements only when select() returned >= 1 ready fd (not on EINTR / a settle timeout) */
		if (D.verbose && dev_ready) D.verbose--;
	}
	/*@ D7 at the stop (W1038): the shutdown waits for it (omci_ngd.init: K05, synchronous), within NGD_MOD_STOP_MS — so the env
	 * lock is waited for SFP_STOP_LOCK_MS here, not the loop's 10 s; a save the env could not take now is said, never silent */
	env_lock_wait_ms(SFP_STOP_LOCK_MS);
	flush_saves("stop");
	/*@ W1455 part EE2b: a snapshot still waiting to settle is stored now (a reboot right after a Save & Apply must not leave the
	 * early answer the old identity) — unless the env just refused the D7 save (busy: the stop stays within its bound) */
	if (D.snap_at && D.processing_ok && !D.dirty[0] && !D.dirty[1] && !D.dirty[2])
		sfp_snapshot_sync(D.addr);
	if (D.dirty[0] || D.dirty[1] || D.dirty[2])
		slog(LOG_ERR, "stopping with an EEPROM save not stored (the U-Boot environment was busy or unreadable, or the EEPROM could not be read): %s%s%s",
		     D.dirty[0] ? "A0h " : "", D.dirty[1] ? "A2h " : "", D.dirty[2] ? "nDyingGaspEnable" : "");
	status_publish(true);
	sio_close(D.optic);
	sio_close(D.onu);
	OUT("Stop status monitoring for I2C\n");
	slog(LOG_INFO, "monitoring stopped");
	return 0;
}
