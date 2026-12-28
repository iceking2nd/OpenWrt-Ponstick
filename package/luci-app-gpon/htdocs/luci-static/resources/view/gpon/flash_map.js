'use strict';
'require view';
'require tools.pp_theme as ppt';
'require ui';
'require fs';
'require rpc';
'require tools.gpon as gpon';
'require tools.pp_saturn as saturn';
'require tools.gpon_svg as gsvg';
'require tools.pp_flash as ppf';
'require tools.pp_slots as pps';
'require tools.pp_slotjob as ppj';

/*
 * GPON › Flash (OURS; TASKS #671, the user 2026-10-28; backend W950 — omci-utils-ng src/flash_map, rpcd luci.gpon flash_*).
 * The page IS the flash map: U-Boot · env · image0 · image1 drawn from the env's own layout (never hard-coded sizes); a click on a part
 * opens its actions under the map. Simple mode has the read-only actions (inspect, check, compare, download — the full backup
 * first); Expert mode adds every write, each confirmed with what it overwrites (TASKS #671's risk classes): start this one, copy
 * the running firmware here (the only "make both slots match" path, memory trial-boot-removed), the erase test, the boot settings'
 * test / repair and the slot sizes (one movable image0 / image1 boundary, the single-slot layout). No "restore a partition": writing the boot settings or the
 * calibration back is a one-way door, and another unit's backup would clone its identity. "Start this one" sets committed_image —
 * permanent; there is no boot-once trial (TASKS #670). The boot settings themselves are edited on GPON › Boot loader.
 * A module with ONE firmware partition (layout.kind 'one_slot': a Zyxel PMG3000-D20B, W1435 Z6) is drawn as the kernel's table
 * has it; its firmware partition has no slot actions and the slot sizes are not offered.
 * The jobs (copy, a layout change) run detached: flash_job_status every 1.5 s until they end; a layout change ends in a restart.
 * Below the map: the SFP EEPROM card (the physical 24C02 chips on the I2C bus: A0h identity, A2h thresholds and calibration).
 * It exists only when a chip answers (eeprom_info: 256 bytes readable from both nodes); Download EEPROM backup is always
 * offered then, Restore (Expert mode, confirmed, with the backup validated, compared with this module and the result read
 * back) writes A0h and A2h bytes 0-95 and needs a restart. No chip = the card says so and offers nothing.
 */

const callMap = rpc.declare({ object: 'luci.gpon', method: 'flash_map' });
const callCopyPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_copy_plan', params: [ 'settings' ] });
const callCopyStart = rpc.declare({ object: 'luci.gpon', method: 'flash_copy_start', params: [ 'confirm', 'settings' ], nobatch: true });
const callLayoutPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_layout_plan', params: [ 'boundary_kib', 'factory', 'single' ] });
const callLayoutStart = rpc.declare({ object: 'luci.gpon', method: 'flash_layout_start',
	params: [ 'boundary_kib', 'factory', 'single', 'confirm' ], nobatch: true });
const callJob = rpc.declare({ object: 'luci.gpon', method: 'flash_job_status' });
const callBackupPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_backup_plan' });
const callEepromInfo = rpc.declare({ object: 'luci.gpon', method: 'eeprom_info' });
const callEepromBackup = rpc.declare({ object: 'luci.gpon', method: 'eeprom_backup' });
const callEepromPlan = rpc.declare({ object: 'luci.gpon', method: 'eeprom_restore_plan', params: [ 'text' ] });
const callEepromRestore = rpc.declare({ object: 'luci.gpon', method: 'eeprom_restore', params: [ 'text', 'confirm' ], nobatch: true });

const OMNG = '/usr/sbin/omng';

function mib(n) {
	if (n == null || isNaN(n))
		return '?';
	if (n < 1048576)
		return _('%d KiB').format(Math.round(n / 1024));
	return _('%s MiB').format((n / 1048576).toFixed(n % 1048576 ? 1 : 0));
}

function P(t, cls) { return E('p', cls ? { 'class': cls } : {}, [ t ]); }

function btn(cls, icon, label, fn, disabledWhy) {
	const b = E('button', { 'class': 'btn gpa-btn ' + cls, 'click': fn }, [ icon ? gpon.icon(icon, 18) : '', label ]);
	if (disabledWhy) {
		b.disabled = true;
		b.setAttribute('title', disabledWhy);
	}
	return b;
}

/* a refusal in words: the flash tools' one table (omci-utils-ng src/common/omng_flash_refuse.h), its page words generated into
 * tools/pp_flash_words.js; a code that table does not have shows the backend's own (English) text */
const refusalText = ppj.refusalText;

/* the first refusal's text for an action (map.refused.<action>), or null = allowed now */
function refusal(map, action) {
	const r = ((map && map.refused) || {})[action];
	return (Array.isArray(r) && r.length) ? refusalText(r[0]) : null;
}

/* a plan / start answer's first refusal in words, or null */
function jobRefusal(job) {
	return (job && Array.isArray(job.refused) && job.refused.length) ? refusalText(job.refused[0]) : null;
}

/* the module has ONE firmware partition (omng flash_map: layout.kind one_slot) */
function isOneSlot(map) {
	return ((map && map.layout) || {}).kind === 'one_slot';
}

function part(map, name) {
	return ((map && map.partitions) || []).filter(function(p) { return p.name === name; })[0] || null;
}

/* TAR-WHOLE BEGIN — is a backup stream whole (W1039, W1034 F8)? `omng flash_map backup` ends EVERY stream (the full backup and a
 * part's) with the members SHA256SUMS then manifest.json, then a tar's end (zero blocks). A read error ends the stream early —
 * cgi-io answered 200 before the body, so the download "succeeds" — and such a file is no backup. tail = the stream's last bytes
 * (a Uint8Array starting on a 512-byte block), total = the stream's length */
function tarWhole(tail, total) {
	const n = tail.length;
	if (total % 512 || n % 512 || n < 1536)
		return false;
	let end = n;                                     /* the end of the last block holding data */
	while (end > 0 && tail.subarray(end - 512, end).every(function(b) { return b === 0; }))
		end -= 512;
	if (n - end < 1024)
		return false;
	const txt = function(o, l) { let t = ''; for (let i = o; i < o + l && tail[i]; i++) t += String.fromCharCode(tail[i]); return t; };
	for (let h = end - 512; h >= 0; h -= 512) {
		if (txt(h, 100) !== 'manifest.json' || txt(h + 257, 5) !== 'ustar')
			continue;
		const size = parseInt(txt(h + 124, 12), 8);
		return size > 0 && h + 512 + Math.ceil(size / 512) * 512 === end;
	}
	return false;
}
/* TAR-WHOLE END */

function saveBlob(blob, name) {
	const url = URL.createObjectURL(blob);
	const a = E('a', { 'href': url, 'download': name, 'style': 'display:none' });
	document.body.appendChild(a);
	a.click();
	a.remove();
	window.setTimeout(function() { URL.revokeObjectURL(url); }, 10000);
}

/* ---------------------------------------------------------------- SFP EEPROM (A0h / A2h) backup and restore */
function eepromErrorText(r) {
	const e = (r && r.error) || 'failed';
	const chip = (r && r.failed_chip) === 'a0' ? 'A0h' : (r && r.failed_chip) === 'a2' ? 'A2h' : '?';
	switch (e) {
	case 'no_chip': return _('No physical EEPROM chip was detected on this module.');
	case 'bad_file': return _('The file is empty or not a text file.');
	case 'too_large': return _('The file is too large to be an EEPROM backup.');
	case 'bad_json': return _('The file is not JSON.');
	case 'bad_schema': return _('This file is not an EEPROM backup made by this firmware.');
	case 'bad_size': return _('The EEPROM image in the file has the wrong size (256 bytes are expected for A0h and A2h).');
	case 'bad_data': return _('The EEPROM image in the file is not valid base64 data.');
	case 'bad_sha256': return _('The EEPROM image in the file does not match its own SHA-256 checksum.');
	case 'bad_a0_id': return _('The A0h image is not an SFP EEPROM (identifier byte is not 0x03).');
	case 'bad_a0_checksum': return _('The A0h checksum is invalid: the backup is damaged.');
	case 'bad_a2_checksum': return _('The A2h checksum is invalid: the backup is damaged.');
	case 'bad_confirm': return _('The confirmation word is missing.');
	case 'tmp_failed': return _('A temporary file could not be created.');
	case 'write_failed': return _('Writing the EEPROM failed (chip %s, rc %s).').format(chip, r.rc != null ? r.rc : '?');
	case 'verify_failed': return _('The data read back from chip %s does not match the backup.').format(chip);
	}
	return _('The module could not do it (%s).').format(e);
}

function eepromIdText(id, empty) {
	if (!id)
		return empty || '?';
	const a = [];
	if (id.vendor) a.push(id.vendor);
	if (id.part_number) a.push(id.part_number);
	if (id.serial) a.push(_('S/N %s').format(id.serial));
	if (id.date_code) a.push(id.date_code);
	if (id.wavelength_nm) a.push(_('%s nm').format(id.wavelength_nm));
	return a.length ? a.join(' · ') : (empty || '?');
}

function eepromFieldText(k) {
	switch (k) {
	case 'vendor': return _('vendor name');
	case 'oui': return _('vendor OUI');
	case 'part_number': return _('part number');
	case 'revision': return _('revision');
	case 'wavelength_nm': return _('wavelength');
	case 'serial': return _('serial number');
	case 'date_code': return _('date code');
	}
	return k;
}

let styled = false;
function injectStyle() {
	if (styled)
		return;
	styled = true;
	document.head.appendChild(E('style', {}, [ [
		'.gfm .gfm-map { width:100%; min-height:120px; margin:.6em 0 }',
		'.gfm .gfm-panel { margin:.4em 0 1em }',
		'.gfm .gfm-tags { display:inline-flex; gap:.4em; margin-left:.6em; vertical-align:middle; flex-wrap:wrap; align-items:center }',
		'.gfm .gfm-tag { display:inline-block; font-size:.72rem; line-height:1.5; font-weight:600; padding:0 .6em; border-radius:calc(var(--fs-radius-base, 12px) * 16 / 12); ' +
			'border:1px solid var(--gpa-c, currentColor) }',
		/* bootstrap draws list items in a grey that fails contrast on white (W952: pp_flash's step lists); the text colour of the
		   card they sit in instead — the rule the U-Boot page carried for the same lists */
		'#view .gfm :is(ul, ol):not(.cbi-tabmenu):not(.cbi-dropdown *):not(.dropdown-menu) > li { color:inherit }',
		'.gfm .gfm-row { display:flex; flex-wrap:wrap; gap:.6em; align-items:center; margin:.6em 0 }',
		'.gfm .gfm-size { display:flex; gap:1em; flex-wrap:wrap; align-items:center; margin:.4em 0 }',
		'.gfm .gfm-size input[type="range"] { flex:1 1 16em; min-width:12em }',
		'.gfm .gfm-sub { opacity:.85 }',
		'.gfm .gfm-tbl { width:100%; border-collapse:collapse; margin:.4em 0 .8em; font-size:13px }',
		'.gfm .gfm-tbl th, .gfm .gfm-tbl td { text-align:left; padding:.35em .6em .35em 0; border-bottom:1px solid var(--border-color-low, rgba(127,127,127,.2)); overflow-wrap:anywhere }',
		'.gfm .gfm-tbl th { font-size:12px; font-weight:600; opacity:.75 }'
	].join('\n') ]));
}

return view.extend({
	load: function() {
		return Promise.all([ L.resolveDefault(callMap(), null), gpon.loadMode(), L.resolveDefault(gpon.callStatus(), null),
			L.resolveDefault(callEepromInfo(), null) ]);
	},

	slotLabel: function(s) {
		return this.isPrx ? (s === 0 ? 'Bank A' : 'Bank B') : ('image' + s);
	},

	/* ---------------------------------------------------------------- the map */
	mapSpec: function() {
		const self = this, m = this.map || {};
		const label = this.isPrx
			? { uboot: 'U-Boot', uboot_env: 'env A+B', calibration: 'cal', image0: 'Bank A', image1: 'Bank B', rootfs_data: 'overlay' }
			: { uboot: 'U-Boot', uboot_env: 'env', image0: 'image0', image1: 'image1' };
		const tip = {
			uboot: _('The boot loader'),
			uboot_env: this.isPrx ? _('The redundant U-Boot environment (ubootconfigA + ubootconfigB)') : _('The boot settings, the calibration and the identity of this module'),
			calibration: _('The factory optical calibration partition'),
			rootfs_data: _('User settings overlay (UBIFS)')
		};
		const parts = ((m.partitions || []).filter(function(p) { return !p.alias_of; })).map(function(p) {
			const slot = /^image[01]$/.test(p.name);
			const lbl = label[p.name] || p.name;
			let sub2 = null, status = null;
			if (slot) {
				sub2 = p.retired ? _('retired: its flash failed a test') : p.running ? _('running') : (p.valid === 1 ? _('valid') : _('not valid'));
				status = p.retired ? 'err' : ((p.running || p.valid === 1) ? 'ok' : 'off');
			}
			else if (p.name === 'rootfs_data' && p.data_bytes != null) {
				sub2 = _('%s used').format(mib(p.data_bytes));
			}
			return {
				id: p.name, label: lbl, offs: p.offset, size: p.size, toggle: false,
				sub: mib(p.size),
				sub2: sub2,
				status: status,
				tip: slot ? _('Firmware %s').format(lbl) : (tip[p.name] || p.name)
			};
		});
		const windows = [];
		(m.partitions || []).forEach(function(p) {
			if (p.running && p.image_span) {
				const lbl = label[p.name] || p.name;
				windows.push({ part: p.name, offs: p.offset, size: p.size, kernel: p.image_span,
					label: _('%s: the firmware uses %s of %s').format(lbl, mib(p.image_span), mib(p.size)), tip: '' });
			}
		});
		return {
			kind: 'flash',
			title: this.isPrx ? _('The 128 MiB SPI-NAND flash') : _('The flash'),
			desc: this.isPrx ? _('SPI-NAND flash: boot loader, redundant environment, calibration, Bank A, Bank B and settings overlay.')
				: _('The 16 MiB flash: boot loader, boot settings and firmware images.'),
			total: m.flash_size || (this.isPrx ? 0x8000000 : 0x1000000), parts: parts, windows: windows, selected: this.sel,
			onpart: function(id) { self.select(id); }
		};
	},

	select: function(id) {
		this.sel = id;
		this.paintPanel();
		if (this.svg)
			this.svg.update(this.mapSpec());
		if (this.panelBox)
			ppt.reveal(this.panelBox, { block: 'nearest', behavior: 'smooth' });
	},

	/* ---------------------------------------------------------------- one part's actions */
	paintPanel: function() {
		if (!this.panelBox)
			return;
		const m = this.map || {}, id = this.sel, p = part(m, id);
		if (!p) {
			ppt.content(this.panelBox, P(_('Select a partition to inspect or back up.'), 'gfm-sub'));
			return;
		}
		const kids = [];
		const dlNames = this.isPrx
			? { uboot: 'U-Boot', uboot_env: 'env', calibration: 'calibration', image0: 'Bank A', image1: 'Bank B' }
			: { uboot: 'U-Boot', uboot_env: 'env' };
		const dl = btn('cbi-button-neutral', 'download', _('Download %s').format(dlNames[id] || id),
			ui.createHandlerFn(this, 'download', id));
		if (id === 'uboot') {
			kids.push(E('h3', {}, [ _('U-Boot Bootloader') ]), this.ft.bootLoader(), E('div', { 'class': 'gfm-row' }, [ dl ]));
		}
		else if (id === 'uboot_env') {
			if (this.isPrx) {
				kids.push(E('h3', {}, [ _('U-Boot Environment (Redundant)') ]),
					P(_('%s at %s (%s + ubootconfigB)').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase(), p.mtd || 'mtd1'), 'gfm-sub'),
					P(_('Redundant U-Boot environment across ubootconfigA and ubootconfigB. Factory optical calibration is stored separately on mtd4.')));
			}
			else {
				kids.push(E('h3', {}, [ _('U-Boot Environment') ]));
				if (this.boot)
					kids.push(E('p', { 'data-boot-settings': this.boot.level }, [ E('strong', {}, [ this.boot.title ]), E('br'), this.boot.text ]));
				kids.push(this.expert ? this.ft.envArea() : P(_('Boot environment containing optical calibration and identity. Back up before making changes.')));
			}
			const row = [ dl ];
			if (this.expert)
				row.push(E('a', { 'class': 'btn gpa-btn cbi-button-neutral', 'href': L.url('admin/gpon/uboot') },
					[ gpon.icon('sliders', 18), _('Edit U-Boot Environment…') ]));
			kids.push(E('div', { 'class': 'gfm-row' }, row));
		}
		else if (id === 'calibration') {
			kids.push(E('h3', {}, [ _('Factory Calibration (mtd4)') ]),
				P(_('%s at %s (%s)').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase(), p.mtd || 'mtd4'), 'gfm-sub'),
				P(_('Read-only factory optical calibration partition. Keep a backup copy.')),
				E('div', { 'class': 'gfm-row' }, [ dl ]));
		}
		else if (id === 'rootfs_data') {
			kids.push(E('h3', {}, [ _('Configuration Overlay (UBIFS)') ]),
				P(_('%s reserved (%s used) on UBI volume %s').format(mib(p.size), mib(p.data_bytes || 0), p.mtd || 'ubi0_3'), 'gfm-sub'),
				P(_('Writable UBIFS overlay storing UCI configuration and installed packages across reboots.')),
				E('div', { 'class': 'gfm-row' }, [
					E('a', { 'class': 'btn gpa-btn cbi-button-neutral', 'href': L.url('admin/system/flash') },
						[ gpon.icon('download', 18), _('Backup / Restore Configuration…') ])
				]));
		}
		else
			kids.push.apply(kids, this.slotPanel(p, dl));
		ppt.content(this.panelBox, E('section', { 'class': 'gpa-card gpa-s-info gfm-panel' }, kids));
	},

	/* a part of a one-slot module other than U-Boot and its settings: what it is, nothing to do but the full backup (which holds
	   it). No slot actions: there is no other slot to copy to, start or test */
	onePanel: function(p) {
		const fw = (p.name === 'linux');
		const tags = (fw && p.running) ? [ E('span', { 'class': 'gfm-tag gpa-s-ok' }, [ _('runs now') ]) ] : [];
		return [ E('h3', {}, [ fw ? _('The firmware') : p.name, E('span', { 'class': 'gfm-tags' }, tags) ]),
			P(_('%s at %s').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase()), 'gfm-sub'),
			fw ? P(_('This module has one firmware slot, so there is nothing to copy, switch or test here. An upgrade rewrites it in place, with no other firmware to fall back to.')) : '',
			P(_('The full backup holds this part.'), 'gfm-sub') ];
	},

	slotPanel: function(p, dl) {
		const m = this.map || {}, s = (p.name === 'image1') ? 1 : 0, other = !p.running;
		const sname = this.isSaturn ? _('Bank %s').format(p.bank) : this.isPrx ? this.slotLabel(s) : p.name;
		/* a RAM boot runs no slot: nothing to write from. A slot listed from the kernel's partitions (from_kernel: the boot
		   loader's layout is not one this page knows, W1238) is shown for reading only: what starting or erasing it does is unknown */
		const writes = this.expert && (m.running === 0 || m.running === 1) && !p.from_kernel;
		const tags = [];
		if (p.running) tags.push(E('span', { 'class': 'gfm-tag gpa-s-ok' }, [ _('Active') ]));
		if (p.committed) tags.push(E('span', { 'class': 'gfm-tag' }, [ _('Next Boot') ]));
		if (p.retired) tags.push(E('span', { 'class': 'gfm-tag gpa-s-err' }, [ _('Retired') ]));
		else if (p.valid !== 1) tags.push(E('span', { 'class': 'gfm-tag gpa-s-warn' }, [ _('Invalid') ]));
		const sub = this.isPrx
			? _('%s reserved (%s + %s)').format(mib(p.size), p.mtd || '?', p.rootfs_dev || '?')
			: _('%s at %s').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase());
		const kids = [ E('h3', {}, [ _('Boot Slot %s').format(sname), E('span', { 'class': 'gfm-tags' }, tags) ]),
			P(sub, 'gfm-sub'),
			this.insp.part(s) ];
		if (p.from_kernel)
			kids.push(P(_('Read from the kernel\'s partition table: the boot loader uses a layout this page does not know, so it offers no changes here.'), 'gfm-sub'));
		if (this.isPrx && writes) {
			const acts = [];
			if (p.valid === 1 && !p.committed && !p.retired && !this.jobRunning)
				acts.push(btn('cbi-button-action', 'refresh', _('Switch Active Partition'), ui.createHandlerFn(this, 'startThis', p)));
			if (acts.length)
				kids.push(E('div', { 'class': 'gfm-row' }, acts));
			if (other)
				kids.push(P(_('Use System › Backup / Flash Firmware (sysupgrade) to flash firmware updates.'), 'gfm-sub'));
		}
		else if (other && writes) {
			const acts = [];
			const s1 = refusal(m, 'start_today'), s2 = refusal(m, 'start_own');
			if (!p.committed && !p.retired && !this.jobRunning)
				acts.push(btn('cbi-button-action', 'refresh', _('Start this firmware…'), ui.createHandlerFn(this, 'startThis'), s1 && s2));
			const why = refusal(m, 'copy');
			acts.push(btn('cbi-button-action', 'copy', _('Copy the running firmware here'), ui.createHandlerFn(this, 'copyHere', p), why));
			kids.push(E('div', { 'class': 'gfm-row' }, acts));
			if (s1 && s2 && !p.retired && s2 !== why)
				kids.push(P(s2, 'gfm-sub'));
			if (why)
				kids.push(P(why, 'gfm-sub'));
		}
		kids.push(this.ft.check(s));
		if (other && writes && !this.isPrx)
			kids.push(gpon.details(_('Test this part of the flash (erases it)'), this.ft.freeSlot()));
		kids.push(E('div', { 'class': 'gfm-row' }, [ dl ]), this.insp.compare());
		return kids;
	},

	prxTables: function() {
		const m = this.map || {}, mtds = m.mtds || [], vols = m.volumes || [], ub = m.ubi || {};
		const hexOff = function(n) { return '0x' + Number(n || 0).toString(16).toUpperCase().padStart(7, '0'); };
		const mtdTbl = E('table', { 'class': 'gfm-tbl' }, [
			E('tr', {}, [ E('th', {}, [ _('Device') ]), E('th', {}, [ _('Name') ]), E('th', {}, [ _('Offset') ]), E('th', {}, [ _('Size') ]), E('th', {}, [ _('Bad blocks') ]) ])
		].concat(mtds.map(function(x) {
			return E('tr', {}, [ E('td', {}, [ E('code', {}, [ x.dev ]) ]), E('td', {}, [ x.name ]),
				E('td', {}, [ E('code', {}, [ hexOff(x.offset) ]) ]), E('td', {}, [ mib(x.size) ]), E('td', {}, [ String(x.bad_blocks || 0) ]) ]);
		})));
		const volTbl = E('table', { 'class': 'gfm-tbl' }, [
			E('tr', {}, [ E('th', {}, [ _('Volume') ]), E('th', {}, [ _('Name') ]), E('th', {}, [ _('Reserved') ]), E('th', {}, [ this.isSaturn ? _('Type') : _('Data') ]), E('th', {}, [ _('LEBs') ]) ])
		].concat(vols.map(function(v) {
			return E('tr', {}, [ E('td', {}, [ E('code', {}, [ v.vol ]) ]), E('td', {}, [ v.name ]),
				E('td', {}, [ mib(v.size) ]), E('td', {}, [ m.platform === 'saturn' ? v.type : mib(v.data_bytes) ]), E('td', {}, [ String(v.reserved_ebs) ]) ]);
		})));
		const ubiInfo = ub.total_eraseblocks
			? P(_('UBI ubi0 (mtd%d): %d LEBs (%d B each), %d free, max erase count %d, bad PEBs %d').format(
				ub.mtd_num != null ? ub.mtd_num : 6, ub.total_eraseblocks, ub.leb_size || 0, ub.avail_eraseblocks || 0, ub.max_ec || 0, ub.bad_peb_count || 0), 'gfm-sub')
			: '';
		return E('div', {}, [ E('h4', {}, [ _('SPI-NAND MTD partitions') ]), mtdTbl, E('h4', {}, [ this.isSaturn ? _('UBI volumes (Userdata)') : _('UBI volumes (system_sw)') ]), ubiInfo, volTbl ]);
	},

	/* ---------------------------------------------------------------- actions */
	startThis: function(p) {
		const self = this;
		if (this.isSaturn || this.isPrx) {
			const sname = this.isSaturn ? _('Bank %s').format(p.bank) : this.slotLabel(p.name === 'image1' ? 1 : 0);
			const targetBank = p.bank || (p.name === 'image1' ? 'B' : 'A');
			return new Promise(function(resolve) {
				gpon.dialog({ title: _('Switch Active Partition to %s?').format(sname), onClose: function() { resolve(); },
					body: P(_('Set U-Boot default boot slot to %s. The active slot remains untouched; takes effect after reboot.').format(sname)),
					actions: [ { label: _('Cancel'), cancel: true }, { label: _('Switch Partition'), cls: 'cbi-button-action important', fn: function(d) {
							d.close();
							resolve(gpon.callSlotSwitch('switch', targetBank).then(function(r) {
								if (!r || r.ok === false) {
									gpon.notify(false, _('Boot slot switch failed: %s').format((r && r.error) || _('unknown error')));
									return self.reload();
								}
								return self.reload().then(function() {
									return gpon.rebootDialog(_('Reboot Now?'), _('%s is set as the next boot slot. Reboot to activate.').format(sname), 'partition');
								});
							}));
						} } ] });
			});
		}
		return ppj.startDialog({ map: this.map }).then(function(gone) { return gone ? gone : self.reload(); });
	},

	copyHere: function(p) {
		const self = this;
		return L.resolveDefault(callCopyPlan(true), null).then(function(r) {
			const job = (r && r.flash_map && r.flash_map.job) || {};
			if (!r || (job.refused && job.refused.length)) {
				gpon.notify(false, jobRefusal(job) || _('The copy cannot start now.'));
				return;
			}
			const box = E('input', { 'type': 'checkbox', 'id': 'gfm-settings', 'checked': 'checked' });
			return new Promise(function(resolve) {
				gpon.dialog({ title: _('Copy the running firmware to %s?').format(p.name), onClose: function() { resolve(); },
					body: [ P(_('Everything in %s is erased.').format(p.name)),
						E('label', { 'class': 'gfm-row', 'for': 'gfm-settings' }, [ box, _('Include the current settings') ]),
						P(_('The module keeps running this firmware; the copy is checked before it is marked valid. About two minutes.'), 'gfm-sub') ],
					actions: [ { label: _('Cancel'), cancel: true }, { label: _('Erase and copy'), cls: 'cbi-button-negative important', fn: function(d) {
						const keep = !!box.checked;
						d.close();
						resolve(callCopyStart('copy', keep).then(function(s) { return self.started(s, _('Copying')); }));
					} } ] });
			});
		});
	},

	download: function(name) {
		const self = this;
		return L.resolveDefault(callBackupPlan(), null).then(function(pl) {
			const all = (name === 'all');
			const base = (pl && pl.filename) ? pl.filename.replace(/\.tar$/, '') : (self.isSaturn ? 'saturn-sfp-flash' : (self.isPrx ? 'prx126-sfp-flash' : 'falcon-sfp-flash'));
			const args = all ? [ 'flash_map', 'backup' ] : [ 'flash_map', 'backup', '--part', name ];
			const wait = gpon.dialog({ title: _('Preparing the download'), body: E('p', { 'class': 'spinning' }, [ _('Reading the flash…') ]) });
			return fs.exec_direct(OMNG, args, 'blob').then(function(blob) {
				const from = Math.max(0, blob.size - 65536);
				return blob.slice(from - from % 512).arrayBuffer().then(function(ab) {
					wait.close();
					if (!tarWhole(new Uint8Array(ab), blob.size)) {
						gpon.notify(false, _('The download ended early, so the file is not a complete backup. Try again.'));
						return;
					}
					saveBlob(blob, all ? base + '.tar' : base + '-' + name + '.tar');
				});
			}).catch(function(e) {
				wait.close();
				gpon.notify(false, _('The download failed: %s').format(e.message || e));
			});
		}).then(function() { if (!self.isSaturn) return self.reload(); });
	},

	/* ---------------------------------------------------------------- SFP EEPROM (A0h / A2h) */
	eepromSection: function() {
		const self = this, e = this.eeprom || {};
		const kids = [ E('h3', {}, [ _('SFP EEPROM (A0h / A2h)') ]) ];
		if (!e.available) {
			kids.push(P(e.error ? _('The EEPROM state could not be read (%s).').format(e.error)
				: _('No physical EEPROM chip was detected on this module: EEPROM backup and restore are not available.'), 'gfm-sub'));
			return E('section', { 'class': 'gpa-card gpa-s-info gfm-panel gfm-eeprom' }, kids);
		}
		const c = e.chips || {}, a0 = c.a0 || {}, a2 = c.a2 || {};
		kids.push(P(_('Physical I2C EEPROM chip: %s (A0h, identity) and %s (A2h, thresholds and calibration), 256 bytes each.')
			.format(a0.addr || '?', a2.addr || '?'), 'gfm-sub'));
		kids.push(P(_('Module identity: %s').format(eepromIdText(e.identity, _('unreadable')))));
		if (!e.valid)
			kids.push(gpon.notice('warn', P(_('The EEPROM data currently on this module fails its checksum: it may be damaged.'))));
		const dl = btn('cbi-button-neutral', 'download', _('Download EEPROM backup'), ui.createHandlerFn(this, 'downloadEeprom'));
		const file = E('input', { 'type': 'file', 'accept': '.json,application/json', 'style': 'display:none' });
		file.addEventListener('change', function() {
			const f = file.files && file.files[0];
			file.value = '';
			if (!f)
				return;
			if (f.size > 16384) {
				gpon.notify(false, eepromErrorText({ error: 'too_large' }));
				return;
			}
			const rd = new FileReader();
			rd.onload = function() { self.eepromPlan(String(rd.result || '')); };
			rd.onerror = function() { gpon.notify(false, _('The file could not be read.')); };
			rd.readAsText(f);
		});
		const row = [ dl, file ];
		if (this.expert)
			row.push(btn('cbi-button-negative', 'upload', _('Restore EEPROM from backup…'), function() { file.click(); }));
		kids.push(E('div', { 'class': 'gfm-row' }, row));
		if (this.expert)
			kids.push(gpon.notice('warn', P(e.a2_protected
				? _('Restoring the EEPROM writes only changed bytes in the SFF-8472 identity area (A0h bytes 0–95). A0h bytes 96–255 and A2h are never modified so the transceiver\'s internal optical calibration is preserved.')
				: _('Restoring the EEPROM writes only changed bytes in the SFF-8472 identity area (A0h bytes 0–95) and A2h bytes 0–95. Wrong data or another module\'s backup can stop the optical link and the line. Only restore a backup made on this module.'))));
		else
			kids.push(P(_('Restoring is an Expert-mode action: switch to Expert mode to restore an EEPROM backup.'), 'gfm-sub'));
		return E('section', { 'class': 'gpa-card gpa-s-info gfm-panel gfm-eeprom' }, kids);
	},

	downloadEeprom: function() {
		const wait = gpon.dialog({ title: _('Preparing the download'), body: E('p', { 'class': 'spinning' }, [ _('Reading the EEPROM…') ]) });
		return L.resolveDefault(callEepromBackup(), { error: 'rpc' }).then(function(r) {
			wait.close();
			if (!r || r.ok !== true || !r.backup) {
				gpon.notify(false, eepromErrorText(r));
				return;
			}
			const name = r.filename || 'eeprom-backup.json';
			gpon.saveFile(name, JSON.stringify(r.backup, null, 2) + '\n', 'application/json');
			gpon.notify(true, _('EEPROM backup downloaded: %s').format(name));
		});
	},

	eepromPlan: function(text) {
		const self = this;
		return L.resolveDefault(callEepromPlan(text), { error: 'rpc' }).then(function(r) {
			if (!r || r.ok !== true) {
				gpon.dialog({ title: _('Restore SFP EEPROM from backup'), body: [ gpon.notice('err', P(eepromErrorText(r))) ],
					actions: [ { label: _('Close'), cancel: true } ] });
				return;
			}
			const p = r.plan || {}, kids = [];
			const li = function(t) { return E('li', { 'style': 'color:inherit' }, [ t ]); };
			kids.push(P(_('Backup identity: %s').format(eepromIdText(p.identity))));
			kids.push(P(_('This module: %s').format(p.current_identity ? eepromIdText(p.current_identity)
				: _('identity unreadable (the current EEPROM fails its checksum)'))));
			if (p.created)
				kids.push(P(_('The backup was made at %s.').format(p.created), 'gfm-sub'));
			if (p.foreign)
				kids.push(gpon.notice('err', [
					E('p', {}, [ E('strong', {}, [ _('This backup belongs to another module.') ]), ' ',
						_('Its identity differs from this module in: %s.').format((p.diff_fields || []).map(eepromFieldText).join(', ')) ]),
					P(_('Restoring it would copy that module\'s identity and optical calibration onto this module. Only continue if you are certain this is the right file.'))
				]));
			if (!p.current_valid)
				kids.push(gpon.notice('warn', P(_('The EEPROM currently on this module fails its checksum; its identity cannot be compared with the backup.'))));
			if (p.same)
				kids.push(gpon.notice('info', P(_('The backup is identical to the EEPROM on this module: there is nothing to write.'))));
			else
				kids.push(E('ul', {}, [
					li(_('A0h bytes 0–95 (SFF-8472 identity): %s').format(p.same_a0 ? _('unchanged')
						: _('%d changed byte(s) will be written').format(p.a0_diff_bytes || 0))),
					li(_('A0h bytes 96–255 (vendor-private / transceiver area) are never written.')),
					li(p.a2_protected
						? _('A2h (DDMI thresholds and internal optical calibration): protected, will not be written.')
						: _('A2h bytes 0–95 (thresholds and calibration): %s').format(p.same_a2 ? _('unchanged')
							: _('%d changed byte(s) will be written').format(p.a2_diff_bytes || 0))),
					li(_('A2h bytes 96–255 are live diagnostics written by the hardware and are not restored.'))
				]));
			kids.push(gpon.notice('warn', [
				E('p', {}, [ E('strong', {}, [ _('Risks of writing the EEPROM') ]) ]),
				E('ul', {}, [
					li(_('Wrong or damaged data can stop the optical link: the module may not register with the OLT.')),
					li(_('Never restore another module\'s backup: it clones that module\'s identity and optical calibration.')),
					li(_('The module writes only the changed bytes, reads them back and checks them. If the check fails, it tries to write the previous bytes back.')),
					li(_('Do not cut power while writing. Re-lock EEPROM write protection or power-cycle the module afterwards so the restored identity takes effect.')),
					li(_('If you have not backed up this module\'s EEPROM yet, cancel and use "Download EEPROM backup" first.'))
				])
			]));
			const ack = E('input', { 'type': 'checkbox', 'id': 'gfm-eeprom-ack' });
			kids.push(E('label', { 'for': 'gfm-eeprom-ack', 'style': 'display:inline-flex; gap:.5em; align-items:flex-start; margin-top:.6em' },
				[ ack, _('I understand the risk and want to write this backup to the EEPROM') ]));
			const dlg = gpon.dialog({ title: _('Restore SFP EEPROM from backup?'), body: kids,
				actions: [ { label: _('Cancel'), cancel: true },
					{ label: _('Restore EEPROM'), cls: 'cbi-button-negative important', disabled: true, fn: function(d) { d.close(); self.startEepromRestore(text); } } ] });
			const btns = dlg.node ? dlg.node.querySelectorAll('.gpa-dlg-actions button') : [];
			const go = btns.length ? btns[btns.length - 1] : null;
			ack.addEventListener('change', function() { if (go) go.disabled = !ack.checked || !!p.same; });
		});
	},

	startEepromRestore: function(text) {
		const self = this;
		const wait = gpon.dialog({ title: _('Writing the EEPROM…'), body: E('p', { 'class': 'spinning' }, [ _('Writing and verifying the EEPROM…') ]) });
		return L.resolveDefault(callEepromRestore(text, 'eeprom-restore'), { error: 'rpc' }).then(function(r) {
			wait.close();
			if (r && r.ok === true && r.result === 'ok') {
				gpon.notify(true, _('The EEPROM was written and verified.'));
				return self.refreshEeprom().then(function() {
					return gpon.rebootDialog(_('Restart to use the restored EEPROM'), _('The restored EEPROM is used after the module restarts.'), 'calibration');
				});
			}
			const kids = [ gpon.notice('err', P(eepromErrorText(r))) ];
			if (r && r.rollback && r.rollback.attempted)
				kids.push(gpon.notice(r.rollback.ok ? 'warn' : 'err', P(r.rollback.ok
					? _('The previous EEPROM data was written back and verified.')
					: _('The previous EEPROM data could not be written back. Restore a backup before restarting the module.'))));
			gpon.dialog({ title: _('EEPROM restore failed'), body: kids, actions: [ { label: _('Close'), cancel: true } ] });
			return self.refreshEeprom();
		});
	},

	refreshEeprom: function() {
		return L.resolveDefault(callEepromInfo(), null).then(L.bind(function(r) {
			if (r && r.available !== undefined)
				this.eeprom = r;
			if (this.eepromBox)
				ppt.content(this.eepromBox, this.eepromSection());
		}, this));
	},

	/* ---------------------------------------------------------------- the slot sizes (Expert mode) */
	layoutBox: function() {
		const self = this, m = this.map || {}, lay = m.layout || {}, fit = m.fit || {};
		if (lay.kind === 'unsupported' || lay.kind === 'unknown')
			return P(_('This module\'s boot loader uses another layout; its sizes cannot be changed here.') + (lay.why ? ' (' + lay.why + ')' : ''));
		/* pending = a shrink's marker; table_matches false on a flash boot = a grow / single written, the kernel still on the old table */
		if (lay.pending || (lay.table_matches === false && !m.ram_boot && (m.running === 0 || m.running === 1)))
			return gpon.notice('warn', P(_('A change of the slot sizes is waiting for a restart.')));
		const kids = [];
		if (lay.kind === 'single') {
			kids.push(P(_('One slot: image0 uses the whole flash.')));
			const why = refusal(m, 'factory');
			kids.push(E('div', { 'class': 'gfm-row' }, [ btn('cbi-button-action', 'undo', _('Back to two slots'),
				ui.createHandlerFn(this, 'layoutChange', { factory: true }), why) ]));
			if (why) kids.push(P(why, 'gfm-sub'));
			return E('div', {}, kids);
		}
		const lo = +fit.boundary_min || 0, hi = +fit.boundary_max || 0, cur = +lay.boundary || 0x800000, base = 0xC0000;
		const out = E('span', {});
		const show = function(b) {
			ppt.content(out, _('image0 %s · image1 %s').format(mib(b - base), mib((m.flash_size || 0x1000000) - b)));
		};
		const why = refusal(m, 'boundary');
		if (!(hi > lo))
			return P(why || _('The sizes cannot be changed now.'), 'gfm-sub');
		/* "Use these sizes" only after the slider was moved (W1034 F8): with the current boundary outside [lo, hi] the browser clamps
		   the slider's value, which the label (the current sizes) does not show — a click would submit a boundary nobody picked */
		const range = E('input', { 'type': 'range', 'min': String(lo), 'max': String(hi), 'step': '65536', 'value': String(cur),
			'aria-label': _('Size of image0'), 'input': function() { show(+range.value); if (!why) apply.disabled = false; } });
		if (why)
			range.disabled = true;
		show(cur);
		kids.push(E('div', { 'class': 'gfm-size' }, [ range, out ]));
		const apply = btn('cbi-button-action', 'check', _('Use these sizes'), function() {
			return self.layoutChange({ boundary_kib: Math.round(+range.value / 1024) });
		}, why);
		apply.disabled = true;
		const fwhy = refusal(m, 'factory'), swhy = refusal(m, 'single');
		kids.push(E('div', { 'class': 'gfm-row' }, [ apply,
			btn('cbi-button-neutral', 'undo', _('Factory sizes'), ui.createHandlerFn(this, 'layoutChange', { factory: true }),
				lay.factory ? _('The sizes are the factory ones.') : fwhy),
			btn('cbi-button-neutral', 'stick', _('One slot'), ui.createHandlerFn(this, 'layoutChange', { single: true }), swhy) ]));
		if (why) kids.push(P(why, 'gfm-sub'));
		return E('div', {}, kids);
	},

	layoutChange: function(arg) {
		const self = this;
		const a = { boundary_kib: arg.boundary_kib, factory: arg.factory ? true : undefined, single: arg.single ? true : undefined };
		return L.resolveDefault(callLayoutPlan(a.boundary_kib, a.factory, a.single), null).then(function(r) {
			const job = (r && r.flash_map && r.flash_map.job) || {};
			if (!r || (job.refused && job.refused.length)) {
				gpon.notify(false, jobRefusal(job) || _('The sizes cannot be changed now.'));
				return;
			}
			const text = (job.op === 'single')
				? _('image0 takes the whole flash and the other firmware is erased. With one firmware there is no other to start if an upgrade fails.')
				: (job.op === 'shrink')
				? _('image0 gets smaller and the firmware in image1 is erased; copy a firmware into it afterwards. The settings are kept. The module restarts twice.')
				: _('image1 gets smaller and its firmware is erased; copy a firmware into it afterwards. The module restarts once.');
			return new Promise(function(resolve) {
				gpon.dialog({ title: _('Change the slot sizes?'), body: P(text), onClose: function() { resolve(); },
					actions: [ { label: _('Cancel'), cancel: true }, { label: _('Change and restart'), cls: 'cbi-button-negative important', fn: function(d) {
						d.close();
						resolve(callLayoutStart(a.boundary_kib, a.factory, a.single, 'layout').then(function(s) {
							return self.started(s, _('Changing the slot sizes'));
						}));
					} } ] });
			});
		});
	},

	/* ---------------------------------------------------------------- a running job */
	started: function(s, what) {
		const job = (s && s.flash_map && s.flash_map.job) || {};
		if (!s || s.error || (job.refused && job.refused.length) || job.state !== 'running') {
			gpon.notify(false, jobRefusal(job) || job.error || _('The job did not start.'));
			return this.reload();
		}
		this.jobWhat = what;
		this.jobRunning = true;
		this.paintPanel();
		return this.watch();
	},

	watch: function() {
		const self = this;
		return ppj.watch(function(state, job) { self.paintJob(state, job); }).then(function(e) {
			self.jobRunning = false;
			if (e.job && e.job.state === 'restarting')
				return ppj.restarting();
			if (e.job && e.job.state === 'restart_needed')
				return self.reload().then(function() {
					return gpon.rebootDialog(_('Restart to use the new sizes'), _('The new slot sizes take effect after a restart.'), 'partition');
				});
			return self.reload();
		});
	},

	paintJob: function(state, job) {
		if (!this.jobBox)
			return;
		if (state === 'none' || !job || !job.verb || job.mode === 'plan') {
			ppt.content(this.jobBox, '');
			return;
		}
		let kind = 'info', title = this.jobWhat || (job.verb === 'upgrade' ? _('Writing the new firmware') : _('Flash job'));
		if (state === 'running' || job.state === 'restarting')
			title += ' — ' + ppj.phaseText(job.phase);
		else if (job.state === 'done' || job.state === 'restart_needed') { kind = 'ok'; title += ' — ' + _('done'); }
		else { kind = 'err'; title += ' — ' + ppj.jobError(job); }
		ppt.content(this.jobBox, gpon.notice(kind, [ E('strong', {}, [ title ]), state === 'running' ? ppj.bar(job) : '' ]));
	},

	/* the last restart into the other slot that did not happen, and why */
	lastStart: function() {
		const l = (this.map || {}).last_start;
		return l ? gpon.notice('warn', P(_('image%d was not started at the last restart: %s').format(l.target, l.error || _('unknown error')))) : '';
	},

	satContent: function() {
		const self = this;
		return saturn.flash(this.map, function(name, label) {
			return btn('cbi-button-action', 'download', label, ui.createHandlerFn(self, 'download', name));
		}, gpon.details(_('SPI-NAND partitions and UBI volumes'), this.prxTables()),
			gpon.details(_('Flash chip health'), this.ft.health()), this.expert ? function(p) {
				return btn('cbi-button-action', 'refresh', _('Start this one from now on'), ui.createHandlerFn(self, 'startThis', p));
			} : null);
	},

	reload: function() {
		return L.resolveDefault(callMap(), null).then(L.bind(function(r) {
			this.map = (r && r.flash_map && r.flash_map.map) || this.map;
			if (this.isSaturn) {
				ppt.content(this.satNode, this.satContent());
				return;
			}
			if (this.svg)
				this.svg.update(this.mapSpec());
			this.paintPanel();
			if (this.layoutNode)
				ppt.content(this.layoutNode, this.layoutBox());
		}, this));
	},

	/* ---------------------------------------------------------------- page */
	render: function(data) {
		gpon.injectStyle();
		gpon.injectAssistStyle();
		injectStyle();
		const r = data[0], self = this;
		this.expert = !!data[1];
		this.map = (r && r.flash_map && r.flash_map.map) || null;
		const m = this.map || {};
		this.isSaturn = (m.platform === 'saturn');
		this.isPrx = (m.platform === 'prx300');
		this.eeprom = data[3] || { available: false, error: 'rpc' };
		const running = (m.running === 0 || m.running === 1) ? m.running : null;
		this.insp = pps.inspector({ slotText: function(s) { return self.slotLabel(s); } });
		this.ft = ppf.tools({ running: running, isPrx: this.isPrx || this.isSaturn, slotText: function(s) { return self.slotLabel(s); },
			onAttention: function(a) { self.select(a === 'env' ? 'uboot_env' : a); } });
		if (this.isSaturn) {
			this.satNode = E('div', { 'class': 'cbi-map gfm' }, [ this.satContent() ]);
			return this.satNode;
		}
		const other = (part(m, 'image1') && !part(m, 'image1').alias_of) ? ((running === 0) ? 'image1' : 'image0') : 'image0';
		this.boot = gpon.bootSettings((data[2] || {}).boot_settings);
		this.sel = (!this.isPrx && this.boot && part(m, 'uboot_env')) ? 'uboot_env' : (running == null) ? null : other;
		if (this.expert && this.map && !this.isPrx)
			this.ft.envArea();

		if (!this.map)
			return E('div', { 'class': 'cbi-map gfm' }, [ E('h2', {}, [ _('Flash & Partitions') ]),
				gpon.notice('err', P(_('Failed to read flash layout: %s').format((r && r.error) || _('unknown error')))) ]);

		const mapBox = E('div', { 'class': 'gfm-map' });
		this.panelBox = E('div', {});
		this.jobBox = E('div', {});
		this.eepromBox = E('div', {}, [ this.eepromSection() ]);
		this.layoutNode = this.isPrx ? null : E('div', {}, [ this.layoutBox() ]);
		this.paintPanel();
		const descr = this.isPrx
			? _('128 MiB SPI-NAND flash layout: U-Boot, redundant environment, factory calibration, dual-bank firmware (Bank A / B), and UBIFS overlay.')
			: _('Flash partition layout: bootloader, environment, and firmware slots. Select a partition to inspect or back up.');
		const tip = this.isPrx
			? _('Archive of critical SPI-NAND partitions (env A/B, calibration, U-Boot, GPHY firmware) with SHA-256 manifest. Download Bank A/B separately below.')
			: _('Full flash image including bootloader environment, factory calibration, and firmware slots.');
		const page = E('div', { 'class': 'cbi-map gfm' }, [
			E('h2', {}, [ _('Flash & Partitions') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ descr ]),
			gpon.notice('shield', [
				E('div', { 'class': 'gfm-row' }, [
					btn('cbi-button-action important', 'download', _('Download Full Backup'), ui.createHandlerFn(this, 'download', 'all')),
					gpon.tipBadge(tip)
				])
			], { icon: 'shield' }),
			this.lastStart(),
			this.jobBox,
			mapBox,
			this.panelBox,
			this.eepromBox,
			this.isPrx ? gpon.details(_('SPI-NAND partitions and UBI volumes'), this.prxTables())
				: (this.expert ? gpon.details(_('Slot sizes'), this.layoutNode) : ''),
			gpon.details(_('Flash chip health'), this.ft.health())
		]);
		this.svg = gsvg.mount(mapBox, this.mapSpec());
		/* a job still running when the page opens (another tab, a reload) */
		if (!this.isPrx)
			L.resolveDefault(callJob(), null).then(function(j) {
				if (j && j.state === 'running') { self.jobWhat = null; self.jobRunning = true; self.paintPanel(); self.watch(); }
			});
		return page;
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
