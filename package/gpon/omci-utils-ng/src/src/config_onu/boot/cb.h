/* SPDX-License-Identifier: GPL-2.0-only */
/*@ cb.h — `config_onu boot` (TASKS #657 step B, W884 §4, W888): the native bring-up's SYS half.
 *
 *   cb_main.c   the verb (`config_onu boot early|chain|lan|ocal|stop|--plan`), the stage runner's callbacks, the backstop
 *   cb_steps.c  ONE function per replaced init script, called in W884 §4.2's order (cb_pure.c CB_PLAN)
 *   cb_sys.c    the shell's plumbing in process: files, the U-Boot env as `fw_printenv` prints it, config_get, the driver
 *               wrappers (onu.sh's / optic.sh's `onu()` / `optic()` failure rules), children, the bounded /dev/optic0 wait
 *   cb_pure.c   the text rules (host-tested: boot/test/cb_test.c)
 * Every driver word is sent through config_onu's own CLI (co_onu_cli / co_optic_cli: FIO_*_CLI on its fd) with the exact text
 * the CLI front end builds; `optic config_apply` is optic_cal_apply_ex, the engine the optic applet runs. The sandbox builds
 * (config_onu.sbx / .vie) send config_apply as the CLI word instead, so the box's `optic` program records it. */
#ifndef CB_H
#define CB_H

#include "co_sys.h"
#include "co_pure.h"
#include "cb_pure.h"
#include "proc/proc.h"           /* PROC_INHERIT / PROC_NULL for co_run_io */
#include "base/base.h"
#include "../../common/omng_paths.h"

/* config_onu.c: the verbs the boot steps run in process */
void co_report_retired(void);          /* the retired options that are set, said in the log (a detached child) */
int co_cmd_init(void);                 /* `config_onu init` (its exit code) */
void co_cmd_lct_env(void);             /* the U-Boot env's LCT address made equal to network.lct (apply_lct_net) */ /*@ W1036 */
int co_boot_verb(int argc, char **argv);
void cb_doc_write(void);               /* boot.json again (the hold, co_hold.h, changed after the start) */

/* ---- cb_sys.c ---- */
#define CB_SFP_I2C OMNG_BIN_SFP_I2C
#define CB_STICK_ID OMNG_BIN_STICK_ID
#define CB_T_SFP 120000                /* a sfp_i2c child: it waits up to 60 s for the env lock itself (sfp_env.h) */
#define CB_T_TOOL 120000               /* omci_assist, the recover_goi pipeline */
#define CB_T_NET 60000                 /* uci, ubus (its own default time-out is 30 s), ip, ifup */

bool cb_exists(const char *p);         /* [ -e P ] */
bool cb_is_reg(const char *p);         /* [ -f P ] */
bool cb_nonempty(const char *p);       /* [ -s P ] */
bool cb_exec_ok(const char *p);        /* [ -x P ] */
/* the file's text, NUL-terminated (a NUL inside ends it, as $(cat) drops them); -1 when it cannot be read */
long cb_read(const char *path, char *buf, size_t cap);
/* `$(cat P 2>/dev/null)`: the text with trailing newlines stripped, "" when unreadable */
void cb_cat(const char *path, char *out, size_t cap);
void cb_out(const char *fmt, ...) ATTR_PRINTF(1, 2);           /* the script's echo: stdout */
/* `echo TEXT > P`: open(O_WRONLY|O_CREAT|O_TRUNC) and write TEXT + "\n"; a failure is said on stderr. 0 or -errno */
int cb_echo_to(const char *path, const char *text);
/* `fw_printenv NAME 2>&-` captured ("NAME=value", "" when absent / unreadable), then falcon_cut_f2 */
void cb_env_f2(const char *name, char *out, size_t cap);
/* `config_get v SECTION OPTION [DEFAULT]` / `uci -q get KEY`: the value without the blanks at either end (gpon_keys.h BLANKS,
 * the reader's half of the one rule — the scripts' unquoted expansion dropped them too); def NULL = no default. The PLOAM
 * password is never read through it (raw: a space is a character of it) */ /*@ W1036 */
void cb_cfg(const char *key, const char *def, char *out, size_t cap);
/* the words of an argv for a child: literals and the fields of an unquoted expansion */
struct cb_argv { const char *v[48]; char buf[2048]; u32 n, used; };
void cb_argv_init(struct cb_argv *a);
void cb_arg(struct cb_argv *a, const char *w);
void cb_arg_split(struct cb_argv *a, const char *v);
/* the onu wrappers: CB_ONU_LOG = onu.sh / lan.sh / lct.sh (`logger -s -p daemon.err -t "[onu]" "onu $* failed: $result"`),
 * CB_ONU_LAN = lan.sh's (the same, plus its `V=1` debug echoes), CB_ONU_ECHO = load_ocal.sh's (`echo "onu $* failed: …"`).
 * true = the verb succeeded by the wrapper's rule */
enum { CB_ONU_LOG, CB_ONU_LAN, CB_ONU_ECHO };
/*@ OR'ed into `how`: a failure line names the VERB only, never its arguments (W898 N3: gtccs carries the PLOAM password words) */
#define CB_ONU_SECRET 0x100
bool cb_onu(const struct cb_cmd *c, int how);
/* optic.sh / load_ocal.sh `optic()`: on failure `echo "optic $* failed: $result"` (stdout) */
bool cb_optic(const struct cb_cmd *c);
/* `onu w1 w2 …` given as ONE literal string of the script (no expansion in it) */
bool cb_onu_lit(const char *words, int how);
/* D-2: [ -e /dev/optic0 ] polled every 20 ms for at most 10 s (optic.sh spun on it without a bound) — the stage runner's
 * wait before step O (cb_main.c) */
#define CB_OPTIC_WAIT_MS 10000u
#define CB_OPTIC_STEP_MS 20u
/* the board name (lib/falcon.sh falcon_board_name), read once */
const char *cb_board(void);
/*@ W898 N9: the step's failures — a driver verb that failed by its wrapper's rule (counted by cb_onu / cb_optic) or another
 * failure the step reports (cb_fail); a step returns cb_step_rc(): 0 none, 1 some (its forked child's exit code) */
void cb_fail(void);
u32 cb_failures(void);
static inline int cb_step_rc(void) { return cb_failures() ? 1 : 0; }
/*@ W1023: a configured driver argument THE validator refused (gpon_keys.c gk_check) — the step used `used` instead. One line per
 * refusal into the boot's record (boot.json `refused[]`, STATUS_SCHEMA §35); the step logs the plain line itself. Never a
 * credential (the bring-up's validated options are timers, ids and switches; the PLOAM password is not one of them). */
void cb_refused(const char *key, const char *value, const char *used, const char *why);
/*@ W898 N3: the driver reply buffer zeroed (after a verb that carried a credential) */
void cb_wipe_reply(void);

/* ---- cb_steps.c: one per replaced script; each returns its exit code (cb_step_rc) ---- */
bool cb_agent_pending(void);          /* step A has something to do: an open experiment, or a history not masked yet */
int cb_step_agent(void);
int cb_step_unaligned(void);          /* U  unaligned_action.sh (S15 -> gpon_early) */
int cb_step_eeprom_early(void);       /* E0 sfp_eeprom_early */
int cb_step_model(void);              /* M the system's model from the detection */ /*@ W1291 */
int cb_step_recover_goi(void);        /* R  recover_goi.sh */
int cb_step_init(void);               /* I  config_onu (start) */
int cb_step_optic(void);              /* O  optic.sh */
int cb_step_onu(void);                /* N  onu.sh */
int cb_step_tx_pins(void);            /* T  pin_cfg.sh: the TX pins, the module-present pin */
int cb_step_pins(void);               /* P  pin_cfg.sh: the LOS pin */
int cb_step_lan(void);                /* L  lan.sh */
int cb_step_lct(void);                /* C  lct.sh: the LCT port's driver settings, the host netdev's MAC */
int cb_step_lct_addr(void);           /* D  lct.sh: the LCT address, netifd */
int cb_step_host_pin(void);           /* H  lan_link_mode */
int cb_step_ocal_env(void);           /* B  load_ocal.sh service_started */

#endif
