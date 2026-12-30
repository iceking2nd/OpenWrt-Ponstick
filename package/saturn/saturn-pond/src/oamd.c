// SPDX-License-Identifier: GPL-2.0-only
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/file.h>
#include <uci.h>
#include "oam.h"

#ifndef PON
#define PON "/sys/class/saturn-pon/pon0/"
#define RUN "/var/run/saturn-pon/"
#endif
#define STATUS RUN "daemon.json"
static volatile sig_atomic_t stopping;

static void stop(int sig)
{
	(void)sig;
	stopping = 1;
}

static int config(struct oam *o)
{
	struct uci_context *u = uci_alloc_context();
	struct uci_package *pkg = NULL;
	struct uci_section *s;
	const char *id, *pw, *mode, *pon_mode;
	int ret = -1;

	if (!u)
		return -1;
#ifdef OAM_TEST
	uci_set_confdir(u, PON);
#endif
	if (uci_load(u, "gpon", &pkg) ||
	    !(s = uci_lookup_section(u, pkg, "onu")))
		goto out;
	mode = uci_lookup_option_string(u, s, "saturn_epon_mode");
	if (mode && strcmp(mode, "2"))
		goto out;
	pon_mode = uci_lookup_option_string(u, s, "pon_mode");
	if (pon_mode && !strcmp(pon_mode, "1g-epon"))
		o->epon_key_len = 3;
	else
		o->epon_key_len = 9;
	id = uci_lookup_option_string(u, s, "epon_loid");
	pw = uci_lookup_option_string(u, s, "epon_password");
	if ((id && strlen(id) >= sizeof(o->loid)) ||
	    (pw && strlen(pw) >= sizeof(o->password)))
		goto out;
	if (id)
		strcpy(o->loid, id);
	if (pw)
		strcpy(o->password, pw);
	ret = 0;
out:
	uci_free_context(u);
	return ret;
}

static int transmit(void *ctx, const uint8_t *data, size_t len)
{
	return write(*(int *)ctx, data, len) == (ssize_t)len ? 0 : -1;
}

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int link_state(void)
{
	unsigned int mask;
	FILE *f = fopen(PON "llid", "r");
	if (!f)
		return -1;
	int ok = fscanf(f, "reg_mask=0x%x", &mask);
	fclose(f);
	return ok == 1 ? !!(mask & 1) : -1;
}

static int identity(struct oam *o)
{
	uint8_t *m = o->mac;
	FILE *f = fopen(PON "epon_mac", "r");
	if (!f)
		return -1;
	int ok = fscanf(f, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
			m, m+1, m+2, m+3, m+4, m+5);
	fclose(f);
	return ok == 6 && !(m[0] & 1) && memcmp(m, (uint8_t[6]){0}, 6) ? 0 : -1;
}

static int publish(const struct oam *o)
{
	static const char *const state[] = {
		"WAIT_LLID", "ACTIVE_SEND_LOCAL", "SEND_LOCAL_REMOTE",
		"SEND_LOCAL_REMOTE_OK", "SEND_ANY"
	};
	static const char *const auth[] = { "Idle", "Sent", "Success", "Failed" };
	FILE *f = fopen(STATUS ".oamd", "w");
	if (!f)
		return -1;
	int n = fprintf(f, "{\"profile\":\"CTC\",\"running\":true,\"protocol\":\"EPON OAM\","
		"\"pid\":%ld,\"oam_state\":\"%s\",\"loid_auth\":\"%s\","
		"\"ctc30\":%s,\"rx_frames\":%u,\"tx_frames\":%u,"
		"\"rejected\":%u,\"tx_errors\":%u,\"timeouts\":%u}\n",
		(long)getpid(), state[o->state], auth[o->auth], o->ctc ? "true" : "false",
		o->rx, o->tx, o->rejected, o->errors, o->timeouts);
	if (fclose(f) || n < 0 || rename(STATUS ".oamd", STATUS)) {
		unlink(STATUS ".oamd");
		return -1;
	}
	return 0;
}

int main(void)
{
	struct oam o = { .send = transmit, .epon_key_len = 9 };
	uint64_t next = 0, status = 0;
	int fd, lock, registered = 0, rc = 1;
	uint8_t frame[2048];

	lock = open(RUN "oamd.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
	if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB))
		return 1;
	if (identity(&o) || config(&o)) {
		fprintf(stderr, "oamd: EPON identity or configuration unavailable\n");
		goto out;
	}
#ifdef OAM_TEST
	fd = OAM_TEST;
#else
	fd = open("/dev/saturn_omci", O_RDWR | O_NONBLOCK | O_CLOEXEC);
#endif
	if (fd < 0)
		goto out;
	o.ctx = &fd;
	signal(SIGINT, stop);
	signal(SIGTERM, stop);
	while (!stopping) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		uint64_t now = now_ms();

		if (now >= next) {
			if ((registered = link_state()) < 0 || identity(&o))
				break;
			next = now + 100;
		}
		oam_tick(&o, now, registered);
		if (now >= status) {
			if (publish(&o))
				break;
			status = now + 500;
		}
		int n = poll(&p, 1, 100);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL)))
			break;
		if (p.revents & POLLIN) {
			ssize_t len = read(fd, frame, sizeof(frame));
			if (len < 0 && (errno == EAGAIN || errno == EINTR))
				continue;
			if (len <= 0)
				break;
			now = now_ms();
			if (now >= next) {
				if ((registered = link_state()) < 0)
					break;
				next = now + 100;
			}
			oam_tick(&o, now, registered);
			oam_rx(&o, now, frame, len);
		}
	}
	rc = stopping ? 0 : 1;
	close(fd);
out:
	unlink(STATUS);
	explicit_bzero(&o, sizeof(o));
	close(lock);
	return rc;
}
