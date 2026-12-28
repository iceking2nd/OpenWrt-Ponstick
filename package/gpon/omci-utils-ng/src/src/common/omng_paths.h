/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_paths.h — THE path registry of omci-utils-ng's C code (TASKS #657 D1, W932): every program, script and file of OUR
 * installed layout that C code names is spelled HERE and nowhere else; gate 2kr (port_scoping/scripts/opt_lantiq_check.py)
 * fails on the vendor directory anywhere outside this file's vendor release-file definition.
 *
 * THE PROGRAM (TASKS #492, DESIGN_OMNG_492.md §3): every tool is an applet of /usr/sbin/omng and runs through a symlink, so
 * /proc/self/exe of any tool on the unit is OMNG_PROGRAM_PATH. The env-write guards of config_onu and sfp_i2c require EXACTLY it
 * (W487 F2: a copy elsewhere — /tmp, an install tree, the overlay, a copy at a tool's other path — may never write the U-Boot
 * environment).
 *
 * THE LAYOUT (OpenWrt's): administrator commands and daemons in OMNG_SBIN; programs run only by other programs (procd, omcid,
 * the monitor, rpcd) in OMNG_LIBEXEC. The vendor's program directory /opt/lantiq/bin is not on the image at all (W941, the user
 * 2026-10-27: its 27 compatibility symlinks, kept from TASKS #657 D1 to r665, were removed — no program of ours called through
 * them, and one way of naming each program is the rule). */
#ifndef OMNG_PATHS_H
#define OMNG_PATHS_H
#define OMNG_PROGRAM_PATH "/usr/sbin/omng"

#define OMNG_SBIN "/usr/sbin/"                         /* administrator commands: omng's applets, omcid, the donor tools */
#define OMNG_LIBEXEC "/usr/libexec/omci-ng/"          /* internal programs: run by procd, omcid, the monitor, rpcd only */

/* the note in RAM that an upgrade stops the services next, or that a restart has: its time, whole seconds of /proc/uptime
 * (omng_line.h omng_line_upgrade_near) */
#define OMNG_UPGRADE_NOTE "/var/run/omci-ng/upgrade_begins"

/* mod_onu's word to the OLT before a restart: "on" / "off", and "now" for at once (omng_line.h) */
#define OMNG_GOODBYE_PARAM "/sys/module/mod_onu/parameters/dying_gasp"
/* mod_onu's own switch of the PON line, "on" / "off" */
#define OMNG_PON_LINE_PARAM "/sys/module/mod_onu/parameters/pon_line"
/* the lock every job that writes the flash holds while it runs (flash_map, flash_test) */
#define OMNG_FLASH_LOCK "/var/lock/omng_flash_test.lock"
#define OMNG_BIN_CONFIG_ONU OMNG_SBIN "config_onu"
#define OMNG_BIN_OMCI_TRACE OMNG_SBIN "omci_trace"
#define OMNG_BIN_OMCID OMNG_SBIN "omcid"
#define OMNG_BIN_ONU OMNG_SBIN "onu"
#define OMNG_BIN_OPTIC OMNG_SBIN "optic"
#define OMNG_BIN_SFP_I2C OMNG_SBIN "sfp_i2c"
#define OMNG_BIN_STICK_ID OMNG_SBIN "stick_id"
#define OMNG_BIN_GPIO_SETUP OMNG_SBIN "gpio_setup.sh"
#define OMNG_BIN_MONITOR OMNG_LIBEXEC "monitor"
#define OMNG_BIN_DEBUG OMNG_LIBEXEC "debug"
#define OMNG_BIN_OMCI_ASSIST "/usr/bin/omci_assist"  /* the Connection assistant (ucode, package omci-utils-ng-assist — optional) */
#define OMNG_BIN_FW_PRINTENV OMNG_SBIN "fw_printenv"   /* uboot-envtools: the boot loader's settings, read */
#define OMNG_BIN_UCODE "/usr/bin/ucode"
/* the agent API's write verbs and THE trial mechanism, the journal (ucode, package omci-utils-ng-assist — optional): `omng
 * profile import` tries an imported profile through it */ /*@ W1189 §1.7 */
#define OMNG_AGENT_PROG "/usr/share/omci-ng/agent/agent.uc"

/* the shipped ONT models: the index personas.json, oem_tables/, mib_rows/ */
#define OMNG_LIBRARY_DIR "/usr/share/omci-ng/"

/* the owner's installed models: x_<name>.json, ONE file each (its template and rows inline)
 * + its.use record, at most four, written and removed only by `omng profile`; omcid's library loader reads them beside the
 * shipped library. r682 / r683's /etc/omci-ng/profiles is the cleaner's alone (config_onu gpon_config_migrate). Under
 * /etc/omci-ng: kept across a sysupgrade (keep.d omci-ng) and in a backup */ /*@ W1189 §1.2, §1.7; W1334 part O6b */
#define OMNG_MODELS_DIR "/etc/omci-ng/models"

/* the GitHub issue backend: the program (rpcd luci.gpon gh_* and `omng agent issue --submit` run it), the
 * owner's GitHub login (the device flow's OAuth token, 0600: outside /etc/omci-ng — kept by sysupgrade and in every backup —
 * and outside /var/run/omci-ng — the logger collects that; in no keep.d list: a sysupgrade or a restored backup does not carry
 * it), a login waiting for the owner's code (RAM: a reboot ends it) and their lock, the pinned roots (gh_issue_ca.pem), the
 * image's release file */ /*@ TASKS #764, W1274 */
#define OMNG_BIN_GH_ISSUE OMNG_LIBEXEC "gh_issue"
#define OMNG_GH_TOKEN "/etc/omci_github.token"
#define OMNG_GH_PENDING "/var/run/omci_github.login"
#define OMNG_GH_LOCK "/var/run/omci_github.lock"
#define OMNG_GH_LAST "/var/run/omci_github.last"          /* the last post (a retry of the same words within 10 min answers it) */
#define OMNG_GH_CA "/usr/share/omci-ng/gh_issue_ca.pem"
#define OMNG_GH_JOB "/var/run/omci_github.job"            /*@ the send (one at a time): action, start, answer (TASKS #777 R2) */
#define OMNG_GH_JOB_LOCK "/var/run/omci_github.job.lock"  /* held for the whole send, by gh_issue or its --detach child */
#define OMNG_GH_JOB_IN "/var/run/omci_github.job.in"      /* a --detach send's input, read once by the child */
#define OMNG_RELEASE "/etc/peterpon_release"                /* the image's identity: read with omng_release_get (omng_release.h) */
#define OMNG_OS_RELEASE "/usr/lib/os-release"               /* base-files' os-release(5): the same reader */
/*@ the PON logger's own state (pon_watch.json: pid, pack_seq, personal, pack_file) and its report's default path (the one file
 * LuCI's cgi-io ACL grants) — the agent's report / issue verbs and gh_issue read them */
#define OMNG_PONWATCH_DOC "/var/run/pon_watch.json"
#define OMNG_PONWATCH_PACK "/tmp/pon_report.tgz"
/* the logger program — gh_issue's foreign session is exported by ITS no-consent export
 * (`pon_watch --scrub-omci FILE`: the one scrubber) — and the foreign session's own directory (0700, RAM; one session at a time:
 * a new id replaces it) */ /*@ W1446 part RP (TASKS #871) */
#define OMNG_BIN_PON_WATCH OMNG_SBIN "pon_watch"
#define OMNG_GH_FOREIGN "/tmp/omci-ng-foreign"

/* The package manager's per-package file lists (apk: <dir>/<package>.list, one installed path per line, shipped in each package):
 * the GPON userland's name list — pon_watch's BUILD.txt hashes every program the GPON packages install. */ /*@ W941 */
#define OMNG_APK_LISTS "/lib/apk/packages"

/* The VENDOR's release file: read only as one of the release files of a slot that may hold a foreign (stock) image
 * (slot_inspect; ocal's vendor read). Our image does not carry it. */
#define OMNG_VENDOR_IMAGE_VERSION "/opt/lantiq/image_version"
#endif
