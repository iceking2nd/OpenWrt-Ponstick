/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_env.h — THE U-Boot environment access of every omci-utils-ng program, and THE MTD write guard (r626 D4, W715 P3).
 *
 * WHY ONE MODULE. Before r626 four programs opened the env four ways (config_onu co_sys.c, sfp_i2c sfp_env.c, monitor,
 * goi_decode: three kept 2-3 x 128 KiB of static images, sfp_i2c for its whole life), and the rule that keeps mtd1 — this
 * unit's ONLY goi_config — from being written by a stray copy existed twice (co_sys.c, sfp_env.c), with two `/proc/self/exe`
 * checks and two /proc/mtd parsers. A safety rule in two copies drifts. Here it is once (and its /proc/mtd read is lib/mtd's
 * mtd_name_of, the one parser of every program since W908).
 *
 * 1. THE MTD WRITE GUARD — omng_mtd_guard_dev(): a CHARACTER-DEVICE env is written only when ALL hold:
 *      (a) the program's single compile-time switch is on (CONFIG_ONU_MTD_WRITE / SFP_I2C_MTD_WRITE / MONITOR_MTD_WRITE /
 *          OCAL_MTD_WRITE / …; 0 in every sandbox and test build). It is the switch of the process that RUNS the guard: a
 *          program whose write runs in a child of the INSTALLED program (config_onu's `sfp_i2c -s`, the monitor's
 *          `--env-write`) runs 7. before it starts the child, or its own switch would protect nothing;
 *      (b) this process RUNS AS the installed program: /proc/self/exe IS OMNG_PROGRAM_PATH exactly (W487 F2: a suffix
 *          match let an install-tree copy under /tmp through). A caller may accept "<path> (deleted)" — the running
 *          daemon after an in-place replace of that file (sfp_i2c, the monitor, ocal) — or not (config_onu: refused);
 *      (c) the path is /dev/mtdN and /proc/mtd names that mtdN "uboot_env" (both images: DATA, stock dmesg + our DTS).
 *    A regular file (tests, sandboxes) is always allowed. An accident guard, not a security boundary. The CALLER logs the
 *    refusal in its own words (the texts are part of its tests and of the stock-vs-ours differential).
 *
 * 2. OPEN / LOCK / BUFFERS — omng_uenv_open(): both copies read into MAPPED buffers (mmap on open, munmap on
 *    omng_uenv_release: nothing stays resident between uses), /var/lock created as the boot scripts do, and the lock
 *    either taken by uenv itself (its fixed 10-s bound: config_onu, monitor, goi_decode, ocal) or HERE with the caller's
 *    bound and a notice when it has to wait (sfp_i2c: 60 s for the verbs, 10 s inside the daemon loop — W488 F1).
 *
 * 6. THE WRITE SEQUENCE — omng_uenv_write() (W1363, TASKS #792 X2/X3), below: on an env the caller holds open and locked,
 *    the credential guard, the simulation, the tripwire, the MTD guard (1.) and the envsafe verdict + write (3.) — ONE copy
 *    for config_onu, sfp_i2c, the monitor (in its own `--env-write` child, so its loop never waits on an erase, after the
 *    monitor itself passed 7.) and ocal, each of which words its own log lines from the result. A per-key "keep a stored
 *    MAC" condition is decided HERE, on this read, under this lock (W1368: the restore's and factoryreset's ethaddr), and
 *    the result says which of three things happened (omng_uenv_wr_outcome). Until W1363 config_onu (co_sys.c env_set) and sfp_i2c
 *    (sfp_env.c env_update) each carried the sequence, so a fix to the guard or the tripwire had to be made twice, and the
 *    monitor and ocal spawned uboot-tools' fw_setenv outside it. Every step is
 *    tested, each with its mutant: `make test-common-envwrite` (envwrite_test.py — the only test that can make the tripwire
 *    fire: envwrite_prog wraps uenv_set to change a variable outside the batch).
 *
 * PURE part (the text rules of the guard) is static inline: host tests include this header as is. */
#ifndef OMNG_ENV_H
#define OMNG_ENV_H

#include "base/base.h"
#include "omng_paths.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include "omng_paths.h"
#include "omng_envsafe.h"
#include "mtd/mtd.h"
#include "parse/parse.h"

/* exe == want exactly; with accept_deleted also "want (deleted)" (*deleted then true). PURE. */
static inline bool omng_exe_is(const char *exe, const char *want, bool accept_deleted, bool *deleted)
{
	static const char del[] = " (deleted)";
	u32 i = 0;
	*deleted = false;
	while (want[i] && exe[i] == want[i]) i++;
	if (want[i]) return false;
	if (!exe[i]) return true;
	if (!accept_deleted) return false;
	for (u32 k = 0; del[k]; k++) if (exe[i + k] != del[k]) return false;
	if (exe[i + sizeof del - 1]) return false;
	*deleted = true;
	return true;
}

#if defined(__mips__)
#include "uenv/uenv.h"

/* the guard's verdict for ONE env device (the caller words the refusal) */
enum omng_mtd_verdict { OMNG_MTD_OK, OMNG_MTD_SWITCH, OMNG_MTD_EXE, OMNG_MTD_NOTMTD, OMNG_MTD_NAME };
/* path / is_chr: the device as uenv examined it (or as a child's open would see it); write_switch: the program's
 * compile-time MTD switch; accept_deleted: see (b); *deleted (may be NULL): the exe matched as "(deleted)". */
int omng_mtd_guard_dev(const char *path, bool is_chr, bool write_switch, bool accept_deleted, bool *deleted);
/*@ the same three conditions for an mtd /proc/mtd must name `want` (W844, TASKS #637: `omng unit_env reset` erases "rootfs_data" in
 * preinit and, asked, the free slot "image0" / "image1"; omng_mtd_guard_dev is this with "uboot_env") */
int omng_mtd_guard_named(const char *path, bool is_chr, bool write_switch, bool accept_deleted, bool *deleted, const char *want);

struct omng_uenv {
	struct uenv e;     /* the env, valid after a successful omng_uenv_open until omng_uenv_release */
	u8 *mem;              /* the mapped images: copy 0, copy 1 [, the work image of a writer] */
	u32 len;
	int lockfd;           /* the lock taken HERE (lock_ms != OMNG_UENV_RT_LOCK) while own_lock */
	bool own_lock;
	bool locked;          /* opened and not yet unlocked (the lock is held) */
};
#define OMNG_UENV_RT_LOCK 0xffffffffu   /* lock_ms: uenv takes the lock itself (its fixed 10-s bound) */
/*@ TASKS #732 (W1147): a lock taken HERE (a bounded lock_ms) that another process holds is waited for SILENTLY this long first:
 * a reader holds the lock only while it reads both copies — DATA: a whole fw_printenv process lived 71 ms on the busy live unit
 * (port_scoping/ISSUE_LIVE_PON_DROPS_R660.md step 8, fork .588 -> exit .659), the logger's fw_printenv + uci show learn takes
 * ~40 ms on the spare (W819) — so a wait shorter than this is the lock protocol working, as fw_printenv itself waits without a
 * word. Past it a NOTICE names the holder (pid and name, from /proc/locks) and the wait goes on to lock_ms; when lock_ms runs
 * out a WARNING names it again. (Until W1147 the notice fired on ANY contention, a millisecond one included.) */
#define OMNG_UENV_LOCK_NOTICE_MS 1000u
/* Open the env: cfg / lock NULL = /etc/fw_env.config, /var/lock/fw_printenv.lock; uenv_flags = UENV_*; writer = also
 * map the work image (uenv_setvars needs it). A mapping x already holds is reused (same address); otherwise one is
 * made. Returns 0 (the lock is held) or -errno with nothing locked (the mapping is kept until omng_uenv_release).
 * `tag` (may be NULL) names the program in the "waiting for the lock" notice of a lock taken here (OMNG_UENV_LOCK_NOTICE_MS). */
int omng_uenv_open(struct omng_uenv *x, const char *cfg, const char *lock, u32 uenv_flags, bool writer, u32 lock_ms,
		  const char *tag);
/* uenv_close + the lock released; the images stay readable (a snapshot) until omng_uenv_release */
void omng_uenv_unlock(struct omng_uenv *x);
/* unlock if needed, unmap; x is then closed (omng_uenv_open may reuse it). Safe on a closed or zeroed x. */
void omng_uenv_release(struct omng_uenv *x);
static inline bool omng_uenv_mapped(const struct omng_uenv *x) { return x->mem != NULL; }

/*@ 3. IS IT SAFE TO WRITE (2026-10-17, omng_envsafe.h): the env x holds open is the one U-Boot boots from, at the place
 *    /etc/fw_env.config says. OMNG_ENVSAFE_OK or the reason (why: one sentence for the log). x must be open (locked). The
 *    absolute offset of a /dev/mtdN copy is /sys/class/mtd/mtdN/offset (decimal; Linux mtdpart.c offset_show) + its config
 *    offset; a regular file has none (test builds with -DOMNG_ENVSAFE_TEST_HOOKS: $OMNG_ENVSAFE_FILE_BASE, hex). */
int omng_uenv_safety(const struct omng_uenv *x, char *why, u32 cap);
/* uenv_setvars behind the verdict: a batch that changes nothing returns 0 unwritten as before (no refusal, no log, so an
 *    every-boot no-op stays silent); one that would write is refused with -EPROTO, nothing written, why filled, when the
 *    verdict is not OK. Every omci-utils-ng writer calls this instead of uenv_setvars — config_onu, sfp_i2c, the monitor and
 *    ocal through omng_uenv_write below; unit_env, flash_map and flash_test directly. */
int omng_uenv_setvars(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, bool *written,
		      char *why, u32 cap);
/*@ uenv_setimage behind the same verdict (W846, TASKS #638: the env rebuild writes a whole new area, one copy at a time): refused
 *    with -EPROTO, nothing written, why filled, whenever it would write and the verdict is not OK; the hook below runs after a
 *    write like omng_uenv_setvars'. */
int omng_uenv_setimage(struct omng_uenv *x, const u8 *data, u32 dlen, bool force, bool *written, char *why, u32 cap);
/* 4. AFTER A WRITE: when omng_uenv_setvars has written a new image (*written true), it calls this hook with x
 * still open and locked and x->e's current copy = the image just written. NULL (the default) = nothing. /usr/sbin/omng
 * installs omng_unitsnap_after_write (src/common/omng_unitsnap.h: the unit snapshot's write-through) for every applet, so
 * every env writer of the program keeps /etc/omci-ng/unit_env.snapshot current; a standalone test build has no hook unless
 * it installs one. The hook must not reopen the env (the lock is held) and cannot fail the write. */ /*@ W841, TASKS #639 */
extern void (*omng_env_written_hook)(struct omng_uenv *x);
/*@ The boot-time check: `config_onu init` runs it once per boot, before the first env writer of the boot (config_onu.c). It
 *    reads the env READ-ONLY and, unless the verdict is OK, writes `flag` (NULL = OMNG_ENV_UNSAFE_FLAG) with "<verdict>: <why>"
 *    and logs ONE err line naming `tag`; on OK removes `flag`. The flag is a published verdict for a person: no program reads it
 *    (every writer of ours asks omng_uenv_safety itself; uboot-tools' fw_setenv refuses on its own — its patch 110). Returns
 *    OMNG_ENVSAFE_*. */
/* 5. PREINIT: the env config to open before the overlay holds /etc/fw_env.config — NULL (it exists) or tmpcfg, written
 * on the mtd /proc/mtd names "uboot_env" with the copies its SIZE holds (omng_envsafe_copies: the pair, or one copy), or
 * removed when there is none (omng_env.c; unit_env's reset and flash_map's preinit). */ /*@ W950 */
const char *omng_uenv_preinit_cfg(const char *tmpcfg);
#define OMNG_ENV_UNSAFE_FLAG "/var/run/omci-ng/uboot_env_unsafe"
/* 8. A WRITE THAT FAILED IS REMEMBERED UNTIL THE NEXT START. lib/uenv has then erased and written the copy three times; every later
 *    writer of the same start would do the same to the same block (the copy in use never changes when a write fails), one after
 *    the other. So omng_uenv_setvars and omng_uenv_setimage note a failure in OMNG_ENV_FAILED_PATH (tmpfs) — one line "error
 *    <code> copy <0|1> uptime_s <n>" — and a write that succeeds removes it; while it is there omng_uenv_write refuses
 *    (UNSAFE, -EIO, why) before anything is erased. A resync that failed (uenv.h `resync`: one try, no value changed) is not
 *    noted: a writer with something to store still has its three tries. The owner's own action has the flash tried again: config_onu's verbs that
 *    carry one out (and its calibration import) and the EEPROM page's reload call omng_env_failed_forget first, and the programs whose whole purpose is such a
 *    write (unit_env, flash_map) do not go through omng_uenv_write. */
#define OMNG_ENV_FAILED_PATH "/var/run/omci-ng/uboot_env_failed"
void omng_env_failed_forget(void);
/* 9. AFTER EVERY WRITE THAT REACHED THE FLASH, failed or not: this hook, x still open and locked (x->e's resync / tries / erase_ms
 *    are that write's); and once at each start from the boot-time check (4.), which only read: x->e.touched false, or x NULL when
 *    the environment cannot be read (r = why). NULL (the default) = nothing; /usr/sbin/omng installs omng_envdoc_note (omng_envdoc.h: the status document
 *    and the log line). It must not reopen the env. */
extern void (*omng_env_doc_hook)(const struct omng_uenv *x, int r, bool written);
int omng_env_boot_check(const char *flag, const char *tag);

/*@ 6. THE WRITE SEQUENCE (W1363, TASKS #792 X2/X3). x: opened by the caller with omng_uenv_open(..., writer = true, ...) and still
 *    LOCKED (UENV_SYNC_COPIES among its flags = config_onu's co_env_set_sync: uboot-tools' fw_env.c dirty rule as well — a batch
 *    that changes nothing still writes when the two copies' data differ or one copy's CRC is bad). values[i] "" deletes; never
 *    NULL. On return x is STILL open and locked whatever happened (the caller counts / logs under the lock, then
 *    omng_uenv_unlock or omng_uenv_release); after a write x->e's current copy is the image written (as for the hook, 4.).
 *    THE STEPS, in order (the first that refuses ends the call; nothing is ever written by a refused call):
 *      batch     the keys `same` (may be NULL) calls equivalent to their STORED value — under this lock, on this read — are
 *                dropped; `same` may hand back the value to write instead, built from the stored one (sfp_i2c, W862). The
 *                batch left is idx[0..nb) / val[] / chg[] (chg: the value differs from the stored one). More than
 *                OMNG_UENV_WR_MAX keys: refused (FIT, -E2BIG);
 *      GUARD     omng_envguard.h: a batch that would DELETE a present nPassword / nSerial / goi_config / ethaddr is refused whole
 *                (-EPERM; at = its place in the batch). pw_clear arms the one exception (nPassword's delete) — config_onu's
 *                co_env_set_pw_clear only (W1036);
 *      FIT       the batch simulated on the work image (uenv_set: fw_env_write's rules) — an error refuses (its code);
 *                no change (and no resync due under UENV_SYNC_COPIES): return 0, nothing written, no further step;
 *      TRIPWIRE  every variable OUTSIDE the batch must read back byte-identical from the simulated image (-EIO; var = its
 *                name) — the variables IN it are the guard's;
 *      MTD       1.'s guard on every configured copy with the program's switch and accept_deleted (-EPERM; mtd_verdict and
 *                mtd_path say which; exe_deleted = the exe matched as "(deleted)", whatever the verdict);
 *      UNSAFE    omng_uenv_setvars refused: 3.'s verdict is not OK (-EPROTO; why = its sentence);
 *      REFUSED   uenv refused before the media was touched (lib/uenv `touched` false: `.flags` in the env, overlapping copies,
 *                a copy that cannot be opened for writing or is no longer the object read, -ESTALE; its code) — and a call
 *                on an env not opened as a writer (-EINVAL);
 *      WRITE     omng_uenv_setvars FAILED after touching the media (its code; uenv's contract says which copy both readers
 *                use — the old one unless written says otherwise).
 *    keep_mac (W1368): bit i = names[i] is in the batch only when its STORED value is not a MAC (omng_env_is_mac) — "keep this
 *    unit's ethaddr", decided on THIS read under THIS lock, so no other writer can change it between the decision and the
 *    write, and an env that cannot be read is no decision at all (the open fails: nothing is written); kept = the bits kept.
 *    Returns 0 (written = whether the env was written) or the refusal's / failure's negative code; step says which and
 *    omng_uenv_wr_outcome() which of the three things happened. */
#define OMNG_UENV_WR_MAX 32u               /* config_onu's largest batch is the U-Boot page's (CU_MAXCH 20) */
enum omng_uenv_wr_step { OMNG_UENV_WR_OK, OMNG_UENV_WR_GUARD, OMNG_UENV_WR_FIT, OMNG_UENV_WR_TRIPWIRE, OMNG_UENV_WR_MTD,
			 OMNG_UENV_WR_UNSAFE, OMNG_UENV_WR_WRITE, OMNG_UENV_WR_REFUSED };
/* THE classification of a write's result — every caller counts from it: OK = written, or nothing to write; REFUSED =
 * nothing was written and the media was not touched (every step but WRITE); FAILED = the media may have been touched (WRITE:
 * an erase may have happened — the one kind a "write failures" counter counts) */ /*@ W1368 */
enum omng_uenv_wr_outcome { OMNG_UENV_OUT_OK, OMNG_UENV_OUT_REFUSED, OMNG_UENV_OUT_FAILED };
static inline int omng_uenv_wr_outcome_of(int step)
{
	return step == OMNG_UENV_WR_OK ? OMNG_UENV_OUT_OK : step == OMNG_UENV_WR_WRITE ? OMNG_UENV_OUT_FAILED
	       : OMNG_UENV_OUT_REFUSED;
}
/*@ a stored value that parses as a MAC (lib/parse parse_mac — the rule both resets used before W1368: per-unit factory data is
 * never destroyed, so any parseable MAC is this unit's and is kept) */
static inline bool omng_env_is_mac(const char *v)
{
	u8 m[6];
	return v && parse_mac(v, m) == 0;
}
typedef bool (*omng_uenv_same_fn)(u32 i, const char *stored, void *ctx, const char **value);
struct omng_uenv_wr {
	/* in */
	bool mtd_switch;                    /* the program's compile-time MTD switch (1. (a)) */
	bool accept_deleted;                /* 1. (b): a long-running daemon (sfp_i2c, the monitor, ocal) accepts "(deleted)" */
	bool pw_clear;                      /* the guard's one exception armed (config_onu's PLOAM password clear only) */
	u32 keep_mac;                       /* bit i: names[i] only where its stored value is not a MAC (above) */
	omng_uenv_same_fn same;             /* NULL = every key is in the batch */
	void *ctx;
	/* out */
	int step;                           /* enum omng_uenv_wr_step */
	bool written;
	u32 kept;                           /* the keep_mac bits whose stored MAC was kept (out of the batch) */
	u32 nb, at;                         /* the batch's size; GUARD: the refused key's place in it */
	u32 idx[OMNG_UENV_WR_MAX];          /* the batch: indices into the caller's names[] */
	const char *val[OMNG_UENV_WR_MAX];  /* the value written for each */
	bool chg[OMNG_UENV_WR_MAX];         /* it differs from the stored value (filled up to GUARD's refusal) */
	char var[128];                      /* TRIPWIRE: the variable that would change */
	int mtd_verdict;                    /* MTD: enum omng_mtd_verdict */
	const char *mtd_path;               /* MTD: the copy refused (x's config) */
	bool exe_deleted;
	char why[160];                      /* UNSAFE */
};
int omng_uenv_write(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, struct omng_uenv_wr *w);
static inline int omng_uenv_wr_outcome(const struct omng_uenv_wr *w) { return omng_uenv_wr_outcome_of(w->step); }

/*@ 7. A CHILD THAT WRITES THE ENV (W489 F-01 — config_onu's child_env_guard until W1368; W1368: the monitor's `--env-write`
 *    too). Such a child is the INSTALLED program (an absolute path), whose own guard (1.) passes on the unit whatever process
 *    started it — so the guard must run in the PARENT, the program that decides to write, with ITS switch and its
 *    accept_deleted, before the child starts: a copy that may not write mtd1 (a test build, a copy under /tmp) must not reach
 *    it through the child. Every device /etc/fw_env.config names (the file the child's open reads) is stat()ed as the child's
 *    open would see it (symlinks followed) and run through 1.; a device that does not exist cannot be opened by the child
 *    (allowed). An unreadable or unparsable config is allowed only with the switch on and this process running as the
 *    installed program: nothing then proves the env is not on an MTD. Returns OMNG_MTD_OK or the verdict; path (cap bytes,
 *    may be NULL) = the refused device, "" when the config could not be read. No log: the caller words the refusal and
 *    starts no child. */
int omng_env_child_guard(bool write_switch, bool accept_deleted, char *path, u32 cap);
#endif

#endif
