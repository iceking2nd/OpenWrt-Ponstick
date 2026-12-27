/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_alarm.h — OUR omcid's alarms, AVCs and ARC (TASKS #375, the alarm group).
 *
 * Reference behaviour = stock2's shipped omcid (md5 5a40144b, /opt/lantiq/bin/omcid), decoded with
 * port_scoping/scripts/mips16_dis.py; every stock2 VA below is a function entry (or the instruction) the behaviour was
 * read from. 4.5.0 (MrLenin's gpon_omci_onu-4.5.0 omci_alarm.c / omci_core.c / omci_me.c / omci_onu_data.c) was the map;
 * where stock2 differs, stock2 wins and the site says CORRECTED.
 *
 * What lives here (the stock2 functions it stands for):
 *   - the per-ME ALARM BITMAP (28 bytes = 224 alarms, MSB-first; stock2 alarm_set @0x429044, alarm_get @0x4290c0) and
 *     me_alarm_set @0x40b2bc (raise/clear, ARC suppression, the alarm sequence number, the PM/TCA arm)
 *   - the ALARM message (MT 16; alarm_send @0x40a2f0) and the AVC message (MT 17; avc_send @0x40a0c4), both baseline
 *     AND extended — the format is a daemon-wide latch: the first extended request switches every autonomous
 *     notification to extended until MIB-Reset (stock2 sets ctx+4420 = 11 @0x409636, mib_reset sets 10 @0x40c6fa)
 *   - the internal attribute write that announces an AVC (me_attr_write @0x40b1d8 -> me_data_write @0x40afd8, the AVC
 *     loop @0x40b154..0x40b1a4) — an OLT Set never sends an AVC (4.5.0 set_action_handle bypasses me_data_write)
 *   - ARC / ARC interval (arc_interval_set @0x4291b4, arc_interval_exp_timeout_handler @0x428f00) for the three classes
 *     stock2 gives an ARC context: ANI-G 263 (attrs 8/9), PPTP Ethernet UNI 11 (12/13), PPTP POTS UNI 53 (3/4)
 *   - Get all alarms (11) / Get all alarms next (12) on ONU-Data (stock2 get_all_alarms_action_handle @0x41ff2c,
 *     get_all_alarms_next_action_handle @0x41fe94, _helper @0x41fc6c, alarm_copy_clean_timeout_handle @0x41fc1c)
 *   - the driver-event -> alarm map of the event thread (stock2 @0x4339e0) and its callback (event_cb @0x408890)
 *
 * The OUTBOUND seam: every frame this module emits (Alarm, AVC, TCA) leaves through omcid_notify_issue(), a full wire
 * frame (header + content + MIC), ready for omci_tx(). The daemon sets the hook to its TX; the test captures.
 *
 * DATA vs INFERENCE: the VAs, offsets, codes and byte layouts are DATA (read from stock2). The C shape (file-static
 * state, the record table, the tick-driven timers) is INFERENCE — ours.
 */
#ifndef OMCID_ALARM_H
#define OMCID_ALARM_H

#include "omcid.h"
#include "base/base.h"

/* ============================================================================ constants (DATA unless marked) */
#define OMCID_ALARMS_NUM          224u   /*@ stock2 alarm_set @0x429060 `sltiu a1,224` */
#define OMCID_ALARM_BITMAP_SIZE    28u   /*@ 224/8; stock2 is_alarm_bitmap_empty @0x429028 loops 28 */
#define OMCID_MT_ALARM             16u   /*@ stock2 alarm_send @0x40a39c `li v0,16` -> byte 2 (G.988 Alarm) */
#define OMCID_MT_AVC               17u   /*@ stock2 avc_send @0x40a164 `li v0,17` -> byte 2 (G.988 AVC) */
#define OMCID_ALARM_COPY_TIMEOUT_MS 60000u /*@ stock2 @0x4200a8 / @0x41fd3e `li a2,60000` (the snapshot lifetime) */
#define OMCID_ALARM_NEXT_PER_EXT   61u   /*@ records per extended Get-all-alarms-next: stock2 @0x420060 `li v1,61`, @0x41fee2 */
#define OMCID_ALARM_REC_SIZE       32u   /*@ class(2) + instance(2) + bitmap(28): stock2 helper @0x41fcee/@0x41fd1e (+32) */
#define OMCID_ALARM_MSG_EXT_LEN    29u   /*@ extended Alarm content = bitmap(28) + seq(1): stock2 @0x40a3d4 `li v0,29` */
#define OMCID_AVC_BASELINE_VALUES  30u   /*@ baseline AVC value budget (bytes 10..39): stock2 @0x40a1e8 `sltiu v1,31` */
#define OMCID_ANIG_INSTANCE    0x8001u   /*@ the ANI-G instance every driver alarm targets: stock2 @0x433b68/@0x434204 */
#define OMCID_ONUG_INSTANCE        0u    /*@ the ONU-G instance (temperature alarms): stock2 @0x4341e2 `li v0,0` */

/*@ class properties (DATA: stock2's own enum text @0x44c289.., read at class record +0x628 = the model's "flags") */
#define OMCID_ME_PROP_NO_UPLOAD   0x0001u
#define OMCID_ME_PROP_HAS_ALARMS  0x0002u
#define OMCID_ME_PROP_HAS_ARC     0x0004u
#define OMCID_ME_PROP_PM          0x0018u /*@ PM_EXTERNAL|PM_INTERNAL — stock2 @0x40fe60 `prop & 24` (is-PM test) */

/*@ ARC values (DATA: 4.5.0 omci_types.h OMCI_ARC_DISABLED 0 / OMCI_ARC_ENABLED 1; stock2 me_alarm_set @0x40b35e cmpi 1) */
#define OMCID_ARC_DISABLED 0u
#define OMCID_ARC_ENABLED  1u

/*@ Get-all-alarms retrieval mode (DATA: stock2 strings " - Regardless of ARC status" / " - Not currently under ARC";
 * stock2 @0x41ffc0 `cmpi a0,1` -> only mode 1 skips ARC-enabled MEs; any other value behaves as 0) */
#define OMCID_GAA_MODE_ALL     0u
#define OMCID_GAA_MODE_NO_ARC  1u

/*@ the driver event ids this module consumes (DATA: OUR driver's include/drv_onu_event_interface.h, matched to the
 * jump table stock2's event thread dispatches on @0x433b08) */
#define OMCID_ONU_EV_PLOAM_STATE        3u  /*@ payload {current, previous, ms} 3 x u32 — the PLOAM state change (stock2 @0x433bea) */
#define OMCID_ONU_EV_LINK_STATE_CHANGE 13u  /* payload {port, old, new, speed, duplex} 5 x u32 */
#define OMCID_ONU_EV_ALARM             18u  /* payload {kind 0=SD/1=SF, active} 2 x u32 */
#define OMCID_ONU_EV_LAN_PORT_INIT     20u  /* payload {port, flag} 2 x u32 */
#define OMCID_ONU_EV_LAN_LOOP_DETECT   21u  /*@ payload {logical port} — ME 65528's handler (stock2 @0x428318, omcid_me_loopdet.c) */
#define OMCID_OPTIC_EV_ALARM            4u  /* OUR optic driver OPTIC_FIFO_ALARM; payload {code, val} 2 x u32 */
/*@ FIO_LAN_PORT_CFG_GET — the 52-B lan_port_cfg_751 read stock2's link-state arm issues before it acts (DATA: stock2
 * literal 0xc0340704 @0x4342a4; SPEC_ioctl_abi D1 "LAN PORT_CFG 0x80340703/0xc0340704 (52B)") */
#define OMCID_IOC_LAN_PORT_CFG_GET 0xc0340704u
#define OMCID_LAN_PORT_CFG_SIZE    52u
/* the link of a LAN port as its ME 11's create read it (FIO_LAN_PORT_STATUS_GET: status 2-5 = up at 10 M, 100 M, 1 G, 2.5 G; duplex
 * 2 = half): see omcid_alarm.c, link_tick */
#define OMCID_LINK_SETTLE_MS 3000u
void omcid_alarm_link_read(struct omci_ctx *ctx, u8 port, u32 status, u32 duplex);

/* ===================================================================== the outbound-notification seam
 * ONE entry for every autonomous ONU->OLT frame (Alarm, AVC, TCA — and the PM agent's TCAs if it wants it): a complete
 * wire frame (header + content + trailer/length + MIC). The hook returns 0 or -errno; no hook = dropped (returns 0).
 * The daemon sets it to its omci_tx wrapper; the unit test sets a capture. */
typedef int (*omcid_notify_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len);
void omcid_notify_hook_set(omcid_notify_fn fn);
int  omcid_notify_issue(struct omci_ctx *ctx, const u8 *frame, u32 len);
/*@ Hold autonomous frames emitted while an OLT request is handled; omcid_notify_release() sends them after the
 * response (stock2's handler returns the response before its asynchronous AVCs go out). */
void omcid_notify_hold(bool on);
int  omcid_notify_release(struct omci_ctx *ctx);
u32  omcid_notify_held(void);
/*@ Call for EVERY parsed inbound OMCI request: an extended (0x0B) one switches the autonomous notifications to the
 * extended format until MIB-Reset (stock2 @0x409614-0x409636: dev 11 with content length < 1967). */
void omcid_notify_rx(const struct omci_msg *m);
bool omcid_notify_extended(void);
/*@ stock2 mib_reset @0x40c6f8 (`sb 10 -> ctx+4420`, BEFORE it decides whether to rebuild): back to baseline. The framework's
 * mib_reset_ex calls it at every MIB reset, rebuild or not (merge 2026-10-13). */
void omcid_notify_format_reset(void);
/*@ omci_processing_enable (4.5.0 omci_interface.c:950): AVCs are sent only while enabled (stock2 avc_send @0x40a21e
 * reads ctx+1872); Alarms are NOT gated. Enabled after MIB build (INFERENCE: the daemon enables processing at start). */
void omcid_notify_enable(bool on);
/*@ stock2 ctx+1872 as its readers see it: avc_send @0x40a21e, the core thread @0x409ffc (omcid_core.c: frames wait while 0) */
bool omcid_notify_enabled(void);

/* ===================================================================== alarms (me_alarm_set and friends)
 * Return 0 or a negative code: -EINVAL (no ctx/me, or the class carries no alarm bitmap — stock2 alarm_get on a NULL
 * bitmap = -3), -ERANGE (alarm >= 224 — stock2 -2), -ENOENT (no such ME), or the notify hook's error. */
int  omcid_alarm_set(struct omci_ctx *ctx, struct me *me, u8 alarm, bool active);
int  omcid_alarm_set_by_id(struct omci_ctx *ctx, u16 class_id, u16 instance, u8 alarm, bool active);
int  omcid_alarm_get(struct omci_ctx *ctx, const struct me *me, u8 alarm, bool *active);
int  omcid_alarm_bitmap_get(struct omci_ctx *ctx, const struct me *me, u8 out[OMCID_ALARM_BITMAP_SIZE]);
/*@ alarm_send: build + emit one Alarm frame for (me, bitmap, seq). A TCA is this with seq 0 (stock2 tca_send @0x40a448). */
int  omcid_alarm_send(struct omci_ctx *ctx, const struct me *me, const u8 bitmap[OMCID_ALARM_BITMAP_SIZE], u8 seq);
u8   omcid_alarm_seq_get(void);
void omcid_alarm_seq_reset(void);   /* stock2 CLI alarm_seq_num_reset (asnr): seq = 0 */
/*@ a hidden instance (the NO_UPLOAD create flag, stock2 me+56 bit 0 passed to mib_me_create @0x40be20; ours
 * OMCI_ME_F_NO_UPLOAD in me->flags) sends no Alarm and no AVC (stock2 alarm_send @0x40a346 / avc_send @0x40a0f0
 * `me->flags & 0x10001`). The ADMIN_LOCK half of that same 0x10001 test, derived from the ME's own Administrative-state attribute == 1 for the
 * seven classes whose update handler maintains the flag in stock2 (6, 11, 53, 83, 256, 264, 329) */
bool omcid_alarm_me_suppressed(const struct me *me);
/* class properties for a class id (0 = not an alarm/AVC/ARC class here); the AVC attribute mask */
u16  omcid_class_prop(u16 class_id);
u16  omcid_class_avc_mask(u16 class_id);

/* ===================================================================== AVC + the internal attribute write */
/*@ the AVC of ONE attribute, its value read through the ME's getters (stock2 avc_send @0x40a0c4). Not sent, 0: a hidden ME,
 * processing disabled, and (W1334 part O6j) an attribute the OLT is not shown (omcid_attr_shown `defined` false: the stock
 * ONT's record lacks it or holds it unsupported, or an owner's `=absent` row hides it) */
int omcid_avc_send(struct omci_ctx *ctx, const struct me *me, u8 attr);
/* an AVC naming NO attribute (mask 0, the content zero) — Nokia's omciMgr sends one for ME 441 after a reset action
 * (send_avc_notification 0x10aae0 with an empty attribute struct; its parser serialises the mask from the struct, 0x409868, and
 * sends it, 0x40d340). Gated as omcid_avc_send (a hidden ME, processing disabled) */ /*@ W1303 */
int omcid_avc_send_empty(struct omci_ctx *ctx, const struct me *me);
/*@ An ONU-internal change of ONE attribute (stock2 me_attr_write @0x40b1d8 -> me_data_write @0x40afd8): the whole ME read
 * through its getters, the value put in; if it differs: the class's validate (its execution mask meeting the attribute ->
 * -EACCES, stock2 -7), the class's update with that attribute's mask on an active ME (failure -> -EIO, nothing stored) or
 * omci_hook "update" on an inactive one, the image stored, and — attribute AVC-flagged, not in suppress_avc — the AVC.
 * Never use it for an OLT Set (stock2 sends no AVC for those). Returns 0 (also when unchanged), -EINVAL (bad attr/size),
 * -EACCES, -EIO, or the AVC's error. Without a MIB (a unit test's bare ME): store and announce only. */
int omcid_attr_write(struct omci_ctx *ctx, struct me *me, u8 attr, const void *buf, u32 size, u16 suppress_avc);

/* ===================================================================== ARC */
/*@ stock2 arc_interval_set @0x4291b4: drop the ME's ARC timer; if ARC == 1 and 1 <= interval <= 254 arm it for
 * interval minutes; store the interval. -EINVAL for a class without an ARC context. Each ARC class's own update calls it
 * after an OLT Set that touches ARC or its interval (stock2 ANI-G update @0x4106cc `mask & 384`, PPTP-UNI @0x421d34
 * `mask & 24`, POTS-UNI @0x4223ce `mask & 0x3000`: omcid_me_equip.c, omcid_me_uni.c, omcid_me_pots.c). */
int omcid_arc_interval_set(struct omci_ctx *ctx, struct me *me, u8 interval);

/* ===================================================================== Get all alarms (ONU-Data actions 11/12) */
/* latch the snapshot (returns the ME count); resets the alarm sequence number to 0; arms the 60-s cleanup */
u16 omcid_alarm_snapshot(struct omci_ctx *ctx, struct mib *mib, u8 mode);
/* copy records [seq*per, seq*per+per) as 32-byte {class, instance, bitmap} into out (cap bytes); returns the record
 * count written (0 when the snapshot is gone or seq is past it); re-arms the cleanup (stock2 does on every next) */
u32 omcid_alarm_snapshot_read(struct omci_ctx *ctx, u16 seq, u32 per, u8 *out, u32 cap);
u32 omcid_alarm_snapshot_count(void);   /* 0 = no snapshot */
/* the two ONU-Data action handlers — wire them as me_onu_data.actions[11] / [12] */
enum omci_result omcid_alarm_action_get_all_alarms(struct omci_ctx *ctx, struct mib *mib, struct me *me,
						   const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_alarm_action_get_all_alarms_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
							const struct omci_msg *req, struct omci_rsp *rsp);

/* ===================================================================== driver events + timers */
/* An ONU event-FIFO element other than OMCI (id 4): `data` = the payload after the 8-byte {id, len} header (big-endian
 * words, as the driver wrote them). Returns 1 if the id is one this module acts on (even when the event changed
 * nothing), 0 if it is not this module's, <0 on an error. Ids handled: 13, 18, 20. */
int omcid_alarm_onu_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len);
/* An optic event-FIFO element (FIO_OPTIC_EVENT_FIFO): only id 4 (alarm {code, val}) is acted on. Same returns. */
int omcid_alarm_optic_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len);
/* The observer of the ANI-G "low received optical power" alarm (263 / 0x8001, alarm 0): called after an optic event changed that
 * bit, outside the MIB lock, with the bit's new state (the daemon logs the 1490 nm reading there; NULL = none) */
typedef void (*omcid_rxlow_fn)(struct omci_ctx *ctx, bool active);
void omcid_rxlow_hook_set(omcid_rxlow_fn fn);
/*@ (the UNI-index -> LAN-port table the link events match against is the driver's port map, ctx->portmap — stock2 ctx+15173
 * count, ctx+15174 table, read by @0x4333a8 / @0x4333b0 — read through omci_api_lport2port) */
/* Advance the module clock and fire every due timer (ARC expiry, snapshot cleanup). Call at the top of every loop
 * iteration with a monotonic ms clock (mono_ms); the timers a handler arms are relative to the last tick. */
void omcid_alarm_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_alarm_next_deadline(void);   /* absolute ms of the next due timer, 0 = none */

#endif /* OMCID_ALARM_H */
