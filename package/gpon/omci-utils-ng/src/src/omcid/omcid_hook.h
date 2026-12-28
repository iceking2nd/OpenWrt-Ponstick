/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_hook.h — OUR omcid's OMCI hook (TASKS #632 step 3, W830): what lib_hook (src/omci_io/, deleted) was in our omcid since
 * TASKS #608, now omcid's own code — src/omcid/omcid_hook.c (PURE: the routing, the record points, the
 * OMCI counters), src/omcid/omcid_sys_hook.c (omio_init) and src/omcid/omcid_sys_crash.c (the crash fail-fast and the start-time
 * PON-line cycle, V13 (a)). omcid_api.c's dev_ioctl hands omio_hook() exactly the two OMCI ids; omcid_main.c calls omio_init()
 * at the top of main. The names keep their omio_ prefix.
 * The bytes the hook sees are the 12-byte exchange {s32 error; u32 length; void *p_data} omcid passes to the driver.
 * Moved verbatim from src/omci_io/omio_hook.h (+ the P0 event record, omio.h's struct omio_event); lib_hook.so's half of the
 * text — the .so build and its ioctl() export — is gone with the library.
 */
#ifndef OMCID_HOOK_H
#define OMCID_HOOK_H

#include "base/base.h"
#include "omci_wire.h"

/* the two OMCI ids (= omio.h OMIO_IOC_SEND / OMIO_IOC_EVENT, asserted in omio_entry.c; = omcid.h OMCID_IOC_OMCI_SEND /
 * OMCID_IOC_EVENT_FIFO, asserted in omcid_api.c) */
#define OMIO_HOOK_SEND  0x87c00424u   /* FIO_GPE_OMCI_SEND: the upstream message, before the driver */
#define OMIO_HOOK_EVENT 0x400802c8u   /* FIO_ONU_EVENT_FIFO: the downstream element, after the driver */

/* THE routing rule. OMIO_HOOK_BYPASS(req): the request goes straight to the driver; omio_hook_id(req): it goes through the
 * hook. */
#define OMIO_HOOK_BYPASS(req) ((req) != OMIO_HOOK_SEND && (req) != OMIO_HOOK_EVENT)
static inline __attribute__((always_inline)) bool omio_hook_id(u32 req)
{
	return !OMIO_HOOK_BYPASS(req);
}

/* the driver behind the hook: the kernel's ioctl with the caller's return convention (omcid: 0 / -errno). The hook only ever
 * tests the sign of what it returns, and returns it unchanged. */
typedef int (*omio_next_fn)(int fd, unsigned long request, void *arg);

/*@ omcid's start (omcid_sys_hook.c): the crash fail-fast (the PON-line cycle after a crash or a restart is omio_start_cycle,
 * after the options — TASKS #620), then omio_hook_init. Call it once, before the first OMCI ioctl. */
void omio_init(void);
/* the pure half's start (omcid_hook.c): the OMCI counters count this process (attaches 1) */
void omio_hook_init(void);
/*@ one OMCI ioctl through the hook. req MUST be an omio_hook_id(); arg = the exchange the program hands the driver; next issues
 * the real ioctl. Returns next's value, or 0 for a message the hook kept from the driver (a dropped notification). The answer
 * to an injected `rmr` frame never gets here since TASKS #632 N2.4: omcid holds it (omcid_core.c,
 * OMCID-FIX(rmr injection answers held)) and records it (omio_inproc_record_held). */
int omio_hook(int fd, u32 req, void *arg, omio_next_fn next);
/* the start-time PON-line cycle of OUR omcid (omcid_sys_crash.c omio_start_cycle): called by omcid's main after its
 * options, before it opens a device. *crashed = a crash marker was consumed. The result: */ /*@ TASKS #620 */
enum { OMIO_START_FIRST = 0,         /* the boot's first omcid (no status document, no crash): nothing done */
       OMIO_START_CYCLED = 1,        /* the line was enabled: switched off, 200 ms, on — the ONU re-registers */
       OMIO_START_NOT_ENABLED,       /* left alone (omci_api_start enables it) */
       OMIO_START_UNREADABLE,        /* its state cannot be read: left alone */
       OMIO_START_NOT_OFF,           /* it could not be switched off: no re-registration */
       OMIO_START_NOT_ON,            /* switching it back on FAILED: the ONU is off the PON */
       OMIO_START_NO_DEV,            /* /dev/onu0 cannot be opened */
       OMIO_START_NO_MEM,
       OMIO_START_MARKER_STUCK };    /* a crash marker that cannot be consumed: the line left alone (logged) */
int omio_start_cycle(bool *crashed);

/*@ TASKS #632 N1.0 (OUR omcid's ubus API, DESIGN_N1_UBUS_API §2.4 / §2.2 / §3.2).
 * omio_inproc_tap_on / omio_inproc_tap — the "omcid.omci" event stream: DEFINED BY OMCID (src/omcid/omcid_ubusapi.c); the
 *   recording calls them at its record points (the message as recorded: received, sent, held back), whether or not recording
 *   is on, AS IT WAS, credentials included (D38, W815: nothing on the unit masks; until W815 the credential rule's bytes
 *   were zeroed here and a `secret` flag passed along). n = the record's number (its seq - 1) when the log recorded it, else
 *   -1. TASKS #632 N2.6: the caller is omcid's log writer (omcid_sys_log.c omio_record), no longer this hook.
 * omio_inproc_record_held — an rmr injection's held answer (omcid_core.c core_send -> g_held: never transmitted) into the
 *   recording, DROPPED | INTERNAL. (TASKS #658, W906 D3 / W907: omio_inproc_policy — policy.list's hit counters — and
 *   omio_pol_preview — ubus simulate's P2 — went with the methods that read them.) */
bool omio_inproc_tap_on(void);
void omio_inproc_tap(u32 dir, const u8 *m, u32 len, u32 flags, s32 n);
void omio_inproc_record_held(const u8 *msg, u32 len);
void omio_prx300_recv(const u8 *msg, u32 len);
void omio_prx300_send(int rc, const u8 *msg, u32 len);
/*@ TASKS #632 (W832): omcid's OMCI counters (src/common/omci_counters.h) — a struct in THIS process's memory, counted
 * by the hook at the two OMCI ioctls; no file (lib_hook's stats page /var/run/omci-ng/stats until W832).
 *   omio_counters          read-only view (never NULL): omci_stats.json (omcid_sys_stats.c) and the detectors' seed
 *                          (omcid_sys_detect.c)
 *   omio_counters_clock    omcid's loop sets the counters' clock word once per pass (CLOCK_MONOTONIC ms; the stamps are its
 *                          seconds — the hook reads no clock per message); the first call also stamps created_s
 *   omio_counters_restore  at omcid's start: ADD what the previous omcid of this boot counted (omcid_sys_stats.c reads it back
 *                          from its document) — counters summed, attaches + its count, created_s the earlier, a *_last_s the
 *                          later, the error ring taken only while this omcid has written none */
struct omio_stats;
const struct omio_stats *omio_counters(void);
void omio_counters_clock(u64 now_ms);
void omio_counters_restore(const struct omio_stats *prev);
/* the rule omio_counters_restore applies, on any two structs (hook_test pins it): *c += *p as described above */
void omio_counters_add(struct omio_stats *c, const struct omio_stats *p);

/*@ ---- what the hook hands on: the OWNER defines these (OUR omcid; each sandbox its own) ----
 * TASKS #632 N2.6 (DESIGN_N2 §2.11): the OMCI recording — OUR omcid's own log (src/omcid/omcid_sys_log.c, src/common/omci_log.h;
 * the hook test keeps its own). The hook calls it at each record point: dir (OMIO_DIR_*),
 * flags (OMIO_TRF_DROPPED | INTERNAL for an answer omcid held; 0 otherwise — CHANGED and a before-image went with the policy
 * stage, TASKS #672, W1011), the message m[0..len) as received / as sent. Returns the record's seq (1, 2, …) or 0 (not recorded). */
u32 omio_record(u32 dir, u32 flags, const u8 *m, u32 len);
/*@ TASKS #632 step 3: the owner's own count of a message for omcid.json `omci` (the monitor's liveness signal): every downstream
 * frame and every accepted upstream message, and an upstream message the driver refused (OUR omcid: omcid_ubusapi.c) */
void omcid_api_omci_count(u32 dir, const u8 *m, u32 len);
void omcid_api_omci_send_failed(void);


#endif
