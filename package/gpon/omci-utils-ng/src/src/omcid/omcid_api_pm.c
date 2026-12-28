/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_pm.c — the PM group's omci_api layer (PURE: every driver access is one omci_api_issue -> ctx->dev_issue).
 *
 * D6 per function against stock2's omcid (md5 5a40144b, MIPS16e, decoded with port_scoping/scripts/mips16_dis.py): the stock2
 * VA of each body is cited; "CONFIRMED" = same ioctl, struct bytes and field mapping as 4.5.0 (gpon_omci_api-4.5.0/src/me/),
 * "CORRECTED" = stock2 differs from 4.5.0 and stock2 is followed, "OMCID-FIX(...)" = a stock2 defect NOT copied.
 * The ME layer (omcid_me_pm.c) calls these with curr = (interval == current) and reset = 0, exactly as stock2's handlers do.
 *
 * Structs are u32 word arrays (omcid_pm.h header comment); a u64 is {hi, lo}. Every field offset is OUR DWARF (DATA).
 */
#include "omcid_pm.h"
#include "omcid_qos.h"   /* the GEM port network CTP map (stock2 mapper type 19) */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

/* ------------------------------------------------------------------------------------------------ word helpers */
static u64 get64(const u32 *w, u32 wi) { return ((u64)w[wi] << 32) | w[wi + 1]; }
static void put64(u32 *w, u32 wi, u64 v) { w[wi] = (u32)(v >> 32); w[wi + 1] = (u32)v; }
/* lan_cnt_val field at byte offset b inside a struct whose val starts at word vw */
#define VW(vw, b) ((vw) + (b) / 4u)

/* --------------------------------------------------------------------------------------------- the resolvers */
/*@ PPTP Ethernet UNI ME -> LAN port: the mapper type stock2 passes as `li a1,27` to index_get @0x434de0 (every LAN PM body,
 * e.g. @0x437006) = OUR OMCI_MAP_PPTPETHUNI (omcid.h; filled by the UNI group). A miss returns OMCI_API_NOT_FOUND. */
static int pptp_lan(struct omci_ctx *ctx, u16 me_id, u32 *lan)
{
	return omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, lan);
}

/*@ DATA (stock2 @0x444c90): bridge-port ME -> bridge-port index (mapper type 1 = OMCI_MAP_MACBRIDGEPORT; a miss returns 1
 * after the debug print @0x444074) -> FIO_GPE_TABLE_ENTRY_GET on the bridge-port table (id 65, instance 1) -> tp_type
 * (word 0 >> 8 & 3) must be 0 (a LAN port) else -2 with *lan = 0, *lan = tp_pointer (word 0 & 0xff). */
int omci_pm_bp_lan_get(struct omci_ctx *ctx, u16 bp_me_id, u8 *lan)
{
	u32 bp;
	struct gpe_table_entry e;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bp_me_id, &bp) != OMCI_API_SUCCESS)
		return 1;
	rc = omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, 32u, &e);
	if (rc != 0)
		return rc;
	if (gte_get(&e, BP_TP_TYPE) != 0u) {
		*lan = 0;
		return OMCI_API_NOT_FOUND;
	}
	*lan = (u8)gte_get(&e, BP_TP_POINTER);
	return OMCI_API_SUCCESS;
}

/*@ DATA (stock2, 2026-10-14): every GEM port PMHD api (cnt_get @0x43bad4: `li a1,19` @0x43bb26 -> index_get 0x434de0; thr_set
 * @0x43bc00: @0x43bc0a) resolves the GEM port index through mapper type 19 - the GEM port network CTP's map, keyed by its ME
 * id (= the PM ME's instance), value gem_port_id << 16 | gpix (filled by the CTP update, omcid_api_gem.c) - and a miss
 * returns the mapper's error (no ioctl). Ours used FIO_GPE_GEM_PORT_GET by port id (one extra driver call per counter read,
 * threshold set and reset: #375 phase 3, the 341 Creates and readbacks of tester2 / r605 / fs_r647). */
int omci_pm_gemctp_gpix(struct omci_ctx *ctx, u16 ctp_me_id, u32 *gpix)
{
	u32 v;
	int rc = omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp_me_id, &v);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	*gpix = v & 0xffffu;
	return OMCI_API_SUCCESS;
}

/* ------------------------------------------------------------------------------------------------ LAN helpers */
static int lan_counter_get(struct omci_ctx *ctx, u32 lan, bool curr, u64 reset_mask, u32 w[PM_LAN_GET_WORDS])
{
	memset(w, 0, PM_LAN_GET_WORDS * 4u);
	w[0] = lan;                 /* lan_cnt_interval.index */
	put64(w, 1, reset_mask);    /* .reset_mask (u64 @4) */
	w[3] = curr ? 1u : 0u;      /* .curr @12 */
	return omci_api_issue(ctx, PM_IOC_LAN_COUNTER_GET, w, PM_LAN_GET_WORDS * 4u);
}

static int lan_counter_reset(struct omci_ctx *ctx, u32 lan, u64 reset_mask)
{
	u32 w[4];
	w[0] = lan;
	put64(w, 1, reset_mask);
	w[3] = 1u;                  /* curr = 1 (DATA: every stock2 7.5.1 reset body: `li v0,1; sw v0,44(sp)`) */
	return omci_api_issue(ctx, PM_IOC_LAN_COUNTER_RESET, w, (u32)sizeof w);
}

/*@ THRESHOLD_GET {index} -> the caller edits the val words -> THRESHOLD_SET {index, val} (DATA: stock2 @0x437100) */
static int lan_thr_get(struct omci_ctx *ctx, u32 lan, u32 w[PM_LAN_THR_WORDS])
{
	memset(w, 0, PM_LAN_THR_WORDS * 4u);
	w[0] = lan;
	return omci_api_issue(ctx, PM_IOC_LAN_THRESHOLD_GET, w, PM_LAN_THR_WORDS * 4u);
}

static int lan_thr_set(struct omci_ctx *ctx, u32 lan, u32 w[PM_LAN_THR_WORDS])
{
	w[0] = lan;
	return omci_api_issue(ctx, PM_IOC_LAN_THRESHOLD_SET, w, PM_LAN_THR_WORDS * 4u);
}

static int lan_total_get(struct omci_ctx *ctx, u32 lan, u32 w[PM_LAN_THR_WORDS])
{
	memset(w, 0, PM_LAN_THR_WORDS * 4u);
	w[0] = lan;
	return omci_api_issue(ctx, PM_IOC_LAN_TOTAL_COUNTER_GET, w, PM_LAN_THR_WORDS * 4u);
}

#define LG(w, b)  get64((w), VW(4u, (b)))     /* a lan_counter_get_u out field */
#define LT(w, b)  get64((w), VW(1u, (b)))     /* a lan_cnt_threshold / total val field */
#define LTSET(w, b, v) put64((w), VW(1u, (b)), (u64)(v))

/*@ ============================================================================ 24 Ethernet PMHD — CONFIRMED vs 4.5.0
 * stock2 cnt_get @0x436fb8: mapper 27, LAN_COUNTER_GET {lan, reset ? 0x00000fec60002808 : 0, curr}; the 14 outputs in the
 * 4.5.0 order (fcs, exc col, late col, too long, rx buf ovf, tx buf ovf, single, multiple, sqe, deferred, tx mac, carrier,
 * alignment, rx mac) read mac+0, +0x40, +0x48, rx+0x18, rx+0x58, mac+0x28, +0x50, +0x58, +0x70, +0x60, +0x30, +0x68, +0x08,
 * rx+0x68 (@0x43704e-0x4370d8). */
#define ETH_PMHD_RST 0x00000fec60002808ull
int omci_api_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? ETH_PMHD_RST : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = LG(w, LAN_MAC_FCS);        out[1] = LG(w, LAN_MAC_EXC_COL);   out[2] = LG(w, LAN_MAC_LATE_COL);
	out[3] = LG(w, LAN_RX_OVERSIZED);   out[4] = LG(w, LAN_RX_BUF_OVF);    out[5] = LG(w, LAN_MAC_TX_BUF_OVF);
	out[6] = LG(w, LAN_MAC_SGL_COL);    out[7] = LG(w, LAN_MAC_MUL_COL);   out[8] = LG(w, LAN_MAC_SQE);
	out[9] = LG(w, LAN_MAC_DEF_TRANS);  out[10] = LG(w, LAN_MAC_TX_MAC_ERR); out[11] = LG(w, LAN_MAC_CARRIER);
	out[12] = LG(w, LAN_MAC_ALGN);      out[13] = LG(w, LAN_RX_MAC_ERROR);
	return 0;
}

/*@ stock2 thr_set @0x437100: THRESHOLD_GET, the 14 thresholds (u32 -> u64, hi 0) into the same 14 fields, THRESHOLD_SET */
int omci_api_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[14])
{
	static const u16 field[14] = {
		LAN_MAC_FCS, LAN_MAC_EXC_COL, LAN_MAC_LATE_COL, LAN_RX_OVERSIZED, LAN_RX_BUF_OVF, LAN_MAC_TX_BUF_OVF,
		LAN_MAC_SGL_COL, LAN_MAC_MUL_COL, LAN_MAC_SQE, LAN_MAC_DEF_TRANS, LAN_MAC_TX_MAC_ERR, LAN_MAC_CARRIER,
		LAN_MAC_ALGN, LAN_RX_MAC_ERROR,
	};
	u32 lan, w[PM_LAN_THR_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	for (u32 i = 0; i < 14u; i++)
		LTSET(w, field[i], thr[i]);
	return lan_thr_set(ctx, lan, w);
}

/*@ CORRECTED vs 4.5.0 (stock2 cnt_reset @0x436f1c): curr = 1 (4.5.0 wrote 0); the mask is the cnt_get one. Run by ME 24's
 * me_shutdown @0x413be4. */
int omci_api_ethernet_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id)
{
	u32 lan;
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return lan_counter_reset(ctx, lan, ETH_PMHD_RST);
}

/*@ ===================================================================== 89 Ethernet PMHD 2 — CONFIRMED vs 4.5.0
 * stock2 cnt_get @0x4380f8 (mask 0x20000), thr_set @0x4381c0: the PPPoE filtered frames = sce.rx_non_pppoe_frames. */
int omci_api_ethernet_pmhd2_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *pppoe)
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? 0x20000ull : 0u, w);
	if (rc != 0)
		return rc;
	*pppoe = LG(w, LAN_SCE_NON_PPPOE);
	return 0;
}

int omci_api_ethernet_pmhd2_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0)
{
	u32 lan, w[PM_LAN_THR_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	LTSET(w, LAN_SCE_NON_PPPOE, thr0);
	return lan_thr_set(ctx, lan, w);
}

/*@ ===================================================================== 296 Ethernet PMHD 3 — CONFIRMED vs 4.5.0
 * stock2 cnt_get @0x4383a0 (mask 0x8000c3f3): drop events = the 32-bit sum of the LOW words of rx_undersized +
 * rx_oversized + mac.rx_fcs_err, high word 0 (@0x438430-0x43843e); octets rx_bytes, packets rx_frames, bc/mc sce.rx_bc/mc,
 * undersize rx_undersized, fragments mac.rx_frag, jabbers rx_oversized, 64..1518 rx64..rx1024. */
int omci_api_ethernet_pmhd3_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? 0x8000c3f3ull : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = (u32)((u32)LG(w, LAN_RX_UNDERSIZED) + (u32)LG(w, LAN_RX_OVERSIZED) + (u32)LG(w, LAN_MAC_FCS));
	out[1] = LG(w, LAN_RX_BYTES);      out[2] = LG(w, LAN_RX_FRAMES);
	out[3] = LG(w, LAN_SCE_RX_BC);     out[4] = LG(w, LAN_SCE_RX_MC);
	out[5] = LG(w, LAN_RX_UNDERSIZED); out[6] = LG(w, LAN_MAC_RX_FRAG);  out[7] = LG(w, LAN_RX_OVERSIZED);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LG(w, LAN_RX64 + 8u * i);
	return 0;
}

/*@ stock2 thr_set @0x4384e8: thr[1] -> rx_undersized, thr[2] -> mac.rx_frag, thr[3] -> rx_oversized; thr[0] (drop events,
 * a derived sum) is not written. */
int omci_api_ethernet_pmhd3_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4])
{
	u32 lan, w[PM_LAN_THR_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	LTSET(w, LAN_RX_UNDERSIZED, thr[1]);
	LTSET(w, LAN_MAC_RX_FRAG, thr[2]);
	LTSET(w, LAN_RX_OVERSIZED, thr[3]);
	return lan_thr_set(ctx, lan, w);
}

/*@ ============================================ 321 Ethernet frame PMHD downstream — CORRECTED vs 4.5.0 (stock2 followed)
 * stock2 cnt_get @0x436ab0: the instance is a MAC bridge port; omci_pm_bp_lan_get -2 (not a LAN bridge port) answers ALL 14
 * counters 0 with success (@0x436b04-0x436b62), any other resolver error is returned. LAN_COUNTER_GET {lan, reset ?
 * 0x000010001ffc0000 : 0, curr}: drop = tx_drop_events, octets tx_bytes, packets tx_frames, bc sce.tx_egruni_bc, mc
 * sce.tx_egruni_mc, crc 0, undersize 0, oversize tx1519, 64..1518 tx64..tx1024 (@0x436ba8-0x436c2e). */
#define EFR_DS_RST 0x000010001ffc0000ull
int omci_api_ethernet_ds_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u8 lan;
	u32 w[PM_LAN_GET_WORDS];
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND) {
		memset(out, 0, 14u * sizeof out[0]);
		return 0;
	}
	if (rc != 0)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? EFR_DS_RST : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = LG(w, LAN_TX_DROP);    out[1] = LG(w, LAN_TX_BYTES);  out[2] = LG(w, LAN_TX_FRAMES);
	out[3] = LG(w, LAN_SCE_TX_BC);  out[4] = LG(w, LAN_SCE_TX_MC);
	out[5] = 0;                     out[6] = 0;                    out[7] = LG(w, LAN_TX1519);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LG(w, LAN_TX64 + 8u * i);
	return 0;
}

/*@ stock2 ds cnt_reset @0x436a08 (ME 321 me_shutdown @0x41372c): -2 -> success with no ioctl; mask EFR_DS_RST, curr 1 */
int omci_api_ethernet_ds_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND)
		return 0;
	if (rc != 0)
		return rc;
	return lan_counter_reset(ctx, lan, EFR_DS_RST);
}

/*@ =============================================== 322 Ethernet frame PMHD upstream — CORRECTED vs 4.5.0 (stock2 followed)
 * stock2 cnt_get @0x438800 (mask 0x2000c3ff): drop = the full 64-bit sum rx_undersized + rx_oversized + mac.rx_fcs_err
 * (@0x4388f4-0x438916), octets rx_bytes, packets rx_frames, bc/mc sce.rx_bc/mc, crc mac.rx_fcs_err, undersize
 * rx_undersized, oversize rx_oversized, 64..1518 rx64..rx1024. -2 -> all zero, success (as 321). */
#define EFR_US_RST 0x2000c3ffull
int omci_api_ethernet_us_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u8 lan;
	u32 w[PM_LAN_GET_WORDS];
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND) {
		memset(out, 0, 14u * sizeof out[0]);
		return 0;
	}
	if (rc != 0)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? EFR_US_RST : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = LG(w, LAN_RX_UNDERSIZED) + LG(w, LAN_RX_OVERSIZED) + LG(w, LAN_MAC_FCS);
	out[1] = LG(w, LAN_RX_BYTES);      out[2] = LG(w, LAN_RX_FRAMES);
	out[3] = LG(w, LAN_SCE_RX_BC);     out[4] = LG(w, LAN_SCE_RX_MC);
	out[5] = LG(w, LAN_MAC_FCS);       out[6] = LG(w, LAN_RX_UNDERSIZED);  out[7] = LG(w, LAN_RX_OVERSIZED);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LG(w, LAN_RX64 + 8u * i);
	return 0;
}

/*@ stock2 us thr_set @0x4389c0: any resolver error is returned (no -2 special case); thr[2] -> rx_undersized, thr[3] ->
 * rx_oversized; thr[0]/thr[1] (drop events, CRC errored) are not written. */
int omci_api_ethernet_us_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4])
{
	u8 lan;
	u32 w[PM_LAN_THR_WORDS];
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc != 0)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	LTSET(w, LAN_RX_UNDERSIZED, thr[2]);
	LTSET(w, LAN_RX_OVERSIZED, thr[3]);
	return lan_thr_set(ctx, lan, w);
}

/*@ stock2 us cnt_reset @0x438750 (ME 322 me_shutdown @0x41522c): -2 -> 0; mask EFR_US_RST, curr 1 */
int omci_api_ethernet_us_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND)
		return 0;
	if (rc != 0)
		return rc;
	return lan_counter_reset(ctx, lan, EFR_US_RST);
}

/*@ ============================================================================= 51 Bridge PMHD — CONFIRMED vs 4.5.0
 * stock2 resolver @0x43bcb0 (mapper type 10 = OMCI_MAP_MACBRIDGE, miss -> -1), cnt_get @0x43bd98: BRIDGE_COUNTER_GET
 * {bridge_index, reset_mask = reset, curr} -> the low word of learning_discard (out byte 16); thr_set @0x43be34:
 * BRIDGE_COUNTER_THRESHOLD_GET {index}, then SET {index, threshold u64 = thr0} (the GET's answer is not reused). */
static int bridge_idx(struct omci_ctx *ctx, u16 me_id, u32 *idx)
{
	return omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, me_id, idx) == OMCI_API_SUCCESS ? 0 : OMCI_API_ERROR;
}

int omci_api_mac_bridge_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 *learn_discard)
{
	u32 idx, w[5];
	int rc = bridge_idx(ctx, me_id, &idx);
	if (rc != 0)
		return rc;
	w[0] = idx;
	w[1] = reset ? 1u : 0u;
	w[2] = curr ? 1u : 0u;
	w[3] = 0;
	w[4] = 0;
	rc = omci_api_issue(ctx, PM_IOC_BRIDGE_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*learn_discard = w[4];
	return 0;
}

int omci_api_mac_bridge_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0)
{
	u32 idx, w[3];
	int rc = bridge_idx(ctx, me_id, &idx);
	if (rc != 0)
		return rc;
	w[0] = idx;
	w[1] = 0;
	w[2] = 0;
	rc = omci_api_issue(ctx, PM_IOC_BRIDGE_THRESHOLD_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	w[0] = idx;
	w[1] = 0;
	w[2] = thr0;
	return omci_api_issue(ctx, PM_IOC_BRIDGE_THRESHOLD_SET, w, (u32)sizeof w);
}

/*@ ======================================================================== 52 Bridge port PMHD — CORRECTED vs 4.5.0
 * stock2 cnt_get @0x43d3e0: mapper type 1 (bridge port), BRIDGE_PORT_COUNTER_GET {index, reset ? 255 : 0, curr} (52 B);
 * forwarded = ebp_good, received = ibp_good, received+discarded = ibp_discard, delay exceeded = 0 (@0x43d466-0x43d48c). */
int omci_api_mac_bridge_port_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *fwd, u64 *delay,
					   u64 *recv, u64 *recv_discard)
{
	u32 idx, w[13];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	memset(w, 0, sizeof w);
	w[0] = idx;
	w[1] = reset ? 255u : 0u;
	w[2] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_BP_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*recv = get64(w, 3u + BPC_IBP_GOOD / 4u);
	*recv_discard = get64(w, 3u + BPC_IBP_DISCARD / 4u);
	*fwd = get64(w, 3u + BPC_EBP_GOOD / 4u);
	*delay = 0;
	return 0;
}

/* the bridge port's totals (omcid_pm.h). Ours, not stock2's: the Service Map's multicast evidence
 * (omcid_svc.c) reads it — the totals, not the PM interval counter above, so an ME 52's 15-minute intervals are untouched */ /*@ TASKS #727 (W1136) */
int omci_api_mac_bridge_port_total_get(struct omci_ctx *ctx, u16 me_id, u64 *in_good, u64 *in_discard)
{
	u32 idx, w[11];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	memset(w, 0, sizeof w);
	w[0] = idx;
	rc = omci_api_issue(ctx, PM_IOC_BP_TOTAL_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*in_good = get64(w, 1u + BPC_IBP_GOOD / 4u);
	*in_discard = get64(w, 1u + BPC_IBP_DISCARD / 4u);
	return 0;
}

/*@ stock2 @0x43d4ac (7.5.1-only name): the PPTP UNI's LAN rx_oversized_frames, LAN_COUNTER_GET {lan, reset ? 8 : 0, curr} */
int omci_api_mac_bridge_port_eth_pmhd_mtu_exceeded_discard_cnt_get(struct omci_ctx *ctx, u16 pptp_me_id, bool curr,
								    bool reset, u64 *cnt)
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, pptp_me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? 8ull : 0u, w);
	if (rc != 0)
		return rc;
	*cnt = LG(w, LAN_RX_OVERSIZED);
	return 0;
}

/*@ ==================================================== 267 GEM port PMHD / 341 GEM port network CTP PMHD (shared body)
 * CORRECTED vs 4.5.0 (stock2 cnt_get @0x43bad4): the 3rd argument is the reset, the 4th curr (its debug string names them
 * the other way round); FIO_GTC_COUNTER_GET {reset ? 0x8000 : 0, curr} is issued first and its answer is not used (kept:
 * faithful ioctl stream), then FIO_GPE_GEM_COUNTER_GET {gpix, reset ? 15 : 0, curr}: tx_frames, rx_frames, rx_bytes,
 * tx_bytes as u64; lost packets is a u32 0. */
int omci_api_gem_port_pmhd_cnt_get(struct omci_ctx *ctx, u32 gpix, bool reset, bool curr, u64 *tx_frames,
				   u64 *rx_frames, u64 *rx_bytes, u64 *tx_bytes, u32 *lost)
{
	u32 g[44], w[11];
	int rc;
	memset(g, 0, sizeof g);
	g[0] = reset ? 0x8000u : 0u;
	g[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	memset(w, 0, sizeof w);
	w[0] = gpix;
	w[1] = reset ? 15u : 0u;
	w[2] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GEM_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	if (lost)
		*lost = 0;
	if (rx_frames)
		*rx_frames = get64(w, 3u + GEM_RX_FRAMES / 4u);
	if (tx_frames)
		*tx_frames = get64(w, 3u + GEM_TX_FRAMES / 4u);
	if (rx_bytes)
		*rx_bytes = get64(w, 3u + GEM_RX_BYTES / 4u);
	if (tx_bytes)
		*tx_bytes = get64(w, 3u + GEM_TX_BYTES / 4u);
	return 0;
}

/*@ CORRECTED vs 4.5.0 (stock2 thr_set @0x43bc00, args A..E): GTC_COUNTER_THRESHOLD_GET, gtc rx_gem_frames_dropped = E,
 * GTC_COUNTER_THRESHOLD_SET; GEM_COUNTER_THRESHOLD_GET {gpix}, then SET {gpix, rx_frames B, rx_bytes C, tx_frames A,
 * tx_bytes D} (every word written, hi 0). */
int omci_api_gem_port_pmhd_thr_set(struct omci_ctx *ctx, u32 gpix, u32 a, u32 b, u32 c, u32 d, u32 e)
{
	u32 g[42], w[9];
	int rc;
	memset(g, 0, sizeof g);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	put64(g, GTC_RX_GEM_DROPPED / 4u, e);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_SET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	memset(w, 0, sizeof w);
	w[0] = gpix;
	rc = omci_api_issue(ctx, PM_IOC_GEM_THRESHOLD_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	w[0] = gpix;
	put64(w, 1u + GEM_RX_FRAMES / 4u, b);
	put64(w, 1u + GEM_RX_BYTES / 4u, c);
	put64(w, 1u + GEM_TX_FRAMES / 4u, a);
	put64(w, 1u + GEM_TX_BYTES / 4u, d);
	return omci_api_issue(ctx, PM_IOC_GEM_THRESHOLD_SET, w, (u32)sizeof w);
}

/*@ stock2 cnt_reset @0x43ba40 (ME 267 me_shutdown @0x418084): GTC_COUNTER_RESET {0x8000, curr 1}, then GEM_COUNTER_RESET
 * {index, 15, curr 1}. OMCID-FIX(gem pmhd reset index): stock2 stores the previous dev_ctl's return value (0) as the GEM port
 * index (`sw v0,32(sp)` @0x43ba98 — it never looks the CTP up), so deleting ANY GEM port PMHD resets GEM port index 0's
 * counters (4.5.0 mapped the CTP, gpon_omci_api-4.5.0 l.157). Ours resets the deleted ME's own gpix — and, when its CTP is
 * gone (OMCID_PM_GPIX_NONE: a Create whose init found no CTP runs this shutdown too), the GTC counters only. */
int omci_api_gem_port_pmhd_cnt_reset(struct omci_ctx *ctx, u32 gpix)
{
	u32 g[2], w[3];
	int rc;
	g[0] = 0x8000u;
	g[1] = 1u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_RESET, g, (u32)sizeof g);
	if (rc != 0 || gpix == OMCID_PM_GPIX_NONE)
		return rc;
	w[0] = gpix;
	w[1] = 15u;
	w[2] = 1u;
	return omci_api_issue(ctx, PM_IOC_GEM_COUNTER_RESET, w, (u32)sizeof w);
}

/*@ ================================================================================ 312 FEC PMHD — CORRECTED vs 4.5.0
 * stock2 cnt_get @0x43acec: FIO_GTC_STATUS_GET first; ds_fec_enable (word 0) == 0 -> all outputs 0, success; else
 * GTC_COUNTER_GET {reset ? 480 : 0, curr} -> the LOW words of fec_error_corr, fec_words_corr, fec_words_uncorr,
 * fec_words_total, and the low 16 bits of fec_seconds. */
int omci_api_fec_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u64 out[4], u16 *fec_seconds)
{
	u32 st[11], g[44];
	int rc;
	(void)me_id;
	memset(st, 0, sizeof st);
	rc = omci_api_issue(ctx, PM_IOC_GTC_STATUS_GET, st, (u32)sizeof st);
	if (rc != 0)
		return rc;
	if (st[0] == 0u) {
		out[0] = out[1] = out[2] = out[3] = 0;
		*fec_seconds = 0;
		return 0;
	}
	memset(g, 0, sizeof g);
	g[0] = reset ? 480u : 0u;
	g[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	/* the full counts: the ME layer narrows them into the 4-byte attributes (omcid_me_pm.c put_cnt: stock2's low 32 bits, or
	 * OMCID_PM_CLAMP's maximum) */
	out[0] = get64(g, 2u + GTC_FEC_ERROR_CORR / 4u);
	out[1] = get64(g, 2u + GTC_FEC_WORDS_CORR / 4u);
	out[2] = get64(g, 2u + GTC_FEC_WORDS_UNCORR / 4u);
	out[3] = get64(g, 2u + GTC_FEC_WORDS_TOTAL / 4u);
	*fec_seconds = (u16)get64(g, 2u + GTC_FEC_SECONDS / 4u);
	return 0;
}

/*@ stock2 thr_set @0x43add4: GTC_COUNTER_THRESHOLD_GET, thr[0..4] -> fec_error_corr, fec_words_corr, fec_words_uncorr,
 * fec_words_total, fec_seconds, GTC_COUNTER_THRESHOLD_SET */
int omci_api_fec_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[5])
{
	u32 g[42];
	int rc;
	(void)me_id;
	memset(g, 0, sizeof g);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	put64(g, GTC_FEC_ERROR_CORR / 4u, thr[0]);
	put64(g, GTC_FEC_WORDS_CORR / 4u, thr[1]);
	put64(g, GTC_FEC_WORDS_UNCORR / 4u, thr[2]);
	put64(g, GTC_FEC_WORDS_TOTAL / 4u, thr[3]);
	put64(g, GTC_FEC_SECONDS / 4u, thr[4]);
	return omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_SET, g, (u32)sizeof g);
}

/*@ ========================================================================= 276 GAL Ethernet PMHD — CORRECTED vs 4.5.0
 * stock2 cnt_get @0x43af14: GTC_COUNTER_GET {reset ? 0x20000 : 0, curr} -> gtc drop; thr_set @0x43afb8: GTC threshold drop. */
int omci_api_gal_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *discarded)
{
	u32 g[44];
	int rc;
	(void)me_id;
	memset(g, 0, sizeof g);
	g[0] = reset ? 0x20000u : 0u;
	g[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	*discarded = get64(g, 2u + GTC_DROP / 4u);
	return 0;
}

int omci_api_gal_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0)
{
	u32 g[42];
	int rc;
	(void)me_id;
	memset(g, 0, sizeof g);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	put64(g, GTC_DROP / 4u, thr0);
	return omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_SET, g, (u32)sizeof g);
}

/*@ ===================================================== 343 Energy consumption PMHD (7.5.1-only, no 4.5.0 body)
 * stock2 @0x436d50: FIO_PSM_COUNTER_GET {reset ? 3 : 0, curr} (32 B) -> u64 @8 (doze), u64 @16 (cyclic sleep) */
int omci_api_energy_consumption_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *doze,
					     u64 *cyclic)
{
	u32 w[8];
	int rc;
	(void)me_id;
	memset(w, 0, sizeof w);
	w[0] = reset ? 3u : 0u;
	w[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_PSM_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*doze = get64(w, 2);
	*cyclic = get64(w, 4);
	return 0;
}

/*@ Synchronize time: omci_api_sync_time (stock2 @0x433464) is the equipment group's (omcid_api_equip.c) — one copy. */

/*@ ============================================ 334/425 Ethernet Extended PMHD: the total counters per parent class
 * (7.5.1-only: omci_api_eth_ext_pmhd_total_cnt_get @0x437f58 dispatches on the parent class + direction to one of twelve
 * helpers @0x437240..0x437f20). out[14] = drop, octets, frames, bc, mc, crc, undersize, oversize, 64, 65-127, 128-255,
 * 256-511, 512-1023, 1024-1518. */
static int tmu_get(struct omci_ctx *ctx, u32 type, u32 index, u32 w[6])
{
	memset(w, 0, 6u * 4u);
	w[0] = type;
	w[1] = index;
	return omci_api_issue(ctx, PM_IOC_TMU_COUNTER_GET, w, 6u * 4u);
}

static int sce_get(struct omci_ctx *ctx, u32 type, u32 index, u32 *counter)
{
	u32 w[3];
	int rc;
	w[0] = type;
	w[1] = index;
	w[2] = 0;
	rc = omci_api_issue(ctx, PM_IOC_SCE_COUNTER_GET, w, (u32)sizeof w);
	if (rc == 0)
		*counter = w[2];
	return rc;
}

static int gem_total_get(struct omci_ctx *ctx, u32 gpix, u32 w[9])
{
	memset(w, 0, 9u * 4u);
	w[0] = gpix;
	return omci_api_issue(ctx, PM_IOC_GEM_TOTAL_COUNTER_GET, w, 9u * 4u);
}

/*@ W1150 (the TV document, omcid_tv.c — ours, not a stock2 call): what a GEM port RECEIVED since the driver loaded — the 64-bit
 * totals of GEM_TOTAL_COUNTER_GET {gpix} (never cleared by a read: port_scoping/LOGGER_COVERAGE_2026-10-01.md §2 `gpegtcg`,
 * class NONE), and the multicast frames a LAN port SENT toward the router — LAN_TOTAL_COUNTER_GET {lan}'s sce tx_egruni_mc
 * (`lantcg`, class MBX: a mailbox read, no clear), the field the extended PMHD's UNI downstream helper reads (ext_uni_ds) */
int omci_api_gem_rx_total_get(struct omci_ctx *ctx, u32 gpix, u64 *frames, u64 *bytes)
{
	u32 w[9];
	int rc = gem_total_get(ctx, gpix & 0xffffu, w);
	if (rc != 0)
		return rc;
	*frames = get64(w, 1u + GEM_RX_FRAMES / 4u);
	*bytes = get64(w, 1u + GEM_RX_BYTES / 4u);
	return 0;
}

/* the frames a GEM port carried both ways since the driver loaded — the same totals, received (from
 * the OLT) and sent (to it): the Service Map's evidence of whether the OLT uses a service the module could not place */ /*@ W1180 (TASKS #754, ours) */
int omci_api_gem_frames_total_get(struct omci_ctx *ctx, u32 gpix, u64 *rx_frames, u64 *tx_frames)
{
	u32 w[9];
	int rc = gem_total_get(ctx, gpix & 0xffffu, w);
	if (rc != 0)
		return rc;
	*rx_frames = get64(w, 1u + GEM_RX_FRAMES / 4u);
	*tx_frames = get64(w, 1u + GEM_TX_FRAMES / 4u);
	return 0;
}

int omci_api_lan_tx_mc_total_get(struct omci_ctx *ctx, u32 lan, u64 *mc)
{
	u32 w[PM_LAN_THR_WORDS];
	int rc = lan_total_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	*mc = LT(w, LAN_SCE_TX_MC);
	return 0;
}

/*@ omci_api_uni2port @0x4333b0: lan < count -> port[lan], else error — the driver's port map (ctx->portmap) through its one
 * reader omci_api_lport2port (the same stock2 function). W906 (#658): until then this group kept its own map, {4, 0 1 2 3},
 * whose setter the daemon never called — a non-identity driver map would have read the wrong port's counters. */
static int uni2port(struct omci_ctx *ctx, u32 lan, u32 *port)
{
	u8 p;
	if (lan > 0xffu || omci_api_lport2port(ctx, (u8)lan, &p) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	*port = p;
	return 0;
}

/* the per-port queue bases (DATA: stock2 .rodata 0x483f6c = {3,2,1,0} ingress, 0x483f7c = {0x80,0x88,0x90,0x98} egress) */
static const u8 uni_us_base[4] = { 3, 2, 1, 0 };
static const u8 uni_ds_base[4] = { 0x80, 0x88, 0x90, 0x98 };
#define PM_LAN_TOTAL_UNAVAILABLE (-6011)   /*@ DATA: `addiu v1,v0,6011; beqz` @0x437420 / @0x4372f4 */

/*@ OMCID_PM_EXT_UNI (omcid_pm.h): a UNI-side extended PM's drop events, broadcast, multicast, CRC errored, undersize and
 * oversize frames are the UNI's own counts (LAN_TOTAL_COUNTER_GET's lan_cnt_val), as 8311's eth_ext_cnt name table has them;
 * octets, frames and the size buckets stay each helper's. dir 1 = upstream (received from the UNI), 2 = downstream */
static void ext_uni_counts(const u32 w[PM_LAN_THR_WORDS], u8 dir, u64 out[14])
{
	if (!(omcid_pm_rules() & OMCID_PM_EXT_UNI))
		return;
	if (dir == 1u) {
		out[0] = LT(w, LAN_RX_BUF_OVF);       /* RxDroppedPkts */
		out[3] = LT(w, LAN_SCE_RX_BC);
		out[4] = LT(w, LAN_SCE_RX_MC);
		out[5] = LT(w, LAN_MAC_FCS);
		out[6] = LT(w, LAN_RX_UNDERSIZED);
		out[7] = LT(w, LAN_RX_OVERSIZED);
		return;
	}
	out[0] = LT(w, LAN_TX_DROP);
	out[3] = LT(w, LAN_SCE_TX_BC);
	out[4] = LT(w, LAN_SCE_TX_MC);
	out[5] = 0;                                   /* (8311's downstream table has no FCS count) */
	out[6] = LT(w, LAN_TX_UNDERSIZED_PRX);
	out[7] = LT(w, LAN_TX1519);                   /* TxOversizeGoodPkts */
}

/*@ UNI upstream (stock2 @0x43737c): drop = TMU {1, base}.dropped[0] + SCE {3, base}.counter; LAN_TOTAL_COUNTER_GET {lan}:
 * octets rx_bytes, frames rx_frames + mac.rx_fcs_err + rx_oversized (64-bit), bc/mc sce.rx_bc/mc, crc fcs, undersize,
 * oversize, 64..1518 rx64..rx1024. */
static int ext_uni_us(struct omci_ctx *ctx, u32 lan, u64 out[14])
{
	u32 port, t[6], sce, w[PM_LAN_THR_WORDS];
	int rc = uni2port(ctx, lan, &port);
	if (rc != 0 || port >= 4u)
		return OMCI_API_ERROR;
	rc = tmu_get(ctx, 1u, uni_us_base[port], t);
	if (rc != 0)
		return rc;
	out[0] = t[2];
	rc = sce_get(ctx, 3u, uni_us_base[port], &sce);
	if (rc != 0)
		return rc;
	out[0] += sce;
	rc = lan_total_get(ctx, lan, w);
	if (rc == PM_LAN_TOTAL_UNAVAILABLE)
		return PM_EXT_UNAVAILABLE;
	if (rc != 0)
		return rc;
	out[1] = LT(w, LAN_RX_BYTES);
	/* OMCID_PM_EXT_UNI: the PRX126's good frames already hold the oversize ones */
	out[2] = LT(w, LAN_RX_FRAMES) + LT(w, LAN_MAC_FCS) +
		 ((omcid_pm_rules() & OMCID_PM_EXT_UNI) ? 0u : LT(w, LAN_RX_OVERSIZED));
	out[3] = LT(w, LAN_SCE_RX_BC);
	out[4] = LT(w, LAN_SCE_RX_MC);
	out[5] = LT(w, LAN_MAC_FCS);
	out[6] = LT(w, LAN_RX_UNDERSIZED);
	out[7] = LT(w, LAN_RX_OVERSIZED);
	ext_uni_counts(w, 1u, out);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LT(w, LAN_RX64 + 8u * i);
	return 0;
}

/*@ UNI downstream (stock2 @0x437254): drop = sum over the 8 egress queues base..base+7 of TMU {0, q}.dropped[0..3];
 * LAN_TOTAL_COUNTER_GET {lan}: octets tx_bytes, frames tx_frames, bc/mc sce.tx_egruni_bc/mc, crc/undersize/oversize 0,
 * 64..1518 tx64..tx1024. */
static int ext_uni_ds(struct omci_ctx *ctx, u32 lan, u64 out[14])
{
	u32 port, t[6], w[PM_LAN_THR_WORDS];
	int rc = uni2port(ctx, lan, &port);
	if (rc != 0 || port >= 4u)
		return OMCI_API_ERROR;
	out[0] = 0;
	for (u32 q = uni_ds_base[port]; q <= uni_ds_base[port] + 7u; q++) {
		rc = tmu_get(ctx, 0u, q, t);
		if (rc != 0)
			return rc;
		out[0] += (u64)t[2] + t[3] + t[4] + t[5];
	}
	rc = lan_total_get(ctx, lan, w);
	if (rc == PM_LAN_TOTAL_UNAVAILABLE)
		return PM_EXT_UNAVAILABLE;
	if (rc != 0)
		return rc;
	out[1] = LT(w, LAN_TX_BYTES);
	out[2] = LT(w, LAN_TX_FRAMES);
	out[3] = LT(w, LAN_SCE_TX_BC);
	out[4] = LT(w, LAN_SCE_TX_MC);
	out[5] = out[6] = out[7] = 0;
	ext_uni_counts(w, 2u, out);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LT(w, LAN_TX64 + 8u * i);
	return 0;
}

/*@ the bridge-port table reads the 46/47 helpers use (DATA: ANI indication @0x44560c = (tp_type & 3) >> 1, local switching
 * @0x444af8 = BP_LOCAL_SWITCHING, both on table 65) */
static int bp_ani(struct omci_ctx *ctx, u32 bp, u8 *ani)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, 32u, &e) != 0)
		return OMCI_API_ERROR;
	*ani = (u8)(gte_get(&e, BP_TP_TYPE) >> 1);
	return 0;
}

static int bp_local_switching(struct omci_ctx *ctx, u32 bp, u8 *ls)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*ls = (u8)gte_get(&e, BP_LOCAL_SWITCHING);
	return 0;
}

/*@ parent 46 MAC bridge configuration data (stock2 DS @0x437794, US @0x437930): the bridge (mapper type 10) -> its 16 flood
 * slots (bit 7 = in use, low 7 bits = bridge-port index; the bridge group's bridge_get, @0x4447ac) -> for every port on the
 * UNI side (ANI indication 0) when downstream, on the ANI side when upstream: frames += SCE {6, bp}.counter. Every other
 * counter is 0. */
static int ext_bridge(struct omci_ctx *ctx, u16 me_id, u8 dir, u64 out[14])
{
	u32 idx, en;
	struct gpe_table_entry e;
	u64 acc = 0;
	if (bridge_idx(ctx, me_id, &idx) != 0)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		u32 bp = gte_bridge_egress_get(&e, i), c;
		u8 ani;
		int rc;
		if (!(en & (1u << i)))
			continue;
		if (bp_ani(ctx, bp, &ani) != 0)
			return OMCI_API_ERROR;
		if ((dir == 2u) != (ani == 0u))
			continue;
		rc = sce_get(ctx, 6u, bp, &c);
		if (rc != 0)
			return rc;
		acc += c;
	}
	memset(out, 0, 14u * sizeof out[0]);
	out[2] = acc;
	return 0;
}

/*@ parent 47 MAC bridge port (stock2 US @0x437b18, DS @0x437d34) */
static int ext_bridge_port(struct omci_ctx *ctx, u16 me_id, u8 dir, u64 out[14])
{
	u32 bp, c, w[PM_LAN_THR_WORDS];
	u8 ani, lan, ls;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (bp_ani(ctx, bp, &ani) != 0)
		return OMCI_API_ERROR;
	if (dir == 1u) {
		if (ani) {   /* an ANI-side port: frames = SCE {6, bp} */
			rc = sce_get(ctx, 6u, bp, &c);
			if (rc != 0)
				return rc;
			out[2] = c;
			return 0;
		}
		rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
		if (rc != 0)
			return rc;
		rc = lan_total_get(ctx, lan, w);
		if (rc != 0)
			return rc;
		if (bp_local_switching(ctx, bp, &ls) != 0)
			return OMCI_API_ERROR;
		if (ls == 0u) {
			out[1] = LT(w, LAN_RX_BYTES);
			out[2] = LT(w, LAN_RX_FRAMES);
		}
		for (u32 i = 0; i < 6u; i++)
			out[8 + i] = LT(w, LAN_RX64 + 8u * i);
		ext_uni_counts(w, 1u, out);
		return 0;
	}
	rc = sce_get(ctx, ani == 0u ? 6u : 5u, bp, &c);
	if (rc != 0)
		return rc;
	out[2] = c;
	if (ani)
		return 0;
	rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc != 0)
		return rc;
	rc = lan_total_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	out[1] = LT(w, LAN_TX_BYTES);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LT(w, LAN_TX64 + 8u * i);
	ext_uni_counts(w, 2u, out);
	return 0;
}

/*@ parent 266 GEM interworking TP (stock2 DS @0x4375c0, US @0x437638): the gpix of mapper type 42 (OUR OMCI_MAP_GEMITP_GPIX,
 * filled by the datapath group's IWTP update) */
static int ext_gem_iwtp(struct omci_ctx *ctx, u16 me_id, u8 dir, u64 out[14])
{
	u32 gpix, c, t[6], w[9];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &gpix) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	gpix &= 0xffffu;
	if (dir != 1u) {   /* downstream: drop = SCE {3, 5}; GEM totals rx */
		rc = sce_get(ctx, 3u, 5u, &c);
		if (rc != 0)
			return rc;
		out[0] = c;
		rc = gem_total_get(ctx, gpix, w);
		if (rc != 0)
			return rc;
		out[1] = get64(w, 1u + GEM_RX_BYTES / 4u);
		out[2] = get64(w, 1u + GEM_RX_FRAMES / 4u);
		return 0;
	}
	{
		/*@ upstream (@0x437664): the GEM port's US table row (table 33) -> its egress queue -> TMU {0, queue}.dropped[0..3].
		 * OMCID-FIX(ext pm us queue): stock2's reader @0x4457e0 turns egress_queue_index (word 0 bits 0..7 — DWARF
		 * gpe_us_gem_port_table) into a boolean (`neg; srl 31` @0x4457fc), so it reads queue 0 or 1 whatever the GEM
		 * port's queue is; ours reads the queue index itself. */
		struct gpe_table_entry e;
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		rc = tmu_get(ctx, 0u, gte_get(&e, 0, 0, 0xffu), t);
		if (rc != 0)
			return rc;
		out[0] = (u64)t[2] + t[3] + t[4] + t[5];
	}
	rc = gem_total_get(ctx, gpix, w);
	if (rc != 0)
		return rc;
	out[1] = get64(w, 1u + GEM_TX_BYTES / 4u);
	out[2] = get64(w, 1u + GEM_TX_FRAMES / 4u);
	return 0;
}

int omci_api_eth_ext_pmhd_total_cnt_get(struct omci_ctx *ctx, u16 parent_class, u16 parent_me, u8 dir, u64 out[14])
{
	u32 lan;
	memset(out, 0, 14u * sizeof out[0]);   /*@ every helper zeroes its 112 B first (e.g. @0x437540) */
	switch (parent_class) {
	case 11:   /*@ PPTP Ethernet UNI: mapper 27 -> lan (US @0x437504, DS @0x437ef8) */
		if (pptp_lan(ctx, parent_me, &lan) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;
		return dir == 1u ? ext_uni_us(ctx, lan, out) : ext_uni_ds(ctx, lan, out);
	case 46:
		return ext_bridge(ctx, parent_me, dir, out);
	case 47:
		return ext_bridge_port(ctx, parent_me, dir, out);
	case 266:
		return ext_gem_iwtp(ctx, parent_me, dir, out);
	case 281:   /*@ multicast GEM IWTP: US @0x437240 = all zero; DS @0x43752c resolves mapper types 22 -> 19, which OUR
		     * framework does not keep (the multicast group) -> fails like stock2 on a mapper miss. TODO (multicast
		     * group): SCE {3, 6} drop, GEM_TOTAL rx bytes/frames, multicast = rx frames. */
		return dir == 1u ? 0 : OMCI_API_ERROR;
	case 329:   /*@ VEIP: mapper type 30 (VEIP -> port, US @0x4374cc / DS @0x437f20 then the UNI helpers) — not kept by OUR
		     * framework yet (VEIP group) -> fails like stock2 on a mapper miss. */
		return OMCI_API_ERROR;
	case 98:    /* HN8145X6N OMCI_ExtendPM_GetStatFromHardWare @0x5a8b0: xDSL, ANI-G PON, private 65297 ... */
	case 162:
	case 263:   /*@ ANI-G PON: the image calls BLL_GMAC_GetPonStat (a 200-byte hardware snapshot); this module has no PON
		     * stat ioctl in its PM API -> report zeros, success (the OLT's counters read 0 rather than fail) */
	case 65297:
		return 0;
	default:
		return -3;   /*@ DATA: `li v0,3; neg` @0x438002 */
	}
}
