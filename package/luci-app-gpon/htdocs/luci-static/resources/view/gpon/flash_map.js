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
'require tools.pp_flash_words as ppfw';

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
 */

const callMap = rpc.declare({ object: 'luci.gpon', method: 'flash_map' });
const callCopyPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_copy_plan', params: [ 'settings' ] });
const callCopyStart = rpc.declare({ object: 'luci.gpon', method: 'flash_copy_start', params: [ 'confirm', 'settings' ], nobatch: true });
const callLayoutPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_layout_plan', params: [ 'boundary_kib', 'factory', 'single' ] });
const callLayoutStart = rpc.declare({ object: 'luci.gpon', method: 'flash_layout_start',
	params: [ 'boundary_kib', 'factory', 'single', 'confirm' ], nobatch: true });
const callJob = rpc.declare({ object: 'luci.gpon', method: 'flash_job_status' });
const callBackupPlan = rpc.declare({ object: 'luci.gpon', method: 'flash_backup_plan' });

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
function refusalText(r) {
	return ppfw.text(r && r.code, r && r.text);
}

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
		'.gfm .gfm-bar { height:10px; border-radius:calc(var(--fs-radius-base, 12px) * 5 / 12); background:var(--background-color-low, rgba(127,127,127,.18)); overflow:hidden; margin:.5em 0 }',
		'.gfm .gfm-bar > span { display:block; height:100%; background:var(--primary-color-high, #1976d2) }',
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
		return Promise.all([ L.resolveDefault(callMap(), null), gpon.loadMode() ]);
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
			ppt.content(this.panelBox, P(_('Select a part of the flash to see what you can do with it.'), 'gfm-sub'));
			return;
		}
		const kids = [];
		const dlNames = this.isPrx
			? { uboot: 'U-Boot', uboot_env: 'env', calibration: 'calibration', image0: 'Bank A', image1: 'Bank B' }
			: { uboot: 'U-Boot', uboot_env: 'env' };
		const dl = btn('cbi-button-neutral', 'download', _('Download %s').format(dlNames[id] || id),
			ui.createHandlerFn(this, 'download', id));
		if (id === 'uboot') {
			kids.push(E('h3', {}, [ _('U-Boot — the boot loader') ]), this.ft.bootLoader(), E('div', { 'class': 'gfm-row' }, [ dl ]));
		}
		else if (id === 'uboot_env') {
			if (this.isPrx) {
				kids.push(E('h3', {}, [ _('env — redundant U-Boot environment') ]),
					P(_('%s at %s (%s + ubootconfigB)').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase(), p.mtd || 'mtd1'), 'gfm-sub'),
					P(_('Redundant U-Boot boot settings stored across ubootconfigA and ubootconfigB. Factory optical calibration lives separately on mtd4.')));
			}
			else {
				kids.push(E('h3', {}, [ _('env — the boot settings') ]),
					this.expert ? this.ft.envArea() : P(_('The boot settings, this module\'s optical calibration and its identity. Download a copy and keep it.')));
			}
			const row = [ dl ];
			if (this.expert)
				row.push(E('a', { 'class': 'btn gpa-btn cbi-button-neutral', 'href': L.url('admin/gpon/uboot') },
					[ gpon.icon('sliders', 18), _('Edit boot settings…') ]));
			kids.push(E('div', { 'class': 'gfm-row' }, row));
		}
		else if (id === 'calibration') {
			kids.push(E('h3', {}, [ _('calibration — factory calibration partition') ]),
				P(_('%s at %s (%s)').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase(), p.mtd || 'mtd4'), 'gfm-sub'),
				P(_('Read-only factory calibration partition. This firmware never modifies it; download and keep a backup copy safe.')),
				E('div', { 'class': 'gfm-row' }, [ dl ]));
		}
		else if (id === 'rootfs_data') {
			kids.push(E('h3', {}, [ _('rootfs_data — settings overlay (UBIFS)') ]),
				P(_('%s reserved (%s used) on UBI volume %s').format(mib(p.size), mib(p.data_bytes || 0), p.mtd || 'ubi0_3'), 'gfm-sub'),
				P(_('Writable overlay storing configuration changes and installed packages across boots and sysupgrade.')),
				E('div', { 'class': 'gfm-row' }, [
					E('a', { 'class': 'btn gpa-btn cbi-button-neutral', 'href': L.url('admin/system/flash') },
						[ gpon.icon('download', 18), _('Backup / Restore settings…') ])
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
		if (p.running) tags.push(E('span', { 'class': 'gfm-tag gpa-s-ok' }, [ _('runs now') ]));
		if (p.committed) tags.push(E('span', { 'class': 'gfm-tag' }, [ _('starts at boot') ]));
		if (p.retired) tags.push(E('span', { 'class': 'gfm-tag gpa-s-err' }, [ _('retired') ]));
		else if (p.valid !== 1) tags.push(E('span', { 'class': 'gfm-tag gpa-s-warn' }, [ _('not valid') ]));
		const sub = this.isPrx
			? _('%s reserved (%s + %s)').format(mib(p.size), p.mtd || '?', p.rootfs_dev || '?')
			: _('%s at %s').format(mib(p.size), '0x' + Number(p.offset).toString(16).toUpperCase());
		const kids = [ E('h3', {}, [ _('Firmware %s').format(sname), E('span', { 'class': 'gfm-tags' }, tags) ]),
			P(sub, 'gfm-sub'),
			this.insp.part(s) ];
		if (p.from_kernel)
			kids.push(P(_('Read from the kernel\'s partition table: the boot loader uses a layout this page does not know, so it offers no changes here.'), 'gfm-sub'));
		if (other && writes) {
			const acts = [];
			/* not while a copy or a layout change runs (W1034 F5: the panel is the one drawn before the job — a copy's target
			   reads valid until the job's first step; config_onu switch refuses then too) */
			if (p.valid === 1 && !p.committed && !p.retired && !this.jobRunning)
				acts.push(btn('cbi-button-action', 'refresh', _('Start this one from now on'), ui.createHandlerFn(this, 'startThis', p)));
			if (!this.isPrx) {
				const why = refusal(m, 'copy');
				acts.push(btn('cbi-button-action', 'copy', _('Copy the running firmware here'), ui.createHandlerFn(this, 'copyHere', p), why));
				if (acts.length)
					kids.push(E('div', { 'class': 'gfm-row' }, acts));
				if (why)
					kids.push(P(why, 'gfm-sub'));
			}
			else {
				if (acts.length)
					kids.push(E('div', { 'class': 'gfm-row' }, acts));
				kids.push(P(_('Firmware updates on PRX126 are performed through System › Backup / Flash Firmware (sysupgrade).'), 'gfm-sub'));
			}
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
		const sname = this.isSaturn ? _('Bank %s').format(p.bank) : this.isPrx ? this.slotLabel(p.name === 'image1' ? 1 : 0) : p.name;
		return new Promise(function(resolve) {
			gpon.dialog({ title: _('Start %s from now on?').format(sname), onClose: function() { resolve(); },
				body: P(_('The module starts this firmware at every boot from now on. The running firmware stays in its slot.')),
				actions: [ { label: _('Cancel'), cancel: true }, { label: _('Start this one'), cls: 'cbi-button-action important', fn: function(d) {
						d.close();
						resolve(gpon.callSlotSwitch('switch').then(function(r) {
							if (!r || r.ok === false) {
								gpon.notify(false, _('The change was not made: %s').format((r && r.error) || _('unknown error')));
								return self.reload();
							}
							return self.reload().then(function() {
								return gpon.rebootDialog(_('Restart now?'), _('The module starts %s at the next boot.').format(sname), 'partition');
							});
						}));
					} } ] });
		});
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
		return L.resolveDefault(callJob(), null).then(function(r) {
			const doc = (r && r.doc && r.doc.flash_map && r.doc.flash_map.job) || (r && r.doc && r.doc.job) || {};
			self.paintJob(r ? r.state : 'none', doc);
			if (r && r.state === 'running')
				return new Promise(function(res) { window.setTimeout(res, 1500); }).then(L.bind(self.watch, self));
			self.jobRunning = false;
			if (doc.state === 'restart_needed')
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
		const pr = job.progress || {}, pct = (pr.total > 0) ? Math.round(100 * pr.done / pr.total) : null;
		const phase = { invalidate: _('marking the slot not valid'), erase: _('erasing'), copy: _('copying'), settings: _('adding the settings'),
			verify: _('checking the copy'), validate: _('marking the slot valid'), marker: _('saving the settings'), layout: _('writing the new sizes'),
			done: _('done') }[job.phase] || job.phase || '';
		let kind = 'info', title = this.jobWhat || _('Flash job');
		if (state === 'running')
			title += ' — ' + phase;
		else if (job.state === 'done' || job.state === 'restart_needed') { kind = 'ok'; title += ' — ' + _('done'); }
		else { kind = 'err'; title += ' — ' + (job.error || _('it did not finish')); }
		ppt.content(this.jobBox, gpon.notice(kind, [
			E('strong', {}, [ title ]),
			(state === 'running' && pct != null) ? E('div', { 'class': 'gfm-bar' }, [ E('span', { 'style': 'width:' + pct + '%' }) ]) : ''
		]));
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
		const running = (m.running === 0 || m.running === 1) ? m.running : null;
		this.insp = pps.inspector({ slotText: function(s) { return self.slotLabel(s); } });
		this.ft = ppf.tools({ running: running, isPrx: this.isPrx || this.isSaturn, slotText: function(s) { return self.slotLabel(s); },
			onAttention: function(a) { self.select(a === 'env' ? 'uboot_env' : a); } });
		if (this.isSaturn) {
			this.satNode = E('div', { 'class': 'cbi-map gfm' }, [ this.satContent() ]);
			return this.satNode;
		}
		const other = (part(m, 'image1') && !part(m, 'image1').alias_of) ? ((running === 0) ? 'image1' : 'image0') : 'image0';
		this.sel = (running == null) ? null : other;
		/* the boot settings area is read at once (Expert mode, where its panel has the area), so onAttention above can select env
		   when it needs attention (a damaged copy, a run or its result, the backup steps started) — W952: built only on a click,
		   the area never asked before the user had already opened it */
		if (this.expert && this.map && !this.isPrx)
			this.ft.envArea();

		if (!this.map)
			return E('div', { 'class': 'cbi-map gfm' }, [ E('h2', {}, [ _('Flash') ]),
				gpon.notice('err', P(_('The flash map could not be read: %s').format((r && r.error) || _('unknown error')))) ]);

		const mapBox = E('div', { 'class': 'gfm-map' });
		this.panelBox = E('div', {});
		this.jobBox = E('div', {});
		this.layoutNode = this.isPrx ? null : E('div', {}, [ this.layoutBox() ]);
		this.paintPanel();
		const descr = this.isPrx
			? _('The module\'s 128 MiB SPI-NAND flash: U-Boot, redundant environment, factory calibration, dual-bank firmware (Bank A / Bank B) and UBIFS overlay. Select a part to inspect, check or back up.')
			: _('The module\'s flash: the boot loader, its settings and the firmware images. Select a part to see what you can do with it.');
		const tip = this.isPrx
			? _('One archive with the critical SPI-NAND partitions (env A+B, calibration, U-Boot, GPHY firmware, plus SHA256SUMS and manifest.json). Select Bank A or Bank B below to download each firmware bank.')
			: _('One file with every part of the flash. The boot settings come first: they hold this module\'s optical calibration and identity, which exist nowhere else.');
		const page = E('div', { 'class': 'cbi-map gfm' }, [
			E('h2', {}, [ _('Flash') ]),
			E('div', { 'class': 'cbi-map-descr' }, [ descr ]),
			gpon.notice('shield', [
				E('div', { 'class': 'gfm-row' }, [
					btn('cbi-button-action important', 'download', _('Download a full backup'), ui.createHandlerFn(this, 'download', 'all')),
					gpon.tipBadge(tip)
				])
			], { icon: 'shield' }),
			this.jobBox,
			mapBox,
			this.panelBox,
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
