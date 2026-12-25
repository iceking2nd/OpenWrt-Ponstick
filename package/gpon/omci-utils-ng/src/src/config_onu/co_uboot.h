/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_uboot.h — the U-Boot page's model (TASKS #497, port_scoping/omci_utils/DESIGN_UBOOT_PAGE_497.md §3-§5), PURE: no
 * syscalls, host- and MIPS-tested (test/uboot_test.c on test/uboot_vectors.json). The SAME rules run in the browser
 * (luci-app-gpon htdocs/luci-static/resources/tools/gpon_uboot.js, its UBOOT-PURE block); the shared vectors prove the
 * two agree (C: make test-config_onu-uboot-host/-mips; JS: port_scoping/scripts/luci_uboot_check.py). A rule changed
 * here is changed there, and a vector pins it.
 *
 * WHY STRUCTURED: U-Boot EXECUTES its environment (bootcmd -> run flash_flash -> select_image -> boot_imageN -> …), so a
 * value is accepted only in a fixed TEMPLATE shape and never as free script text:
 *   flashargs    = "setenv bootargs" TOKENS
 *   addmisc      = "setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype}" TOKENS " ${mtdparts}"
 *   boot_imageN  = RUN [";" RUN_STD]   (W735: the second half = the stock-speed retry, see below)
 *       RUN      = "run kernelN_from_sf flashargs[ addip] addmtdpartsN addmisc && bootm ${ram_addr}"
 *       RUN_STD  = "run kernelN_from_sf_std flashargs[ addip] addmtdpartsN addmisc && bootm ${ram_addr}" (the same addip)
 *   TOKENS       = zero or more " TOKEN", TOKEN = one or more of [A-Za-z0-9_.,:=/+-] (no $ ; & | quote \ { } space)
 *   kernelN_from_sf = "sf probe 0" [" " HZ] ";sf read ${ram_addr} ${kernelN_offs} ${max_kernel_size}"   (HZ = 1-9 decimal
 *                  digits without a leading 0 — U-Boot 2011.12's `sf probe [bus:]cs [hz] [mode]`, whose hz is parsed with base 0;
 *                  the stock value is the bare form = SCK 25 MHz; 104000000 = SCK 100 MHz, W729 §1.2)
 *   kernelN_from_sf_std = absent, or exactly the stock kernelN_from_sf (W735: what the retry half of boot_imageN runs)
 * A value that does not have its template's shape is "custom": shown read-only, never rewritten by the page, and a
 * CHANGED value of that kind is refused (finding script_template).
 *
 * MANAGED TOKENS (the page's switches; everything else is an "extra" token):
 *   console=ttyLTQ0,<digits>   rootfstype=squashfs,jffs2   maxvpes=1   maxtcs=1   ignore_loglevel
 *   vpe1_load_addr=0x83f00000  vpe1_mem=1M  mem=63M (the VPE1 trio)   init_debug=2   no_gpei
 *
 * FINDINGS (level code[:arg]) of cu_validate(old, new, facts) — the list both implementations produce:
 *   error   valid_format:S      imageS_is_valid is not "0" or "1" (absent included)
 *   error   valid_none          both slots marked not valid (U-Boot falls into boot_image_err = the httpd recovery)
 *   error   valid_bad:S         slot S marked valid by THIS change, and the slot checker rejects its content
 *   caution valid_bad_now:S     slot S was already marked valid and the checker rejects it
 *   caution slot_unknown:S      slot S is marked valid but its partition was not found (nothing can be checked)
 *   error   committed_format    committed_image is not "0" or "1"
 *   error   committed_invalid   the committed slot is not marked valid
 *   error   committed_bad:S     the committed slot S fails the slot checker
 *   caution committed_stock     the committed slot holds the stock firmware (this image's settings are not there)
 *   error   mks_format          max_kernel_size is not a number U-Boot reads as itself (cu_uboot_hex below: hex, an optional
 *                               lowercase 0x — both forms are in the field, W1186)
 *   error   mks_small:S         max_kernel_size < slot S's uImage (64 + ih_size): U-Boot reads a truncated kernel
 *   error   mks_big:S           max_kernel_size > slot S's partition length
 *   error   mks_vpe1            ram_addr + max_kernel_size > 0x83F00000 (the read would overwrite VPE1's memory)
 *   info    mks_slow            max_kernel_size > (largest kernel + 1/4) rounded up to 64 KiB (U-Boot reads it all at every
 *                               boot; sysupgrade resets it to kernel + 10 %, platform.sh check 6, #534)
 *           (the mks_* slot rules look only at slots marked valid whose content the checker accepts)
 *   error   bootdelay_format    not an optional '-' and 1-6 digits      error bootdelay_negative   < 0 (never boots alone)
 *   danger  bootdelay_zero      0: no window to stop autoboot           caution bootdelay_long     > 10
 *   error   baud_value          baudrate not one of 9600 19200 38400 57600 115200
 *   caution baud_change         baudrate changed
 *   error   console_baud        console=ttyLTQ0,<speed> with a speed other than baudrate
 *   error   script_template:N   script N CHANGED to a value outside its template (or deleted). For kernelN_from_sf and
 *                               kernelN_from_sf_std only a CHANGE is judged: an unchanged custom value has no finding (the
 *                               page does not manage them; config_onu uboot_sf refuses to rewrite an env holding one)
 *   error   sf_fallback:S       (W735) boot_imageS carries the retry half but kernelS_from_sf_std is not the stock script,
 *                               and this change made it so (U-Boot's retry would fail: "kernelS_from_sf_std not defined")
 *   danger  sf_fallback_now:S   the same state, already in the env before this change
 *   info    custom_script:N     script N (unchanged) is outside its template: read-only here
 *   error   token_dup:K         two tokens with the key K (text up to '='), counting the keys addmisc's template always
 *                               adds (ethaddr machtype mtdparts) and `ip` when a boot_imageN runs addip; or an EXTRA
 *                               token whose key the kernel appends itself (maxvpes maxtcs rootfstype)
 *   danger  mem_value           a mem= token other than mem=63M
 *   danger  vpe1_removed        not all three VPE1 tokens are on the line (sfp_i2c's VPE1 firmware cannot load)
 *   danger  no_gpei             the bench datapath-skip token is on the line
 *   caution line_long:S         the U-Boot-built bootargs of valid slot S is longer than CU_KNOWN_GOOD_LEN
 *   caution console_off         the serial console on by the board's rule (omng_board_console: asc0 "0"; on the G-010S-A bit 0
 *                               clear, unset included) and no console= token
 *   caution console_unused      the console off by the board's rule (serial pins not the UART) but a console= token
 *   danger  no_recovery         bootdelay 0 and no console= token: no way to recover from serial
 *   info    unused_variable:N   (W1189 §2 G5) N = mib_file or omci_iop_mask is set: this firmware does not read it (the options
 *                               gpon.onu.mib_file / omci_iop_mask are their one home); the page offers to remove it (DEL_NAMES)
 *   danger  emergency_stop      ploam_emergency_stop_state set and not "0" (the ONU goes to O7 and stays off the PON)
 *   caution copies_differ       the two env copies hold different data (normal after any write: the older copy keeps
 *                               the previous values)
 *   Claims of ABSENCE (console_off, no_recovery, vpe1_removed) are made only when flashargs AND addmisc both have
 *   their template shape; a custom script's tokens are unknown.
 */
#ifndef CO_UBOOT_H
#define CO_UBOOT_H

#include "base/base.h"

/*@ the longest U-Boot-built bootargs this U-Boot (2011.12-lantiq-gpon-1.2.24) is KNOWN to have built and booted: 301 bytes.
 * DATA: port_scoping/stock_bench_baseline/stock_dmesg_baseline.txt (the spare on STOCK2) logs a 287-byte U-Boot part
 * ("console= rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1 ip=… ethaddr=… … mtdparts=…(image0),8192k(linux)", the stock
 * kernel's own " console=ttyLTQ0,115200" append removed, the MAC counted as 17 characters), token for token the expansion
 * of the spare's env (flashargs "console=ttyLTQ0,115200 rootfstype=squashfs,jffs2 maxvpes=1 maxtcs=1" + addip + addmisc +
 * addmtdparts1, device_backup/spare/ snapshot 2026-09-26) except the console value; that expansion is 301 bytes (the
 * `spare_as_is` vector, same field lengths). INFERENCE: the 3.10 kernel blanked the value it logs, so U-Boot built 301.
 * U-Boot's console buffer size is not known from our sources. Longer is a CAUTION, never an error. */
#define CU_KNOWN_GOOD_LEN 301u
#define CU_VPE1_BASE 0x83F00000u          /* vpe1_load_addr=0x83f00000 (addmisc): the RAM VPE1's firmware runs in */
#define CU_MAXTOK 48
#define CU_MAXCH 20                       /* names per batch (the write allow-list has 17) */
#define CU_MAXF 64
#define CU_LINE_MAX 2048                  /* expand() output buffer */

/* an environment: name -> value (NULL = absent) */
typedef const char *(*cu_get_fn)(const void *ctx, const char *name);
struct cu_env { cu_get_fn get; const void *ctx; };
static inline const char *cu_get(const struct cu_env *e, const char *n) { return e->get(e->ctx, n); }

/* a batch: value NULL = delete */
struct cu_diff { u32 n; const char *name[CU_MAXCH]; const char *value[CU_MAXCH]; };
/* the env after a batch: base overlaid with d (d must outlive the view) */
struct cu_overlay { const struct cu_env *base; const struct cu_diff *d; };
void cu_overlay_init(struct cu_env *out, struct cu_overlay *ov, const struct cu_env *base, const struct cu_diff *d);

/* ---- templates ---- */
struct cu_tokens { u32 n; const char *t[CU_MAXTOK]; u16 len[CU_MAXTOK]; };
bool cu_token_ok(const char *t, u32 len);          /* 1+ bytes of [A-Za-z0-9_.,:=/+-] */
bool cu_parse_flashargs(const char *v, struct cu_tokens *out);   /* false: not the template (out.n = 0) */
bool cu_parse_addmisc(const char *v, struct cu_tokens *out);
int cu_parse_boot(const char *v, int slot, bool *retry);  /* -1 not the template · 0 without addip · 1 with addip;
							   * *retry (may be NULL) = the RUN_STD half is there */
bool cu_token_managed(const char *t, u32 len);

/* parse(env): the structured options */
struct cu_parsed {
	bool flash_ok, misc_ok;
	struct cu_tokens flash, misc;
	int addip[2];                              /* cu_parse_boot of boot_image0/1 */
	bool retry[2];                             /*... and whether it carries the stock-speed retry half */ /*@ W735 */
};
void cu_parse(const struct cu_env *e, struct cu_parsed *p);

/* compose(env, draft): the batch that turns env into the draft — only names whose value changes; a script that is
 * custom in env is never emitted. Composed strings are written into buf. -1 when buf/diff is too small. */
struct cu_draft {
	bool has_flash, has_misc;
	struct cu_tokens flash, misc;              /* the new token lists (has_*) */
	int addip[2];                              /* -1 = unchanged, 0 / 1 */
	u32 nset; const char *set_name[CU_MAXCH], *set_value[CU_MAXCH];
	u32 ndel; const char *del[CU_MAXCH];
};
int cu_compose(const struct cu_env *e, const struct cu_draft *d, struct cu_diff *out, char *buf, u32 cap);

/* expand(env, slot): the bootargs U-Boot builds running boot_image<slot> (the subset its chain uses: `run a b c`,
 * `;`, `&&`, `setenv NAME words…`, ${var}; any other command is skipped), whitespace collapsed. The kernel's own
 * append is NOT included. Returns the length, or -1 when it does not fit cap (or the script nests > 8 deep). */
int cu_expand(const struct cu_env *e, int slot, char *out, u32 cap);

/* ---- the slot checker (luci.gpon check_image's rules, over a read callback) ---- */
struct cu_slotfact {
	bool present, ok;
	u32 size;                                  /* partition length (/proc/mtd) */
	u32 kernel;                                /* 64 + ih_size when the uImage header is valid, else 0 */
	u32 root, end;                             /* where the root file system starts and the firmware ends (0 unless ok) */
	char kind;                                 /* 'o' ours · 's' stock · 'e' empty (erased) · 'b' not bootable · 0 absent */
	char name[33];                             /* uImage ih_name */
	const char *reason;                        /* a fixed code ("" when ok): see co_uboot.c cu_slot_check */
};
typedef long (*cu_read_fn)(void *ctx, u32 off, void *buf, u32 n);   /* bytes read, < 0 error */
void cu_slot_check(cu_read_fn rd, void *ctx, u32 size, struct cu_slotfact *out);
/* /proc/mtd -> the two slots' mtd index and length ("image0" = slot 0, "image1" = slot 1, "linux" = the slot not named
 * otherwise, else by its length 0x740000 / 0x800000). idx[s] = -1 when not found. */
void cu_slots_from_proc_mtd(const char *text, u32 len, int idx[2], u32 size[2]);

/* ---- validation ---- */
enum { CU_INFO, CU_CAUTION, CU_DANGER, CU_ERROR };
struct cu_finding { u8 level; char code[24]; char arg[40]; };
struct cu_findings { u32 n; struct cu_finding f[CU_MAXF]; };
struct omng_board_row;
struct cu_facts {
	struct cu_slotfact slot[2];
	int identical;                             /* the two env copies' data: 1 same · 0 differ · -1 unknown */
	const struct omng_board_row *board;        /*@ W1435 UH: this unit's board row, for its console rule (NULL = the default row) */
};
void cu_validate(const struct cu_env *old, const struct cu_env *nw, const struct cu_facts *f, struct cu_findings *out);
u32 cu_errors(const struct cu_findings *fs);
/* a hex argument as U-Boot 2011.12-lantiq-gpon-1.2.24 reads it. max_kernel_size and ram_addr are the `sf read` size and
 * address (kernelN_from_sf); do_spi_flash_read_write parses each with simple_strtoul(arg, &end, 16) and refuses the command
 * unless the word is non-empty and *end == 0 (DATA: github.com/minhng99/u-boot_lantiq_falcon common/cmd_sf.c:199-207,
 * lib/vsprintf.c:40-65; the units' own U-Boot binary, device_backup/mtd0_uboot.bin, has simple_strtoul at file offset
 * 0x1d4bc and compares cp[1] with 0x78 alone — no case folding). So:
 * an optional "0x" — lowercase x, and only when a hex digit follows (else the 'x' ends the number: refused) — then hex
 * digits of either case to the end of the word. "0X…", "0x", "x…", a space or any other byte: U-Boot refuses `sf read`.
 * Leading zeros read as zeros. A value above 0xFFFFFFFF: U-Boot's 32-bit unsigned long wraps and it reads ANOTHER number —
 * refused here. -> 0 and *v, else -1. Mirror: gpon_uboot.js parseHex; vectors: uboot_vectors.json "uboot_hex". */ /*@ W1186 */
int cu_uboot_hex(const char *s, u32 *v);

/* ---- the write path's rules (config_onu uboot_set / uboot_undo) ---- */
/*@ 1 = may be set, 2 = may only be deleted (restoring its old value is allowed in undo mode), 3 = set or deleted
 * (kernelN_from_sf_std, W735), 0 = not writable */
int cu_allowed(const char *name);
/* the optimistic-concurrency base: CRC-32 over "name=value\n" (absent: "name\n") of CU_BASE_NAMES, 8 hex digits */
void cu_base_hash(const struct cu_env *e, char out[9]);
/* a batch file: lines "NAME=VALUE" (set) or "NAME" (delete); blank lines and lines starting with '#' skipped. Edits text
 * in place; the diff points into it. 0, or -1 with *why set (a fixed text). NAME=<empty> is a delete. */
int cu_parse_batch(char *text, struct cu_diff *d, const char **why);

/*@ ---- the U-Boot kernel read at SCK 100 MHz by default (W735, user decision 2026-10-08; port_scoping/a4_specs/
 * W735_uboot_100mhz_default.md). Applied ONCE per image by uci-defaults 95_uboot_sf_fast (`config_onu uboot_sf fast`):
 *   kernelN_from_sf      "sf probe 0 104000000;sf read ${ram_addr} ${kernelN_offs} ${max_kernel_size}" — the stock text with the
 *                        100 MHz arg: the SAME two commands, so a good boot runs nothing more than stock does
 *   kernelN_from_sf_std  the stock text (25 MHz)                                       } CU_SF_FAST only: the RETRY, which runs
 *   boot_imageN          RUN ";" RUN_STD (the template above, slot N's own addip)      } only after bootm RETURNED (bad magic /
 *                        header CRC / data CRC: U-Boot 2011.12 bootm returns 1 before the point of no return, W735 §2)
 * CU_SF_FAST_ONLY = the first line alone (no retry half, no _std); CU_SF_STOCK = the stock texts back, _std deleted, the plain
 * boot_imageN. An env this does not recognise is refused WHOLE (nothing written): a kernelN_from_sf outside its template, a
 * kernelN_from_sf_std that is not the stock text, a boot_imageN outside its template, or (the fast modes) `verify` off — U-Boot's
 * getenv_yesno: a value starting with 'n' — since then bootm checks no CRC and a misread would boot. */
#define CU_SF_FAST_ARG 104000000u        /* `sf probe 0 104000000`: EBU 100 MHz / 1 (stock spi_setup_slave: arg >= 100000001) */
enum { CU_SF_STOCK, CU_SF_FAST, CU_SF_FAST_ONLY };
int cu_parse_sf(const char *v, int slot, u32 *arg);   /* -1 not the template · 0 the bare (stock) form · 1 with an arg (*arg) */
/* env -> the batch that gives `mode` (only names whose value changes) into out (strings in buf). -1 and *why (a fixed text)
 * when env is not one the verb may rewrite, or a buffer is too small. */
int cu_sf_compose(const struct cu_env *e, int mode, struct cu_diff *out, char *buf, u32 cap, const char **why);

/*@ ---- the firmware's U-Boot defaults, ONE batch (W1453 BD, owner 2026-12-05: "let's make the serial window default from 3 to 1";
 * port_scoping/a4_specs/W1453_parts/BD.md). Applied ONCE per image by uci-defaults 95_uboot_sf_fast (`config_onu uboot_defaults
 * fast`): the W735 batch above for `sf_mode` (CU_SF_FAST; W735's veto word fast-only stays one word in the script)  +  bootdelay =
 * CU_BOOTDELAY_OURS when the stored value is EXACTLY CU_BOOTDELAY_STOCK.
 * Any other bootdelay — absent (U-Boot's built-in value), 0, 1, 2, 5, "03", malformed — is the owner's or another firmware's: KEPT.
 * Never 0 (cu_validate: danger bootdelay_zero, no window to stop autoboot). Both halves go into ONE diff, so a unit that needs
 * both at the same first boot gets ONE env write. An env cu_sf_compose refuses is refused WHOLE (no bootdelay alone either). */
#define CU_BOOTDELAY_STOCK "3"
#define CU_BOOTDELAY_OURS "1"
int cu_defaults_compose(const struct cu_env *e, int sf_mode, struct cu_diff *out, char *buf, u32 cap, const char **why);

/* ---- the verbs (co_uboot_cmd.c, SYS; MIPS only): exit codes in that file's header ---- */
int co_uboot_state(void);
int co_uboot_set(const char *file, const char *base);
int co_uboot_undo(void);
int co_uboot_check(const char *file);   /* uboot_set's rules, nothing written */ /*@ TASKS #669 */
int co_uboot_sf(const char *mode);           /* config_onu uboot_sf fast|fast-only|stock */ /*@ W735 */
int co_uboot_defaults(const char *sf_mode);  /*@ config_onu uboot_defaults fast|fast-only|stock (+ the 1 s key wait, W1453 BD) */

#endif
