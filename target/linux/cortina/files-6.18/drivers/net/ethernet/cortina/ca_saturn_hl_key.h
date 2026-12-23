/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef CA_SATURN_HL_KEY_H
#define CA_SATURN_HL_KEY_H

#include "ca_saturn_hashlite.h"

/* Parsed tuple, low address word first, host-order integers. No implicit
 * wildcard session or ingress port. Only use after parser exception checks.
 */
struct saturn_hl_flow {
	__u32 src[4], dst[4];
	__u16 sport, dport, sid;
	__u8 ipv6, proto, lspid;
};

struct saturn_hl_key {
	__u8 data[92];
	__u8 mask[28];
};

struct saturn_hl_match {
	__u32 tag;
	__u16 selector;
};

static inline void saturn_hl_field(__u8 *bytes, unsigned int bit,
				   unsigned int width, __u32 value)
{
	unsigned int i;

	for (i = 0; i < width; i++, bit++) {
		__u8 mask = 1U << (bit % 8);

		if (value & (1U << i))
			bytes[bit / 8] |= mask;
		else
			bytes[bit / 8] &= ~mask;
	}
}

static inline int saturn_hl_make_key(struct saturn_hl_key *key,
				     const struct saturn_hl_flow *f)
{
	unsigned int i, bits = f->ipv6 ? 128 : 32;

	memset(key, 0, sizeof(*key));
	if (f->ipv6 > 1 || f->lspid > 63 || f->sid == 0xffff ||
	    (f->proto != 6 && f->proto != 17))
		return -1;
	memset(key->mask, 0xff, sizeof(key->mask));
	saturn_hl_field(key->mask, 10, 17, 0);
	saturn_hl_field(key->mask, 27, 17, 0);
	/* SDK hash_mask_unmask uses TTL mode zero. Mode 3 selects a TTL range. */
	saturn_hl_field(key->mask, 55, 2, 0);
	saturn_hl_field(key->mask, 58, 9, bits);
	saturn_hl_field(key->mask, 67, 9, bits);
	saturn_hl_field(key->mask, 77, 1, 0);
	saturn_hl_field(key->mask, 86, 2, 0);
	saturn_hl_field(key->mask, 89, 1, 0);
	saturn_hl_field(key->mask, 216, 1, 0);

	saturn_hl_field(key->data, 10, 16, f->dport);
	saturn_hl_field(key->data, 26, 16, f->sport);
	for (i = 0; i < bits / 32; i++) {
		saturn_hl_field(key->data, 123 + i * 32, 32, f->dst[i]);
		saturn_hl_field(key->data, 251 + i * 32, 32, f->src[i]);
	}
	saturn_hl_field(key->data, 382, 8, f->proto);
	saturn_hl_field(key->data, 398, 2, 2 | f->ipv6);
	saturn_hl_field(key->data, 404, 16, f->sid);
	saturn_hl_field(key->data, 712, 6, f->lspid);
	return 0;
}

/* The parser stores FIN/SYN/RST at bits 1..3. Keep these bits in
 * the lookup so that control packets miss the established data key.
 */
static inline void saturn_hl_tcp_control_mask(__u8 *mask)
{
	saturn_hl_field(mask, 1, 3, 0);
}

/* Hardware consumes the masked parser vector from bit 735 down to bit 0.
 * Both CRCs use an all-ones seed and no final complement.
 */
static inline struct saturn_hl_match saturn_hl_match_key(const struct saturn_hl_key *key)
{
	struct saturn_hl_match m = { 0xffffffffU, 0xffff };
	int i;

	for (i = sizeof(key->data) - 1; i >= 0; i--) {
		unsigned int j;

		m.tag ^= (__u32)key->data[i] << 24;
		m.selector ^= (__u16)key->data[i] << 8;
		for (j = 0; j < 8; j++) {
			m.tag = (m.tag << 1) ^ ((m.tag >> 31) ? 0x04c11db7U : 0);
			m.selector = (m.selector << 1) ^ ((m.selector >> 15) ? 0x1021 : 0);
		}
	}
	return m;
}

/* 1K x 384-bit mode. A row contains 16 entries and two aging words. */
static inline unsigned int saturn_hl_row(__u16 selector)
{
	return (selector >> 9) & 63;
}

static inline int saturn_hl_find_slot(const __u32 tags[16], __u32 tag)
{
	int i, slot = -1;

	if (!tag)
		return -1;
	for (i = 0; i < 16; i++) {
		if (tags[i] == tag)
			return -1;
		if (!tags[i] && slot < 0)
			slot = i;
	}
	return slot;
}

static inline int saturn_hl_age_update(__u32 words[2], unsigned int slot,
				       unsigned int age)
{
	unsigned int shift = (slot & 7) * 4;

	if (slot >= 16 || age > 15)
		return -1;
	words[slot / 8] = (words[slot / 8] & ~(15U << shift)) | (age << shift);
	return 0;
}
#endif
