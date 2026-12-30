'use strict';
'require baseclass';
'require rpc';
'require ui';
'require tools.pp_theme as ppt';

/*
 * 10G/1G-EPON views for the Saturn (CA8271S) native stack.
 * Reuses the LuCI GPON page chrome, the Saturn connection cards and the live
 * optical/traffic widgets; only the EPON-specific protocol, LLID, OAM,
 * encryption/FEC, VLAN/multicast and counter blocks live here.
 */

const callEponStatus = rpc.declare({ object: 'luci.gpon', method: 'epon_status' });
const callEponSet = rpc.declare({
	object: 'luci.gpon', method: 'epon_set',
	params: [ 'action', 'llid', 'enable', 'mode', 'mac', 'vid', 'ports', 'clear' ],
	nobatch: true
});

function isEponMode(mode) {
	return /^(10g-epon|10g1g-epon|1g-epon)$/i.test(String(mode || ''));
}

function isEponStatus(st) {
	if (!st || st.platform !== 'saturn')
		return false;
	const raw = st.saturn || {};
	return !!((raw.pon && raw.pon.family === 'epon') || isEponMode(st.pon_mode));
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
	default: return (m == null || m === '') ? '—' : String(m);
	}
}

function vlanModeName(m) {
	switch (m) {
	case 0: return _('Transparent');
	case 1: return _('Tag');
	case 2: return _('Translate');
	case 3: return _('Aggregate');
	case 4: return _('Trunk');
	default: return m == null ? '—' : String(m);
	}
}

function styles() {
	ppt.css('pp_epon', [
		'.epp-grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(min(100%,320px),1fr)); gap:.8rem; margin:1rem 0; min-width:0 }',
		'.epp-card { min-width:0; border:1px solid var(--border-color-medium,rgba(128,140,150,.32)); border-radius:10px; padding:1rem; overflow-wrap:anywhere }',
		'.epp-card h4 { margin:0 0 .55rem; font-size:1rem }',
		'.epp-kv { width:100%; margin:0 } .epp-kv td { vertical-align:top; padding:.22em .35em }',
		'.epp-k { width:36%; color:var(--pp-muted-fg,inherit) }',
		'.epp-scroll { overflow-x:auto; max-width:100%; margin-top:.45rem }',
		'.epp-scroll table { min-width:340px }',
		'.epp-note { margin:.35rem 0; font-size:.9em; color:var(--pp-muted-fg,inherit) }',
		'.epp-mono { font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace; font-size:12px; overflow-wrap:anywhere; line-height:1.45 }',
		'.epp-llid-grid { display:grid; grid-template-columns:repeat(auto-fill,minmax(95px,1fr)); gap:.25rem .5rem; margin:.4rem 0 }',
		'.epp-llid-grid label { display:flex; align-items:center; gap:.35em; margin:0; font-size:12.5px }',
		'.epp-actions { display:flex; flex-wrap:wrap; gap:.4em; margin:.5em 0 }',
		'.epp-pill { display:inline-block; padding:.05em .45em; border-radius:8px; font-size:11.5px; border:1px solid var(--border-color-medium,rgba(128,140,150,.4)) }'
	].join('\n'));
}

function kv(rows) {
	return E('table', { 'class': 'table epp-kv' }, rows.filter(function(r) {
		return r[1] != null && r[1] !== '';
	}).map(function(r) {
		return E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td epp-k' }, [ String(r[0]) ]),
			E('td', { 'class': 'td' }, [ (typeof r[1] === 'string' || typeof r[1] === 'number') ? String(r[1]) : r[1] ])
		]);
	}));
}

function table(headers, rows) {
	return E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, headers.map(function(h) {
			return E('th', { 'class': 'th' }, [ String(h) ]);
		}))
	].concat(rows.map(function(r) {
		return E('tr', { 'class': 'tr' }, r.map(function(c) {
			return E('td', { 'class': 'td' }, [ (typeof c === 'string' || typeof c === 'number') ? String(c) : c ]);
		}));
	})));
}

function note(text) {
	return E('p', { 'class': 'epp-note' }, [ text ]);
}

function mpcpPanel(st, ep) {
	const m = (ep && ep.mpcp) || {}, llid = (ep && ep.llid) || {};
	const pon = (st && st.saturn && st.saturn.pon) || {};
	const reg = m.reg_mask != null ? m.reg_mask : (llid.reg_mask || 0);
	const en = m.en_mask != null ? m.en_mask : (llid.en_mask || 0);
	const rows = [
		[ _('PON mode'), pon.mode_name || (st && st.pon_mode) || (ep && ep.mode) || '—' ],
		[ _('Link state'), (pon.epon_link || (st && st.ploam_state === 5)) ? _('Registered') : _('Not registered') ],
		[ _('OLT MAC'), m.olt_mac || '—' ],
		[ _('Registered LLIDs'), '0x' + hex8(reg) ],
		[ _('Enabled LLIDs'), '0x' + hex8(en) ],
		[ _('LLID mode'), m.llid_mode != null ? String(m.llid_mode) : '—' ],
		[ _('Sync time'), m.sync_time != null ? String(m.sync_time) : '—' ],
		[ _('Retry times'), m.retry_times != null ? String(m.retry_times) : '—' ],
		[ _('Registration flag'), m.reg_flag != null ? '0x' + hex8(m.reg_flag) : '—' ]
	];
	const list = ((m.llids || []).filter(function(x) {
		return x && (x.enabled || x.registered || x.index === 0);
	})).map(function(x) {
		return [
			String(x.index), '0x' + hex8(x.value),
			x.enabled ? _('yes') : _('no'), x.registered ? _('yes') : _('no')
		];
	});
	const nodes = [ kv(rows) ];
	if (list.length)
		nodes.push(E('div', { 'class': 'epp-scroll' }, [
			table([ _('LLID'), _('Assigned value'), _('Enabled'), _('Registered') ], list)
		]));
	else
		nodes.push(note(_('No LLID table entry yet.')));
	return { title: _('EPON MPCP & LLID'), nodes: nodes };
}

function oamPanel(st, ep) {
	const oam = (ep && ep.oam) || (st && st.saturn && st.saturn.oam) || {};
	if (!oam.running)
		return { title: _('EPON OAM'), nodes: [ note(_('EPON OAM daemon (oamd) is not running.')) ] };
	const nodes = [ kv([
		[ _('Protocol'), oam.protocol || 'EPON OAM' ],
		[ _('Profile'), oam.profile || '—' ],
		[ _('OAM state'), oam.oam_state || '—' ],
		[ _('LOID authentication'), oam.loid_auth || '—' ],
		[ _('CTC 3.0'), oam.ctc30 ? _('yes') : _('no') ],
		[ _('RX / TX frames'), (oam.rx_frames || 0) + ' / ' + (oam.tx_frames || 0) ],
		[ _('Rejected / TX errors'), (oam.rejected || 0) + ' / ' + (oam.tx_errors || 0) ],
		[ _('Timeouts'), String(oam.timeouts || 0) ]
	]) ];
	if (Array.isArray(oam.events) && oam.events.length)
		nodes.push(E('div', { 'class': 'epp-mono epp-note' }, [ _('OAM events: ') + oam.events.slice(-12).join(' · ') ]));
	return { title: _('EPON OAM'), nodes: nodes };
}

function securityPanel(st, ep) {
	const e = ep || {};
	const enc = e.enc || {}, fec = e.fec || {}, ctrl = e.llid_ctrl || {};
	const sum = (st && st.saturn && st.saturn.epon) || {};
	const encMode = enc.mode != null ? enc.mode : sum.enc_mode;
	const keyOn = enc.key_on || sum.enc_on || [];
	const fecEnabled = fec.enabled != null ? fec.enabled : (sum.fec && sum.fec.enabled);
	const fecMode = fec.mode != null ? fec.mode : (sum.fec && sum.fec.mode);
	const fecStats = (fec.stats || []).map(hex8).join(' ');
	const rows = [
		[ _('Encryption mode'), encName(encMode) ],
		[ _('Active key slots'), ((keyOn[0] ? 'key0' : '') + (keyOn[0] && keyOn[1] ? ', ' : '') + (keyOn[1] ? 'key1' : '')) || _('none') ],
		[ _('FEC'), fecEnabled ? (fecMode != null ? _('enabled, mode %d').format(fecMode) : _('enabled')) : _('disabled') ],
		[ _('LLID traffic mask'), '0x' + hex8(ctrl.traffic != null ? ctrl.traffic : sum.traffic_mask) ],
		[ _('LLID loopback mask'), '0x' + hex8(ctrl.loopback != null ? ctrl.loopback : sum.loopback_mask) ],
		[ _('Laser mode'), e.laser_mode != null ? String(e.laser_mode) : '—' ],
		[ _('MPCP timer'), e.timer ? _('%d ms, id %d').format(e.timer.timeout, e.timer.id) : '—' ],
		[ _('Queue thresholds'), (e.queue && e.queue.length) ? e.queue.join(' ') : '—' ]
	];
	const nodes = [ kv(rows) ];
	if (fecStats)
		nodes.push(E('div', { 'class': 'epp-mono epp-note' }, [ _('FEC counters: ') + fecStats ]));
	return { title: _('EPON encryption & FEC'), nodes: nodes };
}

function l2Panel(st, ep) {
	const e = ep || {};
	const vlans = e.vlan || [], groups = (e.mcast && e.mcast.groups) || [], arbs = (e.mcast && e.mcast.arbs) || [];
	const nodes = [];
	if (vlans.length) {
		nodes.push(E('div', { 'class': 'epp-scroll' }, [
			table([ _('Port'), _('Mode'), _('Default TPID/VID'), _('Entries') ], vlans.map(function(v) {
				const entries = (v.entries || []).map(function(x) {
					return hex8(x.old_tpid).slice(4) + '/' + x.old_vid + ' -> ' +
						hex8(x.new_tpid).slice(4) + '/' + x.new_vid;
				}).join(', ');
				return [ String(v.port), vlanModeName(v.mode),
					hex8(v.def_tpid).slice(4) + '/' + v.def_vid, entries || '—' ];
			}))
		]));
	} else {
		nodes.push(note(_('No EPON VLAN rule configured.')));
	}
	if (groups.length) {
		nodes.push(E('div', { 'class': 'epp-scroll' }, [
			table([ _('Group MAC'), _('VLAN'), _('Ports'), 'MCGID', _('HW bitmap') ], groups.map(function(g) {
				return [ g.mac, String(g.vid), g.ports, String(g.mcgid), g.hw ];
			}))
		]));
		if (arbs.length)
			nodes.push(E('div', { 'class': 'epp-scroll' }, [
				table([ 'ARB', _('Destination'), 'Word 0' ], arbs.map(function(a) {
					return [ String(a.index), String(a.dst), a.w0 ];
				}))
			]));
	} else {
		nodes.push(note(_('No hardware EPON multicast group configured.')));
	}
	return { title: _('EPON VLAN & multicast'), nodes: nodes };
}

function countersPanel(st, ep) {
	const s = (ep && ep.stats) || {};
	const lines = [];
	const row = function(label, arr) {
		if (Array.isArray(arr) && arr.length)
			lines.push(E('div', {}, [ E('b', {}, [ label + ': ' ]), arr.map(hex8).join(' ') ]));
	};
	row('MPCP MIB', s.mpcp_mib);
	row('Port MPCP', s.port_mpcp);
	row('LLID MPCP', s.llid_mpcp);
	const rest = [];
	const add = function(label, arr) {
		if (Array.isArray(arr) && arr.length)
			rest.push(E('div', {}, [ E('b', {}, [ label + ': ' ]), arr.map(hex8).join(' ') ]));
	};
	add('Port Ethernet', s.port_eth);
	add('LLID Ethernet', s.llid_eth);
	add('FEC', s.fec);
	const nodes = [];
	if (lines.length)
		nodes.push(E('div', { 'class': 'epp-mono' }, [ E('div', { 'class': 'epp-note' }, [ _('Selected LLID: %d').format(s.llid || 0) ]) ].concat(lines)));
	if (rest.length)
		nodes.push(E('details', { 'class': 'epp-note' }, [
			E('summary', {}, [ _('Ethernet and FEC counters') ]),
			E('div', { 'class': 'epp-mono' }, rest)
		]));
	if (!nodes.length)
		nodes.push(note(_('No EPON counters available.')));
	return { title: _('EPON counters'), nodes: nodes };
}

function panels(st, ep, opts) {
	styles();
	const o = opts || {};
	const out = [ mpcpPanel(st, ep), oamPanel(st, ep), securityPanel(st, ep), l2Panel(st, ep) ];
	if (o.counters !== false)
		out.push(countersPanel(st, ep));
	return out;
}

function card(p) {
	return E('div', { 'class': 'epp-card' }, [ E('h4', {}, [ p.title ]) ].concat(p.nodes));
}

function grid(st, ep, opts) {
	return E('div', { 'class': 'epp-grid' }, panels(st, ep, opts).map(card));
}

/* LLID registration checkboxes used by the EPON ONU page. The driver keeps
 * the enabled mask; OLT registration remains asynchronous and shows in the
 * registered column after the next refresh. */
function llidControls(st, ep, onChanged) {
	styles();
	const llid = (ep && ep.llid) || {}, mpcp = (ep && ep.mpcp) || {};
	const enMask = llid.en_mask != null ? llid.en_mask : (mpcp.en_mask || 0);
	const rows = [];
	for (let i = 0; i < 32; i++) {
		const on = !!(enMask & (1 << i));
		const reg = !!((mpcp.reg_mask || llid.reg_mask || 0) & (1 << i));
		const cb = E('input', { 'type': 'checkbox', 'data-llid': String(i) });
		if (on) cb.checked = true;
		cb.addEventListener('change', function() {
			cb.disabled = true;
			callEponSet('llid', i, cb.checked ? 1 : 0, 0, '', 0, '', 0).then(function(r) {
				if (!r || !r.ok) {
					cb.checked = !cb.checked;
					if (window.ui && ui.addNotification)
						ui.addNotification(null, E('p', {}, [ _('LLID change failed: %s').format((r && r.error) || _('unknown error')) ]), 'error');
				} else if (onChanged) {
					onChanged();
				}
			}).catch(function() {
				cb.checked = !cb.checked;
			}).finally(function() { cb.disabled = false; });
		});
		rows.push(E('label', {}, [ cb, ' LLID ' + i + (reg ? ' · ' + _('registered') : '') ]));
	}
	return E('div', {}, [
		E('p', { 'class': 'epp-note' }, [ _('Enable LLIDs for MPCP registration. LLID 0 carries OAM; changing the mask restarts the selected LLID registration.') ]),
		E('div', { 'class': 'epp-llid-grid' }, rows)
	]);
}

return baseclass.extend({
	isEponMode: isEponMode,
	isEponStatus: isEponStatus,
	callEponStatus: callEponStatus,
	callEponSet: callEponSet,
	hex8: hex8,
	encName: encName,
	vlanModeName: vlanModeName,
	styles: styles,
	panels: panels,
	grid: grid,
	card: card,
	llidControls: llidControls
});
