#!/bin/sh /etc/rc.common
# Copyright (C) 2011 OpenWrt.org
# Copyright (C) 2011 lantiq.com
#
# omcid.sh -- starts the OMCI daemon (omcid) as a procd instance.
#
# ⭐ #CLONE-DELTA(omcid configures itself, TASKS #619, DECISIONS D34, 2026-10-15; DEVIATIONS §G "OUR omcid configures itself"):
#    stock2's script resolved omcid's whole configuration here (Phases 1-7d: the MIB file from env / uci / uni_type, the OMCC
#    version, the LCT port from network.lct, the IOP mask from env / uci, the log level and target) and handed it over as
#    argv plus a sed / awk-patched /tmp/omcid_mib.ini (identity, VEIP prx126, pon_slot G.988 ids, ME 6 version, ME 158
#    removal). OUR omcid (omci-utils-ng src/omcid/omcid_config.c) reads gpon.onu.*, network.lct.device|ifname and the U-Boot
#    env's mib_file / omci_iop_mask ITSELF with the same decisions and builds the MIB in code (the transform stage of
#    omcid_mibfile.c; proof: `make -C omci-utils-ng test-mib_build_equiv`, the r653 script vs the in-code start on every
#    template x option). It publishes what it applied in /var/run/omci-ng/omcid.json (STATUS_SCHEMA.md §24). So the
#    instance has NO configuration argv; an option given on omcid's command line still overrides its key (by hand, the
#    exec-diff harness). What retired with the old text: Phase 2's /tmp/omci_status + its one-time `uci commit gpon` (read
#    by nothing, DESIGN_NATIVE_CONFIG F11), Phase 6's `omcid -h | grep -c OMCI` probe (logged only), Phase 7d's
#    /tmp/dual_vlan.conf (read by nothing, D21(3)), 7b.4 (already retired) and 7b.5, the ME 158 removal — DECISIONS D35
#    keeps ME 158 in the MIB always (accepted, never executed, logged: TASKS #622). `. /lib/falcon.sh` went with them (none
#    of its helpers is used here any more).
# ⭐ #CLONE-DELTA(in-process reload, TASKS #620, DECISIONS D34, 2026-10-15; DEVIATIONS §G "in-process re-registration"): a
#    setting never restarts omcid any more. `config_onu reload` (Save & Apply) calls `ubus call omcid reload`; omcid re-reads
#    its configuration and re-registers IN-PROCESS for what the OLT must re-read. `reload` here is the same (SIGHUP to omcid,
#    which reloads without a reply) — stock2's reload_service (stop, `optic.sh restart`, start) is gone. A PROCESS restart
#    (`/etc/init.d/omcid.sh restart`: the monitor's, for a hung omcid) needs no line cycle from outside: every omcid that is not
#    the boot's first switches the PON line off and on itself before it builds its MIB. The start record
#    (`config_onu omcid_record`) and OMNG_OMCID_RESTART retired with config_onu's restart.
#
# Boot flow position: START=33 (stock2: 85; #482 moved the chain after S20network), runs after /etc/init.d/gpon (21: the whole
# bring-up — onu.sh's and pin_cfg.sh's steps among it, `config_onu boot`, TASKS #657 step B).

# START=14: right after /etc/init.d/gpon (13), the whole hardware set-up — the PON line first. The firewall (19) and the network
# service (20) start after it: until netifd takes the interfaces up the drivers hand no frame of theirs to the kernel, so the
# ruleset is in place before one can arrive. What omcid asks netifd for waits until netifd runs.
START=14

USE_PROCD=1

OMCID_BIN=/usr/sbin/omcid

start_service() {
	local failsafe_delay why

	# #CLONE-DELTA(native bring-up: an incomplete start-up holds omcid) (TASKS #657 step B, W898 F4; DEVIATIONS §G "native
	#    bring-up" D-10): /etc/init.d/gpon's chain leaves /var/run/omci-ng/boot_incomplete when the optic step was skipped
	#    (/dev/optic0 never appeared) or stopped at its bound — the PON set-up (onu.sh's ploam_init … gpei) then did not run, as
	#    it never did after optic.sh's spin. omcid would enable the line on a driver without its laser calibration: it is not
	#    started (one line says why; a reboot retries). The file exists only on an image whose bring-up is `config_onu boot`.
	if [ -e /var/run/omci-ng/boot_incomplete ]; then
		why=
		{ read -r why < /var/run/omci-ng/boot_incomplete; } 2>/dev/null
		logger -p daemon.err -t "[omcid]" "omcid not started: the module's start-up did not complete (${why:-reason unknown}); the PON line stays off until a reboot completes it"
		return 0
	fi

	# omcid starts at once all the same: the LAN port, SSH and the web interface, which the window is for, work only once it runs.
	# The PON line is held down instead (`config_onu failsafe_hold`), and a second instance lets it go when the time is over.
	failsafe_delay=$(uci -q get gpon.onu.failsafe_delay)
	set -f
	set -- $failsafe_delay
	set +f
	failsafe_delay=$*
	if [ -n "$failsafe_delay" ] && ! printf 'gpon.onu.failsafe_delay=%s\n' "$failsafe_delay" | config_onu key_check >/dev/null 2>&1; then
		logger -p daemon.err -t "[omcid]" "gpon.onu.failsafe_delay '$failsafe_delay' is not a number of seconds from 0 to 3600: omcid starts without a delay"
		failsafe_delay=
	fi
	if [ ! -e /var/run/omci-ng/omcid.json ] && [ -n "$failsafe_delay" ] && [ "$failsafe_delay" -gt 0 ] 2>/dev/null; then
		config_onu failsafe_hold "$failsafe_delay" || failsafe_delay=
	else
		failsafe_delay=
	fi
	# (started again while the delay runs: the rest of it)
	[ -e /var/run/omci-ng/line_hold.failsafe ] && failsafe_delay=1

	procd_open_instance
	procd_set_param respawn
	procd_set_param command ${OMCID_BIN}
	procd_set_param stdout 1
	procd_set_param stderr 1
	# #CLONE-DELTA(boot order: omcid priority, TASKS #482, 2026-09-28): omcid needs ~3.7 s from its start to enabling the LAN
	# port, and procd runs the next rc.d scripts (ocal, cron, uhttpd, ucitrack and their `running` checks) meanwhile, on a CPU the
	# GPON island shares (#535: the driver calls run on CPU0). A modest priority lets its start-up (and OMCI handling later) win
	# the CPU; stock2: nice 0.
	procd_set_param nice -5
	# #CLONE-DELTA(OLT firmware guard, TASKS #485, 2026-09-28): omcid runs mtd / fw_setenv / fw_printenv by bare name (its
	# env reads — the U-Boot overrides mib_file / omci_iop_mask among them since TASKS #619 — included); on an OLT software
	# download stock2's wrote the image into the slot NOT running and committed it (stock2 removed only the reboot). This
	# directory, first in omcid's PATH and nobody else's, keeps those writes off the flash and the U-Boot env while
	# gpon.onu.olt_fw_guard is not '0' (omci-utils-ng src/fwguard/files/common.sh). stock2: procd's PATH. ⛔ Never drop it
	# (DECISIONS D36: the guard stays).
	procd_set_param env PATH=/usr/libexec/omci-ng/guard:/usr/sbin:/usr/bin:/sbin:/bin
	procd_close_instance

	[ -z "$failsafe_delay" ] || {
		procd_open_instance failsafe
		procd_set_param command /usr/sbin/config_onu failsafe_wait
		procd_close_instance
	}
}

# After procd has started omcid, which does not read the result. Nothing to say about a start that was held.
service_started() {
	[ -e /var/run/omci-ng/boot_incomplete ] || config_onu cred_check
}

# #CLONE-DELTA(in-process reload, TASKS #620): omcid re-reads its configuration itself (SIGHUP = `ubus call omcid reload`
# without a reply). stock2: stop, `optic.sh restart` (the laser controller re-calibrated for a re-activation), start.
reload_service() {
	procd_send_signal omcid.sh instance1 HUP
}
