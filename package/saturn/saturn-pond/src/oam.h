// SPDX-License-Identifier: GPL-2.0-only
#ifndef SATURN_OAM_H
#define SATURN_OAM_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum discovery { WAIT_LLID, ACTIVE_SEND_LOCAL, SEND_LOCAL_REMOTE, SEND_LOCAL_REMOTE_OK, SEND_ANY };
enum auth { IDLE, SENT, SUCCESS, FAILED };

struct oam {
	uint8_t mac[6], peer[6], remote[16];
	char loid[25], password[13];
	enum discovery state;
	enum auth auth;
	bool ctc;
	uint64_t last_rx, next_info, next_auth;
	unsigned int rx, tx, rejected, errors, timeouts;
	int (*send)(void *, const uint8_t *, size_t);
	void *ctx;
};

void oam_tick(struct oam *, uint64_t now_ms, bool registered);
void oam_rx(struct oam *, uint64_t now_ms, const uint8_t *, size_t);
#endif
