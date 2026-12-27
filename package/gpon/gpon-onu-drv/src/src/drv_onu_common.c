/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifdef HAVE_CONFIG_H
#include "drv_onu_config.h"
#endif

#ifndef ONU_LIBRARY
#include "ifxos_memory_alloc.h"
#endif
#include "ifxos_time.h"

#if defined(__GNUC__) && ! defined(__KERNEL__)
#include <stdarg.h>
#endif

#include "drv_onu_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_cli_core.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_timer.h"
#include "drv_onu_common_interface.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_register.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_o1.h"
#include <linux/moduleparam.h>
#include <linux/sysfs.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/reboot.h>
#include <gpon_island.h>


/*@ 7.5.1 onu_test_mode_set keyword flags — HOISTED here by patch 990 (#149) because
   gtc_ploam_rd's 4th argument is now read by onu_gtc_ds_handle, which appears EARLIER in
   this file than onu_test_mode_set does. A file-static must be defined before first use;
   the alternative (moving the whole #ifndef ONU_LIBRARY setter block up) would reorder
   unrelated code. Full rationale for why these are file-statics rather than onu_control
   fields is at onu_test_mode_set below (oracle ctrl+0x12edc/+0x12edd/+0x2565e, all
   >0x10000 and therefore divergent in our layout). */
static uint8_t tm_omci_download_enable;
static uint8_t tm_omci_delay_tx_enable;
static uint8_t tm_ignore_ploam_rx_loss_enable;

/*@ #FAITHFUL-999zzzzgg: the READER for omci_download_enable is no longer deferred.
   The comment at onu_test_mode_set below listed this flag as write-only dead
   storage to be wired "if OMCI-over-fiber is exercised"; that deferral is the
   "better justification" CLAUDE.md's binding-rule-2 consequence refuses as a
   resting place, and the deferred reader turned out to be a ~600-byte state
   machine rather than a flag test. The flag stays a file-static (7.5.1 keeps it
   at ctrl+0x12edc, >0x10000 and therefore divergent in our layout, METHOD 17),
   so drv_onu_gpe.c reaches it through this accessor. */
uint8_t onu_omci_download_enable_get(void)
{
	return tm_omci_download_enable;
}

/*@ #FAITHFUL-999zzzzgh: the second of the two deferred OMCI readers. Same
   file-static rationale as the download flag above (7.5.1 keeps this one at
   ctrl+0x12edd). */
uint8_t onu_omci_delay_tx_enable_get(void)
{
	return tm_omci_delay_tx_enable;
}

/** dump tables instead of using detailed printout */
uint8_t raw_mode = 0;

#ifdef INCLUDE_DEBUG_SUPPORT
#  if defined(__GNUC__)
#     if defined(__KERNEL__)
const char *onu_dbg_str[] = { KERN_INFO, KERN_WARNING, KERN_ERR, "" };
#else
const char *onu_dbg_str[] = { " msg - ", " wrn - ", " err - ", "" };
#endif

int onu_debug_print(const enum onu_debug_level level_in, const char *format, ...)
{
	int ret = 0;
	va_list ap;
	/*@ #FAITHFUL-DEVIATION(print level info) (W684): ONU_DBG_ERR_INFO is gated as ERR and logged at KERN_INFO (below) */
	const enum onu_debug_level level = (level_in == ONU_DBG_ERR_INFO) ? ONU_DBG_ERR : level_in;

	if ((level < ONU_DBG_OFF) && (level >= onu_debug_lvl)) {
		va_start(ap, format);
#     if defined(__KERNEL__)
		/*@ #KERNEL-API-999zzzzw7: 7.5.1 makes three calls here (printk prefix, vprintk, printk
		   terminator) and 3.10 merged them into one line. 6.12 continues a record only on
		   KERN_CONT, so the same calls logged "[onu]" alone at the caller's level and the message
		   on a record of its own at the DEFAULT level. One record, level first, as stock logs it. */
		{
			struct va_format vaf;

			vaf.fmt = format;
			vaf.va = &ap;
			ret = printk("%s" DEBUG_PREFIX " %pV" ONU_CRLF,
				     (level_in == ONU_DBG_ERR_INFO) ? KERN_INFO : onu_dbg_str[level], &vaf);
		}
#     else
		ret = printf(DEBUG_PREFIX "%s", onu_dbg_str[level]);
		ret = vprintf(format, ap);
		ret = printf(ONU_CRLF);
#     endif
		va_end(ap);
	}
	return ret;
}
#  else
int onu_debug_print_err(const char *format, ...)
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = printf(DEBUG_PREFIX " err - ");
	ret = vprintf(format, ap);
	ret = printf(ONU_CRLF);
	va_end(ap);

	return ret;
}

int onu_debug_print_wrn(const char *format, ...)
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = printf(DEBUG_PREFIX " wrn - ");
	ret = vprintf(format, ap);
	ret = printf(ONU_CRLF);
	va_end(ap);

	return ret;
}

int onu_debug_print_msg(const char *format, ...)
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = printf(DEBUG_PREFIX " msg - ");
	ret = vprintf(format, ap);
	ret = printf(ONU_CRLF);
	va_end(ap);

	return ret;
}
#  endif
#endif

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_COMMON_INTERNAL
   @{
*/

/** what string support, driver version string */
const char onu_whatversion[] = ONU_WHAT_STR;

/** pointer to control structures. */
struct onu_control onu_control[MAX_ONU_INSTANCES];

/** chip version */
enum gpe_chip gpe_chip_version = GPE_CHIP_UNKNOWN;

/*@ #FAITHFUL-PORT (patch 999d): ORACLE onu_fifo_init @0x1F69C, 188 B, transcribed.
     fifo->name (+0x48) = p_name; mask (+0x18) = 0; lost (+0x40) = 0; overflow (+0x44) = 0
     buf (+0x3C) = IFXOS_MemAlloc(size + 4)          @0x1F6C4 `addiu $4,$6,0x4`
     if (!buf) { onu_debug_print(2, ...); return -2; }               (ONU_STATUS_ALLOC_ERR)
     IFX_Var_Fifo_Init(&fifo->data (+0x1C), buf, buf + size, size)   @0x1F6F8-0x1F708
     if (that failed) { onu_debug_print(2, ...); return -1; }
     return onu_spin_lock_init(fifo, p_name) ? -1 : 0

   ⭐⭐ THE `+ 4` IS NOT PADDING — IT GUARDS A REAL OUT-OF-BOUNDS READ INSIDE IFXOS.
   IFX_Var_Fifo_writeElement treats pEnd as EXCLUSIVE and wraps on `pWrite == pEnd`, so the
   write path never touches it. The READ path does not: readElement advances with
   `pRead += SIZE_HEADER + SIZE_TRAILER + elSizeUL` and then range-checks with
   `pRead > pEnd` — `>`, not `>=` — so pRead can come to rest exactly ON pEnd. The next
   peekElement/readElement then evaluates `pPeekRead[0] == ~0` BEFORE the
   `(pEnd - pPeekRead) <= HEADER+TRAILER` term (C short-circuits left to right), i.e. it
   dereferences pEnd. Stock's extra word absorbs that; our embedded array had no slack, so
   the read fell into whatever followed buf[] in the struct. Keep the + 4.

   #FAITHFUL-DEVIATION(unmarked-census 2026-09-05) — marker added; prose unchanged.
   ⚠ ONE DELIBERATE DIVERGENCE, and it is ours-context not oracle-preference: the oracle
   does NOT free the buffer when IFX_Var_Fifo_Init fails — it leaves it for onu_fifo_delete,
   which is safe THERE because its caller (onu_event_enable_set) owns a heap fifo struct it
   frees. Our two callers return an error WITHOUT calling onu_fifo_delete, so a literal
   transcription would leak. The path needs kmalloc to return a misaligned pointer, so it is
   effectively unreachable; freeing costs nothing and removes the question. */
enum onu_errorcode onu_fifo_init(struct onu_fifo *fifo, const char *p_name,
				 const uint32_t size)
{
	fifo->name = p_name;
	fifo->mask = 0;
	fifo->overflow = 0;
	fifo->lost = 0;

	fifo->buf = IFXOS_MemAlloc(size + 4);
	if (fifo->buf == NULL) {
		/*@ #FAITHFUL-PORT(#454) (W499 §2.4): ORACLE onu_fifo_init @0x1f6dc-0x1f6ec, level 2,
		   $LC21 "Can't allocate buffer for fifo %s." with a2 = the name -- the text string_diff's
		   FIFO row paired with the two overflow formats; ours had dropped "buffer for". */
		ONU_DEBUG_ERR("Can't allocate buffer for fifo %s.", p_name);
		return ONU_STATUS_ALLOC_ERR;
	}

	if (IFX_Var_Fifo_Init(&fifo->data,
			      (ulong_t *) &fifo->buf[0],
			      (ulong_t *) &(fifo->buf[size]),
			      size) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("Can't initialize fifo %s.", p_name);
		IFXOS_MemFree(fifo->buf);
		fifo->buf = NULL;
		return ONU_STATUS_ERR;
	}

	if (onu_spin_lock_init(&fifo->lock, p_name) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_fifo_delete(struct onu_fifo *fifo)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	if (onu_spin_lock_delete(&fifo->lock) != 0)
		ret = ONU_STATUS_ERR;

	/*@ #FAITHFUL-PORT (patch 999d): free the buffer patch 999d started allocating.
	   ⚠ CLEARING THE DESCRIPTOR IS OURS AND IT IS LOAD-BEARING. The oracle's struct onu_fifo
	   is itself heap-allocated and its caller NULLs the owning pointer right after the free
	   (@0x210A8-0x210B0), so a stale IFX_VFIFO is unreachable there. Ours is EMBEDDED in
	   struct onu_control / struct onu_device and outlives the buffer, and onu_fifo_write()
	   does not consult fifo->mask before calling IFX_Var_Fifo_writeElement — so without this
	   memset a post-delete write would go through pStart/pWrite into freed memory. Zeroed,
	   writeElement's `pWrite >= pEnd` entry check rejects it (0 >= 0) and it fails safe. */
	if (fifo->buf != NULL) {
		IFXOS_MemFree(fifo->buf);
		fifo->buf = NULL;
	}
	memset(&fifo->data, 0, sizeof(fifo->data));
	/*@ #FAITHFUL-999zzzzt6 (W325 W4-§10, found while refuting the onu_device_open row): the oracle's FIFO
	   struct is FREED and its owning pointer NULLed right after this (@0x210a0-0x210b0), so
	   after a teardown its mask/lost/overflow are unreachable: onu_event_enable_get reads 0
	   (@0x2119c -> `move $2,$zero` @0x211b0) and event_add @0x212ac / onu_worker_thread
	   @0x1fad0 skip the FD. Ours is embedded and kept the OLD mask, so an enable_set(0)
	   read back the stale mask and every later event burned lost++/overflow on the zeroed
	   descriptor. Clear them: the embedded struct now reads exactly like the freed one. */
	fifo->mask = 0;
	fifo->lost = 0;
	fifo->overflow = false;

	return ret;
}

STATIC enum onu_errorcode onu_fifo_clone_entry(struct onu_fifo *fifo,
					       const void *buf,
					       const uint32_t len)
{
	void *p_data;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	p_data = IFX_Var_Fifo_writeElement(&fifo->data, len);
	if (p_data) {
		memcpy(p_data, buf, len);
		fifo->overflow = false;
	} else {
		fifo->lost++;
		fifo->overflow = true;
	}
	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return p_data ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode onu_fifo_write(struct onu_fifo *fifo,
				  const uint32_t control,
				  const void *buf, const uint32_t len)
{
	uint8_t *p_data, *pBuffer;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	p_data =
	    (uint8_t *)IFX_Var_Fifo_writeElement(&fifo->data,
						 sizeof(struct onu_fifo_header)
						 + len);
	if (p_data) {
		((struct onu_fifo_header *) p_data)->id = control;
		((struct onu_fifo_header *) p_data)->len = len;
		if (len) {
			pBuffer = p_data + sizeof(struct onu_fifo_header);
			memcpy(&pBuffer[0], buf, len);
		}
		fifo->overflow = false;
	} else {
		fifo->lost++;
		fifo->overflow = true;
	}
	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return p_data ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode onu_fifo_write_value(struct onu_fifo *fifo,
					const uint32_t control,
					const uint32_t value)
{
	uint8_t *p_data, *buff;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	p_data = (uint8_t *)IFX_Var_Fifo_writeElement(
				&fifo->data,
				sizeof(struct onu_fifo_header) + 4);
	if (p_data) {
		((struct onu_fifo_header *) p_data)->id = control;
		((struct onu_fifo_header *) p_data)->len = 4;
		buff = p_data + sizeof(struct onu_fifo_header);
		*((uint32_t *)buff) = value;
		fifo->overflow = false;
	} else {
		fifo->lost++;
		fifo->overflow = true;
	}
	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return p_data ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode onu_fifo_read(struct onu_fifo *fifo, void *buf,
				 uint32_t *len)
{
	void *ptr;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	ptr = (struct onu_fifo_header *) IFX_Var_Fifo_readElement(&fifo->data,
								  len);
	if (ptr && buf && *len)
		memcpy(buf, ptr, *len);

	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return ptr ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

#ifndef ONU_LIBRARY
static void event_clone(struct onu_control *ctrl,
			struct onu_fifo_header *src,
			uint32_t len)
{
	struct onu_device *p_dev;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return;

	p_dev = ctrl->p_dev_head;

	while (p_dev) {
		if (p_dev->nfc_fifo.mask & (1 << src->id)) {
			/*@ #FAITHFUL-999zzzzt6 (W325 W4-§8): ORACLE onu_worker_thread @0x1fafc-0x1fb14 -- for
			   ONU_EVENT_OMCI_RECEIVE only, a SECOND per-FD gate: bit (message[2] & 31) of
			   p_dev->omci_mt_enable (p_dev+0x2d88 = the FIO_GPE_OMCI_MT_ENABLE_SET bitmap,
			   seeded -1 by onu_event_enable_set @0x210d8) must be set or the event is not
			   cloned to this FD. `lbu $7,0xe($16)` = fifo header (8) + gpe_omci_msg.length (4)
			   + message[2] = the OMCI Message Type byte; `sllv $3,$3(=1),$7` -- MIPS masks the
			   shift to 5 bits, written out here. Ours had no gate, so the ioctl filtered
			   nothing. The trace walk (event_add @0x21240) has no such gate -- unchanged. */
			if (src->id == ONU_EVENT_OMCI_RECEIVE &&
			    !((uint32_t)p_dev->omci_mt_enable &
			      (1u << (((const struct gpe_omci_msg *)(src + 1))->message[2] & 31u)))) {
				p_dev = p_dev->p_next;
				continue;
			}
			if (onu_fifo_clone_entry(&p_dev->nfc_fifo, src, len) ==
			    ONU_STATUS_OK) {
				IFXOS_DrvSelectQueueWakeUp(
					&p_dev->select_queue,
					IFXOS_DRV_SEL_WAKEUP_TYPE_RD);
			} else {
				/*@ #FAITHFUL-PORT(#454) (W499 §2.1): ORACLE onu_worker_thread @0x1fb74-0x1fbc8 --
				   when IFX_Var_Fifo_writeElement returns NULL (`beqz $2` @0x1fb38) the inlined
				   onu_fifo_clone_entry bumps lost (+0x40), sets overflow (+0x44, delay slot
				   @0x1fb98), releases the FIFO lock, and THEN prints at level 2 (`li $4,2`
				   @0x1fbb0, jal @0x1fbc4) $LC23 "FIFO[%s] overflow, count=%d, lost=%u" with
				   a2 = fifo->name (+0x48, "device" for every per-FD FIFO), a3 =
				   IFX_Var_Fifo_getCount(fifo+0x1c) and the 5th = fifo->lost re-read after that
				   call; still inside the list mutex, no wakeup. Ours dropped the print, so the
				   `FIFO[device] overflow` line userland's monitor counts could never appear.
				   #FAITHFUL-DEVIATION(fifo overflow event id) — DEVIATIONS §B (W677 item 7, TASKS #526,
				   W672 §2.4): the line also names the event that was lost, src->id, as Nokia's G-010S-A
				   2018+ builds print it (BGCB22p03 @0x212d8-0x212e4: the event's first word into the 6th
				   printf slot). Diagnostic only — same level, place and first three arguments; the
				   prefix "FIFO[%s] overflow, count=%d, lost=%u" is unchanged for anything that counts it.
				   The event_add trace walk below keeps 7.5.1's 3-argument form (Nokia changed only this). */
				ONU_DEBUG_ERR("FIFO[%s] overflow, count=%d, lost=%u, src->id=%u",
					      p_dev->nfc_fifo.name,
					      IFX_Var_Fifo_getCount(&p_dev->nfc_fifo.data),
					      p_dev->nfc_fifo.lost,
					      (uint32_t)src->id);
			}
		}
		p_dev = p_dev->p_next;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);
}

int32_t onu_worker_thread(IFXOS_ThreadParams_t *param)
{
	struct onu_control *ctrl = (struct onu_control *)param->nArg1;
	struct onu_fifo_header *src;
	uint32_t len = 0;
	int ret;

	while (ctrl->run_worker) {
		ret = event_queue_wait(ctrl);
		if (ret)
			break;

		len = 0;
		src =
		    (struct onu_fifo_header *) IFX_Var_Fifo_peekElement(
						&ctrl->nfc_fifo.data, &len);
		if (src == NULL)
			continue;

		if (src->id == ONU_EVENT_STATE_CHANGE) {
			struct onu_fifo_data *p =
						(struct onu_fifo_data *) src;
			onu_hot_plug_state(p->data.state.curr_state,
					 p->data.state.previous_state);
		}

		if (ctrl->p_dev_head == NULL) {
			onu_fifo_read(&ctrl->nfc_fifo, NULL, &len);
			continue;
		}

		event_clone(ctrl, src, len);
		onu_fifo_read(&ctrl->nfc_fifo, NULL, &len);
	}

	return 0;
}

#endif /* ONU_LIBRARY */

void onu_ploam_log(const uint32_t id, void *data, const uint16_t size)
{
	event_add(&onu_control[0], id, data, size);
}

/*@* #FAITHFUL-999zzzzhv THE ONU_EVENT_ALARM PRODUCER — oracle anon@0x213fc..0x21480 (132 B),
    the function immediately AFTER onu_ploam_log (32 B, ends 0x213fc). ⚠ Bound it yourself:
    llvm-objdump labels the whole region `onu_ploam_log+0xNN` by nearest preceding symbol.

      21400  sltiu $2,$5,0x2       alarm_id < 2 …
      21408  beqz  $2,0x21470      … else return -5 (@0x21470)
      2141c  lbu   $5,0x2f90($2)   old = flags[ctrl + 0x12f90 + alarm_id]   (a BYTE each)
      21420  bnez  $5,0x21438      \
      21428  beqz  $6,0x21474       > if (!!old == !!set) return 0 — NO EVENT
      21438  bnez  $6,0x21474      /
      21448  xori  $5,$5,0x1       flag ^= 1
      2144c  sb    $5,0x2f90($7)
      21454  addiu $5,$zero,0x12   a1 = 18 = ONU_EVENT_ALARM
      21458  addiu $7,$zero,0x8    a3 = 8 (two words)
      2145c  sw    $3,0x10($sp)    payload[0] = alarm_id
      21460  jal   event_add
      21464    sw  $8,0x14($sp)    payload[1] = set   <- DELAY SLOT

    ⇒ EDGE-TRIGGERED: an event is posted only when the state actually CHANGES, which is why
    the flag array exists at all. Until now `event_add` was called with 12 other ids in our
    tree and never with this one, so no alarm could reach userland — on a port whose whole
    strategy is running stock omcid against our drivers, that presents as "the daemon never
    reacts", not as an error.
    ⚠ THE FLAG ARRAY IS A FILE-STATIC, per CLAUDE.md's standing rule that a divergent
    `ctrl+0x1xxxx` offset becomes file-static on our side. Two entries, because the oracle's
    own `sltiu $5,0x2` bounds the id to {0,1}. */
static uint8_t onu_gtc_alarm_flag[2];   /*@ oracle ctrl+0x12f90, one byte per alarm id */

STATIC enum onu_errorcode onu_gtc_alarm_set(struct onu_control *ctrl,
                                            const uint32_t alarm_id,
                                            const uint32_t set)
{
	uint32_t payload[2];

	if (alarm_id >= 2)
		return ONU751_VALUE_RANGE_ERR;      /*@ oracle -5 @0x21470 */

	if (!!onu_gtc_alarm_flag[alarm_id] == !!set)
		return ONU_STATUS_OK;               /*@ unchanged -> no event (@0x21428/@0x21438) */

	onu_gtc_alarm_flag[alarm_id] ^= 1;      /*@ oracle xori 0x1 @0x21448 */

	payload[0] = alarm_id;
	payload[1] = set;
	return event_add(ctrl, ONU_EVENT_ALARM, payload, sizeof(payload));
}

/*@ #FAITHFUL-PORT (#156 fallout, patch 999zq) — the PSM events raised on every PLOAM
   O5 boundary. ORACLE: the name-stripped static @0x21480 (196 B), which is what
   `onu_ploam_state_change` corresponds to. Called from exactly two places, both of
   which we already have as NAMED functions: `ploam_ds_insert` and `onu_gtc_ds_handle`
   (measured: `./re_callees.py --ko mod_onu --callers 0x21480`).

   *** WHY THIS WAS INVISIBLE TO EVERY GATED TOOL. The oracle's function carries no
   FUNC symbol, so ko_audit has no same-name row to compare against, and BOTH our callers
   INLINE it — so their callee sets show a bare `event_add` where the oracle shows a call
   to @0x21480. Nothing was flagged. Found only by decoding the 196 bytes by hand; this is
   the #81/#156 blind region producing a real divergence.

   The oracle body, delay slots resolved (EVERY argument here is set in a `jal` delay
   slot, so reading the calls as plain sequential code gets the masks wrong):
       @0x214b4  event_add(ctrl, 3, {arg1, arg2, arg3}, 12)   <- we already do this
       @0x214c0  if (arg1 == 5)                goto CURR5
       @0x214c8  if (arg2 != 5)                return
       @0x2151c  curr!=5 && prev==5: onu_net_status_ani(0); psm_event_set(0x1000)
       @0x214f0  CURR5:              onu_net_status_ani(1); psm_event_set(0x800)
       @0x2150c                      if (arg2 == arg1) psm_event_set(0x1000)
   arg1/arg2 are curr/previous: the oracle stores arg1 at payload word 0, and word 0 of
   `struct ploam_state_data_get` is `curr_state` (drv_onu_ploam_interface.h:1184).
   Independently corroborated: our pre-existing wan-status callback already passes
   `curr_state == PLOAM_STATE_O5`, i.e. TRUE in exactly the arm where the oracle passes 1
   to onu_net_status_ani. Two unrelated derivations, same mapping.

   #FAITHFUL-999zzzzu9: onu_net_status_ani IS ported now (drv_onu_lan.c). The #171 reason for not porting it
   ("net_cb_list[] has 6 slots") went stale when 999zz made it 8, and W358 showed the WAN-status
   callback alone covered only row 0 (`host`), not row 7 (`dbc`), which stock also notifies.

   The masks go in bare because our psm_event_set() takes the mask ALONE — the oracle
   passes a PSM context (ctrl + 0x13534) and we have exactly one context
   (MAX_ONU_INSTANCES == 1). Identical, already-accepted shape to patch 750's
   psm_event_set(0x10) and patch 992's Sleep_Allow events. Do NOT invent a context pointer
   to "match" the oracle — that is #124's mistake.

   NOT BENCH-OBSERVABLE, in two independent ways, so a clean boot is not evidence: PSM is
   state-only (#122 — psm_event_set ORs into a file-static and writes NO hardware
   register), and fiber-less the PLOAM FSM never reaches O5, so neither arm executes. The
   evidence is the disassembly plus build_verify gate 2bs. */
#define PSM_EVENT_PLOAM_O5_ENTER            0x800
#define PSM_EVENT_PLOAM_O5_LEAVE            0x1000

void onu_ploam_state_change(struct onu_control *ctrl,
				const enum ploam_state curr_state,
				const enum ploam_state previous_state,
				const uint32_t elapsed_msec)
{
	struct ploam_state_data_get param;

	const uint32_t change_ms = onu_ploam_change_ms(elapsed_msec);

	onu_lofev_fsm_note(curr_state, previous_state, change_ms);	/*@ #FAITHFUL-DEVIATION(lof events) — B53: memory only */
	param.curr_state = curr_state;
	param.previous_state = previous_state;
	param.elapsed_msec = change_ms;

	event_add(ctrl, ONU_EVENT_STATE_CHANGE,
		  &param, sizeof(param));

	/*@ oracle @0x214c0/@0x214c8: everything below happens ONLY on an O5 boundary. A
	   transition that neither enters nor leaves O5 (say O1 -> O2) falls straight
	   through to the epilogue @0x2152c. We previously called the WAN-status callback
	   on EVERY state change. */
	/*@ #FAITHFUL-999zzzzu9 (W356 §2, W358 E1): the oracle's shape, TWO psm_event_set sites — the 0x1000 call is SHARED by
	   the O5 re-entry (`bne $17,$16` @0x2150c falls into it) and the O5-leave arm (@0x214e0). */
	if (curr_state == PLOAM_STATE_O5) {
		/*@ oracle @0x214f0: onu_net_status_ani(1), a0 = 1 in the delay slot @0x214f4 */
		(void)onu_net_status_ani(1);

		/*@ oracle @0x21504, mask in the delay slot @0x21508 */
		(void)psm_event_set(PSM_EVENT_PLOAM_O5_ENTER);

		/*@ oracle @0x2150c `bne $17,$16` — the SECOND event fires only when the
		   previous state was ALSO O5 (a re-entry, e.g. re-ranging in O5). */
		if (previous_state != curr_state)
			return;
	} else if (previous_state == PLOAM_STATE_O5) {
		/*@ oracle @0x2151c: onu_net_status_ani(0), status 0 in the delay slot @0x21520 */
		(void)onu_net_status_ani(0);
	} else {
		return;
	}
	/*@ oracle @0x214e0, mask 0x1000 in the delay slot @0x214e4 — reached by both arms above */
	(void)psm_event_set(PSM_EVENT_PLOAM_O5_LEAVE);
}

/*@ #FAITHFUL-PORT (#110 D7, patch 999v) — prologue for onu_gtc_ds_handle.
   ORACLE onu_gtc_ds_handle @0x21544..0x2191c (984 B). */

/*@ 7.5.1 parity: mod_optic `optic_rx_pma_rx_data_reset` @0xe588 (72 B) re-arms the PMA receive
   data path (tx_path_bert_get -> if BERT active return; else rx_afectrl_set(0,0),
   sys_gpon_gtc_rx_reset(), rx_afectrl_set(1,0)). Our mod_optic already defines it AND
   EXPORT_SYMBOL()s it — drv_optic_linux.c:2101, whose own comment reads "cross-module callee
   for onu-drv D7 (deferred wiring)" — and it is present in symvers/gpon_optic_drv.symvers, so
   no packaging change is needed. Declared here because the onu tree has no optic header; same
   pattern as drv_onu_ll_gtc.c's optic_ll_* prototypes. */
void optic_rx_pma_rx_data_reset(void);

/*@ ORACLE ctrl+0xF0D8, uint8_t — the frame-sync DEBOUNCE latch, shared by the O1 leg
   (@0x21624/@0x21638/@0x2165c) and the O6 re-sync leg (@0x2170c/@0x21724/@0x21740).
   ⭐ IT IS WHAT MAKES SYNC A TWO-OBSERVATION EVENT: the FIRST time the receiver reports sync
   the oracle only re-arms the PMA and starts a timer; PLOAM_GTC_FRAME_SYNC is raised on the
   SECOND observation. Ours raised it on the first, with no PMA re-arm at all.
   #FAITHFUL-999zzzzu8 (W354 row 1, W356 §1): it is NOT private to this handler -- the PLOAM state machine clears it
   at three sites (O1 entry, O5 LOS/LOF, any message in O6), so it lives in struct ploam_context as
   `sync_latch` (oracle ctx+0x738) where both sides reach it. A file-static here meant an O6 -> O1
   fallback kept a stale 1 and the first in-sync sighting counted as the second. */

/*@ ORACLE @0x21618 / @0x21700: `andi $3,$3,0x780; bne $3,0x780`.
   0x780 == GTC_DSSTAT_1_SFSTATE_SF_SYNC(0x600) | GTC_DSSTAT_1_STATE_SYNC(0x180), i.e. BOTH the
   frame-sync and the SUPERFRAME state machines must read SYNC.
   🔴 TWO defects in the one line this replaces. It was
       `if (downstr_gtc_dsstat_1 & GTC_DSSTAT_1_STATE_SYNC)`
   which (a) ignored SFSTATE entirely and (b) is a TRUTHINESS test on a 2-bit FIELD: STATE_SYNC
   is 0x180, so PSYNC (0x080) and RES (0x100) both make it true. We declared frame sync in two
   states where the hardware says we are still hunting. An equality test on the masked field is
   the only correct shape. */
#define GTC_DSSTAT_1_SYNC_MASK \
	(GTC_DSSTAT_1_STATE_MASK | GTC_DSSTAT_1_SFSTATE_MASK)
#define GTC_DSSTAT_1_SYNC_BOTH \
	(GTC_DSSTAT_1_STATE_SYNC | GTC_DSSTAT_1_SFSTATE_SF_SYNC)
#define GTC_DS_IN_SYNC(stat) \
	(((stat) & GTC_DSSTAT_1_SYNC_MASK) == GTC_DSSTAT_1_SYNC_BOTH)

/*@ ORACLE @0x2172c / @0x21744: `addiu $5,$zero,0xa` — the O6 re-sync poll is 10 ms, NOT the
   1000 ms ONU_TIMER_SYNC_VALUE the O1 leg uses. */
#define ONU_TIMER_O6_RESYNC_VALUE	(10)

/*@ #FAITHFUL-PORT (#110, patch 999x): the DS-PLOAM overflow arm forces the ONU out of O5.
   Declared here rather than pulled from a header because the onu tree exposes no prototype for
   it — drv_onu_gtc.c:31 does exactly the same thing, and 999v used the same pattern for
   optic_rx_pma_rx_data_reset(). Defined in drv_onu_ploam.c:36. */
extern void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
				enum ploam_state new_state);

/*@ #FAITHFUL-PORT (#110 D7 Part B, patch 999y): the SyncE GTC-LOF handler and the flag it owns.
   The oracle calls `onu_synce_gtc_lof_handle` from the gtc_ds PRIMARY (hardirq) handler
   anon@0x4abac, immediately after `onu_gtc_ds_ploam_handle` (@0x4abc4). Ours is the COMBINED
   collect+FSM handler, so the equivalent point is straight after the DS-PLOAM drain block below.
   ⚠ `onu_synce_gtc_lof_flag` is ctrl+0x1364E and is GLOBAL, not file-static, because the oracle
   writes it from BOTH this file and drv_onu_gpe.c — a file-static would give each TU its own copy
   and the two writers would never see each other. Defined in drv_onu_gpe.c. */
extern void onu_synce_gtc_lof_handle(struct onu_control *ctrl);
extern uint8_t onu_synce_gtc_lof_flag;		/*@ ctrl+0x1364E */
extern uint8_t synce_b13511;			/*@ ctrl+0x13511, written @0x216ac */
extern uint8_t synce_cfg_store[8];		/*@ ctrl+0x13512, mode read @0x21668 */

/*@ Iteration bound for the DS-PLOAM drain loop. OURS-EXTRA and deliberately so — this is
   DEVIATIONS A14 (#110); the marker and the full rationale are at the loop itself, below.
   2x the ring size: the ring-full arm already caps a run of
   SUCCESSFUL reads at PLOAM_DS_RING_SIZE-1, so this can only be reached by a gtc_ploam_rd that
   returns a non-zero, non-(-3) code without consuming a FIFO entry. */
#define ONU_PLOAM_DS_DRAIN_MAX		(2 * PLOAM_DS_RING_SIZE)

/*@ #FAITHFUL-FIX(ploam loss o1 in thread) (W1436 part DF item 6): set by the hard-IRQ primary's overflow arm when the loss
   happened in O5, consumed by the thread half (onu_gtc_ds_ploam_loss_handle). Both run on CPU0 (the island). */
static unsigned int onu_ds_ploam_loss_o5;

/*@ #FAITHFUL-999zzzzs7 (W315 §4 / W316 §4, 2026-09-15): THE DS-PLOAM PRODUCER, IN HARD-IRQ CONTEXT.
   ORACLE onu_gtc_ds_ploam_handle @0x1fc70 (540 B), whose ONLY caller is the gtc_ds PRIMARY
   handler anon@0x4abac (jal @0x4abbc). Entry gate @0x1fc88-0x1fcc4: DSISTAT_1.RXDAT or
   DSSTAT_1.RXDAT set, else return 0. Then a rotated do-while (single back-edge @0x1fe30 ->
   @0x1fccc) that drains the WHOLE hardware FIFO while DSSTAT_1.RXDAT, one gtc_ploam_rd per
   iteration into ring[(wr+1)&0x7f], committing wr only on rc 0; loop exit tail-jumps
   onu_register_write(gtc+0x70, 1) @0x1fe64 = ACK RXDAT. The -3 (overflow) arm @0x1fd5c-0x1fe04
   is below, unchanged from 999x.
   🔴 WHY THIS IS ITS OWN FUNCTION AGAIN AND NOT A BLOCK INSIDE onu_gtc_ds_handle. From 2026-07
   to r517 we ran this drain INSIDE the threaded onu_gtc_ds_handle, after its 0x98C0 poll
   early-out — and that early-out returns when no alarm bit is set and the ring is EMPTY, which
   is exactly the state an RXDAT-only interrupt arrives in. Result on fibre (first PON-side run
   of the port, wake_logs/bootlog_ram.txt): no drain, no ack, level line still asserted,
   IRQF_ONESHOT re-enables it on thread exit -> the irq/101-gtc_ds thread storms at SCHED_FIFO 50
   (`sched: RT throttling activated` @136 s, `DL replenish lagged too much` @139 s), the FIFO it
   never read overflows, RXOFL takes the -3 arm, and our own faithful O5 recovery tears the
   session down every ~18 s. The oracle cannot reach that state: its drain runs here, in the
   PRIMARY, before its thread leg ever asks "is the ring empty". The early-out in
   onu_gtc_ds_handle is CORRECT for the thread — it is the oracle's @0x215c0 — once this
   function has run first. The bench could never show it: RXDAT never sets without an OLT.
   ⚠ HARD-IRQ SAFETY (W315 §2.2 oracle; re-measured on r562 for #423, W438 — a callee-set BFS with
   ./re_callees.py over both .ko, onu_gtc_ds_ploam_handle + onu_synce_gtc_lof_handle): 7.5.1's closure
   includes the O1 teardown (ploam_fsm_state_set -> ploam_fsm_cleanup, oracle anon@0x69754: COP,
   PE mailbox, enqueue flush); OURS no longer does since W1436 part DF item 6 — the O5 overflow arm
   hands the state change to the thread (#FAITHFUL-FIX(ploam loss o1 in thread), below; the leaf
   list that follows is r562's, measured WITH the teardown, so ours is now at most that). The
   external leaves are __udelay, printk, IFXOS_ElapsedTimeMSecGet,
   sprintf/strlen/memcpy, local_bh_disable/enable (onu_spin_lock_*), disable_irq_nosync/enable_irq
   (onu_irq_fx700_lol_set), the GPIO direction/to-irq calls, the cross-module optic_tx_enable /
   optic_ntr_enable, and the TO0 arm/disarm: the oracle's add_timer / del_timer, ours (#422,
   #FAITHFUL-DEVIATION(hrtimer slots)) ktime_get + hrtimer_start_range_ns / hrtimer_try_to_cancel
   (ours adds only memset and the compiler's fortify / stack-protector / WARN helpers).
   No mutex, no semaphore, no sleep on either side. ⚠ local_bh_enable from hard IRQ trips its
   WARN_ON_ONCE(in_hardirq()) — W400 ONU-17, same on both sides. onu_gtc_ds_handle (the thread) is
   the one that takes IFXOS_MutexGet.
   ⚠ Return value: the oracle returns 0 on the no-data path and whatever its tail calls leave in
   $2 otherwise; its caller ignores it and returns IRQ_WAKE_THREAD unconditionally. Ours returns
   0 everywhere for the same reason. */
int onu_gtc_ds_ploam_handle(struct onu_control *ctrl)
{
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	int read_msg = -1;
	/*@ #FAITHFUL-PORT (#152): ring producer indices, oracle $3/$17 @0x1fce0 */
	uint8_t oldprod, newprod;

	onu_lofev_now(&onu_lofev.pass_t);	/*@ #FAITHFUL-DEVIATION(lof events) — B53: this hard-IRQ pass's stamp (CP0 Count + jiffies), memory only */
	/*@ #FAITHFUL-PORT(473 drain loop head) — 999zzzzzzzzz6: the entry SHORT-CIRCUITS like 7.5.1's — DSISTAT_1
	   (@0x1fc9c); only when its RXDAT is clear is DSSTAT_1 read (@0x1fcb0). Ours read both unconditionally (found by
	   order_trace once 999zzzzzzzzz5 had put the loop test first). */
	/*@ #FAITHFUL-DEVIATION(lof events) — B53: the DSSTAT_1 value of each test is kept in memory (onu_lofev.dsstat_rd: the
	   primary's loss-of-frame record takes this pass's last one). Same reads, same order. */
	if ((gtc_r32(downstr_gtc_dsistat_1) & GTC_DSISTAT_1_RXDAT)
	    || ((onu_lofev.dsstat_rd = gtc_r32(downstr_gtc_dsstat_1)) & GTC_DSSTAT_1_RXDAT)) {
		unsigned int drain_guard = 0;

		/*@ #FAITHFUL-PORT (#149): the oracle's onu_gtc_ds_ploam_handle passes the
		   `ignore_ploam_rx_loss_enable` test-mode flag as gtc_ploam_rd's 4th argument,
		   loading it in the DELAY SLOT of its own `jal` (`lbu $7,0x565e($8)` @0x1fd3c),
		   and on the resulting -3 (overflow, message abandoned) drains the FIFO via
		   gtc_ploam_rd_flush (`jal` @0x1fd5c).
		   ⭐ This also gives tm_ignore_ploam_rx_loss_enable its FIRST READER: static_audit
		   (#137) had it as WRITE-ONLY-ABSENT, i.e. GCC could see nothing ever read it. Two
		   independent tools pointing at the same gap. */
		/*@ #FAITHFUL-PORT (#152, patch 991): READ STRAIGHT INTO THE RING.

		   Oracle `onu_gtc_ds_ploam_handle` @0x1fccc-0x1fd4c. Its four
		   gtc_ploam_rd arguments are the whole design:
		      $4 = &ring[newprod]      the slot being filled
		      $5 = &ring[oldprod]      the PREVIOUS slot == msg_prev
		      $6 = &repeat[newprod]    the per-slot repeat count
		      $7 = the test-mode flag (patch 990)
		   ⭐ So the ring supplies msg_prev structurally — which is why
		   patch 990's note said the oracle never needs gtc_ploam_rd to
		   write msg_prev back. Our old 1-deep ds_msg_previous WAS this
		   mechanism, flattened to one slot.
		   ⚠ The repeat count is CARRIED FORWARD from the previous slot
		   BEFORE the read (@0x1fd30-0x1fd34), so a run of identical
		   messages accumulates instead of resetting each time.
		   ⚠ The producer index advances ONLY on a successful read: the
		   oracle's `sb $17,-0xfa6($16)` @0x1fd4c is the delay slot of
		   the `j` on the SUCCESS path, not of the failure branch.
		   ⚠ FULL-RING CHECK FIRST (@0x1fd14 `bne $2,$17`): if the new
		   producer index would collide with the consumer the oracle
		   prints "PLOAM Rx - fifo overflow" WITHOUT calling gtc_ploam_rd.
		   🔴 CORRECTED 2026-09-27 (999zzzzzzzzz3; W544 D-2, W539 A4 corr. 6,
		   W209): it does NOT reach the flush. The arm puts -3 in $2
		   (@0x1fd2c, delay slot of `j 0x1fd54`), but the test there is
		   `bne $19,$2` and $19 holds the LAST gtc_ploam_rd return (-1 at
		   entry @0x1fe0c, 0 after a good read), never -3 on this path. So
		   it branches to the RXDAT re-test @0x1fe18, RXDAT is still set,
		   and the oracle SPINS in hard IRQ, one ERR line per pass. Ours
		   leaves into the message-lost arm instead: DEVIATIONS A14 (the
		   marker at the ring-full test below). */
		/*@ #FAITHFUL-PORT (#110, patch 999x): THE ORACLE DRAINS THE FIFO IN A LOOP.
		   `onu_gtc_ds_ploam_handle` @0x1fc70 is a WHILE loop whose test comes first —
		   exactly ONE back-edge in 0x1fc70..0x1fe8c, @0x1fe30 -> @0x1fccc, and the entry
		   jumps (0x1fe08) INTO that test @0x1fe18, which re-reads dsstat_1
		   (`onu_register_read(gtc+0x00)`) and enters the body only while RXDAT is set.
		   (Corrected by 999zzzzzzzzz5, W551 D1: this said "ROTATED do-while", and ours was
		   one — body first — until then.)
		   ⇒ Ours read AT MOST ONE MESSAGE PER HANDLER INVOCATION. On fiber a PLOAM
		   burst left the remainder sitting in the hardware FIFO until the next
		   interrupt — and our -3 arm then FLUSHED them, i.e. the backlog was
		   discarded rather than delivered.
		   ⚠ A NON-ZERO, NON-(-3) RETURN KEEPS DRAINING (@0x1fd54 `bne $19,$2` with
		   $2 = -3). Only -3 leaves the loop. Ours stopped on any non-zero.
		   ⚠ The success path jumps STRAIGHT to the loop test (@0x1fd48 `j 0x1fe18`
		   with `sb $17,-0xfa6($16)` in the delay slot), so the producer advances and
		   the next iteration begins with no further work in between. */
		/*@ #FAITHFUL-PORT(473 drain loop head) — 999zzzzzzzzz5: the loop TEST comes first. The oracle's
		   entry jumps (0x1fe08) into its loop head @0x1fe18, which reads DSSTAT_1 and runs the body only
		   while RXDAT is set — so a latched DSISTAT.RXDAT with an EMPTY FIFO acks and leaves without
		   calling gtc_ploam_rd. Ours was a do-while: it called gtc_ploam_rd on the empty FIFO, which logs
		   "PLOAM Rx - No data?! " at ERR from hard IRQ. The A14 bound is tested at the head as well. */
		while (((onu_lofev.dsstat_rd = gtc_r32(downstr_gtc_dsstat_1)) & GTC_DSSTAT_1_RXDAT)	/*@ #FAITHFUL-DEVIATION(lof events) */
		       && drain_guard++ < ONU_PLOAM_DS_DRAIN_MAX) {	/*@ #FAITHFUL-DEVIATION(ds_ploam drain bound) */
			oldprod = ploam_ctx->ds_ring_prod;
			newprod = (uint8_t)((oldprod + 1) & PLOAM_DS_RING_MASK);

			if (ploam_ctx->ds_ring_cons == newprod) {
				/*@ ORACLE $LC24 @.rodata.str1.4+0xaebc, printed at
				   level 2 = ONU_DBG_ERR (@0x1fd1c/@0x1fd20). */
				ONU_DEBUG_ERR("PLOAM Rx - fifo overflow");
				/*@ #FAITHFUL-DEVIATION(ds_ploam drain bound) — DEVIATIONS
				   A14, the RING-FULL exit (W544 D-2). The oracle never
				   leaves here (head comment): it re-reads RXDAT and spins
				   in hard IRQ while nothing can consume the ring. Ours
				   breaks out into the message-lost arm below: the backlog
				   is dropped and, in O5, upstream is cut (0,1) and the FSM
				   goes to O1 — it stops emitting and re-activates. */
				read_msg = -3;
				break;
			}

			ploam_ctx->ds_ring_repeat[newprod] =
					ploam_ctx->ds_ring_repeat[oldprod];

			read_msg =
			    gtc_ploam_rd(&ploam_ctx->ds_ring[newprod],
					 &ploam_ctx->ds_ring[oldprod],
					 &ploam_ctx->ds_ring_repeat[newprod],
					 tm_ignore_ploam_rx_loss_enable);

			/*@ 🔴 DELETED HERE by 999x: an `onu_ploam_log(ONU_EVENT_PLOAM_DS, ...)`
			   on this success path. It was a genuine DUPLICATE, not a
			   decomposition artefact. The oracle has exactly TWO onu_ploam_log
			   call sites in the whole module — `ploam_fsm+0x74` @0x69b5c (DS) and
			   `ploam_msg_send+0x28` @0x69d58 (US) — and we already implement BOTH
			   at the matching sites (drv_onu_ploam.c:2998 with size 0xc, and
			   :113/:148). So every downstream message was logged TWICE: once when
			   it entered the ring, once when the FSM consumed it.
			   ⚠ It matters more with the drain loop than it did without one: a
			   burst of N messages would have pushed 2N events into the per-FD event
			   FIFO that #157 sizes from the event mask, i.e. we could overflow the
			   very FIFO stock dimensions for the single-log rate. */
			if (read_msg == 0) {
				ploam_ctx->ds_ring_prod = newprod;
				/*@ #FAITHFUL-DEVIATION(lof events) — B53: this message's arrival, memory only */
				onu_lofev_ploam_note(ploam_ctx->ds_ring[newprod].msg_id,
						     ploam_ctx->ds_ring[newprod].onu_id,
						     ploam_ctx->ds_ring_repeat[newprod], 0);
			} else if (read_msg == -3)
				break;
		}

		/*@ #FAITHFUL-DEVIATION(ds_ploam drain bound) — DEVIATIONS A14, task #110.
		   ⚠ MARKER ADDED 2026-09-09 by 999zzzzr5 (#326): this site carried a
		   `#FAITHFUL-PORT` block and no deviation-class marker at all, so the
		   regenerable census at the head of DEVIATIONS.md could not rediscover it
		   and the register UNDER-counted by one. The prose below is unchanged and
		   was already correct; only the marker is new. Gate 2bm pins the bound.
		   DEFENSIVE BOUND — ours-extra, deliberately. The oracle's loop is bounded
		   only by the hardware FIFO emptying. Two of our own exits are naturally
		   bounded (a successful read advances prod, so after at most
		   PLOAM_DS_RING_SIZE-1 of them the ring-full arm breaks out), but a
		   gtc_ploam_rd that keeps returning a non-zero, non-(-3) code WITHOUT
		   consuming a FIFO entry would spin forever with RXDAT stuck set. This runs
		   in interrupt context on a board whose only hard recovery is a physical
		   re-seat, so the bound costs nothing and the alternative is unrecoverable.
		   Same precedent as lock_audit's rationale: a verbatim transcription can
		   inherit a hazard stock tolerates but we cannot. */
		if (drain_guard > ONU_PLOAM_DS_DRAIN_MAX)	/* only the bound failing with RXDAT still set leaves it above MAX */
			ONU_DEBUG_ERR("PLOAM ds drain loop hit the %u-iteration bound",
				      (unsigned int)ONU_PLOAM_DS_DRAIN_MAX);

		if (read_msg == -3) {
			/*@ #FAITHFUL-PORT (#110, patch 999x): THE OVERFLOW RECOVERY ARM.
			   ORACLE @0x1fd5c-0x1fe04, and WE IMPLEMENTED NONE OF IT beyond the
			   flush. This is the most PON-consequential gap left in #110: on
			   fiber, an overflow used to leave us sitting in O5 still
			   transmitting against a PLOAM stream we have lost sync with —
			   exactly what an OLT rogue-detects.
			   ⚠ Order is the oracle's: flush, then ACK, then reset the ring. */
			gtc_ploam_rd_flush();				/*@ @0x1fd5c */
			gtc_w32(GTC_DSISTAT_1_RXDAT,
				downstr_gtc_dsistat_1);			/*@ @0x1fd6c */
			/*@ RING RESET (@0x1fd80 `sb $zero,-0xfa5($2)` = cons,
			   @0x1fd84 `sb $zero,-0xfa6($2)` = prod). Ours left the indices
			   where they were, so the post-overflow ring still held stale
			   entries the consumer would read as fresh. */
			ploam_ctx->ds_ring_cons = 0;
			ploam_ctx->ds_ring_prod = 0;
			/*@ #FAITHFUL-DEVIATION(lof events) — B53: the ring reset (its messages dropped) and the state it happened in */
			onu_lofev_ploam_note((uint8_t)ploam_ctx->curr_state, 0, 0, 1);
			if (ploam_ctx->curr_state == PLOAM_STATE_O5) {	/*@ @0x1fd8c */
				/* ORACLE $LC25 @.rodata.str1.4+0xaed8. */
				ONU_DEBUG_ERR("PLOAM loss detected, it could cause "
					      "unencrypted GEM ports, forcing OLT "
					      "reconfig");
				/*@ CUT UPSTREAM, then force O1. `gtc_tx_control(0,1)`
				   @0x1fda4 is the 2-arg form landed by 999n (#158) —
				   a0 = enable 0, a1 = ploam_request_only 1: two direct GTC
				   read-modify-writes and a 1 ms delay — it stays HERE, so
				   upstream stops in the interrupt that saw the loss.
				   `ploam_fsm_state_set(&ctrl->ploam_ctx, O1)` @0x1fdd4 is
				   a TAIL CALL (`j`, $ra already restored) from this
				   hard-IRQ function. */
				gtc_tx_control(0, 1);			/*@ @0x1fda4 */
				/*@ 🔴 #FAITHFUL-FIX(ploam loss o1 in thread) — DEVIATIONS §C
				   (W1436 part DF item 6, found by the outside review; oracle
				   ORA Q8). 7.5.1's O1 entry runs ploam_fsm_cleanup HERE, in hard
				   IRQ: up to 32 gtc_tcont_delete + gpe_enqueue_enable (TMU
				   EPMT/SBIT indirect reads, PE table messages, COP operations —
				   command/data register pairs guarded by onu_spin_lock_get mode
				   1, which takes no lock), a second gtc_tx_control and a 5 ms
				   delay. A process-context indirect access interrupted between
				   its command and its data reads the cleanup's row. Ours marks
				   the loss and the thread half (onu_isr_gtc_ds, woken by this
				   interrupt's IRQ_WAKE_THREAD) runs the same state change FIRST,
				   before its own pass — onu_gtc_ds_ploam_loss_handle below.
				   The drain, the flush, the ack, the ring reset and the upstream
				   cut stay in this primary. */
				WRITE_ONCE(onu_ds_ploam_loss_o5, 1);
			} else {
				/*@ ORACLE $LC26 @.rodata.str1.4+0xaf28, tail call @0x1fe00. */
				ONU_DEBUG_ERR("PLOAM loss detected, but not in O5");
			}
		} else {
			/*@ #FAITHFUL-999zzzzs7 — THE NORMAL DRAIN END ACKS RXDAT. ORACLE @0x1fe5c/@0x1fe64:
			   the loop exit (DSSTAT_1.RXDAT clear) tail-jumps
			   onu_register_write(gtc+0x70, 1) — a write-1 to DSISTAT_1 bit 0 AFTER the
			   drain. We used to ack RXDAT only inside the -3 arm and otherwise
			   relied on onu_gtc_ds_handle's end-of-handler ack — which its own
			   0x98C0 early-out skips when the ring is empty, so an RXDAT-only
			   interrupt was never acked at all (W316 §4: the level line re-fires,
			   the irq/101-gtc_ds thread storms at FIFO 50, `sched: RT throttling
			   activated`, and the FIFO it never drained overflows — the 18 s
			   PLOAM-loss cycle in wake_logs/bootlog_ram.txt). */
			gtc_w32(GTC_DSISTAT_1_RXDAT, downstr_gtc_dsistat_1);	/*@ @0x1fe64 */
		}
	}

	return 0;
}

/*@ #FAITHFUL-FIX(ploam loss o1 in thread) — DEVIATIONS §C (W1436 part DF item 6, found by the outside review). The second
   half of the O5 overflow arm above: 7.5.1's tail call ploam_fsm_state_set(ctx, O1) @0x1fdd4, run from the gtc_ds THREAD
   half (onu_isr_gtc_ds) before anything else it does, so its cleanup's indirect table accesses and delays run in process
   context like every other state change. The thread is woken by the very interrupt that saw the loss (the primary returns
   IRQ_WAKE_THREAD unconditionally), so the FSM pass that follows sees O1, as 7.5.1's thread does.
   ⚠ Only while still in O5: between the two halves an ioctl or a timer may already have moved the FSM; that transition did
   its own teardown, and forcing O1 over it (e.g. over a state userland just set) would be ours, not 7.5.1's. */
void onu_gtc_ds_ploam_loss_handle(struct onu_control *ctrl)
{
	if (READ_ONCE(onu_ds_ploam_loss_o5) == 0)
		return;
	WRITE_ONCE(onu_ds_ploam_loss_o5, 0);
	if (ctrl->ploam_ctx.curr_state == PLOAM_STATE_O5)
		ploam_fsm_state_set(&ctrl->ploam_ctx, PLOAM_STATE_O1);	/*@ 7.5.1 @0x1fdd4, there in hard IRQ */
}

enum onu_errorcode onu_gtc_ds_handle(struct onu_control *ctrl,
				     uint32_t timer_no)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	/*@ #110 D7 Part B (999y): the SyncE mode read by the sync leg, oracle $2 @0x21668. */
	uint32_t synce_mode;
#if 0				/* (defined(LINUX) && defined(__KERNEL__)) */
	static unsigned long old_jiffies;
#endif
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	vuint32_t downstr_gtc_dsistat_1, downstr_gtc_dsstat_1;
	/*@ #FAITHFUL-999zzzzt3 (W325 salvage wave): ORACLE onu_gtc_ds_handle @0x21544 tests the line-enable
	   flag FIRST -- `lbu $2,-0x287($18)' (ctrl+0xFD79) @0x21568, `bnez' @0x2156c, else
	   `j 0x218fc' with `move $2,$zero' @0x21578: return 0 BEFORE the two register reads
	   (@0x21588 dsimask_1, @0x21598 dsstat_1) and WITHOUT the ack. Ours compiled the gate
	   out (`#ifdef ONU_LIBRARY'), so a disabled line still ran the whole handler. */
	if (!ctrl->ploam_fsm_enable)
		return ret;
	downstr_gtc_dsistat_1 = gtc_r32(downstr_gtc_dsistat_1);
	downstr_gtc_dsstat_1 = gtc_r32(downstr_gtc_dsstat_1);
	onu_lofev_ds_note(downstr_gtc_dsistat_1, downstr_gtc_dsstat_1);	/*@ #FAITHFUL-DEVIATION(lof events) — B53: memory only */

	if (timer_no == ONU_MAX_TIMER) {
		/*@ #FAITHFUL-PORT (#110 D7, patch 999v). ORACLE @0x215b4: `andi $2,$2,0x98c0`.
		   Ours ORed in GTC_DSISTAT_1_RXDAT (0x1) as well, making the mask 0x98C1.
		   ⭐ THE ORACLE EXCLUDES RXDAT ON PURPOSE. On the timer-poll path a pending
		   RXDAT is not by itself work: the oracle falls through to compare the DS
		   PLOAM ring indices (@0x215c0 ctrl+0xF05B = cons, @0x215c4 ctrl+0xF05A =
		   prod) and returns 0 when the ring is EMPTY. So the question it asks is
		   "is there a message QUEUED", not "did the RXDAT bit latch".
		   Ours asked neither: with RXDAT in the mask we ran the whole handler on
		   every poll where the bit was set even with an empty ring, and — because
		   we never looked at the indices — we could also early-return with a NON-empty
		   ring when no istat bit happened to be set.
		   ⚠ The oracle's @0x215f0 `beqz $2` after the index arithmetic tests a
		   computed ADDRESS (ring base + slot*0x3a), which is never 0. Dead branch;
		   deliberately not reproduced. */
		if ((downstr_gtc_dsistat_1 &
		     (GTC_DSISTAT_1_GTCLSF |
		      GTC_DSISTAT_1_GTCLOF | GTC_DSISTAT_1_DLOS |
		      GTC_DSISTAT_1_BERINTV | GTC_DSISTAT_1_SF)) == 0) {
			if (ploam_ctx->ds_ring_cons == ploam_ctx->ds_ring_prod)
				return ret;
		}
	}

	/*@ PSync — #FAITHFUL-PORT (#110 D7, patch 999v). ORACLE @0x21608-0x216d8.
	   The old body was two lines and diverged three ways: the condition (see
	   GTC_DS_IN_SYNC above), the missing debounce latch, and three absent
	   optic_rx_pma_rx_data_reset() calls. On fiber, failing to re-arm the PMA on a
	   sync transition is the difference between recovering the receiver and sitting
	   in O1 declaring a sync the hardware has not actually achieved. */
	if (ploam_ctx->curr_state == PLOAM_STATE_O1) {
		const bool in_sync = GTC_DS_IN_SYNC(downstr_gtc_dsstat_1);
		const uint32_t now = (uint32_t)jiffies;
		const bool fast = onu_o1_fast(&onu_o1, now, HZ);
		const uint32_t next_ms = fast ? ONU_O1_LOOK_MS : ONU_TIMER_SYNC_VALUE;
		const enum onu_o1_act act = onu_o1_look(&onu_o1, fast, in_sync, ploam_ctx->sync_latch != 0,
							timer_no == ONU_MAX_TIMER, now, HZ);

		onu_o1_note_look(act);
		if (in_sync) {
			if (ploam_ctx->sync_latch == 0) {
				/* FIRST sighting: re-arm the PMA, latch, restart TO0. */
				optic_rx_pma_rx_data_reset();		/*@ @0x21630 */
				ploam_ctx->sync_latch = 1;			/*@ @0x21638 */
				onu_timer_stop(ONU_TIMER_TO0);		/*@ @0x2163c */
				onu_timer_start(ONU_TIMER_TO0,
						next_ms);
			} else {
				/* SECOND sighting: now it counts. */
				ploam_ctx->sync_latch = 0;			/*@ @0x2165c */
				ploam_ctx->event |= PLOAM_GTC_FRAME_SYNC; /*@ @0x21660 */
				/*@ #FAITHFUL-PORT (#110 D7 Part B, patch 999y): the LOS-pin /
				   SyncE leg @0x21668-0x216bc, which 999v deferred because the
				   flag had no reader. `onu_synce_gtc_lof_handle` is that
				   reader, so it lands now.
				   ⚠⚠ `$20` IN THE ORACLE'S `beq $2,$20` @0x21678 IS NOT A
				   CONSTANT AND READS LIKE ONE. It is `lw $20,-0x1660($18)`
				   @0x21600 = ploam_ctx->curr_state — but GCC knows curr_state
				   is provably 1 (O1) on this path, so it reuses the register
				   both as the sync-latch value stored @0x21638 and as the
				   literal 1 compared here. The arm is `synce_mode == 1`, not a
				   comparison against the PLOAM state. Reading it the other way
				   would have produced a test that is almost never true. */
				memcpy(&synce_mode, &synce_cfg_store[0],
				       sizeof(synce_mode));	/*@ @0x21668 lwl/lwr */
				if (synce_mode == 0) {
					/*@ #FAITHFUL-999zzzzu5 (W335 §1.3b/§9, TASKS #398): ORACLE @0x21688 `jal anon@0x1e9b0`
					   (a0 = ctrl in the delay slot @0x2168c), `bnez $2` @0x21690 skips,
					   @0x21698 `jal onu_los_pin_update` with a0 = 0 in the delay slot
					   @0x2169c. THE LOS RECOVERY EDGE: on the second in-sync sighting
					   in O1, if nothing (RSSI-LOS latch ctrl+0x1364D, GTC-LOF flag
					   ctrl+0x1364E) still asserts LOS, drive the host-facing pin LOW
					   (onu_gpio_val_set(pin, 0, 1) -> gpio_direction_output(pin, 0)).
					   Every other mod_onu caller passes 1, so without this arm the pin
					   was a one-way latch. Inert while onu_control+0x12FB4 == -1 (no
					   LOS pin configured by userland), W335 §9.1. The predicate is the
					   COUNTER path's synce_los_pin_hold, exported by this patch. */
					if (synce_los_pin_hold() == 0)			/*@ @0x21688 / @0x21690 */
						onu_los_pin_update(0);			/*@ @0x21698, a0 = 0 */
				} else if (synce_mode == 1) {
					synce_b13511 = 5;		/*@ @0x216a8/@0x216ac */
				}
				/*@ UNCONDITIONAL — `sb $zero,0x364e($2)` @0x216bc is the DELAY
				   SLOT of the `j 0x216dc` @0x216b8, so every arm above reaches
				   it, including the deferred one. */
				onu_synce_gtc_lof_flag = 0;
			}
		} else if (act == ONU_O1_WAIT) {
			/* a message's pass goes on as ever, and TO0 is still armed; TO0's own pass has nothing else to do */
			if (timer_no == ONU_TIMER_TO0) {
				onu_timer_stop(ONU_TIMER_TO0);
				onu_timer_start(ONU_TIMER_TO0, ONU_O1_LOOK_MS);
				return ret;
			}
		} else {
			onu_timer_stop(ONU_TIMER_TO0);			/*@ @0x216c0 */
			onu_timer_start(ONU_TIMER_TO0,
					next_ms);
			optic_rx_pma_rx_data_reset();
		}
	}

	/*@ O6 re-sync poll — #FAITHFUL-PORT (#110 D7, patch 999v). ORACLE @0x216dc-0x21748,
	   entered only from the TO0 tick (`bnez $17` @0x216dc skips it for every other
	   timer, and ONU_TIMER_TO0 == 0). We had no O6 leg at all: after a downstream
	   outage in O6 the receiver was never re-armed and the 10 ms retry never ran. */
	if (timer_no == ONU_TIMER_TO0 &&
	    ploam_ctx->curr_state == PLOAM_STATE_O6) {		/*@ @0x216f0 */
		if (GTC_DS_IN_SYNC(downstr_gtc_dsstat_1)) {	/*@ @0x21700 */
			if (ploam_ctx->sync_latch == 0) {
				optic_rx_pma_rx_data_reset();	/*@ @0x21718 */
				ploam_ctx->sync_latch = 1;		/*@ @0x21724 */
				onu_timer_start(ONU_TIMER_TO0,
					ONU_TIMER_O6_RESYNC_VALUE); /*@ @0x2172c */
			} else {
				/*@ ⚠ @0x21740 is the DELAY SLOT of the `j` at @0x2173c, so this
				   store is UNCONDITIONAL on that path — it is the latch clear,
				   not a conditional one. */
				ploam_ctx->sync_latch = 0;
			}
		} else {
			/*@ ⚠ a0 was zeroed at @0x21708, the delay slot of the `bne` that got
			   us here — the argument is set up before the branch resolves. */
			onu_timer_start(ONU_TIMER_TO0,
					ONU_TIMER_O6_RESYNC_VALUE);	/*@ @0x21744 */
		}
	}

	/*@ LOF — #FAITHFUL-PORT (#110 D7, patch 999w). ORACLE @0x2174c-0x21780.
	   This replaces TWO legs that were both wrong:
	       if (dsistat & DLOS)            event |= PLOAM_LOS;
	       if (dsistat & (GTCLSF|GTCLOF)) event |= PLOAM_LOS;   <- note: LOS, not LOF
	   The oracle has ONE leg. It tests GTCLOF(0x40) alone, gates on the PLOAM state, and raises
	   BOTH alarms — `ori $3,$4,0x60` @0x2177c, and 0x60 is exactly
	   PLOAM_LOS(0x20)|PLOAM_LOF(0x40). Ours raised only PLOAM_LOS from a branch whose own
	   comment said "LOF", which reads like a carried 4.5.0 bug: the FSM was never told the
	   difference between losing light and losing frame lock.
	   ⚠ THE ORACLE NEVER TESTS DLOS IN THIS FUNCTION. Verified exhaustively, not assumed: the
	   only dsistat tests in 0x21544..0x2191c are 0x98C0 (the poll early-out), 0x40 here, and
	   0x8000 & dsimask (BER); its three anon callees are the @0x1e9b0 LOS predicate, @0x213fc
	   (twice, BER) and the @0x21480 state-change log — none of them a DLOS handler. DLOS stays
	   UNMASKED in dsimask, so it still wakes the handler; the oracle simply does not turn it
	   into a PLOAM event here.
	   ⚠ The `curr_state != O1` gate matters: in O1 the ONU is hunting for frame sync, and the
	   O1 leg above already owns that transition. Without the gate we injected LOS into the very
	   state whose job is to acquire sync. */
	if (downstr_gtc_dsistat_1 & GTC_DSISTAT_1_GTCLOF) {	/*@ @0x21750 */
		if (ploam_ctx->curr_state != PLOAM_STATE_O1) {	/*@ @0x2176c */
			/*@ #FAITHFUL-PORT (999y): the SyncE GTC-LOF flag, held back by 999w
			   because it had no reader and GCC would have deleted it along with
			   every store. `onu_synce_gtc_lof_handle` is now that reader.
			   ⚠ Unlike its sibling in the sync leg, `sb $3,0x364e($2)` @0x21778 is
			   a PLAIN instruction inside the `curr_state != O1` block — NOT a delay
			   slot — so it is correctly gated here. Checked, because the other one
			   in this same function is a delay slot and therefore unconditional. */
			onu_synce_gtc_lof_flag = 1;			/*@ @0x21778 */
			ploam_ctx->event |= (PLOAM_LOS | PLOAM_LOF);	/*@ @0x2177c */
		}
	}

	/* SF */
	gtc_refresh_rdi();

	/*@ #FAITHFUL-999zzzzs7 (W315/W316): the DS-PLOAM drain and the SyncE-LOF handling that sat here
	   from 2026-07 to r517 now run in the HARD-IRQ PRIMARY — onu_isr_gtc_ds_primary ->
	   onu_gtc_ds_ploam_handle (above) -> onu_synce_gtc_lof_handle — exactly where the oracle
	   runs them (anon@0x4abac @0x4abbc/@0x4abc4). THIS function is the oracle's THREAD/TIMER
	   leg @0x21544 (984 B), whose callee set has NO gtc_ploam_rd: it CONSUMES the ring (one
	   ploam_fsm per wake), it never fills it. The 0x98C0 early-out at the top of this function
	   is that leg's own @0x215c0 and is only correct because the primary has already drained
	   and acked; do not move the drain back here. */
	/* BER interval expired */
	if ((downstr_gtc_dsistat_1 & ploam_ctx->
	     dsimask) & GTC_DSISTAT_1_BERINTV) {
#if 0				/* (defined(LINUX) && defined(__KERNEL__)) */
		unsigned long tmp;
		tmp = jiffies - old_jiffies;
		old_jiffies = jiffies;
		ONU_DEBUG_ERR("IRQ REI %u", tmp / HZ);
#endif
		/*@ #FAITHFUL-999zzzzhv The oracle posts the SF/SD alarms from THIS gate — its two
		   calls to anon@0x213fc are @0x217b0 and @0x217cc, both inside the
		   `dsistat & dsimask & GTC_DSISTAT_1_BERINTV(0x8000)` arm this block is:
		     217ac  move  $5,$zero          alarm_id 0
		     217b0  jal   0x213fc
		     217b4    ext $6,$6,0xb,0x1     DELAY SLOT: bit 11 = GTC_DSSTAT_1_SD
		     217c8  addiu $5,$zero,0x1      alarm_id 1
		     217cc  jal   0x213fc
		     217d0    ext $6,$6,0xc,0x1     DELAY SLOT: bit 12 = GTC_DSSTAT_1_SF
		   The sampled word is `sp+0x10` = onu_register_read(gtc + 0x00) = dsstat_1, read at
		   @0x21598/@0x215a0 (its sibling @0x21588 reads gtc+0x70 = dsimask_1 into sp+0x14).
		   ⚠ SD IS ALARM 0 AND SF IS ALARM 1, not the other way round — the ids follow the
		   BIT ORDER, and getting them backwards would report a degrade as a failure. */
		/*@ #FAITHFUL-999zzzzt3 (W325 salvage wave): THE ORDER, AND THE TWO ABORTS. ORACLE @0x217a4-0x217ec:
		   alarm 0 (SD) is posted first and `bnez $2,0x218d8' @0x217b8 leaves the handler with
		   event_add's code in $18 (the 0x218d8 tail is the ack + `move $2,$18'); alarm 1 (SF)
		   likewise @0x217d4; ONLY THEN `ori $2,$2,0x400' (PLOAM_BER_EXPIRED) @0x217e4 and
		   `jal gtc_total_berr_update' @0x217e8. Ours set the event and updated BERR first and
		   discarded both posts' return codes, so a full event FIFO never stopped the handler. */
		ret = onu_gtc_alarm_set(ctrl, 0,
			(downstr_gtc_dsstat_1 & GTC_DSSTAT_1_SD) ? 1u : 0u);
		if (ret != ONU_STATUS_OK)
			goto err;				/*@ @0x217b8 */
		ret = onu_gtc_alarm_set(ctrl, 1,
			(downstr_gtc_dsstat_1 & GTC_DSSTAT_1_SF) ? 1u : 0u);
		if (ret != ONU_STATUS_OK)
			goto err;				/*@ @0x217d4 */
		ploam_ctx->event |= PLOAM_BER_EXPIRED;		/*@ @0x217e4 ori 0x400 */
		gtc_total_berr_update(ctrl);			/*@ @0x217e8 */
	}
	switch (timer_no) {
	case ONU_TIMER_TO1:
		ploam_ctx->event |= PLOAM_TO1_EXPIRED;
		break;
	case ONU_TIMER_TO2:
		ploam_ctx->event |= PLOAM_TO2_EXPIRED;
		break;
	}

	/*@ #FAITHFUL-PORT (#110 D7, patch 999v). ORACLE @0x21838-0x218ac.
	   The oracle bails out here ONLY when there is also nothing queued: after
	   `event == 0` it compares the DS PLOAM ring indices (@0x2186c/@0x21870) and
	   returns -1 only if cons == prod. A queued downstream message with no event
	   flag set still reaches ploam_fsm. Ours returned -1 unconditionally, so such a
	   message sat in the ring until some later interrupt happened to set an event. */
	if (timer_no != ONU_TIMER_TO0 && ploam_ctx->event == 0 &&
	    ploam_ctx->ds_ring_cons == ploam_ctx->ds_ring_prod) {
		ret = ONU_STATUS_ERR;
		goto err;
	}

	if ((ret = ploam_fsm(ploam_ctx)) < 0) {
		ret = ONU_STATUS_ERR;
		goto err;
	}

	if (ret & PLOAM_FSM_STATE_CHANGED)
		onu_ploam_state_change(ctrl,
				  ploam_ctx->curr_state,
				  ploam_ctx->previous_state,
				  ploam_ctx->elapsed_msec);

err:
	/*@ #FAITHFUL-PORT (#110 D7, patch 999w). ORACLE @0x218e0-0x218f4: the ACK masks with
	   `lw $2,-0xf8c($16)` = ctrl+0xF074 = ploam_ctx->dsimask, the SOFTWARE SHADOW — not a fresh
	   read of the hardware DSIMASK_1 register, which is what we were doing.
	   ⭐ Ours was inconsistent with ITSELF: the BER test a few lines up already uses
	   ploam_ctx->dsimask. Two sources for one quantity in one function.
	   ⚠ Behaviour-identical TODAY and checked rather than assumed — the shadow is initialised to
	   RXDAT|GTCLOF|GTCLSF|DLOS|SF (drv_onu_ll_gtc.c:278) = 0x18C1, and the live register on the
	   bench reads exactly 0x18C1. The point is that they can DIVERGE (anything that writes
	   DSIMASK_1 without updating the shadow, or vice versa), and the oracle's choice is the one
	   that keeps the ACK consistent with the mask the handler actually filtered on.
	   ⇒ This also removes our third onu_register_read, taking the count to the oracle's 2. */
	{
		/*@ #FAITHFUL-DEVIATION(gtc alarm view) — DEVIATIONS §B B39 (W653 §2.2): count the acknowledged gtcag latch
		   bits, then the same ack as before (the value is computed once; same two loads as 7.5.1 @0x218e0/0x218e4). */
		const uint32_t ack = downstr_gtc_dsistat_1 & ploam_ctx->dsimask;

		gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_DSISTAT, ack);
		gtc_w32(ack, downstr_gtc_dsistat_1);
	}

	return ret;

}

#ifndef ONU_LIBRARY
enum onu_errorcode onu_device_list_add(struct onu_control *ctrl,
				       struct onu_device *p_dev)
{
	struct onu_device *old;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	if (ctrl->p_dev_head == NULL) {
		ctrl->p_dev_head = p_dev;
	} else {
		old = ctrl->p_dev_head;
		while (old->p_next)
			old = old->p_next;

		old->p_next = p_dev;
		p_dev->p_previous = old;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_device_list_delete(struct onu_control *ctrl,
					  struct onu_device *p_dev)
{
	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	if (p_dev->p_previous && p_dev->p_next) {
		((struct onu_device *)p_dev->p_previous)->p_next =
							p_dev->p_next;
		((struct onu_device *)p_dev->p_next)->p_previous =
							p_dev->p_previous;
	} else if (p_dev->p_previous && (p_dev->p_next == NULL)) {
		((struct onu_device *)p_dev->p_previous)->p_next = NULL;
	} else if ((p_dev->p_previous == NULL) && p_dev->p_next) {
		((struct onu_device *)p_dev->p_next)->p_previous = NULL;
		ctrl->p_dev_head = p_dev->p_next;
	} else {
		ctrl->p_dev_head = NULL;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);

	return ONU_STATUS_OK;
}
#endif

#ifdef INCLUDE_DEBUG_SUPPORT
enum onu_errorcode onu_debug_level_set(struct onu_device *p_dev,
				       const struct onu_dbg_level *param)
{
	(void)p_dev;

	if (param->level >= 4) {
		ONU_DEBUG_ASSERT751("onu_debug_level_set", 816, "param->level > ONU_DBG_OFF");
		return ONU751_VALUE_RANGE_ERR;	/*@ #FAITHFUL D-wave3: oracle @0x1f000 */
	}

	onu_debug_lvl = param->level;

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_debug_level_get(struct onu_device *p_dev,
				       struct onu_dbg_level *param)
{
	(void)p_dev;

	param->level = onu_debug_lvl;

	return ONU_STATUS_OK;
}
#endif

enum gpe_chip onu_chip_get(void)
{
	uint32_t chipid, config;
	uint16_t ver;

	status_chipid_get(&chipid, &config);

	ver = 0xA00 + ((((config & STATUS_CONFIG_SUBVERS_MASK) >>
			 STATUS_CONFIG_SUBVERS_OFFSET) >> 2) << 8);
	ver |= ((((config & STATUS_CONFIG_SUBVERS_MASK) >>
		  STATUS_CONFIG_SUBVERS_OFFSET) & 3) + 1);
	ver |= (((chipid & STATUS_CHIPID_VERSION_MASK) >>
		 STATUS_CHIPID_VERSION_OFFSET) << 4);

	switch (ver) {
	case 0xA11:
		return GPE_CHIP_A11;
	case 0xA12:
		return GPE_CHIP_A12;
	/*@ #FAITHFUL-999zzzzv3 (W372 B2): ORACLE onu_chip_get @0x1ffd8 -- key - 0xa11 (`addiu -0xa11` @0x2001c), bound
	   `sltiu 0x13` @0x20024, then a 19-word table at .rodata+0x18594 (HI16/LO16 .rodata @0x20030/0x20034):
	   idx16 (0xA21) -> 0xa21, idx17 (0xA22) -> 0xa22, idx18 (0xA23) -> 0xa22, every other slot 0. 4.5.0
	   folded all three into A21, so gpe_capability_get's hw_version read 2593 where stock reads 2594 on the
	   same die. mod_optic's optic_ll_status_chip_get @0x149bc maps identically (999zzzzzzzzzzh0). */
	case 0xA21:
		return GPE_CHIP_A21;
	case 0xA22:
	case 0xA23:
		return GPE_CHIP_A22;
	default:
		return GPE_CHIP_UNKNOWN;
	}
}

/*@ D57 companion — oracle-verified device-type string table + helper.
   Oracle onu_version_get@0x2009c byte-copies onu_device_type_string_get@0x20050's
   returned pointer into param->device_type[80] @offset 400; the helper indexes
   this 9-entry table by gpe_capability.device_type (=4 for this FALC ON-S /
   PEB/PEF 98035 HW, set by gpe_device_capability_get fuse-case-3). Table content
   extracted from the oracle .rodata via ELF relocations. */
static const char * const onu_device_type_str[] = {
	"UNKNOWN",
	"PEB/PEF 98010, FALC ON-D",
	"PEB/PEF 98020, FALC ON-V",
	"PEB/PEF 98030, FALC ON-M",
	"PEB/PEF 98035, FALC ON-S",
	"PEB/PEF 98011, FALC ON-D2",
	"PEB/PEF 98036, FALC ON-SR",
	"PEB/PEF 98021, FALC ON-V2",
	"PEB/PEF 98001, FALC ON-PHY",
};

/* defined in drv_onu_gpe.c; the 4.5.0 tree ships no public header prototype
   (drv_onu_lan.c:net_lan_max_port_get calls it the same way). */
extern enum onu_errorcode gpe_device_capability_get(struct gpe_capability *cap);

/*@ #FAITHFUL-999zzzzgw no longer file-static: onu_proc_version_get needs it for the
   oracle's third /proc line. Declared in drv_onu_api.h beside onu_whatversion. */
const char *onu_device_type_string_get(void)
{
	struct gpe_capability cap;

	if (gpe_device_capability_get(&cap) != ONU_STATUS_OK ||
	    cap.device_type >= ARRAY_SIZE(onu_device_type_str))
		return "UNKNOWN";

	return onu_device_type_str[cap.device_type];
}

enum onu_errorcode onu_version_get(struct onu_device *p_dev,
				   struct onu_version_string *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	int cop_id;
	int cop_major = 0, cop_minor = 0;
	int max_cop_major = 0, max_cop_minor = 0;
	uint32_t chipid, chipid_partnr, chipid_version;
	uint32_t config, config_subvers;

	/* ONU driver */
	strncpy(&param->onu_version[0],
		onu_ver_str,
		sizeof(param->onu_version));
	param->onu_version[sizeof(param->onu_version) - 1] = '\0';

	/*@ PE firmware — #FAITHFUL-999zzzzgq 7.5.1 @0x20130-0x201a4.  We reported SLOT 0 ONLY;
	   the oracle walks all SIX PE slots (`addiu $18,$zero,0x6' @0x20118, stride 0x34 in the
	   loop's delay slot @0x201a4) and appends every DISTINCT non-zero version, separated by
	   ", ".  On a unit with more than one PE image loaded, stock reports them all and we
	   reported the first.
	     20130  lwl/lwr $17,0($16)     w = the slot's packed version word
	     20138  beqz  $17,0x2019c      w == 0        -> next slot
	     20140  beq   $3,$17,0x2019c   w == previous -> next slot
	     20144    sltiu $2,$19,0x30    DELAY SLOT: is the running offset still < 0x30?
	     20158  movn  $7,$5,$19        a3 = ($19 != 0) ? ", " : ""
	     20160  subu  $5,$fp,$19       a1 = 0x50 - off, the remaining field
	     20164  beqz  $2,0x2019c       offset >= 0x30 -> next slot
	     20188  jal   snprintf         '%s%u.%u.%u.%u' with the word's four BYTES
	     20190  blez  $2,0x2019c       snprintf failed -> next slot
	     20194    move $3,$17          DELAY SLOT: the dedup key advances EITHER WAY
	     20198  addu  $19,$19,$2       off += ret
	   ⚠ THREE DETAILS A NATURAL PORT GETS WRONG, all re-derived from the binary:
	     · the separator is selected on the running OFFSET ($19), not on a "have emitted"
	       flag — identical in effect only because off stays 0 until something is written;
	     · the 0x30 test is a CONTINUE, not a break: `beqz $2,0x2019c' re-enters the loop,
	       so all six slots are always visited;
	     · `move $3,$17' is in the `blez' DELAY SLOT, so the dedup key is updated even when
	       snprintf returns <= 0.  A MIPS delay-slot move is not part of the branch.
	   ⚠ The dedup is ADJACENT-ONLY (compare against the last key, not a set), so A B A
	     prints three entries in stock.  Reproduced. */
	{
		unsigned int pe_idx;
		unsigned int off = 0;
		uint32_t prev = 0;

		/*@ #FAITHFUL-FIX(version fw clear) — DEVIATIONS §C (999zzzzzzzzz878, W572 0x2009c): stock never writes
		   fw_version when every PE word is 0 or a duplicate, and io_buf is not cleared per ioctl — its reply
		   then carries the previous ioctl's bytes as the "firmware version". Ours replies "". */
		param->fw_version[0] = '\0';

		for (pe_idx = 0; pe_idx < ONU_GPE_NUMBER_OF_PE_MAX; pe_idx++) {
			uint32_t word = ONU_FW_VERSION(ctrl, pe_idx);
			int written;

			if (word == 0)
				continue;
			if (word == prev)
				continue;
			if (off >= 0x30)
				continue;

			written = onu_snprintf(&param->fw_version[off],
					 sizeof(param->fw_version) - off,
					 "%s%u.%u.%u.%u",
					 off != 0 ? ", " : "",
					 ctrl->pe_fw[pe_idx].ver.major,
					 ctrl->pe_fw[pe_idx].ver.minor,
					 ctrl->pe_fw[pe_idx].ver.patch,
					 ctrl->pe_fw[pe_idx].ver.internal);
			prev = word;
			if (written <= 0)
				continue;
			off += (unsigned int) written;
		}
	}

	/* max. COP */
	for (cop_id = 0; cop_id < 6; cop_id++) {
		if (onu_cop_version_get(ctrl, cop_id, NULL,
					&cop_major, &cop_minor))
			return ONU_STATUS_ERR;

		if (cop_major > max_cop_major ||
		    (cop_major == max_cop_major &&
		     cop_minor > max_cop_minor)) {
			max_cop_major = cop_major;
			max_cop_minor = cop_minor;
		}
	}

	onu_snprintf(&param->cop_version[0],
		 sizeof(param->cop_version),
		 "%u.%u", max_cop_major, max_cop_minor);

	/*@ SCE interface
	   #FAITHFUL-PORT(#455) (W499; W235 decoded the constant): ORACLE onu_version_get copies the literal
	   $LC33 "9.90.6" (.rodata.str1.4+0xaf7c; HI16/LO16 @0x20234/0x2023c) byte by byte into out+0xf0 with
	   a 0x50 bound (loop @0x20244-0x2025c), then stores out[0x13f] = 0 (@0x20260) -- i.e. this strncpy
	   plus the terminator below. Ours passed GPON_SCE_INTERFACE_VERSION = "4.48.0", the 4.5.0 tables
	   header's value; that macro has no other user (nor do its _MAJOR/_MINOR/_STEP siblings), and
	   the header is left alone so this site carries the whole change. "9.90.6" is also
	   the PE firmware we ship (9.90.6.1, PE_FIRMWARE_INVENTORY.md). Visible through `onu vig`. */
	strncpy(&param->sce_interface_version[0],
		"9.90.6",
		sizeof(param->sce_interface_version));
	param->sce_interface_version[sizeof(param->sce_interface_version) - 1] =
		'\0';

	/* Chip id */
	status_chipid_get(&chipid, &config);
	if ((chipid & STATUS_CHIPID_CONST1) != STATUS_CHIPID_CONST1) {
		strcpy(param->chip_id, "n\\a");
	} else {
		chipid_partnr = (chipid & STATUS_CHIPID_PARTNR_MASK)
			>> STATUS_CHIPID_PARTNR_OFFSET;
		chipid_version = (chipid & STATUS_CHIPID_VERSION_MASK)
			>> STATUS_CHIPID_VERSION_OFFSET;
		config_subvers = (config & STATUS_CONFIG_SUBVERS_MASK)
			>> STATUS_CONFIG_SUBVERS_OFFSET;

		if (chipid_partnr != 0x01B8) {
			strcpy(param->chip_id, "n\\a");
		} else {
			onu_snprintf(&param->chip_id[0],
				 sizeof(param->chip_id),
				 "%c%d%d",
				 'A' + (config_subvers >> 2),
				 chipid_version, (config_subvers & 3) + 1);
		}
	}

	/*@ Device type string (7.5.1 ABI — D57) */
	strncpy(&param->device_type[0], onu_device_type_string_get(),
		sizeof(param->device_type));
	param->device_type[sizeof(param->device_type) - 1] = '\0';

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_device_open(struct onu_control *ctrl,
				   struct onu_device *p_dev)
{
	if (p_dev == NULL)
		return ONU_STATUS_ERR;

	memset(p_dev, 0x00, sizeof(struct onu_device));

	/*@ #FAITHFUL-PORT(473 per-fd fifo at enable) — 999zzzzzzzzz876, W572: the oracle's open (@0x20620) creates
	   NO per-FD FIFO; it exists only from the first non-zero onu_event_enable_set (@0x210c4 alloc, @0x21140
	   onu_fifo_init with the mask-derived size). Ours used to allocate a 4 KB buffer here and fail the open when
	   that failed. The memset above leaves the embedded FIFO exactly as onu_fifo_delete leaves it after an
	   enable_set(0): buf NULL, zeroed descriptor (getCount 0, peekElement NULL, writeElement refuses), mask 0
	   (every event consumer skips the FD), and a zeroed profiler lock (onu_spin_lock_init only names it). So
	   poll / FIO_ONU_EVENT_FIFO / close on a never-enabled FD read an empty FIFO, and onu_device_close's
	   onu_fifo_delete frees nothing. */

#ifndef ONU_LIBRARY
	IFXOS_DrvSelectQueueInit(&p_dev->select_queue);
#endif

	p_dev->ploam_ctx = &ctrl->ploam_ctx;
	p_dev->ctrl = ctrl;
	/*ctrl->cnt_cfg.disable_update = true;*/

#ifndef ONU_LIBRARY
	/*@ #FAITHFUL-999zzzzi6 ORACLE onu_device_open @0x20620: the ioctl semaphore is
	   created HERE, per open(), immediately after the ploam_ctx/ctrl stores and
	   BEFORE onu_device_list_add — that is the oracle's own order, and init ORDER
	   is FINISH_PLAN §0 row 6:
	     20660  sw    $2,0x2d84($16)     ploam_ctx
	     20664  sw    $17,0x2d94($16)    ctrl
	     20668  jal   IFXOS_MutexInit    a0 = p_dev+0x2970 (delay slot @0x2066c)
	     20670  beqz  $2,0x20690         ok -> onu_device_list_add
	     20680  jal   onu_debug_print    $LC48, level 2 (a0 = 2 @0x2067c)
	     2068c  addiu $2,$zero,-0x1      the failure return, in the j's delay slot
	   ⚠ `move $4,$17' @0x20674 is the beqz's DELAY SLOT and belongs to the TAKEN
	   arm (a0 = ctrl for onu_device_list_add); it is dead on the print arm, which
	   reloads a0 with the level. So the print takes NO vararg. */
	if (IFXOS_MutexInit(&p_dev->io_buf_lock) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("can't init io_buf_lock mutex");
		return ONU_STATUS_ERR;
	}

	if (onu_device_list_add(ctrl, p_dev) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
#endif

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_device_close(struct onu_device *p_dev)
{
	if (p_dev == NULL)
		return ONU_STATUS_ERR;

	onu_fifo_delete(&p_dev->nfc_fifo);
#ifndef ONU_LIBRARY
	/*@ #FAITHFUL-999zzzzi6 ORACLE onu_device_close @0x206bc: the last act before the
	   p_dev free is IFXOS_MutexDelete(p_dev+0x2970) —
	     20720  jal IFXOS_MutexDelete   a0 = p_dev+0x2970 (delay slot @0x20724)
	     20728  jal IFXOS_MemFree       a0 = p_dev        (delay slot @0x2072c)
	   and 0x20720 is the module's ONLY IFXOS_MutexDelete site.
	   IFXOS_MutexDelete only clears bValid, so a MutexGet arriving on a torn-down
	   p_dev returns IFX_ERROR instead of sleeping — which is what makes onu_ioctl's
	   -EIO arm reachable, and why this runs before the free rather than not at all.
	   #FAITHFUL-DEVIATION(device close list_lock) — DEVIATIONS §B (W749 F2, W754). The
	   oracle brackets its FIFO free with ctrl+0xE94C (our ctrl->list_lock, not this
	   object): IFXOS_MutexGet @0x206ec (a failure returns -1 and leaks p_dev),
	   onu_fifo_delete @0x20708 + IFXOS_MemFree @0x20710 of its heap FIFO,
	   IFXOS_MutexRelease @0x20718. Ours deletes the embedded FIFO with no lock, because
	   nothing else can reach it here: onu_mod_close unlinks p_dev under list_lock
	   (onu_device_list_delete) BEFORE calling us; the list walkers (event_clone,
	   event_trace_clone) hold list_lock and start from p_dev_head; every other user of
	   this FIFO is a system call on this FD, and ->release runs only after the last one;
	   onu_mod_open's failure arm closes a p_dev that was never listed. And onu_exit calls
	   us WITH list_lock held (7.5.1 .exit.text @0x1fc..0x228 the same), so the bracket
	   would self-deadlock there on IFXOS_MutexGet's down() if the list were not empty. */
	IFXOS_MutexDelete(&p_dev->io_buf_lock);
	IFXOS_MemFree(p_dev);
#endif
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_reset(struct onu_device *p_dev)
{
	(void)p_dev;

	ONU_DEBUG_MSG("Reset device");

	return ONU_STATUS_ERR;
}

enum onu_errorcode onu_register_set(struct onu_device *p_dev,
				    const struct onu_reg_addr_val *param)
{
	(void)p_dev;

	switch (param->form) {
	case 32:
		reg_w32(param->value,
			(unsigned long *)(KSEG1 | param->address));
		break;

	default:
		return ONU_STATUS_ERR;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_register_get(struct onu_device *p_dev,
				    const struct onu_reg_addr *param_in,
				    struct onu_reg_val *param_out)
{
	(void)p_dev;

	param_out->form = param_in->form;

	switch (param_in->form) {
	case 32:
		param_out->value =
			reg_r32((unsigned long *)(KSEG1 | param_in->address));
		/*@ #FAITHFUL-DEVIATION(gtc latch shadow) — DEVIATIONS §B, user D4: a raw read of a GTC
		   clear-on-read latch keeps its bits for /proc/driver/onu/gtc (drv_onu_ll_gtc.c). The
		   read itself and the reply are unchanged. */
		gtc_ll_latch_note(KSEG1 | param_in->address, param_out->value);
		break;

	default:
		return ONU_STATUS_ERR;
	}

	return ONU_STATUS_OK;
}

#ifndef ONU_LIBRARY
/* add test mode key here*/
/** Handles certain (temporarly) test modes */
/*@ 7.5.1 onu_test_mode_set keyword flags. In the oracle these live at divergent onu_control
 * offsets (ctrl+0x12edc / +0x12edd / +0x2565e, all >0x10000) -> file-static per project
 * convention. The setter below is byte-faithful to the oracle (@0x1ec24). All three flags
 * have their readers:
 *   - ignore_ploam_rx_loss_enable: gtc_ploam_rd()'s 4th argument in the DS-PLOAM drain loop
 *     above (#149); it decides whether a DS-PLOAM FIFO OVERFLOW (GTC_DSSTAT_1 RXOFL/bit2)
 *     discards the message (return -3) or reads it anyway.
 *   - omci_download_enable / omci_delay_tx_enable: read in drv_onu_gpe.c through
 *     onu_omci_download_enable_get() / onu_omci_delay_tx_enable_get() (999zzzzgg / 999zzzzgh,
 *     top of this file). */

enum onu_errorcode onu_test_mode_set(struct onu_device *p_dev,
				     const struct onu_test_mode *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	enum onu_errorcode ret = ONU_STATUS_ERR;

	/*@ 7.5.1 oracle @0x1ec24: five INDEPENDENT strstr keyword matches; each sets its target
	 * byte = (the char after "<key> " != '0'); returns OK if ANY key matched, else ERR
	 * (our 4.5.0 unconditionally returned OK and handled only the first two keys). */
	if (strstr(param->mode, ONU_TESTMODE_IOCTL_TRACE_KEY)) {
		ctrl->ioctl_trace =
			(param->mode[strlen(ONU_TESTMODE_IOCTL_TRACE_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_RAW_KEY)) {
		raw_mode = (param->mode[strlen(ONU_TESTMODE_RAW_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_OMCI_DOWNLOAD_KEY)) {
		tm_omci_download_enable =
			(param->mode[strlen(ONU_TESTMODE_OMCI_DOWNLOAD_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_OMCI_DELAY_TX_KEY)) {
		tm_omci_delay_tx_enable =
			(param->mode[strlen(ONU_TESTMODE_OMCI_DELAY_TX_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_IGNORE_PLOAM_RX_LOSS_KEY)) {
		tm_ignore_ploam_rx_loss_enable =
			(param->mode[strlen(ONU_TESTMODE_IGNORE_PLOAM_RX_LOSS_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	return ret;
}
#endif /* ONU_LIBRARY */

#ifdef INCLUDE_CLI_SUPPORT
enum onu_errorcode onu_cli(struct onu_device *p_dev, char *param)
{
	return onu_cli_command_execute(p_dev, param, ONU_IO_BUF_SIZE);
}
#endif

enum onu_errorcode ploam_ds_insert(struct onu_device *p_dev,
				   const struct ploam_message *msg)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	uint8_t ins_slot;
	unsigned long irqf;

	/*@ #FAITHFUL-PORT (#152, patch 991): inject into the RING.
	   Oracle @0x2198c-0x21a20. Slot (prod+1)&0x7f is filled with 12 bytes
	   (three swl/swr pairs @0x219ec-0x21a00, base ctx+0x38 then +2, i.e.
	   ctx+0x3A), then the producer index is stored.

	   ⚠⚠ TWO DELAY-SLOT SUBTLETIES, and they pull in OPPOSITE directions:
	   the producer store `sb $9,-0xfa6($8)` @0x21a10 is the delay slot of
	   `bne $3,$2` @0x21a0c, so THE INDEX ADVANCES UNCONDITIONALLY, while
	   the `ctx+0x10 |= 1` that follows @0x21a14-0x21a1c is genuinely
	   guarded by state == 1. Reading the pair as uniformly guarded loses
	   every injected message outside state O1; reading it as uniformly
	   unguarded corrupts the event word. Only the second is conditional.

	   ⭐ NOTE WHAT IS ABSENT: the oracle sets NO message-received event
	   bit. Presence is `prod != cons` and nothing else — so 4.5.0's
	   `event = PLOAM_MSG_RECEIVED` is deleted rather than translated.
	   The one bit it does OR is 0x1 == our PLOAM_GTC_FRAME_SYNC. */
	/*@ #FAITHFUL-PORT(473 D-3) — 999zzzzzzzzz3, W544 D-3: FILL THE SLOT, THEN PUBLISH IT. 7.5.1 writes
	   slot (prod+1)&0x7f with the swl/swr pairs @0x219ec-0x21a00 and only then stores the producer
	   index (`sb $9,-0xfa6($8)` @0x21a10). Ours advanced prod FIRST, so a hard-IRQ drain landing
	   between the two statements took an unwritten slot as the previous message and could mark a
	   fresh OLT message as a repeat. barrier() emits no instruction; it only stops GCC from sinking
	   the index store above the copy. */
	/*@ #FAITHFUL-FIX(ploam ds_insert producer exclusion) — #555(4)/W702 FIX-1. This ioctl (FIO_PLOAM
	   nr 0, LIVE in drv_onu_abi751_tables.c) is a SECOND ds_ring producer in PROCESS context and
	   races the gtc_ds HARD-IRQ drain producer onu_gtc_ds_ploam_handle. A hard IRQ between the prod
	   READ (ins_slot below) and the prod STORE drains OLT messages into P+1..P+n and advances prod to
	   P+n; this store then REWINDS prod to P+1, losing the drained OLT PLOAM messages P+2..P+n. 7.5.1
	   @0x2198c has the identical unguarded two-producer window (DEVIATIONS §C "ploam ds_insert producer
	   exclusion"), so this guard is a sanctioned deviation — same local_irq_save pattern and class as
	   the consumer/reset sibling "ploam ring reset exclusion" (999zzzzy5) and onu_timer_start. The
	   fill-then-publish ordering (473 D-3) is unchanged; only the IRQ bracket is added. */
	local_irq_save(irqf);
	ins_slot = (uint8_t)((ploam_ctx->ds_ring_prod + 1) & PLOAM_DS_RING_MASK);
	memcpy(&ploam_ctx->ds_ring[ins_slot], msg, 12);
	barrier();
	ploam_ctx->ds_ring_prod = ins_slot;
	local_irq_restore(irqf);

	if (ploam_ctx->curr_state == 1)
		ploam_ctx->event |= PLOAM_GTC_FRAME_SYNC;

	if ((ret = ploam_fsm(ploam_ctx)) < 0) {
		ret = ONU_STATUS_ERR;
	} else {
		if (ret & PLOAM_FSM_STATE_CHANGED) {
			onu_ploam_state_change(ctrl,
					  ploam_ctx->curr_state,
					  ploam_ctx->previous_state,
					  ploam_ctx->elapsed_msec);
		}
	}

	return ret;
}

STATIC bool line_off_set;	/* the switch: true = the line stays down; written on the island */
STATIC bool line_asked;		/* the last FIO_ONU_LINE_ENABLE_SET asked the line up (enable == 1) */

enum onu_errorcode onu_line_enable_set(struct onu_device *p_dev,
				       const struct onu_enable *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct ploam_state_data_set fsm;
	static bool once = false;
	uint32_t pe_run_mask[ONU_GPE_NUMBER_OF_PE_MAX] = {
		0x7, 0x77, 0x777, 0x7777, 0x77777, 0x777777
	};

	ctrl->ploam_fsm_enable = param->enable;
	line_asked = param->enable == true;

	if (param->enable == true) {
		if (once == false) {
			once = true;
			onu_timer_start(ONU_TIMER_LAN_PORT_POLL,
					ONU_TIMER_LAN_PORT_POLL_VALUE);
			onu_timer_start(ONU_TIMER_COUNTER,
					ONU_TIMER_COUNTER_VALUE);
			sce_fw_pe_run(pe_run_mask[ctrl->num_pe - 1]);
			if (gpe_sce_process_mode_set(ctrl, SCE_MODE_PACKET)) {
				ONU_DEBUG_ERR(	"FW run error in "
						"sce_process_mode_set!");
			}
			onu_timer_start(ONU_TIMER_STUCK_WD, 
				ONU_TIMER_STUCK_WD_VALUE);
		}
		if (!line_off_set) {
			fsm.state = PLOAM_STATE_O0;
			ploam_state_set(p_dev, &fsm);
			onu_timer_start(ONU_TIMER_TO0, 1);
			onu_irq_enable(ctrl, IRQ_TMU_FLAG |
				       IRQ_GTC_US_FlAG | IRQ_GTC_DS_FLAG | IRQ_LINK_FLAG |
				       IRQ_SCE_FLAG);
			return ONU_STATUS_OK;
		}
		ctrl->ploam_fsm_enable = false;
	}
	onu_irq_enable(ctrl, IRQ_TMU_FLAG | IRQ_LINK_FLAG);
	gtc_tx_control(false, 1);
	onu_timer_stop(ONU_TIMER_TO0);
	onu_timer_stop(ONU_TIMER_TO1);
	onu_timer_stop(ONU_TIMER_TO2);
	fsm.state = PLOAM_STATE_O0;
	ploam_state_set(p_dev, &fsm);
#ifdef ONU_LIBRARY
	/*gtc_downstream_imask_set(0);*/
#endif
	onu_hot_plug_state(0, 0);

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_line_enable_get(struct onu_device *p_dev,
				       struct onu_enable *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	param->enable = line_off_set ? line_asked : ctrl->ploam_fsm_enable;
	return ONU_STATUS_OK;
}

STATIC long line_off_apply(void *arg)
{
	struct onu_control *ctrl = &onu_control[0];
	const struct onu_enable up = { 1 };
	const bool off = *(const bool *)arg;

	if (off == line_off_set)
		return 0;
	line_off_set = off;
	if (!line_asked)
		return 0;
	if (ctrl->p_dev_head) {
		(void)onu_line_enable_set(ctrl->p_dev_head, &up);
	} else if (off) {
		ctrl->ploam_fsm_enable = false;
		onu_irq_enable(ctrl, IRQ_TMU_FLAG | IRQ_LINK_FLAG);
		gtc_tx_control(false, 1);
		onu_timer_stop(ONU_TIMER_TO0);
		onu_timer_stop(ONU_TIMER_TO1);
		onu_timer_stop(ONU_TIMER_TO2);
		ploam_fsm_state_set(&ctrl->ploam_ctx, PLOAM_STATE_O0);
		onu_hot_plug_state(0, 0);
	} else {
		ctrl->ploam_fsm_enable = true;
		ploam_fsm_state_set(&ctrl->ploam_ctx, PLOAM_STATE_O0);
		onu_timer_start(ONU_TIMER_TO0, 1);
		onu_irq_enable(ctrl, IRQ_TMU_FLAG | IRQ_GTC_US_FlAG | IRQ_GTC_DS_FLAG | IRQ_LINK_FLAG | IRQ_SCE_FLAG);
	}
	ONU_DEBUG_MSG("PON line %s (pon_line)", off ? "taken down" : "back on");
	return 0;
}

STATIC int pon_line_set(const char *val, const struct kernel_param *kp)
{
	bool off;

	(void)kp;
	if (sysfs_streq(val, "on"))
		off = false;
	else if (sysfs_streq(val, "off"))
		off = true;
	else
		return -EINVAL;
	return (int)gpon_island_call(line_off_apply, &off, "onu pon_line");
}

STATIC int pon_line_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", line_off_set ? "off" : "on");
}

static const struct kernel_param_ops pon_line_ops = {
	.set = pon_line_set,
	.get = pon_line_get,
};
module_param_cb(pon_line, &pon_line_ops, NULL, 0644);
MODULE_PARM_DESC(pon_line,
	"The PON line: on (default) or off (the module leaves the PON as if the fibre were unplugged: upstream off, PLOAM at O0)");

/*
 * The goodbye: before a restart the OLT is told that the ONU leaves (G.984.3's upstream message Dying_Gasp), and the line goes
 * off. It is the last thing before the reset: the kernel calls onu_goodbye_notify when every program has ended, so the line
 * carries traffic until then, whichever way the restart was asked for.
 *
 * The module parameter dying_gasp decides, and userland writes it: off (the default) restarts as 7.5.1 does, "on" says
 * goodbye at the restart, and "now" says it at once, for a restart that does not come by here (sysrq).
 *
 * The message goes out three times, as the driver sends its other important ones, each with the next upstream slot the OLT
 * gives. When the last has left the transmitter's buffer is known (gtc_ploam_left), so the wait is as long as that takes.
 */
#define ONU_GOODBYE_WAIT_MS	1000	/* and no longer than this */

STATIC bool goodbye_on;

/* 0: on its way; -ENOTCONN: not registered with an OLT, which would not hear it */
STATIC long goodbye_send(void *arg)
{
	struct ploam_context *ploam_ctx = &onu_control[0].ploam_ctx;
	union ploam_up_msg msg;
	int i;

	(void)arg;
	if (ploam_ctx->curr_state != PLOAM_STATE_O5 || ploam_ctx->onu_id > 253)
		return -ENOTCONN;

	memset(&msg, 0, sizeof(msg));
	msg.message.onu_id = ploam_ctx->onu_id;
	msg.message.msg_id = PLOAM_UP_DYING_GASP;
	for (i = 0; i < 3; i++)
		if (gtc_ploam_last_wr(&msg))
			return -EIO;

	return 0;
}

STATIC void onu_goodbye(void)
{
	const ktime_t start = ktime_get();
	bool off = true, left;
	long ret;

	ret = gpon_island_call(goodbye_send, NULL, "onu goodbye");
	if (ret == -ENOTCONN) {
		pr_notice("omci-ng: before the restart: no Dying_Gasp (the ONU was not registered with the OLT)\n");
		return;
	}
	while (!ret && !gtc_ploam_left() && ktime_ms_delta(ktime_get(), start) < ONU_GOODBYE_WAIT_MS)
		usleep_range(500, 1000);
	left = gtc_ploam_left();
	pr_notice("omci-ng: before the restart: Dying_Gasp %s (%lld ms), the PON line off\n",
		  ret ? "not sent, the transmitter's queue is full" : left ? "sent to the OLT" :
		  "given to the transmitter, but the OLT gave it no time to send", ktime_ms_delta(ktime_get(), start));
	gpon_island_call(line_off_apply, &off, "onu goodbye");
}

STATIC int onu_goodbye_notify(struct notifier_block *nb, unsigned long event, void *cmd)
{
	(void)nb;
	(void)event;
	(void)cmd;
	if (goodbye_on)
		onu_goodbye();

	return NOTIFY_DONE;
}

STATIC struct notifier_block onu_goodbye_notifier = {
	.notifier_call = onu_goodbye_notify,
	.priority = 10,		/* before mod_optic's, which gives the laser's supply back to the hardware */
};

void onu_goodbye_init(void)
{
	register_reboot_notifier(&onu_goodbye_notifier);
}

void onu_goodbye_exit(void)
{
	unregister_reboot_notifier(&onu_goodbye_notifier);
}

STATIC int dying_gasp_set(const char *val, const struct kernel_param *kp)
{
	(void)kp;
	if (sysfs_streq(val, "on"))
		goodbye_on = true;
	else if (sysfs_streq(val, "off"))
		goodbye_on = false;
	else if (!sysfs_streq(val, "now"))
		return -EINVAL;
	else if (goodbye_on)
		onu_goodbye();

	return 0;
}

STATIC int dying_gasp_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", goodbye_on ? "on" : "off");
}

static const struct kernel_param_ops dying_gasp_ops = {
	.set = dying_gasp_set,
	.get = dying_gasp_get,
};
module_param_cb(dying_gasp, &dying_gasp_ops, NULL, 0644);
MODULE_PARM_DESC(dying_gasp,
	"Tell the OLT before a restart: off (default) or on; now does it at once (with on: Dying_Gasp, then the line off)");

STATIC void onu_counter_reset(struct onu_control *ctrl)
{
	/*@ #124: coarse counter semaphore (oracle CNT_CTX+0xE800), was spin_lock_irqsave */
	_onu_lock_get(&ctrl->cnt_lock, "&ctrl->cnt_lock");
	/* switch intervals*/
	ctrl->current_counter = ctrl->current_counter ? 0 : 1;
	onu_lock_release(&ctrl->cnt_lock);

	/* reset all current interval GPE counters*/
	/*@ fec_tick 0: ORACLE `sw $zero,0x1c($sp)` @0x20A88 */
	onu_interval_counter_update(ctrl, 0xFFFF, 0, UINT64_MAX, true, false,
				    NULL);
}

enum onu_errorcode onu_counters_reset(struct onu_device *p_dev,
					   const struct onu_cnt_reset *param)
{
	/* reset all interval GPE counters*/
	/*@ fec_tick 0: ORACLE `sw $zero,0x1c($sp)` @0x20A04.
	   ⚠ param->curr now actually reaches the callees — see the 🔴 note in
	   onu_interval_counter_update. Before #151 the 0xFFFF arm overrode it. */
	onu_interval_counter_update(p_dev->ctrl,
				   0xFFFF, 0, UINT64_MAX, param->curr, false,
				   NULL);

	return ONU_STATUS_OK;
}

#define ONU_INTRVL_SUPERVISION_EXT_POLL_TIME	10

enum onu_errorcode onu_sync_time_set(struct onu_device *p_dev,
				     const struct onu_sync_time *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t to_cnt = 2 * ONU_TIMER_COUNTER_VALUE/
				ONU_INTRVL_SUPERVISION_EXT_POLL_TIME;

	ctrl->b15_min_supervision = param->interval_enable;
	ctrl->interval_supervision_ext = param->interval_supervision_ext;

	if (param->interval_supervision_ext) {
		ctrl->interval_trigger_ext = true;
		while (ctrl->interval_trigger_ext && --to_cnt)
			IFXOS_MSecSleep(ONU_INTRVL_SUPERVISION_EXT_POLL_TIME);

		if (to_cnt == 0) {
			ONU_DEBUG_ERR("External interval supervision"
				      " not handled!");
			return ONU_STATUS_ERR;
		}
	} else {
		if (ctrl->b15_min_supervision) {
			ctrl->b15_min_second = 0;
			onu_counter_reset(ctrl);
		}
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_counters_cfg_set(struct onu_device *p_dev,
					const struct onu_cnt_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(&ctrl->cnt_cfg, param, sizeof(struct onu_cnt_cfg));

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_counters_cfg_get(struct onu_device *p_dev,
					struct onu_cnt_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(param, &ctrl->cnt_cfg, sizeof(struct onu_cnt_cfg));

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_sync_time_get(struct onu_device *p_dev,
				     struct onu_sync_time *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	param->interval_enable = ctrl->b15_min_supervision;
	param->interval_supervision_ext = ctrl->interval_supervision_ext;

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_interval_counter_update(	struct onu_control *ctrl,
						const uint16_t index,
						const uint32_t sel,
						const uint64_t rst_mask,
						const bool curr,
						const bool fec_tick,
						void *data)
{
	uint32_t k;
	uint32_t bp_n;
	struct gpe_bridge_port_snapshot bp_snap;	/*@ #FAITHFUL-DEVIATION(counter sweep once per tick) #438: the sweep's one table read */

	/*@ #124 THE BUG THIS CLOSES: this region SLEEPS. Every one of the five *_cnt_update()
	   calls below reaches event_add -> IFXOS_MutexGet -> down (drv_ifxos.ko @0x19f4), and
	   they are unconditional, not a branch artefact. We held a spin_lock_irqsave across it.
	   The ORACLE brackets the SAME region with its SLEEPING lock — callee sequence at
	   0x20750 is _onu_lock_get, the five updates + psm_counter_update, onu_lock_release —
	   which is legal precisely because stock runs this in process context (its timer
	   callback only complete()s; see drv_onu_linux.c #124). Now so do we. */
	_onu_lock_get(&ctrl->cnt_lock, "&ctrl->cnt_lock");

	/*@ 🔴 #151 SECOND DEFECT, FOUND WHILE PORTING THE FIRST: this branch used
	   to hardcode `true` for `curr` at all five callees. The ORACLE forwards
	   the caller's curr — it is $21, loaded once from sp+0x63 @0x207A8 and
	   stored to each callee's sp+0x10 at 0x207CC / 0x207FC / 0x2082C /
	   0x20860 / 0x20898, with NO separate constant anywhere in the 0xFFFF
	   arm. Consequence of the old code: FIO_ONU_COUNTERS_RESET
	   (onu_counters_reset -> index 0xFFFF, curr = param->curr) always cleared
	   the CURRENT interval, so a caller asking to clear the PREVIOUS one
	   silently destroyed the live counters instead. Same "reset hits the
	   wrong buffer" family as #155, which is why it is fixed here.
	   ✅ FIXED 2026-09-02 (999zzzzc2). W172 GAP 5: THE PERIODIC PSM ACCUMULATION
	   IS NOW WIRED. This block used to end "NOT FIXED HERE (out of scope,
	   belongs to #122) … wiring it here is PSM-subsystem work, not a one-liner",
	   and the deferral was reasonable when the PSM FSM did not run. r319 landed
	   the FSM, so the dwell array is now live and the accumulation is load-bearing.
	   ⭐ W172 §2.3 SETTLED THE STRUCTURE, AND IT REFUTES THE "switch has a PSM
	     case too" reading above: the oracle reaches psm_counter_update through TWO
	     entry points into ONE `jal` — jump-table arm [32], which serves ONLY the
	     two ioctls, and an UNCONDITIONAL `j 0x20988` @0x208a8 taken when
	     `idx == 0xFFFF`, which is the periodic path. **Nothing in the oracle ever
	     passes type == 32**: all four non-ioctl callers pass `type = 0,
	     idx = 0xFFFF`. So the switch arm is unreachable by construction in our
	     tree and the fall-through is the whole of the work — restoring the switch
	     case instead would have restored nothing.
	   ⭐ The signature maps term for term, which is why this is one line after all:
	     `rst_mask` -> `word0` (its low 3 bits clear the accumulators, so mask 0 on
	     the 1 Hz tick is a pure accumulate and UINT64_MAX on the 900 s bank flip
	     accumulates then clears), `curr` -> `fresh`, `data` -> `outptr` (NULL on
	     every periodic path).
	   ⚠ WHAT THIS FIXES IS INTERVAL SEMANTICS, NOT LOST COUNTS, and saying so
	     keeps the claim honest: W172 fact 42 shows the source `psm_fsm_time[]` is
	     monotonic and never cleared by this chain, and the accumulator is
	     `acc += new - last`, so a missed update was recovered in full by the next
	     one. What was NOT recovered is the LATCH-AND-ZERO at the bank flip — the
	     PSM bank was never cleared, so a delta spanned everything since the last
	     ioctl rather than since the interval start, and FIO_ONU_COUNTERS_RESET
	     could not clear the PSM counters at all. */
	if (index == 0xFFFF) {
		for (k = 0; k < ONU_GPE_MAX_GPIX; k++)
			gpe_gem_cnt_update(ctrl, k, rst_mask, curr, data);

		for (k = 0; k < ONU_GPE_MAX_ETH_UNI; k++)
			lan_cnt_update(ctrl, (uint8_t)k, rst_mask, curr, data);

		/*@ #FAITHFUL-DEVIATION(counter sweep once per tick): the oracle loops
		   gpe_bridge_cnt_update k = 0..7 here (@0x20820-0x2084c), and each call re-reads the
		   whole 88-entry bridge-port table (704 PE + 704 COP reads per tick, 704 of them
		   unused). This reads it once. Same eight updates, same order; see
		   gpe_bridge_cnt_update_all (drv_onu_gpe.c) and DEVIATIONS §B. The single-bridge
		   arm below (ioctl path) still calls the oracle's gpe_bridge_cnt_update. */
		gpe_bridge_cnt_update_all(ctrl, rst_mask, curr, data, &bp_snap);

		/*@ #FAITHFUL-PORT(438): ORACLE @0x20850-0x20888 bounds this loop by the RUNTIME capability
		   word ctrl+0xF144 (`lw $2,-0xebc($22)` @0x2087c, $22 = ctrl+0x10000; top-tested, reloaded
		   per trip; only onu_device_init writes it) = max_bridge_port, 88 on this SoC. Ours ran
		   k < ONU_GPE_MAX_BRIDGE_PORT (126): 38 extra calls per tick, each rejected with -5 by the
		   index < 88 check (@0x29dd4). Read once: the cache has one writer, at module init.
		   #FAITHFUL-DEVIATION(counter sweep once per tick) (#438): each port's validity comes from
		   the table read gpe_bridge_cnt_update_all just made (bp_snap), not a second read of the
		   same entry; see gpe_bridge_port_cnt_update_snap and DEVIATIONS B29. */
		bp_n = gpe_capability_max_bridge_port_get();
		for (k = 0; k < bp_n; k++)
			gpe_bridge_port_cnt_update_snap(ctrl, k, rst_mask, curr, data,
							&bp_snap);

		/*@ ORACLE @0x208A0: sp+0x10 = $21 curr, sp+0x14 = $fp fec_tick,
		   sp+0x18 = $20 data. */
		gtc_counter_update(ctrl, rst_mask, curr, fec_tick, data);

		/*@ ORACLE: the unconditional `j 0x20988` @0x208a8 fall-through — see the
		   block above. Last in the arm, as in the oracle. */
		psm_counter_update(ctrl, (uint32_t)rst_mask, curr, data);
	} else {
		switch (sel) {
		case GEM_COUNTER:
			gpe_gem_cnt_update(ctrl, index, rst_mask, curr, data);
			break;
		case LAN_COUNTER:
			lan_cnt_update(ctrl, (uint8_t)index, rst_mask, curr, data);
			break;
		case BRIDGE_COUNTER:
			gpe_bridge_cnt_update(ctrl, index, rst_mask, curr, data);
			break;
		case GTC_COUNTER:
			/*@ ORACLE @0x20950: same 3 stack words as the 0xFFFF arm. */
			gtc_counter_update(ctrl, rst_mask, curr, fec_tick, data);
			break;
		case BRIDGE_PORT_COUNTER:
			gpe_bridge_port_cnt_update(ctrl, index, rst_mask, curr, data);
			break;
		/*@ #FAITHFUL-999zzzzm2: ORACLE jump-table arm [32] @0x20984 -> the shared
		   `jal psm_counter_update` @0x20994.  The arm's own two instructions are
		   `sw $21,0x10($sp)` (arg7 curr -> psm arg5) and nothing else; the argument
		   set is IDENTICAL to the 0xFFFF fall-through's, which is why the oracle
		   shares one `jal` between them.  `a1` is not set in this arm and
		   `psm_counter_update` never reads it, so `index` is genuinely unused here.
		   ⚠ This is the arm the two PSM ioctls take (a2 = 32); the PERIODIC path does
		   NOT come through here — it is the unconditional fall-through in the 0xFFFF
		   branch above.  Two producers, one callee: do not merge them. */
		case PSM_COUNTER:
			psm_counter_update(ctrl, (uint32_t)rst_mask, curr, data);
			break;
		default:
			break;
		}
	}

	onu_lock_release(&ctrl->cnt_lock);

	return ONU_STATUS_OK;
}

/*@ #B9-STATIC(999zzzzf1): the functions marked `static` in this file were GLOBAL and
   had no prototype anywhere (GCC 15 -Wmissing-prototypes). The ORACLE binds them
   LOCAL (or has no symbol at all), so `static` moves our symbol table TOWARD 7.5.1,
   it does not diverge from it. Each was measured to be referenced from exactly ONE
   translation unit before conversion. */
static enum onu_errorcode onu_counter_update(struct onu_control *ctrl)
{
	/* GPE counters update*/
	/*@ #151 ⭐ THE ONE CALL SITE THAT PASSES fec_tick = 1. ORACLE @0x21A78:
	   `addiu $2,$zero,0x1` @0x21A7C is stored to BOTH sp+0x18 (curr) and
	   sp+0x1c (fec_tick) @0x21A94/0x21A98. All FIFTEEN oracle call sites of
	   onu_interval_counter_update were checked and the other fourteen store
	   $zero at sp+0x1c — including lan_counter_get @0x482F4, where the store
	   is in the jal DELAY SLOT and so sits AFTER the call in address order.
	   That is what makes "seconds with FEC errors" count seconds: only the
	   1 Hz poll may advance it. */
	onu_interval_counter_update(ctrl, 0xFFFF, 0, 0, true, true, NULL);

	if (!ctrl->interval_supervision_ext)
		ctrl->b15_min_second++;

	if (ctrl->b15_min_second == 900 || ctrl->interval_trigger_ext) {
		ONU_DEBUG_MSG("counter interval expired");

		ctrl->b15_min_second = 0;
		if (ctrl->b15_min_supervision) {
			onu_counter_reset(ctrl);
		}
		ctrl->interval_trigger_ext = false;

		event_add(ctrl, ONU_EVENT_15MIN_INTERVAL_END, NULL, 0);
	}

	/**
	\todo make counters poll time adjustments if required*/
	return ONU_STATUS_OK;
}

/*
    General counter handling:
    All hardware counters roll over if they reach the maximum count value. When
    reading the counter registers, the current value is checked with the most
    recent value and the difference is added to the logical counter.

    If the difference is positive, the increment is
    nIncrement = nHW_Counter - nHW_CounterKeep.

    If the difference is negative, the counter has wrapped around and the
    increment is nIncrement = nCounterSize - nHW_CounterKeep + nHW_Counter.
*/

int onu_counter_value_update(uint64_t *const dest, const uint64_t threshold,
			     uint64_t *const tca, uint64_t *const shadow,
			     const uint64_t cnt)
{
	int ret = 0;
	uint64_t max_val;

	if (cnt == *shadow)
		return ret;

	if (cnt > *shadow) {
		*dest += (cnt - *shadow);
	} else {
		if (*shadow <= (uint64_t)UINT16_MAX)
			max_val = (uint64_t)UINT16_MAX;
		else if (*shadow <= (uint64_t)0xFFFFFFUL)	/*@ 24-bit: oracle @0x20c00 (missing in 4.5.0) */
			max_val = (uint64_t)0xFFFFFFUL;
		else if (*shadow <= (uint64_t)UINT32_MAX)
			max_val = (uint64_t)UINT32_MAX;
		else
			max_val = (uint64_t)UINT64_MAX;

		*dest += (max_val - *shadow + cnt);
	}

	*shadow = cnt;

	/*@ #FAITHFUL-999zzzzzzzzz1 (#458, W505 §2.2 step 5, W513 §1.4): ORACLE @0x20c68 `beqz $9,0x20b90`
	   ($9 = the tca argument, sp+0x10) returns 0 when tca is NULL, BEFORE any threshold compare or
	   latch read; the second shadow store @0x20c6c is that branch's delay slot, so the shadow is
	   refreshed on both paths (as above). Ours had no such test and read *tca unconditionally: the
	   three psm_counter_update calls pass tca = NULL with threshold 0, so the first 1 Hz tick after
	   the PSM FSM accrues dwell time in state 4, 5 or 6 (pick[4..6] change -> *dest >= 0) would
	   dereference NULL in the counter thread. Every other caller passes a real latch. */
	if (tca == NULL)
		return ret;

	if ((*dest >= threshold) && (*tca == 0)) {
		*tca = *dest;
		ret = 1;
	}

	return ret;
}

_Static_assert(sizeof(struct lan_link_status) == 12,
	       "onu_lan_status_update compares the oracle's 12-byte status block");

/*@ #FAITHFUL-999zzzzv8 (W379 item 2): ONE PORT PER CALL, AS 7.5.1's onu_lan_status_update(ctrl, port) @0x485f4 (300 B).
   Its two callers are the LAN_PORT_POLL timer (a 4-port loop, @0x20fb8) and the port enable/disable worker
   (@0x48bb4, see RESIDUAL 2). Decoded, in order:
     port >= 4 -> -5 (`sltiu $2,$17,0x4' @0x48600, `addiu $2,$zero,-0x5' @0x486fc)
     no status callback -> 0 (@0x48640)
     snapshot the 12-byte status (@0x4864c-0x48674)
     port disabled: zero the LINK WORD ONLY (`sw $zero,0x78($18)' @0x48678) -- speed and duplex are kept, so the
       up->0 event carries the old speed/duplex. Ours used to memset all 12 bytes.
     port enabled: run the callback; a NON-ZERO rc RETURNS 0 at once (`bnez $2' @0x4868c with `move $2,$zero' in
       its delay slot) -- no print, no uni call, no event. Ours used to print and return -5, which ALSO stopped
       the poll of every later port for that tick.
     link word changed -> onu_net_status_uni(port, new != 0) (@0x486a4, `sltu $5,$zero,$5' in the delay slot)
     12 bytes unchanged -> 0 (`memcmp(.., .., 0xc)' @0x486b4, `beqz' @0x486bc). Ours gated on `.up' alone.
     event_add(ctrl, 13, {port, old up, new up, speed, duplex}, 20) (@0x486ec), rc discarded, return 0.
   ⚠ RESIDUAL 1 (W379 R2.1): the oracle's timer holds lan_port[i].lock across each whole call (@0x20fac..0x20fdc);
     our gphy/rxmii callbacks take lan_lock[] INSIDE themselves and the SGMII one takes none, so the lock is not
     moved here -- a timer-side acquire would self-deadlock those callbacks.
   ⚠ RESIDUAL 2 (W379 R2.2): the worker's tail call (@0x48bb4, `if (line enabled)' on ctrl+0xfd79 = our
     ploam_fsm_enable) is not ported: it needs the enable flag written inside the five *_port_enable workers
     first (the oracle stores it @0x48b80 before the call), which also changes lan_port_cfg_set's path. */
enum onu_errorcode onu_lan_status_update(struct onu_control *ctrl, const uint8_t port)
{
	struct lan_link_status prev;
	struct onu_link_state link_state;
	uint32_t up;

	if (port >= ONU_GPE_MAX_ETH_UNI)
		return ONU751_VALUE_RANGE_ERR;		/*@ @0x48600 / @0x486fc */

	if (!ctrl->lan_port_sts_fct[port])
		return ONU_STATUS_OK;			/*@ @0x48640 -> @0x486f8 */

	prev = ctrl->lan_link_status[port];		/*@ @0x4864c-0x48674 */

	/*@ #FAITHFUL-530 (task #91): a DISABLED port is not polled and reads link-down -- the oracle's per-port
	   active flag (`lbu $7,0x0($18)' @0x48664). That is still what re-arms the 0->1 edge on the next enable. */
	/*@ #FAITHFUL-999zzzzzzzzz7: the gate is the worker-written ENABLED BYTE (P+0, lan_port_en_status[]), not the cfg
	   enable word (P+0x28, uni_port_en), which lan_port_cfg_set's bulk copy also writes before the worker runs. */
	if (!ctrl->lan_port_en_status[port]) {
		ctrl->lan_link_status[port].up = 0;	/*@ @0x48678: the link word only */
		up = 0;
	} else {
		if (ctrl->lan_port_sts_fct[port](ctrl, port) != ONU_STATUS_OK)
			return ONU_STATUS_OK;		/*@ @0x4868c, delay slot `move $2,$zero' */
		up = ctrl->lan_link_status[port].up;	/*@ @0x48694 */
	}

	if (prev.up != up)
		(void)onu_net_status_uni(port, up != 0);	/*@ @0x486a4 */

	if (memcmp(&prev, &ctrl->lan_link_status[port], sizeof(prev)) == 0)
		return ONU_STATUS_OK;			/*@ @0x486b4 / @0x486bc */

	link_state.port = port;
	link_state.old = prev.up;
	link_state.new = ctrl->lan_link_status[port].up;
	/*@ #FAITHFUL-FIX(link state payload 20B): words 3 and 4 are speed THEN duplex (+0x80 then +0x7c,
	   @0x486c8/0x486cc) -- assigned individually because our struct stores {up, duplex, speed}. */
	link_state.speed  = (uint32_t)ctrl->lan_link_status[port].speed;
	link_state.duplex = (uint32_t)ctrl->lan_link_status[port].duplex;
	event_add(ctrl, ONU_EVENT_LINK_STATE_CHANGE, &link_state, sizeof(link_state));

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_timer_exec(struct onu_control *ctrl, ulong_t timer_no)
{
	if (timer_no <= ONU_TIMER_TO2) {
		struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
		/*@ #FAITHFUL-PORT (patch 999g): QUIESCE TO RXDAT ONLY, NOT TO ZERO.
		   ORACLE onu_timer_exec @0x21944 `jal gtc_downstream_imask_set` with @0x21948
		   `andi $4, $4, 0x1` in the DELAY SLOT, the argument being ctx+0x6d4 loaded
		   @0x2193c. Bit 0 of DSIMASK_1 is GTC_DSIMASK_1_RXDAT — 'downstream PLOAM data
		   received'. So stock keeps PLOAM reception armed across the timer-driven FSM run
		   and masks only the alarm/status sources; we masked EVERYTHING, RXDAT included.
		   The same `& 1` idiom appears in the oracle's primary DS ISR @0x4abdc, which is
		   the corroboration that it is a deliberate quiesce mask and not a stray andi. */
		gtc_downstream_imask_set(ploam_ctx->dsimask & GTC_DSIMASK_1_RXDAT);
		onu_gtc_ds_handle(ctrl, timer_no);
		gtc_downstream_imask_set(ploam_ctx->dsimask);
	} else if (timer_no == ONU_TIMER_COUNTER) {
		struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
		/*@ #FAITHFUL-DEVIATION(start offset in O5) — DEVIATIONS §B B64: the start-offset rule reads the four BWMAP counters
		   BEFORE the rotate below (the two sums the O5 Deactivate handler would take now); ours only */
		ploam_start_offset_tick(ctrl);
		/*@ #FAITHFUL-PORT(999zzzzy0), W415 F2: the oracle's order — rotate (0x21b74), SyncE (0x21b8c-
		   0x21d98), PEE (0x21dcc/0x21df0), onu_counter_update (0x21e0c), O1 watchdog (0x21e38). Until
		   r551 ours ran PEE and the counter sweep first. */
		/*@ ORACLE onu_timer_exec_COUNTER @0x21B74-0x21B88: a DOUBLE-BUFFER ROTATE of the
		   two BWMAP burst-timing event counters — read both current counters, zero them,
		   and copy them into the _prev slots. That is what makes the O5
		   Deactivate_ONU-ID handler's test a TWO-INTERVAL SLIDING SUM rather than a
		   lifetime total, so a single bad interval cannot flip the start-offset policy.
		   The oracle emits this as negative displacements off a ctrl+0x10000 base
		   (-0xf70/-0xf74/-0xf6c/-0xf68), which is why an earlier census of these fields
		   missed it entirely — see ./ctx_access.py and
		   port_scoping/PLOAM_RANGING_ORACLE_SPEC.md (task #117). */
		ploam_ctx->bwm_early_prev = ploam_ctx->bwm_early_cur;
		ploam_ctx->bwm_late_prev = ploam_ctx->bwm_late_cur;
		ploam_ctx->bwm_early_cur = 0;
		ploam_ctx->bwm_late_cur = 0;

		/*@ #FAITHFUL-PORT: the oracle's onu_timer_exec_COUNTER runs its SyncE slice
		   (0x21b8c..0x21d98) right after the BWMAP rotate above. Ours lives in
		   drv_onu_gpe.c because every field it touches is a file-static there; see
		   W114_SYNCE_COUNTER_BLOCK.md and the block comment at its definition. */
		lan_synce_timer_tick(ctrl);

		if (ploam_ctx->ds_pee) {
			bool status_change = false;

			if (ploam_ctx->ds_count_pee == 0)
				status_change = true;

			ploam_ctx->ds_count_pee++;
			if (ploam_ctx->ds_count_pee > 3) {
				ploam_ctx->ds_pee = false;
				status_change = true;
			}
			if (status_change) {
				struct gtc_status param;
				gtc_ll_status_get(&param);
				/* Physical Equipment Error (PEE) received from
				   OLT through PLOAMd */
				param.ds_physical_equipment_error =
				    ploam_ctx->ds_pee;
				event_add(ctrl, ONU_EVENT_GTC_STATUS_CHANGE,
					  &param, sizeof(param));
			}
		}

		if (!ctrl->cnt_cfg.disable_update)
			onu_counter_update(ctrl);

		/*@ #FAITHFUL-999zzzzv6: the oracle's COUNTER ends with the "GTC stuck in O1" watchdog (0x21e18..0x21ee0),
		   immediately before the re-arm at 0x21ee4. Every one of its exits except the oracle's terminal spin
		   falls through to the re-arm, as here -- and ours has no spin: #FAITHFUL-DEVIATION(o1 watchdog orderly
		   reboot) replaces it with a one-shot orderly_reboot() that also returns here. See gtc_o1_watchdog_tick
		   in drv_onu_gpe.c. */
		gtc_o1_watchdog_tick(ctrl);

		onu_timer_start(ONU_TIMER_COUNTER, ONU_TIMER_COUNTER_VALUE);
	} else if (timer_no == ONU_TIMER_LAN_PORT_POLL) {
		/*@ #FAITHFUL-999zzzzv8 (W379 item 2): the oracle's onu_timer_exec_LAN_PORT_POLL @0x20f64 -- the four ports
		   (`addiu $19,$zero,0x4' @0x20fa4), each updated and, on a NEGATIVE rc only (`bgez $2' @0x20fc0),
		   announced at level 1 with its index ($LC55 'LAN[%u] status update failed!', 999zzzzhd). The only
		   negative rc is the port >= 4 bound, so in practice nothing prints -- as in stock. */
		/*@ #FAITHFUL-DEVIATION(host lane sync confirm) — DEVIATIONS §B B62 (drv_onu_lan.c): between two regular polls this
		   timer may fire for a LOOK at the host lane alone (a loss of receive sync being confirmed before the link is
		   taken down, or a lane taken down watched for its sync); lan_poll_look_port says which this firing is,
		   lan_poll_next_ms when to fire next. With no look pending every firing is the regular poll below and the
		   re-arm 500 ms, as 7.5.1. A look runs under the port's lock like the poll, marked while the lock is held. */
		const int look = lan_poll_look_port(ctrl);
		uint8_t port;

		if (look >= 0) {
			_onu_lock_get(&ctrl->lan_lock[look], "&ctrl->lan_port[i].lock");
			lan_poll_look_mark(true);
			(void)onu_lan_status_update(ctrl, (uint8_t)look);
			lan_poll_look_mark(false);
			onu_lock_release(&ctrl->lan_lock[look]);
		} else if (look == LAN_POLL_REGULAR) {
			/*@ #FAITHFUL-999zzzzzzzzz7 (W379 R2.1, W558 §14): each port's update runs under lan_port[i].lock
			   (`_onu_lock_get' @0x20fac .. `onu_lock_release' @0x20fdc), the print inside it. */
			for (port = 0; port < ONU_GPE_MAX_ETH_UNI; port++) {
				_onu_lock_get(&ctrl->lan_lock[port], "&ctrl->lan_port[i].lock");
				if (onu_lan_status_update(ctrl, port) < ONU_STATUS_OK)
					ONU_DEBUG_WRN("LAN[%u] status update failed!", port);
				onu_lock_release(&ctrl->lan_lock[port]);
			}
		}

		onu_timer_start(ONU_TIMER_LAN_PORT_POLL, lan_poll_next_ms());	/* 7.5.1: ONU_TIMER_LAN_PORT_POLL_VALUE */
	} else if (timer_no == ONU_TIMER_AGING_TRIG) {
		if (gpe_aging_trigger_set(ctrl) != ONU_STATUS_OK)
			ONU_DEBUG_WRN("GPE Aging Trigger failed!");

		if (ctrl->gpe_aging_trigger.ttrig)
			onu_timer_start(ONU_TIMER_AGING_TRIG,
					ctrl->gpe_aging_trigger.ttrig);
	} else if (timer_no == ONU_TIMER_STUCK_WD) {
		/*@ oracle onu_timer_exec_STUCK_WD @0x20f40: lan_traffic_watchdog, then re-arm timer 5 at 1000 ms. The oracle
		   never reaches its re-arm once the watchdog's stuck arm spins (@0x4a170); ours has no spin --
		   #FAITHFUL-DEVIATION(lan watchdog orderly reboot) (drv_onu_lan.c) -- so every tick re-arms. */
		if (lan_traffic_watchdog (ctrl) != ONU_STATUS_OK) {
			/* event_add(ctrl, ONU_EVENT_GTC_STATUS_CHANGE,
					  &param, sizeof(param));*/
		}
		onu_timer_start(ONU_TIMER_STUCK_WD, ONU_TIMER_STUCK_WD_VALUE);
	} else if (timer_no == ONU_TIMER_PSM) {
		/*@ #FAITHFUL-PORT(999zzzzb3): oracle `onu_timer_exec_PSM` @0x21018, 60 B — a stub
		   whose whole body is `psm_on_timer(ctrl + 0x13534)` (`lui $2,0x1` @0x21018 /
		   `addiu $2,$2,0x3534` @0x2101c / `addu $4,$4,$2` @0x2102c in the jal's delay
		   slot). Our PSM block is file-static (PROCESS 17 — it lives above the 0x10000
		   line where our onu_control layout diverges), so the argument is `ctrl`.
		   ⛔ This arm runs in SOFTIRQ, not on a kthread: `onu_timer_deferred[ONU_TIMER_PSM]`
		   is 0, which is the oracle's own dispatch mode for entry 7.
		   ⚠ It does NOT re-arm itself. The oracle's periodic PSM timing is driven by the
		   FSM handlers calling psm_timer_arm() with a state-specific reason code; a
		   self-rearm here would post a spurious event on every tick. */
		(void)psm_on_timer(ctrl);
	}

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999r (#157): ORACLE onu_event_enable_set @0x21054, ~300 B, transcribed.
   Ours was three lines: store the mask and return OK. The oracle TEARS DOWN AND RE-CREATES the
   per-FD FIFO on every enable, at a size derived from the requested mask, under the device mutex.

   ⭐ ctrl+0xE94C IS ctrl->list_lock. `ctx_access.py --ctrl 0xe94c` reports ZERO direct accesses
   and correctly warns that is not "unused" — the oracle forms the address in a REGISTER
   (`ori $18,$zero,0xe94c` @0x21074 + `addu`), which is that tool's documented blind spot (d).
   Searching for the ori finds EIGHT sites: onu_worker_thread, onu_device_list_add/_delete,
   onu_device_init, onu_device_close, event_add, gpe_omci_mt_enable_set and this function. It is
   the device-list/event mutex, and ctrl->list_lock is the field we already model it with.

   ⭐ WHY THE TEARDOWN IS SAFE WITH OUR *EMBEDDED* FIFO (the oracle's is a heap pointer it NULLs).
   Every per-FD FIFO access is already serialised by this same lock: event_clone() (drv_onu_common.c
   :325-348) takes ctrl->list_lock around the whole device walk before touching
   p_dev->nfc_fifo.mask / onu_fifo_clone_entry(). The oracle reaches that walk differently — its
   event_add @0x21240 does the walk ITSELF under the mutex (callee set: IFXOS_MutexGet/Release,
   onu_fifo_write x2, IFXOS_DrvSelectQueueWakeUp, event_queue_wakeup) — so this is a DECOMPOSITION
   difference with equivalent protection, not a gap. With the lock held here, no reader can observe
   the torn-down FIFO, which is exactly what the oracle's NULL pointer buys it. The
   embedded->pointer conversion (~15 call sites) is therefore NOT a prerequisite and is deferred.

   ⚠ onu_fifo_init() sets fifo->mask = 0, so the mask store MUST come after it — which is also the
   order the oracle uses (init @0x21134, then `sw $2,0x18($20)` @0x21168).
   ⚠ RETURN CODES are the oracle's literal values and our enum already matches them exactly:
   ONU_STATUS_ERR = -1, ONU_STATUS_ALLOC_ERR = -2. The oracle returns -1 on mutex-get failure
   (@0x2108c -> 0x2117c, and note it does NOT release), -2 when IFXOS_MemAlloc(0x4c) for the FIFO
   STRUCT fails (@0x2116c), and -1 when onu_fifo_init fails (`addiu $19,$zero,-0x1` @0x21150, the
   DELAY SLOT of `j 0x21170`, so unconditional). We have no struct alloc — ours is embedded — so
   both oracle failure codes are produced by the one allocation we do have, inside onu_fifo_init,
   which already returns ALLOC_ERR for the buffer and ERR for the rest. Same value set, one source.
   ⚠ We KEEP the open-time onu_fifo_init in onu_device_open. The oracle has no FIFO until the first
   enable, but ours is harmless: onu_fifo_init leaves mask = 0 and event_clone gates every clone on
   `mask & (1 << id)`, so a fresh FD delivers nothing either way. Removing it would make
   onu_device_close's onu_fifo_delete run against a never-initialised spinlock. */
enum onu_errorcode onu_event_enable_set(struct onu_device *p_dev,
					const struct onu_event_mask *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t mask, size;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;		/*@ oracle @0x2108c: -1, and NO release */

	/*@ oracle @0x21094-0x210B0: delete + free + NULL the previous FIFO, unconditionally on
	   every enable. Ours is embedded, so onu_fifo_delete() frees the buffer, NULLs it,
	   memsets the IFX_VFIFO descriptor (patch 999d) and, since 999zzzzt6, clears
	   mask/lost/overflow -- so the `mask == 0` teardown below leaves the state stock's freed
	   struct leaves: enable_get reads 0 and event_clone skips this FD (W325 W4-§10). */
	if (p_dev->nfc_fifo.buf != NULL)
		onu_fifo_delete(&p_dev->nfc_fifo);

	mask = param->val;
	if (mask == 0)				/*@ oracle @0x210bc: teardown only, ret = 0 */
		goto out;

	/*@ oracle @0x210E4-0x21114. 🔴 THE LAST ARM IS A movz AND movz MOVES WHEN THE TEST
	   REGISTER IS ZERO: `ext $2,$2,0x13,0x1` isolates bit 19, `addiu $19,$zero,0x80`,
	   `addiu $3,$zero,0x200`, `movz $19,$3,$2`. So bit19 SET -> 0x80 and bit19 CLEAR ->
	   0x200 — the same inversion trap as patch 992's Sleep_Allow. Written as a plain
	   conditional here so the sense cannot be misread again. */
	size = (mask & 0x1000)     ? 0x4000 :
	       (mask & 0x0010)     ? 0x2000 :
	       (mask & 0x8000)     ? 0x1000 :
	       (mask & (1u << 19)) ? 0x80   : 0x200;

	p_dev->omci_mt_enable = -1;		/*@ oracle @0x210d4/@0x210d8: p_dev+0x2d88 = -1 */

	ret = onu_fifo_init(&p_dev->nfc_fifo, "device", size);
	if (ret != ONU_STATUS_OK) {
		/*@ 999zzzzzzzzz876, W572: ANY onu_fifo_init failure answers -1 — `addiu $19,$zero,-1' in the
		   delay slot of `j 0x21170' @0x21150. The oracle's -2 is its 0x4c struct allocation, which our
		   embedded FIFO does not have. */
		ret = ONU_STATUS_ERR;
		goto out;
	}

	p_dev->nfc_fifo.mask = mask;		/*@ oracle @0x21168, AFTER init zeroed it */
out:
	IFXOS_MutexRelease(&ctrl->list_lock);
	return ret;
}

enum onu_errorcode onu_event_enable_get(struct onu_device *p_dev,
					struct onu_event_mask *param)
{
	param->val = p_dev->nfc_fifo.mask;
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_locked_memcpy(	onu_sema_t *lock,
					void *to, const void *from,
					size_t sz_byte)
{
	/* the coarse counter semaphore, so these copies actually exclude against
	   onu_interval_counter_update() and the PSM counter ioctls. */ /*@ #124 */
	_onu_lock_get(lock, "&ctrl->cnt_lock");
	memcpy(to, from, sz_byte);
	onu_lock_release(lock);

	return ONU_STATUS_OK;
}

/**
  Return the module initialization status set after all low level
  modules are enabled.

  \remarks only working for one device as this is a global function
*/
bool onu_is_initialized(void)
{
	return onu_control[0].init;
}

static void event_trace_clone(struct onu_control *ctrl,
			      const unsigned long event_id,
			      const void *data,
			      const size_t data_size)
{
#ifndef ONU_LIBRARY
	struct onu_device *p_dev;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return;

	p_dev = ctrl->p_dev_head;

	while (p_dev) {
		if (p_dev->nfc_fifo.mask & (1 << event_id)) {
			if (onu_fifo_write(&p_dev->nfc_fifo,
					   event_id,
					   data, data_size) == ONU_STATUS_OK) {
				IFXOS_DrvSelectQueueWakeUp(
					&p_dev->select_queue,
					IFXOS_DRV_SEL_WAKEUP_TYPE_RD);
			} else {
				/*@ #FAITHFUL-PORT(#454) (W499 §2.2): ORACLE event_add, the id == 0xc
				   (ONU_EVENT_IOCTL_TRACE) walk -- onu_fifo_write @0x212c8 non-zero (`bnez $2`
				   @0x212d4) skips the wakeup and prints at level 2 (`li $4,2` @0x21300, jal
				   @0x21314) the same $LC23 "FIFO[%s] overflow, count=%d, lost=%u": a2 =
				   fifo->name (+0x48), a3 = IFX_Var_Fifo_getCount(fifo+0x1c), 5th = fifo->lost
				   (+0x40, which onu_fifo_write has just bumped). event_add still returns 0. */
				ONU_DEBUG_ERR("FIFO[%s] overflow, count=%d, lost=%u",
					      p_dev->nfc_fifo.name,
					      IFX_Var_Fifo_getCount(&p_dev->nfc_fifo.data),
					      p_dev->nfc_fifo.lost);
			}
		}
		p_dev = p_dev->p_next;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);
#endif /* ONU_LIBRARY */
}

enum onu_errorcode event_add(struct onu_control *ctrl,
			     const unsigned long event_id,
			     const void *data,
			     const size_t data_size)
{
	enum onu_errorcode ret;
	static const char *event_name[] = {
		"ONU_EVENT_HARDWARE",
		"ONU_EVENT_PLOAM_DS",
		"ONU_EVENT_PLOAM_US",
		"ONU_EVENT_STATE_CHANGE",
		"ONU_EVENT_OMCI_RECEIVE",
		"ONU_EVENT_GTC_TCA",
		"ONU_EVENT_GPE_TCA",
		"ONU_EVENT_LAN_TCA",
		"ONU_EVENT_GTC_STATUS_CHANGE",
		"ONU_EVENT_SCE_BP_REACHED",
		"ONU_EVENT_BWMAP_TRACE",
		"ONU_EVENT_OMCI_SENT",
		"ONU_EVENT_IOCTL_TRACE",
		"ONU_EVENT_LINK_STATE_CHANGE",
		"ONU_EVENT_15MIN_INTERVAL_END",
		"ONU_EVENT_EXCEPTION_PACKET",
		"ONU_EVENT_BRIDGE_TCA",
		"ONU_EVENT_BRIDGE_PORT_TCA",
		/*@ #FAITHFUL-999zzzzu8 (W356 §3.3): the oracle's table (.rodata+0x185e0) has 22 entries */
		"ONU_EVENT_ALARM",
		"ONU_EVENT_TOD",
		"ONU_EVENT_LAN_PORT_INIT",
		"ONU_EVENT_LOOP_DETECT"
	};

	if (event_id == ONU_EVENT_IOCTL_TRACE) {
		event_trace_clone(ctrl, event_id, data, data_size);
		return ONU_STATUS_OK;
	}

	ret = onu_fifo_write(&ctrl->nfc_fifo,
			     event_id,
			     data,
			     data_size);

	/*@ #FAITHFUL-999zzzzu8 (W356 §3.1): ORACLE event_add @0x213a4, level 2, $LC60 "FIFO[%s] overflow (%lu - %s) %d" --
	   a2 = the FIFO's own name (FIFO+0x48, "irq" for the NFC FIFO), a3 = the id (delay slot @0x213a8). */
	if (ret)
		ONU_DEBUG_ERR("FIFO[%s] overflow (%lu - %s) %d",
			      ctrl->nfc_fifo.name,
			      event_id,
			      event_id < ARRAY_SIZE(event_name) ?
			      event_name[event_id] : "?",
			      IFX_Var_Fifo_getCount(&ctrl->nfc_fifo.data));

	event_queue_wakeup(ctrl);

	return ret;
}

/*@ #FAITHFUL-PORT (patch 999i, #159): THE CAST WAS ONE TOKEN TOO LATE AND THE NUMERATOR WAS
   COMPUTED IN 32 BITS. ORACLE onu_round_div @0x21F04, 96 B:
       21f08  mtlo $6              ; \ HI:LO seeded with y
       21f14  mthi $2  ($2 == 0)   ; /
       21f1c  sll  $6, $6, 0x1     ; divisor = 2y, deliberately 32-bit -- ours matches
       21f20  maddu $4, $5         ; HI:LO += (u64)x * 2   <<< 64-BIT MULTIPLY-ACCUMULATE
       21f34  bnez $4, ...         ; HI != 0 ?
       21f4c    jal __div64_32(&{HI,LO}, 2y)      ; yes -> full 64/32
       21f3c    divu $zero, $5, $6                ; no  -> 32/32 fast path
   i.e. the numerator is genuinely (u64)y + (u64)x*2.
   (`maddu` confirmed from the raw encoding 0x70850001 -- op 0x1C SPECIAL2, funct 0x01 -- not
   from the mnemonic. This project has been burned reading operands off labels.)

   🔴 WHAT WE HAD: `z = (uint64_t)(2*x + y);`. With x a uint32_t, `2*x` is evaluated in 32-bit
   unsigned arithmetic and WRAPS; the cast then widens an already-truncated value. GCC proved the
   whole numerator was 32-bit, folded the 64-bit path away entirely, and emitted a 24-BYTE body
   with a bare `divu` and NO __div64_32 relocation. THE SOURCE READ AS IF IT WERE 64-BIT AND THE
   BINARY SAID OTHERWISE -- which is why this was found by the ko_audit SIZE axis (96 B vs 24 B)
   and not by reading the C.

   ⚠⚠ REACHABLE, AND NOT MARGINALLY. drv_onu_ll_tod.c:181 calls this with
   x = nsec_l_val * TOD_RLDNS_LO_FREQ(31104), nsec_l_val = nsec % TOD_RLDNS_HI_STEP(100000),
   so x reaches 3,110,368,896 and `2x + y` overflows for nsec_l_val >= 69041. Measured across the
   FULL reachable domain, not spot-checked:
       30,959 of 100,000 inputs diverge  (31.0% of the nanosecond range)
       nsec_l_val = 99999  ->  oracle 31104, ours 9629   (3.2x)
       nsec_l_val = 69042  ->  oracle 21475, ours 0
   The one-token fix below reproduces the oracle on all 100,000 inputs.

   ⚠ THE DIVISOR STAYS 32-BIT ON PURPOSE: the oracle's `sll $6,$6,1` wraps too, so `2 * y` is
   faithful as written. Only the NUMERATOR was wrong. Do not "fix" the divisor as well.
   ⚠ The two TOD call sites need no change -- 99999*31104 and (31-dsdly)*100000 both fit in 32
   bits, so the truncation was entirely inside this helper. */
uint32_t onu_round_div(const uint32_t x, const uint32_t y)
{
	uint64_t z;

	z = (uint64_t)2*x + y;
	do_div(z, 2 * y);

	return (uint32_t)z;
}

/*@ #FAITHFUL-PORT (patch 999j, #153): ORACLE onu_i64div @0x21F64, 164 B -- ABSENT from our tree
   until now. It sits immediately after onu_round_div in the oracle's .text and is the arithmetic
   spine of the whole tod_reload_update chain (3 call sites: tod_reload_update @0x66F28 and
   @0x66FE4, gtc_onu_resp_time_ns_get @0x56C5C).

   SIGNED 64-bit numerator, UNSIGNED 32-bit divisor, truncating toward zero. o32 passes the int64
   in the a0:a1 register pair and MIPS here is BIG-ENDIAN, so a0 holds the HIGH word:

       21f74  slti  $17, $4, 0x0    ; sign test on the HIGH WORD ONLY  ==  (num < 0)
       21f7c  movn  $16, $2, $17    ; $16 = -1 when negative else +1      <- sign multiplier
       21f84  movz  $2,  $0, $17    ; $2  =  0 when NOT negative else -1  <- its sign-extension
       21f80..21fa8                 ; {hi,lo} *= {$2,$16}  ==  |num|, i.e. negate via 64x64 mul
       21fac  bnez  $5, 0x21fc4     ; is the high word of |num| non-zero?
       21fb4    divu $zero, $3, $6  ;   no  -> 32/32 fast path, quotient high word is 0
       21fc8    jal  __div64_32     ;   yes -> the kernel helper, divides the u64 IN PLACE
       21fd8..21ff8                 ; quotient *= sign, again as a 64x64 multiply

   THE TWO CONDITIONAL MOVES ARE ADJACENT AND OPPOSITE, so they were read from the RAW
   ENCODINGS and not from the mnemonics -- this project has inverted a movz before:
       @0x21F7C  0x0051800b  funct=0x0B MOVN  rd=$16 rs=$2  rt=$17  -> $16 = -1 WHEN $17 != 0
       @0x21F84  0x0011100a  funct=0x0A MOVZ  rd=$2  rs=$0  rt=$17  -> $2  =  0 WHEN $17 == 0

   `den == 0` IS NOT GUARDED, deliberately. The oracle walks straight into divu/__div64_32; a
   guard here would be a bench deviation dressed up as a fix. Stated rather than silently added.
   DO NOT substitute div64_s64(): that is signed/signed, so a `den` with bit 31 set would be
   read as negative and diverge. The oracle's divisor is UNSIGNED -- see the `divu` above.
   The negate is written as a modular 0 - x on the UNSIGNED value rather than a bare `-num`,
   because `-num` at INT64_MIN is undefined behaviour in C while the oracle's multiply simply
   wraps. Same bits, no UB.
   do_div() divides its first argument IN PLACE and EVALUATES TO THE REMAINDER -- the quotient
   is what is left in `n`, which is why the return reads `n` and not the do_div() expression. */
int64_t onu_i64div(int64_t num, uint32_t den)
{
	int neg = (num < 0);
	uint64_t n = neg ? (uint64_t)0 - (uint64_t)num : (uint64_t)num;

	do_div(n, den);

	return neg ? (int64_t)((uint64_t)0 - n) : (int64_t)n;
}

uint32_t onu_bit_rev(uint32_t x)
{
	x = ((x & 0x55555555) << 1) | ((x >> 1) & 0x55555555);
	x = ((x & 0x33333333) << 2) | ((x >> 2) & 0x33333333);
	x = ((x & 0x0f0f0f0f) << 4) | ((x >> 4) & 0x0f0f0f0f);
	x = (x << 24) | ((x & 0xff00) << 8) | ((x >> 8) & 0xff00) | (x >> 24);
	return x;
}

/*! @} */

/*! @} */
