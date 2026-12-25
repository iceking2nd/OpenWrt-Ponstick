'use strict';
'require view';
'require form';
'require uci';
'require ui';
'require fs';
'require poll';
'require network';
'require tools.gpon as gpon';
'require tools.gpon_svg as gsvg';
'require tools.pp_models as ppm';
'require tools.pp_fidelity as ppfid';
'require tools.pp_theme as ppt';

/*
 * GPON ONU configuration — the stock2 donor's page (www/luci-static/resources/view/gpon/config_onu.js),
 * same UCI keys (/etc/config/gpon, section 'onu'), same URL, rewritten for correctness:
 *  · every field validated — by the module's own rules (gpon.vKey: its option registry's forms, luci.gpon key_forms; W1025);
 *  · the multicast-translation datatype no longer carries a stray '.' that disabled validation;
 *  · PLOAM / LOID passwords are plain text (stock2 masked them; D12 amended 2026-10-01: a page hides nothing, TASKS #521);
 *  · the PLOAM password has a Text / Hex format (OURS, gpon.onu.ploam_password_fmt, 2026-10-06): the ONU sends exactly 10 bytes,
 *    text = up to 10 printable characters padded with 0x00 (space and symbols allowed: omci-utils-ng's config_onu passes the value
 *    as one argv word), hex = all 10 bytes as 20 digits (a 0x00 inside included); the bytes are shown under the field as typed.
 *    The rules are gpon.js PLOAM-PURE = config_onu's co_pure.c, one vector file (IMPL_CONFIG_ONU.md §3 F6);
 *  · stock2's "Switch active partition" button is not here: which firmware starts is chosen on GPON › Flash (TASKS #671 — one place);
 *  · disable_rx_los_status keeps our #369 semantics ("LAN always enabled", applied without reboot);
 *  · o1_watchdog (OURS, W446, user decision 2026-09-24) switches the driver's "stuck in O1" reboot on/off —
 *    stock arms it unconditionally on calibrated units; ours defaults OFF (DEVIATIONS §G);
 *  · lan_watchdog (OURS, W448, user decision 2026-09-24) decides whether the driver's LAN traffic watchdog
 *    reboots cleanly or only logs — stock's driver hangs until the hardware watchdog resets it; ours defaults
 *    to logging only (DEVIATIONS §G);
 *  · fifo_overflow_action (OURS, TASKS #465 user decision Q7, W518): what omci-utils-ng's image monitor does when an event
 *    reader of the ONU driver stops reading (> 25 new "FIFO[device] overflow" lines) — restart omcid (default), reboot
 *    (stock) or log; IMPL_MONITOR.md §12;
 *  · every field carries a tooltip (four languages through the gpon catalogue);
 *  · only omci-utils-ng's programs ship (config_onu, monitor, sfp_i2c, and since TASKS #375 omcid itself, lib_hook's code
 *    inside it): every text describes THEM
 *    (#531, user 2026-10-03 — the two-tool-set notes, the stock-monitor comparisons and the older-backend branches are gone),
 *    and the options only the stock helpers read went with them (hook_debug, the stock lib_hook.so's hex log). los_restore,
 *    los_restore_window, cop_reboot and sfp_eeprom.default.allow_host_boot_env are omci-utils-ng's (W501);
 *  · "Restore Original OMCID" is gone — it undid a binary patch only older firmware made (#531);
 *  · WHAT THE OLT SEES (W1345: the r684 identity pages' design §2 / §6; the backend contract W1334 §5.5 / §5.6 / §5.5.1): every
 *    value the OLT reads from the module, ONE home each. Top to bottom: the one-time notice of the identity settings an update reset
 *    (luci.gpon identity_notice = config_onu notice --json: each one with its old value — shown ONLY there — and where it is set
 *    now; Dismiss = config_onu notice --dismiss), "The operator's ONT model" (gpon.onu.persona: a picker button opening THE model
 *    chooser, tools/pp_models.js — search, a maker filter, Suggested first, each model with its service point, the unit's custom
 *    profiles from UCI; the library is fetched when the chooser opens, not at page load), under it ONE line when values set on
 *    this module replace the model's (persona.cells[] with `same` false, gpon.cellsReplacing; after a pick not saved yet, omcid's profile_resolve of that draft names
 *    each one — a pick changes the model option ONLY, nothing of the owner's is unset), then one row per COMMON value
 *    (gpon.cellRow over gpon.identityRows — key_forms' tables joined by id with persona.cells[] —, each row found by its home
 *    option — Vendor ID, Equipment ID, ONT Version, Software Version, Software Version (Image 1), OMCC Version: the six gpon.onu
 *    options whose one home this tab is): the model's value always shown with where it comes from, the value set on this unit
 *    only behind the switch "Set on this unit" (off = the option deleted, on with nothing typed = refused); the IP host's MAC
 *    address (r684 part IM1, TASKS #824: a value the OLT reads whose one home is Network › Interfaces › Devices — shown read-only
 *    as omcid answers the OLT now, luci.gpon iphost, with the link there; "hidden from the OLT" with no IP host); the shape question
 *    (uni_type, both modes — its one editor, design §7.2 — with the model's own beside it) and, in Expert mode, "How identity
 *    works" (gpon.identityHow, the ONT Profile page's text). The vendor ID, equipment ID and
 *    ONT version are exactly what the OLT receives (D17, TASKS #462); omcid reads them from UCI itself (D37); config_onu still
 *    keeps the vendor / equipment ID in the emulated EEPROM, the flash-surviving anchor (#559). The custom profiles and their
 *    values, the shape and Share are on GPON › ONT Profile (view/gpon/profile.js).
 *  · the VLAN tab is "Delivery": what the ROUTER receives (uvlan, tvlan, their status rows, the management VLAN's status, the TV
 *    line); uni_type is What the OLT sees' (veip_layout, pon_slot, ip_hosts and mib_file are GPON › ONT Profile's).
 *  · W1461 LR2 (the owner, 2026-12-06: no toggles nobody understands): every setting that exists only to reach O5 or deliver a
 *    service — the registry's `rescue` rows — has ONE home, the "Last-resort settings" of GPON › Connection; the Advanced tab's
 *    one line points there. Gone from here: mgmt_vlan, olt_fw_version, start_offset, ignore_rx_loss, sn_power_cycling, a0_br_nominal,
 *    a0_source, o1_watchdog, lan_watchdog, tryreboot, lct_restart_try, cop_reboot, fifo_overflow_action, enable_txstatus (their
 *    counts and track addresses stay on Automatic Maintenance). The identity rows uni_type and omcc_version stay (What the OLT sees).
 *  · what Save & Apply does, per option (TASKS #465, W519, user decisions Q1-Q7 2026-09-25): the backend DECLARES it
 *    (`config_onu apply_rules` through luci.gpon apply_caps; the interface is REBOOT_ON_CONFIG_REPORT.md §6), each text
 *    says it (at once / the ONU re-registers — omcid's in-process re-registration since TASKS #620, the process keeps
 *    running / at the next boot), and when a Save & Apply will re-register the ONU the page lists the options that cause it
 *    in a notice above the form, kept current while the fields change (gpon.applyNoticeWatch; D39, W816: LuCI's own Save /
 *    Save & Apply — the W519 pre-save dialog is gone). Without a declaration (an older config_onu) the texts stay the ones true for
 *    that backend; a declared effect this page does not know says nothing (gpon.applyText). GPON SN and PLOAM password keep
 *    "reboot to register" until the in-process re-registration is confirmed on fibre (Q3; LUCI_OPTIONS_AUDIT §5). "Re-register
 *    Now" (TASKS #620; was "Restart omcid now") asks omcid for a re-registration with the saved settings; the partition switch
 *    offers "Reboot now".
 *  · every reboot / restart text says what the code does (W618, 2026-09-27; port_scoping/scripts/luci_apply_check.py
 *    texts half T1-T5 pins it against `config_onu apply_rules` and cmd_reload): the header says Save & Apply never
 *    reboots except "Reboot Once"; GPON SN / PLOAM password say the user reboots; "Reboot Once" says it needs a delay;
 *    the two "reboot loop" warnings say what really happens (no service; a reboot only through an Automatic
 *    Maintenance option).
 *  · the hidden settings (TASKS #486 P6; ISP_COMPAT_REPORT.md K11, K27, K48, K51): failsafe_delay on Advanced (config_onu
 *    declares it next_boot); pon_slot, ip_hosts (W866), veip_layout (TASKS #517) and omci_iop_mask (six switches, W1231 C1) are
 *    GPON › ONT Profile's (W1234). omcid's own log and OMCI recording (omci_record, omci_log_level, omci_log_to_console) are
 *    the PON Logger page's card "OMCI log" (TASKS #790, W1339: one home with the recording's downloads).
 *  · Simple / Expert mode (OURS, TASKS #518, user decision 2026-10-01; port_scoping/LUCI_SIMPLE_EXPERT_SPEC_2026-10-01.md): the
 *    switch at the top (gpon.ui.expert, written at once by luci.gpon ui_mode_set — no Save & Apply, no omcid restart; the page
 *    reloads). Expert = every tab (and the ONT Profile page in the menu). Simple = three tabs: Authentication, What the OLT sees
 *    (W1206: the shape question replaced the Connection type tab) and "Set on this unit", which holds every other option of this
 *    page whose stored value is not its default
 *    (ONU_MODE below, the ONE table of placements and defaults). ⚠ The data model does not change with the mode: EVERY option is still created and rendered,
 *    with its depends, validation and write — the hidden ones in a pane that is taken out of the tab group and not displayed
 *    (simpleHide). An option that is not rendered at all would be "inactive" to LuCI's form, and Save would DELETE it
 *    (form.js AbstractValue.parse: inactive and not retain → remove); one that is not created would break the depends of the
 *    options shown (isDependencySatisfied reads a missing option as unset). So Save & Apply writes the same thing in both modes.
 *  · THE ROUTE STRIP (W1227, W1229) above the tab menu: the operator, the fibre, Authentication, the nameplate the module carries
 *    (What the OLT sees), the services on the cable (Delivery), the router; each stage's state from the documents the page
 *    reads (omcid_state's PLOAM state, profile_get, services) and a click opening its tab (Simple mode's Delivery: the
 *    Connection page). When the line is not complete at load (registering, or registered with no service — the page reloads
 *    right after a Save & Apply that registers again) it reads those three again at +3, +6, +12, +24 and +48 s and stops at the
 *    first complete answer (gpon.followUntil); otherwise no timer at all. Not a form option: Save sees nothing of it.
 * Save & Apply: /etc/config/gpon changes reach `config_onu reload` (config_onu's procd trigger — ONE transaction: persist, the
 * driver knobs incl. o1_watchdog / lan_watchdog / the pins, omcid's reload, the VLAN recipe request; TASKS #621 Step 4), and the
 * HUP of omci_ngd and the monitor. The boot-only options are read by `config_onu boot` (/etc/init.d/gpon, TASKS #657 step B).
 */

function T(o, text) { return gpon.tip(o, text); }
/* an option's help text (part i, or every part): the module's table, gpon_keys.h GPON_KEY_GUIDE (W1265) — one home for the text
 * this page shows and the AI-agent reference reads; translated at run time (msgids: msgids/gpon_keytext.js) */
function K(key, i) { return gpon.keyText(key, i); }


/* ONU-MODE BEGIN — TASKS #518: the ONE table of this page's options for Simple mode (luci_local_render.py, luci_ui_mode_check.py
 * and gpon_keys_check.py read this block as JSON).
 * Every option the page creates has a row (a missing row is a check failure, and the page shows such an option under "Set on
 * this unit"). simple: the Simple-mode tab (basic = Authentication, ident = What the OLT sees); without it the
 * option is EXPERT: in Simple mode it is shown under "Set on this unit" exactly when its stored value is not a default.
 * The DEFAULT forms of an option come from the module's option table (TASKS #777 R3: gpon_keys FORM.def through rpcd key_forms,
 * gpon.keyDef): the shipped value plus the stored forms its reader treats the same (null = absent). A LIST option is at its
 * default exactly when it holds no item. (The identity's six common values are What the OLT sees' own rows in both modes, W1345;
 * the rest of the profile is GPON › ONT Profile's.)
 * uci: where the option lives when it is not gpon.onu. Buttons and notes (names starting with "_") have a row only when Simple
 * shows them; the others are hidden in Simple mode. */
const ONU_MODE = {
	"pon_mode": { "simple": "basic", "def": [ null, "xgspon" ] },
	"pon_mac": { "simple": "basic" },
	"saturn_phy6": { "simple": "basic", "def": [ null, "8" ] },
	"saturn_epon_mode": { "simple": "basic", "def": [ null, "2" ] },
	"epon_loid": { "simple": "basic" },
	"epon_password": { "simple": "basic" },
	"saturn_epon_enc": { "simple": "basic", "def": [ null, "5" ] },
	"saturn_olt_type": { "def": [ null, "ALCL" ] },
	"saturn_gpon_mode": { "def": [ null, "0" ] },
	"nSerial": { "simple": "basic" },
	"_auth_mode": { "simple": "basic" },
	"omci_loid": { "simple": "basic" },
	"omci_lpwd": { "simple": "basic" },
	"ploam_password_fmt": { "simple": "basic" },
	"ploam_password": { "simple": "basic" },
	"omci_psk": { "simple": "basic" },
	"_laser_tx": { "simple": "basic" },
	"_ident_nav": { "simple": "ident" },
	"_persona_now": { "simple": "ident" },
	"persona": { "simple": "ident" },
	"vendor_id": { "simple": "ident" },
	"equipment_id": { "simple": "ident" },
	"ont_version": { "simple": "ident" },
	"omcid_version": { "simple": "ident" },
	"omcid_version2": { "simple": "ident" },
	"omcc_version": { "simple": "ident" },
	"_ident_iphost": { "simple": "ident" },
	"uni_type": { "simple": "ident" },
	"mib_file": {},
	"uvlan": {},
	"_uvlan_status": {},
	"_vlan_probe": {},
	"auto_vlan": {},
	"tvlan": {},
	"_tvlan_status": {},
	"nto1_vlan": { "def": [ null, "auto" ] },
	"mcast_no_learn": { "def": [ null, "0" ] },
	"mgmt_vlan": {},
	"mgmt_mac": {},
	"_mgmt_status": {},
	"lct_vlan": {},
	"lct_vlan_mode": { "def": [ null, "extra" ] },
	"lct_vlan_proto": { "def": [ null, "dhcp" ] },
	"lct_vlan_ipaddr": {},
	"lct_vlan_gateway": {},
	"_lct_vlan_status": {},
	"vlandebug": { "def": [ null, "0" ] },
	"olt_fw_download": { "def": [ null, "pretend" ] },
	"olt_image_sink": {},
	"pon_load_sweep": {},
	"start_offset_learn": {},
	"olt_fw_guard": { "def": [ null, "1" ] },
	"power_saving": {},
	"disable_rx_los_status": { "def": [ "1" ] },
	"ignore_rx_loss": { "def": [ null, "0" ] },
	"sn_power_cycling": { "def": [ null, "0" ] },
	"lan_policer": { "def": [ "0", null ] },
	"lan_policer_cir": {},
	"lan_policer_cbs": {},
	"host_shaper": {},
	"host_shaper_rate": {},
	"host_shaper_burst": {},
	"lldp_mndp": {},
	"asc": { "def": [ null, "0" ] },
	"cpu_boost": { "def": [ null, "0" ] },
	"allow_host_boot_env": { "uci": "sfp_eeprom.default", "def": [ null, "0", "no", "off", "false" ] },
	"chip_write": { "uci": "sfp_eeprom.default" },
	"a0_vendor_name": { "uci": "sfp_eeprom.default" },
	"a0_vendor_oui": { "uci": "sfp_eeprom.default" },
	"a0_vendor_pn": { "uci": "sfp_eeprom.default" },
	"a0_vendor_rev": { "uci": "sfp_eeprom.default" },
	"a0_vendor_sn": { "uci": "sfp_eeprom.default" },
	"a0_date_code": { "uci": "sfp_eeprom.default" },
	"write_protect": { "uci": "sfp_eeprom.default" },
	"failsafe_delay": {},
	"totalrebootwait": {},
	"totalreboottry": {},
	"total_lct_try": {},
	"total_lct_wait": {},
	"trackip1": {},
	"trackip2": {},
	"disable_sigstatus": {},
	"los_restore": {},
	"los_restore_window": {},
	"rebootlog": {},
	"rebootdirect": {},
	"rebootwait": {}
};
/* ONU-MODE END */

/* is the stored value of option `name` one of its defaults (the module's option table, gpon.keyDef; absent / '' = null)? A list value is a default
 * only while it is empty; false for an option without a row */
function onuDefault(name) {
	const r = ONU_MODE[name];
	if (!r)
		return false;
	const at = (r.uci || 'gpon.onu').split('.');
	const v = uci.get(at[0], at[1], name);
	if (Array.isArray(v))
		return v.length === 0;
	return gpon.keyDef((r.uci || 'gpon.onu') + '.' + name).indexOf((v == null || v === '') ? null : String(v)) >= 0;
}

/* the Simple-mode tab of option `name`: its own (ONU_MODE simple), 'set' for an expert option that is not at its default, or
 * '_hidden' (notes and buttons without a row, and expert options at their default) */
function simpleTab(name) {
	const r = ONU_MODE[name];
	if (r && r.simple)
		return r.simple;
	if (String(name).charAt(0) === '_')
		return '_hidden';
	return onuDefault(name) ? '_hidden' : 'set';
}

/* Simple mode, after every render of the map (the first one and the one after each Save): the '_hidden' pane leaves the tab
 * group (its menu entry is removed; the pane moves into an undisplayed box INSIDE the map, so LuCI's form still finds,
 * validates and saves its fields), and a tab is active. */
function simpleHide(mapEl) {
	const pane = mapEl.querySelector('[data-tab="_hidden"][data-tab-title]');
	if (!pane)
		return;
	const group = pane.parentNode;
	const menu = group.previousElementSibling;
	const li = menu ? menu.querySelector('li[data-tab="_hidden"]') : null;
	if (li)
		li.remove();
	pane.removeAttribute('data-tab-title');
	pane.setAttribute('data-tab-active', 'false');
	const box = E('div', { 'class': 'gpon-simple-hidden', 'style': 'display:none', 'aria-hidden': 'true' });
	group.parentNode.insertBefore(box, group.nextSibling);
	box.appendChild(pane);
	if (menu && !menu.querySelector('li.cbi-tab')) {
		const first = Array.prototype.filter.call(menu.querySelectorAll('li[data-tab]'), function(l) { return l.style.display !== 'none'; })[0];
		if (first) {
			first.classList.add('cbi-tab');
			first.classList.remove('cbi-tab-disabled');
			group.querySelectorAll(':scope > [data-tab]').forEach(function(p) {
				p.setAttribute('data-tab-active', p.getAttribute('data-tab') === first.getAttribute('data-tab') ? 'true' : 'false');
			});
		}
	}
}

return view.extend({
	load: function() {
		const sfpJson = L.resolveDefault(fs.read('/var/run/omci-ng/sfp_i2c.json').then(JSON.parse), null);
		return Promise.all([
			uci.load('gpon'),
			L.resolveDefault(gpon.callIdentityNotice(), null),         /* W1345: the one-time notice of the identity settings an update reset */
			L.resolveDefault(gpon.callApplyCaps(), {}),
			sfpJson,                                                    /* IO4: what the router reads */
			L.resolveDefault(network.getNetwork('mgmt'), null),   /* #604: the managed mgmt interface, to show its live address */
			L.resolveDefault(gpon.callServices(), null),               /* W1010: whether each local VLAN setting is in force */
			gpon.loadKeyForms(),                                        /* W1025: the registry's forms every field validates by */
			gpon.profileGet(null),              /* W1189: what the OLT sees — omcid.json persona, version 2 */
			L.resolveDefault(gpon.callOmcidState(), null),              /* W1227: the PLOAM state (the route strip's Authentication) */
			L.resolveDefault(gpon.callAgentPage(), null),               /* W1206: an imported profile on trial (the journal's open one) */
			sfpJson.then(function(j) {
				const ea = (j && j.sfp_i2c && Array.isArray(j.sfp_i2c.eeprom_addr)) ? j.sfp_i2c.eeprom_addr : null;
				return (ea && ea[0] !== 0xFF) ? null : gpon.stickId();
			}),
			gpon.board(),
			L.resolveDefault(gpon.callStatus(), {}),
			L.resolveDefault(gpon.callMibTemplates(), {}),
			L.resolveDefault(network.getNetwork('lct_vlan'), null),
			L.resolveDefault(network.getNetwork('lan'), null),
			L.resolveDefault(gpon.callIpHost(), null)
		]);
	},

	render: function(data) {
		const caps = data[2] || {};
		const eff = function(key, trigger) { return gpon.applyEffect(caps, key, trigger); };
		const restarts = function(key) { return eff(key) === 'reregister'; };   /* TASKS #620: omcid re-registers in-process */
		const omcidRunning = !!(caps.omcid && caps.omcid.running);
		/* #559: the serial the module presents (sfp_i2c.json identity.gpon_sn = the decoded A2 EEPROM — W922, TASKS #657 D2: a
		   view of gpon.onu.nSerial, and the boot's source only when neither the setting nor the U-Boot env's nSerial holds one).
		   Shown as the GPON SN field placeholder so the blank-by-design input reads "currently this, leave empty to keep", not
		   "unset". null when the module derives one from its MAC at boot (the onu step's last resort). */
		const effSerial = (data[3] && data[3].identity && data[3].identity.gpon_sn) || null;
		/* W1345 (the r684 identity pages' design §2): what the OLT sees — luci.gpon profile_get (omcid.json persona, version 2; null
		 * while omcid does not run): the model in force (name, label, how it was chosen, its evidence), its CELLS (persona.cells[]: per
		 * value the OLT reads, the model's value and where it comes from, the owner's, the one in force) and the owner's values that
		 * replace the model's (its cells[] with `same` false); the journal's open experiment (an imported profile on trial). The library itself
		 * is not read here (the chooser fetches it when it opens, W1229) */
		const pers = (data[7] && data[7].persona) || null;
		const persFam = (pers && pers.family) || {};
		const persBase = (pers && pers.base) || {};
		/* the base's label (else its name) */
		const persName = (pers && pers.name) ? String(pers.label || pers.name) : null;
		/* the devices the chooser handed back on this page (a model picked and not saved yet: its label on the button) */
		const picked = {};
		/* the rows of what the OLT reads (W1334 §5.6: key_forms' tables joined by id with persona.cells[] — gpon.identityRows — so a
		 * row is drawn with omcid down too). A row is found by its HOME, never by a table of this page's own */
		const rowOfUci = function(uciKey) { return gpon.identityRowOf(pers, uciKey); };
		/* the custom profiles of this unit (UCI sections `profile`, W1334 §5.6): the chooser lists them */
		const customProfiles = uci.sections('gpon', 'profile').map(function(x) {
			return { name: x['.name'], label: x.label != null ? String(x.label) : x['.name'], base: x.base != null ? String(x.base) : 'auto' };
		});
		let m, s, o;

		/* W1010: what the Service Map says about each local VLAN setting — in force or not, and whether an operator service carries
		 * it. The words come from the structured fields (placed / carried), in the page's language; omcid's own sentence (`why`,
		 * English) is the hover detail. Only the icon is coloured: the text keeps the theme's colour (the contrast gate). */
		const svcMap = data[5];
		const svcLocal = (svcMap && !svcMap.error && svcMap.local) ? svcMap.local : null;
		const ICON_OF = { ok: [ 'check', 'var(--success-color-high,#2e7d32)' ], warn: [ 'alert', 'var(--warn-color-high,#ef6c00)' ],
			err: [ 'cross', 'var(--error-color-high,#c62828)' ], wait: [ 'clock', 'currentColor' ] };
		const stLine = function(kind, text, detail, lead) {
			const ic = ICON_OF[kind] || ICON_OF.wait;
			return E('div', { 'style': 'display:flex; gap:.45em; align-items:flex-start; margin:.15em 0', 'title': detail || '' }, [
				E('span', { 'style': 'color:' + ic[1] + '; flex:0 0 auto; line-height:0; padding-top:.15em' }, [ gpon.icon(ic[0], 16) ]),
				E('span', {}, lead ? [ E('strong', {}, [ lead ]), ' ', text ] : [ text ]) ]);
		};
		const placedLine = function(st, lead) {
			if (!st)
				return stLine('wait', _('Takes effect once the OLT has set up the services.'), null, lead);
			if (st.placed !== true)
				return /^waiting/.test(st.why || '') ? stLine('wait', _('Waiting for the OLT to set up the line.'), st.why, lead)
					: stLine('err', _('Not in force.'), st.why, lead);
			if (st.carried === 'yes')
				return stLine('ok', _('In force: an operator service carries it.'), st.why, lead);
			if (st.carried === 'no')
				return stLine('warn', _('In force, but no operator service carries this VLAN: its frames reach no service.'), st.why, lead);
			return stLine('ok', _('In force.'), st.why, lead);
		};
		const refusedLines = function(opt) {
			return ((svcLocal && Array.isArray(svcLocal.refused)) ? svcLocal.refused : []).filter(function(r) { return r && r.option === opt; })
				.map(function(r) { return stLine('err', _('Not used: "%s".').format(r.text || ''), r.why); });
		};
		const vidWord = function(v) { return (v === 'untagged' || v === 'u') ? _('untagged') : (v === 'none') ? _('not delivered') : _('VLAN %d').format(+v); };

		/* r659 nosy pass: Simple mode has no Automatic Maintenance tab, so its description does not point there */
		const liveStatus = data[12] || {};
		const pmRaw = liveStatus.pon_mode ? String(liveStatus.pon_mode).toLowerCase() : '';
		const ponTag = (pmRaw === 'xgspon') ? 'XGS-PON'
			: (pmRaw === 'xgpon' || pmRaw === 'xgpon1') ? 'XG-PON1'
			: (pmRaw === '10g-epon') ? '10G-EPON'
			: (pmRaw === '10g1g-epon') ? '10G/1G-EPON'
			: (pmRaw === '1g-epon') ? '1G-EPON'
			: (pmRaw === 'ngpon2') ? 'NG-PON2' : null;
		m = new form.Map('gpon', ponTag ? _('%s ONU Configuration').format(ponTag) : _('GPON ONU Configuration'), gpon.isExpert()
			? _('Identity, VLAN and interoperability settings for the OLT. "Save & Apply" does not reboot the module; only "Reboot Once" (Automatic Maintenance tab) does. Each setting\'s description says when a change takes effect: at once, when Save & Apply makes the ONU register with the OLT again (a note above the form says so before saving), or only after a manual reboot.')
			: _('What the operator needs to let this module connect. "Save & Apply" does not reboot the module. Each setting says when a change takes effect.'));
		m.chain('sfp_eeprom');   /* allow_host_boot_env (Advanced tab) is sfp_eeprom.default, not gpon.onu */
		this.map = m;

		/* TASKS #518: the mode switch above the tabs, and in Simple mode the hidden pane taken out — after EVERY render of the
		   map (Save re-renders it, form.js Map.save → renderContents) */
		const expert = gpon.isExpert();
		const rc = m.renderContents;
		/* D39 (W816): what Save & Apply will do — a re-registration, a "Reboot Once" reboot — said above the form while the
		   fields change (the W519 pre-save dialog is gone; LuCI's own footer and apply path save the page) */
		const effects = E('div', { 'class': 'gpon-apply-notice', 'aria-live': 'polite' });
		let redraw = null;
		/* W1227: the route strip — created once, put back after each re-render (as the notice); its stages open LuCI's own tabs */
		let mapEl = null, tabbed = false;
		const strip = gpon.route({ simple: !expert, onStage: function(id) { if (mapEl) gpon.openTab(mapEl, id); } });
		m.renderContents = function() {
			return rc.apply(this, arguments).then(function(el) {
				if (!expert)
					simpleHide(el);
				const descr = el.querySelector(':scope > .cbi-map-descr');
				const sw = gpon.modeSwitch(expert, function() { return !!el.querySelector('[data-changed="true"]'); });
				el.insertBefore(sw, descr ? descr.nextSibling : el.firstChild);
				el.insertBefore(strip.node, sw.nextSibling);
				el.insertBefore(effects, strip.node.nextSibling);
				mapEl = el;
				if (!tabbed) {
					tabbed = true;
					/* #ident (W1345, design §6.B): the Connection page's link to the home of the values the OLT reads */
					if (window.location.hash === '#ident')
						gpon.openTab(el, 'ident');
					/* (and a link to it from this page: the one-time notice's "Where it is set now") */
					/* (the page's own listener: ppt.on drops it once another page is shown — a bare addEventListener stayed on
					   window after every in-page visit, holding the whole view) */
					ppt.on(window, 'hashchange', function() { if (window.location.hash === '#ident' && mapEl) gpon.openTab(mapEl, 'ident'); }, { node: el });
					strip.current(gpon.onTab(el, function(name) { strip.current(name); }));
				}
				else {
					const li = el.querySelector('.cbi-tabmenu > li.cbi-tab[data-tab]');
					strip.current(li ? li.getAttribute('data-tab') : null);
				}
				if (redraw)
					redraw();
				else
					redraw = gpon.applyNoticeWatch(m, caps, el, effects);
				return el;
			});
		};

		s = m.section(form.NamedSection, 'onu', 'gpon');
		s.anonymous = true;
		s.addremove = false;

		/* W1206 §1: "What the OLT sees" (was "Identity") — every value the OLT reads, in both modes; its description is the tab's one
		 * line. (No "Connection type" tab any more: Simple mode's shape question is on this tab.) */
		const identDescr = _('What the OLT reads from this module. It decides which services the OLT sets up.');
		if (expert) {
			s.tab('basic', _('Authentication'));
			s.tab('ident', _('What the OLT sees'), identDescr);
			s.tab('vlan', _('Delivery'), _('What the router receives. The OLT does not see these settings.'));
			/* W1461 LR2: every setting that exists only to reach O5 or deliver a service has ONE home, the last-resort list on GPON ›
			 * Connection; this tab's one line points there */
			s.tab('advanced', _('Advanced'), E('a', { 'href': L.url('admin/gpon/connection') + '#gpc-lr' },
				[ _('The last-resort settings are on the Connection page.') ]));
			s.tab('sfp', _('Module EEPROM'));
			s.tab('maint', _('Automatic Maintenance'));
		}
		else {
			/* Simple: every taboption() below lands in the tab simpleTab() picks; the calls themselves are unchanged */
			s.tab('basic', _('Authentication'));
			s.tab('ident', _('What the OLT sees'), identDescr);
			s.tab('set', _('Set on this unit'), _('Settings that differ from their defaults. Expert mode shows each one on its own tab.'));
			s.tab('_hidden', '-');
			const taboption = s.taboption;
			s.taboption = function(tab, cls, name) {
				const args = Array.prototype.slice.call(arguments);
				args[0] = simpleTab(name);
				return taboption.apply(this, args);
			};
		}

		/* ---------------------------------------------------------------- authentication */
		const mibTplData = data[13] || {};
		const isPrx300 = (liveStatus.platform === 'prx300');
		const isSaturn = (liveStatus.platform === 'saturn');

		if (isPrx300 || isSaturn) {
			const curMode = liveStatus.pon_mode ? String(liveStatus.pon_mode).toUpperCase() : _('unknown');
			o = s.taboption('basic', form.ListValue, 'pon_mode', _('PON Mode'),
				(isSaturn
					? _('Optical PON standard used by Saturn CA8271S (live switch on Linux 6.18 without reboot). Active now: %s.')
					: _('Optical PON standard used by the PRX300 PON IP. Active now: %s.')).format(curMode));
			o.value('xgspon', _('XGS-PON (10G / 10G)'));
			o.value('xgpon', _('XG-PON (10G / 2.5G)'));
			if (isSaturn) {
				o.value('gpon', _('GPON (2.5G / 1.25G)'));
				o.value('10g-epon', _('10G-EPON Symmetric (10G / 10G)'));
				o.value('10g1g-epon', _('10G-EPON Asymmetric (10G / 1G)'));
				o.value('1g-epon', _('1G-EPON (1.25G / 1.25G)'));
			}
			o.default = isSaturn ? 'xgpon' : 'xgspon';
			o.rmempty = false;
			T(o, isSaturn
				? _('Selects the optical PON standard (XGS-PON / XG-PON1 / GPON / 10G-EPON / 1G-EPON).\nSave & Apply updates /etc/config/gpon and reconfigures PSDS + PON MAC immediately on Linux 6.18.')
				: _('Selects the optical PON standard and firmware loaded into the PRX300 PON IP (XGS-PON or XG-PON).\nSave & Apply reloads omcid and resets the PON IP into the selected mode.'));

			o = s.taboption('basic', form.Value, 'pon_mac', _('PON Interface MAC (pon0)'),
				_('Custom MAC address for the PON interface pon0 (xx:xx:xx:xx:xx:xx), used by MAC-authenticated OLTs. Leave empty to use U-Boot ethaddr.'));
			o.placeholder = isSaturn ? '10:39:4e:b5:dc:82' : 'aa:bb:cc:dd:ee:ff';
			o.validate = gpon.vKey('gpon.onu.pon_mac');
			T(o, _('Sets the MAC address of the PON master interface for OLTs that authenticate by MAC address.\nApplied immediately on Save & Apply without rebooting.'));
		}

		if (isSaturn) {
			o = s.taboption('basic', form.ListValue, 'saturn_phy6', _('SFP+ Electrical Interface (Port 6)'),
				_('Match the host switch / router SFP+ port speed (e.g. XFI 10G or SGMII 1G).'));
			o.value('8', _('SXGMII / XFI (10G) [0x08]'));
			o.value('17', _('XFI-2500BASE-X (2.5G) [0x11]'));
			o.value('10', _('HSGMII (2.5G) [0x0a]'));
			o.value('9', _('SGMII (1G) [0x09]'));
			o.value('13', _('AUTO-XFI [0x0d]'));
			o.default = '8';
			o.rmempty = false;

			o = s.taboption('basic', form.ListValue, 'saturn_epon_mode', _('EPON ONU Mode'),
				_('0 = SIEPON-A (DPoE), 2 = SIEPON-C (CTC 10G-EPON), 3 = SIEPON-C (KT).'));
			o.depends('pon_mode', '10g-epon');
			o.depends('pon_mode', '10g1g-epon');
			o.depends('pon_mode', '1g-epon');
			o.value('2', _('2 — SIEPON-C (CTC 10G-EPON)'));
			o.value('0', _('0 — SIEPON-A (DPoE)'));
			o.value('3', _('3 — SIEPON-C (KT)'));
			o.default = '2';

			for (const field of [
				['epon_loid', _('EPON LOID'), 24],
				['epon_password', _('EPON LOID password'), 12]
			]) {
				o = s.taboption('basic', form.Value, field[0], field[1],
					_('CTC OAM only. Up to %d printable ASCII characters. Leave the EPON LOID empty to disable authentication.').format(field[2]));
				for (const mode of ['10g-epon', '10g1g-epon', '1g-epon'])
					o.depends({ pon_mode: mode, saturn_epon_mode: '2' });
				o.retain = true;
				o.password = field[0] === 'epon_password';
				o.validate = function(section, value) {
					return !value || (value.length <= field[2] && /^[ -~]+$/.test(value)) ||
						_('Use at most %d printable ASCII characters.').format(field[2]);
				};
			}

			o = s.taboption('basic', form.ListValue, 'saturn_epon_enc', _('EPON Encryption Mode'),
				_('5 = HW CTC Triple Churning (default), 1 = AES-CTR (DPoE).'));
			o.depends('pon_mode', '10g-epon');
			o.depends('pon_mode', '10g1g-epon');
			o.depends('pon_mode', '1g-epon');
			o.value('5', _('5 — HW CTC Churning (Default)'));
			o.value('0', _('0 — Disabled'));
			o.value('1', _('1 — AES-CTR (DPoE)'));
			o.value('2', _('2 — AES-CFB (DPoE)'));
			o.value('4', _('4 — SW CTC Churning'));
			o.default = '5';
		}

		o = s.taboption('basic', form.Value, 'nSerial', _('GPON SN'), _('The serial number this ONU presents to the OLT.'));
		o.placeholder = effSerial || 'HWTC1234ABCD';
		o.validate = gpon.vKey('gpon.onu.nSerial');
		T(o, K('gpon.onu.nSerial') + '\n' +
			gpon.applyText(caps, 'gpon.onu.nSerial'));

		/* Mutual exclusion between LOID (+ LOID Password) and PLOAM Password; GPON SN stays independent. */
		o = s.taboption('basic', form.ListValue, '_auth_mode', _('Authentication Method'),
			_('Choose either LOID or PLOAM Password (mutually exclusive). GPON SN is always sent independently.'));
		o.value('none', _('None (SN only)'));
		o.value('loid', _('LOID + LOID Password (CheckCode)'));
		o.value('ploam', _('PLOAM Password'));
		o.cfgvalue = function(section_id) {
			const pw = uci.get('gpon', section_id, 'ploam_password');
			const loid = uci.get('gpon', section_id, 'omci_loid');
			const lpwd = uci.get('gpon', section_id, 'omci_lpwd');
			if (pw != null && String(pw).trim() !== '')
				return 'ploam';
			if ((loid != null && String(loid).trim() !== '') || (lpwd != null && String(lpwd).trim() !== ''))
				return 'loid';
			return 'none';
		};
		o.write = function(section_id, value) {
			if (value === 'loid') {
				uci.unset('gpon', section_id, 'ploam_password');
				uci.unset('gpon', section_id, 'ploam_password_fmt');
			} else if (value === 'ploam') {
				uci.unset('gpon', section_id, 'omci_loid');
				uci.unset('gpon', section_id, 'omci_lpwd');
			} else {
				uci.unset('gpon', section_id, 'omci_loid');
				uci.unset('gpon', section_id, 'omci_lpwd');
				uci.unset('gpon', section_id, 'ploam_password');
				uci.unset('gpon', section_id, 'ploam_password_fmt');
			}
		};
		o.remove = function(section_id) {
			this.write(section_id, 'none');
		};
		T(o, _('LOID authentication and PLOAM Password authentication are mutually exclusive. Switching modes hides and clears the other method\'s credentials on Save & Apply. GPON SN is always sent regardless of this choice.'));

		/* LOID: omcid sends the saved pair itself (D37, #621 Step 3); a change re-registers (gpon_keys.h). The old "after the next
		   reboot" text for a backend that declared nothing is gone: this page ships with a backend that declares it */
		const loidEffect = (restarts('gpon.onu.omci_loid') || restarts('gpon.onu.omci_lpwd')) ? gpon.omcidRestartText() : '';
		o = s.taboption('basic', form.Value, 'omci_loid', _('LOID'), _('Logical ONU ID, for OLTs that authenticate by LOID.'));
		o.depends('_auth_mode', 'loid');
		o.validate = gpon.vKey('gpon.onu.omci_loid');
		T(o, K('gpon.onu.omci_loid') + '\n' + loidEffect);

		o = s.taboption('basic', form.Value, 'omci_lpwd', _('LOID Password'), _('The password (check code) that belongs to the LOID.'));
		o.depends('_auth_mode', 'loid');
		/* plain text, not a masked input: nothing on a page is hidden from the unit's own user (D12 amended, TASKS #521) */
		o.validate = gpon.vKey('gpon.onu.omci_lpwd');
		T(o, K('gpon.onu.omci_lpwd') + '\n' + loidEffect);

		/* the PLOAM password and its notation (OURS: gpon.onu.ploam_password_fmt — absent = text, 'hex'; config_onu co_pure.h). The
		   ONU sends exactly 10 bytes; the line under the field shows them as the user types (gpon.js PLOAM-PURE = config_onu's
		   rules, one vector file). The format is stored as the option's absence for text (rmempty), so an older file reads the
		   same, and a stored value the selector does not offer is saved as text. */
		o = s.taboption('basic', form.ListValue, 'ploam_password_fmt', _('PLOAM Password Format'), _('How the PLOAM password below is written.'));
		o.depends('_auth_mode', 'ploam');
		const pwFmt = o;
		o.value('', _('Text (up to 36 characters)'));
		o.value('hex', _('Hex (up to 72 hex digits)'));
		T(o, K('gpon.onu.ploam_password_fmt') + '\n' +
			gpon.applyText(caps, 'gpon.onu.ploam_password_fmt'));

		o = s.taboption('basic', form.Value, 'ploam_password', _('PLOAM Password'), _('Registration password checked by some OLTs during activation.'));
		o.depends('_auth_mode', 'ploam');
		const pwOpt = o;
		/* plain text, not a masked input: nothing on a page is hidden from the unit's own user (D12 amended, TASKS #521) */
		o.validate = gpon.vKey('gpon.onu.ploam_password', function(section_id) {
			return { 'gpon.onu.ploam_password_fmt': pwFmt.formvalue(section_id) };
		});
		/* the 10 bytes under the field, from the two widgets' current values */
		const ploamPreview = function(section_id, fmt, value) {
			const r = gpon.ploamBytes(fmt === 'hex' ? 'hex' : 'text', value);
			if (r.bytes)
				return [ _('Bytes sent to the OLT:') + ' ', E('code', {}, [ gpon.ploamHex(r.bytes, ' ') ]) ];
			return [ r.empty ? _('No password: 36 bytes of 0x00.') : '\u2014' ];   /* invalid: the field says why */
		};
		const ploamRefresh = function(section_id) {
			const el = document.querySelector('[data-ploam-preview="' + section_id + '"]');
			if (!el)
				return;
			while (el.firstChild)
				el.removeChild(el.firstChild);
			ploamPreview(section_id, pwFmt.formvalue(section_id), pwOpt.formvalue(section_id)).forEach(function(n) {
				el.appendChild(typeof n === 'string' ? document.createTextNode(n) : n);
			});
		};
		o.renderWidget = function(section_id, option_index, cfgvalue) {
			const w = form.Value.prototype.renderWidget.apply(this, arguments);
			/* a readout, not help text: no description class (bootstrap gives that a '?' icon); the theme's own colour, dimmed */
			const line = E('div', { 'data-ploam-preview': section_id, 'aria-live': 'polite',
				'style': 'margin:.35em 0 0; font-size:90%; opacity:.85; overflow-wrap:anywhere' },
				ploamPreview(section_id, uci.get('gpon', section_id, 'ploam_password_fmt'), cfgvalue));
			const box = E('div', {}, [ w, line ]);
			box.addEventListener('input', function() { ploamRefresh(section_id); });
			box.addEventListener('widget-change', function() { ploamRefresh(section_id); });
			return box;
		};
		/* a change of format keeps the password: the 10 bytes of the old notation are written in the new one (to hex always, to
		   text when they are printable characters + 0x00 padding; hex bytes that are not, typed short enough to pass as text, as
		   the 20 digits, which Text refuses); any other value stays as typed, and the field says why */
		const fmtWas = {};
		pwFmt.onchange = function(ev, section_id, value) {
			const was = (section_id in fmtWas) ? fmtWas[section_id] : (this.cfgvalue(section_id) || '');
			fmtWas[section_id] = value;
			const el = pwOpt.getUIElement(section_id);
			if (el) {
				const r = gpon.ploamBytes(was === 'hex' ? 'hex' : 'text', el.getValue());
				if (r.bytes && value === 'hex')
					el.setValue(gpon.ploamHex(r.bytes, ''));
				else if (r.bytes && gpon.ploamNotation(r.bytes).fmt === 'text')
					el.setValue(gpon.ploamNotation(r.bytes).value);
				else if (r.bytes && !gpon.ploamBytes('text', el.getValue()).error)
					el.setValue(gpon.ploamHex(r.bytes, ''));   /* W863: hex bytes Text cannot hold, typed short ("0x1234") — kept as typed,
					                                              Text would take its 6 characters: the 20 digits instead, which Text refuses */
				el.triggerValidation();
			}
			ploamRefresh(section_id);
		};
		T(o, K('gpon.onu.ploam_password', 0) + '\n' +
			gpon.applyText(caps, 'gpon.onu.ploam_password') + '\n' +
			/* #526 IO7 (#597): the conventions for "no password" */
			_('No password from the operator: leave the field empty, and the ONU sends 10 bytes of 0x00. Some OLTs expect ten "0" characters instead (0x30, this module\'s factory value) or ten spaces (0x20): if registration fails with an empty password, try those.'));

		o = s.taboption('basic', form.Value, 'omci_psk', _('OMCI Enhanced Security (ME 332 PSK)'),
			_('Optional pre-shared key for ITU-T G.988 ME 332 mutual authentication. Leave empty to disable, select "auto" to derive from LOID / Password / SN, or enter a custom ASCII / 32-hex-digit PSK.'));
		o.rmempty = true;
		o.value('', _('Disabled'));
		o.value('auto', _('Auto (LOID / Password / SN)'));
		o.validate = gpon.vKey('gpon.onu.omci_psk');
		T(o, (K('gpon.onu.omci_psk') || _('Enables G.988 ME 332 Enhanced Security Control when set to "auto" or a custom PSK (ASCII or 32 hex digits).')) + '\n' +
			(restarts('gpon.onu.omci_psk') ? gpon.omcidRestartText() : gpon.applyText(caps, 'gpon.onu.omci_psk')));

		if ((isPrx300 || isSaturn) && liveStatus.tx_disable != null) {
			o = s.taboption('basic', form.DummyValue, '_laser_tx', _('Optical Transmitter'),
				isSaturn
					? _('Controls the Saturn PON laser burst transmitter immediately without rebooting.')
					: _('Controls the PRX126 laser driver TX_DISABLE pin (GPIO 24) immediately without rebooting.'));
			o.renderWidget = function(section_id) {
				let disabled = (liveStatus.tx_disable === 1);
				const stEl = E('span', { 'style': 'margin-right:.8em; font-weight:600' }, '');
				const btn = E('button', { 'type': 'button', 'class': 'btn cbi-button cbi-button-action' }, '');
				const sync = function() {
					stEl.textContent = disabled ? _('Disabled (TX_DISABLE high)') : _('Enabled (emitting)');
					stEl.style.color = disabled ? 'var(--error-color-high,#c62828)' : 'var(--success-color-high,#2e7d32)';
					btn.textContent = disabled ? _('Enable Laser TX') : _('Disable Laser TX');
				};
				btn.addEventListener('click', function() {
					btn.disabled = true;
					const next = !disabled;
					gpon.callTxDisableSet(next).then(function(res) {
						if (res && res.ok)
							disabled = next;
						sync();
					}).finally(function() {
						btn.disabled = false;
					});
				});
				sync();
				return E('div', { 'id': this.cbid(section_id), 'style': 'display:flex; align-items:center; flex-wrap:wrap; gap:.4em' }, [ stEl, btn ]);
			};
		}

		/* ---------------------------------------------------------------- What the OLT sees (W1206 §1; W1189 §1.5 / §1.8)
		 * ONE home per value the OLT reads. The summary card says what the module answers as and why; the model picker writes
		 * gpon.onu.persona and nothing else; the label fields keep their storage (D17, TASKS #462: they ARE what the OLT receives, and
		 * an empty one presents the base's own sample — R3); Expert mode adds the changes to the profile and its sharing. Under each
		 * label field: what omcid presents NOW (luci.gpon identity, from omcid.json). No o.default on a label field: an absent value
		 * is shown empty (it means the base's or omcid's own), never as a value that is not stored. */
		const idr = data[1] || {};
		const idOmcid = idr.omcid || {};
		const idLib = idr.library || {};
		const ID_DEFAULT = { vendor_id: 'SPGA', equipment_id: 'SPGMAC' };   /* omcid's own over an empty EEPROM field */
		const ID_LEN = { vendor_id: 4, equipment_id: 20, ont_version: 14 };
		const idNow = function(key) {
			if (!idOmcid.running)
				return '<br />' + _('The module\'s GPON service is not running: nothing is sent to the OLT now.');
			let hex = (key === 'ont_version') ? idOmcid.version : idOmcid[key];
			let how = null;
			if (key === 'ont_version') {
				if (idLib.loaded && idLib.ont_version && /[1-9a-f]/.test(idLib.ont_version)) {
					hex = idLib.ont_version;
					/* W1189 (R3): with the field empty, the base device's own version (luci.gpon identity ont_version_from) */
					how = (idLib.ont_version_from === 'device') ? _('the value of the device the module answers as') : _('the saved value');
				}
				else {
					how = idLib.loaded ? _('this module\'s default') : _('this module\'s default: the saved settings are not loaded yet');
				}
			}
			if (hex == null)
				return '<br />' + _('What the OLT receives now is unknown: the GPON service did not answer.');
			const now = gpon.hexBytes(hex, ID_LEN[key]);
			let want = gpon.identDecode(uci.get('gpon', 'onu', key) || '', ID_LEN[key]).bytes;
			/* W1206 (W1189 R3): an empty vendor / equipment ID presents the base device's sample (its presented row's `base`, the
			   field's placeholder), else the module's own */
			const prow = (key !== 'ont_version') ? presented(key) : null;
			const devSample = !!(prow && prow.from === 'device' && prow.base != null && prow.base !== '');
			if (!want.some(function(b) { return b; })) {
				want = (key === 'ont_version') ? gpon.hexBytes(idOmcid.version || '', ID_LEN[key])
					: devSample ? gpon.identDecode(String(prow.base), ID_LEN[key]).bytes
					: gpon.identDecode(ID_DEFAULT[key], ID_LEN[key]).bytes;
				if (devSample)
					how = _('the value of the device the module answers as');
			}
			const same = now.every(function(b, i) { return b === want[i]; });
			const shown = gpon.identRender(now);
			return '<br />' + _('The OLT receives now: %s').format('<code>%h</code>'.format(shown !== '' ? shown : _('(empty)'))) +
				(how ? ' (' + how + ')' : '') +
				(same ? '' : '<br /><strong>' + _('This is not the saved value yet: Save & Apply sends it (and makes the ONU register with the OLT again). If it stays different, the system log (config_onu) says why.') + '</strong>');
		};

		const trial = gpon.trialOf(data[9]);
		const hhmm = function(d) { return d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }); };
		/* W1227: the route strip's three stages from what the page read (omcid_state, services, profile_get), and — only while the
		 * line is not complete — the same three read again at +3, +6, +12, +24 and +48 s, stopping at the first complete answer */
		const lineOf = function(st, svc, pg) {
			return gpon.lineStages({ ploam: st ? st.ploam_state : null, running: pg ? !!pg.running : !!(st && st.running), persona: pg ? pg.persona : null,
				brief: gsvg.laneBrief(svc), expert: expert, trial: !!trial,
				creds: { password: !!uci.get('gpon', 'onu', 'ploam_password'), loid: !!uci.get('gpon', 'onu', 'omci_loid') } });
		};
		const line0 = lineOf(data[8], data[5], data[7]);
		strip.update(line0);
		if (line0.follow) {
			let pgHeld = data[7];                                       /* (the persona held: profile_get answers "unchanged") */
			strip.watching(true);
			gpon.followUntil(function() {
				return Promise.all([ L.resolveDefault(gpon.callOmcidState(), null), L.resolveDefault(gpon.callServices(), null),
					gpon.profileGet(pgHeld) ]).then(function(r) {
					pgHeld = r[2];
					const ln = lineOf(r[0], r[1], r[2]);
					strip.update(ln);
					return ln;
				});
			}, function(ln) { return !ln.follow; }, { node: strip.node, onEnd: function() { strip.watching(false); } });
		}

		/* the six common rows' options (design §2.4: this tab is their home — the order of the page) */
		const COMMON_OPTS = [ 'vendor_id', 'equipment_id', 'ont_version', 'omcid_version', 'omcid_version2', 'omcc_version' ];
		/* the value the OLT reads now (a row's in_force), '' without omcid's answer */
		const inForce = function(opt) { const c = rowOfUci('gpon.onu.' + opt); return (c && c.in_force && c.in_force.value != null) ? String(c.in_force.value) : ''; };
		const rowValue = function(sid, opt) { const v = s.formvalue(sid, opt); return (v != null) ? String(v) : String(uci.get('gpon', sid, opt) || ''); };

		/* 2. the operator's ONT model (gpon.onu.persona; W1153, W1229 = W1225 §2): a button in the theme's field look that shows the
		 * SAVED choice (Automatic: the model it picks named under it) and opens THE model chooser (tools/pp_models.js: search, a
		 * maker filter, Suggested first, a row per model with its service point, "Use this model"); the value lives in a hidden input
		 * LuCI's form reads (ui.Hiddenfield), so the dirty state, Save, Save & Apply and Reset are LuCI's own (D39). A pick changes
		 * this option ONLY: every value of the owner stays (design §0.5) — the line under the button then lists the ones that replace
		 * the new model's (luci.gpon profile_preview = omcid's profile_resolve of the draft: the new model with the six rows as they
		 * are on the page). Without library.json the chooser offers Automatic, the generic ONT and the names of the option's key form */
		const keyNames = String((data[6] && data[6]['gpon.onu.persona']) || '').replace(/^enum:/, '').split('|')
			.filter(function(n) { return n && n !== 'auto' && n !== 'generic'; });
		const genText = persFam.maker ? _('A generic %s ONT', 'the serial number\'s maker').format(String(persFam.maker))
			: _('A generic ONT of the serial number\'s maker');
		/* the closed state: the saved choice's name, and one quiet line — the model Automatic picks, how well the module knows it (its mark and source), a trial, or a name
		 * the library lacks */
		const persText = function(v) {
			if (!v)
				return _('Automatic (recommended)');
			if (v === 'generic')
				return genText;
			if (picked[v])
				return String(picked[v].label || v);
			const cp = customProfiles.filter(function(p) { return p.name === v; })[0];
			if (cp)
				return cp.label;
			return (pers && pers.name === v && persName) ? persName : String(v);
		};
		const persSub = function(v) {
			if (!v)
				return (pers && persBase.by === 'identity' && persName) ? _('Picks %s from the Vendor ID and Equipment ID.').format(persName) : null;
			if (v === 'generic')
				return null;
			if (persBase.option && persBase.option.rejected && String(persBase.option.value || '') === v)
				return _('Not a model this firmware has: the module chooses from the identity.');
			if (customProfiles.some(function(p) { return p.name === v; }))
				return _('A custom profile of this module');
			const inForceNow = !picked[v] && pers && pers.name === v;
			if (inForceNow && trial)
				return trial.until ? _('On trial until %s.').format(hhmm(trial.until)) : _('On trial — it is kept if the line stays up, else undone.');
			/* how well the module knows it, in one line (W1446 LU2, pp_fidelity: the mark and its source — the one indicator): the model
			 * in force's persona.json statement, a model just picked its library entry's */
			return ppfid.brief(inForceNow ? pers.fidelity : picked[v] ? ppfid.of(picked[v]) : null);
		};
		/* 3. the owner's values that replace the model's (design §2.3): the saved state's cells[] with `same` false; after a pick,
		 * omcid's resolve of the draft — the same rows of ITS cells[] (gpon.cellsReplacing; only the newest answer is drawn) */
		const ovBox = E('div', { 'class': 'gpon-overrides', 'aria-live': 'polite' });
		let ovAsk = 0;
		const drawOverrides = function(sid, val) {
			const seq = ++ovAsk;
			const saved = String(uci.get('gpon', sid, 'persona') || '');
			if (String(val || '') === saved) {
				ppt.content(ovBox, gpon.overridesNote({ persona: pers, link: expert }) || []);
				return;
			}
			const set = { 'gpon.onu.persona': String(val || '') };
			COMMON_OPTS.forEach(function(k) {
				const v = rowValue(sid, k);
				if (v !== String(uci.get('gpon', sid, k) || ''))
					set['gpon.onu.' + k] = v;
			});
			ppt.content(ovBox, []);
			L.resolveDefault(gpon.callProfilePreview(set), null).then(function(r) {
				if (seq === ovAsk && r && r.ok === true && r.persona)
					ppt.content(ovBox, gpon.overridesNote({ list: gpon.cellsReplacing(r.persona) }) || []);
			});
		};
		o = s.taboption('ident', form.DummyValue, '_ident_nav');
		o.render = function() {
			if (expert)
				return gpon.mountIdentSubtabs();
			return E('div', {
				'data-name': '_ident_nav',
				'style': 'margin:.2em 0 .9em; font-size:90%; opacity:.8'
			}, [ _('Simple mode shows basic device spoofing. Switch to Expert mode above to manage ONT Profiles, custom ME rules, MIB templates, and live MIB.') ]);
		};

		o = s.taboption('ident', form.Value, 'persona', _('The operator\'s ONT model'),
			_('Automatic picks the model from the Vendor ID and Equipment ID below.'));
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.persona');
		o.renderWidget = function(sid, option_index, cfgvalue) {
			const hf = new ui.Hiddenfield((cfgvalue == null) ? '' : String(cfgvalue), { id: this.cbid(sid) });
			const input = hf.render();
			let pb = null;
			const draw = function() { pb.set(persText(input.value), persSub(input.value)); };
			pb = gpon.pickButton({ label: _('The operator\'s ONT model'), onOpen: function(button) {
				ppm.open({ mode: 'choose', value: String(input.value || ''), persona: pers, names: keyNames, opener: button,
					profiles: customProfiles,
					ctx: { vid: rowValue(sid, 'vendor_id') || inForce('vendor_id'), eid: rowValue(sid, 'equipment_id') || inForce('equipment_id'),
						family: (persFam.by === 'serial') ? persFam.name : null },
					onUse: function(r) {
						if (r.device)
							picked[r.value] = r.device;
						if (r.value != null && String(r.value) !== String(input.value)) {
							input.value = String(r.value);
							input.setAttribute('data-changed', 'true');
							input.dispatchEvent(new CustomEvent('widget-change', { bubbles: true }));
						}
						draw();
					} });
			} });
			pb.node.setAttribute('data-pick', 'gpon.onu.persona');
			pb.node.appendChild(input);
			/* the line goes after the widget inside the field, never around it (a wrapper broke openwrt-2020's width rule) */
			pb.node.appendChild(ovBox);
			draw();
			drawOverrides(sid, input.value);
			return pb.node;
		};
		o.onchange = function(ev, sid, val) { drawOverrides(sid, val); };
		T(o, K('gpon.onu.persona') + '\n' +
			gpon.applyText(caps, 'gpon.onu.persona'));

		/* 4. the values the OLT reads: one row per COMMON cell (design §2.4) — gpon.cellRow, its switch "Set on this unit": off = the
		 * option deleted (rmempty) = the model's value, on = the owner's value, never empty. The row is the one whose home is this
		 * option (persona.cells[], else the static half of key_forms' tables); its title is its name (its coordinate in Expert mode);
		 * each option keeps its own validator (gpon.vKey) and help text (K: gpon_keys.h GPON_KEY_GUIDE through key_forms) on its own
		 * lines, as every option of this page. Without omcid's answer a row keeps its stored value and says the model's is not
		 * known now */
		const cellOpt = function(o) {
			const cell = rowOfUci('gpon.onu.' + o.option) || { name: gpon.optionName(o.option), overridable: true, common: true,
				store: 'unit', place: { store: 'unit', uci: 'gpon.onu.' + o.option } };
			o.title = String(cell.name || gpon.optionName(o.option));
			gpon.cellCoord(o, cell, expert);
			o.rmempty = true;
			o.renderWidget = function(sid, option_index, cfgvalue) {
				return gpon.cellRow(cell, { home: true, head: false, expert: expert, id: this.cbid(sid),
					value: (cfgvalue == null) ? null : String(cfgvalue), validate: L.bind(this.validate, this, sid) });
			};
		};
		o = s.taboption('ident', form.Value, 'vendor_id');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.vendor_id');
		T(o, K('gpon.onu.vendor_id') + '\n' + gpon.applyText(caps, 'gpon.onu.vendor_id'));

		o = s.taboption('ident', form.Value, 'equipment_id');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.equipment_id');
		T(o, K('gpon.onu.equipment_id') + '\n' + gpon.applyText(caps, 'gpon.onu.equipment_id'));

		o = s.taboption('ident', form.Value, 'ont_version');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.ont_version');
		T(o, K('gpon.onu.ont_version') + '\n' + gpon.applyText(caps, 'gpon.onu.ont_version'));

		o = s.taboption('ident', form.Value, 'omcid_version');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.omcid_version');
		T(o, K('gpon.onu.omcid_version') + '\n' + gpon.applyText(caps, 'gpon.onu.omcid_version'));

		o = s.taboption('ident', form.Value, 'omcid_version2');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.omcid_version2');
		T(o, K('gpon.onu.omcid_version2') + '\n' + gpon.applyText(caps, 'gpon.onu.omcid_version2'));

		o = s.taboption('ident', form.Value, 'omcc_version');
		cellOpt(o);
		o.validate = gpon.vKey('gpon.onu.omcc_version');
		T(o, K('gpon.onu.omcc_version') + '\n' + gpon.applyText(caps, 'gpon.onu.omcc_version'));

		/* 4b. the module's own IP host's MAC address (r684 part IM1, TASKS #824): a value the OLT reads — the identity table's row
		 * hardware.iphost_mac, per unit, never in a profile or an export — whose ONE home is the host interface's device section
		 * (network.host_dev.macaddr, edited on Network › Interfaces › Devices), so this tab has NO editor for it: the address omcid
		 * answers the OLT with NOW (luci.gpon iphost: omcid's read of the IP host's attribute 2, the getter the OLT's Get runs — the
		 * netdev's own MAC, never a saved value the netdev does not carry), whose it is and the link to its home (gpon.cellRow, not
		 * its home); "hidden from the OLT" while the MIB shows the OLT no IP host, "not known now" without omcid's answer. Its name
		 * is the tables' row (key_forms), its help the option's (K): without the tables the row is not drawn (no text of its own) */
		const ipRow = rowOfUci('network.host_dev.macaddr');
		const ipNow = data[16] || {};
		o = s.taboption('ident', form.DummyValue, '_ident_iphost', ipRow ? ipRow.name : null);
		if (!ipRow)
			o.render = function() { return E('div', { 'hidden': '', 'data-name': '_ident_iphost' }); };
		o.renderWidget = function(sid) {
			const none = (ipNow.present === true && ipNow.mac) ? null : (ipNow.present === false) ? _('hidden from the OLT') : _('not known now');
			return gpon.cellRow(Object.assign({}, ipRow, { in_force: none ? null : { value: String(ipNow.mac), from: 'unit' } }),
				{ home: false, head: false, expert: expert, id: this.cbid(sid), none: none,
					link: { href: L.url('admin/network/network'), text: _('Change it on Network › Interfaces › Devices') } });
		};
		T(o, K('network.host_dev.macaddr'));

		/* Direct MIB template selector (both Simple and Expert modes) */
		{
			const tpls = Array.isArray(mibTplData.templates) ? mibTplData.templates : [];
			const inUse = (mibTplData.in_use && mibTplData.in_use.template) ? mibTplData.in_use.template : null;
			o = s.taboption('ident', form.ListValue, 'mib_file', _('MIB Template'),
				inUse ? _('Active template now: %s.').format(inUse) : _('Select the OMCI MIB template loaded by omcid from /etc/mibs/.'));
			o.value('', _('Automatic (follow UNI Type)'));
			tpls.forEach(function(t) {
				if (!t || !t.file) return;
				const parts = [];
				if (t.pptp_uni) parts.push(_('%d PPTP UNI').format(t.pptp_uni));
				if (t.veip) parts.push(_('%d VEIP').format(t.veip));
				if (t.pots) parts.push(_('%d POTS').format(t.pots));
				if (t.tconts) parts.push(_('%d T-CONT').format(t.tconts));
				const lbl = parts.length ? ('%s (%s)').format(t.file, parts.join(', ')) : t.file;
				o.value(t.file, lbl);
			});
			o.rmempty = true;
			T(o, _('Chooses which OMCI MIB template file in /etc/mibs/ omcid loads on startup.\nSave & Apply reloads omcid with the selected template. Leave on Automatic to select by UNI Type (PPTP / VEIP).'));
		}

		/* form.js renders only a STRING description, so a line with a link is added after the option renders */
		const below = function(o, make) {
			const prev = o.render;
			o.render = function() {
				return Promise.resolve(prev.apply(this, arguments)).then(function(el) {
					const f = (el && el.querySelector) ? (el.querySelector('.cbi-value-field') || el) : null;
					if (f)
						f.appendChild(make());
					return el;
				});
			};
		};

		/* 5. the shape question (W1206 §1.4; design §2.5, §7.2: its ONE editor, in both modes — ONT Profile shows the row
		 * shape.uni_type read-only with a link here). Beside the question: what the model in force states (the row's model value —
		 * its service point, W1334 §5.6). NEVER stored when equal to the model's value — rmempty, and the default is the value in
		 * force without this option (the model's, else the module's pptp) */
		const uniRow = rowOfUci('gpon.onu.uni_type');
		const uniModel = (uniRow && uniRow.model && uniRow.model.state === 'value') ? String(uniRow.model.value) : null;
		/* (the owner, 2026-12-05: the two words an owner meets everywhere else — PPTP, VEIP — are named in the choice itself) */
		const UNI_WORDS = { pptp: _('a fibre box with a separate router (PPTP)'), veip: _('a router with the fibre box built in (VEIP)') };
		o = s.taboption('ident', form.ListValue, 'uni_type', _('The operator\'s ONT is:'));
		o.widget = 'radio';
		o.orientation = 'vertical';
		o.value('pptp', UNI_WORDS.pptp);
		o.value('veip', UNI_WORDS.veip);
		o.default = (uniModel === 'veip') ? 'veip' : 'pptp';
		o.rmempty = true;
		below(o, function() {
			return E('div', { 'class': 'cbi-value-description gpon-uni-model' }, [ _('Model:') + ' ' +
				(uniModel ? (UNI_WORDS[uniModel] || uniModel) : (uniRow && uniRow.model) ? gpon.cellSourceText(uniRow.model)
					: _('not known now')) ]);
		});
		T(o, K('gpon.onu.uni_type') + '\n' +
			gpon.applyText(caps, 'gpon.onu.uni_type'));

		/* 6. How identity works (design §6.F): collapsed, at the foot of the tab — Expert mode only (Simple mode keeps the tab short);
		 * ONE text, gpon.identityHow, the ONT Profile page's too */
		o = s.taboption('ident', form.DummyValue, '_ident_how');
		o.render = function() {
			return expert ? E('div', { 'class': 'cbi-value', 'data-name': '_ident_how' }, [ gpon.identityHow() ])
				: E('div', { 'hidden': '', 'data-name': '_ident_how' });
		};

		/* ---------------------------------------------------------------- Delivery (was VLAN; W1206 §2) */
		o = s.taboption('vlan', form.DummyValue, '_vlan_probe', _('OMCI + Active VLAN Discovery'),
			_('Reads candidate VLANs from OMCI and sends a 2-second PPPoE PADI + DHCP probe to identify Internet, TR-069, VoIP, and IPTV VLANs without disrupting active traffic.'));
		o.renderWidget = function(section_id) {
			var box = E('div', { 'id': this.cbid(section_id) });
			var tableWrap = E('div', {});

			function roleBadge(role) {
				var colors = { internet: '#16a34a', tr069: '#2563eb', voip: '#9333ea', iptv: '#d97706' };
				return E('span', { 'style': 'font-weight:600;color:' + (colors[role] || '#64748b') }, role || 'unknown');
			}

			function drawProbe(data) {
				var rows = [
					E('tr', { 'class': 'tr table-titles' }, [
						E('th', { 'class': 'th' }, _('GEM')),
						E('th', { 'class': 'th' }, _('VLAN')),
						E('th', { 'class': 'th' }, _('Detected Role')),
						E('th', { 'class': 'th' }, _('Protocol')),
						E('th', { 'class': 'th' }, _('Details (BRAS / DHCP IP / DNS / SIP)'))
					])
				];
				var vlans = (data && Array.isArray(data.vlans)) ? data.vlans : [];
				if (vlans.length === 0) {
					rows.push(E('tr', { 'class': 'tr' }, [
						E('td', { 'class': 'td center', 'colspan': '5' },
							_('No probe results yet. Click "Probe VLANs Now" after PON reaches O5.'))
					]));
				} else {
					vlans.forEach(function(v) {
						var parts = [];
						if (v.pado) parts.push('BRAS: ' + (v.ac_name || 'PADO'));
						if (v.dhcp) {
							parts.push('IP: ' + (v.offer_ip || '-'));
							if (v.dns) parts.push('DNS: ' + v.dns);
							if (v.opt43) parts.push('Opt43');
							if (v.opt120) parts.push('SIP: ' + v.opt120);
						}
						if (parts.length === 0)
							parts.push(v.omci_purpose ? ('OMCI: ' + v.omci_purpose) : '-');
						rows.push(E('tr', { 'class': 'tr' }, [
							E('td', { 'class': 'td' }, String(v.gem)),
							E('td', { 'class': 'td' }, E('strong', {}, String(v.vid))),
							E('td', { 'class': 'td' }, roleBadge(v.role)),
							E('td', { 'class': 'td' }, v.proto || '-'),
							E('td', { 'class': 'td' }, parts.join(' | '))
						]));
					});
				}
				var rec = (data && data.recommended) ? data.recommended : null;
				var recText = rec
					? (_('Recommended') + ': ' +
					   'Internet=' + (rec.internet_vlan > 0 ? rec.internet_vlan : '-') + ', ' +
					   'TR-069=' + (rec.mgmt_vlan > 0 ? rec.mgmt_vlan : '-') + ', ' +
					   'VoIP=' + (rec.voip_vlan > 0 ? rec.voip_vlan : '-') +
					   (data.has_multicast ? ' (+ Multicast IPTV)' : ''))
					: '';
				tableWrap.innerHTML = '';
				tableWrap.appendChild(E('table', { 'class': 'table' }, rows));
				if (recText)
					tableWrap.appendChild(E('div', { 'style': 'margin-top:4px;font-size:12px;color:#475569' }, recText));
			}

			function loadSaved() {
				return fs.read_direct('/var/run/omci-ng/vlan_probe.json').then(function(s) {
					try { drawProbe(JSON.parse(s)); } catch (e) { drawProbe(null); }
				}).catch(function() { drawProbe(null); });
			}

			function runProbe(args, okMsg) {
				return fs.exec('/usr/sbin/vlan-probe', args).then(function(res) {
					if (res.code !== 0) {
						ui.addNotification(null, E('p', _('vlan-probe failed: ') + (res.stderr || res.stdout || res.code)), 'error');
						return;
					}
					return loadSaved().then(function() {
						ui.addNotification(null, E('p', okMsg));
					});
				});
			}

			var btns = E('div', { 'style': 'margin-top:8px;display:flex;flex-wrap:wrap;gap:6px' }, [
				E('button', {
					'type': 'button',
					'class': 'btn cbi-button-action',
					'click': ui.createHandlerFn(this, function() {
						return runProbe(['--json'], _('VLAN probe completed.'));
					})
				}, _('Probe VLANs Now')),
				E('button', {
					'type': 'button',
					'class': 'btn cbi-button-positive',
					'click': ui.createHandlerFn(this, function() {
						return runProbe(['--apply', '--mode', 'untag', '--force'],
							_('Applied Internet (Untag), TR-069, and VoIP VLANs.'));
					})
				}, _('Apply (Untag Internet)')),
				E('button', {
					'type': 'button',
					'class': 'btn cbi-button-apply',
					'click': ui.createHandlerFn(this, function() {
						return runProbe(['--apply', '--mode', 'tvlan', '--force'],
							_('Applied Internet (Tagged), TR-069, and VoIP VLANs.'));
					})
				}, _('Apply (Tagged Internet)'))
			]);

			box.appendChild(tableWrap);
			box.appendChild(btns);
			loadSaved();
			return box;
		};

		o = s.taboption('vlan', form.Flag, 'auto_vlan', _('Auto-Probe VLAN on First O5'),
			_('Auto-probe and apply VLANs on first O5 (only when no Internet VLAN is configured)'));
		o.rmempty = false;

		const extractTvlanOltVids = function(str) {
			const out = [];
			if (!str)
				return out;
			String(str).split(',').forEach(function(tok) {
				tok = tok.trim();
				if (!tok)
					return;
				const rhs = tok.indexOf(':') >= 0 ? tok.split(':')[1] : tok;
				const vid = String(rhs || '').split('@')[0].trim();
				if (/^[0-9]+$/.test(vid))
					out.push(String(parseInt(vid, 10)));
			});
			return out;
		};
		const baseUvlanValidate = gpon.vKey('gpon.onu.uvlan');
		const baseTvlanValidate = gpon.vKey('gpon.onu.tvlan');
		let uvlanOpt, tvlanOpt;

		o = s.taboption('vlan', form.Value, 'uvlan', _('PVID'), _('VLAN tag added to untagged frames from the router (0-4094, or "u").'));
		uvlanOpt = o;
		o.validate = function(section_id, value) {
			const res = baseUvlanValidate.call(this, section_id, value);
			if (res !== true)
				return res;
			const v = String(value || '').split('@')[0].trim();
			if (/^[0-9]+$/.test(v) && tvlanOpt) {
				const vid = String(parseInt(v, 10));
				if (extractTvlanOltVids(tvlanOpt.formvalue(section_id)).indexOf(vid) >= 0)
					return _('VLAN %s is already configured in VLAN Translation (tvlan). PVID and VLAN Translation are mutually exclusive for the same VLAN.').format(vid);
			}
			return true;
		};
		o.onchange = function(ev, section_id) {
			const el = tvlanOpt && tvlanOpt.getUIElement(section_id);
			if (el)
				el.triggerValidation();
		};
		/* TASKS #692 (W1090): with the field empty the module decides — the OLT's rule when it reaches a service, else R9 */
		T(o, K('gpon.onu.uvlan') +
			((eff('gpon.onu.uvlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* W1010: whether the saved PVID is in force (the Service Map's local.untag) — shown only while one is saved */
		o = s.taboption('vlan', form.DummyValue, '_uvlan_status', _('PVID status'));
		o.depends({ uvlan: /./ });
		o.renderWidget = function(section_id) {
			return E('div', { 'id': this.cbid(section_id) }, [ placedLine(svcLocal ? svcLocal.untag : null) ].concat(refusedLines('uvlan')));
		};

		o = s.taboption('vlan', form.Value, 'tvlan', _('VLAN Translation'), _('Map router-side VLANs to operator VLANs, e.g. 2:41,3:43,4:u,5:44@5'));
		tvlanOpt = o;
		/* the same setting per service on the Connection page (the user, 2026-11-11): said, with the link */
		below(o, function() {
			return E('div', { 'class': 'cbi-value-description gpon-also' }, [ _('Also set per service on GPON › Connection, from the ✎ at each service\'s router end.') + ' ',
				E('a', { 'href': L.url('admin/gpon/connection') }, [ _('Open the Connection page') ]) ]);
		});
		o.placeholder = '2:41,3:43,4:u,5:44@5';
		o.validate = function(section_id, value) {
			const res = baseTvlanValidate.call(this, section_id, value);
			if (res !== true)
				return res;
			const uv = String((uvlanOpt && uvlanOpt.formvalue(section_id)) || '').split('@')[0].trim();
			if (/^[0-9]+$/.test(uv)) {
				const vid = String(parseInt(uv, 10));
				if (extractTvlanOltVids(value).indexOf(vid) >= 0)
					return _('VLAN %s is already configured as PVID (uvlan). PVID and VLAN Translation are mutually exclusive for the same VLAN.').format(vid);
			}
			return true;
		};
		o.onchange = function(ev, section_id) {
			const el = uvlanOpt && uvlanOpt.getUIElement(section_id);
			if (el)
				el.triggerValidation();
		};
		T(o, _('Maps VLANs on the router side to VLANs on the operator side, as comma-separated pairs "router:operator".\nExample 2:41,3:43,4:u,5:44@5 — router VLAN 2 goes out as operator VLAN 41, 3 as 43, 4 untagged, and 5 as 44 with 802.1p priority 5.\nVLAN 0-4094, "u" = untagged, "@0-7" = priority, "@8" = the router\'s priority. At most 16 pairs.\nUntagged frames from the router pass unchanged unless a PVID is set.') +
			((eff('gpon.onu.tvlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* W1010: each saved pair, in force or not (local.tvlan[]), and the text that was not used (local.refused[]) */
		o = s.taboption('vlan', form.DummyValue, '_tvlan_status', _('VLAN Translation status'));
		o.depends({ tvlan: /./ });
		o.renderWidget = function(section_id) {
			const pairs = (svcLocal && Array.isArray(svcLocal.tvlan)) ? svcLocal.tvlan : null;
			const rows = pairs ? pairs.map(function(t) {
				return placedLine(t, '%s → %s'.format(vidWord(t.router_vid), vidWord(t.olt_vid)) + ':');
			}) : [ placedLine(null) ];
			return E('div', { 'id': this.cbid(section_id) }, rows.concat(refusedLines('tvlan')));
		};

		/* Unified multicast delivery key: gpon.onu.mc_vlan (shared with Connection page; reads legacy mcast_vlan on upgrade) */
		o = s.taboption('vlan', form.Value, 'mc_vlan', _('Multicast VLAN -> Auth VLAN (IPTV)'), _('The VLAN the router receives the operator\'s multicast (TV) on, e.g. 43@5:40 or 45:4000'));
		o.placeholder = '43@5:40';
		o.rmempty = true;
		o.cfgvalue = function(section_id) {
			const v = uci.get('gpon', section_id, 'mc_vlan');
			return (v != null && String(v) !== '') ? v : uci.get('gpon', section_id, 'mcast_vlan');
		};
		o.write = function(section_id, formvalue) {
			uci.set('gpon', section_id, 'mc_vlan', formvalue);
			uci.unset('gpon', section_id, 'mcast_vlan');
		};
		o.remove = function(section_id) {
			uci.unset('gpon', section_id, 'mc_vlan');
			uci.unset('gpon', section_id, 'mcast_vlan');
		};
		o.validate = gpon.vKey('gpon.onu.mc_vlan');
		T(o, _('Changes the VLAN of the operator\'s multicast (TV) on its way to the router, as the 19.07 firmware\'s "Multicast VLAN Translation" did. Typical use: the set-top box expects TV on its IPTV (authentication) VLAN while the operator sends it on a separate multicast VLAN.\nA single VLAN, e.g. 43 or 43@5: all multicast reaches the router on VLAN 43 (with optional 802.1p priority 0-7).\nA pair router[@0-7]:operator, e.g. 43@5:40 or 43@7:40: the same, and the module also admits the operator\'s multicast on VLAN 40 (row 0 of its multicast access list), as the 19.07 firmware\'s mvlan with mvlansource did.\nVLAN 1-4094, priority 0-7. Unicast traffic and the channel requests (IGMP) are not changed. Leave empty to keep the OLT\'s multicast VLAN.') +
			((eff('gpon.onu.mc_vlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		/* whether it is in force: a multicast subscriber of the router's port carries it (the Service Map's local.mcast) */
		o = s.taboption('vlan', form.DummyValue, '_mcast_status', _('Multicast VLAN status'));
		o.depends({ mc_vlan: /./ });
		o.renderWidget = function(section_id) {
			const mc = svcLocal ? svcLocal.mcast : null;
			const line = !mc ? placedLine(null)
				: (mc.placed === true) ? stLine('ok', _('In force.'))
				: stLine('wait', _('Takes effect once the OLT sets up multicast (TV) for the router.'));
			return E('div', { 'id': this.cbid(section_id) }, [ line ].concat(refusedLines('mc_vlan')));
		};

		o = s.taboption('vlan', form.ListValue, 'igmp_version', _('IGMP version'),
			_('Override the IGMP version used for multicast (IPTV). Leave automatic to follow the OLT.'));
		o.value('', _('Automatic (OLT)'));
		o.value('1', 'IGMPv1');
		o.value('2', 'IGMPv2');
		o.value('3', 'IGMPv3');
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.igmp_version');
		T(o, _('Sets the IGMP protocol version enforced for multicast channel joins (ME 309 / MCC and PRX300 multicast bridges). Leave on Automatic to follow the OLT\'s multicast profile.') +
			((eff('gpon.onu.igmp_version') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		if (isPrx300) {
			const curMnl = (liveStatus.mcast_no_learn === 1) ? _('enabled')
				: (liveStatus.mcast_no_learn === 0) ? _('disabled') : _('unknown');
			o = s.taboption('vlan', form.Flag, 'mcast_no_learn', _('Disable Multicast MAC Learning (IPTV)'),
				_('Skip GSWIP source MAC learning for IPv4 multicast UDP on downstream-only GEMs to prevent gateway MAC flapping. Active now: %s.').format(curMnl));
			o.enabled = '1';
			o.disabled = '0';
			o.default = '0';
			o.rmempty = false;
			T(o, _('Controls /sys/module/pon_eth/parameters/mcast_no_learn on boot and Save & Apply.\nEnable this if downstream IPTV multicast UDP frames carry the same source MAC as your gateway/BRAS and cause unicast drops or gateway MAC flapping across bridge ports.\nApplied immediately on Save & Apply without dropping O5.'));
		}

		o = s.taboption('vlan', form.ListValue, 'nto1_vlan', _('N:1 VLAN Mode (Shared-VLAN MAC Learning)'),
			_('Allows multiple router-side VLANs to share one OLT VLAN (e.g. tvlan 10:100,20:100) using hardware N:1 MAC learning.'));
		o.value('auto', _('Auto (enable when N:1 tvlan is configured)'));
		o.value('1', _('Force On (N:1 MAC learning)'));
		o.value('0', _('Off (1:1 VLAN mode)'));
		o.default = 'auto';
		o.rmempty = true;

		/* #604 (W779/W780): run a local DHCP client on the module on the operator management VLAN (the mgmt-vlan
		 * recipe + the ip-host-port step build the CPU/IP-host bridge port; config_onu runs DHCP on a managed network.mgmt
		 * interface on the host netdev). A DIFFERENT VID from the internet PVID. Declared live (RK_DECL). */
		o = s.taboption('vlan', form.Value, 'mgmt_vlan', _('Management VLAN (local DHCP on module)'),
			_('Attach a local DHCP client on the module to the operator\'s management VLAN (1-4094). Some operators withhold internet until this VLAN has an IP.'));
		o.validate = gpon.vKey('gpon.onu.mgmt_vlan');
		T(o, _('Some operators put a separate "management" VLAN on the line (for their TR-069 / ACS management) and will not grant internet service until the module obtains an IP address on it. Enter that VLAN here — a DIFFERENT VLAN from the internet PVID above — and the module creates a local interface for this VLAN and runs a DHCP client on it so the operator sees it get an address and opens service. The internet VLAN on the Ethernet port is not affected (depending on the OLT and bridge mode, this management VLAN may still pass through to the backend router).\nThe module creates and manages its own "mgmt" network interface for this — set the VLAN here, not on the Network → Interfaces page; changes made there are reverted. Leave empty to turn it off.') +
			((eff('gpon.onu.mgmt_vlan') === 'live') ? '\n' + _('Applied at once on Save & Apply.') : ''));

		if (isPrx300) {
			o = s.taboption('vlan', form.Value, 'mgmt_mac', _('Management Interface MAC'),
				_('Custom MAC address for the module\'s TR-069 / management interface (pon_mgmt, xx:xx:xx:xx:xx:xx). Leave empty to follow a cloned LCT MAC or derive from the base MAC.'));
			o.depends({ mgmt_vlan: /[0-9]/ });
			o.placeholder = 'aa:bb:cc:dd:ee:ff';
			o.validate = gpon.vKey('gpon.onu.mgmt_mac');
			T(o, _('Sets the MAC address used by the module\'s management interface (pon_mgmt) and OMCI IP Host ME 134 without altering U-Boot ethaddr.\nIf left empty, cloning an operator ONT MAC on the LCT interface (eth0_0_1_lct / br-lan in Network → Interfaces → Devices) is also automatically followed by pon_mgmt; otherwise it derives from the module\'s factory base MAC.\nApplied at once on Save & Apply without interrupting internet VLANs.'));
		}

		/* #604: the live state of the managed mgmt interface (data[4]) — so "enabled but no IP" (the operator may then
		 * withhold internet) is visible on the Delivery tab, not a silent dead link. W1461 LR2: the VLAN itself is a last-resort
		 * setting (GPON › Connection), so this line is drawn only while a VID is stored */
		o = s.taboption('vlan', form.DummyValue, '_mgmt_status', _('Management VLAN status'));
		o.render = function() {           /* (no field to depend on any more: drawn only while a VID is stored) */
			return /[0-9]/.test(String(uci.get('gpon', 'onu', 'mgmt_vlan') || '')) ? form.DummyValue.prototype.render.apply(this, arguments)
				: E('div', { 'style': 'display:none' });
		};
		o.renderWidget = function(section_id) {
			const net = data[4];
			const addr = net ? net.getIPAddr() : null;
			const dev = (isPrx300 && net && net.getDevice) ? net.getDevice() : null;
			const devMac = (dev && dev.getMAC) ? dev.getMAC() : null;
			const kids = [];
			/* W1010: in force or not (local.mgmt_placed / mgmt_why), then the DHCP address on it */
			if (svcLocal && svcLocal.mgmt_placed === false)
				kids.push(/^waiting/.test(svcLocal.mgmt_why || '') ? stLine('wait', _('Waiting for the OLT to set up the line.'), svcLocal.mgmt_why)
					: stLine('err', _('Not in force.'), svcLocal.mgmt_why));
			kids.push(addr ? stLine('ok', _('Has address %s — the management VLAN is up.').format(addr.split('/')[0]))
				: stLine('err', _('No address yet. The operator may withhold internet until this VLAN gets one. Check the line is up and the VLAN is correct.')));
			if (devMac)
				kids.push(stLine('ok', _('Active MAC address: %s').format(devMac)));
			return E('div', { 'id': this.cbid(section_id) }, kids.concat(refusedLines('mgmt_vlan')));
		};

		if (isPrx300) {
			o = s.taboption('vlan', form.Value, 'lct_vlan', _('LCT Management VLAN (Router SFP+ Port)'),
				_('Dedicated VLAN ID (1-4094) on eth0_0_1_lct to access this module\'s Web UI / SSH from the router\'s SFP+ trunk port. Leave empty for untagged LAN only.'));
			const lctVlanOpt = o;
			o.placeholder = '100';
			o.validate = gpon.vKey('gpon.onu.lct_vlan');
			T(o, _('Creates a router-side management VLAN subinterface lct.<vid> on eth0_0_1_lct so you can reach LuCI / SSH over a dedicated VLAN while keeping GPON data traffic isolated on other VLANs.\nThis is local LAN management on eth0_0_1_lct (different from the operator TR-069 Management VLAN above). Do not reuse a PON service VLAN ID.\nApplied at once on Save & Apply without interrupting internet services.'));

			o = s.taboption('vlan', form.ListValue, 'lct_vlan_mode', _('LCT VLAN Mode'),
				_('Choose whether to add a separate VLAN management interface or move the LAN bridge onto the VLAN.'));
			const lctModeOpt = o;
			o.depends({ lct_vlan: /[0-9]/ });
			o.value('extra', _('Additional interface (keep untagged LAN)'));
			o.value('replace', _('Replace LAN port (tagged VLAN only)'));
			o.default = 'extra';
			o.rmempty = true;
			o.validate = gpon.vKey('gpon.onu.lct_vlan_mode');
			T(o, _('Additional interface (default): adds an independent "lct_vlan" interface on lct.<vid> (eth0_0_1_lct) in the LAN firewall zone while keeping untagged br-lan (192.168.11.x / fallback IP) reachable.\nReplace LAN port: moves br-lan\'s port from untagged eth0_0_1_lct to lct.<vid>, disabling untagged management access immediately on Save & Apply (configure the router\'s matching VLAN first so you do not lose access).'));

			o = s.taboption('vlan', form.ListValue, 'lct_vlan_proto', _('LCT VLAN Protocol'),
				_('IP addressing mode for the additional lct_vlan interface.'));
			const lctProtoOpt = o;
			o.depends({ lct_vlan: /[0-9]/, lct_vlan_mode: 'extra' });
			o.value('dhcp', _('DHCP client'));
			o.value('static', _('Static address'));
			o.default = 'dhcp';
			o.rmempty = true;
			o.validate = gpon.vKey('gpon.onu.lct_vlan_proto');
			T(o, _('DHCP client (default): requests an IPv4 address from the host router on the LCT management VLAN.\nStatic address: assigns a fixed management IPv4 address configured below.'));

			o = s.taboption('vlan', form.Value, 'lct_vlan_ipaddr', _('LCT VLAN IPv4 Address'),
				_('Static IPv4 address with prefix length, e.g. 192.168.100.2/24 (defaults to /24 if omitted).'));
			o.depends({ lct_vlan: /[0-9]/, lct_vlan_mode: 'extra', lct_vlan_proto: 'static' });
			o.placeholder = '192.168.100.2/24';
			o.validate = function(section_id, value) {
				const vidVal = String(lctVlanOpt.formvalue(section_id) || '').trim();
				const modeVal = lctModeOpt.formvalue(section_id) || 'extra';
				const protoVal = lctProtoOpt.formvalue(section_id) || 'dhcp';
				if (vidVal !== '' && modeVal === 'extra' && protoVal === 'static' && (value == null || String(value).trim() === ''))
					return _('Enter a static IPv4 address for the LCT VLAN interface, e.g. 192.168.100.2/24.');
				return gpon.vKey('gpon.onu.lct_vlan_ipaddr')(section_id, value);
			};
			T(o, _('Static IPv4 address assigned to the lct_vlan interface (lct.<vid> on eth0_0_1_lct). Use a subnet different from the untagged LAN (br-lan) to avoid routing conflicts.'));

			o = s.taboption('vlan', form.Value, 'lct_vlan_gateway', _('LCT VLAN IPv4 Gateway'),
				_('Optional IPv4 gateway for the static lct_vlan interface, e.g. 192.168.100.1.'));
			o.depends({ lct_vlan: /[0-9]/, lct_vlan_mode: 'extra', lct_vlan_proto: 'static' });
			o.placeholder = '192.168.100.1';
			o.validate = gpon.vKey('gpon.onu.lct_vlan_gateway');
			T(o, _('Optional default gateway IPv4 address for the static lct_vlan interface. Leave empty if accessing the module from the same VLAN subnet only.'));

			o = s.taboption('vlan', form.DummyValue, '_lct_vlan_status', _('LCT VLAN Status'));
			o.depends({ lct_vlan: /[0-9]/ });
			o.renderWidget = function(section_id) {
				const savedVidStr = String(uci.get('gpon', section_id, 'lct_vlan') || '').trim();
				const savedVid = /^[0-9]+$/.test(savedVidStr) ? parseInt(savedVidStr, 10) : 0;
				const mode = uci.get('gpon', section_id, 'lct_vlan_mode') || 'extra';
				const kids = [];

				if (savedVid < 1 || savedVid > 4094) {
					kids.push(stLine('wait', _('Not saved yet. Click Save & Apply to activate the LCT VLAN interface.')));
					return E('div', { 'id': this.cbid(section_id) }, kids);
				}

				const wantIf = 'lct.' + savedVid;
				const mgmtVidStr = String(uci.get('gpon', section_id, 'mgmt_vlan') || '').trim();
				const mgmtVid = /^[0-9]+$/.test(mgmtVidStr) ? parseInt(mgmtVidStr, 10) : 0;
				let conflict = (mgmtVid === savedVid);
				if (!conflict && svcMap && Array.isArray(svcMap.services)) {
					conflict = svcMap.services.some(function(sv) {
						const rv = sv && sv.router ? sv.router.vid : null;
						return rv != null && /^[0-9]+$/.test(String(rv)) && parseInt(rv, 10) === savedVid;
					});
				}
				if (conflict)
					kids.push(stLine('err', _('Conflicts with PON service VLAN %d — GSWIP will divert VLAN %d frames away from LCT. Choose an unused VLAN ID.').format(savedVid, savedVid)));

				if (mode === 'replace') {
					const lanNet = data[15];
					const addr = lanNet ? lanNet.getIPAddr() : null;
					const dev = (lanNet && lanNet.getDevice) ? lanNet.getDevice() : null;
					const ports = (dev && dev.getPorts) ? dev.getPorts() : null;
					const devName = dev ? dev.getName() : '';
					const hasPort = (devName === wantIf) || (Array.isArray(ports) && ports.some(function(p) { return p && p.getName && p.getName() === wantIf; }));
					const devMac = (dev && dev.getMAC) ? dev.getMAC() : null;

					if (hasPort && lanNet && lanNet.isUp && lanNet.isUp())
						kids.push(stLine('ok', _('LAN bridge is running on tagged device %s (untagged LCT disabled).').format(wantIf)));
					else
						kids.push(stLine('wait', _('Waiting for LAN bridge to attach tagged device %s.').format(wantIf)));
					if (addr)
						kids.push(stLine('ok', _('Active IPv4 address on LAN: %s').format(addr)));
					if (devMac)
						kids.push(stLine('ok', _('Active MAC address: %s').format(devMac)));
				} else {
					const lctNet = data[14];
					const addr = lctNet ? lctNet.getIPAddr() : null;
					const dev = (lctNet && lctNet.getL2Device) ? (lctNet.getL2Device() || lctNet.getDevice()) : null;
					const devName = dev ? dev.getName() : wantIf;
					const devMac = (dev && dev.getMAC) ? dev.getMAC() : null;

					if (addr)
						kids.push(stLine('ok', _('Interface %s is up with IPv4 address %s (untagged LAN remains active).').format(devName, addr)));
					else if (lctNet && lctNet.isUp && lctNet.isUp())
						kids.push(stLine('wait', _('Interface %s is up, no IPv4 address assigned yet (untagged LAN remains active).').format(devName)));
					else
						kids.push(stLine('wait', _('Waiting for interface %s to come up (untagged LAN remains active).').format(wantIf)));
					if (devMac)
						kids.push(stLine('ok', _('Active MAC address: %s').format(devMac)));
				}

				return E('div', { 'id': this.cbid(section_id) }, kids);
			};
		}

		/* ---------------------------------------------------------------- advanced */
		/* D35 (TASKS #622, user 2026-10-15): ME 158 "ONU remote debug" is always in omcid's MIB, answered, never run and logged
		 * (Connection page) — no option. D36: what omcid does with a firmware the OLT pushes (ME 7 software download); omcid
		 * reads gpon.onu.olt_fw_download at its start and reload; config_onu declares it reregister. Nothing is ever installed. */
		o = s.taboption('advanced', form.ListValue, 'olt_fw_download', _('Firmware From the Operator'), _('What the module does when the OLT sends a firmware update. It is never installed.'));
		o.value('pretend', _('Download and keep it, never install it'));
		o.value('refuse', _('Refuse the download'));
		o.default = 'pretend';
		o.retain = true;
		T(o, K('gpon.onu.olt_fw_download') + '\n' +
			gpon.applyText(caps, 'gpon.onu.olt_fw_download'));

		/* W1451 FWC: where each pushed firmware is sent while it arrives (the olt_image_sink service; the Connection page shows how it
		 * went). (W1461 LR2: the version ME 7 reports is a last-resort setting: GPON › Connection) */
		o = s.taboption('advanced', form.Value, 'olt_image_sink', _('Send Firmware Copy To'), _('Where a firmware from the OLT is sent while it arrives, e.g. tcp://192.168.1.10:9000. Empty: not sent.'));
		o.rmempty = true;
		o.validate = gpon.vKey('gpon.onu.olt_image_sink');
		T(o, K('gpon.onu.olt_image_sink'));

		/* D36 / #485: the firmware guard — omcid's PATH wrappers refuse its flash and boot-loader writes while gpon.onu.olt_fw_guard
		 * is not '0' (omci-utils-ng src/fwguard/files/common.sh, read at every call: effect live). D39 (W816): a setting, so it is
		 * saved here by Save & Apply; the Connection page shows its state and links here (it was a switch there that wrote at
		 * once, through luci.gpon guard_set). Stored absent = on (the default), '0' = off. */
		o = s.taboption('advanced', form.Flag, 'olt_fw_guard', _('Firmware protection'), _('Extra safety net against firmware from the operator'));
		o.enabled = '1';
		o.disabled = '0';
		o.default = '1';
		o.rmempty = true;
		T(o, K('gpon.onu.olt_fw_guard'));

		if (!isPrx300 && !isSaturn) {
			/* the shared fibre's downstream, all homes together (totals only): mod_onu's sweep, applied live by config_onu's knob; a
			 * sweep its safety check switched off stays off until this is switched off and on again (or the module restarts) */
			o = s.taboption('advanced', form.Flag, 'pon_load_sweep', _('Measure the whole fibre'), _('Count the downstream of every home on this fibre, as one total'));
			o.enabled = '1';
			o.disabled = '0';
			o.default = '0';
			o.rmempty = true;
			T(o, K('gpon.onu.pon_load_sweep'));
		}

		/* W1447 part USO: the one switch that backs out the remembered timing and the maker's usual one (config_onu's boot step,
		 * omcid's keeper: common/omng_soe.h) — on by default; taken at the next start */
		o = s.taboption('advanced', form.Flag, 'start_offset_learn', _('Remember the upstream timing'), _('Start with the timing that worked with this OLT. Taken at the next start.'));
		o.enabled = '1';
		o.disabled = '0';
		o.default = '1';
		o.rmempty = true;
		T(o, K('gpon.onu.start_offset_learn'));

		/* what the module does with the power-saving mode the OLT sets (ME 336): omcid reads gpon.onu.power_saving at its start and
		 * reload and applies a change at once (never: the driver told to stay awake; olt: the mode the OLT set). The two choices
		 * are the option's own texts (the module's table, parts 0 and 1), so the page holds no wording of its own */
		o = s.taboption('advanced', form.ListValue, 'power_saving', _('Power saving'));
		o.value('never', K('gpon.onu.power_saving', 0));
		o.value('olt', K('gpon.onu.power_saving', 1));
		o.default = 'never';
		o.rmempty = true;

		/* (W1234, W1231 C1: the compatibility switches — gpon.onu.omci_iop_mask — are on GPON › ONT Profile, the one editor of what
		 * the OLT sees beyond the label values; failsafe_delay, the other hidden setting of TASKS #486 P6 here, stays below) */

		o = s.taboption('advanced', form.Flag, 'disable_rx_los_status', _('LAN Always Enabled'), _('Keep the LAN link up whatever the fibre state. Applied immediately, no reboot.'));
		T(o, isPrx300
			? _('Checked (default): masks the RX_LOS bit (A2h byte 110 bit 1) presented in the SFP+ EEPROM to the host, so the host router keeps the SFP+ link up even without fibre.\nUnchecked: RX_LOS in A2h follows the real optical receiver state.\nApplied immediately on Save & Apply.')
			: _('Checked (default): the module never reports RX_LOS (loss of optical signal) to the host, so the LAN link stays up and this web page stays reachable even without fibre.\nUnchecked: stock 7.5.1 behaviour — RX_LOS follows the fibre, and many hosts (e.g. some switches) drop the port while the fibre is down.\nApplied immediately on Save & Apply.'));

		/* Q5: Falcon writes env asc0 (next boot) and drives console pads low; PRX126 syncs from env uart_select at boot and writes env uart_select / console_en + GPIO 28/30 immediately. */
		o = s.taboption('advanced', form.Flag, 'asc',
			isPrx300 ? _('Serial Console (TTL UART)') : _('Serial Console (ASC0)'),
			isPrx300
				? _('Warning: enabling TTL UART TX drives SFP pin 2 and can trigger TX_FAULT on some hosts. Syncs with U-Boot environment (uart_select / console_en) at boot and on Save & Apply.')
				: _('Warning: the console pins can trigger TX_FAULT on some hosts. Applies after a reboot.'));
		T(o, isPrx300
			? _('The 3.3 V TTL serial console on the SFP+ edge pins (PRX126 GPIO 30 for UART TX / TX_FAULT mux, GPIO 28 for UART RX).\nSynchronized from U-Boot environment (uart_select) at boot, and applied immediately via GPIO while syncing uart_select and console_en in U-Boot on Save & Apply.\nOff sets uart_select=off and pulls UART TX low so hosts monitoring SFP pin 2 do not see TX_FAULT.')
			: _('The serial console of the module (3.3 V TTL UART on the SFP edge pins). Some hosts read those pins as TX_FAULT.\nIt is stored in the U-Boot environment (asc0) and applies from the next boot. Off silences U-Boot, and once the system has started the console pins become plain outputs held low, as on the 19.07 firmware, so the serial console stops answering. On a Nokia G-010S-A off is stored as 3, which only U-Boot acts on, as on 19.07.'));

		if (isPrx300) {
			o = s.taboption('advanced', form.Flag, 'cpu_boost',
				_('CPU Overclock (800 MHz)'),
				_('Boost PRX126 CPU clock from 400 MHz to 800 MHz (QSPI stays at 200 MHz). Syncs with U-Boot environment (cpu_boost); reboot to apply.'));
			T(o, _('Off (default): stock 400 MHz CPU clock (cpu_boost=0).\nOn: boosts PLL0A from 800 MHz to 1600 MHz for 800 MHz CPU clock while keeping QSPI flash at 200 MHz (cpu_boost=1). Increases heat slightly under heavy load.\nStored in U-Boot environment (cpu_boost) and takes effect after a reboot.'));
		}

		if (!isPrx300 && !isSaturn) {
			/* OURS (TASKS #567, user 2026-10-07): read by config_onu's driver-knob phase (co_knobs.c), at boot and on Save & Apply
			   (#621 Step 4's one transaction), which writes mod_onu's lan_exc_policer parameter
			   (#FAITHFUL-DEVIATION(lan exception policer), DEVIATIONS B45). Only '1' switches the limit on; absent or '0' = off. */
			o = s.taboption('advanced', form.Flag, 'lan_policer', _('Limit LAN Traffic to the Module'), _('Limit what the LAN sends to the module itself (this web page, SSH). Off by default; applied immediately.'));
			T(o, _('Everything the router or computer sends to the module itself — this web page, SSH, the craft terminal — reaches the module\'s processor through a separate path in the packet engine. The stock firmware limits that path with a meter that omcid sets up (8000000 / 240000); on this module it lets about 1,000 frames per second through, so a page load could lose up to half of its frames and stall for a second now and then.\nOff (default): that path is not limited.\nOn: the ONU driver limits it with the two values below, whatever omcid sets.\nYour internet traffic between the fibre and the LAN never takes this path and is not affected either way. Applied immediately on Save & Apply.'));

			o = s.taboption('advanced', form.Value, 'lan_policer_cir', _('Limit: Committed Rate'), _('In the meter\'s own units. Empty = 8000000, omcid\'s value (about 1,000 frames per second).'));
			o.depends('lan_policer', '1');
			o.placeholder = '8000000';
			o.validate = gpon.vKey('gpon.onu.lan_policer_cir');
			T(o, _('The sustained rate of the limit, in the units of the packet engine\'s meter (omcid uses 8000000; measured on this module, that passes about 1,000 frames per second whatever their size). Higher lets more through. From 3 to 312500000.'));

			o = s.taboption('advanced', form.Value, 'lan_policer_cbs', _('Limit: Burst Size'), _('In the meter\'s own units. Empty = 240000, omcid\'s value.'));
			o.depends('lan_policer', '1');
			o.placeholder = '240000';
			o.validate = gpon.vKey('gpon.onu.lan_policer_cbs');
			T(o, _('How much may arrive at once above the committed rate before the limit drops frames, in the meter\'s units (omcid uses 240000). From 1 to 1048575.'));

			/* OURS (W1154, the user 2026-11-07: "we don't want the management lan to be capped at all"): read by config_onu's driver-knob
			   phase (co_knobs.c co_knob_host_shaper), at boot and on Save & Apply, which writes mod_onu's host_shaper parameter
			   (#FAITHFUL-DEVIATION(host path shaper), DEVIATIONS B54: 7.5.1 caps this path at 512 kbit/s). Only '1' sets a limit. */
			o = s.taboption('advanced', form.Flag, 'host_shaper', _('Limit Operator Traffic to the Module'), _('Limit what the operator sends to the module\'s own address (its management, e.g. TR-069). Off by default; applied immediately.'));
			T(o, _('An operator can reach the module itself over the fibre, on a management VLAN (for example for TR-069). The stock firmware limits that path to 512 kbit/s; this module does not by default.\nOn: the ONU driver limits it with the two values below.\nThe internet, TV and voice reaching the router never take this path, nor do this web page and SSH from the router. Applied immediately on Save & Apply.'));

			o = s.taboption('advanced', form.Value, 'host_shaper_rate', _('Limit: Rate (kbit/s)'), _('Empty = 512, the stock firmware\'s limit.'));
			o.depends('host_shaper', '1');
			o.placeholder = '512';
			o.validate = gpon.vKey('gpon.onu.host_shaper_rate');
			T(o, _('The sustained rate of the limit, in kbit/s. From 20 to 2500000.'));

			o = s.taboption('advanced', form.Value, 'host_shaper_burst', _('Limit: Burst (bytes)'), _('Empty = 2048, the stock firmware\'s value.'));
			o.depends('host_shaper', '1');
			o.placeholder = '2048';
			o.validate = gpon.vKey('gpon.onu.host_shaper_burst');
			T(o, _('How many bytes may arrive at once above the rate before the limit holds them back. From 1 to 16777215.'));

			o = s.taboption('advanced', form.Flag, 'ignore_rx_loss', _('Ignore PLOAM RX Loss'), _('Only if the log shows "PLOAM Rx - message lost" with short drops.'));
			T(o, _('Tells the ONU driver to ignore "PLOAM Rx - message lost" events instead of restarting the link. Enable only if the system log shows that message together with short disconnections.'));

			/* OURS (TASKS #605, W872): read by config_onu's driver-knob phase (co_knobs.c co_knob_sn_power_cycling), at boot and on
			   Save & Apply (#621 Step 4's one transaction), which writes mod_onu's sn_power_cycling parameter
			   (#FAITHFUL-DEVIATION(sn power cycling), DEVIATIONS B51). Only '1' switches it on; absent or '0' = off. The Connection
			   page offers it (reg.power_stepping) when the stick sends its serial number and gets no ONU-ID. */
			o = s.taboption('advanced', form.Flag, 'sn_power_cycling', _('Discovery Power Stepping'), _('Until the OLT assigns an ONU-ID, try full, -3 dB and -6 dB launch power in turn. Off by default; applied immediately.'));
			T(o, _('For an OLT that requests serial numbers but never registers this module: its burst may reach the OLT too weak or too strong.\nOn: while the module has no ONU-ID, the ONU driver steps its launch power full, -3 dB, -6 dB, full again, every 10 serial number responses, starting from the level the OLT requested, until the OLT assigns an ONU-ID. The OLT\'s later power commands are obeyed as usual.\nOff (default): the launch power stays at the level the OLT requested, as in the stock firmware.\nOff by default because, on an OLT that already receives the module, it only slows registration and changes the power while the OLT measures it. Applied immediately on Save & Apply.'));

			/* sfp_eeprom.default.allow_host_boot_env (omci-utils-ng sfp_i2c, DECISIONS.md D6): 1/true/on/yes = allowed */
			o = s.taboption('advanced', form.Flag, 'allow_host_boot_env', _('Host May Change Boot Settings'), (eff('sfp_eeprom.default.allow_host_boot_env') === 'live')
				? _('Let the host router\'s EEPROM commands change U-Boot settings. Off by default; applied at once.')
				: _('Let the host router\'s EEPROM commands change U-Boot settings. Off by default; reboot to apply.'));
			o.uciconfig = 'sfp_eeprom';
			o.ucisection = 'default';
			o.load = function(section_id) {   /* sfp_i2c also accepts true/on/yes: show those as checked */
				const v = uci.get('sfp_eeprom', 'default', 'allow_host_boot_env');
				return (v === '1' || v === 'true' || v === 'on' || v === 'yes') ? '1' : '0';
			};
			T(o, _('A host router can write command bytes into the module\'s emulated SFP EEPROM (A2 byte 230: time of day / 1PPS; byte 245: serial console). Besides the driver settings, those commands would change U-Boot variables that decide how the module boots (preboot, asc0 and related).\nThe module always applies the driver part; the boot-environment part only when this is on — otherwise it refuses it and logs that it did. Off by default.') + '\n' +
				((eff('sfp_eeprom.default.allow_host_boot_env') === 'live') ? _('Applied at once on Save & Apply.') : _('Read when the sfp_i2c daemon starts: reboot to apply.')));
		}
		o = s.taboption('advanced', form.Flag, 'lldp_mndp', _('Announce the Module to the Router (LLDP, MNDP)'));
		T(o, K('gpon.onu.lldp_mndp'));


		/* ---------------------------------------------------------------- the module's SFP EEPROM vendor fields (IO4, W680)
		 * What the HOST router reads from the module (SFF-8472 page A0h). omci-utils-ng's sfp_i2c applies
		 * sfp_eeprom.default.a0_* at boot and on Save & Apply (SIGHUP), writing a field only when it differs, and stores it in the
		 * U-Boot environment; empty = keep what the module presents (IMPL_EEPROM_VENDOR_FIELDS.md). The vendor's
		 * vendor_name / vendor_partno / serial_no / … keys are dead config (nothing reads them) and are NOT bound here.
		 * Under each field: what the router reads now and the value before the first change (sfp_i2c.json identity /
		 * identity_original). Validation = the backend's sfp_a0v_parse. */
		const sfpDoc = (data[3] && data[3].sfp_i2c) || {};
		const stickIdRes = data[10] || null;
		const boardData = data[11] || {};
		const stickModel = gpon.stickModel(stickIdRes, boardData) || '';
		const eepromVerdict = gpon.stickEeprom(stickIdRes);
		const isPhysical = (isPrx300 || isSaturn) ? false : (
			(eepromVerdict === 'chip') ||
			(sfpDoc.eeprom_addr && sfpDoc.eeprom_addr[0] === 255) ||
			(stickModel.indexOf('Alcatel') >= 0 || stickModel.indexOf('G-010S-P') >= 0 || stickModel.indexOf('G-010S-A') >= 0) ||
			(boardData.hostname === 'Alcatel-Lucent' || boardData.hostname === 'NOKIA')
		);
		const a0Addr = Array.isArray(sfpDoc.eeprom_addr) ? sfpDoc.eeprom_addr[0] : null;
		const a0ByChip = !(isPrx300 || isSaturn) && ((typeof a0Addr === 'number') ? a0Addr === 0xFF : gpon.stickEeprom(data[10]) === 'chip');
		const a0Listen = !(isPrx300 || isSaturn) && (typeof a0Addr === 'number') && a0Addr !== 0xFF && (a0Addr & 0x80) !== 0;
		const sidDoc = (a0ByChip && data[10] && data[10].stick_id) || null;
		const chipValid = (sidDoc && sidDoc.eeprom && typeof sidDoc.eeprom.chip_valid === 'boolean') ? sidDoc.eeprom.chip_valid : null;
		/* both checksums of the chip's content right (true / false), null when not read */
		const chipCcOk = (sidDoc && sidDoc.eeprom && typeof sidDoc.eeprom.chip_cc_ok === 'boolean') ? sidDoc.eeprom.chip_cc_ok : null;
		const chipOf = function(k) { return String((sidDoc && sidDoc.user_set && sidDoc.user_set[k]) || '').trim(); };
		const chipHas = { a0_vendor_name: chipOf('chip_vendor'), a0_vendor_oui: chipOf('chip_oui'), a0_vendor_pn: chipOf('chip_pn'),
			a0_vendor_rev: chipOf('chip_rev'), a0_vendor_sn: chipOf('chip_sn'), a0_date_code: chipOf('chip_date') };
		/* Writing the board's own chip: what the EEPROM monitor reports about it (sfp_i2c.json chip_write). Only on a board whose
		 * chip answers A0h and that the monitor says can be written: then a switch lets the owner store the six fields in the chip.
		 * Switched off, the fields show the chip's values read-only (a twin of each field); switched on, the fields themselves are
		 * editable. Every other board draws this tab exactly as before. */ /*@ TASKS #893 piece 6, s/PAGE.md states A, B, C and E (D withdrawn: no dialog before Save & Apply, gate V4) */
		const cwOf = function(doc) {
			const c = doc && doc.sfp_i2c && doc.sfp_i2c.chip_write;
			return (c && typeof c === 'object') ? c : null;
		};
		const cw0 = a0ByChip ? cwOf(data[3]) : null;
		const cwCan = !!(cw0 && cw0.supported === true);
		/* the result line under the switch: the last write as the module reports it, drawn again by the poll below. Set in the
		 * theme's text face, as the help text above it (footstrap gives every readout in a field its monospaced face; the same
		 * idiom as gpon.js's cell rows); the mark stays */
		const cwLine = E('div', { 'class': 'gpon-chipw-line', 'aria-live': 'polite' });
		if (cwCan || cw0)
			ppt.css('gpon-chipw', [ '.cbi-value-field .gpon-chipw-line, .cbi-value-field .gpon-chipw-line *, ' +
				'.cbi-value-field .gpon-chipw-why { font-family:var(--fs-font-sans, inherit) }' ]);
		const CW_SAY = {
			target: _('The module refused the new content.'),
			no_chip: _('No chip with module data was found.'),
			second_device: _('The chip also answers at the second address (A2h).'),
			router_unlocked: _('The router has unlocked the module\'s EEPROM with its password. The chip is not written while it is unlocked.'),
			in_progress: _('The router kept the I2C bus busy. The write is tried again when the module next starts.'),
			wp_control: _('The chip\'s write protection could not be switched off.'),
			not_ready: _('The chip stopped answering during the write.'),
			nak: _('The chip is protected against writing in a way the module cannot switch off.'),
			verify: _('The chip does not hold the values that were written.'),
			unread: _('The chip could not be read back after the write. It is checked again when the module next starts.'),
			journal: _('The record kept before a write could not be saved, so nothing was written.'),
			pending: _('An earlier write that did not finish has to be completed first.'),
			unreadable: _('The chip\'s content could not be read.'),
			engine: _('The module was not ready to write. It is tried again when the module next starts.')
		};
		CW_SAY.bus_busy = CW_SAY.in_progress;
		CW_SAY.unchanged = CW_SAY.nak;
		/* `at` is on the document's clock (updated_s, seconds since the module started): turned into the time of day here */
		const cwWhen = function(at, upd) {
			if (typeof at !== 'number' || typeof upd !== 'number' || at > upd)
				return null;
			const d = new Date(Date.now() - (upd - at) * 1000);
			return (d.toDateString() === new Date().toDateString()) ? hhmm(d) : d.toLocaleDateString() + ' ' + hhmm(d);
		};
		const cwDraw = function(c, upd) {
			let line = null;
			if (c && c.journal === 'pending')
				line = stLine('warn', _('A write did not finish. It is completed when the module next starts.'));
			else if (c && c.state === 'ok') {
				const t = cwWhen(c.at, upd);
				line = stLine('ok', _('Written into the chip.') + (t ? ' ' + t : ''));
			}
			else if (c && (c.state === 'failed' || c.state === 'refused')) {
				const w = String(c.reason == null ? '' : c.reason);
				line = stLine('err', Object.prototype.hasOwnProperty.call(CW_SAY, w) ? _('Not written: %s').format(CW_SAY[w])
					: _('Not written (the module\'s reason: %s).').format(w));
			}
			ppt.content(cwLine, line ? [ line ] : []);
		};
		cwDraw(cw0, data[3] ? data[3].updated_s : null);
		const a0Now = a0ByChip ? null : (sfpDoc.identity || null);
		const a0Orig = sfpDoc.identity_original || null;
		const a0Apply = (eff('sfp_eeprom.default.a0_vendor_name') === 'live')
			? _('Saved into the module immediately; the router reads the new value the next time it reads the module (unplug and re-insert it, or restart the router\'s SFP port).')
			: _('This module\'s sfp_i2c does not apply these fields.');
		const a0Keep = (isPrx300 || isSaturn)
			? _('Empty keeps the factory value from the module\'s internal EEPROM chip; clearing an override restores the factory value.')
			: _('Empty keeps what the module presents now. Clearing a field does not bring back the original: type the original value to go back.');
		const a0Desc = function(key) {
			if (!a0Now)
				return _('What the router reads now is unknown: the EEPROM emulation has not read the module yet.');
			const now = a0Now[key];
			let d = _('The router reads now: %s').format('<code>%h</code>'.format((now != null && now !== '') ? now : _('(empty)')));
			if (a0Orig && a0Orig[key] != null && a0Orig[key] !== now)
				d += '<br />' + _('Original: %s').format('<code>%h</code>'.format(a0Orig[key] !== '' ? a0Orig[key] : _('(empty)')));
			return d;
		};
		const A0_KEY = { a0_vendor_name: 'vendor', a0_vendor_oui: 'vendor_oui', a0_vendor_pn: 'part_number', a0_vendor_rev: 'revision',
			a0_vendor_sn: 'vendor_sn', a0_date_code: 'date_code' };
		/* each field validates as the EEPROM monitor reads it (the registry's a0 forms: sfp_img.c sfp_a0v_parse, W1025) */
		/* TASKS #886: the chip's own value IS the field's content — read-only, never stored, never validated (it is the chip's,
		 * whatever it holds); an empty field of a chip that was read says so. `opt` = the a0_* option whose chip value it shows */
		const chipShown = function(f, opt, tip) {
			const cv = chipHas[opt] || '';
			f.readonly = true;
			f.cfgvalue = function() { return cv; };
			f.write = function() {};
			f.remove = function() {};
			f.placeholder = (!cv && chipValid === true) ? _('(empty)') : '';
			T(f, tip);
			return f;
		};
		const a0Field = function(f, tip) {
			const cur = a0Now ? a0Now[A0_KEY[f.option]] : null;
			f.uciconfig = 'sfp_eeprom';
			f.ucisection = 'default';
			f.rmempty = true;
			f.readonly = a0ByChip;
			if (cwCan) {
				/* a chip that can be written: the field is the a0_* option, editable while the switch is on; an empty field keeps
				 * what the chip holds (its value greyed). Kept in UCI while the switch is off (retain). Its twin, shown while the
				 * switch is off, is the read-only chip value as on a chip board that cannot be written */
				const cv = chipHas[f.option] || '';
				f.readonly = false;
				f.retain = true;
				f.depends('chip_write', '1');
				f.placeholder = cv || ((chipValid === true) ? _('(empty)') : '');
				f.validate = gpon.vKey('sfp_eeprom.default.' + f.option);
				T(f, tip);
				const tw = s.taboption('sfp', form.Value, '_chip_' + f.option, f.title);
				tw.uciconfig = 'sfp_eeprom';
				tw.ucisection = 'default';
				tw.depends('chip_write', '0');
				return chipShown(tw, f.option, tip);
			}
			if (a0ByChip)
				return chipShown(f, f.option, tip);
			/* empty keeps the module's value: show that value greyed (what an empty field means), else say so */
			f.placeholder = (cur != null && cur !== '') ? cur : _('empty: keep what the module presents');
			f.validate = gpon.vKey('sfp_eeprom.default.' + f.option);
			T(f, tip + '\n' + a0Keep + '\n' + a0Apply);
			return f;
		};

		o = s.taboption('sfp', form.DummyValue, '_sfp_note');
		o.rawhtml = true;
		o.default = '<div class="alert-message ' + ((a0ByChip && chipValid === false) ? 'warning' : 'notice') + '">' + (a0ByChip
			? ((chipValid === false) ? _('The module\'s own EEPROM chip answers the router, but it holds no identity a router can use. Set "Identity Source" below to Automatic or Emulated.')
				: (chipValid === true && chipHas.a0_vendor_name && chipHas.a0_vendor_pn) ? (cwCan ? _('The module\'s own EEPROM chip gives the router its identity: vendor %s, part number %s.')
					: _('The module\'s own EEPROM chip gives the router its identity: vendor %s, part number %s. The module cannot change what the chip holds.')).format('<code>%h</code>'.format(chipHas.a0_vendor_name), '<code>%h</code>'.format(chipHas.a0_vendor_pn))
				: (chipValid === true) ? _('A physical EEPROM chip on this module answers the router for these values.')
				: _('The module\'s own EEPROM chip answers the router; the module could not read what it holds.')) +
				/* a chip whose checksum is wrong (stick_id's chip_cc_ok false; true or not read: nothing), and where the chip can be
				 * written, that storing the values corrects it */ /*@ TASKS #893, the coordinator 2026-12-08 */
				((chipCcOk === false) ? ' ' + _('Its checksum is wrong: a router may refuse the module for it.') +
					(cwCan ? ' ' + _('Storing the values in the chip corrects it.') : '') : '')
			: _('What the router reads from the module (SFF-8472 page A0h). Some routers and switches accept only certain SFP vendors or part numbers; these fields let the module present other values. Wrong values can make a router refuse the module. The OLT never reads these fields: they do not change the GPON serial or the ONU identity.')) +
			(a0Listen ? '<br />' + _('Not decided yet (the router has not read): the module answers at A0h once the router reads it and no other device answers.') : '') +
			'</div>';

		/* the switch that lets the module write the six fields into the board's own chip, and the last write's result under it.
		 * Off = the option removed (the module never writes the chip) */
		if (cwCan) {
			o = s.taboption('sfp', form.Flag, 'chip_write', _('Store these values in the module\'s chip'),
				_('This board\'s own memory chip holds the six values the router reads. Switched on, what you enter here is written into the chip and stays there under any firmware. What the chip held before the first write is kept in /etc/omci-ng/chip_a0.original.'));
			o.uciconfig = 'sfp_eeprom';
			o.ucisection = 'default';
			o.enabled = '1';
			o.disabled = '0';
			o.default = '0';
			o.rmempty = true;
			below(o, function() { return cwLine; });
			T(o, K('sfp_eeprom.default.chip_write'));
			/* the result line follows the module's status document while this tab is shown (the page has no other poll) */
			poll.add(function() {
				if (!cwLine.isConnected || cwLine.offsetParent === null)
					return Promise.resolve();
				return L.resolveDefault(fs.read('/var/run/omci-ng/sfp_i2c.json').then(JSON.parse), null).then(function(j) {
					if (j)
						cwDraw(cwOf(j), j.updated_s);
				});
			}, 5);
		}

		o = s.taboption('sfp', form.Value, 'a0_vendor_name', _('Vendor Name'), a0Desc('vendor'));
		a0Field(o, _('The SFP vendor name the router shows for the module (up to 16 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_oui', _('Vendor OUI'), a0Desc('vendor_oui'));
		a0Field(o, _('The vendor\'s IEEE company ID (3 bytes, e.g. 00:E0:4C).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_pn', _('Part Number'), a0Desc('part_number'));
		a0Field(o, _('The part number the router shows (up to 16 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_rev', _('Revision', 'SFP part revision'), a0Desc('revision'));
		a0Field(o, _('The part revision (up to 4 characters).'));
		o = s.taboption('sfp', form.Value, 'a0_vendor_sn', _('Serial Number'), a0Desc('vendor_sn'));
		a0Field(o, _('The module serial number the router shows (up to 16 characters). It identifies this unit: reports leave it out unless you allow personal data.'));
		o = s.taboption('sfp', form.Value, 'a0_date_code', _('Date Code'), a0Desc('date_code'));
		a0Field(o, _('The manufacturing date code: YYMMDD, optionally followed by a 1-2 character lot code.'));

		/* a chip that cannot be written: one line under the six fields, only when the reason is a second device on the chip (any
		 * other reason says nothing here) */
		if (cw0 && !cwCan && cw0.why_not === 'second_device') {
			o = s.taboption('sfp', form.DummyValue, '_chip_why', ' ');
			o.renderWidget = function() {
				return E('div', { 'class': 'gpon-chipw-why' }, [ _('This module\'s chip cannot be written from here: it also answers at the second address (A2h).') ]);
			};
		}

		/* TASKS #623 (user 2026-10-15): A0h byte 12, the nominal bit rate the host reads (units of 100 MBd). Empty = follow the lane
		 * (sgmii_mode: 25 for every 2.5G / auto arm, the stored byte for a 1G-only lane), 'factory' = the stored byte, 1..255 = that
		 * value; live (the daemon rewrites the EEPROM, never flash). sfp_i2c.json br_nominal = what the router reads now. */
		const brNow = a0ByChip ? null : (sfpDoc.br_nominal || null);
		const brWords = function(v) { return _('%s Gbit/s (%d)').format((v / 10).toFixed(1), v); };
		let brDesc = _('The link speed the module tells the router.');
		if (brNow && brNow.value != null) {
			brDesc += '<br />' + _('The router reads now: %s').format('<code>%h</code>'.format(brWords(brNow.value)));
			if (brNow.stored != null && brNow.stored !== brNow.value)
				brDesc += '<br />' + _('Original: %s').format('<code>%h</code>'.format(brWords(brNow.stored)));
		}
		o = s.taboption('sfp', form.Value, 'a0_br_nominal', _('Speed Shown to the Router'), brDesc);
		o.uciconfig = 'sfp_eeprom';
		o.ucisection = 'default';
		o.rmempty = true;
		o.placeholder = (isPrx300 || isSaturn) ? _('Automatic: factory (10.0 Gbit/s)') : _('Automatic: follow the link');
		o.value('factory', _('Factory: what the module was made with'));
		if (isPrx300 || isSaturn)
			o.value('100', brWords(100));
		o.value('25', brWords(25));
		o.value('12', brWords(12));
		o.validate = gpon.vKey('sfp_eeprom.default.a0_br_nominal');
		o.readonly = a0ByChip;
		T(o, ((isPrx300 || isSaturn)
			? _('The bit rate the module tells the router (EEPROM page A0h, in units of 100 Mbit/s).\nAutomatic / Factory (empty, the default): uses the factory value stored in the internal EEPROM chip (10.0 Gbit/s).\nChoose a specific value only if a router or switch expects another advertised rate.')
			: _('The bit rate the module tells the router (EEPROM page A0h, in units of 100 Mbit/s). This module was made saying 1.2 Gbit/s although it runs at 2.5 Gbit/s, so a router that trusts that value links at 1 Gbit/s.\nAutomatic (empty, the default): 2.5 Gbit/s, unless the U-Boot setting sgmii_mode makes the link 1 Gbit/s.\nFactory: what the module was made with.\nIf the router does not link after a change, choose Factory.')) + '\n' + a0Apply);
		if (isPhysical) {
			o.readonly = true;
			o.disabled = true;
			o.cfgvalue = function() {
				if (brNow && brNow.value != null)
					return String(brNow.value);
				return '25';
			};
		}

		/* TASKS #624 (user 2026-10-15): the Lantiq SDK's write-protect set (A0h 0-127, A2h 0-127 except A2h 110's control bits;
		 * the user area A2h 128-247 stays writable), enforced by our TC2 engine; '1' = on, absent / '0' = off (Huawei stock); live
		 * (the daemon on an sfp_eeprom commit), never flash. sfp_i2c.json write_protect = what the driver holds now. */
		if (!isSaturn) {
			const wpNow = sfpDoc.write_protect || null;
			let wpDesc = _('Stop the router from changing what the module tells it.');
			if (wpNow && wpNow.host_writes_refused != null)
				wpDesc += '<br />' + _('Router writes refused so far: %d').format(wpNow.host_writes_refused);
			o = s.taboption('sfp', form.Flag, 'write_protect', _('Write Protection'), wpDesc);
			o.uciconfig = 'sfp_eeprom';
			o.ucisection = 'default';
			o.default = '0';
			o.rmempty = true;
			T(o, K('sfp_eeprom.default.write_protect') + '\n' + a0Apply);
		}

		if (!isPrx300 && !isSaturn) {
			/* W1244 (SFP-A0-SRC; DEVIATIONS §G): sfp_eeprom.default.a0_source — who answers the router at A0h: auto (absent, the
			 * default: the module's EEPROM check at start), chip (the emulated A0h off: a G-010S-P / G-010S-A whose chip the check
			 * misses; sfp_i2c ignores it on a module stick_id knows has no chip) or emulated (ignored on a board known to carry one).
			 * Applied at once: the EEPROM monitor's reload moves the A0h address on Save & Apply (config_onu declares it live; an
			 * older backend without the declaration gets applyText's words). Expert only (ONU_MODE: no simple tab) */
			const srcApply = (eff('sfp_eeprom.default.a0_source') === 'live')
				? _('Applied at once on Save & Apply; the router reads the identity from the new source the next time it reads the module (unplug and re-insert it, or restart the router\'s SFP port).')
				: gpon.applyText(caps, 'sfp_eeprom.default.a0_source');
			o = s.taboption('sfp', form.ListValue, 'a0_source', _('Identity Source'), _('Who gives the router the module\'s identity (EEPROM page A0h).'));
			o.uciconfig = 'sfp_eeprom';
			o.ucisection = 'default';
			o.value('auto', _('Automatic'));
			o.value('chip', _('The module\'s own EEPROM chip'));
			o.value('emulated', _('Emulated'));
			o.default = 'auto';
			o.retain = true;
			o.validate = gpon.vKey('sfp_eeprom.default.a0_source');
			T(o, _('Automatic (the default): when it starts, the module looks for an EEPROM chip of its own. When one answers, the router reads the identity from that chip; otherwise from the emulated EEPROM.\nThe module\'s own EEPROM chip: for a module whose chip the check does not find. The emulated identity is switched off, and the fields above no longer reach the router. A module known to have no chip ignores this choice.\nEmulated: the router always reads the emulated identity. A module known to have its own chip ignores this choice.') + '\n' + srcApply);
		}

		/* TASKS #620: omcid applies both at once on its reload (omci_log_level = omcid_dbg_level_set, the pipe's `dls`; the log
		 * target reopened) — config_onu declares them live. The switch "Custom OMCI Log Level" (mod_omci_log_level) is gone: omcid
		 * never read it (the migration table /usr/libexec/omci-ng/gpon_config_migrate removes it, and a stored level it had
		 * disabled — at an upgrade and after a restore, W927). */
		const liveText = function(key) { return (eff(key) === 'live') ? '\n' + _('Applied at once, without interrupting service.') : ''; };
		o = s.taboption('advanced', form.Flag, 'omci_log_to_console', _('OMCI Log to Console'), _('Send omcid\'s log to the serial console.'));
		if (!isPrx300 && !isSaturn)
			o.depends('asc', '1');
		T(o, ((isPrx300 || isSaturn)
			? _('Sends omcid\'s log to the serial console instead of /tmp/log/omcid_debug.')
			: _('Sends omcid\'s log to the serial console instead of /tmp/log/omcid_debug. Requires the serial console.')) + liveText('gpon.onu.omci_log_to_console'));

		/* omcid's levels (7.5.1, ours the same): 0 MSG … 3 ERR (default) … 4 OFF; 5-7 are refused by omcid (the field offered 1-7 as
		   "1 = errors only … 7 = everything" until 2026-10-15 — inverted, DESIGN_NATIVE_CONFIG F1; the migration table
		   gpon_config_migrate moves a stored 5-7 to 0) */
		o = s.taboption('advanced', form.ListValue, 'omci_log_level', _('OMCI Log Level'), _('0 = everything … 4 = off.'));
		o.value('0', _('0 — everything'));
		o.value('1', _('1 — details'));
		o.value('2', _('2 — warnings and errors'));
		o.value('3', _('3 — errors only (default)'));
		o.value('4', _('4 — off'));
		o.default = '3';
		T(o, _('Verbosity of omcid\'s log: 0 = everything, 3 = errors only (the default), 4 = off. Lower levels fill the log in RAM; use 0-1 only while debugging.') + liveText('gpon.onu.omci_log_level'));

		if (isSaturn) {
			o = s.taboption('advanced', form.ListValue, 'saturn_olt_type', _('OLT Compatibility Mode'),
				_('Hardware driver OLT vendor compatibility profile (CFG_ID_PON_OLT_TYPE).'));
			['ALCL', 'HUAWEI', 'ZTE', 'CORTINA', 'CALIX', 'ADTRAN', 'SUMITOMO'].forEach(function(v) { o.value(v, v); });
			o.default = 'ALCL';

			o = s.taboption('advanced', form.ListValue, 'saturn_gpon_mode', _('GPON ONU Mode'),
				_('0 = Standard G.983/G.988, 1 = ZTE, 2 = CALIX.'));
			o.value('0', _('0 — Standard'));
			o.value('1', _('1 — ZTE'));
			o.value('2', _('2 — CALIX'));
			o.default = '0';
		}

		/* TASKS #620: "Re-register Now" (was "Restart omcid Now"): omcid re-registers in-process with the SAVED settings */
		o = s.taboption('advanced', form.Button, '_omcid_restart', _('Re-register Now'),
			omcidRunning ? _('The module registers with the OLT again: the connection stops until the OLT has set it up again, typically within a minute.') : _('The GPON service is not running; it uses the saved settings when it starts.'));
		o.inputtitle = _('Re-register');
		o.inputstyle = 'apply';
		o.readonly = !omcidRunning;
		o.onclick = function() {
			return gpon.omcidRestartNow();
		};

		/* gpon.onu.failsafe_delay (TASKS #486 P6, K48): omcid.sh sleeps this long before the boot's FIRST omcid only (no
		 * /var/run/omci-ng/omcid.json yet, TASKS #620) — a later start (the monitor's process restart) does not wait; declared
		 * next_boot */
		o = s.taboption('advanced', form.Value, 'failsafe_delay', _('Delay Before Registering'), _('Seconds the module waits at boot before it starts communicating with the OLT. Empty or 0 = no wait.'));
		o.placeholder = '0';
		o.validate = gpon.vKey('gpon.onu.failsafe_delay');
		T(o, K('gpon.onu.failsafe_delay'));

		/* ---------------------------------------------------------------- automatic maintenance */
		/* gpon.onu.vlandebug: the monitor logs each command it runs (its first few runs after start-up), stock2's switch */
		o = s.taboption('maint', form.Flag, 'vlandebug', _('Command Log'), _('Log the commands the settings service and the GPON monitor run, and their failures, to the system log.'));
		T(o, K('gpon.onu.vlandebug'));

		/* W1461 LR2: "Reboot when not registered" and "Restart LAN port when unreachable" are last-resort settings (GPON ›
		 * Connection); the counts and addresses they use stay here, shown whether or not they are switched on */
		o = s.taboption('maint', form.Value, 'totalrebootwait', _('Checks Before Reboot'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.totalrebootwait');
		T(o, K('gpon.onu.totalrebootwait'));

		o = s.taboption('maint', form.Value, 'totalreboottry', _('Reboot Attempts'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.totalreboottry');
		T(o, K('gpon.onu.totalreboottry'));

		o = s.taboption('maint', form.Value, 'total_lct_try', _('LAN Port Restart Attempts'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.total_lct_try');
		T(o, K('gpon.onu.total_lct_try'));

		o = s.taboption('maint', form.Value, 'total_lct_wait', _('Checks Before LAN Port Restart'), _('5-10 recommended.'));
		o.validate = gpon.vKey('gpon.onu.total_lct_wait');
		T(o, K('gpon.onu.total_lct_wait'));

		o = s.taboption('maint', form.Value, 'trackip1', _('Track IP 1'), _('An always-reachable LAN address, e.g. the router.'));
		o.validate = gpon.vKey('gpon.onu.trackip1');
		T(o, K('gpon.onu.trackip1'));

		o = s.taboption('maint', form.Value, 'trackip2', _('Track IP 2'), _('A second always-reachable address.'));
		o.validate = gpon.vKey('gpon.onu.trackip2');
		T(o, K('gpon.onu.trackip2'));

		o = s.taboption('maint', form.Flag, 'disable_sigstatus', _('Fibre Loss Check Off'), _('Switches off the fibre-loss check, and with it "Restore Defaults After 5 Signal Losses".'));
		T(o, K('gpon.onu.disable_sigstatus'));

		/* DECISIONS.md D1; only '1' switches it on */
		o = s.taboption('maint', form.Flag, 'los_restore', _('Restore Defaults After 5 Signal Losses'), _('After 5 fibre losses within the window below, restore the default settings and reboot: the address returns to 192.168.1.10 and the root password is removed. Off by default.'));
		T(o, K('gpon.onu.los_restore'));

		o = s.taboption('maint', form.Value, 'los_restore_window', _('Signal-Loss Window'), _('Seconds, 10-86400; default 600.'));
		o.depends('los_restore', '1');
		o.retain = true;
		o.placeholder = '600';
		o.validate = gpon.vKey('gpon.onu.los_restore_window');
		T(o, K('gpon.onu.los_restore_window'));

		o = s.taboption('maint', form.Flag, 'rebootlog', _('Save Debug Log Before Reboot'), _('Keep a debug log in /root/ across automatic reboots.'));
		T(o, K('gpon.onu.rebootlog'));

		if (!isPrx300) {
			o = s.taboption('maint', form.Flag, 'rebootdirect', _('Reboot Once'), _('Save & Apply reboots the module once, after the delay below (a delay must be set).'));
			T(o, _('A one-shot action: when a delay is set below, Save & Apply reboots the module after that many seconds; without a delay nothing happens. The setting clears itself at the next boot.'));

			o = s.taboption('maint', form.Value, 'rebootwait', _('Reboot Delay'), _('Seconds; 60-300 recommended.'));
			o.depends('rebootdirect', '1');
			o.validate = gpon.vKey('gpon.onu.rebootwait');
			T(o, _('Seconds to wait before the one-shot reboot. 60-300 is recommended.'));
		}

		return m.render();
	}
});
