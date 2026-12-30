// SPDX-License-Identifier: GPL-2.0-only
/* Single MPCP link. Times are CLOCK_MONOTONIC milliseconds. */
#include <string.h>
#include "oam.h"

static const uint8_t slow[6] = { 1, 0x80, 0xc2, 0, 0, 2 };
static const uint8_t oui[3] = { 0x11, 0x11, 0x11 };
/* Active, forwarding, no unsupported loopback/variable/event capabilities. */
static const uint8_t local[16] = {
	1, 16, 1, 0, 1, 0, 1, 0x05, 0xee, 0x11, 0x11, 0x11, 0x82, 0x71, 0, 1
};

static void reset(struct oam *o, enum discovery state)
{
	o->state = state;
	o->auth = IDLE;
	o->ctc = false;
	o->last_rx = o->next_info = o->next_auth = 0;
	memset(o->peer, 0, sizeof(o->peer));
	memset(o->remote, 0, sizeof(o->remote));
}

static uint8_t oam_state_flags(const struct oam *o)
{
	return o->state == SEND_ANY ? 0x50 :
	       o->state == SEND_LOCAL_REMOTE_OK ? 0x30 :
	       o->state == SEND_LOCAL_REMOTE ? 0x28 : 8;
}

static bool emit(struct oam *o, uint8_t *f, size_t n)
{
	memcpy(f, slow, 6);
	memcpy(f + 6, o->mac, 6);
	f[12] = 0x88;
	f[13] = 9;
	f[14] = 3;
	f[16] = oam_state_flags(o);
	if (o->send(o->ctx, f, n)) {
		o->errors++;
		return false;
	}
	o->tx++;
	return true;
}

bool oam_send_ext(struct oam *o, const uint8_t *oui, uint8_t opcode,
		  const uint8_t *data, size_t len)
{
	uint8_t f[1518] = { 0 };
	size_t total;

	if (len > sizeof(f) - 22)
		return false;
	memcpy(f, slow, 6);
	memcpy(f + 6, o->mac, 6);
	f[12] = 0x88;
	f[13] = 9;
	f[14] = 3;
	f[16] = oam_state_flags(o);
	f[17] = 0xfe;
	memcpy(f + 18, oui, 3);
	f[21] = opcode;
	if (len)
		memcpy(f + 22, data, len);
	total = 22 + len;
	if (total < 60)
		total = 60;
	return emit(o, f, total);
}

static void info(struct oam *o, uint64_t now)
{
	uint8_t f[64] = { 0 };
	uint8_t *p = f + 18;

	memcpy(p, local, 16);
	p += 16;
	if (o->state >= SEND_LOCAL_REMOTE) {
		memcpy(p, o->remote, 16);
		*p = 2;
		p += 16;
	}
	/* Extended discovery offers one OUI/version pair until selected. */
	if (o->ctc) {
		memcpy(p, (uint8_t[]){ 0xfe, 7, 0x11, 0x11, 0x11, 1, 0x30 }, 7);
		p += 7;
	} else {
		memcpy(p, (uint8_t[]){ 0xfe, 11, 0x11, 0x11, 0x11, 1, 0,
				       0x11, 0x11, 0x11, 0x30 }, 11);
		p += 11;
	}
	emit(o, f, p - f < 60 ? 60 : (size_t)(p - f) + 1);
	o->next_info = now + 1000;
}

void oam_tick(struct oam *o, uint64_t now, bool registered)
{
	if (!registered) {
		reset(o, WAIT_LLID);
		return;
	}
	if (o->state == WAIT_LLID)
		reset(o, ACTIVE_SEND_LOCAL);
	if (o->state >= SEND_LOCAL_REMOTE && now - o->last_rx >= 5000) {
		o->timeouts++;
		reset(o, ACTIVE_SEND_LOCAL);
	}
	if (now >= o->next_info)
		info(o, now);
}

static bool discover(struct oam *o, uint64_t now, const uint8_t *f, size_t n)
{
	const uint8_t *p = f + 18, *end = f + n;
	bool echo = false, seen = false, ext = false, ctc = false;
	enum discovery prev = o->state;

	if (n < 34 || p[0] != 1 || p[1] != 16 || p[2] != 1 ||
	    (((p[7] & 7) << 8) | p[8]) < 64)
		return false;
	for (p += 16; p < end && *p; p += p[1]) {
		if (end - p < 2 || p[1] < 2 || end - p < p[1] || *p == 1)
			return false;
		if (*p == 2) {
			if (seen || p[1] != 16)
				return false;
			seen = true;
			echo = !memcmp(p + 1, local + 1, 15);
		} else if (*p == 0xfe) {
			if (p[1] < 5)
				return false;
			if (!memcmp(p + 2, oui, 3)) {
				if (ext || p[1] < 7 || (p[1] - 7) % 4 || p[5] > 1)
					return false;
				ext = true;
				ctc = p[5] == 1 && p[6] == 0x30;
			}
		}
	}
	if (p == end)
		return false;
	memcpy(o->peer, f + 6, 6);
	memcpy(o->remote, f + 18, 16);
	o->last_rx = now;
	if (ext || !echo)
		o->ctc = ctc;
	o->state = !echo ? SEND_LOCAL_REMOTE :
		(f[16] & 0x18) == 0x10 ? SEND_ANY : SEND_LOCAL_REMOTE_OK;
	if (o->state != SEND_ANY || !o->ctc)
		o->auth = IDLE;
	if (prev != o->state && o->next_info > now + 100)
		o->next_info = now + 100;
	return true;
}

static bool authenticate(struct oam *o, uint64_t now, const uint8_t *f, size_t n)
{
	uint8_t resp[62] = { 0 };
	size_t len;

	if (!o->ctc || o->state != SEND_ANY || n < 25 ||
	    memcmp(f + 18, oui, 3) || f[21] != 5)
		return false;
	len = (f[23] << 8) | f[24];
	if (len > n - 25)
		return false;
	if (f[22] == 1) {
		if (len != 1 || f[25] != 1 || !o->loid[0] || now < o->next_auth)
			return false;
		resp[17] = 0xfe;
		memcpy(resp + 18, oui, 3);
		resp[21] = 5;
		resp[22] = 2;
		resp[24] = 37;
		resp[25] = 1;
		/* libca-oam ctc_oam_build_auth_resp right-aligns both fields. */
		memcpy(resp + 50 - strlen(o->loid), o->loid, strlen(o->loid));
		memcpy(resp + 62 - strlen(o->password), o->password, strlen(o->password));
		o->next_auth = now + 1000;
		o->auth = emit(o, resp, sizeof(resp)) ? SENT : IDLE;
		explicit_bzero(resp, sizeof(resp));
	} else if (o->auth == SENT && (f[22] == 3 || f[22] == 4) && len <= 1) {
		o->auth = f[22] == 3 ? SUCCESS : FAILED;
	} else {
		return false;
	}
	return true;
}

void oam_rx(struct oam *o, uint64_t now, const uint8_t *f, size_t n)
{
	bool ok = false;

	if (o->state == WAIT_LLID || n < 18 || n > 1518 || memcmp(f, slow, 6) ||
	    (f[6] & 1) || !memcmp(f + 6, (uint8_t[6]){0}, 6) ||
	    !memcmp(f + 6, o->mac, 6) || f[12] != 0x88 || f[13] != 9 ||
	    f[14] != 3 ||
	    (o->state >= SEND_LOCAL_REMOTE && memcmp(f + 6, o->peer, 6))) {
		o->rejected++;
		return;
	}
	if (f[17] == 0x00) {
		ok = discover(o, now, f, n);
	} else if (f[17] == 0xfe && n >= 22) {
		if (!memcmp(f + 18, oui, 3)) {
			if (f[21] == 5)
				ok = authenticate(o, now, f, n);
			else
				ok = ctc_rx(o, now, f, n);
		} else if (!memcmp(f + 18, "\x00\x10\x00", 3)) {
			ok = dpoe_rx(o, now, f, n);
		}
	}
	if (!ok) {
		o->rejected++;
		return;
	}
	o->rx++;
}
