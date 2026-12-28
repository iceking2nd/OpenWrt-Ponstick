/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * omcid_sec.h — ITU-T G.988 §9.13.11 ME 332 (Enhanced security control).
 *
 * Standard 3-step symmetric mutual authentication using RFC 4493 AES-CMAC-128:
 *   - OLT sends Attr 1 (crypto caps), Attr 2 (OLT random challenge table),
 *     and Attr 3 = 1 (OLT challenge status).
 *   - ONU selects AES-CMAC-128 (Attr 4 = 1), generates ONU random challenge
 *     (Attr 5), computes ONU authentication result (Attr 6), keeps Attr 9 = 0
 *     while authentication is incomplete, and emits AVCs.
 *   - OLT sends Attr 7 (OLT authentication result table) and Attr 8 = 1.
 *   - ONU verifies OLT authentication result, computes MSK and MSK name
 *     (Attr 10), sets Attr 9 = 3 (authenticated) or 4 (failed), and emits AVC.
 *
 * With ONU-G vendor HWTC, the ONU challenge uses Huawei's private 48-byte form:
 * a 15-byte header + 33 random bytes. OLT row 1 is decrypted with the Dn key
 * MD5("HWOLT" | uppercase_hex(ONU_serial) | "HWONT" | 88 77); the ONU header
 * echoes its first two bytes plus type/version fields and "HWTC", then the
 * whole 48-byte table is encrypted with the Up key
 * MD5("HWOLT" | uppercase_hex(ONU_serial) | "HWONT" | 55 66). The encrypted
 * challenge is also the input of the CMAC calculations. OLT challenge parsing
 * selects source 1..4 from the decrypted row; explicit PSK overrides it as 4.
 * Huawei step 2 sends only the Attr 5 and Attr 6 AVCs (no Attr 9), and its
 * MSK name input repeats the 8-byte pi constant twice (16 bytes).
 */
#ifndef OMCID_SEC_H
#define OMCID_SEC_H

#include "base/base.h"

struct omci_ctx;

#define OMCID_ME_ENHANCED_SEC_CTRL 332u

/* RFC 4493 AES-128 & AES-CMAC-128 (pure C, no external crypto dependency) */
void omcid_aes128_encrypt(const u8 key[16], const u8 in[16], u8 out[16]);
void omcid_aes128_decrypt(const u8 key[16], const u8 in[16], u8 out[16]);
void omcid_aes_cmac128(const u8 key[16], const u8 *msg, u32 len, u8 out[16]);

/* ITU-T G.987.3 §15.5.2 / G.9807.1 §C.15.5.2 OMCI_IK derivation:
 *   SK      = AES-CMAC-128(MSK, SN[8] || PON-TAG[8] || "SessionK"[8])
 *   OMCI_IK = AES-CMAC-128(SK,  "OMCIIntegrityKey"[16])
 */
void omcid_sec_derive_omci_ik(const u8 msk[16], const u8 sn[8], const u8 pon_tag[8], u8 omci_ik[16]);

/* Normalize an arbitrary PSK input to 16 bytes (left-pad 0x55 if <16, else last 16B) */
void omcid_sec_fill_psk(const u8 *src, u32 len, u8 out[16]);

/* Optional PSK/enable setting ("auto" = derive from LOID/LPWD/SN; ASCII or 32-char hex; NULL/"" disables) */
void omcid_sec_psk_set(const char *psk_str);
bool omcid_sec_enabled(void);

/* Optional deterministic RNG hook for unit tests (NULL restores default /dev/urandom) */
void omcid_sec_rng_set(void (*fn)(u8 *buf, u32 len));

/* Post-authentication MSK commit hook: invoked by omcid_core_handle() right AFTER
 * the ME 332 Set Attr 8 response has been transmitted with the previous OMCI_IK and
 * BEFORE the deferred Attr 9 AVC is released (ITU-T G.9807.1 Figure C.15.8). */
typedef void (*omcid_sec_msk_fn)(struct omci_ctx *ctx, const u8 msk[16], const u8 sn[8]);
void omcid_sec_msk_hook_set(omcid_sec_msk_fn fn);
void omcid_sec_msk_commit(struct omci_ctx *ctx);

/* Inspect last derived 16-byte MSK (returns true if authenticated and MSK valid) */
bool omcid_sec_msk_get(u8 out[16]);

/* Look up a decrypted broadcast key fragment by key index and fragment number */
bool omcid_sec_broadcast_key_get(u8 key_index, u8 fragment, u8 out[16]);

#endif /* OMCID_SEC_H */
