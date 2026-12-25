/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_pure.h — config_onu's text helpers (PURE: no syscalls; host- and MIPS-tested by co_test.c).
 *
 * Each helper reproduces ONE observable rule of the stock2 ELF (/opt/lantiq/bin/config_onu, md5 fe5919c7…, whose
 * behaviour = Wake's config_onu.c + shell_str.c per SPEC_CONFIG_ONU_MONITOR.md §1) — the name of the stock
 * construct is given with each — or a documented FIX of one (IMPL_CONFIG_ONU.md §3).
 */
#ifndef CO_PURE_H
#define CO_PURE_H

#include "base/base.h"

/* shell_trim(): strip leading and trailing ' ', '\t', '\r', '\n' in place. */
void co_trim(char *s);
/* toupper() over ASCII (uClibc C locale), in place. */
void co_upper(char *s);
/* true iff s is non-empty and every byte is '0'..'9'. */
bool co_digits(const char *s);

/* atoi() == (int)strtol(s, NULL, 10) on uClibc/32-bit: leading isspace, one sign, digits, saturating at
 * LONG_MIN/LONG_MAX on overflow. */
int co_atoi(const char *s);

/* hex_to_ascii() EXACTLY as stock: for each pair of characters, strtol(pair, NULL, 16) becomes one byte (the
 * string ends at the first 0 byte, a pair that does not parse yields 0). Output bounded by cap. */
void co_hex_to_ascii(const char *hex, char *out, size_t cap);

/*@ ---- the PLOAM password (G.984.3: the ONU sends EXACTLY 10 bytes; "text" and "hex" are two human notations of them).
 * The SAME rules run in LuCI (luci-app-gpon tools/gpon.js, the PLOAM-PURE block); both are tested on ONE vector file,
 * omci-utils-ng/src/config_onu/test/ploam_vectors.json (co_test here, port_scoping/scripts/luci_apply_check.py [ploam]
 * there). IMPL_CONFIG_ONU.md §3 F6. */
#define CO_PLOAM_LEN 36
/* co_ploam_bytes results: */
#define CO_PW_SET 0              /* out = the 10 bytes */
#define CO_PW_EMPTY 1            /* no password configured (an empty value in either notation) */
#define CO_PW_E_FMT (-1)         /* the notation is neither "text" (or absent / "") nor "hex" */
#define CO_PW_E_TEXT_CHAR (-2)   /* text: a byte outside printable ASCII 0x20..0x7e */
#define CO_PW_E_TEXT_LONG (-3)   /* text: more than 10 characters */
#define CO_PW_E_HEX_CHAR (-4)    /* hex: a character that is not a hex digit, a separator or a "0x" prefix */
#define CO_PW_E_HEX_LEN (-5)     /* hex: not exactly 10 bytes (20 digits) nor the short "0x" form, or an odd group */
/*@ (gpon.onu.ploam_password_fmt, gpon.onu.ploam_password) -> the 10 bytes on the wire.
 *   text (fmt absent, "" or "text"): 0..10 printable ASCII characters (0x20..0x7e, space included), padded with 0x00.
 *   hex  ("hex"): exactly 10 bytes; case-insensitive; groups separated by spaces, tabs, ':' or '-'; a group is an even run
 *        of digits (pairs) or "0x" + 1-2 digits (one byte — the env's own token form) or "0x" + an even run. Or Nokia's
 *        short SLID (W863, TASKS #642 (3)): the whole value ONE group "0x" + 1-19 digits -> the pairs from the left, an odd
 *        last digit the high nibble, padded with 0x00 to 10 bytes (CIG GponSLID / WebMgr). Without "0x" no padding.
 * An empty value (hex: nothing but separators) is CO_PW_EMPTY. Never logs or keeps the value. */
int co_ploam_bytes(const char *fmt, const char *val, u8 out[CO_PLOAM_LEN]);
const char *co_ploam_error(int code);         /* the reason of a refusal, in English, without the value */
/* 10 bytes -> the notation LuCI shows: printable ASCII followed only by 0x00 padding -> text (returns 0: "text"; ten
 * 0x00 = ""), anything else -> 20 lower-case hex digits (returns 1: "hex"). out cap >= 21. */
int co_ploam_notation(const u8 b[CO_PLOAM_LEN], char *out, size_t cap);
/* the 10 bytes as the hex argument of `sfp_i2c -i11 -X` (20 lower-case digits, no separator); out cap >= 21 */
void co_ploam_hex(const u8 b[CO_PLOAM_LEN], char *out, size_t cap);

/*@ nPassword decoding — the FIX for W467 risk 7 / B3, BYTE-SAFE since the Text/Hex notation. Both forms that occur in the
 * U-Boot env:
 *   CO_NPW_PAIRS  "3030303030…" (even length, hex digits only);
 *   CO_NPW_TOKENS "0x30 0x30 …" (sfp_i2c's form, on both units): tokens 0x<1-2 hex digits> separated by spaces.
 * EVERY byte is decoded — a 0x00 does not end the value (stock's C string did, and lost what followed) — into out[10],
 * fewer than 10 padded with 0x00; *n (may be NULL) = the count decoded. CO_NPW_EMPTY for "" (out = ten 0x00),
 * CO_NPW_BAD when the value is neither form or holds more than 10 bytes (out = ten 0x00). ⚠ CLAUDE.md: the vendor
 * default is recognised by DECODING it, never by a byte test — this function is that decoder. */
enum { CO_NPW_BAD = -1, CO_NPW_EMPTY = 0, CO_NPW_PAIRS = 1, CO_NPW_TOKENS = 2 };
int co_npassword_bytes(const char *env, u8 out[CO_PLOAM_LEN], u32 *n);

/*@ ---- TASKS #465 Phase 2 (W762): the GPON serial and the PLOAM password EXACTLY as the next boot hands them to the driver, so a
 * live apply sets those bytes and no others (W762 §2). Each accepts only a form whose driver bytes are certain; anything else
 * returns -1 and the live apply leaves that value to the next boot.
 * co_sn_boot_wire: the boot's onu step (N; onu.sh's ploam_config) runs `onu gtcsns $nSerial` (the value `sfp_i2c -g`
 *   printed, else env nSerial). The
 *   driver's gtcsns (7.5.1 wrapper .text 0x1a0-0x514; ours drv_onu_cli.c cli_gtc_serial_number_set) turns a 12-byte token that
 *   does not start with "RSISO" into token[0..3] + four hex pairs (onu_strtoul base 16, @0x3d8-0x4bc). Accepted: exactly 12
 *   bytes; the first four printable 0x21..0x7e other than '=' (the value is cut there, as onu.sh's falcon_cut_f2 did) and '*' '?' '[' (the unquoted
 *   expansion would glob); the last eight hex digits (either case); no "-h", "/h", "-?" anywhere (onu_cli_check_help would print
 *   the usage instead of setting it). That is the form sfp_i2c -g writes ("%c%c%c%c%02X%02X%02X%02X"). 0 = out holds the 8 bytes.
 * co_pw_boot_bytes: the boot's onu step (N; onu.sh's gtc_config) runs `onu gtccs 3600000 5 9 10 <7 ploam options> <emergency
 *   stop> $nPassword` (env nPassword, else /etc/config/gpon ploam.nPassword — W922: CO_PW_VENDOR_DEFAULT_WORDS, below).
 *   7.5.1's gtccs scans "%u x12 %bu[10]" and calls gtc_cfg_set only when all
 *   22 conversions succeed (`addiu $3,$zero,0x16` / `beq` @0x5e4-0x5e8); each %bu is onu_strtoul(token, base 0). Accepted:
 *   exactly ten tokens "0x" + 1-2 hex digits (sfp_i2c -g's form), blank-separated — their base-0 value is that hex number.
 *   0 = out holds the 10 bytes.
 * (co_gtccs_words_ok — the seven ploam options before it, one word each, else the scan shifted and no password was set — went
 *  with W1023: the boot hands each through the option registry's validator, src/common/gpon_keys.c, and a refused or empty one
 *  becomes its default.) */
int co_sn_boot_wire(const char *v, u8 out[8]);
int co_pw_boot_bytes(const char *v, u8 out[CO_PLOAM_LEN]);
/*@ W922 (TASKS #657 D2 step 4; DEVIATIONS §G "one store per identity value"): the PLOAM password a boot registers with when neither
 * the configuration (gpon.onu.ploam_password) nor the U-Boot env (nPassword) holds one — the vendor default, ten ASCII '0' (0x30),
 * in the ten-word form gtccs takes. Until W922 it was a STORE, /etc/config/gpon's `ploam.nPassword` (stock2's file shipped this
 * value); retired with its migration (files/gpon_config_migrate: a non-default value the boot used moved into
 * gpon.onu.ploam_password, run once per image and after a restore). Recognised by DECODING it (co_pw_boot_bytes ==
 * "0000000000"), never by comparing bytes with zero (CLAUDE.md). Its three readers: the boot's onu step (boot/cb_steps.c
 * gtc_config), omcid's re-registration (src/omcid/omcid_reload.c), the credential-change check (co_cred_sys.c). */
#define CO_PW_VENDOR_DEFAULT_WORDS "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30"

/*@ ---- W922 (TASKS #657 D2, one store per identity value): THE GPON serial and PLOAM password a boot registers with — ONE rule,
 * three readers: the boot's onu step (boot/cb_steps.c ploam_config / gtc_config), omcid's re-registration
 * (src/omcid/omcid_reload.c omcid_cred_plan) and the credential-change check (co_cred_sys.c cred_inputs). The configuration is
 * the canonical store: a configured value that the driver can take is used AS CONFIGURED; the U-Boot env anchor (nSerial /
 * nPassword) only when the configuration names none (blank) or names one the driver cannot take (unusable). Each reader keeps
 * its own I/O and its own sources after the anchor (the boot: the stored EEPROM serial `sfp_i2c -g` prints, then SPTC + MAC;
 * the password: the vendor default).
 * co_sn_normalise: gpon.onu.nSerial's two notations -> the serial text (stock get_device_info): 16 characters = the vendor id as
 *   8 hex digits + the 8 serial digits -> the 4 vendor characters + the 8; anything else as it is. vendor (may be NULL) = the 4
 *   vendor characters (5 bytes) or "".
 * co_sn_config: the configured serial (the TRIMMED text, NULL = absent) -> the text the boot registers, "VVVVXXXXXXXX" — the 4
 *   characters + the 4 bytes as upper-case hex, exactly what `sfp_i2c -g` prints for the A2 bytes `sfp_i2c -i8 -s` stores
 *   from it (sfp_sn_bytes + get_gpon_sn); usable = co_sn_boot_wire accepts the normalised text. out >= CO_SN_TEXT_LEN.
 * co_pw_config: the configured PLOAM password (gpon.onu.ploam_password_fmt, the RAW gpon.onu.ploam_password) -> the ten words
 *   `onu gtccs` takes, "0x%02x" separated by one space (the form `sfp_i2c -g` mirrors into nPassword), and the 10 bytes.
 *   words cap >= CO_PW_WORDS_LEN. Never logs or keeps the value.
 * Both return CO_ID_SET (out filled), CO_ID_BLANK (none configured), CO_ID_UNUSABLE (configured, but not a value the driver
 * can take: the next source is used). */
#define CO_ID_SET 0
#define CO_ID_BLANK 1
#define CO_ID_UNUSABLE (-1)
#define CO_SN_TEXT_LEN 13
#define CO_PW_WORDS_LEN 192
void co_sn_normalise(const char *ns, char *sn, size_t sncap, char *vendor, size_t vcap);
int co_sn_config(const char *cfg, char out[CO_SN_TEXT_LEN]);
int co_pw_config(const char *fmt, const char *raw, char *words, size_t cap, u8 b[CO_PLOAM_LEN]);

/* `cut -f <field> -d <delim>` of the FIRST line of text (a line with no delimiter is printed whole, as cut does
 * without -s), then atoi() — i.e. get_cmd_output_int("… | cut -f 3 -d '='", 0) when the command produced output. */
int co_cut_atoi(const char *text, char delim, int field);

/* `cat /proc/mtd | grep image | cut -c 31` captured, shell_trim()'d, first character: the first line containing
 * "image" whose 31st byte exists and is not whitespace. Returns that byte, or 0. */
char co_mtd_slot_char(const char *text, size_t len);

/*@ #CLONE-DELTA(los line state) (W812, 2026-10-18; DEVIATIONS §G "LOS pin state from sysfs"): is a sysfs-exported GPIO line
 * DRIVEN LOW? From the texts of its three attributes in the kernel's sysfs ABI (Documentation/ABI/obsolete/sysfs-gpio, kernel
 * 6.18 drivers/gpio/gpiolib-sysfs.c): /sys/class/gpio/gpio<N>/direction reads "in" or "out", value "0" or "1" (the LOGICAL
 * level), active_low "0" or "1" — each with one trailing newline (tolerated, not required). True exactly when direction is
 * "out" and the PHYSICAL level (value XOR active_low) is 0: what `gpio_setup.sh <pin> low` leaves, the state stock2's
 * `grep 'gpio-<pin> ' /sys/kernel/debug/gpio | grep -c lo` == 1 stood for. active_low may be NULL or "" (= 0, the default
 * gpio_setup.sh never changes). Anything unparsable (NULL, another word) is NOT low. Replaces co_gpio_lo_count, the debugfs
 * count: kernel 6.18 numbers each debugfs line within its chip (gpiolib_dbg_show: `gpio` starts at 0 per chip; 6.12 started
 * it at gdev->base), so "gpio-<gpiolib number> " matched nothing on 6.18 (r645 onward) and every disable "failed"; the count
 * also took the label "los" for the level "lo". */
bool co_gpio_driven_low(const char *direction, const char *value, const char *active_low);

/* Line iterator over a buffer: returns the next line start (NULL at the end) and its length (without '\n'). */
const char *co_next_line(const char *text, size_t len, const char *cur, size_t *llen);

/*@ (r626 D4: the MTD guard's /proc/mtd name and installed-exe rules are lib/mtd's mtd_name_of and omng_env.h's omng_exe_is —
 * one copy, shared with sfp_i2c. config_onu's policy: "(deleted)" refused.) */

/* the LCT address in the form U-Boot's env carries it (`ipaddr` / `netmask` / `gatewayip`, which `addip` hands
 * every slot as `ip=` and the boot's lct step (C) copies into network.lct at each boot). A FIX of stock2's apply_lct_ip /
 * apply_lct_gateway, which copied the raw option, so LuCI's CIDR form ("192.168.1.5/24") went into `ipaddr` verbatim and
 * lct.sh then dropped it.
 * co_lct_ip4: one dotted quad as the lct step accepts it (four fields of 1-3 digits, each < lim: 255 for an address, 256 for a
 * mask), written to out in canonical decimal ("010" -> "10"); false = not one (out = "").
 * co_lct_addr: ipaddr = network.lct.ipaddr as `uci get` joins it — LuCI's plain form "a.b.c.d" (the mask is then netmask =
 * network.lct.netmask, "" when absent) or its CIDR list form, entries "a.b.c.d/nn" (nn 0..32) or "a.b.c.d/m.m.m.m" separated
 * by spaces; the FIRST entry is the one `ip=` can carry. addr = "a.b.c.d", mask = the dotted netmask ("" when none is known or
 * the netmask option is not one). false = no address the lct step would accept: nothing may be written then. */ /*@ TASKS #418 */
bool co_lct_ip4(const char *s, size_t len, u32 lim, char *out, size_t cap);
bool co_lct_addr(const char *ipaddr, const char *netmask, char *addr, size_t acap, char *mask, size_t mcap);

/* THE LCT GATEWAY RULE: is `gw` a gateway netifd can install a default route through on the LCT? It must be a HOST of
 * one of the LCT's own IPv4 subnets other than the unit itself — not 0.0.0.0, not outside every subnet, not a subnet's
 * network or broadcast address (prefixes up to /30; a /31 has neither, a /32 has no other host). Stock's env default
 * 192.168.2.0 (Huawei's factory value) fails twice: another subnet, and its network address. netifd keeps such a gateway in
 * the interface's status (LuCI's Overview shows it) while the kernel refuses the route.
 * ipaddr / netmask as co_lct_addr reads them (network.lct.ipaddr joined by `uci get`: a plain address takes `netmask`; a CIDR
 * entry its own prefix), but EVERY entry of the list counts (netifd puts them all on lct0). The prefix is netifd's own reading
 * of a mask (parse_netmask_string: its leading one bits); an entry without a usable mask is a /32, netifd's default.
 * The gateway itself: four dotted decimal fields each < 256 (a usable host may hold a 255 field, 10.0.255.1/8). The writers
 * of the U-Boot env apply the lct step's narrower `ip=` rule (co_lct_ip4, each field < 255) on top.
 * Returns CO_GW_OK with out = the canonical address, else the reason (out = ""). One rule for the three places that decide a
 * gateway: the boot's lct step (C, co_lct_gw in process), config_onu's Save & Apply into the env (apply_lct_net) and the restore
 * (src/unit_env/ue_core.c pass_lct) — an unusable gateway is treated everywhere as NO gateway. */ /*@ W861 */
enum { CO_GW_OK = 0, CO_GW_ABSENT, CO_GW_NOT_IPV4, CO_GW_NO_ADDRESS, CO_GW_ZERO, CO_GW_SELF, CO_GW_NETWORK, CO_GW_BROADCAST,
       CO_GW_OUTSIDE };
int co_lct_gw(const char *ipaddr, const char *netmask, const char *gw, char *out, size_t cap);
/* the reason as plain words for a log line ("it is the network address of the LCT subnet"); "" for CO_GW_OK */
const char *co_lct_gw_why(int v);


/*@ ---- THE MAC HOME PLAN — #CLONE-DELTA(MAC one home) (a tester's r682 note, 2026-11-21: "network.@device[0].macaddr wins over
 * network.lct.macaddr"; its second reader; DEVIATIONS §G "MAC one home"). The rule and the ONE resolver every reader asks:
 * src/common/omng_mac_home.h. This plan makes one configuration so, for ONE interface (iface, e.g. "lct") on its netdev (e.g.
 * "lct0"); the same function serves both interfaces of ours (omng_mac_home.h OMNG_MAC_IFACES) — no per-interface arm:
 *   1  the section netifd uses for the netdev — the LAST `config device` naming it (omng_mac_home_find) — is RENAMED IN PLACE
 *      to `<netdev>_dev` (its position, its options and their order, and every @device[N] index unchanged); every other
 *      `config device` naming the netdev (netifd ignores it) is deleted;
 *   2  the interface's own `macaddr` is deleted; its value moves into the home only where it was the one in force: the home
 *      holds no usable MAC and it is usable (lct: r682's resolver then programmed it into the filter and onto the netdev; host:
 *      the netdev carried nothing — the device section in force — while omcid's filter admitted it; N3.md §2, per shape);
 *      a usable MAC in the home wins (netifd's, LuCI's, and what omcid told the OLT in ME 134);
 *   3  no `config device` names the netdev: nothing is done (netifd then reads the interface's own device options — mtu
 *      included — so making a section would switch them all off; the resolver reads the interface's macaddr then);
 *   nothing is done either, with `why` said, when the netdev is no plain name or a section called `<netdev>_dev` exists that
 *   is not a `config device` naming the netdev (N4: one that IS, but is not the last, is one of the ignored sections of 1 —
 *   deleted, and the last one renamed: until N4 it refused the plan and left the home's key on the section netifd ignores).
 * Idempotent: a configuration already so plans nothing. co_mac_home_plan decides on the model; co_mac_home_apply makes the
 * decision on the SAME model — config_onu `mac_home` runs both inside ONE locked commit (ucf_commit_edit), for both interfaces. */
enum { CO_MH_IF_NONE = 0, CO_MH_IF_DROPPED, CO_MH_IF_MOVED };   /* what became of network.<iface>.macaddr */
/* what a dropped network.<iface>.macaddr held (N4: the log line says that, not whether it was "in force") */
enum { CO_MH_DROP_SAME = 0, CO_MH_DROP_UNUSABLE, CO_MH_DROP_DIFFERS };
struct ucf_pkg;
struct ucf_sec;
struct co_mh_plan {
	char iface[16], netdev[32], home[40];   /* home = netdev + "_dev" */
	struct ucf_sec *sec;                 /* the section netifd uses (valid for the planned model only); NULL = nothing to do */
	bool rename;                         /* it is renamed to `home` */
	u32 dups;                            /* further `config device` sections naming the netdev, deleted */
	int iface_mac;                       /* CO_MH_IF_* */
	int dropped;                         /* CO_MH_DROP_* (CO_MH_IF_DROPPED): the copy was the home's address, no usable one, or
					      * a usable OTHER address than the home's usable one */
	u8 dropped_mac[6];                   /* that other address (CO_MH_DROP_DIFFERS) — compared, never logged */
	char moved[64];                      /* the value moved (CO_MH_IF_MOVED) */
	char why[160];                       /* nothing done, and why ("" = done or nothing due) */
};
/* plan for iface on netdev; 0 (p filled; p->sec NULL = nothing to do). Never fails. */
int co_mac_home_plan(struct ucf_pkg *net, const char *iface, const char *netdev, struct co_mh_plan *p);
/* how many changes the plan makes (0 = nothing to do) */
u32 co_mac_home_changes(const struct co_mh_plan *p);
/* make the plan on the model it was planned on: > 0 changed, 0 nothing, < 0 a ucf error (the model may be half-changed:
 * the caller's transaction then writes nothing) */
int co_mac_home_apply(struct ucf_pkg *net, const struct co_mh_plan *p);
/* the log line of a plan that was COMMITTED ("" = nothing to say): what was done, by option names, never a MAC value.
 * A removed copy holding ANOTHER usable address than the home's is said as such, with the key that would use it; ethaddr = the
 * boot loader's (the env's, NULL = not known): only when it holds exactly that address does the line say a reset to defaults
 * starts from it */ /*@ D12 */
bool co_mac_home_note(const struct co_mh_plan *p, const char *label, const char *ethaddr, char *out, size_t cap);

/*@ the result of writing a line's gpiolib number to /sys/class/gpio/unexport (len bytes; io_write_all's return): true when the
 * line is released — written, or -EINVAL, the kernel's answer for a line nobody exported (gpiolib's unexport_store; measured on
 * the spare's 6.18 kernel 2026-10-23: "write error: Invalid argument", nothing changed) — so nothing is left to release.
 * Any other error is a failure. */
bool co_unexport_done(long written, long len);

/*@ TASKS #666 / #672 (W975, W970 §1.2) — THE OMCC versions omcid presents as configured (stock2's one-hot mapping, OMCID-FIX(omcc
 * a3 and later) and OMCID-FIX(omcc 80 and 81) included): 128-134 (0x80-0x86), 150 (0x96), 160-164 (0xA0-0xA4), 176-180
 * (0xB0-0xB4). ONE list: omcid's omcid_omcc_known (omcid_me_equip.c) and config_onu's coherence check below read it. */
bool co_omcc_known(u32 v);
/* the attribute-mask bit omcid runs at OMCC version v — one row of co_pure.c's OMCC table per version above
 * (stock2's one-hot mapping with omcid's two fixes); 0 = not a version the module presents. ONE table: the list above, omcid's
 * omcid_omcc_version_set and the library compiler (src/presets/gen_oem_classes.py omcc_bit reads the rows from co_pure.c) */ /*@ W1334 part M28 */
u32 co_omcc_bit(u32 v);
/*@ TASKS #707 (W1109, DATA: stock omcid's omcc_version_set 0x408318-0x40836c, stock2's and the right.com.cn rel250925's alike):
 * what 7.5.1 told the OLT for any other code — every refusal of an OMCC version says it, in these words (gpon_keys.c gk_check,
 * co_omcc_check, config_onu's coherence line, omcid's log and reload refusal). Ours refuses such a code and runs as if the
 * option were empty (omcid_config.c omcc_bad) */
#define CO_OMCC_STOCK_ELSE "the original firmware sent 130 (0x82) for any other code"
/*@ the identity's coherence at selection (TASKS #666: config_onu refuses at a Save & Apply an identity omcid cannot build as
 * configured): omcc = gpon.onu.omcc_version as configured ("" = absent: omcid's default 160). 0 = coherent; -1 = an OMCC version
 * omcid would NOT present (not a decimal number 0-255, or one stock2's mapping folds into 0x82 — omcid ignores it, as if the
 * option were empty), *why = one plain sentence. */
int co_omcc_check(const char *omcc, char *why, size_t cap);

#endif
