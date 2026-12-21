/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_pm.h — OUR OWN omcid (TASKS #375): the PERFORMANCE-MONITORING group's own header.
 *
 * Classes (model names, omci-utils-ng/src/omcid/me_desc/omcid751_me.json): 24 Ethernet PMHD, 89 Ethernet PMHD 2, 296 Ethernet
 * PMHD 3, 51 Bridge PMHD, 52 Bridge port PMHD, 267 GEM port PMHD, 276 GAL Ethernet PMHD, 312 FEC PMHD, 321/322 Ethernet frame
 * PMHD DS/US, 334 Ethernet Extended PMHD, 425 Ethernet Extended PMHD 64, 341 GEM port network CTP PMHD, 343 Energy
 * consumption PMHD, 135 IP host monitoring data, 273/274 Threshold data 1/2.
 *
 * Tagging in comments: DATA = read out of stock2's omcid (md5 5a40144b — a VA is cited) or OUR driver (the GE() table /
 * DWARF); INFERENCE = a design choice of ours. Every ioctl id below is the LIVE GE() id of OUR mod_onu
 * (port_scoping/snapshots/src_onu_r649/src/drv_onu_abi751_tables.c, drv_onu_psm.c) AND the 32-bit literal stock2 loads at
 * the dev_ctl site (the litpool VA is cited) — never a header FIO_* (PROCESS 17).
 *
 * Driver structs are built as arrays of native u32 WORDS: every PM struct of the driver is __PACKED__ and made of u32 and
 * u64 members, and a u64 is {hi word, lo word} on the big-endian unit, so a word array is byte-for-byte the driver layout on
 * MIPS and reads back endian-faithfully on the host test (the omcid.h convention). Word indexes are DATA from OUR DWARF
 * (./struct_offset.py --ko port_scoping/snapshots/src_onu_r649/mod_onu.ko --dump <struct>, 2026-10-13).
 */
#ifndef OMCID_PM_H
#define OMCID_PM_H

#include "omcid.h"
#include "base/base.h"
#include <sys/socket.h>

/* ========================================================================================= the PM class ids (DATA) */
#define PM_CLS_ETH_PMHD      24u
#define PM_CLS_BRIDGE_PMHD   51u
#define PM_CLS_BP_PMHD       52u
#define PM_CLS_ETH_PMHD2     89u
#define PM_CLS_IPHOST_MON   135u
#define PM_CLS_GEM_PMHD     267u
#define PM_CLS_THR1         273u
#define PM_CLS_THR2         274u
#define PM_CLS_GAL_PMHD     276u
#define PM_CLS_ETH_PMHD3    296u
#define PM_CLS_FEC_PMHD     312u
#define PM_CLS_EFR_DS       321u
#define PM_CLS_EFR_US       322u
#define PM_CLS_EXT_PMHD     334u
#define PM_CLS_CTP_PMHD     341u
#define PM_CLS_ENERGY_PMHD  343u
#define PM_CLS_EXT_PMHD64   425u

/* ============================================================================================ the ioctls (DATA) */
/* LAN magic 7 */
#define PM_IOC_LAN_COUNTER_GET        0xc180070au /* nr 0x0a IOWR 384; stock2 litpool 0x4370f4 (eth_pmhd_cnt_get) */
#define PM_IOC_LAN_COUNTER_RESET      0x8010070bu /* nr 0x0b IOW 16;   stock2 litpool 0x436fb0 (eth_pmhd_cnt_reset) */
#define PM_IOC_LAN_THRESHOLD_SET      0x8174070cu /* nr 0x0c IOW 372;  stock2 litpool 0x437238 */
#define PM_IOC_LAN_THRESHOLD_GET      0xc174070du /* nr 0x0d IOWR 372; stock2 litpool 0x437234 */
#define PM_IOC_LAN_TOTAL_COUNTER_GET  0xc1740724u /* nr 0x24 IOWR 372; stock2 litpool 0x436f18 / 0x4374c8 */
/* GPE magic 4 */
#define PM_IOC_BRIDGE_COUNTER_GET     0xc0140416u /* nr 0x16 IOWR 20;  stock2 litpool 0x43be30 */
#define PM_IOC_BRIDGE_THRESHOLD_SET   0x800c0417u /* nr 0x17 IOW 12;   stock2 litpool 0x43be80 */
#define PM_IOC_BRIDGE_THRESHOLD_GET   0xc00c0418u /* nr 0x18 IOWR 12;  stock2 litpool 0x43be7c */
#define PM_IOC_TMU_COUNTER_GET        0xc0180421u /* nr 0x21 IOWR 24;  stock2 litpool 0x437374 */
#define PM_IOC_GEM_COUNTER_GET        0xc02c042fu /* nr 0x2f IOWR 44;  stock2 litpool 0x43bbfc */
#define PM_IOC_GEM_THRESHOLD_SET      0x80240430u /* nr 0x30 IOW 36;   stock2 litpool 0x43bca4 */
#define PM_IOC_GEM_THRESHOLD_GET      0xc0240431u /* nr 0x31 IOWR 36;  stock2 litpool 0x43bca0 */
#define PM_IOC_GEM_COUNTER_RESET      0x800c0433u /* nr 0x33 IOW 12;   stock2 litpool 0x43bad0 */
#define PM_IOC_BP_COUNTER_GET         0xc0340465u /* nr 0x65 IOWR 52;  stock2 litpool 0x43d4a8 */
#define PM_IOC_SCE_COUNTER_GET        0xc00c046au /* nr 0x6a IOWR 12;  stock2 litpool 0x4374c4 */
#define PM_IOC_GEM_TOTAL_COUNTER_GET  0xc024046du /* nr 0x6d IOWR 36;  stock2 litpool 0x4375bc */
/*@ TASKS #727 (W1136): gpe_bridge_port_total_counter_get — DATA: 7.5.1 mod_onu's ioctl table, .rodata+0x1a108 {0xc02c046f, in 4,
 * out 0x2c}; OUR drv_onu_abi751_tables.c nr 111 the same. in {u32 index}; out {u32 index (echo), gpe_cnt_bridge_port_val (40 B, packed
 * at +4: learning_discard, ibp_good, ibp_discard, ebp_good, ebp_discard)} — 64-bit totals, never cleared by a read (no reset mask;
 * port_scoping/LOGGER_COVERAGE_2026-10-01.md §2: class MBX, the logger's `gpebptcg`). Not a stock2 call: ours only */
#define PM_IOC_BP_TOTAL_COUNTER_GET   0xc02c046fu /* nr 0x6f IOWR 44 */
/* GTC magic 3 */
#define PM_IOC_GTC_STATUS_GET         0x402c0304u /* nr 0x04 IOR 44;   stock2 litpool 0x43adcc */
#define PM_IOC_GTC_COUNTER_GET        0xc0b0030eu /* nr 0x0e IOWR 176; stock2 litpool 0x43add0 */
#define PM_IOC_GTC_THRESHOLD_SET      0x80a8030fu /* nr 0x0f IOW 168;  stock2 litpool 0x43ae84 */
#define PM_IOC_GTC_THRESHOLD_GET      0x40a80310u /* nr 0x10 IOR 168;  stock2 litpool 0x43ae80 */
#define PM_IOC_GTC_COUNTER_RESET      0x80080312u /* nr 0x12 IOW 8;    stock2 litpool 0x43bacc */
/* PSM magic 8 (drv_onu_psm.c) */
#define PM_IOC_PSM_COUNTER_GET        0xc020080cu /* nr 0x0c IOWR 32;  stock2 litpool 0x436df0 */
/* ONU magic 1 */
#define PM_IOC_ONU_SYNC_TIME_SET      0x80080109u /* nr 0x09 IOW 8;    stock2 litpool 0x433494 */

/* ================================================================== driver struct word layouts (DATA: OUR DWARF) */
/* union lan_counter_get_u (384 B = 96 words): in = lan_cnt_interval {index@w0, reset_mask u64 @w1, curr@w3}; out =
 * lan_counters {interval (16 B), val@w4}. lan_cnt_val: rx ictrll_counter @+0x00, sce sce_lan_counter @+0x70, tx
 * octrll_counter @+0xa8, mac mac_counter @+0xf0, tx_drop_events @+0x168. */
#define PM_LAN_GET_WORDS   96u
#define PM_LAN_THR_WORDS   93u   /* lan_cnt_threshold {index, lan_cnt_val} = 372 B; the val starts at w1 */
#define PM_LAN_VAL_RX         0x000u
#define PM_LAN_VAL_SCE        0x070u
#define PM_LAN_VAL_TX         0x0a8u
#define PM_LAN_VAL_MAC        0x0f0u
#define PM_LAN_VAL_TX_DROP    0x168u
/* byte offsets of the u64 fields inside lan_cnt_val */
#define LAN_RX_FRAMES      (PM_LAN_VAL_RX + 0x00u)
#define LAN_RX_BYTES       (PM_LAN_VAL_RX + 0x08u)
#define LAN_RX_UNDERSIZED  (PM_LAN_VAL_RX + 0x10u)
#define LAN_RX_OVERSIZED   (PM_LAN_VAL_RX + 0x18u)
#define LAN_RX64           (PM_LAN_VAL_RX + 0x20u)   /* rx64, rx65, rx128, rx256, rx512, rx1024: +8 each */
#define LAN_RX_BUF_OVF     (PM_LAN_VAL_RX + 0x58u)
#define LAN_RX_MAC_ERROR   (PM_LAN_VAL_RX + 0x68u)
#define LAN_SCE_RX_BC      (PM_LAN_VAL_SCE + 0x00u)
#define LAN_SCE_RX_MC      (PM_LAN_VAL_SCE + 0x08u)
#define LAN_SCE_NON_PPPOE  (PM_LAN_VAL_SCE + 0x18u)
#define LAN_SCE_TX_MC      (PM_LAN_VAL_SCE + 0x20u)
#define LAN_SCE_TX_BC      (PM_LAN_VAL_SCE + 0x28u)
#define LAN_TX_FRAMES      (PM_LAN_VAL_TX + 0x00u)
#define LAN_TX_BYTES       (PM_LAN_VAL_TX + 0x08u)
#define LAN_TX64           (PM_LAN_VAL_TX + 0x10u)   /* tx64..tx1024 +8 each, tx1519 @+0x40 */
#define LAN_TX1519         (PM_LAN_VAL_TX + 0x40u)
#define LAN_MAC_FCS        (PM_LAN_VAL_MAC + 0x00u)
#define LAN_MAC_ALGN       (PM_LAN_VAL_MAC + 0x08u)
#define LAN_MAC_RX_FRAG    (PM_LAN_VAL_MAC + 0x10u)
#define LAN_MAC_TX_BUF_OVF (PM_LAN_VAL_MAC + 0x28u)
#define LAN_MAC_TX_MAC_ERR (PM_LAN_VAL_MAC + 0x30u)
#define LAN_MAC_EXC_COL    (PM_LAN_VAL_MAC + 0x40u)
#define LAN_MAC_LATE_COL   (PM_LAN_VAL_MAC + 0x48u)
#define LAN_MAC_SGL_COL    (PM_LAN_VAL_MAC + 0x50u)
#define LAN_MAC_MUL_COL    (PM_LAN_VAL_MAC + 0x58u)
#define LAN_MAC_DEF_TRANS  (PM_LAN_VAL_MAC + 0x60u)
#define LAN_MAC_CARRIER    (PM_LAN_VAL_MAC + 0x68u)
#define LAN_MAC_SQE        (PM_LAN_VAL_MAC + 0x70u)
#define LAN_TX_DROP        PM_LAN_VAL_TX_DROP
/* PRX300 (prx300.c "PM counters"): the UNI's undersized frames sent (TxUnderSizeGoodPkts), in a lan_cnt_val word Falcon's
 * driver leaves unnamed and 0 — read only under OMCID_PM_EXT_UNI */
#define LAN_TX_UNDERSIZED_PRX (PM_LAN_VAL_MAC + 0x38u)
/* gtc_cnt_value (168 B) u64 offsets; gtc_counters = {gtc_cnt_interval {reset_mask, curr} (8 B), val} (176 B) */
#define GTC_FEC_ERROR_CORR    0x28u
#define GTC_FEC_WORDS_CORR    0x30u
#define GTC_FEC_WORDS_UNCORR  0x38u
#define GTC_FEC_WORDS_TOTAL   0x40u
#define GTC_FEC_SECONDS       0x48u
#define GTC_RX_GEM_DROPPED    0x78u
#define GTC_DROP              0x88u
/* gpe_cnt_gem_val (32 B): rx {frames, bytes}, tx {frames, bytes} */
#define GEM_RX_FRAMES 0x00u
#define GEM_RX_BYTES  0x08u
#define GEM_TX_FRAMES 0x10u
#define GEM_TX_BYTES  0x18u
/* gpe_cnt_bridge_port_val (40 B) */
#define BPC_LEARNING_DISCARD 0x00u
#define BPC_IBP_GOOD         0x08u
#define BPC_IBP_DISCARD      0x10u
#define BPC_EBP_GOOD         0x18u

/*@ the driver event the interval end arrives as, and the event mask stock2 enables (DATA: OUR drv_onu_event_interface.h:81
 * ONU_EVENT_15MIN_INTERVAL_END 14; stock2 omci_api event start @0x43435c writes 0x00346018 = bits 3, 4, 13, 14, 18, 20, 21
 * with FIO_ONU_EVENT_ENABLE_SET 0x800402c9 on onu_fd_nfc) */
#define OMCID_EV_INTERVAL_END 14u
#define OMCID_STOCK_EVENT_MASK 0x00346018u

/* ================================================================== the PM core API (the main loop / ONU-G call it) */
/*@ 1 Hz PM tick (DATA: stock2 pm_thread_main @0x40f400 — sleeps 1000 ms minus the time it spent, then for every INTERNAL PM ME
 * (135/334/425) runs counters_get(ABS) + accumulate + TCA check, then pm_interval_update @0x40f4ee: elapsed_ms is added to a
 * millisecond accumulator and, once it exceeds 899999 (0xdbb9f), the interval-end-time counter is incremented by one and the
 * accumulator restarts at 0 — RELATIVE to the last Synchronize-time, never wall-clock aligned). elapsed_ms = the time since
 * the previous tick (stock passes the sleep length). */
void omcid_pm_tick(struct omci_ctx *ctx, struct mib *mib, u32 elapsed_ms);
/*@ The driver event FIFO element id 14 (ONU_EVENT_15MIN_INTERVAL_END — OUR drv_onu_event_interface.h:81; the driver raises it
 * every 900 s of its 1-Hz counter tick, restarted by FIO_ONU_SYNC_TIME_SET). DATA: stock2 event arm @0x43400e — the event
 * carries the api's u8 interval counter (post-increment), pm_interval_end @0x40f810 stores it as the interval end time and
 * walks the MIB (interval_end_walker @0x40f590: history swap for INTERNAL MEs, TCA resend+clear). Needs event-mask bit 14
 * (stock2 enables 0x00346018 on onu_fd_nfc @0x43435c). */
void omcid_pm_interval_end_event(struct omci_ctx *ctx, struct mib *mib);
/*@ PRX300: the PM rules of the module's own stack — MaxLinear's omcid, the PRX126's stock firmware and 8311 — where they differ
 * from stock2's (Lantiq). Read out of the 8311 omcid on the rea-vm (file addresses; the decompiles under re-8311-pm/):
 *   OMCID_PM_CLAMP — a counter the driver keeps, written into an attribute narrower than it, stops at the attribute's maximum:
 *     the PM update adds each delta to the interval's count and, when the sum carries past the attribute's width, stores the
 *     width's maximum instead (@0x2fcc0 for 4 bytes; 1, 2, 5 and 8 bytes alike), so on XGS-PON a 15-min FEC PMHD reads
 *     0xffffffff total codewords (~4.5e9 arrive). stock2 keeps the low bytes. (The counters the daemon keeps itself — the
 *     INTERNAL classes — saturate under both rules: internal_update.)
 *   OMCID_PM_SYNC_CLEARS — Synchronize time clears every PM ME's current and previous interval and takes a new baseline: the
 *     ONU-G action (@0x683b8) walks the MIB into pm_me_sync -> pm_me_reset (@0x30930: attributes 3..16 of the current and the
 *     history buffer zeroed, the absolute snapshot read anew). stock2 clears the TCA bitmaps only.
 * 0 (the default) = stock2's rules; the daemon sets both on a PRX300 (whose driver-kept counters, prx300.c "PM counters",
 * restart at FIO_ONU_SYNC_TIME_SET as these rules say) */
#define OMCID_PM_CLAMP       0x1u
#define OMCID_PM_SYNC_CLEARS 0x2u
/*@   OMCID_PM_EXT_UNI — the Ethernet extended PM (334/425) on a UNI-side parent reports the UNI's own counts the way 8311 does:
 *     its libponnet eth_ext_cnt_stats_parse (@0x36938) adds, by name, downstream TxDroppedPkts, TxBroadcastPkts,
 *     TxMulticastPkts, TxUnderSizeGoodPkts, TxOversizeGoodPkts and upstream RxDroppedPkts, RxBroadcastPkts, RxMulticastPkts,
 *     RxFCSErrorPkts, RxUnderSizeGoodPkts, RxOversizeGoodPkts into drop events, broadcast, multicast, (CRC errored,) undersize
 *     and oversize frames (its name tables @0x88b30 / @0x88b98), and Tx/RxGoodPkts — which hold the oversize frames, good
 *     frames over 1518 octets such as a VLAN-tagged full-size one of 1522, in no size bucket — into frames. stock2 reports
 *     none of these for a bridge-port parent, a PPTP parent's drops from TMU / SCE counts (0 on the PRX126), no oversize
 *     frames downstream, and adds rx_oversized to a PPTP parent's upstream rx_frames (Falcon's good frames leave them out;
 *     the PRX126's hold them: counted twice) */
#define OMCID_PM_EXT_UNI 0x4u
void omcid_pm_set_rules(u32 rules);
u32 omcid_pm_rules(void);
/*@ pm_interval_end @0x40f810 with an explicit interval end time (the pipe's `ie`; the event above passes the api counter) */
int  omcid_pm_interval_end(struct omci_ctx *ctx, struct mib *mib, u8 interval_end_time);
/*@ The PM half of the Synchronize-time action (DATA: stock2 sync_time_action_handle @0x420924): interval end time = 0, the ms
 * accumulator = 0, every PM ME's TCA bitmap cleared (no notification), then omci_api_sync_time @0x433464 (the api interval
 * counter = 0, FIO_ONU_SYNC_TIME_SET {interval_enable 1, supervision_ext 0}). Returns the driver result (0 or <0). */
int omcid_pm_sync_time(struct omci_ctx *ctx, struct mib *mib);
/*@ The PM half without the lock or the ioctl — what ONU-G's Synchronize-time action (omcid_onu_g_sync_time, the equipment
 * group; stock2 @0x420924, actions[24]) runs before omci_api_sync_time, under the dispatcher's MIB lock. */
void omcid_pm_sync_reset(struct omci_ctx *ctx, struct mib *mib);
/*@ interval end time as the PM attribute 1 reads it (DATA: pm_interval_end_time_get @0x40f644) */
u8 omcid_pm_interval_end_time(void);

/* the OUTBOUND seam: a Threshold-Crossing Alert is a finished OMCI frame (MIC included) handed to this hook. The alarms/AVC
 * group wires it to omci_tx; the test captures it. NULL = dropped. Returns 0 or <0. */
typedef int (*omcid_pm_notify_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len, void *user);
void omcid_pm_set_notify(omcid_pm_notify_fn fn, void *user, bool extended);
/*@ TCA frame builder (DATA: stock2 alarm builder @0x40a2f0 via tca_send @0x40a448 — seq 0): baseline = 48 B, extended (the
 * ctx byte stock tests at +4420 == 11) = 10 + 29 + 4. Returns the frame length or <0. */
int omcid_pm_tca_frame(u8 *buf, u32 cap, bool extended, u16 class_id, u16 instance, const u8 bitmap[28]);

/*@ ME 135's counter source (DATA: stock2 @0x419240 reads /proc/net/snmp Icmp:, /proc/net/netstat TcpExt: and the uci
 * omci.default.status_file keys ip_conflicts / dhcp_timeouts for the IP host's interface @0x4183a0 — device-tier I/O the
 * PURE omcid cannot do; the daemon wires it). out[6] = icmp, dns, dhcp, ipconf, oom, internal. NULL = counters fail. */
typedef int (*omcid_pm_iphost_fn)(u16 iphost_me, u32 out[6], void *user);
void omcid_pm_set_iphost_source(omcid_pm_iphost_fn fn, void *user);
/*@ THE source the daemon wires (omcid_main.c; W986 — until then nothing did, and every read of ME 135 failed -13): stock2's
 * reader @0x419240 over a file seam. `user` = a struct omcid_pm_iphost_files (read = the whole file into buf, NUL-terminated;
 * the length or <0). out: [0] ICMP errors = /proc/net/snmp Icmp InErrors · [4] out of memory = /proc/net/netstat TcpExt
 * TCPAbortOnMemory · [1] DNS errors and [5] internal errors 0 (stock2 zeroes them and never writes them) · [2] DHCP timeouts
 * and [3] IP address conflicts 0 — OMCID-FIX(iphost pm source): stock2 reads them from omci.default.status_file, a file only
 * stock2's ipwatchd and udhcpc scripts counted into; our image ships none of the three, and stock2 fails the WHOLE read when the
 * option is missing. Its TcpExt counter is found by NAME (stock2: the 61st value, TCPAbortOnMemory on 3.10.108 and
 * TCPMemoryPressures on 6.18). Returns 0, or -1 when a file cannot be read or a value line does not parse (stock2's -1 / -2). */
struct omcid_pm_iphost_files {
	long (*read)(const char *path, char *buf, u32 cap, void *user);
	void *user;
};
int omcid_pm_iphost_proc(u16 iphost_me, u32 out[6], void *user);
/* the parser under it (/proc/net/snmp and /proc/net/netstat share the shape: a line `PREFIX NAME…` then a line `PREFIX VALUE…`):
 * *out = the value of `name`. 0 found · 1 no such prefix line pair or no such name (stock2: an absent prefix reads 0, success;
 * *out = 0) · -1 the value line has no number at that place. */
int omcid_pm_proc_counter(const char *text, const char *prefix, const char *name, u32 *out);

/*@ ============================================================== W1297: a PERSONA's PM class (library `pm`, omcid_library.h)
 * ONE generic binding from a PM attribute to a module counter, declared in data: the class is the persona's own layout, the
 * PM group runs it — Create (set by create, the interval context), Delete, Set (the threshold data id), Get (the PREVIOUS
 * interval) and Get current data (the current one), the driver keeping both intervals as for every EXTERNAL PM class above —
 * and each attribute that names a `source` reads it at the attribute's width (a 4-byte one the low 32 bits, a 5-byte one 40,
 * as stock2's me_counters_get does); an attribute without one reads 0 — what the OEM answers where the module has no counter
 * of what it adds there (a counter word of its indication with no match in this driver reads as an indication of 0). The
 * sources (word: what it counts), each the sum over every GEM port network CTP of the MIB that has a GEM port (a CTP not yet
 * mapped carries no traffic and is skipped; a driver error on a mapped one fails the read: -13):
 *   gem.rx_frames.sum   GEM frames received (gpe_cnt_gem_val rx.frames, PM_IOC_GEM_COUNTER_GET)
 *   gem.tx_frames.sum   GEM frames sent (tx.frames)
 * (the G-010G-R's ME 65281: MecMgr mec_PmGemPortUpdateTbl adds every port's indication into one record — W1299 §4.1)
 * No threshold-crossing alert is raised for such a class (W1297 §6: its TCA mapping is not decoded). */
enum { OMCID_PMSRC_NONE = 0, OMCID_PMSRC_GEM_RXF_SUM, OMCID_PMSRC_GEM_TXF_SUM, OMCID_PMSRC__N };
const char *omcid_pm_source_word(u8 id);          /* the word of source id (1 ..), NULL for 0 and past the last */
void omcid_pm_persona_class(struct me_class *cls); /* the PM group's actions + shutdown on a persona's PM class (the loader) */

/* ================================================================================ the omci_api PM layer (PURE) */
/* Return 0 or <0 (-errno from the device, OMCI_API_ERROR / OMCI_API_NOT_FOUND from a mapper miss); every out pointer is a
 * u64. curr = 1 for the current interval (Get-current-data), 0 for the previous one (Get). */
int omci_api_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[14]);
int omci_api_ethernet_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_ethernet_pmhd2_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *pppoe);
int omci_api_ethernet_pmhd2_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_ethernet_pmhd3_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_pmhd3_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]);
int omci_api_ethernet_ds_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_ds_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_ethernet_us_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_us_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]);
int omci_api_ethernet_us_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 *learn_discard);
int omci_api_mac_bridge_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_mac_bridge_port_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *fwd, u64 *delay,
					   u64 *recv, u64 *recv_discard);
/* a MAC bridge port's 64-bit TOTALS since the driver loaded (PM_IOC_BP_TOTAL_COUNTER_GET; never reset): the
 * frames that entered the bridge through it (good: every frame received, the discarded ones included — DATA, sudo r677: the LAN
 * port's egress good = the sum over the other ports of good - discard, to the frame) and those of them it discarded. 0, or < 0
 * (no GPE index for the ME 47, a driver error) */ /*@ TASKS #727 (W1136) */
int omci_api_mac_bridge_port_total_get(struct omci_ctx *ctx, u16 me_id, u64 *in_good, u64 *in_discard);
/* a GEM port's received totals (frames, bytes) and a LAN port's multicast frames sent toward the router,
 * both 64-bit since the driver loaded and never cleared by the read (omcid_api_pm.c). 0, or < 0 */ /*@ W1150 (the TV document) */
int omci_api_gem_rx_total_get(struct omci_ctx *ctx, u32 gpix, u64 *frames, u64 *bytes);
int omci_api_lan_tx_mc_total_get(struct omci_ctx *ctx, u32 lan, u64 *mc);
/* a GEM port's frame totals both ways (received from the OLT, sent to it) — the same 64-bit totals since the
 * driver loaded, never cleared by the read. 0, or < 0 */ /*@ W1180 (TASKS #754) */
int omci_api_gem_frames_total_get(struct omci_ctx *ctx, u32 gpix, u64 *rx_frames, u64 *tx_frames);
int omci_api_mac_bridge_port_eth_pmhd_mtu_exceeded_discard_cnt_get(struct omci_ctx *ctx, u16 pptp_me_id, bool curr,
								    bool reset, u64 *cnt);
/* the GEM port PMHDs take the GEM port index (gpix) the me layer resolved with omci_pm_gemctp_gpix (the CTP map, stock2's
 * mapper type 19) */
int omci_api_gem_port_pmhd_cnt_get(struct omci_ctx *ctx, u32 gpix, bool reset, bool curr, u64 *tx_frames,
				   u64 *rx_frames, u64 *rx_bytes, u64 *tx_bytes, u32 *lost);
int omci_api_gem_port_pmhd_thr_set(struct omci_ctx *ctx, u32 gpix, u32 a, u32 b, u32 c, u32 d, u32 e);
#define OMCID_PM_GPIX_NONE 0xffffffffu   /* the PMHD's CTP is gone: the GTC reset only */
int omci_api_gem_port_pmhd_cnt_reset(struct omci_ctx *ctx, u32 gpix);
int omci_api_fec_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u64 out[4], u16 *fec_seconds);
int omci_api_fec_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[5]);
int omci_api_gal_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *discarded);
int omci_api_gal_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_energy_consumption_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *doze,
					     u64 *cyclic);
/*@ 334/425 (DATA: omci_api_eth_ext_pmhd_total_cnt_get @0x437f58): dir 1 = upstream, 2 = downstream; returns 4 when the
 * driver's LAN total counters are unavailable (-6011), -3 for an unsupported parent class */
#define PM_EXT_UNAVAILABLE 4
int omci_api_eth_ext_pmhd_total_cnt_get(struct omci_ctx *ctx, u16 parent_class, u16 parent_me, u8 dir, u64 out[14]);

/* mapper resolvers the PM api uses (DATA: the stock2 sites cited in omcid_api_pm.c) */
int omci_pm_bp_lan_get(struct omci_ctx *ctx, u16 bp_me_id, u8 *lan);   /*@ @0x444c90: 0 / -2 (not a LAN port) / err */
/*@ GEM port network CTP ME id -> gpix through the CTP map (stock2 mapper type 19, @0x43bb26 / @0x43bc0a; no ioctl): 0, or the
 * mapper's -2 for a CTP never mapped (or already destroyed) */
int omci_pm_gemctp_gpix(struct omci_ctx *ctx, u16 ctp_me_id, u32 *gpix);

#endif /* OMCID_PM_H */
