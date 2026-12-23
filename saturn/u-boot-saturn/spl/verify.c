// SPDX-License-Identifier: GPL-2.0+
/* Fixed, audited Nokia mtd0 release only. No offsets or keys are trusted
 * from an unpinned input. Reject even changes in unused partition padding. */
#include "loader.h"
#include <string.h>
#include <mbedtls/memory_buffer_alloc.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>

#define BL2 0x20178
#define BL33 0x3b378
#define BL33_LEN 278864
#define SPKI_LEN 294
static const uint8_t stock_sha[32] = {
	0x2d,0xe6,0x43,0x3a,0xd7,0x86,0xcc,0xe8,0x1c,0xc1,0x5e,0xfd,0xb1,0xed,0x6f,0x10,
	0x08,0x5d,0xc7,0x73,0xd9,0xd9,0x56,0x93,0xf9,0x93,0x53,0x96,0x1a,0xe8,0xe9,0xe9
};
/* Independent SRAM reference for the final uncached readback. */
static const uint8_t bl33_sha[32] = {
	0xf9,0x0c,0x8f,0x75,0xef,0xef,0x79,0x13,0xaf,0xcb,0xc4,0x52,0x1b,0xd4,0xcc,0x51,
	0x97,0xea,0xf8,0xa7,0x0d,0x4c,0xd8,0xe9,0x83,0x84,0x2c,0xd5,0xef,0x13,0x81,0x52
};
static uint8_t arena[32768] __attribute__((aligned(16)));

enum role { ROOT, SOC, NT, BOOT, SOC_CONTENT, NT_CONTENT, COUNT };
/* DER certificate base in mtd0, signed TBS length, SPKI offset. */
static const struct layout { uint32_t base, tbs, spki; } cert[COUNT] = {
	[ROOT] = {0x7f4c8, 1174, 143}, [SOC] = {0x7fa76, 866, 153},
	[NT] = {0x7fef0, 882, 169}, [BOOT] = {0x8037a, 615, 151},
	[SOC_CONTENT] = {0x806f9, 625, 161}, [NT_CONTENT] = {0x80a82, 641, 177}
};

static int digest(const uint8_t *p, unsigned len, const uint8_t *expected)
{
	uint8_t hash[32];
	return !mbedtls_sha256(p, len, hash, 0) && !memcmp(hash, expected, 32);
}

static int signature(const uint8_t *p, const struct layout *c)
{
	mbedtls_rsa_context rsa;
	uint8_t hash[32];
	const uint8_t *key = p + c->spki;
	const uint8_t *sig = p + c->tbs + 24;
	int ok;

	mbedtls_rsa_init(&rsa);
	ok = !mbedtls_sha256(p + 4, c->tbs, hash, 0) &&
	     !mbedtls_rsa_import_raw(&rsa, key + 33, 256, NULL, 0, NULL, 0, NULL, 0,
				     key + SPKI_LEN - 3, 3) &&
	     !mbedtls_rsa_check_pubkey(&rsa) &&
	     mbedtls_rsa_get_len(&rsa) == 256 &&
	     !mbedtls_rsa_rsassa_pkcs1_v15_verify(&rsa, MBEDTLS_MD_SHA256, 32, hash, sig);
	mbedtls_rsa_free(&rsa);
	return ok;
}

int verify_stock(const uint8_t *s)
{
	if (memcmp(s + 0x20000, s + 0x100000, 396827))
		return FIP_COPIES;
	if (!digest(s, SNAPSHOT_SIZE, stock_sha))
		return FIP_REFERENCE;

	mbedtls_memory_buffer_alloc_init(arena, sizeof(arena));
	int rc = 0;
	for (unsigned i = 0; i < COUNT; i++) {
		if (!signature(s + cert[i].base, &cert[i])) {
			rc = FIP_SIGNATURE;
			break;
		}
	}
	mbedtls_memory_buffer_alloc_free();
	if (rc)
		return rc;

	/* Exact DER locations are covered by stock_sha. Parent critical
	 * extensions contain complete child SPKIs. */
	static const struct binding { unsigned parent, off, child; } bindings[] = {
		{ROOT, 143, BOOT}, {ROOT, 566, SOC}, {ROOT, 884, NT},
		{SOC, 576, SOC_CONTENT}, {NT, 592, NT_CONTENT}
	};
	for (unsigned i = 0; i < sizeof(bindings) / sizeof(bindings[0]); i++) {
		const struct binding *b = &bindings[i];
		const struct layout *child = &cert[b->child];
		if (memcmp(s + cert[b->parent].base + b->off,
			   s + child->base + child->spki, SPKI_LEN))
			return FIP_BINDING;
	}
	if (memcmp(s + cert[NT].base + 565, s + cert[NT_CONTENT].base + 571, 3))
		return FIP_BINDING;
	if (!digest(s + BL2, 111104, s + cert[BOOT].base + 568 + 19) ||
	    !digest(s + BL33, BL33_LEN, s + cert[NT_CONTENT].base + 594 + 19))
		return FIP_DIGEST;
	return 0;
}

int load_verified(const uint8_t *s)
{
	memcpy(BL33_DST, s + BL33, BL33_LEN);
	sync_stock();
	return digest(BL33_DST, BL33_LEN, bl33_sha)
		? 0 : LOAD_DIGEST;
}
