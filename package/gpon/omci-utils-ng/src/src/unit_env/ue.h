/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ue.h — `omng unit_env`: THE engine that moves a unit's U-Boot-environment settings between the env, the configuration and a
 * backup (W841, TASKS #639; design port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §4-§5, W834). Verbs:
 *   snapshot   refresh /etc/omci-ng/unit_env.snapshot (src/common/omng_unitsnap.h) with this unit's chip fingerprint
 *   plan       read-only: without --archive, every env variable with its class and what a restore does with it; with
 *              --archive FILE, everything a restore of FILE would do (names, never values)
 *   restore    the configuration restore `sysupgrade -r` / LuCI's "Restore backup" run through OpenWrt's platform_restore_backup
 *              hook (target/linux/lantiq/falcon/base-files/lib/upgrade/platform.sh): the archive's files minus THIS unit's own
 *              data, the per-unit edits on another unit, ONE env transaction, the EEPROM sync (W876), the configuration's
 *              retired / renamed options through config_onu's migration table (W922, W927: /usr/libexec/omci-ng/gpon_config_migrate),
 *              the report
 *   reset      (W844, TASKS #637) the reset to defaults — "the reset" below: the batch, the A2 edit, the writer's rule
 * The env rebuild (#638) is meant to reuse this engine: the class table (omng_unitsnap.h), the row model and the writer's rules
 * below (ue_row / ue_plan / ue_write_ok / ue_reset_write_ok), the unit decision (ue_unit_decide), the report.
 *
 * PURE tier (this header's functions, ue_core.c: host-tested); the program is unit_env.c (MIPS).
 */
#ifndef UE_H
#define UE_H

#include "omng_bootjob.h"
#include "base/base.h"
#include "str/str.h"
#include "omng_unitsnap.h"
#include "omng_lct.h"
#include "co_uboot.h"

/*@ ============================================================================================== THE USER'S QUESTIONS
 * Answered by the user on 2026-10-21 (port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §11): Q1, Q2, Q3 and Q5 kept the
 * values below as built (each is ONE constant; changing it changes nothing else); Q4 changed W841's default and has no constant.
 *
 * Q4 — an archive from ANOTHER module ALWAYS brings its GPON identity (serial, PLOAM password, LOID, LOID password) — the
 *   replacement-stick case — with NO collision notice (two modules with one identity on fibre are the user's to manage). No
 *   switch: no option, no request file, no "keep this module's identity" mode (W848). EXACTLY the backup's identity, never a
 *   mix (the orchestrator's reading of "ALWAYS", 2026-10-21): what this module holds and the backup has not — env nPassword, the
 *   LOID pair, the stored A2 image's identity fields — is removed, and a backup with no serial at all takes this module's
 *   factory serial (ue_core.c pass_identity_foreign, the reset's machinery). The calibration and the rest of the factory class
 *   (UE_KEEP_OWN, the factory env rows, the MACs) still never travel between modules.
 *   W876 (the r660 spare procedure, W852 §6 C): the same holds for THIS module's own archive — "exactly the backup's" in either
 *   direction. Before it, the own archive kept whatever the env held, so after another module's archive and then the own one
 *   the other module's PLOAM password (env nPassword) and LOID pair (the A2 image) survived. Now, with the archive's snapshot
 *   and /etc/config/gpon: a credential the backup's configuration holds is applied by config_onu init at the next start; one
 *   only its env held (the snapshot) is put back into the env; one it has nowhere is removed; the A2 image's identity fields
 *   are the backup's own image's (ue_a2_identity_from), or reset when the backup had no image (ue_core.c pass_identity_own). */
/*@ Q2 — the LCT address of a reset to defaults (#637 reuses it; a restore never invents an address): OpenWrt's. */
#define UE_LCT_DEFAULT_ADDR OMNG_LCT_DEFAULT_ADDR      /* src/common/omng_lct.h: the one copy */ /*@ W861 */
#define UE_LCT_DEFAULT_MASK OMNG_LCT_DEFAULT_MASK
/* Q1 — the reset's scope: EVERYTHING — the settings (the overlay erased), the GPON identity (serial:= the
 * factory serial, the credentials and the EEPROM's identity fields removed) and the LCT address (Q2); there is no
 * "settings only" verb here (OpenWrt's own `firstboot` is that). */ /*@ W844, TASKS #637 */
/* Q3 — "also erase the other slot" is an OPTION (`reset --other-slot`), OFF unless asked: it is the fallback firmware a buyer
 *   may want. 1 = on by default. */
#define UE_RESET_OTHER_SLOT_DEFAULT 0
/*@ Q5 — the EEPROM image's auth-mode byte A2[232] after a reset: 0 ("neither"). Settled from the code, not by a boot (W844
 *   report §4): until W922 `sfp_i2c -g` (the boot's onu step) mirrored the image into the env by this byte — 2 would have
 *   re-created env nPassword from the zeroed field (ten 0x00) at the first boot, undoing the reset's delete. Since W922 (TASKS #657
 *   D2) -g writes nothing and the env anchors are config_onu's, written from the configuration the reset erased, so the byte no
 *   longer reaches the env; 0 stays the image that holds no credential ("PLOAM password := none", design §1.5: the onu step and
 *   omcid's re-registration send the vendor default), and what both units hold today. W1036 (R2 #5): that is the ONE form of
 *   "no PLOAM password" in the env — nPassword absent; config_onu's clear of a removed password and its `factoryreset` delete it
 *   too (until W1036 they wrote ten 0x00, which the OLT received as a password of ten zero bytes, not the vendor default). */
#define UE_RESET_A2_AUTH_MODE 0
/* the reset's env marker (class runtime, never in a snapshot): "<slot>" = a reset of that slot is committed (phase A);
 * "<slot>:2" = its env half is done, the overlay erase is next (phase B). Deleted when the reset is complete. */
#define UE_RESET_MARKER OMNG_BOOTJOB_RESET
#define UE_RESET_REPORT "/var/run/omci-ng/unit_env_reset.json"
/*@ W880: phase B ran its env transaction AFTER U-Boot built this start's kernel command line, so on a slot whose boot_imageN runs
 * `addip` the command line's ip= still holds the env's OLD address. This file (tmpfs: this start only) holds that ip= value as
 * U-Boot builds it from the env the reset left (ue_reset_boot_ip); the boot's lct step takes it in place of /proc/cmdline's
 * (#CLONE-DELTA(reset LCT this boot), DEVIATIONS §G), so the first start after a reset answers on UE_LCT_DEFAULT_ADDR on either
 * slot. Written only when the two differ; never read by anything else. */
#define UE_RESET_BOOT_IP "/var/run/omci-ng/unit_env_reset.ip"

#define UE_REPORT_PATH "/etc/omci-ng/restore_report.json"

/* ============================================================================================== files */
/* THIS unit's own files: never taken from an archive, on the same unit or another (the target keeps its copy, or none). */
static const char *const UE_KEEP_OWN[] = {
	"/etc/config/goi_config",              /* the calibration as recover_goi.sh extracted it from the env */ /*@ W834 §1.8 */
	"/etc/optic",                          /* the calibration's tables, goi_age and the .goi_recovered stamp (a -o archive) */
	"/etc/omci-ng/cred_change.state",      /* the salted credential record (a restored one reports a false change) */
	"/etc/omci-ng/sfp_a0_original",        /* this unit's original A0 vendor fields (IO4) */
	"/etc/omci-ng/uboot_undo",             /* the U-Boot page's undo generation: OLD env values of the archive's unit */
	"/etc/omci-ng/unit_env.snapshot",      /* the archive's is read, never installed: the file describes THIS unit */
	"/etc/omci-ng/restore_report.json",
	"/etc/omci-ng/ploam_emergency_stop_state",   /* the O7 latch THIS module's OLT set (omng_estop.h) — a
	                                              * restore neither brings another module's stop nor lifts this one's */ /*@ TASKS #632 (b) */
	"/etc/fw_env.config",                  /* where this unit's env lies (uboot-envtools) */
	"/etc/config/ubootenv",
};

/* ============================================================================================== the unit */
enum { UE_V_UNKNOWN = -1, UE_V_DIFFER = 0, UE_V_MATCH = 1 };
struct ue_unit {
	int calibration, chip, factory_serial;     /* the three votes (UE_V_*) */
	bool same;                                 /* the decision */
	const char *basis;                         /* "calibration" | "chip" | "factory_serial" | "none" */
	bool conflict;                             /* two votes disagree */
};
/* same = the calibration matches, or the chip hash matches; the factory serial (gSerial) decides only when both are
 * unknown. Unknown everywhere = ANOTHER module (per-unit data then never moves). */ /*@ W834 §4.3 */
void ue_unit_decide(struct ue_unit *u, int calibration, int chip, int factory_serial);
const char *ue_vote_name(int v);               /* "match" "differ" "unknown" */

/* The calibration vote. Each side is normalised to the `uci export` form of the etc/config/goi_config member: the TARGET from
 * its env value (else its extracted file), the SOURCE from the archive's snapshot value (else the archive's extracted file).
 * Any side NULL / unparsable -> UE_V_UNKNOWN. */
int ue_calib_vote(const char *env_goi, const char *target_file, u32 target_len, const char *snap_goi, const char *arch_file,
		  u32 arch_len);
/* gSerial: both present -> equal ignoring case (MATCH / DIFFER); else UNKNOWN */
int ue_gserial_vote(const char *env_gserial, const char *snap_gserial);

/* ============================================================================================== the env rows */
enum ue_act { UE_A_KEEP = 0, UE_A_SET, UE_A_DELETE, UE_A_SKIP };
const char *ue_act_name(u8 a);                 /* "keep" "set" "delete" "skip" */
#define UE_ROWS_MAX 600u
struct ue_row {
	const char *name;
	u8 cls, act;
	const char *value;                         /* SET only (points into the snapshot, the env or the plan's buffer) */
	const char *reason;                        /*@ a fixed code (STATUS_SCHEMA §28 lists them) */
};
/* "pkg.sec.opt" -> the joined value the restore LEAVES (NULL = absent) */
typedef const char *(*ue_get_fn)(const void *ctx, const char *key);
struct ue_in {
	const u8 *env;                             /* the env's data area as it is now (after the 5-byte header) */
	u32 envlen;
	const struct ue_snap *snap;                /* NULL: the archive has none (an older image's) or it was refused */
	ue_get_fn uci;
	const void *uci_ctx;
	struct ue_unit unit;
	bool addip;                                /* THIS boot took its LCT address from the env (`ip=` on the kernel command line:
						    * the booting slot's boot_imageN runs addip, and the boot's lct step copies it into network.lct) */
	const struct cu_facts *facts;              /* the slots for the U-Boot validator (absent slots: no slot rules) */
};
struct ue_plan {
	u32 n;
	struct ue_row r[UE_ROWS_MAX];
	u32 nb;                                    /* the ONE env transaction: names/values ("" = delete) */
	const char *bn[UE_ROWS_MAX], *bv[UE_ROWS_MAX];
	char lct[3][16];                           /* the LCT values composed here (rows point at them) */
	char eth[18];
	char uboot_buf[2048];                      /* flashargs / addmisc composed by co_uboot.c */
	struct cu_diff uboot_diff;
	u32 conflicts;                             /* a snapshot value and the restored configuration disagreed */
	const char *conflict_names[8];
	char uboot_refused[64];                    /* "" or the first NEW validation error of the U-Boot rows ("code[:arg]") */
	/* the reset's composed values (rows point at them) */
	char rs_serial[16], rs_marker[8], rs_a2[1024];
	char rs_pool[4096];                        /* the names of the env's own variables the reset decides (copied) */
	u32 rs_pool_n;
	/*@ non-NULL = the identity cannot be made exactly the backup's (Q4, W848: another module's archive; W876: this module's own)
	 * — the A2 image's ue_a2_reset / ue_a2_identity_from code; the restore is refused before any file is installed. rs_serial /
	 * rs_a2 hold its values. */
	const char *id_refused;
};
/*@ Every restore decision (W834 §4.1 as built; the table in this file's header comment of ue_core.c). Returns 0, or -1 when the
 * plan overflowed (nothing may be written then). */
int ue_plan_restore(const struct ue_in *in, struct ue_plan *p);
/*@ The writer's last rule (MUTATION-TESTED): may a restore write this row? Only SET / DELETE rows of the classes it owns, never a
 * delete of a protected variable (omng_envguard.h), a factory value only on the same module and only where the env has none,
 * except ethaddr (the restored host MAC, same module). The identity class:
 *   ANOTHER module's archive (Q4, W848): nSerial SET to a factory-form serial, sfp_a2_info SET, nPassword / omci_loid / omci_lpwd
 *     DELETED — never another module's credential written into the env;
 *   THIS module's archive (W876), only with its snapshot `snap` (the archive's env copy): nSerial / nPassword / omci_loid /
 *     omci_lpwd SET only to the snapshot's own value (nSerial also to a factory-form serial: a backup with no serial at all),
 *     DELETED only when the snapshot has none (never nSerial), sfp_a2_info SET; without a snapshot nothing.
 * nPassword's delete goes through the envguard's one exception, armed for exactly those rows. false = the whole transaction is
 * refused. */
bool ue_write_ok(const struct ue_row *r, const struct ue_unit *u, const struct ue_snap *snap, bool present_now);
/* the row of name (NULL when absent) */
const struct ue_row *ue_plan_find(const struct ue_plan *p, const char *name);

/*@ ============================================================================================== the reset (W844, TASKS #637)
 * Design: port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §2 (W834), as built: port_scoping/a4_specs/W844_reset.md.
 * THE BATCH (ue_plan_reset, over the env as it is; every row "set/keep" = written only when it differs):
 *   class       variables                              action
 *   identity    nSerial                                SET upper(gSerial) when gSerial is a serial (4 printable + 8 hex digits),
 *                                                      else KEPT (never deleted: the onu step would derive SPTC + the MAC, the same
 *                                                      serial on every unit with a vendor-default MAC)
 *               nPassword omci_loid omci_lpwd          DELETE (nPassword: the envguard's one exception, omng_envguard.h)
 *               sfp_a2_info                            SET the stored image with its identity fields reset (serial := the
 *                                                      factory serial's 8 bytes, or kept; LOID, LOID password / PLOAM password,
 *                                                      equipment id, vendor id := zero; A2[232] := UE_RESET_A2_AUTH_MODE) —
 *                                                      only when it decodes and re-encodes to the same text (else REFUSED)
 *   lct         ipaddr netmask                         SET UE_LCT_DEFAULT_ADDR / UE_LCT_DEFAULT_MASK (Q2)
 *               gatewayip                              DELETE
 *   anchor setting leftover runtime                    DELETE (the marker: its own row)
 *   factory boot uboot_info uboot_user console         KEEP (the calibration, MAC, A0 block, factory serial, board wiring; what
 *   unknown                                            the running boot proves; the console; anything we cannot name)
 * REFUSED (nothing written) when the calibration (goi_config) is absent or does not unpack — the overlay holds the second copy
 * (the boot's recover step R extracts it), and the reset erases it — or the stored A2 image cannot be edited safely. */
struct ue_reset_in {
	const u8 *env;
	u32 envlen;
	const char *marker_want;                   /* the marker the batch leaves (phase B: "<slot>:2"); NULL = no marker row */
};
struct ue_reset_out {
	const char *serial;                        /* "factory" (set from gSerial) · "kept" (gSerial unusable) · "none" (neither) */
	const char *a2;                            /* "reset" · "unchanged" (already reset) · "absent" · "invalid" */
	const char *refused;                       /* NULL, or a fixed code: calibration_missing · calibration_invalid · a2_invalid */
};
/* 0, or -1 when the plan overflowed. A refusal is o->refused (the rows are still filled, for the plan's display). */
int ue_plan_reset(const struct ue_reset_in *in, struct ue_plan *p, struct ue_reset_out *o);
/* gSerial -> the GPON serial (12 characters, upper case) when it is 4 printable characters + 8 hex digits; false otherwise */
bool ue_factory_serial(const char *gserial, char out[13]);
/* The stored A2 image (sfp_a2_info's text) with the identity fields reset: serial NULL = A2[233..240] kept. 0 with out filled;
 * -1 (*why a fixed code) when the text is not one sfp_i2c's codec reproduces exactly (decode -> encode must give the same text
 * back), or out is too small. */
int ue_a2_reset(const char *cur, const char *serial, u8 auth_mode, char *out, u32 cap, const char **why);
/* the stored A2 image `cur` with ITS identity fields (equipment id, vendor id, serial, LOID, LOID password / PLOAM password
 * — sfp_img.c fields 6-11 — and the auth-mode byte A2[232]) taken from `from` (this module's own image as its backup holds it);
 * every other byte stays cur's. 0 with out filled (*changed false: out = cur, the fields are already the backup's); -1 (*why a
 * fixed code) when `from` does not decode (a2_backup_not_decodable) or an edit is needed and cur is not one sfp_i2c's codec
 * reproduces exactly (ue_a2_reset's codes), or out is too small. */ /*@ W876 */
int ue_a2_identity_from(const char *cur, const char *from, char *out, u32 cap, bool *changed, const char **why);
/* the marker's value -> *slot (0/1) and *stage (1 = committed, 2 = the env half done); false when it is not one */
bool ue_marker_parse(const char *v, int *slot, int *stage);
/* `ip` = this start's kernel command line ip= value (the kernel's field order client-ip:server-ip:gw-ip:netmask:…, split on
 * '':' as the lct step splits it); was[] / now[] = the env's ipaddr, gatewayip, netmask before / after the reset (NULL = absent = an
 * empty field, as U-Boot's ${name} expands it). Each of the three fields that is PRESENT in ip and equals its `was` value — U-Boot
 * built it from that variable — becomes its `now` value; every other field stays as it is. 1 = out holds the result and it differs
 * from ip; 0 = nothing differs (out = ""); -1 = more than 16 fields, or out too small (out = ""). */ /*@ W880 */
enum { UE_BIP_ADDR = 0, UE_BIP_GW, UE_BIP_MASK, UE_BIP_N };
int ue_reset_boot_ip(const char *ip, const char *const was[UE_BIP_N], const char *const now[UE_BIP_N], char *out, u32 cap);

/*@ THE RESET'S WRITER RULE (MUTATION-TESTED, src/unit_env/test/ue_mutate.py): may a reset transaction write this row?
 *   UE_RW_MARK    phase A: only the marker := "<running>"
 *   UE_RW_SLOT    the other slot retired (Q3): image<other>_is_valid := "0", image<other>_version deleted,
 *                 committed_image := "<running>", image<running>_is_valid := "1" — nothing else
 *   UE_RW_RUN     phase B, ONLY from an env whose marker names the running slot (marker_committed): the batch above, each
 *                 class only in its own direction (identity / lct / anchor / setting / leftover / runtime), the marker
 *                 := "<running>:2" or deleted; nPassword's delete is the envguard exception (armed here, nowhere else)
 *   UE_RW_CANCEL  only the marker deleted
 *   (every mode) image<N>_is_valid is never SET to anything but "0" for a slot `flash_bad` names — a slot a flash test RETIRED
 *                 (W840, src/common/omng_flashbad.h) stays retired whatever a reset does (W852, the r660 integration)
 * false = the whole transaction is refused. */
enum { UE_RW_MARK = 1, UE_RW_SLOT, UE_RW_RUN, UE_RW_CANCEL };
struct ue_rw {
	u8 mode;
	int running;                               /* the booting slot, 0 / 1 */
	bool marker_committed;                     /* RUN: the env the transaction starts from holds a marker naming `running` */
	const char *flash_bad;                     /* the env's `flash_bad` the transaction starts from (NULL = none) */
};
bool ue_reset_write_ok(const struct ue_row *r, const struct ue_rw *w, bool present_now);

/*@ ============================================================================================== the env test + rebuild (W846)
 * TASKS #638 design step 7 (port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §3.4, W834; as built:
 * port_scoping/a4_specs/W846_env_rebuild.md). The U-Boot env partition (mtd "uboot_env": 8 blocks of 64 KiB; copy 0 in block 0,
 * copy 1 in block 4; blocks 1-3 and 5-7 hold nothing — U-Boot reads 64 KiB per copy, its own reset_uboot_env erases the whole
 * partition) is tested and its two copies rewritten ONE COPY AT A TIME, so a copy every reader boots exists at every instant:
 * a blank env does not boot (U-Boot's built-in env runs `httpd`, a command this U-Boot lacks — W834 §1.2), so NO plain "clear"
 * exists and none is built.
 *   envtest   1. each unused block: erase, then per pattern (quick: zeros; --full: zeros, 0x55, 0xaa, address, random) program,
 *                read back, and check every OTHER block of the partition still holds what it held (a write landing elsewhere);
 *                erased again at the end (blank, as found)
 *             2. per copy t, in the order "the copy not booted now" then the other: (if a concurrent writer made t the booted
 *                copy, the rebuilt area is first written into the other one, so t is not) — THE BLOCK RULE before every erase
 *                and program — t's block tested as in 1, then the rebuilt area written into it (uenv_setimage: CRC last, the
 *                old copy obsoleted; both readers now boot t), read back
 *   rebuild   step 2 without the patterns: each copy rewritten with the rebuilt area in turn
 *   THE REBUILT AREA = the variables of the copy both readers boot, BYTE FOR BYTE and in their order, then the terminator, then
 *             zeros (ue_rebuild_area / ue_rebuild_check): nothing added, removed or changed — the boot that runs proves them —
 *             only the bytes behind the terminator (what deleted / moved variables left there: 26-55 bytes in every dump, DATA
 *             W846 §2) cleared, and both copies made equal. Refused for an env with a duplicate name (U-Boot and fw_env would read
 *             different values), an entry without a name, or no terminator.
 *   THE GATE  every write of envtest / rebuild is refused until the user has DOWNLOADED this unit's calibration backup
 *             (`calgate download`: the env's goi_config value — what the Optical Calibration page's import accepts back) and
 *             UPLOADED it again (`calgate verify FILE`) and it matched the env's value byte for byte (blanks around it aside) and
 *             unpacked; the proof is held in UE_GATE_PATH (tmpfs: this boot only), bound to a salted hash of the value, and
 *             re-checked under the env lock before every copy is touched.
 *   Every step holds the fw_printenv lock (the one every env writer takes) only while it runs (~0.3-3 s per block), so an omng
 *   writer's 10-s wait never expires; between two steps both copies are valid and canonical (or, after a failed block, the
 *   one good copy is), which every writer handles. */
#define UE_ET_BLOCKS_MAX 16u
enum { UE_ET_UNUSED = 0, UE_ET_COPY0, UE_ET_COPY1 };
struct ue_et_geo {
	u32 devsize, es, nblocks, envsize;
	u64 off[2];                                /* each copy's offset in the device */
	u8 role[UE_ET_BLOCKS_MAX];
	const char *refused;                       /* NULL, or geometry_device · geometry_copies · geometry_overlap */
};
/* the partition's blocks by role (both copies on one device of devsize bytes, erase size es). 0, or -1 with g->refused. */
int ue_et_geometry(struct ue_et_geo *g, u32 devsize, u32 es, u32 envsize, u64 off0, u64 off1);
const char *ue_et_role_name(u8 r);             /* "unused" "copy0" "copy1" */
/* THE BLOCK RULE (MUTATION-TESTED): may block b be erased / programmed now? An unused block: yes. The block of copy t: only
 * while sel — the copy BOTH readers (U-Boot 2011.12's rule and fw_env's) boot now, -1 when none / they disagree — is the other. */
bool ue_et_block_ok(const struct ue_et_geo *g, u32 b, int sel);

struct ue_rebuild {
	u32 vars, used, residue;                   /* variables, bytes through the terminator, non-zero bytes behind it in the source */
	const char *refused;                       /* NULL, or empty · entry_without_name · duplicate · not_terminated · too_big */
	char dup[64];                              /* duplicate: the name */
};
/* out[0..slen) = src's entries through the terminator, then zeros. 0, or -1 with rb->refused. */
int ue_rebuild_area(const u8 *src, u32 slen, u8 *out, u32 cap, struct ue_rebuild *rb);
/* THE REBUILD'S PROPERTY (MUTATION-TESTED): out holds src's bytes through its terminator and nothing but zeros behind it */
bool ue_rebuild_check(const u8 *src, u32 slen, const u8 *out, u32 olen);

enum { UE_PAT_00 = 0, UE_PAT_55, UE_PAT_AA, UE_PAT_ADDR, UE_PAT_PRNG, UE_PAT_N };
const char *ue_pat_name(u8 p);                 /* "zeros" "0x55" "0xaa" "address" "random" */
/* pattern `kind` for len bytes at device offset dev_off; env_sized != 0: never a CRC-valid env image of that size */
void ue_pattern(u8 *buf, u32 len, u8 kind, u32 dev_off, u32 seed, u32 env_sized);

#define UE_GATE_PATH "/var/run/omci-ng/unit_env.calgate"
#define UE_GATE_MAGIC "omng unit_env calgate 1"
#define UE_UPLOAD_MAX (64u * 1024)
enum { UE_GATE_NONE = 0, UE_GATE_DOWNLOADED, UE_GATE_VERIFIED };
struct ue_gate {
	u8 state;
	char boot[40];                             /* /proc/sys/kernel/random/boot_id of the boot that made it */
	u8 salt[UE_SALT_LEN];
	u8 hash[32];                               /* sha256(salt ‖ the calibration value) — never the value itself */
	u32 time;
};
const char *ue_gate_state_name(u8 s);          /* "none" "downloaded" "verified" */
void ue_gate_hash(const u8 salt[UE_SALT_LEN], const char *value, u32 len, u8 out[32]);
int ue_gate_parse(struct ue_gate *g, const char *text, u32 len);            /* 0, or -1 (g = none) */
int ue_gate_format(const struct ue_gate *g, char *out, u32 cap);            /* the length, or -1 */
/* THE GATE (MUTATION-TESTED): NULL = envtest / rebuild may write; else calibration_missing · calibration_not_verified ·
 * calibration_changed */
const char *ue_gate_check(const struct ue_gate *g, const char *boot, const char *env_goi);
/* an upload: NULL = verified; else calibration_missing · not_downloaded · calibration_changed · upload_empty · upload_mismatch ·
 * calibration_invalid (g updated as ue_envtest.c says) */
const char *ue_gate_verify(struct ue_gate *g, const char *boot, const char *env_goi, const char *up, u32 ulen);
void ue_gate_trim(const char *in, u32 len, u32 *start, u32 *tlen);

#endif
