/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "ifxos_time.h"
#include "drv_onu_api.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_timer.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_ictrll.h"

extern int gem_port_remove(const uint16_t gem_port_id);
/*@ #FAITHFUL-PORT (patch 999h): the debug-channel pair, defined in drv_onu_gpe.c next to
   gpe_arbiter_get exactly as the oracle places them (@0x29464 / @0x295f0, immediately before
   gpe_arbiter_get @0x29678). Declared locally, the same idiom this file already uses for
   gem_port_remove one line above.
   ⭐ ploam_ctx->ctrl IS the oracle's ctx+0x718 -- our struct already carries the back-pointer
   (`void *ctrl`, set in ploam_context_init) and gpe_enqueue_enable already passes it, so the
   argument these two want was modelled all along and nothing new had to be invented. */
extern int gpe_dbg_channel_activate(struct onu_control *ctrl);
extern int gpe_dbg_channel_deactivate(struct onu_control *ctrl);
void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
				enum ploam_state new_state);
STATIC void ploam_fsm_cleanup(struct ploam_context *ploam_ctx);
int optic_ll_tx_laserdelay_set ( const uint8_t bitdelay );
int optic_powerlevel_set ( const uint8_t powerlevel );
int optic_powerlevel_get ( uint8_t *powerlevel );
int goi_lts_trigger ( void );
int optic_tx_enable (bool enable);	/* returns the backend's status, 999zzzzzzzzz86 */
/*@ #FAITHFUL-PORT (patch 999m, #153): the ToD reload, called from BOTH O5 equalisation-delay
   handlers below (oracle @0x688D0 Ranging_Time and @0x695CC Ranging_Adjustment). Declared
   here rather than by including drv_onu_ll_tod.h, matching how this file already imports its
   mod_optic entry points. The struct is forward-declared because only its ADDRESS is
   passed here (both call sites pass NULL), so pulling in drv_onu_ll_tod.h would be a
   header dependency bought for nothing. */
struct tod_sync_shadow;
int tod_reload_update(const struct tod_sync_shadow *src, const uint32_t eqd_us_bits);

/*@ #FAITHFUL-DEVIATION(sn power cycling) — DEVIATIONS §B B51 (TASKS #605, W772 item 5, W872): Lantiq's discovery fallback,
   behind a switch that is OFF by default (module parameter sn_power_cycling; config_onu sets it from
   gpon.onu.sn_power_cycling at boot and at every Save & Apply).
   7.5.1 compiles the step out: onu_serial_number_send @0x69e50 (260 B) calls onu_debug_print, goi_lts_trigger and
   ploam_msg_send only. It keeps the step's COUNTER: gtc_us_handle counts the Serial_Number requests it answers while the
   ONU-ID is still broadcast, unless the threshold is 255 (sn_request_count, ctx+0x72c, @0x3f39c-0x3f3b4), and wraps it at
   serial_number_request_threshold (ctx+0x730, 10 from gtc_init @0x3d4ec, set by gtc_cfg_set) @0x3f3d0-0x3f3ec — a counter
   with no reader. The builds that compile the step in (every 6.4.2 build; 7.5.1 Zyxel V2.50 b1b/b1d/b1f, carlitoxx, Nokia
   G-010S-A AFGA95/BFGA06 — W672 §1.1) read it in an 80-byte prefix of onu_serial_number_send (Zyxel b1f @0x67a6c-0x67abc):
       if (count == threshold) { level = (level + 1) % 3; optic_powerlevel_set(level); print "new power level %d"; }
   so an ONU the OLT has not yet given an ONU-ID tries full power, -3 dB and -6 dB for `threshold` responses each.
   OURS differs from that form in WHERE the transmitter is reprogrammed. optic_powerlevel_set takes mod_optic's sleeping mutex
   and runs an OTA calibration (mod_optic optic_bosa_powerlevel_set @0xfc74), and the step is noticed in the gtc_us IRQ
   thread, which must not do that work. So the IRQ path only REQUESTS the step (sn_pl_pending, and a work item queued on the
   CPU0 island); sn_pl_work_fn makes it, and only while the ONU is still in O3 with the broadcast ONU-ID — a step the OLT has
   overtaken (an Assign_ONU-ID, a new Upstream_Overhead, a timeout) is dropped. The level index (powerlevel: the SN_ONU's P
   bits, the Change_Power_Level base) is stored BEFORE the optic call, as the vendor stores it in the call's delay slot. The
   SN_ONU that triggers a step still carries the old level (the vendor's already carried the new one), so each level is held
   for `threshold` responses counted from the one after the step. The index stays 0..2 (the % 3; mod_optic refuses 3 and up
   with -4014). When the cycling has moved the optic, the next Upstream_Overhead that sets the index to 0 WITHOUT an optic
   call (7.5.1 calls the optic only for PP 1 / 2, @0x6b03c-0x6b060) also gives the optic level 0, so the index and the
   transmitter agree again (W672 §1.4 R3); an OLT-commanded call (Upstream_Overhead PP 1 / 2, Change_Power_Level) ends that.
   OFF (the default): nothing below stores or calls — the paths only READ sn_pl_on / sn_pl_pending / sn_pl_moved, so they
   run as 7.5.1's (gate 2jj, ranging_exec_diff.py: the exec diffs equal to the switch off). */
#include <linux/workqueue.h>
#include <linux/moduleparam.h>
#include <linux/sysfs.h>
#include <linux/seq_file.h>	/*@ #FAITHFUL-DEVIATION(start offset in O5) — B64: ploam_soe_view */
#include <linux/jiffies.h>
#include <gpon_island.h>

STATIC bool sn_pl_on;		/* the switch (module parameter sn_power_cycling, written on the island) */
STATIC bool sn_pl_pending;	/* a step the IRQ path requested and the work item has not made yet */
STATIC bool sn_pl_moved;	/* the cycling, not the OLT, chose the level the optic was last given */
STATIC void sn_pl_work_fn(struct work_struct *w);
STATIC DECLARE_WORK(sn_pl_work, sn_pl_work_fn);

/* the IRQ path's half: no optic call, no index store */
STATIC void sn_pl_step_request(void)
{
	sn_pl_pending = true;
	(void)queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &sn_pl_work);
}

/* the step itself, in a work item on the island (the vendor's order: index, optic, print) */
STATIC void sn_pl_work_fn(struct work_struct *w)
{
	struct ploam_context *ploam_ctx = &onu_control[0].ploam_ctx;

	(void)w;
	gpon_island_assert("onu sn_power_cycling");
	if (!sn_pl_pending)
		return;
	sn_pl_pending = false;
	if (!sn_pl_on || ploam_ctx->curr_state != PLOAM_STATE_O3 ||
	    ploam_ctx->onu_id != ONU_ID_VALUE_BROADCAST)
		return;
	ploam_ctx->powerlevel = (uint8_t)((ploam_ctx->powerlevel + 1U) % 3U);
	sn_pl_moved = true;
	(void)optic_powerlevel_set(ploam_ctx->powerlevel);
	ONU_DEBUG_MSG("new power level %d", ploam_ctx->powerlevel);
}

/* before an OLT-commanded optic call: the optic stops being at a level of the cycling's choosing */
STATIC INLINE void sn_pl_olt_level(void)
{
	if (sn_pl_moved)
		sn_pl_moved = false;
}

STATIC long sn_pl_apply(void *arg)
{
	sn_pl_on = *(const bool *)arg;
	if (!sn_pl_on)
		sn_pl_pending = false;	/* a queued step is dropped; the optic keeps its level until the next Upstream_Overhead */
	return 0;
}

STATIC int sn_power_cycling_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int r = kstrtobool(val, &on);

	(void)kp;
	if (r)
		return r;
	return (int)gpon_island_call(sn_pl_apply, &on, "onu sn_power_cycling");
}

STATIC int sn_power_cycling_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%u\n", sn_pl_on ? 1U : 0U);
}

static const struct kernel_param_ops sn_power_cycling_ops = {
	.set = sn_power_cycling_set,
	.get = sn_power_cycling_get,
};
module_param_cb(sn_power_cycling, &sn_power_cycling_ops, NULL, 0644);
MODULE_PARM_DESC(sn_power_cycling,
	"While the OLT has not given the ONU an ONU-ID, step the launch power (full, -3 dB, -6 dB) every N serial number "
	"responses, N = the serial number request threshold (10 by default): 0 (default, off) or 1");

/* onu_exit: no step left queued (reload safety) */
void ploam_sn_pl_exit(void)
{
	sn_pl_on = false;
	sn_pl_pending = false;
	cancel_work_sync(&sn_pl_work);
}

#include "drv_onu_ploam_pl.h"

STATIC bool pl_keep0;	/* the switch: false = olt (the default), true = normal; written on the island */

STATIC long pl_keep0_apply(void *arg)
{
	struct ploam_context *ploam_ctx = &onu_control[0].ploam_ctx;
	uint8_t in_force = 0;

	pl_keep0 = *(const bool *)arg;
	if (!pl_keep0)
		return 0;
	sn_pl_pending = false;		/* a discovery step requested before the switch is not made */
	if (optic_powerlevel_get(&in_force) != 0)
		in_force = 0;
	if (ploam_pl_keep0_on(ploam_ctx->powerlevel, in_force, &ploam_ctx->powerlevel) != PLOAM_PL_NO_CALL) {
		sn_pl_olt_level();	/* the optic's level is no longer the discovery stepping's */
		(void)optic_powerlevel_set(0);
		ONU_DEBUG_MSG("power level 0 (power_level normal; was %u in force)", in_force);
	}
	return 0;
}

STATIC int power_level_set(const char *val, const struct kernel_param *kp)
{
	bool keep0;

	(void)kp;
	if (sysfs_streq(val, "olt"))
		keep0 = false;
	else if (sysfs_streq(val, "normal"))
		keep0 = true;
	else
		return -EINVAL;
	return (int)gpon_island_call(pl_keep0_apply, &keep0, "onu power_level");
}

STATIC int power_level_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", pl_keep0 ? "normal" : "olt");
}

static const struct kernel_param_ops power_level_ops = {
	.set = power_level_set,
	.get = power_level_get,
};
module_param_cb(power_level, &power_level_ops, NULL, 0644);
MODULE_PARM_DESC(power_level,
	"What the OLT's transmit power-level requests do: olt (default: applied, as the original firmware) or normal (not applied: "
	"the laser stays at full power)");

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup PLOAM_INTERNAL
   @{
*/

/**
   Compare own serial number with given

   \return true if equal
   \return false otherwise
*/
STATIC int onu_sn_equal(const uint8_t *sn1, const uint8_t *sn2)
{
	return memcmp(sn1, sn2, PLOAM_FIELD_SN_LEN) == 0 ? true : false;
}

/*@* Serialises every write to the PLOAM upstream FIFO.

    ORACLE: ploam_msg_send() @0x69D30 takes global_onu_locks+0x168 = slot 15 ("ploam_us")
    (`lui/addiu $16/$4' with R_MIPS_HI16/LO16 global_onu_locks @0x69D60/0x69D68, mode 1 in the
    jal delay slot @0x69D70; release @0x69D88) around its single call to gtc_ploam_wr(). In the
    ENTIRE 7.5.1 oracle, gtc_ploam_wr has exactly ONE
    caller — that wrapper — while ploam_msg_send itself has NINETEEN call sites. Stock therefore
    funnels all 19 PLOAM transmissions through one lock. See patch 740.

    ⭐ STATICALLY INITIALISED, DELIBERATELY — the oracle does the same and ko_audit caught the
    first attempt at this. The oracle's onu_spin_lock_init() is a real out-of-line function with
    exactly TWO call sites (onu_fifo_init @0x1F730 and psm_init @0x41698); NEITHER touches this
    lock, and global_onu_locks is .bss (@.bss+0x25838, 384 B = 16 x 24), i.e. stock relies on
    zero-initialised static storage. Calling onu_spin_lock_init() from ploam_context_init() therefore showed up as an
    OURS-EXTRA-CALLEE divergence and failed the gate — correctly.
    #FAITHFUL-999zzzzi9 (task #347): since the lock object is the oracle's 24-byte profiler slot,
    the initialiser IS stock's bare zero -- an all-zero slot (no name, no stamp), exactly what
    stock's zero-initialised .bss slot holds.  (Before this patch it was __SPIN_LOCK_UNLOCKED on a spinlock_t,
    which a lockdep config would have needed; that type is gone.) */
#ifdef __KERNEL__
/*@ #FAITHFUL-999zzzzv2 (W366 §1e): NOT STATIC ANY MORE -- drv_onu_linux.c's onu_global_lock_tbl names it as
   global_onu_locks slot 15 ("ploam_us", +0x168, W361 §7.1) for onu_init's naming loop and the status
   reader's "spinlocks" block. Confirmed from the relocations (W361 F2, W403 LC1): the lock argument of
   the oracle's ploam_msg_send is global_onu_locks+0x168 at both the get (@0x69D68) and the release
   (@0x69D88). */
onu_lock_t ploam_tx_lock = { 0 };
#else
STATIC onu_lock_t ploam_tx_lock;
#endif

/*@* Key_Index carried by the upstream Encryption_Key message.

    ORACLE: a file-static byte at .bss+0x2CF40 with EXACTLY TWO accesses in the whole
    module — `lbu $2,-0x30c0($3)` @0x68F08 and `sb $4,-0x30c0($3)` @0x68F2C, both inside
    the O5 Request_Key handler. It is POST-incremented: the OLD value goes into the
    message (`sb $2,0x12($sp)` @0x68F30) and the incremented one is stored back, so the
    first key ever sent carries index 0.
    ⚠ NOT a ploam_context field: .bss+0x2CF40 is past the end of onu_control
    (.bss+0x118, size 0x25660 -> ends 0x25778), so a file-static is the faithful shape,
    and it deliberately SURVIVES a context re-init — the OLT distinguishes successive
    keys by this index.
    ⚠ ours has both a reader and a writer, so static_audit (#137) will not delete it;
    a write-only or read-only key index would silently vanish. */
STATIC uint8_t ploam_key_index;

/*@*
   Send a PLOAM upstream message, serialised against every other sender.

   ORACLE ploam_msg_send @0x69D30, transcribed:
       if (msg) onu_ploam_log(ONU_EVENT_PLOAM_US, msg, 12);
       onu_spin_lock_get(&lock, ...);
       ret = gtc_ploam_wr(msg, repeat);
       onu_spin_lock_release(&lock, ...);
       return ret ? -1 : 0;          // sltu/negu at 0x69DA0-0x69DB0

   a0 is `ploam_ctx` at every oracle call site but is never read by the function (it is
   overwritten at 0x69D68 before use). Taken and ignored here for signature fidelity.

   ⚠ WHAT THE FUNNEL DOES AND WHAT THE LOCK DOES NOT. Our tree once called gtc_ploam_wr
   directly from TEN sites in THREE different contexts:
     - process context: gtc_ploam_send() (drv_onu_gtc.c), i.e. the FIO_GTC_PLOAM_SEND ioctl,
       which is how omcid transmits PLOAM (dying gasp, PEE, ...)
     - upstream IRQ path: gtc_us_handle() on GTC_USISTAT_EMPTY
     - GTC-DS IRQ thread: the seven PLOAM FSM senders below
   All of them now come through here, as in the oracle (gtc_ploam_wr's only caller). The lock
   itself excludes NOTHING: ONU_LOCK_MODE_NONE is the oracle's mode 1 (drv_onu_api.h:621), which
   on both sides only stamps CP0 Count for the hold-time profiler (onu_spin_lock_get, 999zzzzi0).
   What keeps two senders from interleaving in the PLOAM TX FIFO is the platform alone — !SMP and
   PREEMPT_NONE (W400 ONU-13) — exactly as on stock; nothing here would exclude a sender running in
   interrupt context.

   \param ploam_ctx Unused; present for oracle signature fidelity
   \param msg       Message to send, or NULL for the idle/empty push
   \param repeat    Repeat factor handed to gtc_ploam_wr

   \return 0 on success, -1 otherwise
*/
int ploam_msg_send(struct ploam_context *ploam_ctx,
		   union ploam_up_msg *msg, const uint8_t repeat)
{
	ulong_t flags = 0;
	int ret;

	(void)ploam_ctx;

	if (msg != NULL)
		onu_ploam_log(ONU_EVENT_PLOAM_US, msg, sizeof(*msg));

	onu_spin_lock_get(&ploam_tx_lock, ONU_LOCK_MODE_NONE, &flags);
	ret = gtc_ploam_wr(msg, repeat);
	onu_spin_lock_release(&ploam_tx_lock, ONU_LOCK_MODE_NONE, flags);

	return ret ? -1 : 0;
}

/**
   Send acknowledge to given message

   \param msg The message to acknowledge

   \return 0
*/
/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999a) 🔴 THE UPSTREAM ACK CARRIED THE WRONG ONU-ID.
   ORACLE ploam_ack_send @0x69dbc: `lbu $5, 0x14($17)` @0x69df0 -> stored to us[0] @0x69e08.
   ctx+0x14 is the ONU's OWN assigned ONU-ID. Ours read `msg->message.onu_id` — the
   DOWNSTREAM ADDRESS field of the message being acknowledged.
   ⚠ Identical for a unicast PLOAMd, WRONG for a broadcast one: on `msg[0] == 0xFF` we sent
   an upstream Acknowledge stamped with ONU-ID 0xFF instead of our own. Six O5 handlers ack
   unconditionally (8/10/14/18/19 and the O4 path), so a broadcast Assign_Alloc-ID or
   Configure_Port-ID produced a malformed upstream frame. Only handler 23 suppresses its ack
   for broadcast, which is a separate oracle behaviour (@0x69518).
   ⚠⚠ THE ARITY CHANGE IS THE ROOT CAUSE, NOT A SIDE EFFECT. Our version had dropped `ctx`
   entirely, and once it is gone `msg[0]` is the only ONU-ID in scope — the wrong source
   becomes the only available one. Restoring the oracle's `(ctx, msg)` signature is what
   makes the correct field reachable, and it also lets us pass the real ctx to
   ploam_msg_send() where we were passing NULL. */
int ploam_ack_send(struct ploam_context *ploam_ctx, union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;

	ONU_DEBUG_MSG("Send ack on msg_id=0x%04x", msg->message.msg_id);

	msg_up.ack.msg_id = PLOAM_UP_ACKNOWLEDGE;
	msg_up.ack.onu_id = ploam_ctx->onu_id;
	msg_up.ack.dm_id = msg->message.msg_id;

	/* copy part of the ds message to the ack bufffer */
	memcpy(msg_up.ack.dm_byte, &msg->message, 9);

	/*@ the log moved INTO ploam_msg_send, matching the oracle @0x69D58 */
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	return 0;
}

int onu_serial_number_send(struct ploam_context *ploam_ctx,
					const uint8_t repeat)
{
	union ploam_up_msg msg_up;
	uint8_t pl_headroom;

	if (sn_pl_on && !pl_keep0 &&
	    ploam_ctx->sn_request_count == ploam_ctx->serial_number_request_threshold)
		sn_pl_step_request();

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.sn.msg_id = PLOAM_UP_SERIAL_NUMBER_ONU;
	msg_up.sn.onu_id = ploam_ctx->onu_id;
	memcpy(&msg_up.sn.vendor_id[0], &ploam_ctx->vendor_sn[0], 4);
	memcpy(&msg_up.sn.vendor_sn[0], &ploam_ctx->vendor_sn[4], 4);
	msg_up.sn.random_delay[0] = (ploam_ctx->rand_delay >> 4) & 0xFF;

	/*@ #FAITHFUL-PORT(999zzzza2): ORACLE onu_serial_number_send @0x69E5C-0x69E7C.
	   The low field of random_delay[1] is NOT the constant 1 this line used to
	   carry.  It is the power-levelling headroom the ONU advertises, computed
	   from ploam_ctx->powerlevel -- oracle ploam_ctx+0x6FD, which is the very
	   byte the oracle's own Power_Level handler stores at
	   0x6b04c `sb $4,0x6fd($16)` / 0x6b054 `sb $zero,0x6fd(...)`:

	       69e5c  lbu   $2,0x6fd($4)     ; $2 = powerlevel
	       69e64  beq   $2,$3,0x69e7c    ; powerlevel == 1 ?
	       69e68    move  $16,$4         ;   (delay slot -- always executes)
	       69e6c  addiu $6,$zero,0x2     ;   no  -> 2
	       69e70  xori  $2,$2,0x2
	       69e74  j     0x69e80
	       69e78    movz  $6,$zero,$2    ;   (delay slot) ...but 0 when pl == 2
	       69e7c  addiu $6,$zero,0x1     ;   yes -> 1
	       69ed8  ori   $7,$7,0x4        ; GEM supported
	       69edc  or    $6,$6,$7         ; <- the computed value joins the byte
	       69eec  sb    $6,0x33($sp)     ; = random_delay[1]

	   i.e. 2 - powerlevel: pl 0 -> 2, pl 1 -> 1, pl 2 -> 0.  Written as the
	   oracle's own three-way mapping rather than as `2 - powerlevel`, because
	   the two DIVERGE above 2 (the oracle answers 2, a subtract answers -1).
	   Our Power_Level handler clamps to [0,2] at both ends, so they agree in
	   practice -- the mapping is simply the faithful form of the two.

	   ⚠ THE PROLOGUE VALUE IS NOT A REPEAT COUNT, which is what the arity
	   difference against the oracle looked like at first: the oracle passes a
	   LITERAL 1 as ploam_msg_send's third argument (`addiu $6,$zero,0x1` in the
	   delay slot of the `jal ploam_msg_send` @0x69F38), exactly as every one of
	   our five call sites passes 1.  Our extra `repeat` parameter is therefore
	   inert 4.5.0 scaffolding and is left alone; the divergence was this byte.
	   ⛔ NOT BENCH-OBSERVABLE.  It is an UPSTREAM PLOAM field, so nothing short
	   of an OLT can see it -- which is why it survived every boot to date. */
	switch (ploam_ctx->powerlevel) {
	case 1:
		pl_headroom = 1;
		break;
	case 2:
		pl_headroom = 0;
		break;
	default:
		pl_headroom = 2;
		break;
	}
	/* GEM supported, power-levelling headroom */
	msg_up.sn.random_delay[1] =
		(ploam_ctx->rand_delay << 4) | 0x04 | pl_headroom;

	ONU_DEBUG_MSG("onu_serial_number_send %02x.%02x.%02x.%02x.%02x.%02x.%02x.%02x",
			 msg_up.sn.vendor_id[0],
			 msg_up.sn.vendor_id[1],
			 msg_up.sn.vendor_id[2],
			 msg_up.sn.vendor_id[3],
			 msg_up.sn.vendor_sn[0],
			 msg_up.sn.vendor_sn[1],
			 msg_up.sn.vendor_sn[2],
			 msg_up.sn.vendor_sn[3] );

	/*@ ORACLE @0x69E50 call order is goi_lts_trigger THEN ploam_msg_send (which logs
	   internally); the oracle's onu_serial_number_send never calls onu_ploam_log itself.
	   So folding our explicit log into the wrapper also CORRECTS the order, which was
	   log-then-trigger here. See patch 740. */
	goi_lts_trigger();
	ploam_msg_send(ploam_ctx, &msg_up, repeat);

	return 0;
}

/*@ #FAITHFUL-FIX(burst overhead bound) — DEVIATIONS §C (W410 G-01, TASKS #421 D9, W423).
   The START_OFFSET every oracle site passes to gtc_offset_set is (g + t1 + t2 + t3 + 0x30) >> 3
   from the UNCAPPED t3 — the five `lhu 0x20/0x22/0x24/0x26|0x28', `addiu 0x30', `srl 3' sites
   feeding gtc_offset_set @0x6b120 (O2), @0x6ac1c and @0x6ad70 (O3), @0x6a92c (O4, t3_ranged at
   +0x28), @0x6a34c (O6) — while gtc_upstream_header_create caps the header it actually writes at 1024 bits
   of guard + preamble + delimiter (@0x55df8 `sltiu …,0x401', @0x55e04-0x55e10). An
   Extended_Burst_Length of more than ~116 type-3 bytes therefore programmed a start offset (and,
   through offset_curr, gtc_delay_adjust's FIFO size) for a header longer than the one sent.
   The offset now uses the header's own cap; below it the value is the oracle's, bit for bit
   ((sum + 24) + 24 == sum + 0x30). */
STATIC INLINE uint32_t ploam_start_offset(const struct ploam_context *ploam_ctx,
					  const uint32_t t3_bits)
{
	uint32_t bits = (uint32_t)ploam_ctx->guard_bits + ploam_ctx->t1_bits +
			ploam_ctx->t2_bits + t3_bits + 24;

	if (bits > 1024)	/* gtc_upstream_header_create's own cap */
		bits = 1024;

	return (bits + 24) >> 3;
}

/*@ #FAITHFUL-DEVIATION(start offset in O5) — DEVIATIONS §B B64 (W1437 part SO; TASKS #626's plan: an override, then a rule gated
   on grants really being refused). 7.5.1 (ORA2 Q1) decides the BW-map scheme flag start_offset_enable (ctx+0x6EA) ONLY in the
   O5 Deactivate_ONU-ID handler, from two sums of gtc_us_handle's BWMSTAT counts (early: TCOVLP+PLOGAP; late: STOP; the 1 s
   COUNTER shifts cur into prev), and the flag reaches the hardware ONLY at the next O4 Ranging_Time (START_OFFSET 0 or the
   upstream header's length, then gtc_delay_adjust). An OLT whose dynamic grants start at SStart 0 and which never deactivates
   the ONU therefore has its grants refused for good (a tester's line: upload ~80 of 300 Mbit/s, the refused-allocation count
   climbing, no Deactivate; on an earlier release the same OLT DID deactivate once and that boot uploaded at full rate).
   THE RULE (start_offset_mode=auto): at each COUNTER tick, in O5, the decision the Deactivate handler would take at that
   moment — its two sums, its `>= 2`, its arm order (late wins) — is applied when it differs from the flag and has held at
   SOE_PERSIST consecutive ticks at each of which the driver's count of refused allocations moved (allocations_lost of the
   current counter interval: GTC_REJ_TC as the 1 s sweep already accumulates it, onu_counter_update; no register is read
   here). USISTAT MINSST is never evidence (B50: it fires on working lines). Each direction at most once per module load (a
   mode change re-arms it). The other modes: off = 7.5.1 (only a Deactivate moves the flag) · header / zero = the flag pinned
   at its one reader (the O4 Ranging_Time, ploam_soe_ranging_flag) and applied in O5 at the next tick.
   THE APPLICATION (ploam_soe_apply) is the flag-dependent block of 7.5.1's O4 Ranging_Time (@0x6a8e8-0x6a998), in its order
   and with its arguments: gtc_offset_set(0 | the header length), offset_corr = old - new, gtc_delay_adjust(0, ranged delay,
   offset << 3), the BWMSTAT clear and the four counters zeroed. NOT run in O5 (each would change nothing or the wrong thing):
   the transmitter off/on bracket gtc_tx_control(0,1) @0x6a898 / (1,0) @0x6a9a0 (off would silence every upstream burst for
   >= 1 ms; on rewrites USCON / RTIME_1 with the values O5 already holds), gtc_ranged_delay_set(ctx+0x34) (the register holds
   the OLT's delay; after a subtracting Ranging_Adjustment 7.5.1's shadow differs from it, fsm_o5_rng_adj, and the write would
   move the bursts), gtc_ranged_delay_enable(1) (USE_PRE is already clear in O5), the header build (it does not depend on the
   flag), the timer stop, the prints and the O5 transition. Context: the COUNTER timer's kthread (timer/onu-3), process
   context on the CPU0 island like 7.5.1's own FSM runs from timer/onu-1 and -2; PREEMPT_NONE, so no FSM handler of the gtc_ds
   thread (a Ranging_Time, a Deactivate) is between two of its statements; no lock is taken and nothing sleeps. */
#define SOE_MODE_OFF	0U
#define SOE_MODE_AUTO	1U
#define SOE_MODE_HEADER	2U
#define SOE_MODE_ZERO	3U
#define SOE_PERSIST	3U	/* consecutive COUNTER ticks of evidence (the sums alone span two windows) */

static const char *const soe_mode_word[] = { "off", "auto", "header", "zero" };

STATIC uint8_t soe_mode;		/* the module parameter start_offset_mode; off until the bring-up sets it (= 7.5.1) */
STATIC uint8_t soe_streak;		/* consecutive ticks at which the rule's evidence held */
STATIC uint8_t soe_auto_done;		/* bit v: the rule has set the flag to v (each direction once per module load) */
STATIC bool soe_lost_have;		/* soe_lost_prev holds a sample of this O5 period */
STATIC uint64_t soe_lost_prev;		/* allocations_lost at the previous tick */
STATIC uint64_t soe_streak_lost;	/* allocations lost over the current streak */
/* the last application, for the view */
STATIC struct {
	uint32_t changes;		/* applications made in O5 since the module loaded */
	uint8_t flag, by;		/* the flag applied; the mode that applied it */
	uint16_t offset;		/* START_OFFSET after it, bytes */
	uint32_t early, late;		/* the two sums at that moment */
	uint64_t lost;			/* allocations refused over the ticks of evidence */
	unsigned long when;		/* jiffies */
} soe_last;

/* the flag the O4 Ranging_Time uses: the forced modes pin it here, its one reader, whatever wrote it last */
STATIC INLINE uint8_t ploam_soe_ranging_flag(struct ploam_context *ploam_ctx)
{
	const uint8_t m = READ_ONCE(soe_mode);

	if (m == SOE_MODE_HEADER || m == SOE_MODE_ZERO) {
		const uint8_t want = m == SOE_MODE_HEADER ? 1U : 0U;

		if (ploam_ctx->start_offset_enable != want)
			ploam_ctx->start_offset_enable = want;
	}
	return ploam_ctx->start_offset_enable;
}

/* the flag-dependent block of 7.5.1's O4 Ranging_Time, in O5 (see the block above for what is not run, and why) */
STATIC void ploam_soe_apply(struct ploam_context *ploam_ctx, const uint8_t flag, const uint8_t by,
			    const uint32_t early, const uint32_t late, const uint64_t lost)
{
	uint16_t tmp_off = ploam_ctx->offset_curr;

	ploam_ctx->start_offset_enable = flag;
	if (flag == 0)
		gtc_offset_set(0, &ploam_ctx->offset_curr);					/*@ @0x6a8f8 */
	else
		gtc_offset_set(ploam_start_offset(ploam_ctx, ploam_ctx->t3_ranged_bits),	/*@ @0x6a92c */
			       &ploam_ctx->offset_curr);
	ploam_ctx->offset_corr = (int16_t)(tmp_off - ploam_ctx->offset_curr);			/*@ @0x6a944 */
	gtc_delay_adjust(false, ploam_ctx->ranged_delay, (uint32_t)ploam_ctx->offset_curr << 3);	/*@ @0x6a954 */
	gtc_ll_alarm_latch_reset();	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39: a blind clear, as in fsm_o4_rng_time_handle */
	gtc_ll_bwmstat_set(0xFFFFFFFF);								/*@ @0x6a984 */
	ploam_ctx->bwm_early_cur = 0;								/*@ @0x6a98c-0x6a998 */
	ploam_ctx->bwm_late_cur = 0;
	ploam_ctx->bwm_early_prev = 0;
	ploam_ctx->bwm_late_prev = 0;

	soe_last.changes++;
	soe_last.flag = flag;
	soe_last.by = by;
	soe_last.offset = ploam_ctx->offset_curr;
	soe_last.early = early;
	soe_last.late = late;
	soe_last.lost = lost;
	soe_last.when = jiffies;
	if (by == SOE_MODE_AUTO)
		ONU_DEBUG_ERR("New BWMAP allocation scheme detected (%s), %llu upstream grants refused: start offset %u "
			      "bytes applied in service", flag ? "start=0" : "stop=19439", (unsigned long long)lost,
			      (unsigned int)ploam_ctx->offset_curr);
	else
		ONU_DEBUG_ERR("Start offset %u bytes applied in service (start_offset_mode %s)",
			      (unsigned int)ploam_ctx->offset_curr, soe_mode_word[by]);
}

/* the COUNTER tick (onu_timer_exec, BEFORE the 7.5.1 rotate of the four counters): the rule, or a forced mode's application */
void ploam_start_offset_tick(struct onu_control *ctrl)
{
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	const uint8_t m = READ_ONCE(soe_mode);
	const uint32_t early = ploam_ctx->bwm_early_prev + ploam_ctx->bwm_early_cur;
	const uint32_t late = ploam_ctx->bwm_late_prev + ploam_ctx->bwm_late_cur;
	uint64_t lost;
	uint8_t verdict;
	bool moved;

	gpon_island_assert("onu start_offset_mode");
	if (m == SOE_MODE_OFF)
		return;
	if (m != SOE_MODE_AUTO) {
		const uint8_t want = m == SOE_MODE_HEADER ? 1U : 0U;

		if (ploam_ctx->start_offset_enable == want)
			return;
		if (ploam_ctx->curr_state == PLOAM_STATE_O5)
			ploam_soe_apply(ploam_ctx, want, m, early, late, 0);
		else
			ploam_ctx->start_offset_enable = want;
		return;
	}
	if (ploam_ctx->curr_state != PLOAM_STATE_O5) {
		if (soe_lost_have || soe_streak) {
			soe_lost_have = false;
			soe_streak = 0;
			soe_streak_lost = 0;
		}
		return;
	}
	/* the Deactivate handler's decision at this moment (fsm_o5_deact_onu_id_handle: same sums, same tests, same order) */
	verdict = ploam_ctx->start_offset_enable;
	if (early >= 2)
		verdict = 1;
	if (late >= 2)
		verdict = 0;
	lost = ctrl->gtc_counter[ctrl->current_counter ? 1 : 0][ONU_COUNTER_ACC].allocations_lost;
	moved = soe_lost_have && lost > soe_lost_prev;	/* a smaller value is an interval reset: no evidence this tick */
	if (verdict != ploam_ctx->start_offset_enable && moved && !(soe_auto_done & (1U << verdict))) {
		soe_streak_lost += lost - soe_lost_prev;
		if (++soe_streak >= SOE_PERSIST) {
			soe_auto_done |= (uint8_t)(1U << verdict);
			ploam_soe_apply(ploam_ctx, verdict, SOE_MODE_AUTO, early, late, soe_streak_lost);
			soe_streak = 0;
			soe_streak_lost = 0;
		}
	} else if (soe_streak) {
		soe_streak = 0;
		soe_streak_lost = 0;
	}
	if (!soe_lost_have || lost != soe_lost_prev) {
		soe_lost_prev = lost;
		soe_lost_have = true;
	}
}

STATIC long soe_param_apply(void *arg)
{
	const uint8_t m = *(const uint8_t *)arg;

	if (m != soe_mode) {	/* a new mode starts a new observation, and re-arms the rule's once-per-direction bound */
		soe_mode = m;
		soe_streak = 0;
		soe_streak_lost = 0;
		soe_auto_done = 0;
		soe_lost_have = false;
	}
	return 0;
}

STATIC int start_offset_mode_set(const char *val, const struct kernel_param *kp)
{
	uint8_t m;

	(void)kp;
	for (m = 0; m < ARRAY_SIZE(soe_mode_word); m++)
		if (sysfs_streq(val, soe_mode_word[m]))
			return (int)gpon_island_call(soe_param_apply, &m, "onu start_offset_mode");
	return -EINVAL;
}

STATIC int start_offset_mode_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", soe_mode_word[READ_ONCE(soe_mode) & 3U]);
}

static const struct kernel_param_ops start_offset_mode_ops = {
	.set = start_offset_mode_set,
	.get = start_offset_mode_get,
};
module_param_cb(start_offset_mode, &start_offset_mode_ops, NULL, 0644);
MODULE_PARM_DESC(start_offset_mode,
	"The upstream start offset (the OLT's BW-map scheme): off (default, the original firmware: changed only when the OLT "
	"deactivates the ONU), auto (also applied in service when the OLT's grants are being refused), header or zero (forced)");

/* the view's lines (/proc/driver/onu/gtc_alarm, after the four counters and the flag): plain loads, as every view here */
void ploam_soe_view(struct seq_file *s, const struct onu_control *ctrl)
{
	const uint8_t by = soe_last.by;

	seq_printf(s, "start_offset_mode=%s\nstart_offset_bytes=%u\nallocations_lost=%llu\nstart_offset_streak=%u\n"
		   "start_offset_changes=%u\n", soe_mode_word[READ_ONCE(soe_mode) & 3U],
		   (unsigned int)READ_ONCE(ctrl->ploam_ctx.offset_curr),
		   (unsigned long long)ctrl->gtc_counter[ctrl->current_counter ? 1 : 0][ONU_COUNTER_ACC].allocations_lost,
		   (unsigned int)soe_streak, soe_last.changes);
	if (soe_last.changes)
		seq_printf(s, "start_offset_last=%u\nstart_offset_last_by=%s\nstart_offset_last_bytes=%u\n"
			   "start_offset_last_age_s=%u\nstart_offset_last_early=%u\nstart_offset_last_late=%u\n"
			   "start_offset_last_lost=%llu\n", (unsigned int)soe_last.flag, soe_mode_word[by & 3U],
			   (unsigned int)soe_last.offset, jiffies_to_msecs(jiffies - soe_last.when) / 1000U, soe_last.early,
			   soe_last.late, (unsigned long long)soe_last.lost);
}

STATIC INLINE int onu_rei_send(struct ploam_context *ploam_ctx, const uint32_t val)
{
	union ploam_up_msg msg_up;
	/*@ `val` = the BIP error count fsm_o5 read BEFORE its suppress test (oracle @0x6a5d0; 999zzzzzzzzz4) */

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.rei.msg_id = PLOAM_UP_REI;
	msg_up.rei.onu_id = ploam_ctx->onu_id;
	msg_up.rei.err_count[0] = (val >> 24) & 0xFF;
	msg_up.rei.err_count[1] = (val >> 16) & 0xFF;
	msg_up.rei.err_count[2] = (val >> 8) & 0xFF;
	msg_up.rei.err_count[3] = (val >> 0) & 0xFF;
	msg_up.rei.seq_num = ploam_ctx->rei_seq_num++;

	/*@ ORACLE: the log lives INSIDE ploam_msg_send (@0x69D58); routing through it also
	   serialises the PLOAM TX FIFO. See patch 740. */
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	return 0;
}

/**
   The ONU sets the pre-assigned delay

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o2_us_oh_handle(struct ploam_context *ploam_ctx,
				      union ploam_dn_msg *msg)
{
	ONU_DEBUG_MSG("FSM O2 - creation of Upstream Header");

	ploam_ctx->guard_bits = msg->up_overhead.num_guard_bits;
	ploam_ctx->t1_bits = msg->up_overhead.num_t1_preamble_bits;
	ploam_ctx->t2_bits = msg->up_overhead.num_t2_preamble_bits;
	ploam_ctx->t3_pattern = msg->up_overhead.t3_preamble_pattern;

	/*@ #FAITHFUL-FIX(burst overhead bound) — DEVIATIONS §C (W410 G-01, TASKS #421 D9, W423).
	   The oracle computes t3 = 72 - g - t1 - t2 (@0x6af68-0x6af80: `addiu $7,$zero,0x48', three
	   `subu', `andi 0xffff', `sh' to ctx+0x26/0x28) with no compare, so an Upstream_Overhead whose
	   guard + type-1 + type-2 bits exceed the 72 bits the 96-bit burst overhead leaves beside the
	   24-bit delimiter wraps the u16 to ~65 k type-3 bits. G.984.3's type-3 preamble fills the
	   REMAINDER of the preamble; with no remainder it is 0 bits. Saturated at 0; for g+t1+t2 <= 72
	   (every conforming OLT) the value is the oracle's. */
	{
		const uint32_t oh_bits = (uint32_t)msg->up_overhead.num_guard_bits +
					 msg->up_overhead.num_t1_preamble_bits +
					 msg->up_overhead.num_t2_preamble_bits;

		ploam_ctx->t3_pre_ranged_bits = ploam_ctx->t3_ranged_bits =
		    (oh_bits <= 96 - 24 /* delimiter size */) ?
			(uint16_t)(96 - 24 - oh_bits) : 0;
	}

	ONU_DEBUG_MSG("FSM O2 - t3_pre_ranged_bits %d / t3_ranged_bits %d",
		      ploam_ctx->t3_pre_ranged_bits, ploam_ctx->t3_ranged_bits);

	ploam_ctx->delimiter[0] = msg->up_overhead.delimiter_byte1;
	ploam_ctx->delimiter[1] = msg->up_overhead.delimiter_byte2;
	ploam_ctx->delimiter[2] = msg->up_overhead.delimiter_byte3;

	if (msg->up_overhead.flags & 0x20) {
		ploam_ctx->padelay =
		    msg->up_overhead.eql_delay[0] << 8 | msg->up_overhead.
		    eql_delay[1];
	} else {
		ploam_ctx->padelay = 0;
	}

	ploam_ctx->onu_id = ONU_ID_VALUE_BROADCAST;
	ploam_ctx->omci_port_id = ONU_ID_VALUE_BROADCAST;
	ploam_ctx->rand_delay = onu_random_get(0, 0xF3);
	gtc_random_delay_set(ploam_ctx->rand_delay);
	gtc_preassigned_delay_set(ploam_ctx->padelay);
	optic_ll_tx_laserdelay_set( 0 );
	/*@ #FAITHFUL-PORT (#152 A2, patch 999f): the oracle zeroes the SERIAL-NUMBER REQUEST
	   COUNT here, and never touches fine_ranged_delay anywhere in O2.
	   ORACLE @0x6AFEC `sw $zero, 0x72c($16)` — and it is in the DELAY SLOT of
	   `jal onu_random_get` @0x6AFE8, so it is UNCONDITIONAL, not part of any branch.
	   ctx+0x72C is sn_request_count (patch 750 established that offset).
	   ⚠ Dropping the fine_ranged_delay store is safe AND faithful: nothing in our tree
	   reads that field — the only surviving mention is a comment at drv_onu_ploam.c:802
	   describing a running average that lives elsewhere. Re-entering O2 restarts the
	   activation, so the SN-request count is what must be reset. */
	ploam_ctx->sn_request_count = 0;
	ONU_DEBUG_MSG("FSM O2 using random delay = 0x%x",
		      ploam_ctx->rand_delay);
	ONU_DEBUG_MSG("FSM O2 using pre-assigned delay = 0x%x",
		      ploam_ctx->padelay);

	gtc_ranged_delay_enable(false);

	{
		const int pl = ploam_pl_upstream_overhead(pl_keep0, msg->up_overhead.flags, ploam_ctx->powerlevel,
							  sn_pl_moved, &ploam_ctx->powerlevel);

		if (pl != PLOAM_PL_NO_CALL) {
			sn_pl_olt_level();
			optic_powerlevel_set((uint8_t)pl);
		}
	}
	if (sn_pl_pending)		/*@ #FAITHFUL-DEVIATION(sn power cycling) — B51: the OLT's mode is the new start */
		sn_pl_pending = false;

	gtc_threshold_set(ploam_ctx->sf_threshold, ploam_ctx->sd_threshold);

	gtc_onu_id_set(0xFF);

	octrlg_tcont_set(OMCI_TCIX, 0xFE);
	gtc_tcont_set(OMCI_TCIX, 0xFE);

	/*@ #FAITHFUL-PORT (#152 A2, patch 999f): stop BER measurement and zero the BIP counter
	   on re-entry to O2. ORACLE @0x6B09C `gtc_bip_interval_set` with `move $4,$zero`
	   @0x6B094 (a0 = 0), then @0x6B0A4 `gtc_bip_value_reset` with no arguments. Both sit
	   between gtc_tcont_set @0x6B08C and gtc_tx_control @0x6B0B0, which is where they are
	   placed here. Without them a BIP count accumulated during the PREVIOUS activation
	   survives into this one, so the first BER report after ranging is wrong.
	   ⭐ Both callees exist only because patch 999e ported gtc_bip_value_reset (oracle
	   @0x56EFC, 20 B) for ploam_fsm_cleanup — the same pair appears in both functions.
	   ⚠ gtc_bip_interval_set(0) returns -2 and clamps to GTC_BERRINTV_MIN in BOTH
	   implementations; the oracle ignores that return here and so do we. */
	(void)gtc_bip_interval_set(0);
	gtc_bip_value_reset();

	/*@ ORACLE @0x6B098 / @0x6B0A0: two 16-bit zero stores to ctx+0x6E6 and ctx+0x6E8,
	   the second in gtc_bip_interval_set's DELAY SLOT. Those are the two offset shadows
	   our next two lines already clear. */
	ploam_ctx->offset_curr = 0;
	ploam_ctx->offset_corr = 0;

	gtc_tx_control(false, 1);		/*@ ORACLE fsm_o2 @0x6B0B0 */

	if (gtc_upstream_header_create(ploam_ctx->guard_bits,
				       ploam_ctx->t1_bits,
				       ploam_ctx->t2_bits,
				       ploam_ctx->t3_pre_ranged_bits,
				       ploam_ctx->t3_pattern,
				       ploam_ctx->delimiter) != 0) {
		ONU_DEBUG_ERR("FSM O2 - creation of Upstream Header failed");
		return -1;
	}

	/*@ ORACLE fsm_o2 @0x6B0FC: (guard + t1 + t2 + t3_pre_ranged + 0x30) >> 3,
	   passed through to gtc_offset_set with no sstart_min correction. */
	gtc_offset_set(ploam_start_offset(ploam_ctx,	/*@ #FAITHFUL-FIX(burst overhead bound) */
					  ploam_ctx->t3_pre_ranged_bits),
		       &ploam_ctx->offset_curr);

	/*@ ORACLE @0x6B134: pre-ranging state, so ranged_delay is 0 here. */
	gtc_delay_adjust(false, 0, (uint32_t)ploam_ctx->offset_curr << 3);

	/*@ #FAITHFUL-PORT (#152 A2, patch 999f): ORACLE @0x6B13C, immediately after
	   gtc_delay_adjust @0x6B134. Discards anything still queued in the upstream PLOAM
	   FIFO before the serial number goes out — the burst timing has just been rewritten,
	   so a message queued under the OLD offset would be transmitted at the wrong moment. */
	gtc_ploam_flush();

	/*@ 🔴 #158 DEFECT 1, FIXED (patch 999n): these used to be two calls IN THE WRONG ORDER —
	   gtc_ploam_request_only_enable(true) came FIRST. The oracle's gtc_tx_control sets
	   USCON.USEN (@0x56E84) and THEN forwards a1 to gtc_ploam_request_only_enable
	   (@0x56E8C); two different registers, opposite sequence. ORACLE @0x6B148:
	   a0 = 1 (`addiu $4,$zero,0x1` @0x6B14C, the delay slot), a1 = 1 (@0x6B144). */
	gtc_tx_control(true, 1);

	onu_serial_number_send(ploam_ctx, 1);

	ploam_ctx->sn_mode = true;
	onu_timer_start(ONU_TIMER_TO1, ploam_ctx->ploam_timeout_1);
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O3);

	/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 996): CLEAR the DACT alarm.
	   ORACLE @0x6b17c `lw $3,0x734($16)` / `addiu $2,$zero,-0x101` (= ~0x100)
	   / `and` / @0x6b18c `sw` in the delay slot of `j 0x6b228`. Reached only
	   after gtc_upstream_header_create() returned 0, i.e. on the successful
	   O2 -> O3 path: rebuilding the upstream overhead and moving on to ranging
	   is what retires a previous Deactivate_ONU-ID. With patch 993's three
	   DACT latches and no clearer, ploam_dact was sticky until reboot.
	   ⚠ AFTER the transition — same ordering reason as fsm_o7's DIS clear. */
	ploam_ctx->alarm &= ~PLOAM_ALARM_DACT;

	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o2_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 996): the O2 DIS latch.
		   ORACLE @0x6b1dc `lw $2,0x734($16)` / `ori 0x200` / @0x6b1e8 `sw`
		   in the `j` delay slot. ⚠ GUARDED by a SECOND, independent
		   `msg[2] == 0xFF` test @0x6b1cc-0x6b1d4 performed AFTER the
		   transition to O7 — so a DISABLE_ALL (0xF0) reaches O7 WITHOUT
		   raising ploam_dis. Verified 5-of-5 across O2/O3/O4/O5/O6. */
		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;
	}

	return 0;
}

/**
   The ONU with this serial number sets its ONU-ID and also its Default
   Alloc-ID

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
/*@ #FAITHFUL-PORT(513 fsm_o3 inline): 7.5.1 has this arm inlined in fsm_o3; GCC outlined ours (.isra.0) once W307 grew it. */
STATIC __always_inline int fsm_o3_assign_onu_id_handle(struct ploam_context *ploam_ctx,
					      union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT(999zzzzx2), W403 LL-01: ds_msg_repeat — the count ploam_fsm publishes for the
	   message being dispatched (oracle ctx+0x6BC, 8 readers incl. this one); ds_repeat_count (4.5.0's
	   single-slot field) has no writer since the ring port, so every retransmission ran as fresh. */
	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG
		    ("FSM O3 assign ONU-ID message, repeated - ignored");
		return 0;
	}

	ONU_DEBUG_MSG("FSM O3 - received Assign_ONU-ID "
		      "message with ONU-ID = 0x%x",
		      msg->assign_onu_id.assign_onu_id);

	if (onu_sn_equal(ploam_ctx->vendor_sn,
				msg->assign_onu_id.serial_number) == false) {
		ONU_DEBUG_MSG("FSM O3 - received Assign_ONU-ID "
			      "message with wrong serial number");
		return -1;
	}

	/* check received ONU-ID */
	if (msg->assign_onu_id.assign_onu_id > 253) {
		ONU_DEBUG_MSG("FSM O3 - received Assign_ONU-ID "
			      "message with wrong ONU-ID = 0x%x",
			      msg->assign_onu_id.assign_onu_id);
		return -1;
	}

	gtc_ploam_flush();

	ploam_ctx->onu_id = msg->assign_onu_id.assign_onu_id;

	gtc_onu_id_set(ploam_ctx->onu_id);

	ploam_ctx->rand_delay = 0;
	/*@ #FAITHFUL-PORT(999zzzzr6) W307 §2.1/§5 — CUT UPSTREAM BEFORE CHANGING THE BURST OFFSET, and bring
	   it back after. ORACLE fsm_o3 (the inlined assign_onu_id handler), verified 2026-09-10:
	     6acec  addiu $5,$zero,0x1          ; a1 = 1
	     6acf4  jal   gtc_tx_control        [slot 6acf8 `move $4,$zero`]     -> (0, 1)
	     6acfc  jal   gtc_random_delay_set  [slot 6ad00 `move $4,$zero`]
	     6ad04  addiu $5,$zero,0x1          ; a1 = 1
	     6ad08  jal   gtc_tx_control        [slot 6ad0c `addiu $4,$zero,0x1`] -> (1, 1)
	   Ours had the eight surrounding calls instruction-for-instruction and ONLY these two missing
	   (module-wide census 15 vs the oracle's 17 gtc_tx_control sites). Without the bracket the ranging
	   delay is reprogrammed while upstream is enabled -- the one class of divergence an OLT punishes
	   (a mistimed burst). ⚠ a1 is 1 on BOTH calls (PLOAM-only in O3); the O4 twin re-enables with
	   a1 = 0 -- not copied. gtc_tx_control(false,..) costs onu_udelay(1000): the oracle's own
	   (addiu $4,$zero,0x3e8 @0x56eb8), not trimmed. */
	gtc_tx_control(false, 1);		/*@ ORACLE @0x6ACF4 */
	gtc_random_delay_set(0);
	gtc_tx_control(true, 1);		/*@ ORACLE @0x6AD08 */

	onu_serial_number_send(ploam_ctx, 1);

	octrlg_tcont_set(OMCI_TCIX, ploam_ctx->onu_id);
	gtc_tcont_set(OMCI_TCIX, ploam_ctx->onu_id);

	octrlg_w32_table(ploam_ctx->onu_id, gpixtable, OMCI_GPIX);

	/*@ ORACLE fsm_o3 @0x6AD4C-0x6AD70. Note there is deliberately NO
	   gtc_delay_adjust() after this one - the oracle's second fsm_o3
	   offset_set has no adjust either, matching our structure exactly. */
	gtc_offset_set(ploam_start_offset(ploam_ctx,	/*@ #FAITHFUL-FIX(burst overhead bound) */
					  ploam_ctx->t3_pre_ranged_bits),
		       &ploam_ctx->offset_curr);

	ONU_DEBUG_MSG("FSM O3 assign ONU-ID = 0x%02x", ploam_ctx->onu_id);
	ONU_DEBUG_MSG("FSM O3->O4 received Assign_ONU-ID message");

	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O4);

	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o3_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if (ploam_ctx->ds_msg_repeat)
		return 0;

	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		onu_timer_stop(ONU_TIMER_TO1);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 996): the O3 DIS latch.
		   ORACLE @0x6ae1c `lw $2,0x734($16)` / @0x6ae20 `ori 0x200` — raw
		   bytes `34 42 02 00`, read the encoding: 0x200, not 0x2000 —
		   / @0x6ae28 `sw` in the `j` delay slot; guarded by the second
		   `msg[2] == 0xFF` test @0x6ae0c-0x6ae14, after the transition. */
		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;
	}

	return 0;
}

/**
   The ONU sets the type 3 preamble length.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o3_ext_burst_len_handle(struct ploam_context *ploam_ctx,
					      union ploam_dn_msg *msg)
{
	if (ploam_ctx->ds_msg_repeat)
		return 0;

	ploam_ctx->t3_pre_ranged_bits =
	    msg->extended_burst_len.num_t3_pb_preranged * 8;
	ploam_ctx->t3_ranged_bits =
	    msg->extended_burst_len.num_t3_pb_ranged * 8;

	ONU_DEBUG_MSG("FSM O3 - t3_pre_ranged_bits %d / t3_ranged_bits %d",
		      ploam_ctx->t3_pre_ranged_bits, ploam_ctx->t3_ranged_bits);

	gtc_tx_control(false, 1);

	/* Recalculate upstream header pattern */
	if (gtc_upstream_header_create(ploam_ctx->guard_bits,
				       ploam_ctx->t1_bits,
				       ploam_ctx->t2_bits,
				       ploam_ctx->t3_pre_ranged_bits,
				       ploam_ctx->t3_pattern,
				       ploam_ctx->delimiter) != 0) {

		/*@ #FAITHFUL-PORT (#152 A3, patch 995): the oracle returns 0 here.
		   @0x6abd8 `beqz $2,0x6abf8`; on failure it prints at level 2
		   ($LC89, so ONU_DEBUG_ERR is right) and takes `j 0x6ae68`, which
		   falls into the single epilogue whose value is `move $2,$zero`
		   @0x6ae70 — fsm_o3 has exactly one exit and it ALWAYS returns 0.
		   ⚠ The non-zero return was behavioural, not cosmetic: `ploam_fsm`
		   @0x69c24 tests the handler's result and on non-zero sets its own
		   result to -1 and logs a PLOAM_FSM_ERROR. So a failed header build
		   aborted the whole FSM pass instead of just leaving upstream TX
		   disabled, which is what stock does deliberately (it skips the
		   offset/delay programming AND the gtc_tx_control(true, 1) below). */
		ONU_DEBUG_ERR("FSM O3 - creation of Upstream Header failed");
		return 0;
	}

	/*@ #FAITHFUL-PORT (#152 A3, patch 995) 🔴 PON-CRITICAL. The 4th summand is
	   `t3_pre_ranged_bits`, NOT max(pre, ranged). ORACLE fsm_o3 @0x6abf8-0x6ac20:
	     0x6abf8 lhu $5,0x20  0x6abfc lhu $4,0x22  0x6ac00 lhu $3,0x24
	     0x6ac04 lhu $2,0x26   <<< +0x26 == t3_PRE_ranged, never +0x28
	     0x6ac08/0c/10 addu · 0x6ac14 addiu $4,$4,0x30 · 0x6ac20 srl $4,$4,0x3
	   The oracle contains NO sltu/slt/movn/movz anywhere in fsm_o3, so there is
	   no max() to transcribe. The design is a clean split, confirmed across four
	   handlers: the PRE-ranged value before ranging (O2 @0x6b108, O3 both sites,
	   O6 @0x6a32c) and the RANGED value only after (fsm_o4 @0x6a914 loads +0x28).
	   ⚠ WHY THIS MATTERED: whenever the OLT sends t3_ranged > t3_pre_ranged, the
	   max() produced a LARGER start offset ⇒ our upstream burst is positioned late
	   and can walk into the next ONU's slot. Invisible fiber-less, and invisible to
	   a size check.
	   ⭐ OUR OWN PORT WAS ALREADY SELF-CONTRADICTORY: the Assign_ONU-ID site below
	   sums t3_pre_ranged_bits faithfully, this one did not. That disagreement is
	   independent corroboration that this site was the defect.
	   ⚠ DO NOT "FIX" the shift form. `(S + 0x30) >> 3` (oracle) and `(S >> 3) + 6`
	   are identical for every S >= 0 because 0x30 == 6*8, and all four summands are
	   uint16 so sra == srl. Both spellings appear in our tree; both are correct. */
	gtc_offset_set(ploam_start_offset(ploam_ctx,	/*@ #FAITHFUL-FIX(burst overhead bound) */
					  ploam_ctx->t3_pre_ranged_bits),
		       &ploam_ctx->offset_curr);

	/*@ ORACLE @0x6AC30: pre-ranging state, ranged_delay is 0 here. */
	gtc_delay_adjust(false, 0, (uint32_t)ploam_ctx->offset_curr << 3);
	/*@ 🔴 #158 DEFECT 2, FIXED (patch 999n): this was a bare gtc_tx_enable(true) with NO
	   request-only forward at all, so this path allowed FULL upstream where stock allows
	   PLOAM requests only — wire-visible, and the same defect class patch 998 fixed at the
	   POPUP site. ORACLE @0x6AC3C: a0 = 1 (`addiu $4,$zero,0x1` @0x6AC38), a1 = **1**
	   (`addiu $5,$zero,0x1` @0x6AC40, the delay slot). */
	gtc_tx_control(true, 1);

	return 0;
}

/**
   The ONU fills in the equalization delay register with this value.
   The protection path EqD is not supported.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_rng_time_handle(struct ploam_context *ploam_ctx,
					 union ploam_dn_msg *msg)
{
	uint16_t tmp_off;

	onu_timer_stop(ONU_TIMER_TO1);

	ploam_ctx->ranged_delay = msg->ranging_time.delay[0] << 24 |
	    msg->ranging_time.delay[1] << 16 |
	    msg->ranging_time.delay[2] << 8 | msg->ranging_time.delay[3];

	/*@ ORACLE @0x6A938-0x6A960: RTIME_2 and RANGED_DELAY_ENABLE are programmed
	   at the END of this handler, AFTER the start offset has been recomputed,
	   because gtc_delay_adjust() needs the new offset. Moved down. */
	ploam_ctx->sn_mode = false;
	/*@ #FAITHFUL-PORT(W616 fsm texts) — 999zzzzzzzzz887: $LC79 @0x6a87c, the raw value, before the O4->O5 line. */
	ONU_DEBUG_MSG("FSM O4 using RangedDelay=0x%x", ploam_ctx->ranged_delay);

	ONU_DEBUG_MSG("FSM O4->O5 enable upstream transmission");

	gtc_tx_control(false, 1);
	if (ploam_ctx->t3_pre_ranged_bits != ploam_ctx->t3_ranged_bits) {

		/* Recalculate upstream header pattern */
		if (gtc_upstream_header_create(ploam_ctx->guard_bits,
					       ploam_ctx->t1_bits,
					       ploam_ctx->t2_bits,
					       ploam_ctx->t3_ranged_bits,
					       ploam_ctx->t3_pattern,
					       ploam_ctx->delimiter) != 0) {

			ONU_DEBUG_ERR
			    ("FSM O4 - creation of Upstream Header failed");
			return -1;
		}
		/*@ gtc_delay_adjust() moved to the tail - the oracle's single O4
		   call (@0x6A954) happens AFTER the offset recompute, so calling
		   it here would have used a stale ploam_ctx->offset_curr. */
	}

	tmp_off = ploam_ctx->offset_curr;

	/*@ ORACLE @0x6A8E8-0x6A930. The arm is selected by start_offset_enable; 7.5.1 has NO
	   "forced offset" concept and never writes gtc+0x14C outside gtc_offset_set().
	   ⚠ NOTE THE POLARITY: the DEFAULT after ploam_context_init (latch == 0) is
	   START_OFFSET = 0. The header-derived value is used only once the OLT's BWMAP has
	   reported the burst-too-early class twice across two counter intervals — which means
	   4.5.0 had this backwards: it recomputed from the header by default.
	   Full derivation: port_scoping/PLOAM_RANGING_ORACLE_SPEC.md (PLOAM-6b/7, task #117).
	   #FAITHFUL-DEVIATION(start offset in O5) — B64: read through ploam_soe_ranging_flag, which pins a forced mode here (off and
	   auto: the flag as it is, 7.5.1's `lbu 0x6ea`). */
	if (ploam_soe_ranging_flag(ploam_ctx) == 0) {
		gtc_offset_set(0, &ploam_ctx->offset_curr);
	} else {
		gtc_offset_set(ploam_start_offset(ploam_ctx,	/*@ #FAITHFUL-FIX(burst overhead bound) */
						  ploam_ctx->t3_ranged_bits),
			       &ploam_ctx->offset_curr);
	}

	/*@ ORACLE @0x6A938-0x6A960, transcribed. Three things differ from the
	   4.5.0 code this replaces (spec PLOAM-7):
	     - offset_corr is stored in BYTES, not bits (no "* 8"). The oracle
	       does `sh` here and reads it back with `lh`, so it is signed 16-bit;
	       our struct field is already int16_t.
	     - RTIME_2 gets the RAW ranged_delay, UNCONDITIONALLY. 4.5.0 folded
	       offset_corr into it and only when the offset had changed.
	     - the correction reaches hardware via gtc_delay_adjust()'s tod_off
	       argument instead. Keeping BOTH mechanisms would apply the
	       correction twice, which is why this could not be deferred. */
	ploam_ctx->offset_corr = (int16_t)(tmp_off - ploam_ctx->offset_curr);

	gtc_ranged_delay_set(ploam_ctx->ranged_delay);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_ranged_delay_enable(true);

	/*@ #FAITHFUL-PORT(W616 fsm texts) — 999zzzzzzzzz887: $LC82 @0x6a97c, (offset_corr << 3) + ranged_delay and offset_corr. */
	ONU_DEBUG_MSG("FSM O4 using corrected RangedDelay=%u (offs_corr %d)\n",
		      ploam_ctx->ranged_delay + ((int32_t)ploam_ctx->offset_corr << 3),
		      (int)ploam_ctx->offset_corr);

	/*@ ORACLE @0x6A984-0x6A998: clear the latched BWMAP status and reset all four
	   burst-timing event counters as we enter O5, so the sliding sum that decides the NEXT
	   ranging cannot carry stale events across an O5 period. */
	gtc_ll_alarm_latch_reset();	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39: a blind clear (W653 §2.1 latch_resets) */
	gtc_ll_bwmstat_set(0xFFFFFFFF);
	ploam_ctx->bwm_early_cur = 0;
	ploam_ctx->bwm_late_cur = 0;
	ploam_ctx->bwm_early_prev = 0;
	ploam_ctx->bwm_late_prev = 0;

	gtc_tx_control(true, 0);		/* ORACLE fsm_o4: gtc_tx_control(1, 0) */


	/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999a) 🔴 INIT ORDER — the transition is the
	   LAST action, not the first. ORACLE fsm_o4 @0x6a9ac: ploam_fsm_state_set(ctx, 5) is
	   the final call of the Ranging_Time block, AFTER gtc_ploam_flush, the EqD capture,
	   gtc_upstream_header_create, gtc_offset_set, gtc_ranged_delay_set/_enable,
	   gtc_ll_bwmstat_set, the counter clears and gtc_tx_control(1,0).
	   ⚠ Ours announced O5 to the rest of the driver BEFORE configuring the upstream path.
	   ploam_fsm_state_set is not a passive assignment — it runs the O5 ENTRY ACTION
	   (link_data_request(1), oracle @0x6a034), and anything reading ploam_ctx->curr_state
	   concurrently would see O5 while the framer was still mid-reconfiguration. */
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O5);

	return 0;
}

/**
   The ONU with this ONU-ID switches off the laser; the ONU-ID, OMCI
   Port-ID, and all Alloc-ID, assignments are discarded. ONU moves to the
   Standby state.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_deact_onu_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	(void)msg;
	onu_timer_stop(ONU_TIMER_TO1);
	ONU_DEBUG_WRN("FSM O4->O2 received Deactivate_ONUID message");
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
	/*@ #FAITHFUL-PORT (#152 S3): oracle @0x6a9ec `ori 0x100` — the DACT
	   alarm, exported as gtc_alarm.ploam_dact. UNGUARDED, unlike the
	   DIS latches. */
	ploam_ctx->alarm |= PLOAM_ALARM_DACT;
	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		onu_timer_stop(ONU_TIMER_TO1);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		/*@ #FAITHFUL-PORT (#152 S3): oracle @0x6aa54 `ori 0x200` = the DIS
		   alarm (gtc_alarm.ploam_dis). ⚠⚠ GUARDED — @0x6aa40 the oracle
		   re-reads the ctrl byte and `bne $3,$2` SKIPS the latch unless it
		   is 0xFF, so a DISABLE_ALL (0xF0) reaches O7 WITHOUT raising
		   ploam_dis. Verified 3-of-3 across the o4/o5/o6 copies; an
		   unguarded latch here would be MORE aggressive than stock. */
		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;

	}

	return 0;
}

/**
   ONU adjusts its transmitted power level accordingly.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o4_change_pwr_lvl_handle(struct ploam_context *ploam_ctx,
					       union ploam_dn_msg *msg)
{
	int pl;

	if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_INCREASE) {
		ONU_DEBUG_MSG("FSM O4 increasing power level");
	} else if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_DECREASE) {
		ONU_DEBUG_MSG("FSM O4 decreasing power level");
	} else {
		ONU_DEBUG_WRN("FSM O4 no action (CPL ctrl=0x%04x)",
			      msg->chg_pow_lvl.ctrl);
		return 0;
	}

	pl = ploam_pl_change_power_level(pl_keep0, msg->chg_pow_lvl.ctrl, ploam_ctx->powerlevel, &ploam_ctx->powerlevel);
	if (pl == PLOAM_PL_NO_CALL) {
		ONU_DEBUG_MSG("FSM O4 power level request not applied (power_level normal)");
		return 0;
	}

	sn_pl_olt_level();
	optic_powerlevel_set ( (uint8_t)pl );

	return 0;
}

/**
   The ONU fills in the equalization delay register with this value.
   The protection path EqD is not supported.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_rng_time_handle(struct ploam_context *ploam_ctx,
					 union ploam_dn_msg *msg)
{
	/*@ 7.5.1 ORACLE @0x68850, transcribed in full - seven statements. 7.5.1
	   REWROTE this handler; what follows is the oracle's version, not an
	   edit of 4.5.0's. Spec: PLOAM-8.

	   DELETED, because the oracle has no trace of them:
	     - the dif = |eqd - ranged_delay| threshold of 5
	     - the ploam_ctx->fine_ranged_delay running average (fine + eqd) >> 1
	     - folding offset_corr into the value written to RTIME_2
	   ⭐ The oracle DOES compute eqd + (offset_corr << 3) - but only as an
	   argument to a debug print (@0x68874-0x68898, the value never reaches a
	   register). The correction reaches hardware exclusively through
	   gtc_delay_adjust()'s tod_off argument. Reproduced below exactly.

	   Aside: 4.5.0's `dif >= 5` arm programmed `val`, which was computed
	   from the OLD ranged_delay before the assignment - wrong even on its
	   own terms. Moot now, recorded so the deletion is not second-guessed. */
	uint32_t eqd = msg->ranging_time.delay[0] << 24 |
	    msg->ranging_time.delay[1] << 16 |
	    msg->ranging_time.delay[2] << 8 | msg->ranging_time.delay[3];

	ploam_ctx->ranged_delay = eqd;

	/*@ #FAITHFUL-PORT(W616 fsm texts) — 999zzzzzzzzz887: $LC0 @0x688a0 carries ONLY the corrected value. */
	ONU_DEBUG_MSG("FSM O5 using RangedDelay=0x%x",
		      eqd + ((int32_t)ploam_ctx->offset_corr << 3));

	gtc_ranged_delay_set(ploam_ctx->ranged_delay);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_ranged_delay_enable(true);

	/*@ ✅ #152 D1 CLOSED (patch 999m, #153). ORACLE @0x688D0: stock reloads the ToD
	   counter on EVERY equalisation-delay change, and until now our tree had no
	   tod_reload_update at all to call. a0 = NULL (`move $4,$zero` @0x688D4, the delay
	   slot) means "reuse the last sync values"; a1 = ctx+0x34 (`lw $5,0x34($16)`
	   @0x688CC) is the equalisation delay just written above. */
	tod_reload_update(NULL, ploam_ctx->ranged_delay);

	ONU_DEBUG_MSG("FSM O5 received Ranging_Time message");
	return 0;
}

/**
   The ONU with this ONU-ID switches off the laser; the ONU-ID, OMCI
   Port-ID, and all Alloc-ID, assignments are discarded. ONU moves to the
   Standby state.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_deact_onu_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	(void)msg;
	ONU_DEBUG_MSG("FSM O5->O2 received Deactivate_ONUID message");

	/*@ ORACLE @0x68904-0x68968: before leaving O5, decide which start-offset policy the NEXT
	   ranging should use, from a TWO-INTERVAL SLIDING SUM of the BWMAP-status classes
	   accumulated in gtc_us_handle. Both tests use `>= 2` (the oracle codes them as
	   `sltiu sum, 2` + `bnez`), and both arms are evaluated in this order, so when both fire
	   in the same call the second wins. Reproduced exactly.
	   See port_scoping/PLOAM_RANGING_ORACLE_SPEC.md. */
	/*@ #FAITHFUL-999zzzzhi: THE LOGIC WAS ALREADY EXACT; ONLY THE TEXT WAS OURS. Both arms
	   now carry 7.5.1's own wording, and the mapping was verified store-for-store rather
	   than inferred from the English:
	     arm 1  ctx[0x6f4] + ctx[0x6ec] >= 2  -> `sb $2,0x6ea' (flag := 1) -> $LC3
	     arm 2  ctx[0x6f8] + ctx[0x6f0] >= 2  -> `sb $zero,0x6ea' (flag := 0) -> $LC4
	   which is our start_offset_enable = 1 then = 0, in that order. Both prints are LEVEL 2
	   (`addiu $4,$zero,0x2' @0x6893c and @0x68964), matching ONU_DEBUG_ERR.
	   ⚠ THE ORACLE'S STRINGS TAKE NO ARGUMENT, so the running sum we used to print is gone.
	   That is a deliberate loss of OUR information to gain stock's wording: the counters are
	   still in ploam_ctx and readable if the number is ever wanted. What the oracle's phrasing
	   says and ours did not is WHY the switch happens -- it is an adaptation to the OLT's
	   BWMAP allocation scheme, not a complaint about our own burst timing.
	   ⛔ Do not "restore" the counts: four string rows (two oracle-only, two ours-only)
	   describe this one pair of prints, and re-adding an argument re-opens all four. */
	if (ploam_ctx->bwm_early_prev + ploam_ctx->bwm_early_cur >= 2) {
		ploam_ctx->start_offset_enable = 1;
		ONU_DEBUG_ERR("New BWMAP allocation scheme detected (start=0). "
			      "ONU switched to the new one.");
	}
	if (ploam_ctx->bwm_late_prev + ploam_ctx->bwm_late_cur >= 2) {
		ploam_ctx->start_offset_enable = 0;
		ONU_DEBUG_ERR("New BWMAP allocation scheme detected (stop=19439). "
			      "ONU switched to the new one.");
	}

	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
	/*@ #FAITHFUL-PORT (#152 S3): oracle @0x68988 `ori 0x100` — DACT,
	   UNGUARDED (no 0xFF test precedes it). */
	ploam_ctx->alarm |= PLOAM_ALARM_DACT;
	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		/*@ #FAITHFUL-PORT (#152 S3): oracle @0x68a0c `ori 0x200` = the DIS
		   alarm (gtc_alarm.ploam_dis). ⚠⚠ GUARDED — @0x689fc the oracle
		   re-reads the ctrl byte and `bne $3,$2` SKIPS the latch unless it
		   is 0xFF, so a DISABLE_ALL (0xF0) reaches O7 WITHOUT raising
		   ploam_dis. Verified 3-of-3 across the o4/o5/o6 copies; an
		   unguarded latch here would be MORE aggressive than stock. */
		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;

	}

	return 0;
}

/**
   Mark/Unmark this channel as encrypted.  Send 1 acknowledge after each
   correctly received message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_encr_port_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	ONU_DEBUG_MSG("FSM O5 received Encrypted_Port-ID message");

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat)
		return 0;

	/* ignore message with ctrl b==0 (xxxxxxba) */
	if ((msg->enc_portid.ctrl & 0x02) == 0) {
		ONU_DEBUG_WRN("FSM O5 Encrypted_Port-ID message is ignored");
		return 0;
	}

	ONU_DEBUG_MSG("FSM O5 %s Port-ID=0x%03x",
		      (msg->enc_portid.ctrl &
		       PLOAM_ENC_CTRL_ENABLE) ? "encrypt" : "decrypt",
		      (msg->enc_portid.port_id[0] << 8 |
		       msg->enc_portid.port_id[1]) >> 4);

	if (gtc_port_id_encryption_set((msg->enc_portid.port_id[0] << 8 |
					msg->enc_portid.port_id[1]) >> 4,
				       (msg->enc_portid.ctrl &
					PLOAM_ENC_CTRL_ENABLE) ? true :
				       false) != 0) {

		ONU_DEBUG_ERR("FSM O5 - encrypt/decrypt Port-ID failed");
		return -1;
	}

	return 0;
}

/**
   Send the password message 3 times.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_req_pwd_handle(struct ploam_context *ploam_ctx,
					union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;

	(void)msg;

	ONU_DEBUG_MSG("FSM O5 received Request_password message");

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.password.msg_id = PLOAM_UP_PASSWORD;
	msg_up.password.onu_id = ploam_ctx->onu_id;

	memcpy(&msg_up.password.data[0], &ploam_ctx->password[0],
	       PLOAM_FIELD_PASSWORD_LEN);

	/*@ ORACLE: the log lives INSIDE ploam_msg_send (@0x69D58); routing through it also
	   serialises the PLOAM TX FIFO. See patch 740.
	   #FAITHFUL-PORT (patch 999c): THREE CALLS AT REPEAT 1, not one call at repeat 3.
	   Oracle @0x68B94 / @0x68BA4 / @0x68BB4, each with `addiu $6,$zero,0x1`. The third
	   argument is the HARDWARE repeat factor (GTC_MTX_CTRL_REPEAT_MASK, drv_onu_reg_gtc.h
	   :1770), so repeat=3 is ONE FIFO entry the GTC re-sends, while stock queues THREE.
	   Both put three PLOAMu on the wire; what differs is FIFO occupancy, behaviour when
	   TXFUL hits mid-sequence (we would lose all three atomically, stock loses only the
	   untransmitted tail), and the PLOAM_US event log omcid reads — 1 record vs 3. */
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	return 0;
}

/**
   Send 1 acknowledge after each correctly received message. The ONU shall
   respond to the bandwidth allocations with the specified Alloc- ID. Until
   a T-CONT is properly mapped to the Alloc-ID, the idle GEM frames shall
   be sent.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_assign_alloc_id_handle(struct ploam_context *ploam_ctx,
						union ploam_dn_msg *msg)
{
	uint16_t alloc_id;
	uint32_t repn, pepn;
	uint32_t tcont;

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG
		    ("FSM O5 assign Alloc-ID message, repeated - ignored");
		return 0;
	}

	alloc_id = (msg->assign_alloc_id.alloc_id[0] << 8 |
		    msg->assign_alloc_id.alloc_id[1]) >> 4;

	ONU_DEBUG_MSG("FSM O5 - received Alloc-ID = 0x%03x, type %x", alloc_id,
		      msg->assign_alloc_id.type);

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("FSM O5 - received Alloc-ID = 0x%03x invalid",
			      alloc_id);
		return -1;
	}
	if(alloc_id == 0xff || alloc_id == 0xffff)
		return 0;

	switch (msg->assign_alloc_id.type) {
	case 0x01:
		/* 0x01 = GEM-encapsulated payload (Assign) */
		if (alloc_id == ploam_ctx->onu_id) {
			ONU_DEBUG_MSG("FSM O5 - set OMCI alloc ID");
			if (octrlg_tcont_set(OMCI_TCIX, alloc_id) != 0) {
				ONU_DEBUG_ERR
				    ("FSM O5 - can't assign Alloc-ID "
				     "(== ONU-ID)");
				return -1;
			}

			if (gtc_tcont_set(OMCI_TCIX, alloc_id) != 0) {
				ONU_DEBUG_ERR
				    ("FSM O5 - can't assign Alloc-ID "
				     "(== ONU-ID)");
				return -1;
			}

			ONU_DEBUG_MSG
			    ("FSM O5 - assign Alloc-ID = 0x%03x / "
			     "Tcont Idx 0x%03x (OMCI)", alloc_id, OMCI_TCIX);

		} else {
			uint32_t tmp = 0xffff;
			bool used;
			for (tcont=0; tcont<ONU_GPE_MAX_TCONT; tcont++) {
				if (gtc_tcont_get(tcont, &tmp, &used) == 0) {
					if (tmp != alloc_id)
						continue;
					if (octrlg_tcont_get(tcont,
							     &tmp) != 0) {
						tmp = 0xffff;
					}
					break;
				}
			}

			if (tmp == alloc_id) {
				/*@ #FAITHFUL-DEVIATION(print level info) (W684, B44): ERR in 7.5.1; the Alloc-ID is already on a T-CONT, nothing to do
				   (the new-T-CONT arm below logs at MSG) */
				ONU_DEBUG_ERR_INFO("FSM O5 - re-use Alloc-Id 0x%03x /"
				" Tcont Idx 0x%03x", alloc_id, tcont);
			} else {
				if (gtc_tcont_alloc_id_find(&tcont) != 0) {
					ONU_DEBUG_ERR(
					      "FSM O5 - can't find free TCONT");
					return -1;
				}
				if (octrlg_tcont_set(tcont, alloc_id) != 0) {
					ONU_DEBUG_ERR(
					      "FSM O5 - can't assign Alloc-ID");
					return -1;
				}
				if (gtc_tcont_set(tcont, alloc_id) != 0) {
					ONU_DEBUG_ERR(
					      "FSM O5 - can't assign Alloc-ID");
					return -1;
				}
				ONU_DEBUG_MSG(
				         "FSM O5 - assign Alloc-ID = 0x%03x / "
					 "Tcont Idx 0x%03x", alloc_id, tcont);
				if (octrlg_epn_get(tcont, &repn, &pepn) != 0)
					break;
				if (repn == 127)
					break;
				gpe_enqueue_enable(ploam_ctx->ctrl, repn, true);
			}
		}
		break;

	/* 0xff = De-assign this Alloc-ID */
	case 0xff:
		ONU_DEBUG_MSG("FSM O5 - remove traffic alloc ID %d", alloc_id);
		if (alloc_id == ploam_ctx->onu_id)
			break;
		if (octrlg_tcont_alloc_id_get(alloc_id, &tcont) != 0)
			break;
		ONU_DEBUG_MSG("FSM O5 - TCONT index %d", tcont);
		if (octrlg_epn_get(tcont, &repn, &pepn) != 0)
			break;
		if (repn == 127)
			break;
		gpe_enqueue_enable(ploam_ctx->ctrl, repn, false);
		gtc_tcont_alloc_id_remove(alloc_id);
		octrlg_tcont_alloc_id_delete(alloc_id);
		/*@ 🔴 #149's gtc_key_switching_time_invalidate() call USED TO BE HERE AND WAS IN THE
		   WRONG HANDLER — corrected by patch 999c. The address 0x68efc it cited is real and
		   is the module's ONLY relocation to that function, but it lies inside the O5
		   Request_Key handler (ploam_o5_handlers[13] = .text+0x68ED0, running to 0x69064),
		   NOT in this de-assign branch. The neighbourhood argument was simply false: the
		   relocations around 0x68efc are onu_debug_print, onu_random_get and ploam_msg_send
		   x6 — there is no octrlg_tcont_alloc_id_delete anywhere near it.
		   ⚠ The bug it caused was not cosmetic: invalidating here clobbers GTC+0x50 on every
		   Alloc-ID teardown, which can cancel a key switchover the OLT has already scheduled
		   on an unrelated Alloc-ID. */
		break;
	default:
		ONU_DEBUG_ERR("FSM O5 - Alloc-ID with type field = 0x%02x",
			      msg->assign_alloc_id.type);
		return -1;
	}

	return 0;
}

/**
   Send the Encryption Key message three times.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_req_key_handle(struct ploam_context *ploam_ctx,
					union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;
	/*@ #FAITHFUL-FIX(request_key repeat) — DEVIATIONS §C (W410 §6 / W417, TASKS #421 D9,
	   W423). The oracle's handler (0x68ed0-0x69064) has NO test of ctx+0x6bc, the repeat count
	   ploam_fsm publishes (0 loads in the span), so every copy of a Request_Key the OLT repeats
	   generates a FRESH key, bumps the key index and queues six more Encryption_Key messages:
	   the OLT receives interleaved fragments of several keys while our Key_Switching_Time
	   handler loads only the LAST one — a key mismatch after the switchover. An identical
	   consecutive Request_Key now RE-SENDS the key already generated (same words, same index,
	   no second invalidate). It is not ignored like the other guarded handlers' repeats:
	   G.984.3 has the OLT re-issue Request_Key when it did not receive the key, and with no
	   other downstream PLOAM in between that re-request is byte-identical, so ignoring it
	   would leave the OLT without a key (LOKi). Re-sending an as yet unswitched key answers
	   both cases; a fresh (non-repeat) Request_Key runs the oracle's path unchanged. */
	const bool repeat = (ploam_ctx->ds_msg_repeat != 0);

	(void)msg;

	ONU_DEBUG_MSG("FSM O5 received Request_Key message");

	/*@ #FAITHFUL-PORT (patch 999c): CANCEL ANY PENDING KEY SWITCHOVER FIRST.
	   ORACLE @0x68EFC — the module's one and only relocation to this function, and it is
	   the FIRST call after the debug print, with the key-buffer address computed in its
	   DELAY SLOT (`addiu $19,$17,0x71c`). A new Request_Key supersedes whatever switching
	   time the OLT armed for the previous key; leaving the old one armed would switch the
	   GTC to a key we are in the middle of replacing.
	   ⚠ This call previously sat in fsm_o5_assign_alloc_id_handle's de-assign branch — see
	   the retraction comment there. */
	if (!repeat)	/*@ #FAITHFUL-FIX(request_key repeat): once per key */
		gtc_key_switching_time_invalidate();

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.encrypt_key.msg_id = PLOAM_UP_ENCRYPTION_KEY;
	msg_up.encrypt_key.onu_id = ploam_ctx->onu_id;
	/*@ ORACLE @0x68F08-0x68F30: POST-increment — the message carries the OLD value.
	   #FAITHFUL-FIX(request_key repeat): a repeat re-sends the index of the key it
	   re-sends, i.e. the value the fresh request carried. */
	msg_up.encrypt_key.key_index = repeat ? (uint8_t)(ploam_key_index - 1) :
						ploam_key_index++;

	msg_up.encrypt_key.frag_index = 0;

	/*@ #FAITHFUL-PORT (patch 999c): THE KEY LIVES IN THE CONTEXT, NOT ON THE STACK.
	   ORACLE @0x68F3C-0x68F54 writes the four words straight to ploam_ctx+0x71C..0x72B
	   (`sw $2,0($3)` with $3 = ctx+0x71c + i*4), and the Key_Switching_Time handler reads
	   them back from there at @0x694A8-0x694B8. Our stack array meant the key was gone by
	   the time the OLT told us to switch, so gtc_key_set() had to be called too early —
	   see the note at the end of this function.
	   #FAITHFUL-DEVIATION(aes key entropy) — DEVIATIONS §B, user D5 (W403 LL-02): the oracle
	   fills the four words with onu_random_get(0, 0xFFFFFFFF), i.e. four CP0 Count reads
	   (@0x68f40 in a 4-pass loop); the key now comes from the kernel CSPRNG. Same four words at
	   the same place, same wire order below. #FAITHFUL-FIX(request_key repeat): a repeat
	   keeps the key it is re-sending. */
	if (!repeat)
		onu_random_bytes_get(ploam_ctx->aes_key, sizeof(ploam_ctx->aes_key));

	/*@ Wire order: key[0] is the MOST significant byte of word 0. ORACLE @0x68F64-0x68FA0
	   emits srl 24/16/8/0 into msg bytes 4,5,6,7 in that order. */
	msg_up.encrypt_key.key[3] = ploam_ctx->aes_key[0] & 0xFF;
	msg_up.encrypt_key.key[2] = (ploam_ctx->aes_key[0] >> 8) & 0xFF;
	msg_up.encrypt_key.key[1] = (ploam_ctx->aes_key[0] >> 16) & 0xFF;
	msg_up.encrypt_key.key[0] = (ploam_ctx->aes_key[0] >> 24) & 0xFF;
	msg_up.encrypt_key.key[7] = ploam_ctx->aes_key[1] & 0xFF;
	msg_up.encrypt_key.key[6] = (ploam_ctx->aes_key[1] >> 8) & 0xFF;
	msg_up.encrypt_key.key[5] = (ploam_ctx->aes_key[1] >> 16) & 0xFF;
	msg_up.encrypt_key.key[4] = (ploam_ctx->aes_key[1] >> 24) & 0xFF;

	msg_up.encrypt_key.frag_index = 0;

	/*@ ORACLE: the log lives INSIDE ploam_msg_send (@0x69D58); routing through it also
	   serialises the PLOAM TX FIFO. See patch 740.
	   #FAITHFUL-PORT (patch 999c): three calls at repeat 1 — oracle @0x68FA4 / @0x68FB4 /
	   @0x68FC4, each `addiu $6,$zero,0x1`. Rationale in fsm_o5_req_pwd_handle. */
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	msg_up.encrypt_key.key[3] = ploam_ctx->aes_key[2] & 0xFF;
	msg_up.encrypt_key.key[2] = (ploam_ctx->aes_key[2] >> 8) & 0xFF;
	msg_up.encrypt_key.key[1] = (ploam_ctx->aes_key[2] >> 16) & 0xFF;
	msg_up.encrypt_key.key[0] = (ploam_ctx->aes_key[2] >> 24) & 0xFF;
	msg_up.encrypt_key.key[7] = ploam_ctx->aes_key[3] & 0xFF;
	msg_up.encrypt_key.key[6] = (ploam_ctx->aes_key[3] >> 8) & 0xFF;
	msg_up.encrypt_key.key[5] = (ploam_ctx->aes_key[3] >> 16) & 0xFF;
	msg_up.encrypt_key.key[4] = (ploam_ctx->aes_key[3] >> 24) & 0xFF;

	msg_up.encrypt_key.frag_index = 1;

	/*@ ORACLE @0x6901C / @0x6902C / @0x6903C, again repeat 1 each. */
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	/*@ 🔴 #FAITHFUL-PORT (patch 999c): THERE IS DELIBERATELY NO gtc_key_set() HERE.
	   The oracle's Request_Key handler runs from 0x68ED0 to 0x69064 and contains exactly
	   four distinct callees — onu_debug_print, gtc_key_switching_time_invalidate,
	   onu_random_get and ploam_msg_send. gtc_key_set has ONE relocation in the entire
	   module and it is at 0x694B4, inside the Key_Switching_Time handler.
	   ⚠ WHY IT MATTERS: G.984.3 keys are switched at an OLT-chosen frame counter. Loading
	   the new key into GTC_AES_DEKEY the instant we generate it switches the receiver over
	   BEFORE the OLT starts encrypting with it, so every downstream frame in the window
	   between Request_Key and Key_Switching_Time decrypts to garbage. Fiber-less nothing
	   can observe this. */

	return 0;
}

/**
   Logical Management port is assigned with the Port-ID. Send 1 acknowledge
   after each correctly received message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_cfg_port_id_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	int error;

	ONU_DEBUG_MSG("FSM O5 received Configure Port-ID message");

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG(
		      "FSM O5 received Configure Port-ID message, "
		     "repeated - ignored");
		return 0;
	}

	if (msg->config_port_id.ctrl & ~0x01) {
		ONU_DEBUG_ERR("FSM O5 - Configure Port-ID with "
			      "ctrl field = 0x%x", msg->config_port_id.ctrl);
		return -1;
	}

	error = 0;
	/* activate */
	if (msg->config_port_id.ctrl & 0x01) {
		/* terminate old OMCI connection if any */
		if (ploam_ctx->omci_port_id != ONU_ID_VALUE_BROADCAST)
			error |= gem_port_remove(ploam_ctx->omci_port_id);

		/* set new OMCI connection */
		ploam_ctx->omci_port_id = (msg->config_port_id.port_id[0] << 8 |
					 msg->config_port_id.port_id[1]) >> 4;

		error |= gtc_port_id_type_set(ploam_ctx->omci_port_id,
					 GTC_RXPID_WR_FT_0_OMCI);
		error |= gtc_port_id_enable(ploam_ctx->omci_port_id, true);
		error |= ictrlg_gem_port_set(ploam_ctx->omci_port_id,
					   true,
					   false,
					   OMCI_GPIX,
					   GPE_DIRECTION_BIDIRECTIONAL);
		error |= octrlg_gem_port_set(ploam_ctx->omci_port_id, OMCI_GPIX,
					   GPE_DIRECTION_BIDIRECTIONAL);

		ONU_DEBUG_MSG("FSM O5 set new OMCI connection %d",
			      ploam_ctx->omci_port_id);

		/*@ #FAITHFUL-PORT (patch 999h) S4-D6: ORACLE @0x69188, `lw $4,0x718($16)` in the
		   delay slot -> gpe_dbg_channel_activate(ctrl). ⚠ ITS RETURN IS *NOT* FOLDED INTO
		   `error`: @0x69190 `beqz $2` only guards a log line, and the handler's own error
		   word ($17) is untouched on this leg. So a failed debug channel must NOT make
		   Configure-Port-ID fail -- the OMCI connection the OLT actually asked for is
		   already up by this point. */
		if (gpe_dbg_channel_activate(ploam_ctx->ctrl) != 0)
			ONU_DEBUG_ERR("Debug Channel activate failed");
	} else { /* deactivate */
		ONU_DEBUG_MSG("FSM O5 deactivate OMCI connection");
		/*@ #FAITHFUL-FIX(cfg_port_id deactivate guard) — DEVIATIONS §C (W403 LL-10,
		   TASKS #421 D9, W423). The oracle calls gem_port_remove(ctx+0x38) unconditionally
		   here (@0x691bc, `lhu $4,0x38($16)' in the delay slot) although 0xFF is its own
		   "no OMCI port" sentinel, tested before the same call in the activate arm
		   (@0x690f0-0x690f4), in ploam_fsm_cleanup and in gpe_dbg_channel_activate. With no
		   OMCI port configured (a deactivate before any activate, or a second one) it tore
		   down GEM port 255 — encryption, Port-ID enable, ICTRLG/OCTRLG rows — which is a
		   legal data Port-ID that OMCI may have provisioned. Same test as the activate arm;
		   with an OMCI port configured this is the oracle's path. */
		if (ploam_ctx->omci_port_id != ONU_ID_VALUE_BROADCAST)
			error |= gem_port_remove(ploam_ctx->omci_port_id);
		/*@ Emits nothing. Without it GCC jump-threads the known-zero `error' of the 0xFF path
		   past the final test and duplicates the deactivate tail below — two
		   gpe_dbg_channel_deactivate call sites where the oracle (@0x691d0) and gate 2at have
		   one (measured, W423). */
		OPTIMIZER_HIDE_VAR(error);
		ploam_ctx->omci_port_id = ONU_ID_VALUE_BROADCAST;

		/*@ #FAITHFUL-PORT (patch 999h) S4-D6: ORACLE @0x691d0, with the
		   `sh $2,0x38($16)` that clears omci_port_id to 0xFF in its DELAY SLOT -- which is
		   why the order above (remove, then clear, then deactivate) is the oracle's and not
		   an arrangement of mine. Return ignored here as well (@0x691d8 guards a log only,
		   and the callee cannot return non-zero anyway). */
		if (gpe_dbg_channel_deactivate(ploam_ctx->ctrl) != 0)
			ONU_DEBUG_ERR("Debug Channel deactivate failed");
	}

	if (error != 0) {
		ONU_DEBUG_ERR("FSM O5 - activate/deactivate Port-ID failed");
		return -1;
	}

	return 0;
}

/**
   PEE Alarm is asserted at the ONU.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_phy_eqpmnt_err_handle(struct ploam_context *ploam_ctx,
					       union ploam_dn_msg *msg)
{
	(void)msg;

	ONU_DEBUG_MSG("FSM O5 received PEE message");

	ploam_ctx->ds_pee = true;
	ploam_ctx->ds_count_pee = 0;

/*
   Set software alarm indication.  Clear after 1 s unless another message
   of this type is received. This information is supposed to be used by
   higher layer application software.
*/

	return 0;
}

/**
   ONU adjusts its transmitted power level accordingly.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_change_pwr_lvl_handle(struct ploam_context *ploam_ctx,
					       union ploam_dn_msg *msg)
{
	int pl;

	if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_INCREASE) {
		ONU_DEBUG_MSG("FSM O5 increasing power level");
	} else if (msg->chg_pow_lvl.ctrl == PLOAM_CPL_DECREASE) {
		ONU_DEBUG_MSG("FSM O5 decreasing power level");
	} else {
		ONU_DEBUG_WRN("FSM O5 no action (CPL ctrl=0x%04x)",
			      msg->chg_pow_lvl.ctrl);
		return 0;
	}

	pl = ploam_pl_change_power_level(pl_keep0, msg->chg_pow_lvl.ctrl, ploam_ctx->powerlevel, &ploam_ctx->powerlevel);
	if (pl == PLOAM_PL_NO_CALL) {
		ONU_DEBUG_MSG("FSM O5 power level request not applied (power_level normal)");
		return 0;
	}

	sn_pl_olt_level();
	optic_powerlevel_set ( (uint8_t)pl );

	return 0;
}

/**
   ONU checks link number, and acts upon APS commands.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int onu_fsm_o5_psthandle(struct ploam_context *ploam_ctx,
				       union ploam_dn_msg *msg)
{
	union ploam_up_msg msg_up;
	(void)ploam_ctx;

	ONU_DEBUG_MSG("FSM O5 received PST message");

	memset(&msg_up, 0, sizeof(union ploam_up_msg));
	msg_up.pst.msg_id = PLOAM_UP_PST;
	msg_up.pst.onu_id = ploam_ctx->onu_id;
	msg_up.pst.k1_byte = msg->pst.k1_byte;
	msg_up.pst.k2_byte = msg->pst.k2_byte;

	/*@ ORACLE: the log lives INSIDE ploam_msg_send (@0x69D58); routing through it also
	   serialises the PLOAM TX FIFO. See patch 740. */
	ploam_msg_send(ploam_ctx, &msg_up, 1);

	/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 996): the LINK-MISMATCH (MIS)
	   alarm — the LAST of the five software PLOAM alarms to get a writer, and
	   the ONLY one whose CLEAR also exists in the oracle.
	     0x69378 lbu $3,0x12($sp)   ; byte 2 of the UPSTREAM buffer just built
	     0x6937c lbu $2,0x2($17)    ; msg[2]
	     0x69380 beq $3,$2,0x69398  ; equal -> CLEAR, else -> SET
	     0x69384 addiu $2,$zero,-0x401   (delay slot, = ~0x400)
	     0x69388/0x6938c/0x69394    alarm |= 0x400        (SET arm)
	     0x69398/0x6939c/0x693a0    alarm &= ~0x400       (CLEAR arm)
	   ⚠⚠ THE COMPARISON IS AGAINST A CONSTANT ZERO, and seeing that is the
	   whole job. `0x12($sp)` is byte 2 of the 12-byte upstream PST this handler
	   just assembled. I read all twelve of the handler's stores: it writes
	   0x10, 0x11, 0x13 and 0x14 only — byte 2 keeps the 0 put there by
	   `sw $zero,0x10($sp)` @0x69358. The reload after the `jal` is a GCC
	   artefact (the buffer address escaped into ploam_msg_send, so the compiler
	   cannot prove it unchanged); nothing in that callee tree writes the
	   caller's buffer. ⇒ the test is `0 == msg->pst.line_num`, and our
	   memset+field-store form states that instead of reproducing the reload.
	   ⭐ THE VENDOR HEADER CONFIRMS THE SEMANTICS INDEPENDENTLY: msg[2] is
	   `line_num`, documented "0 or 1". The ONU echoes the OLT's PST carrying
	   its own line number and raises G.984.3 link-mismatch when the OLT names
	   a line it is not on.
	   ⚠ POLARITY: equal -> CLEAR, differing -> SET. Backwards would report a
	   permanent mismatch on a correctly provisioned line, and nothing
	   fiber-less can tell the two apart. */
	if (msg->pst.line_num != PLOAM_PST_OWN_LINE_NUM)
		ploam_ctx->alarm |= PLOAM_ALARM_MIS;
	else
		ploam_ctx->alarm &= ~PLOAM_ALARM_MIS;

	return 0;
}

/**
   The ONU starts a timer, and accumulates the downstream errors. An
   acknowledge is sent for each correct message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_ber_interval_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	uint32_t val;

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat) {
		ONU_DEBUG_MSG(
		     "FSM O5 received BER interval message, "
		     "repeated - ignored");
		return 0;
	}

	val = msg->ber_int.interval[0] << 24 |
	    msg->ber_int.interval[1] << 16 |
	    msg->ber_int.interval[2] << 8 | msg->ber_int.interval[3];

	ONU_DEBUG_MSG("FSM O5 received BER interval message (0x%08x)", val);

	gtc_bip_interval_set(val);

	/*@ #FAITHFUL-PORT (patch 999g): THE MISSING PRODUCER OF THE REI ONE-SHOT SUPPRESSOR.
	   ORACLE @0x69444 `sb $3, 0x6d1($16)` with $3 = 1 loaded @0x69440 — the store sits
	   between the dsimask load @0x6943C and the `ori 0x8000` @0x69448, i.e. inside the same
	   three-instruction tail, unconditional on this leg.
	   ⭐ WHY IT MATTERS OUT OF PROPORTION TO ITS SIZE: patch 999b ported the CONSUMER of
	   ctx+0x6d1 (the test @0x6a5d8 and the delay-slot clear @0x6a5e8, in the O5 state entry)
	   but NOTHING in our tree ever set the flag, so the suppression 999b added could never
	   fire — a mechanism with a reader and no writer. `./ctx_access.py 0x6d1` lists EXACTLY
	   THREE oracle accesses — 0x69444 (this store), 0x6a5d8, 0x6a5e8 — so this is the whole
	   producer side and the mechanism is complete once it lands.
	   Semantics: BER_Interval re-arms the BERINTV interrupt, and the first expiry after a
	   re-arm reports a window the OLT never asked for; stock swallows exactly one REI. */
	ploam_ctx->rei_suppress_once = 1;

	/*@ #FAITHFUL-PORT (patch 999g): SHADOW ONLY — the oracle does NOT push the mask here.
	   ORACLE @0x6943C `lw $2,0x6d4($16)` / @0x69448 `ori $2,$2,0x8000` / @0x6944C
	   `sw $2,0x6d4($16)`, then straight into the epilogue @0x69450.
	   `gtc_downstream_imask_set` IS a named oracle symbol (0x56F48) and it does not appear
	   in this handler's relocation set at all. The hardware commit lives in the two DS entry
	   points, which is why the accompanying half of this patch had to be written first:
	     · thread/timer leg  @0x21958-@0x2196c  lw ctx+0x6d4 ; TAIL-CALL imask_set  (onu_timer_exec)
	     · DS ISR leg        @0x4ab3c-@0x4ab44  jal imask_set ; lw ctx+0x6d4 in the delay slot
	   ⚠⚠ REMOVING THIS LINE ALONE WOULD HAVE BEEN A REGRESSION, NOT A FIX. Our DS ISR had no
	   commit at all, so the shadow would have been set and never written to hardware and
	   BERINTV would simply never arm. The commit is added to onu_isr_gtc_ds in the same
	   patch. That is the transitive-comparison rule doing real work: an ORACLE-ONLY call in
	   one function is only safe to delete once you have found where the oracle does it
	   INSTEAD.
	   ⚠ Contrast `ploam_fsm_cleanup`, where 999e deliberately KEPT our extra push and
	   ledgered it: there the shadow is being CLEARED, and dropping the push would leave
	   BERINTV armed in hardware while the shadow says it is off. Dropping a write that
	   re-enables is recoverable; dropping a write that disables is not. */
	ploam_ctx->dsimask |= GTC_DSIMASK_1_BERINTV;

	return 0;
}

/**
   ONU prepares to switch the key at the indicated time. Send 1 acknowledge
   after each correctly received message.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o5_key_switch_time_handle(struct ploam_context *ploam_ctx,
						union ploam_dn_msg *msg)
{
	ONU_DEBUG_MSG("FSM O5 received Key switching Time message");

	ploam_ack_send(ploam_ctx, msg);

	if (ploam_ctx->ds_msg_repeat)
		return 0;

	/*@ #FAITHFUL-PORT (patch 999c): LOAD THE KEY, THEN ARM THE SWITCHOVER.
	   ORACLE @0x694A8-0x694B8: the four arguments are loaded from ploam_ctx+0x728, +0x724,
	   +0x720, +0x71C into a0..a3 — i.e. the key words IN REVERSE. That is not a mistake to
	   correct: gtc_key_set writes a0 to GTC+0x040 = aes_dekey[0] and a3 to GTC+0x04C =
	   aes_dekey[3] (see the citation on gtc_key_set in drv_onu_ll_gtc.c), so the hardware
	   register file is filled back-to-front relative to the key words. Our previous
	   (misplaced) call already had this order right — it is preserved verbatim.
	   ⚠ It sits INSIDE the ds_repeat_count guard, so a retransmitted Key_Switching_Time
	   re-arms nothing and reloads nothing, exactly as the oracle's `beqz` @0x694A0 does. */
	gtc_key_set(ploam_ctx->aes_key[3], ploam_ctx->aes_key[2],
		    ploam_ctx->aes_key[1], ploam_ctx->aes_key[0]);

	gtc_switching_time_set(msg->key_switch_time.frame_counter[0] << 24 |
			       msg->key_switch_time.frame_counter[1] << 16 |
			       msg->key_switch_time.frame_counter[2] << 8 |
			       msg->key_switch_time.frame_counter[3]);

	return 0;
}

/**
   The ONU with this ONU-ID switches off the laser; the ONU-ID, OMCI
   Port-ID, and all Alloc-ID, assignments are discarded. ONU moves to the
   Standby state.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o6_deact_onu_id_handle(struct ploam_context *ploam_ctx,
					     union ploam_dn_msg *msg)
{
	(void)msg;

	onu_timer_stop(ONU_TIMER_TO2);
	ONU_DEBUG_MSG("FSM O6->O2 received Deactivate_ONUID message");
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
	/*@ #FAITHFUL-PORT (#152 S3): oracle @0x6a2a4 `ori 0x100` — the DACT
	   alarm, exported as gtc_alarm.ploam_dact. UNGUARDED, unlike the
	   DIS latches. */
	ploam_ctx->alarm |= PLOAM_ALARM_DACT;

	return 0;
}

/**
   Disable option: Moves the ONU to the Emergency Stop state. The ONU
   cannot respond to upstream bandwidth allocations.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 If message was handled
*/
STATIC INLINE int fsm_o6_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((onu_sn_equal(ploam_ctx->vendor_sn, msg->disable_sn.serial_number)
	     && msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
	    || msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ALL) {

		onu_timer_stop(ONU_TIMER_TO2);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);

		/*@ #FAITHFUL-PORT (#152 S3): oracle @0x6a488 `ori 0x200` = the DIS
		   alarm (gtc_alarm.ploam_dis). ⚠⚠ GUARDED — @0x6a478 the oracle
		   re-reads the ctrl byte and `bne $3,$2` SKIPS the latch unless it
		   is 0xFF, so a DISABLE_ALL (0xF0) reaches O7 WITHOUT raising
		   ploam_dis. Verified 3-of-3 across the o4/o5/o6 copies; an
		   unguarded latch here would be MORE aggressive than stock. */
		if (msg->disable_sn.ctrl == PLOAM_DSN_DISABLE_ONE)
			ploam_ctx->alarm |= PLOAM_ALARM_DIS;

	}

	return 0;
}

/**
   The ONU moves to Ranging state (O4), or to Operation state (O5).

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o6_popup_handle(struct ploam_context *ploam_ctx,
				      union ploam_dn_msg *msg)
{
	/* Broadcast POPUP message (PLOAMd = POPUP; with ONU-ID = 0xFF) is
	   received */
	if (msg->message.onu_id == ONU_ID_VALUE_BROADCAST) {
		onu_timer_stop(ONU_TIMER_TO2);
		onu_timer_start(ONU_TIMER_TO1, ploam_ctx->ploam_timeout_1);
		/* Recalculate upstream header pattern with T3PreRanged */
		if (gtc_upstream_header_create(ploam_ctx->guard_bits,
					       ploam_ctx->t1_bits,
					       ploam_ctx->t2_bits,
					       ploam_ctx->t3_pre_ranged_bits,
					       ploam_ctx->t3_pattern,
					       ploam_ctx->delimiter) != 0) {

			ONU_DEBUG_ERR
			    ("FSM O6 - creation of Upstream Header failed");
			/*@ #FAITHFUL-FIX(o6 popup timer restore) — DEVIATIONS §C (W403 LL-03,
			   TASKS #421 D9, W423). The oracle (@0x6a2c8 stop TO2, @0x6a2d4 start TO1,
			   @0x6a2f8 header create, failure -> print @0x6a310 -> `j 0x6a41c', still O6)
			   leaves TO1 armed in a state whose handler has no TO1 arm (fsm_o6 tests
			   only 0x60/0x10/0x400 @0x6a1dc/@0x6a1f4/@0x6a1fc) and TO2 stopped: when TO1
			   expires, onu_gtc_ds_handle sets PLOAM_TO1_EXPIRED, nothing in O6 clears
			   it, and ploam_fsm loops on its state-unchanged arm forever (a second W204
			   fixpoint). The POPUP could not be honoured, so the timers go back to what
			   O6 runs on: TO1 off, TO2 re-armed, and O6's own TO2 exit takes the ONU to
			   O1 (G.984.3: O6 -> O1 on TO2 expiry), where the burst overhead is rebuilt
			   from a fresh Upstream_Overhead. Only this failure arm changes. */
			onu_timer_stop(ONU_TIMER_TO1);
			onu_timer_start(ONU_TIMER_TO2, ploam_ctx->ploam_timeout_2);
			return -1;
		}
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999): the BROADCAST arm was
		   missing four calls and had two arguments wrong. Oracle sequence
		   @0x6a344-0x6a38c, in order:
		     sh $zero,0x6e6 @0x6a348 · gtc_offset_set(sum>>3,&offset_curr)
		       @0x6a34c · sh $zero,0x6e8 @0x6a350 (the jal's DELAY SLOT)
		     gtc_ploam_flush()                    @0x6a354
		     gtc_delay_adjust(0, 0, off<<3)       @0x6a368
		     onu_serial_number_send(ctx, 1)       @0x6a374
		     gtc_ranged_delay_enable(0)           @0x6a37c
		     gtc_tx_control(1, 1)                 @0x6a388
		   🔴 ARGUMENT 1 — gtc_delay_adjust's EqD is **0**, not ranged_delay:
		   `move $5,$zero` @0x6a360. The oracle DIFFERENTIATES the two POPUP
		   arms deliberately — broadcast goes to O4 (NOT yet re-ranged, so no
		   EqD to apply) and directed goes to O5 (ranged, EqD valid, @0x6a3d0
		   `lw $5,0x34($16)`). Passing the stale EqD on the broadcast path
		   applies a ranging correction the OLT has not re-issued.
		   🔴 ARGUMENT 2 — request-only is **1** here: `addiu $5,$zero,0x1`
		   @0x6a38c, the delay slot of `jal gtc_tx_control` @0x6a388. Ours
		   passed 0, i.e. we allowed FULL upstream in O4 where stock allows
		   PLOAM-requests only. Wire-visible on fiber.
		   ⚠ This note read: "`gtc_tx_control(a0,a1)` = our gtc_tx_enable(a0)
		   followed by gtc_ploam_request_only_enable(a1) — that is the oracle's
		   own internal order (@0x56e78-0x56e8c sets the GTC bit, THEN forwards
		   a1), so the two-call spelling is faithful here." Correct, and this
		   site did spell it in the right order — but two OTHER sites did not
		   (one inverted, one omitted a1 entirely). Patch 999n (#158) ported the
		   real two-argument gtc_tx_control, so the spelling no longer has a
		   wrong way to be written. */
		ploam_ctx->offset_curr = 0;
		gtc_offset_set(ploam_start_offset(ploam_ctx,	/*@ #FAITHFUL-FIX(burst overhead bound) */
						  ploam_ctx->t3_pre_ranged_bits),
			       &ploam_ctx->offset_curr);
		ploam_ctx->offset_corr = 0;
		gtc_ploam_flush();
		gtc_delay_adjust(false, 0,
				 (uint32_t)ploam_ctx->offset_curr << 3);
		onu_serial_number_send(ploam_ctx, 1);
		gtc_ranged_delay_enable(false);
		gtc_tx_control(true, 1);	/*@ ORACLE @0x6A388, a1 = 1 @0x6A38C */
		/*@ #FAITHFUL-PORT(473 D-1) — 999zzzzzzzzz3, W544 D-1 = W545 F1: RE-ARM THE SERIAL-NUMBER
		   RESPONSES. Oracle `sb $2,0x6fc($16)` @0x6a3a4 with $2 = 1 (@0x6a390), in the delay slot of
		   the print's jal: after gtc_tx_control(1,1), before ploam_fsm_state_set(O4), unconditional.
		   ctx+0x6fc is our sn_mode, the flag gtc_us_handle tests before it answers a Serial_Number /
		   ranging request (usistat REQE). 7.5.1 stores it 7 times (sets @0x6a3a4 and @0x6b164, the
		   latter O2's Upstream_Overhead arm; five clears); this set was the one we lacked. Without it
		   the ONU answered only the single SN this arm queues above and ignored every later request
		   until TO1 dropped it to O2 — a full re-activation where stock re-ranges from the POPUP. */
		ploam_ctx->sn_mode = true;
		ONU_DEBUG_MSG("FSM O6->O4 received broadcast POPUP message");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O4);
		return 0;
	} else { /* Directed POPUP message (PLOAMd = POPUP;
		    with ONU-ID = ID of ONU) is received */
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999): the DIRECTED arm was
		   missing gtc_ranged_delay_set() and ran its calls out of order.
		   Oracle @0x6a3bc-0x6a3e8: onu_timer_stop(2) · gtc_ranged_delay_set(
		   ctx->0x34) @0x6a3c4 (a0 in the delay slot @0x6a3c8) ·
		   gtc_delay_adjust(0, ctx->0x34, off<<3) @0x6a3d8 ·
		   gtc_tx_control(1, 0) @0x6a3e4 (a1 = `move $5,$zero` @0x6a3e8) ·
		   two prints · ploam_fsm_state_set(O5).
		   ⚠ Without gtc_ranged_delay_set the EqD REGISTER is never
		   reprogrammed on the O6->O5 return, so the framer keeps whatever it
		   had while the context believes the popup restored it. Note the
		   oracle passes the SAME ctx->0x34 to both calls — the register write
		   and the delay-adjust are a pair.
		   ⚠ request-only is 0 on THIS arm (O5 = full upstream), which is the
		   opposite of the broadcast arm above. Ours already had it right. */
		onu_timer_stop(ONU_TIMER_TO2);
		gtc_ranged_delay_set(ploam_ctx->ranged_delay);
		gtc_delay_adjust(false, ploam_ctx->ranged_delay,
				 (uint32_t)ploam_ctx->offset_curr << 3);
		gtc_tx_control(true, 0);	/*@ ORACLE @0x6A3E4, a1 = 0 @0x6A3E8 */
		ONU_DEBUG_MSG("FSM O5 enable upstream transmission");
		ONU_DEBUG_MSG("FSM O6->O5 received directed POPUP message");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O5);
		return 0;
	}
}

/*@*
   Swift_POPUP handler for O6.

   #FAITHFUL-PORT (#152 BUNDLE A, patch 999) 🔴 THIS MESSAGE WAS DROPPED ENTIRELY.
   `PLOAM_DN_SWIFT_POPUP` (0x16) did not exist as a constant in our tree and fsm_o6
   tested only 5 / 0x0C / 6, so a Swift_POPUP was silently ignored and the ONU never
   returned to O5. Measured: our fsm_o6 body contained no 0x16 immediate at all, and
   it had 5 `ploam_fsm_state_set` calls against the oracle's 6.

   ORACLE fsm_o6 @0x6a48c-0x6a4f4:
     lbu $2,0x1($17) ; addiu $3,$zero,0x16 ; bne $2,$3,0x6a4fc     -> msg_id == 0x16
     lw $2,0x10($16) ; andi $2,$2,0x60 ; bnez $2,0x6a500           -> ONLY if no LOS/LOF
     onu_timer_stop(2)                    @0x6a4ac
     gtc_ranged_delay_set(ctx->0x34)      @0x6a4b4
     gtc_delay_adjust(0, ctx->0x34, off<<3) @0x6a4c8
     gtc_tx_control(1, 0)                 @0x6a4d4  (a1 = move $5,$zero @0x6a4d8)
     onu_debug_print ; ploam_fsm_state_set(ctx, 5)

   ⚠ THE LOS/LOF GATE IS PART OF THE MESSAGE, not of the state entry: a Swift_POPUP
   arriving while the ONU still sees loss of signal is DISCARDED. The directed POPUP
   above has no such gate. Do not "harmonise" them.
   ⚠ Body is otherwise identical to the directed POPUP arm (one fewer debug line);
   they are kept as separate functions because the oracle keeps them as separate
   dispatch arms with different guards.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return 0 always
*/
STATIC INLINE int fsm_o6_swift_popup_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	(void)msg;

	if (ploam_ctx->event & (PLOAM_LOS | PLOAM_LOF))
		return 0;

	onu_timer_stop(ONU_TIMER_TO2);
	gtc_ranged_delay_set(ploam_ctx->ranged_delay);
	gtc_delay_adjust(false, ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);
	gtc_tx_control(true, 0);		/*@ ORACLE @0x6A4D4, a1 = 0 @0x6A4D8 */
	/*@ #FAITHFUL-999zzzzw0 (W382 O6): the oracle's text, $LC70 @0x6a4dc/0x6a4e0, level 0 (`move $4,$zero' @0x6a4e8). */
	ONU_DEBUG_MSG("FSM O6->O5 received swift POPUP message");
	ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O5);

	return 0;
}

/**
   Enable option: Moves the ONU to the Standby state. The ONU restarts the
   activation process, as specified in Clause 10.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_o7_dis_ser_num_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	if ((msg->disable_sn.ctrl == PLOAM_DSN_ENABLE_ONE &&
	     onu_sn_equal(ploam_ctx->vendor_sn,
				      msg->disable_sn.serial_number) == true)
	    || (msg->disable_sn.ctrl == PLOAM_DSN_ENABLE_ALL)) {
		/*@ oracle @0x6a148, BEFORE the transition -- see the note below. */
		gtc_tx_control_optic(1);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);

		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 996): CLEAR the DIS alarm.
		   ORACLE @0x6a15c `lw $3,0x734($16)` / @0x6a160
		   `addiu $2,$zero,-0x201` (= ~0x200) / @0x6a164 `and` / @0x6a16c
		   `sw $2,0x734($16)` in the delay slot of `j 0x6a180`.
		   Counterpart of the DIS latches patch 993 added: an OLT re-enable
		   is the only thing that retires ploam_dis, so without this the
		   alarm stuck until reboot.
		   ⚠⚠ ORDER IS LOAD-BEARING: the oracle re-reads the alarm word
		   AFTER the nested ploam_fsm_state_set(ctx, O2) above, whose O2
		   entry action SETS SUF. Computing `alarm & ~DIS` before that call
		   and storing it after would clobber the freshly-set SUF bit. Keep
		   this read-modify-write below the transition.
		   ✅ THE LASER RE-ENABLE IS NOW PORTED (patch 999zp). It sits
		   ABOVE the transition, matching the oracle's order at @0x6a148
		   (gtc_tx_control_optic(1)) -> @0x6a150 (ploam_fsm_state_set O2)
		   -> @0x6a15c..@0x6a16c (the DIS clear below). Until 999zp this was
		   deferred under the old "laser LAST" rule, and the recorded
		   consequence was real: on an OLT re-enable the ONU returned to O2
		   with its transmitter still off, i.e. it never came back after an
		   OLT-commanded disable. The rule is now author-freely/gate-
		   ACTIVATION (CLAUDE.md §LASER), so the half that was missing has
		   landed with the half that was already here.
		   ⛔ This is the ONLY unconditional laser ENABLE in our tree, and it
		   is correctly gated on the OLT's own Disable_Serial_Number(enable)
		   message -- never on a bare state transition. Do not hoist it out
		   of this `if`. Full note: PLOAM_FSM_DECODE_2026-08-05.md §3a. */
		ploam_ctx->alarm &= ~PLOAM_ALARM_DIS;
		return 0;
	}

	ONU_DEBUG_MSG("FSM O7 "
		      "received Disable_Serial_Number message with "
		      "Disable or SN doesn't match");
	return -1;
}

/**
   Incorrect message handler for O5 state

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1
*/
STATIC INLINE int fsm_o5_incorrect_msg_handle(struct ploam_context *ploam_ctx,
					      union ploam_dn_msg *msg)
{
	(void)ploam_ctx;
	(void)msg;

	return -1;
}

/*@ #FAITHFUL-PORT (#118 / #152 S2, patch 992): the oracle's PSM event codes for
   the O5 Sleep_Allow message, read off the `movz` at @0x69670:
       lbu   $5, 0x2($16)          ; $5 = msg[2]
       addiu $2, $zero, 0x20
       addiu $3, $zero, 0x40
       movz  $2, $3, $5            ; if msg[2] == 0 then $2 = 0x40
   ⚠ `movz rd,rs,rt` moves WHEN rt IS ZERO, so the mapping is the opposite of
   the naive reading of the instruction order: **OFF (msg[2]==0) is 0x40 and ON
   is 0x20.** Getting this backwards would ask the PSM for sleep exactly when
   the OLT forbids it — and nothing fiber-less would notice.
   Our psm_event_set() takes the mask alone (patch 750), so the constants go in
   as the mask the oracle passes in a1. */
#define PSM_EVENT_SLEEP_ALLOW_ON            0x20
#define PSM_EVENT_SLEEP_ALLOW_OFF           0x40

/*@*
   O5 Sleep_Allow message handler — oracle ANONYMOUS@0x69614, 184 B.

   #FAITHFUL-PORT (#118 / #152 S2, patch 992). Index 0x18 of ploam_o5_handlers,
   one of the two genuinely-missing rows behind the 21-vs-25 table gap.

   Faithful in full: it sends **no ACK** and never touches the PLOAM state
   (verified — the callee closure of 0x69614..0x696cc is exactly
   {onu_debug_print ×2, psm_event_set} with no `jalr`), and it returns literal 0
   on BOTH paths (`move $2,$zero` @0x696c0 is reached from the success branch
   @0x69680 and from the error-print tail alike).

   ⚠ ONE DELIBERATE, DOCUMENTED DIVERGENCE — the PSM context argument. The
   oracle calls `psm_event_set($17, event)` where `$17 = *(ploam_ctx+0x718) +
   0x13534`, i.e. it reaches PSM through a stored base pointer. OURS takes the
   mask alone, because our psm_event_set ORs into a single file-static PSM
   context (`MAX_ONU_INSTANCES` is 1) — the same shape already accepted for
   patch 750's `psm_event_set(0x10)` call out of gtc_us_handle. Do NOT invent a
   context pointer here to "match" the oracle: there is only one context to
   point at, and a second name for it is #124's mistake.
*/
STATIC INLINE int fsm_o5_sleep_allow_handle(struct ploam_context *ploam_ctx,
					    union ploam_dn_msg *msg)
{
	const char *state_str;
	uint32_t event;

	(void)ploam_ctx;

	/*@ oracle @0x69688-0x696a0 picks $LC42 "ON" / $LC43 "OFF" from msg[2] */
	state_str = msg->message.content[0] ? "ON" : "OFF";

	ONU_DEBUG_MSG("FSM O5 received Sleep Allow (%s) message", state_str);

	event = msg->message.content[0] ? PSM_EVENT_SLEEP_ALLOW_ON
				       : PSM_EVENT_SLEEP_ALLOW_OFF;

	if (psm_event_set(event) != ONU_STATUS_OK) {
		/*@ oracle @0x696ac, level 2 (= ERR), $LC45 */
		ONU_DEBUG_ERR("PLOAM failed to set PSM SA%s event", state_str);
	}

	/* oracle returns 0 on BOTH paths */
	return 0;
}

/*@*
   O5 Ranging_Adjustment handler — index 0x17.

   ✅ PORTED (patch 999m, #153). ORACLE @0x69500, 276 B — a name-stripped static, so
   ko_audit cannot see it and this comment is the only record of the mapping (#156
   territory). It replaces a placeholder that had logged "NOT IMPLEMENTED" since patch
   992; the blocker was never a decision, it was the tod_reload_update dependency chain
   (onu_i64div + gtc_pma_dsdly_get + gtc_onu_resp_time_ds_bit_get + tod_reload_update),
   all four of which land in this same series. The placeholder's own note that the chain
   "also needs a mod_optic export we do not have" turned out to be WRONG on inspection:
   optic_ll_tx_laserdelay_get is GLOBAL and __ksymtab-exported in our mod_optic already.

   ALWAYS RETURNS LITERAL 0, single exit @0x69608 (`move $2,$zero`). No error path exists
   in the oracle; do not add one.

   ⚠⚠ AN ORACLE QUIRK TO REPRODUCE, NOT A BUG TO NORMALISE. The three
   gtc_ranged_delay_set() calls DO honour the direction flag:
       @0x69580  subu $4,$19,$18   (subtract)   @0x69590  move $4,$zero   (clamp to 0)
       @0x695A0  addu $4,$19,$18   (add)        — each in a branch delay slot
   but the shadow update and gtc_delay_adjust()'s argument are `old + adj`
   UNCONDITIONALLY (`addu $5,$18,$5` @0x695B0, `addu $18,$18,$2` @0x695C4). So after a
   SUBTRACT the register and the software shadow deliberately disagree. That asymmetry is
   stock's; matching it is the whole point of a faithful port, and "fixing" it would make
   us diverge from the OLT's own view of our delay.

   ⚠ THE SHADOW IS COMMITTED IN A DELAY SLOT. `sw $18,0x34($17)` @0x695D0 is the delay
   slot of `jal tod_reload_update` @0x695CC, so ploam_ctx->ranged_delay is updated BEFORE
   the call on every path — which is why the assignment below precedes it in source order.

   ⬜ RECORDED, NOT RESOLVED: gtc_ranged_delay_enable(1) is ABSENT here, while both
   sibling paths call it (@0x688C4 Ranging_Time, @0x6A95C O4→O5). The absence is provable
   — there is no such relocation anywhere in 0x69500-0x69610 — but the INTENT is not.
   Reproduced as-is because the oracle is truth; flagged because a reader will wonder.
*/
STATIC INLINE int fsm_o5_rng_adj(struct ploam_context *ploam_ctx,
				 union ploam_dn_msg *msg)
{
	uint32_t adj, cur;

	/*@ ORACLE @0x69518-@0x6952C: the ONLY O5 handler that gates its ACK on the
	   broadcast ONU-ID. `beq $3,$2,0x69534` skips ploam_ack_send when msg[0] == 0xFF. */
	if (msg->ranging_adj.onu_id != 0xFF)
		ploam_ack_send(ploam_ctx, msg);

	/*@ #FAITHFUL-FIX(rng_adj repeat guard) — DEVIATIONS §C (W403 LL-04, TASKS #421 D9,
	   W423). The oracle's handler (0x69500-0x69614) never loads ctx+0x6bc, the repeat count
	   ploam_fsm publishes (its 8 readers all lie outside the span), so every copy of a
	   Ranging_Adjustment the OLT repeats adds the RELATIVE delta to the EqD again — the burst
	   drifts by (copies - 1) x adj. Ranging_Time is absolute (a repeat rewrites the same
	   value); this message is not. A repeat is now acknowledged exactly as before (above) and
	   then ignored, the same shape as the eight oracle-guarded handlers (999zzzzx2), so the
	   adjustment is applied once per OLT-issued message. */
	if (ploam_ctx->ds_msg_repeat)
		return 0;

	/*@ ORACLE @0x69534-@0x6955C: big-endian magnitude out of bytes 3..6 */
	adj = (uint32_t)msg->ranging_adj.delay[0] << 24 |
	      (uint32_t)msg->ranging_adj.delay[1] << 16 |
	      (uint32_t)msg->ranging_adj.delay[2] << 8 |
	      (uint32_t)msg->ranging_adj.delay[3];

	cur = gtc_ranged_delay_get();			/*@ ORACLE @0x69558 -> $19 */

	/*@ ORACLE @0x69564-@0x695A4. Bit 1 of byte 2 selects SUBTRACT; the underflow clamp
	   is `sltu $2,$19,$18` @0x69570 -> gtc_ranged_delay_set(0) @0x6958C. */
	if (msg->ranging_adj.direction & 0x2)
		gtc_ranged_delay_set(cur < adj ? 0 : cur - adj);
	else
		gtc_ranged_delay_set(cur + adj);

	/*@ ORACLE @0x695A8-@0x695B4: `adj + shadow`, WITHOUT the direction flag — see the
	   quirk note above. offset_curr is ctx+0x6E6, the same field fsm_o5_rng_time_handle
	   feeds gtc_delay_adjust. */
	gtc_delay_adjust(false, adj + ploam_ctx->ranged_delay,
			 (uint32_t)ploam_ctx->offset_curr << 3);

	/*@ ORACLE @0x695BC-@0x695D0: shadow recomputed from ctx+0x34 a SECOND time (the
	   oracle re-loads it rather than reusing the value it just passed), committed in
	   the jal's delay slot, then the ToD reload with a0 = NULL. */
	ploam_ctx->ranged_delay += adj;
	tod_reload_update(NULL, ploam_ctx->ranged_delay);

	/*@ ORACLE @0x695D4-@0x695EC: re-reads the register so the print shows what the
	   HARDWARE ended up with, which after a subtract is NOT ploam_ctx->ranged_delay. */
	ONU_DEBUG_MSG("FSM O5 Ranging Adjustment: old EqD 0x%x, new EqD 0x%x",
		      cur, gtc_ranged_delay_get());

	return 0;
}

/**
   PON-ID message received.

   \param ploam_ctx The ONU context pointer
   \param msg PLOAMd message pointer to handle

   \return -1 If message was not handled
   \return 0 If message was handled
*/
STATIC INLINE int fsm_pon_id_handle(struct ploam_context *ploam_ctx,
				    union ploam_dn_msg *msg)
{
	memcpy(&ploam_ctx->pon_id, &msg->pon_id, sizeof(struct ploam_dn_pon_id));
	return 0;
}

/**
   O5 state PLOAMd Handler definition
*/
typedef int (*ploam_handler_t) (struct ploam_context *ploam_ctx,
				union ploam_dn_msg *msg);

/**
   O5 state PLOAMd Handler array
*/
/*@ #FAITHFUL-PORT(W616 fsm texts) — 999zzzzzzzzz887: oracle `ploam_o5_handlers' is a LOCAL .rodata OBJECT. */
static const ploam_handler_t ploam_o5_handlers[0x18 + 1] = {
	/* 0x00 .. 0x03 not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	fsm_o5_incorrect_msg_handle,
	/* 0x04 */
	fsm_o5_rng_time_handle,
	/* 0x05 */
	fsm_o5_deact_onu_id_handle,
	/* 0x06 */
	fsm_o5_dis_ser_num_handle,
	/* 0x07 not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	/* 0x08 */
	fsm_o5_encr_port_id_handle,
	/* 0x09 */
	fsm_o5_req_pwd_handle,
	/* 0x0a */
	fsm_o5_assign_alloc_id_handle,
	/* 0x0b not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	/* 0x0c not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,
	/* 0x0d */
	fsm_o5_req_key_handle,
	/* 0x0e */
	fsm_o5_cfg_port_id_handle,
	/* 0x0f */
	fsm_o5_phy_eqpmnt_err_handle,
	/* 0x10 */
	fsm_o5_change_pwr_lvl_handle,
	/* 0x11 */
	onu_fsm_o5_psthandle,
	/* 0x12 */
	fsm_o5_ber_interval_handle,
	/* 0x13 */
	fsm_o5_key_switch_time_handle,
	/* 0x14 not allowed in the O5 state */
	fsm_o5_incorrect_msg_handle,

	/*@ ─────────────────────────────────────────────────────────────────────
	   #FAITHFUL-PORT (#118 / #152 S2, patch 992): 21 → 25 ENTRIES.

	   The oracle's `ploam_o5_handlers` is `3883: 0001e578 100 OBJECT LOCAL
	   .rodata` = 100 B / 4 = **25 entries**, confirmed three ways (symbol
	   size; exactly 25 `R_MIPS_32 .text` relocations spanning 0x1e578..
	   0x1e5d8 with nothing at 0x1e5dc; and the addends all landing in one
	   contiguous 0x68850-0x696cc block). Ours was 84 B = 21.

	   ⭐ Only TWO of the four missing rows are real code. The oracle aliases
	   **ten** indices to one shared 8-byte incorrect-message stub @0x696cc
	   (0x00-0x03, 0x07, 0x0B, 0x0C, 0x14, **0x15**, **0x16**); ours aliased
	   eight — the same set minus 0x15/0x16. So 0x15/0x16 are DELIBERATE
	   aliases in stock, not gaps.
	   ⚠ **0x15 is PON-ID and its stub entry is correct, not an omission:**
	   `ploam_fsm` special-cases msg 0x15 BEFORE the state dispatch (@0x69b64,
	   patch 991), so the table row is unreachable for it by construction. */

	/* 0x15 PON-ID — handled in ploam_fsm before dispatch (oracle aliases) */
	fsm_o5_incorrect_msg_handle,
	/* 0x16 not allowed in the O5 state (oracle aliases) */
	fsm_o5_incorrect_msg_handle,
	/*@ 0x17 Ranging_Adjustment — oracle @0x69500, 276 B; PORTED FAITHFULLY */
	fsm_o5_rng_adj,
	/*@ 0x18 Sleep_Allow — oracle @0x69614, 184 B; PORTED FAITHFULLY */
	fsm_o5_sleep_allow_handle
};

STATIC int fsm_o0(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o1(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o2(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o3(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o4(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o5(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o6(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);
STATIC int fsm_o7(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg);

/**
   The Finite State Machine Handler definition.
*/
typedef int (*onu_fsm_handler_t) (struct ploam_context *ploam_ctx,
				  union ploam_dn_msg *msg);

/**
   Finite State Machine Handler array.
*/
STATIC onu_fsm_handler_t ploam_fsm_handler[8] = {
	fsm_o0, fsm_o1, fsm_o2, fsm_o3, fsm_o4, fsm_o5, fsm_o6, fsm_o7
};

/**
   ONU Power Up Handler.
   In case that last operational state (before powerdown) was equal O7
   then goto state O7 else to state O1.
   \see 10.2.4 ONU Functional Transitions
*/
/*@ ─────────────────────────────────────────────────────────────────────────────
   #FAITHFUL-PORT (#152 S3, patch 993): THE PLOAM ALARM LATCH LAYER.

   Patch 991 built the alarm word (`ploam_ctx->alarm`), its `gtc_alarm_get`
   reader and the five CLI fields; the only producer it landed was MEM (the
   msg_id range check in ploam_fsm). These are the remaining latches, so
   `ploam_dact` / `ploam_dis` / `ploam_suf` stop reporting a constant 0.

   ⭐ THE COMPLETE ORACLE INVENTORY, enumerated from the binary rather than
   trusted: 21 stores to ploam_ctx+0x734 — 16 `ori` set-latches and 5 `and`
   mask-clears (the 13 + 8 split first written here was wrong; see the census at
   the O5-teardown SUF store, patch 999e). ⚠ A first pass with a 2-instruction lookback found only 13 of the 21
   because several `ori`s sit 3-4 instructions from their store; "N found" is
   not "N exist" (the ctx_access lesson, in a plain grep this time).

   ⚠⚠ AND THE RULE IS CLEANER THAN THE DECODE SPEC RECORDED — VERIFIED 3-OF-3
   BOTH WAYS, WHICH IS WHY IT WAS WORTH RE-CHECKING BY HAND:
     · every DIS latch (0x200) is GUARDED by `msg[2] == 0xFF`
           fsm_o4 @0x6aa40  fsm_o5 @0x689fc  fsm_o6 @0x6a478   (all `bne $3,$2`)
       so a DISABLE_ALL (0xF0) moves to O7 WITHOUT raising ploam_dis. An
       unguarded `alarm |= DIS` would be MORE AGGRESSIVE THAN STOCK.
     · every DACT latch (0x100) is UNGUARDED
           fsm_o4 @0x6a9ec  fsm_o5 @0x68988  fsm_o6 @0x6a2a4
   The spec flagged the guard for fsm_o4 only, called fsm_o6's merely
   "conditional" without naming the condition, and did not mention fsm_o5's at
   all. Three of the six ploam decode agents ran without the safety classifier;
   this is what re-deriving from the .ko bought.
   ───────────────────────────────────────────────────────────────────────────── */
STATIC int fsm_o0(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3): oracle @0x6b2e8-0x6b2fc raises the START-UP
	   FAILURE alarm here. ⚠⚠ ITS STORE IS IN THE `beqz` DELAY SLOT
	   (`sw $3,0x734($4)` @0x6b2fc is the delay slot of `beqz $2,0x6b334`
	   @0x6b2f8), so it executes on BOTH arms. Reading it as part of the
	   else-branch — the natural reading, since the ori precedes the test —
	   would mean SUF never latches on the O7 path. Same delay-slot trap as
	   patch 970's aging-time store and 991's ring consume.

	   ⭐⭐ THE WHOLE POLICY, measured (patch 994 completes it). SUF is not
	   an event latch at all — it MIRRORS THE STATE, and every one of the
	   oracle's eight state handlers agrees:

	     fsm_o0 0x6b2dc  SET   `ori 0x40` @0x6b2fc   (this function)
	     fsm_o1 0x6b240  SET   `ori 0x40` @0x6b260
	     fsm_o2 0x6ae7c  SET   `ori 0x40` @0x6aea4
	     fsm_o3 0x6aab0  SET   `ori 0x40` @0x6aad8
	     fsm_o4 0x6a6a0  SET   `ori 0x40` @0x6a6c8
	     fsm_o5 0x6a510  CLEAR `and ~0x40` @0x6a53c
	     fsm_o6 0x6a1b4  CLEAR `and ~0x40` @0x6a1e4
	     fsm_o7 0x6a0ac  — does not touch the SUF BIT (⚠ it DOES write the alarm
	     word, at 0x6a16c: the DIS clear. See the correction note.)

	   = "Start-Up Failure is asserted in every pre-operational state and
	   retired on reaching O5/O6", which is exactly G.984.3's SUF. O7
	   (Emergency Stop) deliberately preserves whatever SUF was, because an
	   emergency stop is not a statement about start-up.

	   ⚠ ALL SEVEN STORES ARE IN BRANCH DELAY SLOTS. Not one of them belongs
	   to the branch it appears to follow. Transcribing any of them into the
	   guarded arm gives an alarm that is right most of the time, which is
	   the worst kind of wrong here.
	   ⚠ The identification of the neighbouring `andi $2,$2,0x60` on
	   ctx+0x10 is independently confirmed: PLOAM_LOS is 0x0020 and
	   PLOAM_LOF is 0x0040, so `event & 0x60` IS the LOS/LOF test that
	   opens each of these handlers in our tree already.

	   INVENTORY, so nobody has to re-derive it: there are exactly 21 stores
	   to ploam_ctx+0x734 in the whole module — 16 `ori` sets and 5 `and`
	   mask-clears. Enumerate them with `./ctx_access.py 0x734`. */
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	if (ploam_ctx->emergency_stop_state) {
		/*@ #FAITHFUL-999zzzzw0 (W382 O0): ORACLE O0 0x6b2dc, the ctx+0x714 != 0 arm, in order:
		   gtc_delay_adjust(1, 0, 0) @0x6b308 (a2 `move $6,$zero' @0x6b300, a0 `addiu $4,$zero,1' @0x6b304,
		   a1 `move $5,$zero' in the jal delay slot @0x6b30c), THEN the print with a0 = `addiu $4,$zero,0x1'
		   in ITS delay slot @0x6b31c, i.e. LEVEL 1 (WRN), THEN state_set(ctx, 7) @0x6b324. Ours had no
		   gtc_delay_adjust on this arm (callee set: 2 prints + 2 state_sets) and printed at level 0. The
		   same (1,0,0) reset is what fsm_o1 already does on every O1 pass (oracle @0x6b274). */
		gtc_delay_adjust(true, 0, 0);
		ONU_DEBUG_WRN("FSM O0->O7 prev state was O7");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O7);
	} else {
		ONU_DEBUG_MSG("FSM O0->O1 prev state was not O7");
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 998): the timer arming that
		   used to be HERE has moved into ploam_fsm_state_set's O1 ENTRY
		   ACTION, where the oracle keeps it. Measured: the oracle's fsm_o0
		   @0x6b2dc has NO timer callee at all — its complete R_MIPS_26 set
		   is gtc_delay_adjust x1, onu_debug_print x2, ploam_fsm_state_set
		   x2 and one local static. Doing it here armed timer 0 on the
		   O0->O1 route ONLY; see the entry action for why that mattered. */
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
	}

	return 0;
}

/**
   Initial State Handler.
   ONU is switched on and is waiting for downstream frames.
*/
STATIC int fsm_o1(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3, patch 994): the SUF (Start-Up Failure)
	   alarm is a STATE-ENTRY POLICY, not an event latch. Every oracle
	   state handler O0..O4 opens by SETTING it and O5/O6 by CLEARING it;
	   fsm_o7 leaves the SUF BIT alone. See the block comment above fsm_o0.
	   ORACLE fsm_o1 @0x6b240: `lw $2,0x734($4)` @0x6b24c / `ori $2,$2,0x40`
	   @0x6b258 / `sw $2,0x734($16)` @0x6b260 — and that store sits in the
	   DELAY SLOT of `jal onu_timer_stop` @0x6b25c, so it is unconditional
	   and lands BEFORE the timer calls. */
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	/* kill the timer for safety reason */
	onu_timer_stop(ONU_TIMER_TO1);
	onu_timer_stop(ONU_TIMER_TO2);

	/*@ ORACLE @0x6B274 / 0x6B308: the reset calls pass (1, 0, 0). */
	gtc_delay_adjust(true, 0, 0);

	/* ONU achieves PSync synchronization */
	if (ploam_ctx->event & PLOAM_GTC_FRAME_SYNC) {
		/*@ #FAITHFUL-999zzzzw0 (W382 O1): ORACLE O1 0x6b240. The clear comes FIRST: `addiu $3,$zero,-0x62' (= ~0x61, i.e.
		   FRAME_SYNC|LOS|LOF) @0x6b288, `and' @0x6b28c, and the store `sw $2,0x10($16)' @0x6b2a0 sits in the
		   DELAY SLOT of the print's jal @0x6b29c -- so it executes before the print and before
		   ploam_fsm_state_set(ctx, 2) @0x6b2a8. Ours cleared after the transition (equivalent single-
		   threaded: our state_set's only event RMW is a commutative `&= ~BER_EXPIRED'; not equivalent
		   against a concurrent setter).
		   ⛔ AND THERE IS NO LEFTOVER-BIT PRINT HERE, deliberately. The handler never reads the event word
		   again. This arm changes the state, so ploam_fsm's own state-changed valve prints
		   "ploam_fsm: event not handled - %x in state %d" at level 2 and zeroes the word (@0x69c74-0x69cd4).
		   Ours used to print an ours-only ERR "FSM O1 state handle failed %x" as well -- a SECOND line,
		   and one whose text is identical to what stock prints for a DIFFERENT condition: ploam_fsm's
		   "FSM O%d state handle failed %x" ($LC53 @0x69c40) fires only when a handler RETURNS NON-ZERO
		   with the event word non-zero, which for O1 is the no-sync arm below. `strings -a' over the
		   oracle finds exactly TWO such literals, "FSM O%d ..." and "FSM O7 ..." (the O7 handler's own
		   tail @0x6a194); O1..O6 end without one, and so do ours now. */
		ploam_ctx->event &=
		    ~(PLOAM_GTC_FRAME_SYNC | PLOAM_LOS | PLOAM_LOF);
		ONU_DEBUG_MSG("FSM O1->O2 achieved PSync");

		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
		return 0;
	}

	ONU_DEBUG_MSG("FSM O1 - no sync yet");

	return -1;
}

STATIC void fsm_los_lof_print(struct ploam_context *ploam_ctx)
{
	if (ploam_ctx->event & PLOAM_LOS)
		ONU_DEBUG_WRN("FSM detected LOS");
	if (ploam_ctx->event & PLOAM_LOF)
		ONU_DEBUG_WRN("FSM detected LOF");
}

/**
   Standby State Handler.
   ONU waits for network parameters.
*/
STATIC int fsm_o2(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3, patch 994): the SUF (Start-Up Failure)
	   alarm is a STATE-ENTRY POLICY, not an event latch. Every oracle
	   state handler O0..O4 opens by SETTING it and O5/O6 by CLEARING it;
	   fsm_o7 leaves the SUF BIT alone. See the block comment above fsm_o0.
	   ORACLE fsm_o2 @0x6ae7c: `lw $3,0x734($4)` @0x6ae8c / `ori $3,$3,0x40`
	   @0x6ae98 / `sw $3,0x734($4)` @0x6aea4 in the DELAY SLOT of
	   `beqz $2,0x6aed4` @0x6aea0 ⇒ unconditional, i.e. it is NOT part of
	   the LOS/LOF branch that immediately follows. */
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	if (msg != NULL) {
		switch (msg->message.msg_id) {

		case PLOAM_DN_UPSTREAM_OVERHEAD:
			return fsm_o2_us_oh_handle(ploam_ctx,
						   (union ploam_dn_msg *)
							msg);

		case PLOAM_DN_DISABLE_SERIAL_NUM:
			return fsm_o2_dis_ser_num_handle(ploam_ctx,
							 (union ploam_dn_msg *)
							    msg);
			return 0;

		case PLOAM_DN_NO_MESSAGE:
			ONU_DEBUG_MSG("FSM O3 PLOAM_DN_NO_MESSAGE ignored");
			return 0;

		case PLOAM_DN_DEACTIVE_ONU_ID:
			ONU_DEBUG_MSG
			    ("FSM O2 PLOAM_DN_DEACTIVE_ONU_ID ignored");
			return 0;

		default:
			/*@ #FAITHFUL-PORT (#152 A2, patch 995): LEVEL 0, not 2.
			   ORACLE @0x6b218 `move $4,$zero` (a0 = level) then
			   @0x6b21c `jal onu_debug_print` with $LC104. An
			   unrecognised message id in O2 is informational in
			   stock; we were escalating it to ERR. */
			ONU_DEBUG_MSG("FSM O2: message id %x not handled",
				      msg->message.msg_id);
		}
	}

	/*@ #FAITHFUL-PORT (#152 A2, patch 995): RETURN 0, not -1. ⚠ BEHAVIOURAL.
	   The oracle's fsm_o2 has ONE exit (`jr $ra` @0x6b238, value `$17`) and the
	   only path that sets $17 non-zero is a failed gtc_upstream_header_create
	   (@0x6b0f8 `addiu $17,$zero,-0x1`). Every other path — msg == NULL
	   (@0x6aed4 `beqz $5,0x6b224`), msg 5, msg 11, and every unrecognised id —
	   reaches `move $17,$zero` @0x6b224 and returns 0.
	   ⚠ Ours returned -1 for BOTH the NULL-message case and the default case
	   (measured in the r92 build at 0x59ce4 and 0x59d20), and `ploam_fsm`
	   @0x69c24 turns any non-zero handler result into PLOAM_FSM_ERROR. So every
	   O2 entry without a message — which fiber-less is ALL of them — aborted the
	   FSM pass.
	   #FAITHFUL-999zzzzw0 (W382 O2): and NO leftover-event print. The "FSM O2 state handle
	   failed %x" line this comment used to defend is OURS-ONLY: the "2 occurrences"
	   it counted are the two DIFFERENT literals "FSM O%d state handle failed %x"
	   (ploam_fsm @0x69c40, fires only on a non-zero return) and "FSM O7 state handle
	   failed %x" (the O7 handler @0x6a194) -- `strings -a' finds no O2 variant, and
	   the O2 handler reads the event word only in its LOS/LOF arm. The lesson that
	   made the check worth doing stands: identify the owner of a print before
	   removing it. Here the owner is ploam_fsm, via the -1 above. */
	return 0;
}

/**
   Serial Number State Handler.
   ONU waits for Serial Number Request.
*/
STATIC int fsm_o3(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3, patch 994): the SUF (Start-Up Failure)
	   alarm is a STATE-ENTRY POLICY, not an event latch. Every oracle
	   state handler O0..O4 opens by SETTING it and O5/O6 by CLEARING it;
	   fsm_o7 leaves the SUF BIT alone. See the block comment above fsm_o0.
	   ORACLE fsm_o3 @0x6aab0: `lw $3,0x734($4)` @0x6aac0 / `ori $3,$3,0x40`
	   @0x6aacc / `sw $3,0x734($16)` @0x6aad8 in the DELAY SLOT of
	   `beqz $4,0x6ab0c` @0x6aad4 ⇒ unconditional. */
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	/* ONU detects LOS or LOF */
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		onu_timer_stop(ONU_TIMER_TO1);
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	/* Timer TO1 expires */
	if (ploam_ctx->event & PLOAM_TO1_EXPIRED) {
		ONU_DEBUG_MSG("FSM O3->O2 TO1 expired");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
		ploam_ctx->event &= ~PLOAM_TO1_EXPIRED;
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
	}

	if (msg != NULL) {

		if (msg->message.msg_id == PLOAM_DN_EXTENDED_BURST_LEN)
			fsm_o3_ext_burst_len_handle(ploam_ctx,
						    (union ploam_dn_msg*)
							msg);
		else if (msg->message.msg_id == PLOAM_DN_ASSIGN_ONU_ID)
			fsm_o3_assign_onu_id_handle(ploam_ctx,
						    (union ploam_dn_msg *)
							msg);
		else if (msg->message.msg_id ==
			   PLOAM_DN_DISABLE_SERIAL_NUM)
			fsm_o3_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
		else if (msg->message.msg_id ==
			   PLOAM_DN_UPSTREAM_OVERHEAD) {
			ONU_DEBUG_MSG
			    ("FSM O3 PLOAM_DN_UPSTREAM_OVERHEAD ignored");
		} else if (msg->message.msg_id == PLOAM_DN_NO_MESSAGE)
			ONU_DEBUG_MSG("FSM O3 PLOAM_DN_NO_MESSAGE ignored");
	}

	/*@ #FAITHFUL-999zzzzw0 (W382 O3): NO leftover-event print. The oracle's O3 handler 0x6aab0 (single exit `move $2,$zero' @0x6ae70) has no read of
	   the event word after its last arm and no 'state handle failed' literal of its own (see fsm_o1).
	   A residual bit is ploam_fsm's to report, and on the state-unchanged path stock reports nothing. */
	return 0;
}

/**
   Ranging State Handler.
   ONU waits for Ranging Request.
*/
STATIC int fsm_o4(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3, patch 994): the SUF (Start-Up Failure)
	   alarm is a STATE-ENTRY POLICY, not an event latch. Every oracle
	   state handler O0..O4 opens by SETTING it and O5/O6 by CLEARING it;
	   fsm_o7 leaves the SUF BIT alone. See the block comment above fsm_o0.
	   ORACLE fsm_o4 @0x6a6a0: `lw $3,0x734($4)` @0x6a6b0 / `ori $3,$3,0x40`
	   @0x6a6bc / `sw $3,0x734($16)` @0x6a6c8 in the DELAY SLOT of
	   `beqz $4,0x6a6fc` @0x6a6c4 ⇒ unconditional. */
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;

	/* ONU detects LOS or LOF */
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		onu_timer_stop(ONU_TIMER_TO1);
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	/* Timer TO1 expires */
	if (ploam_ctx->event & PLOAM_TO1_EXPIRED) {
		ONU_DEBUG_MSG("FSM O4->O2 TO1 expired");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O2);
		ploam_ctx->event &= ~PLOAM_TO1_EXPIRED;
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		/*@ #FAITHFUL-999zzzzw0 (W382 O4): NO UPSTREAM REI IN O4. ORACLE O4 0x6a6a0, BER arm @0x6a738-0x6a760, complete:
		   `&= ~0x400' (store @0x6a758 in the print's delay slot), print(0, "FSM O4 REI") @0x6a754,
		   gtc_refresh_rdi() @0x6a75c -- and the next instruction is the msg NULL test @0x6a764. The
		   handler's whole callee closure has no ploam_msg_send and no gtc_bip_value_get; only O5 builds
		   and sends REI (0x6a5d0-0x6a634, behind its 0x6d1 one-shot). Ours sent one (inlined
		   onu_rei_send: a BIP read, rei_seq_num++, a PLOAMu) on every BER-interval expiry while
		   RANGING -- upstream traffic stock never emits. Filed 2026-08-05 (PLOAM_FSM_ORACLE_CITATIONS,
		   item (1)); the O6 twin was removed by patch 999 and this one was left behind. */
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O4 REI");
		gtc_refresh_rdi();
	}

	/* PLOAMd message received */
	if (msg != NULL) {

		switch (msg->message.msg_id) {
			/* The ONU receives a Change_Power_Level message */
		case PLOAM_DN_CHANGE_POWER_LEVEL:
			fsm_o4_change_pwr_lvl_handle(ploam_ctx,
						    (union ploam_dn_msg *)
							msg);
			break;

		/* The ONU receives its Equalization Delay
		   (PLOAMd = Ranging_Time) */
		case PLOAM_DN_RANGING_TIME:
			ploam_ctx->sn_mode = false;
			gtc_ploam_flush();
			fsm_o4_rng_time_handle(ploam_ctx,
					       (union ploam_dn_msg *)
							msg);
			break;

		/* The ONU receives Deactivation message
		   (PLOAMd = Deactivate_ONUID) */
		case PLOAM_DN_DEACTIVE_ONU_ID:
			fsm_o4_deact_onu_id_handle(ploam_ctx,
						   (union ploam_dn_msg *)
							msg);
			break;

		/* The ONU receives Disable message
		   (PLOAMd = Disable_Serial_Number) with Disable */
		case PLOAM_DN_DISABLE_SERIAL_NUM:
			fsm_o4_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
			break;

		case PLOAM_DN_ASSIGN_ONU_ID:
			ONU_DEBUG_MSG("FSM O4 PLOAM_DN_ASSIGN_ONU_ID ignored");
			break;

		/*@ #FAITHFUL-999zzzzw0 (W382 O4): Ranging_Adjustment (0x17) has its OWN arm in the oracle. The O4 switch is
		   `(msg_id - 3) & 0xff' bounded by `sltiu $3,$2,0x15' @0x6a778 over the table .rodata+0x1e3d0;
		   entry 20 (= 0x17) -> 0x6aa70: print(a0 `move $4,$zero' @0x6aa74 = LEVEL 0, $LC85) and out.
		   The shared default @0x6aa88 prints at level 1 (`addiu $4,$zero,1' @0x6aa8c). Same outcome
		   (ignored); the line and its level now match. No PLOAM_DN_ constant exists for 0x17 in
		   drv_onu_ploam_interface.h, hence the literal. */
		case 0x17:
			ONU_DEBUG_MSG("FSM O4 PLOAM_DN_RANGING_ADJUSTMENT ignored");
			break;

		default:
			ONU_DEBUG_WRN("FSM O4 PLOAM msg %x ignored",
				      msg->message.msg_id);
			break;
		}
	}

	/*@ #FAITHFUL-999zzzzw0 (W382 O4): NO leftover-event print. The oracle's O4 handler 0x6a6a0 (single exit `move $2,$zero' @0x6aaa4) has no read of
	   the event word after its last arm and no 'state handle failed' literal of its own (see fsm_o1).
	   A residual bit is ploam_fsm's to report, and on the state-unchanged path stock reports nothing. */
	return 0;
}

/**
   Operation State Handler.
   ONU receives and transmits data.
*/
STATIC int fsm_o5(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3, patch 994): the SUF (Start-Up Failure)
	   alarm is a STATE-ENTRY POLICY, not an event latch. Every oracle
	   state handler O0..O4 opens by SETTING it and O5/O6 by CLEARING it;
	   fsm_o7 leaves the SUF BIT alone. See the block comment above fsm_o0.
	   ORACLE fsm_o5 @0x6a510 CLEARS it: `lw $4,0x734($4)` @0x6a528 /
	   `addiu $3,$zero,-0x41` @0x6a52c (= ~0x40) / `and $4,$4,$3` @0x6a530 /
	   `sw $4,0x734($16)` @0x6a53c in the DELAY SLOT of `beqz $3,0x6a5a0`
	   @0x6a538 ⇒ unconditional. Reaching O5 is what retires a start-up
	   failure, so this is the only path that can ever clear SUF. */
	ploam_ctx->alarm &= ~PLOAM_ALARM_SUF;

	/* ONU detects LOS or LOF */
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		gtc_tx_control(false, 1);
		onu_timer_start(ONU_TIMER_TO2, ploam_ctx->ploam_timeout_2);
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999b): the SECOND timer.
		   ORACLE @0x6a55c `jal onu_timer_start`, a0 = `move $4,$zero` @0x6a558,
		   a1 = `addiu $5,$zero,0xa` @0x6a560 (delay slot) => onu_timer_start(0, 10).
		   It arms timer 0 at 10 ms IN ADDITION to timer 2 above, on the O5 -> O6
		   loss path. We armed only TO2, so the fast 10 ms re-check that drives
		   recovery out of intermittent LOS never ran and O6 would sit until the
		   far longer TO2 expiry. */
		onu_timer_start(ONU_TIMER_TO0, 10);
		ONU_DEBUG_MSG("FSM O5 disable upstream transmission");
		/*@ #FAITHFUL-999zzzzu8 (W356 §1 F3): the frame-sync latch is cleared here, `sb $zero,0x738(...)` @0x6a574 in
		   the delay slot of the print above, before the LOS/LOF print helper and state_set(O6). */
		ploam_ctx->sync_latch = 0;
		fsm_los_lof_print(ploam_ctx);
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O6);
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O5 REI");
		gtc_refresh_rdi();
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999b): CONSUME THE ONE-SHOT.
		   ORACLE @0x6a5d8 `lbu $3,0x6d1($16)` / @0x6a5dc `beqz $3,0x6a5ec` — if
		   ZERO fall through and send; if NON-ZERO `j 0x6a63c` skips the whole
		   message build.
		   ⚠⚠ THE CLEAR SITS IN THE DELAY SLOT OF THE SKIP BRANCH (@0x6a5e8
		   `sb $zero,0x6d1($16)`), so it fires ONLY on the suppressed pass — that
		   is exactly what makes it a one-shot rather than a mode. Clearing it
		   before the test suppresses nothing; clearing it after the send
		   suppresses forever.
		   #FAITHFUL-PORT(473 rei bip read) — 999zzzzzzzzz4, W545 F3: the oracle calls
		   gtc_bip_value_get() @0x6a5d0 BEFORE the test, so the BIP counter is read on
		   every pass, suppressed or not; ours used to read it inside onu_rei_send, i.e.
		   only when sending (a divergence recorded as benign — GTC_BERRCNT is not reset
		   by reading — but never sanctioned). Now read here and passed in. */
		{
			const uint32_t bip = gtc_bip_value_get();

			if (ploam_ctx->rei_suppress_once) {
				ploam_ctx->rei_suppress_once = 0;
			} else {
				onu_rei_send(ploam_ctx, bip);
			}
		}
	}

	/* PLOAMd message received */
	if (msg != NULL) {

      /** The ONU received:
         - Change_Power_Level message
         - its Equalization Delay (PLOAMd = Ranging_Time)
         - Deactivation message (PLOAMd = Deactivate_ONUID)
         - Encrypted_Port-ID message
         - Request_password message
         - Assign_Alloc-ID message
         - Request_Key message
         - Configure Port-ID message
         - PEE message
         - PST message
         - BER interval message
         - Key switching Time message
         - Disable message (PLOAMd = Disable_Serial_Number) with Disable */

		/*@ #FAITHFUL-PORT (#118 / #152 S2, patch 992): THE DISPATCH BOUND.

		   Oracle `fsm_o5` @0x6a654-0x6a660:
		       lbu   $2, 0x1($17)        ; msg_id
		       addiu $3, $2, -0x1
		       sltiu $3, $3, 0x18        ; <-- 0x18, not 0x15
		       beqz  $3, <skip>
		   ⇒ it dispatches iff **1 <= msg_id <= 0x18**. Ours tested
		   `< 21` (= 0x15), so messages **0x17 Ranging_Adjustment and
		   0x18 Sleep_Allow were silently dropped** — logged by the line
		   below and then discarded. Entry [0] is dead on both sides.

		   ⚠ THE COMMENT THAT USED TO BE HERE WAS WRONG AND IS DELETED.
		   It claimed "the bounds are checked in the gtc_ploam_rd", which
		   would have made this test cosmetic. Measured: the oracle's
		   gtc_ploam_rd (0x54f88, 516 B) contains ONU-ID checks and a
		   consecutive-message de-dup but **no msg_id range test at all**.
		   This bound is the only one there is — which is precisely why
		   getting it wrong lost two messages rather than merely tripping
		   a static analyser. */
		ONU_DEBUG_MSG("FSM O5 received message %d",
			      msg->message.msg_id);
		if (msg->message.msg_id >= 1
		    && msg->message.msg_id <= 0x18) {
			ploam_o5_handlers[msg->message.msg_id](ploam_ctx,
				msg);
		}
	}

	/*@ #FAITHFUL-999zzzzw0 (W382 O5): NO leftover-event print. The oracle's O5 handler 0x6a510 (single exit @0x6a694) has no read of
	   the event word after its last arm and no 'state handle failed' literal of its own (see fsm_o1).
	   A residual bit is ploam_fsm's to report, and on the state-unchanged path stock reports nothing. */
	return 0;
}

/**
   POPUP State Handler.
   ONU asserts LOS/LOF.
*/
STATIC int fsm_o6(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	/*@ #FAITHFUL-PORT (#152 S3, patch 994): the SUF (Start-Up Failure)
	   alarm is a STATE-ENTRY POLICY, not an event latch. Every oracle
	   state handler O0..O4 opens by SETTING it and O5/O6 by CLEARING it;
	   fsm_o7 leaves the SUF BIT alone. See the block comment above fsm_o0.
	   ORACLE fsm_o6 @0x6a1b4 CLEARS it: `lw $4,0x734($4)` @0x6a1cc /
	   `addiu $3,$zero,-0x41` @0x6a1d0 / `and $4,$4,$3` @0x6a1d8 /
	   `sw $4,0x734($16)` @0x6a1e4 in the DELAY SLOT of `beqz $3,0x6a1f4`
	   @0x6a1e0 ⇒ unconditional. O6 is Intermittent-LOS, i.e. still
	   ACTIVATED, so start-up has not failed. */
	ploam_ctx->alarm &= ~PLOAM_ALARM_SUF;

	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF)
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
		/* nothing to do - we are already in state 6 */

	/* Timer TO2 expires */
	if (ploam_ctx->event & PLOAM_TO2_EXPIRED) {
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999): FLUSH THE DS PLOAM RING.
		   ORACLE @0x6a200 `lbu` producer / @0x6a218 `sb` consumer — it sets
		   cons := prod before leaving for O1, i.e. every message queued
		   during the intermittent-LOS episode is DISCARDED rather than
		   replayed into the fresh state. Same class as the no-op event-bit
		   clear patch 991 found in ploam_fsm_cleanup.
		   ⭐ Verified with `ctx_access.py 0x6bb` that ploam_fsm_state_set
		   does NOT do this either — the flush is state-specific, so it
		   genuinely had no equivalent anywhere in our tree. */
		/*@ #FAITHFUL-999zzzzw0 (W382 O6): the TO2 clear comes FIRST -- `addiu $4,$zero,-0x11' @0x6a204, `and' @0x6a208,
		   `sw $2,0x10($16)' @0x6a214, then the ring flush @0x6a218, the print @0x6a21c and
		   ploam_fsm_state_set(ctx, 1) @0x6a228. Ours cleared after the transition. */
		ploam_ctx->event &= ~PLOAM_TO2_EXPIRED;
		{	/*@ #FAITHFUL-FIX(ploam ring reset exclusion): see ploam_ds_ring_consume */
			unsigned long irqf;

			local_irq_save(irqf);
			ploam_ctx->ds_ring_cons = ploam_ctx->ds_ring_prod;
			local_irq_restore(irqf);
		}
		ONU_DEBUG_MSG("FSM O6->O1 TO2 expired");
		ploam_fsm_state_set(ploam_ctx, PLOAM_STATE_O1);
		return 0;
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 999): the upstream REI send
		   is OURS-EXTRA and is removed. The oracle's O6 REI arm does only
		   three things — clear the bit, print, and call gtc_refresh_rdi()
		   (@0x6a238-0x6a25c; its complete callee set between the REI print
		   and the msg-5 test is onu_debug_print + gtc_refresh_rdi, nothing
		   else). Only fsm_o5 builds and sends an upstream REI PLOAM, and
		   even there it is suppressed by a one-shot flag. We were emitting
		   an unsolicited upstream message from O6 that stock never sends. */
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O6 REI");
		gtc_refresh_rdi();
	}

	/* PLOAMd message received */
	if (msg != NULL) {
		/*@ #FAITHFUL-999zzzzu8 (W356 §1 F2): ANY PLOAM message received in O6 clears the frame-sync latch
		   (@0x6a268, before the message-id tests). */
		ploam_ctx->sync_latch = 0;

		/* The ONU receives Deactivation message
		   (PLOAMd = Deactivate_ONUID) */
		if (msg->message.msg_id == PLOAM_DN_DEACTIVE_ONU_ID) {
			fsm_o6_deact_onu_id_handle(ploam_ctx,
						   (union ploam_dn_msg *)
							msg);
		}

		/* POPUP message (PLOAMd = POPUP with ONU-ID = 0xFF)
		   is received */
		if (msg->message.msg_id == PLOAM_DN_POPUP) {
			fsm_o6_popup_handle(ploam_ctx,
					    (union ploam_dn_msg *)
							msg);
		}

		/* The ONU receives Disable message
		   (PLOAMd = Disable_Serial_Number) with Disable */
		if (msg->message.msg_id == PLOAM_DN_DISABLE_SERIAL_NUM) {
			fsm_o6_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
		}

		/*@ Swift_POPUP (PLOAMd = Swift_POPUP) is received — see patch 999 */
		if (msg->message.msg_id == PLOAM_DN_SWIFT_POPUP) {
			fsm_o6_swift_popup_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
		}
	}

	/*@ #FAITHFUL-999zzzzw0 (W382 O6): NO leftover-event print. The oracle's O6 handler 0x6a1b4 (single exit @0x6a504) has no read of
	   the event word after its last arm and no 'state handle failed' literal of its own (see fsm_o1).
	   A residual bit is ploam_fsm's to report, and on the state-unchanged path stock reports nothing. */
	return 0;
}

/**
   Emergency Stop State Handler.
   ONU stops transmitting data in U/S until enabled by OLT.
*/
STATIC int fsm_o7(struct ploam_context *ploam_ctx,
			 union ploam_dn_msg *msg)
{
	if (ploam_ctx->event & PLOAM_LOS || ploam_ctx->event & PLOAM_LOF) {
		/* nothing to do - we are already in state 7 */
		ploam_ctx->event &= ~(PLOAM_LOS | PLOAM_LOF);
	}

	/* BER expired */
	if (ploam_ctx->event & PLOAM_BER_EXPIRED) {
		ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
		ONU_DEBUG_MSG("FSM O7 REI");
	}

	/* PLOAMd message received */
	if (msg != NULL) {


		/* The ONU receives Disable message
		   (PLOAMd = Disable_Serial_Number) with Enable */
		if (msg->message.msg_id == PLOAM_DN_DISABLE_SERIAL_NUM)
			fsm_o7_dis_ser_num_handle(ploam_ctx,
						  (union ploam_dn_msg *)
							msg);
	}

	if (ploam_ctx->event)
		ONU_DEBUG_ERR("FSM O7 state handle failed %x",
			      ploam_ctx->event);

	return 0;
}

int ploam_context_init(void *onu_ctrl)
{
	struct onu_control *ctrl = (struct onu_control *)onu_ctrl;

	memset(&ctrl->ploam_ctx, 0x00, sizeof(struct ploam_context));
	ctrl->ploam_ctx.ctrl = ctrl;


	/*@ #FAITHFUL-PORT (patch 999d): 8192, and the name is "irq".
	   ORACLE @0x699A0-0x699B4: a0 = ploam_ctx_base + 0xF0DC, a1 = $LC49 = "irq" (resolved by
	   SYMBOL INDEX, not by name — $LC labels repeat once per translation unit), a2 =
	   `addiu $6,$zero,0x2000`. Ours passed the shared 4096 ONU_FIFO_SIZE and called it
	   "ploam"; the name reaches onu_spin_lock_init and every FIFO error message. */
	if (onu_fifo_init(&ctrl->nfc_fifo, "irq", ONU_FIFO_SIZE_IRQ) != 0)
		return -1;

	ctrl->nfc_fifo.mask = 0xFFFFFFFF;

	ctrl->ploam_ctx.onu_id = ONU_ID_VALUE_BROADCAST;
	ctrl->ploam_ctx.omci_port_id = ONU_ID_VALUE_BROADCAST;

	ctrl->ploam_ctx.rand_delay = onu_random_get(0, 0xF3);
	gtc_random_delay_set(ctrl->ploam_ctx.rand_delay);

	ctrl->ploam_ctx.ploam_timeout_1 = ONU_DEFAULT_TIMER_TO1_VALUE;
	ctrl->ploam_ctx.ploam_timeout_2 = ONU_DEFAULT_TIMER_TO2_VALUE;

	ctrl->ploam_ctx.previous_state = PLOAM_STATE_O0;
	ctrl->ploam_ctx.curr_state = PLOAM_STATE_O0;

	return 0;
}

/*
   see header
*/
int ploam_context_free(void *onu_ctrl)
{
	struct onu_control *ctrl = (struct onu_control *)onu_ctrl;

	onu_fifo_delete(&ctrl->nfc_fifo);
	return 0;
}

/*@*
   #FAITHFUL-PORT (#152, patch 991): advance the ring consumer by one slot.

   Oracle: this exact 6-instruction sequence appears TWICE — @0x69ba4-0x69bc0
   (the PON-ID path) and @0x69c0c-0x69c20 (the post-handler path).

   ⚠⚠ THE ORACLE'S STORE SITS IN A BRANCH DELAY SLOT. `sb $4,0x6bb($16)`
   @0x69bc0 is the delay slot of `beq $2,$4` @0x69bbc, so it executes whether
   or not that branch is taken. Reading it as GUARDED — the natural reading,
   since the branch tests "is the ring about to be empty" — would leave the
   LAST pending message permanently unconsumed: a one-message backlog that
   stalls the FSM forever and that no fiber-less boot could reveal. Same
   delay-slot trap as patch 970's unconditional aging-time store.
*/
STATIC INLINE void ploam_ds_ring_consume(struct ploam_context *ploam_ctx)
{
	unsigned long irqf;

	/*@ #FAITHFUL-FIX(ploam ring reset exclusion) — DEVIATIONS §C (W400 ONU-18, W419): the
	   gtc_ds HARD-IRQ primary zeroes cons/prod on a ring overflow (oracle @0x1fd80/@0x1fd84);
	   a reset between this check's loads and the store left cons = old+1, prod = 0 and
	   replayed 127-cons stale slots. Same check, same increment, IRQ-atomic. */
	local_irq_save(irqf);
	if (ploam_ctx->ds_ring_prod != ploam_ctx->ds_ring_cons)
		ploam_ctx->ds_ring_cons =
		    (uint8_t)((ploam_ctx->ds_ring_cons + 1) & PLOAM_DS_RING_MASK);
	local_irq_restore(irqf);
}

/*@
   #FAITHFUL-PORT (#152, patch 991): ploam_fsm rewritten onto the oracle's
   MESSAGE-RING model. Oracle @0x69ae8, 584 B. This replaces 4.5.0's
   single-slot + PLOAM_MSG_RECEIVED-event model wholesale.

   Five behavioural changes, each cited at the instruction that proves it:

   (1) MESSAGES COME FROM THE RING, NOT AN EVENT BIT. Presence is
       `prod != cons` (@0x69b04-0x69b0c). The oracle has no message-received
       event bit at all — `ploam_ds_insert` @0x21a14 only ORs bit 0
       (== our PLOAM_GTC_FRAME_SYNC) and only when state == 1.
   (2) HANDLERS TAKE THE MESSAGE AS A 2nd ARGUMENT (`move $5,$17` @0x69c00,
       and `move $5,$zero` @0x69cec for the no-message case) — so a handler
       can no longer confuse "a message arrived" with "the slot still holds
       the previous one".
   (3) THE SLOT IS CONSUMED **AFTER** THE HANDLER RETURNS (@0x69c0c), so a
       handler may legitimately re-read its own message while running.
   (4) AN OUT-OF-RANGE msg_id RAISES A REAL ALARM: `(msg_id-1) >= 23` sets
       ploam_ctx+0x734 bit 7 (@0x69bcc-0x69be0), which `gtc_alarm_get`
       @0x3df38 reports as `ploam_mem` — G.984.3's PLOAM Message Error.
       4.5.0 had no range check at all.
   (5) A PON-ID MESSAGE NEVER REACHES THE STATE HANDLER: the oracle captures
       12 bytes and jumps straight to the ring-advance tail (@0x69bc4 → the
       loop tail @0x69c94), whereas 4.5.0 handled it and then ALSO ran the
       state handler on the same message.

   ⚠ AND ONE CONTROL-FLOW DIFFERENCE THAT IS EASY TO MISS: the oracle loops
   only while the state is STABLE. A state change RETURNS immediately
   (@0x69c74-0x69c80), so at most one transition happens per call and the
   caller re-enters. 4.5.0 kept looping and merely OR-ed STATE_CHANGED in,
   which lets several transitions collapse into one notification — and its
   `cnt > 10` cap (ours-only; the oracle has no cap) could silently abandon
   a backlog mid-way. Both are gone.

   ⚠ The `ret != 0` leg looks different from the oracle and is equivalent:
   @0x69c30's `beqz $7` chooses only whether to PRINT, because its delay slot
   `addiu $16,$zero,-1` sets the return value on both paths. So the oracle
   always returns -1 there, exactly as we do.
*/
int ploam_fsm(struct ploam_context *ploam_ctx)
{
	int ret;
	enum ploam_state old_state;
	union ploam_dn_msg *msg;
	uint8_t slot = 0;

	for (;;) {
		/*@ peek the next slot WITHOUT consuming it (oracle
		   @0x69b04-0x69b34; `msg = NULL` when the ring is empty) */
		if (ploam_ctx->ds_ring_prod == ploam_ctx->ds_ring_cons) {
			msg = NULL;
		} else {
			slot = (uint8_t)((ploam_ctx->ds_ring_cons + 1)
					 & PLOAM_DS_RING_MASK);
			msg = (union ploam_dn_msg *)&ploam_ctx->ds_ring[slot];
		}

		/*@ oracle `lw $18,0x0($16)` @0x69b38 — sampled BEFORE the
		   handler runs, and re-compared after */
		old_state = ploam_ctx->curr_state;

		if (msg == NULL) {
			/*@ oracle @0x69ce0: handler(ctx, NULL). Nothing to
			   consume, so the consume step is skipped entirely. */
			ret = ploam_fsm_handler[ploam_ctx->curr_state]
							(ploam_ctx, NULL);
		} else {
			/*@ oracle @0x69b5c with $6 = 0xc — the whole 12-byte
			   message, logged before any interpretation */
			onu_ploam_log(ONU_EVENT_PLOAM_DS, msg,
				      sizeof(struct ploam_msg));

			if (msg->message.msg_id == PLOAM_DN_PON_ID) {
				/*@ oracle @0x69b70-0x69bc4: capture, consume,
				   and jump to the tail — the state handler is
				   NOT invoked for a PON-ID message. */
				fsm_pon_id_handle(ploam_ctx, msg);
				ploam_ds_ring_consume(ploam_ctx);
				if (ploam_ctx->ds_ring_prod ==
				    ploam_ctx->ds_ring_cons &&
				    ploam_ctx->event == 0)
					return 0;
				continue;
			}

			/*@ oracle @0x69bcc-0x69be0 */
			if ((uint32_t)(msg->message.msg_id - 1) >= 23)
				ploam_ctx->alarm |= PLOAM_ALARM_MEM;

			/*@ oracle @0x69bfc + the `jalr` delay slot @0x69c08:
			   publish THIS message's repeat count before the
			   handler body runs. 8 oracle handlers read it, and
			   that is how they tell a fresh message from an OLT
			   retransmission. */
			ploam_ctx->ds_msg_repeat =
					ploam_ctx->ds_ring_repeat[slot];

			ret = ploam_fsm_handler[ploam_ctx->curr_state]
							(ploam_ctx, msg);

			/*@ oracle @0x69c0c-0x69c20 — AFTER the handler */
			ploam_ds_ring_consume(ploam_ctx);
		}

		if (ret != 0) {
			/*@ oracle @0x69c24-0x69c4c: always -1.
			   #FAITHFUL-999zzzzv5 (W376 §2B): the print is the oracle's $LC53 "FSM O%d state handle failed %x"
			   @0x69c38-0x69c44, level 2, a2 = the entry state (`move $6,$18' in the delay slot @0x69c48)
			   and a3 = the EVENT word (`lw $7,0x10($16)' @0x69c2c). Ours printed an ours-only
			   "ploam_fsm: handler failed in state %d" with the state alone. */
			if (ploam_ctx->event)
				ONU_DEBUG_ERR("FSM O%d state handle failed %x",
					      old_state, ploam_ctx->event);
			return PLOAM_FSM_ERROR;
		}

		if (old_state != ploam_ctx->curr_state) {
			/*@ oracle @0x69c5c-0x69c80 and @0x69cc4-0x69cdc */
			ONU_DEBUG_MSG("PLOAM_FSM_STATE_CHANGED from %d to %d",
				      old_state, ploam_ctx->curr_state);

			if (ploam_ctx->event == 0)
				return PLOAM_FSM_STATE_CHANGED;

			/*@ #FAITHFUL-999zzzzv5 (W376 §2B): LEVEL 2 -- `addiu $4,$zero,0x2' @0x69c78 in the delay slot of
			   `bnez $6,0x69cc4', then onu_debug_print @0x69ccc. Ours was WRN (level 1), silent under
			   onu_debug_lvl = ERR, so an unconsumed PLOAM event on a state change printed on stock only. */
			ONU_DEBUG_ERR("ploam_fsm: event not handled - %x "
				      "in state %d",
				      ploam_ctx->event, old_state);
			ploam_ctx->event = 0;
			return PLOAM_FSM_STATE_CHANGED |
			       PLOAM_FSM_ERROR_EVENT_NOT_HANDLED;
		}

		/*@ oracle @0x69c84-0x69cbc: keep going only while something is
		   still pending; no iteration cap.

		   ⛔⛔ #W204-FIXPOINT — THE ABSENT CAP IS FAITHFUL, AND SO IS THE
		   HANG IT ALLOWS. DO NOT ADD A BOUND HERE.
		   W204 censused all 146 instructions of the oracle's ploam_fsm
		   @0x69ae8 (584 B, bounded by st_value+st_size) and found
		   EXACTLY ONE compare of any kind — `sltiu $2,$2,0x17` @0x69bcc,
		   which tests msg_id-1, guards a FORWARD branch, and only sets a
		   bit in ctx+0x734. There is no counter and no cap. An earlier
		   ours-only 11-iteration cap was removed for exactly that reason;
		   re-adding one would re-introduce the divergence.

		   🔴 BUT THE ORACLE HAS A REAL FIXPOINT AND WE REPRODUCE IT.
		   The no-message cycle (oracle 0x69cf8 -> 0x69ce0 -> 0x69cf0 ->
		   0x69c24 -> 0x69c54 -> 0x69c84 -> 0x69cf8) contains ZERO stores
		   by ploam_fsm itself, so its only three exits are decided by the
		   HANDLER: ret != 0, a state change, or event becoming 0. The
		   state-7 handler (anon@0x6a0ac) clears only bits 0x60 and 0x400,
		   re-reads the mask @0x6a180, prints 'FSM O7 state handle failed
		   %x' @0x6a194 and returns 0 — and with msg == NULL it jumps
		   @0x6a100 straight past its only ploam_fsm_state_set call.
		   ⇒ state 7 + empty ring + any event bit outside {5,6,10} spins
		   forever, one KERN_ERR per pass. Stock does this too.

		   ⚠ AND THE ASYMMETRY THAT CAUSES IT IS DELIBERATE, ABOVE: the
		   give-up valve (`event = 0`) sits ONLY on the state-CHANGED arm,
		   mirroring the oracle's @0x69c74 -> @0x69ccc print -> @0x69cd4
		   `sw $zero,0x10($16)`. There is no valve on the state-UNCHANGED
		   arm on either side. Moving it here would diverge.

		   ⬜ REACHABILITY IS UNPROVEN, and W204 says so explicitly: event
		   bit 0x1 provably cannot fire in state 7 (ploam_ds_insert
		   @0x21a0c gates on state == 1), but bits 0x8/0x10 are set
		   @0x21818/@0x2182c inside onu_gtc_ds_handle whose guards are NOT
		   decoded. Until that is closed this is a POSSIBLE fibre hang, not
		   a demonstrated one.
		   ⇒ IT IS NOW OBSERVABLE: ./pon_probe.sh captures `ploamsg
		   curr_state`, so a box wedged in state 7 is visible in every boot
		   capture instead of looking like a silent ranging failure. */
		if (ploam_ctx->ds_ring_prod == ploam_ctx->ds_ring_cons &&
		    ploam_ctx->event == 0)
			return 0;
	}
}

STATIC void ploam_fsm_cleanup(struct ploam_context *ploam_ctx)
{
	int i, cnt=0;
	int tcont_ret[ONU_GPE_MAX_TCONT];
	bool forceO0 = gtc_trace_enabled();
	uint32_t repn, pepn;

	/*@ #FAITHFUL-PORT (#152, patch 991): discarding pending downstream PLOAM
	   now means EMPTYING THE RING, not clearing an event bit.

	   ⚠ This line used to be `event &= ~PLOAM_MSG_RECEIVED`. Under the ring
	   model that bit no longer signals anything, so leaving it would have
	   turned this statement into a silent no-op and let every message queued
	   before the cleanup be REPLAYED into the fresh state afterwards —
	   exactly the kind of "compiles, boots, wrong on fiber" residue the
	   single-slot→ring conversion invites. Setting cons := prod is the
	   ring's own expression of "empty" (oracle @0x69b0c). */
	{	/*@ #FAITHFUL-FIX(ploam ring reset exclusion): see ploam_ds_ring_consume */
		unsigned long irqf;

		local_irq_save(irqf);
		ploam_ctx->ds_ring_cons = ploam_ctx->ds_ring_prod;
		local_irq_restore(irqf);
	}
	/*@ #FAITHFUL-PORT(473 D-4) — 999zzzzzzzzz3, W544 D-4: the `ds_msg_repeat = 0` that stood here is
	   DELETED. 7.5.1 has exactly ONE store to ctx+0x6bc, ploam_fsm's `sb $3,0x6bc($16)` @0x69c08 (the
	   jalr delay slot that publishes each message's count before its handler runs), and eight readers
	   (./ctx_access.py 0x6bc; the ctrl-relative form -0xfa4 has no access). ploam_deactivate
	   @0x69754-0x69908 stores 0x10, 0x6d4, 0x6bb (cons := prod), 0x0, 0x6fc and 0x734, nothing else. */
	ploam_ctx->event &= ~PLOAM_BER_EXPIRED;
	ploam_ctx->dsimask &= ~GTC_DSIMASK_1_BERINTV;
	/*@ #FAITHFUL-999zzzzu8 (W354 row 3, W352 §1.2): the oracle updates only the dsimask SHADOW here
	   (@0x69784/@0x6979C/@0x697A8, `and` with 0xFFFF7FFF) and never calls gtc_downstream_imask_set in this
	   function. What re-syncs the hardware is the handler's callers: the gtc_ds thread and the timer body
	   both commit IMASKC to the hardware after onu_gtc_ds_handle returns. The ours-only push that stood here
	   re-widened the hardware mask mid-thread, before that pass's ACK. Removed. */

	/*@ #FAITHFUL-PORT (patch 999e): three callees this function never had. ORACLE order,
	   @0x697B0 / @0x697B8 / @0x697C0, all three between the mask work and the tx gate:
	     gtc_bip_interval_set(0)      a0 = 0 in the jal's delay slot @0x697B4's neighbour
	     gtc_bip_value_reset()        no arguments
	     gtc_ll_sw_bwmode_enable(0)   a0 = `move $4,$zero` @0x697C4, the jal's DELAY SLOT
	   Together they stop BER measurement, zero the BIP error counter and drop the upstream
	   framer out of software bandwidth mode — i.e. the counter half of tearing the PON
	   association down. Without them a stale BIP count and an armed BER interval survive
	   into the next activation, so the first BER report after re-ranging would carry
	   errors accumulated before the ONU was even deactivated.
	   ⚠ `gtc_bip_interval_set(0)` returns -2 and clamps to GTC_BERRINTV_MIN — in BOTH
	   implementations, since patch 980 made ours byte-identical to the oracle's 132 B. The
	   oracle ignores that return here and so do we; it is not an error path. */
	(void)gtc_bip_interval_set(0);
	gtc_bip_value_reset();
	gtc_ll_sw_bwmode_enable(false);

	if (forceO0 == false) {
		/* don't disable the framer to keep the trace data valid */
		gtc_tx_control(false, 1);
	}

	if (ploam_ctx->curr_state == PLOAM_STATE_O1 ||
			ploam_ctx->curr_state == PLOAM_STATE_O2) {
		for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
			tcont_ret[i] = gtc_tcont_delete(i);
			if (tcont_ret[i])
				continue;
			cnt++;
			if (octrlg_epn_get(i, &repn, &pepn) != 0)
				continue;
			if (repn == 127)
				continue;
			gpe_enqueue_enable(ploam_ctx->ctrl, repn, false);
		}
		if(cnt) {
			onu_udelay(5000);
			for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
				if (tcont_ret[i])
					continue;
				octrlg_tcont_delete(i);
			}
		}
		if (ploam_ctx->omci_port_id != ONU_ID_VALUE_BROADCAST)
			gem_port_remove(ploam_ctx->omci_port_id);
	}
	if (forceO0 == true) {
		if (ploam_ctx->previous_state != PLOAM_STATE_O0)
			ONU_DEBUG_ERR("forced O0 state because of trace stop");
		ploam_ctx->curr_state = PLOAM_STATE_O0;
	}
	ploam_ctx->sn_mode = false;
	gtc_ploam_flush();

	/*@ #FAITHFUL-PORT (patch 999e): THE LAST OF THE 21 ALARM STORES — A1 is now 21/21.
	   ORACLE @0x698D8-@0x698E0, `lw/ori 0x40/sw` on ploam_ctx+0x734, the final three
	   instructions before the epilogue. Tearing the O5 association down IS a startup
	   failure from the OLT's point of view, so stock raises SUF as the closing act.
	   ⭐ THE FUNCTION WAS IDENTIFIED, NOT GUESSED: the oracle's body here is a
	   name-stripped static at .text+0x69754 (frame -0xb8), and 11 of its 14 callees match
	   ours exactly — gem_port_remove, octrlg_tcont_delete, octrlg_epn_get, gtc_tcont_delete,
	   gpe_enqueue_enable, gtc_trace_enabled, gtc_ploam_flush, onu_udelay, onu_debug_print,
	   plus the three added above. Both of its remaining .text relocations are bare `j`
	   intra-function jumps, not hidden calls, so that callee set is complete.
	   ⚠ Counted, not assumed: the oracle has 21 stores to ctx+0x734 = 16 SET + 5 CLEAR.
	   The plan of record said 13 sets + 8 clears and described five of the clears as
	   `andi ...,0x60`; both were wrong. The `andi 0x60` instruction (@0x6A1DC) is a TEST of
	   the EVENT word at ctx+0x10 feeding a `beqz`, and the companion `-0x61` @0x6A1E8
	   CLEARS event bits 5-6 — a different word, a different operation and a different role
	   from the alarm mask it was recorded as. */
	ploam_ctx->alarm |= PLOAM_ALARM_SUF;
}

void link_data_request(const uint8_t idx);

void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
			 enum ploam_state new_state)
{
	/*@ 🔴 #FAITHFUL-DEVIATION(ploam state bound) — ONE SITE, and it removes an
	   ATTACKER-REACHABLE OUT-OF-BOUNDS FUNCTION-POINTER CALL from an unprivileged
	   ioctl. Same family as the six sanctioned memory-safety deviations CLAUDE.md
	   already records; this is the seventh.

	   THE CHAIN, measured end to end:
	     FIO_PLOAM_STATE_SET (0x80040605, 4 bytes in from userland, LIVE in
	     drv_onu_abi751_tables.c) -> ploam_state_set() passes param->state through
	     with NO clamp -> this function stores it -> ploam_fsm() then evaluates
	     `ploam_fsm_handler[ploam_ctx->curr_state](...)` on an EIGHT-entry table with
	     no bounds check at either of its two dispatch sites.
	   ⇒ state = 0x41414141 reads a function pointer from ploam_fsm_handler + 4*state,
	     anywhere in the 4 GB space, and calls it. Unprivileged, one ioctl, no fibre.

	   THE ORACLE HAS THE SAME HOLE — verified instruction by instruction, which is
	   why this is a DEVIATION and not a restoration:
	     69fc0  sw    $17,0x0($16)      <- stores the state UNCONDITIONALLY
	     6a000  sltiu $2,$3,0x8         <- the bound, applied AFTER the store
	     6a004  beqz  $2,0x6a098
	     6a01c  jr    $2                <- and it guards only this LOCAL entry-action
	                                       jump table, NOT ploam_fsm's handler[] call.
	   So 7.5.1 writes an unbounded state and bounds only its own local dispatch.

	   ⭐ THE FIX IS THE ORACLE'S OWN CHECK, MOVED EARLIER. Same constant (8, from its
	   `sltiu ...,0x8`), same function, applied before the store instead of after it.
	   Nothing else changes: this is `void`, so no return value moves, and
	   ploam_state_set still returns ONU_STATUS_OK exactly as the oracle does.
	   ⛔ Do NOT "restore faithfulness" by deleting this. In-range behaviour is
	   byte-identical; the only difference is that an out-of-range state is refused
	   instead of dispatched through.
	   ⚠ RESIDUAL, stated rather than hidden: stock accepts an out-of-range state and
	   then jumps through whatever pointer it finds. We refuse it. That IS the
	   divergence, and it is the point.

	   ⛔ THE REFUSAL IS SILENT ON PURPOSE — DO NOT ADD A PRINT BACK. It had an
	   ONU_DEBUG_ERR until 2026-09-05 and that cost two separate false alarms:
	     · The oracle's own out-of-range arm @0x6a098 is a BARE EPILOGUE — `lw $ra` /
	       `lw $17` / `lw $16` / `jr $ra` — with NO onu_debug_print. A print here is
	       therefore an ours-only call on a path stock keeps silent, and ko_audit
	       correctly reported it as [HIGH] OURS-EXTRA-CALLEE. Same family as the
	       ssb_data_write pair CLAUDE.md already records.
	     · Worse, the print was the only COLD code in the function, so GCC outlined the
	       hot body into `ploam_fsm_state_set.part.0` and left a 40-byte GLOBAL stub.
	       Calls into a LOCAL symbol relocate against the SECTION (`R_MIPS_26 .text` +
	       addend) with the name absent, so FOUR name-keyed gate clauses and one
	       ko_audit row went blind at once and reported a dropped 1 s PLOAM re-sync
	       tick and a dropped O7 laser-off. All five were phantoms; every call was
	       present. (The harness is now clone- and LOCAL-aware regardless — see
	       build_verify.sh `_reloc_count` — but silence keeps the shape from arising.)
	   ⇒ A bound that must never fire in correct operation does not need a voice, and
	     the oracle agrees. */
	if ((unsigned int)new_state >= ARRAY_SIZE(ploam_fsm_handler))
		return;

	ONU_DEBUG_MSG("FSM: state %d -> %d", ploam_ctx->curr_state, new_state);

	if (new_state && new_state == ploam_ctx->curr_state) {
		ONU_DEBUG_WRN
		    ("ploam_fsm_state_set: ERROR current state is already %d",
		     new_state);
		return;
	}
	ploam_ctx->previous_state = ploam_ctx->curr_state;
	ploam_ctx->curr_state = new_state;
	ploam_ctx->elapsed_msec = IFXOS_ElapsedTimeMSecGet(0);

	if ((ploam_ctx->curr_state == PLOAM_STATE_O5 &&
		ploam_ctx->previous_state != PLOAM_STATE_O5) ||
	    (ploam_ctx->curr_state != PLOAM_STATE_O5 &&
		ploam_ctx->previous_state == PLOAM_STATE_O5))
		ploam_ctx->o5_change_elapsed_sec = onu_elapsed_time_sec_get(0);
	/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 998) 🔴 THE OURS-ONLY LASER ENABLE
	   IS GONE. We used to call optic_tx_enable(true) on ANY transition out of
	   O7. The oracle's ploam_fsm_state_set contains NO optic_tx_enable and no
	   gtc_tx_control_optic(1) relocation whatsoever — its only optic call is
	   the O7 ENTRY turning the laser OFF (@0x6a03c). The re-enable lives in
	   the O7 HANDLER (gtc_tx_control_optic(1) @0x6a148) and is gated on a
	   valid Disable_Serial_Number(enable) MESSAGE, not on a transition.
	   ⚠ LASER SAFETY: ours could be triggered by anything that called
	   ploam_fsm_state_set(ctx, X != O7) while previous_state == O7 —
	   including the userspace `ploam_state_set` ioctl. Stock requires the
	   OLT's message. Removing it narrows the enable condition to at most
	   stock's, which is the safe direction.
	   The re-enable is ported where the oracle has it: fsm_o7_dis_ser_num_handle
	   calls gtc_tx_control_optic(1) (oracle @0x6a148) before its O2 transition,
	   gated on the OLT's Disable_Serial_Number(enable) (patch 999zp). */

	switch (ploam_ctx->curr_state) {
	case PLOAM_STATE_O5:
		link_data_request(1);
		break;
	case PLOAM_STATE_O7:
		/*@ #FAITHFUL-PORT (patch 998): ORDER — the oracle kills the LASER
		   FIRST (@0x6a03c gtc_tx_control_optic(0)), then the GTC transmitter
		   (@0x6a048 gtc_tx_control(0,1)), then clears the SN flag (@0x6a050),
		   then tail-jumps to gtc_ploam_flush (@0x6a060). O7 is Emergency
		   Stop: the requirement is to stop transmitting immediately, and we
		   were leaving the laser powered across gtc_ploam_flush().
		   ⚠ This note read: "gtc_tx_enable(false) is a faithful stand-in for
		   gtc_tx_control(0, 1); its second argument is DEAD on the disable arm
		   (`beqz $4,0x56e9c` @0x56e48 skips the gtc_ploam_request_only_enable
		   forward), so the two are equivalent here." ✅ THAT WAS RIGHT, and
		   task #158 later claimed it was wrong. Patch 999n settled it from the
		   binary and the note stands — see gtc_tx_control's body comment for
		   why the disable arm was equivalent all along. The call is now the
		   real two-argument function, so the question cannot recur. */
		/*@ #FAITHFUL-PORT (999zp): through the wrapper now, as the oracle
		   does at @0x6a03c -- gtc_tx_control_optic(0), not a bare
		   optic_tx_enable(0). Transitively identical (the wrapper's disable
		   arm IS optic_tx_enable(0)); this makes the call SHAPE match too,
		   so the callee-set diff stops reporting a divergence here. */
		gtc_tx_control_optic(0);
		gtc_tx_control(false, 1);
		ploam_ctx->sn_mode = false;
		gtc_ploam_flush();
		break;
	case PLOAM_STATE_O1:
		/*@ #FAITHFUL-PORT (#152 BUNDLE A, patch 998): THE O1 ENTRY ACTION.
		   ORACLE jump-table index 1 @0x6a068: onu_timer_stop(0) (a0 in the
		   delay slot @0x6a06c) · onu_timer_start(0, 0x3E8 = 1000) (a1 in the
		   delay slot @0x6a078) · sb $zero,0x738($16) @0x6a07c · and then it
		   FALLS THROUGH into the O0/O2 block at 0x6a080.
		   ⚠⚠ THE FALL-THROUGH IS INVISIBLE UNLESS YOU NOTICE 0x6a07c IS A
		   PLAIN `sb`, NOT A BRANCH — reading O1 as "timers only" would drop
		   the entire deactivation for O1. Our existing case-fallthrough to
		   PLOAM_STATE_O2 below already reproduces it; this just adds the
		   timer work above it, in the oracle's order.
		   🔴 WHY THIS IS A REAL DEFECT: the arming used to live in fsm_o0
		   (removed there by this patch), so ONLY the O0->O1 route armed the
		   1 s re-sync tick. The other three O1 entries — fsm_o3 @0x6aaf0,
		   fsm_o4 @0x6a6e0, fsm_o6 @0x6a228, i.e. every LOS/LOF and TO1/TO2
		   fallback — left timer 0 UNARMED, so the ONU could sit in O1
		   without the periodic wake that drives re-synchronisation. PON
		   activation path; unobservable fiber-less.
		   #FAITHFUL-999zzzzu8 (W356 §1 F1): `sb $zero,0x738($16)` @0x6a07c clears the frame-sync
		   latch on O1 entry, after the two timer calls. (The note that stood
		   here called the mechanism unported; since 999v/999y onu_gtc_ds_handle
		   reads and sets it, and it now lives in ploam_ctx->sync_latch.) */
		onu_timer_stop(ONU_TIMER_TO0);
		onu_timer_start(ONU_TIMER_TO0, ONU_TIMER_SYNC_VALUE);
		ploam_ctx->sync_latch = 0;		/*@ @0x6a07c */
		/*@ FALLTHROUGH — oracle 0x6a07c is a plain sb, not a branch */
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL, verified per-site; emits NO code. */
		fallthrough;
	case PLOAM_STATE_O0:
	case PLOAM_STATE_O2:
		/*@ #FAITHFUL-PORT (patch 998): `sstart_min = 0xFFFF` REMOVED — it was
		   OURS-ONLY. Bounded check: across the oracle's entire PLOAM region
		   (0x696d4 `ploam_state_get` .. 0x6b390 `tse_link32`) there are ZERO
		   `ori/addiu ...,0xffff` immediates, so no oracle function there
		   writes that value. And on our side the field is now WRITE-ONLY —
		   patch 720 removed its only consumer (gtc_offset_set's sstart_min
		   correction) and 730 removed offset_o5. Dead storage either way. */
		ploam_fsm_cleanup(ploam_ctx);
		break;
	default:
		break;
	}
}

enum onu_errorcode ploam_state_get(struct onu_device *p_dev,
				   struct ploam_state_data_get *param)
{
	param->curr_state = p_dev->ploam_ctx->curr_state;
	param->previous_state = p_dev->ploam_ctx->previous_state;
	param->elapsed_msec = p_dev->ploam_ctx->elapsed_msec;
	return ONU_STATUS_OK;
}

enum onu_errorcode ploam_state_set(struct onu_device *p_dev,
				   const struct ploam_state_data_set *param)
{
	ploam_fsm_state_set(p_dev->ploam_ctx, param->state);
	return ONU_STATUS_OK;
}

enum onu_errorcode ploam_ds_extract(struct onu_device *p_dev,
				    struct ploam_message *param)
{
	(void)p_dev;
	(void)param;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode ploam_us_insert(struct onu_device *p_dev,
				   const struct ploam_message *param)
{
	(void)p_dev;
	(void)param;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode ploam_us_extract(struct onu_device *p_dev,
				    struct ploam_message *param)
{
	(void)p_dev;
	(void)param;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode ploam_init (struct onu_device *p_dev)
{
	struct onu_control* p_ctrl = (struct onu_control*)p_dev->ctrl;

	if (ploam_context_init(p_ctrl) != 0) {
		ONU_DEBUG_ERR("can't init PLOAM context");
		return ONU_STATUS_ERR;
	}
#ifndef ONU_LIBRARY
	/*@ #FAITHFUL-FIX(ploam_init wakeup race) W441 (2026-09-24): the oracle raises run_worker FIRST —
	   `sb $3(=1),-0x16b7(ctrl+0x10000)` @0x69a58, then `jal event_queue_init` @0x69a5c — but its
	   event_queue_wakeup (@0x4e030, 16 B) is a bare `j complete` that never reads the flag, so there the order
	   is inert. Ours gates event_queue_wakeup on run_worker (drv_onu_linux.c) because an event_add before
	   ploam_init complete()d a zeroed completion and oopsed (2026-07-10, LAN link-state IRQ); with that guard,
	   raising the flag before init_completion would reopen the window. Keep this order. */
	event_queue_init(p_ctrl);
	p_ctrl->run_worker = true;
	if (IFXOS_ThreadInit(&p_ctrl->worker_ctx,
			     "onu",
			     onu_worker_thread,
			     ONU_WORKER_THREAD_STACK_SIZE,
			     ONU_WORKER_THREAD_PRIO,
			     (ulong_t) p_ctrl,
			     0) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("can't start worker thread");
		return ONU_STATUS_ERR;
	}
#endif /* ONU_LIBRARY */
	return ONU_STATUS_OK;
}

/*! @} */

/*! @} */
