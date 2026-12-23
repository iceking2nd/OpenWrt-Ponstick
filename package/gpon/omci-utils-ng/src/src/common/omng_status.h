/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_status.h — the common status envelope of omci-utils-ng (task #452 step 1, W481, 2026-09-25).
 *
 * Every producer (monitor, the EEPROM monitor — sfp_i2c, a module of omci_ngd since W933 —, omci_ngd) publishes ONE JSON
 * document under OMNG_STATUS_DIR:
 *
 *   {"schema":"omci-ng/1","tool":"<tool>","version":"<version>","pid":<int>,
 *    "<tool>":{ ...the producer's section... },
 *    "uptime_s":<int>,"updated_s":<int>}
 *
 * uptime_s = the producer's own uptime and updated_s = CLOCK_MONOTONIC seconds (the system's /proc/uptime clock on
 * these units), both taken when the file is WRITTEN. They are the last two keys so a producer can compare everything
 * before them with the previous document and skip the write when nothing else changed (the "bytes identical" rule).
 * Contract: port_scoping/omci_utils/STATUS_SCHEMA.md. ⛔ No raw OMCI bytes and no goi value, ever. A credential (a PLOAM
 * password, a key fragment, a credential-named /proc/cmdline value) appears ONLY under a field the schema classes
 * `secret`, inside an object marked "secret": true (TASKS #521: LuCI shows everything; every stripper removes it in every
 * mode and every exporter masks it); never in any other field.
 *
 * PURE tier (JSON text) + a MIPS-only writer (temp file in the same directory + rename; the directory is created on
 * demand, so a producer never depends on omci_ngd having run).
 */
#ifndef OMNG_STATUS_H
#define OMNG_STATUS_H

#include "base/base.h"
#include "str/str.h"

#define OMNG_SCHEMA     "omci-ng/1"
#define OMNG_STATUS_DIR "/var/run/omci-ng"
/* there while the PON line is held down because the settings could not be used (config_onu/co_hold.h, its one writer) */
#define OMNG_LINE_HOLD_SETTINGS OMNG_STATUS_DIR "/line_hold.settings"
/* there while it is held down for gpon.onu.failsafe_delay: the uptime in ms at which that ends */
#define OMNG_LINE_HOLD_FAILSAFE OMNG_STATUS_DIR "/line_hold.failsafe"

/*@ omcid's three status documents (W1334 §5.6 THE STATUS DOCUMENTS, W1408 ruling 8, W1419 P1): ONE subject a document, ONE
 * bound each. The bound is the size of the buffer omcid renders the document into and every bounded reader reads it with — so a
 * document is at most _MAX - 1 bytes (the strbuf and io_read_file both keep one byte for the terminator). Each bound is proven
 * at the document's worst reachable state, over every shipped device (omcid/test/omcid_test_profile.c
 * t_persona_docs_size_omcid / _persona / _owner); a member added to a document re-runs its test.
 *   omcid.json    THE DAEMON: the envelope and the `omcid` section (STATUS_SCHEMA §24) — what the monitor's stuck check and
 *                 omci_ngd read (the pid, the OMCI counts, the OLT)
 *   persona.json  THE IDENTITY: the same envelope (tool "omcid", the writer's pid: a reader judges "the omcid that wrote it
 *                 runs" on the document it reads) and the member `persona` (STATUS_SCHEMA §24.1) — the reboot path's Dying
 *                 Gasp decision, the agent, the assistant, `omng profile`, the MIB view, the pages, the logger
 *   owner.json    THE OWNER'S SETTINGS AS READ: the same envelope and the member `owner` {changes[], changes_n} (STATUS_SCHEMA
 *                 §24.3) — every item the owner set of what the OLT sees and what became of it; a text THE validator refuses
 *                 is named by its option, its place and the validator's words, never quoted. Read by the agent (doc:owner, a
 *                 try's preview) and the host tools — by no page */
#define OMNG_OMCID_DOC       OMNG_STATUS_DIR "/omcid.json"
#define OMNG_OMCID_DOC_MAX   16384u
#define OMNG_PERSONA_DOC     OMNG_STATUS_DIR "/persona.json"
/*@ persona.json's bound is WHAT CAN EXIST (W1334 part O6b (8)): an installed model document at every cap of the loader, each
 * cell a value with its words at the loader's bound, under the largest shipped family or OEM table — 78,452 B measured
 * (t_persona_docs_size_installed prints the room); the shipped devices' worst is about 35 KB. Readers take it whole at this
 * define: omcid's writer, the reboot path's Dying Gasp reader (omng_line.c), the unit tests; the logger's collection and the
 * agent's `get file:` follow it with caps of their own (STATUS_SCHEMA §24.1) */
#define OMNG_PERSONA_DOC_MAX 98304u
#define OMNG_OWNER_DOC       OMNG_STATUS_DIR "/owner.json"
#define OMNG_OWNER_DOC_MAX   65536u

/* A JSON string of the n bytes at s (stops early at a NUL): '"' and '\\' escaped, bytes < 0x20 and >= 0x7f as
 * \u00XX (a byte is one code point, never UTF-8 decoded, so the output is always valid JSON). */
void omng_json_strn(strbuf *sb, const char *s, u32 n);
void omng_json_str(strbuf *sb, const char *s);
void omng_json_bool(strbuf *sb, bool v);   /* true / false */
/* `"key":` */
void omng_json_key(strbuf *sb, const char *key);
/* `,"key":N` (no comma when !comma) — slot_inspect's and uboot_inspect's documents */
void omng_json_kv_u(strbuf *sb, const char *k, u64 v, bool comma);
/* `,"key":true|false`, or null when !known — flash_health's and slot_verify's documents */
void omng_json_kv_tri(strbuf *sb, const char *k, bool known, bool v);

/* The envelope head: {"schema":…,"tool":…,"version":…,"pid":N — the caller appends ,"<tool>":{…} */
void omng_env_open(strbuf *sb, const char *tool, const char *version, s32 pid);
/* The envelope tail: ,"uptime_s":N,"updated_s":N}\n */
void omng_env_close(strbuf *sb, u32 uptime_s, u32 updated_s);

/*@ W1038 (R4 #4): a document holding a field STATUS_SCHEMA classes `secret` (a credential: the PLOAM password, an Encryption_Key
 * fragment, the GPON serial, a /proc/cmdline token) is ROOT-ONLY — mode 0600 — while every other document stays 0644. The image
 * has unprivileged users (dnsmasq, ntp, logd, ubus): a compromise of one must not read the ISP's credentials. Every reader of
 * the documents runs as root (rpcd and the LuCI pages through it, the logger, the agent's HTTP door through rpcd, omci_assist,
 * the CLI), and inside the unit nothing is masked (D12/D38): only who may read the file changes. The schema's §1 table says
 * which documents are secret-mode. */
#define OMNG_STATUS_MODE 0644u
#define OMNG_STATUS_MODE_SECRET 0600u

#if defined(__mips__)
/* Replace `path` with buf[0..len): write path.tmp (O_TRUNC, OMNG_STATUS_MODE — fchmod()ed, so a temp left by an older
 * writer cannot keep a wider mode), rename over path. No fsync (tmpfs; the file dies with the boot). If the directory is
 * missing it is created (mkdir -p of the path's parent) and the write retried once. Returns 0 or -errno; a failed write
 * leaves the old file and removes the temp. omng_status_write_mode: the same with the file's mode (OMNG_STATUS_MODE_SECRET). */
int omng_status_write(const char *path, const char *buf, u32 len);
int omng_status_write_mode(const char *path, const char *buf, u32 len, u32 mode);
/* this process's CPU time in ms (0 when the clock fails) and its peak resident set (VmHWM) in KiB (-1 when unreadable): a
 * one-shot reader's cost members (slot_inspect, uboot_inspect) */
u32 omng_cpu_ms(void);
s32 omng_rss_peak_kb(void);

/* One producer's published document: the bytes BEFORE the envelope tail are remembered, and omng_publish writes
 * only when they differ (or force). last must hold the largest body the producer renders. */
struct omng_pub {
	const char *path;
	u64 t0_ms;            /* producer start, mono_ms() */
	u32 uptime_div_ms;    /* uptime_s = (now - t0_ms) / this; 0 = 1000. Only monitor_sim (a fast test clock) sets it */
	char *last;
	u32 cap, len;
	bool valid;           /* last[] holds the body of the document on disk */
	u32 writes, skipped, failures;
	/*@ TASKS #657 C1/C3 (W895): the envelope tail of the newest document closed for a write (written, or its write failed),
	 * byte for byte — the caller's body + these bytes = the text the file holds (a method can hand it out with no read) */
	char tail[48];
	u32 tail_len;
	u32 mode;             /* the file's mode: 0 = OMNG_STATUS_MODE; OMNG_STATUS_MODE_SECRET for a document with a secret field */
};
/* doc holds the body (omng_env_open + sections, NO tail) and must have room for the tail (40 bytes). Returns 1
 * written, 0 identical (not written), < 0 -errno (the doc overflowed, or the write failed). On return doc holds
 * the body only again. Reads the clock only when it writes. Once the tail is closed (1, or a failed write) p->tail holds it. */
int omng_publish(struct omng_pub *p, strbuf *doc, bool force);
#endif

#endif
