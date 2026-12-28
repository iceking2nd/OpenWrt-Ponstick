/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sid.h — `omng stick_id`: which FALC ON SFP stick is this? (TASKS #640, W847; design port_scoping/STICK_IDENTIFICATION.md §5;
 * the document: STATUS_SCHEMA.md §33; reference rows: sticks.json, compiled into sticks_gen.h by gen_sticks.py).
 *
 * THREE separate verdicts, never merged into one label, plus one safety line:
 *   board   the board family (ODM): the U-Boot partition's sha256 (S1) and U-Boot's flash map, mtdparts= on /proc/cmdline (S2),
 *           against sticks.json `boards`: both match one row = certain · one = likely · neither = unknown · they name two
 *           different rows = conflicting (both shown). W1183: a row's `converted` layout (the G-010S-A layout conversion,
 *           g010sa.sh) — S1 names the row AND the flash map is the conversion's AND the env holds the conversion's values
 *           (exact) = certain, `converted` true; the map alone (or without the env values) stays conflicting
 *   eeprom  a physical EEPROM on the module or the SoC's emulation: mod_sfp_i2c's census of the ROUTER's I2C bus, taken in its init
 *           before the emulation existed (W1291; /proc/driver/sfp_i2c/stats host_a0 / host_a2): 0x50 occupied = chip · free =
 *           emulated · unknown = undecided · no census, or one that could not drive the bus (W1307 F-C1) = not_measured (in
 *           both the emulation LISTENS at that address and decides on the router's own address byte). Never a probe of its
 *           own, never inferred from the maker, the env or a model name
 *   maker   factory history: the FACTORY-class env marks of sticks.json `marks` (key names and their factory values only),
 *           counted per vendor: two or more marks of one vendor and none of another = factory · one = probably · marks of two
 *           vendors = conflicting (all listed, no label) · none = unknown (an FS unit and a board that never ran its maker's
 *           firmware read the same: say so)
 *   safety  collision = on one bank the engine's collision guard saw another device drive SDA while it answered (stats
 *           `contention`) AND two foreign ACKs followed (W1298: one contention alone may be a timing accident); with a census
 *           otherwise ok; else unknown
 *   model   W1169 (TASKS #749): the ONE name to call this unit by — the board's model that fits the EEPROM verdict AND the maker's
 *           vendor (sticks.json models[].vendor), else the only model that fits, else none (the board's name stands); its basis
 *           says which (maker / eeprom). The agent's issue draft and LuCI name the unit by it, and the boot writes it into
 *           /tmp/sysinfo/model (OpenWrt's own place: `ubus call system board`, LuCI's Status) — the device tree's model is the
 *           image's family name, never a board's (W1291)
 * USER-class values (anyone can set them: the nSerial vendor code, the MAC's OUI, the EEPROM text, image names, preboot) are
 * SHOWN in `user_set` and never move a verdict. Only a vendor code or an OUI ever leaves a serial or a MAC (D12/D38).
 *
 * PURE tier (no system call): the host tests build it with ASan/UBSan. Inputs are byte runs the caller read; nothing is kept
 * beyond the caller's buffers. */
#ifndef SID_H
#define SID_H

#include "base/base.h"
#include "str/str.h"
#include "mtd/mtd.h"

#define SID_TOOL    "stick_id"
#define SID_VERSION "omci-utils-ng stick_id 1.1"   /*@ 1.1: eeprom.chip_valid by the identifier alone + eeprom.chip_cc_ok (TASKS #893 b) */

#define SID_MAX_MODELS 4
#define SID_MAX_SHA    4
#define SID_MAX_MAPS   3
#define SID_MAX_PARTS  16
#define SID_MAX_KEYS   4
#define SID_MAX_ENV    512u            /* env entries looked at (a U-Boot env holds ~90) */
#define SID_MAX_ERRS   12u
#define SID_JSON_CAP   (16u << 10)

/* ---- the reference rows (sticks_gen.h fills them) ---- */
struct sid_board_row {
	const char *id, *name, *release;
	const char *models[SID_MAX_MODELS];
	const char *model_eeprom[SID_MAX_MODELS];   /* chip | emulated | unknown (consistent with either) */
	const char *model_vendor[SID_MAX_MODELS];   /* the maker's vendor id (kb.json), NULL = none known */ /*@ W1169 */
	u32 nmodels;
	const char *sha[SID_MAX_SHA];
	u32 nsha;
	u16 maps[SID_MAX_MAPS][SID_MAX_PARTS];   /* partition sizes in KiB, U-Boot's mtdparts order */
	u8 nparts[SID_MAX_MAPS];
	u32 nmaps;
	/* the layout a conversion of this board writes (sticks.json boards[].converted; nconv_parts 0 = none): its flash
	 * map, and the env values (exact) that are that conversion's — read only on a unit whose U-Boot is this row's */ /*@ W1183; S1 */
	u16 conv_map[SID_MAX_PARTS];
	u8 nconv_parts;
	const char *conv_key[SID_MAX_KEYS], *conv_val[SID_MAX_KEYS];
	u32 nconv_env;
	const char *conv_text;
};
enum { SID_MK_KEY_VENDOR, SID_MK_KEY_PREFIX_VERSION, SID_MK_ANY_KEY, SID_MK_KEY_VALUE_PREFIX };
struct sid_mark_row {
	const char *id, *vendor;
	int kind;
	const char *key;                       /* KEY_VENDOR: the key · KEY_PREFIX_VERSION: the key prefix (+ digits) */
	const char *marker;                    /* KEY_PREFIX_VERSION: the text before V<digits>R<digits> in the value ·
						* KEY_VALUE_PREFIX: what the key's value starts with */ /*@ W1169 */
	const char *keys[SID_MAX_KEYS];        /* ANY_KEY */
	u32 nkeys;
	const char *without;                   /* the mark counts only when this key is ABSENT (NULL = no condition) */
	const char *text;
};
struct sid_preboot_row { const char *id, *value; };
struct sid_oui_row { const char *oui, *vendor, *name; };
struct sid_vendor_row { const char *id, *name, *aka; };

/* ---- inputs ---- */
struct sid_kv {                        /* one env entry: name and value, NOT NUL-terminated (lengths) */
	const char *k, *v;
	u32 kl, vl;
};
struct sid_in {
	/* S1: the U-Boot partition, already reduced by the caller (uboot_inspect's core): sha256 of the whole partition */
	bool uboot_read;
	u8 uboot_sha256[32];
	u32 uboot_bytes;
	const char *uboot_release;         /* "2011.12-lantiq-gpon-1.2.24" (NUL-terminated) or NULL */
	const char *uboot_dev;             /* the device read (NUL-terminated) or NULL */
	/* S2 */
	const char *cmdline;               /* /proc/cmdline text (may be NULL) */
	u32 cmdline_len;
	const char *dt_model;              /* /proc/device-tree/model (may be NULL) */
	u32 dt_model_len;
	/* S4: the env */
	bool env_readable;
	const struct sid_kv *env;
	u32 nenv;
	bool env_cut;                      /* more than SID_MAX_ENV entries */
	/* mod_sfp_i2c's view */ /*@ S3; W1291 */
	const char *sfp_stats;             /* /proc/driver/sfp_i2c/stats (may be NULL) */
	u32 sfp_stats_len;
	const u8 *chip_a0;                 /* /proc/driver/sfp_i2c/chip_a0 or Saturn /dev/i2c-0 0x50 A0h (may be NULL) */
	u32 chip_a0_len;
	const u8 *saturn_mfginfo;          /* Saturn mfginfo1 MTD first 256 bytes, fallback when A0h is absent/spoofed */
	u32 saturn_mfginfo_len;
	const char *errs[SID_MAX_ERRS];    /* the caller's error codes (static strings) */
	u32 nerrs;
};

/* ---- the verdicts ---- */
struct sid_mtdpart { u32 size_k; bool rest; };
struct sid_out {
	bool is_prx300;
	bool is_saturn;
	/* board */
	const char *board_verdict;         /* certain | converted_layout | likely | unknown | conflicting */
	int board_row;                     /* the row the verdict names, -1 none */
	int uboot_row, map_row;            /* the row S1 / S2 matched, -1 none */
	bool converted;                    /* S1's row, with the flash map and the env values of that row's conversion
					    * (map_row is then S1's row: the map is its converted layout, never another board's) */ /*@ W1183 */
	bool conv_map;                     /* S2's map is exactly S1's row's converted map (env values or not) */ /*@ TASKS #890 */
	bool uboot_known;                  /* S1 measured (the partition was read) */
	const char *map_source;            /* "uboot" (mtdparts= on the cmdline) | "none" */
	struct sid_mtdpart parts[SID_MAX_PARTS];
	u32 nparts;
	const char *mtdparts;              /* the mtdparts= value (points into cmdline) */
	u32 mtdparts_len;
	const char *model;                 /* the model to call this unit by (a row's models[] entry), NULL none */ /*@ W1169 */
	const char *model_basis;           /* maker (it fits, and its vendor is the maker's) | eeprom (the only fit) | NULL */
	/* eeprom */
	const char *eeprom_verdict;        /* chip | emulated | undecided | not_measured */
	const char *eeprom_basis;          /* census | none */
	const char *census[2];             /* free | occupied | unknown, NULL = no census (0x50, 0x51) */
	s32 chip_valid;                    /* the census's A0h bytes: 1 = module data (the SFF-8472 identifier 03h 04h), 0 = not, -1 none read */
	s32 chip_cc_ok;                    /* the same bytes: 1 = both checksums right (CC_BASE, CC_EXT), 0 = not, -1 none read — its own fact:
	                                    * a chip with module data and a wrong checksum (a write cut short) is still the chip */
	/*@ W1451 EE: what that chip STATES to the router, raw (-1 none read): A0h byte 12 the nominal bit rate (100 MBd units), byte 92
	 * the diagnostic monitoring type (bit 6 = digital diagnostics implemented: an SFF-8472 router reads A2h only then), byte 94
	 * the SFF-8472 compliance (0 = no A2h) — model bytes, no personal one */
	s32 chip_br, chip_diag, chip_compl;
	u32 contention[2];                 /* the engine's collision guard (A0h, A2h) */
	/* safety */
	const char *safety;                /* collision | ok | unknown */
	/* maker */
	const char *maker_verdict;         /* factory | probably | conflicting | unknown */
	const char *maker_vendor;          /* the vendor id of the verdict (factory/probably), else NULL */
	const char *maker_name_override;   /* display name for Saturn makers absent from Falcon SID_VENDORS */
	u32 mark_hit[8];                   /* SID_MARKS index -> 1 when it matched */
	const char *gserial_code;          /* the gSerial vendor code when readable (4 printable alnum), points into a static */
	char gserial_code_buf[5];
	bool gserial_odd;                  /* gSerial present with a readable code that is not the mark's vendor */
	/* user_set (shown, never deciding) */
	char nserial_code[5];              /* "" = absent / unreadable */
	char oui[9];                       /* "XX:XX:XX" or "" */
	const char *preboot_class;         /* a sticks.json preboot id, "other", "absent" */
	int nswlog;                        /* swlog_N keys seen */
	char swlog_version[24];            /* the first matching swlog's source version (V…R…C…S…), "" none */
	/* the EEPROM text from the env's stored A0h image (sfp_a0_low_128; NULL = absent / undecodable) */
	char eeprom_vendor[17], eeprom_pn[17];
	bool eeprom_text;
	/* the six vendor fields the chip presents to the router (A0h of the census's read at 0x50:
	 * vendor 20-35, OUI 37-39, part number 40-55, revision 56-59, serial 68-83, date code 84-91), on a chip board only (eeprom
	 * verdict chip); USER-class like the env's text: shown, never weighed. The serial is personal like the emulated one
	 * (sfp_i2c identity.vendor_sn): the schema classes it so, and the stripper drops it from every report made without consent */ /*@ TASKS #783 (W1312 T3) + #886 */
	char chip_vendor[17], chip_pn[17], chip_oui[17], chip_rev[17], chip_sn[17], chip_date[17];
	bool chip_text;
	const char *errs[SID_MAX_ERRS];
	u32 nerrs;
};

/* record an error code once (static string) */
void sid_error(struct sid_out *o, const char *code);
/* the value of key k (NULL when absent); *vl its length */
const char *sid_env_get(const struct sid_in *in, const char *k, u32 *vl);
/* mtdparts=<id>:<part>,<part>… from a /proc/cmdline text: the partition sizes (KiB; '-' = the rest). Returns the number
 * of partitions (0 = no mtdparts= or unparsable), *val / *vlen the value after "mtdparts=". */
u32 sid_mtdparts(const char *cmdline, u32 len, struct sid_mtdpart *parts, u32 cap, const char **val, u32 *vlen);
/* run the three verdicts and the safety line */
void sid_eval(const struct sid_in *in, struct sid_out *o);

struct sid_cost { u32 cost_ms; s32 pid; u32 uptime_s, updated_s; };
/* the omci-ng/1 document (tool stick_id) */
void sid_render_json(const struct sid_in *in, const struct sid_out *o, const struct sid_cost *c, strbuf *sb);
/* the human summary: DIAGNOSTIC values only (no EEPROM text, no nSerial vendor, no image names) — pon_watch's BUILD section
 * stores it as printed */
void sid_render_text(const struct sid_in *in, const struct sid_out *o, strbuf *sb);

#endif
