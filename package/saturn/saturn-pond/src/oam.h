// SPDX-License-Identifier: GPL-2.0-only
#ifndef SATURN_OAM_H
#define SATURN_OAM_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum discovery { WAIT_LLID, ACTIVE_SEND_LOCAL, SEND_LOCAL_REMOTE, SEND_LOCAL_REMOTE_OK, SEND_ANY };
enum auth { IDLE, SENT, SUCCESS, FAILED };

#define CTC_MAX_PORTS		8
#define CTC_VLAN_MAX		16
#define CTC_LLID_MAX		32
#define CTC_QUEUE_MAX		8

struct ctc_vlan_tag {
	uint16_t tpid, vid;
};

struct ctc_vlan_xlate {
	struct ctc_vlan_tag old, dst;
};

struct ctc_vlan_cfg {
	uint8_t mode;
	struct ctc_vlan_tag def;
	uint8_t count;
	struct ctc_vlan_xlate entries[CTC_VLAN_MAX];
};

struct ctc_llid_queue {
	uint8_t num;
	struct {
		uint16_t qid, wrr;
	} q[CTC_QUEUE_MAX];
};

struct ctc_state {
	struct ctc_vlan_cfg vlan[CTC_MAX_PORTS];
	struct ctc_llid_queue llid_queue[CTC_LLID_MAX];
	uint8_t mc_switch;
	uint8_t llid_num;
	uint8_t key[2][16];
	uint8_t key_ok[2];
	uint8_t enc_on;
};

struct oam {
	uint8_t mac[6], peer[6], remote[16];
	char loid[25], password[13];
	enum discovery state;
	enum auth auth;
	bool ctc;
	uint64_t last_rx, next_info, next_auth;
	unsigned int rx, tx, rejected, errors, timeouts;
	uint8_t epon_key_len;
	unsigned int dpoe_rx, dpoe_tx;
	int (*send)(void *, const uint8_t *, size_t);
	void *ctx;
	struct ctc_state ctc_state;
};

void oam_tick(struct oam *, uint64_t now_ms, bool registered);
void oam_rx(struct oam *, uint64_t now_ms, const uint8_t *, size_t);
bool oam_send_ext(struct oam *, const uint8_t *oui, uint8_t opcode,
		  const uint8_t *data, size_t len);
bool ctc_rx(struct oam *, uint64_t now, const uint8_t *, size_t);
bool dpoe_rx(struct oam *, uint64_t now, const uint8_t *, size_t);
#endif
