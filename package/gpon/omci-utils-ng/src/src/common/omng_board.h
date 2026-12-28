/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_board.h — which BOARD this unit is, for the bring-up, from the board's own evidence (W1178; port_scoping/a4_specs/
 * W1178_g010sa_board.md). ONE fact for every per-board difference our image makes: the bring-up's pins (config_onu boot step P,
 * co_knobs.c), how the boot loader reads env asc0 and the console-off value (omng_board_console_on: config_onu, unit_env, the
 * bring-up's pins step), the goi_defaults values the optic
 * calibration loader reads and whether it runs the legacy V0K_Tref rewrite (optic config_apply, goi_decode, goi_normalise),
 * and where the unit's calibration is kept (config_onu boot step R, goi_decode — W1434 ZA).
 *
 * The rows are sticks.json's `boards` (the table `omng stick_id` reads), compiled by src/stick_id/gen_sticks.py into
 * omng_board_gen.h; a board's `bringup` object holds what differs on it. A board without one — the Source Photonics board of the
 * MA5671A / G-010S-P / FS stick, an unknown one — gets the DEFAULT row: what the image did before W1178, byte for byte. T&W's
 * row: where its calibration lives (cal_*, W1434 ZA), its TX_FAULT pin, the pads its package lacks, its goi values and the
 * DC/DC old-place rule (W1435 Z45).
 *
 * THE EVIDENCE, strongest first (never a model name, a serial's vendor code or any other value a user sets):
 *   1. the sha256 of the whole U-Boot partition (the mtd /proc/mtd names "uboot", else mtd0) is a row's        basis uboot_sha256
 *   2. the partition's bytes contain "U-Boot <one of a row's releases> (" — that U-Boot's own version banner   basis uboot_release
 *   3. (only when the partition cannot be read) the env's `ver` — which U-Boot writes — contains "U-Boot <release> ("
 *                                                                                                              basis env_ver
 * No flash map is evidence: a G-010S-A after g010sa.sh's layout conversion (the MA5671A's 7424k/8192k map) keeps its U-Boot
 * partition byte for byte and its "uboot" row, so it keeps the A's row (W1183: board_test.py's `sys` clause runs this reader on
 * such a unit's /proc/mtd and /dev/mtdN). The release is the row's exact string (W1175 §6.7: "2015.04-lantiq-gpon-1.3…", never a bare "2015.04"). Nothing is cached
 * (omng_board_sys.c reads the partition at each call; no state file). */
#ifndef OMNG_BOARD_H
#define OMNG_BOARD_H

#include "base/base.h"

struct omng_board_pin { const char *name, *pin, *restriction; };       /* an sfp_pins section the board adds */
struct omng_board_goi { const char *section, *key, *value; };          /* a goi_defaults value of the board */
struct omng_board_env { const char *name, *value; };                   /* a boot loader setting the board itself ships */
struct omng_board_row {
	const char *id, *name;
	const char *release[2];              /*@ its U-Boot builds' release strings (W1435 Z45: T&W has two) */
	u32 nrelease;
	const char *sha[4];
	u32 nsha;
	const struct omng_board_pin *pins;   /* the sfp_pins names this board has beyond tx_disable / los (an sfp_pins section of
					      * the same name wins) */
	u32 npins;
	bool asc0_pin_mode;                  /* the bring-up selects mod_onu's ASC0 pad state onu_asc0_pin_cfg_set 1 + asc0 */
	const char *asc0_off;                /* the env asc0 value that turns the console off ("1"; "3" on the G-010S-A) */
	bool asc0_bit0;                      /* this board's U-Boot reads asc0 as a number: the console is on while bit 0 is clear
					      * (omng_board_console_on) */
	const struct omng_board_goi *goi;    /* goi_defaults values of the board: a key goi_config holds still wins */
	u32 ngoi;
	bool goi_legacy_tref;                /* the calibration loader's legacy V0K_Tref 1255 + Tscal_ref rewrite runs */
	bool env_next_active;                /* `config_onu switch` writes next_active too (this U-Boot's select_image reads it) */
	/*@ W1434 ZA: where the board keeps the unit's laser calibration. NULL cal_part = the U-Boot env's goi_config (the
	 * MA5671A's and every board without a row: config_onu boot's step R as recover_goi.sh ran it); else the partition of
	 * that NAME is a record block (src/config_onu/co_goirec.h: a CRC over the block, a file store at cal_store, the file
	 * — a tar.gz whose members sit under cal_dir — at cal_file) of exactly cal_size bytes, read-only */
	const char *cal_part;
	u32 cal_size, cal_store, cal_file;
	const char *cal_dir;
	/*@ W1435 Z45: the SoC pads this board's package does not have (the pad controller registers none of them): an sfp_pins
	 * or board pin naming one is never driven (omng_board_has_pad) */
	u16 no_pads[8];
	u32 nno_pads;
	/*@ W1435 Z45: a calibration's OLD-place APD DC/DC value (temperature_tables.VAPD_offset, _ext_inductivity, _ext_supply,
	 * _efficiency, _current_limit) beats goi_defaults' new-place one (dcdc_apd.*) in the loader's dcdc migration — what this
	 * board's own firmware runs (T&W: its start makes the unit's file the CLI's only goi file) */
	bool goi_dcdc_old_place;
	bool env_a0;
	const struct omng_board_env *stock_env;
	u32 nstock_env;
};

/* the row of the boards the image treats as before (pins from sfp_pins alone, asc0_off "1", no goi values, the rewrite on) */
const struct omng_board_row *omng_board_default(void);
/* a row by id (NULL: none) */
const struct omng_board_row *omng_board_by_id(const char *id);

/* PURE: the board from its evidence. sha: the partition's sha256 (NULL = not read) · part/plen: its bytes (NULL = not read)
 * · ver: the env's `ver` (NULL = absent; read only when part is NULL). Returns the row, or NULL when nothing matches;
 * *basis (may be NULL) = "uboot_sha256" | "uboot_release" | "env_ver" | "none". */
const struct omng_board_row *omng_board_match(const u8 *sha, const u8 *part, u32 plen, const char *ver, const char **basis);

/* SYSTEM: this unit's row — the default row when nothing matches (never NULL). env_ver: the caller's env reader for `ver`
 * (NULL = none; called only when the U-Boot partition is unreadable). *basis as above. */
typedef bool (*omng_board_env_fn)(const char *name, char *out, size_t cap);
const struct omng_board_row *omng_board_get(omng_board_env_fn env_ver, const char **basis);

/*@ PURE — THE serial console rule, the board's boot loader's own, for every reader (the page's state and the switch in config_onu,
 * unit_env's restore, the bring-up's pins step, the boot-loader page's console note). v: env asc0's value (NULL or "" = absent).
 * b NULL = the default row.
 * A row with asc0_bit0 (the G-010S-A, DATA: its U-Boot's board init @0xbf202e84 reads getenv_ulong("asc0", 10, 0) — absent = 0,
 * simple_strtoul's digits, "0x…" hex — and sets the silent boot (GD_FLG_SILENT; console= emptied) exactly when bit 0 is set): the
 * console is on while the number's bit 0 is clear, and the pad mode the bring-up selects is its low two bits (Nokia's pin_cfg.sh
 * 1 + asc0 for 0..3, as before). Every other row (its U-Boot's rule is
 * not decoded): the image's meaning before — on only for exactly "0", the pad mode "1".."3" as written, else 0.
 * omng_board_console: 1 on · 0 off · -1 the row's rule does not read this value (an unset asc0 on a row without asc0_bit0: the
 * boot-loader page then says nothing about the console, as before); omng_board_console_on = (omng_board_console == 1). */
int omng_board_console(const struct omng_board_row *b, const char *v);
bool omng_board_console_on(const struct omng_board_row *b, const char *v);
u32 omng_board_asc0_mode(const struct omng_board_row *b, const char *v);

bool omng_board_stock_env(const struct omng_board_row *b, const char *name, const char *v);

/* PURE: the goi_defaults text a calibration reader uses on board b — def byte for byte, then (when b has goi values) ONE
 * appended block per section holding the board's values: the vendor loader reads goi_defaults' "section.key" with the later
 * line winning (gd.h gd_load), and goi_config after it, so a key the unit's calibration holds still wins. out (cap >= len +
 * 2048) receives it; returns its length, 0 when b adds nothing (read def as it is) or it does not fit. */
u32 omng_board_goi_text(const struct omng_board_row *b, const char *def, u32 len, char *out, u32 cap);

/*@ PURE (W1435 Z45): does board b (NULL = the default row) have SoC pad `pin`? false only for a pad its row lists in no_pads */
bool omng_board_has_pad(const struct omng_board_row *b, u32 pin);

/*@ SYSTEM (W1434 ZA): board b's calibration record — the partition /proc/mtd names b->cal_part, read whole, read-only (open
 * O_RDONLY, pread; never a write, an erase or an ioctl) into buf (cap >= b->cal_size). Returns its length (= b->cal_size), or
 * a negative errno: -ENOENT no such partition (or b has no record: cal_part NULL), -EMSGSIZE the partition is not cal_size
 * bytes, else the open / read error. dev (may be NULL) receives "/dev/mtdN" when the partition was found. */
long omng_board_cal_read(const struct omng_board_row *b, u8 *buf, u32 cap, char *dev, size_t devcap);

#endif
