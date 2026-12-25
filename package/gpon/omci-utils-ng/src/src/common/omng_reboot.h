/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_reboot.h — how an omci-utils-ng program reboots the unit: ONE mechanism, src/common/omng_reboot.c (TASKS #543 W637,
 * 2026-10-03; it replaced W619's per-tool `reboot` + `reboot -f` fallbacks).
 *
 * THE TWO RULES IT SERVES.
 *  · CLEAN (user, 2026-09-27, W619: "the reboot must be clean, we are not vandals, we behave like gentlemen"): the reset is
 *    asked of procd with busybox `reboot` WITHOUT -f (sync + SIGTERM to init): procd runs every K script (omci_ngd's at K05 —
 *    synchronous since W1038: it returns once the EEPROM monitor has flushed its pending env saves and the daemon exited, <= 13 s —
 *    the logger's flush, config_onu's stop, the network stop, the unmount), SIGTERMs and SIGKILLs every process, then calls reboot(2).
 *  · IT MUST HAPPEN (TASKS #543): on this board a plain `reboot` has twice left the unit up (CLAUDE.md, "The reset must be
 *    sysrq-b, NOT reboot" — measured on STOCK, 2026-09-07). So the sequence, run by a DETACHED process (fork, setsid, every fd
 *    closed, stdio on /dev/null) that outlives its caller:
 *      1. [delay_s]  sleep (config_onu's "Reboot Once", gpon.onu.rebootwait)
 *      2. log        "<who>: rebooting (<why>)" to syslog — the caller has already written any persistent cause (the U-Boot
 *                    env `rebootcause` 1/2/4 of the monitor) BEFORE it called this: every reason write precedes the reset
 *     2b. kmsg       "omci-ng: reboot requested by <who>: <why>" to /dev/kmsg (priority notice): the one line that
 *                    survives the reboot (pstore keeps the previous boot's console; the logger's BUILD.txt carries it, and
 *                    tester_report.py names the requester from it) — TASKS #661
 *     2c. leave      omng_line_leave_dev(OMNG_LINE_REBOOT) — the ONE deliberate leave of the PON line (omng_line.h, TASKS #672
 *                    (3), #688) with the persona's Dying_Gasp decision as omcid publishes it (persona.json, the row
 *                    dying_gasp of persona.cells[]; no decision = on, its reason one syslog line): on, in O5, Dying_Gasp x3, ~1 s, then the line off, and a second kernel-log line
 *                    "omci-ng: before the reboot: <outcome>, the PON line <state>"; off (persona ma5671a_own) it does nothing,
 *                    as 7.5.1 (the reset stops the light)
 *      3. sync
 *      4. stop procd's watchdog feeding: `ubus -t 5 call system watchdog '{"stop":true}'` — procd closes /dev/watchdog
 *         WITHOUT the magic 'V' (procd watchdog.c), lantiq_wdt has WDIOF_MAGICCLOSE and no max_hw_heartbeat, so the SoC
 *         watchdog keeps counting and resets the board at most procd's timeout (30 s) after its last feed, whatever
 *         happens next. A ubus failure or an "offline" watchdog is logged, never a reason to stop.
 *      5. `reboot` (clean, as above)
 *      6. sleep OMNG_REBOOT_SYSRQ_AFTER_S. procd's halt stage SIGTERMs/SIGKILLs this process, so it survives the wait only
 *         when the shutdown never reached halt.
 *      7. sync, then 'b' to /proc/sysrq-trigger (works whatever kernel.sysrq says: the trigger file passes check_mask=false)
 *    The earliest of procd's reboot(2), sysrq-b and the hardware watchdog wins.
 *  ⚠ THE CAUSE U-BOOT REPORTS (W632, luci.gpon REBOOTCAUSE block): falcon's machine_restart writes the 'LTQ' magic and resets
 *    THROUGH the watchdog — procd's reboot(2) and sysrq-b both go through it, so both read "Software" (+ the monitor's reason).
 *    Only a watchdog TIMEOUT (no magic) reads "Watchdog": that is why sysrq-b comes at 20 s, before the earliest timeout
 *    (procd feeds every 5 s, timeout 30 s => 25-30 s after step 4). The price: a clean shutdown whose K scripts take longer
 *    than 20 s is cut by sysrq-b (W619 allowed 300 s; the hardware bound of the watchdog stop is 25-30 s anyway).
 *
 * Users: monitor (reboot_now: not-O5 / FIFO overflow / COP / LOS restore-defaults / omcid stuck), config_onu (`reboot`,
 * "Reboot Once"), unit_env (`reset --go --reboot`), and the applet `omng reboot_unit` (luci.gpon's `reboot` method, omcid's
 * OLT-requested reboot, watchcat's reboot_now, and the EEPROM monitor's A2[229] = 1 command — stock: kill(1, SIGTERM) — which
 * runs on a thread of omci_ngd and so spawns the applet instead of forking the daemon, TASKS #673). Every `why` is
 * plain words: it is the kernel-log line of step 2b (TASKS #661). Tests: `make test-reboot` (the sequence with every primitive
 * stubbed + mutants) and each caller's own sandbox. */
#ifndef OMNG_REBOOT_H
#define OMNG_REBOOT_H

#include "base/base.h"

#define OMNG_REBOOT_SYSRQ_AFTER_S 20u    /* step 6: before the hardware's 25-30 s, so a forced reset still reads "Software" */
#define OMNG_REBOOT_GOODBYE_S 2u         /* step 7: the driver takes a second at most; 20 + 2 stays before the hardware's 25-30 */
#define OMNG_REBOOT_UBUS_TIMEOUT_S 5u    /* step 4: `ubus -t 5`; a hung procd must not hold up the reset */
#define OMNG_REBOOT_RETRY_AFTER_S 300u   /* monitor only: the unit is still up this long after the start -> run it again */

/* Start the sequence in a detached process and return at once. 0 = started (it outlives the caller), < 0 = -errno (fork
 * failed: the caller may run omng_reboot_run itself). tick_ms = the length of one second of the sequence's OWN waits (the
 * delay, the sysrq-b grace; 1000 everywhere but the monitor's fast sandbox clock and the reboot tests); the bounds on the
 * programs it runs (ubus, reboot) are wall-clock whatever tick_ms says. who / why are copied (short texts: the tool
 * and the reason, for the log). */ /*@ W808 */
int omng_reboot_start(const char *who, const char *why, u32 delay_s, u32 tick_ms);

/* The same sequence in THIS process. Returns only when every step failed to reset the unit (the caller decides what then). */
void omng_reboot_run(const char *who, const char *why, u32 delay_s, u32 tick_ms);

#endif
