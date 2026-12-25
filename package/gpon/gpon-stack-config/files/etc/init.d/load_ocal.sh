#!/bin/sh /etc/rc.common
# Copyright (C) 2007 OpenWrt.org
# Copyright (C) 2011 lantiq.com
# (behind the web server, 36: a test signal and the clock outputs, which no page needs)
START=37
USE_PROCD=1


start_service() {
	:
}

# #CLONE-DELTA(native bring-up) (TASKS #657 step B, W888 §6 item 4 / W889 F-a; DEVIATIONS §G "native bring-up"): stock's
#   env arms (bertEnable=1: sleep 10, `optic bertms 23`, `optic berte`; is1PPS_mode=true: `onu gpetpcs 2 0 0 0 0`;
#   isTod_init=true: `onu gpetpcs 2|0 3 0 0 0`, sleep 2, `onu gpeti 4095 100 1` — each failure echoed as before; the stty and the
#   asc0 GPIO arm stay omitted, see above) are step B of `config_onu boot` (omci-utils-ng src/config_onu/boot/cb_steps.c
#   cb_step_ocal_env), run here, where they ran right after procd was handed the instance (until W933). `--at-boot`: the verb refuses a
#   hardware stage without it; `1000>&-`: procd's lock fd is not handed to it (W898 F7).
service_started() {
	# what the hardware set-up printed while it ran beside the scripts (gpon_early)
	cat /var/run/omci-ng/boot.out 2>/dev/null
	config_onu boot ocal --at-boot 1000>&-
}
