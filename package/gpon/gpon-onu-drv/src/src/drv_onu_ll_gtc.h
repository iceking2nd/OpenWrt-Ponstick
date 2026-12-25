/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_onu_ll_gtc_h
#define _drv_onu_ll_gtc_h

/** \addtogroup ONU_LL_REFERENCE GPON Low-level Functions
   @{
*/

/** \addtogroup ONU_LL_GTC GPON TC Layer Low-level Functions

   Low-level functions to access the GPON TC layer (GTC) hardware module.
   @{
*/

/**
   Initialize the PLOAM hardware

   \param ploam_ctx    The PLOAM context pointer.
   \param param        GTC initialization data

   \return
   - 0  Initialization successfully
   - -1    Error occurred during initialization
*/
int gtc_ll_init(struct ploam_context *ploam_ctx,
		const struct gtc_init_data *param);

/** Flush message FIFO

   \return -1 In case of error
   \return 0 If message FIFO was flushed
*/
int gtc_ploam_flush(void);

/** Read PLOAMd message from the device PLOAMd FIFO

    Returns filtered messages (with 0 < msg_id < 21) that directed to us or
    broadcast!

   \param msg_curr  Pointer to ploam_msg where received message
                    will be placed
   \param msg_prev Pointer to ploam_msg of the previous received message
   \param ds_repeat_count will contain how often this message was repeated

   \return -1 If no message (or all messages in FIFO were incorrect)
   \return 0 If message was read
*/
/*@ ⚠ 4-ARGUMENT since patch 990 (#149): 7.5.1's gtc_ploam_rd @0x54f88 takes a 4th
   "ignore RX loss" boolean, and our carried 4.5.0 prototype was 3-arg. See the body. */
int gtc_ploam_rd(struct ploam_msg *msg_curr, struct ploam_msg *msg_prev,
		 uint8_t *ds_repeat_count, uint8_t ignore_rx_loss);

/** Send PLOAMu message repeat_factor times

   \param msg Pointer to message to send
   \param repeat_factor Number of messages to send (should equal to 1 or 3)

   \return -1 If repeat_factor is incorrect
   \return 0 If message was sent
*/
int gtc_ploam_wr(union ploam_up_msg *msg, uint8_t repeat_factor);

int gtc_ploam_last_wr(union ploam_up_msg *msg);
bool gtc_ploam_left(void);

/** Set the No Message content

   \param msg Pointer to message to the message content

   \return 0 If message was set
*/
int gtc_no_message_set(union ploam_up_msg *msg);

/** Set the Dying Gasp message content

   \param msg Pointer to message to the message content

   \return 0 If message was set
*/
int gtc_dying_gasp_message_set(const struct gtc_dgasp_msg *msg);

/** Set device's ONU-ID

   \param onu_id ONU-ID to set

   \return -1 If onu_id > PLOAM_ID_VALUE_ASSIGNABLE
   \return 0 If ONU-ID was set
*/
int gtc_onu_id_set(const uint32_t onu_id);

/**
   Set Alloc-ID for a given TCONT index.

   \param tcont_idx TCONT index
   \param alloc_id Alloc-ID to be written

   \return -2 alloc_id >= ONU_GPE_MAX_ALLOCATION_ID
   \return -1 tcont_idx >= ONU_GPE_MAX_TCONT
   \return 0 If Alloc-ID was set
*/
int gtc_tcont_set(const uint32_t tcont_idx, const uint32_t alloc_id);

/**
   Add Alloc-ID to the first free TCONT.

   \param alloc_id Alloc-ID to be written
   \param tcont Used T-CONT index

   \return -2 no free TCONT found
   \return -1 alloc_id >= ONU_GPE_MAX_ALLOCATION_ID
   \return 0 If Alloc-ID was set
*/
int gtc_tcont_alloc_id_add(const uint32_t alloc_id, uint32_t *tcont);

/**
   Find the first free TCONT.

   \param tcont Used T-CONT index

   \return -1 no free TCONT found
   \return 0 free TCONT found was set
*/
int gtc_tcont_alloc_id_find(uint32_t *tcont);

/**
   Remove Alloc-ID.

   \param alloc_id Alloc-ID to be removed

   \return -2 Allocid not found
   \return -1 alloc_id >= ONU_GPE_MAX_ALLOCATION_ID
   \return positive value which is equal to the TCONT index
*/
int gtc_tcont_alloc_id_remove(const uint32_t alloc_id);

/**
   Get alloc_id for a given TCONT index.
   \param tcont_idx TCONT index
   \param alloc_id Pointer to the alloc_id
	\param used TCONT validity
   \return -1 If tcont_idx not in use
   \return 0 on success
*/
int gtc_tcont_get(const uint32_t tcont_idx, uint32_t *alloc_id, bool *used);
/**
   Delete TCONT with given Allocation ID.

   \param tcont_idx Remove the allocation ID used by the specified TCONT.

   \return -1 If no TCONT within ONU_GPE_MAX_TCONT
   \return 0 on success
*/
int gtc_tcont_delete(const uint32_t tcont_idx);

/**
   Delete all AllocIDs from TCONT table.

*/
void gtc_tcont_clean(void);

/** Set device's random delay

   \param delay Random Delay to set
   \return 0
*/
int gtc_random_delay_set(const uint32_t delay);

/** Get device's Random Delay

   \return Random delay
*/
uint32_t gtc_random_delay_get(void);

/** Set device's ranged delay

   \param delay Ranged Delay to set
   \return 0
*/
int gtc_ranged_delay_set(const uint32_t delay);

/** Get device's ranged delay

   \return Ranged Delay
*/
uint32_t gtc_ranged_delay_get(void);

/** Get device's psync delay

   \return PSYNC Delay
*/
uint8_t gtc_psync_delay_get(void);

/** Enable ranged delay

   \return 0
*/
int gtc_ranged_delay_enable(const uint32_t enable);

/** Request upstream mode

   \return true If ranged delay is enabled
   \return false If ranged delay is disabled
*/
int gtc_ranged_delay_is_enable(void);

/** Set device's pre-assigned delay

   \param delay pre-assigned delay to set
   \return 0
*/
int gtc_preassigned_delay_set(const uint32_t delay);

/** Get device's pre-assigned delay

   \return pre-assigned delay
*/
uint32_t gtc_preassigned_delay_get(void);

/*@* Downstream PMA delay, in quarter downstream bits.

    #FAITHFUL-PORT (patch 999k, #153): oracle gtc_pma_dsdly_get@0x56B18 (48 B).
    \return GTC_PMA.DRC.DSDLY * 4, EXCEPT that a raw field value of 3 returns -4 rather
            than +12. That discontinuity is the oracle's and is load-bearing; see the body. */
int gtc_pma_dsdly_get(void);

/*@* ONU response time in DOWNSTREAM BITS.

    #FAITHFUL-PORT (patch 999k, #153): oracle gtc_onu_resp_time_ds_bit_get@0x56B48 (236 B).
    Reads four GTC registers and three mod_optic values; writes nothing. */
uint32_t gtc_onu_resp_time_ds_bit_get(void);

/*@* ONU response time in NANOSECONDS.

    #FAITHFUL-PORT (patch 999k, #153): oracle gtc_onu_resp_time_ns_get@0x56C34 (64 B) =
    gtc_onu_resp_time_ds_bit_get() * 100000 / 248832, computed in 64 bits via onu_i64div.
    This is what struct gtc_status.onu_response_time reports. */
uint32_t gtc_onu_resp_time_ns_get(void);

/** Get device's Upstream header Length

   \return Upstream header length (bytes)
*/
uint8_t gtc_upstream_header_len_get(void);

/** Create device's Upstream Header

   \param guard_bits Number of guard bits
   \param t1_bits Number of type 1 preamble bits
   \param t2_bits Number of type 2 preamble bits
   \param t3_bits Number of type 3 preamble bits
   \param t3_pattern Pattern to be used for type 3 preamble bits
   \param delimiter Data to be programmed in delimiter(0x00xxxxxx)

   \return -1 If Upstream header was not created (because of errors
      in the arguments)
   \return 0 If header was created
*/
int gtc_upstream_header_create(const uint32_t guard_bits,
			       const uint32_t t1_bits,
			       const uint32_t t2_bits,
			       const uint32_t t3_bits,
			       const uint8_t t3_pattern,
			       const uint8_t delimiter[3]);

/*@* Fix the frame offset. 7.5.1 oracle @0x55F60: (offset_in_bytes, out) - the
    caller computes the byte count, the callee neither derives nor clamps it. */
void gtc_offset_set(const uint32_t offset, uint16_t *offset_curr);

/** Enable upstream transmission

   \return 0
*/
/*@* Enable or disable the upstream transmitter.

    #FAITHFUL-PORT (patch 999n, #158): oracle gtc_tx_control@0x56E3C (192 B). This REPLACED
    the 4.5.0 gtc_tx_enable(), which lacked the second parameter and so forced every caller
    to spell out the request-only forward by hand -- which two of them got wrong.

    \param enable              Non-zero enables upstream (USCON.USEN).
    \param ploam_request_only  Forwarded to gtc_ploam_request_only_enable() on the ENABLE arm
                               only; DEAD on the disable arm, where the oracle nevertheless
                               always passes 1. Pass 1 there too.
    \return literal 0, always -- the oracle has no error path. */
int gtc_tx_control(const uint32_t enable, const uint32_t ploam_request_only);

/*@*
   Drive the transmit OPTIC (the laser), normalising the argument.

   #FAITHFUL-PORT (patch 999zp, #106/#147): oracle `gtc_tx_control_optic` @0x55ff8, 52 B.
   Body is exactly a normalise-and-forward:
       beqz $4, .disable          ; @0x55ffc
       jal  optic_tx_enable       ; @0x56004, DELAY SLOT `addiu $4,$zero,1`  -> arg forced to 1
       j    .end                  ; @0x5600c
     .disable:
       jal  optic_tx_enable       ; @0x56014, DELAY SLOT `nop` -> $4 unchanged, known 0 via beqz
     .end:
       move $2,$zero              ; @0x56020 -> ALWAYS returns 0
   ⚠ The two `optic_tx_enable` calls are the two BRANCHES, not two sequential calls; the
   argument normalisation lives entirely in the delay slots (a store/immediate in a MIPS
   delay slot executes unconditionally — the branch decides which one you arrive at).
   ⛔ This is a LASER-ARMING call. Per CLAUDE.md §LASER the rule is author freely / gate
   ACTIVATION: writing it is fine, but any boot where it can actually fire is a per-action
   confirmation. `laser_gate.sh` (./laser_gate.sh — build_verify 6m selftests it, LIVE check post-boot) asserts pma_tx/pma_rx stay absent.
*/
int gtc_tx_control_optic(const uint32_t enable);

/** Request upstream mode

   \return true If upstream is enabled
   \return false If upstream is disabled
*/
int gtc_tx_is_enable(void);

/** Enable dozing mode

   \return 0
*/
int gtc_dozing_enable(const uint32_t enable);

/** Request dozing mode

   \return true If dozing is enabled
   \return false If dozing is disabled
*/
int gtc_dozing_is_enable(void);

/** Retrieve existing Port ID information.

   \param port_id Port ID to operate on
   \param valid
      - true - if Port ID enabled
      - false - if Port ID disabled
   \param decryption_en
      - true - encryption enable
      - false - encryption disable

   \return -1 If port_id > 0xfff
   \return 0 If Port ID was modified
*/
int gtc_port_id_get(const uint16_t port_id, uint32_t *valid,
		    uint32_t *decryption_en);

/** Activate/Deactivate given Port ID

   \param port_id Port ID to operate on
   \param act
      - true - activate Port ID
      - false - deactivate Port ID

   \return -1 If port_id > 0xfff
   \return 0 If Port ID was (de)activated
*/
int gtc_port_id_enable(const uint16_t port_id, const uint32_t act);

/** Check if given Port ID is active

   \param port_id Port ID to check
   \param valid true if enabled

   \return 0 if successful
   \return -1 if Port ID is not valid
*/
int gtc_port_id_is_active(const uint16_t port_id, uint32_t *valid);

/** Set Port ID frame type

   \param port_id Port ID to operate on
   \param type PORTID_TYPE_

   \return 0 if Port ID was set
   \return -1 otherwise
*/
int gtc_port_id_type_set(const uint16_t port_id, const uint8_t type);

/** Encrypt/Decrypt given Port ID

   \param port_id Port ID to operate on
   \param bEncrypt
      - true - encrypt Port ID
      - false - decrypt Port ID

   \return -1 If port_id > 0xfff
   \return 0 If Port ID was encrypted/decrypted
*/
int gtc_port_id_encryption_set(const uint16_t port_id,
			       const uint32_t decryption_en);

/*@* #FAITHFUL-DEVIATION(pon shared load sweep): one whole Port-ID RAM row (group = Port-ID / 8), each access self-contained:
    read = drop a leftover flag, select, wait, RD; write = WR, strobe, re-select, wait, *rb = RD (rb NULL: blind, no wait).
    0 the flag at the first look, 1 after waiting, -1 timed out. The sweep's only access to the RAM; type_set's too. */
int gtc_rxpid_row_get(const uint32_t group, uint32_t *val);
int gtc_rxpid_row_set(const uint32_t group, const uint32_t val, uint32_t *rb);

/** Set switching time value

   \return 0
*/
int gtc_switching_time_set(const uint32_t frame_cnt);

/** Set AES keys

   \return 0
*/
int gtc_key_set(const uint32_t key1, const uint32_t key2,
		const uint32_t key3, const uint32_t key4);

/** Set BER interval

   \return 0
   \return -1 if the interval was out of range
*/
int gtc_bip_interval_set(const uint32_t err_interval);

/*@* Reset the BIP (bit-interleaved parity) error counter.

   ORACLE gtc_bip_value_reset @0x56EFC, 20 B: a single unmasked
   `onu_register_write(gtc + 0x7C, 0)` reached as a TAIL CALL, with the +0x7C in the
   jump's delay slot @0x56F0C. GTC+0x7C is `downstr_gtc_berrcnt` — the register name
   and the function name agree, which is the corroboration that the offset is right. */
void gtc_bip_value_reset(void);

/*@* Enable or disable SOFTWARE bandwidth mode in the upstream test register.

   ORACLE gtc_ll_sw_bwmode_enable @0x57588, 96 B: read-modify-write of bit 20
   (0x00100000) in `gtc + 0x144` = `upstr_gtc_ustest`, set when the argument is
   non-zero and cleared when it is zero. Our header already names that exact bit
   `GTC_USTEST_BWMOD_SW`, a second independent confirmation of the decode.
   ⚠ The oracle masks its argument with `andi 0xff` @0x5759C, i.e. it is a byte. `bool`
   is behaviourally identical for the 0/1 the only caller passes. */
void gtc_ll_sw_bwmode_enable(const bool enable);

/** Set threshold values

   \return 0
   \return -1 if the threshold value out of range
*/
int gtc_threshold_set(const uint8_t sf_thrhld, const uint8_t sd_thrhld);

/** Get GTC status

   \return 0
*/
void gtc_ll_status_get(struct gtc_status *param);

/** Enable only PLOAM requests
   - true during pre-05
   - false during 05

   \return 0
*/
void gtc_ploam_request_only_enable(const uint32_t enable);

/** Get BIP value

   \return BIP value
*/
uint32_t gtc_bip_value_get(void);

/*@* Read the 12-bit flag field of BWMAP entry idx (0..31); 0 if out of range.
    ORACLE gtc_ll_bwmap_flags_get @0x5761C — reads gtc+((idx+0x76)<<2) == upstr_gtc_bwmaprh[idx]. */
uint32_t gtc_ll_bwmap_flags_get(const uint8_t idx);

/** Enable / disable downstream GTC interrupts
*/
void gtc_downstream_imask_set(const uint32_t dsimask);

/** Return true if the BW-Map Trace is enabled */
uint32_t gtc_trace_enabled(void);

/*@* Adjust the delay in the transmission path. 7.5.1 oracle @0x56F5C takes THREE
    arguments; tod_off is ploam_ctx->offset_curr << 3 (start offset in bits). */
void gtc_delay_adjust(uint32_t reset, uint32_t ranged_delay, uint32_t tod_off);

/** Get GEM Receive Byte Counter

   \return GEM Receive Byte Counter value
*/
uint32_t gtc_gem_rxbcnt_get(void);

/** Get GEM Receive Frame Counter

   \return GEM Receive Frame Counter value
*/
uint32_t gtc_gem_rxfcnt_get(void);

/** Get FEC Uncorrectable Error Counter

   \return FEC Uncorrectable Error Counter value
*/
uint32_t gtc_gem_fuerrcnt_get(void);

/** refresh RDI indication */
void gtc_refresh_rdi(void);

/** Get GTC counters

   \param gem_herr_1 GEM HEC error counter 1
   \param gem_herr_2 GEM HEC error counter 2
   \param gem_bwmcerr GEM bandwidth map correctable error counter
   \param gem_bwmuerr GEM bandwidth map uncorrectable error counter
   \param gtc_frcbcnt FEC receive corrected byte counter
   \param gtc_fcerrcnt FEC correctable error counter
   \param gtc_fuerrcnt FEC uncorrectable error counter
   \param gtc_frcnt FEC receive block counter
   \param gem_rxfcnt GEM receive frame counter
   \param alloc_total GTC All TCONT Counter
   \param alloc_lost GTC Rejected TCONT Counter
*/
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
		 uint32_t *alloc_lost);

/** Get US header pattern

   \param data US pattern data

   \return US header length
*/
uint8_t gtc_ll_us_header_cfg_get(uint32_t data[32]);

/** Get low level GTC layer alarm information

   \param dsstat GTC downstream status
   \param dsistat GTC downstream interrupts status
   \param usstat GTC upstream status
   \param usistat GTC upstream interrupts status
*/
void gtc_ll_alarm_get(uint32_t *dsstat, uint32_t *dsistat,
		      uint32_t *usstat, uint32_t *usistat);

/** Set low level GTC DS interrupt status register

   \param val GTC downstream interrupt status register content to set
*/
void gtc_ll_dsistat_set(uint32_t val);

/** Set low level GTC US interrupt status register

   \param val GTC upstream interrupt status register content to set
*/
void gtc_ll_usistat_set(uint32_t val);

/** Get GTC BW-Map Interrupt Status Register
*/
/*@* Reset the upstream BW-map min/max trackers (oracle gtc_frm_reset @0x57660). */
void gtc_frm_reset(void);

/*@* Enable/disable the upstream transmitter, GTC_USCON.USEN (oracle
    gtc_us_tx_control @0x55fa4). ⛔ NOT gtc_tx_control — see the body comment. */
void gtc_us_tx_control(const int enable);

uint32_t gtc_ll_bwmstat_get(void);

/** Set GTC BW-Map Interrupt Status Register

   \param val GTC BW-Map Interrupt Status Register content to set
*/
void gtc_ll_bwmstat_set(uint32_t val);

/*@* The gtc_cfg_get function is used to read back the basic configuration of
    the GTC hardware module.
*/
/** Get low level GTC configuration

   \param berrintv GTC BIP error interval
   \param rtime GTC ranging time
*/
void gtc_ll_cfg_get(uint32_t *berrintv);
/*@ #FAITHFUL-PORT (#149): oracle gtc_ploam_rd_flush @0x54f24, 100 B — drains the DS PLOAM FIFO. */
void gtc_ploam_rd_flush(void);
/*@ #FAITHFUL-PORT (#149): oracle gtc_key_switching_time_invalidate @0x56610, 60 B. */
void gtc_key_switching_time_invalidate(void);

/** Set the rogue parameter to shut off the transmit laser through reception
    of a dedicated PLOAMd message.

   \param msg_id PLOAMd rogue ONU message identifier.
   \param msg_rpt PLOAMd rogue ONU message required repeat count.
   \param msg_enable PLOAMd rogue ONU message reception enable.

   \return 0
*/
void gtc_rogue_set(const uint32_t msg_id_usrst, const uint32_t msg_rpt_usrst,
                   const uint32_t msg_id_rst, const uint32_t msg_rpt_rst,
                   const uint32_t msg_enable);

/** Retrieve the rogue settings.

   \param msg_id PLOAMd rogue ONU message identifier.
   \param msg_rpt PLOAMd rogue ONU message required repeat count.
   \param msg_enable PLOAMd rogue ONU message reception enable.

   \return 0
*/
void gtc_rogue_get(uint32_t *msg_id_usrst, uint32_t *msg_rpt_usrst,
                   uint32_t *msg_id_rst, uint32_t *msg_rpt_rst,
                   uint32_t *msg_enable);

/*@*
   Fold a raw register read into the GTC latch shadows when it hit GTC_USSTAT, GTC_USESTAT
   or GTC_DSCNTRSTAT — #FAITHFUL-DEVIATION(gtc latch shadow), drv_onu_ll_gtc.c.
*/
void gtc_ll_latch_note(const unsigned long addr, const uint32_t val);

/*@ #FAITHFUL-DEVIATION(gtc alarm view) — DEVIATIONS §B B39, TASKS #546 (W638 §7, W653 §2): per-bit counts of the
   driver's acknowledges of the gtcag alarm latches, taken right before each existing ack from the value it writes, and a
   count of the blind (unread) latch clears. Read by gtc_ll_alarm_view (/proc/driver/onu/gtc_alarm). No hardware access. */
#define GTC_ALARM_LATCH_DSISTAT	0	/*@ GTC_DSISTAT_1, gtc+0x070 */
#define GTC_ALARM_LATCH_USISTAT	1	/*@ GTC_USISTAT, gtc+0x138 */
#define GTC_ALARM_LATCH_BWMSTAT	2	/*@ GTC_BWMSTAT, gtc+0x2E0 (any bit) */
void gtc_ll_alarm_latch_acked(const unsigned int reg, const uint32_t acked);
void gtc_ll_alarm_latch_reset(void);

#if defined(INCLUDE_DUMP)

/**
   Dump the GTC register block (/proc/driver/onu/gtc): the clear-on-read latches are shown
   from their shadows and the BW-map trace is not drained.
*/
void gtc_dump(struct seq_file *s);

/*@*
   Dump the GTC register block and consume the latched state (/proc/driver/onu/gtc_clear):
   the oracle's gtc_dump behaviour — #FAITHFUL-DEVIATION(gtc latch shadow).
*/
void gtc_dump_clear(struct seq_file *s);

/*@*
   #FAITHFUL-DEVIATION(gtc alarm view) — /proc/driver/onu/gtc_alarm (W653 §2.1): the gtcag field set as it would
   be reported now, without its acknowledge, plus each latch bit and its acknowledge count. READ-ONLY.
   \param ploam_alarm the PLOAM FSM's software alarm word (ploam_ctx.alarm), read once by the caller
*/
void gtc_ll_alarm_view(struct seq_file *s, const uint32_t ploam_alarm);

/*@*
   #FAITHFUL-DEVIATION(frame range latch) — DEVIATIONS §B B55, W1282: GTC_FRM_RANGE (gtc+0x2D8; MIN SSTART 31:16, MAX
   SSTOP 15:0, bytes, over every BW map since the last reset) as gtc_frm_reset latched it right before its reset — one
   whole PSM period — and as it reads now. READ-ONLY (one register read, not clear-on-read).
*/
struct gtc_frm_range {
	uint32_t last;		/* the latched word: the last finished period (valid when resets > 0) */
	uint32_t last_age_ms;	/* ms since that latch (0 when resets == 0) */
	uint32_t resets;	/* gtc_frm_reset calls since load */
	uint32_t now;		/* the register now: the running period, last_age_ms old */
};

/*@*
   #FAITHFUL-DEVIATION(tcont grant view) — /proc/driver/onu/tcont_grant (W653 §6.1): the upstream grant per Alloc-ID,
   sampled from BWMAPRH/RL. READ-ONLY; SLEEPS ~64-130 ms per call (process context only).
*/
void gtc_ll_tcont_grant_view(struct seq_file *s);

#endif

/*! @} */

/*! @} */

#endif
