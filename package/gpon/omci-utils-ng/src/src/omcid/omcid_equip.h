/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_equip.h — the ONU / equipment handler group of OUR omcid (TASKS #375): ONU-G(256) + ONU2-G(257) hooks (their
 * me_class tables stay in omcid_me_base.c), ANI-G(263), OLT-G(131), Cardholder(5), Circuit pack(6), ONU power
 * shedding(133), ONU dynamic power management control(336); the self-description MEs 287/288/289 are DECODED here (the
 * ME-type / message-type table contents are built and tested) but not registered — see omcid_me_equip.c's header.
 *
 * Reference behaviour = stock2's shipped omcid (md5 5a40144b); every stock2 VA below is DATA from its disassembly
 * (port_scoping/scripts/mips16_dis.py; the class records via the model JSON's `record`). The ioctl ids are OUR driver's
 * LIVE dispatch ids (r649: src_onu_r649/src/drv_onu_abi751_tables.c GE(), drv_onu_psm.c; mod_optic dispatches on its
 * header FIO_* — drv_optic_bosa.c / drv_optic_mm.c tables), each equal to the literal stock2 loads at the call site.
 *
 * BYTE ORDER: every driver struct this group passes is built and read with EXPLICIT big-endian accessors (omcid_be*),
 * i.e. the bytes the BE MIPS kernel sees. Two of the optic structs are __PACKED__ with unaligned 32-bit members
 * (optic_bosa_rx_config power_threshold_high @0x0e), so a native C struct cannot describe them; the explicit form also
 * makes the host test assert the exact target bytes.
 */
#ifndef OMCID_EQUIP_H
#define OMCID_EQUIP_H

#include "omcid.h"
#include "base/base.h"

/* ================================================================================ ioctl ids (DATA) */
/* /dev/onu0 — r649 GE() rows (the stock2 literal-pool VA where each is loaded) */
#define OMCID_IOC_GTC_CFG_SET           0x803a0301u /* GTC nr 1, IOW 58 B  (gtc_cfg; stock2 0x435f04) */
#define OMCID_IOC_GTC_CFG_GET           0x403a0302u /* GTC nr 2, IOR 58 B  (stock2 0x435f00) */
#define OMCID_IOC_GTC_STATUS_GET        0x402c0304u /* GTC nr 4, IOR 44 B  (gtc_status; stock2 0x435fc8) */
#define OMCID_IOC_GTC_SERIAL_NUMBER_GET 0x40080314u /* GTC nr 20, IOR 8 B  (gtc_serial_num; stock2 0x43e43c) */
#define OMCID_IOC_GPE_TOD_SYNC_SET      0x80140426u /* GPE nr 38, IOW 20 B (gpe_tod_sync; stock2 0x43e40c) */
#define OMCID_IOC_GPE_TOD_SYNC_GET      0x40140428u /* GPE nr 40, IOR 20 B (stock2 0x43e408) */
#define OMCID_IOC_ONU_SYNC_TIME_SET     0x80080109u /* ONU nr 9, IOW 8 B   (onu_sync_time; stock2 0x433494) */
#define OMCID_IOC_PSM_CFG_SET           0x80280800u /* PSM nr 0, IOW 40 B  (drv_onu_psm.c:24; stock2 0x4434e0) */
/* /dev/optic0 — header FIO_* (BOSA magic 207, MM magic 203), sizes = r649 mod_optic DWARF */
#define OMCID_IOC_BOSA_RX_CFG_SET       0x8016cf00u /* optic_bosa_rx_config 22 B (stock2 0x435f20) */
#define OMCID_IOC_BOSA_RX_CFG_GET       0x4016cf01u /* (stock2 0x435f14) */
#define OMCID_IOC_BOSA_TX_CFG_SET       0x8022cf02u /* optic_bosa_tx_config 34 B (stock2 0x435f30) */
#define OMCID_IOC_BOSA_TX_CFG_GET       0x4022cf03u /* (stock2 0x435f10) */
#define OMCID_IOC_BOSA_RX_STATUS_GET    0x4020cf0cu /* optic_bosa_rx_status 32 B (stock2 0x43379c) */
#define OMCID_IOC_BOSA_TX_STATUS_GET    0x4018cf0du /* optic_bosa_tx_status 24 B (stock2 0x436180, 0x4362e4, 0x436398, 0x435f24) */
#define OMCID_IOC_MM_LASER_TEMPERATURE_GET 0x4002cb03u /* optic_temperature 2 B (stock2 0x43641c) */
#define OMCID_IOC_MM_DDMI_ELECTRICAL_VOLTAGE_GET 0x4004cb0au /* optic_voltage_fine 4 B (stock2 0x436498) */
/* /dev/sfp_eeprom<n> (mod_sfp_i2c, our drv_sfp_i2c.c:430 i2c_eeprom_get): payload {u8 count_hi,count_lo; u8 start_hi,
 * start_lo; u8 data[640]} (644 B); stock2 0x406530 builds it, 0x4064b4 opens /dev/sfp_eeprom%d */
#define OMCID_IOC_SFP_EEPROM_GET        0xc2845301u
#define OMCID_SFP_PAYLOAD               644u

/* driver struct sizes (DATA: r649 DWARF, struct_offset.py --dump) */
#define OMCID_SZ_GTC_CFG     58u   /*@ sf_threshold @0x04, sd_threshold @0x08 */
#define OMCID_SZ_GTC_STATUS  44u   /*@ onu_response_time @0x24 */
#define OMCID_SZ_GPE_CFG     32u   /*@ gem_blk_len @0x00 */
#define OMCID_SZ_TOD_SYNC    20u   /*@ multiframe_count@0 tod_seconds@4 tod_extended_seconds@8 tod_nano_seconds@0xc tod_offset_pico_seconds@0x10 */
#define OMCID_SZ_SYNC_TIME    8u   /* interval_enable@0 interval_supervision_ext@4 */
#define OMCID_SZ_PSM_CFG     40u   /* 10 words; word0 = mode (driver: 0/1/2/4 valid, drv_onu_gpe.c psm_cfg_set) */
#define OMCID_SZ_BOSA_RX_CFG 22u   /*@ power_threshold_high @0x0e (u32), power_threshold_low @0x12 (u32) */
#define OMCID_SZ_BOSA_TX_CFG 34u   /*@ current_threshold_high @0x1e (u16), current_threshold_low @0x20 (u16) */
#define OMCID_SZ_BOSA_RX_STATUS 32u /*@ meas_power_1490_rssi @0x04 (u32) */
#define OMCID_SZ_BOSA_TX_STATUS 24u /*@ bias_current@4 modulation_current@6 laser_threshold@0xc slope_efficiency@0xe (u16) */

/* ================================================================================ G.988 message types this group serves
 * ⚠ omcid.h's OMCI_ACT_TEST is 16 — that is G.988's ALARM. Test is 18: stock2's ONU-G and ANI-G records hold their test
 * handlers at actions[18] (ONU-G 0x46ac78+0x588+18*4 = 0x4209d5, ANI-G 0x4534c8+... = 0x410c95). Reported, not edited. */
#define OMCID_MT_TEST          18u
#define OMCID_MT_TEST_RESULT   27u
#define OMCID_TEST_SELF        7u   /* the one test both handlers accept (stock2 0x420a00 / 0x410cc2: content[0] == 7) */

/* ================================================================================ explicit big-endian accessors */

/* ================================================================================ the integration hooks
 * The daemon-side services stock2 reaches through its context function pointers or other devices. All PURE-tier code calls
 * them through this table; a NULL hook is documented per use. The daemon (omcid_main.c, not this group) wires them; the
 * unit test wires recorders. mib_init does NOT clear them: configure BEFORE mib_init (the ONU-G/ONU2-G inits use them). */
#define OMCID_ENV_ABSENT (-16)   /* DATA: stock2 tests `r + 16 == 0` after cfg->uboot_get (0x40a4e2, 0x41f6c6) = "not set" */
/*@ the OLT type's store (TASKS #632 N2.0 (d)): one line "<0|1|2>\n", 0644, replaced atomically and only when the value
 * changes (flash: /etc is the overlay; kept across sysupgrade with /etc/omci-ng). Its readers: /lib/falcon.sh
 * falcon_olt_type_get (onu.sh's gpei at boot), the daemon itself (the compare before a write). */
#define OMCID_OLT_TYPE_PATH "/etc/omci-ng/olt_type"
struct omcid_equip_hooks {
	void *user;
	/* ioctl on /dev/sfp_eeprom<dev> (stock2 0x4064b4 opens it lazily). Return 0 or <0. NULL = no EEPROM in this build:
	 * the init keeps its template value (see onu_g_init / onu2_g_init — stock2 would substitute its default). */
	int (*sfp_ioctl)(void *user, u32 dev, u32 cmd, void *payload, u32 size);
	/*@ U-Boot env READ (stock2 cfg->uboot_get @ctx+1892, omci_init 0x4084bc). get returns 0, OMCID_ENV_ABSENT or another <0.
	 * NULL = every name absent. OMCID-FIX(o7 latch not in the env): stock2's cfg->uboot_set (@ctx+1888, `fw_setenv <name>
	 * <value>` for any name) has NO counterpart — its two callers write OUR files instead (olt_type below, TASKS #632 N2.0;
	 * the O7 latch, estop_set below, TASKS #632 (b)): an OLT session never writes the U-Boot env. */
	int (*env_get)(void *user, const char *name, char *buf, u32 cap);
	/*@ TASKS #632 (b), DECIDED 2026-10-27: the OLT's emergency-stop latch (stock2's ploam_emergency_stop_state @0x4066e4: `fw_setenv
	 * ploam_emergency_stop_state 1|0`) is OUR persisted state — the daemon writes src/common/omng_estop.h OMNG_ESTOP_PATH
	 * ("1\n" / "0\n"), which config_onu boot hands the driver at the next start (gtccs). 0 or <0 (the latch then unchanged, as
	 * stock2's failed write). NULL = the write is skipped (returns 0). */
	int (*estop_set)(void *user, u8 state);
	/*@ OMCID-FIX(olt type not in the env) (TASKS #632 N2.0 (d), DECIDED 2026-10-18): the OLT type the OLT-G handler derives
	 * ("0" / "1" / "2", stock2 0x41f6f0) is OUR persisted state, never the U-Boot env — stock2's olt_type_store 0x41f6a0
	 * reads `fw_printenv olt_type` and runs `fw_setenv olt_type <v>` when it differs. The daemon keeps it in
	 * OMCID_OLT_TYPE_PATH (an overlay file; /lib/falcon.sh reads it first at boot, the env and UCI after it). get returns 0
	 * (buf = the value, NUL-terminated), OMCID_ENV_ABSENT or another <0; set returns 0 or <0. NULL get = absent; NULL set =
	 * the write is skipped (returns 0). env_get is NEVER used for olt_type. */
	int (*olt_type_get)(void *user, char *buf, u32 cap);
	int (*olt_type_set)(void *user, const char *value);
	/*@ monotonic microseconds (ONU2-G SysUpTime; OMCID-FIX(sysuptime)). NULL = SysUpTime reads 0. */
	u64 (*clock_us)(void *user);
	/* a Test was accepted: after delay_ms, the daemon must call omcid_equip_test_result() for (class, instance, tci,
	 * dev_id) and transmit the frame it builds (stock2: a thread that sleeps 1 s then sends — 0x4205a4 / 0x410964). */
	int (*test_defer)(void *user, u32 delay_ms, u16 class_id, u16 instance, u16 tci, u8 dev_id);
	/* reboot the unit after delay_ms (stock2 omci_api 0x432af0: a thread that sleeps then reboots). 0 = scheduled. NULL =
	 * not available -> the Reboot answers PROC_ERR (stock2's answer when 0x432af0 fails). */
	int (*reboot)(void *user, u32 delay_ms);
	/* lock one UNI (stock2 0x43f1a8, the PPTP group's omci_api: map the ME to its LAN port and disable it) — used by the
	 * ONU-G / circuit-pack admin-lock walkers. NULL = no UNI group yet: the lock leg is a successful no-op. */
	int (*uni_lock)(struct omci_ctx *ctx, u16 uni_me_id);
};
void omcid_equip_hooks_set(const struct omcid_equip_hooks *h);   /* copied; NULL clears every hook. A clock_us hook
                                                                  * read here is the SysUpTime origin. */
bool omcid_equip_uptime_us(u64 *us);   /* false: no clock hook */
/* What a PRX300 shows the OLT as its operator's own ONT does (omcid_main.c; the XSR151DK's session: SysUpTime 8670 at
 * 86.7 s after its boot, its optical levels in its MIB upload). Both off by default (stock2's), and hooks_set(NULL) clears both.
 * uptime_from_boot: SysUpTime counts from the clock's zero (the boot) instead of from the hooks' setting (the daemon's start).
 * upload_levels: the MIB upload reads ANI-G's optical signal level and transmit optical level (attributes 10 and 14) as a Get
 * does, instead of stock2's 0 without a driver read (omcid_equip_volatile_read) */
void omcid_equip_uptime_from_boot_set(bool on);
void omcid_equip_upload_levels_set(bool on);
bool omcid_equip_upload_levels(void);
/* ONU2-G SysUpTime, in 10 ms: since the hooks were set, or since the last re-registration that stood for a restart the OLT asked
 * for (its Reboot, its Activate: omcid_equip_restarted). The clock above, which omcid's own records use, never moves back */
void omcid_equip_restarted(void);
u32  omcid_equip_sysuptime(void);
const struct omcid_equip_hooks *omcid_equip_hooks_get(void);
/*@ the OLT type stock2's OLT-G update derives from the OLT's identity (omcid_me_equip.c, update 0x41f6f0 steps 1-2: ALCL ->
 * "0"/"1"/"2" by its version, another named vendor -> "0", four spaces -> nothing), stored through olt_type_get / _set when it
 * differs. vendor_in_write = the write named attribute 1. Callers: the OLT-G update, and the OLT's request the class in force
 * does not take (omcid_olt.c, W1334 part M23) */
struct omcid_olt_id;
void omcid_equip_olt_type(const struct omcid_olt_id *id, bool vendor_in_write);

/* ================================================================================ group state (stock2 context fields) */
/* OMCC version (stock2 ctx+4412 / one-hot ctx+4416, set by omci_init 0x408464 -> 0x408318 from cfg+20; the omci_api copy
 * ctx+15124/15128 by 0x4334a4 with the same mapping). Default 0xA0 = stock2 omcid.sh's OMCC_VERSION_DEFAULT (line 152). */
#define OMCID_OMCC_DEFAULT 0xA0u
u8   omcid_omcc_version_of(u32 v);   /* what omcid_omcc_version_set stores for v, nothing stored */ /*@ W1334 part O6i */
void omcid_omcc_version_set(u8 v);   /*@ stock2 0x408318: 0x80..0x86, 0x96, 0xA0..0xA4, 0xB0..0xB4 known; else 0x82.
				       * 0xA3/0xA4/0xB3/0xB4 take 0xA2's bit 0x200 (OMCID-FIX(omcc a3 and later)); 0x80/0x81
				       * take 0x86's bit 0x040 (OMCID-FIX(omcc 80 and 81)) — the stored version stays the given one */
bool omcid_omcc_known(u32 v);        /* v is one of the versions above (else omcid reports 0x82) */
u8   omcid_omcc_version(void);
/*@ W1462 AO4: THE OMCC VERSION ONU2-G attribute 2 PRESENTS — ONE statement, read by the attribute itself (its init and its Get),
 * the speed-limit unit (td_unit.omcc) and omcid.json (omcc_version.presented): the identity's cell in force (cell >= 0: a layer's —
 * the model's, the family's, the custom profile's, the one learned on the line), else the version the module runs */
u8   omcid_omcc_presented_of(int cell, u8 run);
u8   omcid_omcc_presented(void);   /* the live one: the applied identity's cell, else the version run now */
u32  omcid_omcc_bit(void);           /* the one-hot bit */
bool omcid_omcc_supports(u32 mask);  /* stock2 0x4086a0: (bit & mask) != 0 */
/*@ ONU-G traffic management option as the last ONU-G update left it (stock2 ctx+2028). GEM-CTP reads the option through
 * omcid_traffic_management_opt(ctx) (omcid_qos.h, the MIB's attr 4) — equal once ONU-G's update has run, since attr 4 is
 * read-only to the OLT (merge of the QoS + equipment groups, 2026-10-13: both had defined the same name). */
u8   omcid_onu_g_traff_mgmt_latched(void);
/*@ The priority-queue scale factor the module RUNS (OMCID-FIX(pq scale own), omcid_me_equip.c omcid_onu2_g_update) — the
 * GEM block length omci_api_onu2_g_update hands the driver (FIO_GPE_CFG_SET word 0: mod_onu programs OCTRLG.CFG0.IBS =
 * 2^15 / it, the inverse DBRu block size) and the unit omci_api_priority_queue_update scales every queue threshold by.
 * ONU2-G attribute 14 is what the OLT READS (the template's — the module's own, a model's text or row —, or a value an OLT
 * wrote), never what runs: the engine's queues are written for this unit, as ONU-G attribute 4 is read and the template's
 * traffic management option runs. 48 = attribute 14 of every one of the module's own templates, and the driver's own
 * start value (mod_onu's GPE init: octrlg_config_set(48, 4095)) */
#define OMCID_PQ_SCALE_OWN 48u
/*@ ONU-G attributes 10-12 (logical ONU ID, logical password, credentials status) answered at EVERY OMCC version (default
 * true; OMCID-FIX(onu-g logical at any omcc) in omcid_me_equip.c) — false = stock2's OMCC 0xA1/0xA2 gate. Read by the MIB's
 * valid mask (omcid_mib.c); the MIB upload keeps stock2's gate either way. */
#define OMCID_ONUG_LOGICAL_DEFAULT true   /* the daemon's start value AND omcid_equip_config_reset()'s */
void omcid_onu_g_logical_set(bool on);
bool omcid_onu_g_logical_any_omcc(void);
/* gpon.onu.power_saving in force (omcid_me_equip.c, the one rule of ME 336's update): false = never (the default — the OLT's
 * mode stored and read back, the driver handed mode 0), true = olt (the OLT's mode handed to the driver). The daemon calls
 * omcid_power_saving_apply whenever a configuration comes into force: on a change of the value it tells the driver at once
 * (never: mode 0; olt: the mode an OLT's Set stored, if any), the stored ME 336 values unchanged. omcid_power_saving_set only
 * sets the value (tests); omcid_equip_config_reset() puts back never */
void omcid_power_saving_apply(struct omci_ctx *ctx, struct mib *mib, bool follow_olt);
void omcid_power_saving_set(bool follow_olt);
bool omcid_power_saving_olt(void);
/* the owner's read-out of ONU-G (omcid_cli.c me_read: meg / meadg / me.get / mib.dump): attributes 10 / 11 as the OLT's Get
 * answers them below OMCC 0xA1 (the configured pair, else the env — read now, never stored), so the read-out the validity
 * rule opens (omcid_attr_valid) shows the OLT's value, not the ME's zeros. A no-op for another class. */ /*@ W1135 */
void omcid_onu_g_logical_readout(const struct me *me, u8 *data);
/*@ the ME-derived state back to defaults (the group reset at MIB build): traffic option, reboot-pending, api (W1344: stock2's
 * ctx+2 OLT vendor cache is the OLT-G row itself, omcid_olt.h) */
void omcid_equip_state_reset(void);
/* the configuration back to defaults: hooks cleared, OMCC version 0xA0 (tests; the daemon configures once) */
void omcid_equip_config_reset(void);
/* the omci_api half of the state (omcid_api_equip.c): ctx+5168 / ctx+15048 of stock2's omci_api ctx */
u8   omcid_equip_api_traff_mgmt_opt(void);
u16  omcid_equip_api_gem_blk_override(void);
void omcid_equip_api_reset(void);           /* api state + hooks */

/* ================================================================================ omcid_api_equip.c — the omci_api layer
 * Return 0 or <0 (an ioctl's -errno, or OMCI_API_ERROR). me_id = the OMCI instance. */
int omci_api_sfp_eeprom_get(u32 dev, u16 offset, u8 *buf, u16 len);               /* stock2 0x406aac -> 0x406530 */
int omci_api_onu_g_serial_number_get(struct omci_ctx *ctx, u16 me_id, u8 sn[8]);   /* 0x43e410 */
int omci_api_onu_g_update(struct omci_ctx *ctx, u16 me_id, u8 battery_backup, u8 traff_mgmt_opt); /* 0x43e494 */
int omci_api_onu2_g_update(struct omci_ctx *ctx, u16 me_id, u8 security_mode, u8 cur_conn_mode,
			   u16 prio_queue_scale);                                     /* 0x43e7b0 */
int omci_api_onu2_g_destroy(struct omci_ctx *ctx, u16 me_id);                      /* 0x43e85c */
int omci_api_olt_g_update(struct omci_ctx *ctx, u16 me_id, u32 multiframe_count, u16 tod_extended_seconds,
			  u32 tod_seconds, u32 tod_nano_seconds);                      /* 0x43e370 */
int omci_api_sync_time(struct omci_ctx *ctx);                                       /* 0x433464 */
int omci_api_ani_g_update(struct omci_ctx *ctx, u16 me_id, u16 gem_block_len, u8 sf_thr, u8 sd_thr,
			  u8 lower_optical_thr, u8 upper_optical_thr, u8 lower_tx_thr, u8 upper_tx_thr);
u64 omci_api_ani_g_tx_limits_tick(struct omci_ctx *ctx, u64 now_ms);                 /* (ours) when to call again, 0 = nothing due */
bool omci_api_ani_g_tx_alarm_held(u32 code, bool active);                            /* (ours) the driver's alarm 8 / 9: kept back? */
int omci_api_ani_g_sr_indication_get(struct omci_ctx *ctx, u16 me_id, u8 *v);
int omci_api_ani_g_response_time_get(struct omci_ctx *ctx, u16 me_id, u16 *v);
int omci_api_onu_id_get(struct omci_ctx *ctx, u32 *v);
int omci_api_ani_g_optical_signal_level_get(struct omci_ctx *ctx, u16 me_id, u16 *v);
int omci_api_ani_g_tx_optical_level_get(struct omci_ctx *ctx, u16 me_id, u16 *v);
/* the optical-line-supervision test result values (the ANI-G test thread's) */
int omci_api_ani_g_test_voltage_get(struct omci_ctx *ctx, u16 me_id, u16 *v);       /* 20 mV */
int omci_api_ani_g_test_rx_power_get(struct omci_ctx *ctx, u16 me_id, u16 *v);      /* dBuW, 0.002 dB */
int omci_api_ani_g_test_tx_power_get(struct omci_ctx *ctx, u16 me_id, u16 *v);      /* dBuW, 0.002 dB */
int omci_api_ani_g_test_bias_get(struct omci_ctx *ctx, u16 me_id, u16 *v);          /* 2 uA */
int omci_api_ani_g_test_temperature_get(struct omci_ctx *ctx, u16 me_id, u16 *v);   /* 1/256 degC */
int omci_api_onu_dyn_pwr_mngmt_ctrl_update(struct omci_ctx *ctx, u16 me_id, u8 mode, u32 max_sleep, u32 arg5,
					   u32 min_aware, u16 min_active_held, u32 ext_hi, u32 ext_lo); /* 0x443400 */

/* the pure conversions (exported for the test; DATA formulas in omcid_api_equip.c) */
u16 omcid_conv_rx_power(u32 meas_power_1490_rssi, s16 offset_db);       /* 0x4336e0 */
u16 omcid_conv_tx_power(u16 slope, u16 bias, u16 mod, u16 laser_thr, s16 offset_db); /* 0x436068 / 0x4361c0 */
u32 omcid_conv_rx_threshold(u8 x, bool upper);                           /* 0x435ce2-0x435d96 (255 = default) */
u16 omcid_conv_tx_threshold(u8 x, u16 slope, bool upper);                /* 0x435dc6-0x435ed0 (129 = default) */
u16 omcid_conv_temperature(u16 kelvin);                                   /* 0x4363fc */
u16 omcid_conv_voltage(u32 v);                                            /* 0x43647e */
u16 omcid_conv_bias(u16 bias);                                            /* 0x436376 */

/* ================================================================================ omcid_me_equip.c */
/* ONU-G (256) / ONU2-G (257) hooks — wired into omcid_me_base.c's tables */
void omcid_onu_g_init(struct mib *mib, struct me *me);
/* what an ONU-G (which 0: vendor id, 4 B) / ONU2-G (which 1: equipment id, 20 B) init would present NOW — the
 * same EEPROM read and default as at a MIB build (the reload's drift check: config_onu rewrote the field); false = no
 * EEPROM hook (the unit test) */ /*@ TASKS #620 */
bool omcid_equip_id_now(u32 which, u8 *out);
enum omci_result omcid_onu_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
enum omci_result omcid_onu_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me);
enum omci_result omcid_onu_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu_g_sync_time(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_reboot(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
void omcid_onu2_g_init(struct mib *mib, struct me *me);
void omcid_onu2_g_shutdown(struct mib *mib, struct me *me);
enum omci_result omcid_onu2_g_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
enum omci_result omcid_onu2_g_update(struct omci_ctx *ctx, struct mib *mib, struct me *me);
enum omci_result omcid_onu2_g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_onu2_g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);

/* The volatile attributes (stock2's per-attribute get hooks) read into a copy of the ME's data. upload = the MIB-Upload
 * latch is running (stock2 ctx+1304 = 1, 0x40bcce): ANI-G's optical/tx getters then answer 0 without a driver read
 * (0x410794 / 0x410838). Stock2 never stores a getter's value into me->data. ⚠ OUR mib_copy_latch does not call this yet
 * (reported): until it does, a MIB upload carries the stored value (template / 0) for these attributes. */
enum omci_result omcid_equip_volatile_read(struct omci_ctx *ctx, const struct me *me, u8 *data, u16 mask, bool upload);

/* Build the Test-result frame for an accepted test (ONU-G self test: content {0, 2}; ANI-G optical line supervision:
 * {1,V,V, 3,Rx,Rx, 5,Tx,Tx, 9,B,B, 12,T,T}). ANI-G measures NOW (stock2 measures after its 1 s sleep). Returns the frame
 * length (>0) or <0. */
int omcid_equip_test_result(struct omci_ctx *ctx, u16 class_id, u16 instance, u16 tci, u8 dev_id, u8 *buf, u32 cap);

/* ---- self-description (287/288/289): decoded, table contents built, NOT registered (see omcid_me_equip.c) ---- */
/* ME 287 attr 1 "ME type table": stock2 tbl-copy 0x41f958 emits the 100 class ids of its class table 0x44f670 (u16 BE).
 * Ours: the classes registered in the MIB, in stock2's table order, each once (stock2 lists 157 twice). Returns bytes. */
u32 omcid_selfdesc_me_type_table(struct mib *mib, u8 *buf, u32 cap);
/* ME 287 attr 2 "Message type table": the 22 bytes stock2 0x41f9c4 writes. */
u32 omcid_selfdesc_msg_type_table(u8 *buf, u32 cap);

#endif /* OMCID_EQUIP_H */
