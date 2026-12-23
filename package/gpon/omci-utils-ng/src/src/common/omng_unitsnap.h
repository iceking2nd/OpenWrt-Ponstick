/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_unitsnap.h — THE unit snapshot: a copy of this unit's U-Boot environment kept in /etc/omci-ng/unit_env.snapshot, so a
 * configuration backup (`sysupgrade -b`, LuCI's "Generate archive": /etc/omci-ng/ is in keep.d) carries every env-backed setting,
 * and the variable CLASS table every env-wide tool shares (W841, TASKS #639; design port_scoping/omci_utils/
 * DESIGN_FACTORY_RESET_FLASH_TOOLS.md §4.2, §4.3, §5 — W834).
 *
 * WHY. Before W841 a backup held no env value: after a restore the LCT address, the console, the host MAC, the version anchors
 * and every env-only setting stayed as they were (W834 §1.8). The snapshot is what `omng unit_env restore` applies, and what the
 * reset (#637) and the env rebuild (#638) read the unit's own values from.
 *
 * KEPT CURRENT three ways (any of them alone is enough for its case):
 *   · WRITE-THROUGH: omng_env.c calls omng_env_written_hook after every env write that landed; /usr/sbin/omng installs
 *     omng_unitsnap_after_write there for every applet (src/omng/omng.c), so each config_onu / sfp_i2c / unit_env / monitor /
 *     ocal write refreshes the file (the monitor's and ocal's since W1363). The hook runs under the env lock with the image just
 *     written; it never reads the flash door (the chip line of the file is kept as it is);
 *   · AT BOOT: /etc/init.d/unit_env runs `omng unit_env snapshot` (the chip line verified, a write only when the text changed —
 *     the writers outside omng: platform.sh's max_kernel_size, omcid and goi_store_uboot.sh are fw_setenv spawns);
 *   · BEFORE EVERY BACKUP: /lib/upgrade/unit_env.sh puts the same command in sysupgrade's sysupgrade_init_conffiles hooks.
 *
 * FORMAT (text, uboot-envtools' `fw_setenv -s` script form after a '#' header, which that tool skips):
 *     # omng unit_env snapshot 1
 *     # image r658                                  PETERPON_REVISION of the image that wrote it (absent: "?")
 *     # chip 128 <salt: 32 hex> <hash: 64 hex>      sha256(salt ‖ the flash part's factory unique ID) — or "# chip none"
 *     # vars N                                      the body's line count
 *     # sha256 <64 hex>                             of the body's bytes
 *     <name> <value>\n ...                          sorted by name (byte order), one per variable
 * Every variable is in the body except the UE_RUNTIME class (counters and runtime state that change by themselves — keeping
 * them would rewrite the file at every boot) and a name or value the line form cannot carry (a value with '\n', a name with a
 * blank, '=', '#' first, or a control byte): those are named in "# skipped <name>" lines. NO TIMESTAMP: the text changes only
 * when a value does, so compare-first writes the overlay only on a real change.
 * ⛔ D12 / D38: the file holds credentials and this unit's calibration in clear — it is the owner's own data inside the unit and
 *    in the owner's own backup (like /etc/config/gpon and /etc/config/goi_config there). It is mode 0600 and never part of a
 *    logger export (pon_watch collects no /etc/omci-ng/unit_env.snapshot). The chip ID itself is never stored: only its salted
 *    hash (a backup is a file people pass around).
 *
 * PURE part (host-tested: the class table, build, parse, the chip hash); SYS part (MIPS) below the #if. */
#ifndef OMNG_UNITSNAP_H
#define OMNG_UNITSNAP_H

#include "base/base.h"
#include "str/str.h"

#define OMNG_UNITSNAP_PATH "/etc/omci-ng/unit_env.snapshot"
#define UE_SNAP_MAGIC "# omng unit_env snapshot 1"
#define UE_SNAP_MAX (96u * 1024)        /* the env's data area is < 64 KiB; + the header and a blank per line */
#define UE_SNAP_VARS_MAX 512u           /* a module's environment holds about 80 */
#define UE_SNAP_KEPT_MAX 3u
#define UE_SALT_LEN 16u

/*@ ---------------------------------------------------------------------------------------------- the variable classes
 * W834 §1.3's inventory, one class per name (exact, case-sensitive). The action each class gets is decided by the verb that
 * reads the table (unit_env restore: src/unit_env/ue.h UE_RESTORE_RULES; the reset and the env rebuild will add their own
 * rows). A name not in the table is UE_C_UNKNOWN: kept and listed, never written by a restore. */
enum ue_class {
	UE_C_UNKNOWN = 0,
	UE_C_BOOT,        /* boot control and slot state: the running boot proves them — never restored */
	UE_C_UBOOT_INFO,  /* U-Boot's maintenance scripts and info: never restored */
	UE_C_UBOOT_USER,  /* the U-Boot page's user rows: bootdelay, baudrate, the user tokens of flashargs / addmisc */
	UE_C_FACTORY,     /* this unit's factory data (calibration, MAC, EEPROM A0 block, factory serial, board wiring) */
	UE_C_IDENTITY,    /* the GPON identity / credentials as the env holds them (serial, PLOAM password, LOID pair, A2 image) */
	UE_C_ANCHOR,      /*@ the version anchors (TASKS #559: nOntVersion, nOmcidVersion) */
	UE_C_LCT,         /* the LCT address U-Boot hands every slot as ip= */ /*@ TASKS #418 */
	UE_C_CONSOLE,     /* the serial console switch (asc0) */
	UE_C_SETTING,     /* env-only GPON settings (mib_file, omci_iop_mask, olt_type, sgmii_mode, …) */
	UE_C_RUNTIME,     /* counters and runtime state: NOT in the snapshot */
	UE_C_LEFTOVER,    /* vendor leftovers with no reader on this image */
	UE_C_N
};
u8 ue_class_of(const char *name);
const char *ue_class_name(u8 c);                 /* "boot" "uboot_info" "uboot_user" "factory" "identity" "anchor" "lct" … */
static inline bool ue_class_in_snapshot(u8 c) { return c != UE_C_RUNTIME; }

/* ---------------------------------------------------------------------------------------------- the chip fingerprint */
struct ue_chip {
	bool known;                  /* a chip line with a hash */
	u32 bits;                    /* the ID's bits (64 W25Q128, 128 S25FL128S) */
	u8 salt[UE_SALT_LEN];
	u8 hash[32];
};
/* the door's unique_id text -> lowercase hex digits (the rule of flash_health's fh_parse_uid: blanks around, 2..32 even hex
 * digits). Returns the bits, or -1. */
int ue_uid_parse(const char *text, char *hex, u32 cap);
/* c->hash = sha256(salt ‖ the ID's BYTES); c->known = true. -1 when uid_hex is not even-length hex. */
int ue_chip_compute(struct ue_chip *c, const char *uid_hex, const u8 salt[UE_SALT_LEN]);
/* does the stored fingerprint name THIS chip? 1 yes · 0 no · -1 unknown (nothing stored, or no ID to compare) */
int ue_chip_match(const struct ue_chip *stored, const char *uid_hex);

/* ---------------------------------------------------------------------------------------------- build / parse */
/* The snapshot text of an env data area (the bytes after the 5-byte header: "name=value\0…\0\0"). image: the revision ("" or
 * NULL = "?"); chip NULL or !known = "# chip none"; kept: ue_snap_calib's answer, or NULL. 0, or -ENOBUFS / -E2BIG (more than
 * UE_SNAP_VARS_MAX variables). */
struct ue_snap_calib {
	const char *carry;                           /* "goi_config=<value>" for the body: the environment has none (else NULL) */
	u32 n;
	const char *kept[UE_SNAP_KEPT_MAX];          /* the "# kept" lines, the oldest first */
};
int ue_snap_build(strbuf *out, const u8 *data, u32 dlen, const struct ue_chip *chip, const char *image,
		  const struct ue_snap_calib *kept);
/* What the snapshot written next keeps of the calibrations on file. text: the file as it is, edited in place (k points into
 * it; NULL = no file); now: the environment's goi_config (NULL = none); same_chip: the file's chip line stays. 0 or -ENOMEM */
int ue_snap_calib(struct ue_snap_calib *k, char *text, u32 len, const char *now, bool same_chip);
struct ue_snap_var { const char *name, *value; };
struct ue_snap {
	char image[40];
	struct ue_chip chip;
	u32 n, skipped;
	struct ue_snap_var v[UE_SNAP_VARS_MAX];       /* pointers into the parsed text (edited in place), sorted by name */
};
/* Parse a snapshot (text edited in place: '\n' and the name/value blank become NUL). 0 = complete and its body hash checks;
 * < 0 = refused, *why a fixed text: not a snapshot / an unknown version / damaged (the body hash or count disagrees) /
 * malformed. A refused snapshot is never applied. */
int ue_snap_parse(struct ue_snap *s, char *text, u32 len, const char **why);
const char *ue_snap_get(const struct ue_snap *s, const char *name);
/* Only the header's chip line of a snapshot text (the write-through keeps it): false when there is none or it is malformed. */
bool ue_snap_chip_line(const char *text, u32 len, struct ue_chip *c);

/* the env's current data area [data, data+dlen) and its value of name (NULL absent) — uenv_get, re-exported for the PURE users */
const char *ue_env_get(const u8 *data, u32 dlen, const char *name);

#if defined(__mips__)
struct omng_uenv;
/* where the hook and `unit_env snapshot` write (tests repoint it; NULL = the write-through is off) */
extern const char *omng_unitsnap_path;
/* Write the snapshot of `data` to path when its TEXT changes (io_replace_file, 0600; the directory made if missing). chip: the
 * fingerprint to put in; NULL = the one the existing file carries (none if it has none). *written (may be NULL). 0 or -errno. */
int omng_unitsnap_write(const char *path, const u8 *data, u32 dlen, const struct ue_chip *chip, bool *written);
/* the write-through: omng_env.c's omng_env_written_hook (x: the env just written, still locked). Never fails the write: an error
 * is ONE syslog line. */
void omng_unitsnap_after_write(struct omng_uenv *x);
/* install the hook above (src/omng/omng.c, once per process) */
void omng_unitsnap_install_hook(void);
/* the image's revision (/etc/peterpon_release PETERPON_REVISION) into out; "" when unknown */
void omng_unitsnap_image(char *out, u32 cap);
#endif

#endif
