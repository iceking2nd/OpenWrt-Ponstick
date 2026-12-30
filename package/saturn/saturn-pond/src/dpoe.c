// SPDX-License-Identifier: GPL-2.0-only
/* Native DPoE OAM (OUI 00:10:00) core object service. */
#include <stdio.h>
#include <string.h>
#include "oam.h"

#ifndef PON
#define PON "/sys/class/saturn-pon/pon0/"
#endif

#define DPOE_TAG		0xd6
#define DPOE_OP_GET		0x01
#define DPOE_OP_GET_RSP		0x02
#define DPOE_OP_SET		0x03
#define DPOE_OP_SET_RSP		0x04
#define DPOE_OP_MC_CTRL		0x05
#define DPOE_OP_MC_REG		0x06
#define DPOE_OP_MC_REG_RSP	0x07
#define DPOE_OP_KEY_EXCH	0x08
#define DPOE_OP_FILE_TRANS	0x09
#define DPOE_OP_MC_CTRL_RSP	0x0a
#define DPOE_MAX_OUT		1400

struct dpoe_obj {
	uint16_t id;
	const uint8_t *data;
	uint8_t len;
	size_t total;
};

static bool dpoe_parse_obj(const uint8_t *p, size_t n, struct dpoe_obj *obj)
{
	uint8_t len;

	if (n < 4 || p[0] != DPOE_TAG)
		return false;
	len = p[3];
	if (n < (size_t)4 + len)
		return false;
	obj->id = ((uint16_t)p[1] << 8) | p[2];
	obj->len = len;
	obj->data = p + 4;
	obj->total = 4 + len;
	return true;
}

static size_t dpoe_put_obj(uint8_t *out, size_t max, size_t pos, uint16_t id,
			   const uint8_t *data, size_t len)
{
	if (len > 0xff || pos + 4 + len > max)
		return pos;
	out[pos++] = DPOE_TAG;
	out[pos++] = id >> 8;
	out[pos++] = id & 0xff;
	out[pos++] = (uint8_t)len;
	if (len) {
		memcpy(out + pos, data, len);
		pos += len;
	}
	return pos;
}

static void dpoe_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

static void dpoe_read_llid_masks(uint32_t *reg, uint32_t *en)
{
	FILE *f = fopen(PON "llid", "r");
	char buf[128];

	*reg = 0;
	*en = 0;
	if (!f)
		return;
	if (fgets(buf, sizeof(buf), f)) {
		sscanf(buf, "reg_mask=0x%x", reg);
		if (fgets(buf, sizeof(buf), f))
			sscanf(buf, "en_mask=0x%x", en);
	}
	fclose(f);
}

static size_t dpoe_get_object(struct oam *o, uint16_t id, uint8_t *out,
			      size_t max)
{
	if (max < 16)
		return 0;
	switch (id) {
	case 0:
		memcpy(out, o->mac, 6);
		return 6;
	case 1: {
		uint32_t reg = 0, en = 0;

		dpoe_read_llid_masks(&reg, &en);
		dpoe_put_be32(out, reg);
		dpoe_put_be32(out + 4, en);
		return 8;
	}
	case 2:
		memcpy(out, "OpenWrt-Saturn", 14);
		return 14;
	case 3:
		dpoe_put_be32(out, 0x0000001fU);
		return 4;
	case 4:
		dpoe_put_be32(out, o->rx);
		dpoe_put_be32(out + 4, o->tx);
		dpoe_put_be32(out + 8, o->rejected);
		dpoe_put_be32(out + 12, o->timeouts);
		return 16;
	case 6:
		out[0] = o->ctc ? 1 : 0;
		out[1] = o->state;
		out[2] = o->auth;
		out[3] = 0;
		return 4;
	default:
		return 0;
	}
}

static bool dpoe_send(struct oam *o, uint8_t opcode, const uint8_t *data,
		      size_t len)
{
	if (!oam_send_ext(o, (const uint8_t *)"\x00\x10\x00", opcode, data,
			  len))
		return false;
	o->dpoe_tx++;
	return true;
}

static bool dpoe_get(struct oam *o, const uint8_t *in, size_t len)
{
	uint8_t out[DPOE_MAX_OUT];
	size_t pos = 0, off = 0;

	while (off < len) {
		struct dpoe_obj obj;
		uint8_t data[256];
		size_t n;

		if (!dpoe_parse_obj(in + off, len - off, &obj))
			break;
		n = dpoe_get_object(o, obj.id, data, sizeof(data));
		pos = dpoe_put_obj(out, sizeof(out), pos, obj.id, data, n);
		off += obj.total;
	}
	if (!pos)
		pos = dpoe_put_obj(out, sizeof(out), pos, 0, NULL, 0);
	return dpoe_send(o, DPOE_OP_GET_RSP, out, pos);
}

static bool dpoe_set(struct oam *o, const uint8_t *in, size_t len)
{
	uint8_t out[DPOE_MAX_OUT];
	size_t pos = 0, off = 0;

	while (off < len) {
		struct dpoe_obj obj;
		uint8_t st = 0x86;

		if (!dpoe_parse_obj(in + off, len - off, &obj))
			break;
		if (obj.id <= 4 || obj.id == 6)
			st = 0;
		pos = dpoe_put_obj(out, sizeof(out), pos, obj.id, &st, 1);
		off += obj.total;
	}
	if (!pos)
		pos = dpoe_put_obj(out, sizeof(out), pos, 0, NULL, 0);
	return dpoe_send(o, DPOE_OP_SET_RSP, out, pos);
}

bool dpoe_rx(struct oam *o, uint64_t now, const uint8_t *f, size_t n)
{
	uint8_t opcode = f[21];
	const uint8_t *in = f + 22;
	size_t ilen = n - 22;

	(void)now;
	o->dpoe_rx++;
	switch (opcode) {
	case DPOE_OP_GET:
		if (ilen < 4)
			return false;
		return dpoe_get(o, in, ilen);
	case DPOE_OP_SET:
		if (ilen < 4)
			return false;
		return dpoe_set(o, in, ilen);
	case DPOE_OP_MC_CTRL: {
		uint8_t st = 0;

		return dpoe_send(o, DPOE_OP_MC_CTRL_RSP, &st, 1);
	}
	case DPOE_OP_MC_REG: {
		uint8_t st = 0;

		return dpoe_send(o, DPOE_OP_MC_REG_RSP, &st, 1);
	}
	case DPOE_OP_KEY_EXCH:
		if (n < 25)
			return false;
		return true;
	case DPOE_OP_FILE_TRANS:
		return true;
	default:
		return true;
	}
}
