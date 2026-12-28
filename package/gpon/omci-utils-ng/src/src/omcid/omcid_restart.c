/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_restart.c — what follows the OLT's OMCI Reboot (omcid_restart.h) */
#include "omcid_restart.h"
#include "omcid_oltreq.h"   /* omcid_oltreq_log */
#include <string.h>

static struct omcid_rst_ops O;
static struct {
	u64  due_ms;       /* the module signs in again then (0 = no command waits) */
	u64  done_ms;      /* it last did so for a command (0 = never) */
	u64  until_ms;     /* the line must be back by then (0 = nothing waited for) */
	u64  look_ms;      /* the next look at it */
	bool service;      /* the OLT had made a GEM port before */
	bool full;         /* a full restart is under way */
	struct omcid_rst_counts c;
} R;

void omcid_rst_ops_set(const struct omcid_rst_ops *ops)
{
	memset(&R, 0, sizeof R);
	memset(&O, 0, sizeof O);
	if (ops)
		O = *ops;
}

void omcid_rst_counts(struct omcid_rst_counts *c) { *c = R.c; }

static bool flash_busy(void) { return O.flash_busy && O.flash_busy(O.user); }

/* a GEM port the OLT made: the first thing every service stands on */
static bool service(struct mib *mib)
{
	for (const struct me *me = mib_me_next(mib, 268, NULL); me; me = mib_me_next(mib, 268, me))
		if (me->origin == OMCID_ORIGIN_OLT)
			return true;
	return false;
}

static int full_restart(u32 delay_ms, const char *why)
{
	int rc = O.restart ? O.restart(O.user, delay_ms, why) : -1;
	if (rc == 0) {
		R.full = true;
		R.due_ms = R.until_ms = 0;
	}
	return rc;
}

static void count(u64 now_ms)
{
	u32 now = (u32)(now_ms / 1000u);
	if (R.c.n)
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The OLT sent the OMCI restart command: number %u since omcid started, "
				 "%u minutes after the last one", R.c.n + 1u, (now - R.c.last_s) / 60u);
	else
		R.c.first_s = now;
	R.c.n++;
	R.c.last_s = now;
}

int omcid_rst_command(u64 now_ms, u32 delay_ms)
{
	if (R.full)
		return 0;
	count(now_ms);
	if (R.done_ms && now_ms - R.done_ms < OMCID_RST_AGAIN_MS) {
		const char *no = flash_busy() ? "the flash is being written" :
				 now_ms < OMCID_RST_SPARE_MS && O.by_olt && O.by_olt(O.user) ? "it did so less than an hour ago" : NULL;
		if (!no) {
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The OLT repeated its restart command within %u minutes: the "
					 "module restarts in %u s", OMCID_RST_AGAIN_MS / 60000u, delay_ms / 1000u);
			return full_restart(delay_ms, "the OLT sent an OMCI reboot command");
		}
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The OLT repeated its restart command: the module does not restart for it, "
				 "%s", no);
	}
	R.due_ms = now_ms + delay_ms;
	omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] The OLT sent the OMCI restart command: the module signs in again in %u s", delay_ms / 1000u);
	return 0;
}

bool omcid_rst_begin(struct mib *mib, u64 now_ms)
{
	if (!R.due_ms) {
		if (R.until_ms)              /* another one, while the line is waited for: the time starts again */
			R.until_ms = now_ms + OMCID_RST_BACK_MS;
		return false;
	}
	R.due_ms = 0;
	R.done_ms = now_ms;
	R.service = service(mib);
	R.until_ms = now_ms + OMCID_RST_BACK_MS;
	R.look_ms = now_ms + OMCID_RST_LOOK_MS;
	return true;
}

bool omcid_rst_tick(struct mib *mib, u64 now_ms)
{
	bool up;
	if (R.due_ms && now_ms >= R.due_ms)
		return true;
	if (!R.until_ms || now_ms < R.look_ms)
		return false;
	R.look_ms = now_ms + OMCID_RST_LOOK_MS;
	up = O.line_up && O.line_up(O.user);
	if (up && (!R.service || service(mib))) {
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] After the OLT's restart command: the line is back after %u s",
				 (u32)((now_ms - R.done_ms) / 1000u));
		R.until_ms = 0;
		return false;
	}
	if (now_ms < R.until_ms || flash_busy())
		return false;
	omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] After the OLT's restart command: %s after %u s, the module restarts",
			 up ? "the OLT has not set up the services again" : "the line is not back",
			 (u32)((now_ms - R.done_ms) / 1000u));
	if (full_restart(0, "the line did not come back after the OLT's OMCI reboot command") != 0)
		R.until_ms = now_ms + OMCID_RST_LATER_MS;
	return false;
}
