// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require tools.pp_theme as ppt';

function styles() {
	ppt.css('pp_saturn', [
		'.sat-panel { --sat-edge:var(--border-color-medium,rgba(128,140,150,.32)); --sat-accent:var(--pp-ok,#16867a); line-height:1.5; margin:1rem 0; min-width:0 }',
		'.sat-panel * { box-sizing:border-box }',
		'.sat-grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(min(100%,185px),1fr)); gap:.8rem }',
		'.sat-banks { grid-template-columns:repeat(auto-fit,minmax(min(100%,290px),1fr)) }',
		'.sat-card { min-width:0; border:1px solid var(--sat-edge); border-radius:10px; padding:1rem; display:flex; flex-direction:column; gap:.55rem; overflow-wrap:anywhere }',
		'.sat-card.sat-active { border-color:var(--sat-accent); box-shadow:inset 0 3px var(--sat-accent) }',
		'.sat-head,.sat-pair,.sat-actions { display:flex; flex-wrap:wrap; justify-content:space-between; align-items:center; gap:.3rem .8rem }',
		'.sat-panel > .sat-card { margin:1rem 0 }',
		'.sat-actions { justify-content:flex-start; margin:.8rem 0 }',
		'.sat-head strong { font-size:1.1rem }',
		'.sat-caption { font-size:.9em; color:var(--pp-muted-fg,inherit) }',
		'.sat-big { font-size:1.25em; font-weight:600; line-height:1.3 }',
		'.sat-pair { font-variant-numeric:tabular-nums; font-size:.94em }',
		'.sat-track { height:7px; background:var(--sat-edge); border-radius:9px; overflow:hidden }',
		'.sat-track span { display:block; height:100%; border-radius:inherit; background:var(--sat-accent) }',
		'.sat-card .sat-footer { margin-top:auto; padding-top:.35rem }',
		'.sat-card button { max-width:100%; white-space:normal }',
		'.sat-scroll { overflow-x:auto; max-width:100% }',
		'.sat-scroll table { min-width:490px }'
	].join('\n'));
}

function el(cls, children) { return E('div', { 'class': cls }, children); }
function note(text) { return el('sat-caption', [ text ]); }
function pair(label, text) {
	return el('sat-pair', [ E('span', {}, [ label ]), E('strong', {}, [ text ]) ]);
}
function format(n, unit, digits) {
	return typeof n === 'number' && isFinite(n) ? n.toFixed(digits) + ' ' + unit : '—';
}
function size(n) {
	if (n == null) return '—';
	return n >= 1048576 ? format(n / 1048576, 'MiB', n % 1048576 ? 2 : 0) : format(n / 1024, 'KiB', n % 1024 ? 1 : 0);
}
function meter(n, capacity) {
	if (n == null || !capacity) return '';
	const pc = Math.max(0, Math.min(100, n * 100 / capacity));
	return el('sat-track', [ E('span', { style: 'width:' + pc.toFixed(2) + '%' }) ]);
}
function mode(status) {
	const s = status.saturn || {};
	return (s.pon && s.pon.mode_name) || (status.pon_mode || '').toUpperCase() || '—';
}
function hex8(n) {
	return ('00000000' + ((n || 0) >>> 0).toString(16)).slice(-8);
}
function encName(m) {
	switch (m) {
	case 0: return _('Disabled');
	case 1: return _('AES-CTR');
	case 2: return _('AES-CFB');
	case 4: return _('SW CTC churning');
	case 5: return _('HW CTC churning');
	default: return m == null ? '—' : String(m);
	}
}
function bank(name) {
	return name === 'bankA' ? 'A' : name === 'bankB' ? 'B' : '—';
}

function connection(status) {
	styles();
	const s = status.saturn || {}, pon = s.pon || {}, opt = s.optic || {}, eth = s.eth || {}, wan = s.wan;
	const epon = pon.family === 'epon', registered = status.ploam_state === 5;
	const oam = s.oam || {}, e = s.epon || {};
	const state = epon ? (registered ? _('Registered') : _('Not registered')) :
		(status.ploam_state != null ? 'O' + status.ploam_state : '—');
	const speed = s.speed_mbps;
	const secCard = epon
		? el('sat-card', [ note(_('EPON LLID & security')),
			el('sat-big', [ e.llid_reg_mask != null ? _('LLID mask 0x%s').format(hex8(e.llid_reg_mask)) : _('LLID status') ]),
			pair(_('LLID enabled'), e.llid_en_mask != null ? '0x' + hex8(e.llid_en_mask) : '—'),
			pair(_('Encryption'), e.enc_mode != null ? encName(e.enc_mode) +
				(e.enc_on && (e.enc_on[0] || e.enc_on[1]) ? ' · ' + _('keys active') : '') : '—'),
			pair(_('FEC'), e.fec ? (e.fec.enabled ? _('enabled, mode %d').format(e.fec.mode) : _('disabled')) : '—') ])
		: el('sat-card', [ note(_('Local PON WAN')), el('sat-big', [ !wan ? '—' : wan.active ? _('Mapped') : _('Not mapped') ]),
			pair('VLAN', wan && wan.active ? String(wan.vid) : '—'),
			pair(_('GEM slot / T-CONT'), wan && wan.active ? String(wan.gem_slot) + ' / ' + wan.tcont : '—') ]);
	return el('sat-panel sat-grid', [
		el('sat-card', [ note(_('Optical link')), el('sat-big', [ mode(status) + ' · ' + state ]),
			epon ? pair('OAM', oam.profile && oam.oam_state ? oam.profile + ' · ' + oam.oam_state : (oam.profile || '—')) :
				pair('ONU ID', registered && pon.onu_id != null ? String(pon.onu_id) : '—'),
			pair(_('Receive power'), status.signal === 'false' ? _('No light') : format(opt.rx_power_dbm, 'dBm', 2)) ]),
		el('sat-card', [ note(_('Optical diagnostics')), el('sat-big', [ opt.i2c_ok ? format(opt.temp_c, '°C', 1) : '—' ]),
			pair(_('Voltage'), opt.i2c_ok ? format(opt.vcc_v, 'V', 3) : '—'),
			pair(_('Bias current'), opt.i2c_ok ? format(opt.tx_bias_ma, 'mA', 2) : '—') ]),
		el('sat-card', [ note(_('Host interface')), el('sat-big', [ eth.port6_link === false ? _('Link down') :
			(speed >= 1000 ? format(speed / 1000, 'Gb/s', speed % 1000 ? 1 : 0) : format(speed, 'Mb/s', 0)) ]),
			pair(_('Device'), 'eth0'), pair(_('Duplex'), eth.port6_link && eth.port6_duplex ?
				(eth.port6_duplex === 'Full' ? _('Full duplex') : _('Half duplex')) : '—') ]),
		secCard
	]);
}

function flash(m, download, tables, health, select) {
	styles();
	const running = m.running === 0 || m.running === 1 ? m.running : null;
	const slots = (m.partitions || []).filter(function(p) { return /^image[01]$/.test(p.name); });
	const o = m.overlay, u = m.ubi || {};
	const vol = o && (m.volumes || []).find(function(v) { return v.name === o.volume; });
	const cards = slots.map(function(p) {
		const subtitle = p.running ? _('Running') : running == null ? _('Unknown') : _('Upgrade target');
		const rows = [ el('sat-head', [ E('strong', {}, [ _('Bank %s').format(p.bank) ]), note(subtitle) ]),
			note(p.image_name || _('Unknown image')),
			pair('DTB · ' + p.dtb_dev, size(p.dtb)), pair(_('Kernel') + ' · ' + p.mtd, size(p.kernel)),
			pair((p.filesystem || _('Unknown')) + ' · ' + p.rootfs_dev, size(p.rootfs)) ];
		if (p.committed) rows.push(note(_('Next boot')));
		if (p.ok && !p.running && !p.committed && running != null && select) rows.push(select(p));
		if (p.ok)
			rows.push(meter(p.image_span, p.size), note(_('Image data %s · Bank capacity %s').format(size(p.image_span), size(p.size))));
		else
			rows.push(note(p.reason === 'ubi_root' ? _('UBI root detected. Boot compatibility is unknown.') :
				_('Image headers do not match this bank.')));
		rows.push(el('sat-footer', [ download(p.name, _('Download bank %s').format(p.bank)) ]));
		return el('sat-card' + (p.running ? ' sat-active' : ''), rows);
	});
	const overlay = [ el('sat-head', [ E('strong', {}, [ _('Shared overlay') ]), note(o ? 'ubi0:' + o.volume : _('Not mounted')) ]) ];
	if (o) overlay.push(pair(_('Used'), size(o.used)), meter(o.used, o.size),
		pair(_('Available'), size(o.available)), pair(_('Filesystem size'), size(o.size)),
		pair(_('UBI volume'), size(vol && vol.size)), pair(_('Reserved bad block pool'), String(u.reserved_for_bad != null ? u.reserved_for_bad : '—')));
	return el('sat-panel', [
		el('sat-head', [ E('h2', {}, [ _('Flash') ]), note('Saturn CA8271S · SPI-NAND · ' + size(m.flash_size)) ]),
		E('p', {}, [ running == null ? _('The running bank could not be verified. Do not flash.') :
			_('Running bank %s. Sysupgrade writes bank %s and selects it after verification.').format(running ? 'B' : 'A', running ? 'A' : 'B') ]),
		el('sat-grid sat-banks', cards),
		el('sat-actions', [ E('a', { 'class': 'btn cbi-button cbi-button-action', href: L.url('admin/system/flash') }, [ _('Backup / Flash Firmware') ]),
			download('all', _('Download boot and factory partitions')) ]),
		note(_('This archive contains the bootloader, both environments and both manufacturing partitions. Save the banks and configuration separately.')),
		el('sat-card', overlay),
		el('sat-scroll', [ tables ]), health
	]);
}

return baseclass.extend({ mode: mode, bank: bank, connection: connection, flash: flash });
