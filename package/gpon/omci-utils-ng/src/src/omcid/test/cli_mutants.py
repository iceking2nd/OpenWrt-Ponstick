#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""cli_mutants.py — the command-line (`cli`), ubus-listener and ME 134 UCI / ifup tests can FAIL (TASKS #375, the external interfaces): each MUTANT below
(one needle of src/omcid replaced) must make a NAMED group of checks of the host unit test FAIL; the unmutated build must pass.

    make -C omci-utils-ng test-omcid-mutants          (in MUTANT_TESTS)
    cli_mutants.py --top <omci-utils-ng> --work <dir> --host-cc "<HOSTCC HOST_TEST_FL + omcid includes>" --srcs "<the sources of
                   build/host/omcid_test, in its rule's order>" [--only id,id] [--cost-file F] [--run-timeout S] [--list]

How: every source of the unit test (its make rule's list: test/*.c, the PURE tier of src/omcid, the shared PURE sources) is
compiled ONCE to an object; per mutant only the mutated file is recompiled (from a copy under --work) and linked with the
other objects, then build/host-style omcid_test runs with cwd = --top (its fixtures are top-relative). The mutants run side by
side through tools/mutlib.py (the machine's test pool, the dearest first by --cost-file, the unmutated control first; MUTLIB_ONLY,
MUTLIB_PLANT_SURVIVOR=1|each — one identity mutant per mutated FILE —, MUTLIB_PLANT_BROKEN=1, MUTLIB_PLANT_HUNG=1,
MUTLIB_PLANT_KILLED=1 — the run killed by SIGKILL from outside after 3 s: it must read BROKEN). Each run
ENDS AT ITS FIRST FAILING CHECK NAMING THE MUTANT'S GROUP (OMCID_TEST_STOP, test/omcid_test.c expect(): up to it the run is the
whole run, so the catch and its first check are the whole run's; a mutant not caught runs every test — TASKS #834 part BL5). A
run is bounded twice: by CPU time (--cpu-limit, 60 CPU-s: a mutant that makes the test compute for ever, an endless loop, is
killed by SIGXCPU and is CAUGHT as a test that does not end, printed and counted apart from the catches by a check ("computes
forever: CPU limit 60 s"; mutlib.caught_forever) — deterministic, whatever the host's load; the old driver called any
run past 60 s of WALL time caught, so a slow survivor on a loaded host read as caught) and by wall time (--run-timeout, 900 s: a
run that WAITS for ever, using no CPU, is ended and reads TIMEOUT — neither caught nor survived, the row fails). The whole
unmutated run takes ~13 CPU-s and runs under the same CPU limit (the control prints its CPU-s). A death by any OTHER signal
than the test's own (SEGV ABRT BUS FPE ILL TRAP SYS: a fault, a sanitiser's abort) — SIGKILL, SIGTERM, SIGHUP, SIGINT … — came
from outside (a memory cap's kill) and reads BROKEN, never caught (mutlib.death; the old driver called any death caught). A
mutant is CAUGHT
when the test exits non-zero AND a "FAIL <check>" line contains the mutant's group (`cli golden` = a reply or an upstream frame
differs from stock2's captured one; `cli:` / `ubus:` / `ifevent:` / `134 ` / `134 static with no address` / `134 DHCP` / `134 link up` / `134 Get: DNS` / `134 instance 1` / `347 DNS` / `347 DHCPv6 without the enable bit` / `347 static + on-link` / `347 destroy` / `cli s1` / `ploam` / `power:` = the named unit checks;
`ZTE DS` / `65282:` / `pots:` = the last DEFERRED groups' checks, ME 65282 and ME 53, 2026-10-15; `swdl memrule` = ME 7's
capture memory rule, TASKS #622; `fwver:` / `swdl reader` = the End's version readers (OMCID-FIX(swdl cramfs version),
2026-10-17: omcid_test_fwver.c / omcid_test_swdl.c t_swdl_reader); `swdl stream` = the version read on the stream, the same answers
for a kept, a refused and a dropped capture (OMCID-FIX(swdl stream version), W850: omcid_test_swdl.c t_swdl_stream); `swdl loop` = the OLT's
Activate of a REAL slot read back and presented after the re-registration (W868: omcid_test_swdl.c t_swdl_real_slot); `swdl keeps commit` = the Activate under a model stating activate_keeps_commit keeps the commit, and a restart of the unit runs the committed image (W1462 SW: t_swdl_keeps_commit); `rl:` / `rereg:` / `cred:` = the in-process reload's plan, re-registration sequence and
credentials, TASKS #620, omcid_test_reload.c; `rereg state:` / `UNI map survives` = TASKS #634's state a fresh start has (omcid_test_reload.c t_rereg_state,
omcid_test_alarm.c t_events_link); `omcc a3 and later` = OMCID-FIX(omcc a3 and later), the tester report of
2026-10-17; `Encryption key errors` / `268 key ring` / `310: ` / `336 ` = TASKS #629's later-G.988 attributes; `TASKS #630` = the Set
core's answer to a refused me_update, 3 + the whole Set mask, on the table classes 49 / 301 and the UNI group; `logcap:` = the -l
file's size bound, OMCID-FIX(log size bound), TASKS #636, omcid_test_logcap.c; `ip_hosts` / `134/0 NO_IF` = gpon.onu.ip_hosts' added
ME 134 instances and their missing interface, OMCID-FIX(ip hosts option), W866: omcid_test_config.c t_cfg_ip_hosts, t_rl_plan,
omcid_test_uni.c t_uni_iphost_noif; `309 rows` = the ME 309 / 65531 ACL tables without a row bound, grown under the memory floor, W871:
omcid_test_mcast.c t_mc_309_rows / t_mc_65531_rows; `w874 mib` / `w874 mc` / `w874 171` / `w874 pm` / `w874 misc` / `w874 map` /
`w874 pool` = W874's pools and tables past their static parts, grown under the memory floor: t_w874_* in omcid_test_alarm.c,
_mcast.c, _vlan.c, _pm.c, _misc.c, _bounds.c; `w878 copies` = the ONE table-copy store all table classes share, the misc
group's since W878 — eviction, keying, the 60-s timeout, a failed copy, a Delete: omcid_test_misc.c t_w878_copies; `onu3g:` =
the OEM ONT's refusal of ONU3-G, ME 441 (result 4, every other content byte 0), W936: omcid_test_onu3g.c t_persona_onu3g_oem; `w1035 …` =
the overlay's mechanisms after the r671 review (W1030 F1-F6: R6 per port, a refused write or undo, the LOCAL family's yield, the
LOCAL ids, the HWTC rows, the OLT's Set on its own image, R4's candidate, the compile's upper bound): omcid_test_place.c; `plan:` /
`owner:` / `route:` / `then-own:` / `held:` / `two points` = the router point from the OLT's own plan (the services decide it, one LAN owner, R5's
routing of a point the module lacks, our LOCAL VLAN operation yielding to the OLT's, the hysteresis), TASKS #696: omcid_test_place.c; `omcc 80 and 81`
= OMCC 0x80 / 0x81 at 0x86's bit, TASKS #666: t_eq_omcc, t_fw_omcc, t_fw_omcc_80; `mib build fallback` = the fallback configuration
and the document's mib_fallback, TASKS #666: omcid_test_config.c t_cfg_fallback; `loid verdict` = the OLT's LOID verdict, ME 65530
attribute 4 — its origin, attribute 4 moved, one line per change, the meanings and levels, TASKS #656: omcid_test_misc.c t_misc_65530; `persona` = the
persona mechanism and the FGW6 persona, each OEM answer rule off in turn, TASKS #687: omcid_test_persona.c; `mode undefined attr` = a Get of an attribute the class does not define, answered by the persona's
stock ONT (OMCID-FIX(get undefined attr), TASKS #686, W1289): omcid_test_mode.c t_mode_get_undef; `hgu cu` / `hgu veip` /
`hgu ctc` / `untag:` / `check:` / `g1 (TASKS #693)` / `rf:` = W1090's R8 (the OLT's service VLANs passed to the router as they are), the
router-frame observer, the service-level check, the one multicast rule with the core and the RF video service, TASKS #692 / #693 /
#700: omcid_test_place.c; `r9 delivery` = W1131's R9 (the router's untagged frames as the OLT or the owner's PVID has them, never a
VLAN the module chooses; thaad's line tagged as his OLT set it): t_place_r9_delivery; `deliver …` = the owner's delivery choice
judged by what the router receives (W1187, OMCID-FIX(owner delivery first)): t_place_owner_delivery; `deliver prio` = that walk
with the priority the service's frames carry (W1200, the r680 review's M1): t_place_delivery_priority;
`me78 undefined:` / `me78 valid:` = an ME 78 with modes G.988 does not define is stored, never realised, and leaves the owner's
settings placed; a valid one keeps the slot (TASKS #730, W1147): t_place_me78_undefined_modes; the local settings' reason codes
(TASKS #732) are `local:` / `local` checks of t_place_local_state;
`unavailable:` / `observer ok:` / `pre-bridge:` = W1112's observer precondition (no exception
bit unless the redirection rows copy to the exc queues; the bound LAN profile) and W1108 F2's untagged.why before a bridge:
omcid_test_place.c t_untag_unavailable / t_svc_untagged_pre_bridge;
`ety slot` = OMCID-FIX(ety slot), TASKS #703: an ext-VLAN Ethertype code n in custom slot n, code 5 = EAPOL 0x888E, the other words
as read back: omcid_test_vlan.c t_vlan171_ety_slot / t_vlan_find_rule; `tbs driver kept` = OMCID-FIX(driver shapers kept), W1151:
the upstream shapers never take mod_onu's own 64-66: omcid_test_qos.c t_qos_tbs_driver_kept; `g10:` = the Service Map's `ethertype` names,
omcid_test_place.c t_svc_ethertype; `310: read-out` / `api: me.get 310 attr 6` / `onu-g logical: read-out` = the ONE
attribute-validity rule the OLT path and the owner's read-out share (omcid_attr_valid, W1135): omcid_test_mcast.c t_mc_310,
omcid_test_api.c t_api_me_get, omcid_test_equip.c t_eq_onu_g_logical; `tv ` = the TV document and the multicast core's output-only
state behind it, W1150: omcid_test_place.c t_tv_*; `un traffic` = the frames on the GEM ports of a service placed nowhere, the Service Map's `traffic` of it, W1180 (TASKS #754): omcid_test_place.c t_svc_un_traffic; `us queue:` = the Service Map's upstream queue of a GEM port, the one the module programs (W1430 §4 (e): omcid_gemctp_us_queue read, never what ONU-G attribute 4 presents): omcid_test_place.c t_svc_us_queue; `persona profile` = the version-2 `persona` document — a presented
row, a `from`, the keys, a change's state, a fact's applied flag (TASKS #734, W1189 packages C0 / C2):
omcid_test_profile.c; `persona resolve <rule>` = the resolver rule by rule (R1-R6), the fixed answers at the dispatcher's first
step, the export, the library document (W1189 package C2): omcid_test_resolve.c; `rl: profile` / `rl: persona` = the reload
plan by the resolved profile's keys: omcid_test_reload.c t_rl_plan_profile / t_rl_plan_persona / t_rl_plan_persona_owner; `ani-g test select` / `336 under the FGW6` = a stack's quirks (the Huawei
ANI-G Test of any select) and the FGW6's ME 336, TASKS #735 / #736: omcid_test_equip.c; `mode ext len` / `persona library` = the
stack's extended answer lengths and their loader, TASKS #745: omcid_test_mode.c t_mode_ext_len, omcid_test_persona.c
t_persona_library; `persona library refuses: <why>` / `persona library format 3` / `persona local` / `persona cache` /
`persona check` / `persona rows` / `persona owner provisional` = library format 3 (TASKS #734, W1189 package C1): each refusal
of the loader by its own sentence, the format-3 fields, the local profiles, the cache's sweep, one profile document checked,
the row grammar, a provisional device never automatic: omcid_test_persona.c t_persona_library / t_persona_local /
t_persona_rows / t_persona_owner; `persona instances` = a model's own instances (W1334 part M1b: its compiled rows read for the
persona in force alone, what a row names, the kind `instances`): omcid_test_rows.c t_persona_inst_*; `persona defaults` = the
class's initial image carried (W1334 part M4a: every class entry's `defaults` at an attribute it lists, at its size, read back
field by field; the loader's refusals; part M4c: the zero mask `zero_defaults` and the two forms' one image, a restatement's
default at omcid's table refused): omcid_test_rows.c t_persona_defaults; `347 Set attr 15` = ME 347's
G.988 attribute 15, TASKS #736: omcid_test_uni.c t_uni_ip6host; `group class == model` = a handler group's R / W / set-by-create
words held to the stock2 model's, the only reader of them where the model carries the attribute (W1334 part T26:
omcid_test_mib.c t_fw_group_consistency) —
or the test died by its own hand (a sanitizer abort, a fault, a non-zero exit without the summary line, reported as such). The needle must occur exactly once in its file (else BROKEN PROBE).
rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN PROBE (the control failed, a build failed, a needle not unique, a group
name bound twice at module level — W1320 —, a run past its wall-time limit, a run killed from outside) · 3 usage (an unknown --only id, a missing option).

Limitations: the SYS tier (omcid_sys_ubus.c / sysglue/: libubus, libuci) is MIPS-only and not in the unit
test; it is exercised by test/cli_xdiff.py against stock2 in the omcid_exec_diff chroot, not mutated here. A mutant that
changes only stock2-invisible state (e.g. a timing constant) cannot be caught by the golden replies and is not listed;
neither are the EQUIVALENT mutants found while writing the list (proved, not just survived):
  · c_strto's `0x` needs a hex digit after it: without the rule "0x" parses as 0 consuming nothing instead of 0 consuming
    "0" — the value is 0 either way and every caller re-parses the rest as nothing (cli_scan) or ignores it (hex words);
  · mec_create's "a failed create leaves no ME" delete: every Create action the vlan_injector classes reach removes its
    own ME on a failure (measured: `mec 47 3 77`, `mec 47 9 …`, `mec 84 2`, `mec 84 9`, `mec 310 9 …`, `mec 311 9 0` all
    leave md equal to stock2's with and without it) — the delete is stock2's contract (@0x40c0a6) kept for a class whose
    action does not; INFERENCE: unreachable today, so no golden step can catch its removal;
  · the ubus listener's AVC-mask test: ME 134's attributes 9..15 all carry 'A' (src/omcid/me_desc/omcid751_me.json), so
    sending without the test is the same frames for the only class the listener writes;
  · ME 49's `need` (bpft_need, W878): an instance holds at most 256 rows (the row index is 8 bits and a Set of a present
    index replaces it, bpft_tbl_set), 256 x 8 = 2,048 B, inside the copy store's 4,096-B static part — without the hook the
    same buffer is used. Kept so the size is the one stock2's tbl_copy mallocs, whatever the counts say.
Retired 2026-10-31 with the code it mutated (TASKS #675): `if_lan_is_host` ("lan" = ME 134 instance 1 — instance 1 has no
interface since OMCID-FIX(ip host via netifd)). Retired 2026-10-15 with the code they mutated (the #375 parity work): `create_code_related` (PROC_ERR of 84 / 310 / 311 -> -11:
those creates answer 3 with no execution bit now, the PARAM_ERR arm — `create_code_param_noexec` mutates it), `med_bare_delete`
and `med_moves_sync` (med runs mib_me_delete directly, as stock2's 0x40741c does — no Delete action, no data sync to put back).
"""
import argparse, ast, os, resource, shlex, shutil, signal, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402
import test_slots  # noqa: E402

G, C, U, I = "cli golden", "cli:", "ubus:", "ifevent"   # "ifevent" = the ifevent: and the ifevent flow: checks
S1, P, W = "cli s1", "ploam", "power:"   # the coverage wave's unit checks (omcid_test_cli.c t_cli_s1 / t_cli_power_shedding,
                                        # omcid_test_ploam.c + omcid_test_mcast.c t_mcc_ploam_leave_o5)
H = "134 "                     # ME 134's unit checks (test/omcid_test_uni.c t_uni_iphost: the netifd requests, the Set result)
ZD, ZM, PO = "ZTE DS", "65282:", "pots:"   # the last DEFERRED groups (2026-10-15): omcid_test_mcast.c t_zte_api / t_zte_me,
                                           # omcid_test_pots.c t_pots
MR = "swdl memrule"            # TASKS #622 follow-up (2026-10-15): ME 7's capture memory rule (omcid_test_swdl.c t_swdl_memory)
FV, SR = "fwver:", "swdl reader"   # 2026-10-17: the cramfs version reader (omcid_test_fwver.c) and the End's reader chain (swdl.c)
SS = "swdl stream"             # W850: OMCID-FIX(swdl stream version) — the same answers kept / refused / dropped (t_swdl_stream)
SL = "swdl loop"               # W868: the OLT's Activate of a REAL slot survives the re-registration (t_swdl_real_slot; the recorded
                               # sessions' t_swdl_loop_recorded runs only with OMCID_SWDL_LOOP_RECORDINGS: make test-omcid-swdl-loop)
IA = "ident active"            # W1294: OMCID-FIX(identity active image) — the identity's image 0 runs (t_swdl_ident_active)
KC = "swdl keeps commit"       # W1462 SW: under a model stating activate_keeps_commit the Activate keeps the commit; a restart of
                               # the unit runs the committed image (omcid_test_swdl.c t_swdl_keeps_commit)
RL, RR, CR = "rl:", "rereg:", "cred:"   # TASKS #620: omcid_test_reload.c t_rl_plan / t_rereg_seq + t_rereg_rebuild / t_rereg_cred
LO = "lan order:"              # TASKS #620 (bench r654, W795): t_rereg_lan_order — the REAL teardown + build vs the line-off window
RS = "rereg state:"            # TASKS #634 (W802): t_rereg_state — the state a fresh start has (the meter record, SCE, queue, notify)
OA = "omcc a3 and later"      # tester report 2026-10-17: OMCID-FIX(omcc a3 and later) — t_eq_omcc / t_fw_omcc / t_fw_omcc_later
ID = "ident"                   # TASKS #621 (W797): the identity omcid sets — "ident:" / "ident sw:" checks (t_cfg_identity, t_eq_ident, t_swdl_ident_presented)
LD, LD6 = "loid:", "65530: "   # D37 (W804): the LOID pair UCI first — t_cfg_loid's "loid:" checks, t_misc_65530's "65530: " ones
LV = "loid verdict"           # TASKS #656 (W992): t_misc_65530's OLT LOID verdict checks (origin, attribute 4 moved, line, meanings)
# TASKS #629 (8.19.3's later-G.988 attributes): ME 341 attr 7 (omcid_test_pm.c), ME 268 attr 10 (omcid_test_qos.c
# t_qos_gemctp_keyring), ME 310 attr 7 (omcid_test_mcast.c t_mc_310), ME 336's capability bound + OMCC 0xA4 layout
# (omcid_test_equip.c t_eq_dyn_pwr_later)
KE, KR, PV, DP = "Encryption key errors", "268 key ring", "310: ", "336 "
# TASKS #630: stock2's one Set core answers a failed me_update with 3 + the WHOLE Set mask (@0x42a032-0x42a03e) — the table
# classes' Set (49 / 301, omcid_test_misc.c t_misc_49) and the UNI group's (omcid_test_uni.c t_uni_pptp_set)
T6 = "TASKS #630"
# TASKS #632 N1.0: the ubus API's rt side (omcid_ubusapi.c, omcid_test_api.c) — the renderer, the cursor, the generation pair
API = "api:"
FA = "facts:"                  # TASKS #632 N1.1 (W806): t_api_facts — omcid.json's session / mib_state / olt
# W866 (TASKS #633 MT1): gpon.onu.ip_hosts — "ip_hosts" = t_cfg_ip_hosts (reader, loader, document) + t_rl_plan's ip_hosts
# checks; "134/0 NO_IF" = t_uni_iphost_noif (an added instance has no interface: init, Set, Get, ifup event, shutdown)
IH, NI = "ip_hosts", "134/0 NO_IF"
# W871 (TASKS #648 (2)): the ME 309 / 65531 ACL tables' growth under the memory floor (omcid_test_mcast.c t_mc_309_rows /
# t_mc_65531_rows; the recorded session's t_mc_309_recorded runs only with OMCID_MOP_RECORDINGS: make test-omcid-mop-rows)
MO = "309 rows"                  # (t_mc_309_rows: every check named "309 rows: …")
# W874 (TASKS #648 (4) + the omcid-wide census): every pool / table past its static part grows under the memory floor —
# omcid_test_alarm.c t_w874_mib, omcid_test_mcast.c t_w874_mc_inst / _rows / t_w874_mcc_groups, omcid_test_vlan.c t_w874_vlan,
# omcid_test_pm.c t_w874_pm, omcid_test_misc.c t_w874_misc, omcid_test_bounds.c t_w874_pool / t_w874_map
W8B, W8C, W8V, W8P, W8X, W8M, W8L = "w874 mib", "w874 mc", "w874 171", "w874 pm", "w874 misc", "w874 map", "w874 pool"
# W878 (TASKS #652): the ONE table-copy store every table class shares, the misc group's included — stock2's 5 slots (the keyed
# slot, else the first invalid, else the FIRST valid evicted), the 60-s timeout re-armed per use, a failed copy's slot valid with
# no timeout, a Delete leaving the copies (omcid_test_misc.c t_w878_copies)
W878 = "w878 copies"
# a handler group's class against the stock2 model (omcid_test_mib.c t_fw_group_consistency): a group's R / W / set-by-create
# word that the model carries too is read by nothing else since the request layout and the shown attribute became the model's
# (omcid_mib.c omcid_attr_shown reads me_attr / sbc_mask only for an attribute the model lacks) — so the consistency check is the
# test that sees a group's word drift from the model's
GRP = "group class == model"
# W923: stock2 me_alarm_set's ARC reads through me_attr_get (the getters) and its me_attr_write = me_data_write (whole-ME read,
# validate, the class's update with the mask, the store, the AVC) — omcid_test_alarm.c t_w923_arc_reads ("w923 arc"), and the
# link / init scenarios the internal write serves (t_events_link "link: unknown speed", t_events_link_init "init: uninitialised")
W923, W923L, W923I = "w923 arc", "link: unknown speed", "init: uninitialised -> op state 1"
# W936 (TASKS #664): the OEM ONT's refusal of ONU3-G (ME 441) — result 4, mask 0, every content byte 0 (CIG MecMgr's receive
# path) — omcid_test_onu3g.c t_persona_onu3g_oem; the recorded session's t_onu3g_recorded runs only with OMCID_ONU3G_RECORDINGS:
# make test-omcid-onu3g
O3 = "onu3g:"
# TASKS #666 (W945): OMCID-FIX(omcc 80 and 81) — 0x80 / 0x81 at 0x86's bit (omcid_test_equip.c t_eq_omcc, omcid_test_mib.c t_fw_omcc /
# t_fw_omcc_80: every known version x every fixture template builds and reports itself); OMCID-FIX(mib build fallback)'s pure half —
# the fallback configuration and the document's mib_fallback (omcid_test_config.c t_cfg_fallback; the daemon's half is
# tools/omcid_exec_diff/fallback_mutants.py, make test-omcid-fallback-mutants)
O8, FB = "omcc 80 and 81", "mib build fallback"
PE = "persona"                 # TASKS #687 (W1064): omcid_test_persona.c's checks (each one is named "persona ...")
SH = "persona shown"           # W1342 (W1334 step 2, TASKS #782): omcid_test_persona.c t_persona_shown — what the OLT is shown
CL = "persona closed"          # W1342 (W1334 step 2, W1333 M2): omcid_test_persona.c t_persona_closed — the closed instance set
AC = "accept"                  # TASKS #689 (W1066): omcid_test_accept.c's checks (each one is named "accept ...")
MD = "mode"                    # W1079: omcid_test_mode.c's checks (each one is named "mode ...")
AT = "ani-g test select"        # TASKS #735 (W1159): omcid_test_equip.c t_mode_anig_select
D6 = "336 under the FGW6"      # TASKS #736 (W1159): omcid_test_equip.c t_persona_dyn_pwr
XL = "mode ext len"            # TASKS #745 (W1163): omcid_test_mode.c t_mode_ext_len (the stack's extended answer lengths)
PL = "persona library"         # TASKS #745 (W1163): omcid_test_persona.c t_persona_library (the ext_lengths fact's loader)
PP = "persona profile"         # TASKS #734 (W1189 package C0): omcid_test_profile.c — the version-2 `persona` document
R15 = "347 Set attr 15"        # TASKS #736 (W1163): omcid_test_uni.c t_uni_ip6host (G.988's attribute 15 of ME 347)
ES, G10 = "ety slot", "g10:"   # TASKS #703 (W1104): OMCID-FIX(ety slot) — omcid_test_vlan.c; the Service Map name — t_svc_ethertype
TV = "tv "                     # W1150: the TV document — omcid_test_place.c t_tv_* (each check is named "tv ...")
TK = "tbs driver kept"         # W1151: OMCID-FIX(driver shapers kept) — omcid_test_qos.c t_qos_tbs_driver_kept
PQS = "pq scale own"         # W1427 V4 + the owner's decision: OMCID-FIX(pq scale own) — omcid_test_equip.c t_eq_onu2_g /
                               # t_eq_ani_g_update, omcid_test_qos.c t_qos_pq_us / t_qos_pq_scale_own / t_qos_pq_scale_answers
AS = "asked "                  # W1158 (TASKS #738): what the OLT asked — omcid_test_asked.c (each check is named "asked ...")
W1297 = "w1297 "               # W1297: a persona's classes from its OEM's tables — omcid_test_pm.c t_persona_w1297_pm
W1299 = "w1299 "               # W1299: its review's fixes — omcid_test_pm.c t_persona_w1297_pm, omcid_test_profile.c t_persona_w1299_keys_olt
ON3 = "onu3g"                  # W1303: ME 441 as a persona capability — omcid_test_onu3g.c t_persona_onu3g_oem / t_persona_onu3g
OT = "oem attach"              # W1303: the OEM table in force (read for the base alone) — omcid_test_persona.c t_persona_oem_attach
PLF = "persona life"           # W1303 / W1310: the lifetime under the daemon's sequence — omcid_test_life.c t_persona_life_*
OLT = "olt mode"               # W1344 (W1334 step 4): the one named-mode mechanism — omcid_test_olt.c t_olt_* (each check "olt mode ...")
REQ = "request layout"         # W1334 line C (TASKS #804): the OLT's request read by the model's class table — omcid_test_request.c
RQA = "request action"         # W1334 line C, part C2: the request a class does not take, the access word WS — omcid_test_request.c
RQU = "request unknown"        # W1334 line C, part C5: a class the stock ONT lacks (unknown_class, create_unknown_class) — omcid_test_request.c
ATAB = "persona attr table"   # W1334 part O6d: an owner's row makes a fact the grammar states — omcid_test_resolve.c t_persona_attr_table
AFORM = "persona attr form"    # W1334 part O6h: the entry's form a member of the fact — omcid_test_resolve.c t_persona_attr_form
APRES = "persona attr present"  # W1334 part O6h: r / rw lay the attribute present — omcid_test_resolve.c t_persona_attr_present
AIMG = "persona attr image"    # W1334 part O6h: the image laid from the fact with the rows — omcid_test_resolve.c t_persona_attr_image
AUNW = "persona export unworded"   # W1334 part O6h: an access no word says refuses the export — t_persona_export_unworded
CB = "persona classes bound"   # W1334 part M33 (D3): the MIB's class table holds every model — omcid_test_rows.c t_persona_classes_bound
TR = "persona text rows"       # W1334 part M34: a class is stated by one of the model's text and its rows, held at the load —
                               # omcid_test_rows.c t_persona_text_rows_refused
IN = "persona instances"       # W1334 part M1b: a model's own instances (its compiled rows, the kind) — omcid_test_rows.c t_persona_inst_*
PRS = "persona present"        # W1440 S3: the presentation table's shown-only instances — omcid_test_present.c t_persona_present
DF = "persona defaults"        # W1334 part M4a: the class's initial image carried — omcid_test_rows.c t_persona_defaults
IM = "persona image"           # W1334 part M4b: the class's initial image LAID — omcid_test_rows.c t_persona_image
LY = "persona layout"          # W1334 part M4f: a restatement on the layout it names — omcid_test_rows.c t_persona_layout
RA = "refused attributes"      # W1334 part M12: the load's message names what the class's validator refused — omcid_test_mib.c t_fw_mibfile_errors
IPN = "iphost netdev"          # N3 / N5: OMCID-FIX(host mac from the netdev) — omcid_test_iphost.c t_iphost_mac_read
IPF = "iphost follow"          # N4 / N5: OMCID-FIX(host mac follows the netdev) — omcid_test_iphost.c t_iphost_follow
MFD = "mac filter delete"      # N5: OMCID-FIX(mac filter delete not found) — omcid_test_iphost.c t_mac_filter_delete_reply

# the re-registration's step 2 (the teardown, line on) + step 3 (the switch-off), and step 6 (the switch-on) + step 7 (the
# build): the two ORDER mutants move a MIB step into the line-off window
# step 3 (TASKS #672 (3): omng_line_leave, the one leave of the line)
_RR_OFF = ("\t/*@ 3: the line off (and read back off) — omng_line_leave, the one leave (TASKS #672 (3)) */\n\tif (r->line == 1) {\n"
           "\t\tconst struct omng_line_ops lo = { rr_line_ioctl, NULL, ctx };\n"
           "\t\tstruct omng_line_res lr;\n"
           "\t\t(void)omng_line_leave(&lo, OMNG_LINE_REREGISTER, false, &lr);\n"
           "\t\ttoff = rr_now(ops);           /* the line went off: step 6's gap counts from here */\n"
           "\t\tr->dg = lr.dg;\n"
           "\t\tr->down = lr.line_asked && lr.line_off;\n\t\tif (!r->down)\n"
           "\t\t\tr->up = line_get(ctx) == 1;   /* never switched off: whatever it reads is what it is */\n\t}\n")
_RR_TD = ("\tomcid_notify_enable(false);\n\tif (ops && ops->teardown)\n\t\tops->teardown(ops->user);\n"
          + _RR_OFF)
_RR_TD_LATE = ("\tomcid_notify_enable(false);\n"
               + _RR_OFF + "\tif (ops && ops->teardown)\n\t\tops->teardown(ops->user);\n")
_RR_ON = ("\tif (r->down) {\n"
          "\t\tu64 now = rr_now(ops);\n\t\tif (now - toff < OMCID_REREG_GAP_MS)\n"
          "\t\t\trr_sleep(ops, (u32)(OMCID_REREG_GAP_MS - (now - toff)));\n"
          "\t\tr->up = line_set(ctx, 1) && line_get(ctx) == 1;\n\t\tif (!r->up) {\n\t\t\tr->retried = true;\n"
          "\t\t\trr_sleep(ops, OMCID_REREG_GAP_MS);\n\t\t\tr->up = line_set(ctx, 1) && line_get(ctx) == 1;\n\t\t}\n\t}\n")
_RR_C7 = "\t/*@ 7: the new MIB built, the line on again: ME 11's create enables its LAN port (omcid_reload.h THE RULE; W795) */\n"
_RR_BUILD = "\tr->build_rc = ops && ops->build ? ops->build(ops->user) : 0;\n"
# omcid_mibfile.c parse_line, in order: the transform, W1440 S3's ANI-side card id, the alone-line test (its body), the upload
# statement and the create — the two mutants that MOVE a step across them (persona_alone_line_before_xform,
# persona_image_row_after_made) span this text (W1440 TD: S3's block between the transform and the test had left both stale)
_MF_XFORM = ("\tif (xf && xf->active)\n"
             "\t\txform_line(xf, mib_class_lookup(m, cls_id), cls_id, &inst, data, nstored, filt != 2);\n")
_MF_S3_ANI = (
    "\t/*@ W1440 S3 (design §2.7, the M25 way: the engine's instance IS at the stated id, no conversion): under a model with rows the\n"
    "\t * module's ANI-side card pair — the template's cardholder / circuit pack line of a PON plug-in type (0x0180) — is laid at the\n"
    "\t * id the model's rows state for a card of a PON type (omcid_present_ani_id: a class in its ids alone, a row in force; none =\n"
    "\t * where it stands). Nothing reads the template's ANI-side id (grep of src/, tools/ and the pages: a comment alone) */\n"
    "\tif (filt == 1 && (cls_id == 5 || cls_id == 6)) {\n"
    "\t\tconst struct me_attr *t = class_attr(mib_class_lookup(m, cls_id), 1);\n"
    "\t\tint ani = t && nstored >= 1 && omcid_present_pon_type(data[t->offset]) ? omcid_present_ani_id() : -1;\n"
    "\t\tif (ani >= 0)\n"
    "\t\t\tinst = (u16)ani;\n"
    "\t}\n")
_MF_ALONE_IF = "\tif (filt == 1 && !omcid_persona_inst_line_at(m, cls_id, inst)) {"
_MF_ALONE_AT = _MF_ALONE_IF + "   /* persona-mutant:alone_line_at */\n"
_MF_ALONE_BODY = ("\t\tif (xf) {\n"
                  "\t\t\txf->nedit = nedit;\n"
                  "\t\t\txf->edit_trunc = trunc;\n"
                  "\t\t}\n"
                  "\t\treturn 0;\n"
                  "\t}\n")
_MF_CREATE = ("\t/* the line laid at an id a row in force gives takes that row's upload statement */ /*@ W1435 §3.2 (part M32 (3)) */\n"
              "\tif (filt == 1 && omcid_persona_row_hides(cls_id, inst))   /* persona-mutant:row_hides_laid */\n"
              "\t\tflags |= OMCID_MECREATE_HIDDEN;\n"
              "\tif (!mib_me_create_ex(ctx, m, cls_id, inst, flags, data, &err)) {\n"
              "\t\tsay_create(res, m, cls_id, inst, err, \"\");\n"
              "\t\treturn err ? err : -1;\n"
              "\t}\n")
_MF_IMAGE = ("\tif (filt == 2)\n"
             "\t\tomcid_persona_row_image(mib_class_lookup(m, cls_id), cls_id, inst, data);   /* persona-mutant:image_row */\n")
_MF_XFORM_C = "\t/*@ OMCID-FIX(mib transform stage): stock2 creates the file's lines as written; ours transforms them (UCI start) */\n"
# (id, file, needle, replacement, the FAIL group that must appear)
MUTANTS = [
    # r684 part IH1 (TASKS #825): OMCID-FIX(one ip host) — every site that reads THE IP host put back to "instance 0" (stock2's
    # number rule), the build's settle gone, the API's member stuck at 0: each must fail its checks (a MIB that shows IP host 1)
    ("iphost_one_ifname_number", "omcid_me_uni.c", 'me->instance == mib->iphost ? "host" : NULL;', 'me->instance == 0 ? "host" : NULL;',
     "134/1"),
    ("iphost_one_link_up_0", "omcid_me_uni.c", "\tstruct me *me = omcid_iphost_me(mib);   /* THE IP host (above) */",
     "\tstruct me *me = mib_me_find(mib, 134, 0);", "134/1 link up"),
    ("iphost_one_ifevent_0", "omcid_ifevent.c", "\tme = omcid_iphost_me(mib);\n\tif (!me)\n\t\treturn -11;",
     "\tme = mib_me_find(mib, 134, 0);\n\tif (!me)\n\t\treturn -11;", "134/1 ifup of omci_host"),
    ("iphost_one_shadow_0", "omcid_ifevent.c", "\tif (!me || me != omcid_iphost_me(mib) || n < IF_FIRST || n > IF_LAST)",
     "\tif (!me || me->instance != 0 || n < IF_FIRST || n > IF_LAST)", "134/1 ifup of omci_host"),
    ("iphost_one_place_tp_0", "omcid_place.c", "\timg_port(e, M.lan_bridge, pn, 4, ih->instance, span_of(M.lan_bridge));",
     "\timg_port(e, M.lan_bridge, pn, 4, 0, span_of(M.lan_bridge));", "r7 ip host 1"),
    ("iphost_one_place_171_0", "omcid_place.c", "\tihp[0] = (u8)(ih->instance >> 8);\n\tihp[1] = (u8)ih->instance;",
     "\tihp[0] = 0;\n\tihp[1] = 0;", "r7 ip host 1"),
    ("iphost_one_place_needs_0", "omcid_place.c", "\tih = omcid_iphost_me(M.mib);", "\tih = mib_me_find(M.mib, 134, 0);",
     "r7 ip host"),
    ("iphost_one_ip_hosts_from_0", "omcid_mibfile.c", "\town = omcid_iphost_pick(m);", "\town = mib_me_find(m, 134, 0);",
     "ip_hosts 3 under a template showing IP host 1"),
    ("iphost_one_api_0", "omcid_ubusapi.c", '\t\t\trb->u32(rb->u, "iphost", ih->instance);', '\t\t\trb->u32(rb->u, "iphost", 0);',
     "IH1 mib.state iphost 1"),
    ("iphost_one_no_settle", "omcid_mib.c", "\t\t\tomcid_iphost_settle(ctx, m);", "\t\t\t(void)ctx;", "iphost settle"),
    ("iphost_one_hidden_ranks", "omcid_me_uni.c", "\treturn sa != sb ? sa : a->instance < b->instance;",
     "\treturn a->instance < b->instance;", "134/1"),
    # r684 part IH2: a teardown of the MIB binds nothing anew (t_uni_iphost_teardown) — the clause gone, the fact never set by
    # mib_destroy_ex, the fact never cleared (a single Delete after a teardown would pass nothing on)
    ("iphost_teardown_passon", "omcid_me_uni.c", "\tif (mib->teardown) {\n\t\tiph_bind(mib, NULL);\n\t\treturn;\n\t}\n", "",
     "134 teardown: three IP hosts"),
    ("iphost_teardown_unset", "omcid_mib.c", "\tm->teardown = true;", "\t(void)0;", "134 teardown: three IP hosts"),
    ("iphost_teardown_kept", "omcid_mib.c", "\tm->teardown = false;\n", "\n", "134 teardown: after a teardown"),
    # r684 part IH2 (t_uni_iphost_move): the instance THE IP host leaves keeps the owner's read; the OLT's interface left on netifd
    # at a move; the pass-on hands nothing (the OLT's addressing of the new IP host runs nowhere); the carrier back hands an image
    # the init read (no OLT addressing in force)
    ("iphost_move_left_kept", "omcid_me_uni.c", "\t(void)iph_image(ctx, mib, from);   /* (unbound now:", "\t(void)from;   /* (",
     "134 move: the"),
    ("iphost_move_handed_kept", "omcid_me_uni.c", "\tif (mib->iphost_handed)\n\t\tiph_unhand(mib);\n\t(void)iph_image",
     "\t(void)iph_image", "134 move: a move"),
    ("iphost_passon_not_handed", "omcid_me_uni.c", "\tif (me)\n\t\tiph_hand_stored(mib, me);\n}", "\t(void)0;\n}",
     "134 pass-on"),
    ("iphost_linkup_unconditional", "omcid_me_uni.c", "\tif (me && mib->iphost_handed)\n\t\tiph_hand_stored(mib, me);",
     "\tif (me)\n\t\tiph_hand_stored(mib, me);", "134 init image"),
    # N3 / N5: OMCID-FIX(host mac from the netdev) — the filter's MAC not the netdev's: stock2's fallback constant at the create
    # (the netdev not read), and zeros at the follow
    ("iphost_source_not_netdev", "omcid_me_bridge.c", "\telse\n\t\t(void)omcid_iphost_netdev_mac(mac);",
     '\telse\n\t\tmemcpy(mac, "\\xac\\x9a\\x96\\x00\\x02\\x00", 6);', IPN),
    ("iphost_source_follow_zero", "omcid_me_bridge.c", "\tif (omcid_iphost_netdev_mac(now) != 0)",
     "\tif (memset(now, 0, 6) == NULL)", IPF),
    # r684 RV2 (review LATER-5): a failed read of the host MAC taken as a change to 00:00:00:00:00:00 — the read's result ignored
    ("iphost_follow_unread_zero", "omcid_me_bridge.c", "\tif (omcid_iphost_netdev_mac(now) != 0)\n\t\treturn -2;",
     "\t(void)omcid_iphost_netdev_mac(now);", "iphost follow: the host MAC not read"),
    # N4 / N5: OMCID-FIX(host mac follows the netdev) — the follow never swaps (the filter keeps the old MAC until the OLT makes
    # the port again); a port's remove taking the netdev's MAC instead of the held one (stock2's: the remove misses the entry the
    # add made); the follow on any interface's ifup; a create that does not follow first; a list id the delete moved not
    # re-pointed; an emptied list (-1) taken as a moved one
    ("iphost_follow_never", "omcid_me_bridge.c", "\tif (!memcmp(now, iphost_held, 6))\n\t\treturn 0;\n", "\treturn 0;\n", IPF),
    ("iphost_follow_config_mac", "omcid_me_bridge.c", "\tif (iphost_held_ok && iphost_filter_list != 0xffffffffu)\n"
     "\t\tmemcpy(mac, iphost_held, 6);", "\tif (0)\n\t\tmemcpy(mac, iphost_held, 6);", IPF),
    ("iphost_follow_any_ifup", "omcid_ifevent.c", '\tif (!up || !str_eq(ifname, "host"))\n\t\treturn 0;\n\treturn omcid_bridge',
     "\tif (!up)\n\t\treturn 0;\n\treturn omcid_bridge", IPF),
    ("iphost_follow_not_at_create", "omcid_me_bridge.c", "\t(void)omcid_bridge_iphost_follow(ctx, mib);   /* (nothing when",
     "\t(void)ctx; (void)mib;   /* (nothing when", IPF),
    ("iphost_follow_moved_kept", "omcid_me_bridge.c",
     "\t\tif (iphost_assign_all(ctx, mib, empty ? 0 : out, empty ? 0 : 3) != 0)\n\t\t\treturn -1;\n",
     "\t\t(void)iphost_assign_all;\n", IPF),
    ("iphost_follow_emptied_as_moved", "omcid_me_bridge.c", "\t\tconst bool empty = out == 0xffffffffu;",
     "\t\tconst bool empty = false;", IPF),
    # N5: OMCID-FIX(mac filter delete not found) — stock2's reading back (word 0 alone: "nothing deleted" = "list 0")
    ("mac_delete_not_found_stock2", "omcid_api_misc.c", "\t*list_out = io.index == 0 && row == 0 ? list_in : io.index;",
     "\t*list_out = io.index;", MFD),
    # W1430 §4 (e): the Service Map's upstream queue — the map reading the PRESENTED option (ONU-G attribute 4) and the stored
    # pointer, as before the one decision (omcid_gemctp_us_queue)
    ("usq_map_presented", "omcid_place.c",
     "if (omcid_gemctp_us_queue(c, M.mib, ctp, false, &pq) > OMCID_USQ_DOWN && (q = olt_find(M.mib, 277, pq)) != NULL) {",
     "if ((void)c, (pq = (u16)olt_num(ctp, 4)), olt_num(olt_find(M.mib, 256, 0), 4) != 1 && (q = olt_find(M.mib, 277, pq)) != NULL) {",
     "us queue:"),
    # ---- lib_cli's request handling (omcid_cli_request / exec_cmd)
    # TASKS #787 (W1338): conflicts[].source — set once from the rule in conflict(), printed by the Service Map
    ("conflict_src_all_olt", "omcid_place.c",
     "rule == 7 ? OMCID_PL_BY_OWNER : (rule == 8 || rule == 0) ? OMCID_PL_BY_MODULE : OMCID_PL_BY_OLT;", "OMCID_PL_BY_OLT;",
     "conflict source"),
    ("conflict_src_all_owner", "omcid_place.c",
     "rule == 7 ? OMCID_PL_BY_OWNER : (rule == 8 || rule == 0) ? OMCID_PL_BY_MODULE : OMCID_PL_BY_OLT;", "OMCID_PL_BY_OWNER;",
     "conflict source"),
    ("conflict_src_r8_olt", "omcid_place.c", "(rule == 8 || rule == 0) ? OMCID_PL_BY_MODULE", "(rule == 0) ? OMCID_PL_BY_MODULE",
     "conflict source"),
    ("conflict_src_doc_olt", "omcid_svc.c", '[OMCID_PL_BY_OWNER] = "owner"', '[OMCID_PL_BY_OWNER] = "olt"',
     "conflict source"),
    ("nul_not_end", "omcid_cli.c", "\twhile (p < end && *p) {\n\t\tchar *line = p", "\twhile (p < end) {\n\t\tchar *line = p", C),
    ("blank_line_stops", "omcid_cli.c", "\t\tif (!*line)\n\t\t\tcontinue;", "\t\tif (!*line)\n\t\t\tbreak;", G),
    ("cmd_word_tab_not_end", "omcid_cli.c", "\t\t\twhile (*q && *q != ' ' && *q != '\\t')", "\t\t\twhile (*q && *q != ' ')", G),
    ("no_long_names", "omcid_cli.c", " || str_eq(name, g_cmds[i].lg))", ")", G),
    ("case_blind_names", "omcid_cli.c", "\tname = ws_squeeze(name);",
     "\tname = ws_squeeze(name);\n\tfor (char *z = name; *z; z++)\n\t\tif (*z >= 'A' && *z <= 'Z')\n\t\t\t*z = (char)(*z + 32);", G),
    ("unknown_text", "omcid_cli.c", 'pr(c, "errorcode=-1 (unknown command)\\n");', 'pr(c, "errorcode=-1\\n");', G),
    ("ws_no_lead_strip", "omcid_cli.c", "\twhile (*buf && c_space(*buf))\n\t\tbuf++;", "\twhile (0)\n\t\tbuf++;", G),
    ("ws_keep_runs", "omcid_cli.c", "if (i == 0 && rd[1] != '\\0') {", "if (rd[1] != '\\0') {", G),
    # ---- the help rule (libcli 2.7.2 cmd_check_help)
    ("help_start_only", "omcid_cli.c", "if (p > args && !c_space(p[-1]))", "if (p > args)", G),
    ("help_no_left_edge", "omcid_cli.c", "\t\tif (p > args && !c_space(p[-1]))\n\t\t\tcontinue;\n", "", G),
    ("help_no_right_edge", "omcid_cli.c", "if (p[n] == '\\0' || c_space(p[n]))", "if (1)", G),
    ("help_no_slash_h", "omcid_cli.c", '{ "-h", "--help", "/h", "-?" }', '{ "-h", "--help", "-?" }', G),
    # ---- cli_sscanf / strtol on a 32-bit long
    ("strto_no_octal", "omcid_cli.c", "base = p[0] == '0' ? 8 : 10;", "base = 10;", G),
    ("strtol_no_clamp", "omcid_cli.c", "return ovf || v > 0x7fffffffull ? 0x7fffffffu : (u32)v;", "return (u32)v;", G),
    ("strtoul_no_neg", "omcid_cli.c", "return neg ? 0u - (u32)v : (u32)v;", "return (u32)v;", G),
    ("scan_no_end_stop", "omcid_cli.c", "\t\tif (!*s)\n\t\t\tbreak;\n\t\tp++;", "\t\tp++;", G),
    ("scan_empty_not_counted", "omcid_cli.c", "\t\ts = e;\n\t\tif (bits == 16)", "\t\tif (e == s)\n\t\t\tbreak;\n\t\ts = e;\n\t\tif (bits == 16)", G),
    # ---- the hex words of rmr / meads
    ("hex_tab_separates", "omcid_cli.c", "\t\twhile (*p && *p != ' ')\n\t\t\tp++;", "\t\twhile (*p && *p != ' ' && *p != '\\t')\n\t\t\tp++;", G),
    ("hex_base10", "omcid_cli.c", "buf[n++] = (u8)c_strtol(t, NULL, 16);", "buf[n++] = (u8)c_strtol(t, NULL, 10);", G),
    ("hex_skip_one_less", "omcid_cli.c", "\t\tif (skip) {\n\t\t\tskip--;", "\t\tif (skip > 1) {\n\t\t\tskip--;", G),
    ("rmr_limit_plus1", "omcid_cli.c", "\t\tif (n >= max)\n\t\t\treturn -1;", "\t\tif (n > max)\n\t\t\treturn -1;", C),
    # ---- md / mda / meg (the dumps vlan_me, model.uc, mib.uc, pon_watch read)
    ("md_count", "omcid_cli.c", '"Found %d Managed Entities in the MIB:\\n", (int)n);', '"Found %d Managed Entities in the MIB:\\n", (int)n + 1);', G),
    ("md_hidden", "omcid_cli.c", 'pr(c, " (hidden)");', 'pr(c, " (hid)");', G),
    ("meg_no_legend", "omcid_cli.c", 'pr(c, "%serrorcode=%d\\n", omcid_cli_legend, CE_OK);', 'pr(c, "errorcode=%d\\n", CE_OK);', G),
    ("meg_one_arg", "omcid_cli.c", "\tif (k < 2) {\n\t\tpr(c, \"%s\", omcid_cli_usage_meg);", "\tif (k < 1) {\n\t\tpr(c, \"%s\", omcid_cli_usage_meg);", G),
    ("dump_alarms_27", "omcid_cli.c", "for (u32 i = 0; i < 28; i++) {", "for (u32 i = 0; i < 27; i++) {", G),
    ("dump_upload_no_hidden", "omcid_cli.c",
     '!(cprop & (OMCID_MP_PM | OMCID_MP_PM_INTERNAL))) || (me->flags & OMCI_ME_F_NO_UPLOAD) ||\n\t\tomcid_persona_class_denied(me->class_id)) ? "no"',
     '!(cprop & (OMCID_MP_PM | OMCID_MP_PM_INTERNAL))) ||\n\t\tomcid_persona_class_denied(me->class_id)) ? "no"', G),
    ("mda_legend", "omcid_cli.c", "\t\t(void)dump_me(c, me->class_id, me->instance, 0, false);\n\tpr(c, \"errorcode=%d\\n\", CE_OK);",
     "\t\t(void)dump_me(c, me->class_id, me->instance, 0, false);\n\tpr(c, \"%serrorcode=%d\\n\", omcid_cli_legend, CE_OK);", C),
    # ---- meadg / meads
    ("meadg_no_size_check", "omcid_cli.c", "\trc = attr_size_get(&c, cls, attr, size);\n\tif (rc == CE_OK)\n\t\trc = me_for_attr",
     "\t(void)attr_size_get(&c, cls, attr, size);\n\trc = CE_OK;\n\tif (rc == CE_OK)\n\t\trc = me_for_attr", G),
    ("meads_more_bytes_ok", "omcid_cli.c", "\t\tif (av[k].nval != (int)size)\n\t\t\treturn CE_PARAM;", "\t\tif (av[k].nval < (int)size)\n\t\t\treturn CE_PARAM;", G),
    ("meads_ignores_writable", "omcid_cli.c", "(!ma || !ma->writable || ma->size != size)", "(!ma || ma->size != size)", G),
    ("meads_no_avc", "omcid_cli.c", "\t\t\t\t(void)omcid_avc_send(ctx, me, (u8)av[k].attr);\n\t\t\t\tif (avc_sent)",
     "\t\t\t\t(void)0;\n\t\t\t\tif (avc_sent)", G),
    # (W906: the three meads needles re-aimed at W896's per-attribute core, omcid_core_attrs_set — since then they matched
    #  nothing and test-omcid-mutants ended BROKEN PROBE at meads_no_avc, so no later mutant ran)
    ("meads_no_sync_write", "omcid_cli.c", "\t\t\t\tmib_data_sync_set(mib, av[k].val[0]);", "\t\t\t\t(void)av;", G),
    ("meads_no_validate", "omcid_cli.c", "\t\tif (exec & mask)\n\t\t\treturn CE_ATTR;", "\t\tif (0)\n\t\t\treturn CE_ATTR;", G),
    ("meads_no_class_validate", "omcid_me_uni.c", "\t*exec_mask |= bad;\n\treturn bad ?", "\t(void)bad;\n\treturn bad ?", G),
    ("update_no_rollback", "omcid_mib.c", "\t\tif (r != OMCI_MR_OK)\n\t\t\tmemcpy(me->data, old, ds);", "\t\t(void)old;", G),
    # ---- mec / med (vlan_injector's recipes)
    ("ord_init_keeps_blanks", "omcid_me_misc.c", "\tmemset(img + 1, 0, 25);\n", "", G),
    ("mec_84_keeps_image", "omcid_cli.c", "\t\tmemset(me->data, 0, OMCID_ME_DATA_MAX);\n\treturn create_code", "\t\t(void)me;\n\treturn create_code", G),
    ("mec_moves_sync", "omcid_cli.c", "\tmib_unlock(mib);\n\tmib_data_sync_set(mib, sync);", "\tmib_unlock(mib);\n\t(void)sync;", G),
    ("mec_exists_code", "omcid_cli.c", "return why == OMCI_MR_INSTANCE_EXISTS ? CE_EXISTS : -4;", "return -4;", G),
    ("create_code_param", "omcid_cli.c", "\tcase OMCI_MR_PARAM_ERR:       return exec ? CE_ATTR : CE_ME;",
     "\tcase OMCI_MR_PARAM_ERR:       return exec ? CE_ERROR : CE_ME;", G),
    ("create_code_param_noexec", "omcid_cli.c", "\tcase OMCI_MR_PARAM_ERR:       return exec ? CE_ATTR : CE_ME;",
     "\tcase OMCI_MR_PARAM_ERR:       return CE_ATTR;", G),
    ("med_missing_ok", "omcid_cli.c", "\tif (!mib_me_find(mib, cls, inst))\n\t\treturn CE_ME;",
     "\tif (!mib_me_find(mib, cls, inst))\n\t\treturn CE_OK;", G),
    ("med_no_space", "omcid_cli.c", "\tpr(c, \"errorcode=%d \\n\", omcid_core_delete(", "\tpr(c, \"errorcode=%d\\n\", omcid_core_delete(", G),
    # ---- rmr / meas / atg / ats / mng
    ("rmr_not_received", "omcid_cli.c", "g_rx ? g_rx(c->ctx, c->mib, frame, (u32)n) : CE_OK", "CE_OK", G),
    ("rmr_error_newline", "omcid_cli.c", 'n = hex_bytes(args, frame, sizeof frame, 0);\n\tif (n < 0) {\n\t\tpr(c, "Parse error: too long command!");\n\t\treturn;\n\t}\n\tpr(c, "errorcode=%d\\n", g_rx',
     'n = hex_bytes(args, frame, sizeof frame, 0);\n\tif (n < 0) {\n\t\tpr(c, "Parse error: too long command!\\n");\n\t\treturn;\n\t}\n\tpr(c, "errorcode=%d\\n", g_rx', C),
    ("rmr_empty_runs", "omcid_cli.c", "\tif (!*args) {\n\t\tpr(c, \"%s\", omcid_cli_usage_rmr);", "\tif (0) {\n\t\tpr(c, \"%s\", omcid_cli_usage_rmr);", G),
    ("meas_no_me_code", "omcid_cli.c", "\tif (rc == -ENOENT)\n\t\trc = CE_ME;", "\tif (rc == -ENOENT)\n\t\trc = CE_ERROR;", G),
    ("meas_bounds_code", "omcid_cli.c", "\telse if (rc == -ERANGE)\n\t\trc = CE_BOUNDS;", "\telse if (rc == -ERANGE)\n\t\trc = CE_ERROR;", G),
    ("meas_alarm_not_byte", "omcid_cli.c", "(u8)alarm, active != 0);", "(u8)(alarm > 255u ? 255u : alarm), active != 0);", G),
    ("atg_default", "omcid_cli.c", "#define CLI_ACTION_TIMEOUT_DEFAULT 900u", "#define CLI_ACTION_TIMEOUT_DEFAULT 90u", G),
    ("ats_no_usage", "omcid_cli.c", 'if (cli_scan(args, "%u", &v) != 1) {\n\t\tpr(c, "%s", omcid_cli_usage_ats);',
     'if (cli_scan(args, "%u", &v) < 0) {\n\t\tpr(c, "%s", omcid_cli_usage_ats);', G),
    ("mng_count", "omcid_cli.c", 'pr(c, "errorcode=%d num=%u \\n", CE_OK, omcid_core_queued());', 'pr(c, "errorcode=%d num=%u \\n", CE_OK, omcid_core_queued() + 1u);', G),
    # ---- the whole-binary coverage wave, slice S1 (2026-10-15): the commands it registered, the PLOAM state arms, ME 133
    ("rec_offset_sum", "omcid_cli.c", "\t\t\tfor (u8 n = 1; n < attr; n++) {", "\t\t\tfor (u8 n = 1; n <= attr; n++) {", G),
    ("rec_version_any_k", "omcid_cli.c", "\t\t*val = ma ? ma->omcc_mask : (attr_info(c->ctx, class_id, cls, (u8)attr, &a) ? 0x3ffu : 0u);\n\t\treturn CE_OK;",
     "\t\tif (!ma)\n\t\t\treturn CE_ATTR;\n\t\t*val = ma->omcc_mask;\n\t\treturn CE_OK;", G),
    ("class_dump_review", "omcid_cli.c", "(cprop & 0x8000u) ? \" review=\\\"x\\\"\" : \"\");", "\"\");", S1),
    ("class_slots_once", "omcid_cli.c", "\tfor (u32 i = 0; i < omcid_vendor_class_order_n && n < cap; i++) {",
     "\tfor (u32 i = 1; i < omcid_vendor_class_order_n && n < cap; i++) {", G),
    ("cg_usage", "omcid_cli.c", "\tif (cli_scan(args, \"%hi\", &cls) != 1) {\n\t\tpr(c, \"errorcode=%d\\n\", CE_ERROR);",
     "\tif (cli_scan(args, \"%hi\", &cls) != 1) {\n\t\tpr(c, \"%s\", omcid_cli_usage_cg);", G),
    ("dbg_ifxos_zero", "omcid_cli.c", "\t\tif (level == 0u)\n\t\t\tlevel = 1u;", "\t\tif (level == 9u)\n\t\t\tlevel = 1u;", G),
    ("dbg_api_row", "omcid_cli.c", "\t*level = module == 2u ? g_api_lvl : module == 9u ? 4u : g_lvl[module];",
     "\t*level = module == 9u ? 4u : g_lvl[module];", S1),
    ("dbg_reset_dance", "omcid_cli.c", "\tif (g_lvl[7] != 4u)\n\t\treturn;", "\tif (g_lvl[7] == 4u)\n\t\treturn;", S1),
    ("vig_api_na", "omcid_cli.c", "\t\tstrlcpy(onu, \"n/a\", sizeof onu);\n\t\tapi = \"n/a\";", "\t\tstrlcpy(onu, \"n/a\", sizeof onu);", S1),
    ("rms_len40", "omcid_cli.c", "\tif (frame[3] == OMCI_DEV_BASELINE && n == 40) {", "\tif (frame[3] == OMCI_DEV_BASELINE && n >= 40) {", G),
    ("rms_unset_byte3", "omcid_cli.c", "\tmemset(frame, 0, sizeof frame);\n\tn = hex_bytes(args, frame, sizeof frame, 0);",
     "\tn = hex_bytes(args, frame, sizeof frame, 0);", S1),
    ("quit_runs_on", "omcid_cli.c", "\t\tif (g_quit)\n\t\t\tbreak;", "\t\tif (0)\n\t\t\tbreak;", S1),
    ("mdx_close_twice", "omcid_cli.c", "\t\tpr(c, \"\\\"/>\\n\");\n\t}\n\tpr(c, \"</me>\\n\");",
     "\t\tpr(c, (a->prop & OMCID_AP_TABLE) ? \"\\\"/>\\n\\\"/>\\n\" : \"\\\"/>\\n\");\n\t}\n\tpr(c, \"</me>\\n\");", S1),
    ("ie_byte", "omcid_me_pm.c", "\tpm.iet = interval_end_time;", "\tpm.iet = (u8)(interval_end_time + 1u);", S1),
    ("o7_timer_2s", "omcid_alarm.c", "g_o7_deadline = g_now + 2000u;", "g_o7_deadline = g_now + 1000u;", P),
    ("o7_from_o0", "omcid_alarm.c", "\tif (cur == 7u) {\n\t\tif (prev == 0u)", "\tif (cur == 7u) {\n\t\tif (prev == 9u)", P),
    ("o7_leave_keeps_timer", "omcid_alarm.c", "prev == 7u) {\n\t\tg_o7_deadline = 0;", "prev == 7u) {\n\t\t;", P),
    ("estop_no_latch_check", "omcid_alarm.c", "\tif (ctx->run.emerg_stop == state)\n\t\treturn 0;", "\tif (0)\n\t\treturn 0;", P),
    ("o5_leave_any", "omcid_alarm.c", "\tif (prev == 5u && cur != 5u && ctx->mib) {", "\tif (prev == 5u && ctx->mib) {", P),
    ("shed_override_bit", "omcid_powershed.c", "\tif (bits & (1u << ((0u - (u32)pptp->instance) & 31u)))",
     "\tif (bits & (1u << ((u32)pptp->instance & 31u)))", W),
    ("shed_status_bit", "omcid_powershed.c", "\t\tst = shed ? (u16)(st | 0x8000u) : 0u;", "\t\tst = shed ? (u16)(st | 0x4000u) : 0u;", W),
    ("shed_interval_one", "omcid_powershed.c", "rc = timer_add(v == 1 ? 0u : (u32)v * 1000u, PS_SHED);", "rc = timer_add((u32)v * 1000u, PS_SHED);", W),
    # ---- the ubus event decode + ME 134 effect (omcid_ifevent.c)
    # (2026-10-14: blobmsg_parse's type check left this file with the hand-written wire codec — libubox does it now, in
    # sysglue/ubus_glue.c with stock2's policy; what stays here is stock2's handling of the two strings)
    ("ubus_any_action_up", "omcid_ifevent.c", '*up = str_eq(action, "ifup");', '*up = !str_eq(action, "ifdown");', U),
    ("ubus_no_name_cut", "omcid_ifevent.c", "while (n < 16u && n + 1u < ifcap && iface[n])", "while (n + 1u < ifcap && iface[n])", U),
    ("ubus_other_event", "omcid_ifevent.c", 'if (!type || !str_eq(type, "network.interface"))', "if (!type)", U),
    ("ubus_no_action_ok", "omcid_ifevent.c", "if (!iface || !action || !ifcap)", "if (!iface || !ifcap)", U),
    # ---- ME 134 / 347's addressing to netifd (OMCID-FIX(ip host via netifd), TASKS #675: dynamic interfaces, no UCI write)
    ("iph_init_hands_over", "omcid_me_uni.c", "\tif (initializing)\n\t\treturn 0;\n\tiph_apply(mib, nd);", "\tiph_apply(mib, nd);", "134 "),
    ("iph_shutdown_keeps", "omcid_me_uni.c",
     "\n\tiph_unhand(mib);\n",
     "\n", "134 "),
    ("iph_static_zero_sent", "omcid_net_cfg.c", "\tif (!omcid_iph_addressed(nd))\n\t\treturn false;", "\tif (0)\n\t\treturn false;",
     "134 static with no address"),
    ("iph_dhcp_no_clientid", "omcid_net_cfg.c", "\t\tif (nd[7]) {\n\t\t\tcid_hex(c->cid, nd + 7);",
     "\t\tif (0) {\n\t\t\tcid_hex(c->cid, nd + 7);", "134 DHCP"),
    # r684 IH3, OMCID-FIX(ip host dhcp client id): the identifier as netifd's hex text, type 0 first
    ("iph_cid_text", "omcid_net_cfg.c", "\t\t\tcid_hex(c->cid, nd + 7);",
     "\t\t\tmemcpy(c->cid, nd + 7, 25);\n\t\t\tc->cid[25] = 0;\n\t\t\t(void)cid_hex;", "134 DHCP"),
    ("iph_cid_no_type", "omcid_net_cfg.c", "\tout[k++] = '0';                                  /* the type byte: 0 */\n\tout[k++] = '0';\n",
     "", "134 ONT id"),
    ("iph_link_up_no_readd", "omcid_ifevent.c", "\tif (str_eq(ifname, \"host\"))\n\t\tomcid_iphost_link_up(mib);\n",
     "\tif (str_eq(ifname, \"host\"))\n\t\t(void)0;\n", "134 link up"),
    ("iph_refresh_not_on_dyn", "omcid_ifevent.c", "\telse if (!str_eq(ifname, OMCID_NET_IPHOST))",
     "\telse if (!str_eq(ifname, \"hostx\"))", "ifevent:"),
    ("iph_resolv_on_host", "omcid_me_uni.c", "resolv_dns(OMCID_NET_IPHOST, 0, d + 64);", "resolv_dns(\"host\", 0, d + 64);",
     "134 Get: DNS"),
    ("iph_lan_bound", "omcid_me_uni.c", 'me->instance == mib->iphost ? "host" : NULL;', 'me->instance <= 1 ? "host" : NULL;',
     "134 instance 1"),
    ("ip6h_no_enable_gate", "omcid_net_cfg.c", "\treturn (nd[0] & 1u) && ((nd[0] & 6u) != 0 || !all_zero(nd + 48, 16));",
     "\treturn (nd[0] & 6u) != 0 || !all_zero(nd + 48, 16);",
     "347 DHCPv6 without the enable bit"),
    ("ip6h_prefix_len_dropped", "omcid_net_cfg.c", "snprintf(c->pfx, sizeof c->pfx, \"%s/%u\", p, nd[193]);",
     "snprintf(c->pfx, sizeof c->pfx, \"%s\", p);", "347 static + on-link"),
    ("ip6h_shutdown_keeps", "omcid_me_uni.c", "\t(void)ctx; (void)mib; (void)me;\n\tnet_remove(OMCID_NET_IPHOST6);", "\t(void)ctx; (void)mib; (void)me;",
     "347 destroy"),
    ("ip6h_cid_under_static", "omcid_net_cfg.c", "\tif (!st && nd[7]) {", "\tif (nd[7]) {", "347 static + an ONU identifier"),
    ("uci_dns_no_dedupe", "omcid_net_cfg.c", "(all_zero(nd + 80, 16) || memcmp(nd + 80, nd + 96, 16) != 0)", "1", "347 DNS"),
    # the short-content answer lives in the shared Set front since the parity work (omcid_me_base.c omcid_set_front)
    ("set_short_param_err", "omcid_me_base.c", "if (cur + at->size > req->content_len) {\n\t\t\tomcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);\n\t\t\t*res = OMCI_MR_PROC_ERR;",
     "if (cur + at->size > req->content_len) {\n\t\t\tomcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 0);\n\t\t\t*res = OMCI_MR_PARAM_ERR;", H),
    ("if_down_acts", "omcid_ifevent.c", "\tif (!up)\n\t\treturn 0;", "\t(void)up;", I),
    ("if_host_no_refresh", "omcid_ifevent.c", "\tif (str_eq(ifname, \"host\"))\n\t\tomcid_iphost_link_up(mib);\n\telse if",
     "\tif (str_eq(ifname, \"host\")) {\n\t\tomcid_iphost_link_up(mib);\n\t\treturn 0;\n\t} else if", I),
    ("if_other_ok", "omcid_ifevent.c", "\t\treturn -16;", "\t\treturn 0;", I),
    ("if_dhcp_ignored", "omcid_ifevent.c", "\tif (!(opt & 1u))\n\t\treturn 0;", "\t(void)opt;", I),
    ("if_unchanged_avc", "omcid_ifevent.c", "\tif (memcmp(live, s, a->size) == 0)\n\t\treturn 0;", "", I),
    ("if_no_store", "omcid_ifevent.c", "\tmemcpy(s, live, a->size);\n\tif (omcid_class_avc_mask", "\tif (omcid_class_avc_mask", I),
    ("if_no_reset", "omcid_ifevent.c", "\tmemset(&g_shadow, 0, sizeof g_shadow);", "\t(void)g_shadow;", I),
    ("if_baseline_is_read", "omcid_cli.c", "\t\tomcid_ifevent_stored(mib, me, image);", "\t\t(void)0;", I),
    # ---- slice S2 (2026-10-15): the API commands (stock2_cli_api.txt + t_cli_api_*)
    ("pe_no_queue", "omcid_core.c", "\tif (!omcid_notify_enabled() || q.n)\n\t\treturn omcid_core_queue(frame, len);",
     "\tif (q.n)\n\t\treturn omcid_core_queue(frame, len);", G),
    ("failsafe_ignored", "omcid_core.c", "\tif (g_failsafe && omcid_msg_handle_failed()) {", "\tif (0) {", G),
    ("pool_no_cache", "omcid_core.c", "return q.n + (u32)g_retx_held[0] + (u32)g_retx_held[1];", "return q.n;", G),
    ("ims_no_clear", "omcid_cli.c", "c->ctx->iop_mask = (c->ctx->iop_mask | set) & ~clr;", "c->ctx->iop_mask |= set;", G),
    ("ac_code_positive", "omcid_cli.c", "1, cls, inst, attr);\n\t\trc = -1;\n\t} else if (!has_get_handler", "1, cls, inst, attr);\n\t\trc = 1;\n\t} else if (!has_get_handler", G),
    ("aas_attr_unbounded", "omcid_cli.c", "\telse if (attr - 1u >= 16u)\n\t\trc = CE_ATTR;\n", "", G),
    ("meag_no_byte_cut", "omcid_cli.c", "rc = omcid_alarm_get(c->ctx, me, (u8)alarm, &active);", "rc = omcid_alarm_get(c->ctx, me, alarm > 255u ? 255u : (u8)alarm, &active);", G),
    ("swiu_empty_sections", "omcid_cli.c", "rc = swiu_step(c, image, OMCI_ACT_SW_DL_SECTION, sect, 1u + (u32)n, 0);",
     "rc = swiu_step(c, image, OMCI_ACT_SW_DL_SECTION, sect, 1u, 0);", "swiu:"),
    ("swiu_file_code", "omcid_cli.c", "\t\tout(\"ERROR(%d) %s file statistics get failed\\n\", 0, path);\n\t\treturn -1;",
     "\t\tout(\"ERROR(%d) %s file statistics get failed\\n\", 0, path);\n\t\treturn 1;", "swiu:"),
    # ---- ZTE ME 65282's DS translation 0x4438f0 (omcid_api_mcast.c) and the class (omcid_me_mcast.c), 2026-10-15
    ("zte_tpl_swap", "omcid_api_mcast.c", "if (ctrl == 1)\n\t\ttpl = zte_tpl_c1;", "if (ctrl == 1)\n\t\ttpl = zte_tpl_c2;", ZD),
    ("zte_ctrl0_takes_idx", "omcid_api_mcast.c", "\telse\n\t\treturn omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 0, 0);\n\tif",
     "\telse\n\t\ttpl = zte_tpl_c1;\n\tif", ZD),
    ("zte_n_bound_7", "omcid_api_mcast.c", "if (n >= 7u || b.max_vlans < 2u * n)", "if (n > 7u || b.max_vlans < 2u * n)", ZD),
    ("zte_room_n", "omcid_api_mcast.c", "if (n >= 7u || b.max_vlans < 2u * n)", "if (n >= 7u || b.max_vlans < n)", ZD),
    ("zte_rows_switch", "omcid_api_mcast.c", "if (tpl[3] != 0 || tvid == 0xffffu) {", "if (tpl[3] != 0) {", ZD),
    ("zte_row_vid_13bit", "omcid_api_mcast.c", "(u16)(y & 0xfffu)", "(u16)(y & 0x1fffu)", ZD),
    ("zte_filt_bit12", "omcid_api_mcast.c", "evb_set(r, 0, (u8)((filt >> 11) & 1u));", "evb_set(r, 0, (u8)((filt >> 12) & 1u));", ZD),
    ("zte_entry_bit3", "omcid_api_mcast.c", "| ((t[3] & 1u) << 4)));", "| ((t[3] & 1u) << 3)));", ZD),
    ("zte_flags_swap", "omcid_api_mcast.c", "(u8)(((t[9] & 1u) << 1) | ((t[10] & 1u) << 2))", "(u8)(((t[10] & 1u) << 1) | ((t[9] & 1u) << 2))", ZD),
    ("zte_prio_3bit", "omcid_api_mcast.c", "| (t[4] & 15u)));", "| (t[4] & 7u)));", ZD),
    ("zte_tpid", "omcid_api_mcast.c", "\tb.evt[0] = 0x81008100u;   /* output_tpid @8, input_tpid @10 */", "\tb.evt[0] = 0x88a88100u;", ZD),
    ("zte_egress_off", "omcid_api_mcast.c", "return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 1, (u8)idx);",
     "return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 0, (u8)idx);", ZD),
    ("zte_leg_missing", "omcid_me_mcast.c", "\tif (zte) {\n\t\tu8 zd[OMCID_ME_DATA_MAX];", "\tif (0) {\n\t\tu8 zd[OMCID_ME_DATA_MAX];", ZM),
    ("zte_ds_kept", "omcid_me_mcast.c", "\tif (zte) {\n\t\tds_ctrl = 0;", "\tif (0) {\n\t\tds_ctrl = 0;", ZM),
    ("zte_timer_2s", "omcid_me_mcast.c", "#define ZTE_TIMER_MS 1000u", "#define ZTE_TIMER_MS 2000u", ZM),
    ("zte_no_rearm", "omcid_me_mcast.c", "\tt->armed = true;\n\tt->due = omci_mcc_now_ms() + ZTE_TIMER_MS;",
     "\tif (!t->armed)\n\t\tt->due = omci_mcc_now_ms() + ZTE_TIMER_MS;\n\tt->armed = true;", ZM),
    ("zte_walk_no_stop", "omcid_me_mcast.c", "if (omcid_me_update(ctx, mib, m, NULL, 0) != OMCI_MR_OK)\n\t\t\tbreak;",
     "if (omcid_me_update(ctx, mib, m, NULL, 0) != OMCI_MR_OK)\n\t\t\tcontinue;", ZM),
    ("zte_inactive_updated", "omcid_me_mcast.c", "\t\tif (m->flags & OMCI_ME_F_INACTIVE) {\n\t\t\tif (ctx && ctx->run.hook)",
     "\t\tif (0) {\n\t\t\tif (ctx && ctx->run.hook)", ZM),
    ("zte_shutdown_keeps", "omcid_me_mcast.c", "\tif (t)\n\t\tmemset(t, 0, sizeof *t);\n}", "\t(void)t;\n}", ZM),
    ("zte_unregistered", "omcid_me_mcast.c", "&me_emop, &me_zte };", "&me_emop };", ZM),
    # ---- ME 53 PPTP POTS UNI (omcid_me_pots.c) and the UNI-G update's POTS leg (omcid_me_uni.c), 2026-10-15
    ("pots_admin2_any_omcc", "omcid_me_pots.c", "(data[0] != 2u || !omcid_omcc_supports(0x300u))", "(data[0] != 2u)", PO),
    ("pots_arc_not_stored", "omcid_me_pots.c", "\t\tme->data[3] = nd[3];\n", "", PO),
    ("pots_arc_mask_arc_only", "omcid_me_pots.c", "#define POTS_ARC_MASK  0x3000u", "#define POTS_ARC_MASK  0x2000u", PO),
    ("pots_sd_not_started", "omcid_me_pots.c", "\t\treturn sd_start(me->instance);", "\t\treturn OMCI_MR_OK;", PO),
    ("pots_sd_writes_0", "omcid_me_pots.c", "\timage[0] = 1;", "\timage[0] = 0;", PO),
    ("pots_sd_no_stop", "omcid_me_pots.c", "\tsd_stop(me->instance);\n\tif (nd[0] == 2)", "\tif (nd[0] == 2)", PO),
    ("pots_shutdown_keeps", "omcid_me_pots.c", "(void)ctx; (void)mib;\n\tsd_stop(me->instance);", "(void)ctx; (void)mib;", PO),
    ("pots_no_test", "omcid_me_pots.c", "\t\t[OMCI_ACT_TEST] = pots_test,\n", "", PO),
    ("pots_unregistered", "omcid_me_pots.c", "\"pots\", pots_classes, (u32)ARRAY_LEN(pots_classes)", "\"pots\", pots_classes, 0", PO),
    ("pots_step_no_update", "omcid_me_pots.c", "\telse if (omcid_me_update(ctx, mib, me, image, POTS_ADMIN_BIT) != OMCI_MR_OK)\n\t\treturn -13;",
     "\telse\n\t\tmemcpy(me->data, image, OMCID_ME_DATA_MAX);", PO),
    ("pots_tick_missing", "omcid_alarm.c", "\tomcid_pots_tick(ctx, now_ms);", "\t(void)0;", PO),
    ("unig_pots_leg_missing", "omcid_me_uni.c", "\tif (p && nd[2] != 1 && omcid_me_refresh(ctx, mib, p) != OMCI_MR_OK)",
     "\tif (0 && p && nd[2] != 1 && omcid_me_refresh(ctx, mib, p) != OMCI_MR_OK)", PO),
    ("unig_pots_lock_refreshes", "omcid_me_uni.c", "\tif (p && nd[2] != 1 && omcid_me_refresh(ctx, mib, p) != OMCI_MR_OK)",
     "\tif (p && omcid_me_refresh(ctx, mib, p) != OMCI_MR_OK)", PO),
    # ---- TASKS #622: the capture memory rule (omcid_swimage.h) — admission, pressure release, the rate, the record (TASKS
    # #636 / W832: the levels are the unit's, src/common/omng_mem.h — the reserve to admit, the floor to drop, a 1-s poll)
    ("memrule_admit_exact_refused", "omcid_me_swimage.c", "if ((u64)*kb * 1024u < need) {", "if ((u64)*kb * 1024u <= need) {", MR),
    ("memrule_admit_16mib", "omcid_me_swimage.c", "u64 need = (u64)size + (u64)OMCID_SWDL_MEM_ADMIT_KB * 1024u;",
     "u64 need = (u64)size + (u64)16384u * 1024u;", MR),
    ("memrule_drop_edge_at_floor", "omcid_me_swimage.c", "if (kb < 0 || (u64)kb >= OMCID_SWDL_MEM_DROP_KB)",
     "if (kb < 0 || (u64)kb > OMCID_SWDL_MEM_DROP_KB)", MR),
    ("memrule_no_rate_limit", "omcid_me_swimage.c", "\tif (now_ms < g_mem_next_ms)\n\t\treturn;", "\tif (0)\n\t\treturn;", MR),
    ("memrule_never_drops", "omcid_me_swimage.c", "\tcap_drop_pressure(kb);", "\t(void)kb;", MR),
    ("memrule_complete_not_removed", "omcid_me_swimage.c",
     "int r = g_hooks.cap_drop ? g_hooks.cap_drop(g_hooks.user) : -ENOSYS;", "int r = 0;", MR),
    # TASKS #643 (W857): the logger gives back first — asked for the shortfall only, the admission on the reading AFTER
    ("memrule_yield_never_asked", "omcid_me_swimage.c", "if ((u64)*kb * 1024u < need && g_hooks.mem_yield) {", "if (0) {", MR),
    ("memrule_yield_not_reread", "omcid_me_swimage.c", "long again = g_hooks.mem_kb(g_hooks.user);", "long again = -1;", MR),
    ("memrule_yield_asks_whole", "omcid_me_swimage.c", "g_hooks.mem_yield(g_hooks.user, need_kb - (u32)*kb);",
     "g_hooks.mem_yield(g_hooks.user, need_kb);", MR),
    ("memrule_yield_reason_lost", "omcid_me_swimage.c", "\t\tif (*gave >= 0)                               /* (the record",
     "\t\tif (0)                               /* (the record", MR),
    ("memrule_readmit_at_window", "omcid_me_swimage.c",
     "/* (the memory rule's pressure release is omcid_swimage_tick's, on omcid's loop — not a per-window read) */",
     "if (!dl->capturing && g_hooks.cap_begin && g_hooks.cap_begin(g_hooks.user, dl->size) == 0) {\n"
     "\t\t\tdl->capturing = true;\n\t\t\tg_cap_owner = (s32)img;\n\t\t\tg_cap_file = CAPF_PART;\n\t\t}", MR),
    # ---- W868 (sudo's CIG / Nokia-family OLT, 2026-10-22): the OLT activates a REAL slot (no download; the slot already presents
    # its planned version) — the pretence must read back at the re-registration and present that slot running + committed
    # the record of a real-slot Activate refused again (the defect: every saved record "not a valid pretence record", the loop)
    ("swdl_real_slot_record_refused", "omcid_oltreq.c", "{ ok = get_dec(eq + 1, vl, 3, &x); p->over = (u8)x; seen |= 4; }",
     "{ ok = get_dec(eq + 1, vl, 3, &x) && x != 0; p->over = (u8)x; seen |= 4; }", SL),
    # the slots moved only when the OLT pushed an image of its own (a real slot's Activate read back but not presented)
    ("swdl_real_slot_flags_need_image", "omcid_me_swimage.c", "\t\tg_boot.active[img] = p.active == img;",
     "\t\tif (p.over)\n\t\t\tg_boot.active[img] = p.active == img;", SL),
    # W1462 SW (the owner, 2026-12-07): the committed slot after an Activate is the MODEL's — two mutants, one per side.
    # (1) every identity keeps the commit (CIG's MecMgr 0x43cd44 under a model that does not state it): the stock rule — stock2's
    # activate also commits, 0x4417a6 — broken for every other identity; caught by the real-slot loop's checks (image 0 running
    # AND committed after the re-registration)
    ("swdl_activate_keeps_commit", "omcid_me_swimage.c", "\tif (keeps_commit()) {", "\tif (1 || keeps_commit()) {", SL),
    # (2) the G-010G-R's activate commits again (stock2's rule under a model stating activate_keeps_commit)
    ("swdl_activate_commits_under_model", "omcid_me_swimage.c", "\tif (keeps_commit()) {", "\tif (0 && keeps_commit()) {", KC),
    # (3) a restart of the unit keeps an activation the OLT never committed (the unit boots its committed image)
    ("swdl_restart_keeps_activation", "omcid_me_swimage.c", "if (boot_now(now) && (!p.boot_set",
     "if (0 && boot_now(now) && (!p.boot_set", KC),
    # the Activate's line names the RAM version again (the default "6BA1896SPE2C05" the OLT never saw). Caught by an "ident
    # active" check (W1320): since W1296 t_swdl_real_slot starts with no identity version, where the RAM version IS the one
    # presented — only an identity's version (t_swdl_ident_active's Activate of image 1) tells the two apart
    ("swdl_activate_logs_ram_version", "omcid_me_swimage.c", "\tswimage_present(me, shown);", "\t(void)0;", IA),
    # W1294: the identity's version does not make image 0 the running one (the real slot leaks into the identity again)
    ("ident_active_real_slot", "omcid_me_swimage.c", "\t\tif (id && id->sw_set[0]) {", "\t\tif (0 && id && id->sw_set[0]) {", IA),
    # ... and a Commit alone records the slot our firmware boots as the running one
    ("ident_active_commit_real", "omcid_me_swimage.c", "(g_boot.active[1] ? 1u : 0u), img);", "(g_boot.ractive[1] ? 1u : 0u), img);", IA),
    # ... and image 1's validity is the real slot's again (W1296 review: an invalid / absent second slot shows the identity's version invalid)
    ("ident_active_valid_real", "omcid_me_swimage.c", "\t\t\tg_boot.valid[1] = 1;\n", "", IA),
    # ... and the pretence's basis is the real slots again (our own sysupgrade drops the OLT's Activate under an unchanged identity)
    ("ident_active_basis_real", "omcid_me_swimage.c", "\tb->basis_active = g_boot.active[1];", "\tb->basis_active = g_boot.ractive[1];", IA),
    # ---- TASKS #620: the in-process reload (omcid_reload.c, omcid_mcc.c)
    # the plan: a changed version the module RUNS not seen (no re-registration for it). Since W1334 part O6b the presented
    # version's own comparison (ident_plan, by effect) also sees an omcc_version moved with no layer presenting one, so only a
    # layer presenting the owner's same version tells the two apart: t_rl_plan_profile's rl_omcc case
    ("rl_omcc_unseen", "omcid_reload.c", "\tif (a->prof.omcc_run != b->prof.omcc_run)   /* reload-mutant:omcc_run */",
     "\tif (0)", RL),
    # W1189 (package C2): THE PROFILE IN FORCE — the plan compares the RESOLVED profile's keys (omcid_test_reload.c
    # t_rl_plan_profile / t_rl_plan_persona / t_rl_plan_persona_owner): a moved profile not seen; an option named twice (the
    # fall-back name `persona` beside it); a value the stack's layer moved named by the value's own option; the live keys (the
    # owner's answer rows, the Dying Gasp rule) not seen; a refused stack / answer rule / Dying Gasp rule / row not answered
    # as refused
    ("rl_profile_unseen", "omcid_reload.c",
     "\t\tif (sdiff(pa->rereg_key, pb->rereg_key)) {   /* reload-mutant:profile_rereg */",
     "\t\tif (0) {", RL),
    ("rl_profile_named_twice", "omcid_reload.c",
     "\t\t\t\t\tomcid_rl_add(p, K[i].name);\n\t\t\t\t\tnamed = true;",
     "\t\t\t\t\tomcid_rl_add(p, K[i].name);", RL),
    # W1230: OMCID-FIX(own template by its text) — a kept copy of a template device compared by its path again re-registers
    ("rl_own_template_by_name", "omcid_reload.c",
     "\treturn !(a->prof.shape_device && b->prof.shape_device && x && y && x->mib && y->mib &&   /* reload-mutant:own_template */",
     "\treturn !(0 && a->prof.shape_device && b->prof.shape_device && x && y && x->mib && y->mib &&",
     "persona resolve keep"),
    # W1334 part O6b: the presented OMCC version compared raw again (a layer's version equal to the one omcid runs re-registers:
    # choosing the kept copy of a profile whose family's OMCC version the owner set aside)
    ("rl_omcc_raw", "omcid_reload.c",
     "\tif (omcc_shown(x->omcc, a->prof.omcc_run) != omcc_shown(y->omcc, b->prof.omcc_run)) {   /* reload-mutant:omcc_by_effect */",
     "\tif (x->omcc != y->omcc) {", "persona resolve keep"),
    ("rl_profile_live_unseen", "omcid_reload.c",
     "\t\tif (sdiff(pa->answer_key, pb->answer_key))   /* reload-mutant:profile_live */",
     "\t\tif (0)", RL),
    ("rl_profile_dying_gasp_unseen", "omcid_reload.c", "\t\tif (pa->dying_gasp != pb->dying_gasp)\n", "\t\tif (0)\n", RL),
    ("rl_profile_label_unseen", "omcid_reload.c",
     "\t\tif (sdiff(a->prof_label, b->prof_label))   /* reload-mutant:profile_label */", "\t\tif (0)", RL),
    ("rl_profile_rows_bad_unrefused", "omcid_reload.c", "\t\t\tif (bad || l->over) {", "\t\t\tif (0) {", RL),
    # W1153: the owner's device (gpon.onu.persona) — its change seen by its TEXT (not by the profile in force), a name the
    # library lacks not refused
    ("rl_persona_owner_by_text", "omcid_reload.c",
     "\t\tif (sdiff(pa->rereg_key, pb->rereg_key)) {   /* reload-mutant:profile_rereg */",
     "\t\tif (sdiff(pa->rereg_key, pb->rereg_key) || sdiff(a->persona_opt, b->persona_opt)) {", RL),
    ("rl_persona_owner_bad_unrefused", "omcid_reload.c",
     "\t\tif (pb->base_bad && (!pa->base_bad || sdiff(a->persona_opt, b->persona_opt) || sdiff(a->prof_base, b->prof_base))) {",
     "\t\tif (0) {", RL),
    # the plan: iopmask's direction lost (ON re-registers too)
    # the plan: a log level >= 5 applied instead of refused (re-aimed by W871: since W855 the range lives in the reader,
    # omcid_log_level_parse — the old needle in omcid_reload.c was gone, a BROKEN PROBE that stopped every later mutant)
    # (W1334 part O5c: the range is THE validator's — omcid_log_level_parse asks it; the mutant takes any one digit)
    ("rl_level_unbounded", "omcid_config.c",
     "gk_check(\"gpon.onu.omci_log_level\", t, NULL, NULL, NULL, 0) != GK_OK ||   /* profile-mutant:level_judge */",
     "(t[0] < '0' || t[0] > '9' || t[1]) ||", RL),
    # the sequence: the line switched on again without the 200 ms gap
    ("rereg_no_gap", "omcid_reload.c", "\t\tif (now - toff < OMCID_REREG_GAP_MS)\n", "\t\tif (0)\n", RR),
    # the sequence: a line that was never switched off is switched on (whatever it was)
    ("rereg_on_without_off", "omcid_reload.c", "\t/* 6: the line back on, OMCID_REREG_GAP_MS after it went off at the earliest; one retry */\n\tif (r->down) {",
     "\t/* 6: the line back on, OMCID_REREG_GAP_MS after it went off at the earliest; one retry */\n\tif (r->line >= 0) {", RR),
    # THE ORDER (bench r654 2026-10-17, W795): r654's — the MIB build inside the line-off window, before the switch-on (the
    # step-7 comment travels with it: the needle is steps 6 + 7 as one text)
    ("rereg_build_before_line_on", "omcid_reload.c", _RR_ON + _RR_C7 + _RR_BUILD, _RR_C7 + _RR_BUILD + _RR_ON, LO),
    # THE ORDER: the teardown inside the line-off window (after the switch-off): its port clear meets the line off
    ("rereg_teardown_in_window", "omcid_reload.c", _RR_TD, _RR_TD_LATE, LO),
    # TASKS #688 (W1107): step 3 never sends a Dying_Gasp (no persona, the FGW6, ma5671a_own: t_rereg_seq) — re-enabled from
    # the caller (the leave passed off as a reboot with the decision on) or in the one leave (src/common/omng_line.c's guard
    # inverted: a re-registration always announces). A caller passing true is no mutant: the guard ignores it (test-line).
    # (rereg_dying_gasp_never / _always / _not_recorded RETIRED, W1107: step 3 passes no decision — "never" is the code itself,
    #  "always" is ignored by the guard, and the recorded word is "off" whether recorded or not)
    ("rereg_dying_gasp_as_reboot", "omcid_reload.c", "OMNG_LINE_REREGISTER, false, &lr);", "OMNG_LINE_REBOOT, true, &lr);", RR),
    ("rereg_dying_gasp_guard_inverted", "../common/omng_line.c", "if (why == OMNG_LINE_REREGISTER) announce = false;",
     "if (why == OMNG_LINE_REREGISTER) announce = true;", RR),
    # the multicast core's re-init after the rebuild reads the state the MIB build cleared (the defect omcid_exec_diff found)
    ("rereg_mcc_io_forgotten", "omcid_mcc.c", "\tif (!kept_io_ok)\n\t\treturn -1;\n\tio = kept_io;",
     "\tif (!mcc.inited)\n\t\treturn -1;\n\tio = mcc.io;", RR),
    # ---- TASKS #634 (W802): the state a fresh start has (omcid_test_reload.c t_rereg_state + omcid_test_mib.c)
    # D1 itself: stock2's arm — the line up, omci_api_start returns at once (the meter's record stays empty: 309 answers 1)
    ("rs_line_up_returns", "omcid_startup.c", "\t\treturn omci_api_start_resume(ctx);", "\t\treturn 0;", RS),
    # the adoption ignores the driver's meter: a second meter beside the boot's (a leak per re-registration / restart)
    ("rs_adopt_always_creates", "omcid_api_mcast.c", "\tif (sce[16] != 0) {\n\t\tmemset(&m, 0, sizeof m);",
     "\tif (0) {\n\t\tmemset(&m, 0, sizeof m);", RS),
    # the adopted meter kept as the dead process left it (not configured as the create does)
    ("rs_adopt_no_reconfigure", "omcid_api_mcast.c",
     "\t\t\trc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);\n\t\t\tif (rc != 0)\n\t\t\t\treturn rc;\n"
     "\t\t\texc_meter.avail = true;",
     "\t\t\trc = 0;\n\t\t\tif (rc != 0)\n\t\t\t\treturn rc;\n\t\t\texc_meter.avail = true;", RS),
    # the SCE common-IP pair left as the old session / OMCC version left it
    ("rs_no_ip_handling", "omcid_startup.c",
     "\t\treturn rc == -3 ? 3 : rc;\n\treturn omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));\n}\n\n/* omci_api_start 0x432bd0",
     "\t\treturn rc == -3 ? 3 : rc;\n\treturn 0;\n}\n\n/* omci_api_start 0x432bd0", RS),
    # the ended session's `pe 0` frames kept for the new MIB
    ("rs_queue_kept", "omcid_reload.c", "\tr->dropped = omcid_core_session_drop();\n", "\tr->dropped = 0;\n", RS),
    # the MIB build switches notifications on in the middle of the re-registration (the old alarm_reset)
    ("rs_build_notify_on", "omcid_alarm.c", "\t\tg_now = 0;\n\t\tg_o7_deadline = 0;", "\t\tg_now = 0;\n\t\tg_enabled = true;\n\t\tg_o7_deadline = 0;", RS),
    # a MIB teardown's group reset throws omci_api_init's UNI -> LAN-port map away — omcid_test_alarm.c (W906: the map is the
    # driver's, ctx->portmap; until then the mutant reset the alarm group's own copy, which W901 F6 removed)
    ("rs_uni_map_reset", "omcid_alarm.c", "\tomcid_pool_release(&g_arc);\n\tg_ext = false;",
     "\tomcid_pool_release(&g_arc);\n\tg_ext = false;\n"
     "\tif (ctx)\n\t\tmemset(&ctx->portmap, 0, sizeof ctx->portmap);", "UNI map survives"),
    # the credentials: set inside a registration (the line not switched off)
    ("cred_inside_registration", "omcid_reload.c", "\t\tif (r->line == 1 && !r->down)\n\t\t\tcred->outcome = OMCID_CRED_NOT_OFF;",
     "\t\tif (0)\n\t\t\tcred->outcome = OMCID_CRED_NOT_OFF;", CR),
    # ---- TASKS #621 (W797): ONE identity mechanism — omcid sets the identity from UCI (omcid_config.c ident_resolve, the inits,
    # the ONU-G attr-4 / ME 7 presentation, the by-effect plan). The wire against r657 is `make test-ident-matrix`'s (its own
    # mutants); these are the unit checks' (omcid_test_config.c t_cfg_identity, omcid_test_equip.c t_eq_ident,
    # omcid_test_swdl.c t_swdl_ident_presented, omcid_test_reload.c t_rl_plan)
    # a refused vendor id (5 bytes for a 4-byte field) written anyway (config_onu never wrote it: the EEPROM's) — W1334 part O5c:
    # the refusal is the loop's (THE validator); the arm that names it the module's own is ident_src's
    ("ident_refused_written", "omcid_config.c",
     "\t\treturn raw[0] ? OMCID_ID_REFUSED : OMCID_ID_EEPROM;   /* profile-mutant:ident_refused */",
     "\t\treturn raw[0] ? ((void)omng_ident_decode(raw, out, OMCID_PL_LEN[which]), OMCID_ID_CONFIG) : OMCID_ID_EEPROM;", ID),
    # W1334 part O5c: an option of blanks alone presents a default of its own again (r657's SPGA / SPGMAC) — the module's own
    # is the option's meaning
    ("ident_blank_default", "omcid_config.c",
     "\t\treturn raw[0] ? OMCID_ID_REFUSED : OMCID_ID_EEPROM;   /* profile-mutant:ident_refused */",
     "\t\treturn raw[0] ? OMCID_ID_REFUSED : (memset(out, 0, OMCID_PL_LEN[which]), memcpy(out, \"SPGA\", 4), OMCID_ID_CONFIG);", ID),
    # the ONU-G init reads the EEPROM whatever the configuration says
    ("ident_vendor_eeprom_always", "omcid_me_equip.c", "	if (id && id->vendor_src == OMCID_ID_CONFIG)\n		memcpy(dst, id->vendor, 4);",
     "	if (0)\n		memcpy(dst, id->vendor, 4);", ID),
    # W1164 (OMCID-FIX(tm mode own)): tm_option is written into ONU-G attr 4 at the init and the module RUNS the template's option
    # (omcid's QoS reads the latch): the option never presented, or latched after the presentation (a datapath change the answer
    # rules never made)
    ("ident_tm_not_presented", "omcid_me_equip.c",
     "	if (id && id->tm >= 0)\n		me->data[26] = (u8)id->tm;",
     "	if (0)\n		me->data[26] = (u8)id->tm;", ID),
    ("ident_tm_drives_qos", "omcid_me_equip.c",
     "	g_traff_mgmt_opt = me->data[26];\n	if (id && id->tm >= 0)\n		me->data[26] = (u8)id->tm;\n",
     "	if (id && id->tm >= 0)\n		me->data[26] = (u8)id->tm;\n	g_traff_mgmt_opt = me->data[26];\n", ID),
    # the configured software version presented over an OLT-pushed one (the rules' olt_image hold lost)
    ("ident_sw_no_hold", "omcid_me_swimage.c", "	if (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))",
     "	if (!id || (me->instance >> 8) || !id->sw_set[img])", ID),
    # ---- D37 (W804): the LOID pair UCI first (cred_field -> src/common/omng_loid.h's omng_loid_config since W876, the ONE copy
    # config_onu's credential check reads it through too; omcid_ident_cred_read, the two consumers). The wire
    # against r657 is the identity matrix's LOID cases (their own mutants); these are t_cfg_loid / t_eq_ident / t_misc_65530's
    # the ONU-G init / Get-time read ignores the configured LOID (stock2's env only)
    ("loid_equip_env_only", "omcid_me_equip.c", "	if (omcid_ident_cred_read(name, buf, sizeof buf)) {\n		r = 0;",
     "	if (0) {\n		r = 0;", ID),
    # ME 65530's init ignores it
    ("loid_misc_env_only", "omcid_me_misc.c", "	if (omcid_ident_cred_read(name, buf, cap))\n		return 0;\n", "", LD6),
    # (loid_untrimmed is config_onu's ident_mutate.py, cred row w1036_loid_blanks_trimmed: the trim is the READERS' — omcid's
    #  uget, whose mutant is uget_untrimmed below, and config_onu's co_uci_get; omng_loid_config takes the trimmed text, W1165)
    # W1036 (gpon_keys.h BLANKS): omcid's option reader no longer drops the blanks at either end
    ("uget_untrimmed", "omcid_config.c",
     "	co_trim(out);",
     "", "registry:"),
    # a byte >= 0x80 sent (sfp_i2c treats that write as a clear and `-g` mirrors nothing: r657 sent the env's)
    ("loid_nonascii_sent", "../common/omng_loid.h", "		if ((unsigned char)raw[n] & 0x80u)\n			return OMNG_LOID_REFUSED;\n", "", LD),
    # the EEPROM field's cut (24 / 12 bytes) lost
    ("loid_uncut", "../common/omng_loid.h", "	while (n < len && raw[n]) {", "	while (raw[n]) {", LD),
    # the env read's newline stop lost
    ("loid_newline_kept", "../common/omng_loid.h", "	for (i = 0; i < n && raw[i] != '\\n'; i++)", "	for (i = 0; i < n; i++)", LD),
    # a configured read never told to the observer (the daemon's LOID re-registration plan would miss a UCI change)
    ("loid_unobserved", "omcid_config.c", "	if (g_cred_seen)\n		g_cred_seen(name, out);\n", "", ID),
    # ---- TASKS #656 (W992): the OLT's LOID verdict, ME 65530 attribute 4 (t_misc_65530's "loid verdict" checks)
    # any origin's write is the OLT's (the init's copy / the CLI's would be logged as a verdict)
    ("loid_verdict_any_origin", "omcid_me_misc.c", "	if (mib && mib->origin == OMCID_ORIGIN_OLT && me->data[40] != was)",
     "	if (mib && me->data[40] != was)", LV),
    # every OLT Set / Create of the ME is a verdict, attribute 4 moved or not
    ("loid_verdict_any_attr", "omcid_me_misc.c", "	if (mib && mib->origin == OMCID_ORIGIN_OLT && me->data[40] != was)",
     "	if (mib && mib->origin == OMCID_ORIGIN_OLT)", LV),
    # a repeated verdict said again (the logger's one line per change)
    ("loid_verdict_every_line", "omcid_oltreq.c", "	if (changed)\n		omcid_oltreq_log(status == 2",
     "	if (1)\n		omcid_oltreq_log(status == 2", LV),
    # the password verdict read as an unknown LOID (Zyxel's table order lost)
    ("loid_verdict_meaning_order", "omcid_oltreq.c", "\"the OLT does not know this LOID\",\n\t\t\t\t\t \"the LOID password is wrong\"",
     "\"the LOID password is wrong\",\n\t\t\t\t\t \"the OLT does not know this LOID\"", LV),
    # a clash (4) said as a notice
    ("loid_verdict_clash_notice", "omcid_oltreq.c", "status == 2 || status == 3 || status == 4 ? OMCID_LOG_WARNING",
     "status == 2 || status == 3 ? OMCID_LOG_WARNING", LV),
    # the clash asks for a LOID to be entered (another device holds it: entering ours again changes nothing)
    ("loid_verdict_clash_asks", "omcid_oltreq.c", "status == 2 || status == 3 ? \" - enter the LOID",
     "status >= 2 ? \" - enter the LOID", LV),
    # the plan by TEXT again: a change of the custom profile's cells that presents nothing new re-registers (W1334 §5.6 part O2;
    # until then the retired ident_pad's text was the needle)
    ("rl_cell_by_text", "omcid_reload.c", "	const struct omcid_ident *x = &a->id, *y = &b->id;\n	bool ven, eq;\n",
     "	const struct omcid_ident *x = &a->id, *y = &b->id;\n	bool ven, eq;\n	if (sdiff(a->prof_cell, b->prof_cell))\n"
     "		omcid_rl_add(p, \"cell\");\n", RL),
    # W1334 §5.6 (part O2): a refused item of the custom profile's cells not answered as refused
    ("rl_cell_bad_unrefused", "omcid_reload.c", "\t\t\tif (bad) {\n\t\t\t\tchar why[160];", "\t\t\tif (0) {\n\t\t\t\tchar why[160];", RL),
    # the plan: the presented traffic management option not compared
    ("rl_tm_unseen", "omcid_reload.c", "	if (x->tm != y->tm)\n		why(p, a, b, K_TM, ARRAY_LEN(K_TM));", "	(void)K_TM;", RL),
    # W1334 §5.6 (part O2, the second coder): the custom profile's other cells not compared — ONU2-G's product code, ME 7's cells
    ("rl_product_unseen", "omcid_reload.c", "\tif (x->product != y->product || me7_moved(&a->prof, &b->prof))   /* reload-mutant:cells_moved */",
     "\tif (me7_moved(&a->prof, &b->prof))", RL),
    ("rl_me7_unseen", "omcid_reload.c", "\tif (x->product != y->product || me7_moved(&a->prof, &b->prof))   /* reload-mutant:cells_moved */",
     "\tif (x->product != y->product || (0 && me7_moved(&a->prof, &b->prof)))", RL),
    # ---- 2026-10-17: the End's version readers — OMCID-FIX(swdl cramfs version) (omcid_fwver.c, omcid_me_swimage.c)
    ("fwver_endian_swapped", "omcid_fwver.c", "\tif (big) {\n\t\ti->mode = w1 >> 16;", "\tif (!big) {\n\t\ti->mode = w1 >> 16;", FV),
    ("fwver_no_signature", "omcid_fwver.c", "if (memcmp(sb + 16, \"Compressed ROMFS\", 16) == 0)", "if (1)", FV),
    ("fwver_offset0_only", "omcid_fwver.c", "for (o = 0; o + 4u <= n0 && !found; o += 4u) {", "for (o = 0; o + 4u <= 4u && !found; o += 4u) {", FV),
    ("fwver_no_pad_base", "omcid_fwver.c", "r.base = (root.off == CRAMFS_PAD + CRAMFS_SB_LEN && o >= CRAMFS_PAD) ? o - CRAMFS_PAD : o;",
     "r.base = o;", FV),
    ("fwver_comment_is_line", "omcid_fwver.c", "\twhile (i < n && (b[i] == ' ' || b[i] == '\\t'))\n\t\ti++;\n\tif (n - i < 6u",
     "\twhile (i < n && (b[i] == ' ' || b[i] == '\\t' || b[i] == '#'))\n\t\ti++;\n\tif (n - i < 6u", FV),
    ("fwver_long_accepted", "omcid_fwver.c", "if (vl && (vl > OMCID_FWVER_LEN || (s->over && i == n)))", "if (vl && (s->over && i == n))", FV),
    ("fwver_no_name_bound", "omcid_fwver.c", "if (!c.nlen || c.nlen > end - pos) {", "if (!c.nlen) {", FV),
    ("fwver_no_entry_cap", "omcid_fwver.c", "if (k >= OMCID_FWVER_DIR_MAX) {", "if (k >= 0xffffffffu) {", FV),
    ("fwver_no_adler", "omcid_fwver.c", "if (get32(true, in + 2 + used) != adler32(out, (u32)got))", "if (0)", FV),
    ("fwver_no_block_len", "omcid_fwver.c", "if (got != (long)want) {", "if (got < 0) {", FV),
    ("fwver_no_flag_refusal", "omcid_fwver.c", "if ((flags & ~CRAMFS_FL_OK) || r.fs_size", "if (r.fs_size", FV),
    ("fwver_no_cfg_cap", "omcid_fwver.c", "if (f->size > OMCID_FWVER_CFG_MAX) {", "if (0) {", FV),
    ("fwver_no_fs_bound", "omcid_fwver.c", "\tif ((u64)off + n > r->fs_size)\n\t\treturn fail(r, OMCID_FWVER_WHY_CRAMFS_BAD);\n", "", FV),
    ("fwver_no_symlink_refusal", "omcid_fwver.c", "if ((f->mode & S_IFMT_) != S_IFREG_) {", "if (0) {", FV),
    # W850: the kept copy is reader 2's FALLBACK (the stream could not hold a byte): never tried / tried on a copy not there
    ("reader_copy_never_tried", "omcid_me_swimage.c", "pass = omcid_fwver_cramfs(", "pass = false && omcid_fwver_cramfs(", SS),
    ("reader_reads_unkept", "omcid_me_swimage.c", "bool readable = mine && g_cap_file == CAPF_FILE && g_hooks.cap_read;",
     "bool readable = g_hooks.cap_read != NULL;", SS),
    ("reader_capture_not_closed", "omcid_me_swimage.c",
     "\tcap_stop(img, true, NULL, OMCID_SWDL_WHY_NONE);\n\tmemset(fw, 0, sizeof *fw);", "\tmemset(fw, 0, sizeof *fw);", SR),
    ("reader_uimage_reads_too", "omcid_me_swimage.c", "\t\tfw->format = OMCID_FWVER_FMT_UIMAGE;\n",
     "\t\t(void)omcid_fwver_cramfs(g_hooks.cap_read ? cap_rd : NULL, NULL, dl->size, fw);\n\t\tfw->format = OMCID_FWVER_FMT_UIMAGE;\n", SR),
    ("reader_unkept_no_head", "omcid_me_swimage.c", "\t\tif (!streamed && !readable && head_cramfs(dl))", "\t\tif (0)", SR),
    # ---- W850: OMCID-FIX(swdl stream version) — reader 2 on the stream (omcid_fwver.c) and its use at the End (omcid_me_swimage.c)
    # the version from the window wrong: the held ranges never filled / the feed not cut at the byte a run waits for / the hints
    # ignored / the head not held
    ("stream_ranges_not_filled", "omcid_fwver.c", "\t\t\tif ((u64)a < e)\n\t\t\t\tmemcpy(s->arena", "\t\t\tif (0)\n\t\t\t\tmemcpy(s->arena", FV),
    ("stream_no_cut", "omcid_fwver.c", "\t\tif (s->run_at > s->pos && s->run_at - s->pos < k)\n\t\t\tk = s->run_at - s->pos;", "", FV),
    ("stream_hint_ignored", "omcid_fwver.c", "\t(void)st_hold(user, off, n, false);", "\t(void)user; (void)off; (void)n;", FV),
    ("stream_head_not_held", "omcid_fwver.c", "\t\tif (s->pos < OMCID_FWVER_HEAD)\n\t\t\tmemcpy(s->head", "\t\tif (0)\n\t\t\tmemcpy(s->head", FV),
    ("stream_arena_unbounded", "omcid_fwver.c", "if (s->nr >= OMCID_FWVER_RANGES || n > OMCID_FWVER_ARENA - s->used) {",
     "if (s->nr >= OMCID_FWVER_RANGES) {", FV),
    # the CRC from the copy only: a refused / dropped capture's End then fails its CRC
    ("crc_from_copy_only", "omcid_me_swimage.c", "\tdl->crc = omcid_swimage_crc_update(dl->crc, p, n);",
     "\tif (!pretend() || dl->capturing)\n\t\tdl->crc = omcid_swimage_crc_update(dl->crc, p, n);", SS),
    # the stream read only when the copy is kept (until W850's behaviour) / fed only while capturing
    ("stream_only_when_kept", "omcid_me_swimage.c", "bool streamed = (s32)img == g_fs_owner;",
     "bool streamed = (s32)img == g_fs_owner && mine;", SS),
    ("stream_fed_only_capturing", "omcid_me_swimage.c", "\t\tif ((s32)img == g_fs_owner)", "\t\tif ((s32)img == g_fs_owner && dl->capturing)", SS),
    # the refusal changing the protocol answer: an End that answers by whether the copy was kept
    ("end_answer_by_kept", "omcid_me_swimage.c", "\"end\", OMCI_MR_DEVICE_BUSY, OMCID_LOG_NOTICE, line);",
     "\"end\", OMCI_MR_DEVICE_BUSY, OMCID_LOG_NOTICE, line);\n\tif (!g_st.kept) {\n\t\tput_rsp(rsp, OMCI_MR_OK, 0, 2);\n"
     "\t\treturn OMCI_MR_DEVICE_BUSY;\n\t}", SS),
    # the copy fallback only without a stream (a byte gone by is not retried from the copy) / always (the copy read back when
    # the stream already decided)
    ("stream_no_copy_fallback", "omcid_me_swimage.c",
     "if (!pass && readable && (!streamed || fw->why == OMCID_FWVER_WHY_PASSED || fw->why == OMCID_FWVER_WHY_LIMIT)) {",
     "if (!pass && readable && !streamed) {", SS),
    ("stream_copy_always", "omcid_me_swimage.c",
     "if (!pass && readable && (!streamed || fw->why == OMCID_FWVER_WHY_PASSED || fw->why == OMCID_FWVER_WHY_LIMIT)) {",
     "if (!pass && readable) {", SR),
    ("reader_doc_no_format", "omcid_oltreq.c", "jtxt(sb, \"image_format\", omcid_fwver_format_name(d->fw.format), &f);",
     "jtxt(sb, \"image_format\", NULL, &f);", SR),
    ("reader_doc_version_always", "omcid_oltreq.c", "\tif (d->have_version)\n\t\tjbytes(sb, \"version\"", "\tif (1)\n\t\tjbytes(sb, \"version\"", SR),
    ("memrule_drop_forgets_record", "omcid_me_swimage.c", "\t\tif (mine) {\n\t\t\tg_st.kept = false;",
     "\t\tif (mine) {\n\t\t\tg_st.have_sha = false;\n\t\t\tg_st.kept = false;", MR),
    # tester report 2026-10-17: 0xA3/0xA4/0xB3/0xB4 back on stock2's bits 10/11 (no attribute mask has them: an empty MIB)
    # (W1334 part M28: the fixes are rows of the one OMCC table, co_pure.c — the mutants put stock2's bits back in them)
    ("omcc_a3_stock_bit", "../config_onu/co_pure.c",
     "{ 0xA3u, 0x200u }, { 0xA4u, 0x200u },", "{ 0xA3u, 0x400u }, { 0xA4u, 0x800u },", OA),
    # TASKS #666: 0x80 / 0x81 back on stock2's bits 1 / 2 (no shipped template's ONU-G line loads: -7) — and lifted to 0xA0's bit
    # instead of 0x86's (ME 84's G.988 forward-operation table under an OLT that reads a G.984.4 version)
    ("omcc_80_stock_bit", "../config_onu/co_pure.c", "{ 0x80u, 0x040u }, { 0x81u, 0x040u },",
     "{ 0x80u, 0x001u }, { 0x81u, 0x002u },", O8),
    ("omcc_80_a0_bit", "../config_onu/co_pure.c", "{ 0x80u, 0x040u }, { 0x81u, 0x040u },",
     "{ 0x80u, 0x080u }, { 0x81u, 0x080u },", O8),
    # TASKS #666: the fallback configuration reads every gpon option / every U-Boot override, or forgets the LCT port; the
    # document never says a fallback is in force
    ("fallback_reads_every_option", "omcid_config.c", "\t\tif (str_eq(path, keep[i]))\n\t\t\treturn f->io",
     "\t\tif (1)\n\t\t\treturn f->io", FB),
    # (W1246: anchored on fb_env_get's head — dr_env_get has the same body)
    ("fallback_reads_env", "omcid_config.c",
     "static int fb_env_get(void *user, const char *name, char *out, u32 cap)\n{\n\t(void)user; (void)name;\n\tif (cap)\n\t\tout[0] = 0;\n\treturn -1;",
     "static int fb_env_get(void *user, const char *name, char *out, u32 cap)\n{\n"
     "\tconst struct fb_io *f = (const struct fb_io *)user;\n\treturn f->io->env_get(f->io->user, name, out, cap);", FB),
    ("fallback_drops_lct", "omcid_config.c", "\tstatic const char *const keep[] = OMCID_CFG_FALLBACK_KEEP;",
     "\tstatic const char *const keep[] = { \"gpon.onu.omci_log_level\", \"gpon.onu.omci_log_to_console\" };", FB),
    ("fallback_doc_never", "omcid_config.c", "\tif (!st->fb_have) {\n\t\trb->null(rb->u, \"mib_fallback\");",
     "\tif (1) {\n\t\trb->null(rb->u, \"mib_fallback\");", FB),
    # TASKS #629: 341 attr 7 — the getter's store dropped (a planted byte survives) / the attribute dropped from the class
    ("ctp_pmhd_key_errors_unstored", "omcid_me_pm.c", "\t\tset_be32(data + 27, 0);\n", "", KE),
    ("ctp_pmhd_no_attr7", "omcid_me_pm.c", ', A(7, 4, 27, 0, "Encryption key errors"),', ",", KE),
    # 268 attr 10 — not set-by-create in the group's word (a Create reads the MODEL's layout: the group's mask drifts from the
    # model's, GRP) / no row (an unknown attribute)
    ("gemctp_keyring_not_sbc", "omcid_me_datapath.c", ".sbc_mask = 0xFAC0,", ".sbc_mask = 0xFA80,", GRP),
    ("gemctp_keyring_no_attr", "omcid_me_datapath.c",
     '\t{ .number = 10, .size = 1, .offset = 15, .readable = 1, .writable = 1, .name = "Encryption key ring" },\n', "", KR),
    # 310 attr 7 — 8.19.3's tbl_copy (the Get fails) / not a table attribute
    ("msc_preview_get_fails", "omcid_me_mcast.c", "\tif (in && attr == 7)\n\t\treturn OMCI_MR_OK;\n", "", PV),
    ("msc_preview_not_table", "omcid_me_mcast.c", ".tbl_mask = MSC_TBL_PKG | MSC_TBL_PREVIEW,", ".tbl_mask = MSC_TBL_PKG,", PV),
    # 336 — the capability bound (stock2: the ME refused / 7 at 0xA4 masked too), the 0xA4 class, model and limits, B4, the
    # max receiver-off interval's word
    ("dyn_pwr_cap_not_masked", "omcid_me_equip.c", "\t\tme->data[0] &= allowed;\n", "", DP),
    ("dyn_pwr_cap_3_at_a4", "omcid_me_equip.c", "u8 allowed = omcid_dyn_pwr_later() ? 0x7u : 0x3u;", "u8 allowed = 0x3u;", DP),
    ("dyn_pwr_no_a4_class", "omcid_me_equip.c", "return (cls == &me_dyn_pwr && omcid_dyn_pwr_later()) ? &me_dyn_pwr_a4 : cls;",
     "return cls;", DP),
    ("dyn_pwr_a4_rx_off_dropped", "omcid_me_equip.c",
     "mode, get_be32(d + 6), get_be32(d + 10),\n", "mode, get_be32(d + 6), 0,\n", DP),
    ("omcc_a4_not_b4", "omcid_me_equip.c", "return v == 0xA4u || v == 0xB4u;",
     "return v == 0xA4u;", DP),
    ("model_no_a4_layout", "omcid_fallback.c", "\tif (model_second(class_id) && omcid_layout_now(class_id) == 2u)\n\t\treturn model_second(class_id);",
     "\tif (0)\n\t\treturn model_second(class_id);", DP),
    ("validate_no_a4_limits", "omcid_validate.c", "\tif (omcid_layout_now(class_id) == 2u)\n\t\tfor (u32 i = 0; i < omcid_vd_a4_n; i++)",
     "\tif (0)\n\t\tfor (u32 i = 0; i < omcid_vd_a4_n; i++)", DP),
    # ---- TASKS #630: a refused table row / a failed UNI update -> 3 + the whole Set mask (stock2 @0x42a032-0x42a03e)
    ("set_tbl_update_err_1", "omcid_me_misc.c",
     "omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, mask);",
     "omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);\n\t\t\treturn OMCI_MR_PROC_ERR;", T6),
    ("set_tbl_update_no_exec", "omcid_me_misc.c",
     "omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, mask);",
     "omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 0);", T6),
    ("mf_notfound_mask_bf", "omcid_me_misc.c", "\t} else if ((fb & 0xc0u) == 0) {", "\t} else if ((fb & 0xbfu) == 0) {", T6),
    ("uni_update_err_1", "omcid_me_uni.c", "\t\tset_rsp(rsp, OMCI_MR_PARAM_ERR, mask);\n\t\treturn OMCI_MR_PARAM_ERR;\n\t}\n\tset_rsp(rsp, OMCI_MR_OK, 0);",
     "\t\tset_rsp(rsp, OMCI_MR_PROC_ERR, 0);\n\t\treturn OMCI_MR_PROC_ERR;\n\t}\n\tset_rsp(rsp, OMCI_MR_OK, 0);", T6),
    # ---- TASKS #632 N1.0: the ubus API (the harness's own mutants are tools/omcid_exec_diff/api_xdiff.py --mutants)
    ("api_cursor_no_guard", "omcid_ubusapi.c", "\t\tif (g != mib->gen || q != mib->seq) {", "\t\tif (0) {", API),
    ("api_page_no_rewind", "omcid_ubusapi.c", "\t\t\trb->rewind(rb->u, &mk);           /* this ME starts the next page */",
     "\t\t\t(void)mk;", API),
    ("api_page_skips_one", "omcid_ubusapi.c", "\t\t\tnext = idx;\n", "\t\t\tnext = idx + 1u;\n", API),
    # D38 (W815): nothing on the unit masks — a value the credential rule names re-masked inside the API (the pre-W815
    # `mask_secret` behaviour, on by default), or merely re-marked, must fail t_api_serial_canary / the me.get checks
    ("api_remasked_inside", "omcid_ubusapi.c", "\t\trb->hex(rb->u, \"raw\", r->data + a->off, a->size);",
     "\t\tif (omio_secret_attr(r->class_id, a->n)) rb->boolean(rb->u, \"masked\", true);\n"
     "\t\telse rb->hex(rb->u, \"raw\", r->data + a->off, a->size);", API),
    ("api_remarked_inside", "omcid_ubusapi.c", "\tsnprintf(key, sizeof key, \"%u\", (unsigned)a->n);\n\trb->table_open(rb->u, key);\n",
     "\tsnprintf(key, sizeof key, \"%u\", (unsigned)a->n);\n\trb->table_open(rb->u, key);\n"
     "\tif (omio_secret_attr(r->class_id, a->n)) rb->boolean(rb->u, \"secret\", true);\n", API),
    ("api_refused_code", "omcid_ubusapi.c", "\t\t\t\trb->s32(rb->u, \"errorcode\", e ? e : -7);",
     "\t\t\t\trb->s32(rb->u, \"errorcode\", -7);", API),
    # (api_json_no_escape / api_json_no_neg RETIRED, TASKS #658 W906 / W907: they mutated omcid_api_json_to_rb, which went with
    #  policy.test's `check` table — omcid parses no JSON text into a reply any more)
    ("api_no_gen", "omcid_ubusapi.c", "\tm->gen++;\n\tm->seq = 0;", "\tm->seq = 0;", API),
    ("api_delete_no_bump", "omcid_cli.c", "\t\tomcid_mib_touch(mib, OMCID_CHG_DELETE, cls, inst, 0);", "\t\t(void)0;", API),
    ("api_origin_unstamped", "omcid_mib.c", "\tme->origin = m->origin;", "\tme->origin = 0;", API),
    # W1257: the pipe's writes stamped with another origin. It named OMCID_ORIGIN_API until W1224 removed that origin (and
    # _SIMULATE): the mutant stopped compiling (BROKEN PROBE in the r682 bless); POLICY is an origin the pipe never makes
    ("api_cli_origin", "omcid_cli.c", "omcid_mib_origin(mib, OMCID_ORIGIN_CLI)", "omcid_mib_origin(mib, OMCID_ORIGIN_POLICY)", API),
    ("api_no_event", "omcid_ubusapi.c", "\tif (op == OMCID_CHG_NONE || !(rb = ev_begin(OMCID_EV_OBJ_MAIN)))\n\t\treturn;\n\trb->u32(rb->u, \"gen\", m->gen);\n\trb->u32(rb->u, \"seq\", m->seq);\n\trb->str(rb->u, \"op\"",
     "\tif (1 || !(rb = ev_begin(OMCID_EV_OBJ_MAIN)))\n\t\treturn;\n\trb->u32(rb->u, \"gen\", m->gen);\n\trb->u32(rb->u, \"seq\", m->seq);\n\trb->str(rb->u, \"op\"", API),
    # TASKS #632 N1.1 (W806): the facts omcid.json / status carry (omcid_test_api.c t_api_facts)
    ("facts_olt_any_origin", "omcid_ubusapi.c", "\t\t\tif (mib->origin == OMCID_ORIGIN_OLT)\n\t\t\t\tomcid_olt_facts_note(",
     "\t\t\tif (1)\n\t\t\t\tomcid_olt_facts_note(", FA),
    ("facts_olt_mask_ignored", "omcid_olt.c", "\t\tif (held & (0x8000u >> (n - 1u))) {", "\t\tif (1) {", FA),
    ("facts_session_lost", "omcid_ubusapi.c", "\tg_facts.ploam = cur;", "\t(void)cur;", FA),
    ("facts_reset_uncounted", "omcid_ubusapi.c", "\t\tg_facts.resets[m->last_reset_by]++;", "\t\t(void)0;", FA),
    # W906 (W901 F10): the JSON reply builder every document and reply of omcid renders through (omcid_rbjson.c) — it replaced
    # the facts' text surgery (omcid_api_doc_append, whose mutant facts_append_outside went with it): a member without its
    # comma, a table that does not end its level, a rewind that forgets the level had members
    ("rbjson_no_comma", "omcid_rbjson.c", "\tif (!j->first[j->depth])\n\t\tsb_putc(j->sb, ',');", "\tif (0)\n\t\tsb_putc(j->sb, ',');",
     API),
    ("rbjson_close_no_pop", "omcid_rbjson.c", "\tif (j->depth)\n\t\tj->depth--;", "\t(void)0;", FA),
    ("rbjson_rewind_first", "omcid_rbjson.c", "\tj->first[j->depth] = m->first != 0;", "\tj->first[j->depth] = true;", API),
    # (W914: ack_lock_ignored / ack_no_grace / label_no_cut RETIRED with the FIFO server's ack wait and request label, which
    #  went with omcid_sys_cli.c — omcid has ONE transport)
    # W914 (TASKS #658 D3): the `cli` method (omcid_ubusapi.c m_cli; omcid_test_api.c t_api_cli) — the page cut, the kept
    # reply's freeing, its hold time, its ticket, its expiry at the method and at the loop's tick
    ("cli_page_short", "omcid_ubusapi.c", "\tif (n > OMCI_CLI_PAGE)\n\t\tn = OMCI_CLI_PAGE;",
     "\tif (n > OMCI_CLI_PAGE)\n\t\tn = OMCI_CLI_PAGE - 1u;", "cli method:"),
    ("cli_last_page_kept", "omcid_ubusapi.c", "\tif (g_held.off >= g_held.len)\n\t\tcli_held_drop();",
     "\tif (0)\n\t\tcli_held_drop();", "cli method:"),
    ("cli_hold_not_set", "omcid_ubusapi.c", "\telse\n\t\tg_held.due = now_ms() + OMCI_CLI_HOLD_MS;", "\telse\n\t\t(void)0;",
     "cli method:"),
    ("cli_ticket_ignored", "omcid_ubusapi.c", "\tif (!g_held.buf || r->more != g_held.ticket) {", "\tif (!g_held.buf) {",
     "cli method:"),
    ("cli_expiry_ignored", "omcid_ubusapi.c", "\t\tif (g_held.buf && now_ms() >= g_held.due)\n\t\t\tcli_held_drop();",
     "\t\tif (0)\n\t\t\tcli_held_drop();", "cli method:"),
    ("cli_tick_ignored", "omcid_ubusapi.c", "\tif (g_held.buf && now >= g_held.due)\n\t\tcli_held_drop();",
     "\tif (0)\n\t\tcli_held_drop();", "cli method:"),
    ("cli_short_kept", "omcid_ubusapi.c", "\tif (len <= OMCI_CLI_PAGE) {", "\tif (len < 4096u) {", "cli method:"),
    # TASKS #636 (W824): the -l file's size bound (OMCID-FIX(log size bound), omcid_test_logcap.c)
    ("logcap_never_rotates", "omcid_logcap.c", "\tif (l->bytes && l->bytes + n > l->cap)\n\t\trotate(l);",
     "\tif (0)\n\t\trotate(l);", "logcap:"),
    ("logcap_no_fallback", "omcid_logcap.c", "\t(void)o->truncate(o->user, l->fd);\n\tl->bytes = 0;", "\tl->bytes = 0;", "logcap:"),
    ("logcap_no_rename_back", "omcid_logcap.c", "\t\t(void)o->rename(o->user, l->old, l->path);", "\t\t(void)0;", "logcap:"),
    ("logcap_old_fd_kept", "omcid_logcap.c", "\t\t\to->close(o->user, l->fd);\n\t\t\tl->fd = fd;", "\t\t\t(void)fd;", "logcap:"),
    # TASKS #632 N2.4 (W823): the rmr injection answers held by omcid (omcid_test_cli.c replay_golden)
    # (TASKS #672, W975: the undo ledger's, the recipe hand-over's, the association pair's, the iopmask plan's and the recipe
    #  injection's mutants went with the recipe executor and their tests, omcid_test_ledger.c / t_api_core_simulate)
    ("rmr_answer_not_held", "omcid_core.c",
     "\tif (mib && mib->origin == OMCID_ORIGIN_CLI && omcid_core_injection_tci((u16)((u32)req[0] << 8 | req[1]))) {",
     "\tif (0) {", "cli golden: the rmr injection ids"),
    # W866 (TASKS #633 MT1): the added IP host instances and their missing interface
    ("iph_noif_ignored", "omcid_me_uni.c", "!(me->flags & (OMCI_ME_F_NO_IF | OMCI_ME_F_INACTIVE));", "!(me->flags & OMCI_ME_F_INACTIVE);", NI),
    ("iph_noif_flag_not_set", "omcid_mib.c", "\t\tme->flags |= OMCI_ME_F_NO_IF;", "\t\t(void)0;", NI),
    ("iph_noif_shutdown_removes", "omcid_me_uni.c", "\tif (!iph_ifname(mib, me))\n\t\treturn;",
     "\tif (0)\n\t\treturn;", NI),
    ("iph_noif_ifevent_reaches", "omcid_ifevent.c", "\tme = omcid_iphost_me(mib);\n\tif (!me)\n\t\treturn -11;",
     "\tme = mib_me_next(mib, 134, NULL);\n\tif (!me)\n\t\treturn -11;", NI),
    ("ip_hosts_none_added", "omcid_mibfile.c", "\tif (!xf->ip_hosts)\n\t\treturn 0;\n\town = omcid_iphost_pick(m);",
     "\tif (1)\n\t\treturn 0;\n\town = omcid_iphost_pick(m);", IH),
    ("ip_hosts_one_too_many", "omcid_mibfile.c", "for (u16 k = 0; shown < xf->ip_hosts && k < OMCID_IP_HOSTS_MAX; k++)",
     "for (u16 k = 0; shown <= xf->ip_hosts && k <= OMCID_IP_HOSTS_MAX; k++)", IH),
    ("ip_hosts_template_instance_recreated", "omcid_mibfile.c", "\t\tif (mib_me_find(m, 134, k))\n\t\t\tcontinue;", "", IH),
    ("ip_hosts_no_base_added_anyway", "omcid_mibfile.c", "\tif (!own || !omcid_me_uploaded(m, own)) {", "\tif (0) {", IH),
    # (W1334 part O5c: the range is THE validator's — ip_hosts_of asks it; the mutant reads the number alone)
    ("ip_hosts_no_upper_bound", "omcid_config.c",
     "gk_check(\"gpon.onu.ip_hosts\", t, NULL, NULL, NULL, 0) == GK_OK && parse_u32_full(t, 10, v) == 0 &&\n"
     "\t       *v >= 1u && *v <= OMCID_IP_HOSTS_MAX;   /* profile-mutant:ip_hosts_judge */",
     "parse_u32_full(t, 10, v) == 0 &&\n\t       *v >= 1u;", IH),
    ("ip_hosts_not_in_plan", "omcid_reload.c", "\t\t\tomcid_rl_add(p, \"ip_hosts\");", "\t\t\t(void)0;", IH),
    ("ip_hosts_added_not_logged", "omcid_mibfile.c", "\t\txf_log(xf, OMCID_XF_EDIT_ADD, 134, k, k, 0, NULL, 0);", "", IH),
    # ---- W871 (TASKS #648 (2)): the ME 309 / 65531 ACL tables have no row bound (stock2 mallocs a node per row key); they grow
    # in omcid_rows.h's mappings under the memory floor
    # the old 64-node pool back (sudo's OLT: 382 of 446 DACL rows refused with 3)
    # W1060 (W955 F6, sudo r674): OMCID-FIX(me310 a6 at any omcc) — ME 310 attribute 6 valid at every OMCC version (Get AND Set)
    ("me310_a6_gated_again", "omcid_mib.c", "\tif (class_id == 310 && n == 6)\n\t\treturn true;\n", "",
     "310: attr 6 at OMCC 0xA0 -> 0, the row kept"),
    # W1135 (TASKS #726 A1): the read-out back on the model's OMCC mask alone — two validity rules again; sudo's r677
    # `get me:310.257.6` -14 on rows his OLT had set
    ("readout_own_rule", "omcid_cli.c", "\t\ta->valid = omcid_attr_valid(ctx, class_id, n) || sh.held;   /* request-mutant:readout_held */",
     "\t\ta->valid = (ma->omcc_mask & omcid_omcc_mask(ctx)) != 0 || sh.held;", "310: read-out"),
    # the same, seen through the ubus API's me.get
    ("readout_own_rule_api", "omcid_cli.c", "\t\ta->valid = omcid_attr_valid(ctx, class_id, n) || sh.held;   /* request-mutant:readout_held */",
     "\t\ta->valid = (ma->omcc_mask & omcid_omcc_mask(ctx)) != 0 || sh.held;", "api: me.get 310 attr 6"),
    # the read-out opens ONU-G 10 / 11 but shows the ME's zeros, not what the OLT's Get reads
    ("readout_onug_not_read", "omcid_cli.c", "\tomcid_onu_g_logical_readout(me, data);\n", "",
     "onu-g logical: read-out of attr 10"),
    # the read-out's ONU-G read put into meads' read-modify-write: the LOID pair stored in the ME
    ("readout_onug_into_write", "omcid_cli.c", "\tmemcpy(image + ma->offset, av[k].val, ma->size);",
     "\tomcid_onu_g_logical_readout(me, image);\n\t\tmemcpy(image + ma->offset, av[k].val, ma->size);", "onu-g logical: read-out"),
    # TASKS #686 (W1289, OMCID-FIX(get undefined attr)): stock2's 1 for every session again (no persona, ALCL, Huawei alike)
    ("get_undef_stock2_again", "omcid_me_base.c",
     "\tu8 gu = omcid_persona_slot(OMCID_POL_GET_UNDEFINED);",
     "\tu8 gu = OMCID_GU_1;", "mode undefined attr"),
    # the Huawei stack's quirk ignored: its sessions answer G.988's optional mask, not the HG8244H's bare 9
    ("get_undef_bare_dropped", "omcid_me_base.c",
     "\tcase OMCID_GU_9_BARE:\n\t\t*exec = 0;", "\tcase 0xfe:\n\t\t*exec = 0;", "mode undefined attr"),
    # G.988's answer without its optional-attribute mask (a bare 9 for every persona)
    ("get_undef_no_opt_mask", "omcid_me_base.c", "\t}\n\t*opt = undef;\n", "\t}\n\t*opt = 0;\n", "mode undefined attr"),
    # W1293 / W1296: the G-010G-R's MecMgr format dropped (its sessions answer G.988's mask 0)
    ("get_undef_masks_dropped", "omcid_me_base.c", "\tif (undef && gu == OMCID_GU_9_MASKS) {",
     "\tif (0) {", "mode undefined attr"),
    # the format's execution mask left out (MecMgr: the defined attributes not returned, validSet & ~succ)
    ("get_undef_masks_no_exec", "omcid_me_base.c", "\t\t*exec = (u16)(mask & ~undef & ~*amask);\n", "\t\t*exec = 0;\n",
     "mode undefined attr"),
    # the format's walk takes an undefined / flagged attribute's value (the mask no longer says where the values are)
    ("get_undef_masks_walk_all", "omcid_me_base.c", "\t\tif (masked && ((undef | exec) & bit))\n", "\t\tif (0)\n",
     "mode undefined attr"),
    # the W975 half-fix back: the Get passes, the Set front still refuses the row (what sudo's ALCL OLT met on r674)
    # (W1440 HV: the not-writable test moved below the value refusal — the needle is the valid / unsupported condition alone)
    ("me310_a6_get_only", "omcid_me_base.c", "\tif ((mask & (u16)~valid) || (mask & nsup)) {",
     "\tif ((mask & (u16)~(valid & (me->class_id == 310 ? 0xfbffu : 0xffffu))) || (mask & nsup)) {",
     "310: attr 6 at OMCC 0xA0 -> 0, the row kept"),
    ("mop_pool_64", "omcid_me_mcast.c", "\treturn omcid_rows_fit(mem, (n + 1u) * esize, what) != 0 ? OMCID_MCAST_ERR_MEM : 0;",
     "\treturn n >= 64u || omcid_rows_fit(mem, (n + 1u) * esize, what) != 0 ? OMCID_MCAST_ERR_MEM : 0;", MO),
    # the memory floor ignored (a growth admitted whatever MemAvailable reads)
    ("rows_no_floor", "omcid_rows.c", "\tif (kb >= 0 && (u64)kb * 1024u < (u64)OMNG_MEM_FLOOR_KB * 1024u + growth)",
     "\tif (0)", MO),
    # the floor compared without the growth (a growth that crosses the floor admitted)
    ("rows_floor_without_growth", "omcid_rows.c", "(u64)OMNG_MEM_FLOOR_KB * 1024u + growth)", "(u64)OMNG_MEM_FLOOR_KB * 1024u)", MO),
    # a growth loses the rows held (the new mapping not filled from the old one)
    ("rows_growth_drops_rows", "omcid_rows.c", "\t\tmemcpy(p, r->p, r->bytes);\n", "", MO),
    # the list pointer not re-read after a growth (writes into the unmapped old mapping: the sanitizer or a wrong read-back)
    ("mop_stale_list", "omcid_me_mcast.c", "\t\t\tmop_lists(in);\n\t\t\tnodes = sacl ? in->s : in->d;", "", MO),
    # Clear keeps the mapping (the memory is not given back)
    ("mop_clear_keeps_mapping", "omcid_me_mcast.c",
     "\t\t*rows = 0;\n\t\tomcid_rows_free(mem);   /* a list emptied: its mapping given back (stock2 frees every node) */",
     "\t\t*rows = 0;", MO),
    # a Get's copy limited to the static 4,096 B again (446 rows answer 9)
    ("copy_static_only", "omcid_table.c", "copy_buf(c, cls->tbl->need ? cls->tbl->need(ctx, me, tattr) : 0u, &cap)", "copy_buf(c, 0u, &cap)", MO),
    # the dump's table attribute cut at 4,096 B again (OMCID-FIX(dump table bytes))
    ("dump_table_4096", "omcid_cli.c", "r->tbl + r->tlen, (u32)sizeof r->tbl - r->tlen, &len)", "r->tbl + r->tlen, OMCID_TBL_COPY_MAX, &len)", MO),
    # W935: the record's table bytes not reset per ME (every collect of the daemon's life appended: the 7th read of a 446-row
    # DACL answered "table get error" — sudo's MIB page)
    ("dump_table_bytes_carry", "omcid_cli.c", "\tr->tlen = 0;\n\tr->class_id = class_id;", "\tr->class_id = class_id;", MO),
    # ---- W874 (TASKS #648 (4) + the census, a4_specs/W874_omcid_bounds.md): every pool / table past its static part grows
    # under the memory floor (stock2 mallocs each object with no count limit); each mutant puts one old bound back
    # the MIB's 512 static nodes are the bound again (no growth: the 513th ME refused)
    ("mib_nodes_512", "omcid_mib.c", "\tx = mibx(m, true);\n\tif (!x || !(e = omcid_pool_take(&x->nodes, &i))) {",
     "\tx = NULL;\n\tif (!x || !(e = omcid_pool_take(&x->nodes, &i))) {", W8B),
    # the 1,024 static upload entries are the bound again (a larger MIB's upload aborts with -4)
    ("mib_copy_1024", "omcid_mib.c", "\t\tif (!x || omcid_rows_fit(&x->copies, need, \"MIB upload: an entry\") != 0) {", "\t\tif (1) {", W8B),
    # a grown node not found by pointer (its alarm record unreachable)
    ("mib_node_index_static_only", "omcid_mib.c", "\ti = omcid_pool_index(&x->nodes, p - offsetof(struct mib_node, me));", "\ti = -1;", W8B),
    # the Get-all-alarms snapshot back to its 512 static entries
    ("gaa_snapshot_512", "omcid_alarm.c", "\t\t\tif (n >= omcid_pool_cap(&g_copy) && omcid_pool_grow(&g_copy) != 0)",
     "\t\t\tif (n >= OMCID_MIB_POOL)", W8B),
    # an armed ARC's deadline not noted (next_deadline blind to it)
    ("arc_not_noted", "omcid_alarm.c", "\t\tr->arc_deadline = g_now + (u64)interval * 60000u;\n\t}\n\tarc_note(r);",
     "\t\tr->arc_deadline = g_now + (u64)interval * 60000u;\n\t}", W8B),
    # the MIB destroy keeps the grown chunks (not given back)
    ("mib_destroy_keeps_chunks", "omcid_mib.c", "\tpool_trim(m);", "", W8B),
    # the multicast instances back to 8 + one chunk (a later instance refused)
    ("mc_inst_bound", "omcid_me_mcast.c", "\t\ttype *e_ = omcid_pool_take(&(tab), NULL); \\",
     "\t\ttype *e_ = omcid_pool_cap(&(tab)) > OMCID_MC_INST_BASE ? NULL : omcid_pool_take(&(tab), NULL); \\", W8C),
    # ME 281's 64 IPv4 / 32 IPv6 rows and ME 310's 16 packages back
    ("mgi_v4_64", "omcid_me_mcast.c", "\t\tif (rows_room(&in->v4mem, in->n4, 12u, 281, in->me_id, \"IPv4 address table\") != 0)",
     "\t\tif (in->n4 >= 64u || rows_room(&in->v4mem, in->n4, 12u, 281, in->me_id, \"IPv4 address table\") != 0)", W8C),
    ("mgi_v6_32", "omcid_me_mcast.c", "\t\tif (rows_room(&in->v6mem, in->n6, 24u, 281, in->me_id, \"IPv6 address table\") != 0)",
     "\t\tif (in->n6 >= 32u || rows_room(&in->v6mem, in->n6, 24u, 281, in->me_id, \"IPv6 address table\") != 0)", W8C),
    ("msc_pkg_16", "omcid_me_mcast.c", "\tif (rows_room(&in->pkgmem, in->n, MSC_ROW, 310, in->me_id, \"service package table\") != 0)",
     "\tif (in->n >= 16u || rows_room(&in->pkgmem, in->n, MSC_ROW, 310, in->me_id, \"service package table\") != 0)", W8C),
    # a 281 / 310 Get limited to the static 4,096-B copy (no `need`)
    ("mgi_no_need", "omcid_me_mcast.c", ".copy = mgi_copy, .update = mgi_update, .ops = NULL, .need = mgi_need,",
     ".copy = mgi_copy, .update = mgi_update, .ops = NULL,", W8C),
    ("msc_no_need", "omcid_me_mcast.c", ".ops = NULL, .need = msc_need };", ".ops = NULL };", W8C),
    ("mgi_table_get_reads_op_state", "omcid_me_mcast.c", "\tif (omci_tbl_get_attr(mib, me, mask))\n\t\tn = 0;\n", "", W8C),
    ("mgi_no_data_read", "omcid_me_mcast.c", "\t.data_read = mgi_data_read,", "", W8C),
    ("msm_no_need", "omcid_me_mcast.c", "\t\t\t\t\t      .need = msm_need };", "\t\t\t\t\t      };", W8C),
    # an emptied IPv6 list keeps its mapping
    ("mgi_v6_keeps_mapping", "omcid_me_mcast.c", "\t\t\tif (!w)\n\t\t\t\tmgi_v6_free(in);\n", "", W8C),
    # the MCC's 256 static groups back (one chunk past the base at most)
    ("mcc_groups_bound", "omcid_mcc.c", "\tstruct grp *e = omcid_pool_take(&grp_pool, NULL);",
     "\tstruct grp *e = omcid_pool_cap(&grp_pool) > POOL_GRP ? NULL : omcid_pool_take(&grp_pool, NULL);", W8C),
    # the mapper caps back: 128 pairs per map, 32 in map 22
    ("map_cap_128", "omcid_api_bridge.c", "\tif (m->n >= OMCID_MAP_CAP)\n\t\treturn OMCI_API_ERROR;\n\tm->id[m->n] = id;",
     "\tif (m->n >= 128u)\n\t\treturn OMCI_API_ERROR;\n\tm->id[m->n] = id;", W8M),   # a .c site: a header mutant recompiles nothing
    ("qos_map_cap_128", "omcid_api_qos.c", "idx > max || qm_find_id(m, id) >= 0 || qm_find_idx(m, idx) >= 0 || m->n >= OMCID_MAP_CAP)",
     "idx > max || qm_find_id(m, id) >= 0 || qm_find_idx(m, idx) >= 0 || m->n >= 128u)", W8M),
    ("map22_cap_32", "omcid_api_mcast.c", "#define MAP22_CAP 256u", "#define MAP22_CAP 32u", W8M),
    # W1151: the pq_tbs allocator back to stock2's (the driver's shapers 64-66 handed out), and one past its first / short of
    # its last reserved index
    ("tbs_driver_handed_out", "omcid_api_qos.c", "\t\tif (!qmap_reserved(t, v) && qm_find_idx(m, v) < 0) {",
     "\t\tif (qm_find_idx(m, v) < 0) {", TK),
    ("tbs_driver_first_65", "omcid_api_qos.c", "v >= OMCID_TBS_DRIVER_FIRST && v <= OMCID_TBS_DRIVER_LAST",
     "v > OMCID_TBS_DRIVER_FIRST && v <= OMCID_TBS_DRIVER_LAST", TK),
    ("tbs_driver_last_65", "omcid_api_qos.c", "v >= OMCID_TBS_DRIVER_FIRST && v <= OMCID_TBS_DRIVER_LAST",
     "v >= OMCID_TBS_DRIVER_FIRST && v < OMCID_TBS_DRIVER_LAST", TK),
    # ME 171: 128 rows back; its Get limited to 4,096 B; CUSTOM_SET's 84-B exchange back (the ledger snapshot's bound went with
    # omcid_ev_state_*, TASKS #672 Part 1)
    ("ev_rows_128", "omcid_me_vlan.c", "\tif (omcid_rows_fit(&in->rmem, need * (u32)sizeof(struct ev_row), what) != 0)",
     "\tif (need > 128u || omcid_rows_fit(&in->rmem, need * (u32)sizeof(struct ev_row), what) != 0)", W8V),
    ("ev_no_need", "omcid_me_vlan.c", "\t.need = evcd_need,\n", "", W8V),
    ("custom_set_84", "omcid_api_vlan.c", "OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET, w, 32u)", "OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET, w, 84u)", W8V),
    # TASKS #703 (W1104), OMCID-FIX(ety slot): stock2's first-empty slot back; code 5 unmatched / realised as stock2's literal 1;
    # the slot's upper half or the other words not kept; a slot holding another value overwritten; the no-op check gone
    ("ety_first_empty", "omcid_api_vlan.c",
     "\tif ((w[n] & 0xffffu) == v)   /* w[n] = word 0x300 + n (DWARF gpe_ext_vlan_custom: ety1..5 = words 1..5) */\n"
     "\t\treturn OMCI_API_SUCCESS;\n\tif ((w[n] & 0xffffu) != 0)\n\t\treturn OMCI_API_ERROR;   /* slot n holds another Ethertype */\n",
     "\tfor (u32 i = 1; i <= EV_ETY_CODES; i++)\n\t\tif ((w[i] & 0xffffu) == v)\n\t\t\treturn OMCI_API_SUCCESS;\n"
     "\tfor (n = 1; n <= EV_ETY_CODES && (w[n] & 0xffffu); n++)\n\t\t;\n\tif (n > EV_ETY_CODES)\n\t\treturn OMCI_API_ERROR;\n", ES),
    ("ety_code5_unmatched", "omcid_api_vlan.c", "\t\t\tif (v - 1u >= EV_ETY_CODES)", "\t\t\tif (v - 1u >= 4u)", ES),
    ("ety_code5_literal", "omcid_api_vlan.c", "0x86dd, 0x888e };", "0x86dd, 1 };", ES),
    ("ety_mask_dropped", "omcid_api_vlan.c", "\tw[n] = (w[n] & 0xffff0000u) | v;", "\tw[n] = v;", ES),
    ("ety_words_zeroed", "omcid_api_vlan.c", "\tw[n] = (w[n] & 0xffff0000u) | v;",
     "\tw[0] = w[6] = w[7] = 0;\n\tw[n] = (w[n] & 0xffff0000u) | v;", ES),
    ("ety_conflict_overwritten", "omcid_api_vlan.c",
     "\tif ((w[n] & 0xffffu) != 0)\n\t\treturn OMCI_API_ERROR;   /* slot n holds another Ethertype */\n", "", ES),
    ("ety_always_set", "omcid_api_vlan.c",
     "\tif ((w[n] & 0xffffu) == v)   /* w[n] = word 0x300 + n (DWARF gpe_ext_vlan_custom: ety1..5 = words 1..5) */\n"
     "\t\treturn OMCI_API_SUCCESS;\n", "", ES),
    ("svc_eapol_unnamed", "omcid_svc.c", "\tif (ety >= 1 && ety < 6) {", "\tif (ety >= 1 && ety < 5) {", G10),
    # the 128 PM contexts back
    ("pm_slots_128", "omcid_me_pm.c", "\tif (pm.nslot >= omcid_pool_cap(&pm_slots) && omcid_pool_grow(&pm_slots) != 0)",
     "\tif (pm.nslot >= PM_SLOTS)", W8P),
    # ME 49's 256 / ME 301's 512 shared rows back; ME 301's own 256-row bound (stock2's) removed
    ("mf_rows_shared", "omcid_me_misc.c", "\tnr = omcid_pool_take(&mf_rows, NULL);",
     "\tnr = omcid_pool_cap(&mf_rows) > MF_ROWS ? NULL : omcid_pool_take(&mf_rows, NULL);", W8X),
    ("md_rows_shared", "omcid_me_misc.c", "\t\tif (!fr && !(fr = omcid_pool_take(&md_rows, NULL)))", "\t\tif (!fr)", W8X),
    ("md_per_me_unbounded", "omcid_me_misc.c", "\t\tif (count >= MD_ROWS_PER_ME)          /* full (-1, stock2's bound) */", "\t\tif (0)", W8X),
    # the pool: trim keeps unused chunks; take() never reuses a freed element
    ("pool_trim_keeps", "omcid_pool.c", "\t\tomcid_rows_free(c);\n\t\tp->nchunk--;\n", "\t\tbreak;\n", W8L),
    ("pool_take_no_reuse", "omcid_pool.c", "\t\tif (!omcid_pool_used(p, e)) {", "\t\tif (0) {", W8L),
    # W878: the store's eviction, keying and timeout; the misc classes on it
    ("tbl_evict_last", "omcid_table.c", "\tfor (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)\n\t\tif (copies[i].valid) {",
     "\tfor (u32 i = OMCID_TBL_COPY_NUM; i-- > 0 && !c;)\n\t\tif (copies[i].valid) {", W878),
    ("tbl_keyed_valid_only", "omcid_table.c",
     "\t\tif (copies[i].class_id == class_id && copies[i].instance == instance && copies[i].attr == attr)\n\t\t\tc = &copies[i];",
     "\t\tif (copies[i].valid && copies[i].class_id == class_id && copies[i].instance == instance && copies[i].attr == attr)\n"
     "\t\t\tc = &copies[i];", W878),
    ("tbl_expire_unarmed", "omcid_table.c", "copies[i].valid && copies[i].armed && now >= copies[i].expires",
     "copies[i].valid && now >= copies[i].expires", W878),
    ("tbl_evict_keeps_timer", "omcid_table.c", "\t\t\tc->armed = false;   /* evicted: its timeout removed */\n", "", W878),
    ("tbl_get_no_arm", "omcid_table.c", "\t\t\ttbl_arm(c);\n\t\t\tmask_rsp", "\t\t\tmask_rsp", W878),
    ("tbl_next_no_rearm", "omcid_table.c", "\t\t\tsrc = c->buf + off;\n\t\t\ttbl_arm(c);", "\t\t\tsrc = c->buf + off;\n\t\t\t(void)0;", W878),
    ("tbl_no_timeout", "omcid_table.c", "\tc->armed = tbl_now != NULL;", "\tc->armed = false;", W878),
    ("misc_get_no_table_arm", "omcid_me_misc.c",
     "\tif (req->content_len >= 2 && omci_tbl_get_attr(mib, me, get_be16(req->content)))\n\t\treturn omci_tbl_get(ctx, mib, me, req, rsp);\n",
     "", W878),
    # the MAC filter table's group word not readable: the Get reads the MODEL's R (omcid_attr_shown), so only the group's drift
    # from the model shows (GRP: a table attribute's R is compared too)
    ("misc_tbl_unreadable", "omcid_me_misc.c", ".readable = 1, .writable = 1, .name = \"MAC filter table\"",
     ".readable = 0, .writable = 1, .name = \"MAC filter table\"", GRP),
    ("bptd_no_need", "omcid_me_misc.c", ".ops = NULL, .need = bptd_need,", ".ops = NULL,", W878),
    ("ddml_no_need", "omcid_me_misc.c", ".ops = NULL, .need = ddml_need,", ".ops = NULL,", W8X),
    ("bptd_read_len_84", "omcid_api_misc.c", "OMCID_IOC_GPE_TABLE_ENTRY_READ, &e, 32u);",
     "OMCID_IOC_GPE_TABLE_ENTRY_READ, &e, (u32)sizeof e);", W878),
    ("misc_delete_drops_copies", "omcid_me_misc.c", "\t(void)ctx; (void)req;\n\treturn dp_delete_common(mib, me, rsp);",
     "\t(void)ctx; (void)req;\n\tomci_tbl_copy_reset();\n\treturn dp_delete_common(mib, me, rsp);", W878),
    # ---- W923: the ARC read through the stored bytes again (no getter: stock2's four FIO_LAN_PORT_CFG_GET missing)
    ("arc_reads_stored", "omcid_alarm.c", "\t\t\tif (ctx->mib) {\n", "\t\t\tif (0) {\n", W923),
    # the ARC interval not read (one whole-ME read instead of two)
    ("arc_interval_not_read", "omcid_alarm.c", "\t\t\t\tif (rc == 0)\n\t\t\t\t\trc = omcid_me_attr_get(ctx, ctx->mib, me, c->arci, &arci, 1);",
     "\t\t\t\tif (rc == 0)\n\t\t\t\t\t(void)attr_u8(me, c->arci, &arci);", W923),
    # the internal write without the class's update (the old store-and-announce)
    ("attr_write_no_update", "omcid_alarm.c", "\t\t} else if (omcid_me_update(ctx, mib, me, local, bit) != OMCI_MR_OK) {",
     "\t\t} else if (memcpy(me->data, local, OMCID_ME_DATA_MAX) == NULL) {", W923),
    # ... without the validate (Configuration ind 0x10 stored)
    ("attr_write_no_validate", "omcid_alarm.c", "\t\tif (exec & bit)\n\t\t\treturn -EACCES;", "\t\tif (0)\n\t\t\treturn -EACCES;", W923L),
    # ... comparing with the getter-refreshed ME (our refresh stores into the ME; stock2's getters fill the image)
    ("attr_write_no_restore", "omcid_alarm.c", "\t\tmemcpy(me->data, stored, sizeof stored);\n", "", W923I),
    # ---- W936: an unknown class answered "unknown instance" (5) instead of the OEM's "unknown ME" (4)
    ("persona_onu3g_unknown_inst", "omcid_dispatch.c", "return result_only(&r, OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);",
     "return result_only(&r, OMCI_MR_UNKNOWN_ME_INST, rsp, rsp_cap, &out_len);", O3),
    # ... a refusal that echoes an attribute mask (the OEM zeroes all 31 bytes after the result)
    ("persona_onu3g_refusal_mask", "omcid_dispatch.c", "\tomci_rsp_put_u8(rsp, result);\n",
     "\tomci_rsp_put_u8(rsp, result);\n\tomci_rsp_put_be16(rsp, 0x4000);\n", O3),
    # ---- W1010: the local settings' state (omcid_test_place.c t_place_local_state, t_place_r7_local) — vi_core.c's DISCARD back
    # over the LOCAL ME 171's untagged default, `placed` read from the decision instead of the handler, `carried` not testing the
    # ANI port's filter, and the 17th translation pair dropped silently
    ("local_untag_discard", "omcid_place.c", "\t\tfor (u32 d = 0; d < 3; d++)\n\t\t\trow_model(pl_defaults[d], 0);\n",
     "\t\tomcid_place_row_discard_untagged(row);\n\t\twant_row(7, id, row, \"untagged frames discarded\");\n\t\trow_model(row, 7);\n",
     "untagged row passes"),
    ("local_placed_decided", "omcid_place.c", "omcid_place_row_tvlan(&in->tr[i], row) && row_in_force(M.p171, row)) ||",
     "omcid_place_row_tvlan(&in->tr[i], row)) ||", "local:"),
    ("local_carried_any_port", "omcid_place.c", " || !s->ngem ||\n\t\t    !port_takes_v(s->me47, ov))", " || !s->ngem)", "local mutant:"),
    ("local_own_slot_is_olts", "omcid_place.c", " &&\n\t\t\t    !omcid_overlay_is_local((u16)(key / 65536u), (u16)(key % 65536u))) {", ") {",
     "local:"),
    # ---- TASKS #730 / #732 (W1147; omcid_test_place.c t_place_me78_undefined_modes, t_place_local_state): an ME 78 whose modes
    # G.988 does not define REALISED (the class's mode bounds gone: it then holds the router port's slot and the owner's choice is
    # refused — the Huawei OLTs' 15 / 15), the slot-held refusal coded as the ME 78 one, a judged state coded wrong, and the codes
    # missing from the Service Map document
    # (the mode bounds sit in TWO layers — stock2's value table, omcid_validate_tbl.c vd_at_78, and vtocd_validate's range_check
    # — so one layer alone is not load-bearing: dropping vtocd_validate's two range_checks SURVIVED, measured W1147, the table
    # still refuses 15 / 15; the mutant is the Create that skips validation)
    ("me78_create_unvalidated", "omcid_me_vlan.c",
     "\tr = create_validate(mib, me, rsp);\n\tif (r != OMCI_MR_OK)\n\t\treturn r;\n\tif (vtocd_update(",
     "\tr = OMCI_MR_OK;\n\tif (r != OMCI_MR_OK)\n\t\treturn r;\n\tif (vtocd_update(", "me78 undefined:"),
    ("reason_slot_as_me78", "omcid_place.c", "intent_why(in, OMCID_PL_R_LAN_SLOT_HELD,", "intent_why(in, OMCID_PL_R_OLT_ME78,",
     "me78 valid:"),
    ("reason_carried_code", "omcid_place.c", "st_why(st, OMCID_PL_R_IN_FORCE, \"in force; service bp:", "st_why(st, OMCID_PL_R_NOT_CARRIED, \"in force; service bp:", "local:"),
    ("reason_not_in_doc", "omcid_svc.c", "\tif (st->why[0] && st->reason)\n", "\tif (0)\n", "local:"),
    ("mgmt_reason_not_in_doc", "omcid_svc.c", "\t\tif (m->mgmt_st.why[0] && m->mgmt_st.reason)\n", "\t\tif (0)\n", "local"),
    # TASKS #740 (W1160) OMCID-FIX(tv choice): the owner's TV delivery — each half of the mechanism off in turn
    ("tv_hook_ignored", "omcid_me_mcast.c", "in->owner = !zte && omcid_place_mc_tags(", "in->owner = false && omcid_place_mc_tags(",
     "tv household:"),
    ("tv_strip_as_us_add", "omcid_api_mcast.c", "ctrl == OMCID_MC_US_STRIP ? mc_ds_tpl[0] :", "ctrl == OMCID_MC_US_STRIP ? mc_us_tpl[0] :",
     "MC ext-VLAN: US control 4"),
    ("tv_ds_replace_tci", "omcid_place.c", "\t\tds = 4;\n\t\tdtci = ", "\t\tds = 3;\n\t\tdtci = ", "tv household: VLAN 100"),
    ("tv_join_from_stream", "omcid_place.c", "\t\telse\n\t\t\te->J = plain_us(R);", "\t\telse\n\t\t\te->J = e->S;", "tv household:"),
    ("tv_pcp_kept_as_tci", "omcid_place.c", "\t} else if (J.pcp >= 0) {\n\t\tus = 2;", "\t} else if (J.pcp >= -1) {\n\t\tus = 2;", "tv 724:"),
    ("tv_undo_skipped", "omcid_place.c", "\t\tif (mi && mi->owner)\n\t\t\t(void)omci_mcast_msc_retag(ctx, mib, old_sub);",
     "\t\tif (0)\n\t\t\t(void)omci_mcast_msc_retag(ctx, mib, old_sub);", "tv household mutant"),
    ("tv_two_tags_taken", "omcid_place.c", "R.kind == TV_ONE ? (struct tv_tag){ TV_TWO, 0, -1 }",
     "R.kind == TV_ONE ? (struct tv_tag){ TV_ONE, g->us_tci & 0x0fffu, -1 }", "tv refused: joins with two tags"),
    ("tv_zte_unchecked", "omcid_place.c", "\tif (e->g.zte)\n\t\treturn tv_cannot(", "\tif (0)\n\t\treturn tv_cannot(", "tv refused: a ZTE"),
    ("tv_not_in_doc", "omcid_svc.c", "\tif (m->compiled && m->intent.has_mc) {", "\tif (0) {", "tv household: local.tv"),
    ("tv_plain_rows_ignored", "omcid_place.c", "\tif (k == TV_PLAIN_ROWS) {\n\t\ts32 v = t.kind", "\tif (0) {\n\t\ts32 v = t.kind",
     "tv plain:"),
    ("tv_plain_no_inverse", "omcid_place.c", "if (row_out((int)r, v) == (s32)S.vid)", "if (0)",
     "tv plain:"),
    # the DRY evaluation (tv.json choosable, TASKS #740 follow-up): the checks run only with a choice -> no choice, no verdict;
    # the document's ok inverted
    ("tv_dry_only_with_choice", "omcid_place.c", "\tbool ok = tv_check(&e);\n\tg_map.tv_join = OMCID_PL_VID_NULL;\n\tif (!in->has_mc)\n\t\treturn;",
     "\tbool ok;\n\tg_map.tv_join = OMCID_PL_VID_NULL;\n\tif (!in->has_mc)\n\t\treturn;\n\tok = tv_check(&e);", "tv dry:"),
    ("tv_dry_doc_inverted", "omcid_tv.c", "rb->boolean(rb->u, \"ok\", m->tv_can_ok);", "rb->boolean(rb->u, \"ok\", !m->tv_can_ok);",
     "tv dry: tv.json"),
    ("tv_cvid_unmapped", "omcid_mcc.c", "return tv_cvid.on && v == tv_cvid.from", "return 0 && v == tv_cvid.from", "tv cvid:"),
    # TASKS #842 OMCID-FIX(a non-router subscriber binds nothing): ONE owner of the LAN port's multicast pair — each half off in
    # turn (omcid_test_place.c t_mc_pair_owner: the recorded PT Inovação shape, a VEIP bridge's own subscriber with controls 0 / 0)
    ("mc_owner_unchecked", "omcid_me_mcast.c", "\tif (in->lan >= 0 && !omcid_place_lan_owner(ctx, me->instance)) {",
     "\tif (0 && in->lan >= 0 && !omcid_place_lan_owner(ctx, me->instance)) {", "mc owner:"),
    ("mc_teardown_any", "omcid_me_mcast.c", "\tif (!in->bound) {\n\t\tmsc_pkg_free(in);", "\tif (0) {\n\t\tmsc_pkg_free(in);",
     "mc owner: deleting the second bridge"),
    ("mc_owner_no_sync", "omcid_place.c", "\t\tomci_mcast_lan_owner_sync(ctx, mib);", "\t\t(void)mib;", "mc owner: after the compile"),
    ("mc_others_kept", "omcid_me_mcast.c", "\t\tmsc_unbind_others(ctx, mib, in->lan, me->instance);", "\t\t;", "mc owner:"),
    ("mc_judge_own_record", "omcid_place.c",
     "omci_api_mcast_ext_vlan_check(ctx, sub, (u16)mi->lan, mi->us_ctrl, mi->ds_ctrl) == 1;",
     "(omci_api_mcast_ext_vlan_check(ctx, sub, (u16)mi->lan, mi->us_ctrl, mi->ds_ctrl) == 1 || 1);",
     "mc owner: a pair the hardware lost"),
    # OMCID-FIX(exception meter create cleanup): a failed step after the meter's create deletes it (omcid_test_mcast.c t_mc_meter_fail)
    ("mc_meter_leak", "omcid_api_mcast.c", "\t\t(void)omci_api_meter_delete(ctx, (u8)idx);", "\t\t;", "meter fail:"),
    # TASKS #730 (2) (W1160) OMCID-FIX(me78 merge): one table for a router port the OLT runs with a real ME 78
    ("me78_merge_not_asked", "omcid_me_vlan.c", "bool want = omcid_place_me78_rows(", "bool want = false && omcid_place_me78_rows(",
     "me78 merge:"),
    ("me78_rows_not_taken_off", "omcid_me_vlan.c", "\tm78_unmerge(ctx, me->instance);\n\trc = drive ? omci_api_vlan_tagging",
     "\trc = drive ? omci_api_vlan_tagging", "me78 merge: after the OLT's Set"),
    ("me78_rows_over_its_own", "omcid_api_vlan.c", "\tfor (u32 i = b.num_valid_rules; i-- > 0;) {",
     "\tfor (u32 i = 0; i > 0; i--) {", "me78 merge: the US set ends"),
    ("me78_lan_enable_mode_only", "omcid_me_vlan.c", "ds_mode != 0 || nds, (u8)id, us_mode != 0 || nus,",
     "ds_mode != 0, (u8)id, us_mode != 0,", "local: the ME 78's modes"),
    ("me78_slot_holder_refused", "omcid_place.c", "key / 65536u == 78u &&\n\t\t\t    (t78 = olt_find",
     "key / 65536u == 77u &&\n\t\t\t    (t78 = olt_find", "me78 merge:"),
    # W1023 OMCID-FIX(host link kept): ME 11's teardown clears the host link's port again (stock2's) — every re-registration
    # and every stop takes the router's link down (W1022 20 / 53, W1020 O4)
    # W1035 (W1042 F1): the host link's GPE LAN-port row made invalid at the teardown again (W1023 kept that half): lct0's rx
    # froze at a stop and for a moment at every re-registration
    ("host_link_row_invalid_at_teardown", "omcid_api_uni.c",
     "\t\treturn omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);",
     "\t\treturn (void)omci_api_lan_port_valid_set(ctx, (u16)idx, 0), omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);",
     "host link kept:"),
    ("host_link_cleared_at_teardown", "omcid_api_uni.c",
     "\tif (port == host_port(ctx))\n\t\treturn omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);",
     "", "host link kept:"),
    # ---- W1035 (the r671 review W1030 F1-F6; omcid_test_place.c t_place_r6_one_port, t_place_r6_ids_follow_mapper,
    # t_place_overlay_refused, t_place_yield_family, t_place_local_id_unique, t_place_hwtc_rows, t_place_set_olt_view,
    # t_place_r4_absent_uni, t_svc_tick_max): R6's ME 84 list built from the OLT's alone, a LOCAL ME 171 per row, a key wanted
    # twice in one compile; a refused write / undo dropping what is in force; the yield taking one class of a LOCAL port's
    # family (or none for a Create of an id ours holds no instance of, or one for a class the OLT cannot create); a LOCAL id
    # handed to two roles or to another identity; the overlay's row through HWTC's REPLACE; an OLT Set on the effective image;
    # R4's candidate on a UNI point the module lacks; the compile with no upper bound
    ("w1035_r6_list_olt_only", "omcid_place.c", "\t\t\tif (g_want.e[i].attr == 1)\n\t\t\t\tmemcpy(list, g_want.e[i].val, 24);\n",
     "\t\t\tif (0)\n\t\t\t\tmemcpy(list, g_want.e[i].val, 24);\n", "w1035 r6:"),
    ("w1035_r6_local_per_row", "omcid_place.c", "\t\t\tfor (b = 0; b < M.nr6b && M.r6b[b] != ap->me; b++) {}\n",
     "\t\t\tb = M.nr6b;\n", "w1035 r6:"),
    ("w1035_want_twice", "omcid_place.c", "\tstruct omcid_ov *e = want_same(OMCID_OV_ATTR, cls, inst, attr, NULL);\n",
     "\tstruct omcid_ov *e = NULL;\n", "w1035 r6:"),
    ("w1035_refused_drops", "omcid_overlay.c", "\t\t\t\t\tif (mm && !in_settle(mib, mm, gwas[g]))\n", "\t\t\t\t\tif (mm)\n",
     "w1035 refused"),
    ("w1035_undo_refused_drops", "omcid_overlay.c",
     "\t\t\t\tif (in_settle(mib, &g_in[i], g_in[i].applied))\n\t\t\t\t\tcontinue;   /* still ours: in force until a later undo is not refused */\n",
     "", "w1035 refused undo"),
    ("w1035_yield_one_class", "omcid_overlay.c",
     "\t\tif (g_in[i].w.op == OMCID_OV_LOCAL && g_in[i].w.inst == inst && ov_family(g_in[i].w.cls) == fam &&\n",
     "\t\tif (g_in[i].w.op == OMCID_OV_LOCAL && g_in[i].w.inst == inst && g_in[i].w.cls == cls &&\n", "w1035 yield"),
    ("w1035_family_no_84", "omcid_overlay.c", "\treturn cls == 48 || cls == 49 || cls == 50 || cls == 79 || cls == 84 ? 47 : cls;",
     "\treturn cls == 48 || cls == 49 || cls == 50 || cls == 79 ? 47 : cls;", "w1035 yield"),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("w1035_yield_needs_me", "omcid_dispatch.c",
     "if (me != &transient && omcid_overlay_is_local(em.class_id, em.instance)) {",
     "if (me && me != &transient && omcid_overlay_is_local(em.class_id, em.instance)) {", "w1035 yield"),
    ("w1035_yield_uncreatable", "omcid_dispatch.c", "\t\t\tif (m.action == OMCI_ACT_CREATE && cls->actions[OMCI_ACT_CREATE]) {",
     "\t\t\tif (m.action == OMCI_ACT_CREATE) {", "w1035 yield"),
    ("w1035_local_id_claimed", "omcid_place.c", " && !id_claimed(cls, (u16)id))\n\t\t\treturn (u16)id;", ")\n\t\t\treturn (u16)id;",
     "w1035 ids"),
    ("w1035_local_id_any_identity", "omcid_place.c", "e->cls == cls && e->ident == ident && !id_claimed(cls, e->inst))",
     "e->cls == cls && !id_claimed(cls, e->inst))", "w1035 ids"),
    ("w1035_hwtc_ours_replace", "omcid_me_vlan.c", "\tif (vendor == EV_HWTC && omcid_overlay_rows_mode() == OMCID_OV_ROWS_OLT) {",
     "\tif (vendor == EV_HWTC) {", "w1035 hwtc"),
    ("w1035_set_effective", "omcid_dispatch.c", "\t\t\t    omcid_overlay_set_begin(me, get_be16(m.content));", "\t\t\t    false;",
     "w1035 set"),
    ("w1035_r4_any_uni", "omcid_place.c", "\t\treturn p && r2_candidate(p);\n\t}\n\treturn false;\n}",
     "\t\treturn p && uni_side(p->tp);\n\t}\n\treturn false;\n}", "w1035 r4"),
    ("w1035_tick_no_max", "omcid_svc.c", " && (u32)(now_ms - g_write_since) < SVC_READS_MS))", "))", "w1035 tick"),
    # ---- TASKS #696 (W1089): the router point from the OLT's plan (omcid_test_place.c t_place_plan_point, t_place_plan_owner,
    # t_place_route, t_place_route_then_own, t_place_plan_held): the template's order instead of the services; R5 never routing a
    # point the module lacks; every port at P owning the LAN after a compile; the chosen port's update not re-run; its hook gone;
    # our LOCAL ME 171 not yielding the slot to the OLT's own; the hysteresis off; the copy without the OLT's rows; a write kept
    # by the default policy not asking for a compile
    ("plan_template_order", "omcid_place.c", "\tif (a->svc != b->svc)\n\t\treturn a->svc > b->svc;\n", "", "plan:"),
    ("plan_presence_first", "omcid_place.c", "\tif (a->svc != b->svc)\n\t\treturn a->svc > b->svc;\n\tif (a->kind != b->kind)",
     "\tif ((a->kind != PK_ROUTE) != (b->kind != PK_ROUTE))\n\t\treturn a->kind != PK_ROUTE;\n\tif (a->svc != b->svc)\n"
     "\t\treturn a->svc > b->svc;\n\tif (a->kind != b->kind)", "two points:"),
    # W1334 part K1 (R5 restated, omcid_test_place.c t_place_k1_*) + part KF (THE JUDGE, t_place_kf_forms / _unsure): the old
    # fallback for any slot the OLT holds; the judge skipped; the holder's own rows left out of the judged table (a wildcard
    # placed); behind a ME 78's own rules, a frame a default row decides accepted; each class of frame left out of the walk —
    # priorities, the untagged frames, double-tagged frames, the OLT's frames (downstream); a holder rule taking a frame with
    # P's own result accepted; two walks that cannot follow a frame by different rules called "the same" (D3); the OLT shown
    # the overlaid rows of its ME 171
    ("plan_route_over_olt_slot", "omcid_place.c", "\tif (*key >> 16 == 171 && (h = olt_find(M.mib, 171, (u16)*key)) != NULL) {",
     "\tif (0 && *key >> 16 == 171 && (h = olt_find(M.mib, 171, (u16)*key)) != NULL) {", "k1 over:"),
    ("plan_route_walk_skipped", "omcid_place.c", "\t\treturn ro_judge(&pc, &po, how, bad) ? RO_REFUSED : RO_OVER;",
     "\t\treturn RO_OVER;", "k1 wild:"),
    ("plan_route_wild_placed", "omcid_me_vlan.c", "\tif (in) {\n\t\t/* the OLT's rows in their places",
     "\tif (0) {\n\t\t/* the OLT's rows in their places", "k1 wild:"),
    ("plan_route_m78_default_ok", "omcid_place.c", "\tif (how == RJ_TAIL && (!b.hit || b.hit[EVA_DEF]))",
     "\tif (0 && how == RJ_TAIL && (!b.hit || b.hit[EVA_DEF]))", "k1 me78 refused"),
    ("plan_judge_no_prio", "omcid_place.c", "static void ro_addp(struct ro_vals *s, u8 x)\n{\n",
     "static void ro_addp(struct ro_vals *s, u8 x)\n{\n\tif (s)\n\t\treturn;\n", "kf forms prio"),
    ("plan_judge_no_untagged", "omcid_place.c", "k++, nt = k == 1 ? 0 : 2)", "k++, nt = k == 1 ? 1 : 2)", "kf forms untagged"),
    ("plan_judge_no_double", "omcid_place.c", "for (u8 nt = 1, k = 0; k < 3; k++", "for (u8 nt = 1, k = 0; k < 2; k++",
     "kf forms double"),
    ("plan_judge_upstream_only", "omcid_place.c", "\tfor (u8 ds = 0; ds < 2; ds++) {\n\t\tconst u8 (*ac)[EVA_SIZE]",
     "\tfor (u8 ds = 0; ds < 1; ds++) {\n\t\tconst u8 (*ac)[EVA_SIZE]", "kf forms downstream"),
    ("plan_judge_holder_rule_ok", "omcid_place.c", "\tif (how == RJ_HOLDER && b.hit && !ro_has(ao, nao, b.hit))",
     "\tif (0 && how == RJ_HOLDER && b.hit && !ro_has(ao, nao, b.hit))", "kf forms own rule"),
    ("plan_judge_unsure_same", "omcid_place.c",
     "return a->k == b->k && a->hit && b->hit && !memcmp(a->hit, b->hit, EVA_SIZE) ? RB_NONE : RB_UNSURE;",
     "return a->k == b->k ? RB_NONE : RB_UNSURE;", "kf unsure:"),
    ("plan_route_olt_sees_overlay", "omcid_me_vlan.c", "\t\t\tmemcpy(rows[n], r->ours ? r->olt : r->data, 16);",
     "\t\t\tmemcpy(rows[n], r->data, 16);", "k1 over:"),
    # W1334 part K2 (omcid_test_place.c t_place_k2_*): a UNI-side port that is not the LAN owner still taking the LAN's
    # flooding slot; the owner leaving another bridge's LAN slot in place; the other-bridge reasons not given (the old no_router_point /
    # needs_uni); a VLAN the router's bridge does not take counted as its twin
    ("plan_nonowner_bound", "omcid_api_bridge.c", "\tif (owner) {\n\t\tif (lan < OMCID_GPE_MAX_UNI)",
     "\tif (1) {\n\t\tif (lan < OMCID_GPE_MAX_UNI)", "k2 silent:"),
    ("plan_lan_slot_kept", "omcid_api_bridge.c", "\t\t\tlan_slot_take(ctx, (u8)lan, bridge_idx);", "\t\t\t;", "k2 silent:"),
    ("plan_reason_no_router_point", "omcid_place.c", "\t\t\telse if (p && M.has_lan && s->bridge != M.lan_bridge)",
     "\t\t\telse if (0 && p && M.has_lan && s->bridge != M.lan_bridge)", "k2 reasons:"),
    ("plan_twin_any", "omcid_place.c", "\t\tif (!t)\n\t\t\treturn 0;\n\t\tif (!first)", "\t\tif (!t)\n\t\t\tcontinue;\n\t\tif (!first)",
     "k2 other:"),
    ("plan_never_route", "omcid_place.c", "\tif (best && !best->svc && best->kind == PK_ROUTE)\n",
     "\tif (best && best->kind == PK_ROUTE)\n", "route:"),
    ("plan_owner_any_at_p", "omcid_place.c", "\tif (g_dec.valid && g_dec.gen == mib->gen && g_dec.has_owner)\n\t\treturn bp_inst",
     "\tif (0)\n\t\treturn bp_inst", "owner:"),
    ("plan_no_refresh", "omcid_place.c", "\tif (M.has_lan && M.lan_rule == 1 && (!g_bound.any", "\tif (0 && M.has_lan && M.lan_rule == 1 && (!g_bound.any",
     "owner:"),
    ("plan_bound_hook_gone", "omcid_api_bridge.c", "\t\tomcid_place_lan_bound(ctx, bp_me_id);", "\t\t;", "owner:"),
    ("plan_no_slot_yield", "omcid_place.c", "\t\tomcid_overlay_yield(ctx, mib, 171, (u16)key);\n}", "\t\t;\n}", "then-own:"),
    ("plan_no_hysteresis", "omcid_place.c", "if (ok && (g_dec.traffic || bridge_traffic(prev->bridge))) {", "if (ok && 0) {", "held:"),
    # W1334 part KF (D1, omcid_test_place.c t_place_kf_hyst): a routed choice laid over another point's holder held by traffic
    # (K1's hold: whenever route_how does not refuse) -> the window's UNI-1 kept, VLAN 400 lost
    ("plan_hold_over_holder", "omcid_place.c", "\t\t\tok = ro == RO_COPY;",
     "\t\t\tok = ro != RO_REFUSED;", "kf hyst"),
    ("plan_route_no_rows", "omcid_place.c", "\t\t\twant_row(5, id, route_own[i], note);", "\t\t\t;", "route:"),
    # W1334 part KF2 (omcid_test_place.c t_place_kf2_model, the second reader's KF-b): over a holder the map's model of P's rows
    # is the routed point's own rows. K1's model (the holder's rows under them) restored -> phantom pairs (router 700 -> 500 and
    # back, a holder row the table never runs); plan.olt from the holder's rows -> pairs the VEIP's own rows do not carry
    ("plan_route_model_holder", "omcid_place.c",
     "\trows_created(NULL, 0);\n\tif (h) {\n\t\tM.has_p171 = true;\n\t\tM.p171 = id;\n\t\tM.p171_local = false;\n\t} else if (id) {",
     "\trows_created(NULL, 0);\n\tif (h) {\n\t\tM.nrow = 0;\n\t\tfor (u32 i = 0; i < nh; i++)\n\t\t\trow_model(hold[i], 0);\n"
     "\t\tM.has_p171 = true;\n\t\tM.p171 = id;\n\t\tM.p171_local = false;\n\t} else if (id) {", "kf2 model"),
    # W1334 part KF2: the judge's bound (RO_FRAMES) raised back to 60,000 -> the over-bound holder row is walked and refused
    # naming its frame instead of before any walk (omcid_test_place.c t_place_kf2_bound)
    ("plan_judge_bound_raised", "omcid_place.c", "#define RO_FRAMES 2100u\n", "#define RO_FRAMES 60000u\n", "kf2 bound"),
    ("plan_route_olt_from_holder", "omcid_place.c", "\t\trows_created((const u8 (*)[16])route_own, route_n);",
     "\t\tif (h)\n\t\t\trows_created((const u8 (*)[16])hold, nh);\n\t\telse\n\t\t\trows_created((const u8 (*)[16])route_own, route_n);",
     "kf2 model"),
    # W1090 (TASKS #692 / #693 / #700): R8 (the OLT's service VLANs pass to the router as they are), the service-level check,
    # the multicast rule shared with the core, the per-service decision codes
    ("hgu_no_pass", "omcid_place.c", "\tif (!M.has_lan || !M.has_p171)\n\t\treturn;   /* no VLAN operation at P: frames cross",
     "\tif (1)\n\t\treturn;   /* no VLAN operation at P: frames cross", "hgu cu"),
    ("hgu_pass_dup", "omcid_place.c", "if (o == (s32)v[k] || r6_takers(v[k]) > 1 || o >= 0)", "if (o == (s32)v[k] || o >= 0)",
     "g7 mutant"),
    ("hgu_any_no_pass", "omcid_place.c", "r < 0 || row_out(r, 4095) != PL_OUT_DISCARD)", "r < 0 || 1)", "hgu ctc"),
    ("hgu_decision_flat", "omcid_place.c", "\t\t\ts->decision = tr ? \"translated\" : \"passed\";", "\t\t\ts->decision = \"passed\";",
     "hgu ctc"),
    # W1131 (R9 reports the OLT's handling, never chooses a VLAN): the owner's PVID ignored -> the map calls the OLT's rule in
    # force; a LOCAL ME 171 made with no setting of the owner's (the r677 regression's shape: a VLAN operation the OLT never asked)
    ("r9_owner_ignored", "omcid_place.c", "\tif (in->has_untag) {\n\t\tu->source = OMCID_PL_UT_OWNER;",
     "\tif (0) {\n\t\tu->source = OMCID_PL_UT_OWNER;", "r9 delivery uvlan"),
    ("r9_local_ev_always", "omcid_place.c", "\tif (!in->has_untag && !in->n_tr)\n\t\treturn;\n\tif (!M.has_p171) {",
     "\tif (!M.has_p171) {", "r9 delivery olt"),
    ("untag_answer_any_mac", "omcid_untag.c", "\tif (!mac_known(f->client) && !mac_known(f->dst))\n\t\treturn;\n", "", "check:"),
    ("untag_exc_never", "omcid_untag.c", "\tif (ctx && want != U.exc && ", "\tif (0 && ctx && want != U.exc && ", "check:"),
    ("untag_stop_noop", "omcid_untag.c", "\trc = exc_set(ctx, false);\n\tif (rc == 0)\n\t\tU.exc = false;",
     "\trc = 0;\n\tif (rc == 0)\n\t\tU.exc = false;", "check:"),
    ("untag_parse_unbounded", "omcid_untag.c", "if (b + 240 > end || b[236] != 99", "if (b[236] != 99", "untag:"),
    # W1112 (TASKS #692 safety): the observer's precondition — rows COPY to 176..183, the bound LAN profile, the GEM profile,
    # read again right before the write; the check's `unavailable` (never no_request); untagged.why before a bridge (W1108 F2)
    ("untag_snoop_ignored", "omcid_untag.c", "!= 0 || q[2] != 1u ||", "!= 0 ||", "unavailable:"),
    ("untag_queue_ignored", "omcid_untag.c", "q[1] < OMCID_UT_EXC_QUEUE_LO || q[1] > OMCID_UT_EXC_QUEUE_HI)",
     "q[1] > 0xffu)", "unavailable:"),
    ("untag_gem_unchecked", "omcid_untag.c", "a.ds_exception_profile != OMCID_UT_GEM_PROFILE)", "0)", "unavailable:"),
    ("untag_lan_profile_fixed", "omcid_untag.c", "OMCID_LAN_EXC_NO_PORT, U.lan_prof, set,", "OMCID_LAN_EXC_NO_PORT, 0, set,",
     "observer ok:"),
    ("untag_no_reread", "omcid_untag.c", "\t\tif (want && !obs_ready(ctx))\n", "\t\tif (0)\n", "unavailable:"),
    ("untag_unavail_no_request", "omcid_untag.c", "\t\ts->check = OMCID_UT_C_UNAVAILABLE;", "\t\ts->check = OMCID_UT_C_NO_REQUEST;",
     "unavailable:"),
    ("svc_untag_why_null", "omcid_place.c", "\t\tsnprintf(g_map.ut.why, sizeof g_map.ut.why, \"%s\", M.has_p ?",
     "\t\tif (0) snprintf(g_map.ut.why, sizeof g_map.ut.why, \"%s\", M.has_p ?", "pre-bridge:"),
    ("check_never_armed", "omcid_svc.c", "\telse if (router_side_differs(&prev, &g_intent))", "\telse if (0)", "check:"),
    # W1440 TI: the check is armed at the start too (the old row's opposite: it asserted the start armed nothing)
    ("check_not_armed_at_start", "omcid_svc.c", "\tif (!g_started)\n\t\tcheck_arm(now, SVC_ARM_START);",
     "\tif (0)\n\t\tcheck_arm(now, SVC_ARM_START);", "check:"),
    ("rf_never", "omcid_place.c", "\tsvc_stored();\n\tsvc_video();\n", "\tsvc_stored();\n", "rf:"),
    ("rf_locked_counts", "omcid_place.c", "\t\tif (admin != 1)   /* (1 = locked", "\t\tif (admin != 99)   /* (1 = locked", "rf:"),
    ("rf_first_write_stands", "omcid_accept.c", "\t\t\t\t\t\t*admin = e->raw[k].v[0];",
     "\t\t\t\t\t\t{ *admin = e->raw[k].v[0]; break; }", "rf:"),
    # W1334 part V2: R8's EXIT RULE — every VLAN a unicast service of the router's bridge carries leaves at the router's port (the
    # IP-host arm of TASKS #717 / W1123 and part V1's owner admission are its cases): ONE set (exit_read), ONE placement
    # (place_admit), held back (the owner's mgmt_vlan, an IP host the OLT addressed) and lifted by the owner's entry, cannot be
    # done (two takers, a filter not by the VID alone, 12 listed — never a partial entry, a conflict), undone when its cause
    # leaves, the map's decision `admitted` and its reasons; defect A (the shared IP host reported), defect B, the purpose never
    # guessed, the delivery member: omcid_test_place.c t_place_host*, t_place_exit*
    ("exit_never", "omcid_place.c", "\t\texit_read(in);                    /* R8, the exit rule", "\t\tM.nadm = 0;   /* R8, the exit rule",
     "host:"),
    ("exit_never_placed", "omcid_place.c", "\t\tplace_admit();                    /* ... placed", "\t\t;   /* ... placed", "host:"),
    ("exit_by_who", "omcid_place.c", "\t\t\t/* clause 4: cannot be done with one port", "\t\t\tif (!h)\n\t\t\t\te->kept = HK_BRIDGE;\n\t\t\t/* clause 4: cannot be done with one port",
     "host: bp 0x0002"),
    ("exit_no_mgmt_hold", "omcid_place.c", "? HK_OFF : v[j] == in->mgmt_vid ? HK_MGMT :", "? HK_OFF : 0 ? HK_MGMT :", "host mgmt"),
    ("exit_no_addr_hold", "omcid_place.c", "hm && (hm->flags & OMCI_ME_F_OLT_ADDR) ? HK_ADDR :", "0 ? HK_ADDR :", "host addr"),
    ("host_addr_never_flagged", "omcid_me_uni.c", "\t\tif (omcid_iph_addressed(nd))\n\t\t\tme->flags |= OMCI_ME_F_OLT_ADDR;",
     "\t\tif (omcid_iph_addressed(nd))\n\t\t\t;", "host addr"),
    ("host_addr_sticky", "omcid_me_uni.c", "\t\t\tme->flags &= ~OMCI_ME_F_OLT_ADDR;\n\t}\n\tif (!iph_ifname(mib, me))",
     "\t\t\t;\n\t}\n\tif (!iph_ifname(mib, me))", "host addr"),
    # r684 RV2 (the review's LATER-4): ME 347 the OLT addressed itself held back as ME 134 — never flagged (the one held-back
    # class the exit rule missed), never cleared, the Service Map's address read with ME 134's DHCP bit
    ("host6_addr_never_flagged", "omcid_me_uni.c", "\t\tif (omcid_ip6h_addressed(nd))\n\t\t\tme->flags |= OMCI_ME_F_OLT_ADDR;",
     "\t\tif (omcid_ip6h_addressed(nd))\n\t\t\t;", "host6 addr"),
    ("host6_addr_sticky", "omcid_me_uni.c", "\t\t\tme->flags &= ~OMCI_ME_F_OLT_ADDR;\n\t}\n\tif ((mask & 0xaf08u) == 0)",
     "\t\t\t;\n\t}\n\tif ((mask & 0xaf08u) == 0)", "host6 addr"),
    ("host6_address_v4_bit", "omcid_place.c", "(b[0] & (s->host.cls == 134 ? 1u : 6u))", "(b[0] & 1u)", "host6 addr"),
    ("exit_owner_no_lift", "omcid_place.c", "\t\t\tif (e->kept != HK_PASS && owner_names(in, v[j])) {", "\t\t\tif (0) {",
     "exit mgmt lifted"),
    ("exit_replaced_lifts", "omcid_place.c", "\t\t\tlater = omcid_place_row_tvlan(&in->tr[j], rj) && !memcmp(rj, row, 8);",
     "\t\t\tlater = false;", "exit replaced"),
    ("exit_two_takers", "omcid_place.c", "e->kept = takers > 1 ? HK_DUP :", "e->kept = 0 ? HK_DUP :", "exit dup"),
    ("exit_tci_list", "omcid_place.c", "&& !(fl & 0xc0u) && mask == 0x0fffu;", "&& !(fl & 0xc0u);", "host filter"),
    # (the bound itself: a list past 12 would write past the 24-byte attribute — the mutant is the SILENT partial the bound
    # exists to prevent: the VLAN left out, the service not told)
    ("exit_full_silent", "omcid_place.c", "\t\t\th->kept = HK_FULL;\n\t\t\tcontinue;", "\t\t\tcontinue;", "exit full"),
    ("exit_not_undone", "omcid_overlay.c", "\t\t\tif (named)\n\t\t\t\tcontinue;\n\t\t\trc = undo(ctx, mib, &g_in[i]);",
     "\t\t\tif (named || op == OMCID_OV_ATTR)\n\t\t\t\tcontinue;\n\t\t\trc = undo(ctx, mib, &g_in[i]);", "exit olt"),
    ("exit_conflict_silent", "omcid_place.c", "\t\tif (adm_words(M.adm[i].vid))\n\t\t\tconflict(8,", "\t\tif (0)\n\t\t\tconflict(8,",
     "host dup"),
    ("exit_rule_owner", "omcid_place.c", "\t\tif (h->owner)\n\t\t\trule = 7;", "\t\tif (0)\n\t\t\trule = 7;", "exit mgmt lifted"),
    ("exit_undecided", "omcid_place.c", "\t\t} else if (exit_by) {\n\t\t\ts->decision = \"admitted\";",
     "\t\t} else if (0) {\n\t\t\ts->decision = \"admitted\";", "host: bp 0x0003"),
    ("exit_reason_mgmt", "omcid_place.c", "\t\t\telse if (kept == HK_MGMT)\n", "\t\t\telse if (0)\n", "exit mgmt"),
    ("exit_reason_filter", "omcid_place.c", "\t\t\telse if (kept == HK_FILTER || kept == HK_FULL)\n", "\t\t\telse if (0)\n", "exit ops"),
    ("exit_reason_dup", "omcid_place.c", "\t\t\telse if (kept == HK_DUP)\n", "\t\t\telse if (0)\n", "exit dup"),
    ("exit_named_internet", "omcid_place.c", "if (yes && !host && !exit_by && !strcmp(s->role, \"unicast\")",
     "if (yes && !host && !strcmp(s->role, \"unicast\")", "host: bp 0x0001"),
    ("host_shared_unseen", "omcid_place.c", "\t\t\tif (M.adm[i].port && (M.adm[i].ani == p->me || port_takes(p->me, M.adm[i].vid))) {",
     "\t\t\tif (0) {", "host:"),
    ("host_dup_one_said", "omcid_place.c", "\t\t\tif (M.adm[i].port && (M.adm[i].ani == p->me || port_takes(p->me, M.adm[i].vid))) {",
     "\t\t\tif (M.adm[i].port && M.adm[i].ani == p->me) {", "host dup"),
    ("host_other_bridge_unseen", "omcid_place.c", "\t\t\tif (q->tp == 4 && !h)\n\t\t\t\th = q;", "\t\t\t;", "host bridge"),
    ("host_purpose_guessed", "omcid_place.c", "\t\t} else if (host && s->host.sip) {", "\t\t} else if (host) {", "host:"),
    ("host_named_internet", "omcid_place.c", "if (yes && !host && !exit_by && !strcmp(s->role, \"unicast\")",
     "if (yes && !exit_by && !strcmp(s->role, \"unicast\")",
     "host owner"),
    ("host_sip_store_unread", "omcid_place.c", "|| omcid_accept_class_held(150) ||", "||", "host sip"),
    # an owner's entry the router's port refuses is NOT in force (part V1's verdict, now read off the one set); a VLAN no service
    # carries says so first
    ("own_refused_in_force", "omcid_place.c",
     "\t\tif (on && !judge_carried(st, olt_side(&in->tr[i]), M.has_m78 ? M.m78 : M.p171))\n\t\t\ton = false;",
     "\t\tif (on)\n\t\t\t(void)judge_carried(st, olt_side(&in->tr[i]), M.has_m78 ? M.m78 : M.p171);", "exit full"),
    ("own_carried_after_filter", "omcid_place.c", "\tif (!by && !behind && g_map.nsvc < OMCID_PL_SVC_MAX) {",
     "\tif (0) {", "exit none"),
    ("host_defect_b", "omcid_place.c", " || !port_takes(p->me, (u16)ov) || !port_takes(M.lan_me, (u16)ov)) {",
     " || !port_takes(p->me, (u16)ov)) {", "defect b"),
    # OMCID-FIX(bridge port row keeps other programming) (W1334 part V2, the coordinator's hazard; part K, the V2 hand-over's
    # inference): a later ME 47 update keeps every field of the row its update does not write — the VLAN filter its ME 84 wrote
    # (t_place_bp_filter_kept), the IP host's DA filter and ME 79's egress mask (t_iphost_filter_kept) — and clears the ones it
    # owns; a port's first update is stock2's stream (no read)
    ("bp_filter_wiped", "omcid_api_bridge.c", "\t(void)bridge_port_add(ctx, bp, bridge_idx, keep ? &old : NULL);",
     "\t(void)bridge_port_add(ctx, bp, bridge_idx, NULL);", "bp filter"),
    ("bp_filter_mac_wiped", "omcid_api_bridge.c", "\t(void)bridge_port_add(ctx, bp, bridge_idx, keep ? &old : NULL);",
     "\t(void)bridge_port_add(ctx, bp, bridge_idx, NULL);", "iphost kept"),
    ("bp_filter_owned_kept", "omcid_api_bridge.c", "\t\te = *keep;\n\t\tbp_update_owned(&e);", "\t\te = *keep;", "iphost kept"),
    ("bp_filter_read_at_create", "omcid_api_bridge.c", "\tkeep = existed && bp_read(ctx, bp, &old) == OMCI_API_SUCCESS",
     "\tkeep = bp_read(ctx, bp, &old) == OMCI_API_SUCCESS", "47 Create"),
    # r684 RV2 (the review's LATER-2): who owns a field clears it — the ME 84 Delete leaving its untagged-drop pair (stock2's
    # destroy: the enables only), or its filter indexes, in the row the ME 47 update now keeps (t_place_bp_filter84_gone)
    ("bp84_gone_drop_kept", "omcid_api_vlan.c",
     "\t\tgte_set(&e, BP_INGRESS_UNTAGGED_DROP, 0);\n\t\tgte_set(&e, BP_EGRESS_UNTAGGED_DROP, 0);\n", "", "bp filter gone"),
    ("bp84_gone_index_kept", "omcid_api_vlan.c",
     "\t\tgte_set(&e, BP_TAGGING_FILTER_INGRESS, 0);\n\t\tgte_set(&e, BP_TAGGING_FILTER_EGRESS, 0);\n", "", "bp filter gone"),
    # (W1187: `by` is the walked delivery's — an owner's setting for the service's VLAN in force and giving that form)
    ("host_delivery_by", "omcid_place.c", "\t\t\ts->d_by = mine && form_is(rx, own, 1) ? \"owner\" : \"engine\";",
     "\t\t\ts->d_by = \"engine\";", "host owner"),
    ("host_delivery_vlan", "omcid_place.c",
     "\t\t\ts->d_choice = rx == PL_OUT_UNTAGGED ? \"untagged\" : rx == s->d_olt_vid ? \"tagged\" : \"vlan\";",
     "\t\t\ts->d_choice = rx == PL_OUT_UNTAGGED ? \"untagged\" : \"tagged\";", "host owner"),
    # (W1187: the pairs' reading stays for a service with no single operator VLAN — the household TV's multicast flow)
    ("pairs_delivery_vlan", "omcid_place.c", "\t\t\t\ts->d_choice = a[k].olt_vid == s->r_vid ? \"tagged\" : \"vlan\";",
     "\t\t\t\ts->d_choice = \"tagged\";", "tv household"),
    ("mc_rule_split", "omcid_place.c", "\t\ts->delivered = \"yes\";\n\t\tif (p->own)   /* TV281:",
     "\t\ts->delivered = \"no\";\n\t\tif (p->own)   /* TV281:", "g1 (TASKS #693)"),
    ("plan_local_read_by_olt", "omcid_dispatch.c", "\t\t\t} else {\n\t\t\t\tme = NULL;\n\t\t\t}", "\t\t\t} else {\n\t\t\t\t;\n\t\t\t}",
     "route: the OLT's Get of our port"),
    ("plan_stored_write_silent", "omcid_dispatch.c",
     "omcid_accept_serve(ctx, mib, &em, &r)) {\n\t\tomcid_svc_olt_frame(m.class_id, m.action);",
     "omcid_accept_serve(ctx, mib, &em, &r)) {\n\t\t;",
     "route:"),
    # W1035 OMCID-FIX(lct punt kept): ME 83's teardown clears lct0's management punt again (stock2's locked update) — every
    # stop, crash-loop exit and in-process MIB rebuild cut local management (W1028 F1)
    ("lct_punt_cleared_at_teardown", "omcid_me_lct.c",
     "\treturn omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT, me_id);",
     "\trc = omci_api_pptp_lct_uni_update(ctx, me_id, 1);\n\tif (rc != 0)\n\t\treturn rc;\n"
     "\treturn omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT, me_id);", "lct punt kept"),
    # W1035: THE LCT device rule (gpon_keys.c gk_lct_device — omcid's -g and config_onu's LAN_PORT filter): the legacy ifname
    # not read (W906's .device only), an empty device falling through to ifname, an ifname list taken whole, netifd's own
    # answer not asked. N4: since N3 the rule's body is src/common/omng_mac_home.h omng_netdev_rule (gk_lct_device calls it) —
    # a header this harness recompiles only into the omcid sources that include it, not into gpon_keys.c — so each mutant is
    # made at gk_lct_device's call, with the same effect on the rule's inputs
    ("lct_rule_no_ifname", "../common/gpon_keys.c", "\tomng_netdev_rule(out, cap, netifd_dev, device, ifname);",
     "\tomng_netdev_rule(out, cap, netifd_dev, device, NULL);", "cfg lct:"),
    ("lct_rule_empty_device_falls_through", "../common/gpon_keys.c", "\tomng_netdev_rule(out, cap, netifd_dev, device, ifname);",
     "\tomng_netdev_rule(out, cap, netifd_dev, device && device[0] ? device : NULL, ifname);", "cfg lct:"),
    ("lct_rule_ifname_whole", "../common/gpon_keys.c", "\tomng_netdev_rule(out, cap, netifd_dev, device, ifname);",
     "\tomng_netdev_rule(out, cap, netifd_dev, device ? device : ifname, NULL);", "cfg lct:"),
    ("lct_rule_no_netifd", "omcid_config.c", "\t\t    io->lct_netifd(io->user, nd, sizeof nd) != 0)\n", "\t\t    1)\n", "cfg lct:"),
    ("local_17th_silent", "../common/omng_intent.c", "\t\t\t\trefused(out, \"tvlan\", grp, \"more than 16 pairs: this pair and every later one are not used\");\n",
     "", "local:"),
    # TASKS #687 (W1064): the persona mechanism and the FGW6 persona (omcid_persona.h; omcid_test_persona.c) — each rule of
    # the OEM's answers off, one at a time (make test-omcid-persona-mutants)
    ("persona_equip_not_matched", "omcid_persona.c",
     "str_eq(v, id->vendor) && !strncmp(e, id->equip, strlen(id->equip))", "str_eq(v, id->vendor)", PE),
    # W1297: classes from the OEM's tables (omcid_test_pm.c t_persona_w1297_pm) — the validity rule blind to `absent`, the OLT-release
    # entry never re-pointed, `when` always holding, a PM attribute's source not read
    ("persona_w1297_absent_valid", "omcid_mib.c", "\tif (lc && (lc->absent & omci_attr_bit(n)))\n\t\treturn false;\n", "", W1297),
    ("persona_w1297_no_repoint", "omcid_dispatch.c", "\tif (olt && omcid_persona_variants(m.class_id)) {", "\tif (0) {", W1297),
    ("persona_w1297_when_always", "omcid_persona.c", "\treturn omcid_olt_cond_holds(lc->when, &row);",
     "\t(void)row;\n\treturn true;", W1297),
    ("persona_w1297_no_source", "omcid_me_pm.c", "\tif (!lc || !lc->pm)\n\t\treturn 0;\n", "\tif (1)\n\t\treturn 0;\n", W1297),
    # W1299: a re-point outliving the MIB reset (F2), a `replaces` class read through the other class's model row (F3), the
    # mode's `known` false ignored (F8)
    ("persona_w1299_rebuild_keeps_repoint", "omcid_mib.c", "\t\t\t\tif (b)\n\t\t\t\t\tm->classes[i].cls = b;",
     "\t\t\t\tif (0)\n\t\t\t\t\tm->classes[i].cls = b;", W1299),
    ("persona_w1299_replaces_model_row", "omcid_mib.c", "\tif (!cls || (lib && !lib->added))   /* persona-mutant:derived_model */",
     "\tif (!cls)", W1299),
    ("persona_w1299_mode_ignored", "omcid_persona.c", "\treturn !(lc && lc->unknown);", "\treturn true;", W1299),
    # W1303: ME 441 the persona capability (omcid_test_onu3g.c) — registered whatever the persona (the G-010G-R's and no persona's 4
    # lost), never stated by a class set, the owner's present row inert, the version test read at byte 0, the Nokia 3 for a bit past
    # the count, the attribute-6 mask echo "fixed", the empty AVC not sent, the restart reason kept across the OLT's MIB reset
    ("persona_onu3g_always_registered", "omcid_mib.c",
     "\t\t\tif (!grp->classes[i]->persona_gated || omcid_persona_states(grp->classes[i]->class_id))", "\t\t\tif (1)", ON3),
    ("persona_onu3g_set_not_states", "omcid_persona.c",
     "\t\tif (whole_on(p, OMCID_PF_KNOWN, l) && in_sorted(q->known, q->nknown, cls))   /* profile-mutant:states */",
     "\t\tif (0)", ON3),
    ("persona_onu3g_cap_row_inert", "omcid_profile.c",
     "\tcap = r->access == OMNG_PA_PRESENT && omcid_class_is_capability(r->cls) && !omcid_prof_set_names(p, r->cls);",
     "\tcap = false;", ON3),
    ("persona_onu3g_voff_ignored", "omcid_olt.c",
     "\treturn memcmp(id->version + c->voff, c->vmin, c->vlen) >= 0 &&\n\t       memcmp(id->version + c->voff, c->vmax, c->vlen) <= 0;",
     "\treturn memcmp(id->version, c->vmin, c->vlen) >= 0 &&\n\t       memcmp(id->version, c->vmax, c->vlen) <= 0;", ON3),
    ("persona_onu3g_undef_3_off", "omcid_me_base.c", "\tcase OMCID_GU_3:   /* profile-mutant:undef_3 */",
     "\tcase 0xfd:", ON3),
    ("persona_onu3g_mask_echo_fixed", "omcid_me_onu3g.c", "(u16)((mask & BIT(8)) ? BIT(8) : 0)", "(u16)(mask & TABLES)", ON3),
    ("persona_onu3g_no_empty_avc", "omcid_me_onu3g.c", "\t\t(void)omcid_avc_send_empty(ctx, me);", "\t\t(void)ctx;", ON3),
    ("persona_onu3g_reason_survives_reset", "omcid_me_onu3g.c", "\t\tg_lost = true;", "\t\tg_lost = false;", ON3),
    # W1310: the parser's message-level answers (a Create / Delete -> 2 before the instance) and the previous boot's panic read
    # only after its last requested reboot
    ("persona_onu3g_create_front", "omcid_me_onu3g.c",
     "\t\tres = (u8)OMCI_MR_NOT_SUPPORTED;   /* persona-mutant:onu3g_create_front */", "\t\treturn false;", ON3),
    ("persona_onu3g_panic_before_request", "omcid_me_onu3g.c",
     "\t\t\tfor (from = i + rl; from < len && log[from] != '\\n'; from++)   /* persona-mutant:onu3g_panic_before_request */",
     "\t\t\tfor (from = i + rl; 0; from++)", ON3),
    ("persona_onu3g_set_mask0_uncounted", "omcid_me_onu3g.c",
     "\t\tif (mib)\n\t\t\tmib_data_sync_bump(mib);",
     "\t\tif (mib && get_be16(req->content))\n\t\t\tmib_data_sync_bump(mib);", ON3),
    # W1303: the OEM table in force — the resolver's base without its table, the sweep keeping every copy, a document of another
    # table taken, the entry's own class lost beside the table's, a provisional fact in a table not refused
    ("persona_oem_base_unmerged", "omcid_profile.c",
     "\tif (d && !(p->base = omcid_library_attach(d, p->table_why, sizeof p->table_why))) {", "\tif (d && !(p->base = d)) {", PE),
    # W1310: the lifetime — a copy keyed by the library view again (two copies of one device; M1's root), a holder's pin
    # ignored by the sweep (the owner's profile with its label edited: the MIB's classes freed — the master hole), the running
    # profile holding nothing, the MIB's own entries not read (the class facts lost after an adopt-at-once), a copy never freed
    # (previews and persona changes pile up)
    ("persona_oem_copy_by_view", "omcid_library.c",
     "\t\tif (a->S == S && a->idx == idx && !memcmp(a->T->t.sha, d->oem_sha, 32))   /* persona-mutant:oem_copy_by_view */",
     "\t\tif (0)", PLF),
    ("persona_oem_pins_ignored", "omcid_library.c", "\t\tbool keep = a->pins > 0;   /* persona-mutant:oem_pins_ignored */",
     "\t\tbool keep = false;", PLF),
    ("persona_oem_never_freed", "omcid_library.c", "\t\tbool keep = a->pins > 0;   /* persona-mutant:oem_pins_ignored */",
     "\t\tbool keep = true;", PLF),
    ("persona_profile_holds_nothing", "omcid_persona.c",
     "\t\tomcid_library_hold(nb);   /* persona-mutant:profile_holds_nothing */", "\t\t(void)0;", OT),
    # W1310 re-check: an unchanged base held again on every reload (R2: a reload that changes nothing adds a hold), the
    # template word compared by pointer (R3)
    # W1310 last look: the two roles of the base — class identity read from the configuration's new base (N10: keep then choose,
    # R1: a label edit — answers move) and live facts read from the MIB's base (N9: a fixed answer edited is not applied)
    ("persona_identity_from_new_base", "omcid_persona.c",
     "\tconst struct omcid_persona *b = g_mib_live && g_mib_base ? g_mib_base : NULL;   /* persona-mutant:identity_from_new_base */",
     "\tconst struct omcid_persona *b = NULL;", PLF),
    ("persona_live_facts_from_mib_base", "omcid_persona.c",
     "\t\tg_run = *p;   /* (its base: the LIVE facts; the class identity stays the MIB's, cls_src) */",
     "\t\t{ g_run = *p; if (g_mib_live && g_mib_base) g_run.base = g_mib_base; }", PLF),
    ("persona_hold_unchanged_base", "omcid_persona.c",
     "\tif (nb != (g_have ? g_run.base : NULL)) {   /* persona-mutant:hold_unchanged_base */",
     "\tomcid_library_hold(nb);\n\tif (nb != (g_have ? g_run.base : NULL)) {", PLF),
    ("persona_template_by_pointer", "omcid_persona.c",
     "\tif (!str_eq(word + sizeof WORD_PREFIX - 1, run->name))   /* persona-mutant:template_by_pointer */",
     "\tif (omcid_persona_find(word + sizeof WORD_PREFIX - 1) != run)", PLF),
    ("persona_oem_doc_id_unchecked", "omcid_library.c", " || !str_eq(id, t->id) || !member(x, \"sha256\", &y) ||",
     " || !member(x, \"sha256\", &y) ||", OT),
    ("persona_oem_own_entry_lost", "omcid_library.c", "\t\tif (cp <= ct) {", "\t\tif (cp < ct) {", OT),
    ("persona_oem_provisional_taken", "omcid_library.c",
     "\t\tif (t->p.classes[i].evidence == OMCID_PEV_PROVISIONAL)\n\t\t\treturn fail(c, \"an OEM table's facts are of evidence model\");",
     "\t\tif (0)\n\t\t\treturn fail(c, \"an OEM table's facts are of evidence model\");", OT),
    # W1153: THE OWNER'S CHOICE (gpon.onu.persona; omcid_test_persona.c t_persona_owner) — the option ignored, a refused name
    # taken (no validator), generic keeping the identity's device, the overlay no longer named, identity_match not computed or
    # matching on anything, the document's device list empty, a refused name not logged, the reserved names let into a library
    ("persona_owner_ignored", "omcid_profile.c", "\tif (choice[0] && !str_eq(choice, \"auto\")) {", "\tif (0) {", PE),
    ("persona_owner_unvalidated", "omcid_profile.c",
     "\t\tif (gk_check(ckey, choice, NULL, NULL, NULL, 0) != GK_OK) {",
     "\t\tif (0) {", PE),
    ("persona_owner_generic_keeps_device", "omcid_profile.c", "\t\t\td = NULL;\n\t\t\tp->generic = true;", "\t\t\tp->generic = true;", PE),
    ("persona_identity_match_always", "omcid_profile.c",
     "p->idmatch = (s8)omcid_persona_ids_match(d, c->vendor_id, c->equipment_id);",
     "p->idmatch = d ? 1 : -1;", PE),
    ("persona_ids_match_any", "omcid_persona.c", "return ident_pair(vendor, equip, v, e) && ids_hit(p, v, e) ? 1 : 0;", "return 1;", PE),
    # (W1189: the devices and the families are the library document's — library.json: its device list empty; an installed
    # model's entry listing what it holds; W1334 §5.6 "The picker's list", part O6a: an entry's cell left out)
    ('persona_library_doc_no_devices', 'omcid_profile.c',
     '\tfor (u32 i = 0; lib && i < lib->ndev; i++) {\n\t\tconst struct omcid_persona *d = &lib->p[i];',
     '\tfor (u32 i = 0; 0 && lib && i < lib->ndev; i++) {\n\t\tconst struct omcid_persona *d = &lib->p[i];', 'persona resolve library'),
    ("persona_library_doc_installed_holds", "omcid_profile.c", "\t\tbool own = d->local;\n", "\t\tbool own = false;\n",
     "persona resolve library"),
    ("persona_library_doc_cell_left_out", "omcid_profile.c",
     "\t\t    !(x = omcid_persona_cell(d, (u16)cls, (u16)inst, (u8)attr)))\n\t\t\tcontinue;",
     "\t\t    !(x = omcid_persona_cell(d, (u16)cls, (u16)inst, (u8)attr)) || i == 1u)\n\t\t\tcontinue;", "persona resolve library"),
    ("persona_owner_bad_unlogged", "omcid_config.c",
     "\t\tif (pr->base_bad) {\n\t\t\tif (pr->base_why == OMCID_BB_SECTION)",
     "\t\tif (0) {\n\t\t\tif (pr->base_why == OMCID_BB_SECTION)", PE),
    ("persona_library_reserved_names", "omcid_library.c",
     "\t\tif (i < ndev && (str_eq(p[i].name, \"auto\") || str_eq(p[i].name, \"generic\")))\n",
     "\t\tif (0)\n", PE),
    ("persona_me_types_ours", "omcid_me_equip.c", "u32 n = omcid_persona_me_types(buf, cap);", "u32 n = 0;", PE),
    # (W1462 AO4: the one statement of the version presented — the cell in force ignored, the version run presented instead)
    ("persona_omcc_not_presented", "omcid_me_equip.c", "u8   omcid_omcc_presented_of(int cell, u8 run) { return cell >= 0 ? (u8)cell : run; }",
     "u8   omcid_omcc_presented_of(int cell, u8 run) { (void)cell; return run; }", PE),
    # W1091 (TASKS #694 / #695), W1189 (library format 3, package C1): THE loader (omcid_library.c) — the schema fence, each
    # refusal of the format-3 fields (the check a mutant must fail is the refusal's own: "persona library refuses: <why>"),
    # the evidence rule (a device chosen only by name applies every fact; a stack's and an automatic device's provisional
    # facts are held), the local profiles (a bad file disables only itself), the cache (the same library for unchanged files;
    # the sweep frees what no live configuration holds), the row grammar's parser, the template loader's `present` fact
    ("persona_lib_unknown_field", "omcid_library.c",
     "\t\tif (!is_text_key(kt) && !in_list(kt, allowed) && !(extra && in_list(kt, extra)))\n\t\t\treturn fail(c, \"%s: unknown field \\\"%s\\\"\", what, kt);",
     "\t\tif (0)\n\t\t\treturn false;", PE),
    ("persona_lib_format_any", "omcid_library.c",
     "\tif (!member(sd, \"format\", &v) || !jv_s64(v, &fmt) || fmt != PROFILE_FORMAT)\n\t\treturn fail(c, \"the library is not format 4\");",
     "\tif (0)\n\t\treturn false;", "persona library refuses: not format 4"),
    # W1334 Part 4: the one plain reason for an older format, read first (the shipped library; a local profile / an export)
    ("persona_lib_earlier_unsaid", "omcid_library.c",
     "\tif (member(sd, \"format\", &v) && jv_s64(v, &fmt) && fmt >= 1 && fmt < PROFILE_FORMAT)\n\t\treturn fail(c, \"the library was %s\", PROFILE_FORMAT_EARLIER);",
     "\tif (0)\n\t\treturn false;", "persona library refuses: the library was made by an earlier firmware"),
    ("persona_local_earlier_unsaid", "omcid_library.c",
     "\tif (member(doc, \"format\", &v) && jv_s64(v, &fmt) && fmt >= 1 && fmt < PROFILE_FORMAT) {",
     "\tif (0) {", "persona local refuses: made by an earlier firmware"),
    ("persona_lib_devices_unbounded", "omcid_library.c",
     "\tif (wd > OMCID_LIB_DEV_MAX - OMCID_LIB_LOCAL_MAX)",
     "\tif (0)", "persona library refuses: more than 512 devices"),
    ("persona_lib_stacks_unbounded", "omcid_library.c",
     "\tif (ws > OMCID_LIB_STK_MAX)",
     "\tif (0)", "persona library refuses: more than 64 families"),
    ("persona_lib_x_name_shipped", "omcid_library.c",
     "\t\tif (!strncmp(p[i].name, \"x_\", 2))",
     "\t\tif (0)", "persona library refuses: a name starting x_"),
    ("persona_lib_device_named_as_stack", "omcid_library.c",
     "\t\t\tif (str_eq(p[i].name, p[j].name))\n\t\t\t\treturn fail(c, \"%s names a device and a family\", p[i].name);",
     "\t\t\tif (0)\n\t\t\t\treturn false;", "persona library refuses: names a device and a family"),
    ("persona_lib_stack_unchecked", "omcid_library.c",
     "\t\t\tif (!has)\n\t\t\t\treturn fail(c, \"device %s: family \\\"%s\\\" is not a family of the library\", p[i].name, p[i].family_name);",
     "\t\t\tif (0)\n\t\t\t\treturn false;", "persona library refuses: family \"nobody\""),
    ("persona_lib_overlap_any_device", "omcid_library.c",
     "\t\tfor (u32 j = i + 1; omcid_persona_automatic(&p[i]) && j < ndev; j++)\n\t\t\tfor (u32 a = 0; omcid_persona_automatic(&p[j]) && a < p[i].nids; a++)",
     "\t\tfor (u32 j = i + 1; j < ndev; j++)\n\t\t\tfor (u32 a = 0; a < p[i].nids; a++)", "persona library: an AUTOMATIC device"),
    ("persona_lib_provisional_automatic", "omcid_persona.c",
     "\treturn p && p->kind == OMCID_PK_MODEL && p->nids && p->evidence != OMCID_PEV_PROVISIONAL;",
     "\treturn p && p->kind == OMCID_PK_MODEL && p->nids;", "persona owner provisional"),
    ("persona_lib_quirk_any_word", "omcid_library.c",
     "\t\t\t\tif (w == PP_BEH_N)\n\t\t\t\t\treturn fail(",
     "\t\t\t\tif (w == PP_BEH_N)\n\t\t\t\t\tcontinue;\n\t\t\t\tif (0)\n\t\t\t\t\treturn fail(", "persona library refuses: behaviour"),
    ("persona_lib_action_any_word", "omcid_library.c",
     "\t\t\t*id = FACT_ACTS[i];\n\t\t\treturn true;\n\t\t}\n\treturn fail(c, \"%s \\\"%s\\\" is not one of its words\", what, t);",
     "\t\t\t*id = FACT_ACTS[i];\n\t\t\treturn true;\n\t\t}\n\t*id = OMCI_ACT_GET;\n\treturn true;", "persona library refuses: refusal action"),
    ("persona_lib_match_empty", "omcid_library.c",
     "\t\tif (!jv_is(v, '[') || !(n = jv_count(v)) || n > 32u)\n\t\t\treturn fail(c, \"match must be a list of 1-32 identities\");",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 32u)\n\t\t\treturn fail(c, \"match must be a list of 1-32 identities\");", "persona library refuses: match must be a list"),
    ("persona_lib_gate_every_device", "omcid_profile.c",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->base, omcid_persona_consents(p->base) };   /* profile-mutant:consent */",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->base, false };", "persona library: a device chosen only by name"),
    # W1440 S1: the old rule back — the owner's pick by name consents to an automatic model's provisional statements, so who
    # chose it changes what it presents (omcid_test_profile.c t_persona_profile_one_presentation)
    ("persona_consent_by_name", "omcid_profile.c",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->base, omcid_persona_consents(p->base) };   /* profile-mutant:consent */",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->base, p->base_by == OMCID_BASE_OWNER || omcid_persona_consents(p->base) };",
     "persona one presentation"),
    ("persona_lib_provisional_applied", "omcid_library.c",
     "\tdst->fact_ev[kind] = ev;",
     "\tdst->fact_ev[kind] = OMCID_PEV_MODEL;", PL),
    ("persona_lib_two_templates", "omcid_library.c",
     "\tif (p->mib && p->module_mib)",
     "\tif (0)", "persona library refuses: mib and module_mib"),
    ("persona_lib_shape_beside_mib", "omcid_library.c",
     "\tif (p->mib && (p->uni_type || p->veip_layout))",
     "\tif (0)", "persona library refuses: choose the module's template"),
    ("persona_lib_template_fields_anywhere", "omcid_library.c",
     "\tif (!p->mib && (p->router_cls || member(o, \"sink_classes\", &v)))",
     "\tif (0 && (p->router_cls || member(o, \"sink_classes\", &v)))", "persona library refuses: shape a template device"),
    ("persona_lib_option_unvalidated", "omcid_library.c",
     "\tif (!t[0] || gk_check(opt, t, NULL, NULL, NULL, 0) != GK_OK) {",
     "\tif (!t[0]) {", "persona library refuses: uni_type"),   # (W1334 part O3: cp_hw_ver_sync has no option — its row's form)
    # W1334 §5.6 (part O2): a model member with no option (ident_pad) read by its row's form — unvalidated
    ("persona_lib_row_value_unvalidated", "omcid_library.c",
     "\tif (!t[0] || gk_form_check(key, f->form, t, why, sizeof why) != GK_OK)",
     "\tif (!t[0])", "persona library refuses: ident_pad"),
    ("persona_lib_iop_mask_unbounded", "omcid_library.c",
     "\t\tif (!vint(c, v, 0, 4294967295ll, \"iop_mask\", &i64))",
     "\t\tif (!vint(c, v, 0, 99999999999ll, \"iop_mask\", &i64))", "persona library refuses: iop_mask"),
    ("persona_lib_cp_sync_one_mode", "omcid_library.c",
     "\t\t\tomcid_card_preset(cw, p->card);",   # (W1446 IDR2: the word's preset, re-aimed)
     "\t\t\tomcid_card_preset(1u, p->card);", "persona library format 3: the model fields"),
    # (W1189 R3: the base's cp_hw_ver_sync is a VALUE the resolver turns into the identity the circuit pack's init reads —
    # the quirk it was bridged to until C2 is gone)
    ('persona_card_sync_base_ignored', 'omcid_config.c',
     '\treturn str_eq(f->id, "ident_pad") ? q->ident_pad != 0 : str_eq(f->id, "card_identity") ? q->card_stated :',
     '\treturn str_eq(f->id, "ident_pad") ? q->ident_pad != 0 : str_eq(f->id, "card_identity") ? 0 :', 'persona g010g_r: a circuit pack'),
    # (W1189 R3: the base's label samples are presented where the owner's option is empty)
    ('persona_label_base_ignored', 'omcid_config.c',
     '\t\t\t\telse if (r->cell && !omcid_cfg_label_picture(pr, r->cell))',
     '\t\t\t\telse if (0)', 'persona'),
    ("persona_lib_mib_text_anywhere", "omcid_library.c",
     "!keys_ok(c, o, MODEL_KEYS, \"the model\", c->ship ? MODEL_INLINE_KEYS : NULL))",
     "!keys_ok(c, o, MODEL_KEYS, \"the model\", MODEL_INLINE_KEYS))", "persona library refuses: unknown field \"mib_text\""),
    # (W1334 part O6b: a profile document is ONE file — a template named by `mib` is refused, inline or not)
    ("persona_lib_export_two_templates", "omcid_library.c",
     "\tif (c->ship && mib)\n\t\treturn fail(c, \"mib: a profile document carries its template inline (mib_text)\");",
     "\tif (0)\n\t\treturn false;", "persona local refuses: mib: a profile document"),
    ('persona_lib_label_unvalidated', 'omcid_library.c',
     '\t\t\tif (!t[0] || gk_check(f->uci, t, NULL, NULL, NULL, 0) != GK_OK)   /* profile-mutant:sw_text_any */',
     '\t\t\tif (!t[0])', 'persona library refuses: cells: 256.1 is a text the option'),
    ('persona_lib_label_beside_images', 'omcid_library.c',
     'static const char *const MODEL_KEYS[] = { "id", "family", "leaves", "cells",',
     'static const char *const MODEL_KEYS[] = { "id", "family", "leaves", "cells", "label_values",', "persona local: the older software versions beside the images' cells"),
    # W1334 (W1333 M1): the one software-image carrier and the reader of the older form
    ('persona_lib_sw_flags_some', 'omcid_library.c',
     '\t\tif ((flags[0] != 0 && flags[0] != 3u) || flags[0] != flags[1])   /* profile-mutant:sw_flags_some */',
     '\t\tif (flags[0] != flags[1])', 'persona library refuses: values for both images'),
    ('persona_lib_sw_picture_one_image', 'omcid_library.c',
     '\t\tif ((flags[0] != 0 && flags[0] != 3u) || flags[0] != flags[1])   /* profile-mutant:sw_flags_some */',
     '\t\tif (flags[0] != 0 && flags[0] != 3u)', 'persona library refuses: values for both images'),
    ('persona_lib_sw_text_any', 'omcid_library.c',
     '\t\t\tif (!t[0] || gk_check(f->uci, t, NULL, NULL, NULL, 0) != GK_OK)   /* profile-mutant:sw_text_any */',
     '\t\t\tif (0)', 'persona library refuses: cells: 7.0.1 is a text the option'),
    ('persona_export_sw_versions_dropped', 'omcid_profile.c',
     '\t\tfor (u32 i = 0; i < 2u; i++) {   /* profile-mutant:export_sw_versions */',
     '\t\tfor (u32 i = 0; 0 && i < 2u; i++) {', 'persona resolve'),
    ('persona_lib_sw_version_no_sample', 'omcid_library.c',
     '\t\t\t\t\tkeep[j++] = a[i];',
     '\t\t\t\t\tif (!(a[i].cls == 7 && a[i].attr == 1))\n\t\t\t\t\t\tkeep[j++] = a[i];', 'persona library: the cells'),
    ('persona_lib_label_any_key', 'omcid_library.c',
     '\t\tif (!jv_is(x, \'{\') || !keys_ok(c, x, ok, "cells", NULL))',
     "\t\tif (!jv_is(x, '{'))", 'persona library refuses: cells: unknown field'),
    ("persona_lib_lines_unbounded", "omcid_library.c",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 16u)\n\t\t\treturn fail(c, \"lines must be a list of at most 16 lines\");",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 9999u)\n\t\t\treturn fail(c, \"lines must be a list of at most 16 lines\");", "persona library refuses: at most 16 lines"),
    ("persona_lib_lines_any_key", "omcid_library.c",
     "\t\t\tif (!jv_is(x, '{') || !keys_ok(c, x, ok, \"lines\", NULL))",
     "\t\t\tif (!jv_is(x, '{'))", "persona library refuses: lines: unknown field"),
    ("persona_lib_operators_unbounded", "omcid_library.c",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 16u)\n\t\t\treturn fail(c, \"operators must be a list of at most 16 names\");",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 9999u)\n\t\t\treturn fail(c, \"operators must be a list of at most 16 names\");", "persona library refuses: at most 16 names"),
    ("persona_lib_advice_any_key", "omcid_library.c",
     "\t\tif (!keys_ok(c, x, KEYS[w], what, NULL))\n\t\t\treturn false;\n\t\tr->kind = (u8)w;",
     "\t\tr->kind = (u8)w;", "persona library refuses: router_advice wan_mac_gateway"),
    ("persona_lib_advice_unbounded", "omcid_library.c",
     "\tif (!jv_is(v, '[') || (n = jv_count(v)) > 8u)",
     "\tif (!jv_is(v, '[') || (n = jv_count(v)) > 99u)", "persona library refuses: at most 8 rows"),
    ("persona_lib_advice_required_optional", "omcid_library.c",
     "\t\tif (!member(x, \"required\", &y) || !vbool(c, y, \"required\", &r->required))",
     "\t\tif (member(x, \"required\", &y) && !vbool(c, y, \"required\", &r->required))", "persona library refuses: router_advice mtu: required"),
    ("persona_lib_advice_vid_any", "omcid_library.c",
     "\t\t\tif (!member(x, \"vid\", &y) || !vint(c, y, 1, 4094, \"vid\", &i64) || !member(x, \"tagged\", &y) ||",
     "\t\t\tif (!member(x, \"vid\", &y) || !vint(c, y, 1, 65535, \"vid\", &i64) || !member(x, \"tagged\", &y) ||", "persona library refuses: vid"),
    ("persona_lib_advice_text_any", "omcid_library.c",
     "\t\t\t\tif (*q < 0x20 || *q > 0x7e)",
     "\t\t\t\tif (0)", "persona library refuses: text of plain characters"),
    ("persona_lib_advice_mtu_any", "omcid_library.c",
     "!vint(c, y, 576, 9216, \"bytes\", &i64)",
     "!vint(c, y, 0, 65535, \"bytes\", &i64)", "persona library refuses: bytes must be a whole number"),
    ("persona_lib_fixed_unbounded", "omcid_library.c",
     "\tif (!jv_is(v, '[') || n > OMNG_PROW_MAX)",
     "\tif (!jv_is(v, '['))", "persona library refuses: fixed_answers must be a list of at most 32 rows"),
    ("persona_lib_fixed_result_8", "omcid_library.c",
     "\t\tif (!member(x, \"result\", &y) || !vint(c, y, 0, 9, \"fixed answer result\", &res) || res == 8)",
     "\t\tif (!member(x, \"result\", &y) || !vint(c, y, 0, 9, \"fixed answer result\", &res))", "persona library refuses: result 0-7 or 9"),
    ("persona_lib_fixed_twice", "omcid_library.c",
     "\t\t\tif (q->cls == row.cls && q->action == row.action && q->any_inst == row.any_inst && q->inst == row.inst &&\n"
     "\t\t\t    q->mask == row.mask)",
     "\t\t\tif (0)", "persona library refuses: is answered twice"),
    ("persona_lib_fixed_action_index", "omcid_library.c",
     "\t\trow.action = PACT_IDS[w];",
     "\t\trow.action = (u8)w;", "persona rows: the action words"),
    ("persona_lib_absent_beside_known", "omcid_library.c",
     "\tif (member(o, \"absent_classes\", &v) && member(o, \"known_classes\", &v))",
     "\tif (0)", "persona library refuses: absent_classes beside known_classes"),
    ("persona_lib_absent_dropped", "omcid_library.c",
     "\t\tdst->absent = a;\n\t\tdst->nabsent = k;",
     "\t\tdst->absent = a;\n\t\tdst->nabsent = 0;", "persona library format 3: fixed_answers"),
    ("persona_lib_prefixes_unbounded", "omcid_library.c",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 8u || (n && !(pre = aalloc(c->A, n * (u32)sizeof *pre))))",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 99u || (n && !(pre = aalloc(c->A, n * (u32)sizeof *pre))))", "persona library refuses: maker_codes: at most 8"),
    ("persona_local_evidence_kept", "omcid_library.c",
     "\t\tp->evidence = OMCID_PEV_PROVISIONAL;\n\t\tp->evidence_from = 0;",
     "\t\tp->evidence_from = 0;", "persona local: a local device's evidence is forced provisional"),
    ("persona_local_stack_unchecked", "omcid_library.c",
     "\tif (p->family_name && (!name_ok(p->family_name) || (c->ship && !src_family(c->ship, p->family_name))))",
     "\tif (p->family_name && !name_ok(p->family_name))", "persona local refuses: family"),
    ("persona_local_any_name", "omcid_library.c",
     "\tif (!member(dev, \"name\", &nm) || !jv_str(nm, n, sizeof n) || !name_ok(n) || strncmp(n, \"x_\", 2) || !n[2]) {",
     "\tif (!member(dev, \"name\", &nm) || !jv_str(nm, n, sizeof n) || !name_ok(n)) {", "persona local refuses: the device's name must start x_"),
    ("persona_local_file_any_device", "omcid_library.c",
     "\tif (file && !str_eq(file, want)) {",
     "\tif (0) {", "persona local refuses: its file must be"),
    ("persona_local_more_than_four", "omcid_library.c",
     "\tfor (u32 i = 0; i < nlist && tried < OMCID_LIB_LOCAL_MAX; i++) {",
     "\tfor (u32 i = 0; i < nlist; i++) {", "persona local: 12 profiles"),
    ("persona_local_bad_costs_others", "omcid_library.c",
     "\t\t\t\tsnprintf(r->error, sizeof r->error, \"%s\", S->error);\n\t\t\t\tsrc_free(S);\n\t\t\t\tcontinue;",
     "\t\t\t\tsnprintf(r->error, sizeof r->error, \"%s\", S->error);\n\t\t\t\tsrc_free(S);\n\t\t\t\tbreak;", "persona local refuses"),
    ("persona_local_not_a_device", "omcid_library.c",
     "\t\tV->pub.ndev = ship->ndev + L->nloc;",
     "\t\tV->pub.ndev = ship->ndev;", "persona local"),
    ("persona_cache_never_same", "omcid_library.c",
     "\t\tif (!memcmp(V->pub.key, key, sizeof key)) {",
     "\t\tif (0) {", "persona cache"),
    ("persona_cache_never_frees", "omcid_library.c",
     "\t\t*pv = V->next;\n\t\tview_free(V);",
     "\t\tpv = &V->next;", "persona cache"),
    ("persona_cache_frees_live", "omcid_library.c",
     "\t\t\tV->mark = live[i] == &V->pub;",
     "\t\t\tV->mark = false;", "persona cache"),
    ("persona_doc_no_router_advice", "omcid_profile.c",
     "\tfor (u32 i = 0; d && i < d->nadvice; i++)\n\t\tadvice_render(rb, &d->advice[i], true);",
     "\tfor (u32 i = 0; 0 && d && i < d->nadvice; i++)\n\t\tadvice_render(rb, &d->advice[i], true);", "persona profile fgw6: what the router must do"),
    ("persona_doc_no_local", "omcid_profile.c",
     "\tfor (u32 i = 0; lib && i < lib->nlocal; i++) {",
     "\tfor (u32 i = 0; 0 && lib && i < lib->nlocal; i++) {", "persona local: the document's library.local"),
    ("persona_mibfile_present_ignored", "omcid_mibfile.c",
     " && !(oem && attr <= 16 && (oem->present & omci_attr_bit((u8)attr)))",
     "", "persona g010g_r: a template line carries"),
    ("persona_rows_result_8", "../common/omng_prof_rows.c",
     "\tif (*q != '=' || !((q[1] >= '0' && q[1] <= '7') || q[1] == '9') || q[2])",
     "\tif (*q != '=' || !(q[1] >= '0' && q[1] <= '9') || q[2])", "persona rows: what is no row is refused"),
    ("persona_rows_attr_17", "../common/omng_prof_rows.c",
     "\tif (!number(&q, 2, 16, &n) || !n)",
     "\tif (!number(&q, 2, 99, &n) || !n)", "persona rows: what is no row is refused"),
    ("persona_rows_class_takes_access", "../common/omng_prof_rows.c",
     "(a = word_at(ACCESS_WORDS, q, strlen(q))) < OMNG_PA_ABSENT)",
     "(a = word_at(ACCESS_WORDS, q, strlen(q))) < 0)", "persona rows: what is no row is refused"),
    ("persona_rows_six_digits", "../common/omng_prof_rows.c",
     "\twhile (*q >= '0' && *q <= '9' && n < maxdig) {",
     "\twhile (*q >= '0' && *q <= '9' && n < maxdig + 1u) {", "persona rows: what is no row is refused"),
    ("persona_rows_not_canonical", "../common/omng_prof_rows.c",
     "\t\tsnprintf(out, cap, \"%u.%s%s%s=%u\", (unsigned)r->cls, ACTION_WORDS[r->action], inst, mask, (unsigned)r->result);",
     "\t\tsnprintf(out, cap, \"%05u.%s%s%s=%u\", (unsigned)r->cls, ACTION_WORDS[r->action], inst, mask, (unsigned)r->result);",
     "persona rows: the canonical text"),
    # W1208: the mask's canonical text (0x and four lower-case hex digits) — a format that writes it otherwise is not canonical
    ("persona_rows_mask_not_canonical", "../common/omng_prof_rows.c",
     "\t\t\tsnprintf(mask, sizeof mask, \"/0x%04x\", (unsigned)r->mask);",
     "\t\t\tsnprintf(mask, sizeof mask, \"/0x%x\", (unsigned)r->mask);", "persona rows: the canonical text"),
    ("persona_rows_mask_any_action", "../common/omng_prof_rows.c",
     "\t\tif (!omng_prow_action_masked((unsigned)a))", "\t\tif (0)",
     "persona rows: what is no row is refused"),
    ("persona_lib_mask_any_action", "omcid_library.c",
     "\t\t\tif (!omng_prow_action_masked(w))", "\t\t\tif (0)", "persona library refuses: a mask is only for a request"),
    ("persona_lib_mask_dropped", "omcid_library.c", "\t\trow.mask = (u16)mask;", "\t\trow.mask = 0;",
     "persona library format 3: fixed_answers mask"),
    ("persona_lib_evidence_from_dropped", "omcid_library.c", "\t\t\tp->evidence_from |= (u8)EVFROM_BITS[w];", "\t\t\t;",
     "persona library format 3: evidence_from"),
    ("persona_local_evidence_from_kept", "omcid_library.c", "\t\tp->evidence_from = 0;\n\t\tp->local = true;",
     "\t\tp->local = true;", "persona local: a local device's evidence is forced provisional"),
    # W1092's dying_gasp rule, now the loader's: absent = on (that a false has its evidence is the build's rule since the
    # installed library carries no provenance text: src/presets/test_library.py)
    ("persona_lib_dying_gasp_default_off", "omcid_library.c", "\tbool b = true;\n\tp->dying_gasp = true;",
     "\tbool b = true;\n\tp->dying_gasp = false;", PE),
    # TASKS #688 (W1092): the persona's Dying_Gasp property not published in persona.json (its row `dying_gasp`, which the reboot
    # path reads — W1334 part O9: the row is its one carrier; part O9b: the accessor nothing called left)
    ("persona_doc_dying_gasp_constant", "omcid_profile.c",
     "\t\tim = p->dying_gasp ? 0u : 1u;",
     "\t\tim = OMNG_LINE_DYING_GASP_NO_PERSONA ? 0u : 1u;", PE),
    # TASKS #734 (W1189 package C0): THE VERSION-2 DOCUMENT (omcid_profile.c; omcid_test_profile.c) — a presented row dropped, a
    # `from` swapped, a key that does not cover a value / that lets a label value into model_key, a change equal to the base
    # counted, the base's sample lost, an unused option judged in force, a stack fact shown in force under a device that
    # answers by its own rule, the version-2 members not rendered, the file's fallback rendering them anyway
    ('persona_profile_row_dropped', 'omcid_profile.c',
     '\t\tif (str_eq(PROFILE_FIELDS[k].kind, "value") && n++ == i)',
     '\t\tif (str_eq(PROFILE_FIELDS[k].kind, "value") && !str_eq(PROFILE_FIELDS[k].id, "tm_option") && n++ == i)', 'persona profile'),
    ('persona_profile_from_swapped', 'omcid_config.c',
     '\t\t\t\tr->from = OMCID_BY_UNIT;\n\t\t\t} else {',
     '\t\t\t\tr->from = OMCID_BY_MODEL;\n\t\t\t} else {', 'persona profile'),
    ("persona_profile_key_skips_value", "omcid_profile.c",
     "k2_item(&k, label, 'B', r->val.bytes, r->val.nbytes);   /* profile-mutant:key_value */", "k2_item(&k, label, 'B', NULL, 0);", PP),
    ("persona_profile_key_skips_facts", "omcid_profile.c", "\tk2_item(&k, false, 'E', facts, sizeof facts);\n", "", PP),
    ("persona_profile_model_key_label", "omcid_profile.c",
     "\tif (!label)\n\t\tk_item(&k->model, tag, p, n);   /* profile-mutant:model_key */", "\tk_item(&k->model, tag, p, n);", PP),
    ("persona_profile_same_counted", "omcid_profile.c",
     "u8 kept = row_same(p, omcid_prof_row(f->id)) ? OMCID_CS_SAME : OMCID_CS_APPLIED;   /* profile-mutant:same */",
     "u8 kept = row_same(p, omcid_prof_row(f->id)) && 0 ? OMCID_CS_SAME : OMCID_CS_APPLIED;", PP),
    # W1334 §5.8 (W1419 P2, P3 (a)): changes[].state READS the cell loop's `same` — the renderer comparing on its own again
    # (against r683's presented[].base, the model's cell whatever its state) judges a value equal to a cell the owner set aside `same`
    # (omcid_test_profile.c t_persona_profile_c3: an option of the unit and an item of the custom profile)
    ("persona_profile_renderer_compares_unit", "omcid_profile.c",
     "u8 kept = row_same(p, omcid_prof_row(f->id)) ? OMCID_CS_SAME : OMCID_CS_APPLIED;   /* profile-mutant:same */",
     "u8 kept = row_of(v, f) && row_of(v, f)->base.known && str_eq(row_of(v, f)->base.text, t) ? OMCID_CS_SAME : OMCID_CS_APPLIED;",
     PP),
    ("persona_profile_renderer_compares_cell", "omcid_profile.c",
     "\t\t\t} else if (ri >= 0 && v->p->cell[ri].own.store == OMCID_BY_PROFILE && v->p->cell[ri].own.src == k &&\n"
     "\t\t\t\t   row_same(v->p, ri)) {",
     "\t\t\t} else if (r && r->base.known && str_eq(r->base.text, eq + 1)) {", PP),
    # (W1334 part O9c: the model's own sample is what an export's change names as `from` — r683's presented[].base, which the
    # profile checks read, left with presented[]; the export's check reads it now)
    ('persona_profile_base_sample_off', 'omcid_profile.c',
     '\tif (!x || x->state != OMCID_CELL_VALUE)\n\t\treturn false;\n\tmemcpy(b, x->bytes, x->len < len ? x->len : len);',
     '\tif (1)\n\t\treturn false;\n\tmemcpy(b, x->bytes, x->len < len ? x->len : len);', 'persona resolve export'),
    ("persona_profile_unused_applied", "omcid_profile.c",
     "\tif (un) {\n\t\t*why = un;\n\t\treturn OMCID_CS_UNUSED;\n\t}",
     "\tif (0) {\n\t\t*why = un;\n\t\treturn OMCID_CS_UNUSED;\n\t}", PP),
    # W1334 §5.8 O4a (§5.6 R4): THE MODEL'S TEXT OVER THE OWNER'S PARAMETER — the base's own template kept whatever his port
    # type; his slot / IP hosts cleared over it again; the export dropping them beside its text; the loader refusing them there;
    # his port type read under the template he names himself (omcid_test_resolve.c t_persona_resolve_r4 / _export,
    # omcid_test_persona.c t_persona_config, omcid_test_profile.c t_persona_profile_changes)
    ("persona_r4_text_over_owner_uni", "omcid_config.c",
     "\tkeep = pr->shape[OMCID_SH_UNI_TYPE].same != GK_CMP_DIFFERS;   /* profile-mutant:shape_owner_uni */",
     "\tkeep = true;", "persona resolve R4"),
    # W1334 §5.8 O5a (3b) (the coordinator's ruling on O5a (4)'s STOP): THE SHAPE STEP KEEPS BOTH HALVES — the base's slot read
    # only where the owner set none (the walk stopping at him); the base's slot read under a text he names (judged against what is
    # not in force); the IP hosts judged against the module's 1, not the base's; the renderer judging the shape on its own again
    # (r683's rule); the template judged by its spelling, not its source (omcid_test_resolve.c t_persona_resolve_shape_halves)
    # W1334 §5.8 O5a (4): persona.cells[] FROM THE KEPT HALVES — a refused owner's text quoted; the model half read from what is
    # in force (not under the owner); the policy's model half after his items; the fact switch dropped; the renderer judging
    # `same` on its own; a refused label quoted (omcid_test_profile.c t_persona_cells_fixtures: the four fixtures byte for byte)
    ("persona_cells_refused_quoted", "omcid_profile.c",
     "\tif (!v->uci || !o->taken)\n\t\treturn false;\n\tif (o->store == OMCID_BY_UNIT) {",
     "\tif (!v->uci)\n\t\treturn false;\n\tif (o->store == OMCID_BY_UNIT) {", "persona cells"),
    ("persona_cells_model_in_force", "omcid_profile.c",
     "\tif (uv)\n\t\tcv_value(rb, v, w, u, form, u->bytes, u->len);",
     "\tif (uv && r->cell)\n\t\tcv_value(rb, v, w, r->cell, form, r->cell->bytes, r->cell->len);", "persona cells"),
    ("persona_cells_policy_after_items", "omcid_profile.c",
     "\t\tum = p->under.policy.slot[r];", "\t\tum = p->policy.slot[r];", "persona cells"),
    ("persona_cells_switch_dropped", "omcid_profile.c",
     "omcid_rb_kstr(rb, \"switch\", sw == 1u ? \"+\" : sw == 2u ? \"-\" : NULL);",
     "omcid_rb_kstr(rb, \"switch\", sw ? NULL : NULL);", "persona cells"),
    ("persona_cells_renderer_compares", "omcid_profile.c",
     "\tcell_same(rb, r->same);\n\tomcid_rb_kstr(rb, \"runs\", v->row[i].runs);",
     "\tcell_same(rb, !own ? (u8)GK_CMP_NONE : r->cell == r->under ? (u8)GK_CMP_SAME : (u8)GK_CMP_DIFFERS);\n"
     "\tomcid_rb_kstr(rb, \"runs\", v->row[i].runs);", "persona cells"),
    ("persona_cells_label_unvalidated", "omcid_profile.c",
     "omcid_rb_kstr(rb, \"label\", c->prof_label[0] && gk_check(key, c->prof_label, NULL, NULL, NULL, 0) == GK_OK ?",
     "omcid_rb_kstr(rb, \"label\", c->prof_label[0] ?", "persona cells"),
    ("persona_shape_walk_stops_at_owner", "omcid_config.c",
     "\t\tconst char *ms = !named && d && d->pon_slot && gk_num(d->pon_slot, &sv) ? d->pon_slot : NULL;",
     "\t\tconst char *ms = !named && !c->pon_slot[0] && d && d->pon_slot && gk_num(d->pon_slot, &sv) ? d->pon_slot : NULL;",
     "persona shape halves"),
    ("persona_shape_same_not_in_force", "omcid_config.c",
     "\t\tconst char *ms = !named && d && d->pon_slot && gk_num(d->pon_slot, &sv) ? d->pon_slot : NULL;",
     "\t\tconst char *ms = d && d->pon_slot && gk_num(d->pon_slot, &sv) ? d->pon_slot : NULL;", "persona shape halves"),
    ("persona_shape_against_module", "omcid_config.c",
     "c->ip_hosts_bad ? NULL : c->ip_hosts, mh ? mh : \"1\",", "c->ip_hosts_bad ? NULL : c->ip_hosts, \"1\",",
     "persona shape halves"),
    ("persona_shape_renderer_compares", "omcid_profile.c",
     "\tif (omcid_prof_shape_row(n) >= 0)   /* profile-mutant:shape_kept */\n"
     "\t\treturn p->shape[omcid_prof_shape_row(n)].same == GK_CMP_SAME ? OMCID_CS_SAME : OMCID_CS_APPLIED;",
     "\tif (str_eq(n, \"shape.pon_slot\"))\n\t\treturn OMCID_CS_APPLIED;\n"
     "\tif (str_eq(n, \"shape.ip_hosts\"))\n\t\treturn c->xf.ip_hosts ? OMCID_CS_APPLIED : OMCID_CS_SAME;\n"
     "\tif (omcid_prof_shape_row(n) >= 0)   /* profile-mutant:shape_kept */\n"
     "\t\treturn p->shape[omcid_prof_shape_row(n)].same == GK_CMP_SAME ? OMCID_CS_SAME : OMCID_CS_APPLIED;",
     "persona shape halves"),
    ("persona_shape_template_spelling", "omcid_config.c",
     "named ? (u8)GK_CMP_DIFFERS : (u8)GK_CMP_SAME;   /* profile-mutant:shape_source */",
     "named && strcmp(raw, under) ? (u8)GK_CMP_DIFFERS : (u8)GK_CMP_SAME;", "persona shape halves"),
    ("persona_r4_text_clears_owner_xf", "omcid_config.c",
     "\tc->xf.id = &c->id;   /* profile-mutant:shape_owner_xf */",
     "\tif (pr->shape_device) {\n\t\tc->xf.slot = -1;\n\t\tc->xf.ip_hosts = 0;\n\t}\n\tc->xf.id = &c->id;", "persona resolve R4"),
    # W1334 part O6f: off its text the shape-bound facts are off in EVERY slot of the model layer (the rule before the part: the
    # confirmed slot alone), and only off its text (on it, the sinks and the router point apply)
    ("persona_shape_off_model_slot_alone", "omcid_profile.c",
     "\tlayer_off(p, (u32)l, OMCID_PF_SINK, OMCID_PW_SHAPE);   /* profile-mutant:shape_off_slots */\n"
     "\tlayer_off(p, (u32)l, OMCID_PF_ROUTER, OMCID_PW_SHAPE);",
     "\tfact_off(p, omcid_prof_slot((u32)l, OMCID_PEV_MODEL), OMCID_PF_SINK, OMCID_PW_SHAPE);\n"
     "\tfact_off(p, omcid_prof_slot((u32)l, OMCID_PEV_MODEL), OMCID_PF_ROUTER, OMCID_PW_SHAPE);", "persona resolve shape slots"),
    ("persona_shape_off_on_its_text", "omcid_profile.c",
     "\tif (p->shape_device || l < 0)\n\t\treturn;\n\tlayer_off(p, (u32)l, OMCID_PF_SINK, OMCID_PW_SHAPE);",
     "\tif (l < 0)\n\t\treturn;\n\tlayer_off(p, (u32)l, OMCID_PF_SINK, OMCID_PW_SHAPE);", "persona resolve shape slots"),
    ("persona_r4_export_drops_text_xf", "omcid_profile.c",
     "\t\tif (c->xf.slot >= 0)   /* profile-mutant:export_text_xf */", "\t\tif (0)", "persona resolve export"),
    ("persona_r4_lib_refuses_text_xf", "omcid_library.c",
     "\tif (p->mib && (p->uni_type || p->veip_layout))   /* profile-mutant:lib_text_xf */",
     "\tif (p->mib && (p->uni_type || p->veip_layout || p->pon_slot || p->ip_hosts))", "persona resolve export"),
    # W1334 §5.8 O4b (§5.6 "What a profile FILE carries"): a model's `leaves` — not read by the loader; the resolver's clause off
    ("persona_leaves_not_read", "omcid_library.c", "\t\tp->leaves |= 1u << k;   /* lib-mutant:leaves_kept */", "\t\t(void)k;",
     "persona resolve leaves"),
    ("persona_leaves_clause_off", "omcid_profile.c",
     "\t\t\t\telse if (scope == OMNG_PL_FAMILY && prof_leaves(p, kind))   /* profile-mutant:leaves_clause */",
     "\t\t\t\telse if (0)", "persona resolve leaves"),
    ("persona_leaves_switch_counts", "omcid_profile.c",
     "\tif (r->scope == OMNG_PL_FAMILY && r->pick != OMNG_SW_CELL && prof_leaves(p, r->word)) {",
     "\tif (0) {", "persona resolve leaves"),
    ("persona_r4_named_reads_uni", "omcid_profile.c",
     "\tif (c->tmpl_src == OMCID_SRC_UCI)   /* profile-mutant:shape_named_reads */", "\tif (0)", "persona profile changes"),
    ("persona_profile_stack_fact_always", "omcid_profile.c",
     "\t[OMCID_PF_FIXED]    = { U_ROW, C_FAMILY, NO_BESIDE, 1 },\n\t[OMCID_PF_CLASSES]  = { U_ROW, C_FAMILY, NO_BESIDE, 1 },",
     "\t[OMCID_PF_FIXED]    = { U_ROW, C_NONE, NO_BESIDE, 1 },\n\t[OMCID_PF_CLASSES]  = { U_ROW, C_NONE, NO_BESIDE, 1 },", PP),
    # W1372 (W1334 §5.5, W1374's ruling): each ruling undone — omcid_test_profile.c t_persona_profile_rulings
    ("persona_ruling_s1_family_answers_rule", "omcid_profile.c",
     "\town = omcid_prof_own_rule(p);\n\trule_why =",
     "\tif (p->unsupported_from == OMCID_BY_MODULE && p->family && p->family->answers_ev >= 0 &&\n"
     "\t    p->family->answers_ev != OMCID_PEV_PROVISIONAL) {\n\t\tp->unsupported = p->family->answers == OMCID_ANS_STRICT ? "
     "OMCID_UNSUP_REFUSE : OMCID_UNSUP_SUCCESS;\n"
     "\t\tp->unsupported_from = OMCID_BY_FAMILY;\n\t}\n\town = omcid_prof_own_rule(p);\n\trule_why =", "persona ruling"),
    ("persona_ruling_s2_pick_consents_family", "omcid_profile.c",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->family, false };",
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->family, p->base_by == OMCID_BASE_OWNER };", "persona ruling"),
    ("persona_ruling_s3_serial_unread_under_model", "omcid_profile.c",
     "\tif (!s && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)   /* profile-mutant:family_serial */",
     "\tif (!s && !d && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)", "persona ruling"),
    # W1400 (W1334 §5.5): the texts hold the filler — the cell loop not laying 257.3, the CWTC models' upload loses 0x0154
    ("persona_product_code_not_laid", "omcid_config.c",
     "\tif ((x = omcid_prof_cell_val(pr, omcid_prof_row(\"product_code\"), &tmp)))   /* profile-mutant:product_code */\n\t\tid->product = (int)omcid_cell_num(x);",
     "\tif ((x = omcid_prof_cell_val(pr, omcid_prof_row(\"product_code\"), &tmp)))   /* profile-mutant:product_code */\n\t\t(void)x;",
     "persona cwtc_gn630v: ONU2-G vendor product code"),
    ('persona_ruling_s4_cell_loop_skips_family', 'omcid_config.c',
     '\t\t\t\tbool fam = omcid_prof_layer(pr, l)->kind == OMCID_PK_FAMILY;\n\t\t\t\tif (!f->cell) {',
     '\t\t\t\tbool fam = omcid_prof_layer(pr, l)->kind == OMCID_PK_FAMILY;\n\t\t\t\tif (fam)\n\t\t\t\t\tcontinue;\n'
     '\t\t\t\tif (!f->cell) {', 'persona ruling'),
    ("persona_ruling_open_row_kind_is_policy", "omcid_profile.c",
     "\t\t\tabove = above || layer_on(p, l, kind);",
     "\t\t\tabove = above || layer_on(p, l, kind) || (kind == OMCID_PF_POLICY && layer_on(p, l, OMCID_PF_REFUSALS));",
     "persona ruling"),
    # W1372 (W1334 §5.4.1 THE FIX): the `classes` fact counts CLASSES — the entries counted instead (a class split per mode
    # counts twice and lists twice) — omcid_test_profile.c t_persona_profile_classes_fact
    ("persona_profile_classes_fact_entries", "omcid_profile.c", "\tfor (u32 j = 0; j < i; j++)\n\t\tif (q->classes[j].cls.class_id",
     "\tfor (u32 j = 0; 0 && j < i; j++)\n\t\tif (q->classes[j].cls.class_id", "persona profile classes fact"),
    # W1408 ruling 8 (W1334 §5.6 THE STATUS DOCUMENTS; omcid_test_profile.c t_persona_docs_*): each document's bound proven at
    # its worst reachable state — one item beyond a cap (the record's notes), the MIB left out (not_delivered[]'s classes never
    # held), the record left out of the measured document (the old size test's reservation), the persona's bound bypassed by a
    # literal (the daemon document's), the second document not written when the first is over its bound
    ("persona_docs_note_beyond_cap", "omcid_persona.c", "\tif (g_nnote < OMCID_PERSONA_NOTES)\n\t\tn = &g_note[g_nnote++];",
     "\tif (g_nnote < OMCID_PERSONA_NOTES + 1u)\n\t\tn = &g_note[g_nnote++ % OMCID_PERSONA_NOTES];", "status documents"),
    ("persona_docs_mib_left_out", "omcid_profile.c", "\treturn g_all_held || (mib && mib_me_next(",
     "\treturn (mib && mib_me_next(", "status documents"),
    # (W1440 TD: re-aimed — S3 put omcid_present_render between the record and the table's close)
    ("persona_docs_record_left_out", "omcid_profile.c", "\tomcid_persona_record_render(rb);\n\tomcid_present_render(rb);",
     "\tomcid_present_render(rb);", "status documents"),
    ("persona_docs_bound_literal", "omcid_config.c",
     "\t\tsb_init(&sb, pub->buf, pub->cap[i] < pub->buf_n ? pub->cap[i] : pub->buf_n);",
     "\t\tsb_init(&sb, pub->buf, 16384u);", "status documents"),
    ("persona_docs_second_unwritten", "omcid_config.c", "\t\tif (sb.overflow)\n\t\t\tpub->over(pub->u, D[i].path, sb.cap - 1u);",
     "\t\tif (sb.overflow) {\n\t\t\tpub->over(pub->u, D[i].path, sb.cap - 1u);\n\t\t\tbreak;\n\t\t}", "status documents"),
    # W1334 §5.6 THE STATUS DOCUMENTS (4), part O6a: library.json's bound at the loader's caps — one item beyond a cap (the
    # loader's operators: taken, so the size test's cap is not the loader's), a text the size test fills with plain letters
    ("persona_docs_library_cap_beyond", "omcid_library.c",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 16u)\n\t\t\treturn fail(c, \"operators must be a list of at most 16 names\");",
     "\t\tif (!jv_is(v, '[') || (n = jv_count(v)) > 17u)\n\t\t\treturn fail(c, \"operators must be a list of at most 16 names\");",
     "status documents"),
    ("persona_docs_library_letters", "test/omcid_test_profile.c", "\t\tsb_puts(sb, LC_U2);   /* worst-mutant:lib_letters */",
     "\t\tsb_puts(sb, \"aa\");   /* worst-mutant:lib_letters */", "status documents"),
    # W1334 part O6b (0): persona.json with an installed model document at the loader's caps (t_persona_docs_size_installed) —
    # one more than a cap the measurement lowered taken by the loader (a model's own class entries; a list of class ids)
    ("persona_docs_installed_classes_beyond", "omcid_library.c",
     "\tif (!jv_is(v, '[') || n > max)\n\t\treturn fail(c, \"classes must be a list of at most %u entries\", (unsigned)max);",
     "\tif (!jv_is(v, '[') || n > max + 1u)\n\t\treturn fail(c, \"classes must be a list of at most %u entries\", (unsigned)max);",
     "status documents"),
    ("persona_docs_installed_ids_beyond", "omcid_library.c", "\tif (cnt > OMCID_LIB_CLASS_IDS_MAX)\n",
     "\tif (cnt > OMCID_LIB_CLASS_IDS_MAX + 1u)\n", "status documents"),
    # W1334 part O6b (8): persona.json's bound at what can exist — an installed model's every cell with its words at the loader's
    # bound; THE TEXTS CHECK (the loader's text taker reports what the synthetic document handed it): the words left out, the
    # words in plain letters, a text the document hands short (a class's attribute name), a register row removed
    ("persona_docs_installed_no_words", "test/omcid_test_profile.c", "\t\t\t\t\t   .words = IC_CELL_WORDS };",
     "\t\t\t\t\t   .words = 0u };", "status documents"),
    ("persona_docs_installed_words_letters", "test/omcid_test_profile.c",
     "\t\tsb_puts(sb, LC_U2);   /* worst-mutant:words_letters */", "\t\tsb_puts(sb, \"aa\");", "status documents"),
    ("persona_docs_texts_attr_short", "test/omcid_test_profile.c",
     "\t\tlc_text(&sb, \"name\", 63u);   /* worst-mutant:attr_name */", "\t\tlc_text(&sb, \"name\", 62u);",
     "the texts check"),
    ("persona_docs_texts_register_row", "test/omcid_test_profile.c",
     "\t{ \"cells: per_unit / not_known\", 255u, NULL,", "\t{ \"cells: not a taker\", 255u, NULL,", "the texts check"),
    # W1334 part O6b: an installed model's rows document inline (mib_rows_text) — left unread (the model in force without its
    # rows), and read from the file without the check that it is the text the library read
    ("local_rows_not_read", "omcid_library.c",
     "\t\t\treturn fail(c, WHY_ROWS_ON_MISSING);\n\t\tp->rows_named = true;",
     "\t\t\treturn fail(c, WHY_ROWS_ON_MISSING);\n\t\tp->rows_named = false;",
     "installed rows"),
    ("local_rows_unchecked", "omcid_library.c", "\t\tif (n <= 0 || memcmp(sha, S->text_sha, sizeof sha)) {",
     "\t\tif (n <= 0) {", "installed rows"),
    # W1334 part O6b (the coordinator's ruling): rows_in_force — the export writing none of its classes (the installed copy then
    # applies every row: the identity-chosen rows model is no fixpoint), the resolver not reading it, the loader dropping its
    # words, the attach not checking a named class has a row; and the export's class-entry bound off
    ("persona_export_rows_left_out", "omcid_profile.c", "\t\trb->str(rb->u, \"mib_rows_text\", rows_txt);\n",
     "\t\t(void)0;\n", "persona resolve export"),
    ("persona_export_rows_in_force_dropped", "omcid_profile.c",
     "\t\t\t\trb->str(rb->u, NULL, e ? \"provisional\" : \"model\");   /* profile-mutant:export_rows_in_force */",
     "\t\t\t\t(void)0;", "persona resolve export"),
    ("persona_rows_on_clause_off", "omcid_profile.c",
     "\t\t\t\telse if (kind == OMCID_PF_INSTANCES && q->rows_on_stated && !(q->rows_on >> cls & 1u))",
     "\t\t\t\telse if (0)", "persona resolve export"),
    ("persona_rows_on_not_kept", "omcid_library.c", "\t\tp->rows_on |= (u8)(1u << w);   /* lib-mutant:rows_on_kept */",
     "\t\t(void)w;", "persona resolve export"),
    ("persona_rows_on_unrowed_unchecked", "omcid_library.c",
     "\t\tif ((p->rows_on >> e & 1u) && !any) {", "\t\tif (0) {", "installed rows"),
    ("persona_export_classes_unbounded", "omcid_profile.c",
     "\tif ((ne = x_classes(NULL, p, &bad)) > OMCID_LIB_CLASSES_MAX) {", "\tif ((ne = x_classes(NULL, p, &bad)) > 4096u) {",
     "persona resolve export"),
    # W1334 part O6b: THE FOLD of the owner's switches of the family — -family.K not written as the model's leaves, a held
    # statement in force by +family.K not written as the model's own (the helper; the policy's and the class entries' own
    # tests), -family.omcc not written as the model's own cell; and the loader's words one byte past its buffer
    ("persona_export_fold_leaves", "omcid_profile.c",
     "\t\tif (omcid_prof_family_kind(k) && x_fam_aside(p, fl, k))   /* profile-mutant:fold_leaves */",
     "\t\tif (0 && x_fam_aside(p, fl, k))", "persona resolve export"),
    ("persona_export_fold_held", "omcid_profile.c",
     "\treturn fl >= 0 && omcid_prof_in(p, kind, (u32)fl, OMCID_PEV_PROVISIONAL);   /* profile-mutant:fold_held */",
     "\treturn fl < 0 && kind == 255u;", "persona resolve export"),
    ("persona_export_fold_policy", "omcid_profile.c",
     "\t\tif (stated_ev(q, OMCID_PF_POLICY, 0u) && !(leaves >> OMCID_PF_POLICY & 1u))   /* profile-mutant:fold_policy */",
     "\t\tif ((stated_ev(q, OMCID_PF_POLICY, 0u) || stated_ev(q, OMCID_PF_POLICY, 1u)) && "
     "!(leaves >> OMCID_PF_POLICY & 1u))", "persona resolve export"),
    # part O6b's second reader, F5: what the family gives on import judged by "set aside" alone (the old test) — an installed
    # copy whose model leaves the family's policy exports an empty policy, so its export is not the first one's
    ("persona_export_policy_leaves_ignored", "omcid_profile.c",
     "\t\tif (stated_ev(q, OMCID_PF_POLICY, 0u) && !(leaves >> OMCID_PF_POLICY & 1u))   /* profile-mutant:fold_policy */",
     "\t\tif (stated_ev(q, OMCID_PF_POLICY, 0u) && "
     "p->why[omcid_prof_slot((u32)fl, OMCID_PEV_MODEL)][OMCID_PF_POLICY] != OMCID_PW_ASIDE)", "persona resolve export"),
    ("persona_export_fold_entries", "omcid_profile.c", "\treturn lc == tmp || lc->evidence == OMCID_PEV_PROVISIONAL;",
     "\treturn lc == tmp;", "persona resolve export"),
    ("persona_export_fold_cell", "omcid_profile.c",
     "\t\t\t\t     (fl >= 0 && p->cell_sw[fl][omcid_prof_row(\"omcc\")] == 2)))   /* profile-mutant:fold_cell */",
     "\t\t\t\t     (fl < 0)))", "persona resolve export"),
    ("persona_export_fold_refusals", "omcid_profile.c", "\tfor (u32 pass = 0; pass < 2u; pass++) {\n\t\tconst struct omcid_persona *q = pass ? (fl >= 0",
     "\tfor (u32 pass = 0; pass < 1u; pass++) {\n\t\tconst struct omcid_persona *q = pass ? (fl >= 0", "persona resolve export"),
    ("persona_export_fold_fixed", "omcid_profile.c",
     "\t\t\t\t\t\t\tis_family(q) && q->fixed[i].evidence == OMCID_PEV_PROVISIONAL, false };",
     "\t\t\t\t\t\t\tfalse, false };", "persona resolve export"),
    # part O6b's second reader, F1: THE FOLD OF THE ORDERED ROWS — the export's check off (the mixed families' copies answer the
    # OLT otherwise, or are another profile); its per-request comparison off (rtmix3: the order kept, an answer not; an owner's
    # class-wide row under the device's own instance row); the fixed answers' order off (rtmix4); the refusals' order off
    # (rtmix's refusals); the owner's cause never named
    # part O6b commit 14: the family's first row read 0 where the profile has no family layer — the export of such a model
    # wrote none of the owner's answer rows nor the model's own fixed answers (the household model's :rows / :scalars cases)
    ("persona_export_from_stack_no_family", "omcid_profile.c",
     "\t\t*from_stack = 0xffffffffu;   /* (no family layer yet: capped to n below) — profile-mutant:from_stack_none */",
     "\t\t*from_stack = 0;", "persona resolve export"),
    ("persona_export_rows_move_unchecked", "omcid_profile.c",
     "\tif (x_rows_move(p, fx, nfx, from_stack, ml, fl, why, cap))   /* profile-mutant:fold_rows_move */",
     "\tif (0 && x_rows_move(p, fx, nfx, from_stack, ml, fl, why, cap))", "persona resolve export"),
    ("persona_export_rows_answers_unchecked", "omcid_profile.c",
     "\t\t\t\tif (!x_fx_answer_moves(&x, p, r->cls, r->action, o ? o->inst : free_inst, q ? q->mask : 0u, &own))",
     "\t\t\t\tif ((own = false) || 1)", "persona resolve export"),
    ("persona_export_rows_fixed_order_unchecked", "omcid_profile.c",
     "\tnb = eff_fixed(&x.p, x.b, (u32)ARRAY_LEN(x.b), NULL);", "\tnb = eff_fixed(p, x.b, (u32)ARRAY_LEN(x.b), NULL);",
     "persona resolve export"),
    ("persona_export_rows_refusal_order_unchecked", "omcid_profile.c", "\tnb = ref_seq(&x.p, x.rb, REF_SEQ_MAX);",
     "\tnb = ref_seq(p, x.rb, REF_SEQ_MAX);", "persona resolve export"),
    ("persona_export_rows_owner_unnamed", "omcid_profile.c",
     "\t\t\t\t\tsnprintf(why, cap, own ? \"the profile's answer rows would lose their place in the copy: a class %u %s \"",
     "\t\t\t\t\tsnprintf(why, cap, (own && 0) ? \"the profile's answer rows would lose their place in the copy: a class %u %s \"",
     "persona resolve export"),
    # W1334 part O6b (9) (W1429 N23 (a), C1, C2): the export's cells as the model states them — a cell without a value not
    # written, the model's words on an owner's folded value; base.instances.held reading the profile's rows_in_force as a hold;
    # an owner's switch over rows rows_in_force leaves out judged as if they were in the profile
    ("persona_export_cell_state_unwritten", "omcid_profile.c",
     "\t\tif (u->state != OMCID_CELL_VALUE) {   /* profile-mutant:export_cell_state */", "\t\tif (0) {",
     "persona resolve export"),
    ("persona_export_inferred_on_owner", "omcid_profile.c",
     "\t\treturn (r->from == OMCID_BY_MODEL || r->from == OMCID_BY_FAMILY) && r->under &&", "\t\treturn r->under &&",
     "persona resolve export"),
    ("persona_held_reads_rows_in_force", "omcid_profile.c",
     "\t\theld = held || p->why[slot][OMCID_PF_INSTANCES] == OMCID_PW_PROVISIONAL;   /* profile-mutant:inst_held */",
     "\t\theld = held || p->why[slot][OMCID_PF_INSTANCES] == OMCID_PW_PROVISIONAL ||\n"
     "\t\t       p->why[slot][OMCID_PF_INSTANCES] == OMCID_PW_EXPORTED;", "persona resolve export"),
    ("persona_switch_over_rows_out", "omcid_profile.c",
     "\t       !(q->rows_on >> cls & 1u);   /* profile-mutant:switch_not_in_profile */", "\t       false;",
     "persona resolve export"),
    ("persona_lib_words_past_buffer", "omcid_library.c", "\tif (!jv_is(v, '\"') || !jv_str(v, t, maxlen + 1u))",
     "\tif (!jv_is(v, '\"') || !jv_str(v, t, maxlen + 2u) || strlen(t) > maxlen)", "persona local"),
    # W1419 P1 (W1334 §5.6 THE STATUS DOCUMENTS (2), (4); part O5a (2)): owner.json — the items past a list's most not named
    # (the cells' row), a text the size test fills with plain letters where its taker admits a costlier byte, and a text the
    # validator refuses quoted (the renderer's rule; each of the walk's three judgements of a text taken without the validator)
    ("persona_docs_owner_over_unnamed", "omcid_profile.c", "\t\tif (l->over) {\n\t\t\tmemset(&x, 0, sizeof x);",
     "\t\tif (0 && l->over) {\n\t\t\tmemset(&x, 0, sizeof x);", "status documents"),
    ("persona_docs_text_letters", "test/omcid_test_profile.c",
     "\tfor (u32 i = 0; i < ARRAY_LEN(WT); i++) {   /* worst-mutant:letters */",
     "\tfor (u32 i = ARRAY_LEN(WT) - 2u; i < ARRAY_LEN(WT); i++) {", "status documents"),
    ("persona_docs_owner_value_quoted", "omcid_profile.c",
     "omcid_rb_kstr(rb, \"value\", x->taken ? x->value : NULL);   /* profile-mutant:owner_value_quoted */",
     "omcid_rb_kstr(rb, \"value\", x->value);", "status documents"),
    ("persona_docs_owner_taken_scalar", "omcid_profile.c",
     "x.taken = gk_check(f->uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:owner_taken_scalar */",
     "x.taken = true;", "status documents"),
    ("persona_docs_owner_taken_cell", "omcid_profile.c",
     "x.taken = gk_check(key, item, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:owner_taken_cell */",
     "x.taken = true;", "persona profile changes"),
    ("persona_docs_owner_taken_row", "omcid_profile.c",
     "x.taken = gk_check(key, x.item, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:owner_taken_row */",
     "x.taken = true;", "status documents"),
    # W1334 part RL1 (omcid_profile.c chg_log, omcid_config.c omcid_cfg_log; omcid_test_config.c t_cfg_refused_option): a refused
    # option of the owner's not said, said twice (beside its own line), said with its text, said only under a custom profile, or
    # a taken one said
    ("rl1_refused_option_silent", "omcid_profile.c", "\t\tif (own_line(cs->c, x->uci))   /* profile-mutant:log_own_line */",
     "\t\tif (1)", "refused option:"),
    ("rl1_refused_option_twice", "omcid_profile.c", "\t\tif (own_line(cs->c, x->uci))   /* profile-mutant:log_own_line */",
     "\t\tif (0)", "refused option:"),
    ("rl1_refused_option_quoted", "omcid_profile.c",
     "x->uci, x->why ? x->why : \"\");   /* profile-mutant:log_scalar */", "x->uci, x->value);", "refused option:"),
    ("rl1_refused_option_profile_only", "omcid_config.c",
     "\t\tomcid_profile_refusals_log(c, say, user);   /* profile-mutant:log_any_profile */",
     "\t\tif (pr->profile)\n\t\t\tomcid_profile_refusals_log(c, say, user);", "refused option:"),
    ("rl1_refused_option_taken_said", "omcid_profile.c",
     "\tif (x->state != OMCID_CS_REFUSED)   /* profile-mutant:log_refused_only */\n\t\treturn;",
     "\tif (x->state != OMCID_CS_REFUSED && x->n >= 0)\n\t\treturn;", "refused option:"),
    # W1230: THE DRAFT (omcid_config.c omcid_cfg_resolve_draft, src/common/omng_draft.c; omcid_test_profile.c
    # t_persona_profile_draft) — the draft's options not laid over the saved ones, an unset option reading the saved value, a
    # value longer than its field resolved cut, a list past its maximum taken, an option outside the identity taken
    ("persona_profile_draft_overlay_off", "omcid_config.c", "\tconst struct omng_draft_kv *kv = omng_draft_find(f->d, path);",
     "\tconst struct omng_draft_kv *kv = NULL;", "persona profile draft"),
    ("persona_profile_draft_unset_saved", "omcid_config.c",
     "\t\treturn -1;                       /* unset: the option is absent (UCI's delete) */",
     "\t\treturn f->io->uci_get(f->io->user, path, out, cap);", "persona profile draft"),
    ("persona_profile_draft_cut_unseen", "omcid_config.c", "\tif (n >= cap && !f->cut) {", "\tif (0) {", "persona profile draft"),
    ("persona_profile_draft_list_unbounded", "../common/omng_draft.c", "\t\t\t\tif (++items > max) {",
     "\t\t\t\tif (++items > max + 64u) {", "persona profile draft"),
    ("persona_profile_draft_any_key", "../common/omng_draft.c",
     "\t\tif ((GPON_KEYS[i].flags & GK_OLT) && !strcmp(GPON_KEYS[i].key, key))", "\t\tif (!strcmp(GPON_KEYS[i].key, key))",
     "persona profile draft"),
    # W1334 §5.6 (part O5b): THE DRAFT'S ANSWER (omcid_test_profile.c t_persona_profile_draft_answer) — the draft laid over
    # another section (the saved gpon.onu.persona not asked; a saved section's kind not kept), checks[] judging a list whole or
    # every item taken, the answer rendered without the MIB the status renders with
    ("persona_profile_draft_other_section", "omcid_config.c",
     "\t\tif (omng_draft_section(d, have ? saved : NULL, why, cap) != 0) {   /* profile-mutant:draft_other_section */",
     "\t\tif (0) {", "persona profile draft answer"),
    ("persona_profile_draft_kind", "omcid_config.c",
     "\t\tlong r = f->io && f->io->uci_get ? f->io->uci_get(f->io->user, path, out, cap) : -1;   /* profile-mutant:draft_kind */",
     "\t\tlong r = -1;", "persona profile draft answer"),
    ("persona_profile_draft_checks_whole", "omcid_profile.c", "\t\tif (d->kv[i].list && d->kv[i].val[0] &&",
     "\t\tif (0 && d->kv[i].list && d->kv[i].val[0] &&", "persona profile draft"),
    ("persona_profile_draft_check_item", "omcid_profile.c",
     "\tchk_put(u, item, len, verdict == GK_OK, why);   /* profile-mutant:draft_check_item */",
     "\tchk_put(u, item, len, true, why);", "persona profile draft"),
    ("persona_profile_draft_mib_off", "omcid_profile.c", "\tomcid_profile_render_ex(rb, dc, dc_o, mib);",
     "\tomcid_profile_render_ex(rb, dc, dc_o, NULL);", "persona profile draft answer"),
    # W1230: THE SUGGESTED ANSWERS (omcid_profile.c omcid_profile_suggest_render; omcid_test_profile.c t_persona_profile_suggest)
    # — a fact in force offered anyway, an owner's row ignored, the library's evidence not looked up, the OLT's reaction not
    # ordering the list
    ("persona_profile_suggest_in_force", "omcid_profile.c",
     "\t\t\tif (on)\n\t\t\t\tcontinue;   /* the stock ONT's own answer is in force",
     "\t\t\tif (0)\n\t\t\t\tcontinue;   /* the stock ONT's own answer is in force", "persona profile suggest"),
    ("persona_profile_suggest_owner_ignored", "omcid_profile.c",
     "\t\tif (omcid_prof_fixed(p, r->cls, r->action, probe, 0, &res, NULL))",
     "\t\tif (0 && omcid_prof_fixed(p, r->cls, r->action, probe, 0, &res, NULL))", "persona profile suggest"),
    ("persona_profile_suggest_no_evidence", "omcid_profile.c", "\t\tif (sug_evidence(p, r->cls, r->action, probe, &x, &on)) {",
     "\t\tif (0) {", "persona profile suggest"),
    ("persona_profile_suggest_unordered", "omcid_profile.c",
     "\tif (a->r->reset != b->r->reset)\n\t\treturn a->r->reset > b->r->reset;",
     "\tif (0)\n\t\treturn a->r->reset > b->r->reset;", "persona profile suggest"),
    # TASKS #689 (W1066): THE DEFAULT POLICY (omcid_persona.h; omcid_accept.c; omcid_test_accept.c) — each rule off in turn
    ("accept_off", "omcid_accept.c",
     "\tif (!mib || !m || !rsp || !rsp->clen || !acc_takes(mib, m))   /* persona-mutant:answer_unheld */\n\t\treturn false;\n\tres",
     "\treturn false;\n\tres", AC),
    ("accept_no_mds", "omcid_accept.c", "\tmib_data_sync_bump(mib);   /* a request answered done counts", "\t;   /*", AC),
    ("accept_identity_stored", "omcid_accept.c", "return cls == 2 || cls == 7 || cls == 256 || cls == 257;", "return cls == 2;", AC),
    ("accept_held_not_read", "omcid_accept.c", "\t\t\t\tmemcpy(rsp->content + off, e->me.data + at->offset, at->size);",
     "\t\t\t\t;", AC),
    ("accept_held_kept", "omcid_accept.c", "e->held &= (u16)~get_be16(m->content);", "e->held &= 0xffffu;", AC),
    ("accept_rows_dropped", "omcid_accept.c",
     "\tif (e->nrows >= ACC_ROWS || len > 255u || e->rused + len > ACC_ROW_BYTES)\n\t\treturn;", "\tif (1)\n\t\treturn;", AC),
    ("accept_raw_not_read", "omcid_accept.c", "if (e->raw[i].mask == mask && mask) {", "if (0) {", AC),
    ("accept_not_reset", "omcid_mib.c", "\t\t\tomcid_accept_reset();", "\t\t\t;", AC),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("accept_not_served", "omcid_dispatch.c",
     "if (olt && !me && omcid_accept_serve(ctx, mib, &em, &r)) {",
     "if (0) {", AC),
    ("accept_cli_frames", "omcid_dispatch.c", "g_olt_msg = olt ? &m : NULL;", "g_olt_msg = &m;", AC),
    # (TASKS #746: the store grows; a growth the memory floor refused must not take an entry anyway)
    ("accept_unbounded", "omcid_accept.c", "\t\t\tg_full++;\n\t\t\treturn NULL;", "\t\t\tg_full++;\n\t\t\treturn acc_at(0);", AC),
    # W1071: the record's last_s and its cap (the Connection assistant reads the current set-up's entries by last_s)
    ("accept_note_unstamped", "omcid_persona.c", "\t\t\tg_note[i].last_s = now;\n", "\t\t\t;\n", AC),
    ("accept_note_frozen_at_cap", "omcid_persona.c", "\t\tn = &g_note[g_nnote++];\n\telse {",
     "\t\tn = &g_note[g_nnote++];\n\telse if (1)\n\t\treturn;\n\telse {", AC),
    # W1079: which identity selects which answer rule (Q3), coherence (Q1), the resource refusal (Q2) — omcid_test_mode.c
    # (TASKS #707: the stick's own serial selects no device — the serial in use, wherever it is, names the maker's stack)
    ("mode_env_serial_skipped", "omcid_config.c", "\t\t\t\teget(io, src[i], raw, sizeof raw);", "\t\t\t\traw[0] = 0;", MD),
    ("mode_factory_fallback_dropped", "omcid_config.c", "{ \"gpon.onu.nSerial\", \"nSerial\", \"gSerial\" };",
     "{ \"gpon.onu.nSerial\", \"nSerial\", \"\" };", MD),
    # W1091: the loader reads ma5671a_own's `accept: strict` (the compiled table's row until W1091)
    ("mode_own_lenient", "omcid_library.c",
     "\t\tp->unsupported = UNSUP_OF[w];",
     "\t\tp->unsupported = UNSUP_OF[w] == OMCID_UNSUP_REFUSE ? OMCID_UNSUP_SUCCESS : UNSUP_OF[w];", MD),
    ("mode_answer_template", "omcid_config.c",
     "u8 tk = d && d->mib && keep ? OMCID_SRC_PERSONA : d && d->module_mib && keep ? OMCID_SRC_UCI : OMCID_SRC_AUTO;",
     "u8 tk = d && keep ? OMCID_SRC_PERSONA : d && d->module_mib && keep ? OMCID_SRC_UCI : OMCID_SRC_AUTO;", MD),
    # (W1334 part O4a: the clear of the transforms under the base's own text is gone — R4; the mutant drops them under ANY base)
    ("mode_answer_layout_dropped", "omcid_config.c", "\tc->xf.id = &c->id;   /* profile-mutant:shape_owner_xf */",
     "\tif (d) {\n\t\tc->xf.prx126 = false;\n\t\tc->xf.slot = -1;\n\t\tc->xf.ip_hosts = 0;\n\t}\n\tc->xf.id = &c->id;", MD),
    ("mode_probe_not_faked", "omcid_accept.c", "\tif (is_probe(m->action))\n\t\treturn fake_probe(mib, m, rsp, res);",
     "\tif (is_probe(m->action))\n\t\treturn false;", MD),
    ("mode_probe_row_ignored", "omcid_accept.c", "\tif ((row = omcid_persona_refusal(m->class_id, m->action)) != NULL)\n",
     "\tif ((row = omcid_persona_refusal(m->class_id, m->action)) != NULL && 0)\n", MD),
    # W1091: the refusal rows and the class sets are the STOCK ONT's (the device / the stack in force) — each rule off in turn
    ("mode_known_ignored", "omcid_persona.c", "\t\t\tin = in || in_sorted(q->known, q->nknown, cls);", "\t\t\tin = true;", MD),
    ("mode_stack_unselected", "omcid_profile.c", "\tif (!s && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)", "\tif (0)", MD),
    # TASKS #707: the stack's OMCC version (Huawei's 0x85) — read, presented after the device's, never over the owner's
    ('mode_stack_omcc_unread', 'omcid_library.c',
     '\treturn cells_of(c, o, p, true) && modes_of(c, o, p) && facts_of(c, o, p);',
     '\treturn modes_of(c, o, p) && facts_of(c, o, p);', 'mode'),
    ('mode_stack_omcc_not_presented', 'omcid_config.c',
     '\tif ((x = pr->cell[omcid_prof_row("omcc")].cell))\n\t\tid->omcc = (int)omcid_cell_num(x);',
     '\tif ((x = pr->cell[omcid_prof_row("omcc")].cell) && omcid_prof_from(pr, "omcc") != OMCID_BY_FAMILY)\n\t\tid->omcc = (int)omcid_cell_num(x);', 'mode'),
    ('mode_stack_omcc_over_device', 'omcid_profile.c',
     '\tsw = p->cell_sw[l][row];\n\tif (sw == 2)\n\t\treturn NULL;',
     '\tsw = p->cell_sw[l][row];\n\tif (sw == 2 || (row == omcid_prof_row("omcc") && p->layer[l].doc->kind == OMCID_PK_MODEL))\n\t\treturn NULL;', 'mode'),
    ('mode_stack_omcc_over_owner', 'omcid_config.c',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK && !str_eq(uci, "gpon.onu.omcc_version");', 'mode'),
    ('mode_omcc_refused_not_as_empty', 'omcid_config.c',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */',
     '\treturn t[0] && (str_eq(uci, "gpon.onu.omcc_version") || gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK);', 'mode'),
    ("mode_stack_rows_ignored", "omcid_persona.c",
     "\tfor (u32 l = 0; l < p->nlayer; l++) {\n\t\tconst struct omcid_persona *q = omcid_prof_layer(p, l);\n\t\tfor (u32 i = 0; i < q->nrefusals; i++) {",
     "\tfor (u32 l = 0; l < p->nlayer && p->layer[l].doc->kind != OMCID_PK_FAMILY; l++) {\n\t\tconst struct omcid_persona *q = omcid_prof_layer(p, l);\n\t\tfor (u32 i = 0; i < q->nrefusals; i++) {", MD),
    ("mode_defaults_dropped", "omcid_accept.c", "\tacc_image(&tmp);   /* persona-mutant:probe_image */",
     "\tmemset(tmp.data, 0, sizeof tmp.data);", MD),
    ("mode_layout_dropped", "omcid_accept.c",
     "\t\treturn lc && lc->cls.attrs ? &lc->cls : NULL;   /* persona-mutant:store_entry_layout */", "\t\treturn NULL;", MD),
    ("mode_oem_result_dropped", "omcid_accept.c", "\trsp->content[0] = (u8)r->result;\n\treturn true;", "\treturn false;", MD),
    ("mode_write_unknown_stored", "omcid_accept.c",
     "\t\tif (!omcid_persona_known(m->class_id))\n\t\t\treturn false;\n\t\tif (oem_absent(mib, m, rsp, res))",
     "\t\tif (0)\n\t\t\treturn false;\n\t\tif (oem_absent(mib, m, rsp, res))", MD),
    ("mode_default_device_replaces", "omcid_persona.c",
     "bool omcid_prof_own_rule(const struct omcid_profile *p) { return p && p->unsupported != OMCID_UNSUP_DEFAULT; }",
     "bool omcid_prof_own_rule(const struct omcid_profile *p) { return p && p->base; }", MD),
    ("mode_probe_unrecorded", "omcid_accept.c", "\t}\n\tomcid_persona_note(m, res);\n\treturn true;\n}\n\n/* -----",
     "\t}\n\treturn true;\n}\n\n/* -----", MD),
    ("mode_probe_mask_uncut", "omcid_accept.c", ": asked & keep);", ": asked);", MD),
    ("mode_probe_test_refused", "omcid_accept.c",
     "\tif (m->action == OMCI_ACT_TEST || (!tmp.cls && m->action == OMCI_ACT_GET_NEXT))",
     "\tif (m->action == OMCI_ACT_TEST)\n\t\treturn false;\n\tif (!tmp.cls && m->action == OMCI_ACT_GET_NEXT)", MD),
    ("mode_set_get_incoherent", "omcid_accept.c", "if (e->kind != ACC_CREATED && e->kind != ACC_CONFIGURED)",
     "if (e->kind != ACC_CREATED)", MD),
    ("mode_res_unmarked", "omcid_api_gem.c",
     "\t\tint rc = ctx->dev_issue(ctx, cmd, data, size);\n\t\tif (rc < 0)\n\t\t\tomcid_resource_mark(OMCID_RES_DRIVER);",
     "\t\tint rc = ctx->dev_issue(ctx, cmd, data, size);\n\t\tif (rc < 0)\n\t\t\t;", MD),
    ("mode_res_mem_unmarked", "omcid_rows.c", "\tomcid_resource_mark(OMCID_RES_MEMORY);", "\t;", MD),
    ("mode_res_answered_done", "omcid_persona.c",
     "\t\trefusal(m, r->content[0], cause);\n\t\tif (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS)",
     "\t\trefusal(m, r->content[0], cause);\n\t\tif (0)", MD),
    ("mode_res_promisc_refused", "omcid_persona.c",
     "\t\trefusal(m, r->content[0], cause);\n\t\tif (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS)",
     "\t\trefusal(m, r->content[0], cause);\n\t\tif (1)", MD),
    ("mode_res_unrecorded", "omcid_persona.c",
     "\t\trefusal(m, r->content[0], cause);\n\t\tif (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS)",
     "\t\t;\n\t\tif (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS)", MD),
    ("mode_res_not_begun", "omcid_dispatch.c", "\tomcid_resource_begin();", "\t;", MD),
    # W1150: the TV document's derivations — a line without multicast reads nothing; the codes, offsets and modes it words;
    # the reader's cadence; the multicast core's output-only state (report time, leaves, *any* not a source); its bound
    # (the tick's `mc &&` before the counter read is not a mutant: ctr_read reads only multicast services' GEM ports and the LAN
    #  total only when it found one — the same guard twice, so removing either is equivalent; the service test is the one below)
    ("tv_unicast_as_tv", "omcid_tv.c", "static bool tv_svc(const struct omcid_pl_svc *s) { return s->mc && !s->video; }",
     "static bool tv_svc(const struct omcid_pl_svc *s) { return !s->video; }", TV),
    ("tv_ds_action_order", "omcid_tv.c", '{ "as_sent", "strip_tag", "add_tag",', '{ "strip_tag", "as_sent", "add_tag",', TV),
    ("tv_acl_first_offset", "omcid_tv.c", '\t\tip4_json(rb, "first", p0 + 10);', '\t\tip4_json(rb, "first", p0 + 6);', TV),
    ("tv_cadence_ignores_reader", "omcid_tv.c", "\tevery = T.watched ? TV_READ_WATCHED_MS : TV_READ_IDLE_MS;",
     "\tevery = TV_READ_IDLE_MS;", TV),
    ("tv_ubus_marks_no_reader", "omcid_tv.c", "\tT.watched = true;\n\tT.watch_ms = T.now_ms;", "\tT.watched = false;\n\tT.watch_ms = T.now_ms;", TV),
    ("tv_mode_swapped", "omcid_tv.c", '"mode", g->exclude ? "exclude" : "include"', '"mode", g->exclude ? "include" : "exclude"', TV),
    ("tv_present_always", "omcid_tv.c", '\t\trb->boolean(rb->u, "present", nmc > 0);', '\t\trb->boolean(rb->u, "present", true);', TV),
    ("mcc_report_time_kept", "omcid_mcc.c", "\tg->report_ms = omci_mcc_now_ms();", "\t;", TV),
    ("mcc_leaves_uncounted", "omcid_mcc.c", "\t\t\tg_mcc_st.leaves++;", "\t\t\t;", TV),
    ("mcc_any_as_source", "omcid_mcc.c", "\t\tif (ip_is_any(e->sa))\n\t\t\tcontinue;", "\t\tif (0)\n\t\t\tcontinue;", TV),
    # TASKS #750 (W1170): which held groups are TV channels — each address rule, the OLT's list (dynamic, static, a service
    # package's profile), the counts (the document's and the Service Map's, every group not the first 64), the frame counts'
    # reasons, the module's own frames apart
    ("tv_v4_link_local_off", "omcid_tv.c", "\t\tif (da[0] == 224 && da[1] == 0 && da[2] == 0)\n\t\t\treturn \"link_local\";",
     "\t\tif (0)\n\t\t\treturn \"link_local\";", TV),
    ("tv_v4_protocol_off", "omcid_tv.c", "(da[0] == 239 && da[1] == 255 && da[2] == 255 && da[3] == 250)",
     "(da[0] == 239 && da[1] == 255 && da[2] == 255 && da[3] == 251)", TV),
    ("tv_v6_scope_off", "omcid_tv.c", "\t\tif ((da[1] & 0x0fu) <= 2u)\n\t\t\treturn \"link_local\";", "\t\tif (0)\n\t\t\treturn \"link_local\";", TV),
    ("tv_v6_permanent_off", "omcid_tv.c", "\t\tif (!(da[1] & 0x10u))\n\t\t\treturn \"protocol\";", "\t\tif (0)\n\t\t\treturn \"protocol\";", TV),
    ("tv_list_ignored", "omcid_tv.c", "\treturn rows ? \"outside_list\" : NULL;", "\treturn NULL;", TV),
    ("tv_package_list_off", "omcid_tv.c", "\t\t\tlist_add(L, mib, 309, (u16)get_be16(mi->pkg[k] + 10));", "\t\t\t;", TV),
    ("tv_static_acl_off", "omcid_mcc.c", "\t\tconst struct omci_mop_inst *in = omci_mcast_mop(prof->instance);\n\t\tfor (u32 l = 0; in && l < 2; l++) {",
     "\t\tconst struct omci_mop_inst *in = omci_mcast_mop(prof->instance);\n\t\tfor (u32 l = 0; in && l < 1; l++) {", TV),
    ("tv_doc_channels_all", "omcid_tv.c", "\trb->u32(rb->u, \"channels\", c.n);", "\trb->u32(rb->u, \"channels\", n);", TV),
    ("tv_doc_flag_inverted", "omcid_tv.c", "\t\trb->boolean(rb->u, \"tv\", why == NULL);", "\t\trb->boolean(rb->u, \"tv\", why != NULL);", TV),
    ("svc_channels_every_group", "omcid_svc.c", "\treturn omcid_tv_channels(g_mc_mib);",
     "\treturn omci_mcc_groups(NULL, 0);", TV),
    # W1180 (TASKS #754): a service placed nowhere — the frames on its GEM ports (omcid_test_place.c t_svc_un_traffic)
    ("un_never_read", "omcid_svc.c", "\t\tif (!un_counted(s))\n\t\t\tcontinue;\n\t\te = un_ev_find(s->me47);",
     "\t\tif (1)\n\t\t\tcontinue;\n\t\te = un_ev_find(s->me47);", "un traffic"),
    ("un_sent_ignored", "omcid_svc.c", "\t\t\tif (e->rx || e->tx)\n\t\t\t\te->seen = true;",
     "\t\t\tif (e->rx)\n\t\t\t\te->seen = true;", "un traffic"),
    ("un_no_baseline", "omcid_svc.c", "\t\t\te->rx = rx - e->base_rx;", "\t\t\te->rx = rx;", "un traffic"),
    ("un_partial_sum", "omcid_svc.c",
     "\t\t\tok = omci_pm_gemctp_gpix(ctx, s->gem[g].ctp, &gpix) == 0 && omci_api_gem_frames_total_get(ctx, gpix, &r, &t) == 0;",
     "\t\t\t(void)(omci_pm_gemctp_gpix(ctx, s->gem[g].ctp, &gpix) == 0 && omci_api_gem_frames_total_get(ctx, gpix, &r, &t) == 0);",
     "un traffic"),
    ("un_any_service", "omcid_svc.c", "\treturn !s->mc && !s->video && !s->unbridged && s->absent_uni && s->ngem > 0",
     "\treturn !s->mc && !s->video && !s->unbridged && s->ngem > 0", "un traffic"),
    ("un_tx_as_rx", "omcid_api_pm.c", "\t*tx_frames = get64(w, 1u + GEM_TX_FRAMES / 4u);",
     "\t*tx_frames = get64(w, 1u + GEM_RX_FRAMES / 4u);", "un traffic"),
    ("un_state_unlatched", "omcid_svc.c", "\t\t\tif (!e->based || rx < e->base_rx || tx < e->base_tx) {\n\t\t\t\te->base_rx = rx;",
     "\t\t\tif (!e->based || rx < e->base_rx || tx < e->base_tx) {\n\t\t\t\te->seen = false;\n\t\t\t\te->base_rx = rx;",
     "un traffic"),
    ("mcc_bad_reason_lost", "omcid_mcc.c", "\t\t\tg_mcc_st.why[rc - 1]++;", "\t\t\t;", TV),
    ("mcc_bad_type_as_proto", "omcid_mcc.c", "\t\treturn PK_BAD(OMCI_MCC_BAD_TYPE);", "\t\treturn PK_BAD(OMCI_MCC_BAD_NOT_IGMP);", TV),
    ("mcc_bad_type_unnamed", "omcid_mcc.c", "\t\tg_mcc_st.last_type = msg()[0];", "\t\tg_mcc_st.last_type = 0;", TV),
    ("mcc_bad_direction_as_type", "omcid_mcc.c", "\t\treturn PK_BAD(OMCI_MCC_BAD_DIRECTION);", "\t\treturn PK_BAD(OMCI_MCC_BAD_TYPE);", TV),
    ("tv_65531_acl_off", "omcid_mcc.c", "\t} else if (prof->class_id == 65531) {\n\t\tconst struct omci_emop_inst *in",
     "\t} else if (0) {\n\t\tconst struct omci_emop_inst *in", TV),
    ("mcc_own_as_malformed", "omcid_mcc.c", "void omci_mcc_own_frame(void) { g_mcc_st.own++; }",
     "void omci_mcc_own_frame(void) { g_mcc_st.malformed++; }", TV),
    # W1158 (TASKS #738): the ledger of what the OLT asked — each observation, each reason, the `after`, the bounds, the record
    ("asked_cli_recorded", "omcid_dispatch.c", "\tomcid_notify_rx(&m);\n\tif (olt) {", "\tomcid_notify_rx(&m);\n\tif (1) {", AS),
    ("asked_served_unmarked", "omcid_dispatch.c", "\t\tg_ob.served = true;", "\t\t;", AS),
    # W1189 (package C2; TASKS #739 item 6 before it): THE FIXED ANSWERS (the owner's gpon.onu.persona_answer rows, then the
    # base's fixed_answers; omcid_test_resolve.c) — the CLI's frames answered by a row; the row not the first step; the
    # ledger not told it was the owner's; the class-wide row winning over the instance's; the base's fixed answer over the
    # owner's row
    ("persona_answer_cli", "omcid_dispatch.c", "\tif (olt) {\n\t\tu8 ar = 0;", "\tif (1) {\n\t\tu8 ar = 0;", "persona resolve R5 answer"),
    ("persona_answer_not_first", "omcid_dispatch.c",
     "\t\tif (omcid_persona_fixed(m.class_id, m.action, m.instance, rmask, &ar, &row)) {   /* profile-mutant:answer_first */",
     "\t\tif (0) {", "persona resolve R5 answer"),
    ("persona_answer_ledger_unmarked", "omcid_dispatch.c", "\t\t\tg_ob.owner = row;", "\t\t\tg_ob.owner = NULL;", "persona resolve R5 answer"),
    ("persona_answer_instance_loses", "omcid_persona.c",
     "\treturn (any_inst ? 0 : 2) + (rmask ? 1 : 0);", "\treturn (rmask ? 1 : 0);", "persona resolve R5 answer"),
    # W1208: the row's attribute MASK ignored (any mask matches); a masked row no more specific than one naming none; a write
    # answered 0 by a fixed answer not counted in the MIB data sync; the request's mask never read
    ("persona_answer_mask_ignored", "omcid_persona.c",
     "\tif ((!any_inst && rinst != inst) || (rmask && rmask != mask))", "\tif (!any_inst && rinst != inst)",
     "persona resolve R5 answer mask"),
    ("persona_answer_mask_loses", "omcid_persona.c",
     "\treturn (any_inst ? 0 : 2) + (rmask ? 1 : 0);", "\treturn (any_inst ? 0 : 2);", "persona resolve R5 answer mask"),
    ("persona_answer_mask_unread", "omcid_dispatch.c",
     "\t\tu16 rmask = m.content_len >= 2 ? get_be16(m.content) : 0;", "\t\tu16 rmask = 0;", "persona resolve R5 answer mask"),
    ("persona_answer_sync_uncounted", "omcid_dispatch.c",
     "\t\t\t\tmib_data_sync_bump(mib);   /* profile-mutant:answer_sync */", "\t\t\t\t;", "persona resolve R5 answer"),
    ("persona_answer_base_first", "omcid_persona.c",
     "\tif (any) {\n\t\t*result = any->result;",
     "\tif (any && !omcid_prof_on(p, OMCID_PF_FIXED, 0)) {\n\t\t*result = any->result;", "persona resolve R5 answer"),
    ("asked_rewrite_unmarked", "omcid_dispatch.c",
     "TASKS #689) */\n\t\tg_ob.rewritten = true;", "TASKS #689) */\n\t\t;", AS),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("asked_rewrite_end_unmarked", "omcid_dispatch.c",
     "omcid_persona_answer(mib, &em, &r)) {   /* (M22: the word answers) */\n\t\tg_failed = false;\n\t\tg_ob.rewritten = true;\n",
     "omcid_persona_answer(mib, &em, &r)) {   /* (M22: the word answers) */\n\t\tg_failed = false;\n", AS),
    ("asked_cause_unread", "omcid_dispatch.c", "\t\tg_ob.cause = omcid_resource_cause();", "\t\t;", AS),
    ("asked_retx_unhooked", "omcid_core.c", "\t\t\tomcid_asked_retx((u16)((u32)frame[0] << 8 | frame[1]));", "\t\t\t;", AS),
    ("asked_own_entity_dropped", "omcid_asked.c", "\t\t\tw = OMCID_WHY_OWN_ENTITY;", "\t\t\tw = why_of_code(o->result);", AS),
    ("asked_oem_refuses_dropped", "omcid_asked.c", "\t\t\tw = OMCID_WHY_OEM_REFUSES;", "\t\t\tw = why_of_code(o->result);", AS),
    ("asked_oem_lacks_dropped", "omcid_asked.c", "\t\t\tw = OMCID_WHY_OEM_LACKS_CLASS;", "\t\t\tw = why_of_code(o->result);", AS),
    ("asked_promisc_as_kept", "omcid_asked.c", "is_write(o->action) && (!promiscuous() || o->kept) ?", "is_write(o->action) ?", AS),
    ("asked_after_retry_as_moved", "omcid_asked.c", "\t\t\tsat_inc(&p->retried);", "\t\t\tsat_inc(&p->moved_on);", AS),
    ("asked_reset_credit_dropped", "omcid_asked.c", "\t\t\tsat_inc(&g_row[g_last_ref].last_before_reset);", "\t\t\t;", AS),
    ("asked_reset_credit_kept", "omcid_asked.c", "\t\tg_last_ref = -1;\n\t}\n\tkind", "\t}\n\tkind", AS),
    ("asked_refused_evicted", "omcid_asked.c", "\t\t\tif (g_row[i].kind == OMCID_ASK_CARRIED_OUT && (old", "\t\t\tif (1 && (old", AS),
    ("asked_class_fifo", "omcid_asked.c", "\t\t\tif (g_cls[i].touch < g_cls[old].touch)", "\t\t\tif (0)", AS),
    ("asked_reads_uncounted", "omcid_asked.c", "\t\tmask_count(c->read, mask);", "\t\t;", AS),
    ("asked_test_select_dropped", "omcid_asked.c", "\t\t\tc->test_sel[c->ntest++] = sel;", "\t\t\tc->ntest++;", AS),
    ("asked_instances_unkept", "omcid_asked.c", "\t\tr->inst[r->ninst++] = inst;", "\t\tr->ninst++;", AS),
    # W1334 part O6g: a class name taken from the model in force (an installed document's text) instead of omcid's compiled model
    ("asked_name_from_model", "omcid_asked.c", "\tconst struct omcid_model_class *mc = omcid_model_find(cls);\n\treturn mc &&",
     "\tconst struct omcid_model_class *mc = omcid_model_find(cls);\n\tconst struct me_class *pc = omcid_persona_class(cls);\n"
     "\tif (pc && pc->name && pc->name[0])\n\t\treturn pc->name;\n\treturn mc &&", AS),
    ("asked_upload_result_read", "omcid_asked.c", "\tif (!r || !r->clen || no_result_byte(action))", "\tif (!r || !r->clen)", AS),
    ("asked_held_read_dropped", "omcid_accept.c", "\t\t\t\tread = true;", "\t\t\t\t;", AS),
    ("asked_held_read_unmarked", "omcid_dispatch.c", "\t\t\tg_ob.held_read = omcid_accept_after(", "\t\t\t(void)omcid_accept_after(", AS),
    # TASKS #735 / #736 (W1159): the stock ONT's quirks on a stack, its attribute access / absent attributes of a modelled class,
    # and the FGW6's presented ME 7, ME 336, ME 347 and self-test reading
    # W1162 x W1163: a fixed answer must keep the profile's extended frame (finish shapes it only while the OLT frame is known)
    ("mode_owner_answer_unshaped", "omcid_dispatch.c",
     "extended lengths in force, W1163) */\n\t\t\treturn finish(&r, rsp, rsp_cap, &out_len);",
     "extended lengths in force, W1163) */\n\t\t\tg_olt_msg = NULL;\n\t\t\treturn finish(&r, rsp, rsp_cap, &out_len);", MD),
    ("mode_stack_quirks_ignored", "omcid_profile.c",
     "\t\tif (omcid_prof_on(p, OMCID_PF_POLICY, slot)) {\n\t\t\tp->policy = p->layer[slot / 2u].doc->policy;",
     "\t\tif (omcid_prof_on(p, OMCID_PF_POLICY, slot) && p->layer[slot / 2u].doc->kind != OMCID_PK_FAMILY) {\n\t\t\tp->policy = p->layer[slot / 2u].doc->policy;", AT),
    ("mode_anig_select_checked", "omcid_me_equip.c",
     "bool any = me->class_id == 263 && omcid_persona_quirk(OMCID_PQ_ANIG_TEST_ANY);", "bool any = false;", AT),
    ("mode_anig_any_class", "omcid_me_equip.c",
     "bool any = me->class_id == 263 && omcid_persona_quirk(OMCID_PQ_ANIG_TEST_ANY);",
     "bool any = omcid_persona_quirk(OMCID_PQ_ANIG_TEST_ANY);", AT),
    # (W1381, W1334 §5.5 Part 2: the policy is ONE struct, the first layer in force's — so a later layer left on changes no
    # VALUE where the model states its own; the mutant moved to the persona suite, whose R5 checks read the layer each policy
    # statement is judged in, and the owner's strict rule shutting the family's out)
    ("persona_resolve_policy_layers_on", "omcid_profile.c",
     "\tunit_resolve(p, OMCID_PF_POLICY, own, rule_why);", "\t(void)0;", "persona resolve R5"),
    # (W1342: the class fact's access is read by THE accessor, omcid_mib.c omcid_attr_shown — the Set permission asks it)
    ("mode_class_access_ignored", "omcid_mib.c",
     "\tout->writable = ((prop & OMCID_AP_WR) || (lc && (lc->wr_on & bit))) && !(lc && (lc->wr_off & bit));   /* persona-mutant:shown_writable */",
     "\tout->writable = (prop & OMCID_AP_WR) != 0;", MD),
    ("mode_class_fact_strict_leak", "omcid_profile.c",
     "\t[OMCID_PF_CLASSES]  = { U_ROW, C_FAMILY, NO_BESIDE, 1 },", "\t[OMCID_PF_CLASSES]  = { U_ROW, C_NONE, NO_BESIDE, 1 },", MD),
    ("persona_upload_absent_ignored", "omcid_mib.c",
     "\t\t\t!(lu && ((lu->absent | lu->not_uploaded) & bit));   /* persona-mutant:shown_uploaded */", "\t\t\ttrue;", PE),
    # TASKS #748 (W1171): the G-010G-R as CIG's MecMgr answers — a class outside its class set 4 before any handler
    # (unknown_class_4), an absent instance 5, never faked or stored (absent_instance_5), ONU-G 10-12 uploaded at 0xA0 (present),
    # ME 40 a class of no attribute (the loader's empty attrs)
    ("mode_unknown_class_4_off", "omcid_dispatch.c",
     "\tif (olt && omcid_persona_unknown(m.class_id, m.action, &uword)) {", "\tif (0) {", MD),
    # W1372 (W1334 §5.5, Part 2): a mutant per policy slot value — unknown_class 4 (the G-010G-R's class outside its set: 4) and
    # table_with_others all (the FGW6's #771 Get 171 0x4400) never read; the get_undefined words: get_undef_* above, absent_instance
    # 5 below, unsupported refuse / success: mode_own_lenient, mode_res_*
    ("mode_slot_unknown_class_4_off", "omcid_persona.c",
     "\tif (w == OMCID_UC_DEFAULT || omcid_persona_known(cls))   /* request-mutant:cu_known */",
     "\tif (w != OMCID_UC_0 || omcid_persona_known(cls))", MD),   # (W1334 C5: the word 4 read as no word; 0 still read)
    ("persona_slot_table_all_off", "omcid_table.c",
     "omcid_persona_slot(OMCID_POL_TABLE_WITH_OTHERS) == OMCID_TW_ALL", "omcid_persona_slot(OMCID_POL_TABLE_WITH_OTHERS) == 0xff",
     "persona answers: #771"),
    ("mode_absent_inst_5_off", "omcid_accept.c",
     "\tif (omcid_persona_slot(OMCID_POL_ABSENT_INSTANCE) != OMCID_AI_5 || m->action == OMCI_ACT_CREATE ||", "\tif (1 ||", MD),
    ("mode_absent_inst_5_probe_faked", "omcid_accept.c",
     "\n\tif (oem_absent(mib, m, rsp, res))\n\t\treturn true;", "\n\tif (0)\n\t\treturn true;", MD),
    ("mode_absent_inst_5_write_stored", "omcid_accept.c",
     "\t\tif (oem_absent(mib, m, rsp, res))\n\t\t\treturn true;", "\t\tif (0)\n\t\t\treturn true;", MD),
    ("mode_absent_inst_5_creates_too", "omcid_accept.c", "|| m->action == OMCI_ACT_CREATE ||\n\t    (res != OMCI_MR_UNKNOWN_ME",
     "||\n\t    (res != OMCI_MR_UNKNOWN_ME", MD),
    ("persona_upload_present_ignored", "omcid_mib.c",
     "\t\t\t(((ma ? ma->omcc_mask : 0xffffu) & omcid_omcc_mask(mib ? mib->ctx : NULL)) || (lu && (lu->present & bit))) &&",
     "\t\t\t(((ma ? ma->omcc_mask : 0xffffu) & omcid_omcc_mask(mib ? mib->ctx : NULL))) &&", PE),
    ("persona_lib_present_unread", "omcid_library.c",
     "\t\t\t\treturn fail(c, \"%s: an attribute both absent and present\", what);\n\t\t\tomcid_library_attr_present(lc, (u8)n);",
     "\t\t\t\treturn fail(c, \"%s: an attribute both absent and present\", what);\n\t\t\t;", PE),
    # W1342 (W1334 step 2, TASKS #782): THE accessor reading omcid's class (stock2's model) for each property — supported (the
    # OEM's class has it), readable, writable, set by create, the class's MEs in the upload; the absent-instance answer without
    # the closed instance set (W1333 M2); the derived class dropping the OEM's appended attributes, driving them, or ME 7 not
    # storing the model's cell
    ("persona_shown_supported_model", "omcid_mib.c",
     "\tsupported = !(prop & OMCID_AP_NOT_SUPP) || (lc && (lc->present & bit));   /* persona-mutant:shown_supported */",
     "\tsupported = !(prop & OMCID_AP_NOT_SUPP);", SH),
    ("persona_shown_readable_model", "omcid_mib.c",
     "\tout->readable = ((prop & OMCID_AP_RD) || (lc && (lc->rd_on & bit))) && !(lc && (lc->rd_off & bit));   /* persona-mutant:shown_readable */",
     "\tout->readable = (prop & OMCID_AP_RD) != 0;", SH),
    # W1334 §5.2.1 F4: the readable mask is two-sided — rd_on (the OEM's R where omcid's model is write-only) ignored by the Get
    # pre-check, by the upload, or never set by the loader
    ("persona_shown_rd_on_ignored", "omcid_mib.c",
     "\tout->readable = ((prop & OMCID_AP_RD) || (lc && (lc->rd_on & bit))) && !(lc && (lc->rd_off & bit));   /* persona-mutant:shown_readable */",
     "\tout->readable = (prop & OMCID_AP_RD) && !(lc && (lc->rd_off & bit));", SH),
    ("persona_shown_upload_rd_on_ignored", "omcid_mib.c",
     "\t\t\t((prop & OMCID_AP_RD) || (lu && (lu->rd_on & bit))) && !(lu && (lu->rd_off & bit)) &&   /* persona-mutant:shown_upload_rd */",
     "\t\t\t(prop & OMCID_AP_RD) && !(lu && (lu->rd_off & bit)) &&", SH),
    ("persona_lib_rd_on_unset", "omcid_library.c",
     "\tlc->rd_on = (u16)((b & ACC_R) && !model_rd ? lc->rd_on | bit : lc->rd_on & ~bit);",
     "\t(void)model_rd;", SH),
    ("persona_shown_writable_model", "omcid_mib.c",
     "\tout->writable = ((prop & OMCID_AP_WR) || (lc && (lc->wr_on & bit))) && !(lc && (lc->wr_off & bit));   /* persona-mutant:shown_writable */",
     "\tout->writable = (prop & OMCID_AP_WR) != 0;", SH),
    ("persona_shown_sbc_model", "omcid_mib.c",
     "\tout->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));   /* persona-mutant:shown_sbc */",
     "\tout->set_by_create = (prop & OMCID_AP_SBC) != 0;", SH),
    # W1334 §5.2.1 F1: the class's own upload entry is the module's rule — the mutant is c63be964's reading, "a stated class
    # uploads the module's own instances" (the LCT's 83:257 under the G-010G-R)
    ("persona_shown_class_upload_stated", "omcid_mib.c",
     "\t\tout->uploaded = !(mc && (mc->flags & (OMCID_MP_NO_UPLOAD | OMCID_MP_PM | OMCID_MP_PM_INTERNAL)));   /* persona-mutant:shown_class_upload */",
     "\t\tout->uploaded = lc || !(mc && (mc->flags & (OMCID_MP_NO_UPLOAD | OMCID_MP_PM | OMCID_MP_PM_INTERNAL)));", SH),
    ("persona_absent_not_closed", "omcid_accept.c",
     "\tif (!omcid_persona_instances_closed(mib, m->class_id, m->instance))   /* persona-mutant:absent_closed */\n\t\treturn false;\n",
     "", CL),
    ("persona_derived_dropped", "omcid_library.c", "\t\tif (nadd) {\n\t\t\t/* the DERIVED class:", "\t\tif (0) {\n\t\t\t/* the DERIVED class:", SH),
    ("persona_derived_driven", "omcid_mib.c",
     "\t\tif (!(lib && (lib->added & omci_attr_bit(cls->attrs[i].number))) &&",
     "\t\tif (1 &&", SH),
    ("persona_swcell_not_stored", "omcid_me_swimage.c",
     "\t\t\t\tmemcpy(me->data + at->offset, sc->product_code, sizeof sc->product_code);   /* persona-mutant:swcell_pc */",
     "\t\t\t\t(void)0;", SH),
    ("persona_lib_empty_attrs_refused", "omcid_library.c", "\t\tif (!jv_is(v, '[') || na > 16u)",
     "\t\tif (!jv_is(v, '[') || !na || na > 16u)", PE),
    ("persona_dyn_pwr_later_off", "omcid_fallback.c",
     "\treturn class_id == 336 && dyn_pwr_later ? 2u : 0u;",
     "\treturn 0u;", PE),
    #@ TASKS #884: the one rule of both layouts (gpon.onu.power_saving never, the default)
    ("persona_dyn_pwr_mode_driven", "omcid_me_equip.c",
     "\tu8 mode = g_ps_olt ? d[1] : 0u;   /* power-saving:the rule */",
     "\tu8 mode = d[1];", D6),
    ('persona_swimage_unpresented', 'omcid_me_swimage.c',
     '\t\tif (!omcid_persona_swimage(img, &ps))\n\t\t\tcontinue;',
     '\t\tif (1)\n\t\t\tcontinue;', 'persona'),
    ("persona_readings_dropped", "omcid_me_equip.c", "\t\tu32 nx = omcid_persona_readings(&xr);",
     "\t\tu32 nx = 0 * omcid_persona_readings(&xr);", PE),
    ("persona_ip6_hidden", "omcid_me_uni.c",
     "\tif (!omcid_omcc_supports(0x300u) && !omcid_persona_shape_in_force())",
     "\tif (!omcid_omcc_supports(0x300u))", PE),
    # TASKS #745 (W1163): an EXTENDED answer's content length as the stock ONT's stack builds it (the persona fact ext_lengths;
    # the dispatcher's finish step). (Its extended-only guard has no mutant: a baseline answer is 32 bytes padded with zeros,
    # and no row's length cuts a non-zero byte of one — an equivalent mutant.)
    ("mode_ext_shape_skipped", "omcid_dispatch.c", "\t\tomcid_persona_ext_shape(g_olt_msg, rsp);", "\t\t;", XL),
    ("mode_ext_values_cut", "omcid_persona.c", "\t\t} else if (!values) {", "\t\t} else {", XL),
    ("mode_ext_result_ignored", "omcid_persona.c",
     "(x->results && (!r->clen || r->content[0] > 9u || !(x->results & (1u << r->content[0]))))", "0", XL),
    # W1164: G.988's lengths where no persona states them (OMCID-FIX(ext lengths g988)) — the table not applied, stock2's
    # 1-byte refused Create in it, the Start download's 3; Huawei's Start / End download 6 / 5 (personas.json; t_persona_library)
    ("mode_ext_g988_unapplied", "omcid_persona.c", "\t\tt = g988_len;\n\t\tn = (u32)ARRAY_LEN(g988_len);", "\t\tt = g988_len;\n\t\tn = 0;", XL),
    ("mode_ext_g988_create_stock2", "omcid_persona.c", "\t{ A_(CREATE), 0, 3 },", "\t{ A_(CREATE), 0, 1 },", XL),
    ("mode_ext_g988_start_dl", "omcid_persona.c", "\t{ A_(SW_DL_START), 0, 3 },", "\t{ A_(SW_DL_START), 0, 6 },", XL),
    ("mode_ext_no_pad", "omcid_persona.c",
     "\t\t\tmemset(r->content + r->clen, 0, x->len - r->clen);\n\t\t\tr->clen = x->len;", "\t\t\t;", XL),
    ("mode_ext_stack_over_device", "omcid_persona.c",
     "\tfor (u32 l = 0; p && l < p->nlayer; l++)\n\t\tif (whole_on(p, OMCID_PF_EXT_LEN, l)) {",
     "\tfor (u32 l = p && p->nlayer ? p->nlayer - 1u : 0u; p && l < p->nlayer; l++)\n\t\tif (whole_on(p, OMCID_PF_EXT_LEN, l)) {", XL),
    ("persona_ext_lengths_unapplied", "omcid_library.c",
     "\tp->ext_len = r;\n\tp->next_len = k;",
     "\t(void)r;\n\t(void)k;", PL),
    ("persona_ext_result_on_count", "omcid_library.c",
     "\t\t\tif (res && (act == OMCI_ACT_GET_ALL_ALARMS || act == OMCI_ACT_MIB_UPLOAD))",
     "\t\t\tif (0)", PL),
    # W1164: a row's result list (ma5671a_own: the result-only refusals 2 / 4 / 5 / 7) kept whole; an empty list refused
    ("persona_ext_result_list_last", "omcid_library.c", "\t\t*out |= (u16)(1u << res);", "\t\t*out = (u16)(1u << res);", PL),
    ("persona_ext_result_list_empty", "omcid_library.c",
     "\tif (!jv_count(y))\n\t\treturn fail(c, \"ext_lengths: a result list names at least one result\");", "", PL),
    # W1189 (package C2): THE RESOLVER, rule by rule (omcid_profile.h R1-R6; omcid_test_resolve.c — each check is named
    # "persona resolve <rule>: ..."): the owner's stack ignored, the base's own stack skipped, a named base counted as the
    # identity's; the base's sample before the owner's label value, the software versions' layers swapped, the owner's answer
    # rule / Dying Gasp rule ignored; a named template losing to the base's own, the base's shape-bound facts under any
    # shape, the base's module_mib ignored; the stack's quirks beside a base that states its own, a quirk / class / attribute
    # row ignored, a row that is no row costing the rows after it; a provisional fact applied automatically, a base chosen by name holding its provisional facts back, a
    # -SCOPE.FACT row ignored; the export not folding the owner's quirk rows into the device
    # W1372 (W1334 §5.5): the family layer — the serial's family not read (the model names none, or no model), the model's
    # own family skipped
    ("persona_resolve_family_serial_unread", "omcid_profile.c",
     "\tif (!s && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)   /* profile-mutant:family_serial */",
     "\tif (0)", "persona resolve R2"),
    ("persona_resolve_stack_base_skipped", "omcid_profile.c",
     "\tif (d && d->family_name && (s = omcid_persona_family_named(d->family_name)) != NULL)   /* profile-mutant:stack_layers */",
     "\tif (0)", "persona resolve R2"),
    ("persona_resolve_base_by_identity", "omcid_profile.c",
     "\t\t\tp->base_by = d ? OMCID_BASE_OWNER : OMCID_BASE_NONE;   /* profile-mutant:base_owner */",
     "\t\t\tp->base_by = d ? OMCID_BASE_IDENTITY : OMCID_BASE_NONE;", "persona resolve R"),
    ('persona_resolve_label_base_first', 'omcid_config.c',
     '\t\t\tif (unit_takes(c, given, f->uci)) {',
     "\t\t\tif (unit_takes(c, given, f->uci) && !(pr->base && f->cell && f->cell[0] == '2' && pr->base->ncells)) {", 'persona resolve R3 label'),
    ('persona_resolve_sw_layers_swapped', 'omcid_config.c',
     '\t\t\t\tfor (u32 k = 0; k < ARRAY_LEN(FALLBACK) && r->from == OMCID_BY_MODULE; k++)',
     '\t\t\t\tfor (u32 k = 0; 0 && k < ARRAY_LEN(FALLBACK) && r->from == OMCID_BY_MODULE; k++)', 'persona resolve R3 label'),
    ("persona_resolve_accept_owner_ignored", "omcid_profile.c",
     "\tif (ps.set >> PP_UNSUPPORTED & 1u) {",
     "\tif (0) {", "persona resolve R3 model"),
    ("persona_resolve_dying_gasp_owner_ignored", "omcid_profile.c",
     "\t\tp->dying_gasp = v;\n",
     "\t\t;\n", "persona resolve R3 model"),
    ("persona_resolve_named_template_loses", "omcid_config.c",
     "\t\tif (named) {\n\t\t\tsnprintf(c->tmpl, sizeof c->tmpl, \"%s%s\", OMCID_CFG_MIBS, c->mib_uci);",
     "\t\tif (named && !(d && d->mib)) {\n\t\t\tsnprintf(c->tmpl, sizeof c->tmpl, \"%s%s\", OMCID_CFG_MIBS, c->mib_uci);",
     "persona resolve R4 (a)"),
    ("persona_resolve_shape_facts_always", "omcid_profile.c",
     "\tif (p->shape_device || l < 0)\n\t\treturn;",
     "\tif (1)\n\t\treturn;", "persona resolve R4 (a)"),
    ("persona_resolve_module_mib_ignored", "omcid_config.c", ": d && d->module_mib && keep ? OMCID_SRC_UCI :", ": 0 ? OMCID_SRC_UCI :",
     "persona resolve R4 (c)"),
    ("persona_resolve_quirks_stack_beside_base", "omcid_profile.c",
     "\t\tif (above)\n\t\t\tlayer_off(p, l, kind, OMCID_PW_OWN_FACT);",
     "\t\tif (above && kind != OMCID_PF_POLICY)\n\t\t\tlayer_off(p, l, kind, OMCID_PW_OWN_FACT);", "persona resolve R5 quirks"),
    ("persona_resolve_refused_row_costs_another", "omcid_profile.c",
     "\t\tif (!omng_prow_parse(kind, item, &r, NULL, 0))\n\t\t\trow_set(l, l->n, OMCID_CS_REFUSED, OMCID_RW_GRAMMAR);\n\t\telse",
     "\t\tif (!omng_prow_parse(kind, item, &r, NULL, 0)) {\n\t\t\trow_set(l, l->n, OMCID_CS_REFUSED, OMCID_RW_GRAMMAR);\n"
     "\t\t\tl->n++;\n\t\t\tbreak;\n\t\t} else", "persona resolve R5 quirks"),
    ("persona_resolve_policy_item_ignored", "omcid_profile.c",
     "\t\t\tp->policy.slot[r] = s->pick[r];   /* (a slot's value is its word's index: omcid_persona.h OMCID_POL_*) */",
     "\t\t\t;", "persona rows: the policy's items"),   # (W1334 part O3: R5's rows apply behaviours alone; a slot item there is `same`)
    ("persona_resolve_class_row_ignored", "omcid_persona.c",
     "\t\t\treturn p->cls[i].access == OMNG_PA_PRESENT;   /* profile-mutant:class_row */",
     "\t\t\tbreak;", "persona resolve R5 class"),
    ("persona_resolve_attr_row_ignored", "omcid_persona.c",
     "\tswitch (r->access) {                     /* profile-mutant:attr_row */",
     "\tswitch (OMNG_PA_PRESENT) {", "persona resolve R5 attr"),
    ("persona_resolve_provisional_applied", "omcid_profile.c",
     "\t\t\t\telse if (cls && !p->layer[l].consent && sw != 1)   /* profile-mutant:provisional */",
     "\t\t\t\telse if (0)", "persona resolve R6"),
    ("persona_resolve_by_name_holds", "omcid_profile.c",
     "\t\t\t\telse if (cls && !p->layer[l].consent && sw != 1)   /* profile-mutant:provisional */",
     "\t\t\t\telse if (cls && sw != 1)", "persona resolve R6"),
    ("persona_resolve_fact_row_aside_ignored", "omcid_profile.c",
     "\t\t\t\tif (sw == 2)\n\t\t\t\t\tp->why[slot][kind] = OMCID_PW_ASIDE;",
     "\t\t\t\tif (0)\n\t\t\t\t\tp->why[slot][kind] = OMCID_PW_ASIDE;", "persona resolve R6 rows"),
    ("persona_resolve_export_quirks_unfolded", "omcid_profile.c",
     "\tif (memcmp(&p->policy, &mstack, sizeof mstack) ||\n\t    (p->policy_slot < OMCID_SLOTS && !is_family(p->layer[p->policy_slot / 2u].doc))) {   /* profile-mutant:fold_quirks */",
     "\tif (0) {", "persona resolve export"),
    # W1164: the classes' VALUE rules (`refuse`) — dropped by the loader, an attribute over 4 bytes taken, result 8 taken,
    # the OLT condition lost
    ("persona_refuse_dropped", "omcid_library.c", "\t\tlc->refuse = rr;\n\t\tlc->nrefuse = (u8)k;", "\t\t(void)rr;", PL),
    ("persona_refuse_wide_attr", "omcid_library.c", "\t\t\t    !(a = attr_of(layout, (u8)n)) || a->size > 4u)",
     "\t\t\t    !(a = attr_of(layout, (u8)n)))", PL),
    ("persona_refuse_result8", "omcid_library.c",
     "!vint(c, y, 1, 9, \"refuse result\", &res) || res == 8)", "!vint(c, y, 1, 9, \"refuse result\", &res))", PL),
    ("persona_refuse_mode_lost", "omcid_library.c",
     "\t\t\tif (member(x, \"mode\", &y) && !mode_ref(c, y, what, &rr[k].mode))\n\t\t\t\treturn false;", "\t\t\t(void)y;", PL),
    # W1344: a class entry's `when` takes a vendor atom (the OLT's maker is a mode, never a release)
    ("persona_when_vendor_accepted", "omcid_library.c", "static const char *const ok[] = { \"olt_version\", \"olt_version_at\", NULL };",
     "static const char *const ok[] = { \"olt_version\", \"olt_version_at\", \"olt_vendor\", \"olt_identified\", NULL };", PL),
    # W1164: the value rule at the Set — not run, run on the CLI too, the OLT condition ignored / the template's unset OLT-G
    # vendor read as another maker's, the answer rewritten by the default policy (a refused value HELD and answered 0), the rule
    # past a short content, the owner's record; the Huawei ONU-G attribute 4 written into the option the module runs
    ("mode_value_rule_skipped", "omcid_me_base.c", "\tif (mib && mib->origin == OMCID_ORIGIN_OLT) {\n\t\ts16 vr",
     "\tif (0) {\n\t\ts16 vr", MD),
    ("mode_value_rule_cli", "omcid_me_base.c", "\tif (mib && mib->origin == OMCID_ORIGIN_OLT) {\n\t\ts16 vr",
     "\tif (mib) {\n\t\ts16 vr", MD),
    ("mode_value_mode_ignored", "omcid_persona.c", "(!x->mode || (int)x->mode - 1 == mode)", "1", MD),
    ("mode_value_olt_spaces", "omcid_olt.c", "\treturn memcmp(v, \"    \", 4) != 0 && memcmp(v, \"\\0\\0\\0\\0\", 4) != 0;",
     "\treturn memcmp(v, \"\\0\\0\\0\\0\", 4) != 0;", MD),
    # W1344 (W1334 step 4): THE ONE NAMED-MODE MECHANISM — the mode read from this session's row, the row read from the kept
    # record, the re-registration not queued / queued on every change, the record written on every Set, a class entry's mode
    # ignored, a section of another mode loaded, the OLT's vendor id in the log line
    ("olt_mode_from_row", "omcid_olt.c", "\treturn omcid_mode_for(p, rec_of(p));   /* olt-mutant:mode_from_build */",
     "\tstruct omcid_olt_id r_;\n\tomcid_olt_row(NULL, &r_);\n\treturn omcid_mode_for(p, &r_);", OLT),
    ("olt_row_from_record", "omcid_persona.c",
     "\tomcid_olt_row(NULL, &row);",
     "\trow = *omcid_olt_kept();", OLT),
    ("olt_rereg_not_queued", "omcid_olt.c",
     "\t\t\tg_hooks->reregister(g_hooks->user, REREG_LINE);   /* olt-mutant:rereg_not_queued */", "\t\t\t;", OLT),
    ("olt_rereg_every", "omcid_olt.c",
     "\t    omcid_mode_for(p->base, &g_kept) != omcid_mode_of(p->base)) {   /* olt-mutant:rereg_every */", "\t    1) {", OLT),
    ("olt_store_every", "omcid_olt.c", "\t\treturn;   /* the same OLT: the record is not written again */", "\t\t;", OLT),
    ("olt_entry_mode_ignored", "omcid_persona.c",
     "\tif (lc->mode && (int)lc->mode - 1 != omcid_mode_of(q))   /* persona-mutant:entry_mode */", "\tif (0)", OLT),
    ("olt_section_every_mode", "omcid_mibfile.c", "\treturn nid ? (any ? 1 : 0) : -1;   /* persona-mutant:mode_section */",
     "\treturn nid ? 1 : -1;", OLT),
    # TASKS #781: the self-description transient instance laid on a model's OWN class at the number (the G-010G-R's
    # HwVoipImageOld at 289 in its CIG mode): a Get of an attribute id answered 0 where the stock ONT holds no such instance
    ("olt_selfdesc_model_class", "omcid_me_selfdesc.c",
     "\tif (!cls || cls->tbl != own)   /* olt-mutant:selfdesc_model_class */", "\tif (!cls || !own)", OLT),
    ("olt_log_names_vendor", "omcid_olt.c",
     "\t\t\tg_hooks->reregister(g_hooks->user, REREG_LINE);   /* olt-mutant:rereg_not_queued */",
     "\t\t{\n\t\t\tchar l_[sizeof REREG_LINE + 8];\n\t\t\tmemcpy(l_, REREG_LINE, sizeof REREG_LINE - 1);\n"
     "\t\t\tmemcpy(l_ + sizeof REREG_LINE - 1, g_kept.vendor, 4);\n\t\t\tl_[sizeof REREG_LINE + 3] = 0;\n"
     "\t\t\tg_hooks->reregister(g_hooks->user, l_);\n\t\t}", OLT),
    # W1334 §5.4.1 (part I1): THE IDENTIFICATION — the walk's order, the kept record ignored, a rule firing after an
    # identification, `while` applied once identified (a MIB reset not reopening), OLT-G leaving it open, the family's list fixed
    # at the build, the identified atom read as "a vendor named", a same-vendor rule rewriting the record, the core not calling
    # it, the loader dropping `while` or the table document's rules, the record's event not read, the household's path running
    ("olt_ident_walk_order", "omcid_olt.c",
     "\tif (p && p->base && p->base->nmodes)\n\t\treturn p->base;\n"
     "\treturn p && p->family && p->family->nmodes ? p->family : NULL;   /* olt-mutant:walk_order */",
     "\tif (p && p->family && p->family->nmodes)\n\t\treturn p->family;\n"
     "\treturn p && p->base && p->base->nmodes ? p->base : NULL;", OLT),
    ("olt_ident_record_ignored", "omcid_olt.c", "\trecord_change(p, &id, r->action, r->cls);", "\t;", OLT),
    ("olt_ident_while_ignored", "omcid_olt.c",
     "\tif (!r || (r->open_only && !(g_epoch && !g_made)))   /* olt-mutant:while_ignored */", "\tif (!r)", OLT),
    ("olt_ident_reset_keeps_closed", "omcid_olt.c", "\t\tg_made = false;   /* olt-mutant:reset_keeps_closed */", "\t\t;", OLT),
    ("olt_ident_olt_g_keeps_open", "omcid_olt.c", "\tg_made = true;               /* olt-mutant:olt_g_keeps_open */", "\t;",
     OLT),
    ("olt_ident_family_at_build", "omcid_olt.c",
     "\treturn p && p->kind == OMCID_PK_FAMILY ? &g_kept : &g_build;   /* olt-mutant:family_at_build */",
     "\treturn &g_build;", OLT),
    ("olt_ident_named", "omcid_olt.c", "\tif (m->ident && id->known != (m->ident == 1))   /* olt-mutant:ident_named */",
     "\tif (m->ident && named != (m->ident == 1))", OLT),
    ("olt_ident_same_vendor_rewrites", "omcid_olt.c",
     "\tif (g_kept.known && !memcmp(g_kept.vendor, id.vendor, 4))   /* olt-mutant:rule_same_vendor */", "\tif (0)", OLT),
    ("olt_ident_not_called", "omcid_core.c", "\tif (parsed)\n\t\tomcid_olt_request(mib, &m);",
     "\tif (0)\n\t\tomcid_olt_request(mib, &m);", OLT),
    ("olt_ident_while_unparsed", "omcid_library.c", "\t\t\te->open_only = true;", "\t\t\t;", OLT),
    ("olt_ident_table_rules_dropped", "omcid_library.c", "\ta->p.nidentify = T->t.p.nidentify;", "\ta->p.nidentify = 0;", OLT),
    ("olt_ident_event_unread", "omcid_olt.c", "\tif (!by_parse(t + 37, e - 37u, &g_kept_act, &g_kept_cls)) {",
     "\tif (0) {", OLT),
    ("olt_ident_household_runs", "omcid_olt.c",
     "\tif (mib->origin != OMCID_ORIGIN_OLT || !moded(p = omcid_profile_get()))",
     "\tp = omcid_profile_get();\n\tif (mib->origin != OMCID_ORIGIN_OLT)", OLT),
    # W1334 §5.4.1 (part I2): THE IDENTIFICATION SHOWN AND CARRIED — kept_olt.by the event before (the record's event not
    # updated at a change), a model's by read from the record now instead of its build's, kept_olt rendered before any
    # identification, the rules left out of the keys or of the export, the OLT-G line not logged or naming the vendor
    ("olt_by_of_change", "omcid_olt.c", "\tg_kept_act = act;   /* olt-mutant:by_of_change */", "\t;", OLT),
    ("olt_by_of_build", "omcid_olt.c", "\treturn now ? g_kept_act : g_build_act;   /* olt-mutant:by_of_build */",
     "\t*cls = g_kept_cls;\n\treturn g_kept_act;", OLT),
    ("olt_kept_before_any", "omcid_olt.c", "\tif (rec->known) {\n\t\tchar by[16];", "\tif (1) {\n\t\tchar by[16];", OLT),
    ("olt_key_without_rules", "omcid_profile.c", "\tk_ident(h, q);   /* olt-mutant:key_without_rules */", "\t(void)q;", OLT),
    ("olt_export_without_rules", "omcid_profile.c",
     "\tif (d->nidentify)\n\t\tx_ident(rb, d);   /* olt-mutant:export_without_rules */", "\tif (0)\n\t\tx_ident(rb, d);", OLT),
    ("olt_g_after_silent", "omcid_olt.c",
     "\t\tomcid_oltreq_log(OMCID_LOG_NOTICE, \"%s\", OLT_G_AFTER_LINE);   /* olt-mutant:olt_g_after_silent */", "\t\t;", OLT),
    ("olt_g_after_names_vendor", "omcid_olt.c",
     "\t\tomcid_oltreq_log(OMCID_LOG_NOTICE, \"%s\", OLT_G_AFTER_LINE);   /* olt-mutant:olt_g_after_silent */",
     "\t\tomcid_oltreq_log(OMCID_LOG_NOTICE, \"%s %.4s\", OLT_G_AFTER_LINE, (const char *)row.vendor);", OLT),
    # (I1, the persona suite: omcid_test_profile.c's tie test) a family entry's mode ignored — the huawei family's 65422 entry
    # then in force on a Huawei OLT: only the tie's "met out of force" check sees it (the tie's expectation reads the same rule)
    ("persona_ident_family_entry_mode_ignored", "omcid_persona.c",
     "\tif (lc->mode && (int)lc->mode - 1 != omcid_mode_of(q))   /* persona-mutant:entry_mode */", "\tif (0)", PP),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("mode_value_answer_rewritten", "omcid_dispatch.c",
     "if (g_olt_msg && !g_ob.oem_value && !g_carry0 && omcid_persona_answer(mib, &em, &r))",
     "if (g_olt_msg && !g_carry0 && omcid_persona_answer(mib, &em, &r))", MD),
    ("mode_value_unrecorded", "omcid_asked.c",
     "\t\telse if (o->oem_value || (policy && !o->served && omcid_persona_refusal(o->cls, o->action)))",
     "\t\telse if (policy && !o->served && omcid_persona_refusal(o->cls, o->action))", MD),
    ("mode_tm_follows_write", "omcid_api_qos.c", "\treturn g ? omcid_onu_g_traff_mgmt_latched() : 0u;",
     "\treturn g ? g->data[26] : 0u;", MD),
    ("mode_tm_update_relatch", "omcid_me_equip.c",
     "\tif (omci_api_onu_g_update(ctx, me->instance, me->data[28], g_traff_mgmt_opt) != 0)\n\t\treturn OMCI_MR_PROC_ERR;\n",
     "\tif (omci_api_onu_g_update(ctx, me->instance, me->data[28], me->data[26]) != 0)\n\t\treturn OMCI_MR_PROC_ERR;\n"
     "\tg_traff_mgmt_opt = me->data[26];\n", MD),
    # W1427 V4 + the owner's decision (2026-11-20), OMCID-FIX(pq scale own): ONU2-G attribute 14 is what the OLT reads, the module
    # runs its own scale — the old behaviour (a model's scale reaching the driver, or scaling the queues) and the architect's
    # proposal the owner did not take (the OLT reads the module's 48) must each fail a check
    ("pq_scale_attr_drives_driver", "omcid_me_equip.c",
     "\treturn omci_api_onu2_g_update(ctx, me->instance, me->data[24], me->data[37], OMCID_PQ_SCALE_OWN) ?",
     "\treturn omci_api_onu2_g_update(ctx, me->instance, me->data[24], me->data[37], get_be16(me->data + 40)) ?", PQS),
    ("pq_scale_attr_scales_queues", "omcid_api_qos.c", "\tu16 sf = g2 ? OMCID_PQ_SCALE_OWN : 0u;",
     "\tu16 sf = g2 ? get_be16(g2->data + 40) : 0u;", PQS),
    ("pq_scale_olt_reads_own", "omcid_me_equip.c",
     "\tif (id && id->product >= 0)\n\t\tset_be16(me->data + 21, (u16)id->product);\n}",
     "\tif (id && id->product >= 0)\n\t\tset_be16(me->data + 21, (u16)id->product);\n\tset_be16(me->data + 40, OMCID_PQ_SCALE_OWN);\n}", PQS),
    # the ruling on the second reader's F1 (2026-11-21): the old scale reaching ONLY the getter of ME 277 attributes 2 / 3 (the
    # queues programmed at 48, read at the model's 1: AOCK67's, the MitraStar's and the Technicolor's 0xffff) — caught by
    # t_qos_pq_scale_answers, which compares the answers the OLT receives with and without a model
    ("pq_scale_attr_reads_sizes", "omcid_api_qos.c",
     "\tu32 scale = 1, m, v;\n\tint rc = omci_api_priority_scale_get(ctx, &scale);\n",
     "\tu32 scale = 1, m, v;\n\tstruct me *g2_ = ctx && ctx->mib ? mib_me_find(ctx->mib, 257, 0) : NULL;\n\tint rc = 0;\n"
     "\tscale = g2_ ? get_be16(g2_->data + 40) : OMCID_PQ_SCALE_OWN;\n", PQS),
    # TASKS #746 (W1163): the default policy's store grows under the memory floor (omcid_rows); a growth refused is a resource
    # refusal; a MIB rebuild gives the mapping back
    ("accept_store_no_growth", "omcid_accept.c",
     "\t\tif (omcid_rows_fit(&g_store, (n + 1u) * (u32)sizeof *e, \"the store of the OLT's requests the module keeps\") != 0) {",
     "\t\tif (1) {", AC),
    ("accept_store_growth_unrecorded", "omcid_persona.c",
     "\t\tif (!done && !cause && (cause = omcid_resource_cause()) != OMCID_RES_NONE)\n\t\t\trefusal(m, r->content[0], cause);",
     "\t\t;", AC),
    ("accept_store_kept_at_reset", "omcid_accept.c", "\tomcid_rows_free(&g_store);",
     "\tif (g_store.p)\n\t\tmemset(g_store.p, 0, g_store.bytes);", AC),
    # TASKS #736 (W1163): ME 347 attribute 15 (OMCID-FIX(ipv6 host relay options))
    ("ip6h_relay_options_dropped", "omcid_me_uni.c",
     "\t{ 15,  2, 236, 1, 1, \"Relay agent options\" },", "", R15),
    # TASKS #717 (W1187, OMCID-FIX(owner delivery first); omcid_test_place.c t_place_owner_delivery on kytech's ALCL line): the
    # owner's rows programmed in the vendor's order (not first), the OLT's other downstream rules of an owned VID kept, the
    # re-program when only the owner set changed skipped, the in-force verdict read off the rows written instead of the walk,
    # the service's delivery read off the pairs instead of the walk, a priority-tagged downstream frame not counted untagged
    ("deliver_owner_not_first", "omcid_me_vlan.c", "\t\t\tif (mine != (pass == 0u))\n\t\t\t\tcontinue;",
     "\t\t\tif (pass == 0u)\n\t\t\t\tcontinue;", "deliver first"),
    ("deliver_ds_kept", "omcid_me_vlan.c", "\t\t\tif (!mine && ev_ds_keys(ds, vids, nv))", "\t\t\tif (0 && ev_ds_keys(ds, vids, nv))",
     "deliver tagged: a double-tagged"),
    ("deliver_no_sync", "omcid_me_vlan.c", "\tif (n == in->nown && !memcmp(own, in->own, n * 16u) && ndrop == in->ndrop && !memcmp(drop, in->drop, ndrop * sizeof drop[0]))\n\t\treturn;",
     "\treturn;", "deliver held"),
    ("deliver_verdict_from_rows", "omcid_place.c", "\tif (owner_delivers(r, rp, olt, op, &rx, &tx) != 0)\n\t\treturn true;",
     "\tif (1)\n\t\treturn true;", "deliver two"),
    ("deliver_choice_from_pairs", "omcid_place.c", "\tif (yes && s->d_olt_vid >= 0 && strcmp(s->delivered, \"unknown\")) {",
     "\tif (0) {", "deliver tagged: delivery"),
    ("deliver_prio_tag_not_untagged", "omcid_place.c",
     "\t\treturn ds && o.vid[0] == 0 ? PL_OUT_UNTAGGED : (s32)o.vid[0];", "\t\treturn (s32)o.vid[0];", "deliver none"),
    # TASKS #717 (W1200, the r680 review's M1; omcid_test_place.c t_place_delivery_priority): the delivery walked with priority 0
    # only (downstream: the pairs' explicit treatment priorities; upstream: the router-side priority of the pairs giving the walked
    # form), samples that disagree taken anyway, the owner's setting walked without its own priorities or off the pairs, and a
    # priority the walk cannot tell (copied from a tag a one-tag frame lacks) turned into "another form" again
    ("deliver_prio_ds_zero", "omcid_place.c", "\t\tone = p_walk(1, v, s->us[k].pcp);", "\t\tone = p_walk(1, v, -1);",
     "deliver prio A"),
    ("deliver_prio_us_zero", "omcid_place.c", "\t\tif (p_walk(0, rx, s->us[k].rpcp) != v)", "\t\tif (p_walk(0, rx, -1) != v)",
     "deliver prio F3"),
    ("deliver_prio_samples_differ", "omcid_place.c", "\t\tif (down && one != rx)\n\t\t\treturn PL_OUT_UNKNOWN;",
     "\t\tif (0)\n\t\t\treturn PL_OUT_UNKNOWN;", "deliver prio two"),
    ("deliver_prio_owner_zero", "omcid_place.c", "owner_delivers(own, orp, s->d_olt_vid, oop, &orx, &otx) == 1",
     "owner_delivers(own, -1, s->d_olt_vid, -1, &orx, &otx) == 1", "deliver prio E4"),
    ("deliver_prio_owner_by_pairs", "omcid_place.c", "\t\tif (!mine)\n\t\t\trx = svc_walk(s);",
     "\t\tif (1)\n\t\t\trx = svc_walk(s);", "deliver prio B4"),
    ("deliver_prio_walker_other", "omcid_me_vlan.c", "\t\tif (vid < 0 || r.ntags >= 2)\n\t\t\treturn -2;",
     "\t\tif (vid < 0 || pcp == (s32)OMCID_EV_PCP_UNKNOWN || r.ntags >= 2)\n\t\t\treturn -2;", "deliver prio E3b"),
    # W1327, the user's rule (2026-11-16): a value the owner set wins; the profile in force — automatic or chosen — gives the
    # default only (omcid_test_resolve.c t_persona_resolve_owner_wins, omcid_test_swdl.c t_persona_precedence_me7). Each mutant
    # lets the profile overwrite the owner's value: its ME 7 picture over his typed version at the ME (a Get, the upload), the
    # picture or the sample over it in the resolver, and a base chosen automatically / by name over it
    ("persona_precedence_me7_picture_wins", "omcid_me_swimage.c",
     "\tif (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))",
     "\tif (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)) || omcid_persona_swimage(img, &(struct omcid_persona_swimg){ 0 }))",
     "persona precedence me7"),
    # (W1334 §5.6 part O2: re-aimed at THE FIVE LAYERS — the unit's version options through THE validator, the TM option the
    # custom profile's cell 256.4)
    ('persona_precedence_picture_over_owner', 'omcid_config.c',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK && !(strstr(uci, "omcid_version") && c->prof.base && omcid_persona_picture(c->prof.base));', 'persona precedence'),
    ('persona_precedence_sample_over_owner', 'omcid_config.c',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK && !(strstr(uci, "omcid_version") && c->prof.base && omcid_persona_cell(c->prof.base, 7, 0, 1));', 'persona precedence'),
    ('persona_precedence_auto_base_over_owner', 'omcid_config.c',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK && !(strstr(uci, "omcid_version") && c->prof.base_by == OMCID_BASE_IDENTITY);', 'persona precedence'),
    ('persona_precedence_chosen_base_over_owner', 'omcid_config.c',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */',
     '\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK && !(strstr(uci, "omcid_version") && c->prof.base_by == OMCID_BASE_OWNER);', 'persona precedence'),
    ('persona_precedence_tm_auto_base_over_owner', 'omcid_config.c',
     '\t\t\tif (r->from == OMCID_BY_MODULE && r->own.store == OMCID_BY_PROFILE && r->own.taken)   /* profile-mutant:cell_loop_profile */',
     '\t\t\tif (r->from == OMCID_BY_MODULE && r->own.store == OMCID_BY_PROFILE && r->own.taken && !(pr->base && pr->base_by == OMCID_BASE_IDENTITY))',
     'persona precedence'),
    # W1334 §5.6 (part O2): THE FIVE LAYERS, each adjacent pair's order undone (omcid_test_resolve.c t_persona_resolve_layers);
    # (unit, profile) is no order the walk can show — C1 keeps their rows apart, so its mutant is C1's, in the validator; (family,
    # module) is persona_ruling_s4_cell_loop_skips_family above
    ("persona_layers_profile_ignored", "omcid_config.c",
     "\t\t\tif (r->from == OMCID_BY_MODULE && r->own.store == OMCID_BY_PROFILE && r->own.taken)   /* profile-mutant:cell_loop_profile */",
     "\t\t\tif (0)", "persona layers"),
    # (W1334 §5.8, W1419 P2: the walk runs for every row; the model over the profile is what is in force taken from `under`)
    ("persona_layers_model_over_profile", "omcid_config.c",
     "\t\t\tif (r->from == OMCID_BY_MODULE && (!f->cell || (r->under && r->under->state == OMCID_CELL_VALUE))) {   /* profile-mutant:in_force_under */",
     "\t\t\tif ((r->from == OMCID_BY_MODULE || r->from == OMCID_BY_PROFILE) && (!f->cell || (r->under && r->under->state == OMCID_CELL_VALUE))) {",
     "persona layers"),
    # W1334 §5.8 (W1419 P2, P3 (a)): THE ONE WALK KEEPS BOTH HALVES (omcid_test_resolve.c t_persona_resolve_halves) — the walk
    # stopping at an owner's value (as until W1419: nothing under him is kept, his equal value is not `same`), and `same` compared
    # against a cell NOT in force (the model's whatever its state: r683's base — a cell he set aside, a held one his switch did not
    # apply)
    ("persona_halves_walk_stops_at_owner", "omcid_config.c",
     "\t\t\tfor (u32 l = 0; omcid_prof_layer(pr, l); l++) {   /* profile-mutant:cell_loop_under */",
     "\t\t\tfor (u32 l = 0; r->from == OMCID_BY_MODULE && omcid_prof_layer(pr, l); l++) {", "persona halves"),
    ("persona_halves_same_not_in_force", "omcid_config.c",
     "\tif (r->under && r->under->state == OMCID_CELL_VALUE) {   /* profile-mutant:same_under */\n\t\tun = r->under->len;\n"
     "\t\tcmp_side(form, omcid_cfg_label_bytes(pr, w, r->under, r->under->bytes, &un, lu), un, uv, sizeof uv, uh, &und);\n\t}",
     "\tunsigned mc = 0, mi = 0, ma = 0;\n"
     "\tconst struct omcid_cell *mx = pr->base && profile_cell_parse(f->cell, &mc, &mi, &ma) ? "
     "omcid_persona_cell(pr->base, (u16)mc, (u16)mi, (u8)ma) : NULL;\n"
     "\tif (mx && mx->state == OMCID_CELL_VALUE) {\n"
     "\t\tcmp_side(form, mx->bytes, mx->len, uv, sizeof uv, uh, &und);\n\t}", "persona halves"),
    ("persona_layers_family_over_model", "omcid_profile.c",
     "\tif (p->base)\n\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->base, omcid_persona_consents(p->base) };   /* profile-mutant:consent */\n\tif (p->family)\n"
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->family, false };",
     "\tif (p->family)\n\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->family, false };\n\tif (p->base)\n"
     "\t\tp->layer[p->nlayer++] = (struct omcid_layer){ p->base, omcid_persona_consents(p->base) };   /* profile-mutant:consent */", "persona layers"),
    ("persona_layers_c1_dropped", "../common/gpon_keys.c",
     "\tif (common) {\n\t\tsnprintf(why, cap, \"%s is set on the unit itself", "\tif (0) {\n\t\tsnprintf(why, cap, \"%s is set on the unit itself",
     "persona layers"),
    # ... and the profile's own rules: a name no section has taken as found (its cells, its base — never the identity's
    # model), the cells not laid on the identity's TM option, the unit's validator undone (C2: a 0x00 before the last byte taken)
    ("persona_r1_section_taken", "omcid_config.c",
     "\t\tc->prof_found = uget(io, path, type, sizeof type) && str_eq(type, \"profile\");   /* profile-mutant:section_found */",
     "\t\tc->prof_found = true;", "persona resolve R1"),
    ("persona_profile_tm_not_laid", "omcid_config.c",
     "\tif ((x = omcid_prof_cell_val(pr, omcid_prof_row(\"tm_option\"), &tmp)))   /* profile-mutant:tm_cell */",
     "\tif (0 && (x = omcid_prof_cell_val(pr, omcid_prof_row(\"tm_option\"), &tmp)))", "persona layers"),
    ("persona_unit_c2_first_byte", "omcid_config.c", "\treturn t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;   /* profile-mutant:unit_takes */", "\treturn t[0] != 0;", "persona resolve R3"),
    # C3 (W1334 §5.6): an owner's cell EQUAL to the model's dropped (the model's then), and its `same` not said
    ("persona_c3_equal_dropped", "omcid_profile.c",
     "\t\t    !omcid_prof_value(f, eq + 1, p->cell[row].own.bytes, &p->cell[row].own.len)) {   /* profile-mutant:prof_cell_taken */",
     "\t\t    !omcid_prof_value(f, eq + 1, p->cell[row].own.bytes, &p->cell[row].own.len) || (row_cell(p->base, row) && "
     "row_cell(p->base, row)->len == p->cell[row].own.len && !memcmp(row_cell(p->base, row)->bytes, p->cell[row].own.bytes, "
     "p->cell[row].own.len))) {", "persona profile C3"),
    # the MODEL's padding (W1334 §5.6: the only padding since gpon.onu.ident_pad is read no more) not laid on the texts in force
    # (W1334 part O9b: the per-label rule is THE LAYING OF A LABEL's, omcid_cfg_label_space — one rule the identity in force and
    # persona.json's label cells read)
    ("persona_pad_equip_never", "omcid_config.c",
     "\treturn which != OMCID_PL_VENDOR && which < OMCID_PL__N && omcid_cfg_pad_space(pr);",
     "\treturn which != OMCID_PL_VENDOR && which != OMCID_PL_EQUIP && which < OMCID_PL__N && omcid_cfg_pad_space(pr);",
     "persona resolve R3 label"),
    ("persona_pad_version_never", "omcid_config.c",
     "\treturn which != OMCID_PL_VENDOR && which < OMCID_PL__N && omcid_cfg_pad_space(pr);",
     "\treturn which != OMCID_PL_VENDOR && which != OMCID_PL_VERSION && which < OMCID_PL__N && omcid_cfg_pad_space(pr);",
     "persona resolve R3 label"),
    # W1334 part O9b: EVERY HEX OF A LABEL CELL IS THE BYTES AS LAID FOR THE OLT (omcid_test_resolve.c
    # t_persona_resolve_label_laid, the OLT's own Get beside the cells) — the vendor id padded (its coordinate has no space form);
    # the cells' model / owner hex laid with 0x00 by the renderer (r683's cv_hex: the view's own padding); the in-force hex the
    # cell's 0x00-padded bytes, not the identity in force; `same` comparing the 0x00-padded texts, not the laid bytes
    ("persona_label_vendor_padded", "omcid_config.c",
     "\treturn which != OMCID_PL_VENDOR && which < OMCID_PL__N && omcid_cfg_pad_space(pr);",
     "\treturn which < OMCID_PL__N && omcid_cfg_pad_space(pr);", "persona resolve label laid"),
    ("persona_cells_label_nul_laid", "omcid_profile.c",
     "\t\tb = omcid_cfg_label_bytes(v->p, w, x, b, &n, pad);   /* persona-mutant:cells_laid */",
     "\t\tmemset(pad, 0, sizeof pad);\n\t\tmemcpy(pad, b, n);\n\t\tb = pad;\n\t\tn = OMCID_PL_LEN[w];",
     "persona resolve label laid"),
    ("persona_cells_in_force_cell_bytes", "omcid_profile.c",
     "\t\tval_hex(rb, &v->row[i].val);   /* persona-mutant:in_force_identity */",
     "\t\tcv_hex(rb, v, -1, NULL, form, ib, in);", "persona resolve label laid"),
    ("persona_cells_same_by_text", "omcid_config.c",
     "\tconst int w = omcid_cfg_label_row(f->id);", "\tconst int w = -1;", "persona resolve label laid"),
    # W1334 part O9c: THE PADDING is persona.base.ident_pad, the padding IN FORCE (omcid_cfg_pad_space, the laying's own
    # predicate) — rendered as a constant; read off the model's raw statement (a model stating `nul` would read space)
    ("persona_base_ident_pad_constant", "omcid_profile.c",
     "\trb->str(rb->u, \"ident_pad\", omcid_cfg_pad_space(p) ? \"space\" : \"nul\");   /* persona-mutant:base_ident_pad */",
     "\trb->str(rb->u, \"ident_pad\", \"nul\");", "persona resolve label laid"),
    ("persona_base_ident_pad_stated", "omcid_profile.c",
     "\trb->str(rb->u, \"ident_pad\", omcid_cfg_pad_space(p) ? \"space\" : \"nul\");   /* persona-mutant:base_ident_pad */",
     "\trb->str(rb->u, \"ident_pad\", p->base && p->base->ident_pad ? \"space\" : \"nul\");", "persona resolve label laid"),
    # ... and the OMCC version in force is the identity in force's (r683's presented[omcc]: THE RUN where no layer gives one, a
    # command line's -o or an argv start's included) — not the cell's (t_request_unsupported_run)
    ("request_omcc_in_force_cell", "omcid_profile.c",
     "\t\tomcid_rb_kstr(rb, \"value\", v->row[i].val.known && v->row[i].val.text[0] ? v->row[i].val.text : NULL);   /* persona-mutant:omcc_in_force */",
     "\t\tcv_text_of(rb, form, r->cell && r->cell->state == OMCID_CELL_VALUE ? r->cell->bytes : NULL, r->cell ? r->cell->len : 0u);",
     REQ),
    # W1334 part O5c (W1421 B5): moved here from the identity matrix, which has no model — an owner's own trailing \0 padding
    # kept under the model's space padding
    ("persona_pad_trailing_zeros_kept", "omcid_config.c", "\twhile (n && !b[n - 1])\n\t\tn--;", "", "persona resolve R3 label"),
    # W1334 part O5c (W1422 L5 / L12): ONE grammar per shape option — THE validator's is the step's
    ("persona_mib_named_refused", "omcid_config.c",
     "\tnamed = c->mib_uci[0] && !c->mib_bad && !str_eq(c->mib_uci, \"auto.ini\");   /* profile-mutant:mib_named_refused */",
     "\tnamed = c->mib_uci[0] && !str_eq(c->mib_uci, \"auto.ini\");", "persona shape halves"),
    ("persona_shape_refused_unsaid", "omcid_profile.c",
     "\tif (omcid_prof_shape_row(n) >= 0 && !opt_valid(f->uci, t)) {   /* profile-mutant:shape_refused */", "\tif (0) {",
     "persona shape halves"),
    ("persona_lib_word_as_typed", "omcid_library.c", "\t\tif (gk_enum_word(opt, t, w, sizeof w))   /* profile-mutant:lib_word_kept */",
     "\t\tif (0)", "persona resolve word case"),
    # W1334 part O5c (W1422 L5): a text THE validator refuses is quoted by no document
    ("ident_doc_quotes_refused", "omcid_config.c",
     "\tomcid_rb_kstr(rb, k, t[0] && gk_check(key, t, NULL, NULL, NULL, 0) == GK_OK ? t : NULL);   /* profile-mutant:doc_unit_quoted */",
     "\tomcid_rb_kstr(rb, k, t[0] ? t : NULL);\n\t(void)key;", ID),
    ("persona_base_option_quotes_refused", "omcid_profile.c",
     "\tomcid_rb_kstr(rb, \"value\", v.uci && !(p->base_bad && p->base_why == OMCID_BB_NAME) ? c->persona_opt : NULL);   /* profile-mutant:base_option_quoted */",
     "\tomcid_rb_kstr(rb, \"value\", v.uci ? c->persona_opt : NULL);", PP),
    ("persona_c3_same_unsaid", "omcid_profile.c", "\t\t\t\tx.state = OMCID_CS_SAME;   /* profile-mutant:cell_same */",
     "\t\t\t\t(void)0;", "persona profile C3"),
    # W1334 §5.6 (part O2, the coordinator's ruling on its STOP 2): ME 7's flags and cells are THE CELL LOOP's — the owner's
    # custom-profile cell ignored (the model's picture alone, as until the ruling), the model's laid over the owner's, the owner's
    # cell laid again over what a download changed (at every read), the product code read from the model alone, and
    # omcid_profile_of (the argv start's and the tests' profile) without the loop (omcid_test_swdl.c t_persona_owner_me7*,
    # t_persona_precedence_me7)
    ("persona_owner_me7_cell_ignored", "omcid_persona.c",
     "\t\tconst struct omcid_cell *x = omcid_prof_cell_val(RUN, omcid_prof_row(ROW[img][a]), &tmp);   /* persona-mutant:swimg_cell */",
     "\t\tconst struct omcid_cell *x = d && omcid_prof_model_on(RUN, OMCID_PF_SWIMG) && omcid_persona_picture(d) ? "
     "omcid_persona_cell(d, 7, (u16)img, (u8)(a + 2u)) : (tmp.len = 0, (const struct omcid_cell *)NULL);", "persona owner me7"),
    ("persona_owner_me7_model_over_owner", "omcid_persona.c",
     "\t\t\t*flag[a] = x->bytes[0];\n\t\t\tany = true;\n\t\t}\n\t}\n\treturn any;",
     "\t\t\t*flag[a] = x->bytes[0];\n\t\t\tany = true;\n\t\t}\n\t}\n"
     "\tif (d && omcid_prof_model_on(RUN, OMCID_PF_SWIMG) && omcid_persona_picture(d))\n"
     "\t\tfor (u32 a = 0; a < 3u; a++)\n\t\t\t*flag[a] = omcid_persona_cell(d, 7, (u16)img, (u8)(a + 2u))->bytes[0];\n\treturn any;",
     "persona owner me7"),
    ("persona_owner_me7_cell_after_download", "omcid_me_swimage.c",
     "\tconst struct omcid_ident *id = omcid_ident_get();\n\tu32 img = img_of(me);\n\tif (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))",
     "\tconst struct omcid_ident *id = omcid_ident_get();\n\tu32 img = img_of(me);\n"
     "\t{\n\t\tstruct omcid_persona_swimg ps;\n\t\tmemset(&ps, 0, sizeof ps);\n\t\tps.committed = data[OMCID_SWIMAGE_OFF_COMMITTED];\n"
     "\t\tps.active = data[OMCID_SWIMAGE_OFF_ACTIVE];\n\t\tps.valid = data[OMCID_SWIMAGE_OFF_VALID];\n"
     "\t\tif (img < 2u && omcid_persona_swimage(img, &ps)) {\n\t\t\tdata[OMCID_SWIMAGE_OFF_COMMITTED] = ps.committed;\n"
     "\t\t\tdata[OMCID_SWIMAGE_OFF_ACTIVE] = ps.active;\n\t\t\tdata[OMCID_SWIMAGE_OFF_VALID] = ps.valid;\n\t\t}\n\t}\n"
     "\tif (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))", "persona owner me7"),
    ("persona_owner_me7_swcell_model_only", "omcid_persona.c",
     "\tstruct omcid_cell t5, t6;\n\tconst struct omcid_cell *pc = img < 2u ? omcid_prof_cell_val(RUN, omcid_prof_row(ROW[img][0]), &t5) : NULL;   /* persona-mutant:swcell_val */",
     "\tstruct omcid_cell t6;\n\tconst struct omcid_cell *pc = img < 2u && omcid_persona_get() ? omcid_persona_cell(omcid_persona_get(), 7, (u16)img, 5) : NULL;",
     "persona owner me7"),
    ("persona_profile_of_no_loop", "omcid_profile.c", "\tomcid_cfg_cell_loop(p, NULL, 0);   /* profile-mutant:profile_of_loop */",
     "\t(void)0;", "persona precedence me7"),
    # ... and the owner's OMCC version equal to the profile's presented one judged "same": the export drops it, the copy runs 160
    # (W1432 §4.2: the ONE judge is the cell loop's — its clause for the row omcc off, persona.cells[] says same, owner.json and
    # the export follow it; omcid_test_resolve.c t_persona_resolve_export, a check per state)
    ("persona_precedence_omcc_same_drops_run", "omcid_config.c",
     "\t\tsame = (u8)gk_compare(form, &own, &und);   /* profile-mutant:omcc_runs */",
     "\t\t(void)0;", "persona precedence"),
    # ---- W1334 line C, part C1 (TASKS #804): THE CREATE'S LAYOUT — every reader of a Create's layout takes the ONE accessor's
    # set_by_create (omcid_me_datapath.c dp_sbc_layout: the class table in force where the profile states the class, omcid's
    # elsewhere); each rule off in turn must fail a "request layout" check (make test-omcid-request-mutants, OMCID_TEST_ONLY=
    # t_request). EQUIVALENT on the shipped documents, so not listed: the validators' set-by-create refusal read past the accessor
    # in the VLAN and the multicast groups' create_validate — it differs only when a class's validator flags an attribute one layout
    # carries and the other does not: no VLAN-group class has a layout a shipped table document changes, and the multicast group's
    # two (the G-010G-D's 281 attribute 8, the FG1000R's 311 attribute 1) hold 0 unparsed, which their rules take (omcid_validate_tbl.c
    # vd_at_281 8: 0..0; vd_at_311 1: {0, 1}); and in loop detection's create (ld_create), whose init validates the same data
    # again and refuses the same attributes with the same answer (ld_init: `v & 0xf800`, 3 + those bits — the Sercomm FG1000R's
    # 65528 Create is answered 3 + 0x4000 either way). dp_create's refusal IS listed below (MitraStar's 300)
    # the accessor bypassed at a site: the parse, the owner's mec (the request it composes, CIG's 302)
    ("request_parse_bypass", "omcid_me_datapath.c", "\tu16 sbc = dp_sbc_layout(cls);   /* request-mutant:parse_layout */",
     "\tu16 sbc = cls->sbc_mask;", REQ),
    ("request_mec_bypass", "omcid_cli.c",
     "\tlay = dp_sbc_layout(cls);",
     "\tlay = cls->sbc_mask;", REQ),
    ("request_refusal_bypass_dp", "omcid_me_datapath.c", "\t\texec &= dp_sbc_layout(me->cls);   /* (the attributes this Create's content carried) */",
     "\t\texec &= me->cls->sbc_mask;", REQ),
    # omcid's mask under a model — the module's mask taken for a class a table in force states: the class fact's words ignored
    # (both, then each half: CIG's 47 attribute 13 RW, its 302 attribute 7 RWS)
    ("request_model_mask_ignored", "omcid_mib.c",
     "\tout->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));   /* persona-mutant:shown_sbc */",
     "\tout->set_by_create = (prop & OMCID_AP_SBC) != 0;", REQ),
    ("request_model_sbc_off_ignored", "omcid_mib.c",
     "\tout->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));   /* persona-mutant:shown_sbc */",
     "\tout->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit)));", REQ),
    ("request_model_sbc_on_ignored", "omcid_mib.c",
     "\tout->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));   /* persona-mutant:shown_sbc */",
     "\tout->set_by_create = (prop & OMCID_AP_SBC) && !(lc && (lc->sbc_off & bit));", REQ),
    # omcid's own mask lost where no table document states the class (the household's path: no device, a family alone)
    ("request_household_mask_lost", "omcid_mib.c",
     "\tout->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));   /* persona-mutant:shown_sbc */",
     "\tout->set_by_create = (lc && (lc->sbc_on & bit)) && !(lc && (lc->sbc_off & bit));", REQ),
    # the model's layout with no table document in force: a class entry read whether or not its fact is in force (the owner's
    # -device.classes sets the G-010G-R's aside)
    ("request_model_not_in_force", "omcid_persona.c",
     "\t\tif (q->classes[i].cls.class_id == cls && omcid_prof_in(p, OMCID_PF_CLASSES, l, q->classes[i].evidence)) {",
     "\t\tif (q->classes[i].cls.class_id == cls) {", REQ),
    # C1b: an attribute the OEM's class lacks keeps omcid's S (CIG's 280 parsed over 1-8, its 65528 over 4 / 5)
    ("request_absent_kept", "omcid_mib.c",
     "\tout->set_by_create = out->set_by_create && !(lc && (lc->absent & ~lc->unsupported & bit));   /* request-mutant:sbc_absent */",
     "\t(void)0;", REQ),
    # ---- W1334 part M31 (W1434 §1): A CLASS'S RECORD IS ITS LAYOUT; ITS SUPPORT IS A SECOND STATEMENT — an attribute the entry
    # names `unsupported` is absent for the OLT and HELD (its Create place, its default); each rule off in turn must fail a
    # "request layout: unsupported" check (omcid_test_unsupported.c: every entry form, the key, the export)
    # the accessor's clause off: an unsupported attribute read as one the record lacks (C1b's rule alone) — every Create one short
    ("request_unsupported_clause_off", "omcid_mib.c",
     "\tout->set_by_create = out->set_by_create && !(lc && (lc->absent & ~lc->unsupported & bit));   /* request-mutant:sbc_absent */",
     "\tout->set_by_create = out->set_by_create && !(lc && (lc->absent & bit));", REQ),
    # the list read as `absent` (the loader's one setter of the list lays the record's lack)
    ("request_unsupported_as_absent", "omcid_library.c",
     "\t\tomcid_library_attr_unsupported(lc, (u8)n);",
     "\t\tomcid_library_attr_absent(lc, (u8)n);", REQ),
    # the default dropped: a default at an unsupported attribute refused as one at an attribute the entry does not list
    ("request_unsupported_default_dropped", "omcid_library.c",
     "\tif (!a || (lc->absent & ~lc->unsupported & bit)) {   /* persona-mutant:def_listed — (part M31: one HELD keeps its default) */",
     "\tif (!a || (lc->absent & bit)) {", REQ),
    # the key blind to the list: two models that differ in it alone get one key
    ("request_unsupported_key_blind", "omcid_profile.c",
     "\t\tk_u32(h, 'H', lc->unsupported);   /* persona-mutant:key_unsupported */",
     "\t\t(void)0;", REQ),
    # the export leaves the list out (the importing unit's loader then reads a restatement's item as shown, a bare entry's
    # attribute as omcid's own) / writes a bare entry's held attribute in its `absent` too
    ("request_unsupported_not_exported", "omcid_profile.c",
     "\tx_attr_list(rb, \"unsupported\", lc->unsupported);   /* persona-mutant:export_unsupported */",
     "\t(void)0;", REQ),
    # part M31 (1b): the messages a class of its own takes counted over what the OLT is shown; a Get's answer without a held
    # attribute's bytes; the owner's read-out reading it; an owner's present / r / rw row making it shown (the subset rule)
    ("request_unsupported_set_held_counted", "omcid_library.c",
     "\t\tif (wrm & ~lc->unsupported)   /* request-mutant:own_set_shown */", "\t\tif (wrm)", REQ),
    ("request_unsupported_getnext_held_counted", "omcid_library.c",
     "\t\t\tif (tblm & ~lc->unsupported)   /* request-mutant:own_getnext_shown */", "\t\t\tif (tblm)", REQ),
    ("request_unsupported_get_bytes_sent", "omcid_me_base.c",
     "\t\t\tif (hs.held)   /* request-mutant:get_held_zeroed */", "\t\t\tif (0)", REQ),
    ("request_unsupported_readout_absent", "omcid_cli.c",
     "\t\ta->valid = omcid_attr_valid(ctx, class_id, n) || sh.held;   /* request-mutant:readout_held */",
     "\t\ta->valid = omcid_attr_valid(ctx, class_id, n);", REQ),
    ("request_unsupported_present_keeps_held", "omcid_library.c",
     "\tlc->unsupported &= (u16)~omci_attr_bit(n);",
     "\t(void)0;", REQ),
    # part O6i, THE LAYOUT SEAM: an owner's row over a class no layer states judged on the layout of the version in force when
    # the configuration is resolved (not its run: the daemon sets the run after the resolve); the command line's -o not handed
    # to the resolve
    ("request_owner_layout_in_force", "omcid_persona.c",
     "\t\t\t\t       p ? p->omcc_run : omcid_omcc_version());   /* persona-mutant:attr_layout_run */",
     "\t\t\t\t       omcid_omcc_version());", REQ),
    ("request_owner_layout_argv", "omcid_config.c",
     "\t\tv = io ? io->omcc_argv : 0u;   /* persona-mutant:omcc_run_argv */", "\t\t(void)io;", REQ),
    # part O6j: an AVC of an attribute the OLT is not shown sent again (omcid_test_unsupported.c t_request_unsupported_avc); the
    # one-row test counting applied rows only again (a `same` row then a contradicting one applied: t_request_unsupported_owner_absent);
    # the cells view showing the raw -o again where the module runs 0x82 (t_request_unsupported_run)
    ("request_avc_shown", "omcid_alarm.c", "\t\tif (!sh.defined)   /* request-mutant:avc_shown */", "\t\tif (0)", REQ),
    ("request_attr_twice_same", "omcid_profile.c", "\t\tattr_name(named, r);   /* request-mutant:attr_twice_same */",
     "\t\t(void)named;", REQ),
    # W1334 part O9 (a): a class row judged `same` names its class too — one row a class, whatever its verdict
    ("persona_resolve_class_twice_same", "omcid_profile.c",
     "\t\tclass_name(named, r);   /* persona-mutant:class_twice_same */", "\t\t(void)named;", PE),
    # W1334 part O10: an attribute row over a class the profile's own class row hides (t_persona_resolve_class_hides) — the clause
    # off; the class rows judged after the attribute rows again (none named yet when an attribute row is judged); the policy's word
    # not read (refused under every policy); the model's rows not read (synth_rows' 7, uploaded whatever the set, refused); a class
    # row's word not read (a `present` row hiding its class)
    # W1334 part O10b: a class the OLT holds no copy of announces nothing (t_request_unsupported_hidden_class) — each of the three
    # readers of omcid_persona_class_denied off in turn: the send (AVC, alarm, TCA), the sequence number, Get all alarms
    ("request_alarm_quiet_denied", "omcid_alarm.c",
     "\t       omcid_persona_class_denied(me->class_id);   /* request-mutant:quiet_denied */", "\t       false;", REQ),
    ("request_alarm_seq_denied", "omcid_alarm.c",
     "\tif (quiet || omcid_persona_class_denied(me->class_id))   /* request-mutant:seq_denied */", "\tif (quiet)", REQ),
    ("request_alarm_gaa_denied", "omcid_alarm.c",
     "\t\t\tif (omcid_persona_class_denied(me->class_id))   /* request-mutant:gaa_denied */", "\t\t\tif (0)", REQ),
    ("persona_resolve_class_hides_off", "omcid_profile.c",
     "\tif (class_hides(p, named->classes, r->cls)) {   /* persona-mutant:attr_class_hidden */", "\tif (0) {", PE),
    ("persona_resolve_class_rows_after", "omcid_profile.c",
     "\t\tif (c && c->rows[OMNG_PROW_CLASS])   /* persona-mutant:classes_first */\n"
     "\t\t\trows_walk(p, c->rows[OMNG_PROW_CLASS], OMNG_PROW_CLASS, class_row, &cn);\n"
     "\t\tif (c && c->rows[OMNG_PROW_ATTR])\n"
     "\t\t\trows_walk(p, c->rows[OMNG_PROW_ATTR], OMNG_PROW_ATTR, attr_row, &an);",
     "\t\tif (c && c->rows[OMNG_PROW_ATTR])\n"
     "\t\t\trows_walk(p, c->rows[OMNG_PROW_ATTR], OMNG_PROW_ATTR, attr_row, &an);\n"
     "\t\tif (c && c->rows[OMNG_PROW_CLASS])\n"
     "\t\t\trows_walk(p, c->rows[OMNG_PROW_CLASS], OMNG_PROW_CLASS, class_row, &cn);", PE),
    ("persona_resolve_class_hides_any_word", "omcid_profile.c",
     "\t\t\treturn c->r[k].absent && omcid_policy_unknown_word(&p->policy, OMCI_ACT_SET) == OMCID_UC_4 &&   /* persona-mutant:hides_word */",
     "\t\t\treturn c->r[k].absent &&", PE),
    ("persona_resolve_class_hides_rows_unread", "omcid_profile.c",
     "\t\t\t       !omcid_prof_rows_name(p, cls);   /* persona-mutant:hides_rows */", "\t\t\t       true;", PE),
    ("persona_resolve_class_hides_present", "omcid_profile.c",
     "\t\ts->r[s->n].absent = r->access != OMNG_PA_PRESENT;", "\t\ts->r[s->n].absent = true;", PE),
    ("request_omcc_view_run", "omcid_profile.c", "\t\tu32 run = v->p->omcc_run;   /* request-mutant:omcc_view_run */",
     "\t\tu32 run = v->o ? v->o->omcc : v->p->omcc_run;", REQ),
    ("request_unsupported_exported_absent", "omcid_profile.c",
     "\t\tx_attr_list(rb, \"absent\", lc->absent & ~lc->unsupported);   /* persona-mutant:export_absent_held */",
     "\t\tx_attr_list(rb, \"absent\", lc->absent);", REQ),
    # W1334 part M20's fix (its second reader's F2): A LIST THAT IS NOT WHOLE STATES NO ABSENCE, on the not-whole test library
    # (build/lib_not_whole, compiled at build time: its 171's not_read [6, 7], 7 set by omcid's Create) — the test's reading
    # without its not_read line (the old reading: 7 absent, so not carried), and the loader's old rule (7 absent: the Create's
    # layout loses it) — each must fail t_request_layout_models' not-whole check
    ("request_lm_not_read", "test/omcid_test_request.c",
     "\t\tif (listed && !(have & bit) && !(unread & bit))   /* request-mutant:lm_not_read */",
     "\t\tif (listed && !(have & bit))", REQ),
    ("request_not_read_absent", "omcid_library.c",
     "\t\tlc->absent = (u16)(all & ~lc->present & ~unread);   /* persona-mutant:not_read_absent */",
     "\t\tlc->absent = (u16)(all & ~lc->present & ~(unread & 0));", REQ),
    # ---- W1334 line C, part C2: THE REQUEST A CLASS DOES NOT TAKE (omcid_dispatch.c action_absent: the policy slot
    # absent_action, the class entry's `actions` word) and the access word WS (omcid_library.c ACCESS); each rule off in turn must
    # fail a "request action" check (make test-omcid-request-mutants)
    # the slot ignored: a word judged under every model (the G-010G-D's 65528 Create answered 2, not as today)
    ("request_action_slot_ignored", "omcid_dispatch.c",
     "\tif (omcid_persona_slot(OMCID_POL_ABSENT_ACTION) != OMCID_AA_2)   /* request-mutant:aa_slot */\n\t\treturn false;\n", "", RQA),
    # a class with no word judged (as an empty word: the hand class beside the table answered 2)
    ("request_action_no_word_judged", "omcid_dispatch.c",
     "\tif (!lc || !lc->act_word || (lc->actions & (1u << (m->action - 1u))))   /* request-mutant:aa_word */",
     "\tif (!lc || (lc->actions & (1u << (m->action - 1u))))", RQA),
    # the word of omcid's own class read: its handlers in place of the table's word (65528: omcid's class has a Create handler)
    ("request_action_omcid_class", "omcid_dispatch.c",
     "\tif (!lc || !lc->act_word || (lc->actions & (1u << (m->action - 1u))))   /* request-mutant:aa_word */",
     "\tif (!lc || !lc->act_word || (omcid_class_resolve(m->class_id) && omcid_class_resolve(m->class_id)->actions[m->action]))",
     RQA),
    # the answer given before the instance is looked up on a Set (an instance the module lacks answered 2, not 5)
    ("request_action_before_instance", "omcid_dispatch.c",
     "\treturn m->action == OMCI_ACT_CREATE || found || omcid_accept_kind(m->class_id, m->instance, NULL) != 0;   /* request-mutant:aa_found */",
     "\treturn true;", RQA),
    # an instance the default policy's store holds not found: its Set served from the store (0), not 2
    ("request_action_store_unseen", "omcid_dispatch.c",
     "\treturn m->action == OMCI_ACT_CREATE || found || omcid_accept_kind(m->class_id, m->instance, NULL) != 0;   /* request-mutant:aa_found */",
     "\treturn m->action == OMCI_ACT_CREATE || found;", RQA),
    # the request stored although answered 2: the answer through the answer rule (the default policy keeps it, answers 0)
    ("request_action_stored", "omcid_dispatch.c",
     "\t\tomci_rsp_put_u8(&r, (u8)OMCI_MR_NOT_SUPPORTED);\n\t\tg_ob.own = g_ob.result = omcid_asked_result(m.action, &r);\n"
     "\t\treturn finish(&r, rsp, rsp_cap, &out_len);\n",
     "\t\treturn result_only(&r, (u8)OMCI_MR_NOT_SUPPORTED, rsp, rsp_cap, &out_len);\n", RQA),
    # the word taken from a restated class dropped (a class of its own's alone kept): the G-010G-R's restated classes are then
    # never judged (65528's Create answered as today, not 2)
    ("request_action_restated_dropped", "omcid_library.c", "\t\tlc->act_word = !jv_is_null(v);   /* request-mutant:act_word */",
     "\t\tlc->act_word = !jv_is_null(v) && (!omcid_class_resolve((u16)id) || replaces);", RQA),
    # W1334 C4: a word not read (null) read as the word 0 — the dangerous direction: every Create and Set of the class answered 2
    ("request_action_null_as_0", "omcid_library.c", "\t\tlc->act_word = !jv_is_null(v);   /* request-mutant:act_word */",
     "\t\tlc->act_word = true;", RQA),
    # W1334 C4: a table entry WITHOUT the actions member taken (as a class with no word) — a stale or cut document loads silently
    ("request_action_member_absent_taken", "omcid_library.c",
     "\t} else if (c->table && !member(o, \"known\", &x)) {   /* request-mutant:act_member */",
     "\t} else if (0) {", RQA),
    # WS read as W (not set by create) / as RWS (readable)
    ("request_ws_as_w", "omcid_library.c",
     "\tstatic const u8 B[] = { ACC_R, ACC_R | ACC_W, ACC_R | ACC_W | ACC_S, ACC_R | ACC_S, ACC_W, 0, ACC_W | ACC_S };   /* request-mutant:ws_bits */",
     "\tstatic const u8 B[] = { ACC_R, ACC_R | ACC_W, ACC_R | ACC_W | ACC_S, ACC_R | ACC_S, ACC_W, 0, ACC_W };", RQA),
    ("request_ws_as_rws", "omcid_library.c",
     "\tstatic const u8 B[] = { ACC_R, ACC_R | ACC_W, ACC_R | ACC_W | ACC_S, ACC_R | ACC_S, ACC_W, 0, ACC_W | ACC_S };   /* request-mutant:ws_bits */",
     "\tstatic const u8 B[] = { ACC_R, ACC_R | ACC_W, ACC_R | ACC_W | ACC_S, ACC_R | ACC_S, ACC_W, 0, ACC_R | ACC_W | ACC_S };", RQA),
    # the custom profile's policy items laid over a CLEARED policy (each item must replace ONE slot and the layer give the rest:
    # W1334 §5.5 (B); r683's rebuild cleared the whole policy first) — the G-010G-R resolved through omcid_cfg_resolve with the
    # item cp_type_any=on loses absent_action
    ("request_items_drop_unnamed", "omcid_profile.c",
     "\tfor (u32 r = 0; r < PP_SLOT_N; r++)\n\t\tif (s->set >> r & 1u) {   /* request-mutant:items_one_slot */\n",
     "\tif (s->set)\n\t\tmemset(&p->policy, 0, sizeof p->policy);\n"
     "\tfor (u32 r = 0; r < PP_SLOT_N; r++)\n\t\tif (s->set >> r & 1u) {\n", RQA),

    # ---- W1334 line C, part C5: A CLASS THE STOCK ONT LACKS (omcid_dispatch.c, omcid_persona.c omcid_persona_unknown /
    # omcid_policy_unknown_word / omcid_policy_reads_set, omcid_profile.c's class-set reading; the slots unknown_class and
    # create_unknown_class); each rule off in turn must fail a "request unknown" check (make test-omcid-request-mutants)
    # the word 0 never read: a class outside the set answered by the module under unknown_class 0
    ("request_unknown_zero_unread", "omcid_persona.c",
     "\tif (w == OMCID_UC_DEFAULT || omcid_persona_known(cls))   /* request-mutant:cu_known */",
     "\tif (w != OMCID_UC_4 || omcid_persona_known(cls))", RQU),
    # the default word answered as a word of its own (every class outside a stated set answered 4)
    ("request_unknown_default_answered", "omcid_persona.c",
     "\tif (w == OMCID_UC_DEFAULT || omcid_persona_known(cls))   /* request-mutant:cu_known */",
     "\tif (omcid_persona_known(cls))", RQU),
    # the class set not read: a class the stock ONT HAS answered by the word too (65031's Create keeps nothing)
    ("request_unknown_known_ignored", "omcid_persona.c",
     "\tif (w == OMCID_UC_DEFAULT || omcid_persona_known(cls))   /* request-mutant:cu_known */",
     "\tif (w == OMCID_UC_DEFAULT)", RQU),
    # 0 answered as 4
    ("request_unknown_zero_as_4", "omcid_dispatch.c", "\t\tif (uword != OMCID_UC_0)   /* request-mutant:cu_zero */", "\t\tif (1)", RQU),
    # 0's writes not counted in the MIB data sync
    ("request_unknown_zero_unsynced", "omcid_dispatch.c", "\t\t\t\tmib_data_sync_bump(mib);   /* request-mutant:cu_sync */",
     "\t\t\t\t(void)0;", RQU),
    # 0 read by the ledger as the module's own work (carried_out), not the stock ONT's answer
    ("request_unknown_zero_ledger", "omcid_dispatch.c", "\t\t\tg_ob.fixed = true;\n\t\t\tg_ob.own = g_ob.result",
     "\t\t\tg_ob.own = g_ob.result", RQU),
    # under 0 an ME of a class outside the set still uploaded
    ("request_unknown_zero_uploaded", "omcid_persona.c",
     "\treturn omcid_persona_slot(OMCID_POL_UNKNOWN_CLASS) != OMCID_UC_DEFAULT && !omcid_persona_known(cls) &&",
     "\treturn omcid_persona_slot(OMCID_POL_UNKNOWN_CLASS) == OMCID_UC_4 && !omcid_persona_known(cls) &&", RQU),
    # the Create's own slot never read: a Create answered as unknown_class whatever create_unknown_class states
    ("request_unknown_create_slot_ignored", "omcid_persona.c",
     "\tif (action == OMCI_ACT_CREATE && c != OMCID_CU_AS_UNKNOWN)   /* request-mutant:cu_slot */", "\tif (0)", RQU),
    # the Create's own word read for every action (a Get after it answered by the Create's word)
    ("request_unknown_create_every_action", "omcid_persona.c",
     "\tif (action == OMCI_ACT_CREATE && c != OMCID_CU_AS_UNKNOWN)   /* request-mutant:cu_slot */",
     "\tif (c != OMCID_CU_AS_UNKNOWN)", RQU),
    # the Create's stated `default` read as "as unknown_class"
    ("request_unknown_create_default_follows", "omcid_persona.c",
     "\tif (action == OMCI_ACT_CREATE && c != OMCID_CU_AS_UNKNOWN)   /* request-mutant:cu_slot */",
     "\tif (action == OMCI_ACT_CREATE && c > OMCID_CU_DEFAULT)", RQU),
    # an unstated Create's word read as the module's own (not unknown_class's)
    ("request_unknown_create_unstated_default", "omcid_persona.c",
     "\tif (action == OMCI_ACT_CREATE && c != OMCID_CU_AS_UNKNOWN)   /* request-mutant:cu_slot */\n\t\treturn (u8)(c - 1u);",
     "\tif (action == OMCI_ACT_CREATE)\n\t\treturn c ? (u8)(c - 1u) : 0u;", RQU),
    # the Create's words read one place off (default as 4, 4 as 0, 0 as no word)
    ("request_unknown_create_word_shifted", "omcid_persona.c", "\t\treturn (u8)(c - 1u);", "\t\treturn c;", RQU),
    # an own rule reads the class set under unknown_class 4 alone (the rule before C5: the household ONT's 0 then reads no set)
    ("request_unknown_set_unread", "omcid_profile.c",
     "\tread_set = !own || omcid_policy_reads_set(&p->policy);   /* request-mutant:cu_read_set */",
     "\tread_set = !own || p->policy.slot[OMCID_POL_UNKNOWN_CLASS] == OMCID_UC_4;", RQU),
    # an own rule does not read the class set for a Create's word alone
    ("request_unknown_set_create_unread", "omcid_persona.c",
     "\treturn pol->slot[OMCID_POL_UNKNOWN_CLASS] != OMCID_UC_DEFAULT ||   /* request-mutant:cu_reads */\n"
     "\t       omcid_policy_unknown_word(pol, OMCI_ACT_CREATE) != OMCID_UC_DEFAULT;",
     "\treturn pol->slot[OMCID_POL_UNKNOWN_CLASS] != OMCID_UC_DEFAULT;", RQU),

    # ---- W1334 line C, part C6 (W1427 V2): THE UPLOAD IS THE INSTANCES' (omcid_persona.c omcid_persona_class_denied,
    # inst_gives_class): each rule off in turn must fail a "request unknown: upload" check (t_request_unknown_upload) or C5's
    # text-model check. EQUIVALENT, so not listed (reasoned): not_created read as giving instances — a class the stock ONT does
    # not make has no instance in the built MIB, and the word refuses or empties the OLT's Create of it
    # the rule before C6: every class outside the set held out under the word, whatever the rows state (277 / 278 / 264 of the
    # household ONT's model out of its upload)
    ("request_upload_old_rule", "omcid_persona.c",
     "\treturn omcid_persona_slot(OMCID_POL_UNKNOWN_CLASS) != OMCID_UC_DEFAULT && !omcid_persona_known(cls) &&\n"
     "\t       !inst_gives_class(cls);   /* request-mutant:up_given */",
     "\treturn omcid_persona_slot(OMCID_POL_UNKNOWN_CLASS) != OMCID_UC_DEFAULT && !omcid_persona_known(cls);", RQU),
    # a model without rows read as giving every class (a text model's class outside the set uploaded under the word)
    ("request_upload_text_gives", "omcid_persona.c", "\tif (!in)   /* request-mutant:up_text */\n\t\treturn false;",
     "\tif (!in)\n\t\treturn true;", RQU),
    # a held or set-aside row read as in force
    ("request_upload_held_row", "omcid_persona.c", "\t\t\treturn row_on(&in->rows[i], l);   /* request-mutant:up_row_on */",
     "\t\t\treturn true;", RQU),
    # not_decoded read without the whole statement (the module's instances given while the model's rows are held)
    ("request_upload_nd_not_whole", "omcid_persona.c",
     "\treturn in_list(in->not_decoded, in->nnot_decoded, cls) && inst_whole(in, l);   /* request-mutant:up_not_decoded */",
     "\treturn in_list(in->not_decoded, in->nnot_decoded, cls);", RQU),
    # not_decoded never read (a class the stock ONT makes without its rows saying how held out)
    ("request_upload_nd_ignored", "omcid_persona.c",
     "\treturn in_list(in->not_decoded, in->nnot_decoded, cls) && inst_whole(in, l);   /* request-mutant:up_not_decoded */",
     "\treturn false;", RQU),
    # the answer made to follow the upload: a class outside the set that a row in force gives answered by the module, not by the
    # word (the G-010G-D's ME 160 #0 in a mode whose table lacks it answered 0, where the stock ONT answers 4: W1365 §7, §10)
    ("request_upload_answer_follows", "omcid_persona.c",
     "\tif (w == OMCID_UC_DEFAULT || omcid_persona_known(cls))   /* request-mutant:cu_known */",
     "\tif (w == OMCID_UC_DEFAULT || omcid_persona_known(cls) || !omcid_persona_class_denied(cls))", RQU),
    # the rule's one reader gone: the upload no longer asks it (W1293's row denied_class_uploaded, a "persona" row until W1334
    # landing M5 (2b): the G-010G-R's model gained rows, so its module-made 48 / 79 are held out by the instance rule — part M3b,
    # omcid_persona_companion_hidden — before this line is reached, and t_persona_g010gr_mib no longer reaches it. 278 of
    # t_request_unknown_upload / _mode, a template ME no row gives, is held out by this line alone)
    ("request_upload_denied_uploaded", "omcid_mib.c",
     "\tif (omcid_persona_class_denied(me->class_id) && !omcid_persona_mib_alone(me->class_id))\n"
     "\t\treturn true;", "\tif (0)\n\t\treturn true;", "request unknown: upload"),

    # W1334 part M1b (line M): a model's own instances — what a row NAMES ignored by the loader (`named`, `named_by_id`: the
    # parsed rows no longer the document), the rows read for every model at a library load (not for the persona in force
    # alone), a model without rows reported as one with rows, the kind's row missing from the resolver's units table
    ("persona_inst_named_ignored", "omcid_library.c",
     "\tif (member(x, \"named\", &v) && !inst_named(c, v, sub, &r->named))   /* persona-mutant:inst_named */", "\tif (0)", IN),
    ("persona_inst_named_by_id_ignored", "omcid_library.c", "\tif (member(x, \"named_by_id\", &v)) {", "\tif (0) {", IN),
    ("persona_inst_unit_ignored", "omcid_library.c",
     "\tif (member(x, \"unit\", &v) && !inst_named(c, v, sub, &r->unit))   /* persona-mutant:inst_unit */", "\tif (0)", IN),
    ("persona_inst_unit_outside_named", "omcid_library.c",
     "\tif (r->unit & ~r->named)   /* persona-mutant:inst_unit_named */", "\tif (0)", IN),
    ("persona_inst_unit_with_value", "omcid_library.c",
     "\t\t\telse if (r->unit & omci_attr_bit(r->vals[i].attr))   /* (part M10: a per-unit attribute holds no value) */",
     "\t\t\telse if (0)", IN),
    ("persona_inst_rows_every_model", "omcid_library.c",
     "\tV->next = g_views;\n\tg_views = V;\n\treturn g_cur = &V->pub;",
     "\tV->next = g_views;\n\tg_views = V;\n\t{ char w_[8]; g_cur = &V->pub; (void)omcid_library_check_tables(g_cur, w_, sizeof w_); }"
     "\n\treturn g_cur;", IN),
    ("persona_inst_known_without_rows", "omcid_profile.c", "\treturn d->rows_named ? \"rows\" : d->mib ? \"text\" : \"no\";",
     "\treturn \"rows\";", IN),
    ("persona_inst_unit_row_missing", "omcid_profile.c", "\t[OMCID_PF_INSTANCES] = { U_ROW, C_NONE, NO_BESIDE, 0 },\n", "", IN),
    # (the part's finish) a parent row's not_uploaded_in ignored by the loader; rows the owner set aside reported HELD; the
    # owner's switch word `instances` naming another kind
    ("persona_inst_not_uploaded_in_ignored", "omcid_library.c", "\t\tif (member(x, \"not_uploaded_in\", &v)) {",
     "\t\tif (0) {", IN),
    ("persona_inst_aside_reported_held", "omcid_profile.c",
     "\t\theld = held || p->why[slot][OMCID_PF_INSTANCES] == OMCID_PW_PROVISIONAL;   /* profile-mutant:inst_held */",
     "\t\theld = held || !omcid_prof_on(p, OMCID_PF_INSTANCES, slot);", IN),
    ("persona_inst_switch_other_kind", "omcid_profile.c",
     "\t\t r->word < OMCID_PF__N ? &f->sw[r->scope][r->word] : NULL;",
     "\t\t r->word < OMCID_PF__N ? &f->sw[r->scope][r->word == OMCID_PF_INSTANCES ? OMCID_PF_EXT_LEN : r->word] : NULL;",
     IN),
    # the library document's entries without their `instances` member (a shipped entry's and a local entry's): the two pins
    # of t_persona_resolve_library must fail
    ("persona_library_doc_no_instances", "omcid_profile.c",
     "\t\trb->table_open(rb->u, \"instances\");\n\t\trb->str(rb->u, \"known\", inst_known(d));\n\t\trb->table_close(rb->u);",
     "\t\trb->null(rb->u, \"instances\");", "persona resolve library"),
    # W1334 part M2 (line M): THE BUILD from the rows — the registration (a stated class replaced while its rows are held; a module
    # companion's class taken from the model; a class of another layout the module's code drives not refused by the build's
    # validator), the MIB-alone class (answered as an ordinary class; not one at all),
    # the build (an engine-owned row made; a stated class keeping the module's instance; the model's lines not loaded; a held
    # text loaded; a mode's lines laid in another mode), THE CLOSURE (asked of the class, not the instance; except_ids ignored;
    # an engine-owned row's id answered 5; a row in every mode; held rows in force; any class decoded), and the reload plan's
    # key blind to the rows in force. EQUIVALENT, so not listed (reasoned): the model's lines loaded BEFORE the template's — the
    # build's filter makes the two line sets disjoint and no synthetic class's init reads another's instance
    # — and, since part C6 (W1427 V2), the MIB-alone class out of the upload under unknown_class 4 (omcid_mib.c mib_copy_ex
    # without its `&& !omcid_persona_mib_alone`): such a class is registered only where a row in force states it (or not_created
    # names it: no instance), and omcid_persona_class_denied uploads every class a row in force states (measured: the mutant
    # survived every t_persona check — W1334_parts/C6.md)
    ("persona_inst_replaced_while_held", "omcid_persona.c",
     "\t\t\treturn row_on(&in->rows[i], l);   /* (one evidence a class: every row of it the same) */", "\t\t\treturn true;", IN),
    ("persona_inst_companion_replaced", "omcid_persona.c",
     "\t       !omcid_module_made(cls);   /* persona-mutant:inst_gives_class */", "\t       true;", IN),
    ("persona_inst_drive_clash_unseen", "omcid_library.c",
     "\t\tif ((bad = rows_drive_clash(a)) != 0) {   /* persona-mutant:inst_drive_clash */", "\t\tif (0 && (bad = 0)) {", IN),
    ("persona_inst_alone_answered", "omcid_dispatch.c",
     "\tif (olt && omcid_persona_mib_alone(m.class_id))   /* persona-mutant:inst_alone_answered */", "\tif (0)", IN),
    ("persona_inst_alone_never", "omcid_persona.c", "\treturn lc && lc->unknown;   /* persona-mutant:inst_mib_alone */",
     "\treturn false;", IN),
    # W1334 part M8: the LCT UNI 83 out of the daemon's engine-owned table — a row's 83 made from its line again (its init fails
    # under an id the module's PPTP lacks: the build stops) and the module's own counted as a model's
    # W1334 part M9: A CLASS DECODED IN ITS IDS ALONE — the ONE predicate (omcid_persona_module_gives) taken out at each site
    # (t_persona_inst_ids): the loader's member, the predicate itself, the template's class test and its by-id test (after the
    # transform; its edit log), the model's lines, the companions made / laid, the registration, the image
    # W1440 S3: A SHOWN-ONLY INSTANCE IS NEVER AN ENGINE MIB INSTANCE — made one, a shown card is walked by the engine's circuit-pack
    # lookups (omcid_me_uni.c circuit_pack_admin, omcid_powershed.c shed_uni) and could take the UNI's place (t_persona_present)
    ("persona_present_shown_in_mib", "omcid_present.c",
     "\t\t\tif (omcid_present_add(&e) != 0)   /* persona-mutant:present_not_engine (a SHOWN entry is never an engine MIB instance) */",
     "\t\t\tif (mib_me_create_ex(ctx, mib, e.me.class_id, e.me.instance, OMCID_MECREATE_ACTIVE, e.me.data, NULL), omcid_present_add(&e) != 0)",
     PRS),
    ("persona_alone_not_read", "omcid_library.c", '\tif (member(v, "ids_alone", &y)) {', "\tif (0) {", IN),
    ("persona_alone_not_ascending", "omcid_library.c",
     "\t\t\tif (i && out->ids_alone[i - 1] >= out->ids_alone[i])   /* persona-mutant:alone_ascending */", "\t\t\tif (0)", IN),
    ("persona_alone_engine_only", "omcid_persona.c",
     "\treturn in && in_sorted(in->ids_alone, in->nids_alone, cls);   /* persona-mutant:alone_gives */", "\treturn false;", IN),
    ("persona_alone_template_class", "omcid_persona.c",
     "\treturn omcid_persona_module_gives(cls) || !inst_decodes(in, l, cls);   /* persona-mutant:inst_module_keeps */",
     "\treturn omcid_engine_owned(cls) || !inst_decodes(in, l, cls);", IN),
    ("persona_alone_line_every_id", "omcid_persona.c",
     "\treturn !omcid_persona_instances_closed(mib, cls, inst);   /* persona-mutant:alone_line_id */", "\treturn true;", IN),
    ("persona_alone_line_before_xform", "omcid_mibfile.c", _MF_XFORM + _MF_S3_ANI + _MF_ALONE_IF,
     "\tif (filt == 1 && !omcid_persona_inst_line_at(m, cls_id, inst))\n"
     "\t\treturn 0;\n" + _MF_XFORM + _MF_S3_ANI + "\tif (0) {", IN),
    ("persona_alone_edit_kept", "omcid_mibfile.c", "\t\t\txf->nedit = nedit;\n", "", IN),
    ("persona_alone_model_line_made", "omcid_persona.c",
     "\t\treturn !omcid_persona_module_gives(cls);   /* persona-mutant:inst_engine_row_made */",
     "\t\treturn !omcid_engine_owned(cls);", IN),
    ("persona_alone_companion_made", "omcid_persona.c",
     "\treturn r->parent && row_on(r, l) && row_in_mode(r) && !omcid_persona_module_gives(r->cls) &&   /* persona-mutant:alone_companion_made */",
     "\treturn r->parent && row_on(r, l) && row_in_mode(r) && !omcid_engine_owned(r->cls) &&", IN),
    ("persona_alone_module_lay", "omcid_persona.c",
     "\t    omcid_persona_module_gives(me->class_id))   /* persona-mutant:alone_module_lay */", "\t    0)", IN),
    ("persona_alone_replaces", "omcid_persona.c",
     "\treturn omcid_persona_inst_states(cls) && !omcid_persona_module_gives(cls) &&   /* persona-mutant:alone_replaces */",
     "\treturn omcid_persona_inst_states(cls) && !omcid_engine_owned(cls) &&", IN),
    ("persona_alone_image", "omcid_persona.c",
     "\tif (!k || !img || omcid_persona_module_gives(cls))   /* persona-mutant:image_engine */",
     "\tif (!k || !img || omcid_engine_owned(cls))", IN),
    ("persona_inst_lct_not_engine_owned", "omcid_persona.c",
     "static const u16 ENGINE_OWNED[] = { 11, 83, 262, 277, 278, 287, 288, 289, 329 };",
     "static const u16 ENGINE_OWNED[] = { 11, 262, 277, 278, 287, 288, 289, 329 };", IN),
    ("persona_inst_engine_row_made", "omcid_persona.c",
     "\t\treturn !omcid_persona_module_gives(cls);   /* persona-mutant:inst_engine_row_made */", "\t\treturn true;", IN),
    ("persona_inst_module_keeps_stated", "omcid_persona.c",
     "\treturn omcid_persona_module_gives(cls) || !inst_decodes(in, l, cls);   /* persona-mutant:inst_module_keeps */", "\treturn true;",
     IN),
    ("persona_inst_rows_not_built", "omcid_mibfile.c",
     "\t\tconst char *t = omcid_persona_inst_text(k ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL, &tl);   /* persona-mutant:inst_build_rows */",
     "\t\tconst char *t = NULL;", IN),
    ("persona_inst_held_text_loaded", "omcid_persona.c",
     "\tif (!in || !in->text[k] || !omcid_prof_in(RUN, OMCID_PF_INSTANCES, (u32)l, ev))   /* persona-mutant:inst_text_held */",
     "\tif (!in || !in->text[k])", IN),
    ("persona_inst_mode_other", "omcid_mibfile.c", "\t\t\trc = load_text(ctx, m, t, tl, res, xf, b, omcid_mode_of(b), 2);",
     "\t\t\trc = load_text(ctx, m, t, tl, res, xf, b, 0, 2);", IN),
    ("persona_inst_closure_of_class", "omcid_persona.c",
     "\treturn inst_decodes(in, l, cls) && !inst_gives(in, l, mib, cls, inst);   /* persona-mutant:inst_closed_class */",
     "\treturn inst_decodes(in, l, cls);", IN),
    ("persona_inst_except_ignored", "omcid_persona.c",
     "\treturn !in_list(r->parents[k].except, r->parents[k].nexcept, inst);   /* persona-mutant:inst_except */", "\treturn true;",
     IN),
    ("persona_inst_engine_id_answered_5", "omcid_persona.c",
     "\t\t\tif (in_list(r->ids, r->nids, inst))   /* persona-mutant:inst_gives_id */",
     "\t\t\tif (r->cls != 262 && in_list(r->ids, r->nids, inst))", IN),
    # W1334 part M14: THE MODEL'S SLOT (omcid_test_rows.c t_persona_inst_slot) — each rule of the shape step's row slot, the
    # transform's own-line test and the export's, off in turn
    ("persona_slot_moves_generated_line", "omcid_mibfile.c", "\tif (own && xf->slot >= 0) {   /* persona-mutant:xf_own_slot */",
     "\tif (xf->slot >= 0) {", IN),
    ("persona_slot_row_held", "omcid_persona.c",
     "\t\tif (r->cls != cls || r->parent || !omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)l, r->evidence))   /* persona-mutant:slot_row_on */",
     "\t\tif (r->cls != cls || r->parent)", IN),
    ("persona_slot_row_any_mode", "omcid_persona.c", "\t\tif (!row_holds(r, k))   /* persona-mutant:slot_row_mode */",
     "\t\tif (0)", IN),
    ("persona_slot_any_port", "omcid_persona.c", "\t\t\tif ((r->ids[j] & 0xffu) == 0x01u)   /* persona-mutant:slot_port_01 */",
     "\t\t\tif (1)", IN),
    # W1334 part M25 (W1430 §3 (a)): the row's slot is in force at 1 too — the old early out ("slot 1: nothing to move") back
    ("persona_slot_one_nothing_to_move", "omcid_persona.c",
     "\t\t\t\treturn (int)(r->ids[j] >> 8);   /* persona-mutant:slot_at_one */",
     "\t\t\t\treturn r->ids[j] >> 8 == 0x01u ? -1 : (int)(r->ids[j] >> 8);", IN),
    ("persona_slot_veip_always", "omcid_config.c",
     "\t\t\tint rs = omcid_persona_row_slot(pr, rv ? 329u : 11u);   /* profile-mutant:slot_row_class */",
     "\t\t\tint rs = omcid_persona_row_slot(pr, 329u);", IN),
    ("persona_slot_row_not_in_force", "omcid_config.c", "\t\tif (c->xf.slot < 0 && (ms || rw))   /* profile-mutant:slot_row_in_force */",
     "\t\tif (c->xf.slot < 0 && ms)", IN),
    ("persona_slot_under_named_text", "omcid_config.c", "\t\tif (!named && !ms && d && d->inst && !pr->shape_device) {",
     "\t\tif (!ms && d && d->inst && !pr->shape_device) {", IN),
    ("persona_slot_exported", "omcid_profile.c", "\t\tif (c->xf.slot >= 0 && !c->slot_row &&   /* profile-mutant:export_row_slot */",
     "\t\tif (c->xf.slot >= 0 &&", IN),
    ("persona_inst_row_every_mode", "omcid_persona.c",
     "\treturn !r->modes || (k >= 0 && k < 8 && (r->modes >> k & 1u));   /* persona-mutant:inst_row_mode */", "\treturn true;", IN),
    ("persona_inst_held_in_force", "omcid_persona.c",
     "\treturn omcid_prof_in(RUN, OMCID_PF_INSTANCES, (u32)l, r->evidence);   /* persona-mutant:inst_row_on */", "\treturn true;", IN),
    ("persona_inst_any_class_decoded", "omcid_persona.c",
     "\treturn !in->nnot_decoded && inst_whole(in, l);   /* persona-mutant:inst_any_class */", "\treturn true;", IN),
    ("persona_inst_rereg_blind", "omcid_profile.c", "\t\tk_item(&rr, 'j', on, sizeof on);   /* profile-mutant:rereg_rows_in_force */\n",
     "", IN),
    # (the review of M2, part M15: a layout of its own for a class the module KEEPS — kept by the module, refused by the validator;
    # the known-false entry of a kept class its restatement)
    ("persona_inst_alone_replaces_driven", "omcid_persona.c",
     "\t       omcid_module_keeps(lc->cls.class_id);   /* persona-mutant:inst_keeps_driven */",
     "\t       omcid_engine_owned(lc->cls.class_id);", IN),
    ("persona_inst_clash_own_layout_unseen", "omcid_library.c",
     "\t\t\tif (lc->cls.class_id == cls && lc->cls.attrs && !lc->added)   /* persona-mutant:inst_clash_alone */",
     "\t\t\tif (lc->cls.class_id == cls && lc->cls.attrs && !lc->added && lc->unknown)", IN),
    ("persona_alone_kept_own_layout", "omcid_library.c",
     "\tkept = lc->unknown && oc && omcid_module_keeps((u16)id);   /* persona-mutant:alone_kept_restates */",
     "\tkept = false;", IN),
    ("persona_only_acc_actions_uncounted", "omcid_library.c",
     "\t\t\t\t member(o, \"actions\", &x));   /* persona-mutant:only_acc_actions */", "\t\t\t\t 0);", IN),
    ("persona_module_keeps_tables_only", "omcid_persona.c",
     "\treturn omcid_engine_owned(cls) || omcid_module_made(cls) || omci_me_class_find(cls) != NULL;   /* persona-mutant:module_keeps */",
     "\treturn omcid_engine_owned(cls) || omcid_module_made(cls);", IN),
    # W1334 part O6b (granted to line O, 2026-11-21): a model that states no rows gives its own classes whatever its template —
    # the old gate (only a model holding a text or rows), each of its two lines in turn (omcid_test_rows.c t_persona_inst_textless)
    ("persona_textless_not_given", "omcid_persona.c", "\tif (!omcid_persona_rows_whole(d))   /* persona-mutant:textless_gives */",
     "\tif (d->mib)", IN),
    # W1431 §1 (part M27): a rows document says whether it is the model's whole statement (instances.beside_text) — each reader
    # of the ONE predicate put back to "the model document holds a text" (d->mib), the member not read, each of the loader's two
    # refusals taken out (omcid_test_rows.c t_persona_inst_beside, t_persona_inst_beside_refused). EQUIVALENT, so not listed
    # (reasoned): inst_decodes' branch put back to d->mib alone — it differs only on a copy whose rows say beside_text and that
    # holds no text, where the shape cannot be in force (shape_device needs a text), so both arms answer false; the loader's
    # refusals make beside_text and a text agree everywhere else
    ("persona_beside_whole_from_text", "omcid_persona.c",
     "\treturn omcid_persona_rows_whole(omcid_persona_get()) || omcid_persona_shape_in_force();   /* persona-mutant:beside_whole */",
     "\treturn !omcid_persona_get()->mib || omcid_persona_shape_in_force();", IN),
    ("persona_beside_gives_from_text", "omcid_persona.c", "\tif (!omcid_persona_rows_whole(d))   /* persona-mutant:textless_gives */",
     "\tif (d->mib || !d->inst)", IN),
    ("persona_beside_keeps_from_text", "omcid_persona.c",
     "\treturn omcid_persona_rows_whole(d) && lc->cls.attrs && !lc->added &&   /* persona-mutant:beside_keeps */",
     "\treturn !d->mib && lc->cls.attrs && !lc->added &&", IN),
    ("persona_beside_clash_from_text", "omcid_library.c",
     "\tfor (u32 r = 0; omcid_persona_rows_whole(a) && r < a->inst->nrows; r++) {   /* persona-mutant:beside_clash */",
     "\tfor (u32 r = 0; a->inst && !a->mib && r < a->inst->nrows; r++) {", IN),
    ("persona_beside_not_read", "omcid_library.c", "\tif (!rows_beside_of(c, x, &out->beside_text))\n\t\treturn false;\n",
     "", IN),
    ("persona_beside_shipped_text_taken", "omcid_library.c",
     "\tif (shipped && p->mib && !out->beside_text)   /* persona-mutant:beside_shipped_text */", "\tif (0)", IN),
    ("persona_beside_shipped_none_taken", "omcid_library.c",
     "\tif (shipped && !p->mib && out->beside_text)   /* persona-mutant:beside_shipped_none */", "\tif (0)", IN),
    ("persona_beside_profile_taken", "omcid_library.c",
     "\t\t\t   (p->mib && !b &&   /* persona-mutant:beside_profile_refused */", "\t\t\t   (0 &&", IN),
    # W1435 §1.1-1.4 (part M32 (1)): A CLASS ENTRY GIVES A CLASS, A ROW AN INSTANCE — a class omcid has no layout of registered
    # from its entry whatever the rows state: the clause off (the rows' test for it again: t_persona_class_entry, the restated
    # t_persona_inst_hand control); a test on who creates the class (only the OLT's classes registered: 65423 / 65402 / 65410 are
    # the ONU's)
    ("persona_class_entry_off", "omcid_persona.c", "\tif (!omcid_class_nlayouts(cls))   /* persona-mutant:class_entry_gives */",
     "\tif (0)", IN),
    ("persona_class_entry_olt_only", "omcid_persona.c",
     "\tif (!omcid_class_nlayouts(cls))   /* persona-mutant:class_entry_gives */",
     "\tif (!omcid_class_nlayouts(cls) && omcid_persona_class_fact(cls) && omcid_persona_class_fact(cls)->cls.actions[OMCI_ACT_CREATE])",
     IN),
    # W1435 §2.3-2.5 (part M32 (2)): A MODEL'S ANSWER RULE NEVER REFUSES AN INSTANCE ITS OWN ROWS STATE (t_persona_inst_unheld) —
    # the predicate without "not held" (a held instance's refused Set kept by the default policy: the prototype's first form);
    # each reader of it off (the answer rule's, the store's serve, the policy's answer); the probe cut to the layout (0 with mask
    # 0 for an attribute the class lacks); the refusal of the instance so answered left to the default policy (not the model's rule)
    ("persona_unheld_held", "omcid_persona.c",
     "\treturn in && mib && !omcid_present_held(mib, cls, inst) &&   /* persona-mutant:row_unheld_held */", "\treturn in && mib &&", IN),
    ("persona_unheld_rule_replaces", "omcid_persona.c",
     "\tif (!own || omcid_persona_row_unheld(mib, m->class_id, m->instance)) {", "\tif (!own) {", IN),
    # (W1334 part M33: both readers now ask acc_takes — the needles re-aimed at the guards, the reader off as before)
    ("persona_unheld_serve_off", "omcid_accept.c",
     "\tif (!mib || !m || !rsp || !acc_takes(mib, m))   /* persona-mutant:serve_unheld */",
     "\tif (!mib || !m || !rsp || omcid_persona_replaces_policy())", IN),
    ("persona_unheld_answer_off", "omcid_accept.c",
     "\tif (!mib || !m || !rsp || !rsp->clen || !acc_takes(mib, m))   /* persona-mutant:answer_unheld */",
     "\tif (!mib || !m || !rsp || !rsp->clen || omcid_persona_replaces_policy())", IN),
    ("persona_unheld_probe_cut", "omcid_accept.c",
     "\tbool held = omcid_persona_replaces_policy();   /* persona-mutant:probe_as_held */", "\tbool held = false;", IN),
    ("persona_unheld_refusal_unruled", "omcid_persona.c",
     "\t\tif (!own || (r->clen && r->content[0] == OMCI_MR_OK))   /* persona-mutant:unheld_refusal_rule */", "\t\tif (1)", IN),
    # W1435 §3.2 (part M32 (3)): A ROW'S UPLOAD STATEMENT FOLLOWS ITS ID (t_persona_inst_upload, t_persona_inst_refusals) — the
    # hidden bit in every mode (not_uploaded_in not read); the bit not laid; an engine-owned class taken; the loader's two
    # refusals off (a list of ids read as true; a statement on a list row outside the ids-alone classes)
    ("persona_row_hides_every_mode", "omcid_persona.c",
     "\t\tif (!r->nu_modes || (k >= 0 && k < 8 && (r->nu_modes >> k & 1u)))   /* persona-mutant:row_hides_mode */", "\t\tif (1)", IN),
    ("persona_row_hides_not_laid", "omcid_mibfile.c",
     "\tif (filt == 1 && omcid_persona_row_hides(cls_id, inst))   /* persona-mutant:row_hides_laid */", "\tif (0)", IN),
    ("persona_row_hides_engine", "omcid_persona.c",
     "\tif (!in || omcid_engine_owned(cls) || !omcid_persona_module_gives(cls))   /* persona-mutant:row_hides_engine */",
     "\tif (!in || !omcid_persona_module_gives(cls))", IN),
    ("persona_list_nu_any", "omcid_library.c",
     "\tif (member(x, \"not_uploaded\", &v) && (!jv_bool(v, &b) || !b))   /* persona-mutant:list_nu_true */", "\tif (0)", IN),
    ("persona_list_nu_any_class", "omcid_library.c",
     "\t\tif (!rows[r].parent && rows[r].not_uploaded && !alone && !qos)   /* persona-mutant:list_nu_alone */", "\t\tif (0)", IN),
    # W1435 §2.3, W1334 part M33: AN INSTANCE A MODEL'S ROWS STATE THAT THE MODULE DOES NOT HOLD ANSWERS EVERY REQUEST AS A HELD
    # INSTANCE OF ITS CLASS DOES (t_persona_inst_held) — D1: the store's entry raw where the class entry lays it out (the W942
    # shape back), an entry not starting from the image, a stored Get not handed the held instance's mask; D2: the dispatcher's
    # answer off, a Create stored, a request the class has no handler for stored, one it would carry out stored, the store taking
    # what it should not, its refusal answered by the store, not the rule, action_absent not finding the id; D4: a table class's
    # Set the plain one (rows lost), its copy empty, the rows not put, the rows outliving the ME; N1: the ledger's kept ignored,
    # the store's kept not said
    ("persona_held_store_raw", "omcid_accept.c", "\te->me.cls = acc_layout(cls);\n\te->me.origin = OMCID_ORIGIN_OLT;",
     "\te->me.cls = omcid_model_find(cls) ? acc_layout(cls) : NULL;\n\te->me.origin = OMCID_ORIGIN_OLT;", IN),
    ("persona_held_store_zeros", "omcid_accept.c",
     "\tif (e->me.cls)\n\t\tacc_image(&e->me);", "\tif (0)\n\t\tacc_image(&e->me);", IN),
    ("persona_held_serve_mask_asked", "omcid_accept.c",
     "\t\t\t\tomcid_persona_replaces_policy() ? omcid_persona_get_mask(mib, &e->me, get_be16(m->content))",
     "\t\t\t\t0 ? omcid_persona_get_mask(mib, &e->me, get_be16(m->content))", IN),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("persona_held_dispatch_off", "omcid_dispatch.c",
     "omcid_persona_row_unheld(mib, em.class_id, em.instance);   /* persona-mutant:unheld_as_held */",
     "omcid_persona_row_unheld(mib, em.class_id, em.instance) && 0;", IN),
    ("persona_held_create_stored", "omcid_accept.c",
     "\t\treturn (u8)OMCI_MR_INSTANCE_EXISTS;   /* persona-mutant:unheld_create_exists */", "\t\treturn 0xff;", IN),
    ("persona_held_no_handler_stored", "omcid_accept.c",
     "\t\treturn (u8)OMCI_MR_NOT_SUPPORTED;     /* persona-mutant:unheld_no_handler */", "\t\treturn 0xff;", IN),
    ("persona_held_carried_stored", "omcid_accept.c",
     "\treturn (u8)OMCI_MR_PROC_ERR;   /* persona-mutant:unheld_not_carried */", "\treturn 0xff;", IN),
    ("persona_held_takes_all", "omcid_accept.c",
     "\treturn !k || omcid_accept_unheld_answer(k, m->action) == 0xff;   /* persona-mutant:unheld_takes */", "\treturn true;", IN),
    ("persona_held_served_refusal", "omcid_accept.c",
     "\t\t\tif (!acc_write(mib, e, m, &scratch))   /* persona-mutant:served_rule */\n\t\t\t\treturn false;",
     "\t\t\tif (!acc_write(mib, e, m, rsp))\n\t\t\t\treturn true;", IN),
    ("persona_held_word_not_found", "omcid_dispatch.c",
     "\t\t\t\t\t      unheld);",
     "\t\t\t\t\t      0);", IN),
    ("persona_held_table_plain_set", "omcid_library.c",
     "\t\t\tlc->cls.actions[OMCI_ACT_SET] = tblm ? omcid_persona_cls_set : dp_set;   /* persona-mutant:own_table_set */",
     "\t\t\tlc->cls.actions[OMCI_ACT_SET] = dp_set;", IN),
    ("persona_held_table_empty", "omcid_persona.c",
     "\treturn omcid_accept_tbl_copy(ctx, mib, me, attr, buf, cap, size);   /* persona-mutant:own_table_copy */",
     "\t(void)omcid_accept_tbl_copy;\n\t*size = 0;\n\treturn OMCI_MR_OK;", IN),
    ("persona_held_table_not_put", "omcid_persona.c",
     "\t\t    omcid_accept_rows_put(me->class_id, me->instance, at->number, me->data + at->offset, at->size) != 0) {   /* persona-mutant:own_table_put */",
     "\t\t    0) {", IN),
    ("persona_held_rows_outlive", "omcid_accept.c",
     "\t\tacc_drop(e);   /* persona-mutant:rows_gone */", "\t\t(void)e;", IN),
    ("persona_held_ledger_kept_off", "omcid_asked.c",
     "\t\t\tk = is_write(o->action) && (!promiscuous() || o->kept) ? OMCID_ASK_KEPT : OMCID_ASK_AS_OEM;   /* persona-mutant:asked_kept */",
     "\t\t\tk = is_write(o->action) && !promiscuous() ? OMCID_ASK_KEPT : OMCID_ASK_AS_OEM;", IN),
    ("persona_held_took_unsaid", "omcid_accept.c",
     "\tg_took = e != NULL;", "\tg_took = false;", IN),
    # W1334 part M33 (D3): THE MIB's CLASS TABLE HOLDS EVERY MODEL THE LOADER ADMITS (t_persona_classes_bound) — the table cut
    # back to the old 256 slots at the registration (the planted 512-entry table loses the module's classes)
    ("persona_classes_table_256", "omcid_mib.c",
     "\tif (m->nclass >= OMCID_MIB_CLASSES)   /* persona-mutant:class_table_full */", "\tif (m->nclass >= 256u)", CB),
    # W1334 part M34: THE LOADER HOLDS THE COMPILE'S RULE "a class is stated by one of the model's text and its rows"
    # (t_persona_text_rows_refused) — the rule off; its two call sites off in turn (the document's load: the import and
    # --check-profile; the attach: an installed model); the text's line read as stating no class
    ("persona_text_rows_one_off", "omcid_library.c",
     "\t\t\tif ((i = omcid_mibfile_text_inst(p->mib, p->mib_len, (u16)cls)) >= 0)   /* persona-mutant:text_rows_one */",
     "\t\t\tif ((i = omcid_mibfile_text_inst(p->mib, p->mib_len, (u16)cls)) < -1)", TR),
    ("persona_text_rows_load_off", "omcid_library.c",
     "\t\tok = ok && text_rows_one(c, p, d);", "\t\t;", TR),
    ("persona_text_rows_attach_off", "omcid_library.c",
     "\tif (!text_rows_one(c, p, x))", "\tif (0)", TR),
    ("persona_text_rows_line_unread", "omcid_mibfile.c",
     "\t\tif (buf[0] == '[' || line_class(buf) != (long)cls)", "\t\tif (1)", TR),
    ("persona_textless_not_registered", "omcid_persona.c",
     "\tif (!d)   /* persona-mutant:textless_class_at (whatever the model holds: model_gives judges each class) */",
     "\tif (!d || !(d->mib || d->inst))", IN),
    ("persona_inst_alone_not_picked", "omcid_persona.c", "\tif (now && now->unknown)   /* persona-mutant:inst_alone_pick */",
     "\tif (0)", IN),
    ("persona_inst_alone_any_model", "omcid_persona.c",
     "\t       (!lc->unknown || (d->inst && omcid_persona_inst_states(lc->cls.class_id)));   /* persona-mutant:inst_alone_rows_only */",
     "\t       1;", IN),
    ("persona_inst_alone_variant_picked", "omcid_persona.c",
     "\t\tif (o->cls.attrs && !onu && !o->unknown && !o->cls.actions[OMCI_ACT_CREATE])",
     "\t\tif (o->cls.attrs && !onu && !o->cls.actions[OMCI_ACT_CREATE])", IN),
    # W1334 part M11 (line M): THE MODEL'S OWN CLASS ENTRY REGISTERED FOR A ROW'S INSTANCE (omcid_test_rows.c t_persona_inst_hand)
    # — under a rows model, a class of its own the model defines (not the MIB alone, omcid lacks it) not given by the lookup, or
    # not registered at the build
    ("persona_inst_hand_not_looked_up", "omcid_persona.c", "\t\t\t\tif (entry_own(d, &q->classes[i]))",
     "\t\t\t\tif (entry_own(d, &q->classes[i]) && (d->mib || q->classes[i].unknown || omci_me_class_find(class_id)))", IN),
    ("persona_inst_hand_not_registered", "omcid_persona.c",
     "\t\t\t    model_gives(d, q->classes[k].cls.class_id) && entry_own(d, &q->classes[k]) && reg_pick(d, q, k) && i-- == 0)",
     "\t\t\t    model_gives(d, q->classes[k].cls.class_id) && entry_own(d, &q->classes[k]) && reg_pick(d, q, k) &&\n"
     "\t\t\t    (d->mib || q->classes[k].unknown || omci_me_class_find(q->classes[k].cls.class_id)) && i-- == 0)", IN),
    # W1334 part M3a (line M): THE COMPANIONS A ROW MAKES (omcid_test_rows.c t_persona_inst_parent) — the companion made but not
    # deleted with its parent; deleted while another parent still gives it; made twice (another parent gives it already); made
    # while its rows are held; the closure blind to a companion (an existing parent ignored); made for a Create the default
    # policy's store keeps (acting on the answer, not on the MIB); the row's values not laid; the build's companions not made; a
    # class the module's own code makes (46) made by the mechanism; not_uploaded ignored. (except_ids ignored:
    # persona_inst_except_ignored above — one rule, parent_takes, for the closure and the companions)
    ("persona_inst_companion_kept", "omcid_mib.c",
     "\t\t\tomcid_persona_companions_gone(ctx, m, class_id, instance);   /* persona-mutant:inst_companion_kept */", "", IN),
    ("persona_inst_companion_gone_given", "omcid_persona.c",
     "\t\t    !parent_gives(r, mib, inst))   /* persona-mutant:inst_companion_gone */", "\t\t    1)", IN),
    ("persona_inst_companion_twice", "omcid_persona.c",
     "\tif (mib_me_find(mib, r->cls, inst))   /* persona-mutant:inst_companion_twice */", "\tif (0)", IN),
    ("persona_inst_companion_held", "omcid_persona.c",
     "\treturn r->parent && row_on(r, l) && row_in_mode(r) && !omcid_persona_module_gives(r->cls) &&",
     "\treturn r->parent && row_in_mode(r) && !omcid_persona_module_gives(r->cls) &&", IN),
    ("persona_inst_closure_blind", "omcid_persona.c",
     "\t\tif (parent_gives(r, mib, inst))   /* persona-mutant:inst_closure_parent */", "\t\tif (0)", IN),
    # (W1440 TD: re-aimed — S3 gave the test a block: its brace now stands before the marker)
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("persona_inst_companion_stored", "omcid_dispatch.c",
     "hr == OMCI_MR_OK &&\n\t\t    mib_me_find(mib, em.class_id, em.instance)) {   /* persona-mutant:inst_companion_stored */",
     "1) {", IN),
    ("persona_inst_companion_values", "omcid_persona.c",
     "\t\tmemcpy(img + at->offset, r->vals[v].bytes, at->size);   /* persona-mutant:inst_companion_values */",
     "\t\t(void)at;", IN),
    ("persona_inst_companion_no_build", "omcid_persona.c",
     "\t\t\t\t\tcompanion_make(ctx, mib, r, p->class_id, p->instance, 0);   /* persona-mutant:inst_companion_build */",
     "\t\t\t\t\t;", IN),
    ("persona_inst_companion_module_made", "omcid_persona.c",
     "\t       !omcid_module_made(r->cls);   /* persona-mutant:inst_companion_module_made */", "\t       true;", IN),
    ("persona_inst_companion_uploaded", "omcid_persona.c",
     "\t\t    (!r->nu_modes || (k_mode >= 0 && k_mode < 8 && (r->nu_modes >> k_mode & 1u)));   /* persona-mutant:inst_companion_hidden */",
     "\t\t    false;", IN),
    # W1334 part M29 (line M, W1433 §2): A COMPANION TAKES ITS PARENT INSTANCE'S HIDDEN BIT (omcid_test_rows.c
    # t_persona_inst_parent_hidden) — the clause off (hidden by its row alone, as before); the parent CLASS's upload property read
    # instead of the instance's bit
    ("persona_inst_companion_parent_ignored", "omcid_persona.c",
     "\thide = hide || !parent_shown(r, mib, inst);   /* persona-mutant:inst_companion_parent_hidden */",
     "\thide = hide || (0 && !parent_shown(r, mib, inst));", IN),
    ("persona_inst_companion_parent_class", "omcid_persona.c",
     "\t\tif (p && parent_takes(r, k, inst) && !(p->flags & OMCI_ME_F_NO_UPLOAD))   /* persona-mutant:inst_companion_parent_bit */",
     "\t\tstruct omcid_attr_shown cs_ = { 0 };\n\t\tif (p)\n\t\t\tomcid_attr_shown(mib, p->cls, 0, &cs_);\n"
     "\t\tif (p && parent_takes(r, k, inst) && cs_.uploaded)", IN),
    # W1334 part M3b (line M): THE MODULE'S OWN COMPANIONS (omcid_test_rows.c t_persona_inst_module) — the model's bytes not laid
    # at the module's making (46 in msbp_create; 79 / 48 / 49 / 50 beside 47; 303 / 304 beside 302), laid while the row is held,
    # laid on an id no row gives; the hidden companion uploaded, answered as present, hidden whatever the closure says (the
    # read side — laid again after the module's own rewrite — is part M6's block, below)
    ("persona_inst_module_made_lay", "omcid_me_bridge.c",
     "\t\t\tomcid_persona_companion_lay(mib, bcd, bcd->data);   /* persona-mutant:inst_module_made */", "\t\t\t;", IN),
    ("persona_inst_module_children_lay", "omcid_me_misc.c",
     "\t\t\tomcid_persona_companion_lay(mib, c, c->data);   /* persona-mutant:inst_module_children */", "\t\t\t;", IN),
    ("persona_inst_module_mep_lay", "omcid_me_misc.c",
     "\tomcid_persona_companion_lay(mib, st, st->data);   /* persona-mutant:inst_module_mep */", "", IN),
    ("persona_inst_module_lay_held", "omcid_persona.c",
     "\t\tif (r->cls != me->class_id || !r->parent || !row_on(r, l) ||   /* persona-mutant:inst_module_lay_held */",
     "\t\tif (r->cls != me->class_id || !r->parent ||", IN),
    ("persona_inst_module_lay_given", "omcid_persona.c",
     "\t\t    !row_in_mode(r) || !parent_gives(r, mib, me->instance))   /* persona-mutant:inst_module_lay_given */",
     "\t\t    !row_in_mode(r))", IN),
    ("persona_inst_hidden_uploaded", "omcid_mib.c",
     "\tif (omcid_persona_companion_hidden(m, me))   /* persona-mutant:inst_hidden_uploaded */", "\tif (0)", IN),
    ("persona_inst_hidden_answered", "omcid_dispatch.c",
     "\tif (olt && me && m.action != OMCI_ACT_CREATE && omcid_persona_companion_hidden(mib, me))   /* persona-mutant:inst_hidden_answered */",
     "\tif (0)", IN),
    ("persona_inst_hidden_closed", "omcid_persona.c",
     "\t       omcid_persona_instances_closed(mib, me->class_id, me->instance);   /* persona-mutant:inst_hidden_closed */",
     "\t       true;", IN),
    # W1334 part M6 (line M): THE ACCESSOR — the read side laid where every getter is run from (omcid_test_rows.c
    # t_persona_inst_module, t_persona_inst_module_accessor): the accessor's call taken out (omcid_me_data_read: the OLT's Get of
    # 46 through omcid_me_getters_get and the planted getter's Get / read-out; the upload's me_copy: the upload's checks), the
    # misc group's one get-hook site's (48 / 303 after their hooks), the read side laying at an attribute the OLT can write too
    # (79.1 stored 02 shown as the default 01), and THE MAKE SIDE's walk — 79's making left without its lay (caught by the walk)
    ("persona_inst_module_accessor", "omcid_mib.c",
     "\tomcid_persona_companion_present(mib, me, data);   /* persona-mutant:inst_module_accessor */", "", IN),
    ("persona_inst_module_upload", "omcid_mib.c",
     "\tomcid_persona_companion_present(m, me, data);   /* persona-mutant:inst_module_upload */", "", IN),
    ("persona_inst_module_hook_lay", "omcid_me_misc.c",
     "\tomcid_persona_companion_present(mib, me, data);   /* persona-mutant:inst_module_hook */", "", IN),
    ("persona_inst_module_present_writable", "omcid_persona.c",
     "\t\t\t\tif (sh.writable)   /* persona-mutant:inst_module_present_writable */", "\t\t\t\tif (0)", IN),
    ("persona_inst_module_make_skips_79", "omcid_me_misc.c",
     "\t\t\tomcid_persona_companion_lay(mib, c, c->data);   /* persona-mutant:inst_module_children */",
     "\t\t\tif (order[k] != 79) omcid_persona_companion_lay(mib, c, c->data);", IN),
    # W1334 part M7 (a0) (line M): ONE READING OF AN ESCAPED CHARACTER (omcid_test_rows.c t_persona_inst_text_escape) — the old
    # reading put back in lib/json jv_esc_utf8: \u0080-\u00ff as ONE byte, so é / ç / ñ written by the export's writer
    # (omng_json_str) come back as other bytes
    ("persona_json_one_byte_reading", "../../lib/json/json.c", "\tif (cp < 0x800u) {   /* json-mutant:two_byte */",
     "\tif (cp < 0x100u) {\n\t\tb[0] = (char)cp;\n\t\treturn 1;\n\t}\n\tif (cp < 0x800u) {", IN),
    # W1334 part M7 (a) (line M): THE TEXT RULE (omcid_test_rows.c t_persona_inst_text_rule) — a control character taken in a
    # text a person reads: C0 not tested, DEL taken, C1 taken, at vstr, at a model's table reference's label (oem_link), at the
    # index's table label (tabs_of), at a rows document's values_not_decoded
    ("persona_text_rule_c0", "omcid_library.c", "\t\tif (*q < 0x20u || *q == 0x7fu)   /* persona-mutant:text_rule_c0 */",
     "\t\tif (0)", IN),
    ("persona_text_rule_del", "omcid_library.c", "\t\tif (*q < 0x20u || *q == 0x7fu)   /* persona-mutant:text_rule_c0 */",
     "\t\tif (*q < 0x20u)", IN),
    ("persona_text_rule_c1", "omcid_library.c",
     "\t\tif (*q == 0xc2u && q[1] >= 0x80u && q[1] <= 0x9fu)   /* persona-mutant:text_rule_c1 */", "\t\tif (0)", IN),
    ("persona_text_rule_vstr", "omcid_library.c", "\tif (!text_rule(t))   /* persona-mutant:text_rule_vstr */", "\tif (0)", IN),
    ("persona_text_rule_link_label", "omcid_library.c", "\tif (!text_rule(lab))   /* persona-mutant:text_rule_link_label */",
     "\tif (0)", IN),
    ("persona_text_rule_tab_label", "omcid_library.c", "\t\tif (!text_rule(lab))   /* persona-mutant:text_rule_tab_label */",
     "\t\tif (0)", IN),
    ("persona_text_rule_words", "omcid_library.c", "\t\tif (!text_rule(w))   /* persona-mutant:text_rule_words */",
     "\t\tif (0)", IN),
    # W1334 part M17 (line M): A REASON IS NEVER CUT (omcid_test_rows.c t_persona_inst_why_whole) — the document reasons written
    # into the 160 bytes they had before the part, and the library's path past its bound taken
    ("persona_why_cut_tab", "omcid_library.c", "\t\tsnprintf(why, cap, WHY_DOC_TAB, d->oem_label, path,",
     "\t\tsnprintf(why, cap < 160u ? cap : 160u, WHY_DOC_TAB, d->oem_label, path,", IN),
    ("persona_why_cut_rows", "omcid_library.c", "\t\t\tsnprintf(why, wcap, WHY_DOC_ROWS, who, path,",
     "\t\t\tsnprintf(why, wcap < 160u ? wcap : 160u, WHY_DOC_ROWS, who, path,", IN),
    ("persona_why_path_long", "omcid_library.c",
     "\tbool too_long = path_long(shipped_path) || path_long(tmpl_dir) || path_long(local_dir);", "\tbool too_long = false;", IN),
    # W1334 part M18 (line M): THE STORE-ONLY RULE (omcid_test_rows.c t_persona_inst_derived_driven) — the rule before the part:
    # every class the persona registers a sink, a DERIVED one (omcid's handlers) included
    ("persona_sink_derived", "omcid_persona.c", "\treturn k && !(lc && lc->added);   /* persona-mutant:sink_derived */",
     "\treturn k != NULL;", IN),
    # W1334 part M22 (line M): THE OLT'S IDENTITY UNDER A CLASS ENTRY THAT DOES NOT TAKE ITS WRITE (omcid_test_rows.c
    # t_persona_olt_g_learned) — the class entry's access word read as omcid's: the household-shaped entry then takes the OLT's
    # Set of OLT-G, so the checks pinning what the OLT is shown (its Get and the MIB upload read the module's four spaces, the write
    # answered as the stock ONT's) fail — since part M23 the access word decides what the OLT is shown, never what the engine learns
    ("persona_olt_g_access_as_module", "omcid_mib.c",
     "\tout->writable = ((prop & OMCID_AP_WR) || (lc && (lc->wr_on & bit))) && !(lc && (lc->wr_off & bit));   /* persona-mutant:shown_writable */",
     "\tout->writable = (prop & OMCID_AP_WR) != 0;", "persona instances olt-g"),
    # W1334 part M23 (the coordinator's ruling, option A): THE ENGINE READS THE OLT'S IDENTITY FROM THE OLT'S OWN REQUEST where the
    # class in force does not take the write (omcid_olt.h THE OLT'S IDENTITY; omcid_test_rows.c t_persona_olt_g_learned) — the old
    # order (the identity from the stored row alone: M22's OPEN kinds learn nothing again); every attribute read from the row
    # (the note never read); the handlers' OLT read off the row; a Set the engine's own class refuses learned from (an attribute
    # OLT-G lacks skipped instead of refusing it); omcid.json olt noted from the module's row (known with its four spaces), or on
    # "an answer 0 went out" with the request's mask (the refused Set the models answer 0 then says known with a blank vendor)
    ("persona_olt_g_old_order", "omcid_olt.c",
     "\t\t\tmemcpy(g_note.a[n - 1u], val[n - 1u], G_SIZE[n - 1u]);   /* persona-mutant:olt_g_old_order */",
     "\t\t\t(void)0;", "persona instances olt-g"),
    ("persona_olt_g_row_always", "omcid_olt.c", "\treturn sh.writable;   /* persona-mutant:olt_g_row_always */",
     "\t(void)sh;\n\treturn true;", "persona instances olt-g"),
    ("persona_olt_g_vendor_row", "omcid_api_vlan.c",
     "\tomcid_olt_named(ctx ? ctx->mib : NULL, &id, NULL);   /* persona-mutant:olt_g_vendor_row */",
     "\tomcid_olt_row(ctx ? ctx->mib : NULL, &id);", "persona instances olt-g"),
    ("persona_olt_g_refused_learned", "omcid_olt.c", "\t\tif (!at || !(valid & bit))\n\t\t\treturn false;",
     "\t\tif (!at)\n\t\t\tcontinue;", "persona instances olt-g"),
    ("persona_olt_g_facts_row", "omcid_olt.c", "\tnamed_read(mib, a);   /* persona-mutant:olt_g_facts_row */",
     "\t{\n\t\tstruct omcid_olt_id r_;\n\t\tomcid_olt_row(mib, &r_);\n\t\tmemset(a, ' ', sizeof a);\n"
     "\t\tmemcpy(a[0], r_.vendor, 4);\n\t\tmemcpy(a[2], r_.version, 14);\n\t}", "persona instances olt-g"),
    ("persona_olt_g_facts_answer", "omcid_ubusapi.c", "\t\tif (taken && (ok || held)) {   /* persona-mutant:olt_g_facts_answer */",
     "\t\tif (ok && ((held = mask) || 1)) {", "persona instances olt-g"),
    # W1334 part M22 (line C's branch of omcid_dispatch.c): THE WORD 0 DECIDES THE ANSWER, NEVER THE MODULE'S OWN WORK
    # (omcid_test_rows.c t_persona_kept_outside_set) — the rule before the part (nothing carried out under the word); a Create
    # carried out too (the module would make what the stock ONT never does); the class's own refusal answered instead of the word
    ("persona_cu_carried_off", "omcid_dispatch.c", "\t\tg_carry0 = unknown0_carries(mib, &m);   /* persona-mutant:cu_carried */",
     "\t\tg_carry0 = false;", "persona instances kept outside"),
    ("persona_cu_carried_write", "omcid_dispatch.c",
     "\tif (m->action != OMCI_ACT_SET && m->action != OMCI_ACT_SET_TABLE && m->action != OMCI_ACT_DELETE)   /* persona-mutant:cu_carried_write */",
     "\tif (0)", "persona instances kept outside"),
    ("persona_cu_carried_answer", "omcid_dispatch.c",
     "\tif (g_carry0 && g_olt_msg) {   /* persona-mutant:cu_carried_answer",
     "\tif (0) {   /*", "persona instances kept outside"),
    # W1334 part M20 (line M, W1427 V1): A LIST THAT IS NOT WHOLE STATES NO ABSENCE (omcid_test_rows.c t_persona_inst_not_read) —
    # the loader's rule before the part (a restatement's absent = omcid's class minus its list: the OLT's Set of a not-read
    # attribute answered done and not carried out — t_persona_inst_not_read_309 too: the multicast profile's DACL Set in the
    # not-whole mode), and each refusal of the member taken out
    ("persona_not_read_absent", "omcid_library.c",
     "\t\tlc->absent = (u16)(all & ~lc->present & ~unread);   /* persona-mutant:not_read_absent */",
     "\t\tlc->absent = (u16)(all & ~lc->present & ~(unread & 0));", IN),
    ("persona_not_read_own", "omcid_library.c", "\tif (member(o, \"not_read\", &v) && !restated)   /* persona-mutant:not_read_own */",
     "\tif (member(o, \"not_read\", &v) && !restated && false)", IN),
    ("persona_not_read_own_bare", "omcid_library.c", "\t\t\tif (member(o, \"not_read\", &x))   /* persona-mutant:not_read_own_bare */",
     "\t\t\tif (member(o, \"not_read\", &x) && false)", IN),
    ("persona_not_read_listed", "omcid_library.c", "\t\tif (listed & omci_attr_bit((u8)n))   /* persona-mutant:not_read_listed */",
     "\t\tif (listed & omci_attr_bit((u8)n) & 0)", IN),
    # W1334 part O6c (W1428): THE EXPORT CARRIES not_read (omcid_test_rows.c t_persona_inst_not_read_export) — an inline
    # restatement written without it: the installed copy states the not-read attributes absent, the OLT's Set of the writable
    # one answered done and nothing held
    ("persona_export_not_read", "omcid_profile.c",
     "\t\tx_attr_list(rb, \"not_read\", unread);   /* persona-mutant:export_not_read */", "\t\t(void)unread;", IN),
    # W1334 part O6d (W1431 §2): AN OWNER'S ROW MAKES A FACT THE GRAMMAR STATES (omcid_test_resolve.c t_persona_attr_table, THE
    # TABLE cell by cell) — each clause of the class parser's setters the row is laid by, the laying's own two clauses, the judge,
    # the refused forms, the layout the row and the export keep
    # (part O6j: the absent setter keeps the writability's two clauses alone — a bare entry stating `access` and `absent` over one
    # attribute reaches them, the document t_persona_attr_table loads; its other seven clauses were reached by no document and
    # left, `persona_attr_absent_not_uploaded` with them)
    ("persona_attr_absent_masks", "omcid_library.c",
     "\tlc->wr_on &= keep;    /* persona-mutant:attr_absent_masks */\n\tlc->wr_off &= keep;\n", "\t(void)keep;\n", ATAB),
    # (W1334 part O6h: the key's masked image and the bare `access` setter's own absent clearing LEFT — each became the same bytes /
    # a no-op once r / rw lay present first; their mutants went with them. Part O6i: O6d's amendment 1 — the default of an attribute
    # a row makes absent taken away — LEFT with the owner's row laying the held state: its mutant went with it)
    ("persona_attr_present_absent", "omcid_library.c",
     "\tlc->absent &= (u16)~omci_attr_bit(n);   /* persona-mutant:attr_present_absent */", "\t;", ATAB),
    ("persona_attr_word_masks", "omcid_library.c", "\tacc_masks(lc, n, word, model_rd);   /* persona-mutant:attr_word_masks */",
     "\t(void)word, (void)model_rd;", ATAB),
    ("persona_attr_row_sbc", "omcid_persona.c",
     "\t\tbool sbc = ((lc->sbc_on | lc->sbc_off) & bit) ? (lc->sbc_on & bit) != 0 : (prop & OMCID_AP_SBC) != 0;   /* persona-mutant:attr_row_sbc */",
     "\t\tbool sbc = (prop & OMCID_AP_SBC) != 0;", ATAB),
    ("persona_attr_row_unreadable", "omcid_persona.c", "\tif (!(prop & OMCID_AP_RD))   /* persona-mutant:attr_row_unreadable */",
     "\tif (0)", ATAB),
    ("persona_attr_model_layout", "omcid_persona.c",
     "\tu8 n = lc && lc->def_on ? omcid_layout_of(cls, lc->def_on) : 0;   /* persona-mutant:attr_model_layout */", "\tu8 n = 0;",
     ATAB),
    ("persona_attr_none_layout", "omcid_persona.c",
     "\t\t\t\ttmp->def_on = mc ? mc->fallback : NULL;   /* persona-mutant:attr_none_layout */", "\t\t\t\ttmp->def_on = NULL;", ATAB),
    ("persona_attr_moved_masks", "omcid_profile.c",
     "\t\t(a->sbc_off ^ b->sbc_off) | (a->unsupported ^ b->unsupported)) & bit;   /* profile-mutant:attr_moved */",
     "\t\t(a->sbc_off ^ b->sbc_off) | (a->unsupported ^ b->unsupported)) & bit & 0;", ATAB),
    ("persona_attr_per_olt", "omcid_profile.c",
     "\tif (lc && variant_class(class_owner(p, r->cls, NULL), r->cls)) {   /* profile-mutant:attr_per_olt */", "\tif (0) {", ATAB),
    ("persona_attr_model_class", "omcid_profile.c",
     "\tif (lc && (lc->cls.attrs || lc->unknown)) {   /* profile-mutant:attr_model_class */", "\tif (0) {", ATAB),
    ("persona_export_layout_kept", "omcid_profile.c",
     "\tu8 nl = !own && layout ? omcid_layout_of(k->class_id, layout) : 0;   /* persona-mutant:export_layout_kept */", "\tu8 nl = 0;",
     ATAB),
    ("persona_export_layout_named", "omcid_profile.c", "\tif (nl > 1u)   /* persona-mutant:export_layout_named */", "\tif (0)", ATAB),
    # W1334 part O6h (the second reader's DEFECTS 1-2, N3; the coordinator's rulings): THE FORM a member — not set, and derived
    # from the masks again at the laying and at the export; r / rw not laying present; the export silent on an access no word says;
    # the image laid from the entry without the owner's rows. (Its refusal of =absent over a non-zero default LEFT with part O6i,
    # and its two mutants with it)
    # W1334 part O6i (W1434 §5.2): AN OWNER'S =absent HIDES, IT NEVER UNMAKES — the row laid as the record's lack (absent: the
    # Create's layout one short, the masks gone); the default taken out; the refusal back (=absent over an attribute with a
    # default refused); over an attribute already absent the held state laid again (the record's lack made held)
    ("persona_attr_row_absent_laid", "omcid_persona.c",
     "\t\t\tomcid_library_attr_unsupported(lc, r->attr);   /* persona-mutant:attr_row_held */",
     "\t\t\tomcid_library_attr_absent(lc, r->attr);", ATAB),
    ("persona_attr_row_default_out", "omcid_persona.c",
     "\t\t\tomcid_library_attr_unsupported(lc, r->attr);   /* persona-mutant:attr_row_held */",
     "\t\t\tomcid_library_attr_unsupported(lc, r->attr), lc->def_mask &= (u16)~bit;", ATAB),
    ("persona_attr_row_refused_back", "omcid_persona.c",
     "\t\tif (!(lc->absent & bit))   /* persona-mutant:attr_row_already */",
     "\t\tif (lc->def_mask & bit)\n\t\t\treturn OMCID_RW_UNREADABLE;\n\t\tif (!(lc->absent & bit))", ATAB),
    ("persona_attr_row_already_held", "omcid_persona.c",
     "\t\tif (!(lc->absent & bit))   /* persona-mutant:attr_row_already */", "\t\tif (1)", ATAB),
    ("persona_form_member", "omcid_library.c",
     "\t\tlc->restated = true;", "\t\t(void)0;", ATAB),
    ("persona_form_lay_derived", "omcid_persona.c", "\tif (lc->restated) {\n\t\t/* the restatement item's word",
     "\tif (lc->sbc_on | lc->sbc_off) {\n\t\t/* the restatement item's word", AFORM),
    ("persona_form_export_derived", "omcid_profile.c", "\tbool restate = lc->restated;   /* persona-mutant:export_form */",
     "\tbool restate = lc->added || (!k->attrs && (lc->sbc_on | lc->sbc_off));", AFORM),
    ("persona_attr_row_present", "omcid_persona.c",
     "\tomcid_library_attr_present(lc, r->attr);   /* persona-mutant:attr_row_present */", "\t;", APRES),
    ("persona_export_unworded", "omcid_profile.c",
     "x_restated_index(lc, omci_attr_bit(n)) == -1)   /* persona-mutant:export_unworded */",
     "x_restated_index(lc, omci_attr_bit(n)) == -3)", AUNW),
    # (W1334 part O6i: `persona_image_fact` — the image from the entry without the owner's rows — became EQUIVALENT and left the
    # list: no owner's row moves a default any more (=absent keeps it, r / rw / present never touched it), so the class fact's and
    # the entry's image are the same bytes; run once in the part's first whole run. The reader stays on the ONE fact)
    # (W1431 §2.6: `omcid_class_resolve` back — the restatement written on the layout registered NOW)
    ("persona_export_class_resolve", "omcid_profile.c",
     "\tconst struct me_class *rl = lc->added ? k : omcid_class_layout(k->class_id, nl ? nl : 1u);",
     "\tconst struct me_class *rl = lc->added ? k : omcid_class_resolve(k->class_id);", ATAB),
    # EQUIVALENT, not listed: "the second vocabulary back" (x_restated_word asking its own eight-word table again instead of the
    # class parser's) — the two tables agree on every combination but S alone, and S alone is no state of any fact (the loader's
    # words never say it, an owner's r / rw lays R): run once, 2,232 t_persona checks, 0 failures (W1334_parts/O6d.md)
    # (W1431 §4: ONE SPELLING — a profile document's rows without rows_in_force taken as every row again)
    ("persona_rows_in_force_required", "omcid_library.c", "\t\tif (!p->rows_on_stated)   /* persona-mutant:rows_in_force_required */",
     "\t\tif (0)", "installed rows"),
    # W1334 part M7 (b) (line M): THE READ-SIDE CLAUSE of the module-made table (omcid_test_rows.c t_persona_inst_module_accessor,
    # the walk) — a module-made class's Get taken outside the accessor: 46's (a data_read) and 48's (a misc get hook) answering
    # the stored image
    ("persona_inst_module_get_46_outside", "omcid_me_bridge.c", "\t\t[OMCI_ACT_GET] = omcid_me_getters_get,",
     "\t\t[OMCI_ACT_GET] = omci_generic_get,", IN),
    ("persona_inst_module_get_48_outside", "omcid_me_misc.c",
     "\t.actions = { [OMCI_ACT_GET] = misc_get },   /* record 0x4640f8: Get only */",
     "\t.actions = { [OMCI_ACT_GET] = omci_generic_get },", IN),
    # W1334 part M4a: THE CLASS'S INITIAL IMAGE carried — every entry's defaults, each at an attribute the entry lists, at its size
    # (a default at an attribute a restatement leaves out taken; a restatement's defaults refused again, as before M4a; a
    # known-false record's refused; one with no layout taken; a width check loosened; a table attribute's taken)
    ("persona_def_unlisted_taken", "omcid_library.c",
     "\tif (!a || (lc->absent & ~lc->unsupported & bit)) {   /* persona-mutant:def_listed — (part M31: one HELD keeps its default) */",
     "\tif (!a) {", DF),
    ("persona_def_restatement_refused", "omcid_library.c", "\t\tif (template_dev && member(o, \"get_values\", &x))",
     "\t\tif (template_dev && (member(o, \"defaults\", &x) || member(o, \"get_values\", &x)))", DF),
    ("persona_def_record_refused", "omcid_library.c",
     "\"known\", \"attrs\", \"defaults\",\n\t\t\t\t\t\t   \"zero_defaults\", \"layout\", \"not_read\", \"unsupported\", NULL };",
     "\"known\", \"attrs\", \"layout\", \"not_read\", \"unsupported\", NULL };", DF),
    ("persona_def_no_layout_taken", "omcid_library.c",
     "\t\t\tif (member(o, \"defaults\", &x) || member(o, \"zero_defaults\", &x))", "\t\t\tif (0)", DF),
    ("persona_def_width_loose", "omcid_library.c", "\tif (!jv_str(v, t, sizeof t) || strlen(t) != want * 2u)",
     "\tif (!jv_str(v, t, sizeof t) || strlen(t) > want * 2u)", DF),
    ("persona_def_table_taken", "omcid_library.c", "\tif ((layout->tbl && (layout->tbl->tbl_mask & bit)) ||", "\tif (0 ||", DF),
    # W1334 part M4c: a restatement's default at an attribute omcid's class holds as a table, read through its stand-in (which
    # carries no table mask): the registered class's mask and the model's format not read; THE ZERO MASK (ruling 2) — ignored,
    # a bit read one attribute off, a zero laid wider than its attribute, an attribute stated both ways taken
    ("persona_def_table_omcid_blind", "omcid_library.c",
     "\t    (!lc->cls.attrs && ((oc && oc->tbl && (oc->tbl->tbl_mask & bit)) || (ma && ma->fmt == OMCID_FMT_TBL)))) {   "
     "/* persona-mutant:def_table */", "\t    0) {", DF),
    ("persona_def_zero_mask_ignored", "omcid_library.c", "\t\t\t\tif (!((u32)z & bit))   /* persona-mutant:zero_mask */",
     "\t\t\t\tif (1)", DF),
    ("persona_def_zero_bit_off", "omcid_library.c",
     "\t\t\t\tu16 bit = (u16)(0x8000u >> (n - 1));   /* persona-mutant:zero_bit */", "\t\t\t\tu16 bit = (u16)(0x8000u >> n);", DF),
    ("persona_def_zero_wide", "omcid_library.c", "\t\t\t\tmemset(img + a->offset, 0, a->size);   /* persona-mutant:zero_width */",
     "\t\t\t\tmemset(img + a->offset, 0, a->size + 1u);", DF),
    ("persona_def_zero_both_taken", "omcid_library.c", "\t\t\t\tif (lc->def_mask & bit)\n", "\t\t\t\tif (0)\n", DF),
    # W1334 part M4b (line M): THE CLASS'S INITIAL IMAGE LAID by ONE mechanism (omcid_persona.c omcid_persona_image_lay) at its two
    # moments — (a) an OLT's Create not laid; laid after the class's update (the old "right after the Create is carried out, at
    # the attributes its content did not carry"); the class's validation judging the instance before the image; a default laid
    # over the Create's own byte; (b) a row's instance not laid, laid after it is made, `named` ignored, `named_by_id` ignored,
    # the default "through the line" (a line's positional tokens stop at a table attribute); never at a cell coordinate; a
    # stated zero skipped; (c) the module's companion not laid; an engine-owned class laid; (a) through a Create handler that
    # parses into a buffer of its own (65528) started from zeros again. (Its three "a held / set-aside model laid" rows left with
    # the gate they tested: part M4e, below)
    ("persona_image_loopdet", "omcid_me_loopdet.c", "\tmemcpy(d, me->data, sizeof d);   /* persona-mutant:image_loopdet */",
     "\tmemset(d, 0, sizeof d);", IM),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("persona_image_create_off", "omcid_dispatch.c",
     "(void)omcid_persona_image_lay(me->cls, em.class_id, em.instance, 0, me->data);   /* persona-mutant:image_create */",
     ";", IM),
    # (W1440 TD2: re-aimed — past S4b's boundary the message is `em`; keyed on the property's own text, not its neighbours)
    ("persona_image_after_update", "omcid_dispatch.c",
     "if (olt && made)\n"
     "\t\t\t(void)omcid_persona_image_lay(me->cls, em.class_id, em.instance, 0, me->data);   /* persona-mutant:image_create */\n"
     "\t\thr = handler(ctx, mib, me, mp, &r);",
     "hr = handler(ctx, mib, me, mp, &r);\n"
     "\t\tif (olt && made && mib_me_find(mib, em.class_id, em.instance) == me)\n"
     "\t\t\t(void)omcid_persona_image_lay(me->cls, em.class_id, em.instance, dp_sbc_layout(me->cls), me->data);", IM),
    ("persona_image_after_validation", "omcid_me_datapath.c",
     "\t\t(void)dp_validate(vf, OMCI_ACT_CREATE, mib, me, me->data, &exec);",
     "\t\t{ u16 omcid_persona_image_lay(const struct me_class *, u16, u16, u16, u8 *); u8 pre[OMCID_ME_DATA_MAX], scr[OMCID_ME_DATA_MAX]; "
     "u16 im = omcid_persona_image_lay(me->cls, me->class_id, me->instance, dp_sbc_layout(me->cls), scr); "
     "memcpy(pre, me->data, sizeof pre); for (u8 i = 0; i < me->cls->nattr; i++) "
     "if (im & omci_attr_bit(me->cls->attrs[i].number)) memset(pre + me->cls->attrs[i].offset, 0, me->cls->attrs[i].size); "
     "(void)dp_validate(vf, OMCI_ACT_CREATE, mib, me, pre, &exec); }", IM),
    ("persona_image_over_content", "omcid_me_vlan.c",
     "\tint rc;\n\tdp_sbc_parse(me->cls, req, me->data);",
     "\tint rc;\n\tdp_sbc_parse(me->cls, req, me->data);\n"
     "\t(void)omcid_persona_image_lay(me->cls, me->class_id, me->instance, 0, me->data);", IM),
    # W1334 part M12: the creation's refused attributes — named only from THIS ME's validator, cleared at every creation
    ("refused_attrs_never", "omcid_mib.c", "\t\t\tm->create_refused = refused;\n", "\t\t\tm->create_refused = 0;\n", RA),
    ("refused_attrs_any_me", "omcid_mib.c",
     "u16 refused = m->refusing == me && r == OMCI_MR_PARAM_ERR ? m->refused_exec : 0;", "u16 refused = m->refused_exec;", RA),
    ("refused_attrs_kept", "omcid_mib.c", "\tm->create_refused = 0;", "", RA),
    ("persona_image_row_off", "omcid_mibfile.c",
     "\t\tomcid_persona_row_image(mib_class_lookup(m, cls_id), cls_id, inst, data);   /* persona-mutant:image_row */", "\t\t;", IM),
    ("persona_image_row_after_made", "omcid_mibfile.c",
     _MF_IMAGE + _MF_XFORM_C + _MF_XFORM + _MF_S3_ANI + _MF_ALONE_AT + _MF_ALONE_BODY + _MF_CREATE,
     _MF_XFORM_C + _MF_XFORM + _MF_S3_ANI + _MF_ALONE_AT + _MF_ALONE_BODY + _MF_CREATE +
     "\tif (filt == 2) {\n"
     "\t\tstruct me *mm = mib_me_find(m, cls_id, inst);\n"
     "\t\tif (mm)\n"
     "\t\t\tomcid_persona_row_image(mm->cls, cls_id, inst, mm->data);\n"
     "\t}\n", IM),
    ("persona_image_named_ignored", "omcid_persona.c", "\t\tnamed = row_states(r);   /* persona-mutant:image_named */",
     "\t\tnamed = 0;", IM),
    ("persona_image_named_by_id_ignored", "omcid_persona.c",
     "\t\t\t\tnamed |= r->byid[b].named;   /* persona-mutant:image_named_by_id */", "\t\t\t\t;", IM),
    ("persona_image_through_the_line", "omcid_persona.c",
     "\t\tif (!(lc->def_mask & bit) || (keep & bit))   /* persona-mutant:image_keep */",
     "\t\tif (k->tbl && (k->tbl->tbl_mask & bit))\n\t\t\tbreak;   /* (a line's positional tokens stop at a table) */\n"
     "\t\tif (!(lc->def_mask & bit) || (keep & bit))", IM),
    ("persona_image_at_cell", "omcid_persona.c", "\t\tif (profile_field_cell(cls, inst, at->number))   /* persona-mutant:image_cell */",
     "\t\tif (0)", IM),
    ("persona_image_zeros_skipped", "omcid_persona.c",
     "\t\tmemcpy(img + at->offset, lc->def + src->offset, at->size);   /* persona-mutant:image_bytes */",
     "\t\t{ bool nz = false; for (u8 b = 0; b < at->size; b++) nz = nz || lc->def[src->offset + b]; if (!nz) continue; }\n"
     "\t\tmemcpy(img + at->offset, lc->def + src->offset, at->size);", IM),
    ("persona_image_engine_owned", "omcid_persona.c",
     "\tif (!k || !img || omcid_persona_module_gives(cls))   /* persona-mutant:image_engine */", "\tif (!k || !img)", IM),
    ("persona_image_companion_off", "omcid_persona.c",
     "\t(void)omcid_persona_image_lay(k, r->cls, inst, (u16)(keep | skip), img);   /* persona-mutant:image_companion */", "",
     IM),
    # W1334 part M10 (line M, W1420 L1d): A PER-UNIT ATTRIBUTE starts from the class's default — moment (b) keeping what the row
    # names (per-unit included: a per-unit attribute keeps zero), the mechanism's companion keeping it, the module's own companion
    # (moment (c)) laying the default there; the loader dropping `unit`, letting it name an attribute `named` does not, or a value
    # stand at a per-unit attribute
    ("persona_image_unit_ignored", "omcid_persona.c", "\treturn (u16)(r->named & ~r->unit);   /* persona-mutant:image_unit */",
     "\treturn r->named;", IM),
    ("persona_image_unit_companion_kept", "omcid_persona.c",
     "\treturn lay_values(k, r, inst, row_states(r), 0, img);   /* persona-mutant:image_companion_states */",
     "\treturn lay_values(k, r, inst, r->named, 0, img);", IM),
    ("persona_image_unit_module_laid", "omcid_persona.c",
     "\t\tif (!lay_values(me->cls, r, me->instance, r->named, 0, img))   /* persona-mutant:image_module_named */",
     "\t\tif (!lay_values(me->cls, r, me->instance, row_states(r), 0, img))", IM),
    # W1334 part M4e (line M): THE IMAGE BY THE CLASS ENTRY — in force with the entry the Create's layout is read from (no second
    # gate), the entry keeping the layout it was laid on, the default policy's probe and store from one image. The gate back (the
    # `instances` kind M4b had: a model's rows held / set aside, or its mib not decoded -> no image); the store of a kept Create
    # from zeros; a reader choosing its own layout — the image's (the instance's class), the probe and store's (fake_probe's old
    # whole-image copy at the stand-in's offsets), the loader's (another layout kept than the one it laid the defaults on)
    ("persona_image_gate_back", "omcid_persona.c", "u16 omcid_persona_image_lay(const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img)\n{\n\tconst struct omcid_lib_class *lc;\n\tif (!k || !img || omcid_persona_module_gives(cls))   /* persona-mutant:image_engine */",
     "static bool gate_back(u16 cls)\n{\n\tint l;\n\tconst struct omcid_inst *in = run_inst(&l);\n\tif (!omcid_persona_get())\n\t\treturn false;\n\tfor (u32 i = 0; in && i < in->nrows; i++)\n\t\tif (in->rows[i].cls == cls)\n\t\t\treturn row_on(&in->rows[i], l);\n\tif (in && in_list(in->not_created, in->nnot_created, cls))\n\t\treturn inst_whole(in, l);\n\tif (omcid_persona_shape_in_force())\n\t\treturn true;\n\tfor (u32 i = 0; in && i < in->nrows; i++)\n\t\tif (row_on(&in->rows[i], l))\n\t\t\treturn true;\n\treturn false;\n}\n\nu16 omcid_persona_image_lay(const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img)\n{\n\tconst struct omcid_lib_class *lc;\n\tif (!k || !img || omcid_persona_module_gives(cls) || !gate_back(cls))", IM),
    # (W1440 TD2: re-aimed — rec_created's parse is now one statement under `if (e->me.cls)`: the zeroing joins it)
    ("persona_image_store_zeros", "omcid_accept.c",
     "dp_sbc_parse(e->me.cls, m, e->me.data);",
     "memset(e->me.data, 0, sizeof e->me.data), dp_sbc_parse(e->me.cls, m, e->me.data);", IM),
    ("persona_image_reader_own_layout", "omcid_persona.c",
     "\tif (!lc || !lc->def || !k || !img || !(from = lc->def_on))   /* persona-mutant:image_from */",
     "\tif (!lc || !lc->def || !k || !img || !(from = k))", IM),
    ("persona_image_probe_own_layout", "omcid_accept.c",
     "\t(void)omcid_persona_image_of(omcid_persona_class_fact(me->class_id), me->cls, me->class_id, me->instance, 0,\n"
     "\t\t\t\t     me->data);   /* persona-mutant:store_image */",
     "\t{ const struct omcid_lib_class *lc = omcid_persona_class_fact(me->class_id); if (me->cls && lc && lc->def) "
     "memcpy(me->data, lc->def, sizeof me->data); }", IM),
    ("persona_image_loader_layout", "omcid_library.c", "\tlc->def_on = layout;   /* persona-mutant:def_on */",
     "\tlc->def_on = oc;", IM),
    # ---- W1334 part M4f: A RESTATEMENT NAMES ITS LAYOUT (omcid_test_rows.c t_persona_layout) — each rule undone in turn
    ("persona_layout_resolved", "omcid_library.c",
     "\tmc = omcid_model_layout((u16)id, lay);   /* persona-mutant:layout_resolved_mc */\n"
     "\toc = omcid_class_layout((u16)id, lay);   /* persona-mutant:layout_resolved_oc */",
     "\tmc = omcid_model_find((u16)id);\n\toc = omcid_class_resolve((u16)id);", LY),
    ("persona_layout_entry_ignored", "omcid_fallback.c",
     "\tif (lc && (!lc->cls.attrs || lc->added) && (n = omcid_layout_of(class_id, lc->def_on)) != 0)   /* persona-mutant:layout_entry_ignored */",
     "\tif (0 && lc && (n = 0) != 0)", LY),
    ("persona_layout_def_on_with_defaults", "omcid_library.c", "\tlc->def_on = layout;   /* persona-mutant:def_on */",
     "\tif (lc->def)\n\t\tlc->def_on = layout;", LY),
    ("persona_layout_of_derived", "omcid_fallback.c",
     "\t\tif (k && on->attrs && on->nattr > k->nattr && !memcmp(on->attrs, k->attrs, k->nattr * sizeof *k->attrs))   /* persona-mutant:layout_of_derived */",
     "\t\tif (0)", LY),
    ("persona_layout_replaces_one", "omcid_library.c",
     "\t\t\tif (!lay_clash(omcid_class_layout((u16)id, n), at, k, tblm))   /* persona-mutant:layout_replaces_one */",
     "\t\t\tif (n == 1u && !lay_clash(omcid_class_layout((u16)id, n), at, k, tblm))", LY),
    ("persona_layout_range", "omcid_library.c", "\t\tif (n < 2 || n > nl)   /* persona-mutant:layout_range */",
     "\t\tif (n > nl)", LY),
    #@ (persona_layout_mode_by_quirk retired with TASKS #884: the mode the driver is handed no longer depends on the layout a
    #@ model states — gpon.onu.power_saving decides it under every layout; persona_dyn_pwr_mode_driven holds the rule)
]


# one mutant's test run (the whole unmutated run: 13.1 CPU-s / 13.9 s alone on the laptop, 2026-11-29, ASan + UBSan host build):
CPU_LIMIT_S = 60      # past it the run computes for ever: SIGXCPU, caught (the test does not end); 4.6x the whole run's CPU, room for
                      # a hyperthread sibling's load (a busy sibling can near-double a run's CPU-s)
RUN_TIMEOUT_S = 900   # past it the run waits for ever: ended, TIMEOUT (never caught); far past the CPU limit on a loaded host


def objname(src):
    return src.replace("/", "_").replace(".c", ".o")


def compile_one(a, src, out):
    cmd = shlex.split(a.host_cc) + ["-c", src, "-o", out]
    p = subprocess.run(cmd, cwd=a.top, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def first_error(txt):
    """the compiler's first error line (else its last line), cut to 160 characters"""
    lines = txt.strip().splitlines() or ["?"]
    return next((l for l in lines if "error" in l), lines[-1])[:160]


def link(a, objs, out):
    cmd = shlex.split(a.host_cc) + ["-o", out] + objs
    p = subprocess.run(cmd, cwd=a.top, capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def run_test(a, binary, stop=None, only=None, kill_after=None):
    """(rc, output) of one omcid_test run with cwd = --top (its fixtures are top-relative); stop = OMCID_TEST_STOP (the run
    ends at the first failing check naming it). The test runs under RLIMIT_CPU = a.cpu_limit (sh's `ulimit -t`, then exec: past
    it the kernel sends SIGXCPU, rc -24 — the soft limit alone: at a hard one it would send SIGKILL; no core file). Past a.run_timeout of wall time the test's process group is ended and TimeoutExpired
    raised (mutlib.run reports TIMEOUT: a run that waits for ever is neither caught nor survived). only = OMCID_TEST_ONLY for
    this run (else the caller's: a targeted row's). kill_after = s: the run is killed by SIGKILL from outside after that long
    (MUTLIB_PLANT_KILLED's planted mutant only)."""
    env = dict(os.environ)
    env.pop("OMCID_TEST_STOP", None)
    if stop:
        env["OMCID_TEST_STOP"] = stop
    if only:
        env["OMCID_TEST_ONLY"] = only
    # (errors=replace: a failing check may print a text cut inside a UTF-8 character — `%.900s` of a label)
    p = subprocess.Popen(["sh", "-c", 'ulimit -c 0 && ulimit -S -t %d && exec "$0"' % a.cpu_limit, binary], cwd=a.top, env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, start_new_session=True)
    killer = None
    if kill_after:
        import threading
        killer = threading.Timer(kill_after, lambda: os.killpg(p.pid, signal.SIGKILL))
        killer.start()
    try:
        out, err = p.communicate(timeout=a.run_timeout)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(p.pid, 9)
        except OSError:
            pass
        p.communicate()
        raise subprocess.TimeoutExpired([binary], a.run_timeout)
    finally:
        if killer:
            killer.cancel()
    return p.returncode, out.decode(errors="replace") + err.decode(errors="replace")


def verdict(rc, out, group):
    fails = [l for l in out.splitlines() if l.startswith("FAIL ")]
    summary = any("omcid_test:" in l and "checks" in l for l in out.splitlines())
    if rc == 0:
        return False, "NOT CAUGHT (the test passed)"
    if not summary:
        return True, "caught (the test died, rc %s: %s)" % (rc, (out.strip().splitlines() or ["?"])[-1][:100])
    named = [l for l in fails if group in l]
    if named:
        return True, "caught by %d %r check(s): %s" % (len(named), group, named[0][5:][:90])
    return False, "NOT CAUGHT by a %r check (other FAILs: %s)" % (group, "; ".join(l[5:60] for l in fails[:2]))


def rebound_names():
    """The module-level names this file binds more than once (a plain or tuple assignment), "NAME (lines a, b)" each."""
    tree = ast.parse(open(os.path.abspath(__file__)).read())
    seen = {}
    for node in tree.body:
        if not isinstance(node, (ast.Assign, ast.AnnAssign)):
            continue
        targets = node.targets if isinstance(node, ast.Assign) else [node.target]
        for t in targets:
            for n in ast.walk(t):
                if isinstance(n, ast.Name):
                    seen.setdefault(n.id, []).append(node.lineno)
    return ["%s (lines %s)" % (k, ", ".join(map(str, v))) for k, v in sorted(seen.items()) if len(v) > 1]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--top")
    ap.add_argument("--work")
    ap.add_argument("--host-cc")
    ap.add_argument("--srcs", help="every source of build/host/omcid_test, in its rule's order (src/omcid/tool.mk)")
    ap.add_argument("--only", default="")
    ap.add_argument("--cost-file", default="", help="each mutant's last run time (the dearest start first); keep it in "
                    "build/scratch")
    ap.add_argument("--cpu-limit", type=int, default=CPU_LIMIT_S, help="one test run's CPU time limit, s: past it the run is "
                    "caught as one that does not end (default %(default)s)")
    ap.add_argument("--run-timeout", type=float, default=RUN_TIMEOUT_S, help="one test run's wall time limit, s: past it the "
                    "run reads TIMEOUT (default %(default)s)")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if a.list:
        try:
            for m in MUTANTS:
                print("%-26s %-16s %s" % (m[0], m[1], m[4]))
            sys.stdout.flush()
        except BrokenPipeError:   # `--list | head`: the reader left; not an error of the list (W1135)
            os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        return 0
    missing = [o for o, v in (("--top", a.top), ("--work", a.work), ("--host-cc", a.host_cc), ("--srcs", a.srcs)) if not v]
    if missing:
        print("cli_mutants: %s required (but with --list)" % ", ".join(missing))
        return 3
    a.top = os.path.abspath(a.top)
    only = set(x for x in a.only.split(",") if x)
    if only - set(m[0] for m in MUTANTS):
        print("cli_mutants: unknown mutant(s): %s" % ", ".join(sorted(only - set(m[0] for m in MUTANTS))))
        return 3
    rows = [m for m in MUTANTS if not only or m[0] in only]
    ids = [m[0] for m in MUTANTS]
    if len(ids) != len(set(ids)):
        print("cli_mutants: BROKEN PROBE: duplicate mutant id")
        return 2
    # W1320: a group name bound twice at module level silently re-points every earlier mutant using it (W1303's `OA = "oem
    # attach"` took over `OA = "omcc a3 and later"`: omcc_a3_stock_bit then "survived", caught by the right checks under the
    # wrong group)
    twice = rebound_names()
    if twice:
        print("cli_mutants: BROKEN PROBE: module-level name(s) bound more than once: %s" % ", ".join(twice))
        return 2
    odir = os.path.join(a.top, "src", "omcid")
    # the unit test's sources are its make rule's (src/omcid/tool.mk $(BH)/omcid_test: the tests, the PURE tier, lib/'s PURE
    # sources), in that order — the tiers are make's fact, never re-derived here (the SYS tier and omcid_hook.c are not in it)
    srcs = a.srcs.split()
    # every needle exactly once BEFORE anything is built (a stale needle is a broken probe, not a survivor)
    for mid, f, old, new, grp in rows:
        n = open(os.path.join(odir, f)).read().count(old)
        if n != 1:
            print("MUTANT %s: BROKEN PROBE (needle found %dx in %s)" % (mid, n, f))
            return 2
    muts = [mutlib.Mutant(m[0], [(m[1], m[2], m[3])], m) for m in rows]
    try:
        work = mutlib.fresh_dir(a.work)
    except mutlib.Broken as e:
        print("cli_mutants: BROKEN PROBE: %s" % e)
        return 2
    base = os.path.join(work, "base")
    os.makedirs(base)
    res = test_slots.pmap(lambda s: compile_one(a, s, os.path.join(base, objname(s))), srcs, rss_mb=400, label="omcid_mut_cc")
    for s, (rc, txt) in zip(srcs, res):
        if rc:
            print("cli_mutants: BROKEN PROBE: the control build of %s failed:\n%s" % (s, txt[-2000:]))
            return 2
    objs = {s: os.path.join(base, objname(s)) for s in srcs}

    def control(d):
        ctrl = os.path.join(d, "omcid_test")
        rc, txt = link(a, list(objs.values()), ctrl)
        if rc:
            raise mutlib.Broken("the control link failed:\n%s" % txt[-2000:])
        ru0 = resource.getrusage(resource.RUSAGE_CHILDREN)
        rc, out = run_test(a, ctrl)     # (under the mutants' own CPU limit: run_test applies a.cpu_limit to every run)
        ru1 = resource.getrusage(resource.RUSAGE_CHILDREN)
        cpu = (ru1.ru_utime + ru1.ru_stime) - (ru0.ru_utime + ru0.ru_stime)
        dead = mutlib.death(rc, a.cpu_limit, "the unmutated test")
        if dead is not None:
            return "%s: %s" % (dead.verdict, dead.detail)
        if rc != 0 or "0 failures" not in out:
            return "the test fails unmutated (rc %s) — no mutant can be judged:\n%s" % (rc, out[-1500:])
        sys.stdout.write("cli_mutants: control: %s (%.1f CPU-s of the %d-s CPU limit every run has)\n" % (
            [l for l in out.splitlines() if "checks" in l and "omcid_test" in l][-1], cpu, a.cpu_limit))
        # the early stop itself (OMCID_TEST_STOP): a run that names no test fails its one check, "utest registry: …" — stopped
        # there when the stop text names it (rc 1, that FAIL line, then the stopped summary, nothing after), whole when it does not
        for stop, want_stop in (("utest registry", True), ("no check is named this", False)):
            rc, out = run_test(a, ctrl, stop=stop, only="zz_no_test_named_this")
            lines = out.strip().splitlines()
            stopped = bool(lines) and "(stopped at the first failing check" in lines[-1] and len(lines) >= 2 and \
                lines[-2].startswith("FAIL utest registry")
            if rc != 1 or stopped != want_stop or not any(l.startswith("FAIL utest registry") for l in lines):
                raise mutlib.Broken("the early stop (OMCID_TEST_STOP=%r) %s (rc %s):\n%s" % (
                    stop, "did not stop at the check it names" if want_stop else "stopped at a check it does not name", rc,
                    out[-800:]))
        return None

    def one(m, d):
        mid, f, old, new, grp = m.row[:5]
        opts = m.row[5] if len(m.row) > 5 else {}
        text = mutlib.mutate_texts(m, lambda p: open(os.path.join(odir, p)).read())[m.edits[0][0]]
        if f.startswith("../") and f.endswith(".h"):
            # W876: a SHARED header outside src/omcid (src/common/omng_loid.h, the LOID pair's rule): the mutated copy at the
            # same relative place under this mutant's own dir, and every omcid source that includes it recompiled from
            # <d>/omcid/ — its "../common/…" include then finds the copy first (any other relative include falls back to
            # -Isrc/omcid, as from the real tree)
            hdr = os.path.normpath(os.path.join(d, "omcid", f))
            os.makedirs(os.path.dirname(hdr), exist_ok=True)
            os.makedirs(os.path.join(d, "omcid"), exist_ok=True)
            open(hdr, "w").write(text)
            deps = [s for s in srcs if s.startswith("src/omcid/omcid_") and f in open(os.path.join(a.top, s)).read()]
            if not deps:
                raise mutlib.Broken("no omcid source includes %s" % f)
            repl = {}
            for s in deps:
                src = os.path.join(d, "omcid", os.path.basename(s))
                shutil.copy(os.path.join(a.top, s), src)
                repl[s] = os.path.join(d, objname(s))
                rc, txt = compile_one(a, src, repl[s])
                if rc:
                    raise mutlib.Broken("the mutant does not compile: %s" % first_error(txt))
        else:
            # a source of src/omcid, or (W1023) a SHARED source outside it that the unit test links ("../common/omng_intent.c":
            # the local intent's grammar): the mutated copy replaces that one object
            src = os.path.join(d, os.path.basename(f))
            open(src, "w").write(text)
            key = os.path.normpath(os.path.join("src/omcid", f))
            if key not in objs:
                raise mutlib.Broken("%s is not a source of the unit test" % key)
            repl = {key: os.path.join(d, objname(key))}
            rc, txt = compile_one(a, src, repl[key])
            if rc:
                raise mutlib.Broken("the mutant does not compile: %s" % first_error(txt))
        b = os.path.join(d, "omcid_test")
        rc, txt = link(a, [repl.get(s, o) for s, o in objs.items()], b)
        if rc:
            raise mutlib.Broken("link: %s" % txt.strip().splitlines()[-1][:120])
        rc, out = run_test(a, b, stop=grp, kill_after=opts.get("kill_after"))
        # a death by a signal first (mutlib.death): the test's own (SEGV ABRT BUS FPE ILL TRAP SYS: a fault, a sanitiser's abort)
        # is judged below as it always was; SIGXCPU = the CPU limit, CAUGHT as computing for ever and counted apart; any other
        # (KILL TERM HUP INT …) came from outside — a memory cap's kill — and reads BROKEN, never caught
        dead = mutlib.death(rc, a.cpu_limit, "the test")
        if dead is not None:
            dead.detail = "%s  %s; its last line: %s" % (f, dead.detail, (out.strip().splitlines() or ["?"])[-1][:80])
            return dead
        ok, why = verdict(rc, out, grp)
        return mutlib.verdict(ok, "%s  %s" % (f, why))

    def plant_broken(ms):     # MUTLIB_PLANT_BROKEN=1: the first mutant's file with a preprocessor error after its needle
        f, needle, _ = ms[0].edits[0]
        return mutlib.Mutant("_planted_broken", [(f, needle, needle + "\n#error mutlib planted build failure\n")], ms[0].row)

    def plant_hung(ms):       # MUTLIB_PLANT_HUNG=1: the test's main WAITS for ever (no CPU) before its first test: past --run-timeout
        f, needle = "test/omcid_test.c", "\ttest_library_load();   /* W1091"
        return mutlib.Mutant("_planted_hung", [(f, needle, "\tfor (;;)\n\t\tpause();\n" + needle)],
                             ("_planted_hung", f, needle, None, "never"))

    def plant_killed(ms):     # MUTLIB_PLANT_KILLED=1: the same wait, the run killed by SIGKILL from outside after 3 s: BROKEN
        f, needle = "test/omcid_test.c", "\ttest_library_load();   /* W1091"
        return mutlib.Mutant("_planted_killed", [(f, needle, "\tfor (;;)\n\t\tpause();\n" + needle)],
                             ("_planted_killed", f, needle, None, "never", {"kill_after": 3}))

    rc = mutlib.run("omcid_mut", muts, one, control=control, work=os.path.join(work, "mut"), rss_mb=400,
                    cost_file=a.cost_file or None, plant_key=lambda m: m.row[1], plant_broken=plant_broken,
                    plant_hung=plant_hung, plant_killed=plant_killed)
    if rc == 0:
        shutil.rmtree(work, ignore_errors=True)
    return rc


if __name__ == "__main__":
    sys.exit(main())
