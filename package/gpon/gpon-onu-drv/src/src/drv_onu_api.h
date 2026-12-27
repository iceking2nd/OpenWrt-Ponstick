/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_onu_api_h
#define _drv_onu_api_h

/** \defgroup ONU_MAPI_REFERENCE_INTERNAL Management API Reference - Internals
   @{
*/

/** \defgroup ONU_COMMON_INTERNAL Common Driver Interface

   This chapter describes the generic part of the internal driver interface.

   @{
*/

/* exclude some parts from SWIG generation */
#ifndef SWIG

#if defined(LINUX) && defined(__KERNEL__)
#include <linux/seq_file.h>
/* struct onu_control now has an onu_sema_t MEMBER (cnt_lock), so the complete
   struct semaphore type has to be visible here, not just in the TUs that happen to
   include <linux/semaphore.h> before us. */ /*@ #124 */
#include <linux/semaphore.h>
#endif

#ifdef HAVE_CONFIG_H
#include "drv_onu_config.h"
#endif

#include "ifx_fifo.h"
#include "ifxos_select.h"
#include "ifxos_debug.h"
#include "ifxos_mutex.h"
#include "ifxos_thread.h"
#if !defined(__KERNEL__) && !defined(ONU_LIBRARY)
#include "ifxos_print_io.h"
#endif
#endif /* #ifndef SWIG*/

#include "drv_onu_std_defs.h"
#ifdef ONU_SIMULATION
#  include "drv_onu_devio.h"
#endif
#include "drv_onu_error.h"
#include "drv_onu_debug.h"
#include "drv_onu_resource.h"
#include "drv_onu_types.h"
#include "drv_onu_ploam_interface.h"
#include "drv_onu_common_interface.h"	/* struct onu_dbg_level */
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_lan_api_intern.h"
#include "drv_onu_interface.h"
#include "drv_onu_event_interface.h"
#ifdef INCLUDE_CLI_DUMP_SUPPORT
#  include "drv_onu_cli_dump.h"
#  include "drv_onu_cli_dump_misc.h"
#endif

#ifndef SWIG

EXTERN_C_BEGIN

/** Select one of the available device types that matches the target hardware:
   - PSB98010
   - PSB98020
   - PSB98030

   \remark Selection of a device type that does not match the target hardware
           will lead to system malfunction.
*/
#ifndef ONU_DEVICE_PSB980xx
#define ONU_DEVICE_PSB980xx ONU_DEVICE_PSB98010
#endif

/* The device-specific include file is selected here */
#if (ONU_DEVICE_PSB980xx == ONU_DEVICE_PSB98010)
#include "drv_onu_resource_device_psb98010.h"
#endif

#if (ONU_DEVICE_PSB980xx == ONU_DEVICE_PSB98020)
#include "drv_onu_resource_device_psb98020.h"
#endif

#if (ONU_DEVICE_PSB980xx == ONU_DEVICE_PSB98030)
#include "drv_onu_resource_device_psb98030.h"
#endif

#include "drv_onu_resource_gpe_tables.h"

/** OMCI GPIX */
#define OMCI_GPIX                          (ONU_GPE_MAX_GPIX - 1)

#ifndef ARRAY_SIZE
#   define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#endif

#ifndef MIN
#   define MIN(a,b) ((a) < (b) ? (a) : (b))
#endif

#ifndef offsetof
#   define offsetof(STRUCT, MEMBER) ((size_t) &((STRUCT *) 0)->MEMBER )
#endif
/** maximum instances of this driver (GPON hardware) */
#ifndef MAX_ONU_INSTANCES
#  define MAX_ONU_INSTANCES            1
#endif
/** worker thread stack size */
#define ONU_WORKER_THREAD_STACK_SIZE   512
/* worker thread priority */
#define ONU_WORKER_THREAD_PRIO         64
/** max element size of the notification FIFO */
#define ONU_FIFO_ELEM_SIZE             64
#ifdef INCLUDE_CLI_DUMP_SUPPORT
/** size of the notification FIFO */
#  define ONU_FIFO_SIZE                  16*8*512
#else
/** size of the notification FIFO */
#  define ONU_FIFO_SIZE                  8*512
#endif
/*@* #FAITHFUL-PORT (patch 999d): size of the PLOAM/IRQ notification FIFO.
    ORACLE ploam_context_init @0x699B0 passes `addiu $6,$zero,0x2000` — 8192, TWICE the
    4096 our single ONU_FIFO_SIZE gave it. That FIFO carries the PLOAM and alarm
    notifications omcid consumes; at half depth an event burst overflows it and every
    dropped record is counted in fifo->lost and discarded, with event_add's level-2
    `FIFO[irq] overflow (%lu - %s) %d` line (999zzzzu8; #454, W499). Fiber-less it never
    fills, which is exactly why this had to come off the binary rather than a bench run. */
#define ONU_FIFO_SIZE_IRQ                8192

#define ONU_VER_FW_MIN_MAJOR  0
#define ONU_VER_FW_MIN_MINOR  3
#define ONU_VER_FW_MIN_PATCH  27
#define ONU_VER_FW_MIN_INTERN 1

#define ONU_FW_VERSION(p, pe_idx) (((p)->pe_fw[pe_idx].ver.major << 24) + \
  ((p)->pe_fw[pe_idx].ver.minor << 16) + ((p)->pe_fw[pe_idx].ver.patch << 8) + \
  ((p)->pe_fw[pe_idx].ver.internal))

#define ONU_FW_VERSION_MIN \
	((ONU_VER_FW_MIN_MAJOR << 24) + (ONU_VER_FW_MIN_MINOR << 16) + \
	(ONU_VER_FW_MIN_PATCH << 8) + ONU_VER_FW_MIN_INTERN)

#ifdef __KERNEL__
/*@ #FAITHFUL-999zzzzi9 (task #347) -- THE LOCK OBJECT IS THE ORACLE'S 24-BYTE HOLD-TIME PROFILER
   SLOT, NOT A spinlock_t.  7.5.1 keeps `global_onu_locks' (.bss+0x25838, 16 x 24 B) and the
   embedded fifo/psm objects in exactly this shape (W238 §2.5, field map read off the three
   primitive bodies): +0x00 name (onu_spin_lock_init a1) . +0x04 max hold in CP0-Count ticks .
   +0x08 entry stamp . +0x0c worst holder (onu_spin_lock_release a3, the caller's name) .
   +0x10 acquisition count . +0x14 context flags (onu_context_flag_get OR-ed).  Since 999zzzzi0 the
   primitives exclude nothing in mode 1 and only softirqs in mode 4, so a spinlock_t was already a
   dead type; the statistics block is the one part of the primitives that was still unported.
   Defined here, before struct onu_fifo, because the fifo EMBEDS one (W238 §3.1: the fifo object is
   the a0 of onu_fifo_write/_read's lock calls). */
struct onu_lock {
	const char *name;	/* +0x00 */
	uint32_t max_hold;	/* +0x04 */
	uint32_t stamp;		/* +0x08 */
	const char *worst;	/* +0x0c */
	uint32_t count;		/* +0x10 */
	uint32_t ctx_flags;	/* +0x14 */
};
#endif

/** FIFO management entity */
struct onu_fifo {
#ifdef __KERNEL__
	/*@*
	FIFO lock -- the oracle's 24-byte profiler slot (#FAITHFUL-999zzzzi9) */
	struct onu_lock lock;
#else
	/**
	FIFO lock */
	IFXOS_mutex_t lock;
#endif
	/**
	non-zero if FIFO should be used */
	uint32_t mask;
	/**
	FIFO overhead */
	IFX_VFIFO data;
	/*@* #FAITHFUL-PORT (patch 999d): THE FIFO BUFFER IS HEAP-ALLOCATED, NOT EMBEDDED.
	    ORACLE onu_fifo_init @0x1F69C: `IFXOS_MemAlloc(size + 4)` @0x1F6C4/@0x1F6CC with the
	    result stored at fifo+0x3C, and the whole oracle struct is 0x4C bytes (its per-FD
	    copy is `IFXOS_MemAlloc(0x4c)` @0x210C4/@0x210C8) — far too small to hold a buffer.
	    Ours embedded a fixed ONU_FIFO_SIZE array, which forced ONE compile-time size on
	    both FIFOs and inflated struct onu_control and every struct onu_device by 4 KB. */
	uint8_t *buf;
	/**
	number of lost elements */
	uint32_t lost;
	/**
	overflow condition detected */
	bool overflow;
	/**
	FIFO name */
	const char *name;
};

/**
   PLOAM Context
*/
struct ploam_context {
	/** current FSM state */
	enum ploam_state curr_state;
	/** previous FSM state */
	enum ploam_state previous_state;
	/** elapsed milliseconds */
	uint32_t elapsed_msec;
	/** elapsed seconds to/out of O5 */
	uint32_t o5_change_elapsed_sec;
	/** ONU Event to handle */
	uint32_t event;
	/** ONU-ID */
	uint8_t onu_id;
	/** Vendor ID / Vendor SN */
	uint8_t vendor_sn[8];
	/** GEM-Port-ID */
	uint8_t gem_port_id;
	/** ⛔ 4.5.0 stub for the same concept as sn_request_count below, but NEVER READ OR WRITTEN
	    anywhere in our tree. Left alone; sn_request_count is the ported one. */
	uint8_t snrequest_count;
	/*@* ⭐ Serial_Number_request counter, ORACLE ploam_ctx+0x72C (patch 750). Incremented in
	    gtc_us_handle's REQE path while the ONU-ID is still broadcast, and wrapped back to 0
	    once it reaches serial_number_request_threshold (ploam_ctx+0x730). Zeroed in fsm_o2
	    (oracle 0x6AFEC).
	    ⚠ FIDELITY ONLY — be honest about this: the oracle has NO downstream consumer for this
	    count (ctx_access shows 5 accesses, all in gtc_us_handle plus the fsm_o2 zeroing). It
	    does NOT gate whether the serial number is sent; SN goes out unconditionally. Its one
	    real significance is being the SOLE reader of serial_number_request_threshold, the
	    field patch 690 wired to the wire ABI that had no known consumer until now.
	    32-bit to match the oracle: the threshold is uint32, so a uint8 count could never
	    reach a threshold above 255. */
	uint32_t sn_request_count;
	/** Number of guard bits */
	uint16_t guard_bits;
	/** Number of type 1 preamble bits */
	uint16_t t1_bits;
	/** Number of type 2 preamble bits */
	uint16_t t2_bits;

	/** Number of Type 3 preamble bytes to be used while the ONU remains in
	    the "pre-ranged" states: Serial_Number State (O3) and Ranging State
	    (O4).  Each byte of the Type 3 preamble contains the pattern
	    specified in Octet 6 of the "Upstream_Overhead" message.

	    \see G.984.3 9.2.3.20 */
	uint16_t t3_pre_ranged_bits;
	/** Number of Type 3 preamble bytes to be used after the ONU enters the
	    Operation State (O5). Each byte of the Type 3 preamble contains the
	    pattern specified in Octet 6 of the "Upstream_Overhead" message.

	    \see G.943.3 9.2.3.20 */
	uint16_t t3_ranged_bits;
	/** Pattern to be used for Type 3 preamble bits */
	uint8_t t3_pattern;
	/** data to be programmed in delimiter */
	uint8_t delimiter[3];
	/** Pre-assigned Delay */
	uint16_t padelay;
	/** Random Delay */
	uint16_t rand_delay;
	/** Equalization Delay */
	uint32_t ranged_delay;
	/** Equalization Delay (fine range) */
	uint32_t fine_ranged_delay;
	/** OMCI connection Port-ID */
	uint16_t omci_port_id;
	/** downstream message */
	struct ploam_msg ds_msg;
	/** downstream message */
	struct ploam_msg ds_msg_previous;
	/*@* DEAD since the ring port (patch 991): 4.5.0's single-slot repeat count. Nothing writes it; the
	    handlers read ds_msg_repeat below (999zzzzx2, W403 LL-01). Kept, not removed, because a member
	    in front of ds_ring moves it and ds_ring must stay 4-aligned (999zzzzs6, W318). */
	uint8_t ds_repeat_count;

	/*@ ─────────────────────────────────────────────────────────────────────
	   #FAITHFUL-PORT (#152, patch 991): THE DOWNSTREAM PLOAM MESSAGE RING.

	   4.5.0 kept ONE downstream message (`ds_msg` above) and signalled its
	   arrival with the PLOAM_MSG_RECEIVED event bit. 7.5.1 does not: it keeps
	   a 128-entry x 12-byte RING and signals presence purely by
	   `producer != consumer`. The oracle has NO message-received event bit.

	   Oracle layout (ploam_context is ONE struct there, so these are numeric
	   offsets; ours is a semantic C struct, so they are mapped BY MEANING —
	   never re-create the oracle's offsets here, cf. the optic_ctrl rule):
	      ploam_ctx+0x03A  ring[128], 12 B each   (0x3A + 128*12 == 0x63A ✓)
	      ploam_ctx+0x63A  meta[128], 1 B each    (0x63A + 128   == 0x6BA ✓)
	      ploam_ctx+0x6BA  producer index
	      ploam_ctx+0x6BB  consumer index
	      ploam_ctx+0x6BC  metadata of the message being handled
	   ⭐ That the three region sizes chain exactly into the next base is the
	   strongest corroboration the geometry is right; it was ALSO derived
	   twice independently — from the consumer's index arithmetic
	   (`sll 4`/`sll 2`/`subu` == x12 @0x69b14-0x69b30, base 0x3a) and from
	   the producer `ploam_ds_insert` @0x219c0-0x219e8 writing base 0x38+2.

	   ⚠ BOTH indices are PRE-INCREMENT: the index names the slot last
	   used, so a producer/consumer must increment BEFORE it touches a slot
	   (oracle: `lbu`/`addiu 1`/`andi 0x7f` on both sides). Getting this
	   backwards silently drops the first message and reads one stale slot
	   forever, which no boot test could distinguish from "no fiber". */
	/*@* oracle ploam_ctx+0x03A: downstream PLOAM message ring.

	    🔴 #FAITHFUL-999zzzzs6 (W318, 2026-09-15): THE `aligned` IS LOAD-BEARING —
	    WITHOUT IT THIS RING SITS AT AN ODD OFFSET AND THE PLOAM HANDLERS TAKE
	    MIPS ADDRESS ERRORS.
	    `ds_repeat_count` above is a uint8_t and `struct ploam_msg` has alignment
	    1, so the ring used to land at ploam_context+0x5B — ODD — and with a
	    12-byte stride EVERY entry was odd. ploam_fsm then casts a slot to
	    `union ploam_dn_msg *`, whose alignment is 4 (`uint32_t data[3]`), and
	    GCC acts on that promise: it merged
	        msg->up_overhead.eql_delay[0] << 8 | eql_delay[1]      (offsets a,b)
	        msg->assign_alloc_id.alloc_id[0] << 8 | alloc_id[1]    (offsets 2,3)
	    into a single `lhu` each — both at EVEN offsets in the message, hence
	    ODD absolute addresses. MEASURED in r517: `lhu $2,0xa($17)` at 0x64118
	    (fsm_o2_us_oh_handle) and `lhu $16,0x2($17)` at 0x632f4
	    (fsm_o5_assign_alloc_id_handle). The first is the six
	    `Cause 00800010 / BadVA 82897ab1` traces in the tester's boot log, out of
	    the irq/101-gtc_ds thread; the second has simply never run, because the
	    ONU has never reached O5.
	    ⚠ THIS IS NOT A USE-SITE BUG, SO DO NOT "FIX" IT AT THE USE SITE. The
	    same `[0] << 8 | [1]` idiom appears twice more (enc_portid.port_id and
	    config_port_id.port_id, both at offset 3) and GCC 14.4 did NOT merge those
	    only because offset 3 straddles a halfword boundary. Which sites merge is
	    a property of the compiler and of the field offsets, not of our code — a
	    get_unaligned_be16() at one site moves the problem instead of removing it.
	    ⭐ THE ORACLE'S RING IS ALREADY SAFE and that is the actual divergence:
	    7.5.1 puts it at ploam_ctx+0x3A (`addiu $17,$17,0x3a` @0x69b30, the delay
	    slot of the ring-peek `j`), which is 2 (mod 4), so every oracle entry is
	    halfword-aligned and a merged `lhu` there would have been legal. 7.5.1
	    happens to emit two `lbu` at both sites (@0x6afb4/0x6afb8 and
	    @0x68c14/0x68c18) — an artefact of ITS compiler, not a guard it installed.
	    Ours was the only one of the two that was ODD.
	    ⚠ The offsets are ours to choose (this struct is driver-internal — it is
	    reached only as onu_device->ploam_ctx and appears in no interface header,
	    so no ioctl payload and no gated wire layout depends on it). The array
	    moves 0x5B -> 0x5C; the pad byte that used to sit after ds_msg_repeat
	    simply moves in front of the ring, so sizeof(struct ploam_context) is
	    unchanged and no emitted instruction changes — GCC already believed the
	    message was 4-aligned, which is exactly why it merged.
	    ⛔ DO NOT drop the attribute, and do not insert a member in front of the
	    ring assuming the compiler will sort it out: the _Static_asserts below
	    are what stop that, and clause 3 is the one that matters. */
	struct ploam_msg ds_ring[PLOAM_DS_RING_SIZE]
		__attribute__ ((aligned(PLOAM_DS_RING_ALIGN)));
	/*@* ⭐ oracle ploam_ctx+0x63A: THE PER-SLOT REPEAT COUNT.

	    Decoded, not guessed, from `onu_gtc_ds_ploam_handle`'s call into
	    gtc_ploam_rd @0x1fd38, whose four arguments are set up at
	    @0x1fccc-0x1fd3c:
	       $4 = &ring[newprod]        msg_curr
	       $5 = &ring[oldprod]        msg_prev   <- the PREVIOUS RING SLOT
	       $6 = &repeat[newprod]      ds_repeat_count
	       $7 = tm_ignore_ploam_rx_loss_enable  (patch 990's 4th arg)
	    and the byte is CARRIED FORWARD from the previous slot immediately
	    before the read (`lbu -0x1026($10)` / `sb -0x1026($9)` @0x1fd30-34),
	    so the count accumulates across a run of identical messages.

	    ⭐⭐ THIS IS WHAT PATCH 990's `msg_prev` NOTE WAS ACTUALLY ABOUT. We
	    kept a 1-deep `ds_msg_previous` and had gtc_ploam_rd write it back,
	    precisely because we had no ring; the oracle needs no writeback
	    because slot[oldprod] IS the previous message. Two findings, one
	    cause — which is why the ring had to be ported before the symptom. */
	uint8_t ds_ring_repeat[PLOAM_DS_RING_SIZE];
	/*@* oracle ploam_ctx+0x6BA: producer index (pre-increment) */
	uint8_t ds_ring_prod;
	/*@* oracle ploam_ctx+0x6BB: consumer index (pre-increment) */
	uint8_t ds_ring_cons;
	/*@* oracle ploam_ctx+0x6BC: the repeat count OF THE MESSAGE CURRENTLY
	    BEING DISPATCHED. The oracle publishes it in the DELAY SLOT of the
	    handler `jalr` (@0x69c08), so it is live before the handler body
	    runs, and 8 oracle handlers read it — that is how a handler tells a
	    fresh message from a retransmission. */
	uint8_t ds_msg_repeat;

	/*@* #FAITHFUL-PORT (#152): oracle ploam_ctx+0x734 — the SOFTWARE PLOAM
	    alarm word. Identified with ctx_access.py: 28 accessors, spread over
	    ploam_fsm and the O4/O5/O6 handlers, and read by `gtc_alarm_get`
	    @0x3df10, which `ext`racts five single bits into its output:
	       bit 6 -> ploam_suf   bit 7 -> ploam_mem   bit 8 -> ploam_dact
	       bit 9 -> ploam_dis   bit 10 -> ploam_mis
	    ⚠ Those five fields already existed in `struct gtc_alarm` (added for
	    wire-size parity, with the oracle bit numbers in comments) but had
	    ZERO writers in our tree, so all five reported 0 unconditionally. */
	uint32_t alarm;
	/** PLOAM password */
	uint8_t password[PLOAM_FIELD_PASSWORD_LEN];
	/** Signal Fail threshold */
	uint8_t sf_threshold;
	/** Signal Degrade threshold */
	uint8_t sd_threshold;
	/** downstream Physical Equipment Error detected */
	bool ds_pee;
	/** downstream Physical Equipment Error seconds */
	uint32_t ds_count_pee;
	/** REI sequence number */
	uint8_t rei_seq_num;
	/*@* #FAITHFUL-PORT (patch 999b): ORACLE ploam_context+0x6D1 — a ONE-SHOT that
	    suppresses the NEXT upstream REI exactly once. Set by the O5 BER_Interval
	    handler (@0x69444), tested and consumed in fsm_o5's REI arm
	    (@0x6a5d8/@0x6a5e8). Had no counterpart in our tree, so we emitted a REI
	    that stock deliberately swallows right after the OLT retunes the interval. */
	uint8_t rei_suppress_once;
	/** downstream irq mask */
	uint32_t dsimask;
	/** upstream irq mask */
	uint32_t usimask;
	/** last BWMAP status */
	uint32_t bwmstat;
	/** bwmap status irq mask */
	uint32_t bwmmask;
	/** sstart_min value */
	uint16_t sstart_min;
	/** current start offset value */
	uint16_t offset_curr;
	/** start offset correction value */
	int16_t offset_corr;
	/*@* ⛔ 4.5.0-ONLY, NO ORACLE COUNTERPART, now DEAD — see patch 730 and
	    port_scoping/PLOAM_RANGING_ORACLE_SPEC.md. 7.5.1 has no "forced O5 offset" concept
	    at all; it selects between 0 and the header-derived value via start_offset_enable
	    below. Kept only so the field ordering of this internal struct is undisturbed:
	    removing it moves every later ploam_context member (and every onu_control member after
	    ploam_ctx) by 4 bytes. #FAITHFUL-PORT(646 write-only removed), TASKS #646: since then NEVER WRITTEN either
	    (gtc_ll_init's 0xFFFF store is gone) — nothing reads it, nothing writes it. */
	uint16_t offset_o5;
	/*@* ⭐ start_offset_enable — the ADAPTIVE start-offset latch. ORACLE ploam_ctx+0x6EA
	    (== onu_control+0xF08A), and confirmed to be the identically-named field of
	    struct gtc_status, which gtc_status_get reads at oracle 0x3DDCC.
	      0        => fsm_o4 programs START_OFFSET = 0
	      non-zero => fsm_o4 programs the upstream-header-derived offset
	    ploam_context_init memsets the whole context, so this is 0 for the FIRST ranging.
	    Set/cleared by the O5 Deactivate_ONU-ID handler (oracle 0x68938 / 0x68960) from a
	    TWO-INTERVAL SLIDING SUM of the two BWMAP-status classes below. */
	uint8_t start_offset_enable;
	/*@* BWMAP-status event counters that drive start_offset_enable. Incremented in
	    gtc_us_handle while in state O5 (oracle 0x3F478 / 0x3F458), rotated into the _prev
	    slots and cleared on every ONU_TIMER_COUNTER tick (oracle onu_timer_exec_COUNTER
	    @0x21B74), and all four zeroed by fsm_o4 on entry to O5 (oracle 0x6A98C-0x6A998).

	    The physical meaning of the two classes, which is why the polarity is what it is:
	      early: (bwmstat & (TCOVLP|PLOGAP)) == both  -> our burst overlaps the neighbour AND
	             leaves a PLOu gap, i.e. we transmit too EARLY  -> enable = 1 (push later by
	             the upstream-header length)
	      late:  bwmstat & STOP                      -> our burst ran PAST the allocated stop
	             time                                -> enable = 0 (pull back to offset 0)   */
	uint32_t bwm_early_cur;		/*@ oracle ploam_ctx+0x6EC */
	uint32_t bwm_late_cur;		/*@ oracle ploam_ctx+0x6F0 */
	uint32_t bwm_early_prev;	/*@ oracle ploam_ctx+0x6F4 */
	uint32_t bwm_late_prev;		/*@ oracle ploam_ctx+0x6F8 */
	/** TBD*/
	bool sn_mode;
	/** current power level */
	uint8_t powerlevel;
	/** last PON-ID information */
	struct ploam_dn_pon_id pon_id;
	/*@* #FAITHFUL-PORT (patch 999c): ORACLE ploam_context+0x71C..0x72B — the 16-byte
	    AES key, GENERATED in the O5 Request_Key handler and CONSUMED in the O5
	    Key_Switching_Time handler. Ours kept it in a stack array, so it ceased to
	    exist the moment Request_Key returned. Placed here to mirror the oracle's own
	    neighbourhood: it sits between pon_id (+0x6FE..0x709) and sn_request_count
	    (+0x72C). Word order on the wire and into gtc_key_set is documented at both
	    use sites; do not reorder. */
	uint32_t aes_key[4];
	/** TO1 value, given in multiples of 1 ms */
	uint32_t ploam_timeout_1;
	/** TO2 value, given in multiples of 1 ms */
	uint32_t ploam_timeout_2;
	/** set to 1 to force emergency stop state (O7) */
	uint32_t emergency_stop_state;
	/*@* Threshold for ONU-activated power levelling / serial-number request.
	    ⚠ ADDED BY PATCH 690. Before it, gtc_cfg_set PARSED this wire field (+0x0c) and then
	    silently DROPPED it — drv_onu_gtc.c carried only a `\todo
	    serial_number_request_threshold` comment — so `onu gtccg` reported 0 on the bench even
	    though our own onu.sh passes 10. The oracle stores it at ctx+0x730
	    (gtc_cfg_set+0x154, `sw $3,0x730($4)` in a j-delay slot so it DOES execute), reads it
	    back in gtc_cfg_get @0x3d9a8, and seeds the default 10 in gtc_init @0x3d4ec.
	    NB `ctx` there is *(p_dev+0x2d84) = onu_control+0xE9A0, NOT the usual ctrl at +0x2d94 —
	    and this struct ploam_context IS our equivalent of that context (its sf_threshold /
	    sd_threshold are already uint8_t, matching the oracle's byte storage at ctx+0x6c7/0x6c8).
	    Placed after emergency_stop_state to mirror the oracle's 0x714 -> 0x730 ordering; the
	    absolute offset deliberately does NOT match (our onu_control layout diverges — the
	    project rule is to keep such state file-local/struct-local rather than fake offsets). */
	uint32_t serial_number_request_threshold;
	/*@* #FAITHFUL-999zzzzu8 (W354 row 1, W356 §1): the GTC frame-sync latch, oracle ctx+0x738 = onu_control+0xF0D8 (u8).
	    Set/read/cleared by onu_gtc_ds_handle's state-1 and state-6 blocks, cleared by ploam_fsm_state_set on
	    O1 entry (@0x6a07c), by the O5 LOS/LOF path (@0x6a574) and by any PLOAM message in O6 (@0x6a268), and
	    by ploam_context_init's memset. APPENDED here on purpose: nothing may go in front of ds_ring (W318). */
	uint8_t sync_latch;
	/** points to the control structure */
	void *ctrl;
};

/*@ #FAITHFUL-999zzzzs6 (W318): the ring-alignment invariant, asserted rather than
   written down. A member added in front of ds_ring, or an element type whose size
   stops being a multiple of PLOAM_DS_RING_ALIGN, silently re-creates the MIPS
   address-error class documented at the member. That decision needs no judgement,
   so it is a build failure, not a comment.
   Clause 3 is the one that generalises: clauses 1+2 only place ENTRY 0, and would
   both pass with an 11-byte element type while entries 1..127 went back to odd.
   __builtin_offsetof, not the offsetof fallback this header defines above — that
   fallback is `((size_t)&((S*)0)->M)`, which is not a constant expression. */
_Static_assert(__alignof__(struct ploam_context) >= PLOAM_DS_RING_ALIGN,
	       "ploam_context must be at least as aligned as its DS PLOAM ring");
_Static_assert(__builtin_offsetof(struct ploam_context, ds_ring)
	       % PLOAM_DS_RING_ALIGN == 0,
	       "ds_ring[0] must be PLOAM_DS_RING_ALIGN-aligned: ploam_fsm casts a slot "
	       "to union ploam_dn_msg *, whose alignment is 4");
_Static_assert(sizeof(struct ploam_msg) % PLOAM_DS_RING_ALIGN == 0,
	       "every ds_ring entry must be PLOAM_DS_RING_ALIGN-aligned, not just "
	       "entry 0 -- the element stride is what carries the alignment forward");

enum gpe_chip {
	GPE_CHIP_UNKNOWN = 0,
	GPE_CHIP_A11 = 0xA11,
	GPE_CHIP_A12 = 0xA12,
	GPE_CHIP_A21 = 0xA21,
	/*@ #FAITHFUL-999zzzzv3 (W372 B2): the oracle's onu_chip_get table (.rodata+0x18594) holds FOUR codes --
	   0xa11, 0xa12, 0xa21, 0xa22 -- and returns 0xa22 for keys 0xA22 and 0xA23. 4.5.0 had no A22 member,
	   so this die (stock hw_version 2594) reported 2593. is_falcon_chip_a2x()'s `>= GPE_CHIP_A21` holds. */
	GPE_CHIP_A22 = 0xA22
};

/** device related data */
struct onu_device {
#ifndef ONU_LIBRARY
	/** support for select() */
	IFXOS_drvSelectQueue_t select_queue;
#endif
	/** buffer for ioctl operation */
	/*@ #FAITHFUL-KEEP(io_buf align), TASKS #535: aligned(8) DECLARED, not inherited. On an SMP kernel spinlock_t is 4
	   bytes (0 on UP), so select_queue (a wait_queue_head_t) grows 8 -> 12 and io_buf would land at +12: the
	   _Static_assert below caught it on the first SMP build (2026-10-07). */
	uint8_t io_buf[ONU_IO_BUF_SIZE] __attribute__((aligned(8)));
#ifndef ONU_LIBRARY
	/*@* #FAITHFUL-999zzzzi6 ORACLE p_dev+0x2970 — the PER-OPEN ioctl semaphore.
	    The oracle NAMES it itself: onu_device_open's failure literal is
	    "can't init io_buf_lock mutex" ($LC48, level 2), so this is the vendor's
	    own member name, not one we invented. It sits between the io buffers and
	    the notification FIFO on the oracle side too (io_buf at +0x8, this at
	    +0x2970, nfc fifo data at +0x2d80), so the RELATIVE order is preserved;
	    the absolute offset is not, and must never be asserted — struct onu_device
	    is kernel-private and no field of it crosses to userland. */
	IFXOS_mutex_t io_buf_lock;
#endif
#ifdef INCLUDE_CLI_DUMP_SUPPORT
	/*@* buffer for ioctl trace dump
	    #FAITHFUL-PORT(ioctl trace) 999zzzzzzzzz92: 7.5.1 p_dev+0x2980..+0x2d80 (1024 B, the executor's `addiu $21,$18,0x2980'
	    @0x4bfcc), after io_buf_lock and before the notification FIFO — the order 7.5.1 has. The formatters' numeric worst case is
	    1003 B + NUL (dump_lan_counter_threshold_set); their payload strings are bounded (DEVIATIONS A69). */
	char io_trace_buf[ONU_IOCTL_TRACE_MAX_SIZE_BYTE];
#endif
	/** notification FIFO */
	struct onu_fifo nfc_fifo;
	/** */
	bool nfc_need_wake_up;
	/*@* #FAITHFUL-999r (#146/#157): ORACLE p_dev+0x2d88 — a PER-FD field, not a global.
	    TWO oracle functions write it and they are the reason #146 and #157 are one wave:
	      · gpe_omci_mt_enable_set @0x248bc  stores the user's u32 verbatim
	      · onu_event_enable_set   @0x210d8  stores -1 when it (re-)creates the FIFO
	    Read by the OMCI path @0x1fb08. Ours had a FILE-STATIC (gpe_omci_mt_enable_store),
	    which is wrong in kind: one value shared by every open file descriptor. */
	int32_t omci_mt_enable;
	/** PLOAM related data */
	struct ploam_context *ploam_ctx;
	/** previous device */
	void *p_previous;
	/** next device */
	void *p_next;
	/** control structure */
	void *ctrl;
	/** helper pointer for CLI */
	char *help_out;
	/** helper variable for CLI */
	int32_t help_out_len;
	/** helper variable for CLI */
	int32_t help_max_len;
};
#ifndef ONU_LIBRARY
/*@ #FAITHFUL-KEEP(io_buf align): every ioctl handler gets its PACKED wire struct at io_buf+0, and the census of
   -Waddress-of-packed-member sites (W628, TASKS #525) proves most of them aligned only because io_buf is 8-aligned
   (vmalloc'd device struct, io_buf at +0x8). A member placed in front of io_buf must keep that. gate_525.py re-runs
   the census; this is the half a compiler can enforce. */
_Static_assert(__builtin_offsetof(struct onu_device, io_buf) % 8 == 0,
	       "onu_device.io_buf must stay 8-aligned: packed ioctl structs are accessed in place (W628, #525)");
#endif

#ifdef __KERNEL__
typedef struct onu_lock onu_lock_t;	/*@ #FAITHFUL-999zzzzi9: the 24-byte profiler slot, defined above struct onu_fifo */
typedef struct semaphore onu_sema_t;
#define onu_snprintf snprintf
#elif !defined(ONU_LIBRARY)
typedef IFXOS_mutex_t onu_lock_t;
typedef IFXOS_mutex_t onu_sema_t;
#define onu_snprintf IFXOS_SNPrintf
#else
typedef unsigned int onu_lock_t;
typedef unsigned int onu_sema_t;
#define onu_snprintf snprintf
#endif
/*@ #FAITHFUL-999zzzzi0 (task #310): THE ORACLE'S LOCK *MODE*, WHICH OUR PRIMITIVE USED TO
   IGNORE.  7.5.1's onu_spin_lock_get @0x4cc7c is a THREE-argument function whose second
   argument selects the class of the region, and only two values are ever passed:

     mode 1  @0x4cc8c `beq $5,$2,0x4cca8'  -> straight past local_bh_disable to the tail:
             `mfc0 $3,$9' + `sw $3,0x8($16)' + return 0.  ACQUIRES NOTHING, disables
             nothing, calls nothing.  199 of the oracle's 201 spin sites.
     mode 4  @0x4cc98 `bne $5,$2,0x4ccb8' not taken -> @0x4cca0 `jal local_bh_disable',
             then the same stamp.  TWO sites, both in cop_message (@0x4f2c4/@0x4f33c).
     other   @0x4ccb8 `addiu $2,$zero,-0x1' -- return -1 with NO stamp and NO lock.

   The release side is symmetric (@0x4cd74 mode 1 -> 0, @0x4cd90 `jal local_bh_enable',
   @0x4cda0 -1) and its `flags' argument is likewise never read: neither primitive
   references a2 in any of its 240 bytes.
   Census re-derived here from the binary, independent of W238 and agreeing with it:
   201 sites = 89 get/110 release at mode 1, 1 get/1 release at mode 4, 0 at any other
   value.  (The one site whose mode a backward scan cannot resolve, `sce_fw_init'
   @0x5cf1c, is mode 1 by the delay slot `addiu $5,$zero,0x1' @0x5d070 on the only edge
   that reaches it -- W238 2.6.)

   OURS was a two-argument `spin_lock_irqsave' (24 B of `di'/`ehb'), i.e. it applied the
   HARDEST class in the kernel to 167 sites where 7.5.1 applies NONE.  That is an
   interrupt-latency divergence on an IRQ-driven PON datapath, and it is the reason
   DEVIATIONS B2 had to OMIT three oracle lock calls outright (transcribing them would
   have held hard IRQs off across >=257 unbounded polls -- the #69 hang). */
#define ONU_LOCK_MODE_NONE 1u	/* oracle mode 1 -- instrumentation only, no exclusion */
#define ONU_LOCK_MODE_BH   4u	/* oracle mode 4 -- local_bh_disable/_enable */

#if defined(ONU_LIBRARY)
#define onu_spin_lock_init(id, p_name) (0)
#define onu_spin_lock_delete(id) (0)
#define onu_spin_lock_get(id, mode, flags) (void)id; (void)mode; (void)flags;
#define onu_spin_lock_release(id, mode, flags)
#else
int32_t onu_spin_lock_init(onu_lock_t *id, const char *p_name);
int32_t onu_spin_lock_delete(onu_lock_t *id);
int32_t onu_spin_lock_get(onu_lock_t *id, uint32_t mode, ulong_t *flags);
/*@ PSM event post (patch 750). ORACLE psm_event_set @0x3FCE8 — ORs the event into the pending
   mask and wakes the PSM FSM; it writes NO hardware register (see the retracted IRQ-92-storm
   theory in CLAUDE.md). Called directly from gtc_us_handle on GTC_USISTAT_RANGE. */
enum onu_errorcode psm_event_set(uint32_t ev);
/*@ #FAITHFUL-999zzzzi9 (task #347) -- the oracle's release is a FOUR-argument function: a3 is the
   CALLER'S NAME STRING, stored as the worst holder when this release sets a new max hold
   (W238 §2.2, `lock[0xc] = $7').  Every one of the oracle's ~200 release sites passes its own
   function's name literal (W238 §3.1 column `a3 name string'), which is what __func__ yields --
   including for a static that GCC inlines, where __func__ stays the INLINED function's name, as
   the oracle's `onu_fifo_clone_entry' inside onu_worker_thread shows.  The 3-argument spelling is
   kept for the 158 call sites via a macro whose expansion names the function in parentheses (so
   the macro does not recurse); the SYMBOL stays `onu_spin_lock_release' for every gate. */
int32_t (onu_spin_lock_release)(onu_lock_t *id, uint32_t mode, ulong_t flags,
				const char *name);
#define onu_spin_lock_release(id, mode, flags) \
	(onu_spin_lock_release)((id), (mode), (flags), __func__)

/*@ #124 THE ORACLE'S SLEEPING LOCK. onu_spin_lock_get is NOT the oracle's counter lock:
   the oracle's @0x4CC7C is a TYPED wrapper (arg 1 = do nothing, 4 = local_bh_disable,
   anything else = return -1 WITHOUT LOCKING) that also measures hold time via CP0 Count,
   while everything that must serialise against a SLEEPING region uses _onu_lock_get
   @0x4CDD4 = down_interruptible, at 28 call sites. Both were already here (defined in
   drv_onu_gpe.c for the counter-engine work in #69); they are declared here now because
   ctrl->cnt_lock became the single coarse counter lock the oracle has at CNT_CTX+0xE800. */
int _onu_lock_get(onu_sema_t *sem, const char *name);
int onu_lock_release(onu_sema_t *sem);
#endif

#define ONU_COUNTER_ACC          0
#define ONU_COUNTER_THRESHOLD    1
#define ONU_COUNTER_SHADOW       2

#define ONU_MAX_RX_CALLBACKS     4
#define ONU_MAX_STATUS_CALLBACKS 4

#define ONU_MAX_COP_SIZE         1024*8

#define ONU_GPE_DS_BUF_SIZE      2048
#define ONU_GPE_DS_CRC_SIZE      4
#define ONU_GPE_LINK_BUF_SIZE    36


/** firmware information */
struct onu_firmware {
	/** major version number */
	uint8_t major;
	/** minor version number */
	uint8_t minor;
	/** patch version */
	uint8_t patch;
	/** internal version */
	uint8_t internal;
	/** Firmware pointer. */
	uint32_t *data;
	/** Firmware length. */
	uint16_t len;
};

struct onu_control;

typedef enum onu_errorcode (*lan_port_en_fct_t) (struct onu_control *ctrl,
				  const uint8_t port_num, const bool enable);

/*@ #FAITHFUL-999zzzzzzzzz7 (W379 R2.2): the en_fct tail calls the per-port status update (drv_onu_common.c) and clears
   the loop "already reported" latch (drv_onu_gpe.c). */
struct onu_control;
enum onu_errorcode onu_lan_status_update(struct onu_control *ctrl, const uint8_t port);
void lan_loop_det_latch_clear(const uint8_t pport);

typedef enum onu_errorcode (*lan_port_status_fct_t) (struct onu_control *ctrl,
				      const uint8_t port_num);

/** instance related data */
struct onu_control {
	/** GEM counter */
	struct gpe_cnt_gem_val gem_cnt[2][3][ONU_GPE_MAX_GPIX];
	/** LAN counter */
	struct lan_cnt_val lan_cnt[2][3][ONU_GPE_MAX_ETH_UNI];
	/** Bridge counter */
	struct gpe_cnt_bridge_val bridge_cnt[2][3][ONU_GPE_MAX_BRIDGES];
	/** GTC counter, threshold, shadow */
	struct gtc_cnt_value gtc_counter[2][3];
	/** garbage collection packet counter */
	uint32_t gc_count[ONU_GPE_MAX_EGRESS_PORT];
	/** Bridge port counter */
	struct gpe_cnt_bridge_port_val bridge_port_cnt[2][3][ONU_GPE_MAX_BRIDGE_PORT];
	/** successfully initialized the onu modules */
	bool init;
	/** successfully initialized GPE (\ref gpe_init) */
	bool gpe_init;
	/** Number of PEs*/
	uint8_t num_pe;
#ifndef ONU_LIBRARY
	/*@* run flag for the worker thread */
	bool run_worker;
	/** lock for device list handling */
	IFXOS_mutex_t list_lock;
	/*@* lock for OMCI upstream send (oracle ctrl+0x106AC, gpe_omci_send@0x24984) */
	IFXOS_mutex_t omci_lock;
	/** worker thread context */
	IFXOS_ThreadCtrl_t worker_ctx;
	/** device list */
	struct onu_device *p_dev_head;
#endif
	/** PLOAM context */
	struct ploam_context ploam_ctx;
	/** FIFO to inform applications about status changes & PLOAM messages */
	struct onu_fifo nfc_fifo;
	/*@* THE counters access lock — oracle CNT_CTX+0xE800, a SLEEPING lock.

	    #124: this used to be a spinlock AND there used to be a second, file-static
	    semaphore called onu_cnt_lock in drv_onu_gpe.c (its debug string was literally
	    "&ctrl->cnt_lock") guarding the same counter state. Two locks where the oracle has
	    ONE means the interval poll did not serialise against FIO_PSM_COUNTER_GET at all.
	    Unified here, as a semaphore, because the region it protects SLEEPS: all five
	    *_cnt_update() calls inside onu_interval_counter_update() reach
	    event_add -> IFXOS_MutexGet -> down. Take it with _onu_lock_get / release with
	    onu_lock_release. Every holder is process context — verified mechanically by
	    walking the built .ko forward from every interrupt entry point (#124). */
	/*@ #FAITHFUL D-wave8g: the oracle's gpe_fwd_lock — `onu_control + 0xe93c`, named
	   "&ctrl->gpe_fwd_lock" by 7.5.1's OWN .rodata and taken at EIGHTEEN `_onu_lock_get`
	   sites. We had NO such lock at all: the whole GPE forwarding path ran unserialised.
	   Decode and the split rules: a4_specs/W148_FWD_LOCK_SPLIT.md §7. */
	onu_sema_t gpe_fwd_lock;
	onu_sema_t cnt_lock;
	/** MDIO access lock*/
	/*@ #FAITHFUL D-wave8d: also a SEMAPHORE in the oracle (ctrl+0xF128), taken by
	   phy_mmd_access @0x41b90 via _onu_lock_get and held across both settle sleeps.
	   Lock ORDER is lan_port[i].lock -> mdio_lock, one direction only; W152 checked
	   all 9 bodies under mdio_lock for an inversion and found none. */
	onu_sema_t mdio_lock;
	/** pointer to the current counter arrays */
	uint8_t current_counter;
	/*@* #151 GTC fec_seconds dedupe shadow: the raw GTC 0x98 (fec_words_corr)
	    value seen by the PREVIOUS 1 Hz poll. ORACLE CNT_CTX+0xE80C, read at
	    gtc_counter_update+0x390 (`lw $3,-0x17f4($20)` @0x3EEB4) and refreshed
	    @0x3EF58. The name is ours: the .rodata field ordering says the raw
	    source is fec_words_corr; the CLI string list also carries a name
	    "gtc_fcerrcnt" that could NOT be tied to a register-offset table, so
	    the OFFSET is established and the vendor's name is not. */
	uint32_t gtc_fec_corr_prev;
	/*@* #151 ditto for raw GTC 0x9C (fec_words_uncorr).
	    ORACLE CNT_CTX+0xE810, `lw $5,-0x17f0($20)` @0x3EEC4, refresh @0x3EF5C. */
	uint32_t gtc_fec_uncorr_prev;
	/*@* #151/#155 low 32 bits of gtc_counter[k][ACC].fec_seconds, mirrored on
	    every 1 Hz poll for FIO_GTC_TOTAL_COUNTER_GET field 9.
	    ORACLE CNT_CTX+0xE814: written @0x3EF68 from `lw $3,-0x1bb4($4)`
	    (= ACC[k].fec_seconds LOW word, k-scaled), read by
	    gtc_total_counter_get, zeroed by gtc_counter_total_reset @0x3EA88 when
	    normalised mask bit 9 is set (`andi $19,$16,0x200` @0x3E960).
	    ⚠ This USED to be the file-static `cnt_acc_c` in drv_onu_gpe.c, i.e.
	    the only one of the four #155 statics with no live counterpart. It is
	    re-joined here rather than kept as a static so that all three words of
	    the oracle's 0xE80C..0xE814 sub-block have exactly ONE name and live
	    next to current_counter (0xE7F4) as they do in the oracle. */
	uint32_t gtc_fec_seconds_mirror;
	/** enable 15 min supervision */
	bool b15_min_supervision;
	/** enable external counters intervals supervision*/
	bool interval_supervision_ext;
	/** external counters interval trigger*/
	bool interval_trigger_ext;
	/** 15 min supervision second counter */
	uint32_t b15_min_second;
	/** Counters configuration*/
	struct onu_cnt_cfg cnt_cfg;
	/** GPE schedulers track*/
	struct gpe_scheduler_track gpe_sched_track[ONU_GPE_MAX_SCHEDULER];
	/** GPE queue weights */
	uint16_t gpe_equeue_weight[ONU_GPE_MAX_EGRESS_QUEUES];
	/** Track max VLANs per extended VLAN entry. */
	uint32_t vlan_max_track[ONU_GPE_EXTENDED_VLAN_TABLE_SIZE];
	struct gpe_aging_trigger gpe_aging_trigger;
	/** GTC Total BIP Error counter */
	uint64_t gtc_total_berr;
	/** No Message PLOAMu message */
	uint8_t no_msg[12];
	/** "Dying Gasp" PLOAMu message */
	uint8_t dying_gasp_msg[12];
	/** No Message scrambling enable */
	bool no_msg_is_scrambled;
	/** global flag to indicate whether the PLOAM state machine is working
	   autonomous */
	bool ploam_fsm_enable;
	/** NET callbacks*/
	struct net_cb net_cb_list[ONU_NET_MAX_CB_SLOT];	/* 999zz: 8 slots, oracle `slti 0x8`;
						   only 0..5 are netdevs */
	/* 999zzzzzzzzz88994: an entry is 7.5.1's two words now (it was four); this pad keeps every later member of
	   onu_control at the offset it had, so no other function's code changes with the entry size. Never read. */
	uint32_t net_cb_list_pad[ONU_NET_MAX_CB_SLOT * 2];
	/** NET device*/
	struct net_dev net_dev;
	/** LAN port enable/disable status */
	bool lan_port_en_status[ONU_GPE_MAX_ETH_UNI];
	/** GMII lan port CLKO pin status */
	uint8_t lan_gmii_clko_status;
	/** LAN port lock*/
	/*@ #FAITHFUL D-wave8d: the ORACLE holds a SEMAPHORE here, not a spinlock.
	   W152 located it from 7.5.1's OWN debug strings: _onu_lock_get's name argument
	   at these sites reads "&ctrl->lan_port[i].lock", the object lives at
	   onu_control+0xFDF4 with stride 0x124 and 4 entries, and onu_device_init's
	   failure print is "can't init lan %u lock". _onu_lock_get @0x4cdd4 tail-jumps
	   to down_interruptible. The oracle holds THIS lock across phy_pwr_down_set,
	   3x phy_mdio_access and the phy_led and phy_lpi calls that reach
	   phy_mmd_access -> IFXOS_MSecSleep(20) + IFXOS_MSecSleep(40). */
	onu_sema_t lan_lock[ONU_GPE_MAX_ETH_UNI];
	lan_port_en_fct_t lan_port_en_fct[ONU_GPE_MAX_ETH_UNI];
	lan_port_status_fct_t lan_port_sts_fct[ONU_GPE_MAX_ETH_UNI];
	/** LAN MDIO addresses */
	int8_t mdio_dev_addr[4];
	/** LAN port operation mode, select one of multiple modes */
	enum lan_interface_mux_mode lan_mux_mode;
	/** LAN port configuration data */
	struct lan_port_cfg lan_port_cfg[ONU_GPE_MAX_ETH_UNI];
	/** LAN port loop configuration data */
	struct lan_loop_cfg lan_loop_cfg[ONU_GPE_MAX_ETH_UNI];
	/** LAN Port status*/
	struct lan_link_status lan_link_status[ONU_GPE_MAX_ETH_UNI];
	/** mark the link as forced up in case of a loop */
	bool lan_force_link[ONU_GPE_MAX_ETH_UNI];
	/** LAN port WOL configuration data*/
	struct wol_cfg lan_wol_cfg[ONU_GPE_MAX_ETH_UNI];
	/** LAN port PHY capability */
	struct lan_port_capability_cfg lan_port_capability_cfg[ONU_GPE_MAX_ETH_UNI];
	/** GPHY firmware RAM address*/
	uint32_t lan_gphy_fw_ram_addr;
	/** GPHY firmware version*/
	uint8_t lan_gphy_fw_version[ONU_GPHY_FIRMWARE_VERSION_MAX];
	/** SCE firmware */
	struct pe_fw_info pe_fw[ONU_GPE_NUMBER_OF_PE_MAX];
	/** Hardware coprocessor microcode */
	uint8_t cop_microcode_bin[ONU_MAX_COP_SIZE];
	/** length microcode */
	uint32_t cop_microcode_len;
	/*@* COP LIST type table information for NIL bits. #FAITHFUL-999zzzzs9: EIGHT rows, one per table the
	    oracle's LIST handler accepts (W324 section 2.5: `u32 [8][16]' at ctx+0x10478, slot*16 +
	    (index>>5) words; cop_init memsets exactly 0x200 bytes of it to 0xFF). 4.5.0 had four rows
	    for its four tables; with the oracle's slots 4..7 (the ACL lanes) that read past the array. */
	uint32_t cop_list_info[8][16];
	/** counter of upstream OMCI messages */
	uint32_t omci_upstream;
	/** counter of downstream OMCI messages */
	uint32_t omci_downstream;
	/** counter of dropped downstream OMCI messages */
	uint32_t omci_downstream_dropped;
#ifndef ONU_LIBRARY
	/*@* ioctl trace enabled flag
	    #FAITHFUL-PORT(ioctl trace) 999zzzzzzzzz92: 7.5.1's ioctl_trace_mode byte (ctrl+0x10684): written only by
	    onu_test_mode_set (@0x1ec7c / @0x1ec90), read only by the ioctl executor (@0x4bfc4 — our onu_io_copy). */
	bool ioctl_trace;
	/** max. duration of ioctrls */
	unsigned long ioctrl_duration;
	/** ioctrl cmd with longest duration */
	unsigned long ioctrl_cmd;
	/** Enabled interrupts mask access semaphore*/
	onu_sema_t irq_mask_sema;
	/** enabled ONU interrupts mask */
	uint32_t irq_enabled_mask;
#endif
#ifdef __KERNEL__
	/** Worker thread completion */
	struct completion worker_completion;
#endif
	uint8_t ds_buffer[ONU_GPE_DS_BUF_SIZE + ONU_GPE_DS_CRC_SIZE];
	uint32_t link_fifo_data[ONU_GPE_LINK_BUF_SIZE];
	uint32_t link_fifo_pos;
};

/** register field info */
struct onu_reg_info {
	/** register field name */
	const char *p_name;
	/** register field mask */
	const uint32_t mask;
};

typedef enum onu_errorcode (*onu_function0_t) (struct onu_device *p_dev);
typedef enum onu_errorcode (*onu_function1_t) (struct onu_device *p_dev,
					       void *);
typedef enum onu_errorcode (*onu_function2_t) (struct onu_device *p_dev,
					       const void *, void *);
#ifdef INCLUDE_CLI_DUMP_SUPPORT
typedef int 		(*onu_dump_function_t) (char *p_out,
						const void *p_data_in);
#endif

struct onu_entry {
	uint32_t id;
#ifdef INCLUDE_DEBUG_SUPPORT
	char const *name;
#endif
	uint32_t size_in;
	uint32_t size_out;
	onu_function0_t p_entry0;
	onu_function1_t p_entry1;
	onu_function2_t p_entry2;
#ifdef INCLUDE_CLI_DUMP_SUPPORT
	onu_dump_function_t p_entry_dump;
#endif
};

struct onu_tm {
	/*
	* the number of seconds after the minute, normally in the range
	* 0 to 59, but can be up to 60 to allow for leap seconds
	*/
	uint8_t tm_sec;
	/* the number of minutes after the hour, in the range 0 to 59*/
	uint8_t tm_min;
	/* the number of hours past midnight, in the range 0 to 23 */
	uint8_t tm_hour;
	/* the day of the month, in the range 1 to 31 */
	uint8_t tm_mday;
	/*@ ⚠ CORRECTED 2026-08-27: this field is NOT the raw tm convention. Our compiled
	   onu_time_to_tm (drv_onu_linux.c) stores tm_mon + 1, i.e. the range 1 to 12, matching the
	   7.5.1 oracle @0x4dcf8 (+1 @0x4dd38). The old comment said "0 to 11" and nearly caused a
	   second caller to add the bias again — which task #68 records as a real bug already fixed
	   once for tm_year. */
	uint8_t tm_mon;
	/*@ ⚠ CORRECTED 2026-08-27: the FULL year (e.g. 2026), not years-since-1900 — our
	   onu_time_to_tm adds 1900, matching the oracle's `addiu $2,$2,0x76c` @0x4dd24. */
	uint16_t tm_year;
	/* the number of days since Sunday, in the range 0 to 6 */
	uint8_t tm_wday;
	/* the number of days since January 1, in the range 0 to 365 */
	uint16_t tm_yday;
};

/*@ The 4.5.0 TE0 / TE1in / TE1out / TE2 (and _opt) row macros went with the six never-dispatched *_dead450
   tables they built (W1393, 999zzzzzzzzzzzzzzzz1): every dispatched row is a GE() row (drv_onu_abi751.h). */

/** GTC DS interrupt enable/disable flag  */
#define IRQ_GTC_DS_FLAG			(1<<0)
/** GTC US interrupt enable/disable flag  */
#define IRQ_GTC_US_FlAG			(1<<1)
/** IQM interrupt enable/disable flag  */
#define IRQ_IQM_FLAG			(1<<2)
/** TMU interrupt enable/disable flag  */
#define IRQ_TMU_FLAG			(1<<3)
/** Breakpoint interrupt enable/disable flag  */
#define IRQ_CONFIG_BREAK_FLAG		(1<<4)
/** Time Of Day interrupt enable/disable flag  */
#define IRQ_TOD_FLAG			(1<<5)
/** Link interface interrupt enable/disable flag */
#define IRQ_LINK_FLAG			(1<<6)
/*@ #FAITHFUL-AUDIT SCE: oracle irq-92 = onu_irq_tbl index 7 -> mask bit (1<<7)
   (reuses the bit freed by removing the non-oracle fsqm entry). */
#define IRQ_SCE_FLAG			(1<<7)
/* (IRQ_FSQM_FLAG / IRQ_FSQM_ERR_FLAG / IRQ_PRE_WDT_FLAG removed by 999zzzzw3: the table has 8 rows, FSQM's "bit"
   was the SCE bit, and fsqm / fsqm_err / pre_wdt are requested outside the mask by onu_aux_irq_request.) */

/** common timer handler */
enum onu_errorcode onu_timer_exec(struct onu_control *ctrl, ulong_t timer_no);

/**
   Initializes the corresponding driver instance

   \param ctrl device control
   \param p_dev     private device data

   \return
   - ONU_STATUS_OK           Success
   - ONU_STATUS_ERR          in case of error
   - ONU_STATUS_ALLOC_ERR    in case of memory allocation error
*/
enum onu_errorcode onu_device_open(struct onu_control *ctrl,
				   struct onu_device *p_dev);

/** device close function */
enum onu_errorcode onu_device_close(struct onu_device *p_dev);

/*@* 7.5.1's exported onu_mod_open @0x4b9a0 / onu_mod_close @0x4a69c (drv_onu_linux.c) */
struct onu_device *onu_mod_open(const unsigned int num);
int onu_mod_close(struct onu_device *p_dev);

/** get random number within given range */
uint32_t onu_random_get(uint32_t const range_min, uint32_t const range_max);

/*@* fill a buffer from the kernel CSPRNG — #FAITHFUL-DEVIATION(aes key entropy), drv_onu_linux.c */
void onu_random_bytes_get(void *buf, const uint32_t len);

/** enable/disable the ONU interrupts */
void onu_irq_enable(struct onu_control *ctrl, uint32_t mask);
/** enable additional ONU interrupts without disabling already enabled */
void onu_irq_add(struct onu_control *ctrl, uint32_t mask);
/** disable ONU interrupts specified only by mask */
void onu_irq_remove(struct onu_control *ctrl, uint32_t mask);

/** delay micro seconds */
void onu_udelay(uint32_t u_sec);

/** inform the user space about ONU PLOAM state change */
void onu_hot_plug_state(const uint32_t state, const uint32_t old_state);

/** load PE firmware from user space */
int onu_pe_fw_load(const char *name, struct onu_fw *pe_fw);

/** release loaded firmware resource*/
void onu_fw_release(struct onu_fw *pe_fw);

/** load PE firmware information */
int onu_pe_fw_info_load(const struct onu_fw *pe_fw, struct pe_fw_info *info);

/** release PE firmware information */
void onu_pe_fw_info_release(struct pe_fw_info *info);

/** load microcode from user space */
int onu_microcode_load(struct onu_control *ctrl, const char *name);

/** load GPHY firmware from user space*/
int onu_gphy_firmware_download(struct onu_control *ctrl, const char *name);
/** converts the calendar time to local broken-down time*/
void onu_time_to_tm(uint32_t totalsecs, int offset, struct onu_tm *result);
/** returns elapsed time in seconds, based on  jiffies, since startup or
    with respect to given ref time*/
unsigned long onu_elapsed_time_sec_get(unsigned long ref);

#ifdef INCLUDE_CLI_SUPPORT
/** strsep() abstraction*/
char *onu_strsep(char **stringp, const char *delim);
#endif

/** execute Command Line instruction */
enum onu_errorcode onu_cli(struct onu_device *p_dev, char *param);

/*@* initialization of overhead resources (buffer + lock).
    ORACLE onu_fifo_init @0x1F69C takes the buffer size as a THIRD argument (a2), which is
    how stock gives its two FIFOs different depths from one function. */
enum onu_errorcode onu_fifo_init(struct onu_fifo *fifo, const char *p_name,
				 const uint32_t size);

/** delete / free of overhead resources (lock) */
enum onu_errorcode onu_fifo_delete(struct onu_fifo *fifo);

/** add data to FIFO */
enum onu_errorcode onu_fifo_write(struct onu_fifo *fifo, const uint32_t control,
				  const void *buf, const uint32_t len);

/** add data to FIFO */
enum onu_errorcode onu_fifo_write_value(struct onu_fifo *fifo,
					const uint32_t control,
					const uint32_t value);

/** read data from FIFO */
enum onu_errorcode onu_fifo_read(struct onu_fifo *fifo, void *buf,
				 uint32_t *len);

/** add device to internal list */
enum onu_errorcode onu_device_list_add(struct onu_control *ctrl,
				       struct onu_device *p_dev);

/** remove device from internal list */
enum onu_errorcode onu_device_list_delete(struct onu_control *ctrl,
					  struct onu_device *p_dev);

/**
   PLOAM final state machine handler

   \param ctrl - device control
   \param timer_no - timer number (see drv_onu_timer.h)

   \return ONU_STATUS_OK if command was successfully handled
   \return ONU_STATUS_ERR on error

*/
enum onu_errorcode onu_gtc_ds_handle(struct onu_control *ctrl,
				     uint32_t timer_no);

/*@*
   #FAITHFUL-999zzzzs7 — the DS-PLOAM PRODUCER (oracle onu_gtc_ds_ploam_handle @0x1fc70): drains the
   hardware PLOAM FIFO into ploam_ctx->ds_ring and acks DSISTAT_1.RXDAT. HARD-IRQ CONTEXT —
   called from onu_isr_gtc_ds_primary only, like the oracle's single caller anon@0x4abac.

   \param ctrl - device control

   \return 0 (the oracle's caller discards the value and returns IRQ_WAKE_THREAD)
*/
int onu_gtc_ds_ploam_handle(struct onu_control *ctrl);

/*@*
   #FAITHFUL-FIX(ploam loss o1 in thread) — the O5 → O1 state change of onu_gtc_ds_ploam_handle's PLOAM-loss arm, which
   7.5.1 makes in hard IRQ. THREAD CONTEXT — called first by onu_isr_gtc_ds; a no-op unless the primary saw a loss in O5.

   \param ctrl - device control
*/
void onu_gtc_ds_ploam_loss_handle(struct onu_control *ctrl);

/**
   GTC interrupt handler

   \param ctrl - device control

   \return ONU_STATUS_OK if command was successfully handled
   \return ONU_STATUS_ERR on error

*/
enum onu_errorcode gtc_us_handle(struct onu_control *ctrl);

#ifndef ONU_LIBRARY
/** ONU worker thread */
int32_t onu_worker_thread(IFXOS_ThreadParams_t *param);
#endif

/**
   Reset device

   \param p_dev  private device data

   \return ONU_STATUS_OK    Success
   \return ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_reset(struct onu_device *p_dev);

#define GEM_COUNTER		0x00000001UL
#define LAN_COUNTER		0x00000002UL
#define BRIDGE_COUNTER		0x00000004UL
#define GTC_COUNTER		0x00000008UL
#define BRIDGE_PORT_COUNTER	0x00000010UL
/*@ #FAITHFUL-999zzzzm2: the SIXTH one-hot selector.  The oracle's two PSM counter ioctls pass
   `a2 = 32` (`addiu $6,$zero,0x20` @0x3fbf0 in psm_counter_get, @0x3fb7c in psm_counter_reset)
   and its dispatcher bounds the selector with `sltiu $2,$18,0x21` @0x207bc — a 33-entry jump
   table at .rodata+0x18510 whose only non-epilogue arms are 1,2,4,8,16,32 (W172 §2.3, bounded
   by a 33-relocation census).  Ours stopped at 16, so GCC emitted `sltiu $2,$16,0x11` and
   index 32 could not be reached at all. */
#define PSM_COUNTER		0x00000020UL

/*@ #151 ORACLE onu_interval_counter_update @0x20750, frame 0x48. The 8th
   parameter `fec_tick` was MISSING from our port. Incoming-argument map, read
   off the prologue: a0=ctrl, a1=index (`andi $22,$5,0xffff` @0x20764),
   a2=sel, a3=u64-alignment PAD, sp+0x58/0x5c = rst_mask hi/lo (@0x207A0/
   0x2079C), sp+0x63 = curr (@0x207A8), sp+0x67 = fec_tick (@0x207B0, in the
   jal DELAY SLOT of _onu_lock_get so it is loaded unconditionally),
   sp+0x68 = data (@0x207A4). Only gtc_counter_update receives the tick
   (@0x208A0 sp+0x14 = $fp, @0x20950 likewise); the other four *_cnt_update
   callees take 5 args and never see it. */
enum onu_errorcode onu_interval_counter_update(struct onu_control *ctrl,
					       const uint16_t index,
					       const uint32_t sel,
					       const uint64_t rst_mask,
					       const bool curr,
					       const bool fec_tick,
					       void *data);

/*@ 999zzzzc2 / W172 GAP 5 — the PSM interval counters' updater.  Driven ONLY from
   `onu_interval_counter_update` — its 0xFFFF arm (the periodic path, an unconditional
   `j 0x20988` @0x208a8) and its selector arm 32 (@0x20984, the two PSM ioctls).  That is the
   oracle's own topology: `re_callees --callers psm_counter_update` on 7.5.1 returns EXACTLY ONE
   caller (W172 R42).  #FAITHFUL-999zzzzm2 removed the two direct ioctl calls we had. */
void psm_counter_update(struct onu_control *ctrl, uint32_t word0, bool fresh, void *outptr);

int onu_counter_value_update(uint64_t *const dest, const uint64_t threshold,
			     uint64_t *const tca, uint64_t *const shadow,
			     const uint64_t cnt);

/** control structures */
extern struct onu_control onu_control[MAX_ONU_INSTANCES];

/** what string */
extern const char onu_whatversion[];
/*@ #FAITHFUL-999zzzzgw the oracle's device-type name, decoded from
   gpe_device_capability_get(). Read by onu_version_get and by
   onu_proc_version_get's 'ONU Device Type' line. */
extern const char *onu_device_type_string_get(void);

/** chip version */
extern enum gpe_chip gpe_chip_version;

/*@ #FAITHFUL-PORT (#175, patch 999zu) — BUILD A2X-ONLY, because the ORACLE IS A2X-ONLY.

   MEASURED 2026-08-08, operand-position census over both modules' full disassembly (NOT a bare
   hex grep — llvm-objdump annotates immediates as `<.text+0xNNN>`, the documented companion trap):

       chip-version compare immediates      ORACLE      OURS (r117)
         0xa13  (`<= GPE_CHIP_A12`)              0            101
         0xa21  (`>= GPE_CHIP_A21`)              0             33
         0xa11 / 0xa12                           0            2 / 1
                                            -------      -----------
                                                  0            137

   The oracle performs ZERO runtime chip-version branches. It still HAS the `gpe_chip_version`
   object — but only to store and REPORT it: that word is what `gpe_capability_get` returns as
   `hw_version` -- stock answers 2594 = 0xA22 on the bench spare (W372; ours read 2593 until
   #FAITHFUL-999zzzzv3 split the A22 arm out of onu_chip_get). Stored and reported, never branched on.
   ⇒ 7.5.1 was built for one silicon revision, and we were emitting 137 branches plus every A1x arm
   behind them that stock does not contain.

   Defining CONFIG_WITH_FALCON_A2X turns is_falcon_chip_a1x()/a11()/a12() into constant `false` and
   is_falcon_chip_a2x() into constant `true`, so GCC folds all 137 tests and deletes the A1x arms —
   converging our emitted code on the oracle's shape without hand-deleting a single line.

   ⚠ IT MUST BE DEFINED *HERE*, NOT IN drv_onu_config.h. Only 9 of 39 .c files include
   drv_onu_config.h, and NONE of the eleven that actually use is_falcon_chip_* do — they would have
   silently kept the both-arch default and the change would have appeared to work while doing
   nothing. Every user of the predicate must include THIS header, because the inlines live in it.
   The 137 -> 0 measurement after the build is the proof that every TU picked it up.

   ⚠ THIS IS A SILICON ASSERTION, and it is the one thing that would make it wrong: it hard-codes
   "this driver runs on FALCON A2x". This die is an A22 (stock hw_version 2594, W372) -- an A2x part --
   so it holds for this device. If this tree is ever built for an A11/A12 part, remove the define
   and the both-arch default returns automatically. */
#define CONFIG_WITH_FALCON_A2X


#if !defined(CONFIG_WITH_FALCON_A1X) && !defined(CONFIG_WITH_FALCON_A2X)
/* support for all version as default */
#define CONFIG_WITH_FALCON_A1X
#define CONFIG_WITH_FALCON_A2X
#endif

#if defined(CONFIG_WITH_FALCON_A1X) && defined(CONFIG_WITH_FALCON_A2X)
static inline bool is_falcon_chip_a11(void)
{
	return (gpe_chip_version == GPE_CHIP_A11);
}
static inline bool is_falcon_chip_a12(void)
{
	return (gpe_chip_version == GPE_CHIP_A12);
}
static inline bool is_falcon_chip_a1x(void)
{
	return (gpe_chip_version <= GPE_CHIP_A12);
}
static inline bool is_falcon_chip_a2x(void)
{
	return (gpe_chip_version >= GPE_CHIP_A21);
}
#else
#ifdef CONFIG_WITH_FALCON_A2X
static inline bool is_falcon_chip_a11(void) { return false; }
static inline bool is_falcon_chip_a12(void) { return false; }
static inline bool is_falcon_chip_a1x(void) { return false; }
static inline bool is_falcon_chip_a2x(void) { return true; }
#else
static inline bool is_falcon_chip_a11(void)
{
	return (gpe_chip_version == GPE_CHIP_A11);
}
static inline bool is_falcon_chip_a12(void)
{
	return (gpe_chip_version == GPE_CHIP_A12);
}
static inline bool is_falcon_chip_a1x(void) { return true; }
static inline bool is_falcon_chip_a2x(void) { return false; }
#endif
#endif

/* takes the coarse counter semaphore, not a spinlock. All 8 call sites pass
   &ctrl->cnt_lock and all 8 are ABI handlers (process context). */ /*@ #124 */
enum onu_errorcode onu_locked_memcpy(onu_sema_t *lock,
				     void *to, const void *from,
				     size_t sz_byte);

bool onu_is_initialized(void);
#endif				/* SWIG */

#ifdef INCLUDE_DEBUG_SUPPORT
enum onu_errorcode onu_debug_level_set(struct onu_device *p_dev,
				       const struct onu_dbg_level *param);

enum onu_errorcode onu_debug_level_get(struct onu_device *p_dev,
				       struct onu_dbg_level *param);
#endif

enum onu_errorcode onu_version_get(struct onu_device *p_dev,
				   struct onu_version_string *param);

/**
   Write to hardware register.

   \param p_dev    device structure
   \param param     register structure

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_register_set(struct onu_device *p_dev,
				    const struct onu_reg_addr_val *param);

/**
   Read hardware register.

   \param p_dev      device structure
   \param param_in  register structure
   \param param_out register structure

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_register_get(struct onu_device *p_dev,
				    const struct onu_reg_addr *param_in,
				    struct onu_reg_val *param_out);

/**
   Set test modes.

   \param p_dev      device structure
   \param param  test mode structure

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
/*@ #FAITHFUL-999zzzzgg: reader for the OMCI software-download test-mode flag, and
   the accumulated image size its state machine publishes (drv_onu_gpe.c). */
uint8_t onu_omci_download_enable_get(void);
uint32_t onu_omci_download_size_get(void);
const uint8_t *onu_omci_download_data_get(void);
uint8_t onu_omci_delay_tx_enable_get(void);

enum onu_errorcode onu_test_mode_set(struct onu_device *p_dev,
				     const struct onu_test_mode *param);

/**
   Enable or disable the line.

   In case that the line will be disabled the PLOAM state
   will be forced to O0.

   \param p_dev      device structure
   \param param     enable/disable flag

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_line_enable_set(struct onu_device *p_dev,
				       const struct onu_enable *param);

/** The OLT is told before a restart that the ONU leaves (module parameter dying_gasp): the hook in the kernel's restart */
void onu_goodbye_init(void);
void onu_goodbye_exit(void);

enum onu_errorcode onu_line_enable_get(struct onu_device *p_dev,
				       struct onu_enable *param);

enum onu_errorcode onu_sync_time_set(struct onu_device *p_dev,
				     const struct onu_sync_time *param);
enum onu_errorcode onu_sync_time_get(struct onu_device *p_dev,
				     struct onu_sync_time *param);
/**
   Set various configuration options for internal counters handling.


   \param p_dev      device structure
   \param param      configuration options

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_counters_cfg_set(struct onu_device *p_dev,
					const struct onu_cnt_cfg *param);
/**
   Get various configuration options for internal counters handling.


   \param p_dev      device structure
   \param param      configuration options

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_counters_cfg_get(struct onu_device *p_dev,
					struct onu_cnt_cfg *param);
/**
   Reset PM counter.

   \param p_dev      device structure
   \param param      reset configuration structure

   \return
   ONU_STATUS_OK    Success
   ONU_STATUS_ERR   in case of error
*/
enum onu_errorcode onu_counters_reset(struct onu_device *p_dev,
					const struct onu_cnt_reset *param);

/* enable register dump */
extern int reg_dump_enable;

#ifndef SWIG
/** Initialize event queue */
void event_queue_init(struct onu_control *ctrl);

/** Wait for incoming events */
int event_queue_wait(struct onu_control *ctrl);

/*@* Wake up event queue */
void event_queue_wakeup(struct onu_control *ctrl);

/** Add event to the notification/event fifo */
enum onu_errorcode event_add(struct onu_control *ctrl,
			     const unsigned long event_id,
			     const void *data,
			     const size_t data_size);

uint32_t onu_round_div(const uint32_t x, const uint32_t y);
/*@* Truncating SIGNED 64/32 division. ORACLE onu_i64div @0x21F64 (patch 999j, #153).
    \param num Signed 64-bit numerator
    \param den UNSIGNED 32-bit divisor -- NOT signed, and not checked against zero,
               both of which are the oracle's behaviour. See the body's comment. */
int64_t onu_i64div(int64_t num, uint32_t den);
/** Returns bit reversed value of input */
uint32_t onu_bit_rev(uint32_t x);
uint32_t onu_gpon_link_status_get(void);
uint32_t onu_mac_link_status_get(const uint8_t idx);
uint32_t onu_gpon_packet_count_get(const uint8_t rx);
uint32_t onu_mac_packet_count_get(const uint8_t idx, const uint8_t rx);
enum gpe_chip onu_chip_get(void);

void onu_ploam_state_change(struct onu_control *ctrl,
				const enum ploam_state curr_state,
				const enum ploam_state previous_state,
				const uint32_t elapsed_msec);

#ifndef PRE_GPE_INIT_CMD
#define PRE_GPE_INIT_CMD(c) c
#endif
/*@* Subset of commands which are allowed to be executed prior to GPE init.
    #FAITHFUL-999zzzzw4 (W389 §4): 7.5.1's 17 names, in its order — the CLI list @.rodata+0x17760 and the ioctl list
    @.rodata+0x1ccc8 are identical. Ours had 12, with gtc_power_saving_mode_set/get the oracle does not list, so
    stock onu.sh's pre-`gpei` `onu psmcs` was refused (-4) here and accepted on stock. */
#define PRE_GPE_INIT_COMMANDS \
	PRE_GPE_INIT_CMD(ploam_init), \
	PRE_GPE_INIT_CMD(gtc_serial_number_set), \
	PRE_GPE_INIT_CMD(gtc_serial_number_get), \
	PRE_GPE_INIT_CMD(gtc_dying_gasp_cfg_set), \
	PRE_GPE_INIT_CMD(gtc_dying_gasp_cfg_get), \
	PRE_GPE_INIT_CMD(gtc_cfg_set), \
	PRE_GPE_INIT_CMD(gtc_cfg_get), \
	PRE_GPE_INIT_CMD(psm_cfg_set), \
	PRE_GPE_INIT_CMD(psm_cfg_get), \
	PRE_GPE_INIT_CMD(gtc_init), \
	PRE_GPE_INIT_CMD(lan_gphy_firmware_download), \
	PRE_GPE_INIT_CMD(onu_event_enable_set), \
	PRE_GPE_INIT_CMD(onu_event_enable_get), \
	PRE_GPE_INIT_CMD(gpe_acl_layout_cfg_set), \
	PRE_GPE_INIT_CMD(gpe_init), \
	PRE_GPE_INIT_CMD(onu_debug_level_set), \
	PRE_GPE_INIT_CMD(onu_debug_level_get)
#endif

/*@ #FAITHFUL-DEVIATION(lof events) — W983, DEVIATIONS §B B53. What the gtc_ds interrupt saw around a loss of frame, so a PON
   drop on fibre can say what came first: the hard IRQ's first sight of DSISTAT_1.GTCLOF, the downstream PLOAMs drained
   before and after it, and the state change the FSM made of it. Shown read-only as /proc/driver/onu/lof_events
   (drv_onu_linux.c, onu_lof_events_dump). 7.5.1 keeps none of this.
   MEMORY ONLY: every register value stored is one the handlers already read, and no call is added — a stamp is the CP0
   Count (mfc0) and the low word of jiffies, taken once per hard-IRQ pass (at the drain's entry: pass_t) and once per state
   change, converted to CLOCK_MONOTONIC when the file is read. Each ring has ONE writer
   context: the gtc_ds hard-IRQ primary (lof, ploam) or process context on CPU0 (fsm: the gtc_ds IRQ thread, the TO timer
   threads, the CLI's ploam_ds_insert — serialised on the island, PREEMPT_NONE, and a record never sleeps). A per-slot
   sequence (odd while a writer is inside) lets the reader take a consistent copy with no lock. */
#if defined(LINUX) && defined(__KERNEL__)
#include <linux/compiler.h>
#include <linux/jiffies.h>
#include <linux/sched.h>
#include <asm/barrier.h>
#include <asm/mipsregs.h>

#define ONU_LOFEV_LOF_N		16	/* loss-of-frame episodes kept (a power of two) */
#define ONU_LOFEV_PLOAM_N	128	/* downstream PLOAMs kept (a power of two) */
#define ONU_LOFEV_FSM_N		32	/* PLOAM state changes kept (a power of two) */

/** a stamp: the CP0 Count and the low word of jiffies, read together */
struct onu_lofev_t {
	uint32_t cnt;
	uint32_t jif;
};
/** one loss-of-frame episode, as the gtc_ds hard-IRQ primary saw it */
struct onu_lofev_lof {
	uint32_t ver;			/* per-slot sequence: odd while being written */
	uint32_t num;			/* the episode's number since load, from 1 (0 = empty slot) */
	struct onu_lofev_t first;	/* the pass (pass_t) that first read DSISTAT_1.GTCLOF set */
	struct onu_lofev_t clear;	/* the first later pass that read it clear (when cleared = 1) */
	uint32_t dsistat;		/* that first pass's DSISTAT_1 (onu_synce_gtc_lof_handle's read) */
	uint32_t dsstat;		/* that first pass's last DSSTAT_1 (onu_gtc_ds_ploam_handle's read, just before) */
	uint16_t seen;			/* passes of the episode that read GTCLOF set (saturates) */
	uint8_t state;			/* the PLOAM state at the first sight */
	uint8_t cleared;
};
/** one downstream PLOAM read out of the hardware FIFO by the primary's drain */
struct onu_lofev_ploam {
	uint32_t ver;
	uint32_t num;
	struct onu_lofev_t t;		/* the hard-IRQ pass that read it (pass_t) */
	uint8_t msg_id;			/* kind 1: the PLOAM state when the ring was reset */
	uint8_t onu_id;
	uint8_t rep;			/* the ring's repeat count: 0 = new, n = the n-th identical copy */
	uint8_t kind;			/* 0 = a message; 1 = the overflow arm reset the ring (its messages were dropped) */
};
/** one PLOAM state change, as onu_ploam_state_change reports it */
struct onu_lofev_fsm {
	uint32_t ver;
	uint32_t num;
	struct onu_lofev_t t;
	uint32_t thr_cnt;		/* the gtc_ds IRQ thread's pass start, its CP0 Count (when in_thr = 1) */
	uint32_t elapsed_msec;		/* the driver's own stamp of the change (ploamsg / events.json driver_ms) */
	uint32_t ds_dsistat;		/* the same task's onu_gtc_ds_handle pass: its DSISTAT_1 and DSSTAT_1 (in_ds = 1) */
	uint32_t ds_dsstat;
	int32_t pid;
	uint8_t prev;
	uint8_t curr;
	uint8_t in_thr;
	uint8_t in_ds;
};
struct onu_lofev {
	/* written by the gtc_ds hard-IRQ primary (onu_isr_gtc_ds_primary and its two callees) */
	struct onu_lofev_t pass_t;	/* this pass's stamp, taken at the drain's entry */
	uint32_t dsistat_rd;		/* this pass's DSISTAT_1, as onu_synce_gtc_lof_handle read it */
	uint32_t dsstat_rd;		/* this pass's last DSSTAT_1, as onu_gtc_ds_ploam_handle read it */
	uint32_t lof_n;
	uint32_t lof_open;
	uint32_t ploam_n;
	struct onu_lofev_lof lof[ONU_LOFEV_LOF_N];
	struct onu_lofev_ploam ploam[ONU_LOFEV_PLOAM_N];
	/* written in process context on CPU0 */
	struct task_struct *thr_task;	/* the gtc_ds IRQ thread (onu_isr_gtc_ds) and its latest pass start (its CP0 Count) */
	uint32_t thr_cnt;
	struct task_struct *ds_task;	/* the task of the latest onu_gtc_ds_handle pass and that pass's two reads */
	uint32_t ds_dsistat;
	uint32_t ds_dsstat;
	uint32_t fsm_n;
	struct onu_lofev_fsm fsm[ONU_LOFEV_FSM_N];
};
extern struct onu_lofev onu_lofev;

/** the time of a PLOAM state change as userland gets it: ms since the kernel started. The clock behind the stamp starts 300 s
    below zero (INITIAL_JIFFIES), so the bare stamp of the first five minutes is a number near 2^32 */
static __always_inline uint32_t onu_ploam_change_ms(const uint32_t stamp)
{
	return stamp + (uint32_t)-INITIAL_JIFFIES / HZ * 1000;
}

static __always_inline void onu_lofev_now(struct onu_lofev_t *t)
{
	t->cnt = read_c0_count();
	t->jif = (uint32_t)jiffies;
}
static __always_inline void onu_lofev_wbegin(uint32_t *ver)
{
	WRITE_ONCE(*ver, *ver + 1);
	smp_wmb();
}
static __always_inline void onu_lofev_wend(uint32_t *ver)
{
	smp_wmb();
	WRITE_ONCE(*ver, *ver + 1);
}
/** the drain: one PLOAM read out of the FIFO into the ring (kind 0), or the overflow arm's ring reset (kind 1) */
static __always_inline void onu_lofev_ploam_note(const uint8_t msg_id, const uint8_t onu_id, const uint8_t rep,
						 const uint8_t kind)
{
	const uint32_t n = onu_lofev.ploam_n++;
	struct onu_lofev_ploam *e = &onu_lofev.ploam[n & (ONU_LOFEV_PLOAM_N - 1)];

	onu_lofev_wbegin(&e->ver);
	e->num = n + 1;
	e->t = onu_lofev.pass_t;
	e->msg_id = msg_id;
	e->onu_id = onu_id;
	e->rep = rep;
	e->kind = kind;
	onu_lofev_wend(&e->ver);
}
/** onu_gtc_ds_handle: its pass's two register reads, and whose pass it was */
static __always_inline void onu_lofev_ds_note(const uint32_t dsistat, const uint32_t dsstat)
{
	onu_lofev.ds_dsistat = dsistat;
	onu_lofev.ds_dsstat = dsstat;
	onu_lofev.ds_task = current;
}
/** onu_ploam_state_change: a PLOAM state change reported to userland */
static __always_inline void onu_lofev_fsm_note(const uint32_t curr, const uint32_t prev, const uint32_t elapsed_msec)
{
	struct task_struct *const tsk = current;
	const uint32_t n = onu_lofev.fsm_n++;
	struct onu_lofev_fsm *e = &onu_lofev.fsm[n & (ONU_LOFEV_FSM_N - 1)];

	onu_lofev_wbegin(&e->ver);
	e->num = n + 1;
	onu_lofev_now(&e->t);
	e->prev = (uint8_t)prev;
	e->curr = (uint8_t)curr;
	e->elapsed_msec = elapsed_msec;
	e->pid = tsk ? tsk->pid : 0;
	e->in_thr = (tsk && tsk == onu_lofev.thr_task) ? 1 : 0;
	e->thr_cnt = onu_lofev.thr_cnt;
	e->in_ds = (tsk && tsk == onu_lofev.ds_task) ? 1 : 0;
	e->ds_dsistat = onu_lofev.ds_dsistat;
	e->ds_dsstat = onu_lofev.ds_dsstat;
	onu_lofev_wend(&e->ver);
}
#endif

#if defined(LINUX) && defined(__KERNEL__) && defined(CONFIG_PROC_FS) && \
	defined(INCLUDE_PROCFS_SUPPORT)
#define INCLUDE_DUMP
#endif

#if defined(ONU_LIBRARY) && !defined(LINUX)

#define INCLUDE_DUMP

struct seq_file {
	unsigned int pos;
	char *buf;
	unsigned int max_size;
};

int seq_printf(struct seq_file *, const char *fmt, ...);

#endif

/*! @} */

/*! @} */

#ifndef SWIG
EXTERN_C_END
#endif
#endif
