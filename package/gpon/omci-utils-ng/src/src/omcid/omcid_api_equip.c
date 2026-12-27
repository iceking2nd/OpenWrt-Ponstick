/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_equip.c — the ONU / equipment group's omci_api layer (PURE tier, host + mips; TASKS #375).
 *
 * Every body below was re-derived from stock2's shipped omcid (md5 5a40144b, MIPS16e — mips16_dis.py); the stock2 VA is
 * at each function. The ioctl reaches the device only through omci_api_issue (/dev/onu0) / omci_api_issue_optic
 * (/dev/optic0); the SFP EEPROM through the group hook (omcid_equip.h). Struct bytes are written/read big-endian
 * explicitly (omcid_equip.h "BYTE ORDER").
 *
 * ⭐ NO FLOAT. stock2's ANI-G conversions are soft-float (__floatunsisf, __mulsf3, __extendsfdf2, pow, log10, __fixdfsi —
 * the PLT names resolved from its .rel.plt). omcid stays float-free (TASKS #606, 2026-10-21: float is allowed in omng, but
 * omcid links no soft-float or libm, so a double here would ADD code). Ours reproduce them in integer arithmetic:
 *   - binary32/binary64 roundings are emulated exactly (round-to-nearest-even on the exact integer value, 128-bit);
 *   - pow() of a 1-byte input is a precomputed table (generated from the very same pipeline; the generator is quoted
 *     at the table) — a pow() last-ulp difference between glibc (the generator) and uClibc could move a table entry
 *     only where the double lies on a binary32 rounding boundary (INFERENCE: not observed, not excluded);
 *   - log10 is a 40-fraction-bit integer log2 times 5000*log10(2) (Q40): the result differs from stock2's double
 *     pipeline only where the exact value lies within ~1e-9 of an integer step (truncation boundary).
 */
#include "omcid_equip.h"
#include "omcid_alarm.h"   /* a transmit alarm kept back until its limits are right */
#include "base/base.h"
#include <string.h>

/* ================================================================================ hooks + group state */
static struct omcid_equip_hooks g_hooks;
static u64  g_start_us;      /* the SysUpTime origin (stock2: the timeval omci_init stores at ctx+8/+12) */
static bool g_started;
static u64  g_shown_us;      /* the origin the OLT is shown: moved by a re-registration that stands for a restart */
static bool g_shown_set;     /* true once omcid_equip_restarted() moved g_shown_us (overrides g_uptime_from_boot) */
static bool g_uptime_from_boot;   /* omcid_equip_uptime_from_boot_set */
static bool g_upload_levels;      /* omcid_equip_upload_levels_set */

void omcid_equip_hooks_set(const struct omcid_equip_hooks *h)
{
	if (h) {
		g_hooks = *h;
	} else {
		memset(&g_hooks, 0, sizeof g_hooks);
		g_uptime_from_boot = g_upload_levels = false;
	}
	g_started = g_hooks.clock_us != NULL;
	g_start_us = g_shown_us = g_started ? g_hooks.clock_us(g_hooks.user) : 0;
	g_shown_set = false;
}

void omcid_equip_uptime_from_boot_set(bool on) { g_uptime_from_boot = on; }
void omcid_equip_upload_levels_set(bool on) { g_upload_levels = on; }
bool omcid_equip_upload_levels(void) { return g_upload_levels; }

bool omcid_equip_uptime_us(u64 *us)
{
	if (!g_started)
		return false;
	/* from the clock's own zero (the daemon's clock is CLOCK_MONOTONIC: the boot) when the switch says so, else from the
	 * hooks' setting (the daemon's start) */
	*us = g_hooks.clock_us(g_hooks.user) - (g_uptime_from_boot ? 0u : g_start_us);
	return true;
}

void omcid_equip_restarted(void)
{
	if (g_started) {
		g_shown_us = g_hooks.clock_us(g_hooks.user);
		g_shown_set = true;
	}
}

u32 omcid_equip_sysuptime(void)
{
	if (!g_started)
		return 0u;
	u64 origin = g_shown_set ? g_shown_us : (g_uptime_from_boot ? 0u : g_start_us);
	return (u32)((g_hooks.clock_us(g_hooks.user) - origin) / 10000u);
}

const struct omcid_equip_hooks *omcid_equip_hooks_get(void) { return &g_hooks; }

/* the omci_api ctx fields of stock2 this group owns */
static struct {
	u8  traff_mgmt_opt;   /* the ONU-G traffic management option, as onu_g_update stores it */
	u16 gem_blk_override; /* ONU2-G prio queue scale factor, read by ani_g_update */
	/* the transmit current's alarm limits wait for the laser's slope (omci_api_ani_g_tx_limits_tick) */
	enum { TX_LIMITS_NEW, TX_LIMITS_DUE, TX_LIMITS_WRITTEN, TX_LIMITS_OK } tx_state;   /* NEW: none written since the reset */
	u8 tx_upper, tx_lower, tx_tries, tx_held;
	u64 tx_next_ms;
} g_api;

/* ================================================================================ the ioctl wrappers with explicit BE bytes */
static int issue(struct omci_ctx *ctx, u32 cmd, u8 *buf, u32 size)       { return omci_api_issue(ctx, cmd, buf, size); }
static int issue_optic(struct omci_ctx *ctx, u32 cmd, u8 *buf, u32 size) { return omci_api_issue_optic(ctx, cmd, buf, size); }

/* ================================================================================ SFP EEPROM (stock2 0x406aac / 0x406530)
 * 0x406aac(dev, id, buf, len): buf NULL -> -1; else 0x406530 builds the 644-B payload {count = len (BE16), start = id
 * (BE16)} (sh a2,24 / sh a3,26 at 0x40653a), issues 0xc2845301 on /dev/sfp_eeprom<dev> (0x4064b4) and, on success (r >= 0,
 * `slti v0,0` 0x406544), copies len bytes from payload+4 (0x40654e). Returns the ioctl's result. */
int omci_api_sfp_eeprom_get(u32 dev, u16 offset, u8 *buf, u16 len)
{
	u8 pl[OMCID_SFP_PAYLOAD];
	int rc;
	if (!buf)
		return OMCI_API_ERROR;
	if (!g_hooks.sfp_ioctl || (u32)len > OMCID_SFP_PAYLOAD - 4u)
		return OMCI_API_ERROR;
	memset(pl, 0, sizeof pl);
	set_be16(pl, len);
	set_be16(pl + 2, offset);
	rc = g_hooks.sfp_ioctl(g_hooks.user, dev, OMCID_IOC_SFP_EEPROM_GET, pl, sizeof pl);
	if (rc >= 0)
		memcpy(buf, pl + 4, len);
	return rc;
}

/* ================================================================================ ONU-G (256) */
/* stock2 0x43e410: FIO_GTC_SERIAL_NUMBER_GET (0x40080314, 8 B) on onu_fd; success -> memcpy(sn, buf, 8). me_id unused. */
int omci_api_onu_g_serial_number_get(struct omci_ctx *ctx, u16 me_id, u8 sn[8])
{
	u8 b[8];
	int rc;
	(void)me_id;
	memset(b, 0, sizeof b);
	rc = issue(ctx, OMCID_IOC_GTC_SERIAL_NUMBER_GET, b, sizeof b);
	if (rc == 0)
		memcpy(sn, b, 8);
	return rc;
}

/* stock2 0x43e494: debug print, ctx+5168 = traff_mgmt_opt, return 0 — no driver call (= 4.5.0). create 0x43e4fc = update;
 * destroy 0x43e440 = debug only. */
int omci_api_onu_g_update(struct omci_ctx *ctx, u16 me_id, u8 battery_backup, u8 traff_mgmt_opt)
{
	(void)ctx; (void)me_id; (void)battery_backup;
	g_api.traff_mgmt_opt = traff_mgmt_opt;
	return OMCI_API_SUCCESS;
}

/* ================================================================================ ONU2-G (257) */
/*@ stock2 0x43e7b0 (ctx, me_id, security_mode, cur_conn_mode, prio_queue_scale): ctx+15048 = scale (0x43e808); scale != 0 ->
 * FIO_GPE_CFG_GET (32 B) then gem_blk_len (word 0) = scale, FIO_GPE_CFG_SET (0x43e810-0x43e838). security_mode and
 * cur_conn_mode are printed only. Returns the last ioctl's result (0 when scale == 0). The caller (omcid_onu2_g_update)
 * hands the scale the module runs, never ONU2-G attribute 14 (OMCID-FIX(pq scale own), omcid_equip.h OMCID_PQ_SCALE_OWN). */
int omci_api_onu2_g_update(struct omci_ctx *ctx, u16 me_id, u8 security_mode, u8 cur_conn_mode, u16 prio_queue_scale)
{
	u8 cfg[OMCID_SZ_GPE_CFG];
	int rc;
	(void)me_id; (void)security_mode; (void)cur_conn_mode;
	g_api.gem_blk_override = prio_queue_scale;
	if (!prio_queue_scale)
		return OMCI_API_SUCCESS;
	memset(cfg, 0, sizeof cfg);
	rc = issue(ctx, OMCID_IOC_GPE_CFG_GET, cfg, sizeof cfg);
	if (rc)
		return rc;
	set_be32(cfg, prio_queue_scale);
	return issue(ctx, OMCID_IOC_GPE_CFG_SET, cfg, sizeof cfg);
}

/* stock2 0x43e85c: ctx+15048 = 0, return 0 */
int omci_api_onu2_g_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	g_api.gem_blk_override = 0;
	return OMCI_API_SUCCESS;
}

/* ================================================================================ OLT-G (131) */
/*@ stock2 0x43e370: FIO_GPE_TOD_SYNC_GET (20 B) first — failure returns it (0x43e3cc) — then the struct is overwritten
 * field by field and FIO_GPE_TOD_SYNC_SET (20 B): multiframe_count @0 (a2), tod_seconds @4 (5th arg), tod_extended_seconds
 * @8 (zeh a3), tod_nano_seconds @0xc (6th arg); tod_offset_pico_seconds @0x10 keeps the GET value (0x43e3ce-0x43e3ee).
 * CORRECTED vs 4.5.0: 4.5.0 sends no GET and leaves @0x10 uninitialised (omci_api_olt_g.c). */
int omci_api_olt_g_update(struct omci_ctx *ctx, u16 me_id, u32 multiframe_count, u16 tod_extended_seconds,
			  u32 tod_seconds, u32 tod_nano_seconds)
{
	u8 t[OMCID_SZ_TOD_SYNC];
	int rc;
	(void)me_id;
	memset(t, 0, sizeof t);
	rc = issue(ctx, OMCID_IOC_GPE_TOD_SYNC_GET, t, sizeof t);
	if (rc)
		return rc;
	set_be32(t + 0x0, multiframe_count);
	set_be32(t + 0x4, tod_seconds);
	set_be32(t + 0x8, tod_extended_seconds);
	set_be32(t + 0xc, tod_nano_seconds);
	return issue(ctx, OMCID_IOC_GPE_TOD_SYNC_SET, t, sizeof t);
}

/* ================================================================================ Synchronize time (ONU-G action 24) */
/* stock2 0x433464: NULL ctx -> -1; ctx+15050 = 0; FIO_ONU_SYNC_TIME_SET {interval_enable = 1, interval_supervision_ext = 0}
 * (8 B, onu_fd). Returns the ioctl's result. */
int omci_api_sync_time(struct omci_ctx *ctx)
{
	u8 s[OMCID_SZ_SYNC_TIME];
	if (!ctx)
		return OMCI_API_ERROR;
	/*@ api ctx+15050 (zeroed here by stock2 @0x43346c) is the PM interval counter: omcid_pm_sync_reset zeroes it */
	set_be32(s, 1);
	set_be32(s + 4, 0);
	return issue(ctx, OMCID_IOC_ONU_SYNC_TIME_SET, s, sizeof s);
}

/* ================================================================================ ONU dyn power mgmt control (336) */
/*@ stock2 0x443400 (ctx, me_id, mode, max_sleep, a5, min_aware, min_active_held (u16), ext_hi, ext_lo, a10, a11): a 40-B
 * struct, memset 0; @0 = mode if mode is 1, 2 or 4, else 0 (0x44347e-0x4434aa); @4 max_sleep; @8 a5; @0xc min_aware; @0x10
 * min_active_held; @0x14 ext_hi; @0x18 ext_lo; @0x1c..0x27 stay 0 (a10/a11 are printed only). FIO_PSM_CFG_SET (onu_fd).
 * The ME 336 update passes a5 = a10 = a11 = 0 (0x42717e/0x4271a6/0x4271a8: v0 still holds the 0 of the capability test). */
int omci_api_onu_dyn_pwr_mngmt_ctrl_update(struct omci_ctx *ctx, u16 me_id, u8 mode, u32 max_sleep, u32 arg5,
					   u32 min_aware, u16 min_active_held, u32 ext_hi, u32 ext_lo)
{
	u8 c[OMCID_SZ_PSM_CFG];
	(void)me_id;
	memset(c, 0, sizeof c);
	set_be32(c + 0x00, (mode == 1 || mode == 2 || mode == 4) ? mode : 0u);
	set_be32(c + 0x04, max_sleep);
	set_be32(c + 0x08, arg5);
	set_be32(c + 0x0c, min_aware);
	set_be32(c + 0x10, min_active_held);
	set_be32(c + 0x14, ext_hi);
	set_be32(c + 0x18, ext_lo);
	return issue(ctx, OMCID_IOC_PSM_CFG_SET, c, sizeof c);
}

/* ================================================================================ integer arithmetic: 128-bit, IEEE rounding */
struct u128 { u64 hi, lo; };

static struct u128 mul64(u64 a, u64 b)
{
	u64 al = a & 0xffffffffu, ah = a >> 32, bl = b & 0xffffffffu, bh = b >> 32;
	u64 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
	u64 mid = (ll >> 32) + (lh & 0xffffffffu) + (hl & 0xffffffffu);
	struct u128 r;
	r.lo = (mid << 32) | (ll & 0xffffffffu);
	r.hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
	return r;
}

static u32 bitlen64(u64 v) { u32 n = 0; while (v) { n++; v >>= 1; } return n; }
static u32 bitlen128(struct u128 v) { return v.hi ? 64u + bitlen64(v.hi) : bitlen64(v.lo); }

/* bits [sh-1:0] of v as (rem vs half): -1 below, 0 exactly half, +1 above; sticky = any bit below */
static int rem_cmp(struct u128 v, u32 sh)
{
	u64 hb_lo, hb_hi, rlo, rhi;   /* half = 1 << (sh-1); rem = v & ((1 << sh) - 1) */
	if (sh == 0)
		return -1;
	if (sh - 1 < 64) { hb_lo = 1ull << (sh - 1); hb_hi = 0; } else { hb_lo = 0; hb_hi = 1ull << (sh - 1 - 64); }
	if (sh < 64) { rlo = v.lo & ((1ull << sh) - 1); rhi = 0; }
	else if (sh == 64) { rlo = v.lo; rhi = 0; }
	else { rlo = v.lo; rhi = v.hi & ((1ull << (sh - 64)) - 1); }
	if (rhi != hb_hi)
		return rhi > hb_hi ? 1 : -1;
	if (rlo != hb_lo)
		return rlo > hb_lo ? 1 : -1;
	return 0;
}

static u64 shr128(struct u128 v, u32 sh)
{
	if (sh == 0)
		return v.lo;
	if (sh < 64)
		return (v.lo >> sh) | (v.hi << (64 - sh));
	if (sh < 128)
		return v.hi >> (sh - 64);
	return 0;
}

/* round the exact magnitude v * 2^e (+ a nonzero tail below v when sticky) to `keep` significant bits, round-to-
 * nearest-even (IEEE binary32 keep=24, binary64 keep=53). The result is *m * 2^*eo with *m < 2^keep. v != 0. */
static void round_bits(struct u128 v, s32 e, bool sticky, u32 keep, u64 *m, s32 *eo)
{
	u32 n = bitlen128(v);
	u32 sh;
	u64 r;
	int c;
	if (n <= keep) {
		*m = v.lo;   /* exact (n <= 53 < 64); a sticky tail would only ever round below the kept bits — never reached */
		*eo = e;
		return;
	}
	sh = n - keep;
	r = shr128(v, sh);
	c = rem_cmp(v, sh);
	if (c > 0 || (c == 0 && (sticky || (r & 1u))))
		r++;
	if (r >> keep) {   /* carried into a new bit */
		r >>= 1;
		sh++;
	}
	*m = r;
	*eo = e + (s32)sh;
}

/*@ ---- log10 in integer arithmetic: 5000*log10(m * 2^e) as signed Q40 ----
 * K = 5000*log10(2) in Q40 = 1654929902709531 (DATA: computed from log10(2) to 50 digits, gen_tables in the scratch
 * record of TASKS #375; 5000 = the 10*log10 dB factor x 1/0.002 dB granularity). */
#define OMCID_K5000_LOG10_2_Q40 1654929902709531ull
#define OMCID_Q40 40

/* log2(m), m >= 1, as Q40 */
static u64 log2_q40(u64 m)
{
	u32 e = bitlen64(m) - 1u;
	u64 x = e <= 62 ? m << (62 - e) : m >> 1;   /* the mantissa in [1,2) as Q62 */
	u64 frac = 0;
	for (int i = 0; i < OMCID_Q40; i++) {
		struct u128 sq = mul64(x, x);           /* Q124, in [1,4) */
		x = (sq.hi << 2) | (sq.lo >> 62);       /* back to Q62 (truncated) */
		frac <<= 1;
		if (x >> 63) {                          /* >= 2.0 */
			x >>= 1;
			frac |= 1u;
		}
	}
	return ((u64)e << OMCID_Q40) | frac;
}

/* trunc(5000*log10(m * 2^e) + 500*offset_db) as stock2's __fixdfsi leaves it (toward zero), m >= 1 */
static s32 db5000_trunc(u64 m, s32 e, s32 offset_db)
{
	s64 d = (s64)log2_q40(m) + (s64)e * ((s64)1 << OMCID_Q40);   /* log2 of the value, Q40, signed */
	u64 mag = (u64)(d < 0 ? -d : d);
	struct u128 p = mul64(mag, OMCID_K5000_LOG10_2_Q40);         /* Q80 */
	s64 v = (s64)shr128(p, OMCID_Q40);                           /* Q40 magnitude (floor) */
	if (d < 0)
		v = -v;
	v += (s64)offset_db * 500 * ((s64)1 << OMCID_Q40);
	/*@ the integer log2 truncates (each squaring rounds down), so v sits a few 2^-40 BELOW the exact value: lift it by 2^-28
	 * so an exact integer (a power of ten, e.g. p = 10 * 2^17 -> exactly 5000.0 in stock2's double log10) truncates to
	 * itself. A value within 2^-28 below an integer step is misplaced by one — not seen in the exhaustive host comparison
	 * (TASKS #375 report). */
	v += (s64)1 << (OMCID_Q40 - 28);
	return v >= 0 ? (s32)(v >> OMCID_Q40) : -(s32)((-v) >> OMCID_Q40);
}

/* ================================================================================ the ANI-G conversions (stock2 decode) */
/* 0x4336e0 (api, out, offset_db s16): FIO_BOSA_RX_STATUS_GET; p = meas_power_1490_rssi (@4). p == 0 -> 0x8000 (`li v0,32768;
 * neg`, 0x433738). Else f = (float)p (__floatunsisf) * 2^-17 (0x37000000) -> (double) -> log10 -> *10.0 -> +(double)offset
 * -> *500.0 -> __fixdfsi -> sh (low 16 bits). offset 0 = ANI-G attr 10 (0.002 dB, dBm); 30 = the test result's dBuW. */
u16 omcid_conv_rx_power(u32 meas, s16 offset_db)
{
	struct u128 v = { 0, meas };
	u64 m;
	s32 e;
	if (meas == 0)
		return 0x8000u;
	round_bits(v, 0, false, 24, &m, &e);                  /* (float)p: exact below 2^24 */
	return (u16)db5000_trunc(m, e - 17, offset_db);
}

/*@ 0x436068 (attr 14) / 0x4361c0 (test, +30): FIO_BOSA_TX_STATUS_GET; fs = slope_efficiency(@0xe) * (1/64); I = bias(@4)/256 +
 * modulation(@6)/256 * 0.5 - laser_threshold(@0xc)/256 (all exact in binary32); P = (float)(fs * I); z = (float)((double)P *
 * 0.001 [0x3f50624dd2f1a9fc]); z != 0 -> (s16)__fixdfsi((log10(z) * 10.0 [+ 30.0]) * 500.0), z == 0 -> 0.
 * ⛔ OMCID-FIX(tx level no power): stock2 answers z == 0 with 0 (= 0 dBm, one milliwatt) and z < 0 (laser below threshold,
 * e.g. TX off) with log10 of a negative number: NaN -> __fixdfsi -> a libgcc-dependent 0x7fff.../0 -> 0xffff or 0x0000.
 * Ours answers both with 0x8000 — the floor stock2's own rx sibling (0x433738) uses for "no power". */
u16 omcid_conv_tx_power(u16 slope, u16 bias, u16 mod, u16 laser_thr, s16 offset_db)
{
	static const u64 c_bits = 0x3f50624dd2f1a9fcull;     /* DATA: stock2 literal 0x4361a8 / 0x436308 = 0.001 */
	s64 n = (s64)slope * ((s64)2 * bias + mod - (s64)2 * laser_thr);   /* fs*I = n * 2^-15 exactly */
	u64 cm = (c_bits & ((1ull << 52) - 1)) | (1ull << 52);
	s32 ce = (s32)((c_bits >> 52) & 0x7ff) - 1075;
	struct u128 v;
	u64 m;
	s32 e;
	if (n <= 0)
		return 0x8000u;                                  /*@ OMCID-FIX(tx level no power) */
	v.hi = 0; v.lo = (u64)n;
	round_bits(v, -15, false, 24, &m, &e);              /* P = (float)(fs * I) */
	v = mul64(m, cm);                                    /* (double)P * 0.001, exact product */
	round_bits(v, e + ce, false, 53, &m, &e);           /* binary64 */
	v.hi = 0; v.lo = m;
	round_bits(v, e, false, 24, &m, &e);                /* __truncdfsf2 */
	return (u16)(s16)db5000_trunc(m, e, offset_db);
}

/* 0x435ce2 / 0x435d40: x == 255 -> the stock literal (high: 0xffffa1e8 stored as two halfwords hi 0 / lo 0xa1e8 = 41448;
 * low: 65); else (unsigned)((float)pow(10.0, (double)((float)x / -20.0f)) * 131072.0f). Table: x = 0..254, generated
 * by that pipeline (exact binary32 division, math.pow, binary32 rounding, truncation). */
static const u32 rx_thr_tab[255] = {
	131072u, 116818u, 104114u, 92791u, 82700u, 73707u, 65691u, 58547u,
	52180u, 46506u, 41448u, 36941u, 32923u, 29343u, 26152u, 23308u,
	20773u, 18514u, 16500u, 14706u, 13107u, 11681u, 10411u, 9279u,
	8270u, 7370u, 6569u, 5854u, 5218u, 4650u, 4144u, 3694u,
	3292u, 2934u, 2615u, 2330u, 2077u, 1851u, 1650u, 1470u,
	1310u, 1168u, 1041u, 927u, 827u, 737u, 656u, 585u,
	521u, 465u, 414u, 369u, 329u, 293u, 261u, 233u,
	207u, 185u, 165u, 147u, 131u, 116u, 104u, 92u,
	82u, 73u, 65u, 58u, 52u, 46u, 41u, 36u,
	32u, 29u, 26u, 23u, 20u, 18u, 16u, 14u,
	13u, 11u, 10u, 9u, 8u, 7u, 6u, 5u,
	5u, 4u, 4u, 3u, 3u, 2u, 2u, 2u,
	2u, 1u, 1u, 1u, 1u, 1u, 1u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
	0u, 0u, 0u, 0u, 0u, 0u, 0u,
};
u32 omcid_conv_rx_threshold(u8 x, bool upper)
{
	if (x == 255)
		return upper ? 41448u : 65u;
	return rx_thr_tab[x];
}

/* 0x435dc6-0x435ed0: d = (x == 129) ? literal (upper 0x40b172d5eee19e4a = 4466.8357, lower 0x4068f0d6eeebfc10 =
 * 199.5262) : pow(10.0, ((double)(signed char)x * 0.5) / 10.0) * 1000.0; r = (float)(d / (double)((float)slope *
 * 0.015625f)); out = (u16)__fixunssfsi(r * 256.0f) (sh = low 16 bits; __fixunssfsi saturates at 0xffffffff, slope 0 ->
 * +inf -> 0xffffffff). The double table: index (u8)x, generated by that expression. */
static const u64 tx_thr_tab[256] = {
	0x408f400000000000ull, 0x40918812e5af3d9dull, 0x4093abb39f263d20ull, 0x409612267218fb7cull,
	0x4098c392a10b6611ull, 0x409bc91e1daa4d64ull, 0x409f2d0c9c4b925bull, 0x40a17d7139130dceull,
	0x40a39fc5da59cf95ull, 0x40a604c40f9112e4ull, 0x40a8b48e29793d2full, 0x40abb8448d894682ull,
	0x40af1a24b6967f4cull, 0x40b172d5fef3b9e4ull, 0x40b393df516e1275ull, 0x40b5f769cae07281ull,
	0x40b8a592cd474e5dull, 0x40bba77535410565ull, 0x40bf074847e8ae02ull, 0x40c1684133685cc7ull,
	0x40c3880000000000ull, 0x40c5ea179f1b0d05ull, 0x40c896a086efcc69ull, 0x40cb96b00e9f3a59ull,
	0x40cef477494e3f94ull, 0x40d15db2d28a705full, 0x40d37c27e1af3b79ull, 0x40d5dccd8757d143ull,
	0x40d887b750f04378ull, 0x40db85f51375579cull, 0x40dee1b1b3d78c7aull, 0x40e1532ad875cc11ull,
	0x40e37056f21e0f91ull, 0x40e5cf8b7eb0a85bull, 0x40e878d725c99712ull, 0x40eb75443d988f21ull,
	0x40eecef7809921f4ull, 0x40f148a94148a361ull, 0x40f3648d2cf16cc0ull, 0x40f5c251804273faull,
	0x40f86a0000000000ull, 0x40fb649d86e1d043ull, 0x40febc48a8abbf84ull, 0x41013e2e09238477ull,
	0x410358ca8dd0e7bfull, 0x4105b51f872d0c76ull, 0x41085b31da1b0a54ull, 0x410b5400e92dc594ull,
	0x410ea9a5252c5457ull, 0x411133b92c2956c4ull, 0x41134d0f1066b7cdull, 0x4115a7f58e933f12ull,
	0x41184c6caea59375ull, 0x411b436e5e5cd272ull, 0x411e970cef3bfcdbull, 0x4121294aa67f5974ull,
	0x4123415ab05fb536ull, 0x41259ad3919acc39ull, 0x41283db0782dc7efull, 0x412b32e5e05310fcull,
	0x412e848000000000ull, 0x41311ee2744d2229ull, 0x413335ad696b57b2ull, 0x41358db98b6c6595ull,
	0x41382efd314521afull, 0x413b226768f84f94ull, 0x413e71fe50a1cceaull, 0x4141148091bc9b7cull,
	0x41432a07373bb4b7ull, 0x414580a77733ac75ull, 0x41482052d48065c0ull, 0x414b11f2f2380ed6ull,
	0x414e5f87da4ef852ull, 0x41510a24fafa0388ull, 0x41531e6815857e09ull, 0x4155739d501f2fd2ull,
	0x415811b15c77a284ull, 0x415b018876017f48ull, 0x415e4d1c963939ecull, 0x4160ffcfac33ea9dull,
	0x416312d000000000ull, 0x4165669b11606ab4ull, 0x41680318c3c62d98ull, 0x416af127ee477f02ull,
	0x416e3abc7d966a1aull, 0x4170f580a19b31bcull, 0x4173073ef2652012ull, 0x417559a0b62bc256ull,
	0x4177f489050aa1ebull, 0x417ae0d155009792ull, 0x417e286789a07f2full, 0x4180eb37d7630946ull,
	0x4182fbb4e8715b2eull, 0x41854cae39b8846full, 0x4187e6021ae6dd8bull, 0x418ad084a426fbc6ull,
	0x418e161db3958b24ull, 0x4190e0f549c0ef88ull, 0x4192f031dde3c438ull, 0x41953fc39740e545ull,
	0x4197d78400000000ull, 0x419ac041d5b88560ull, 0x419e03def4b7b8fdull, 0x41a0d6b8f4ecaf61ull,
	0x41a2e4b5ce7e0251ull, 0x41a532e0ca01fe2bull, 0x41a7c90eaefe6817ull, 0x41aab008e3b6b2ebull,
	0x41adf1ab464d4a65ull, 0x41b0cc82d5205ebbull, 0x41b2d940b6044f7dull, 0x41b52605cd3bcb98ull,
	0x41b7baa2228db1f9ull, 0x41ba9fd9c826a58bull, 0x41bddf82a1a094eeull, 0x41c0c252e6985d5cull,
	0x41c2cdd2903d76f7ull, 0x41c519329c312b6aull, 0x41c7ac3e555cb547ull, 0x41ca8fb47d111e96ull,
	0x41cdcd6500000000ull, 0x41d0b8292593535cull, 0x41d2c26b58f2d39eull, 0x41d50c673227db39ull,
	0x41d79de3421d82e5ull, 0x41da7f98fc827db7ull, 0x41ddbb525abe021dull, 0x41e0ae058e522fd3ull,
	0x3f3a1721471fe405ull, 0x3f3d461b6b81b980ull, 0x3f406c4363887513ull, 0x3f426d42cce9b24bull,
	0x3f44acda94717d66ull, 0x3f4732adfee1f751ull, 0x3f4a074ee52cd121ull, 0x3f4d345ad0df45f2ull,
	0x3f50624dd2f1a9fcull, 0x3f52621624456490ull, 0x3f54a050de314dd2ull, 0x3f57249ca3bee782ull,
	0x3f59f7861b7937a3ull, 0x3f5d22a4fa316fadull, 0x3f60585e4c78b079ull, 0x3f6256f0426685a3ull,
	0x3f6493cec2631f1full, 0x3f671693d08e6befull, 0x3f69e7c6e43390b7ull, 0x3f6d10f9e0f0efd9ull,
	0x3f704e74cc73ee83ull, 0x3f724bd1233113f0ull, 0x3f7487543c6a9257ull, 0x3f77089380241edfull,
	0x3f79d811398ddcbfull, 0x3f7cff597e9a7525ull, 0x3f8044914f3c02b5ull, 0x3f8240b8c28b8bb7ull,
	0x3f847ae147ae147bull, 0x3f86fa9bad56bdb4ull, 0x3f89c86515bda146ull, 0x3f8cedc3ccaea163ull,
	0x3f903ab3d12bc2c6ull, 0x3f9235a71c5ee5ccull, 0x3f946e75df96dc96ull, 0x3f96ecac5300270cull,
	0x3f99b8c272fbe6e6ull, 0x3f9cdc38c4b206eaull, 0x3fa030dc4ea03a73ull, 0x3fa22a9c2c9695e8ull,
	0x3fa46211ff90ea24ull, 0x3fa6dec56bfd58ecull, 0x3fa9a9294b8536edull, 0x3faccab8602d2696ull,
	0x3fb0270ac3f8a9f7ull, 0x3fb21f97ef208937ull, 0x3fb455b5a30b0362ull, 0x3fb6d0e6f32e6ea5ull,
	0x3fb999999999999aull, 0x3fbcb94298ac6d21ull, 0x3fc01d3f2d9684d1ull, 0x3fc2149a5fed24d8ull,
	0x3fc44960c576b378ull, 0x3fc6c310e3769f3eull, 0x3fc98a13577c93bcull, 0x3fcca7d767c030d7ull,
	0x3fd0137987dd704bull, 0x3fd209a37aef4452ull, 0x3fd43d136248490full, 0x3fd6b54337bc3b62ull,
	0x3fd97a967f7524b5ull, 0x3fdc9676c6fcaf1full, 0x3fe009b9cf334255ull, 0x3fe1feb33c1c381eull,
	0x3fe430cd74f6d476ull, 0x3fe6a77deae8ab8bull, 0x3fe96b230bcdc432ull, 0x3fec8520affa0a4eull,
	0x3ff0000000000000ull, 0x3ff1f3c99f6bc435ull, 0x3ff4248ef8fc2605ull, 0x3ff699c0f7e86e0eull,
	0x3ff95bb8f6d46055ull, 0x3ffc73d51c54470eull, 0x3fffec982d5bb8acull, 0x4001e8e6a0d81e86ull,
	0x40041857e9d4cc5dull, 0x40068c0c59ab1566ull, 0x40094c583ada5b53ull, 0x400c629405ab4a3bull,
	0x400fd93c1f526de2ull, 0x4011de0a3c5ded73ull, 0x40140c28430012e9ull, 0x40167e600b234626ull,
	0x40193d00d2348994ull, 0x401c515d65a2d66eull, 0x401fc5ebcec13540ull, 0x4021d3346dfc4671ull,
	0x4024000000000000ull, 0x402670bc0746b545ull, 0x40292db2b73b2f86ull, 0x402c403135e28992ull,
	0x402fb2a734897867ull, 0x4031c86531b4ac69ull, 0x4033f3df1c59536eull, 0x40366320490e2628ull,
	0x40391e6de449ff75ull, 0x403c2f0f7015dabdull, 0x403f9f6e4990f227ull, 0x4041bd9c838b0e67ull,
	0x4043e7c5939384adull, 0x4046558ccb7568d0ull, 0x40490f3253c017a0ull, 0x404c1df80dec17afull,
	0x404f8c4106c1abfcull, 0x4051b2da5f85c605ull, 0x4053dbb36138c148ull, 0x40564801897b580aull,
	0x4059000000000000ull, 0x405c0ceb09186296ull, 0x405f791f6509fb66ull, 0x4061a81ec1ad95fdull,
	0x4063cfa880d5eb40ull, 0x40663a7e7e21d784ull, 0x4068f0d6e36fa84aull, 0x406bfbe85b51afb0ull,
	0x406f66095d5c7f54ull, 0x40719d69a60da8b6ull, 0x4073c3a4edfa9759ull, 0x40762d03a46dd201ull,
	0x4078e1b6f87865d6ull, 0x407beaeffe52c306ull, 0x407f52fee8b01d88ull, 0x408192bb08b38ecdull,
	0x4083b7a8a4390b7dull, 0x40861f90f7673785ull, 0x4088d2a03986f19bull, 0x408bda01ebda2e0dull,
};

/* (u128 << 64) / d, d != 0, with the remainder's nonzero-ness */
static struct u128 div128_by32(u64 hi, u32 d, bool *sticky)
{
	u32 limb[4] = { (u32)(hi >> 32), (u32)hi, 0, 0 };   /* most significant first; the numerator is hi * 2^64 */
	u32 q[4];
	u64 r = 0;
	struct u128 out;
	for (int i = 0; i < 4; i++) {
		u64 cur = (r << 32) | limb[i];
		q[i] = (u32)(cur / d);
		r = cur % d;
	}
	*sticky = r != 0;
	out.hi = ((u64)q[0] << 32) | q[1];
	out.lo = ((u64)q[2] << 32) | q[3];
	return out;
}

u16 omcid_conv_tx_threshold(u8 x, u16 slope, bool upper)
{
	u64 b = x == 129 ? (upper ? 0x40b172d5eee19e4aull : 0x4068f0d6eeebfc10ull) : tx_thr_tab[x];
	u64 tm = (b & ((1ull << 52) - 1)) | (1ull << 52);
	s32 te = (s32)((b >> 52) & 0x7ff) - 1075;
	struct u128 q;
	bool sticky;
	u64 m;
	s32 e;
	if (!slope)
		return 0xffffu;
	/* d / (slope / 64) = tm * 2^te * 64 / slope = ((tm << 64) / slope) * 2^(te + 6 - 64) */
	q = div128_by32(tm, slope, &sticky);
	round_bits(q, te + 6 - 64, sticky, 53, &m, &e);     /* the double quotient */
	q.hi = 0; q.lo = m;
	round_bits(q, e, false, 24, &m, &e);                /* __truncdfsf2 */
	e += 8;                                             /* * 256.0f (exact) */
	if (e >= 0) {
		if (bitlen64(m) + (u32)e > 32)
			return 0xffffu;                            /* saturated 0xffffffff, low half */
		return (u16)(m << e);
	}
	return (u16)(-e >= 64 ? 0 : m >> -e);
}

/* 0x4363fc: t == 0xffff -> -128 (0xff80); else (s16)((t - 273) << 8) — kelvin to 1/256 degC */
u16 omcid_conv_temperature(u16 t)
{
	if (t == 0xffffu)
		return 0xff80u;
	return (u16)(((u32)t - 273u) << 8);
}

/* 0x43647e: ((50 * v + 10) >> 14) — mult/mflo is 32-bit, so 50*v wraps exactly as stock2's does */
u16 omcid_conv_voltage(u32 v)
{
	return (u16)((u32)(50u * v + 10u) >> 14);
}

/* 0x436376: v = bias * 500 >> 8 (2 uA units); v >= 65535 -> 0xffff */
u16 omcid_conv_bias(u16 bias)
{
	u32 v = ((u32)bias * 500u) >> 8;
	return v < 65535u ? (u16)v : 0xffffu;
}

/* ================================================================================ ANI-G (263) */
/* what the driver answers for the laser's slope (and its threshold current) until it has measured the laser's temperature */
#define SLOPE_NOT_KNOWN 0xffffu
#define TX_LIMITS_LOOK_MS 2500u        /* the driver has compared the current with new limits by then (it does every second) */

/* the transmit current's two alarm limits, into a transmitter configuration as read; without a slope the widest there are: no current
 * is above or below them, so no alarm is raised for a limit that says nothing about this laser */
static void tx_limits_put(u8 *txc, u16 slope)
{
	bool known = slope != SLOPE_NOT_KNOWN;
	set_be16(txc + 0x1e, known ? omcid_conv_tx_threshold(g_api.tx_upper, slope, true) : 0xffffu);
	set_be16(txc + 0x20, known ? omcid_conv_tx_threshold(g_api.tx_lower, slope, false) : 0u);
}

int omci_api_ani_g_update(struct omci_ctx *ctx, u16 me_id, u16 gem_block_len, u8 sf_thr, u8 sd_thr,
			  u8 lower_optical_thr, u8 upper_optical_thr, u8 lower_tx_thr, u8 upper_tx_thr)
{
	u8 gtc[OMCID_SZ_GTC_CFG], gtc_bak[OMCID_SZ_GTC_CFG];
	u8 gpe[OMCID_SZ_GPE_CFG], gpe_bak[OMCID_SZ_GPE_CFG];
	u8 txc[OMCID_SZ_BOSA_TX_CFG], rxc[OMCID_SZ_BOSA_RX_CFG], txs[OMCID_SZ_BOSA_TX_STATUS];
	u16 slope;
	int rc;
	(void)me_id;
	memset(gtc, 0, sizeof gtc);
	rc = issue(ctx, OMCID_IOC_GTC_CFG_GET, gtc, sizeof gtc);
	if (rc)
		return rc;
	memcpy(gtc_bak, gtc, sizeof gtc);
	set_be32(gtc + 4, sf_thr);
	set_be32(gtc + 8, sd_thr);
	rc = issue(ctx, OMCID_IOC_GTC_CFG_SET, gtc, sizeof gtc);
	if (rc)
		return rc;
	memset(gpe, 0, sizeof gpe);
	rc = issue(ctx, OMCID_IOC_GPE_CFG_GET, gpe, sizeof gpe);
	if (rc) {
		(void)issue(ctx, OMCID_IOC_GTC_CFG_SET, gtc_bak, sizeof gtc_bak);   /*@ OMCID-FIX(ani-g gpe restore) */
		return rc;
	}
	memcpy(gpe_bak, gpe, sizeof gpe);
	set_be32(gpe, g_api.gem_blk_override ? g_api.gem_blk_override : gem_block_len);
	rc = issue(ctx, OMCID_IOC_GPE_CFG_SET, gpe, sizeof gpe);
	if (rc) {
		(void)issue(ctx, OMCID_IOC_GTC_CFG_SET, gtc_bak, sizeof gtc_bak);
		(void)issue(ctx, OMCID_IOC_GPE_CFG_SET, gpe_bak, sizeof gpe_bak);
		return rc;
	}
	memset(txc, 0, sizeof txc);
	rc = issue_optic(ctx, OMCID_IOC_BOSA_TX_CFG_GET, txc, sizeof txc);
	if (rc)
		return rc;
	memset(rxc, 0, sizeof rxc);
	rc = issue_optic(ctx, OMCID_IOC_BOSA_RX_CFG_GET, rxc, sizeof rxc);
	if (rc)
		return rc;
	set_be32(rxc + 0x0e, omcid_conv_rx_threshold(upper_optical_thr, true));
	set_be32(rxc + 0x12, omcid_conv_rx_threshold(lower_optical_thr, false));
	rc = issue_optic(ctx, OMCID_IOC_BOSA_RX_CFG_SET, rxc, sizeof rxc);
	if (rc)
		return rc;
	memset(txs, 0, sizeof txs);
	rc = issue_optic(ctx, OMCID_IOC_BOSA_TX_STATUS_GET, txs, sizeof txs);
	if (rc)
		return rc;
	slope = get_be16(txs + 0x0e);
	g_api.tx_upper = upper_tx_thr;
	g_api.tx_lower = lower_tx_thr;
	if (slope == SLOPE_NOT_KNOWN)
		g_api.tx_state = TX_LIMITS_DUE;
	else if (g_api.tx_state != TX_LIMITS_OK)
		g_api.tx_state = TX_LIMITS_WRITTEN;
	g_api.tx_tries = 0;
	g_api.tx_next_ms = 0;
	tx_limits_put(txc, slope);
	return issue_optic(ctx, OMCID_IOC_BOSA_TX_CFG_SET, txc, sizeof txc);
}

/* The limits omci_api_ani_g_update could not work out: asked for every 100 ms, after five seconds once a second (a laser whose
 * temperature never becomes known), written once. Until then, and until the driver has looked at the current with them (it does once a
 * second), an alarm it raises is kept back: one that a look with the right limits takes away never reaches the OLT, one that still
 * stands is passed on. Returns when to call again, 0 = nothing is due. */
u64 omci_api_ani_g_tx_limits_tick(struct omci_ctx *ctx, u64 now_ms)
{
	u8 txc[OMCID_SZ_BOSA_TX_CFG], txs[OMCID_SZ_BOSA_TX_STATUS];
	if (g_api.tx_state == TX_LIMITS_OK || g_api.tx_state == TX_LIMITS_NEW)
		return 0;
	if (now_ms < g_api.tx_next_ms)
		return g_api.tx_next_ms;
	if (g_api.tx_state == TX_LIMITS_WRITTEN) {
		if (!g_api.tx_next_ms)
			return g_api.tx_next_ms = now_ms + TX_LIMITS_LOOK_MS;
		g_api.tx_state = TX_LIMITS_OK;
		for (u32 code = 8; code <= 9; code++)
			if (g_api.tx_held & 1u << (code - 8))
				(void)omcid_alarm_set_by_id(ctx, 263, OMCID_ANIG_INSTANCE, code == 8 ? 5 : 4, true);
		g_api.tx_held = 0;
		return 0;
	}
	if (g_api.tx_tries < 50)
		g_api.tx_tries++;
	g_api.tx_next_ms = now_ms + (g_api.tx_tries < 50 ? 100 : 1000);
	memset(txs, 0, sizeof txs);
	memset(txc, 0, sizeof txc);
	if (issue_optic(ctx, OMCID_IOC_BOSA_TX_STATUS_GET, txs, sizeof txs) != 0 || get_be16(txs + 0x0e) == SLOPE_NOT_KNOWN ||
	    issue_optic(ctx, OMCID_IOC_BOSA_TX_CFG_GET, txc, sizeof txc) != 0)
		return g_api.tx_next_ms;
	tx_limits_put(txc, get_be16(txs + 0x0e));
	if (issue_optic(ctx, OMCID_IOC_BOSA_TX_CFG_SET, txc, sizeof txc) != 0)
		return g_api.tx_next_ms;
	g_api.tx_state = TX_LIMITS_WRITTEN;
	return g_api.tx_next_ms = now_ms + TX_LIMITS_LOOK_MS;
}

/* the driver's alarm 8 / 9 (transmit current above / below its limit): true = kept back, see above */
bool omci_api_ani_g_tx_alarm_held(u32 code, bool active)
{
	u8 bit = (u8)(1u << (code - 8));
	if (!active || g_api.tx_state == TX_LIMITS_OK || g_api.tx_state == TX_LIMITS_NEW) {
		g_api.tx_held &= (u8)~bit;
		return false;
	}
	g_api.tx_held |= bit;
	return true;
}

/* *v = 1, return 0 (no driver call) */
int omci_api_ani_g_sr_indication_get(struct omci_ctx *ctx, u16 me_id, u8 *v)
{
	(void)ctx; (void)me_id;
	*v = 1;
	return OMCI_API_SUCCESS;
}

/*@ 0x435f70: FIO_GTC_STATUS_GET (44 B, onu_fd); success -> *v = (u16)onu_response_time (@0x24, `sh` of the word) */
int omci_api_ani_g_response_time_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{
	u8 s[OMCID_SZ_GTC_STATUS];
	int rc;
	(void)me_id;
	memset(s, 0, sizeof s);
	rc = issue(ctx, OMCID_IOC_GTC_STATUS_GET, s, sizeof s);
	if (rc == 0)
		*v = (u16)get_be32(s + 0x24);
	return rc;
}

/*@ W1443 EA2 (ours): the ONU-ID the unit is ranged with — FIO_GTC_STATUS_GET (the read above) word @0x1c, onu_id (our mod_onu
 * gtc_ll_status_get: downstr_gtc_id) — for the default allocation's T-CONT (omcid_present.c) */
int omci_api_onu_id_get(struct omci_ctx *ctx, u32 *v)
{
	u8 s[OMCID_SZ_GTC_STATUS];
	int rc;
	memset(s, 0, sizeof s);
	rc = issue(ctx, OMCID_IOC_GTC_STATUS_GET, s, sizeof s);
	if (rc == 0)
		*v = get_be32(s + 0x1c);
	return rc;
}

static int rx_power_get(struct omci_ctx *ctx, u16 *v, s16 offset_db)   /* 0x4336e0: error -> *v untouched */
{
	u8 s[OMCID_SZ_BOSA_RX_STATUS];
	int rc;
	memset(s, 0, sizeof s);
	rc = issue_optic(ctx, OMCID_IOC_BOSA_RX_STATUS_GET, s, sizeof s);
	if (rc == 0)
		*v = omcid_conv_rx_power(get_be32(s + 4), offset_db);
	return rc;
}

static int tx_power_get(struct omci_ctx *ctx, u16 *v, s16 offset_db)   /* 0x436068 / 0x4361c0: error -> *v untouched */
{
	u8 s[OMCID_SZ_BOSA_TX_STATUS];
	int rc;
	memset(s, 0, sizeof s);
	rc = issue_optic(ctx, OMCID_IOC_BOSA_TX_STATUS_GET, s, sizeof s);
	if (rc == 0)
		*v = omcid_conv_tx_power(get_be16(s + 0x0e), get_be16(s + 0x04), get_be16(s + 0x06),
					 get_be16(s + 0x0c), offset_db);
	return rc;
}

/* 0x436048 = 0x4336e0(api, v, 0) */
int omci_api_ani_g_optical_signal_level_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{ (void)me_id; return rx_power_get(ctx, v, 0); }
/* 0x436068 */
int omci_api_ani_g_tx_optical_level_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{ (void)me_id; return tx_power_get(ctx, v, 0); }
/* 0x436058 = 0x4336e0(api, v, 30) */
int omci_api_ani_g_test_rx_power_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{ (void)me_id; return rx_power_get(ctx, v, 30); }
/* 0x4361c0: 0x436068's chain with + 30.0 before * 500.0 */
int omci_api_ani_g_test_tx_power_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{ (void)me_id; return tx_power_get(ctx, v, 30); }

/* 0x436328: FIO_BOSA_TX_STATUS_GET; bias_current (@4) -> omcid_conv_bias */
int omci_api_ani_g_test_bias_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{
	u8 s[OMCID_SZ_BOSA_TX_STATUS];
	int rc;
	(void)me_id;
	memset(s, 0, sizeof s);
	rc = issue_optic(ctx, OMCID_IOC_BOSA_TX_STATUS_GET, s, sizeof s);
	if (rc == 0)
		*v = omcid_conv_bias(get_be16(s + 4));
	return rc;
}

/* 0x4363ac: FIO_MM_LASER_TEMPERATURE_GET (2 B) -> omcid_conv_temperature */
int omci_api_ani_g_test_temperature_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{
	u8 s[2];
	int rc;
	(void)me_id;
	memset(s, 0, sizeof s);
	rc = issue_optic(ctx, OMCID_IOC_MM_LASER_TEMPERATURE_GET, s, sizeof s);
	if (rc == 0)
		*v = omcid_conv_temperature(get_be16(s));
	return rc;
}

/* 0x436430: FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET (4 B) -> omcid_conv_voltage; an ioctl error is returned with *v untouched
 * (0x436448 `beqz` -> the conversion path ends `li s0,0`) */
int omci_api_ani_g_test_voltage_get(struct omci_ctx *ctx, u16 me_id, u16 *v)
{
	u8 s[4];
	int rc;
	(void)me_id;
	memset(s, 0, sizeof s);
	rc = issue_optic(ctx, OMCID_IOC_MM_DDMI_ELECTRICAL_VOLTAGE_GET, s, sizeof s);
	if (rc == 0)
		*v = omcid_conv_voltage(get_be32(s));
	return rc;
}

/* ================================================================================ group state accessors */
u8 omcid_equip_api_traff_mgmt_opt(void) { return g_api.traff_mgmt_opt; }
u16 omcid_equip_api_gem_blk_override(void) { return g_api.gem_blk_override; }

void omcid_equip_api_reset(void)
{
	memset(&g_api, 0, sizeof g_api);
}
