/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_soe.h — THE UPSTREAM GRANT SCHEME'S KEEPER AND ITS STATUS (W1447 part USO; common/omng_soe.h holds the rules). PURE tier:
 * every file through the daemon's hooks (omcid_main.c), the tests' fakes otherwise.
 *   omcid_soe_start   at the daemon's start (its configuration read, before any OLT frame): the record and the kept OLT read, the
 *                     ONE precedence (omng_soe_choose) run on the same inputs config_onu ran it on at boot — the status says which
 *                     source chose the starting scheme and why; the keeper armed with that source
 *   omcid_soe_tick    each second: gtc_alarm (start_offset_enable / _mode, allocations_lost) and the OLT-G maker this session
 *                     through the keeper (learn, rules i / ii / iii); the record written whole only when it changed
 *   omcid_soe_render  omcid.json's member `start_offset` (always present: STATUS_SCHEMA §24) */
#ifndef OMCID_SOE_H
#define OMCID_SOE_H
#include "omcid.h"
#include "../common/omng_soe.h"
struct omcid_rb_ops;

struct omcid_soe_hooks {
	void *user;
	bool (*read)(void *user, const char *path, char *out, u32 cap);    /* a file's text (false = none) */
	bool (*write)(void *user, const char *path, const char *text);     /* replace a file whole (temp + rename) */
	u32  (*wall)(void *user);                                          /* unix time */
};
void omcid_soe_hooks_set(const struct omcid_soe_hooks *h);
/* owner: gpon.onu.start_offset as stored; learn: gpon.onu.start_offset_learn's truth (omcid_config.c reads both) */
void omcid_soe_start(const char *owner, bool learn);
void omcid_soe_owner(const char *owner);
void omcid_soe_tick(u32 now_ms);
void omcid_soe_render(const struct omcid_rb_ops *rb);
u32  omcid_soe_writes(void);   /* the record writes since the start (the tests) */

#endif
