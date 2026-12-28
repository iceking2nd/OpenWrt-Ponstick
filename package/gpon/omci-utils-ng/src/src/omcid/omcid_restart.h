/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_restart.h — the OLT's OMCI Reboot (ONU-G, circuit pack). The answer is the class's (omcid_reboot); this is what follows it.
 *
 * FIRST the module signs in again: the PON line off and on, a fresh MIB, everything the OLT reads as after a restart. That costs
 * the internet about 3 s, a full restart about 30.
 * A FULL RESTART follows when signing in again was not enough:
 *   the OLT sends the command again within OMCID_RST_AGAIN_MS of it, or
 *   the line is not back within OMCID_RST_BACK_MS: O5, and a GEM port made by the OLT where there was one before.
 * An OLT that sends the command again and again gets one full restart an hour for it (OMCID_RST_SPARE_MS) and is signed in to again in
 * between; the log and omcid.json's `olt_restarts` count the commands. No full restart is started while a flash job writes. */
#ifndef OMCID_RESTART_H
#define OMCID_RESTART_H

#include "omcid.h"

#define OMCID_RST_BACK_MS   180000u
#define OMCID_RST_AGAIN_MS  300000u
#define OMCID_RST_SPARE_MS 3600000u
#define OMCID_RST_LOOK_MS     1000u   /* how often the line is looked at while it is waited for */
#define OMCID_RST_LATER_MS   10000u   /* a full restart that could not be started is tried again */

struct omcid_rst_ops {
	void *user;
	int  (*restart)(void *user, u32 delay_ms, const char *why);   /* a full restart: 0 = started */
	bool (*line_up)(void *user);          /* the PLOAM state is O5 now */
	bool (*by_olt)(void *user);           /* this start of the module followed a full restart of ours for the OLT */
	bool (*flash_busy)(void *user);       /* a flash job writes */
};
void omcid_rst_ops_set(const struct omcid_rst_ops *ops);   /* copied, the state forgotten; NULL clears */

/* the equipment group's `reboot` hook: the command was accepted, to be carried out in delay_ms. 0 = it will be */
int  omcid_rst_command(u64 now_ms, u32 delay_ms);
/* a pass of the loop. true = the module signs in again now (the caller queues the re-registration) */
bool omcid_rst_tick(struct mib *mib, u64 now_ms);
/* a re-registration of any origin begins, the old MIB still there: true = it stands for the restart the OLT asked for */
bool omcid_rst_begin(struct mib *mib, u64 now_ms);

struct omcid_rst_counts { u32 n, first_s, last_s; };   /* the commands since omcid started; CLOCK_MONOTONIC seconds */
void omcid_rst_counts(struct omcid_rst_counts *c);

#endif
