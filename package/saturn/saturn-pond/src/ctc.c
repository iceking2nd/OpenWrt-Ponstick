// SPDX-License-Identifier: GPL-2.0-only
/* CTC 3.0 extended OAM management and EPON churning handling. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include "oam.h"

#ifndef PON
#define PON "/sys/class/saturn-pon/pon0/"
#endif

#define CTC_OP_VAR_REQ		0x01
#define CTC_OP_VAR_RESP		0x02
#define CTC_OP_SET_REQ		0x03
#define CTC_OP_SET_RESP		0x04
#define CTC_OP_CHURNING		0x09

#define CTC_BR_INDEX		0x36
#define CTC_BR_INDEX_E		0x37
#define CTC_BR_ATTRIB		0xc7
#define CTC_BR_ACTION		0xc9
#define CTC_BR_INTF_CNT		0x07
#define CTC_BR_INTF_CTL		0x09

#define CTC_SET_OK		0x80
#define CTC_SET_BAD_PARAM	0x86

#define CTC_LEAF_ETH_ADMIN	0x0025
#define CTC_LEAF_ETH_ADMIN_SET	0x0005
#define CTC_LEAF_SN		0x0001
#define CTC_LEAF_FW		0x0002
#define CTC_LEAF_CHIP		0x0003
#define CTC_LEAF_CAP		0x0004
#define CTC_LEAF_CAP2		0x0007
#define CTC_LEAF_ACTIVE_PON	0x000b
#define CTC_LEAF_CAP3		0x000c
#define CTC_LEAF_LINK		0x0011
#define CTC_LEAF_VLAN		0x0021
#define CTC_LEAF_MC_SWITCH	0x0043
#define CTC_LEAF_LLID_QUEUE	0x0051
#define CTC_LEAF_MULTI_LLID	0x0052

#define CTC_VLAN_TRANSPARENT	0
#define CTC_VLAN_TAG		1
#define CTC_VLAN_TRANSLATE	2
#define CTC_VLAN_AGG		3
#define CTC_VLAN_TRUNK		4

#define CTC_ETH_PORT		1
#define CTC_PON_PORT		0x10

static uint16_t get16(const uint8_t *p)
{
	return ((uint16_t)p[0] << 8) | p[1];
}

static uint32_t get32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | p[3];
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = v >> 8;
	p[1] = v;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

static void put64(uint8_t *p, uint64_t v)
{
	put32(p, v >> 32);
	put32(p + 4, (uint32_t)v);
}

static int ctc_file_write(const char *name, const char *fmt, ...)
{
	char path[256], buf[1024];
	va_list ap;
	FILE *f;
	int n;

	snprintf(path, sizeof(path), PON "%s", name);
	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n < 0)
		return -1;
	f = fopen(path, "w");
	if (!f)
		return -1;
	if (fprintf(f, "%s", buf) < 0 || fflush(f)) {
		fclose(f);
		return -1;
	}
	return fclose(f) ? -1 : 0;
}

static void ctc_random(uint8_t *out, size_t len)
{
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	ssize_t got = 0;

	if (fd >= 0) {
		while ((size_t)got < len) {
			ssize_t n = read(fd, out + got, len - got);

			if (n <= 0)
				break;
			got += n;
		}
		close(fd);
	}
	if ((size_t)got < len) {
		uint64_t seed = (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 32);
		size_t i;

		for (i = got; i < len; i++) {
			seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
			out[i] = seed >> 56;
		}
	}
}

static int ctc_read_carrier(void)
{
	char buf[16];
	FILE *f = fopen("/sys/class/net/eth0/carrier", "r");

	if (!f)
		return 0;
	if (!fgets(buf, sizeof(buf), f)) {
		fclose(f);
		return 0;
	}
	fclose(f);
	return atoi(buf) ? 1 : 0;
}

static bool ctc_send(struct oam *o, const uint8_t *oui, uint8_t opcode,
		     const uint8_t *data, size_t len)
{
	return oam_send_ext(o, oui, opcode, data, len);
}

struct ctc_idx {
	bool valid;
	uint8_t branch, type;
	uint16_t leaf;
	uint32_t value;
	size_t len;
};

static bool ctc_parse_index(const uint8_t *p, size_t n, struct ctc_idx *idx)
{
	memset(idx, 0, sizeof(*idx));
	if (n < 4)
		return false;
	if (p[0] == CTC_BR_INDEX) {
		if (n < 5)
			return false;
		idx->valid = true;
		idx->branch = p[0];
		idx->leaf = get16(p + 1);
		idx->type = CTC_ETH_PORT;
		idx->value = p[4];
		idx->len = 5;
		return idx->value >= 1 && idx->value <= 0x4f;
	}
	if (p[0] == CTC_BR_INDEX_E) {
		uint16_t leaf = get16(p + 1);
		uint8_t width = p[3];

		if (width < 4 || n < (size_t)4 + width)
			return false;
		idx->valid = true;
		idx->branch = p[0];
		idx->leaf = leaf;
		if (leaf == 0x0001 && width >= 4) {
			idx->type = p[4];
			idx->value = get16(p + 6);
		} else if (leaf == 0x0004) {
			idx->type = CTC_PON_PORT;
			idx->value = get32(p + 4);
		} else if (leaf == 0x0003) {
			idx->type = 3;
			idx->value = get32(p + 4);
		} else {
			return false;
		}
		idx->len = 4 + width;
		return true;
	}
	return false;
}

static size_t ctc_append_index(uint8_t *out, size_t max, size_t pos,
			       const uint8_t *idx, size_t len)
{
	if (pos + len > max)
		return pos;
	memcpy(out + pos, idx, len);
	return pos + len;
}

static size_t ctc_append_tlv(uint8_t *out, size_t max, size_t pos,
			     uint8_t branch, uint16_t leaf,
			     const uint8_t *data, uint8_t width)
{
	if (pos + 4 + (width < 0x80 ? width : 0) > max)
		return pos;
	out[pos++] = branch;
	put16(out + pos, leaf);
	pos += 2;
	out[pos++] = width;
	if (width < 0x80) {
		memcpy(out + pos, data, width);
		pos += width;
	}
	return pos;
}

static void ctc_vlan_driver_sync(const struct oam *o, unsigned int port)
{
	const struct ctc_vlan_cfg *v;
	unsigned int i, p = port ? port : 1;

	if (p > CTC_MAX_PORTS)
		return;
	v = &o->ctc_state.vlan[p - 1];
	ctc_file_write("epon_vlan", "clear %u\n", p);
	ctc_file_write("epon_vlan", "mode %u %u\n", p, v->mode);
	if (v->mode == CTC_VLAN_TRANSPARENT)
		return;
	ctc_file_write("epon_vlan", "default %u %u %u\n", p,
		       v->def.tpid ? v->def.tpid : 0x8100, v->def.vid);
	for (i = 0; i < v->count && i < CTC_VLAN_MAX; i++) {
		const struct ctc_vlan_xlate *e = &v->entries[i];

		if (v->mode == CTC_VLAN_TRUNK) {
			ctc_file_write("epon_vlan", "entry %u %u %u %u %u\n", p,
				       e->old.tpid ? e->old.tpid : 0x8100,
				       e->old.vid, e->old.tpid ? e->old.tpid : 0x8100,
				       e->old.vid);
		} else {
			ctc_file_write("epon_vlan", "entry %u %u %u %u %u\n", p,
				       e->old.tpid ? e->old.tpid : 0x8100,
				       e->old.vid,
				       e->dst.tpid ? e->dst.tpid : 0x8100,
				       e->dst.vid);
		}
	}
	ctc_file_write("epon_vlan", "apply %u\n", p);
}

static ssize_t ctc_vlan_get(struct oam *o, const struct ctc_idx *idx,
			    uint8_t *out, size_t max)
{
	const struct ctc_vlan_cfg *v;
	unsigned int p, i = 0;
	size_t pos = 0;

	if (!idx->valid || idx->type != CTC_ETH_PORT ||
	    idx->value < 1 || idx->value > CTC_MAX_PORTS)
		return -1;
	p = idx->value;
	v = &o->ctc_state.vlan[p - 1];
	if (pos + 1 > max)
		return -1;
	out[pos++] = v->mode;
	if (v->mode == CTC_VLAN_TRANSPARENT)
		return pos;
	if (pos + 4 > max)
		return -1;
	put16(out + pos, v->def.tpid ? v->def.tpid : 0x8100);
	put16(out + pos + 2, v->def.vid);
	pos += 4;
	if (v->mode == CTC_VLAN_TAG)
		return pos;
	if (v->mode == CTC_VLAN_AGG) {
		if (pos + 2 + 2 + 4 > max)
			return -1;
		put16(out + pos, 1);
		pos += 2;
		put16(out + pos, v->count);
		pos += 2;
		put16(out + pos, v->def.tpid ? v->def.tpid : 0x8100);
		put16(out + pos + 2, v->def.vid);
		pos += 4;
		for (i = 0; i < v->count && i < CTC_VLAN_MAX; i++) {
			if (pos + 4 > max)
				return -1;
			put16(out + pos, v->entries[i].old.tpid ?
			      v->entries[i].old.tpid : 0x8100);
			put16(out + pos + 2, v->entries[i].old.vid);
			pos += 4;
		}
		return pos;
	}
	if (v->mode == CTC_VLAN_TRUNK) {
		for (i = 0; i < v->count && i < CTC_VLAN_MAX; i++) {
			if (pos + 4 > max)
				return -1;
			put16(out + pos, v->entries[i].old.tpid ?
			      v->entries[i].old.tpid : 0x8100);
			put16(out + pos + 2, v->entries[i].old.vid);
			pos += 4;
		}
		return pos;
	}
	if (v->mode == CTC_VLAN_TRANSLATE) {
		for (i = 0; i < v->count && i < CTC_VLAN_MAX; i++) {
			if (pos + 8 > max)
				return -1;
			put16(out + pos, v->entries[i].old.tpid ?
			      v->entries[i].old.tpid : 0x8100);
			put16(out + pos + 2, v->entries[i].old.vid);
			put16(out + pos + 4, v->entries[i].dst.tpid ?
			      v->entries[i].dst.tpid : 0x8100);
			put16(out + pos + 6, v->entries[i].dst.vid);
			pos += 8;
		}
		return pos;
	}
	return -1;
}

static bool ctc_vlan_set(struct oam *o, const struct ctc_idx *idx,
			 const uint8_t *data, size_t len)
{
	struct ctc_vlan_cfg *v;
	unsigned int p;
	uint8_t mode;
	size_t pos = 1;

	if (!idx->valid || idx->type != CTC_ETH_PORT ||
	    idx->value < 1 || idx->value > CTC_MAX_PORTS || len < 1)
		return false;
	p = idx->value;
	v = &o->ctc_state.vlan[p - 1];
	mode = data[0];
	if (mode > CTC_VLAN_TRUNK)
		return false;
	memset(v, 0, sizeof(*v));
	v->mode = mode;
	if (mode == CTC_VLAN_TRANSPARENT) {
		ctc_vlan_driver_sync(o, p);
		return true;
	}
	if (len < pos + 4)
		return false;
	v->def.tpid = get16(data + pos);
	v->def.vid = get16(data + pos + 2) & 0x0fff;
	pos += 4;
	if (mode == CTC_VLAN_TAG) {
		ctc_vlan_driver_sync(o, p);
		return true;
	}
	while (pos < len && v->count < CTC_VLAN_MAX) {
		struct ctc_vlan_xlate *e = &v->entries[v->count];

		if (mode == CTC_VLAN_AGG) {
			/* numItems(2), then per item: num(2), dst(4), src[num]*4 */
			uint16_t items, num, j;

			if (pos + 4 > len)
				break;
			items = get16(data + pos);
			pos += 2;
			if (!items)
				break;
			num = get16(data + pos);
			pos += 2;
			if (pos + 4 > len)
				break;
			e->dst.tpid = get16(data + pos);
			e->dst.vid = get16(data + pos + 2) & 0x0fff;
			pos += 4;
			for (j = 0; j < num && pos + 4 <= len &&
			     v->count < CTC_VLAN_MAX; j++) {
				e = &v->entries[v->count++];
				e->old.tpid = get16(data + pos);
				e->old.vid = get16(data + pos + 2) & 0x0fff;
				e->dst = v->entries[0].dst;
				pos += 4;
			}
			break;
		}
		if (mode == CTC_VLAN_TRANSLATE) {
			if (pos + 8 > len)
				break;
			e->old.tpid = get16(data + pos);
			e->old.vid = get16(data + pos + 2) & 0x0fff;
			e->dst.tpid = get16(data + pos + 4);
			e->dst.vid = get16(data + pos + 6) & 0x0fff;
			pos += 8;
		} else if (mode == CTC_VLAN_TRUNK) {
			if (pos + 4 > len)
				break;
			e->old.tpid = get16(data + pos);
			e->old.vid = get16(data + pos + 2) & 0x0fff;
			e->dst = e->old;
			pos += 4;
		} else {
			break;
		}
		v->count++;
	}
	ctc_vlan_driver_sync(o, p);
	return true;
}

static ssize_t ctc_get_sn(const struct oam *o, uint8_t *out, size_t max)
{
	uint8_t buf[54] = { 0 };

	if (max < sizeof(buf))
		return -1;
	memcpy(buf + 0, "HWTC", 4);
	memcpy(buf + 4, "XS10", 4);
	memcpy(buf + 8, o->mac, 6);
	memcpy(buf + 14, "V1.0", 4);
	memcpy(buf + 22, "OpenWrt-Saturn", 14);
	memcpy(buf + 38, "Nokia XS-010S-Q", 15);
	memcpy(out, buf, sizeof(buf));
	return sizeof(buf);
}

static ssize_t ctc_get_caps(uint8_t *out, size_t max)
{
	uint8_t buf[28] = { 0 };

	if (max < sizeof(buf))
		return -1;
	buf[0] = 1;	/* GE supported */
	buf[1] = 1;	/* one GE port */
	put64(buf + 2, 1ULL);
	buf[10] = 0;
	put64(buf + 11, 0);
	buf[19] = 0;	/* POTS */
	buf[20] = 0;	/* E1 */
	buf[21] = 8;	/* US queues */
	buf[22] = 8;
	buf[23] = 4;	/* DS queues */
	buf[24] = 4;
	buf[25] = 1;	/* battery backup capability */
	memcpy(out, buf, sizeof(buf));
	return sizeof(buf);
}

static ssize_t ctc_get_eth_admin(uint8_t *out, size_t max)
{
	if (max < 1)
		return -1;
	out[0] = 2;	/* enabled */
	return 1;
}

static ssize_t ctc_get_link(uint8_t *out, size_t max)
{
	if (max < 1)
		return -1;
	out[0] = ctc_read_carrier();
	return 1;
}

static ssize_t ctc_get_mc_switch(const struct oam *o, uint8_t *out, size_t max)
{
	if (max < 1)
		return -1;
	out[0] = o->ctc_state.mc_switch;
	return 1;
}

static ssize_t ctc_get_llid_queue(const struct oam *o,
				  const struct ctc_idx *idx,
				  uint8_t *out, size_t max)
{
	const struct ctc_llid_queue *q;
	unsigned int i;

	if (!idx->valid || idx->value >= CTC_LLID_MAX)
		return -1;
	q = &o->ctc_state.llid_queue[idx->value];
	if (max < 1 + (size_t)q->num * 4)
		return -1;
	out[0] = q->num;
	for (i = 0; i < q->num && i < CTC_QUEUE_MAX; i++) {
		put16(out + 1 + i * 4, q->q[i].qid);
		put16(out + 3 + i * 4, q->q[i].wrr);
	}
	return 1 + (size_t)q->num * 4;
}

static ssize_t ctc_object_get(struct oam *o, const struct ctc_idx *idx,
			      uint8_t branch, uint16_t leaf,
			      uint8_t *out, size_t max)
{
	switch (branch) {
	case CTC_BR_INTF_CNT:
		if (leaf == CTC_LEAF_ETH_ADMIN)
			return ctc_get_eth_admin(out, max);
		break;
	case CTC_BR_ATTRIB:
		switch (leaf) {
		case CTC_LEAF_SN:
			return ctc_get_sn(o, out, max);
		case CTC_LEAF_FW:
			if (max < 4)
				return -1;
			out[0] = 1;
			out[1] = 0;
			out[2] = 0;
			out[3] = 0;
			return 4;
		case CTC_LEAF_CHIP:
			if (max < 8)
				return -1;
			out[0] = 'C';
			out[1] = 'A';
			out[2] = 0x82;
			out[3] = 0x71;
			out[4] = 1;
			out[5] = 26;
			out[6] = 12;
			out[7] = 30;
			return 8;
		case CTC_LEAF_CAP:
			return ctc_get_caps(out, max);
		case CTC_LEAF_CAP2:
			if (max < 10)
				return -1;
			memset(out, 0, 10);
			put32(out, 1);	/* SFU */
			out[4] = 0;	/* multillid capability */
			out[5] = 0;	/* protection */
			out[6] = 1;	/* PON interfaces */
			out[7] = 1;	/* slots */
			out[8] = 0;	/* interfaces */
			out[9] = 0;	/* battery */
			return 10;
		case CTC_LEAF_ACTIVE_PON:
			if (max < 1)
				return -1;
			out[0] = 1;
			return 1;
		case CTC_LEAF_CAP3:
			if (max < 3)
				return -1;
			out[0] = 1;	/* IPv6 */
			out[1] = 2;	/* TX/RX power control */
			out[2] = 1;	/* SLA not supported */
			return 3;
		case CTC_LEAF_LINK:
			return ctc_get_link(out, max);
		case CTC_LEAF_VLAN:
			return ctc_vlan_get(o, idx, out, max);
		case CTC_LEAF_MC_SWITCH:
			return ctc_get_mc_switch(o, out, max);
		case CTC_LEAF_LLID_QUEUE:
			return ctc_get_llid_queue(o, idx, out, max);
		case CTC_LEAF_MULTI_LLID:
			if (max < 4)
				return -1;
			put32(out, o->ctc_state.llid_num ?
			      o->ctc_state.llid_num : 1);
			return 4;
		case 0x0005:	/* OPM diagnosis */
			if (max < 10)
				return -1;
			memset(out, 0, 10);
			return 10;
		default:
			break;
		}
		break;
	default:
		break;
	}
	return -1;
}

static bool ctc_object_set(struct oam *o, const struct ctc_idx *idx,
			   uint8_t branch, uint16_t leaf,
			   const uint8_t *data, size_t len)
{
	if (branch == CTC_BR_ATTRIB && leaf == CTC_LEAF_VLAN)
		return ctc_vlan_set(o, idx, data, len);
	if (branch == CTC_BR_ATTRIB && leaf == CTC_LEAF_MC_SWITCH) {
		if (len < 1 || data[0] > 0xb0)
			return false;
		o->ctc_state.mc_switch = data[0];
		return true;
	}
	if (branch == CTC_BR_ATTRIB && leaf == CTC_LEAF_LLID_QUEUE) {
		struct ctc_llid_queue *q;
		unsigned int i, num;

		if (!idx->valid || idx->value >= CTC_LLID_MAX || len < 1)
			return false;
		num = data[0];
		if (num > CTC_QUEUE_MAX || len < 1 + num * 4)
			return false;
		q = &o->ctc_state.llid_queue[idx->value];
		memset(q, 0, sizeof(*q));
		q->num = num;
		for (i = 0; i < num; i++) {
			q->q[i].qid = get16(data + 1 + i * 4);
			q->q[i].wrr = get16(data + 3 + i * 4);
		}
		return true;
	}
	if (branch == CTC_BR_ATTRIB && leaf == CTC_LEAF_MULTI_LLID) {
		uint32_t n;
		uint32_t i;

		if (len < 4)
			return false;
		n = get32(data);
		if (!n || n > CTC_LLID_MAX)
			return false;
		o->ctc_state.llid_num = (uint8_t)n;
		for (i = 1; i < n; i++)
			ctc_file_write("llid", "%u 1\n", i);
		for (i = n; i < CTC_LLID_MAX; i++)
			ctc_file_write("llid", "%u 0\n", i);
		return true;
	}
	if (branch == CTC_BR_INTF_CTL && leaf == CTC_LEAF_ETH_ADMIN_SET)
		return len >= 1;
	return false;
}

static void ctc_handle_var(struct oam *o, const uint8_t *oui,
			   const uint8_t *in, size_t ilen)
{
	uint8_t out[1500], data[256];
	size_t pos = 0, off = 0;
	struct ctc_idx idx;

	memset(&idx, 0, sizeof(idx));
	while (off < ilen) {
		uint8_t branch = in[off];

		if (branch == 0)
			break;
		if ((branch == CTC_BR_INDEX || branch == CTC_BR_INDEX_E) &&
		    ctc_parse_index(in + off, ilen - off, &idx)) {
			pos = ctc_append_index(out, sizeof(out), pos,
					       in + off, idx.len);
			off += idx.len;
			continue;
		}
		if (off + 3 > ilen)
			break;
		{
			uint16_t leaf = get16(in + off + 1);
			ssize_t n = ctc_object_get(o, &idx, branch, leaf,
						   data, sizeof(data));

			if (n < 0)
				pos = ctc_append_tlv(out, sizeof(out), pos,
						     branch, leaf, NULL,
						     CTC_SET_BAD_PARAM);
			else
				pos = ctc_append_tlv(out, sizeof(out), pos,
						     branch, leaf, data,
						     (uint8_t)n);
			off += 3;
		}
	}
	if (pos + 2 <= sizeof(out)) {
		out[pos++] = 0;
		out[pos++] = 0;
		ctc_send(o, oui, CTC_OP_VAR_RESP, out, pos);
	}
}

static void ctc_handle_set(struct oam *o, const uint8_t *oui,
			   const uint8_t *in, size_t ilen)
{
	uint8_t out[1024];
	size_t pos = 0, off = 0;
	struct ctc_idx idx;

	memset(&idx, 0, sizeof(idx));
	while (off < ilen) {
		uint8_t branch = in[off];

		if (branch == 0)
			break;
		if ((branch == CTC_BR_INDEX || branch == CTC_BR_INDEX_E) &&
		    ctc_parse_index(in + off, ilen - off, &idx)) {
			pos = ctc_append_index(out, sizeof(out), pos,
					       in + off, idx.len);
			off += idx.len;
			continue;
		}
		if (off + 4 > ilen)
			break;
		{
			uint16_t leaf = get16(in + off + 1);
			uint8_t width = in[off + 3];
			bool ok = false;

			if (off + 4 + width <= ilen)
				ok = ctc_object_set(o, &idx, branch, leaf,
						    in + off + 4, width);
			pos = ctc_append_tlv(out, sizeof(out), pos, branch,
					     leaf, NULL,
					     ok ? CTC_SET_OK : CTC_SET_BAD_PARAM);
			off += 4 + width;
		}
	}
	if (pos + 2 <= sizeof(out)) {
		out[pos++] = 0;
		out[pos++] = 0;
		ctc_send(o, oui, CTC_OP_SET_RESP, out, pos);
	}
}

static void ctc_handle_churning(struct oam *o, const uint8_t *oui,
				const uint8_t *in, size_t ilen)
{
	uint8_t key[16], out[11] = { 0 };
	char hex[33];
	unsigned int key_idx, i;
	uint8_t new_idx;
	size_t key_len = o->epon_key_len ? o->epon_key_len : 9;

	if (ilen < 2 || in[0] != 0 || in[1] > 1)
		return;
	if (key_len != 3 && key_len != 9)
		key_len = 9;
	key_idx = in[1];
	new_idx = key_idx ^ 1;
	ctc_random(key, sizeof(key));
	memcpy(o->ctc_state.key[new_idx], key, sizeof(key));
	o->ctc_state.key_ok[new_idx] = 1;
	for (i = 0; i < sizeof(key); i++)
		snprintf(hex + i * 2, 3, "%02x", key[i]);
	hex[32] = 0;
	/* Program the hardware key and per-LLID RX crypto enable without
	 * ever logging the key material. Only reply after both succeed.
	 */
	if (ctc_file_write("epon_key", "0 %u %s\n", new_idx, hex) ||
	    ctc_file_write("epon_enc", "0 %u 1\n", new_idx)) {
		memset(hex, 0, sizeof(hex));
		memset(key, 0, sizeof(key));
		return;
	}
	memset(hex, 0, sizeof(hex));
	o->ctc_state.enc_on = 1;
	out[0] = 1;		/* new key */
	out[1] = new_idx;
	memcpy(out + 2, key, key_len);
	memset(key, 0, sizeof(key));
	ctc_send(o, oui, CTC_OP_CHURNING, out, 2 + key_len);
	memset(out, 0, sizeof(out));
}

bool ctc_rx(struct oam *o, uint64_t now, const uint8_t *f, size_t n)
{
	const uint8_t *oui = f + 18;
	const uint8_t *in = f + 22;
	size_t ilen = n - 22;
	uint8_t opcode = f[21];

	(void)now;
	if (o->state == WAIT_LLID || n < 22 || memcmp(oui, "\x11\x11\x11", 3))
		return false;
	switch (opcode) {
	case CTC_OP_VAR_REQ:
		if (ilen < 3)
			return false;
		ctc_handle_var(o, oui, in, ilen);
		return true;
	case CTC_OP_SET_REQ:
		if (ilen < 4)
			return false;
		ctc_handle_set(o, oui, in, ilen);
		return true;
	case CTC_OP_CHURNING:
		if (ilen < 2)
			return false;
		ctc_handle_churning(o, oui, in, ilen);
		return true;
	default:
		/* Valid CTC extended OAM frames with unimplemented opcodes are
		 * not malformed frames; count them as received.
		 */
		return true;
	}
}
