// SPDX-License-Identifier: GPL-2.0-only
// Run with node tests/saturn/web.js [extracted-root/www/luci-static/resources]
'use strict';
const fs = require('node:fs');
const assert = require('node:assert/strict');
const dir = process.argv[2] || 'package/luci-app-gpon/htdocs/luci-static/resources';
const source = name => fs.readFileSync(dir + '/' + name + '.js', 'utf8');

for (const view of ['gpon/connection', 'gpon/flash', 'gpon/flash_map', 'gpon/hood', 'gpon/config_onu', 'gpon/realtime', 'gpon/mib', 'gpon/profile', 'status/include/15_gpon'])
	new Function(source('view/' + view));

String.prototype.format = function(...args) {
	return this.replace(/%[sd]/g, () => args.shift());
};
const saturn = new Function('baseclass', 'ppt', 'E', '_', 'L', source('tools/pp_saturn'))(
	{ extend: v => v }, { css() {} }, (tag, attrs, kids = []) => kids.join(' '), v => v, { url: v => v }
);
const s = { ploam_state: 5, saturn: {
	pon: { family: 'xgpon', mode_name: 'XG-PON', onu_id: 0 },
	optic: { i2c_ok: true, rx_power_dbm: -24.44 }, eth: { port6_link: true },
	speed_mbps: 10000, wan: { active: true, vid: 111, gem_slot: 4, tcont: 1 }
} };
const link = saturn.connection(s);
for (const field of ['XG-PON · O5', 'ONU ID 0', '-24.44 dBm', '10 Gb/s', 'VLAN 111', '4 / 1'])
	assert.ok(link.includes(field), field);
assert.doesNotMatch(link, /EPON LLID/);
s.signal = 'false';
assert.match(saturn.connection(s), /No light/);
s.saturn.pon = { family: 'epon', mode_name: '10G-EPON' };
s.saturn.oam = { profile: 'CTC', oam_state: 'SEND_ANY' };
s.saturn.epon = { llid_reg_mask: 1, llid_en_mask: 1, enc_mode: 5, enc_on: [1, 1], fec: { enabled: 1, mode: 2 } };
const eponLink = saturn.connection(s);
assert.match(eponLink, /10G-EPON · Registered/);
assert.doesNotMatch(eponLink, /ONU ID/);
for (const field of ['EPON LLID & security', 'LLID mask 0x00000001', 'HW CTC churning', 'keys active', 'enabled, mode 2', 'CTC · SEND_ANY'])
	assert.ok(eponLink.includes(field), field);
assert.doesNotMatch(saturn.connection({}), /O5|undefined|NaN/);

const epon = new Function('baseclass', 'rpc', 'ui', 'ppt', 'E', '_', source('tools/pp_epon'))(
	{ extend: v => v }, { declare: () => () => Promise.resolve({ ok: true }) }, {},
	{ css() {} }, (tag, attrs, kids = []) => kids.join(' '), v => v
);
assert.equal(epon.isEponStatus({ platform: 'saturn', pon_mode: '10g-epon' }), true);
assert.equal(epon.isEponStatus({ platform: 'saturn', saturn: { pon: { family: 'epon' } }, pon_mode: '1g-epon' }), true);
assert.equal(epon.isEponStatus({ platform: 'saturn', pon_mode: 'xgpon' }), false);
assert.equal(epon.isEponStatus({ platform: 'prx300', pon_mode: '10g-epon' }), false);
assert.equal(epon.hex8(1), '00000001');
assert.equal(epon.encName(5), 'HW CTC churning');
assert.equal(epon.vlanModeName(2), 'Translate');
const est = { platform: 'saturn', pon_mode: '1g-epon', ploam_state: 5,
	saturn: { pon: { family: 'epon', mode_name: '10G/1G-EPON', epon_link: 1 } } };
const eep = {
	ok: true, mode: '10g-epon', pon_mode: '10g-epon',
	llid: { reg_mask: 1, en_mask: 1 },
	mpcp: { llid_mode: 0, reg_mask: 1, en_mask: 1, sync_time: 32, retry_times: 0, reg_flag: 3,
		olt_mac: '00:d0:d0:9d:00:00', llids: [ { index: 0, value: 0x83, enabled: 1, registered: 1 } ] },
	timer: { timeout: 5000, id: 1 }, queue: [ 32768, 32768, 32768, 32768 ], laser_mode: 0,
	fec: { enabled: 1, mode: 2, stats: [ 0x3683, 0 ] },
	enc: { mode: 5, key_on: [ 1, 1 ] },
	llid_ctrl: { traffic: 1, loopback: 0 },
	vlan: [ { port: 1, mode: 2, def_tpid: 0x8100, def_vid: 4092,
		entries: [ { old_tpid: 0x8100, old_vid: 100, new_tpid: 0x8100, new_vid: 200 } ] } ],
	mcast: { groups: [ { mac: '01:00:5e:7f:12:35', vid: 4094, ports: '0x2000010040', mcgid: 1, hw: '0x70' } ],
		arbs: [ { index: 4, dst: 6, w0: '0xc062' } ] },
	stats: { llid: 0, mpcp_mib: [ 0x0007b8a4 ], fec: [ 0x3683 ], port_eth: [], port_mpcp: [ 1 ], llid_eth: [], llid_mpcp: [] },
	oam: { running: true, protocol: 'EPON OAM', profile: 'CTC', oam_state: 'SEND_ANY', loid_auth: 'Idle',
		ctc30: true, rx_frames: 1086, tx_frames: 356, rejected: 17, tx_errors: 0, timeouts: 0 }
};
const epanels = epon.panels(est, eep);
assert.deepEqual(epanels.map(p => p.title),
	['EPON MPCP & LLID', 'EPON OAM', 'EPON encryption & FEC', 'EPON VLAN & multicast', 'EPON counters']);
assert.equal(epon.panels(est, eep, { counters: false }).length, 4);
const egrid = epon.grid(est, eep);
for (const field of ['EPON MPCP & LLID', 'EPON OAM', 'EPON encryption & FEC', 'EPON VLAN & multicast', 'EPON counters',
	'00:d0:d0:9d:00:00', 'SEND_ANY', 'HW CTC churning', 'enabled, mode 2', '8100/100 -> 8100/200',
	'01:00:5e:7f:12:35', '0xc062', '0007b8a4', '0x00000001'])
	assert.ok(egrid.includes(field), field);
assert.doesNotMatch(egrid, /undefined|NaN/);
assert.match(epon.grid(est, { ok: true }), /oamd\) is not running/);

const m = { running: 1, partitions: ['EROFS', 'SquashFS'].map((filesystem, i) => ({
	name: 'image' + i, bank: i ? 'B' : 'A', running: !!i, ok: true, filesystem,
	rootfs_dev: 'mtd' + (4 + 3 * i), rootfs: 12 << 20, image_span: 14 << 20, size: 47 << 20
})) };
const downloads = [];
const text = saturn.flash(m, (n, label) => { downloads.push(n); return label; }, '', '');
assert.deepEqual(downloads, ['image0', 'image1', 'all']);
assert.match(text, /Running bank B. Sysupgrade writes bank A/);
assert.match(text, /EROFS · mtd4 12 MiB/);
assert.match(text, /SquashFS · mtd7 12 MiB/);
m.partitions[1].committed = true;
const switchView = () => saturn.flash(m, () => '', '', '', p => 'select-' + p.bank);
assert.match(switchView(), /Next boot/);
assert.match(switchView(), /select-A/);
assert.doesNotMatch(switchView(), /select-B/);
m.partitions[0].ok = false;
assert.doesNotMatch(switchView(), /select-A/);
assert.match(saturn.flash({}, () => '', '', ''), /Do not flash/);
console.log('Saturn link and mixed-format flash component tests passed');
