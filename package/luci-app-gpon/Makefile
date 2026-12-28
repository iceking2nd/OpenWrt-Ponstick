# luci-app-gpon — the GPON pages of the stock2 donor image, rewritten as a modern LuCI app.
#
# ⭐ PROVENANCE (user decision 2026-09-23: the userland donor is "stock2", the developer's newest image,
#    huawei-ma5671a_new_busybox_kernel_19.07-squashfs.image, extracted to unpacked/stock2/rootfs/).
#    stock2 ships four JS views (www/luci-static/resources/view/gpon/{config_onu,config_goi,config_info}.js
#    + view/status/include/30_gpon.js), a menu.d file and a Lua controller serving two JSON endpoints.
#    This package keeps their URLs, their UCI keys (/etc/config/gpon) and their behaviour, and changes:
#      · the Lua controller -> an rpcd ucode plugin (root/usr/share/rpcd/ucode/luci.gpon): no Lua runtime,
#        every CLI call under `timeout`, the polled status cached 3 s; its on-demand blocks (U-Boot, flash, unit-env, stick
#        identity, calibration decode, receiver limits, MAC table) in root/usr/share/ucode/luci/gpon_tools.uc, loaded on first
#        use and dropped 120 s after LuCI's last use (W909, TASKS #658 W903 F3);
#      · correctness fixes, each named in the view's header (validation of every field that config_onu
#        interpolates unquoted into shell commands; the missing OMCI log-level field; a datatype with a
#        stray '.'; "switch partition" refused unless the other slot holds a bootable image); since #531 (2026-10-03)
#        no "restore original OMCID" (it undid a binary patch only older firmware made), the software / OMCC versions
#        plain fields, no stock lib_hook.so hex-log switch, no raw VLAN dump;
#      · English source strings rewritten from the author's Chinese (his English msgids had typos and
#        several wrong meanings), a tooltip on every field, and zh_Hans, ru, ms and pt catalogues (po/<lang>/gpon.po; the image
#        ships English only: a unit gets them in package/luci-i18n-peterpon's one package per language, TASKS #713);
#      · the PLOAM password gets a Text / Hex format (gpon.onu.ploam_password_fmt, 2026-10-06; absent = text, so an old
#        /etc/config/gpon reads the same): stock2's field took up to 10 characters of a narrow safe set, as a C string; the ONU
#        sends exactly 10 bytes, so text = up to 10 printable ASCII characters padded with 0x00 and hex = the 10 bytes as 20
#        digits (a 0x00 inside included), the bytes shown under the field (omci-utils-ng IMPL_CONFIG_ONU.md §3 F6);
#      · #CLONE-DELTA(user: lan-link-mode) #369: disable_rx_los_status stays "LAN always enabled", applied
#        without a reboot by config_onu's pins (a Save & Apply; at boot `config_onu boot`'s host_pin step) (DEVIATIONS B24 / §G).
#      · #CLONE-DELTA(user: D17 identity truthfulness) TASKS #462: no "Custom ONT Identity" checkbox — the vendor ID,
#        equipment ID and ONT version ARE what the OLT receives (defaults SPGA / SPGMAC / CC4.A, what omcid always sent),
#        each a row of What the OLT sees beside the model's own value (omcid's persona.cells, W1345: the owner's value only
#        behind its switch "Use my own value"); DEVIATIONS §G.
#      · TASKS #465 (W519, user decisions Q1-Q7 2026-09-25): every "reboot to apply" text says what Save & Apply really
#        does, from the backend's own declaration (`config_onu apply_rules` via luci.gpon apply_caps; interface:
#        port_scoping/REBOOT_ON_CONFIG_REPORT.md §6); the ONU page asks before a Save & Apply that restarts omcid; the
#        calibration import is written to U-Boot at Save & Apply (`config_onu update`; since D39 by config_onu's reload of
#        the committed import), not at the next clean reboot; "Reboot now" (partition switch, calibration) and "Restart omcid now" (OMCI log settings).
#    Record: port_scoping/USERLAND_PROVENANCE_2026-09-03.md §7.
#
# ⭐ SIX PAGES ARE OURS, NOT THE DONOR'S (TASKS #498 added Status → Under the hood, Realtime — Status → Realtime Graphs itself
#   since #531 (user, 2026-10-03; menu.d/luci-peterpon-realtime.json is shipped; stock's tabs, which draw only the management
#   port here, are not shipped since W1439 FS: package/luci-overrides/modules/luci-mod-status) — and System → About; the donor's Module Info page is retired into Under the hood's Identity section; the Overview
#   box became the "Fibre (GPON)" card, include/15_gpon.js. Design + as built: port_scoping/omci_utils/DESIGN_LIVE_PAGES_498.md;
#   checks: luci_live_check.py, luci_takeover_check.py).
#  · GPON -> Connection (view/gpon/connection.js, TASKS #486 P4, 2026-09-28; the menu's first page) — the Connection
#    Assistant for a person who knows nothing about GPON: one sentence of the overall state with the fix button, the journey
#    Light · Registered · Talking to your provider · Service set up · Traffic, a picture of the services and how each VLAN is
#    handled (tools/gpon_svg.js serviceFlow), finding cards with a risk chip, Undo, the identity forms, the firmware-guard
#    notice (#485), and a collapsed "For experts" (decoded MIB, downloads of the OMCI recording and the report). Presentation
#    helpers in tools/gpon.js (hero, stepper, findingCard, riskBadge, notice, details, switchCtl, icon). Backend: luci.gpon
#    assist_* / services / trace_* / guard_set (the ASSIST block; `services` = omcid's Service Map, TASKS #672), which runs omci-utils-ng's diagnose.uc / fixes.uc IN
#    PROCESS; without the assistant the page says so and shows the first two checks from the basic status (no dependency).
#    As built: port_scoping/isp_compat/IMPL_P4_LUCI.md; checks: luci_rules_check.py, luci_local_render.py --page connection.
#  · GPON -> PON Logger (view/gpon/logger.js, W427, 2026-09-24) — the page for the
#    gpon-pon-watch diagnostics logger: running / start-at-boot / start-stop, the capture's READINESS (computed by the
#    daemon from the fibre-day runbook's timings, /var/run/pon_watch.json) and the report download (cgi-io, ACL granted
#    for /tmp/pon_report.tgz only). Backend: luci.gpon logger_status / logger_control / logger_pack. It renders
#    "Not installed" when the logger package is absent, so it adds no dependency.
#
# ⭐ SIMPLE / EXPERT MODE (TASKS #518, user decision 2026-10-01; design: port_scoping/LUCI_SIMPLE_EXPERT_SPEC_2026-10-01.md). One
#   switch, gpon.ui.expert ('1' = expert, absent = simple, the fresh-install default), at the top of GPON → ONU Configuration; the
#   About page states the mode. Simple mode: the menu has Connection · Realtime · ONU Configuration · PON Logger · Under the hood ·
#   About; ONU Configuration shows Authentication / Identity / Connection type plus "Set on this unit" (every other option not at
#   its default — view/gpon/config_onu.js ONU_MODE, the one table); Connection hides the QoS panel and "For experts". Expert mode
#   = everything, as before. The expert pages (MIB, Optical Calibration, Boot loader) are ALWAYS routable and untitled in
#   menu.d/luci-app-gpon.json; their titles come from root/usr/share/peterpon/menu.d/luci-app-gpon-expert.json, copied into
#   menu.d only in expert mode (luci.gpon ui_mode_set; at the first boot after an install/upgrade by
#   root/etc/uci-defaults/97_luci-gpon-ui-mode; the pages read the mode through LuCI's uci, W909) — LuCI's
#   `depends.uci` was measured to be cached and to block a direct URL (luci_ui_mode_check.py L). Checks: luci_ui_mode_check.py
#   (menu, backend, migration) and luci_local_render.py --ui-modes (every page in both modes; Simple saves what Expert saves).
#
# ⚠ THE PAGES DRIVE THE HARDWARE THROUGH THE GPON TOOLS (omng's applets: config_onu, onu, otop, optic, …; the donor's
#   goi_store_uboot.sh) and parse the text output of onu / otop / optic — changing such a verb's output format breaks the
#   Overview card and Under-the-hood values silently. The applets' JSON documents (omci-ng/1) are parsed by schema.

include $(TOPDIR)/rules.mk

LUCI_TITLE:=GPON/XGS-PON ONU configuration (Lantiq Falcon / MaxLinear PRX300 SFP)
LUCI_DESCRIPTION:=ONU identity/VLAN/interoperability, optical calibration and module status pages for \
	the Lantiq Falcon / MaxLinear PRX300 PON ONU stack, as a JavaScript LuCI app.
# +gpon-stack-config pulls gpon-stack-bin and the kmods transitively (#325) on Falcon; on PRX300
# all kernel drivers (sfp_i2c, pon_mbox, pon_eth) are built-in and omci-utils-ng provides omcid/omng.
LUCI_DEPENDS:=+luci-base +TARGET_lantiq_falcon:gpon-stack-config +TARGET_lantiq_prx300:omci-utils-ng +TARGET_cortina_saturn:omci-utils-ng +rpcd-mod-ucode +ucode-mod-fs +ucode-mod-uci +ucode-mod-math +ucode-mod-digest +ucode-mod-ubus +uclient-fetch
LUCI_PKGARCH:=all

PKG_LICENSE:=Apache-2.0
PKG_MAINTAINER:=MA5671A OpenWrt port

# The image's identity file /etc/peterpon_release (the About page, the Overview card, the banner) is written by the
# omci-utils-ng package since TASKS #657 A6 (2026-10-24): omng and pon_watch read it too, and they must not depend on
# this optional LuCI app having been installed.

# Absolute include: this package lives in package/, not inside the luci feed, so the
# feed-relative `include ../../luci.mk` used by in-feed apps cannot work here.
include $(TOPDIR)/feeds/luci/luci.mk


# call BuildPackage - OpenWrt buildroot signature
