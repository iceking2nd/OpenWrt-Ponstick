/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_register.h"
#include "drv_onu_pon_load.h"	/*@ #FAITHFUL-DEVIATION(pon shared load): the fold in gtc_frm_reset */
#include "ifxos_memory_alloc.h"	/* 999zzzzw4: gtc_dump's per-call BWmap buffer */
#include <linux/delay.h>		/*@ #FAITHFUL-DEVIATION(tcont grant view): usleep_range */
#include <linux/ktime.h>		/*@ #FAITHFUL-DEVIATION(tcont grant view): ktime_get */
#include <linux/jiffies.h>		/*@ #FAITHFUL-DEVIATION(frame range latch): jiffies, jiffies_to_msecs */



int optic_ll_tx_fifo_set(const uint16_t delay_enable,
			 const uint16_t delay_disable,
			 const uint16_t size_fifo );
int optic_ll_tx_fifo_get(uint16_t *delay_enable,
			 uint16_t *delay_disable,
			 uint16_t *size_fifo );
int optic_ll_tx_laserdelay_set(const uint8_t bitdelay );
/*@ 7.5.1 parity: oracle mod_optic.ko optic_ll_gtc_dsdly_get @0x19760 - the
   GTC_PMA.DRC DSDLY field, bits [18:16]. Consumed by gtc_delay_adjust(). */
int optic_ll_gtc_dsdly_get(uint8_t *dsdly );
/*@ 7.5.1 parity (patch 999k, #153): oracle mod_optic.ko optic_ll_tx_laserdelay_get
   @0x15ED4, 32 B - `lw $2,0x210($2)` on the pma base then `sb`, i.e. the
   GPON_TX_SLICE_PDI.LASER_BITDELAY field at pma+0x210. Ours is 76 B (a NULL guard the
   oracle does not have) and reads pma_r32(gpon_tx_slice_pdi_laser_bitdelay), the same
   field; it is GLOBAL and __ksymtab-exported, so no mod_optic work was needed.
   Consumed by gtc_onu_resp_time_ds_bit_get() below.
   #108 note: this is the THIRD import edge that turned out to be already satisfied,
   alongside optic_ll_gtc_dsdly_get and optic_ll_tx_fifo_get. */
int optic_ll_tx_laserdelay_get(uint8_t *bitdelay );

#define MAX_PLOAM_TX_FIFO 128

struct ploam_fifo_entry {
	uint32_t data[3];
	uint8_t repeat_factor;
};

static struct ploam_fifo_entry tx_fifo[MAX_PLOAM_TX_FIFO];	/*@ LOCAL, as the oracle's (W410 G-07) */

static uint8_t tx_num = 0;
static uint8_t rx_num = 0;
static uint8_t tx_full = 0;

static bool ploam_tx_left;

static uint32_t gtc_usstat_shadow, gtc_usestat_shadow, gtc_dscntrstat_shadow;

static uint32_t gtc_usstat_rd(void)
{
	const uint32_t val = gtc_r32(upstr_gtc_usstat);

	gtc_usstat_shadow |= val;
	return val;
}

static uint32_t gtc_usestat_rd(void)
{
	const uint32_t val = gtc_r32(upstr_gtc_usestat);

	gtc_usestat_shadow |= val;
	return val;
}

static uint32_t gtc_dscntrstat_rd(void)
{
	const uint32_t val = gtc_r32(downstr_gtc_dscntrstat);

	gtc_dscntrstat_shadow |= val;
	return val;
}

/*@ #FAITHFUL-DEVIATION(gtc latch shadow): the raw FIO_ONU_REGISTER_GET (onu_register_get,
   drv_onu_common.c) reads any KSEG1 address; a read that hits one of the three latches is folded
   into its shadow too, so a `onu onurg 32 0xBDC0010c` no longer hides the bits from /proc. */
void gtc_ll_latch_note(const unsigned long addr, const uint32_t val)
{
	if (gtc == NULL)
		return;

	if (addr == (unsigned long)&gtc->upstr_gtc_usstat)
		gtc_usstat_shadow |= val;
	else if (addr == (unsigned long)&gtc->upstr_gtc_usestat)
		gtc_usestat_shadow |= val;
	else if (addr == (unsigned long)&gtc->downstr_gtc_dscntrstat)
		gtc_dscntrstat_shadow |= val;
}

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup PLOAM_INTERNAL
   @{
*/

/*@ GPON_GTC_GTC_INIT gtc_init Hardware Programming Details
      Set the thresholds with gtc_threshold_set(5, 9) = SF 10E-5/10E-6, SD 10E-9/10E-10,
      from threshold_value[] (byte-identical to the oracle's table at .rodata+0x1db20);
      the FEC-on/off column is chosen from GTC_DSSTAT_1.DSFEC:
      - GTC.GTC_SFWIN.WSIZE  = 0x0FFF (~512 ms)
      - GTC.GTC_SFTHR.DETECT = 0x31C1 (FEC off) / 0x2EA2 (FEC on)
      - GTC.GTC_SFTHR.CLEAR  = 0x04FA (FEC off) / 0x04AA (FEC on)
      - GTC.GTC_SDWIN.WSIZE  = 0xFFFF (8.19 s)
      - GTC.GTC_SDTHR.DETECT = 0x0014 (FEC off) / 0x0013 (FEC on)
      - GTC.GTC_SDTHR.CLEAR  = 0x0002
      - GTC.GTC_BERRINTV = 0   (7.5.1; the 4.5.0 text said 0x0036 EE80 -- see gtc_ll_init)
      Enable the GTC hardware modules:
      - SYS_GPON.ACT.PMATX = SET
      - SYS_GPON.ACT.GPEIF = SET
      - SYS_GPON.ACT.GTCRXPDI = SET
      - SYS_GPON.ACT.GTCRX = SET
      - SYS_GPON.ACT.GTCTXPDI = SET
      - SYS_GPON.ACT.GTCTX = SET
*/
int gtc_ll_init(struct ploam_context *ploam_ctx,
		const struct gtc_init_data *param)
{
	volatile uint32_t val;
	uint32_t i;
	struct gtc_dgasp_msg dgasp;

	/** Laser timing: Laser enable start extension */
	uint8_t laser_en_start_ext = param->laser_en_start_ext;	/* 0 */

	/** Laser timing: Laser enable end extension */
	uint8_t laser_en_end_ext = param->laser_en_end_ext;	/* 8 */

	/** Laser timing: Laser timing offset */
	uint8_t laser_offset = param->laser_offset;	/* 0 */

	/** Laser timing: Laser-off minimum timing gap */
	/*uint8_t laser_gap = param->laser_gap;*/

	/** Digital Loss of Signal (DLOS) initialization */
	/*struct gtc_dlos_mode dlos = param->dlos;*/

	/** Enable module clock, release reset. This is mandatory before
	    accessing module's registers. All GTC related activations
	    ar in the optic driver.
	*/

	/* Disable upstream data transmission */
	gtc_w32(GTC_USCON_LOCKDIS, upstr_gtc_uscon);

	gtc_w32_mask(0, GTC_USCON_PLSUD_MASK &
		     (0x5555 << GTC_USCON_PLSUD_OFFSET), upstr_gtc_uscon);

	/* FEC set to automatic operation */
	gtc_w32_mask(0, GTC_USTEST_USFEC_AUTO, upstr_gtc_ustest);
	gtc_w32_mask(0, GTC_DSCON_1_DSFEC_AUTO, downstr_gtc_dscon_1);

	/* DLOS - set the loss of signal detection parameters
	   - GTC_DLOS.THR = 0x013000
	   - GTC_DLOS.WIN = 125 (0b001)
	   - GTC_DLOS.INV = ZERO (0b0) */
	gtc_w32(0x013000 /** \todo | GTC_DLOS_WIN_125*/ , downstr_gtc_dlos);

	/* Signal Fail detection - set the thresholds to the default
	   value of 10E-5/10E-6 */
	/* Signal Degrade detection: - set the thresholds to the default
	   value of 10E-9/10E-10 */
	ploam_ctx->sf_threshold = 5;
	ploam_ctx->sd_threshold = 9;
	gtc_threshold_set(5, 9);

	/*@ #FAITHFUL-999zzzzr9 (#381, W312 row 1) -- 7.5.1 LEAVES THE BIP ERROR
	   INTERVAL AT ZERO HERE. 4.5.0 preloaded 0x0036EE80 ("1 h") and we carried
	   it; the oracle's gtc_ll_init @0x56824 sets the value register to $zero
	   (`move $5,$zero` @0x568f8) and writes gtc+0x1c in the very next jal
	   (`jal onu_register_write` @0x56900, delay slot `addiu $4,$4,0x1c`
	   @0x56904 -- the delay slot belongs to the branch and always executes).
	   The only other writer of gtc+0x1c on BOTH sides is gtc_bip_interval_set
	   (oracle @0x566b0, ours drv_onu_ll_gtc.c gtc_bip_interval_set), i.e. the
	   interval is programmed ON REQUEST from the gtc_cfg_set ioctl, never at
	   init.
	   WHAT CHANGED, in hardware terms: GTC_BERRINTV is the number of
	   downstream frames accumulated before GTC_BERRCNT is updated
	   (drv_onu_reg_gtc.h:52-53). We started the BIP interval counter running
	   with a 1 h period at every init; stock starts it stopped and lets
	   omcid/PLOAM choose. GTC_DSIMASK_1_BERINTV (0x8000) is masked on both
	   sides, so no interrupt is involved either way -- the difference is the
	   hardware counter state between init and the first gtc_bip_interval_set.
	   ⚠ Do NOT "fix" this by routing the 0 through gtc_bip_interval_set: that
	   function clamps 0 up to GTC_BERRINTV_MIN (0xfff) on BOTH sides and
	   returns -2. The oracle bypasses the clamp by writing the register
	   directly, and so must we.
	   Prior art: DRIVER_DEBT_LEDGER.md "[no-oracle-counterpart] ... BERRINTV
	   preloaded to 0x0036EE80" (open since 2026-07-29, re-confirmed
	   2026-08-14) and GTC_INIT_STATUS_WIRING_SPEC_2026-08-14.md:794, which
	   tabulates oracle step 10 as gtc_berrintv <- 0. */
	gtc_w32(0, downstr_gtc_berrintv);

	/* Downstream synchronization - set the parameters of the
	   synchronization state machines
	   - GTC_SCON.M1 = 0b010
	   - GTC_SCON.M2 = 0b010
	   - GTC_SCON.N1 = 0b010
	   - GTC_SCON.N2 = 0b010 */
	gtc_w32((0x2 << 10) | (0x2 << 7) | (0x2 << 3) | (0x2),
		downstr_gtc_scon);

	/*@ Port-ID configuration - Clear all Port IDs
	   - GTC_DSTEST_1.PID_SEL    = NONE (0b000)
	   - GTC_DSTEST_1.PID_STB_INIT = INIT (0b1)
	   - wait until GTC_DSTEST_2 indicates that the RAM has been
	   initialized.
	   #FAITHFUL-DEVIATION(pon shared load sweep): rows the shared-fibre sweep holds open are restored before the clear,
	   so no restore can follow it. */
	onu_pon_load_before_pid_write();
	val = gtc_r32(downstr_gtc_dstest_1);
	val &= ~GTC_DSTEST_1_PID_SEL_MASK;
	gtc_w32(val | GTC_DSTEST_1_PID_STB_INIT, downstr_gtc_dstest_1);
	i = 0;
	while (gtc_r32(downstr_gtc_dstest_2) & GTC_DSTEST_2_SW_RAM_BUSY) {
		i++;
		if (i > 100000) {
			ONU_DEBUG_ERR("PLOAM port id flush failed "
				      "(GTC_DSTEST_2_SW_RAM_BUSY_BUSY)");
			break;
		}
	}
	gtc_w32(val, downstr_gtc_dstest_1);

	ploam_ctx->sn_mode = false;
	gtc_ploam_flush();

	/* GTC ID - set the default ONU ID value ("unused") */
	gtc_w32(0xFE, downstr_gtc_id);

	/* Disable all interrupts
	   GTC_DSIMASK_1 = 0x0000 0000
	   GTC_USIMASK_1 = 0x0000 0000 */
	gtc_w32(0x00, downstr_gtc_dsimask_1);
	gtc_w32(0x00, upstr_gtc_usimask);

	/* Clear all interrupt status registers
	   - GTC_DSISTAT_1 = 0xFFFF FFFF
	   - GTC_USISTAT = 0xFFFF FFFF */
	gtc_ll_alarm_latch_reset();	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39: a blind clear (W653 §2.1 latch_resets) */
	gtc_w32(0xFFFFFFFF, downstr_gtc_dsistat_1);
	gtc_w32(0xFFFFFFFF, upstr_gtc_usistat);

	/* Clear the counter status register
	   - GTC_DSCNTRSTAT = 0xFFFF FFFF */
	gtc_w32(0xFFFFFFFF, downstr_gtc_dscntrstat);

	/*@ Minimum response time.
	   ⚠ THE VALUE IS 0xA2, NOT 0xAA — corrected in patch 690 after being MEASURED, and the
	   4.5.0 comment claiming "the default value of 35E-06 s" for 0xAA is what made the wrong
	   value look right for years.
	     · Oracle gtc_ll_init @0x56a10: `addiu $5,$zero,0xa2` then
	       onu_register_write(gtc + 0x108, 0xa2). This is the ONLY write to GTC_RTIME_3 in the
	       whole of mod_onu.ko; the only other two touches are reads
	       (gtc_onu_resp_time_ds_bit_get @0x56bd0, gtc_dump @0x57d34).
	     · LIVE STOCK UNIT, read-only: `onu onurg 32 0xBDC00108` -> value=0xa2. (GTC MMIO base
	       0xBDC00000 comes from the oracle's own register-block table at .rodata+0x1CE40:
	       {&gtc, 0xBDC00000, 0x2D5, "onu|gtc"}, so rtime_3 = 0xBDC00108.)
	   ⚠ DO NOT "derive" this value from gtc_status.onu_response_time. That field is NOT a
	   scaled read of this register — the oracle computes it in gtc_onu_resp_time_ds_bit_get
	   @0x56b48 from rtime_3 AND rtime_2&3 AND start_offset AND dsdelstat&0x1f AND three
	   mod_optic imports (optic_ll_gtc_dsdly_get / optic_ll_tx_fifo_get /
	   optic_ll_tx_laserdelay_get). Dividing the live unit's 34991 ns by 205.7613 gives 170.06,
	   which looks exactly like 0xAA and is pure numerology — that mistake was made and
	   retracted while writing 680. Read the register. */
	gtc_w32(0x000000A2, upstr_gtc_rtime_3);

	/*@ Clear status registers that are clear-on-read by reading each once
	   - GTC_USESTAT
	   - GTC_USSTAT
	   #FAITHFUL-DEVIATION(gtc latch shadow): same two reads, same order (oracle @0x56a24 +0x110,
	   @0x56a34 +0x10c), now folded into the shadows like every other read of the latches. */
	val = gtc_usestat_rd();
	val = gtc_usstat_rd();

	/* Laser timing control - adjust the laser timing according to the
	   application's hardware reqirements
	   - GTC_LASER.LPO_GAP = laser_gap
	   - GTC_LASER.OFFS    = laser_offset
	   - GTC_LASER.EXTE    = laser_en_end_ext
	   - GTC_LASER.EXTS    = laser_en_start_ext */
	gtc_w32_mask((GTC_LASER_LE_EXTS_MASK | GTC_LASER_LE_EXTE_MASK |
		      GTC_LASER_LPU_OFFS_MASK),
		     (GTC_LASER_LE_EXTS_MASK &
		      (laser_en_start_ext << GTC_LASER_LE_EXTS_OFFSET)) |
		     (GTC_LASER_LE_EXTE_MASK &
		      (laser_en_end_ext << GTC_LASER_LE_EXTE_OFFSET)) |
		     (GTC_LASER_LPU_OFFS_MASK &
		      (laser_offset << GTC_LASER_LPU_OFFS_OFFSET)),
		     upstr_gtc_laser);

	/*gtc_w32_mask(0, GTC_LASER_LPO_DIS, upstr_gtc_laser); */

	/* Disable all upstream test modes
	   - GTC_USTEST = 0x0008 007F */
	/*gtc_w32(0x0048007F | GTC_USTEST_PLOAMU_AUTO, upstr_gtc_ustest); */
	/*gtc_w32(0x0008007F | GTC_USTEST_PLOAMU_AUTO, upstr_gtc_ustest); */
	gtc_w32(0x0008007F | GTC_USTEST_PLSU_REQE, upstr_gtc_ustest);

	/* Start offset
	   - GTC_START_OFFSET = 0x0000 0008
	   (44 bit preamble + 20 bit delimiter = 64 bit = 8 byte)
	   - Clear all Allocation IDs
	   - GTC_TCONT_0..31 = 0x0000 00FF */

	gtc_random_delay_set(ploam_ctx->rand_delay);

	ploam_ctx->sstart_min = 0xFFFF;
	ploam_ctx->offset_curr = 0;
	/*@ #FAITHFUL-PORT(646 write-only removed) — TASKS #646, W864 §4.2 (b): 7.5.1 stores sstart_min, offset_curr and offset_corr
	   with three `sh` (@0x56aa4 / 0x56ab4 / 0x56abc) and nothing else here. Ours also stored
	   `offset_o5 = 0xFFFF`, which GCC fused with offset_corr into ONE word store over both — a field
	   nothing reads and 7.5.1 does not have. offset_corr is now written alone, as a halfword. */
	ploam_ctx->offset_corr = 0;

	ploam_ctx->usimask = GTC_USIMASK_TRACE | GTC_USIMASK_MINSST |
	    GTC_USIMASK_RANGE | GTC_USIMASK_EMPTY | GTC_USIMASK_REQE;
	gtc_w32(ploam_ctx->usimask, upstr_gtc_usimask);

	/*@ #FAITHFUL-PORT(999zzzzr7) W307 §5 — ORACLE gtc_ll_init: `addiu $2,$zero,0xd0` @.text+0x56ac4, shadow
	   `sw $2,0x6e0($18)` @0x56ac8, register write @0x56ad0 with `addiu $5,$zero,0xd0` in the delay slot
	   (verified 2026-09-10). 0xd0 = TCOVLP | PLOGAP | STOP. Ours wrote 0x10 (STOP only), masking the two
	   BW-map trace conditions gtc_us_handle tests as `== both` to raise bwm_early_cur -- so our
	   start_offset_enable latch could only ever be CLEARED, never SET, and the O4 START_OFFSET choice was
	   one-sided. GTC_BWMMASK is the per-condition enable for the USISTAT.TRACE event (drv_onu_reg_gtc.h). */
	ploam_ctx->bwmmask = GTC_BWMMASK_TCOVLP | GTC_BWMMASK_PLOGAP | GTC_BWMMASK_STOP;
	gtc_w32(ploam_ctx->bwmmask, upstr_gtc_bwmmask);

	/*@ GTC_DSIMASK_1 = 0x18C1, byte-exact with stock's fiber-less init.
	   ⛔ RXFUL (bit1, 0x0002) and RXOFL (bit2, 0x0004) DELETED by patch 710 — 4.5.0 unmasked
	   them and 7.5.1 does not. THREE INDEPENDENT CONFIRMATIONS, in increasing order of force:
	     1. MEASURED: stock 7.5.1 on this very spare, freshly booted and fiber-less, reads
	        GTC_DSIMASK_1 = 0x18C1 (port_scoping/stock_bench_baseline/stock_gtc_fiberless.txt).
	        Ours read 0x18C7. 43 of the other 48 GTC registers already matched byte-exact.
	     2. OUR OWN ISR IGNORES BOTH BITS. The gtc_ds handler's interrupt-status tests are RXDAT
	        (the primary's drain/ack) and GTCLSF|GTCLOF|DLOS|BERINTV|SF (the 0x98C0 poll
	        early-out, drv_onu_common.c, patch 999v); nothing tests DSISTAT RXFUL or RXOFL.
	        So unmasking them bought us interrupts with no handler — same class as the
	        patch-610 defect (4.5.0 unmasking SCE sources stock leaves masked).
	     3. The DSSTAT_1 status bits stay readable either way: gtc_ll_status_get and
	        gtc_alarm_get (drv_onu_gtc.c) POLL GTC_DSSTAT_1.RXOFL, independently of the mask,
	        so ds_ploam_overflow reporting is unaffected by this change.
	   ⚠ AND A RETRACTION WORTH KEEPING. Comparing against the LIVE ON-FIBER unit said stock's
	   mask is 0x98C1 and therefore that we were ALSO missing BERINTV (bit15, 0x8000). That was
	   mistake-pattern P3 — wrong baseline. Stock's fiber-less init leaves BERINTV clear; it is
	   unmasked later, once the PON is up. Note 0x98C1 is EXACTLY our ISR's interest set, which is
	   why the on-fiber value looks so tempting. Adding BERINTV here would have been a WRONG FIX.
	   ⇒ Do NOT add BERINTV to this init mask. If BER-interval interrupts are ever needed, they
	     belong wherever the PON brings the link up, not here.
	   NB RXOFL's overflow handling is live: gtc_ploam_rd returns -3 on DSSTAT_1.RXOFL unless its
	   4th argument, tm_ignore_ploam_rx_loss_enable (drv_onu_common.c drain loop, #149), is set. */
	ploam_ctx->dsimask = GTC_DSIMASK_1_RXDAT | GTC_DSIMASK_1_GTCLOF |
	    GTC_DSIMASK_1_GTCLSF | GTC_DSIMASK_1_DLOS |
	    GTC_DSIMASK_1_SF;

	gtc_w32(ploam_ctx->dsimask, downstr_gtc_dsimask_1);

	/* enable automatic dying gasp notification */
	memset(&dgasp, 0x00, sizeof(dgasp));
	dgasp.dying_gasp_enable = 1;	/* D65c rename: was dying_gasp_auto */
	/* gtc_dying_gasp_message_set(&dgasp); */

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_ploam_flush @0x54ea4, 128 B.
	   Two read-modify-writes of GTC_MTX_CTRL (gtc+0x128, base held as *(gtc) via
	   R_MIPS_HI16/LO16 `gtc` @0x54eac/0x54eb4 + `addiu $17,$17,0x128` @0x54ebc):
	   `ori $5,$2,0xf` @0x54ec8 SETS FLUSH|REPEAT (bits 3..0), then
	   `addiu $5,$zero,-0x10` + `and $5,$2,$5` @0x54ee4/0x54ee8 CLEARS the same 4 bits -
	   the flush pulse, in that order. Three `sb $zero` @0x54efc/0x54f04/0x54f14 then zero
	   .bss+0x2C8A2/+0x2C8A1/+0x2C8A0 (= tx_num, rx_num, tx_full - identified from their use
	   as the write index, read index and full latch in gtc_ploam_wr), and
	   `move $2,$zero; jr $ra` @0x54f18 returns 0. Ours emits `ins $2,$zero,0x0,0x4`
	   @0x4580c for the clear (same ~0xF mask) and zeroes the same three bytes in the same
	   order @0x45824/0x45830/0x4583c. */
int gtc_ploam_flush(void)
{
	/* PLOAMu transmit buffer - clear all pending messages (if any)
	   - GTC_MTX_CTRL.FLUSH = FLUSH (0b1) */
	gtc_w32_mask(0, GTC_MTX_CTRL_FLUSH | GTC_MTX_CTRL_REPEAT_MASK,
		     upstr_gtc_mtx_ctrl);

	gtc_w32_mask(GTC_MTX_CTRL_FLUSH | GTC_MTX_CTRL_REPEAT_MASK, 0,
		     upstr_gtc_mtx_ctrl);

	tx_num = 0;
	rx_num = 0;
	tx_full = 0;

	return 0;
}

union ploam_msg_u {
	struct ploam_msg msg;
	struct {
		uint32_t data0;
		uint32_t data1;
		uint32_t data2;
	} data;
};

	/*@ #FAITHFUL-PORT: oracle gtc_ploam_rd @0x54f88, 516 B (ours 408 B, -108).
	   Reads GTC_DSSTAT_1 (gtc+0x000) @0x54fb8, then GTC_MRX_1/2/3 (gtc+0x060/0x064/0x068,
	   `addiu $4,$4,0x60/0x64/0x68` @0x54ff4/0x55004/0x55014) into a stack triple, copies 12 B
	   to msg_curr, compares the three words against msg_prev to bump (@0x550fc `addiu $2,$2,1`)
	   or clear (@0x55108 `sb $zero,0($19)`) *ds_repeat_count, and accepts onu_id 0xFF
	   (`addiu $2,$zero,0xff` @0x55110) or == GTC_ID (gtc+0x06c, read @0x55144/0x55148) -> 0;
	   otherwise "PLOAM Read error: wrong ONU ID %x" and `addiu $2,$zero,-0x1` @0x55168.
	   The four divergences this header used to list are all closed: the 4th (`ignore_rx_loss`)
	   argument with its -3 overflow return, RXDAT tested before RXOFL, and the msg_curr NULL
	   guard by #149 (their notes are at each site below); the msg_prev write-back by 999zzzzw8
	   (W400 ONU-19) — the oracle never stores through msg_prev ($18, `move $18,$5` @0x54fb0):
	   every store in its 516 B is via $17 (msg_curr), $19 (repeat count), $2 (= $17+2) or $sp.
	   Its caller keeps the 128-entry ring at ploam_ctx+0x3A and passes &ring[oldprod] as
	   msg_prev, so the previous message is already in place and must not be touched. */
int gtc_ploam_rd(struct ploam_msg *msg_curr, struct ploam_msg *msg_prev,
		 uint8_t *ds_repeat_count, uint8_t ignore_rx_loss)
{
	uint32_t reg;
	union ploam_msg_u dest;
	union ploam_msg_u prev;

	/*
	   - onu_id     : GTC_MRX_1.ONUID
	   This value is equal to the assigned ONU ID or equal to the
	   broadcast ONU ID (0xFF), other messages are not accepted.
	   - msg_id : GTC_MRX_1.MESID
	   Identification code of the specific message.
	   All codes are accepted, no plausibility or error check is done.
	   - data[0]   : GTC_MRX_1.MB0
	   - data[1]   : GTC_MRX_1.MB1
	   - data[2]   : GTC_MRX_2.MB2
	   - data[3]   : GTC_MRX_2.MB3
	   - data[4]   : GTC_MRX_2.MB4
	   - data[5]   : GTC_MRX_2.MB5
	   - data[6]   : GTC_MRX_3.MB6
	   - data[7]   : GTC_MRX_3.MB7
	   - data[8]   : GTC_MRX_3.MB8
	   - data[9]   : GTC_MRX_3.MB9
	   Data value(s) that have been received, the contents format
	   depends on the message type. */
	/* while FIFO is not empty */
	reg = gtc_r32(downstr_gtc_dsstat_1);

	/*@ #FAITHFUL-PORT (#149): the oracle tests RXDAT **FIRST** (`andi $3,$2,0x1` @0x54fc0),
	   logs "PLOAM Rx - No data?! " at LEVEL 2 = ERR, and only then returns -2 (@0x54fdc).
	   Ours tested RXOFL first and returned -2 SILENTLY, which loses the one log line that
	   distinguishes "polled an empty FIFO" from "never polled". */
	if ((reg & GTC_DSSTAT_1_RXDAT) == 0) {
		/*@ #FAITHFUL-PORT(print level): `addiu $4,$zero,0x2` @0x54fcc, `jal onu_debug_print` @0x54fd0,
		   $LC2 in the delay slot — ERR, VISIBLE at the default onu_debug_lvl (2); ours had MSG, silent.
		   The oracle's only caller is onu_gtc_ds_ploam_handle (re_callees --callers: 1 site), and so is
		   ours since W1393 deleted gtc_ploam_receive with the never-dispatched gtc_func_tbl_dead450. */
		ONU_DEBUG_ERR("PLOAM Rx - No data?! ");
		return -2;
	}

	if (reg & GTC_DSSTAT_1_RXOFL) {
		ONU_DEBUG_ERR("PLOAM Rx - message lost");
		/*@ #FAITHFUL-PORT (#149): on overflow the oracle ABANDONS the message and returns
		   literal **-3** (@0x55038, in the delay slot of `bnez $20,0x54fec` @0x55034)
		   UNLESS its 4th argument is set. That argument is onu_control+0x2565E, which the
		   caller loads in the DELAY SLOT of its own `jal gtc_ploam_rd` (`lbu $7,0x565e($8)`
		   @0x1fd3c) and whose only writers are onu_test_mode_set @0x1edd0/@0x1ede4 — i.e.
		   the `ignore_ploam_rx_loss_enable` test-mode keyword. On -3 the caller then drains
		   the FIFO via gtc_ploam_rd_flush (`jal` @0x1fd5c).
		   ⚠ Our 4.5.0 code had NO 4th argument, so it always read the message on overflow:
		   -3 was unreachable and the companion FIFO drain never ran. Reading a message out
		   of an overflowed FIFO yields a frame whose predecessor was silently dropped, so
		   PLOAM sequencing (and the repeat counter below) can be silently wrong. */
		if (!ignore_rx_loss)
			return -3;
	}

	/* read PLOAMd */
	/* GTC_MRX_3 .. 1 */
	dest.data.data0 = gtc_r32(downstr_gtc_mrx_1);
	dest.data.data1 = gtc_r32(downstr_gtc_mrx_2);
	dest.data.data2 = gtc_r32(downstr_gtc_mrx_3);
	/*@ #FAITHFUL-PORT (#149): the oracle NULL-guards msg_curr (`bnez $17,0x55044` @0x55018,
	   skipping the 12-B copy); ours dereferenced it unconditionally. Latent rather than live
	   — our two callers both pass a real pointer — but the guard is free and the oracle has it. */
	if (msg_curr)
		*msg_curr = dest.msg;

	/* ONU_DEBUG_ERR("PLOAM Rx: message %d", msg_curr->msg_id); */

	/*@ #FAITHFUL-PORT(999zzzzw8), W400 ONU-19: msg_prev is READ ONLY, as in the oracle (no store
	   in [0x54f88,0x5518c) uses $18 = msg_prev as a base). The caller passes &ds_ring[oldprod],
	   the previous message itself (patch 991, #152). Until r547 this block ended in
	   `*msg_prev = dest.msg;` — right for the old 1-deep ds_msg_previous slot, and a message-loss
	   bug once the ring replaced it: in a FIFO drain of N messages, each read overwrote the
	   previous, still-unconsumed ring slot, so ploam_fsm saw only the last message, twice.
	   ⚠ The guard is on msg_prev while the body writes *ds_repeat_count too: independent
	   pointers, safe only because the one caller that passes NULL (drv_onu_gtc.c) passes NULL
	   for BOTH. */
	if (msg_prev && ds_repeat_count) {
		prev.msg = *msg_prev;

		if ((dest.data.data0 == prev.data.data0) &&
		    (dest.data.data1 == prev.data.data1) &&
		    (dest.data.data2 == prev.data.data2)) {
			/* ONU_DEBUG_MSG("PLOAM Rx: message %d - repeated",
			   msg_curr->msg_id); */
			*ds_repeat_count = *ds_repeat_count + 1;
		} else {
			*ds_repeat_count = 0;
		}
	}

#if defined(ONU_SIMULATION)
	/* clear fifo after read the last register */
	gtc_w32_mask(GTC_DSSTAT_1_RXDAT, 0, downstr_gtc_dsstat_1);
	gtc_w32_mask(GTC_DSISTAT_1_RXDAT, 0, downstr_gtc_dsistat_1);

	/* clear GTC_MRX_1 .. 3 registers */
	gtc_w32(0, downstr_gtc_mrx_1);
	gtc_w32(0, downstr_gtc_mrx_2);
	gtc_w32(0, downstr_gtc_mrx_3);
#endif

	/*@ #FAITHFUL-PORT(473 ploam rd onu id) — 999zzzzzzzzz88993, W589: 7.5.1 tests byte 0 of its STACK copy
	   (`lbu $17,0x24($sp)' @0x5510c; the ERR print re-reads it @0x55154), never msg_curr, which may be NULL here
	   (the copy above is guarded). */
	if ((dest.msg.onu_id == 0xFF) ||
	    (dest.msg.onu_id == gtc_r32(downstr_gtc_id))) {
		ONU_DEBUG_MSG("PLOAM RX - %08x %08x %08x",
			      dest.data.data0,
			      dest.data.data1,
			      dest.data.data2);
		return 0;
	}

	ONU_DEBUG_ERR("PLOAM Read error: wrong ONU ID %x", dest.msg.onu_id);

	return -1;
}

int gtc_ploam_wr(union ploam_up_msg *msg, uint8_t repeat_factor)
{
	int ret = 0;
	uint8_t i;

	if (msg == NULL) {
		if (rx_num == tx_num)
			ploam_tx_left = true;
		tx_full = 0;
		while (rx_num != tx_num) {
			ONU_DEBUG_MSG("PLOAM TX - %08x %08x %08x",
				      tx_fifo[rx_num].data[0],
				      tx_fifo[rx_num].data[1],
				      tx_fifo[rx_num].data[2]);
			gtc_w32(tx_fifo[rx_num].data[2], upstr_gtc_mtx_3);
			gtc_w32(tx_fifo[rx_num].data[1], upstr_gtc_mtx_2);
			gtc_w32(tx_fifo[rx_num].data[0], upstr_gtc_mtx_1);
			gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK,
				     tx_fifo[rx_num].repeat_factor,
				     upstr_gtc_mtx_ctrl);
			rx_num++;
			/*@ #FAITHFUL-PORT: oracle gtc_ploam_wr @0x5518c wraps the DRAIN index here,
			   not only on the enqueue side — @0x55290-0x552ac is
			   `addiu`/`andi 0xff`/`seb`/`bltz` -> `sb $zero`, i.e. increment, truncate to
			   8 bits, sign-extend, and zero it once it goes negative (>= 128).
			   ⚠ THIS IS AN OUT-OF-BOUNDS READ, not just a fidelity gap: `tx_fifo` is
			   MAX_PLOAM_TX_FIFO (128) x 16 B = 2048 B, and without the wrap rx_num walks
			   into 128..255, so the loop reads up to 2048 bytes PAST the array and writes
			   those words to GTC_MTX_1/2/3 — transmitting garbage upstream PLOAM messages.
			   The enqueue path below (i >= MAX_PLOAM_TX_FIFO -> 0) already had the wrap;
			   only the drain path was missing it.
			   Bounded honestly: it needs 128 QUEUED (not direct-sent) messages between
			   flushes, and gtc_ploam_flush resets rx_num. */
			if (rx_num >= MAX_PLOAM_TX_FIFO)
				rx_num = 0;
			if (gtc_r32(upstr_gtc_usistat) &
						      (GTC_USISTAT_TXFUL_INT)) {
				gtc_w32(GTC_USISTAT_TXFUL_INT,
					upstr_gtc_usistat);
				tx_full = 1;
				return 0;
			}
		}
		return 0;
	}

	if (tx_full || (rx_num != tx_num)) {
		i = tx_num;
		/* add to fifo & leave */
		tx_fifo[i].data[2] = msg->data[2];
		tx_fifo[i].data[1] = msg->data[1];
		tx_fifo[i].data[0] = msg->data[0];
		tx_fifo[i].repeat_factor = repeat_factor;
		i++;
		if (i >= MAX_PLOAM_TX_FIFO)
			i = 0;
		if (i == rx_num) {
			ONU_DEBUG_ERR("Can't send PLOAMu, TXFIFO full");
			ret = -1;
			goto err;
		}
		tx_num = i;
		return 0;
	}

	ONU_DEBUG_MSG("PLOAM TX - %08x %08x %08x",
		      msg->data[0],
		      msg->data[1],
		      msg->data[2]);
	gtc_w32(msg->data[2], upstr_gtc_mtx_3);
	gtc_w32(msg->data[1], upstr_gtc_mtx_2);
	gtc_w32(msg->data[0], upstr_gtc_mtx_1);
	gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK, repeat_factor,
		     upstr_gtc_mtx_ctrl);

	if (gtc_r32(upstr_gtc_usistat) & (GTC_USISTAT_TXFUL_INT)) {
		gtc_w32(GTC_USISTAT_TXFUL_INT, upstr_gtc_usistat);
		tx_full = 1;
		return 0;
	}

	return 0;

err:
	ONU_DEBUG_ERR("PLOAM TX(%d) - %08x %08x %08x", repeat_factor,
		      msg->data[0], msg->data[1], msg->data[2]);

	return ret;
}

/** Hand a message to the transmitter so that gtc_ploam_left() says when it has gone.

    An "empty" that is already pending belongs to an earlier message: it is dropped here, unless it is still needed to queue
    what waits in tx_fifo. Runs without sleeping on the drivers' CPU, so the interrupt's thread cannot come in between.
*/
int gtc_ploam_last_wr(union ploam_up_msg *msg)
{
	ploam_tx_left = false;
	if (!tx_full && rx_num == tx_num)
		gtc_w32(GTC_USISTAT_EMPTY_INT, upstr_gtc_usistat);

	return ploam_msg_send(NULL, msg, 1);
}

/** Has everything handed to the transmitter left its message buffer? */
bool gtc_ploam_left(void)
{
	return READ_ONCE(ploam_tx_left);
}

int gtc_no_message_set(union ploam_up_msg *msg)
{
	gtc_w32(msg->data[2], upstr_gtc_mtx_3);
	gtc_w32(msg->data[1], upstr_gtc_mtx_2);
	gtc_w32(msg->data[0], upstr_gtc_mtx_1);
	/*@ #FAITHFUL-999zzzzt3 (W325 salvage wave), CORRECTING 999zzzi's reading of the same instructions:
	   gtc_no_message_set @0x554f0..0x55510 does `addiu $3,$zero,-0x1008; and $2,$2,$3;
	   ori $5,$2,0x1000'. -0x1008 is 0xFFFFEFF8, which CLEARS bits 0..2 (REPEAT_MASK 0x7)
	   and bit 12 (NM_WR 0x1000) and KEEPS bit 3 (FLUSH 0x8). 999zzzi read the negative
	   immediate as ~0x1008 and cleared FLUSH while preserving REPEAT -- the opposite bit
	   set: stock arms a no-message PLOAMu with repeat factor 0 and leaves FLUSH as found;
	   ours kept whatever gtc_ploam_wr/gtc_ploam_repeat_set last programmed and cleared a
	   pending FLUSH. Verified by arithmetic on both immediates and by re-disassembly. */
	gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK | GTC_MTX_CTRL_NM_WR, GTC_MTX_CTRL_NM_WR,
		     upstr_gtc_mtx_ctrl);		/*@ @0x55500 -0x1008, @0x55510 ori 0x1000 */
	gtc_w32_mask(GTC_MTX_CTRL_NM_WR, 0, upstr_gtc_mtx_ctrl);

	return 0;
}

int gtc_dying_gasp_message_set(const struct gtc_dgasp_msg *msg)
{
	/*@ #FAITHFUL 999zzzi -- THREE separate corrections, all from
	   gtc_dying_gasp_message_set@0x5554c, whose caller passes
	   `param + 8` (= &dying_gasp_msg[0]) as its 1st arg and
	   `sltu $5,$zero,$5` (= dying_gasp_enable != 0) as its 2nd.

	   (a) THE BYTE OFFSETS ARE 8/4/0, NOT 2/1/0. The oracle loads at
	       +0x8/+0x4/+0x0 of the message and stores to mtx_3/mtx_2/mtx_1 in
	       that order (0x134, 0x130, 0x12c). We were reading bytes 2, 1, 0.
	   (b) THE WIDTH IS A BYTE, AND THAT IS A STOCK QUIRK WE REPRODUCE. The
	       oracle uses `lbu` here (0x55570 `lbu $5,0x8($17)`) while its own
	       sibling gtc_no_message_set@0x554c4 uses `lw` at the SAME 8/4/0
	       offsets. So the stride is a 32-bit word and dying-gasp writes only
	       one byte of each -- MTX_1.MB1, MTX_2.MB5, MTX_3.MB9, with the other
	       ten message bytes left at zero. The sibling is the control that
	       proves the decode: same offsets, different load width. A `uint8_t`
	       array element promotes exactly like the oracle's zero-extending
	       `lbu`, so the C below IS the property.
	   (c) mtx_ctrl: 0x555ac `addiu $3,$zero,-0x108` / `and` / `ori $5,$2,0x100`.
	       #FAITHFUL-999zzzzt3: -0x108 is 0xFFFFFEF8 -- it CLEARS REPEAT_MASK (bits 0..2) and DG_WR (bit 8)
	       and KEEPS FLUSH (bit 3). 999zzzi stated the opposite here ("clears FLUSH, not
	       REPEAT_MASK") and the code followed the statement; W325 salvage wave, 2026-09-15. */
	gtc_w32(msg->dying_gasp_msg[8], upstr_gtc_mtx_3);
	gtc_w32(msg->dying_gasp_msg[4], upstr_gtc_mtx_2);
	gtc_w32(msg->dying_gasp_msg[0], upstr_gtc_mtx_1);
	gtc_w32_mask(GTC_MTX_CTRL_REPEAT_MASK | GTC_MTX_CTRL_DG_WR, GTC_MTX_CTRL_DG_WR,
		     upstr_gtc_mtx_ctrl);		/*@ @0x555ac -0x108, @0x555bc ori 0x100 */
	/*@ #FAITHFUL-PORT(473 dgasp mtx clear) — 999zzzzzzzzz879, checked because W581 said otherwise: the
	   second RMW's mask is `addiu $5,$zero,-0x101' @0x555d0 / `and' @0x555dc, and -0x101 is 0xFFFFFEFF — it
	   clears DG_WR (bit 8) ONLY. (0xFFFFFEFE, "bits 8 and 0", would print as -0x102; W581's cross-region note
	   read the signed immediate as ~0x101.) Our bit-8-only clear is the oracle's; unchanged. */
	gtc_w32_mask(GTC_MTX_CTRL_DG_WR, 0, upstr_gtc_mtx_ctrl);

	/* D65c rename: was dying_gasp_auto. GTC_USCON.EN_DG_EN is the oracle's
	   mechanism too (0x555f8 `ori $5,$2,0x400` / 0x55614 `and` with ~0x400).
	   ⚠ The predicate is `!= 0`, not `== true`: the caller booleanises with
	   `sltu` before the `beqz`, so a userland dying_gasp_enable of 2 ENABLES
	   on stock and DISABLED on our old `== true`. */
	if (msg->dying_gasp_enable != 0)
		gtc_w32_mask(0, GTC_USCON_EN_DG_EN, upstr_gtc_uscon);
	else
		gtc_w32_mask(GTC_USCON_EN_DG_EN, 0, upstr_gtc_uscon);

	return 0;
}

/** Configure ONU ID. The value is checked against
    PLOAM_ID_VALUE_ASSIGNABLE define.
*/
int gtc_onu_id_set(const uint32_t onu_id)
{
	/*if (onu_id > PLOAM_ID_VALUE_ASSIGNABLE) {
	   ONU_DEBUG_ERR("invalid onu_id=0x%x", onu_id));
	   return -1;
	   } */

	ONU_DEBUG_MSG("onu_id = 0x%x", onu_id);

	/* onu_id
	   This variable defined the ONU's ID. The related hardware register
	   GTC_ID accepts an 8-bit value on bit positions 7:0. */
	gtc_w32(onu_id, downstr_gtc_id);

	return 0;
}

/** Hardware Programming Details
  - Return the index (tcont_idx) of the T-CONT that has been added
  - If the given value of alloc_id is larger than ONU_GPE_MAX_ALLOCATION_ID,
    an error code is
  - The index values tcont_idx of all configured T-CONTs shall be stored
    and made available to the OMCI software for further configuration of the
    GPE.
*/
	/*@ #FAITHFUL-PORT: oracle gtc_tcont_set @0x5568c, 172 B.
	   Writes GTC upstr_gtc_tcont[tcont_idx] (struct +0x158+4*idx, phys 0xBDC00158..
	   0xBDC001D4) with alloc_id | USED(bit12): `addiu $17,$17,0x56` @0x556e8 and
	   `sll $17,$17,0x2` @0x55710 build the word offset, `ori $5,$16,0x1000` @0x5571c
	   is the value (delay slot of the onu_register_write jal).  Bounds
	   `sltiu $2,$17,0x20` @0x556bc -> -1 @0x556dc, `sltiu $2,$16,0x1000` @0x556e0
	   -> -2 @0x55704, else 0 @0x55720.  No lock, no read-modify-write. */
int gtc_tcont_set(const uint32_t tcont_idx, const uint32_t alloc_id)
{
	ONU_DEBUG_MSG("set TCONT %d - alloc_id=0x%x\n",
		      tcont_idx, alloc_id);

	if (tcont_idx >= ONU_GPE_MAX_TCONT) {
		ONU_DEBUG_ERR("invalid TCONT index=0x%x", tcont_idx);
		return -1;
	}

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("invalid alloc_id=0x%x", alloc_id);
		return -2;
	}

	gtc_w32(alloc_id | GTC_TCONT_USED, upstr_gtc_tcont[tcont_idx]);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_tcont_alloc_id_add @0x55738, 244 B (ours 224 B --
	   codegen: the oracle recomputes (i+0x56)<<2 per iteration @0x557a8/0x557ac and
	   saves one more callee-saved reg).  Scans GTC +0x158+4*i, i<0x20 (bound @0x557a0),
	   for USED clear (`andi $2,$2,0x1000` @0x557b8, `beqz` @0x557bc), writes
	   `ori $5,$20,0x1000` @0x557dc, stores the index `sw $16,0x0($21)` @0x557e8, 0
	   @0x557f0.  -1 @0x55798 (`sltiu $2,$20,0x1000` @0x55774), -2 @0x55804 if full.
	   NOTE: zero relocations reference this symbol in the oracle -- it is uncalled. */
int gtc_tcont_alloc_id_add(const uint32_t alloc_id, uint32_t *tcont)
{
	int i;
	uint32_t val;

	ONU_DEBUG_MSG("add alloc_id=0x%x", alloc_id);

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("invalid alloc_id=0x%x", alloc_id);
		return -1;
	}

	for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
		val = gtc_r32(upstr_gtc_tcont[i]);
		if (val & GTC_TCONT_USED)
			continue;

		gtc_w32(alloc_id | GTC_TCONT_USED, upstr_gtc_tcont[i]);
		*tcont = i;
		return 0;
	}

	ONU_DEBUG_ERR("can't add alloc_id=0x%x", alloc_id);

	return -2;
}

	/*@ #FAITHFUL-PORT: oracle gtc_tcont_alloc_id_find @0x5582c, 128 B (ours 124 B,
	   one instruction of epilogue duplication).  Despite the name it returns the first
	   FREE slot: reads GTC +0x158+4*i for i<0x20 (`addiu $18,$zero,0x20` @0x55850),
	   tests `andi $2,$2,0x1000` @0x55868 and on bit12==0 (`beqz` @0x55870) stores
	   i&0xff as a word (`andi $3,$16,0xff` @0x5586c, `sw $3,0x0($19)` @0x55888) and
	   returns 0 @0x5588c; -1 @0x5587c when all 32 are USED.  The oracle emits no
	   debug print here either. */
int gtc_tcont_alloc_id_find(uint32_t *tcont)
{
	uint8_t i;
	uint32_t val;

	for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
		val = gtc_r32(upstr_gtc_tcont[i]);
		if (val & GTC_TCONT_USED)
			continue;

		*tcont = i;
		return 0;
	}

	return -1;
}

	/*@ #FAITHFUL-PORT: oracle gtc_tcont_alloc_id_remove @0x558ac, 240 B (ours 268 B:
	   our -2 path carries its own epilogue where the oracle shares one via `j`).
	   Skips slots with USED clear (`andi $3,$2,0x1000` @0x55924, `beqz` @0x55928),
	   compares `andi $2,$2,0xfff` @0x5592c with alloc_id (`bne` @0x55930), then undoes
	   the delay-slot i++ (`addiu $16,$16,-0x1` @0x55938) and writes the RAW alloc_id
	   back (`move $5,$20` @0x55944) -- clearing bit12, keeping [11:0].  Returns the
	   INDEX (`move $2,$16` @0x55954, j delay slot); -1 @0x55904, -2 @0x55978. */
int gtc_tcont_alloc_id_remove(const uint32_t alloc_id)
{
	int i;
	uint32_t val;

	ONU_DEBUG_MSG("remove alloc_id=0x%x", alloc_id);

	if (alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ERR("invalid alloc_id=0x%x", alloc_id);
		return -1;
	}
	for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
		val = gtc_r32(upstr_gtc_tcont[i]);
		if ((val & GTC_TCONT_USED) == 0)
			continue;
		if ((val & GTC_TCONT_ALLOCID_MASK) == alloc_id) {
			/* Reset only USED bit here */
			gtc_w32(alloc_id, upstr_gtc_tcont[i]);
			return i;
		}
	}
	ONU_DEBUG_ERR("can't remove alloc_id=0x%x", alloc_id);

	return -2;
}
	/*@ #FAITHFUL-PORT: oracle gtc_tcont_get @0x5599c, 108 B, instruction-for-instruction.
	   Reads GTC +0x158+4*idx (`addiu $4,$4,0x56` @0x559a4, `sll` @0x559a8) and splits
	   it: `andi $3,$2,0xfff` @0x559cc -> `sw $3,0x0($16)` (alloc_id, 32-bit) and
	   `ext $2,$2,0xc,0x1` @0x559d0 -> `sb $2,0x0($17)` (used, ONE byte, bit 12).
	   Re-reads *alloc_id for the trace (`lw $6,0x0($16)` @0x559dc) then returns 0
	   @0x559fc.  NOTE: the oracle has NO tcont_idx bounds check here -- idx >= 32
	   reads past the 32-word array; the guard belongs to the caller. */
int gtc_tcont_get(const uint32_t tcont_idx, uint32_t *alloc_id, bool *used)
{
	uint32_t val;
	val = gtc_r32(upstr_gtc_tcont[tcont_idx]);
	*alloc_id = val & GTC_TCONT_ALLOCID_MASK;
	*used = val & GTC_TCONT_USED;
	ONU_DEBUG_MSG("get alloc_id=0x%x", *alloc_id);
	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_tcont_delete @0x55a08, 128 B, instruction-identical.
	   Reads GTC +0x158+4*idx (`addiu $17,$16,0x56` @0x55a24, `sll` @0x55a28); if USED
	   is already clear (`andi $3,$2,0x1000` @0x55a38, `beqz` @0x55a3c) it returns -1
	   @0x55a6c WITHOUT writing.  Otherwise it writes back `andi $5,$2,0xfff` @0x55a44
	   -- bit12 cleared, alloc-id kept -- and returns 0 @0x55a68.  No tcont_idx bounds
	   check in the oracle either. */
int gtc_tcont_delete(const uint32_t tcont_idx)
{
	uint32_t val;

	val = gtc_r32(upstr_gtc_tcont[tcont_idx]);
	if ((val & GTC_TCONT_USED) == 0)
		return -1;
	gtc_w32(val & GTC_TCONT_ALLOCID_MASK, upstr_gtc_tcont[tcont_idx]);
	ONU_DEBUG_MSG("Delete alloc_id at TCONT 0x%x", tcont_idx);
	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_tcont_clean @0x55a88, 140 B (ours 124 B, codegen).
	   Unconditional read-modify-write of all 32 slots, GTC +0x158..+0x1D4, clearing
	   USED(bit12) only: the oracle masks with `addiu $19,$zero,-0x1001` (0xFFFFEFFF)
	   @0x55abc + `and $5,$2,$19` @0x55ae8 (write-jal delay slot), loop bound 0x20
	   @0x55ac0; ours uses `ins $2,$zero,0xc,0x1` and a pointer loop 0x158->0x1d8 --
	   same 32 addresses, same single bit.  void in both.  NOTE: uncalled in the
	   oracle (zero relocations name it). */
void gtc_tcont_clean(void)
{
	int i;
	ONU_DEBUG_MSG("Delete all AllocIDs");
	for (i = 0; i < ONU_GPE_MAX_TCONT; i++)
		gtc_w32_mask(GTC_TCONT_USED, 0, upstr_gtc_tcont[i]);
}
	/*@ #FAITHFUL-PORT: oracle gtc_random_delay_set @0x55b14, 92 B (ours 84 B).
	   Read-modify-write of GTC_RTIME_1 (gtc+0x100 = 0xBDC00100). The oracle clears
	   RANDEL with `lui $3,0xfe00 / ori $3,0xffff / and $2,$2,$3` @0x55b3c-0x55b44
	   (= AND ~0x01FF0000, i.e. a 9-bit field at bit 16), then ORs `sll $5,$17,0x10`
	   @0x55b48. GCC folds our identical mask into one `ins $2,$zero,0x10,0x9` -- same
	   bits, -8 B. Returns literal 0 (`move $2,$zero` @0x55b64). Neither build bounds
	   `delay` nor masks it before the shift; the ranging call site does
	   (`andi $4,$2,0xffff` @0x3f398 over onu_random_get(x,243) => value <= 242). */
int gtc_random_delay_set(const uint32_t delay)
{
	/*ONU_DEBUG_ERR("gtc_random_delay_set %x", delay); */
	gtc_w32_mask(GTC_RTIME_1_RANDEL_MASK,
		     delay << GTC_RTIME_1_RANDEL_OFFSET, upstr_gtc_rtime_1);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_random_delay_get @0x55b70, 40 B (ours 40 B).
	   Reads GTC_RTIME_1 (gtc+0x100 = 0xBDC00100) via onu_register_read (a0 set in the
	   jal delay slot, `addiu $4,$4,0x100` @0x55b84) and returns RANDEL with
	   `ext $2,$2,0x10,0x9` @0x55b8c -- a 9-bit field at bit 16, the exact inverse of
	   the mask gtc_random_delay_set clears. Ours emits the identical `ext` @0x463a0;
	   only the `addiu $sp` scheduling differs. */
uint32_t gtc_random_delay_get(void)
{
	return (gtc_r32(upstr_gtc_rtime_1) & GTC_RTIME_1_RANDEL_MASK) >>
	    GTC_RTIME_1_RANDEL_OFFSET;
}

/*@*
   Program the ranged (equalisation) delay into GTC_RTIME_2.

   7.5.1 ORACLE: gtc_ranged_delay_set @0x55B98 is the whole function -
      lui/lw  gtc ; addiu $4, $2, 0x104 ; move $5, $4 ; jal onu_register_write
   i.e. a bare register write to gtc+0x104 and `return 0`. Note the oracle
   clobbers a1 with `move $5,$4`, so callers that pass a second argument have it
   ignored - do not be misled into thinking it takes two.

   DIVERGENCE FIXED (spec PLOAM-5): the 4.5.0 code additionally called
   optic_ll_tx_laserdelay_set(delay & 3) here. In 7.5.1 the laser bit-delay is
   programmed ONLY inside gtc_delay_adjust(), and as
   (ranged_delay & 3) + (size_fifo & 3) - not (delay & 3). Setting it here both
   used the wrong value and pre-empted the correct write.
*/
int gtc_ranged_delay_set(const uint32_t delay)
{
	gtc_w32(delay, upstr_gtc_rtime_2);
	return 0;
}

uint32_t gtc_ranged_delay_get(void)
{
	return gtc_r32(upstr_gtc_rtime_2);
}

uint8_t gtc_psync_delay_get(void)
{
	return (uint8_t)(gtc_r32(downstr_gtc_dsdelstat) &
						GTC_DSDELSTAT_PSDEL_MASK);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ranged_delay_enable @0x55bfc, 108 B (ours 116 B).
	   Read-modify-write of GTC_RTIME_1 bit 28 = USE_PRE (gtc+0x100 = 0xBDC00100), and
	   the polarity is INVERTED on purpose: `bnez $4` @0x55c10 sends enable!=0 to the
	   CLEAR arm (`lui $5,0xefff / ori $5,0xffff / and` @0x55c40-0x55c50 = AND
	   0xEFFFFFFF) while enable==0 falls through to the SET arm (`lui $5,0x1000 /
	   or $5,$2,$5` @0x55c20/0x55c2c = OR 0x10000000). Ours clears with one
	   `ins $2,$zero,0x1c,0x1` and duplicates the epilogue the oracle shares via
	   `j 0x55c58` @0x55c30 -- hence +8 B. One exit, literal 0 (`move $2,$zero`). */
int gtc_ranged_delay_enable(const uint32_t enable)
{
	/*ONU_DEBUG_ERR("gtc_ranged_delay_enable %d", enable); */
	if (!enable)
		gtc_w32_mask(0, GTC_RTIME_1_USE_PRE, upstr_gtc_rtime_1);
	else
		gtc_w32_mask(GTC_RTIME_1_USE_PRE, 0, upstr_gtc_rtime_1);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_ranged_delay_is_enable @0x55c68, 48 B (ours 44 B).
	   Reads GTC_RTIME_1 (gtc+0x100 = 0xBDC00100) and returns the INVERSE of bit 28
	   (USE_PRE): `srl $2,$2,0x1c / xori $2,$2,0x1 / andi $2,$2,0x1` @0x55c84-0x55c8c.
	   Ours is `ext $2,$2,0x1c,0x1 / xori $2,$2,0x1` @0x464a0-0x464a4 -- the `ext`
	   already zeroes the upper bits, so the oracle's trailing `andi` is redundant and
	   the two return the identical 0/1; that one instruction is the whole -4 B. */
int gtc_ranged_delay_is_enable(void)
{
	return gtc_r32(upstr_gtc_rtime_1) & GTC_RTIME_1_USE_PRE ? false : true;
}

	/*@ #FAITHFUL-PORT: oracle gtc_preassigned_delay_set @0x55c98, 104 B (ours 104 B).
	   Bound check first: `lui $2,0x1 / sltu $2,$4,$2 / beqz` @0x55c98-0x55cb0 rejects
	   delay >= 0x10000 with LITERAL -1 (`addiu $2,$zero,-0x1` @0x55ce8) -- NOT -5, so
	   ONU751_VALUE_RANGE_ERR does not apply here. Then read-modify-write of PADEL =
	   GTC_RTIME_1[15:0] (gtc+0x100 = 0xBDC00100): `lui $3,0xffff / and $2,$2,$3`
	   @0x55ccc-0x55cd0 then `or $5,$2,$16` @0x55cd4. Ours folds the mask into
	   `ins $2,$zero,0x0,0x10` and returns 0 via `move $2,$zero` @0x55ce4. */
int gtc_preassigned_delay_set(const uint32_t delay)
{
	if (delay > GTC_RTIME_1_PADEL_MASK)
		return -1;

	/*ONU_DEBUG_ERR("gtc_preassigned_delay_set %x", delay); */
	gtc_w32_mask(GTC_RTIME_1_PADEL_MASK, delay, upstr_gtc_rtime_1);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_preassigned_delay_get @0x55d00, 40 B (ours 40 B).
	   Reads GTC_RTIME_1 (gtc+0x100 = 0xBDC00100; a0 set in the jal delay slot,
	   `addiu $4,$4,0x100` @0x55d14) and returns PADEL = bits [15:0] via
	   `andi $2,$2,0xffff` @0x55d1c. Ours is byte-identical (`andi $2,$2,0xffff`
	   @0x46534) and is the exact read-back of the field gtc_preassigned_delay_set
	   clears with AND 0xFFFF0000 @0x55cd0. */
uint32_t gtc_preassigned_delay_get(void)
{
	return gtc_r32(upstr_gtc_rtime_1) & GTC_RTIME_1_PADEL_MASK;
}

	/*@ #FAITHFUL-PORT: the oracle INLINES this into gtc_upstream_header_create @0x55d50 -
	   the loop at 0x55e5c..0x55ea8. It is this function beyond doubt: the inlined body still
	   calls onu_debug_print with .rodata.str1.4+0x15e48 = "gtc_buffer_bit_set bit_start %d,
	   bit_length %d, bit_pos %d" (@0x55e40 HI16/$LC23, call @0x55e54), args (0, t1_bits, 0).
	   The loop is ours instruction-for-instruction: `lbu $7,0x0($4); or $7,$8,$7;
	   sb $7,0x0($4)` @0x55e70/0x55e74/0x55e84 = buf[byte_pos] |= mask; `xori $5,$8,0x1;
	   sltiu $5,$5,0x1; addu $3,$3,$5` @0x55e7c-0x55e88 = byte_pos += (mask == 1);
	   `andi $6,$2,0x7` + `sllv $6,$9,$6` ($9 = 1 @0x55e6c) @0x55e9c/0x55ea8 =
	   mask = 1 << (bit_pos & 7); loop bound `sltu $5,$5,$16` @0x55ea0 = i < bit_length.
	   Ours is inlined the same way (loop at 0x46708..0x46720, same lbu/or/sb + sllv + sltu),
	   so "absent from the oracle symtab" is inlining, not absence. */
STATIC void gtc_buffer_bit_set(uint8_t *buf, const uint32_t bit_start,
			       const uint32_t bit_length)
{
	uint32_t byte_pos = bit_start / 8;
	uint32_t bit_pos = bit_start % 8;
	uint8_t i, mask = 1 << (bit_pos % 8);

	ONU_DEBUG_MSG("gtc_buffer_bit_set bit_start %d, "
		      "bit_length %d, bit_pos %d",
		      bit_start, bit_length, bit_pos);

	for (i = 0; i < bit_length; i++) {
		buf[byte_pos] |= mask;
		bit_pos++;
		mask = 1 << (bit_pos % 8);
		if (mask == 0x01)
			byte_pos++;
	}
}

	/*@ #FAITHFUL-PORT: the oracle keeps this as a NAME-STRIPPED local static at 0x54d70,
	   244 B (0x54d70..0x54e64); it is this function beyond doubt because it prints
	   .rodata.str1.4+0x15b04 = "gtc_buffer_value_set - Invalid start position" (HI16 $LC0
	   @0x54dbc, level 2 via `addiu $4,$zero,0x2` @0x54dc0, gated on `andi $20,$5,0x7`
	   @0x54d7c + `beqz $20` @0x54db4) and +0x15b34 = the 6-arg "gtc_buffer_value_set
	   bit_start %d, byte_pos %d, bit_pos %d, byte_len %d, repeat %d, val0 %d".
	   Arithmetic matches ours exactly: byte_pos = bit_start>>3 (`srl $19,$5,0x3` @0x54dac),
	   byte_len = bit_len>>3 (`srl $21,$2,0x3` @0x54db0), repeat = bit_len/val_len
	   (`divu $zero,$2,$7` @0x54d80 + `mflo $17` @0x54db8), with bit_len as the 5th argument
	   at 0x50($sp) (`lw $2,0x50($sp)` @0x54d74). `sltiu $2,$17,0x2` @0x54df8 splits:
	   repeat > 1 tail-calls memset(buf+byte_pos, value[0], repeat) @0x54e2c, otherwise
	   tail-calls memcpy(buf+byte_pos, value, byte_len) @0x54e5c.
	   Both oracle call sites are (buf, bit_start, value, val_len, bit_len): @0x55ecc with
	   ($7 = 8, stack 0x10 = t3_bits) and @0x55ef0 with ($7 = 0x18, stack 0x10 = 0x18). */
STATIC void gtc_buffer_value_set(uint8_t *buf, const uint32_t bit_start,
				 const uint8_t *value, const uint32_t val_len,
				 const uint32_t bit_len)
{
	uint32_t byte_pos = bit_start / 8;
	uint32_t bit_pos = bit_start % 8;
	uint32_t byte_len = bit_len / 8;
	uint32_t repeat = bit_len / val_len;

	if (bit_pos)
		ONU_DEBUG_ERR("gtc_buffer_value_set - Invalid start position");

	ONU_DEBUG_MSG("gtc_buffer_value_set bit_start %d, byte_pos %d, "
		      "bit_pos %d, byte_len %d, repeat %d, val0 %d",
		      bit_start, byte_pos, bit_pos, byte_len, repeat, value[0]);

	if (repeat > 1)
		memset(&buf[byte_pos], value[0], repeat);
	else
		memcpy(&buf[byte_pos], &value[0], byte_len);
}

	/*@ #FAITHFUL-PORT: oracle gtc_upstream_header_len_get @0x55d28, 40 B (ours 40 B).
	   Reads GTC_USHDL (gtc+0x118 = 0xBDC00118; `addiu $4,$4,0x118` @0x55d3c in the jal
	   delay slot) and returns `andi $2,$2,0xff` @0x55d44 -- the header length in BYTES,
	   i.e. the read-back of the `srl $5,$20,0x3` (pos/8) that
	   gtc_upstream_header_create writes to the same offset @0x55f30-0x55f38.
	   NOTE our GTC_USHDL_LEN_MASK is 0x1FF, but the uint8_t return truncates first so
	   we emit the oracle's exact `andi 0xff` @0x4655c; widening the return type would
	   make this DIVERGE. */
uint8_t gtc_upstream_header_len_get(void)
{
	/* FIXME: A21 has other mask (>uint8!) */
	return (uint8_t)((gtc_r32(upstr_gtc_ushdl) & GTC_USHDL_LEN_MASK) >>
							GTC_USHDL_LEN_OFFSET);
}

	/*@ #FAITHFUL-PORT: oracle gtc_upstream_header_create @0x55d50, 528 B (ours 524 B).
	   Args a0..a3 = guard/t1/t2/t3 bits, 5th = t3_pattern (oracle `lw $2,0xd8($sp)`
	   @0x55d5c on a -0xc8 frame), 6th = delimiter (`lw $17,0xdc($sp)` @0x55d58).
	   Sum guard+t1+t2+t3 @0x55dc8-0x55dd0; sum==0 -> print + LITERAL -1
	   (`addiu $2,$zero,-0x1` @0x55df4, in the `j 0x55f40` delay slot). Overflow test is
	   `addiu $2,$2,0x18 / sltiu $2,$2,0x401` @0x55dd8/0x55df8 (i.e. sum+24 > 1024) and
	   the override is `addiu $19,$zero,0x3e8` minus t2,t1,guard @0x55e04-0x55e10 --
	   GCC pre-folded 1024-24 = 1000, so our `1024 - guard - t1 - t2 - 24` is the same
	   expression. Then memset(header,0,0x80) @0x55e30-0x55e34 = 32 words.
	   Bit layout, in order: pos starts at 0 (`move $20,$zero` @0x55e3c) so guard_bits
	   are NOT advanced over -- the commented-out BufferBitClear is correct; the
	   gtc_buffer_bit_set loop is INLINED @0x55e6c-0x55ea8 (byte_pos++ exactly when
	   1<<((i+1)&7) == 1, counter truncated `andi $5,$2,0xff` @0x55e94 => uint8_t i);
	   pos += t2 unconditionally @0x55eb0; then gtc_buffer_value_set(header, pos,
	   &t3_pattern, val_len=8, bit_len=t3_override) @0x55ecc with a3=8 in the delay
	   slot @0x55ed0; then (header, pos, delimiter, 24, 24) @0x55ef0 => repeat=1 =>
	   memcpy of exactly 3 bytes; pos += 24 @0x55f00.
	   Commit sequence, 3 writes only, no read-back: 0 -> GTC_USHDRC_AD (gtc+0x11c,
	   `addiu $4,$4,0x11c` @0x55f08, a1=0 @0x55efc); 32 x header[i] -> GTC_USHDRC_WD
	   (gtc+0x120 @0x55f20, loop 0x55f10-0x55f24 bounded by sp+0xa8 = header+0x80);
	   pos>>3 -> GTC_USHDL (gtc+0x118, `srl $5,$20,0x3` @0x55f30). Returns 0 @0x55f3c.
	   The -4 B is frame layout only: the oracle spills t3_pattern to a local at
	   sp+0xa8 (`sb $2,0xa8($sp)` @0x55dc4) and reuses that address as the write-loop
	   terminator, while ours passes the incoming arg slot sp+0xd3 @0x4674c.
	   The oracle's gtc_buffer_value_set is a NAME-STRIPPED static at 0x54d70..0x54e64
	   (244 B; llvm-objdump labels it gpearb_dump+0x334 because 0x54a3c+820 = 0x54d70)
	   -- ours @0x456d0 is faithful to it including the level-2 "Invalid start
	   position" print and the repeat<2 ? memcpy : memset split @0x54df8. */
int gtc_upstream_header_create(const uint32_t guard_bits,
			       const uint32_t t1_bits,
			       const uint32_t t2_bits,
			       const uint32_t t3_bits,
			       const uint8_t t3_pattern,
			       const uint8_t delimiter[3])
{
	uint32_t i, pos = 0;
	uint32_t header[32];
	uint32_t t3_bits_override = t3_bits;

	ONU_DEBUG_MSG("gtc_upstream_header_create using guard_bits=%d, "
		      "t1_bits=%d, t2_bits=%d, t3_bits=%d, "
		      "t3_pattern=0x%08x, delimiter=%02x %02x %02x",
		      guard_bits,
		      t1_bits, t2_bits, t3_bits,
		      t3_pattern, delimiter[0], delimiter[1], delimiter[2]);

	if (guard_bits + t1_bits + t2_bits + t3_bits == 0) {
		ONU_DEBUG_MSG("GTC_UpstreamHeaderCreate - Invalid parameter");
		return -1;
	}

	if (guard_bits + t1_bits + t2_bits + t3_bits + 24 > 1024) {
		t3_bits_override = 1024 - guard_bits - t1_bits - t2_bits - 24;
		ONU_DEBUG_MSG("GTC_UpstreamHeaderCreate - set t3 bits to %d",
							      t3_bits_override);
	}

	memset(&header[0], 0x00, sizeof(header));

	/* BufferBitClear(header, pos, guard_bits);
	pos += guard_bits; */
	if (t1_bits) {
		gtc_buffer_bit_set((uint8_t *)&header[0], pos, t1_bits);
		pos += t1_bits;
	}
	if (t2_bits) {
		/*BufferBitClear(header, pos, t2_bits); */
		pos += t2_bits;
	}
	if (t3_bits_override) {
		gtc_buffer_value_set((uint8_t *)&header[0], pos, &t3_pattern,
				     8, t3_bits_override);
		pos += t3_bits_override;
	}
	gtc_buffer_value_set((uint8_t *)&header[0], pos, delimiter, 24, 24);
	pos += 24;

	gtc_w32(0, upstr_gtc_ushdrc_ad);
	for (i = 0; i < 32; i++)
		gtc_w32(header[i], upstr_gtc_ushdrc_wd);

	/* FIXME: different mask for A21! */
	gtc_w32(pos / 8, upstr_gtc_ushdl);

	return 0;
}

/*@*
   Program GTC_START_OFFSET and echo the applied value back to the caller.

   7.5.1 ORACLE: gtc_offset_set @0x55F60 is the whole function -
      lui/lw gtc ; andi $16, $4, 0xffff ; addiu $4, $2, 0x14c
      jal onu_register_write ; sh $16, 0($17)
   i.e. two parameters: the already-computed offset IN BYTES, and a uint16_t* that
   receives it. The callee performs NO arithmetic and NO clamping.

   DIVERGENCE FIXED (spec PLOAM-6a): the 4.5.0 callee took (hdrlength_in_bits,
   sstart_min, out), derived the byte count itself, and then SUBTRACTED sstart_min
   whenever it was not the 0xFFFF sentinel. The oracle does no such subtraction -
   all six of its call sites (0x6A34C, 0x6A8F8, 0x6A92C, 0x6AC1C, 0x6AD70,
   0x6B120) pass (guard+t1+t2+t3+0x30)>>3 straight through - and gtc+0x14C has
   only three references in the whole oracle: this write plus two reads
   (gtc_onu_resp_time_ds_bit_get @0x56BCC, gtc_dump @0x57E74).

   Why that mattered: ploam_ctx->sstart_min starts at 0xFFFF but is LOWERED at
   drv_onu_gtc.c:1034 from upstr_gtc_frm_range as soon as an OLT sends bandwidth
   maps. So the subtraction was dormant on the bench and would have silently
   displaced START_OFFSET the moment fiber was attached.

   NOT a divergence, do not "fix" it: the caller-side "+0x30 then >>3" is
   algebraically identical to 4.5.0's "+24 bits then /8 + 3", because
   floor(x/8) + 3 == floor((x + 24)/8) for all x.

   \param offset      Start offset in BYTES, computed by the caller
   \param offset_curr Receives the applied offset
*/
void gtc_offset_set(const uint32_t offset, uint16_t *offset_curr)
{
	uint16_t val = (uint16_t)(offset & 0xFFFF);

	gtc_w32(val, upstr_gtc_start_offset);
	*offset_curr = val;
}

/*@ #FAITHFUL-PORT (patch 999n, #158): ORACLE gtc_tx_control @0x56E3C, 192 B. REPLACES our
   4.5.0 gtc_tx_enable, which had no second parameter. The rename is not cosmetic — read on.

   🔴🔴 #158 AS RECORDED WAS WRONG IN BOTH OF ITS CLAIMS, AND THE TRANSITIVE-COMPARISON RULE
   IS WHY. The task said our disable arm (a) MISSES `rtime_1 &= ~GTC_RTIME_1_O5` and (b) ADDS
   a `gtc_ploam_request_only_enable(true)` the oracle only performs on the ENABLE arm. Acting
   on that would have inserted a redundant register write AND deleted a correct one. What the
   binary actually says:

       gtc_ploam_request_only_enable @0x56DF4, 72 B:
           beqz $4, 0x56E04            ; a0 == 0 ?
           j    0x54E64                ; a0 != 0 -> TAIL CALL to the anon
           ...0x56E04: rtime_1 |= 0x20000000
       anon @0x54E64, 60 B:
           rtime_1 &= 0xDFFFFFFF       ; == ~GTC_RTIME_1_O5

   ⇒ `gtc_ploam_request_only_enable(TRUE)` **IS** the `rtime_1 &= ~O5` clear. The oracle's
   disable arm calls the anon DIRECTLY (@0x56EB0) and ours reached the identical register
   write through the named wrapper. Same store, same register, same value. Claim (a) is the
   write we already had; claim (b) is that same write mistaken for an extra.
   ⭐ This is CLAUDE.md's documented trap running in the opposite direction: patch 1000 once
   deleted a call because the oracle's callee set "didn't have it" when the oracle's callee
   made it itself. Here a call was nearly ADDED for the mirror-image reason. A callee set has
   to be compared TRANSITIVELY in BOTH directions.
   ⭐ What made it decidable in one step: gtc_ploam_request_only_enable has EXACTLY ONE
   R_MIPS_26 caller in the entire module — gtc_tx_control's enable arm. Any other site of
   ours that calls it is therefore standing in for this function's internals, never for an
   oracle call of its own.

   ✅ SO WHAT WAS THE REAL DEFECT? Two, neither of them in #158's text, and both created by
   the two-call spelling this patch removes:
     1. fsm_o2 called gtc_ploam_request_only_enable(true) BEFORE gtc_tx_enable(true). The
        oracle sets USEN FIRST and forwards a1 SECOND (@0x56E84 then @0x56E8C). Two different
        registers in the opposite order.
     2. fsm_o3 (drv_onu_ploam.c, the gtc_delay_adjust/@0x6AC30 site) called gtc_tx_enable(true)
        and NOTHING ELSE, while the oracle does gtc_tx_control(1, **1**) @0x6AC3C. The
        request-only forward was simply absent, so that path allowed FULL upstream where stock
        allows PLOAM requests only — wire-visible, and the same class of defect patch 998
        fixed at the POPUP site.
   Both are omissions a two-call idiom invites and a two-ARGUMENT function makes impossible.
   That is the reason for converting all 15 call sites rather than patching the two.

   THE BODY, from the instruction stream:
       enable != 0:  @0x56E64 debug "TxEnable - on"
                     @0x56E84 uscon |= 0x1                 (`ori $5,$2,0x1`)
                     @0x56E8C gtc_ploam_request_only_enable(ploam_request_only)
       enable == 0:  @0x56EA8 debug "TxEnable - off"
                     @0x56EB0 anon() == rtime_1 &= ~O5
                     @0x56EB8 onu_udelay(1000)             (`addiu $4,$zero,0x3e8`)
                     @0x56EDC uscon &= ~0x1
   ⚠ THE USEN CLEAR IS ~0x1, NOT ~0x2. `addiu $5,$zero,-0x2` @0x56ED4 is 0xFFFFFFFE. Reading
   that immediate off the neighbouring GTC_USCON_IND0 label (bit 1) inverts the finding — it
   is the literal that matters, not the field name next to it.
   ⚠ Returns literal 0 on both arms (`move $2,$zero` @0x56EF0); there is no error path.
   ⚠ The disable arm IGNORES ploam_request_only (`beqz $4,0x56E9C` @0x56E48 skips the
   forward). Every oracle disable site nevertheless passes 1, and so do ours — matching the
   call shape costs nothing and keeps the sites diffable against the binary. */
/*@ the laser driver lives in mod_optic; mod_onu already imports this symbol (verified in the
   symtab -- it is the ONE optic call our ploam layer already makes). It returns the backend's status
   (#FAITHFUL-PORT(473 tx enable status), 999zzzzzzzzz86 / mod_optic 999zzzzzzzzzzl5). */
extern int optic_tx_enable(bool enable);

/*@* Drive the transmit optic. Oracle gtc_tx_control_optic @0x55ff8 (52 B) -- see the header
    for the instruction-level decode. Normalises to exactly 0/1 and always returns 0. */
int gtc_tx_control_optic(const uint32_t enable)
{
	/* ⚠ NORMALISED, not forwarded: the oracle's enable arm puts `addiu $4,$zero,1` in the
	   jal delay slot, so a caller passing 2 still reaches optic_tx_enable(1). Reproduce
	   that rather than passing `enable` through -- the values are not observably different
	   for a bool caller today, but the oracle's contract is 0/1 and the ONE caller that
	   matters may not stay a bool. */ /*@ #106 */
	/*@ W538 E4: 7.5.1 DISCARDS the import's status here and returns 0 (only the PSM handlers test it). */
	(void)optic_tx_enable(enable ? true : false);
	return 0;
}

int gtc_tx_control(const uint32_t enable, const uint32_t ploam_request_only)
{
	ONU_DEBUG_MSG("TxEnable - %s", enable ? "on" : "off");

	if (enable) {
		gtc_w32_mask(0, GTC_USCON_USEN_RUN, upstr_gtc_uscon);
		gtc_ploam_request_only_enable(ploam_request_only);
	} else {
		/*@ the oracle's anon @0x54E64, reached here through the wrapper whose
		   enable arm tail-calls it -- see the transitive note above */
		gtc_ploam_request_only_enable(true);
		onu_udelay(1000);
		gtc_w32_mask(GTC_USCON_USEN_RUN, 0, upstr_gtc_uscon);
	}

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_tx_is_enable @0x5602c, 40 B (ours 40 B).
	   Reads GTC_USCON (0xBDC00114 — a0 built in the jal DELAY SLOT, `addiu $4,$4,0x114`
	   @0x56040) and returns bit 0 = USEN via `andi $2,$2,0x1` @0x56048: no ext, no compare,
	   so the raw bit IS the boolean. Ours: identical `andi $2,$2,0x1` @0x468b0.
	   Note this is the same +0x114 word gtc_dozing_is_enable samples at bit 9. */
int gtc_tx_is_enable(void)
{
	return gtc_r32(upstr_gtc_uscon) & GTC_USCON_USEN_RUN ? true : false;
}

	/*@ #FAITHFUL-PORT: oracle gtc_dozing_enable @0x56054, 100 B (ours 112 B).
	   Read-modify-write of GTC_USCON (0xBDC00114) bit 9 = DOZE_EN (0x200). Enable path
	   `ori $5,$2,0x200` @0x56078; disable path ANDs with 0xFFFFFDFF
	   (`addiu $5,$zero,-0x201` @0x56094 + `and $5,$2,$5` @0x560a0) = clears bit 9 ONLY.
	   Always returns 0 (`move $2,$zero` @0x560ac). Ours emits `ins $2,$zero,0x9,0x1`
	   @0x46908 — the identical single-bit clear — and duplicates the epilogue instead of
	   the oracle's `j 0x560a8` merge @0x56084, which is the whole +12 B. */
int gtc_dozing_enable(const uint32_t enable)
{
	if (enable)
		gtc_w32_mask(0, GTC_USCON_DOZE_EN, upstr_gtc_uscon);
	else
		gtc_w32_mask(GTC_USCON_DOZE_EN, 0, upstr_gtc_uscon);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_dozing_is_enable @0x560b8, 40 B (ours 40 B, same
	   instruction sequence). Reads GTC_USCON (0xBDC00114 — a0 built in the jal DELAY SLOT,
	   `addiu $4,$4,0x114` @0x560cc) and returns bit 9 via `ext $2,$2,0x9,0x1` @0x560d4,
	   i.e. pos 9 / size 1 = DOZE_EN normalised to 0/1, NOT the raw 0x200 mask.
	   Ours: identical `ext $2,$2,0x9,0x1` @0x46948. */
int gtc_dozing_is_enable(void)
{
	return gtc_r32(upstr_gtc_uscon) & GTC_USCON_DOZE_EN ? true : false;
}

/** Hardware Programming Details
     This function reads only the downstream GEM port configuration.
     Upstream GEM ports are handled by the GPE_GemPortIdGet function.

     To read the GEM port ID downstream hardware table, the following
     hardware registers are used:
     - GTC_RXPID_ADDR.ADDR  = gem_port_id / 8, selects the internal memory
			      address
     - GTC_RXPID_ADDR.WRITE = RD, we need read access
     - GTC_RXPID_RD.FT_x    = NORM, it's a normal Ethernet payload path or
                              OMCI, it's an OMCI path
     - GTC_RXPID_RD.CR_x    = NO, it's not encrypted or
                              YES, it's encrypted
     - GTC_RXPID_RD.VAL_x   = NO, it's disabled or
                              YES, it's enabled
       x = gem_port_id mod 8
*/
	/*@ #FAITHFUL-PORT: oracle gtc_port_id_get @0x560e0, 164 B.
	   Writes group = port_id>>3 to GTC+0x054 (RXPID_ADDR) then reads GTC+0x05c
	   (RXPID_RD); oracle 0x56108 `srl $5,$4,0x3`, 0x56120 jal onu_register_write
	   with a0 = gtc+0x54. Per-Port-ID nibble at shift (port_id&7)*4 (0x560f0 andi
	   0x7 + 0x56110 sll 0x2): bit3 (0x56134 `addiu $3,$zero,0x8`) -> *valid,
	   bit2 (0x56138 `addiu $4,$zero,0x4`) -> *decryption_en. Bound 0x1000 @0x560e8;
	   returns literal -1 @0x56164, 0 @0x56158. Oracle emits NO error message here
	   (relocs over [0x560e0,0x56184) contain no onu_debug_print) - ours matches.
	   #FAITHFUL-DEVIATION(pon shared load sweep) — DEVIATIONS §B: while the shared-fibre sweep holds rows open, the
	   row is read as if it did not (onu_pon_load_pid_read drops the nibbles the sweep opened), so a caller never sees
	   another home's Port-ID as ours; the sweep is not interrupted for a read. Never run: the value is the RAM's. */
int gtc_port_id_get(const uint16_t port_id, uint32_t *valid,
		    uint32_t *decryption_en)
{
	int ret = 0;
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID)
		return -1;

	gtc_w32(group, downstr_gtc_rxpid_addr);
	gtc_rxpid_rd = onu_pon_load_pid_read(group, gtc_r32(downstr_gtc_rxpid_rd));

	*valid = (gtc_rxpid_rd & (GTC_RXPID_WR_VAL_0_YES << idx)) ?
								true : false;

	*decryption_en = (gtc_rxpid_rd & (GTC_RXPID_WR_CR_0_YES << idx)) ?
								true : false;

	return ret;
}

	/*@ #FAITHFUL-PORT: oracle gtc_port_id_enable @0x56184, 260 B.
	   VAL bit = 0x8 << (port_id&7)*4 (0x56208 `addiu $5,$zero,0x8`, 0x56214 sllv).
	   Sequence: group -> GTC+0x054; spin on GTC+0x030 (DSTEST_2) & 0x2 (0x561e4-
	   0x561f4 `andi $2,$2,0x2` / `beqz`); read GTC+0x05c; OR when act==1 (0x56210
	   `bne $18,$3` with $3=1, OR at 0x5621c) else `nor`+`and` (0x56220/0x56224);
	   write GTC+0x058; strobe group|0x200 -> GTC+0x054 (0x56238 `ori $5,$17,0x200`);
	   re-write group; spin on GTC+0x030 & 0x2 again. Returns 0 in the branch DELAY
	   SLOT @0x56268; literal -1 @0x561c8 after ONU_DEBUG_ERR level 2 with
	   'invalid Port-ID=0x%x' ($LC24 = .rodata.str1.4+0x15e84). No lock taken. */
/*@* Bounded wait for GTC_DSTEST_2's ready bit — the helper both
    #FAITHFUL-DEVIATION(port_id_enable bound) sites use. Returns 0 ready, -1 timeout.
    ⚠ The limit is the ORACLE'S OWN busy-wait constant for this register (0x186A1 =
    100001, gtc_ll_init @0x568c8/@0x568fc), deliberately reused so this file introduces
    no new magic number. See the block comment in gtc_port_id_enable for the evidence. */
#define GTC_DSTEST2_WAIT_MAX 100001U

/*@ One wait and one bound for every Port-ID RAM access that polls (static again since W1436 part PK6: since PK5 the
   sweep reaches it only through gtc_rxpid_row_get / _set, here). What it waits for is an EVENT (W1436 part PK5, measured on the bench spare 2026-11-30): GTC_DSTEST_2 bit 1 is set when
   the read an address write asked for (a select, or a write's re-select — never the strobe) has completed, and READING
   GTC_DSTEST_2 CLEARS IT (reading RD does not); one flag, not a count. So a wait is right only directly after the caller's
   own address write, and the read that sees the bit consumes it: a wait with no such write before it waits for ever.
   7.5.1's gtc_port_id_enable polls exactly so. */
static int gtc_dstest2_wait_ready(void)
{
	uint32_t n = 0;

	while ((gtc_r32(downstr_gtc_dstest_2) &
		GTC_DSTEST_2_SW_RAM_Q_VALID_RDY) == 0) {
		if (++n >= GTC_DSTEST2_WAIT_MAX) {
			ONU_DEBUG_ERR("GTC_DSTEST_2 ready bit stuck after %u reads "
				      "- Port-ID RAM access ABANDONED", n);
			return -1;
		}
	}
	return 0;
}

/*@ #FAITHFUL-DEVIATION(pon shared load sweep) — DEVIATIONS §B: a whole Port-ID RAM row (the eight 4-bit Port-ID entries of
   group = Port-ID / 8), read and written with 7.5.1's gtc_port_id_enable protocol, each access self-contained (W1436 part
   PK5: the ready bit is an event a status read clears, see gtc_dstest2_wait_ready):
   READ  = drop a flag an earlier access left (one status read: 7.5.1's getters and its other setters never consume
           theirs, so the flag the wait sees is then the select's), select, wait for the flag, RD;
   WRITE = WR, strobe (sets no flag, leaves RD alone), re-select, wait for the flag, RD — the row as the RAM now holds it.
   Each returns 0 the flag was there at the first look, 1 it came after waiting, -1 the wait timed out (nothing read).
   gtc_rxpid_row_set with rb == NULL writes BLIND, without the wait: only after a timeout, when the RAM is not answering.
   The caller holds interrupts off around each read-modify-write. */
static int gtc_rxpid_flag_wait(void)
{
	if (gtc_r32(downstr_gtc_dstest_2) & GTC_DSTEST_2_SW_RAM_Q_VALID_RDY)
		return 0;
	return gtc_dstest2_wait_ready() == 0 ? 1 : -1;
}

int gtc_rxpid_row_get(const uint32_t group, uint32_t *val)
{
	int r;

	(void)gtc_r32(downstr_gtc_dstest_2);
	gtc_w32(group, downstr_gtc_rxpid_addr);
	r = gtc_rxpid_flag_wait();
	if (r >= 0)
		*val = gtc_r32(downstr_gtc_rxpid_rd);
	return r;
}

int gtc_rxpid_row_set(const uint32_t group, const uint32_t val, uint32_t *rb)
{
	int r;

	gtc_w32(val, downstr_gtc_rxpid_wr);
	gtc_w32(group | GTC_RXPID_ADDR_WRITE_WR, downstr_gtc_rxpid_addr);
	gtc_w32(group, downstr_gtc_rxpid_addr);
	if (rb == NULL)
		return 0;
	r = gtc_rxpid_flag_wait();
	if (r >= 0)
		*rb = gtc_r32(downstr_gtc_rxpid_rd);
	return r;
}

int gtc_port_id_enable(const uint16_t port_id, const uint32_t act)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	/*@ #FAITHFUL-DEVIATION(pon shared load sweep): rows the shared-fibre sweep holds open are restored before any change
	   (a no-op test of one flag when no sweep runs) */
	onu_pon_load_before_pid_write();
	gtc_w32(group, downstr_gtc_rxpid_addr);
	/*@ 🔴 #FAITHFUL-DEVIATION(port_id_enable bound) — TWO SITES in this function, and
	   they close an UNPRIVILEGED-IOCTL HANG THAT TAKES THE WHOLE DEVICE WITH IT.
	   Same family as the gtc_ploam_rd_flush bound below in this file: a wedged
	   hardware bit must not spin a kernel context forever.

	   W209 (oracle RE, 2026-09-05) established all of this from the binary:
	   · The poll is `*gtc+0x30` (GTC_DSTEST_2) bit 1, exit only when SET. The oracle's
	     gtc_port_id_enable @0x56184 has exactly TWO back edges — these two polls — and
	     no counter, no `jalr`, no other exit. Register name from the oracle's own
	     strings (the GTC_DSTEST_2_SW_RAM_BUSY_BUSY timeout message and gtc_dump's
	     header); ⚠ BIT 1 HAS NO NAME ANYWHERE IN THE MODULE, so our
	     GTC_DSTEST_2_SW_RAM_Q_VALID_RDY is OUR name, not 7.5.1's.
	   · SIX oracle call sites in FOUR contexts, and NO upstream guard at any of them:
	     the unprivileged ioctls FIO_GPE_GEM_PORT_{SET,ADD,DELETE} (under a SLEEPING
	     semaphore, `down`), the gtc_ds IRQ thread via ploam_o5_handlers[14]
	     ("Configure Port-ID" — i.e. ONE downstream PLOAM message from the OLT),
	     the shared timer kthread, and the PSM FSM kthread (up to 256 calls = 512
	     polls in one pass). Nothing runs in softirq.
	   · ⭐ THE ARGUMENT THAT SETTLES IT: the hardware does NOT require the poll. Four
	     sibling functions drive the IDENTICAL +0x54/+0x58/+0x5c RAM transaction with
	     ZERO polls — gtc_port_id_get, _is_active and _type_set have no backward
	     transfer at all, and gtc_port_id_type_set is byte-for-byte this same sequence
	     with the polls simply absent. So a bound cannot break a protocol requirement
	     that stock itself does not honour elsewhere.
	   · And GTC_DSTEST_2 is NEVER WRITTEN by the driver (all 286 `gtc` LO16 sites
	     scanned; positive control on imm 0x2c does find gtc_ll_init's two writes), so
	     nothing in software can un-wedge it.

	   ⚠ IMPACT IF UNBOUNDED, which is why this is worth a deviation: the ioctl path
	   spins while HOLDING the ONU device semaphore, so every other ONU ioctl blocks
	   behind it forever — one wedged bit takes the management plane down, not just
	   this call.

	   THE BOUND: 100001, which is the oracle's OWN constant for a busy-wait on this
	   very register (gtc_ll_init `lui $16,0x1` @0x568c8 + `ori $16,$16,0x86a1`
	   @0x568fc = 0x186A1), chosen so we introduce no new magic number.
	   ⚠ W209 REFUTED the tempting claim that gtc_ll_init polls the SAME thing: it is
	   the same register but BIT 0, OPPOSITE POLARITY, with its own arming write. We
	   borrow its LIMIT, not its semantics.
	   ⛔ Do NOT "restore faithfulness" by deleting these. On working hardware the bit
	   is ready within a few reads and the bound is behaviourally invisible; the only
	   difference is that a wedged GTC returns an error instead of hanging. */
	if (gtc_dstest2_wait_ready() != 0)
		return -1;

	gtc_rxpid_rd = gtc_r32(downstr_gtc_rxpid_rd);
	if (act == true)
		gtc_rxpid_rd |= (GTC_RXPID_WR_VAL_0_YES << idx);
	else
		gtc_rxpid_rd &= ~(GTC_RXPID_WR_VAL_0_YES << idx);

	gtc_w32(gtc_rxpid_rd, downstr_gtc_rxpid_wr);
	gtc_w32(group | GTC_RXPID_ADDR_WRITE_WR, downstr_gtc_rxpid_addr);
	gtc_w32(group, downstr_gtc_rxpid_addr);
	/*@ second of the two #FAITHFUL-DEVIATION(port_id_enable bound) sites — see above */
	if (gtc_dstest2_wait_ready() != 0)
		return -1;

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_port_id_is_active @0x56288, 148 B.
	   group -> GTC+0x054 (0x562d8), read GTC+0x05c (0x562e4), *valid =
	   !!(val & (0x8 << (port_id&7)*4)) - oracle 0x562ec `addiu $3,$zero,0x8`,
	   0x562f0 sllv, 0x562f8 `sltu $18,$zero,$2`, 0x562fc `sw $18,0x0($17)`.
	   Deliberately does NOT poll GTC+0x030 (DSTEST_2): the relocation set for
	   [0x56288,0x5631c) holds only two register accesses. Returns 0 @0x56300,
	   literal -1 @0x562cc after ONU_DEBUG_ERR level 2 'invalid Port-ID=0x%x'.
	   #FAITHFUL-DEVIATION(pon shared load sweep): read as gtc_port_id_get reads it (rows the sweep holds open are read
	   without the nibbles it opened). */
int gtc_port_id_is_active(const uint16_t port_id, uint32_t *valid)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	gtc_w32(group, downstr_gtc_rxpid_addr);
	gtc_rxpid_rd = onu_pon_load_pid_read(group, gtc_r32(downstr_gtc_rxpid_rd));

	*valid = (gtc_rxpid_rd & (GTC_RXPID_RD_VAL_0_YES << idx)) ?
								true : false;

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_port_id_type_set @0x5631c, 252 B.
	   FT field = 2 bits, mask 0x3 << (port_id&7)*4 (0x563b4 `addiu $3,$zero,0x3`,
	   0x563bc nor, 0x563c4 sllv; type pre-masked by 0x5638c `andi $19,$19,0x3`).
	   Then strobe group|0x200 -> GTC+0x054 (0x563d8 ori 0x200) and re-write group.
	   No GTC+0x030 poll. ONU_DEBUG_MSG level 0 'set Port-ID type=0x%x' ($LC25 =
	   .rodata.str1.4+0x15e9c); returns 0 @0x563f4, literal -1 @0x56368.
	   #FAITHFUL-FIX(port_id_type_set rmw) — DEVIATIONS §C: 7.5.1 selects the row and reads RXPID_RD (GTC+0x05c,
	   @0x5639c) but DISCARDS the value: @0x563ac re-reads $20 = GTC+0x058, the WRITE latch, into the same $2 and
	   modifies THAT (ORA Q1). The latch holds whatever row the last Port-ID write left there, so when that was another
	   group, this writes the other group's seven entries over this group's — and Configure_Port-ID calls this right
	   before gtc_port_id_enable (drv_onu_ploam.c), whose read-back then keeps them. Its two siblings,
	   gtc_port_id_enable and gtc_port_id_encryption_set, modify the read-back; so does this one now. When the latch
	   already held this row (the last write was to it) the result is 7.5.1's. Since it reads RD, it reads and writes
	   the row as gtc_port_id_enable does, with the sweep's two primitives: select, wait for the read's flag, RD; WR,
	   strobe, re-select, wait (W1436 parts PK3/PK5: RD read at once can still hold the row read before; the flag is an
	   event a status read clears, so each wait follows its own address write and consumes its flag — none is left for
	   the next access to mistake for its own; the wait is enable's bounded one, -1 on a timeout as there).
	   #FAITHFUL-DEVIATION(pon shared load sweep): rows the sweep holds open are restored first. */
int gtc_port_id_type_set(const uint16_t port_id, const uint8_t type)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	ONU_DEBUG_MSG("set Port-ID type=0x%x", type);

	onu_pon_load_before_pid_write();
	if (gtc_rxpid_row_get(group, &gtc_rxpid_rd) < 0)
		return -1;
	if (gtc_rxpid_row_set(group, (gtc_rxpid_rd & ~(GTC_RXPID_WR_FT_0_MASK << idx)) |
			      (((uint32_t)type & GTC_RXPID_WR_FT_0_MASK) << idx), &gtc_rxpid_rd) < 0)
		return -1;

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_port_id_encryption_set @0x56418, 320 B (ours 300).
	   CR bit = 0x4 << (port_id&7)*4 - oracle 0x564c8 `addiu $3,$zero,0x4` + 0x564cc
	   sllv + 0x564d8 `or` (decryption_en==1) / 0x56520+0x56524+0x56528 `nor` +
	   0x56534 `and` (else). Polarity fixed by 0x56460 `bne $5,$2` with $2=1
	   @0x5645c. Both arms: group -> GTC+0x054, read GTC+0x05c, write GTC+0x058,
	   then the shared tail @0x56470 strobes group|0x200 -> GTC+0x054 and re-writes
	   group (the arm j's DELAY SLOT @0x564e0/0x5653c reloads the gtc base).
	   No GTC+0x030 poll. ONU_DEBUG_MSG level 0, 4 args,
	   'Port-ID[%d] decryption: %s' + 'yes'/'no' ($LC26/$LC27/$LC28 =
	   .rodata.str1.4+0x15eb4/+0x15ed0/+0x15ed4). Returns 0 @0x56490, literal -1
	   @0x56458. The -20 B is CSE only: ours hoists 0x4<<idx (0x46cb4/0x46cc4) out
	   of both arms; every register, offset, mask and branch condition matches. */
int gtc_port_id_encryption_set(const uint16_t port_id,
			       const uint32_t decryption_en)
{
	uint32_t gtc_rxpid_rd;
	uint32_t group = port_id / 8;
	uint32_t idx = (port_id % 8) * 4;

	if (port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ERR("invalid Port-ID=0x%x", port_id);
		return -1;
	}

	ONU_DEBUG_MSG("Port-ID[%d] decryption: %s", port_id,
		      (decryption_en == true) ? "yes" : "no");

	onu_pon_load_before_pid_write();	/*@ #FAITHFUL-DEVIATION(pon shared load sweep): open rows restored first */
	gtc_w32(group, downstr_gtc_rxpid_addr);
	gtc_rxpid_rd = gtc_r32(downstr_gtc_rxpid_rd);

	if (decryption_en == true)
		gtc_w32(gtc_rxpid_rd | (GTC_RXPID_WR_CR_0_YES << idx),
			downstr_gtc_rxpid_wr);
	else
		gtc_w32(gtc_rxpid_rd & ~(GTC_RXPID_WR_CR_0_YES << idx),
			downstr_gtc_rxpid_wr);

	gtc_w32(group | GTC_RXPID_ADDR_WRITE_WR, downstr_gtc_rxpid_addr);

	gtc_w32(group, downstr_gtc_rxpid_addr);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_switching_time_set @0x56558, 44 B.
	   One write: AES key switchover superframe count -> GTC+0x050, masked to 30
	   bits by `ext $5,$4,0x0,0x1e` @0x56564 (bytes 7c 85 e8 00, identical in ours)
	   i.e. & ~0xC0000000. a0 = gtc+0x50 is set in the jal DELAY SLOT @0x56570
	   `addiu $4,$2,0x50`. No bounds check, no lock, no print; returns 0 @0x56578.
	   The same 30-bit ext on the same register appears at 0x5663c in
	   gtc_key_switching_time_invalidate - two oracle sites, one field width. */
int gtc_switching_time_set(const uint32_t frame_cnt)
{
	/* &~0xc0000000 - clear reserved bits */
	gtc_w32(frame_cnt & ~0xc0000000, downstr_aes_key_switch);

	return 0;
}

	/*@ #FAITHFUL-PORT: oracle gtc_key_set @0x56584, 140 B (ours 136).
	   Four unmasked 32-bit writes in argument order: a0 -> GTC+0x040 (0x5659c
	   `addiu $4,$3,0x40`, jal @0x565b8), a1 -> +0x044 (0x565c8), a2 -> +0x048
	   (0x565d8), a3 -> +0x04c (0x565e8; a1 loaded from $17 whose value was set in
	   the previous jal's DELAY SLOT @0x565bc). Those offsets are AES_DEKEY[0..3]
	   by the ORACLE's own gtc_dump @0x57828, which reads +0x040/044/048/04c at
	   0x57a84/0x57aa0/0x57abc/0x57ad8 under the label string 'aes_dekey[0]..[3]'.
	   No bounds check, no lock, no print; returns 0 @0x56604. The -4 B is one
	   redundant `move $2,$4`/`move $5,$2` pair the oracle emits (0x56594/0x565a4)
	   that ours folds into a single `move $5,$4`. */
int gtc_key_set(const uint32_t key1, const uint32_t key2,
		const uint32_t key3, const uint32_t key4)
{
	gtc_w32(key1, downstr_aes_dekey[0]);
	gtc_w32(key2, downstr_aes_dekey[1]);
	gtc_w32(key3, downstr_aes_dekey[2]);
	gtc_w32(key4, downstr_aes_dekey[3]);

	return 0;
}

/*@ GTC_BERRINTV clamp range, recovered from the oracle's own immediates rather than from any
   header: LOWER 0xfff from `sltiu $2,$4,0xfff` @0x56650 (programmed by @0x56684), UPPER
   0x01FFFFFF from `lui $16,0x200` @0x56664 + `addiu $16,$16,-0x1` @0x5668c, i.e. exactly the
   25-bit GTC_BERRINTV field maximum — which is what corroborates the upper value independently
   of the disassembly (the register comment above says bits 31:25 shall be zero). */
#define GTC_BERRINTV_MIN 0x00000FFFu
#define GTC_BERRINTV_MAX 0x01FFFFFFu

int gtc_bip_interval_set(const uint32_t err_interval)
{
	/* err_interval
	   This variable defines the BIP error counter update interval in units
	   of 1 ms. The related hardware register GTC_BERRINTV needs a 25-bit
	   value in units of 125E-6 s. Bit positions 31:25 shall be set to
	   zero.
	   If a value larger than 0x0036EE80 = 3600000 ms = 1 h is received,
	   an warning message (value out of range) shall be returned and this
	   maximum value shall be programmed. */
	/*@ #FAITHFUL-PORT: oracle gtc_bip_interval_set @0x5664c, 132 B. It clamps into
	   [0xfff, 0x01FFFFFF] — the 25-bit GTC_BERRINTV field range — and returns 0 in range,
	   literal -1 if too large, literal -2 if too small. Three divergences, all fixed here:
	   (1) NO LOWER BOUND AT ALL in ours. The oracle tests `sltiu $2,$4,0xfff` @0x56650 and
	       on err_interval < 0xfff programs 0xfff (@0x56684) and returns **-2** (@0x5667c);
	       ours programmed any small value verbatim and returned 0, so -2 was unreachable.
	   (2) WRONG UPPER BOUND. The oracle rejects >= 0x02000000 (`lui $16,0x200` @0x56664 +
	       `sltu` @0x56668) and clamps to 0x01FFFFFF (`addiu $16,$16,-0x1` @0x5668c) = the
	       field maximum. Ours rejected only > 0x01B77400 (3600000*8, "one hour" — the 4.5.0
	       comment above) and clamped there, so every input in [0x01B77401, 0x01FFFFFF] got
	       -1 plus a 1-hour clamp where stock accepts it and returns 0.
	   (3) The oracle logs the CLAMPED value (`move $6,$16` @0x56694, AFTER the clamp) with
	       the same "BIP interval = 0x%x" format; ours logged the raw argument.
	   ⚠ Userland-visible: bip_error_interval is a gtc_cfg_set wire field (oracle caller
	   `jal` @0x3d72c), so both bound errors were reachable from an ioctl. */
	/*@ Shaped like the oracle: clamp into a local, then ONE log of the CLAMPED value, ONE
	   register write and one return. The oracle emits a single `move $6,$16` @0x56694 AFTER
	   the clamp, so a per-branch log would be both unfaithful and larger (measured: three
	   log calls cost +64 B over the oracle where this costs a few). */
	uint32_t val = err_interval;
	int ret = 0;

	if (err_interval < GTC_BERRINTV_MIN) {
		val = GTC_BERRINTV_MIN;		/*@ oracle @0x56684 */
		ret = -2;			/*@ oracle @0x5667c */
	} else if (err_interval > GTC_BERRINTV_MAX) {
		val = GTC_BERRINTV_MAX;		/*@ oracle @0x5668c */
		ret = -1;
	}

	ONU_DEBUG_MSG("BIP interval = 0x%x", val);
	gtc_w32(val, downstr_gtc_berrintv);
	return ret;
}

/*@ #FAITHFUL-PORT (patch 999e): ORACLE gtc_bip_value_reset @0x56EFC, 20 B.
     lui/lw   -> a0 = the mapped GTC base
     move $5, $zero                                  -> a1 = 0
     j onu_register_write ; addiu $4,$4,0x7c         (tail call, +0x7C in the DELAY SLOT)
   GTC+0x7C is `downstr_gtc_berrcnt`, the BIP error counter — the register name and the
   function name agree independently. Unmasked write of 0, no clamp, no log, no return. */
void gtc_bip_value_reset(void)
{
	gtc_w32(0, downstr_gtc_berrcnt);
}

/*@ #FAITHFUL-PORT (patch 999e): ORACLE gtc_ll_sw_bwmode_enable @0x57588, 96 B.
     reg = gtc + 0x144                               @0x575A0 `addiu $16,$16,0x144`
     val = onu_register_read(reg)                    @0x575A8
     if (arg & 0xff)  onu_register_write(reg, val | 0x00100000)   @0x575B8/@0x575CC/@0x575D0
     else             onu_register_write(reg, val & 0xFFEFFFFF)   @0x575B4/@0x575D8/@0x575DC
   GTC+0x144 is `upstr_gtc_ustest` and bit 20 is `GTC_USTEST_BWMOD_SW` in our own header —
   both names match the function name, so neither the offset nor the bit is a guess.
   ⚠ Read-modify-write, NOT an absolute store: every other bit of USTEST is preserved. */
void gtc_ll_sw_bwmode_enable(const bool enable)
{
	if (enable)
		gtc_w32_mask(0, GTC_USTEST_BWMOD_SW, upstr_gtc_ustest);
	else
		gtc_w32_mask(GTC_USTEST_BWMOD_SW, 0, upstr_gtc_ustest);
}

struct onu_threshold_value {
	uint32_t window;
	uint32_t detect_fec_off;
	uint32_t detect_fec_on;
	uint32_t clear_fec_off;
	uint32_t clear_fec_on;
};

STATIC struct onu_threshold_value threshold_value[8] = {
	{0x0014, 0xF300, 0xE3C1, 0x184D, 0x16C6},
	{0x003F, 0x4C8C, 0x47BE, 0x07A8, 0x072D},
	{0x03FF, 0x7C4B, 0x747F, 0x0C6E, 0x0BA6},
	{0x0FFF, 0x31C1, 0x2EA2, 0x04FA, 0x04AA},
	{0xFFFF, 0x4FA0, 0x4AA1, 0x07F6, 0x0777},
	{0xFFFF, 0x07F6, 0x0777, 0x00CC, 0x00BF},
	{0xFFFF, 0x00CC, 0x00BF, 0x0014, 0x0013},
	{0xFFFF, 0x0014, 0x0013, 0x0002, 0x0002}
};

int gtc_threshold_set(const uint8_t sf_thrhld, const uint8_t sd_thrhld)
{
	uint32_t detect, clear, interval;
	uint32_t fec_enable =
	/*@ #FAITHFUL-PORT: oracle gtc_threshold_set @0x566d0 reads GTC offset 0x000
	   (GTC_DSSTAT_1) with NO displacement — `lw $4,0($16)` then `jal onu_register_read`
	   @0x566f8 — and tests DSFEC (bit 14) @0x56710 to choose the FEC-on vs FEC-off
	   threshold columns.
	   🔴 WE READ THE WRONG REGISTER, and the source said so in plain sight: it read
	   `upstr_gtc_usstat` (GTC offset 0x10C) while masking with a **GTC_DSSTAT_1_** field
	   constant — a register/field namespace mismatch. GTC_USSTAT defines fields only in
	   bits 0..6, so bit 14 was always 0 and `fec_enable` could never be true, making the
	   FEC-on threshold columns unreachable. (Line ~1220 does the same read CORRECTLY with
	   GTC_USSTAT_USFEC, which is what makes this one the anomaly rather than a convention.)
	   ⚠ AND IT HAD A SIDE EFFECT: GTC_USSTAT is CLEAR-ON-READ — asserted by this very
	   file at the gtc_ll_init comment above ("Clear status registers that are
	   clear-on-read - GTC_USESTAT - GTC_USSTAT") — so every gtc_threshold_set call, INCLUDING
	   the ones that then fail their range check, destroyed latched upstream status. The
	   oracle touches GTC_USSTAT nowhere in this function. */
	    gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_DSFEC ? true : false;
	/*@
	   - sf_thrhld
	   This variable defines the error threshold that is used to
	   declare a Signal Fail alarm. The value is given as the negative
	   exponent to a base of 10 (for example, a value of 5 means 10E-5).
	   The threshold to clear the alarm shall be at an order of magnitude
	   below (for the given example at 10E-6).
	   There are two hardware values to be configured, one holds an upper
	   threshold to declare the alarm and another holds a lower threshold
	   to release the alarm. Furthermore an observation window size needs
	   to be defined.
	   GTC_SFWIN.WSIZE: Observation window size in multiples of 125E-6 s.
	   GTC_SFTHR.DETECT: Minimum number of BIP errors within
	   the observation window to declare SF alarm.
	   GTC_SFTHR.CLEAR:  Maximum number of BIB errors within
	   the observation window to clear SF alarm.
	   All three come from threshold_value[] above (the oracle's .rodata+0x1db20 table,
	   byte-identical); for the default 10E-5 (row 3): window 0x0FFF, detect 0x31C1
	   (FEC off) / 0x2EA2 (FEC on), clear 0x04FA / 0x04AA. */
	if (sf_thrhld < 2 || sf_thrhld > 9)
		return -1;

	if (sd_thrhld < 2 || sd_thrhld > 9)
		return -1;

	interval = threshold_value[sf_thrhld - 2].window;
	if (fec_enable) {
		detect = threshold_value[sf_thrhld - 2].detect_fec_on;
		clear = threshold_value[sf_thrhld - 2].clear_fec_on;
	} else {
		detect = threshold_value[sf_thrhld - 2].detect_fec_off;
		clear = threshold_value[sf_thrhld - 2].clear_fec_off;
	}

	gtc_w32(interval, downstr_gtc_sfwin);
	gtc_w32(((clear << GTC_SFTHR_CLEAR_OFFSET) & GTC_SFTHR_CLEAR_MASK) |
		(detect & GTC_SFTHR_DETECT_MASK), downstr_gtc_sfthr);

	/*
	   - sd_thrhld
	   This variable defines the error threshold that is used to declare
	   and to clear a Signal Degrade alarm.
	   There are two hardware values to be configured, one holds an upper
	   threshold to declare the alarm and another holds a lower threshold
	   to release the alarm. Furthermore an observation window size needs
	   to be defined.
	   GTC_SDWIN.WSIZE: Observation window size in multiples of 125E-6 s.
	   For the default value of 10E-9 use 0xFFFF (8.19 s).
	   GTC_SDTHR.DETECT: Minimum number of BIP errors within the
	   observation window to declare SD alarm.
	   For the default value of 10E-9 use 0x0014 if
	   downstream FEC is disabled and 0x013 if FEC
	   is enabled.
	   GTC_SDTHR.CLEAR: Maximum number of BIP errors within the observation
	   window to clear SD alarm.
	   For the default value of 10E-10 use 0x0002
	   (regardless of downstream FEC). */
	interval = threshold_value[sd_thrhld - 2].window;
	if (fec_enable) {
		detect = threshold_value[sd_thrhld - 2].detect_fec_on;
		clear = threshold_value[sd_thrhld - 2].clear_fec_on;
	} else {
		detect = threshold_value[sd_thrhld - 2].detect_fec_off;
		clear = threshold_value[sd_thrhld - 2].clear_fec_off;
	}

	gtc_w32(interval, downstr_gtc_sdwin);
	gtc_w32(((clear << GTC_SDTHR_CLEAR_OFFSET) & GTC_SDTHR_CLEAR_MASK) |
		(detect & GTC_SDTHR_DETECT_MASK), downstr_gtc_sdthr);

	return 0;
}

/*@ ===== #FAITHFUL-PORT (patch 999k, #153): the ONU response-time chain =====

   Three oracle functions that sit consecutively at 0x56B18/0x56B48/0x56C34, immediately
   before gtc_ll_ds_sf_state_get and gtc_ll_status_get. All three were ABSENT from our tree.
   They are what #153's tod_reload_update needs, and the third one also closes the
   "units diverge and are NOT yet resolved" hole left open in gtc_ll_status_get by patch 680
   (task #115) -- see the note at its call site below. */

/*@ #FAITHFUL-PORT: ORACLE gtc_pma_dsdly_get @0x56B18, 48 B.

   THE WHOLE REASON THIS 48-BYTE FUNCTION NEEDED READING IS ONE CONDITIONAL MOVE:

       56b20  jal   optic_ll_gtc_dsdly_get(&b)   ; b = GTC_PMA.DRC bits [18:16], so 0..7
       56b30  addiu $4, $zero, -0x4              ; the constant -4, parked in $4
       56b34  sll   $2, $3, 0x2                  ; b << 2
       56b38  xori  $3, $3, 0x3                  ; zero IFF b == 3
       56b3c  movz  $2, $4, $3                   ; $2 = -4 WHEN ($3 == 0), i.e. when b == 3

   so the mapping is NOT linear at b == 3:
       raw 0 -> 0    raw 1 -> 4    raw 2 -> 8    raw 3 -> -4  (NOT +12)
       raw 4 -> 16   raw 5 -> 20   raw 6 -> 24   raw 7 -> 28

   A naive `return b << 2;` gives +12 where stock gives -4 -- a 16-quarter-bit error in the
   downstream delay that feeds the equalisation-delay arithmetic, and nothing fiber-less can
   see it. The encoding was re-checked from the raw bytes rather than the mnemonic:
       @0x56B3C  0x0083100a  funct=0x0A MOVZ  rd=$2 rs=$4 rt=$3   -> $2 = -4 WHEN $3 == 0
   CORROBORATED INDEPENDENTLY: gtc_onu_resp_time_ds_bit_get below computes the identical
   ternary inline but with `movn` instead of `movz` (opposite mnemonic, identical semantics,
   @0x56BA4). Two unrelated sites agreeing is what makes the -4 safe to port. */
int gtc_pma_dsdly_get(void)
{
	uint8_t dsdly = 0;

	(void)optic_ll_gtc_dsdly_get(&dsdly);		/*@ oracle @0x56B20 */

	return (dsdly == 3) ? -4 : ((int)dsdly << 2);
}

/*@ #FAITHFUL-PORT: ORACLE gtc_onu_resp_time_ds_bit_get @0x56B48, 236 B.

   Returns the ONU response time expressed in DOWNSTREAM BITS. Four GTC register reads and
   three mod_optic imports, no hardware WRITES anywhere (proven, not assumed: the complete
   13-entry relocation set over 0x56B18-0x56C33 contains no writer).

       gtc+0x004  downstr_gtc_dsdelstat   masked andi 0x1f == GTC_DSDELSTAT_PSDEL_MASK
       gtc+0x104  upstr_gtc_rtime_2       masked andi 0x3  (the header has no name for this
                                          2-bit sub-field, so the literal is the oracle's)
       gtc+0x14C  upstr_gtc_start_offset  NO mask -- relies on the hardware returning 9 bits
       gtc+0x108  upstr_gtc_rtime_3       NO mask, then sll 5 (MRT counts 32 upstream bytes)

   Adding `& 0x7FF` / `& 0x1FF` to the last two would be a BENCH DEVIATION, not a hardening.

   TRAP -- A DELAY SLOT THAT MASKS THE *PREVIOUS* READ. Getting this wrong sources PSDEL
   from the wrong register AND silently drops the DSDELSTAT read entirely:
       56b70  jal  onu_register_read       ; reads gtc+0x004 -> $2
       56b74    sh   $zero, 0x10($sp)      ; delay slot: pre-zero the tx_fifo u16
       56b7c  jal  optic_ll_gtc_dsdly_get
       56b80    andi $18, $2, 0x1f         ; DELAY SLOT -> masks the *PREVIOUS* $2, the 0x004
       56b84  lbu  $3, 0x12($sp)           ; the dsdly value arrives HERE, off the stack

   ALL ARITHMETIC BELOW IS DELIBERATELY UNSIGNED. Every one of the oracle's adds and
   subtracts is a plain 32-bit addu/subu that wraps; doing it in int32_t would be signed
   overflow (undefined in C) for the same inputs on which the hardware simply wraps. The
   only signed quantity is the dsdly adjustment, and it is folded in as its two's-complement
   pattern, which is exactly what `addu` sees. */
uint32_t gtc_onu_resp_time_ds_bit_get(void)
{
	uint16_t tx_fifo = 0;			/*@ oracle sp+0x10, pre-zeroed @0x56B74 */
	uint8_t dsdly = 0, laser_bitdelay = 0;	/*@ oracle sp+0x12, REUSED for both */
	uint32_t psdel, rtime_2, start_offset, rtime_3, sum;
	uint32_t dsdly_adj;

	/*@ oracle @0x56B70 read, masked in the @0x56B80 delay slot */
	psdel = gtc_r32(downstr_gtc_dsdelstat) & GTC_DSDELSTAT_PSDEL_MASK;

	(void)optic_ll_gtc_dsdly_get(&dsdly);			/*@ oracle @0x56B7C */
	(void)optic_ll_tx_fifo_get(NULL, NULL, &tx_fifo);	/*@ oracle @0x56BA0, 3rd out */
	(void)optic_ll_tx_laserdelay_get(&laser_bitdelay);	/*@ oracle @0x56BA8 */

	rtime_2      = gtc_r32(upstr_gtc_rtime_2);		/*@ oracle @0x56BB4 */
	start_offset = gtc_r32(upstr_gtc_start_offset);		/*@ oracle @0x56BC8 */
	rtime_3      = gtc_r32(upstr_gtc_rtime_3);		/*@ oracle @0x56BD8 */

	/*@ oracle @0x56B90-@0x56BA4: the same (b == 3) ? -4 : b*4 as gtc_pma_dsdly_get */
	dsdly_adj = (dsdly == 3) ? (uint32_t)-4 : ((uint32_t)dsdly << 2);

	/*@ oracle @0x56BE8-@0x56C04, in this exact order */
	sum  = (uint32_t)laser_bitdelay + (uint32_t)tx_fifo;	/*@ @0x56BF0 */
	sum += dsdly_adj;					/*@ @0x56BF4 */
	sum -= (rtime_2 & 0x3);					/*@ @0x56BF8 */
	sum += ((rtime_3 << 5) + start_offset) << 3;		/*@ @0x56BEC/@0x56BFC/@0x56C04 */

	/*@ oracle @0x56C08-@0x56C14: (32 - psdel) + 2*sum */
	return (32u - psdel) + 2u * sum;
}

/*@ #FAITHFUL-PORT: ORACLE gtc_onu_resp_time_ns_get @0x56C34, 64 B. Converts the downstream-bit
   count above into NANOSECONDS at the 2.48832 Gbit/s downstream line rate:

       56c3c  jal   gtc_onu_resp_time_ds_bit_get
       56c44  $4 = 0x000186A0 = 100000
       56c4c  multu $2, $4                 ; the FULL 64-bit product of two u32
       56c50  $6 = 0x0003CC00 = 248832     ; == 100000 ns worth of downstream bits
       56c58  $5 = mflo / 56c60 $4 = mfhi  ; passed as the int64 a0:a1 pair
       56c5c  jal   onu_i64div
       56c68  move  $2, $3                 ; return the LOW word of the int64 quotient

   248832 and 100000 are TOD_GTC_DS_DEL_DIV / TOD_GTC_DS_DEL_SCALE, already in
   drv_onu_ll_tod.h with exactly these values and this meaning; the literals are used here
   rather than the TOD names because this is the GTC translation unit and pulling in the TOD
   header for two constants would be worse than repeating them with their derivation.
   The 64-bit product is formed by casting the OPERAND, not the result -- see #159: writing
   `(uint64_t)(ds_bits * 100000)` would evaluate the multiply in 32 bits and truncate before
   the cast ever widened it. That defect cost a whole image revision six patches ago. */
uint32_t gtc_onu_resp_time_ns_get(void)
{
	uint32_t ds_bits = gtc_onu_resp_time_ds_bit_get();

	/* 100000 ns == 248832 downstream bits at 2.48832 Gbit/s */
	return (uint32_t)onu_i64div((int64_t)((uint64_t)ds_bits * 100000u), 248832u);
}

void gtc_ll_status_get(struct gtc_status *param)
{
	uint32_t stat = gtc_r32(downstr_gtc_dsstat_1);
	/*@ #FAITHFUL-PORT(473 sf state read) — 999zzzzzzzzz6: USSTAT is read right after DSSTAT_1 and BEFORE the
	   response-time computation, as 7.5.1 does (@0x56cf0, then gtc_onu_resp_time_ns_get @0x56d14); ours read it
	   after (order_trace). A read-to-clear register, so its read goes where stock's is. */
	const uint32_t usstat = gtc_usstat_rd();

	/*@ #FAITHFUL D61/D65a (patch 680): 7.5.1 moved `onu_response_time` OUT of the
	   settable struct gtc_cfg and into READ-ONLY struct gtc_status at offset 36, where
	   the oracle populates it — gtc_ll_status_get@0x56cbc does
	   `jal gtc_onu_resp_time_ns_get` (@0x56d14) then `swl/swr $2,0x24($16)`.

	   ✅ THE UNITS HOLE PATCH 680 LEFT OPEN IS NOW CLOSED (patch 999k, #153/#115).
	   680 said: "the exact conversion gtc_onu_resp_time_ns_get applies has NOT been
	   disassembled, so we report the RAW MRT FIELD rather than invent a scale factor."
	   That was the right call at the time and it is now obsolete — 0x56d14 has been
	   traced, and the whole chain behind it is ported above. It is emphatically NOT the
	   simple scaling of one register that the old comment guessed at: the value is
	   (32 - PSDEL) + 2 * (laser_bitdelay + tx_fifo + dsdly_adj - (RTIME_2 & 3)
	                       + 8 * ((RTIME_3 << 5) + START_OFFSET))
	   downstream bits, converted to ns by * 100000 / 248832. FOUR registers and three
	   mod_optic reads, not one — which is exactly why "derive it from RTIME_3" produced
	   the 205.7613 numerology that 680 correctly retracted.
	   ⇒ This field is now wire-faithful and IS comparable against a stock unit's
	   `onu gtcsg`. That comparison is the in-band probe for this whole patch series. */
	param->onu_response_time = gtc_onu_resp_time_ns_get();	/*@ oracle @0x56D14 */

	/*@ #FAITHFUL-DEVIATION(gtc latch shadow): the oracle's read (+0x10c @0x56cf4); the FRESH value
	   feeds us_fec_enable, the shadow keeps the latched bits this read clears. */
	param->us_fec_enable =
	    usstat & GTC_USSTAT_USFEC ? true : false;
	param->ds_fec_enable = stat & GTC_DSSTAT_1_DSFEC ? true : false;
	param->ds_ploam_waiting = stat & GTC_DSSTAT_1_RXDAT ? true : false;

	switch (stat & GTC_DSSTAT_1_STATE_MASK) {
		/* (default) searching for preamble. */
	case 0:		/* GTC_DSSTAT_1_STATE_HUNT */
		param->ds_state = GPON_STATE_HUNT;
		break;
		/*  initial preamble(s) found. */
	case GTC_DSSTAT_1_STATE_PSYNC:
		param->ds_state = GPON_STATE_PRESYNC;
		break;
		/* reserved, this value is not used. */
	case GTC_DSSTAT_1_STATE_RES:
		/* synchronous state. */
	case GTC_DSSTAT_1_STATE_SYNC:
		param->ds_state = GPON_STATE_SYNC;
		break;
	}

	/*@ #FAITHFUL-PORT(473 sf state read) — 999zzzzzzzzz6, W551 D2: 7.5.1 takes ds_sf_state from a SECOND DSSTAT_1
	   read, gtc_ll_ds_sf_state_get() @0x56d8c, placed here (after the ds_state decode, before the ONU-ID read). */
	switch (gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_SFSTATE_MASK) {
		/* (default) searching for preamble. */
	case 0:		/* GTC_DSSTAT_1_SFSTATE_SF_HUNT */
		param->ds_sf_state = GPON_SF_STATE_HUNT;
		break;
		/*  initial preamble(s) found. */
	case GTC_DSSTAT_1_SFSTATE_SF_PSYNC:
		param->ds_sf_state = GPON_SF_STATE_PRESYNC;
		break;
		/* reserved, this value is not used. */
	case GTC_DSSTAT_1_SFSTATE_RES:
		/* synchronous state. */
	case GTC_DSSTAT_1_SFSTATE_SF_SYNC:
		param->ds_sf_state = GPON_SF_STATE_SYNC;
		break;
	}

	param->onu_id = gtc_r32(downstr_gtc_id);
	/* PLOAMd message waiting in buffer */
	param->ds_ploam_waiting =
	    (stat & GTC_DSSTAT_1_RXDAT_DATA) ? true : false;
	/* PLOAMd message buffer overflow */
	param->ds_ploam_overflow = (stat & GTC_DSSTAT_1_RXOFL) ? true : false;

	param->gtc_ds_delay = gtc_psync_delay_get();
}

	/*@ #FAITHFUL-PORT: oracle gtc_ploam_request_only_enable @0x56df4, 72 B (ours 100 B).
	   One bit of GTC_RTIME_1 (gtc+0x100, `addiu $16,$16,0x100` @0x56e14). enable==0 falls
	   through `beqz $4,0x56e04` @0x56df4 and SETS bit 29: `lui $5,0x2000` + `or $5,$2,$5`
	   @0x56e2c/0x56e30, then a tail `j onu_register_write` @0x56e34. enable!=0 tail-jumps
	   `j 0x54e64` @0x56dfc into a name-stripped shared static (0x54e64..0x54ea4, 64 B) that
	   CLEARS bit 29 - `lui $5,0xdfff; ori $5,$5,0xffff; and $5,$2,$5` @0x54e8c/0x54e94/
	   0x54e98 on the same gtc+0x100 (@0x54e78).
	   Ours inlines both halves (`ins $2,$zero,0x1d,0x1` @0x474cc = clear bit 29 only;
	   `lui $5,0x2000` + `or` @0x474f0/0x474fc = set), which is the whole +28 B: the oracle's
	   72 B + the 64-B helper is 136 B because it SHARES the clear half with gtc_tx_control
	   (`jal 0x54e64` @0x56eb0). Same register, same bit, same polarity - no work missing. */
void gtc_ploam_request_only_enable(const uint32_t enable)
{
	if (enable)
		gtc_w32_mask(GTC_RTIME_1_O5_POST, 0, upstr_gtc_rtime_1);
	else
		gtc_w32_mask(0, GTC_RTIME_1_O5_POST, upstr_gtc_rtime_1);
}

	/*@ #FAITHFUL-PORT: oracle gtc_bip_value_get @0x56f10, 16 B.
	   Tail-call `j onu_register_read` @0x56f18 with a0 = GTC_BERRCNT (0xBDC0007C)
	   set in the jump's delay slot (`addiu $4,$4,0x7c` @0x56f1c). No masking, no
	   shift, no stack frame — the callee's return value IS the result. */
uint32_t gtc_bip_value_get(void)
{
	return gtc_r32(downstr_gtc_berrcnt);
}

	/*@ #FAITHFUL-PORT: oracle gtc_trace_enabled @0x56f20, 40 B.
	   Reads GTC_BWMT_CTRL (0xBDC002DC, `addiu $4,$4,0x2dc` @0x56f34 in the jal delay
	   slot) and returns TRACE_EN, bit 0, as 0/1 (`andi $2,$2,0x1` @0x56f3c). The mask
	   is already 0/1 so the ?true:false in the C source costs no extra instruction. */
uint32_t gtc_trace_enabled(void)
{
	return (gtc_r32(upstr_gtc_bwmt_ctrl) & GTC_BWMT_CTRL_TRACE_EN) ?
		true : false;
}

/** Enable / disable downstream GTC interrupts
*/
	/*@ #FAITHFUL-PORT: oracle gtc_downstream_imask_set @0x56f48, 20 B.
	   Tail-call `j onu_register_write` @0x56f54 with a0 = GTC_DSIMASK_1 (0xBDC00074,
	   `addiu $4,$2,0x74` @0x56f58 in the delay slot) and a1 = the argument verbatim
	   (`move $5,$4` @0x56f50). Whole-register write: no RMW, no masking, so the
	   caller owns every bit — which is why a bring-up value (0x18C1) and a running
	   value (0x98C1) both come from callers, not from here. void. */
void gtc_downstream_imask_set(const uint32_t dsimask)
{
	gtc_w32(dsimask, downstr_gtc_dsimask_1);
}

/*@*
   Read the 12-bit flag field of one BWMAP entry.

   ORACLE gtc_ll_bwmap_flags_get @0x5761C, transcribed:
       idx &= 0xFF;
       if (idx >= 0x20) return 0;                       // sltiu 0x20 @0x57620
       return onu_register_read(gtc + ((idx + 0x76) << 2)) & 0xFFF;
   (0x76 << 2) == 0x1D8, which is exactly upstr_gtc_bwmaprh[0] in our own register header — an
   independent cross-check of the decode, since that header came from the datasheet and the
   oracle from the silicon. 32 entries, matching the 0x20 bound.

   Consumed by gtc_us_handle on GTC_USISTAT_RANGE: bit 6 (0x40) of entry 0 raises a PSM event.

   \param idx BWMAP entry index, 0..31
   \return The entry's low 12 bits, or 0 if idx is out of range
*/
uint32_t gtc_ll_bwmap_flags_get(const uint8_t idx)
{
	if (idx >= 0x20)
		return 0;

	return gtc_r32(upstr_gtc_bwmaprh[idx]) & 0xFFF;
}

/*@*
   Recompute the upstream TX FIFO size and the laser bit-delay.

   This is THE function that positions our upstream burst inside the OLT's grant,
   and 7.5.1 rewrote it. Full derivation in
   port_scoping/PLOAM_RANGING_ORACLE_SPEC.md (PLOAM-4).

   7.5.1 ORACLE gtc_delay_adjust @0x56F5C, transcribed:
      uint16_t de=0, dd=0, sf=0;
      if (optic_ll_tx_fifo_get(&de,&dd,&sf) != 0) return;
      bitdelay = 0;
      if (reset) sf = 0x800;
      else {
          psdel = onu_register_read(gtc+0x04) & 0x1F;    // DSDELSTAT.PSDEL
          optic_ll_gtc_dsdly_get(&dsdly);                // GTC_PMA.DRC[18:16]
          adj = (dsdly == 3) ? -4 : (int8_t)(dsdly << 2);
          sf  = (0x800 - tod_off + (psdel >> 1) - adj) & 0xFFFF;
          bitdelay = (ranged_delay & 3) + (sf & 3);
      }
      optic_ll_tx_fifo_set(de, dd, sf);
      optic_ll_tx_laserdelay_set(bitdelay);

   Arity confirmed at ALL TEN oracle call sites (0x688BC 0x695B4 0x6A368 0x6A3D8
   0x6A4C8 0x6A954 0x6AC30 0x6B134 0x6B274 0x6B308). Beware: at several of them a2
   is loaded in a BRANCH-DELAY SLOT (e.g. 0x56FB4, 0x57090), which is how an
   earlier reading of this function wrongly concluded it took fewer arguments.
   The invariant across the sites: reset calls pass (1,0,0); every non-reset call
   passes tod_off = ploam_ctx->offset_curr << 3, with ranged_delay supplied in the
   post-ranging states (O4/O5/O6) and 0 in the pre-ranging ones (O2/O3).

   DIVERGENCES FIXED vs the 4.5.0 code this replaces:
     4a  arity 1 -> 3; ranged_delay and tod_off never reached the function at all
     4b  the "- tod_off" term was entirely absent, so the start-offset correction
         never reached hardware by ANY route (4.5.0 instead folded it into
         RTIME_2 at the call sites - see PLOAM-8)
     4c  psdel was used unshifted; the oracle uses psdel >> 1
     4d  the dsdly correction was absent (needed optic_ll_gtc_dsdly_get, now
         exported by the companion optic patch)
     4e  optic_ll_tx_laserdelay_set() was never called from here
     4f  the is_falcon_chip_a2x() ? 2048 : 436 split is 4.5.0-only; 7.5.1 uses a
         flat 0x800. INERT on this silicon (we are a2x and 2048 == 0x800), so the
         A12 arm was dead code. Dropped to match the oracle.

   \param reset        Reset the FIFO to its mean value
   \param ranged_delay ploam_ctx->ranged_delay (RTIME_2 value), 0 pre-ranging
   \param tod_off      ploam_ctx->offset_curr << 3, i.e. the start offset in BITS
*/
void gtc_delay_adjust(uint32_t reset, uint32_t ranged_delay, uint32_t tod_off)
{
	uint16_t delay_enable = 0;
	uint16_t delay_disable = 0;
	uint16_t size_fifo = 0;
	uint8_t bitdelay = 0;

	/* 7.5.1 uses a flat mean; the 4.5.0 A12/a2x split is gone (4f). */
	const uint32_t size_fifo_mean = 0x800;

	if (optic_ll_tx_fifo_get(&delay_enable, &delay_disable,
				 &size_fifo ) != 0)
		return;

	if (reset) {
		size_fifo = (uint16_t)size_fifo_mean;
	} else {
		uint32_t psdel;
		uint8_t dsdly = 0;
		int32_t adj;

		/* psdel is a bit value */
		psdel = gtc_r32(downstr_gtc_dsdelstat) &
						       GTC_DSDELSTAT_PSDEL_MASK;

		optic_ll_gtc_dsdly_get(&dsdly);

		/*@ Oracle @0x56FDC-0x56FF8: dsdly == 3 is special-cased to -4;
		   otherwise the value is (dsdly << 2) sign-extended from a byte.
		   dsdly is a 3-bit field (max 7 -> 28), so the sign extension
		   can never actually trigger - reproduced for exactness. */
		if (dsdly == 3)
			adj = -4;
		else
			adj = (int32_t)(int8_t)(uint8_t)(dsdly << 2);

		size_fifo = (uint16_t)((size_fifo_mean - tod_off +
					(psdel >> 1) - adj) & 0xFFFF);

		/*@ #FAITHFUL-PORT(473 delay adjust prints) — 999zzzzzzzzz88993, W590: 7.5.1's four level-1 (WRN) prints,
		   at its positions: @0x5702c (adj — not dsdly —, psdel UNSHIFTED, size_fifo, tod_off), @0x57044 (sf & 3),
		   then the bit delay, @0x57070 and @0x57088. Silent at the default ERR level, as on stock. */
		ONU_DEBUG_WRN("dsdly %d, psdel %u, size_fifo %u, offset_corr %u",
			      adj, psdel, (uint32_t)size_fifo, tod_off);
		ONU_DEBUG_WRN("bitdif %d", (int)(size_fifo & 0x3));

		bitdelay = (uint8_t)((ranged_delay & 0x3) + (size_fifo & 0x3));

		ONU_DEBUG_WRN("laser_bdel in register %u, ranged delay %u (%u)",
			      (uint32_t)bitdelay, ranged_delay, ranged_delay & 0x3);
		ONU_DEBUG_WRN("laser_bdel register %u, size_fifo %u",
			      (uint32_t)bitdelay, (uint32_t)size_fifo);
	}

	/* nibble calculation is done inside function */
	optic_ll_tx_fifo_set(delay_enable, delay_disable, size_fifo);
	optic_ll_tx_laserdelay_set(bitdelay);
}

/*@ #FAITHFUL-DEVIATION(pon shared load compensation) — DEVIATIONS §B: GEM_RXBCNT / GEM_RXFCNT minus what the shared-fibre
   sweep let in from other homes' Port-IDs (committed when a slice closes, never more than the counter moved meanwhile, so
   the difference between two reads never goes back); while rows are open, the value the slice started with (PL2). Never
   run: the bias is 0 and the value is the register's. */
uint32_t gtc_gem_rxbcnt_get(void)
{
	return onu_pon_load_comp_bytes(gtc_r32(downstr_gem_rxbcnt));
}

uint32_t gtc_gem_rxfcnt_get(void)
{
	return onu_pon_load_comp_frames(gtc_r32(downstr_gem_rxfcnt));
}

	/*@ #FAITHFUL-PORT: oracle gtc_gem_fuerrcnt_get @0x570e4, 40 B.
	   Reads GTC_FUERRCNT (0xBDC0009C, `addiu $4,$4,0x9c` @0x570f8 in the jal delay
	   slot) and returns the 24-bit UERR field, bits [23:0], via
	   `ext $2,$2,0x0,0x18` @0x57100 — mask 0x00FFFFFF, shift 0. */
uint32_t gtc_gem_fuerrcnt_get(void)
{
	return (gtc_r32(downstr_gtc_fuerrcnt) & GTC_FUERRCNT_UERR_MASK) >>
						GTC_FUERRCNT_UERR_OFFSET;
}

/*@ #FAITHFUL-DEVIATION(rdi follows sf) — DEVIATIONS §B (W677 item 6, TASKS #526; evidence W672 §3.4, W675 §G10.4).
   The DSSTAT_1 bit that drives the upstream RDI indication. 7.5.1 tests bit 11 = Signal DEGRADE (`andi $2,$2,0x800'
   @0x5712c); ours tests bit 12 = Signal FAIL. Bit names from 7.5.1's own gtc_alarm_get (`ext dsstat,0xc,1' -> sig_fail
   @0x3de2c, `ext dsstat,0xb,1' -> sig_degrade @0x3de38). A DECISION ON VENDOR EVIDENCE (orchestrator, 2026-10-04): the
   2015 Lantiq base, the 5.x and 6.4.2 builds and every other lineage-a 7.5.1 integrator (Huawei official 2016, carlitoxx,
   AVM, Zyxel V2.50, Nokia G-010S-A BGCB22) use SF; Intel's testpatch switched to SD; Nokia's G-010S-P, which shipped the
   testpatch with SD in AOPD99 (2017-11), went back to SF in BOPD09 (2018-05) while keeping every other testpatch change.
   ⛔ Do not "restore" bit 11 without new evidence (an OLT log of RDI behaviour between the SD and SF thresholds). */
#define GTC_RDI_DSSTAT_TRIGGER	GTC_DSSTAT_1_SF

void gtc_refresh_rdi(void)
{
	/*@ #FAITHFUL-PORT: oracle gtc_refresh_rdi @0x5710c, 116 B. Reads GTC_DSSTAT_1 (gtc+0x000)
	   and sets/clears GTC_USCON.IND5 (gtc+0x114, bit 6) — the RDI the ONU signals upstream.
	   #FAITHFUL-DEVIATION(rdi follows sf): the ONE difference from 7.5.1 is the tested bit —
	   GTC_RDI_DSSTAT_TRIGGER above (bit 12, SF) where the oracle tests bit 11 (SD, @0x5712c).
	   SD and SF are INDEPENDENT flags in DSSTAT_1 — neither implies the other. This is a
	   decision on vendor evidence (see the define), not a guess about which is more intuitive.
	   Everything else matches: same source register (a0 = gtc+0 both sides), same GTC_USCON
	   offset 0x114, same bit 6 (0x40), same set/clear tail-call shape. */
	if ((gtc_r32(downstr_gtc_dsstat_1) & GTC_RDI_DSSTAT_TRIGGER))
		gtc_w32_mask(GTC_USCON_IND5_YES, GTC_USCON_IND5_YES, upstr_gtc_uscon);
	else
		gtc_w32_mask(GTC_USCON_IND5_YES, 0, upstr_gtc_uscon);
}

	/*@ #FAITHFUL-PORT: oracle gtc_cnt_get @0x57180, 284 B, 11 out-pointers.
	   Eleven onu_register_read calls stored in ARGUMENT order to GTC offsets
	   0x080 GEM_HERR_1, 0x084 GEM_HERR_2, 0x088 GEM_BWMCERR, 0x08c GEM_BWMUERR,
	   0x0a4 GTC_FRCBCNT, 0x098 GTC_FCERRCNT, 0x09c GTC_FUERRCNT, 0x0a0 GTC_FRCNT,
	   0x090 GEM_RXFCNT, 0x2f4 GTC_ALL_TC, 0x2f8 GTC_REJ_TC (addiu chain @0x57198,
	   0x571c8, 0x571d8, 0x571e8, 0x571f8, 0x5720c, 0x57220, 0x57234, 0x57248,
	   0x5725c, 0x57270). The register order is intentionally NOT monotonic — 0x0a4 is
	   arg5 and 0x090 is arg9 — and GEM_RXBCNT 0x094 is deliberately NOT read.
	   Args 5..11 come off the incoming stack (lw $3,0x38..0x50($sp), frame 0x28).
	   No masking, no lock, void.
	   #FAITHFUL-DEVIATION(pon shared load compensation): GEM_RXFCNT as gtc_gem_rxfcnt_get gives it (the PM path's
	   rx_gem_frames_total); rows the sweep holds open are closed before the eleven reads. */
void gtc_cnt_get(uint32_t *gem_herr_1,
		 uint32_t *gem_herr_2,
		 uint32_t *gem_bwmcerr,
		 uint32_t *gem_bwmuerr,
		 uint32_t *gtc_frcbcnt,
		 uint32_t *gtc_fcerrcnt,
		 uint32_t *gtc_fuerrcnt,
		 uint32_t *gtc_frcnt,
		 uint32_t *gem_rxfcnt,
		 uint32_t *alloc_total,
		 uint32_t *alloc_lost)
{
	*gem_herr_1 = gtc_r32(downstr_gem_herr_1);
	*gem_herr_2 = gtc_r32(downstr_gem_herr_2);
	*gem_bwmcerr = gtc_r32(downstr_gem_bwmcerr);
	*gem_bwmuerr = gtc_r32(downstr_gem_bwmuerr);
	*gtc_frcbcnt = gtc_r32(downstr_gtc_frcbcnt);
	*gtc_fcerrcnt = gtc_r32(downstr_gtc_fcerrcnt);
	*gtc_fuerrcnt = gtc_r32(downstr_gtc_fuerrcnt);
	*gtc_frcnt = gtc_r32(downstr_gtc_frcnt);
	*gem_rxfcnt = onu_pon_load_comp_frames(gtc_r32(downstr_gem_rxfcnt));
	*alloc_total = gtc_r32(upstr_gtc_all_tc);
	*alloc_lost = gtc_r32(upstr_gtc_rej_tc);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_us_header_cfg_get @0x57418, 132 B (ours 112 B).
	   Writes GTC_USHDRC_AD (0xBDC0011C) = 0 ONCE — a1 = $zero @0x5742c, a0 = gtc+0x11c
	   @0x57434 — then reads GTC_USHDRC_RD (0xBDC00124) 32x into data[0..31] (loop
	   0x57450..0x57468, counter 0 -> 0x80 step 4; the read address auto-increments in
	   hardware), and returns GTC_USHDL (0xBDC00118) & 0xff (`andi $2,$2,0xff` @0x57490).
	   The -20 B is pure codegen: GCC picked pointer induction (`sw $2,-0x4($16)` @0x478a0)
	   over the oracle's base+index (`addu $3,$19,$16` @0x5745c), freeing $19. */
uint8_t gtc_ll_us_header_cfg_get(uint32_t data[32])
{
	uint32_t i;
	gtc_w32(0, upstr_gtc_ushdrc_ad);

	for (i = 0; i < 32; i++)
		data[i] = gtc_r32(upstr_gtc_ushdrc_rd);

	return gtc_r32(upstr_gtc_ushdl);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_alarm_get @0x5749c, 160 B (ours 160 B).
	   Four independently NULL-guarded reads, in this order: a0 -> GTC_DSSTAT_1
	   (0xBDC00000, a0 loaded in the jal DELAY SLOT `lw $4,LO(gtc)($2)` @0x574d0),
	   a1 -> GTC_DSISTAT_1 (+0x070 @0x574e8), a2 -> GTC_USSTAT (+0x10c @0x57500),
	   a3 -> GTC_USISTAT (+0x138 @0x57518); guards `beqz` @0x574c0/0x574d8/0x574f0/0x57508.
	   ⚠ +0x10c GTC_USSTAT is on this project's CLEAR-ON-READ list, so CALLING THIS
	   FUNCTION IS ITSELF A LATCH-CONSUMING READ — never probe it on the live unit. */
void gtc_ll_alarm_get(uint32_t *dsstat, uint32_t *dsistat,
		      uint32_t *usstat, uint32_t *usistat)
{
	if (dsstat)
		*dsstat = gtc_r32(downstr_gtc_dsstat_1);
	if (dsistat)
		*dsistat = gtc_r32(downstr_gtc_dsistat_1);

	if (usstat)	/*@ #FAITHFUL-DEVIATION(gtc latch shadow): folded into the shadow */
		*usstat = gtc_usstat_rd();
	if (usistat)
		*usistat = gtc_r32(upstr_gtc_usistat);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_dsistat_set @0x5753c, 20 B (ours 20 B).
	   One write of the argument to GTC_DSISTAT_1 (0xBDC00070): a1 <- a0 (`move $5,$4`
	   @0x57544) and a0 <- gtc+0x70 in the DELAY SLOT @0x5754c of a TAIL-JUMP
	   `j onu_register_write` @0x57548 — no read-modify-write, no mask.
	   GTC_DSISTAT_1 is write-1-to-clear, so the value written is an ack mask. */
void gtc_ll_dsistat_set(uint32_t val)
{
	gtc_w32(val, downstr_gtc_dsistat_1);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_usistat_set @0x57550, 20 B (ours 20 B).
	   One write of the argument to GTC_USISTAT (0xBDC00138): a1 <- a0 (`move $5,$4`
	   @0x57558) and a0 <- gtc+0x138 in the DELAY SLOT @0x57560 of a TAIL-JUMP
	   `j onu_register_write` @0x5755c. GTC_USISTAT is write-1-to-clear (header: "all
	   interrupt bits are cleared upon writing a 1B"), so this is an interrupt ACK —
	   the same +0x138 that gtc_ll_alarm_get reads back at 0x57518. */
void gtc_ll_usistat_set(uint32_t val)
{
	gtc_w32(val, upstr_gtc_usistat);
}

/*@*
   Reset the upstream BW-map SSTART-min / SSTOP-max trackers.

   #FAITHFUL-PORT of the 7.5.1 oracle `gtc_frm_reset` @0x57660 (56 B), decoded personally
   2026-08-27 with `llvm-objdump-18 -d -r --section=.text`:

       57664  lui   $2, gtc              (R_MIPS_HI16 gtc)
       5766c  lw    $16, 0x0($2)         (R_MIPS_LO16 gtc)   -> the gtc base pointer
       57674  addiu $16, $16, 0x2dc                          -> GTC + 0x2DC
       57678  jal   onu_register_read  [delay: move $4,$16]
       5768c  ori   $5, $2, 0x30
       57690  j     onu_register_write [delay: addiu $sp,$sp,0x18]   <- TAIL CALL

   ⭐ `0x30` decodes against OUR OWN header as GTC_BWMT_CTRL_RST_MIN (0x20) |
   GTC_BWMT_CTRL_RST_MAX (0x10) — drv_onu_reg_gtc.h:2152/2158 — and 0x2DC is
   `upstr_gtc_bwmt_ctrl` (drv_onu_reg_gtc.h:231). So this resets the BW-map min/max
   trackers (GTC_FRM_RANGE.MIN -> 0xFFFF, .MAX -> 0x0000).

   ⚠ IT IS A PURE SET-MASK. The oracle uses `ori`, so every other bit is PRESERVED and
   nothing in the 56-byte body ever clears one — hence `gtc_w32_mask(0, ..., reg)` and not a
   plain `gtc_w32`. The register's other writers in our tree (gtc_bwmt_cfg_set and
   gtc_bwmt_next in drv_onu_gtc.c) touch TRACE_EN, SWT_YES and REL only; this function
   changes none of them.

   ⚠ The oracle takes NO arguments and tail-calls the register write, so its return value IS
   the write's. Our `gtc_w32_mask` is void, which is the same observable behaviour on this
   platform (reg_w32_mask cannot fail); the void return is deliberate, not an oversight.

   #FAITHFUL-DEVIATION(frame range latch) — DEVIATIONS §B B55, W1282 (TASKS #777 R6): ours first
   reads GTC_FRM_RANGE (gtc+0x2D8, not a clear-on-read register) into gtc_frm_latch with the
   jiffies of the read and a count — the whole period that is about to end — so a reader of
   gtc_ll_frm_range_get gets a finished period, never a window of random age, and needs no copy
   of the PSM thread's rule for when the reset runs. 7.5.1's write follows unchanged. Writer:
   the PSM thread only (psm_fsm_thread, CPU0 island); reader: the alarm view (CPU0 island); the
   kernel is non-preemptible and neither runs in an interrupt, so the three stores are seen
   together. No lock, no write added.
   #FAITHFUL-DEVIATION(pon shared load): the shared-fibre engine (drv_onu_pon_load.c) also resets
   the trackers, about eight times a period, for its short windows; the word read here is handed to
   onu_pon_load_take_frm_period, which folds it with every window's word of the period and returns
   the whole period's envelope — what this read gave before the windows existed (B55's row says
   what is lost: the BW maps between a read and its pulse).
*/
static struct {
	uint32_t range;		/* GTC_FRM_RANGE's envelope over the period that just ended */
	unsigned long at;	/* jiffies of that read */
	uint32_t resets;	/* gtc_frm_reset calls since load (0: range / at not set yet) */
} gtc_frm_latch;

void gtc_frm_reset(void)
{
	/*@ #FAITHFUL-DEVIATION(frame range latch) — B55: the finished period, read before the reset and folded with the
	   short windows the shared-fibre engine cut out of it (#FAITHFUL-DEVIATION(pon shared load)) */
	WRITE_ONCE(gtc_frm_latch.range, onu_pon_load_take_frm_period(gtc_r32(upstr_gtc_frm_range)));
	WRITE_ONCE(gtc_frm_latch.at, jiffies);
	WRITE_ONCE(gtc_frm_latch.resets, gtc_frm_latch.resets + 1U);
	gtc_w32_mask(0, GTC_BWMT_CTRL_RST_MIN | GTC_BWMT_CTRL_RST_MAX,
		     upstr_gtc_bwmt_ctrl);
}

/*@*
   Enable or disable the upstream transmitter (GTC_USCON.USEN).

   #FAITHFUL-PORT of the 7.5.1 oracle `gtc_us_tx_control` @0x55fa4 (84 B), decoded personally
   2026-08-27. The oracle is BRANCH-FREE; the whole point of the sequence is a bit-0
   set-or-clear that preserves the other 31 bits:

       55fbc  addiu $16, $16, 0x114        -> GTC + 0x114 = upstr_gtc_uscon
       55fc4  jal   onu_register_read  [delay: move $4,$16]
       55fcc  sltiu $3, $17, 0x1           -> $3 = (arg == 0)
       55fd0  sltu  $5, $zero, $17         -> $5 = (arg != 0)
       55fdc  nor   $3, $zero, $3          -> $3 = ~(arg == 0)
       55fe8  and   $2, $2, $3             -> clear bit 0 iff arg == 0
       55fec  or    $5, $2, $5             -> set   bit 0 iff arg != 0
       55ff0  j     onu_register_write [delay: addiu $sp,$sp,0x20]   <- TAIL CALL

   ⇒ `reg = (reg & ~USEN) | (enable ? USEN : 0)`, i.e. exactly gtc_w32_mask's contract.
   0x114 is `upstr_gtc_uscon` and bit 0 is GTC_USCON_USEN (drv_onu_reg_gtc.h:1714).

   ⚠ ANY NON-ZERO ENABLES. The argument is read at 0x55fb8 with NO `andi` and NO `seb`, and
   the test is `sltu $zero, $17` on the FULL 32-bit word — so 0x100 enables, and truncating
   the parameter to 8 bits or comparing against 1 would both diverge. The `int` parameter and
   the `!= 0` test below reproduce that.

   ⛔⛔ THIS IS NOT OUR `gtc_tx_control`, AND MERGING THEM WOULD BE A DEFECT. The oracle holds
   BOTH symbols: `gtc_tx_control` @0x56E3C (192 B) does its own read/write pair, and
   re_callees shows it does NOT call this one. Our `gtc_tx_control` (232 B) is the port of
   THAT function (#158 / patch 999n) and additionally calls
   `gtc_ploam_request_only_enable()` and `onu_udelay(1000)` — side effects the PSM path must
   not incur. Keep the two separate.
*/
void gtc_us_tx_control(const int enable)
{
	gtc_w32_mask(GTC_USCON_USEN, (enable != 0) ? GTC_USCON_USEN : 0,
		     upstr_gtc_uscon);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_bwmstat_get @0x57564, 16 B (ours 16 B).
	   One read of GTC_BWMSTAT (0xBDC002E0) returned RAW: a0 <- gtc+0x2e0 in the DELAY
	   SLOT @0x57570 of `j onu_register_read` @0x5756c — no mask, no shift, so
	   onu_register_read's $2 is the return value directly. */
uint32_t gtc_ll_bwmstat_get(void)
{
	return gtc_r32(upstr_gtc_bwmstat);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_bwmstat_set @0x57574, 20 B (ours 20 B).
	   Writes the argument to GTC_BWMSTAT (0xBDC002E0): `move $5,$4` @0x5757c, a0 <-
	   gtc+0x2e0 in the DELAY SLOT @0x57584 of `j onu_register_write` @0x57580.
	   GTC_BWMSTAT is write-1-to-clear (header: bits "cleared upon writing a 1B"), so
	   this is an ACK of the same register gtc_ll_bwmstat_get reads at 0x57570. */
void gtc_ll_bwmstat_set(uint32_t val)
{
	gtc_w32(val, upstr_gtc_bwmstat);
}

/*@ #FAITHFUL-DEVIATION(gtc alarm view) — DEVIATIONS §B B39, TASKS #546 (W638 §7, W653 §2).
   The gtcag (gtc_alarm_get) hardware fields that have an interrupt LATCH, in gtcag's reply order (physical_equipment_error,
   which has no source, is skipped). Per field: its latch register + bit(s) and, for a LEVEL field, the DSSTAT_1 test gtcag
   applies ((dsstat & lvl_mask) == lvl_val); lvl_mask 0 = gtcag reports the latch itself. Bit names: drv_onu_reg_gtc.h. */
struct gtc_alarm_latch {
	const char *name;	/* gtc_alarm_get's own field name (its usage[] text and reply) */
	uint32_t reg;		/* GTC_ALARM_LATCH_* */
	uint32_t latch;		/* the latch bit(s) in that register */
	uint32_t lvl_mask;	/* DSSTAT_1 bits gtcag tests for the CURRENT value; 0 = the latch is the value */
	uint32_t lvl_val;
};
static const struct gtc_alarm_latch gtc_alarm_latch_tbl[] = {
	{ "sig_fail", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_SF, GTC_DSSTAT_1_SF, GTC_DSSTAT_1_SF },
	{ "sig_degrade", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_SD, GTC_DSSTAT_1_SD, GTC_DSSTAT_1_SD },
	{ "loss_of_signal", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_DLOS, GTC_DSSTAT_1_DLOS, GTC_DSSTAT_1_DLOS },
	{ "loss_of_gem_frame", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GEMLOF, 0, 0 },
	{ "gem_frame_starvation", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GEMSTV, 0, 0 },
	{ "loss_of_gtc_frame", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GTCLOF, GTC_DSSTAT_1_STATE_MASK, 0 },
	{ "loss_of_gtc_superframe", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_GTCLSF, GTC_DSSTAT_1_SFSTATE_MASK, 0 },
	{ "ploam_rx_error", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_RXCRCE, GTC_DSSTAT_1_RXCRCE, GTC_DSSTAT_1_RXCRCE },
	{ "ploam_rx_buffer_error", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_RXOFL, GTC_DSSTAT_1_RXOFL, GTC_DSSTAT_1_RXOFL },
	{ "ploam_tx_buffer_error", GTC_ALARM_LATCH_USISTAT, GTC_USISTAT_TXOFL, 0, 0 },
	{ "counter_overflow", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_CNTOFL, 0, 0 },
	{ "plen_warning", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_PLWARN, GTC_DSSTAT_1_PLSTAT_MASK, GTC_DSSTAT_1_PLSTAT_WARN },
	{ "plen_error", GTC_ALARM_LATCH_DSISTAT, GTC_DSISTAT_1_PLERR, GTC_DSSTAT_1_PLSTAT_MASK, GTC_DSSTAT_1_PLSTAT_ERR },
	{ "loss_of_allocation", GTC_ALARM_LATCH_BWMSTAT, 0xFFFFFFFF, 0, 0 },	/* gtcag reports the whole word */
};
/* index = row of gtc_alarm_latch_tbl (only ever walked by a loop bounded by ARRAY_SIZE of that table) */
static atomic_t gtc_alarm_latch_acks[ARRAY_SIZE(gtc_alarm_latch_tbl)];
static atomic_t gtc_alarm_latch_resets;
/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39, TASKS #626: the BWMSTAT acknowledges BY BIT. loss_of_allocation_acks counts an
   acknowledge of ANY bit, so a run where it climbs by thousands a second (anime4000's OLT stick, r653: 49.7 M by 8443 s,
   every other OLT 0) cannot say WHICH BW-map check failed — and gtc_us_handle's start-offset scheme detector counts only
   STOP (bit 4) and TCOVLP+PLOGAP together (bits 7:6, oracle @0x3f44c-0x3f480). Index = the bit; the ten defined bits of
   GTC_BWMSTAT (drv_onu_reg_gtc.h): OVH_SZ, DAT_SZ, PAR_SZ, START, STOP, MIN_TC, PLOGAP, TCOVLP, NO_GEM, SWT. */
static const char *const gtc_bwmstat_bit_name[] = {
	"ovh_sz", "dat_sz", "par_sz", "start", "stop", "min_tc", "plogap", "tcovlp", "no_gem", "swt"
};
static atomic_t gtc_bwmstat_bit_acks[ARRAY_SIZE(gtc_bwmstat_bit_name)];
/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39, TASKS #626: gtc_us_handle's acknowledges of USISTAT MINSST (bit 10; 7.5.1
   only debug-prints it). FRM_RANGE's MIN is sticky over EVERY BW map seen, so MINSST also fires on a working OLT (the live
   Huawei, 2026-10-18): a diagnostic count only, never a decision input (B50, r656, withdrawn in r657). */
static atomic_t gtc_usistat_minsst_acks;

/* Called right before an EXISTING acknowledge, with the value that acknowledge writes (W1C: exactly the bits it clears). */
void gtc_ll_alarm_latch_acked(const unsigned int reg, const uint32_t acked)
{
	unsigned int i;

	if (!acked)
		return;
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++)
		if (gtc_alarm_latch_tbl[i].reg == reg && (acked & gtc_alarm_latch_tbl[i].latch))
			atomic_inc(&gtc_alarm_latch_acks[i]);
	if (reg == GTC_ALARM_LATCH_BWMSTAT)	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39, TASKS #626 */
		for (i = 0; i < ARRAY_SIZE(gtc_bwmstat_bit_acks); i++)
			if (acked & (1U << i))
				atomic_inc(&gtc_bwmstat_bit_acks[i]);
	if (reg == GTC_ALARM_LATCH_USISTAT && (acked & GTC_USISTAT_MINSST))	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39 */
		atomic_inc(&gtc_usistat_minsst_acks);
}

/* Called right before a BLIND clear (an all-ones write with no read in front of it). */
void gtc_ll_alarm_latch_reset(void)
{
	atomic_inc(&gtc_alarm_latch_resets);
}

	/*@ #FAITHFUL-PORT: oracle gtc_ll_cfg_get @0x575e8, 52 B — ONE argument, ONE read:
	   *a0 = GTC_BERRINTV (0xBDC0001C), `addiu $4,$2,0x1c` @0x57604 in the jal DELAY SLOT,
	   `sw $2,0x0($16)` @0x57608. Its SINGLE oracle caller gtc_cfg_get @0x3d8c8 passes only
	   the struct base ($16, delay slot @0x3d8f4) after `memset(param,0,0x3a)` @0x3d8e8, so
	   bip_error_interval sits at struct gtc_cfg offset 0 — which ours matches. Ours is the
	   same shape and the same 52 B since #149 (see the note in the body). */
/*@* Drain the downstream PLOAM FIFO.

    #FAITHFUL-PORT (#149): oracle gtc_ploam_rd_flush @0x54f24, 100 B. Structure is a
    while-loop with the test at the TOP (the oracle jumps straight to it: `j 0x54f64`
    @0x54f38): read GTC_DSSTAT_1 (gtc+0x000, `lw $4,0($17)` with NO displacement @0x54f68),
    `andi $2,$2,0x1` @0x54f6c = RXDAT, and while set read GTC_MRX_1/2/3
    (gtc+0x060/0x064/0x068 — `addiu $4,$4,0x60/0x64/0x68` @0x54f48/0x54f54/0x54f60),
    DISCARDING the values. Reading MRX_3 is what pops the FIFO entry.

    #FAITHFUL-DEVIATION(unmarked-census 2026-09-05) — marker added; prose unchanged.
    ⭐ CORROBORATED INDEPENDENTLY 2026-09-05 by W206_GTC_LOOP_SCREEN.md, which screened all 113
    `gtc_*` functions and classed the ORACLE's gtc_ploam_rd_flush @0x54f24 as CLASS C — "no
    `slt*` at all; no store, no counter in the loop body". The justification below therefore
    rests on two independent decodes, not one.
    ⚠ DELIBERATE BOUNDED DIVERGENCE: the oracle's loop is UNBOUNDED, so a wedged RXDAT hangs
    stock in a kernel context. The bound is `++guard > 2 * MAX_PLOAM_TX_FIFO' (256), i.e. the
    ERR fires after the 257th message read (W589: $17 = 0x101 counted down per body); MAX_PLOAM_TX_FIFO
    is this file's SOFTWARE upstream queue size, reused as a number — nothing in this file
    sources the depth of the DOWNSTREAM hardware PLOAM FIFO. That 257 is never reached on
    working hardware is therefore an INFERENCE (the FIFO being shallower than 256); the bound
    prevents an unkillable spin if the GTC ever wedges. Same reasoning as patch 950's gpio
    claim mask: a literal transcription would be wrong for OUR kernel, not for the vendor's. */
void gtc_ploam_rd_flush(void)
{
	uint32_t guard = 0;

	while (gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_RXDAT) {
		(void)gtc_r32(downstr_gtc_mrx_1);
		(void)gtc_r32(downstr_gtc_mrx_2);
		(void)gtc_r32(downstr_gtc_mrx_3);
		if (++guard > 2U * MAX_PLOAM_TX_FIFO) {
			ONU_DEBUG_ERR("PLOAM Rx flush did not drain (RXDAT stuck)");
			break;
		}
	}
}

/*@* Invalidate a pending AES key switchover.

    #FAITHFUL-PORT (#149): oracle gtc_key_switching_time_invalidate @0x56610, 60 B, decoded
    instruction by instruction: read GTC_SFCNT (gtc+0x03c, `addiu $4,$4,0x3c` @0x56628 in the
    jal delay slot) = the LIVE superframe counter; `addiu $2,$2,-0x1` @0x56638 = minus one;
    `ext $5,$2,0x0,0x1e` @0x5663c = mask to 30 bits; then TAIL-JUMP (`j` @0x56644, not `jal`)
    to onu_register_write with a0 = gtc+0x050 (`addiu $4,$4,0x50` @0x56640).
    Net effect: park the switchover time one superframe BEHIND the live counter. Whether that
    CANCELS it depends on the hardware comparator, which no source here documents
    (drv_onu_reg_gtc.h:82-84 says only "the Superframe count value for next key change"): with
    an "already passed" test it never fires; with an EQUALITY test it fires when the 30-bit
    counter comes round again, 2^30 superframes (~37.3 h) later. Faithful either way.
    The same 30-bit ext on the same register appears in gtc_switching_time_set
    @0x56564 — two oracle sites, one field width, which is what confirms the width.
    ⚠ Was MISSING ENTIRELY from our tree (verified: absent from our .ko, zero source
    references), so our port could not invalidate a pending key switchover at all. */
void gtc_key_switching_time_invalidate(void)
{
	gtc_w32((gtc_r32(downstr_gtc_sfcnt) - 1) & 0x3FFFFFFF,
		downstr_aes_key_switch);
}

void gtc_ll_cfg_get(uint32_t *berrintv)
{
	/*@ #FAITHFUL-PORT (#149): ONE read, matching the oracle @0x575e8 (52 B, one argument):
	   GTC_BERRINTV (gtc+0x01c, `addiu $4,$2,0x1c` @0x57604, store @0x57608). Ours was 2-arg
	   and ALSO read GTC_RTIME_3 (gtc+0x108) — that extra read plus the extra saved register
	   was the entire +36 B, and the oracle's gtc_ll_cfg_get never references +0x108. Harmless
	   (RTIME_3 is a plain control register that gtc_ll_init programs to 0xa2 and nothing
	   clears on read) but it was one GTC bus read per gtc_cfg_get that stock does not make,
	   and the exported prototype differed from 7.5.1's. Our only caller discarded the value. */
	*berrintv = gtc_r32(downstr_gtc_berrintv);
}

/*@ GTC_RST_ROGUE packs TWO independent rogue-message triggers (divergence D61):
     bits  0-7  MSG_USRST  upstream-reset message id
     bits  8-10 RPT_USRST  upstream-reset repeat count
     bits 16-23 MSG_RST    device-reset message id      <- 7.5.1, unused before patch 680
     bits 24-26 RPT_RST    device-reset repeat count    <- 7.5.1, unused before patch 680
     bit  12    EN         reception enable
   The device-reset MASK/OFFSET constants were ALREADY defined in drv_onu_reg_gtc.h
   (:1456-1462) and referenced by nothing, which is the strongest kind of corroboration
   that the oracle's 5-argument gtc_rogue_set is the right shape: the register map was
   annotated for it all along and only the 4.5.0 caller was short. */
/*@ ⚠ THE REPEAT COUNT IS NOT STORED RAW (patch 690). The oracle maps the API's repeat count
   1/2/3 onto the 3-bit register field as 0x1/0x4/0x7 — i.e. "after 1, 4 or 7 repeats" — and
   decodes it back the same way. Evidence, gtc_rogue_set @0x57698: the upstream field is built
   from the literals 0x100 / 0x400 / 0x700 (0x576b8, 0x576c8, 0x576cc) and the device field from
   lui 0x100 / 0x400 / 0x700 (0x57700, 0x576f4, 0x5770c). Decode in gtc_rogue_get @0x57734:
   `ext $3,$2,8,3` then raw<4 -> 1 (0x57784/0x5778c), raw==7 -> 3 (0x57798/0x577a8), else -> 2.
   Both 4.5.0 AND patch 680 packed the RAW value, so an API repeat of 2 landed as 0x2 in a field
   where the hardware expects 0x4. Inert fiber-less (rogue-ONU detection needs an OLT) but
   load-bearing the moment fiber is attached. Corrected here in BOTH directions. */
static uint32_t gtc_rogue_rpt_encode(const uint32_t rpt)
{
	switch (rpt) {
	case 1:  return 0x1;
	case 2:  return 0x4;
	case 3:  return 0x7;
	default: return 0x1;	/* unreachable: gtc_cfg_set range-checks {1,2,3} first */
	}
}

static uint32_t gtc_rogue_rpt_decode(const uint32_t raw)
{
	if (raw < 4)
		return 1;
	if (raw == 7)
		return 3;
	return 2;
}

void gtc_rogue_set(const uint32_t msg_id_usrst, const uint32_t msg_rpt_usrst,
                  const uint32_t msg_id_rst, const uint32_t msg_rpt_rst,
                  const uint32_t msg_enable)
{
	uint32_t val = msg_id_usrst & GTC_RST_ROGUE_MSG_USRST_MASK;

	/* ⚠ The oracle ALSO has a silent no-op exit here: for rpt outside {1,2,3} it does
	   `jr $ra` at 0x5772c with $2 never assigned — a garbage return AND no register write
	   at all. gtc_cfg_set pre-validates both repeat counts (-5), so that path is
	   unreachable from the ioctl. We do not reproduce the garbage return; we do not
	   "improve" on it either — the encode helper simply cannot emit an invalid field. */
	val |= ((gtc_rogue_rpt_encode(msg_rpt_usrst) << GTC_RST_ROGUE_RPT_USRST_OFFSET)
		& GTC_RST_ROGUE_RPT_USRST_MASK);
	val |= ((msg_id_rst << GTC_RST_ROGUE_MSG_RST_OFFSET) & GTC_RST_ROGUE_MSG_RST_MASK);
	val |= ((gtc_rogue_rpt_encode(msg_rpt_rst) << GTC_RST_ROGUE_RPT_RST_OFFSET)
		& GTC_RST_ROGUE_RPT_RST_MASK);
	if(msg_enable)
		val |= GTC_RST_ROGUE_EN;
	gtc_w32(val, downstr_gtc_rst_rogue);
}

void gtc_rogue_get(uint32_t *msg_id_usrst, uint32_t *msg_rpt_usrst,
                  uint32_t *msg_id_rst, uint32_t *msg_rpt_rst,
                  uint32_t *msg_enable)
{
	uint32_t val;
	val = gtc_r32(downstr_gtc_rst_rogue);
	*msg_id_usrst = val & GTC_RST_ROGUE_MSG_USRST_MASK;
	*msg_rpt_usrst = gtc_rogue_rpt_decode(
		(val & GTC_RST_ROGUE_RPT_USRST_MASK) >> GTC_RST_ROGUE_RPT_USRST_OFFSET);
	*msg_id_rst = (val & GTC_RST_ROGUE_MSG_RST_MASK) >> GTC_RST_ROGUE_MSG_RST_OFFSET;
	*msg_rpt_rst = gtc_rogue_rpt_decode(
		(val & GTC_RST_ROGUE_RPT_RST_MASK) >> GTC_RST_ROGUE_RPT_RST_OFFSET);
	if(val & GTC_RST_ROGUE_EN)
		*msg_enable = true;
	else
		*msg_enable = false;
}


#if defined(INCLUDE_DUMP)

#ifdef INCLUDE_DEBUG_SUPPORT
struct bwm_entry {
	uint32_t addr, read, ptr;
};

#define MAX_BWM_ENTRIES 1024	/*@ x 12 B = 0x3000, the oracle's IFXOS_MemAlloc size @0x57f5c */
#endif

/*@ #FAITHFUL-DEVIATION(gtc latch shadow): what a view prints for a latch — the shadow (which the
   caller has just refreshed with a fresh read), zeroed afterwards only by the clearing view. */
static uint32_t gtc_latch_take(uint32_t *shadow, const bool clear)
{
	const uint32_t val = *shadow;

	if (clear)
		*shadow = 0;
	return val;
}

/*@ #FAITHFUL-DEVIATION(gtc latch shadow) — DEVIATIONS §B, user D4 (W410 G-03). The oracle's gtc_dump
   @0x57828 is ONE destructive view. It is now two, sharing this body:
     /proc/driver/onu/gtc        (gtc_dump,       clear = false) — prints the three latch shadows and
                                 does NOT drain the bandwidth-map trace buffer;
     /proc/driver/onu/gtc_clear  (gtc_dump_clear, clear = true)  — the oracle's behaviour: prints the
                                 latches (shadow | fresh read), zeroes the shadows, drains and prints
                                 the BW-map capture.
   Every register read, its order and every printed line are otherwise the oracle's; the only
   output differences are the three latch values (shadow instead of the bare read — equal to the
   bare read whenever nothing else read the latch since the last gtc_clear) and, in the
   non-draining view, one line in place of the BW-map capture.
   __always_inline on purpose: each /proc callback then carries its own complete body with
   `clear' folded, so what gtc_dump and gtc_dump_clear each read (GTC_BWMB_RD, IFXOS_MemAlloc)
   is visible per symbol instead of behind a tail-call stub (DEVIATIONS B12's class). */
static __always_inline void gtc_dump_view(struct seq_file *s, const bool clear)
{
	uint32_t i = 0;
	uint32_t addr, read, ptr;

	seq_printf(s, "gtc_dsstat_1,"
			"gtc_dsdelstat,"
			"gtc_dlos,"
			"gtc_sfwin\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsstat_1));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsdelstat));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dlos));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_sfwin));

	seq_printf(s, "gtc_sdwin,"
			"gtc_sfthr,"
			"gtc_sdthr,"
			"gtc_berrintv\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_sdwin));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_sfthr));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_sdthr));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_berrintv));

	seq_printf(s, "gtc_gemstintv,"
			"gtc_pltout,"
			"gem_rstat,"
			"gtc_dstest_1\n");
	seq_printf(s, "%08x", gtc_r32(downstr_gtc_gemstintv));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_pltout));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_rstat));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_dstest_1));

	seq_printf(s, "gtc_dstest_2,"
			"gtc_scon,"
			"gtc_dscon_1,"
			"gtc_sfcnt\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dstest_2));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_scon));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dscon_1));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_sfcnt));

	seq_printf(s, "aes_dekey[0],"
			"aes_dekey[1],"
			"aes_dekey[2],"
			"aes_dekey[3]\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_aes_dekey[0]));
	seq_printf(s, "%08x,", gtc_r32(downstr_aes_dekey[1]));
	seq_printf(s, "%08x,", gtc_r32(downstr_aes_dekey[2]));
	seq_printf(s, "%08x\n", gtc_r32(downstr_aes_dekey[3]));

	seq_printf(s, "gtc_id,"
			"gtc_dsistat_1,"
			"gtc_dsimask_1,"
			"gtc_dscntrstat\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_id));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsistat_1));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_dsimask_1));
	(void)gtc_dscntrstat_rd();	/*@ #FAITHFUL-DEVIATION(gtc latch shadow) */
	seq_printf(s, "%08x\n", gtc_latch_take(&gtc_dscntrstat_shadow, clear));

	seq_printf(s, "gtc_berrcnt,"
			"gem_herr_1,"
			"gem_herr_2,"
			"gem_bwmcerr\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_berrcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_herr_1));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_herr_2));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gem_bwmcerr));

	seq_printf(s, "gem_bwmuerr,"
			"gem_rxfcnt,"
			"gem_rxbcnt,"
			"gtc_fcerrcnt\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_bwmuerr));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_rxfcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gem_rxbcnt));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_fcerrcnt));

	seq_printf(s, "gtc_fuerrcnt,"
			"gtc_frcnt,"
			"gtc_frcbcnt,"
			"gtc_rst_rogue\n");
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_fuerrcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_frcnt));
	seq_printf(s, "%08x,", gtc_r32(downstr_gtc_frcbcnt));
	seq_printf(s, "%08x\n", gtc_r32(downstr_gtc_rst_rogue));

	seq_printf(s, "gtc_rtime_1,"
			"gtc_rtime_2,"
			"gtc_rtime_3,"
			"gtc_usstat\n");
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_rtime_1));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_rtime_2));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_rtime_3));
	(void)gtc_usstat_rd();		/*@ #FAITHFUL-DEVIATION(gtc latch shadow) */
	seq_printf(s, "%08x\n", gtc_latch_take(&gtc_usstat_shadow, clear));

	seq_printf(s, "gtc_usestat,"
			"gtc_uscon,"
			"gtc_ushdl,"
			"gtc_usistat,"
			"gtc_usimask\n");
	(void)gtc_usestat_rd();		/*@ #FAITHFUL-DEVIATION(gtc latch shadow) */
	seq_printf(s, "%08x,", gtc_latch_take(&gtc_usestat_shadow, clear));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_uscon));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_ushdl));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_usistat));
	seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_usimask));

	seq_printf(s, "gtc_laser,"
			"gtc_ustest,"
			"gtc_usfetch,"
			"gtc_start_offset\n");
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_laser));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_ustest));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_usfetch));
	seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_start_offset));

	seq_printf(s, "gtc_frm_range,"
			"gtc_all_tc,"
			"gtc_rej_tc\n");
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_frm_range));
	seq_printf(s, "%08x,", gtc_r32(upstr_gtc_all_tc));
	seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_rej_tc));

#ifdef INCLUDE_DEBUG_SUPPORT
	seq_printf(s, "upstr_gtc_bwmaprh, upstr_gtc_bwmaprl\n");
	for (i = 0; i < 32; i++) {
		seq_printf(s, "%08x-", gtc_r32(upstr_gtc_bwmaprh[i]));
		seq_printf(s, "%08x\n", gtc_r32(upstr_gtc_bwmaprl[i]));
	}

	/*@ #FAITHFUL-DEVIATION(gtc latch shadow): each GTC_BWMB_RD read below advances GTC_BWMB_AD
	   ("After read access the GTC_BWMB_AD register is incremented", drv_onu_reg_gtc.h), i.e. the
	   capture consumes the trace. The non-draining view prints the two pointers (plain reads, as
	   the loop's own) and leaves the entries for gtc_clear. */
	if (!clear) {
		addr = gtc_r32(upstr_gtc_bwmb_ad) & GTC_BWMB_AD_ADDR_MASK;
		ptr = gtc_r32(upstr_gtc_bwmptr_act) & GTC_BWMPTR_ACT_RD_MASK;
		seq_printf(s, "bwmap not drained here (bwmb_ad %03x, bwmptr_act %03x): "
			   "read /proc/driver/onu/gtc_clear\n", addr, ptr);
		return;
	}

	/*@ #FAITHFUL-999zzzzw4 (W390 §gtc_dump): 7.5.1 allocates the capture per call — IFXOS_MemAlloc(0x3000) @0x57f58
	   BEFORE the two pointer reads, skips the section when that fails (`beqz' @0x57f80), captures only when
	   addr != ptr and frees it @0x58058. Ours kept a file-static buffer and re-printed the previous capture
	   when nothing new had arrived. */
	{
	struct bwm_entry *bwm_entries =
		IFXOS_MemAlloc(MAX_BWM_ENTRIES * sizeof(struct bwm_entry));
	uint32_t bwm_len = 0;

	addr = gtc_r32(upstr_gtc_bwmb_ad) & GTC_BWMB_AD_ADDR_MASK;
	ptr = gtc_r32(upstr_gtc_bwmptr_act) & GTC_BWMPTR_ACT_RD_MASK;

	if (bwm_entries == NULL)
		return;

	if (addr != ptr) {
		seq_printf(s, "bwmap dump\n");
		/* new data available, read first into buffer */
		while (addr != ptr) {
			read = gtc_r32(upstr_gtc_bwmb_rd);
			bwm_entries[bwm_len].addr = addr;
			bwm_entries[bwm_len].ptr = ptr;
			bwm_entries[bwm_len].read = read;
			addr = gtc_r32(upstr_gtc_bwmb_ad) &
			    GTC_BWMB_AD_ADDR_MASK;
			ptr = gtc_r32(upstr_gtc_bwmptr_act) &
			    GTC_BWMPTR_ACT_RD_MASK;
			bwm_len++;
			if (bwm_len >= MAX_BWM_ENTRIES)
				break;
		}
	}

	for (i = 0; i < bwm_len; i++)
		seq_printf(s, "%08x %08x %08x\n", bwm_entries[i].addr,
						  bwm_entries[i].ptr,
						  bwm_entries[i].read);

	IFXOS_MemFree(bwm_entries);
	}
#endif
}

/*@ #FAITHFUL-DEVIATION(gtc latch shadow): /proc/driver/onu/gtc — non-destructive */
void gtc_dump(struct seq_file *s)
{
	gtc_dump_view(s, false);
}

/*@ #FAITHFUL-DEVIATION(gtc latch shadow): /proc/driver/onu/gtc_clear — the oracle's one-shot view */
void gtc_dump_clear(struct seq_file *s)
{
	gtc_dump_view(s, true);
}

/*@ #FAITHFUL-DEVIATION(frame range latch) — DEVIATIONS §B B55, W1282: the latch gtc_frm_reset keeps, and the register now
   (one read of GTC_FRM_RANGE, not clear-on-read). Called on the CPU0 island, as is the only writer (see gtc_frm_reset). */
static void gtc_ll_frm_range_get(struct gtc_frm_range *r)
{
	r->resets = READ_ONCE(gtc_frm_latch.resets);
	r->last = READ_ONCE(gtc_frm_latch.range);
	r->last_age_ms = r->resets ? jiffies_to_msecs(jiffies - READ_ONCE(gtc_frm_latch.at)) : 0U;
	r->now = gtc_r32(upstr_gtc_frm_range);
}

/*@ #FAITHFUL-DEVIATION(gtc alarm view) — DEVIATIONS §B B39, TASKS #546 (W638 §7, W653 §2.1 = the format).
   /proc/driver/onu/gtc_alarm. READ-ONLY: four direct status reads, none clear-on-read (W653 §2.3) — USSTAT, USESTAT,
   DSCNTRSTAT, MRX3 and BWMB_RD are NOT read, and gtc_ll_alarm_get is not called; no write, no lock, no sleep.
   The current values use gtc_alarm_get's own formulas (drv_onu_gtc.c), WITHOUT its acknowledge. A fifth read,
   GTC_FRM_RANGE, comes with B55's lines at the end (gtc_ll_frm_range_get). */
void gtc_ll_alarm_view(struct seq_file *s, const uint32_t ploam_alarm)
{
	struct gtc_frm_range frm;
	uint32_t ds, dsi, usi, bwm, word, cur, any;
	unsigned int i;

	if (gtc == NULL)
		return;
	ds = gtc_r32(downstr_gtc_dsstat_1);
	dsi = gtc_r32(downstr_gtc_dsistat_1);
	usi = gtc_r32(upstr_gtc_usistat);
	bwm = gtc_r32(upstr_gtc_bwmstat);

	/* gtcag's summary: the OR of the 14 hardware fields and the five PLOAM alarms (drv_onu_gtc.c gtc_alarm_get) */
	any = ploam_alarm & (PLOAM_ALARM_DIS | PLOAM_ALARM_DACT | PLOAM_ALARM_MIS | PLOAM_ALARM_MEM | PLOAM_ALARM_SUF);
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++) {
		const struct gtc_alarm_latch *t = &gtc_alarm_latch_tbl[i];

		word = t->reg == GTC_ALARM_LATCH_DSISTAT ? dsi : t->reg == GTC_ALARM_LATCH_USISTAT ? usi : bwm;
		any |= t->lvl_mask ? ((ds & t->lvl_mask) == t->lvl_val) : (word & t->latch);
	}

	seq_printf(s, "dsstat_1=0x%08x\ndsistat_1=0x%08x\nusistat=0x%08x\nbwmstat=0x%08x\nalarm=%u\n",
		   ds, dsi, usi, bwm, any ? 1U : 0U);
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++) {
		const struct gtc_alarm_latch *t = &gtc_alarm_latch_tbl[i];

		word = t->reg == GTC_ALARM_LATCH_DSISTAT ? dsi : t->reg == GTC_ALARM_LATCH_USISTAT ? usi : bwm;
		if (t->lvl_mask)
			cur = (ds & t->lvl_mask) == t->lvl_val ? 1U : 0U;
		else if (t->reg == GTC_ALARM_LATCH_BWMSTAT)
			cur = word;	/* gtcag: loss_of_allocation = the BWMSTAT word */
		else
			cur = (word & t->latch) ? 1U : 0U;
		if (t->reg == GTC_ALARM_LATCH_BWMSTAT)	/* gtcag's order: physical_equipment_error (never written) first */
			seq_printf(s, "physical_equipment_error=0\n");
		seq_printf(s, "%s=%u\n", t->name, cur);
	}
	seq_printf(s, "ploam_dis=%u\nploam_dact=%u\nploam_mis=%u\nploam_mem=%u\nploam_suf=%u\n",
		   (ploam_alarm & PLOAM_ALARM_DIS) ? 1U : 0U, (ploam_alarm & PLOAM_ALARM_DACT) ? 1U : 0U,
		   (ploam_alarm & PLOAM_ALARM_MIS) ? 1U : 0U, (ploam_alarm & PLOAM_ALARM_MEM) ? 1U : 0U,
		   (ploam_alarm & PLOAM_ALARM_SUF) ? 1U : 0U);
	for (i = 0; i < ARRAY_SIZE(gtc_alarm_latch_tbl); i++) {
		const struct gtc_alarm_latch *t = &gtc_alarm_latch_tbl[i];

		word = t->reg == GTC_ALARM_LATCH_DSISTAT ? dsi : t->reg == GTC_ALARM_LATCH_USISTAT ? usi : bwm;
		seq_printf(s, "%s_latch=%u\n%s_acks=%u\n", t->name, (word & t->latch) ? 1U : 0U,
			   t->name, (uint32_t)atomic_read(&gtc_alarm_latch_acks[i]));
	}
	seq_printf(s, "latch_resets=%u\n", (uint32_t)atomic_read(&gtc_alarm_latch_resets));
	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39, TASKS #626: the BWMSTAT acknowledges by bit (see gtc_bwmstat_bit_acks) */
	for (i = 0; i < ARRAY_SIZE(gtc_bwmstat_bit_acks); i++)
		seq_printf(s, "bwmstat_%s_acks=%u\n", gtc_bwmstat_bit_name[i],
			   (uint32_t)atomic_read(&gtc_bwmstat_bit_acks[i]));
	/*@ #FAITHFUL-DEVIATION(gtc alarm view) — B39, TASKS #626: the USISTAT MINSST acknowledges */
	seq_printf(s, "usistat_minsst_acks=%u\n", (uint32_t)atomic_read(&gtc_usistat_minsst_acks));
	/*@ #FAITHFUL-DEVIATION(frame range latch) — B55, W1282: the last finished FRM_RANGE period (its age in ms) and the
	   running one; frm_range_last / _last_age_ms only once gtc_frm_reset has run */
	gtc_ll_frm_range_get(&frm);
	seq_printf(s, "frm_range_resets=%u\n", frm.resets);
	if (frm.resets)
		seq_printf(s, "frm_range_last=0x%08x\nfrm_range_last_age_ms=%u\n", frm.last, frm.last_age_ms);
	seq_printf(s, "frm_range_now=0x%08x\n", frm.now);
}

/*@ #FAITHFUL-DEVIATION(tcont grant view) — DEVIATIONS §B B41, TASKS #546 (W638 §6, W654, W653 §6 = the format).
   /proc/driver/onu/tcont_grant: the received upstream BW map, sampled. HEADER (drv_onu_reg_gtc.h): BWMAPRH[n]/RL[n]
   (gtc+0x1D8/0x258+4n) are "updated by hardware for every 125 microseconds and read-only by software for test
   purposes" — RH 23:12 Alloc-ID, 11:0 flags; RL 31:16 SSTART, 15:0 SSTOP (7.5.1's write twin gtc_forced_alloc_set
   @0x3e6e0 packs BWMAPWL/WH the same way and bounds stop >= start, < 0x4bef). GTC_TCONT[n] (gtc+0x158+4n): 11:0
   Alloc-ID, bit 12 USED. 7.5.1 reads BWMAPRH only in gtc_ll_bwmap_flags_get (entry 0's flags) and gtc_dump, BWMAPRL
   only in gtc_dump, writes neither (W654 Q3).
   READ-ONLY: direct registers, no select/index write in front of any read, none clear-on-read; no write at all —
   ⛔ never BWMT_CTRL (0x2DC) or the trace FIFO (BWMB_AD/RD 0x2EC/0x2F0). No lock. SLEEPS between samples
   (usleep_range), so process context only — a /proc read, nothing held but this open file's seq_file mutex.
   Per Alloc-ID, over the samples counted as hits (TASKS #626 step 1, W1179): hits, bytes, idx_mask, flags_or and the
   smallest / largest SSTART and SSTOP seen (the line's sstart_min= … sstop_max= tokens, printed when hits > 0) — the
   start the OLT grants each Alloc-ID, which the own-grant start offset needs. Kept from the values already decoded
   for bytes: no read added. */
#define GTC_TCG_SAMPLES		64	/* bytes_per_s = bytes / 64 samples x 8000 frames/s = bytes x 125 */
#define GTC_TCG_BPS_MUL		125
#define GTC_TCG_SLEEP_MIN_US	1000	/* random phase against the 125-us frame */
#define GTC_TCG_SLEEP_MAX_US	2000
#define GTC_TCG_IDS		24	/* record rows: worst-case output 24 x 175 B + a 184-B header = 4,384 B, one seq_file
					   pass in its first PAGE_SIZE buffer (16 KiB here; on 4 KiB pages seq_read would run the
					   whole sampling again with an 8 KiB buffer) */
#define GTC_TCG_NO_SLOT		32	/* "not in GTC_TCONT" */
#define GTC_TCG_SSTOP_LIMIT	0x4bf0	/* a 19,440-byte frame: byte index 0..0x4bef */
#define GTC_TCG_N		32	/* BWMAPRH/RL and GTC_TCONT entries */

struct gtc_tcg_rec {
	uint32_t alloc, slot, hits, bytes, idx_mask, flags_or;
	uint32_t sstart_min, sstart_max, sstop_min, sstop_max;	/* over the hits; set on the first hit */ /*@ W1179 */
};

struct gtc_tcg {
	struct gtc_tcg_rec rec[GTC_TCG_IDS];
	uint32_t n_rec;
	uint32_t tc0[GTC_TCG_N], tc1[GTC_TCG_N];	/* GTC_TCONT at the window's start / end */
	uint32_t prh[GTC_TCG_N], prl[GTC_TCG_N];	/* the previous sample, per entry */
};

/* the record of `alloc' (slot = its GTC_TCONT slot or GTC_TCG_NO_SLOT), added while there is room; NULL = full */
static struct gtc_tcg_rec *gtc_tcg_rec_get(struct gtc_tcg *t, const uint32_t alloc, const uint32_t slot)
{
	uint32_t i;

	for (i = 0; i < t->n_rec; i++)
		if (t->rec[i].alloc == alloc)
			return &t->rec[i];
	if (t->n_rec >= GTC_TCG_IDS)
		return NULL;
	t->rec[t->n_rec].alloc = alloc;
	t->rec[t->n_rec].slot = slot;
	return &t->rec[t->n_rec++];
}

void gtc_ll_tcont_grant_view(struct seq_file *s)
{
	struct gtc_tcg *t;
	struct gtc_tcg_rec *r;
	uint32_t n, i, rh, rl, sstart, sstop, used = 0, changed = 0;
	uint32_t nonzero = 0, torn = 0, invalid = 0, repeat = 0, dropped = 0;
	ktime_t t0, t1;

	if (gtc == NULL)
		return;
	t = IFXOS_MemAlloc(sizeof(*t));
	if (t == NULL) {
		seq_printf(s, "samples=0\n");
		return;
	}
	memset(t, 0, sizeof(*t));

	for (i = 0; i < GTC_TCG_N; i++) {
		t->tc0[i] = gtc_r32(upstr_gtc_tcont[i]);
		if (t->tc0[i] & GTC_TCONT_USED) {
			used |= 1U << i;
			(void)gtc_tcg_rec_get(t, t->tc0[i] & GTC_TCONT_ALLOCID_MASK, i);
		}
	}

	t0 = ktime_get();
	for (n = 0; n < GTC_TCG_SAMPLES; n++) {
		if (n)
			usleep_range(GTC_TCG_SLEEP_MIN_US, GTC_TCG_SLEEP_MAX_US);
		for (i = 0; i < GTC_TCG_N; i++) {
			rh = gtc_r32(upstr_gtc_bwmaprh[i]);
			rl = gtc_r32(upstr_gtc_bwmaprl[i]);
			if (gtc_r32(upstr_gtc_bwmaprh[i]) != rh) {	/* a hardware update fell between the reads */
				torn++;
				continue;
			}
			if (rh == 0 && rl == 0)
				continue;
			nonzero++;
			if (n && rh == t->prh[i] && rl == t->prl[i])
				repeat++;
			t->prh[i] = rh;
			t->prl[i] = rl;
			sstart = (rl & GTC_BWMAPRL_SSTART_MASK) >> GTC_BWMAPRL_SSTART_OFFSET;
			sstop = (rl & GTC_BWMAPRL_SSTOP_MASK) >> GTC_BWMAPRL_SSTOP_OFFSET;
			if (sstop < sstart || sstop >= GTC_TCG_SSTOP_LIMIT) {
				invalid++;
				continue;
			}
			r = gtc_tcg_rec_get(t, (rh & GTC_BWMAPRH_ALLOCID_MASK) >> GTC_BWMAPRH_ALLOCID_OFFSET,
					    GTC_TCG_NO_SLOT);
			if (r == NULL) {
				dropped++;
				continue;
			}
			if (r->hits == 0) {	/* the first hit: no range yet */
				r->sstart_min = r->sstart_max = sstart;
				r->sstop_min = r->sstop_max = sstop;
			} else {
				if (sstart < r->sstart_min)
					r->sstart_min = sstart;
				if (sstart > r->sstart_max)
					r->sstart_max = sstart;
				if (sstop < r->sstop_min)
					r->sstop_min = sstop;
				if (sstop > r->sstop_max)
					r->sstop_max = sstop;
			}
			r->hits++;
			r->bytes += sstop - sstart + 1;
			r->idx_mask |= 1U << i;
			r->flags_or |= rh & GTC_BWMAPRH_FLAGS_MASK;
		}
	}
	t1 = ktime_get();

	for (i = 0; i < GTC_TCG_N; i++) {
		t->tc1[i] = gtc_r32(upstr_gtc_tcont[i]);
		if (t->tc1[i] != t->tc0[i])
			changed = 1;
	}

	seq_printf(s, "samples=%u\nwindow_ns=%llu\nentries_nonzero=%u\nentries_torn=%u\nentries_invalid=%u\n"
		   "entries_repeat=%u\nids_dropped=%u\ntcont_used=0x%08x\ntcont_changed=%u\nids=%u\n",
		   GTC_TCG_SAMPLES, (unsigned long long)ktime_to_ns(ktime_sub(t1, t0)), nonzero, torn, invalid,
		   repeat, dropped, used, changed, t->n_rec);
	for (i = 0; i < t->n_rec; i++) {
		r = &t->rec[i];
		seq_printf(s, "alloc=%u slot=%u omcc=%u hits=%u bytes=%u bytes_per_s=%llu idx_mask=0x%08x flags_or=0x%03x",
			   r->alloc, r->slot, r->slot == GTC_TCG_N - 1 ? 1U : 0U, r->hits, r->bytes,
			   (unsigned long long)r->bytes * GTC_TCG_BPS_MUL, r->idx_mask, r->flags_or);
		if (r->hits)	/* a record seen only in GTC_TCONT has no range */
			seq_printf(s, " sstart_min=%u sstart_max=%u sstop_min=%u sstop_max=%u",
				   r->sstart_min, r->sstart_max, r->sstop_min, r->sstop_max);
		seq_printf(s, "\n");	/*@ seq_printf, not seq_puts: the view's callee set stays gate 2jf P7's */
	}
	IFXOS_MemFree(t);
}

#endif

/*! @} */

/*! @} */
