'use strict';
'require view';
'require rpc';
'require fs';
'require ui';
'require tools.pp_theme as ppt';
'require tools.gpon as gpon';
'require tools.pp_saturn as saturn';
'require tools.pp_slotjob as ppj';

/*
 * System → Backup / Flash Firmware, Peter-Pon's (TASKS #637 / #639; design port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md
 * §6.1 and §6.5). LuCI's own view (luci-mod-system view/system/flash.js) reused, not copied: every button, text and flow of it stays
 * (D39), and exactly two of its steps are ours. How it is reused: `L.require` CONSTRUCTS the class a module returns, and a view's
 * constructor loads and renders itself into the page — so stockView() loads LuCI's module once with LuCI.view's constructor
 * silenced for that one construction, and this view takes every method of it but the ones below (its closures — mapdata,
 * isReadonlyView — come along). Ours:
 *   · "Perform reset" asks `luci.gpon unit_env_reset_plan` what a reset to defaults does on THIS module and shows it in one dialog:
 *     what is erased, what stays (the laser calibration, the MAC address, the boot and console settings), the GPON serial afterwards,
 *     the address it comes back on, and (the user's answer Q3) an offer to erase the other flash image. Confirm = `unit_env_reset`:
 *     the module restarts by itself (omng's own reboot; LuCI's reboot is NOT called), and the page waits for the planned address.
 *     LuCI's `firstboot -r -y` would erase the settings but leave the GPON identity and the boot loader settings as they were.
 *   · "Restore backup" keeps LuCI's upload and file list, and adds what the restore will do with this archive
 *     (`unit_env_restore_plan`): this module's own backup (everything back, the address and console included) or another module's
 *     (its settings and GPON identity; this module keeps its own calibration and MAC address — Q4: no collision notice). A backup
 *     the restore would refuse cannot be confirmed.
 * Above LuCI's form: a reset that is pending or could not finish (with "Cancel the reset"), the last restore's report, and one
 * line pointing at GPON › Flash (the full backup, the images, which one starts — TASKS #671).
 * menu.d `luci-peterpon-flash.json` points admin/system/flash here (it sorts after luci-mod-system.json, so it wins the merge).
 * ⚠ LIMITATIONS: LuCI's render is called as is, so a change of its button names or of `handleRestore`'s flow upstream must be
 *   carried here (luci_local_render's flash page renders it on every bless); the restore report is the LAST one, kept until the
 *   next restore — the page shows its file time, not who made it; the reset dialog's address is the reset's own constant.
 */

const callResetPlan = rpc.declare({ object: 'luci.gpon', method: 'unit_env_reset_plan', params: [ 'other_slot' ] });
const callResetGo = rpc.declare({ object: 'luci.gpon', method: 'unit_env_reset', params: [ 'confirm', 'other_slot' ], nobatch: true });
const callResetCancel = rpc.declare({ object: 'luci.gpon', method: 'unit_env_reset_cancel', params: [ 'confirm' ], nobatch: true });
const callRestorePlan = rpc.declare({ object: 'luci.gpon', method: 'unit_env_restore_plan', nobatch: true });
const callRestoreReport = rpc.declare({ object: 'luci.gpon', method: 'unit_env_restore_report' });
const callSlot = rpc.declare({ object: 'luci.gpon', method: 'slot' });

const OWN = { load: 1, render: 1, handleFirstboot: 1, handleRestore: 1, handleSysupgrade: 1 };

/* LuCI's flash view's prototype, loaded without letting its instance render itself (see the header) */
let stockP = null;
function stockView() {
	if (!stockP) {
		const init = view.prototype.__init__;
		view.prototype.__init__ = function() {};
		stockP = L.require('view.system.flash').then(function(inst) {
			view.prototype.__init__ = init;
			return Object.getPrototypeOf(inst);
		}, function(e) {
			view.prototype.__init__ = init;
			throw e;
		});
	}
	return stockP;
}

function btn(label, fn, cls, o) {
	return E('button', Object.assign({ 'type': 'button', 'class': 'btn cbi-button ' + (cls || ''), 'click': fn }, o || {}), [ label ]);
}

function resetRefusal(c) {
	switch (c) {
	case 'ram_boot': return _('This firmware runs from RAM: there are no settings in flash to reset.');
	case 'boot_unknown':
	case 'slot_unknown': return _('Which flash image is running could not be determined, so nothing is reset.');
	case 'switch_pending': return _('The module is set to start the other image next (a firmware change is pending). Finish or undo that first.');
	case 'no_overlay': return _('This firmware has no settings partition to erase.');
	case 'marker_other_slot': return _('A reset is already pending for the other image.');
	case 'marker_invalid': return _('A pending reset is recorded in the boot loader settings, but it cannot be read.');
	case 'no_other_slot': return _('There is no other image to erase.');
	case 'running_retired': return _('A flash test retired the image running now, so the other image cannot be erased.');
	case 'calibration_missing':
	case 'calibration_invalid': return _('This module\'s laser calibration is missing or damaged: nothing is reset.');
	case 'a2_invalid': return _('The stored SFP EEPROM data is in a form this firmware cannot reset.');
	case 'env_unreadable': return _('The boot loader settings could not be read.');
	case 'reset_half_done': return _('The reset has already started; it can no longer be cancelled.');
	case 'plan_too_big': return _('The boot loader settings would not fit after the reset.');
	}
	return _('The reset is not possible (%s).').format(c);
}

/* the backend's own sentence (English, technical) folded under a translated one (W853's review) */
function detail(why) {
	return why ? gpon.details(_('Technical details'), [ E('p', { 'class': 'gpa-small' }, [ why ]) ]) : '';
}

function rpcError(r) {
	const e = (r && r.error) || 'failed';
	if (e === 'unsupported')
		return _('This firmware\'s tools do not have this function.');
	return _('The module could not do it (%s).').format(e);
}

/* the reset dialog, filled from a plan; other = the "also erase the other image" box's state */
function resetDialog(other) {
	gpon.dialog({ title: _('Reset to defaults'), body: E('p', { 'class': 'spinning' }, [ _('Reading what a reset does on this module…') ]) });
	return L.resolveDefault(callResetPlan(!!other), { error: 'rpc' }).then(function(r) {
		const d = r && r.plan && r.plan.unit_env_reset;
		if (!d) {
			gpon.dialog({ title: _('Reset to defaults'), body: E('p', {}, [ rpcError(r) ]), actions: [ { label: _('Close'), cancel: true, cls: 'cbi-button' } ] });
			return;
		}
		const lct = d.lct || {}, os = d.other_slot || {}, mk = d.marker || {}, sl = d.slot || {};
		const kids = [];
		if (mk.present && mk.this_slot) {
			kids.push(E('p', {}, [ _('A reset to defaults is already pending: it runs at the next start of the module.') ]));
			gpon.dialog({ title: _('Reset to defaults'), body: kids,
				actions: [ { label: _('Close'), cancel: true, cls: 'cbi-button' }, { label: _('Cancel the reset'), cls: 'cbi-button cbi-button-negative', fn: function() { cancelReset(); } } ] });
			return;
		}
		kids.push(E('p', {}, [ E('strong', {}, [ _('Reset this module to factory defaults.') ]) ]));
		/* the list says what the reset erases and keeps: it must be readable, so it takes the dialog's own text colour (material
		   greys every list item in a dialog, `.modal li`: #bfbfbf on white, 1.84:1 — render gate 2026-10-22) */
		const li = function(t) { return E('li', { 'style': 'color:inherit' }, [ t ]); };
		kids.push(E('ul', {}, [
			li(_('Erased: every setting, the GPON identity (PLOAM password, LOID) and the network address.')),
			li(_('Kept: the laser calibration, the MAC address, the boot settings and the serial console setting.')),
			li(d.serial === 'factory' ? _('GPON serial after the reset: this module\'s factory serial.')
				: d.serial === 'kept' ? _('This module has no factory serial stored: the current GPON serial stays.')
				: _('The module will have no GPON serial: set one on ONU Configuration afterwards.')),
			li(_('After the reset the module answers on %s (netmask %s).').format(lct.address || '192.168.1.1', lct.netmask || '255.255.255.0'))
		]));
		if (os.present) {
			const n = (os.slot != null) ? os.slot : (sl.running != null ? 1 - sl.running : null);
			const box = E('input', { 'type': 'checkbox', 'id': 'ppfl-other', 'checked': other ? 'checked' : null,
				'change': function(ev) { resetDialog(ev.target.checked); } });
			kids.push(E('p', {}, [ E('label', { 'for': 'ppfl-other', 'style': 'display:inline-flex; gap:.5em; align-items:flex-start' }, [ box,
				E('span', {}, [ n != null ? _('Also erase the other flash image (image %d). It then no longer holds a fallback firmware.').format(n)
					: _('Also erase the other flash image. It then no longer holds a fallback firmware.') ]) ]) ]));
		}
		const refused = d.result === 'refused' ? d.refused : null;
		let acts;
		if (refused) {
			kids.push(E('p', { 'class': 'alert-message warning' }, [ resetRefusal(refused) ]));
			acts = [ { label: _('Close'), cancel: true, cls: 'cbi-button' } ];
		}
		else {
			kids.push(E('p', { 'class': 'alert-message warning' }, [ _('What is listed as erased is lost and cannot be recovered. The module restarts.') ]));
			acts = [ { label: _('Cancel'), cancel: true, cls: 'cbi-button' },
				{ label: _('Reset'), cls: 'cbi-button cbi-button-negative important', fn: function() { goReset(!!other, lct.address || '192.168.1.1'); } } ];
		}
		gpon.dialog({ title: _('Reset to defaults'), body: kids, actions: acts });
	});
}

function goReset(other, address) {
	gpon.dialog({ title: _('Resetting…'), body: E('p', { 'class': 'spinning' }, [ _('Recording the reset…') ]) });
	return L.resolveDefault(callResetGo('reset', other), { error: 'rpc' }).then(function(r) {
		const d = r && r.unit_env_reset;
		if (d && d.result === 'pending') {
			gpon.dialog({ title: _('Resetting…'), body: E('p', { 'class': 'spinning' }, [
				_('The module restarts, resets itself and comes back at %s in about 2 minutes.').format(address),
				/* the reset module has a new certificate: a page opened over HTTPS may wait for it in vain */
				location.protocol === 'https:' ? E('a', { 'href': 'http://' + address, 'style': 'display:block; margin-top:.6em' }, [ 'http://' + address ]) : '' ]) });
			ui.awaitReconnect(address);
			return;
		}
		const why = !d ? rpcError(r) : d.refused ? resetRefusal(d.refused) : _('The reset could not be recorded; nothing was changed.');
		gpon.dialog({ title: _('Reset to defaults'), body: [ E('p', {}, [ why ]), (d && !d.refused && d.env_write) ? detail(d.env_write.why) : '' ],
			actions: [ { label: _('Close'), cancel: true, cls: 'cbi-button' } ] });
	});
}

function cancelReset() {
	return L.resolveDefault(callResetCancel('cancel'), { error: 'rpc' }).then(function(r) {
		const d = r && r.unit_env_reset;
		ui.hideModal();
		if (d && (d.result === 'cancelled' || d.result === 'nothing'))
			gpon.notify(true, _('The pending reset was cancelled.'));
		else
			gpon.notify(false, d && d.refused ? resetRefusal(d.refused) : rpcError(r));
		window.setTimeout(function() { location.reload(); }, 1200);
	});
}

/* the restore's own text for the uploaded archive (unit_env_restore_plan); returns { node, block } */
function restoreText(r) {
	const d = r && r.unit_env;
	if (!d)
		return { node: E('p', { 'class': 'alert-message' }, [ _('What the restore does with the boot loader settings could not be read (%s).').format((r && r.error) || '?') ]), block: false };
	const a = d.archive || {}, u = d.unit || {}, id = d.identity || {};
	const out = [];
	let block = false;
	if (id.refused) {
		block = true;
		out.push(E('p', { 'class': 'alert-message warning' }, [ _('This backup cannot be restored on this module: the module\'s stored SFP EEPROM data is in a form this firmware cannot rewrite (%s).').format(id.refused) ]));
	}
	else if (u.same)
		out.push(E('p', {}, [ E('strong', {}, [ _('From this module:') ]), ' ', _('everything is restored, the network address and the console settings included.') ]));
	else
		out.push(E('p', {}, [ E('strong', {}, [ _('From another module:') ]), ' ', _('its settings and its GPON identity are restored; this module keeps its own laser calibration and MAC address.') ]));
	if (a.snapshot === 'absent')
		out.push(E('p', {}, [ _('This backup was made by an older firmware: its files are restored, the boot loader settings stay as they are.') ]));
	else if (a.snapshot && a.snapshot !== 'present')
		out.push(E('p', {}, [ _('The boot loader part of this backup is damaged or unknown: its files are restored, the boot loader settings stay as they are.') ]));
	if (u.conflict)
		out.push(E('p', {}, [ _('The checks disagree about which module made this backup (a recalibrated module or a replaced flash chip). It is treated as %s.')
			.format(u.same ? _('this module\'s') : _('another module\'s')) ]));
	return { node: E('div', {}, out), block: block };
}

function restoreReportNode(rep) {
	const d = rep && rep.report && rep.report.unit_env;
	if (!d)
		return '';
	const f = d.files || {}, w = d.env_write || {};
	const when = rep.mtime ? new Date(rep.mtime * 1000).toLocaleString() : null;
	const env = w.written ? _('the boot loader settings were written') : (!w.attempted ? _('the boot loader settings had nothing to change')
		: _('the boot loader settings were not written: %s').format(w.why || w.error || '?'));
	const kind = (d.result === 'ok') ? 'ok' : 'warn';
	const lines = [ E('p', {}, [ (d.unit && d.unit.same) ? _('From this module.') : _('From another module: its settings and GPON identity; this module kept its calibration and MAC address.') ]),
		E('p', {}, [ _('%d files restored; %s.').format(f.installed || 0, env) ]) ];
	if (f.failed)
		lines.push(E('p', { 'class': 'gpa-warn' }, [ _('%d file(s) could not be restored.').format(f.failed) ]));
	return gpon.details(when ? _('Last configuration restore: %s').format(when) : _('Last configuration restore'), [ gpon.notice(kind, lines) ],
		{ 'class': 'ppfl-report' });
}

return view.extend({
	load: function() {
		const self = this;
		return Promise.all([ stockView(), L.resolveDefault(callSlot(), null) ]).then(function(res) {
			const stock = res[0], slot = res[1];
			self.stock = stock;
			self.slotInfo = slot;
			self.isSaturn = !!(slot && slot.platform === 'saturn');
			self.isPrx = !self.isSaturn && !!(slot && (slot.current === 'bankA' || slot.current === 'bankB' || slot.other === 'bankA' || slot.other === 'bankB'));
			/* stock view/system/flash.js assigns `o.onclick = this.handleFirstboot` without L.bind; bind it to the view instance */
			self.handleFirstboot = L.bind(self.handleFirstboot, self);
			/* LuCI's class bookkeeping (__id__, __base__, __name__: read-only, assigning one throws in strict mode) is not copied */
			Object.getOwnPropertyNames(stock).forEach(function(k) {
				if (k !== 'constructor' && k.indexOf('__') !== 0 && !OWN[k])
					self[k] = stock[k];
			});
			return stock.load.call(self);
		});
	},

	handleFirstboot: function(ev) {
		if (this.isSaturn)
			return ui.addNotification(null, E('p', {}, [ _('Both banks share the same settings. Reset is unavailable here.') ]));
		if (this.isPrx)
			return this.stock.handleFirstboot.call(this, ev);
		return resetDialog(false);
	},

	handleSysupgrade: function(storage_size, has_rootfs_data, ev) {
		const self = this, b = ev.target;
		/* LuCI's own flow with the reply of an upload already made: it asks ui.uploadFile once, first thing */
		const stockFlow = function(reply) {
			const up = ui.uploadFile;
			ui.uploadFile = function() { return Promise.resolve(reply); };
			try { return self.stock.handleSysupgrade.call(self, storage_size, has_rootfs_data, { target: b }); }
			finally { ui.uploadFile = up; }
		};
		return ui.uploadFile('/tmp/firmware.bin', b.firstChild).then(function(reply) {
			b.firstChild.data = _('Checking image…');
			gpon.dialog({ title: _('Checking image…'), body: E('p', { 'class': 'spinning' }, [ _('Reading the uploaded image…') ]) });
			return L.resolveDefault(ppj.callUpgradePlan(true, false), null).then(function(plan) {
				return ppj.upgradeDialog({ plan: plan, over: function() { return stockFlow(reply); },
					cancel: function() { return fs.remove('/tmp/firmware.bin'); }, left: function() { ppj.jobNotice(self.jobBox); } });
			}).then(function(asked) { return asked === false ? stockFlow(reply) : asked; });
		}).catch(function(e) { ui.addNotification(null, E('p', {}, [ e.message ])); })
			.finally(function() { b.firstChild.data = _('Flash image...'); });
	},

	handleRestore: function(ev) {
		if (this.isPrx || this.isSaturn)
			return this.stock.handleRestore.call(this, ev);
		const self = this;
		return ui.uploadFile('/tmp/backup.tar.gz', ev.target)
			.then(L.bind(function(btn, res) {
				btn.firstChild.data = _('Checking archive…');
				return Promise.all([ fs.exec('/bin/tar', [ '-tzf', '/tmp/backup.tar.gz' ]), L.resolveDefault(callRestorePlan(), { error: 'rpc' }) ]);
			}, this, ev.target))
			.then(L.bind(function(btn, res) {
				const list = res[0], t = restoreText(res[1]);
				if (list.code != 0) {
					ui.addNotification(null, E('p', _('The uploaded backup archive is not readable')));
					return fs.remove('/tmp/backup.tar.gz');
				}
				/* (Cancel removes the upload; Continue is LuCI's own restore step, which draws its own progress) */
				gpon.dialog({ title: _('Apply backup?'),
					body: [ t.node,
						E('p', _('The uploaded backup archive appears to be valid and contains the files listed below. Press "Continue" to restore the backup and reboot, or "Cancel" to abort the operation.')),
						E('pre', {}, [ list.stdout ]) ],
					actions: [ { label: _('Cancel'), cancel: true, fn: function() { return fs.remove('/tmp/backup.tar.gz'); } },
						{ label: _('Continue'), cls: 'cbi-button-action important', disabled: !!t.block,
							fn: function(d, e) { return self.handleRestoreConfirm(btn, e); } } ] });
			}, this, ev.target))
			.catch(function(e) { ui.addNotification(null, E('p', {}, [ e.message ])); })
			.finally(L.bind(function(btn) { btn.firstChild.data = _('Upload archive...'); }, this, ev.target));
	},

	render: function(data) {
		const self = this;
		const top = E('div', { 'class': 'ppfl-top' }), job = this.jobBox = E('div', {});
		if (this.isSaturn) {
			const s = this.slotInfo;
			ppt.content(top, [ gpon.notice('info', [
				E('p', {}, [ s.current && s.other
					? _('Running bank %s. Sysupgrade writes bank %s and selects it after verification.').format(saturn.bank(s.current), saturn.bank(s.other))
					: _('The running bank could not be verified. Do not flash.') ]),
				E('p', {}, [ _('Both banks share settings. Use the Saturn sysupgrade.bin and prepare the serial console before rebooting.'), ' ',
					E('a', { href: L.url('admin/gpon/flash') }, [ _('View partitions and backups') ]) ])
			]) ]);
		}
		else if (this.isPrx) {
			const s = this.slotInfo || {};
			const cur = (s.current === 'bankA') ? 'Bank A' : (s.current === 'bankB' ? 'Bank B' : (s.current || '?'));
			const com = (s.committed === 'bankA') ? 'Bank A' : (s.committed === 'bankB' ? 'Bank B' : (s.committed || '?'));
			ppt.content(top, [
				gpon.notice('info', [
					E('p', {}, [ _('PRX126 SPI-NAND dual-bank firmware: running %s, committed at next boot %s. Upgrading via sysupgrade updates the active bank while preserving overlay settings.').format(cur, com) ]),
					E('p', {}, [ _('For the full flash map, bank switching and full flash backup, open:'), ' ',
						E('a', { 'href': L.url('admin/gpon/flash') }, [ _('GPON › Flash') ]) ])
				])
			]);
		}
		else {
			ppj.jobNotice(job);
			Promise.all([ L.resolveDefault(callResetPlan(false), null), L.resolveDefault(callRestoreReport(), null) ]).then(function(x) {
				const kids = [];
				const p = x[0] && x[0].plan && x[0].plan.unit_env_reset, last = x[0] && x[0].last && x[0].last.unit_env_reset;
				if (p && p.marker && p.marker.present && p.marker.this_slot) {
					const failed = last && (last.result === 'failed' || last.result === 'refused');
					kids.push(gpon.notice(failed ? 'err' : 'warn', [
						E('p', {}, [ failed ? _('A reset to defaults is pending and could not finish: %s').format(last.refused ? resetRefusal(last.refused)
							: _('the boot loader settings could not be written'))
							: _('A reset to defaults is pending: it runs at the next boot of the module.') ]),
						(failed && !last.refused && last.env_write) ? detail(last.env_write.why) : '',
						E('div', {}, [ btn(_('Cancel the reset'), function() { cancelReset(); }, 'cbi-button-negative') ]) ], { title: _('Reset to defaults') }));
				}
				kids.push(restoreReportNode(x[1]));
				kids.push(E('p', {}, [ _('A full backup of the flash, the two firmware images and which one starts:'), ' ',
					E('a', { 'href': L.url('admin/gpon/flash') }, [ _('GPON › Flash') ]) ]));
				ppt.content(top, kids);
			});
		}
		return Promise.resolve(this.stock.render.call(this, data)).then(function(node) {
			/* below LuCI's page title, above its tabs (W853's review: above the title it read as another page's) */
			const h = node.querySelector('h2');
			if (h && h.parentNode)
				h.parentNode.insertBefore(top, h.nextSibling);
			else
				node.insertBefore(top, node.firstChild);
			if (!self.isPrx && !self.isSaturn) {
				top.parentNode.insertBefore(job, top);
				/* looked up through an alias on purpose: i18n-scan must not copy LuCI's msgid into our catalogue — a second translation of
				   it would make the lookup depend on which catalogue LuCI loads first (po_work's one-translation rule), and this match
				   needs exactly the text LuCI's own view shows */
				const luciTr = _;
				const stockText = luciTr('To restore configuration files, you can upload a previously generated backup archive here. To reset the firmware to its initial state, click "Perform reset" (only possible with squashfs images).');
				node.querySelectorAll('.cbi-section-descr, .cbi-value-description, p, div').forEach(function(el) {
					if (el.childElementCount === 0 && el.textContent.trim() === stockText)
						el.textContent = _('To restore configuration files, upload a backup archive made on this page. To reset this module to its factory defaults, click "Perform reset".');
				});
			}
			return node;
		});
	},

	/* no footer, as LuCI's own flash page (load() copies its nulls too; stated here so the page's class says it) */
	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
