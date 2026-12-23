// SPDX-License-Identifier: GPL-2.0-only
// Run with node tests/saturn/web.js [extracted-root/www/luci-static/resources]
'use strict';
const fs = require('node:fs');
const assert = require('node:assert/strict');
const dir = process.argv[2] || 'package/luci-app-gpon/htdocs/luci-static/resources';
const source = name => fs.readFileSync(dir + '/' + name + '.js', 'utf8');

for (const view of ['gpon/connection', 'gpon/flash', 'gpon/flash_map', 'status/include/15_gpon'])
	new Function(source('view/' + view));

String.prototype.format = function(...args) {
	return this.replace(/%s/g, () => args.shift());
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
s.signal = 'false';
assert.match(saturn.connection(s), /No light/);
s.saturn.pon = { family: 'epon', mode_name: '10G-EPON' };
assert.match(saturn.connection(s), /10G-EPON · Registered/);
assert.doesNotMatch(saturn.connection(s), /ONU ID/);
assert.doesNotMatch(saturn.connection({}), /O5|undefined|NaN/);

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
