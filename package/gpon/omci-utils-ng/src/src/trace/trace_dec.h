/* SPDX-License-Identifier: GPL-2.0-only */
/*@ trace_dec.h — the reader and the decoder of the OMCI recording (TASKS #486 P1, port_scoping/isp_compat/DESIGN_COMPAT_ASSISTANT.md
 * §2.3). PURE tier: no syscall, so the host tests link it as is.
 *
 * ONE FORMAT (W1352): OUR omcid's own log (src/common/omci_log.h, "format 3": /var/run/omci-ng/omci.log and the logs omcid
 * keeps beside it) — whole messages, the time in ms, who made the message. The old hook library's version-2 ring has had no
 * writer since TASKS #632 N2.6 and no reader since W1352; a filed report holds omci_trace's TEXT, which tools parse as text.
 * (A record's before-image slot, omci_log.h `blen`, is not read: no writer since TASKS #672 — W1353.)
 *
 * Reader: trc_load checks a mapped recording and takes a consistent snapshot (omci_log.h's), trc_select picks --since /
 * --last, trc_get fills one record.
 * Decoder: message type, result, class names (G.988) and, for the classes of DESIGN §3.3 that are listed in
 * trc_attr_table, the attribute values in mask order; a Create request's set-by-create values in attribute order for every
 * class OUR omcid lets the OLT create (trc_sbc_table, W996). Renderers write ONE record into an strbuf (text, JSON, raw, pcap),
 * so the CLI streams any number of records through a small buffer.
 * Notes and the name sources: port_scoping/isp_compat/IMPL_P1_RECORDER.md. */
#ifndef TRACE_DEC_H
#define TRACE_DEC_H

#include "omci_wire.h"
#include "omci_cred.h"
#include "omci_log.h"
#include "omng_status.h"
#include "str/str.h"

#define TRC_VERSION "omci-utils-ng omci_trace 2.0"   /* (the JSON document's tool string: unchanged by N2.6 — format 3 only adds keys) */

/* one record as read out of the log */
struct trc_rec {
	u32 seq;              /* n + 1 */
	u32 clock_s;          /* CLOCK_MONOTONIC s at the record */
	u32 ms;               /* its milliseconds (0..999) */
	u16 len;              /* the message's real length */
	u8 dir, flags;        /* flags: OMIO_TRF_* (omci_wire.h; omci_log.h's OLOG_F_* bits) */
	u8 origin;            /* omci_log.h OLOG_O_* (who made the message) */
	u32 n;                /* the bytes of msg the renderers show: max(len, 48), zero past len */
	u8 msg[OLOG_MSG_MAX];
	/*@ trc_prepare: the credential marks (omci_cred.h omio_trace_secret_map_n; TASKS #521) */
	u8 secret;            /* 1 = the message carries a credential */
	u8 masked;            /* 1 = trc_mask blanked smap's bytes (what leaves the unit) */
	u8 smap[OLOG_MSG_MAX];    /* 1 per byte of msg to mask (all zero when the message carries none) */
};

struct trc_info {
	u32 head;             /* records written since the recording was created */
	u32 slots;            /* the records the log holds now */
	u32 held;             /* the records it holds now */
	u32 created_s, enabled;
	u32 bytes;            /* the file's size */
	/* a KEPT log's header words (omci_log.h OLOG_KIND_* / OLOG_END_*; 0 for omci.log itself) */ /*@ TASKS #737 (W1157) */
	u32 kind, state, opened_s, not_kept;
};

/* the reader's state over one snapshot (trc_load) */
struct trc_src {
	struct olog_view v;            /* the snapshot of the log */
	u32 *ix;                       /* per valid record: [2i] = n (seq - 1), [2i + 1] = its offset in v.buf */
	u32 count;                     /* valid records */
	u32 w0, w1;                    /* the record numbers the recording held at the snapshot: [w0, w1) */
	u32 lo, hi;                    /* trc_select's records: ix indexes [lo, hi) */
	u32 skipped;                   /* in the selection's range: records being written, overwritten or not readable */
};

/* the work memory trc_load needs for map (size bytes) — 0 when it is not a recording */
u32 trc_work_bytes(const void *map, u64 size);
/* 0 = map (size bytes) is an omcid log this reader knows: s filled (a snapshot in work, which must hold
 * trc_work_bytes), inf too; -1 = too small, -2 = not a recording (magic), -3 = another version, -4 = a layout this reader does
 * not know, -5 = work too small */
int trc_load(const void *map, u64 size, void *work, u32 work_bytes, struct trc_src *s, struct trc_info *inf);
/* --since SEQ (records whose seq > since) and --last N (at most the newest N record numbers) over s */
void trc_select(struct trc_src *s, bool since_set, u32 since, u32 last);
/* record i of the selection (lo <= i < hi) into r, prepared (trc_prepare) */
void trc_get(const struct trc_src *s, u32 i, struct trc_rec *r);

/* secret / smap from the rule (omci_cred.h); masked = 0 */
void trc_prepare(struct trc_rec *r);
/* blank every smap byte, masked = 1 (the renderers then print no credential: "[masked]" / null) */
void trc_mask(struct trc_rec *r);
/* a message to give away: besides the credentials, every value but the attributes list names is masked. list = "CLASS:MASK,…"
 * (decimal class, hex mask of the attributes that may stay, bit 15 = attribute 1; a class not in it keeps none). Each masked
 * byte reads 'x' (the message keeps its layout) and the message's own checksum is made anew over what is left */
void trc_mask_but(struct trc_rec *r, const char *list);

/* names; NULL when unknown (the renderers then print the number alone) */
const char *trc_type_name(u32 action);          /* "Set", "Get", "MIB upload next", ... */
const char *trc_result_name(u32 result);        /* "success", "unknown ME", ... */
const char *trc_class_name(u32 cls);            /* "ONU-G", "Extended VLAN tagging operation configuration data", ... */

/*@ attribute layouts (the classes of DESIGN §3.3 this decoder knows) */
enum { TRC_U = 1, TRC_P, TRC_S, TRC_H, TRC_VF, TRC_XV };   /* number, ME pointer, text, hex, VLAN filter list, 171 row */
struct trc_attr { u8 size, type; const char *name; };
/* the attribute table of cls (index 0 = attribute 1) and its length; NULL when the class is not decoded */
const struct trc_attr *trc_attr_table(u32 cls, u32 *n);
/* the set-by-create layout of cls — what a Create request's content holds, in attribute order (G.988: no mask): the
 * table (index 0 = attribute 1; a non-set-by-create attribute has size 0), its length and the set-by-create mask (bit 15 =
 * attribute 1); NULL (n, mask 0) when OUR omcid does not let the OLT create the class. Generated: trace_sbc.h, gen_sbc.py. */ /*@ W996 */
const struct trc_attr *trc_sbc_table(u32 cls, u32 *n, u32 *mask);

/*@ one record rendered (appended to sb). text: a header line and one line per decoded attribute; json: one object (no trailing comma); raw: "seq clock dir len flags hex"
 * (48 bytes of hex, a longer format-3 message whole); pcap: the 16-byte record header + a 14-byte Ethernet header (ethertype
 * 0x88B5) + the recorded bytes (trc_pcap_rec returns how many).
 * THE MARKERS (TASKS #521; the contract a consumer that blanks by marker keys on, IMPL_P1_RECORDER.md §3):
 *   text and raw: every line that holds a credential byte ENDS with TRC_SECRET_TAG — an attribute line (its value), a raw
 *     line (its hex) — and so does the header line of a record that carries one (it holds
 *     none itself: only text and raw lines of a record whose header ends with the tag can carry any). Masked: the value reads
 *     "[masked]", the hex has zeros at every marked byte; the tag stays.
 *   json: the record object has "secret": true and "secret_mask" (a hex string as long as "hex": "ff" at every byte of
 *     "hex" to mask, else "00"; null when not secret); each attribute object whose bytes are marked has "secret": true, and only those carry a credential in "raw" /
 *     "value" (both null when masked); "masked": true when trc_mask ran.
 *   pcap: no room for a marker — the CLI masks it with --mask. */
#define TRC_SECRET_TAG " [secret]"
void trc_text(strbuf *sb, const struct trc_rec *r);
void trc_json(strbuf *sb, const struct trc_rec *r);
void trc_raw(strbuf *sb, const struct trc_rec *r);
/* " [hex: <the message's len bytes>]" (+ TRC_SECRET_TAG when it carries a credential: the
 * marker contract above — masked, its marked bytes read 00) */ /*@ TASKS #737 (omci_trace --hex) */
void trc_hex(strbuf *sb, const struct trc_rec *r);
/*@ --assist (W714 P1, r626): diagnose.uc trace_norm's rule in C (the rule: trace_dec.c "--assist"). trc_assist_keep: the record
 * is one of trace_norm's `records`; trc_assist_rec appends it as trace_norm's object ({seq,t,dir,type,cls,inst,result,attrs})
 * when kept, trc_assist_ident its `identity` object ({seq,t,cls,inst,raw}) when it is an identity read; each returns whether
 * it wrote (comma: put a ',' first). Not re-entrant (trc_assist_ident's walk state is static: one CLI, one thread). */
bool trc_assist_keep(const struct trc_rec *r);
bool trc_assist_rec(strbuf *sb, const struct trc_rec *r, bool comma);
bool trc_assist_ident(strbuf *sb, const struct trc_rec *r, bool comma);
#define TRC_PCAP_HDR 24u
#define TRC_PCAP_REC_MAX (16u + 14u + OLOG_MSG_MAX)   /* a frame's bytes at most */
#define TRC_ETHERTYPE 0x88B5u
void trc_pcap_header(u8 out[TRC_PCAP_HDR]);
/* one frame into out (TRC_PCAP_REC_MAX bytes); returns its bytes */
u32 trc_pcap_rec(u8 *out, const struct trc_rec *r);

#endif
