// luci.gpon's on-demand tools — the U-Boot page, the flash and module-identity panels of Under the hood, the unit-env tools, the
// GPON › Flash page's flash map and jobs (W950), the calibration decode, the receiver limits, the learned MAC table (W909, TASKS #658
// W903 F3) and the ONT profile's export / import / remove (W1189, TASKS #734). rpcd loads luci.gpon at its
// start and keeps it for its whole life; these blocks are needed only while one of those pages is open, so the plugin loads THIS
// file on the first call of one of their methods (luci.gpon TOOLS block: lib_load, one memo) and HEAVY-IDLE drops it with the
// other libraries 120 s after LuCI's last use (W903 F3, measured: rpcd at rest 88 kB less anonymous memory, 3 M fewer
// instructions per rpcd start). The blocks are luci.gpon's, moved verbatim: their markers and PATHS lines are the ones the
// harnesses rewrite (luci_uboot_check.py, luci_live_check.py, luci_local_render.py, omci-utils-ng's *_rpc.py / goi_decode_test.py).
// What the blocks need of the plugin is handed in (H: the plugin's helpers and constants, the EXEC block's exec_argv /
// omng_doc / jparse / spawn_bg / tmp_new / tmp_free, every); the plugin's stubs call the returned functions by name.
// ⚠ A cache kept in a block (the clock registers, a slot_verify in flight, the MAC table's last answer) lives as long as this
//   module is loaded — after HEAVY-IDLE's release it is read again at the next use.
'use strict';

import { readfile, open, stat, statvfs, lsdir, mkdir, unlink, rename, chmod } from 'fs';
return function(H) {
// the plugin's helpers and constants (luci.gpon tools_helpers) in ONE declaration, lower-case first: a harness's
// `^const NAME = …;$` rewrite of a plugin constant then finds the plugin's own line only
const be32 = H.be32, crc32 = H.crc32, envmap = H.envmap, every = H.every, exec_argv = H.exec_argv, file_age = H.file_age,
	jparse = H.jparse, mono = H.mono, mt_num = H.mt_num, mt_table = H.mt_table, omng_doc = H.omng_doc, onu_reg = H.onu_reg, read_at = H.read_at,
	run = H.run, shellquote = H.shellquote, slot_names = H.slot_names, spawn_bg = H.spawn_bg, stamp = H.stamp,
	stamp_age = H.stamp_age, status = H.status, tmp_free = H.tmp_free, tmp_new = H.tmp_new, uptime = H.uptime, ONU = H.ONU,
	ONU_PROC = H.ONU_PROC, OPTIC = H.OPTIC, BIN_OMNG = H.BIN_OMNG;

// UBOOT-BEGIN
// The U-Boot page (TASKS #497; DESIGN_UBOOT_PAGE_497.md §5.1). EVERY env write goes through `config_onu uboot_set` (omci-utils-ng
// co_uboot_cmd.c: the write allow-list, the script templates, the same validation as the page, the W523 credential guard, ONE
// batch, read back, an undo file); this plugin never writes the env itself. DECISIONS D38 (user, 2026-10-18): inside the unit
// nothing is hidden from its owner — the credential variables (UBOOT_SECRETS) are sent WITH their values (`secrets[name].value`)
// and uboot_value answers them too; only the logger's export strips them.
//   uboot_state   { env: the non-secret CATALOGUE values, unknown: [ { name, length } ], secrets: { name: { present, length, value } },
//                   health: `config_onu uboot_state` (copies, base, the slots as config_onu's checker sees them, the undo
//                   names; W1189 §2 G5: no UCI facts — mib_file / omci_iop_mask in the env are unused_variable findings), slots: per
//                   slot its name and the uImage's build time (the verdict is health's),
//                   running_slot, ram_boot, cmdline, kernel_append, append_seen, undo: { present, when, names } }
//   uboot_value   '{"name"}'   one variable's value (the page's "Show" of an unknown variable; D38: a credential too)
//   uboot_apply   '{"changes":{"set":{name:value},"delete":[name]},"base":"8 hex","confirm":"uboot"}'   -> `config_onu uboot_set`
//   uboot_undo    '{"confirm":"uboot"}'   -> `config_onu uboot_undo`
// luci_uboot_check.py runs the block between UBOOT-BEGIN and UBOOT-GLUE in the target ucode, and the whole plugin with the
// UBOOT-PATHS constants pointed into a sandbox with a fake config_onu and fw_printenv.
// UBOOT-PATHS BEGIN (luci_uboot_check.py rewrites exactly these lines for its sandbox)
const UBOOT_CO = '/usr/sbin/config_onu';
const UBOOT_PRINTENV = '/usr/sbin/fw_printenv';
const UBOOT_UNDO = '/etc/omci-ng/uboot_undo';
const UBOOT_TMP = '/tmp';
const UBOOT_CMDLINE = '/proc/cmdline';
// UBOOT-PATHS END
// what our kernel APPENDS to U-Boot's bootargs: target/linux/lantiq/falcon/config-6.12 CONFIG_CMDLINE (CMDLINE_BOOL, no override).
// luci_uboot_check.py fails when the two differ (they did: mem=1016K@0x3f02000 here vs the kernel's 1008K@0x3f04000 since
// F-VPE1-RAM moved the window, so append_seen read false on every unit until #535)
const UBOOT_KERNEL_APPEND = 'rootfstype=erofs mem=63M mem=1008K@0x3f04000';
// the credential variables: sent with present + length + value (D38; until then name + present + length only, D12).
// luci_uboot_check.py: == gpon_uboot.js CATALOGUE's kind 'secret' names
const UBOOT_SECRETS = { nSerial: true, nPassword: true, gSerial: true, ethaddr: true, goi_config: true, goi_calibrated: true,
	sfp_a0_low_128: true, sfp_a2_info: true, sfp_snapshot: true, omci_loid: true, omci_lpwd: true, 'serial#': true, ssh_username: true,
	ssh_password: true, ssh_public_key: true };
// the non-secret variables whose VALUES the page receives. luci_uboot_check.py: == gpon_uboot.js CATALOGUE's other names
const UBOOT_KNOWN = [ 'bootdelay', 'baudrate', 'committed_image', 'image0_is_valid', 'image1_is_valid', 'max_kernel_size',
	'flashargs', 'addmisc', 'boot_image0', 'boot_image1', 'addip', 'addmtdparts0', 'addmtdparts1', 'kernel0_from_sf',
	'kernel1_from_sf', 'kernel0_from_sf_std', 'kernel1_from_sf_std', 'kernel0_offs', 'kernel1_offs', 'image0_addr', 'image1_addr', 'ram_addr', 'machtype', 'bootcmd',
	'flash_flash', 'select_image', 'boot_image', 'boot_image_err', 'preboot', 'ipaddr', 'netmask', 'gatewayip', 'serverip',
	'asc0', 'reboottry', 'rebootcause', 'mib_file', 'omci_iop_mask', 'ploam_emergency_stop_state', 'olt_type', 'sgmii_mode',
	'bertEnable', 'gDtiaGentEnable', 'is1PPS_mode', 'isTod_init', 'tx_fault_pin', 'temp_slope', 'temp_offset',
	'sfp_i2c_addr_eeprom_0', 'sfp_i2c_addr_eeprom_1', 'nDyingGaspEnable', 'nOntVersion', 'nOmcidVersion', 'image0_version', 'image1_version', 'image_name',
	'ver', 'fileaddr', 'filesize', 'ethact', 'ethprime', 'stdin', 'stdout', 'stderr', 'env_offs', 'env_offs_redund',
	'magic_addr', 'magic_val', 'act_img_addr', 'gphy0_phyaddr', 'gphy1_phyaddr', 'update_image0', 'update_image1',
	'update_openwrt', 'update_uboot', 'load_kernel', 'load_uboot', 'save_uboot', 'reset_uboot_env', 'net_nfs', 'nfsargs',
	'nfsoptions' ];
const UBOOT_PRX_KNOWN = [ 'commit_bank', 'active_bank', 'img_validA', 'img_validB', 'img_versionA', 'img_versionB',
	'img_activate', 'committ_bank', 'kernel_vol', 'rootfs_vol', 'rootfsname', 'bootcore_vol', 'bootcore', 'bootfile',
	'fullimage', 'console', 'console_en', 'cpuclk', 'mem', 'phym', 'mtdids', 'mtdparts', 'mtddevname', 'mtddevnum',
	'partition', 'netdev', 'rootpath', 'rst_cause', 'load', 'loadaddr', 'ramargs', 'flash_nfs', 'net_flash', 'net_ram',
	'tftp_boot', 'run_bootcore', 'run_bootcore_net', 'ubi_init', 'switchbankA', 'switchbankB', 'update', 'update_bootcore',
	'update_fullimage', 'reset_ddr_config', 'reset_sysconfig', 'reset_uboot_config', 'set_ngi_clk', 'uart_off_cmd',
	'uart_set_cmd', 'uart_set_preboot_cmd', 'uart_tod_cmd', 'uart_select', 'uart_select_preboot', 'lan0-xpcs-mode',
	'lan1-xpcs-mode', 'omci_output_packets', 'first_upgrade', 'flash_end', 'Serial_num', 'u-boot', 'total_db',
	'total_part', 'gateway' ];
const UBOOT_PRX_WRITABLE = {
	bootdelay: true, baudrate: true, ipaddr: true, netmask: true, gatewayip: true, serverip: true,
	console_en: true, uart_select: true, img_validA: true, img_validB: true, omci_iop_mask: true,
	omci_output_packets: true, 'lan0-xpcs-mode': true, 'lan1-xpcs-mode': true
};
const UBOOT_CHANGES_MAX = 16;          // co_uboot.h CU_MAXCH
const UBOOT_VALUE_MAX = 4096;

function is_saturn_nand() {
	return !!stat('/sys/class/saturn-pon/pon0/mode') || !!match(readfile('/proc/mtd') ?? '', /"ssb"/);
}

function is_prx300_nand() {
	return !is_saturn_nand() && (!!stat('/sys/class/ubi/ubi0') || !!match(readfile('/proc/mtd') ?? '', /"(system_sw|ubootconfigA)"/));
}

function uboot_name_ok(n) {
	return type(n) == 'string' && !!match(n, /^[A-Za-z0-9_][A-Za-z0-9_-]{0,62}$/);
}

// { set: { name: value }, delete: [ name ] } -> null, or why it is refused (nothing is started for a refused request)
function uboot_changes_error(ch) {
	if (type(ch) != 'object')
		return 'changes must be an object';
	const set = ch.set ?? {}, del = ch['delete'] ?? [];
	if (type(set) != 'object' || type(del) != 'array')
		return 'changes.set must be an object and changes.delete an array';
	const seen = {};
	let n = 0;
	for (let k in keys(set)) {
		if (!uboot_name_ok(k))
			return sprintf('%s is not a variable name', k);
		const v = set[k];
		if (type(v) != 'string' || length(v) == 0 || length(v) > UBOOT_VALUE_MAX)
			return sprintf('the value of %s must be a non-empty string of at most %d bytes', k, UBOOT_VALUE_MAX);
		for (let i = 0; i < length(v); i++) {
			const c = ord(v, i);
			if (c < 32 || c == 127)
				return sprintf('the value of %s holds a control character', k);
		}
		seen[k] = true;
		n++;
	}
	for (let k in del) {
		if (!uboot_name_ok(k))
			return sprintf('%s is not a variable name', '' + k);
		if (seen[k])
			return sprintf('%s is both set and deleted', k);
		seen[k] = true;
		n++;
	}
	if (n == 0)
		return 'no change';
	if (n > UBOOT_CHANGES_MAX)
		return sprintf('at most %d variables per change', UBOOT_CHANGES_MAX);
	return null;
}

// the batch file config_onu uboot_set reads: NAME=VALUE (set) and NAME (delete), one per line
function uboot_batch_text(ch) {
	let t = '';
	for (let k in sort(keys(ch.set ?? {})))
		t += k + '=' + ch.set[k] + '\n';
	for (let k in (ch['delete'] ?? []))
		t += k + '\n';
	return t;
}

// config_onu uboot_set / uboot_undo stdout -> { status: first line, errors: [ "code[:arg]" ] }
function uboot_parse_result(out) {
	const lines = filter(split(out ?? '', '\n'), (l) => l != '');
	const errors = [];
	for (let l in lines) {
		const m = match(l, /^finding error ([a-z0-9_]+(:[A-Za-z0-9_]+)?)$/);
		if (m)
			push(errors, m[1]);
	}
	return { status: length(lines) ? lines[0] : '', errors: errors };
}

// fw_printenv output -> { env: known non-secret values, unknown: [ { name, length } ], secrets: { name: { present, length, value } } }
function uboot_split_env(text) {
	const env = {}, unknown = [], secrets = {}, known = {};
	for (let k in UBOOT_KNOWN)
		known[k] = true;
	if (is_prx300_nand())
		for (let k in UBOOT_PRX_KNOWN)
			known[k] = true;
	for (let k in keys(UBOOT_SECRETS))
		secrets[k] = { present: false, length: 0, value: null };
	for (let line in split(text ?? '', '\n')) {
		const i = index(line, '=');
		if (i <= 0)
			continue;
		const k = substr(line, 0, i), v = substr(line, i + 1);
		if (UBOOT_SECRETS[k])
			secrets[k] = { present: true, length: length(v), value: v };
		else if (known[k])
			env[k] = v;
		else
			push(unknown, { name: k, length: length(v) });
	}
	return { env: env, unknown: unknown, secrets: secrets };
}

// the undo file's variable names (its values stay on the unit; the page shows names and when)
function uboot_undo_names(text) {
	const out = [];
	for (let l in split(text ?? '', '\n')) {
		if (l == '' || substr(l, 0, 1) == '#')
			continue;
		const i = index(l, '=');
		push(out, (i < 0) ? l : substr(l, 0, i));
	}
	return out;
}

function uboot_confirm_error(confirm) {
	return (confirm === 'uboot') ? null : 'confirm must be "uboot"';
}
// UBOOT-GLUE
function uboot_exec(args, secs) {
	return exec_argv(UBOOT_CO, args, { secs: secs });
}

function prx_read_str(p) {
	const t = readfile(p);
	return (t == null) ? null : trim(split(t, '\n')[0]);
}

function prx_read_int(p) {
	const s = prx_read_str(p);
	return (s != null && match(s, /^[0-9]+$/)) ? +s : null;
}

function prx_ubi_info() {
	const mtds = [];
	const mnames = filter(lsdir('/sys/class/mtd') ?? [], (n) => !!match(n, /^mtd[0-9]+$/));
	sort(mnames, (a, b) => (+substr(a, 3)) - (+substr(b, 3)));
	let flash_size = 0, running_off = 0;
	for (let d in mnames) {
		const p = '/sys/class/mtd/' + d;
		const sz = prx_read_int(p + '/size') ?? 0;
		const off_raw = prx_read_int(p + '/offset');
		const off = (off_raw != null) ? off_raw : running_off;
		running_off = off + sz;
		flash_size += sz;
		push(mtds, {
			id: +substr(d, 3),
			dev: d,
			name: prx_read_str(p + '/name') ?? '',
			offset: off,
			size: sz,
			erasesize: prx_read_int(p + '/erasesize') ?? 0,
			writesize: prx_read_int(p + '/writesize') ?? 0,
			oobsize: prx_read_int(p + '/oobsize') ?? 0,
			flags: prx_read_str(p + '/flags'),
			type: prx_read_str(p + '/type') ?? 'nand',
			bad_blocks: prx_read_int(p + '/bad_blocks') ?? 0,
			bbt_blocks: prx_read_int(p + '/bbt_blocks') ?? 0,
			corrected_bits: prx_read_int(p + '/corrected_bits') ?? 0,
			ecc_failures: prx_read_int(p + '/ecc_failures') ?? 0,
			ecc_step_size: prx_read_int(p + '/ecc_step_size') ?? 0,
			ecc_strength: prx_read_int(p + '/ecc_strength') ?? 0
		});
	}
	const uroot = '/sys/class/ubi/ubi0';
	const ubi = stat(uroot) ? {
		mtd_num: prx_read_int(uroot + '/mtd_num'),
		total_eraseblocks: prx_read_int(uroot + '/total_eraseblocks') ?? 0,
		avail_eraseblocks: prx_read_int(uroot + '/avail_eraseblocks') ?? 0,
		bad_peb_count: prx_read_int(uroot + '/bad_peb_count') ?? 0,
		reserved_for_bad: prx_read_int(uroot + '/reserved_for_bad') ?? 0,
		max_ec: prx_read_int(uroot + '/max_ec') ?? 0,
		min_io_size: prx_read_int(uroot + '/min_io_size') ?? 0,
		leb_size: 0
	} : null;
	const vols = [], by_name = {};
	const vnames = filter(lsdir('/sys/class/ubi') ?? [], (n) => !!match(n, /^ubi0_[0-9]+$/));
	sort(vnames, (a, b) => (+substr(a, 5)) - (+substr(b, 5)));
	for (let vn in vnames) {
		const p = '/sys/class/ubi/' + vn;
		const nm = prx_read_str(p + '/name') ?? '';
		const rebs = prx_read_int(p + '/reserved_ebs') ?? 0;
		const leb = prx_read_int(p + '/usable_eb_size') ?? 0;
		const db = prx_read_int(p + '/data_bytes') ?? 0;
		if (ubi && leb > 0 && ubi.leb_size == 0)
			ubi.leb_size = leb;
		const v = {
			vol: vn,
			id: +substr(vn, 5),
			name: nm,
			type: prx_read_str(p + '/type') ?? 'dynamic',
			data_bytes: db,
			reserved_ebs: rebs,
			usable_eb_size: leb,
			size: rebs * leb,
			corrupted: (prx_read_int(p + '/corrupted') ?? 0) != 0,
			upd_marker: (prx_read_int(p + '/upd_marker') ?? 0) != 0
		};
		push(vols, v);
		if (nm != '')
			by_name[nm] = v;
	}
	if (ubi)
		ubi.volumes_count = length(vols);
	const slots = [];
	for (let s = 0; s < 2; s++) {
		const bch = (s == 0) ? 'A' : 'B';
		const kv = by_name['kernel' + bch], rv = by_name['rootfs' + bch], bv = by_name['bootcore' + bch];
		const present = !!(kv && rv);
		let ksize = null, kname = null, ktime = null, rsize = null, ok = false, reason = null;
		if (!kv || !rv) {
			reason = 'missing_volume';
		} else if (!bv || (bv.data_bytes ?? 0) <= 0) {
			reason = 'missing_bootcore';
		} else if (kv.corrupted || rv.corrupted || bv.corrupted) {
			reason = 'corrupted_volume';
		} else {
			const kh = read_at('/dev/' + kv.vol, 0, 64);
			if (!kh || length(kh) < 64 || be32(kh, 0) != 0x27051956) {
				reason = 'bad_kernel_magic';
			} else {
				ktime = be32(kh, 8);
				ksize = be32(kh, 12);
				let raw_name = substr(kh, 32, 32);
				const z = index(raw_name, chr(0));
				if (z >= 0)
					raw_name = substr(raw_name, 0, z);
				kname = trim(raw_name);
				const rh = read_at('/dev/' + rv.vol, 0, 1028);
				const is_sqfs = rh && length(rh) >= 4 && (substr(rh, 0, 4) == 'hsqs' || substr(rh, 0, 4) == 'sqsh');
				const is_erofs = rh && length(rh) >= 1028 && substr(rh, 1024, 4) == '\xe2\xe1\xf5\xe0';
				if (!is_sqfs && !is_erofs) {
					reason = 'bad_rootfs_magic';
				} else {
					rsize = rv.data_bytes;
					ok = true;
				}
			}
		}
		push(slots, {
			slot: s,
			bank: bch,
			present: present,
			kvol: kv ? kv.vol : null,
			rvol: rv ? rv.vol : null,
			bvol: bv ? bv.vol : null,
			size: (kv ? kv.size : 0) + (rv ? rv.size : 0),
			span: (kv ? kv.data_bytes : 0) + (rv ? rv.data_bytes : 0),
			kernel: ksize,
			rootfs: rsize,
			name: kname,
			time: ktime,
			ok: ok,
			kind: ok ? 'ours' : (present ? 'bad' : 'absent'),
			reason: reason
		});
	}
	return { mtds, flash_size, ubi, vols, by_name, slots };
}

function prx_uboot_health(info) {
	const r = exec_argv(UBOOT_PRINTENV, [], { err: true });
	const out = r.out ?? '', err = r.err ?? '';
	const readable = (r.rc == 0 && length(out) > 0);
	const bad_crc = !!match(out + '\n' + err, /Bad CRC/);
	const copies = [];
	const cfg = readfile('/etc/fw_env.config') ?? '';
	const envs = [];
	for (let l in split(cfg, '\n')) {
		l = trim(l);
		if (l == '' || substr(l, 0, 1) == '#')
			continue;
		const m = match(l, /^(\/dev\/mtd[0-9]+)\s+(0x[0-9a-fA-F]+|[0-9]+)\s+(0x[0-9a-fA-F]+|[0-9]+)/);
		if (m)
			push(envs, { path: m[1], off: +m[2], len: +m[3] });
	}
	let identical = null;
	if (length(envs) >= 2) {
		const a = read_at(envs[0].path, envs[0].off, envs[0].len);
		const b = read_at(envs[1].path, envs[1].off, envs[1].len);
		if (a != null && b != null && length(a) == envs[0].len && length(b) == envs[1].len)
			identical = (length(a) > 5 && length(b) > 5) ? (substr(a, 5) == substr(b, 5)) : (a == b);
	}
	for (let i = 0; i < length(envs); i++)
		push(copies, { index: i, active: i == 0, crc_ok: readable && !bad_crc });
	const slots = [];
	for (let ps in info.slots) {
		push(slots, {
			slot: ps.slot,
			present: ps.present,
			dev: ps.kvol,
			rootfs_dev: ps.rvol,
			bootcore_dev: ps.bvol,
			size: ps.size,
			kernel: ps.kernel,
			rootfs: ps.rootfs,
			name: ps.name,
			time: ps.time,
			ok: ps.ok,
			kind: ps.kind,
			reason: ps.reason
		});
	}
	return {
		readable: readable,
		error: readable ? null : sprintf('fw_printenv rc %d', r.rc),
		base: sprintf('%08x', crc32(out)),
		redundant: length(envs) >= 2,
		identical: identical,
		bad_crc: bad_crc,
		used: length(out),
		total: length(envs) ? envs[0].len : 16384,
		copies: copies,
		slots: slots
	};
}

// one slot as the page draws it: config_onu's checker's verdict (`uboot_state`'s slots: ok, kind, reason, name, kernel — the ONE
// bootability rule of the image, W909 / W903 F13: this plugin had a second checker in ucode) and the uImage's build time, which only
// the 64-byte header holds (the page's "built …")
function uboot_slot_view(s) {
	const r = { slot: s.slot, present: !!s.present, dev: s.dev, size: s.size, name: s.name,
		ok: s.ok === true, kernel: s.kernel, kind: s.kind, reason: s.reason };
	if (s.time != null)
		r.time = s.time;
	if (s.rootfs != null)
		r.rootfs = s.rootfs;
	if (s.rootfs_dev != null)
		r.rootfs_dev = s.rootfs_dev;
	if (s.bootcore_dev != null)
		r.bootcore_dev = s.bootcore_dev;
	if (r.time != null || !s.present || type(s.dev) != 'string' || !match(s.dev, /^mtd[0-9]+$/))
		return r;
	const h = read_at('/dev/' + s.dev, 0, 64);
	if (h && length(h) == 64 && be32(h, 0) == 0x27051956)
		r.time = be32(h, 8);
	return r;
}

// config_onu's `uboot_state` document (the env's health, the two slots as its checker sees them, …) or { readable: false, error }
function uboot_health() {
	if (is_prx300_nand())
		return prx_uboot_health(prx_ubi_info());
	const r = uboot_exec([ 'uboot_state' ], 30);
	const h = jparse(trim(r.out));
	return (type(h) == 'object') ? h : { readable: false, error: sprintf('config_onu uboot_state: rc %d', r.rc) };
}

// the ONU page's partition switch: which slot boots, which one is committed, and whether the OTHER one is bootable — config_onu's
// verdict (uboot_health; other_reason = its reason code, other_kind = ours / stock / empty / bad / absent: the page words them)
function saturn_mtd_info() {
	const info = prx_ubi_info(), by_mtd = {}, slots = [];
	for (let m in info.mtds)
		by_mtd[m.name] = m;
	for (let s = 0; s < 2; s++) {
		const bank = s ? 'B' : 'A';
		const k = by_mtd['Kernel' + bank], r = by_mtd['Rootfs' + bank], d = by_mtd['Dtb' + bank];
		const present = !!(k && r && d);
		const kh = k ? read_at('/dev/' + k.dev, 0, 64) : null;
		const rh = r ? read_at('/dev/' + r.dev, 0, 1064) : null;
		const dh = d ? read_at('/dev/' + d.dev, 0, 8) : null;
		let reason = null, name = null, ks = null, rs = null, ds = null, kt = null;
		const stock = rh && substr(rh, 0, 4) == 'UBI#';
		const ero = rh && length(rh) >= 1064 && be32(rh, 1024) == 0xe2e1f5e0;
		const fs = stock ? 'UBI' : ero ? 'EROFS' : rh && substr(rh, 0, 4) == 'hsqs' ? 'SquashFS' : null;
		if (!present)
			reason = 'missing_partition';
		else if (!kh || length(kh) != 64 || be32(kh, 0) != 0x27051956)
			reason = 'bad_kernel_magic';
		else if (!dh || length(dh) != 8 || be32(dh, 0) != 0xd00dfeed)
			reason = 'bad_dtb_magic';
		else {
			name = trim(split(substr(kh, 32, 32), chr(0))[0]);
			ks = 64 + be32(kh, 12);
			kt = be32(kh, 8);
			ds = be32(dh, 4);
			if (ks <= 64 || ks > k.size || ds < 40 || ds > d.size)
				reason = 'invalid_size';
			else if (match(name, /^Saturn-/) && name != 'Saturn-' + bank + ' mtdblock' + r.id + (ero ? ' erofs' : ''))
				reason = 'slot_mismatch';
			else if (stock)
				reason = 'ubi_root';
			else if (ero) {
				const blocks = ord(rh, 1060) + (ord(rh, 1061) << 8);
				if (ord(rh, 1036) != 12 || ord(rh, 1062) || ord(rh, 1063) || !blocks || blocks * 4096 > r.size)
					reason = 'invalid_size';
				else
					rs = blocks * 4096;
			}
			else if (!rh || length(rh) < 96 || substr(rh, 0, 4) != 'hsqs')
				reason = 'bad_rootfs_magic';
			else {
				// SquashFS bytes_used is little endian u64, not the MTD capacity.
				rs = ord(rh, 40) + (ord(rh, 41) << 8) + (ord(rh, 42) << 16) + (ord(rh, 43) << 24);
				if (be32(rh, 44) || rs < 96 || rs > r.size) {
					reason = 'invalid_size';
					rs = null;
				}
			}
		}
		push(slots, {
			slot: s, bank: bank, present: present, ok: reason == null,
			kind: !present ? 'absent' : (reason == 'ubi_root' ? 'ubi' : (reason ? 'bad' : 'ours')),
			reason: reason, filesystem: fs, name: name, kernel: ks, kernel_time: kt, rootfs: rs, dtb: ds,
			size: (d ? d.size : 0) + (k ? k.size : 0) + (r ? r.size : 0),
			span: reason ? null : ds + ks + rs,
			kvol: k ? k.dev : null, rvol: r ? r.dev : null, bvol: d ? d.dev : null,
			offset: d ? d.offset : null
		});
	}
	return { mtds: info.mtds, by_mtd: by_mtd, ubi: info.ubi, vols: info.vols, slots: slots };
}

function saturn_next_bank() {
	const v = trim(run('/sbin/saturn-slot status'));
	return (v == 'A' || v == 'B') ? 'bank' + v : null;
}

function slot_state() {
	const s = slot_names();
	if (is_saturn_nand()) {
		const info = saturn_mtd_info();
		const cur = s.current;
		const oth = s.other;
		const oidx = (oth == 'bankB') ? 1 : 0;
		const ps = oth ? info.slots[oidx] : null;
		return {
			platform: 'saturn',
			flash: !!(cur && s.flash),
			current: cur,
			other: oth,
			single: false,
			committed: saturn_next_bank(),
			image0_is_valid: info.slots[0].ok ? 'true' : 'false',
			image1_is_valid: info.slots[1].ok ? 'true' : 'false',
			other_ok: !!(ps && ps.ok),
			other_name: ps ? ps.name : null,
			other_kind: ps ? ps.kind : 'absent',
			other_reason: (ps && !ps.ok) ? (ps.reason || 'not bootable') : null
		};
	}
	if (s.current == 'bankA' || s.current == 'bankB') {
		const env = envmap(run(UBOOT_PRINTENV + ' commit_bank active_bank img_validA img_validB img_versionA img_versionB'));
		const cb = env.commit_bank ?? env.active_bank ?? null;
		const cur_b = (s.current == 'bankB') ? 'B' : 'A';
		const ob = (s.other == 'bankB') ? 'B' : 'A';
		const cidx = (cur_b == 'B') ? 1 : 0;
		const oidx = (ob == 'B') ? 1 : 0;
		const info = prx_ubi_info();
		const cps = info.slots[cidx];
		const ps = info.slots[oidx];
		const cvalid = (cur_b == 'B') ? (env.img_validB == 'true') : (env.img_validA == 'true');
		const ovalid = (ob == 'B') ? (env.img_validB == 'true') : (env.img_validA == 'true');
		const over = (ob == 'B') ? (env.img_versionB ?? null) : (env.img_versionA ?? null);
		const cur_ok = !!(cvalid && cps && cps.ok);
		const ok = !!(ovalid && ps && ps.ok);
		return {
			flash: s.flash,
			current: s.flash ? s.current : 'ram',
			other: s.other,
			single: false,
			committed: cb ? 'bank' + cb : null,
			image0_is_valid: env.img_validA ?? null,
			image1_is_valid: env.img_validB ?? null,
			cur_ok: cur_ok,
			cur_reason: !cvalid ? 'not marked valid' : (cps && !cps.ok ? (cps.reason || 'not bootable') : null),
			other_ok: ok,
			other_name: over || (ps ? ps.name : null),
			other_kind: (ps && ps.ok) ? 'ours' : (ps && ps.present ? 'bad' : 'absent'),
			other_reason: !ovalid ? 'not marked valid' : (ps && !ps.ok ? (ps.reason || 'not bootable') : null)
		};
	}
	const env = envmap(run(UBOOT_PRINTENV + ' bootcmd committed_image image0_is_valid image1_is_valid'));
	// a bootcmd that starts one slot directly: committed_image is not read
	const direct = match(env.bootcmd ?? '', /^run boot_image([01])$/);
	const r = {
		flash: s.flash,
		current: s.flash ? s.current : 'ram',
		other: s.other,
		single: s.single,                                      // the single-slot layout — no other slot
		committed: direct ? 'image' + direct[1] : env.committed_image != null ? 'image' + env.committed_image : null,
		image0_is_valid: env.image0_is_valid,
		image1_is_valid: env.image1_is_valid,
		other_ok: false,
		other_kind: 'absent',
		other_reason: s.single ? 'single_slot' : null
	};
	if (s.other) {
		const n = (s.other == 'image0') ? 0 : 1;
		const f = filter(uboot_health().slots ?? [], (x) => type(x) == 'object' && x.slot === n)[0];
		if (f && f.present) {
			r.other_ok = f.ok === true;
			r.other_name = f.name || null;
			r.other_kind = f.kind;
			r.other_reason = r.other_ok ? null : (f.reason || null);
		}
	}
	return r;
}

function uboot_state() {
	const is_sat = is_saturn_nand();
	const is_prx = is_prx300_nand();
	if (is_sat) {
		const info = saturn_mtd_info();
		const sl = slot_names();
		const cmdline = trim(readfile(UBOOT_CMDLINE) ?? '');
		const rslot = (sl.current == 'bankB') ? 1 : 0;
		const slots = [];
		for (let s in info.slots)
			push(slots, uboot_slot_view(s));
		return {
			ok: false,
			platform: 'saturn',
			env: {},
			unknown: [],
			secrets: {},
			health: { readable: false, redundant: true, slots: info.slots, error: 'Saturn U-Boot env editing is read-only from Linux' },
			slots: slots,
			running_slot: rslot,
			ram_boot: false,
			cmdline: cmdline,
			kernel_append: '',
			append_seen: true,
			undo: { present: false }
		};
	}
	const e = uboot_split_env(exec_argv(UBOOT_PRINTENV, []).out);
	const health = uboot_health();
	const sl = slot_names();
	const slots = [];
	for (let s in (health.slots ?? []))
		push(slots, uboot_slot_view(s));
	const cmdline = trim(readfile(UBOOT_CMDLINE) ?? '');
	const n = length(UBOOT_KERNEL_APPEND);
	const st = stat(UBOOT_UNDO);
	let rslot = null;
	if (sl.flash) {
		if (sl.current == 'image0' || sl.current == 'bankA') rslot = 0;
		else if (sl.current == 'image1' || sl.current == 'bankB') rslot = 1;
	}
	return {
		ok: !!health.readable,
		platform: is_prx ? 'prx300' : 'falcon',
		env: e.env,
		unknown: e.unknown,
		secrets: e.secrets,
		health: health,
		slots: slots,
		running_slot: rslot,
		ram_boot: !sl.flash,
		cmdline: cmdline,                                     // D38: as the kernel got it (ethaddr= included)
		kernel_append: is_prx ? '' : UBOOT_KERNEL_APPEND,
		append_seen: is_prx ? true : (length(cmdline) >= n && substr(cmdline, length(cmdline) - n) == UBOOT_KERNEL_APPEND),
		undo: (!is_prx && st) ? { present: true, when: st.mtime, names: uboot_undo_names(readfile(UBOOT_UNDO)) } : { present: false }
	};
}

// a name: 1-64 characters, no '=' or blank, and never a leading '-' (W1034 F7: fw_printenv took "-l/DIR" as its lock option)
function uboot_value(name) {
	if (type(name) != 'string' || !match(name, /^[^-=[:space:]][^=[:space:]]{0,63}$/))
		return { ok: false, error: 'not a variable name' };
	const r = exec_argv(UBOOT_PRINTENV, [ '-n', name ]);
	return (r.rc == 0) ? { ok: true, name: name, value: replace(r.out, /\n$/, '') } : { ok: false, error: (r.rc < 0) ? 'cannot run fw_printenv' : 'not set' };
}

function uboot_result(r) {
	const res = uboot_parse_result(r.out);
	return { ok: r.rc == 0, rc: r.rc, status: res.status, errors: res.errors, state: uboot_state() };
}

function prx_uboot_val_ok(k, v) {
	if (!UBOOT_PRX_WRITABLE[k])
		return false;
	if (k == 'bootdelay')
		return !!match(v, /^-?[0-9]+$/) && (+v >= -2 && +v <= 60);
	if (k == 'baudrate')
		return index([ '9600', '19200', '38400', '57600', '115200' ], v) >= 0;
	if (k == 'console_en')
		return v == '0' || v == '1';
	if (k == 'uart_select')
		return v == 'off' || v == 'tod';
	if (k == 'img_validA' || k == 'img_validB')
		return v == 'true' || v == 'false';
	if (k == 'ipaddr' || k == 'netmask' || k == 'gatewayip' || k == 'serverip')
		return !!match(v, /^([0-9]{1,3}\.){3}[0-9]{1,3}$/);
	if (k == 'omci_iop_mask')
		return !!match(v, /^[0-9]+$/);
	return !!match(v, /^[A-Za-z0-9_.:-]+$/);
}

function prx_uboot_apply(changes, base) {
	const set = { ...(changes.set ?? {}) };
	let del = [ ...(changes['delete'] ?? []) ];
	const errs = [];
	for (let k in keys(set)) {
		if (!UBOOT_PRX_WRITABLE[k])
			push(errs, 'not_allowed:' + k);
		else if (!prx_uboot_val_ok(k, set[k]))
			push(errs, 'bad_value:' + k);
	}
	for (let k in del) {
		if (!UBOOT_PRX_WRITABLE[k])
			push(errs, 'not_allowed:' + k);
	}
	if (length(errs))
		return { ok: false, rc: 3, status: 'refused', errors: errs, state: uboot_state() };
	const cur_h = uboot_health();
	if (!cur_h.readable || cur_h.base !== base)
		return { ok: false, rc: 2, status: 'base_mismatch', errors: [ 'base_mismatch' ], state: uboot_state() };
	const has_us = exists(set, 'uart_select') || index(del, 'uart_select') >= 0;
	const has_ce = exists(set, 'console_en') || index(del, 'console_en') >= 0;
	if (has_us && !has_ce) {
		set.console_en = (set.uart_select == 'off' || set.uart_select == 'tod') ? '0' : '1';
	} else if (has_ce && !has_us) {
		if (set.console_en == '0') {
			set.uart_select = 'off';
			del = filter(del, (k) => k != 'uart_select');
		} else {
			delete set.uart_select;
			if (index(del, 'uart_select') < 0)
				push(del, 'uart_select');
		}
	}
	const tmp = tmp_new(UBOOT_TMP, 'uboot');
	if (!tmp)
		return { ok: false, rc: -1, status: 'cannot create temporary directory', errors: [], state: uboot_state() };
	const file = tmp + '/script';
	let txt = '';
	for (let k in sort(keys(set)))
		txt += k + ' ' + set[k] + '\n';
	for (let k in del)
		txt += k + '\n';
	const f = open(file, 'w');
	let wrote = false;
	if (f) {
		chmod(file, 0600);
		wrote = f.write(txt) == length(txt);
		f.close();
	}
	const r = wrote ? exec_argv('/usr/sbin/fw_setenv', [ '-s', file ], { err: true, secs: 20 }) : null;
	tmp_free(tmp);
	if (!r || r.rc != 0)
		return { ok: false, rc: r ? r.rc : -1, status: r ? trim(r.err || r.out || 'fw_setenv failed') : 'write failed', errors: [], state: uboot_state() };
	const rb = envmap(exec_argv(UBOOT_PRINTENV, [], { secs: 5 }).out);
	const verrs = [];
	for (let k in keys(set))
		if (rb[k] !== set[k])
			push(verrs, 'verify:' + k);
	for (let k in del)
		if (exists(rb, k))
			push(verrs, 'verify_delete:' + k);
	const ok = (length(verrs) == 0);
	if (ok && (has_us || has_ce))
		uboot_exec([ 'prx_console', 'init' ], 5);
	return { ok: ok, rc: ok ? 0 : 4, status: ok ? 'ok' : 'verify_failed', errors: verrs, state: uboot_state() };
}

function uboot_apply(changes, base, confirm) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	const ce = uboot_confirm_error(confirm);
	if (ce)
		return { ok: false, error: ce };
	if (type(base) != 'string' || !match(base, /^[0-9a-f]{8}$/))
		return { ok: false, error: 'base must be the 8 hex digits uboot_state returned' };
	const e = uboot_changes_error(changes);
	if (e)
		return { ok: false, error: e };
	if (is_prx300_nand())
		return prx_uboot_apply(changes, base);
	const tmp = tmp_new(UBOOT_TMP, 'uboot');
	if (!tmp)
		return { ok: false, error: 'cannot create a temporary directory' };
	const file = tmp + '/changes';
	const f = open(file, 'w');
	let wrote = false;
	if (f) {
		chmod(file, 0600);
		const t = uboot_batch_text(changes);
		wrote = f.write(t) == length(t);
		wrote = f.close() && wrote;     // (the close is part of the write: a full /tmp may show only there)
	}
	const r = wrote ? uboot_exec([ 'uboot_set', file, base ], 60) : null;
	tmp_free(tmp);
	if (!r)
		return { ok: false, error: 'cannot write the change file' };
	return uboot_result(r);
}

function uboot_undo(confirm) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	const ce = uboot_confirm_error(confirm);
	if (ce)
		return { ok: false, error: ce };
	if (is_prx300_nand())
		return { ok: false, rc: 1, status: 'undo is not supported on PRX126 NAND', errors: [], state: uboot_state() };
	return uboot_result(uboot_exec([ 'uboot_undo' ], 60));
}
// UBOOT-END
// SLOT-INSPECT-BEGIN (TASKS #498 phase 4; DESIGN_LIVE_PAGES_498.md §17.1, IMPL_SLOT_INSPECT.md). The flash panel's "Inspect":
// `omng slot_inspect` reads ONE slot's mtd char device read-only (uImage + the kernel's full data CRC, the rootfs superblock,
// four identity files, the package list) — 1-2 s of CPU on the unit, so it runs ON DEMAND only, never polled. The answer is
// cached in SI_CACHE per slot and KEY: the uImage header CRC + a CRC of the rootfs superblock bytes at both places a rootfs
// may start (so a rewritten slot is never served from the cache even when its kernel did not change); a second look is instant.
// slot_inspect_rpc.py runs this block in the target ucode under qemu against a sandbox.
//   ubus call luci.gpon slot_inspect '{"slot":0|1,"force":false}'   { slot, dev, key, cached, age_s, doc } — doc = the omci-ng/1
//        document (tool slot_inspect); { error: 'bad_args' | 'no_slot' | 'timeout' | 'failed', slot?, rc? }
// SLOT-INSPECT-PATHS BEGIN (slot_inspect_rpc.py rewrites exactly these lines)
const SI_BIN = '/usr/sbin/omng';
const SI_CACHE = '/tmp/omci-ng';
const SI_DEVDIR = '/dev';
const SI_TIMEOUT = 60;
// SLOT-INSPECT-PATHS END
// the mtd device holding the whole slot (0 / 1): the plugin's slot_names(), the one reader of the layout (W1353)
function si_slot_dev(slot) {
	return slot_names().devs[slot];
}

function si_read(dev, off, len) {
	return read_at(SI_DEVDIR + '/' + dev, off, len);
}

// the cache key: "<uImage header CRC>-<CRC of the first 1152 bytes at both rootfs positions>", or "noimage"
function si_key(dev) {
	const h = si_read(dev, 0, 64);
	if (!h || length(h) < 64 || be32(h, 0) != 0x27051956)
		return 'noimage';
	const kend = 64 + be32(h, 12);
	let sb = '';
	for (let off in [ kend, (kend + 0xFFFF) & ~0xFFFF ])
		sb += si_read(dev, off, 1152) ?? '';
	return sprintf('%08x-%08x', be32(h, 4), crc32(sb));
}

function si_cache_name(slot, key) {
	return sprintf('%s/slot_inspect.%d.%s.json', SI_CACHE, slot, key);
}

function slot_inspect(slot, force) {
	if (slot !== 0 && slot !== 1)
		return { error: 'bad_args' };
	let dev, rootfs_dev = null, key, argv;
	if (is_prx300_nand()) {
		const ps = prx_ubi_info().slots[slot];
		if (!ps || !ps.kvol || !ps.rvol)
			return { error: 'no_slot', slot: slot };
		dev = ps.kvol;
		rootfs_dev = ps.rvol;
		const kh = si_read(dev, 0, 64);
		const rh = si_read(rootfs_dev, 0, 1152);
		key = (!kh || length(kh) < 64 || be32(kh, 0) != 0x27051956) ? 'noimage'
			: sprintf('%08x-%08x', be32(kh, 4), crc32(rh ?? ''));
		argv = [ 'slot_inspect', '--slot', '' + slot, '--rootfs', SI_DEVDIR + '/' + rootfs_dev, SI_DEVDIR + '/' + dev ];
	} else {
		dev = si_slot_dev(slot);
		if (!dev)
			return { error: 'no_slot', slot: slot };
		key = si_key(dev);
		argv = [ 'slot_inspect', '--slot', '' + slot, SI_DEVDIR + '/' + dev ];
	}
	const cache = si_cache_name(slot, key);
	if (!force) {
		const d = jparse(readfile(cache));
		if (type(d) == 'object' && d.tool == 'slot_inspect' && type(d.slot_inspect) == 'object') {
			const st = stat(cache);
			return { slot: slot, dev: dev, ...(rootfs_dev ? { rootfs_dev: rootfs_dev } : {}), key: key, cached: true, age_s: stamp_age(cache, st), doc: d };
		}
	}
	const r = omng_doc(SI_BIN, argv, 'slot_inspect', SI_TIMEOUT);
	const d = r.d, out = r.out;
	if (d == null || type(d.slot_inspect.errors) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', slot: slot, rc: r.rc };
	// cached only when complete: a timeout or a failed read is worth another try
	const errs = d.slot_inspect.errors;
	if (index(errs, 'timeout') < 0 && index(errs, 'read_failed') < 0 && index(errs, 'open_failed') < 0) {
		if (!stat(SI_CACHE))
			mkdir(SI_CACHE, 0755);
		for (let n in (lsdir(SI_CACHE) ?? []))                // one answer per slot: the older keys go
			if (index(n, sprintf('slot_inspect.%d.', slot)) == 0)
				unlink(SI_CACHE + '/' + n);
		const tmp = cache + '.tmp';
		const f = open(tmp, 'w');
		if (f) {
			const w = f.write(out), closed = f.close();
			if (w != length(out) || !closed || !rename(tmp, cache))
				unlink(tmp);
			else
				stamp(cache);
		}
	}
	return { slot: slot, dev: dev, ...(rootfs_dev ? { rootfs_dev: rootfs_dev } : {}), key: key, cached: false, age_s: 0, doc: d };
}
// SLOT-INSPECT-END

// UBOOT-INSPECT-BEGIN (TASKS #531 item 16; IMPL_UBOOT_INSPECT.md). The Flash section's U-Boot inspector — READ-ONLY: no U-Boot is
// ever written by any page (decided). `omng uboot_inspect` reads U-Boot's partition (the mtd at flash offset 0, registered
// READ-ONLY from U-Boot's mtdparts "ro") whole, O_RDONLY: size, used bytes, md5/sha256, the version banner, toolchain/board/build
// strings and the COMPILED-IN default environment. This block adds the RUNNING env (the same `fw_printenv` read as uboot_state,
// never a write) compared with those defaults, each variable shown under uboot_state's own rule: a UBOOT_SECRETS name or a
// UBOOT_KNOWN name with its value (D38), any other name with its length only (uboot_value shows it).
// Not cached: one call reads 256 KiB and hashes it (on demand, never polled). uboot_inspect_rpc.py runs this block in the target
// ucode under qemu against a sandbox.
//   ubus call luci.gpon uboot_inspect   { dev, doc, env: { readable, bad_crc, count, error? }, diff: [ { name, status, class,
//        default, value, length } ], same, defaults } — doc = the omci-ng/1 document (tool uboot_inspect); status = changed |
//        added | removed; class = secret | known | unknown; { error: 'no_partition' | 'timeout' | 'failed', rc? }
// UBOOT-INSPECT-PATHS BEGIN (uboot_inspect_rpc.py rewrites exactly these lines)
const UBI_BIN = '/usr/sbin/omng';
const UBI_SYSMTD = '/sys/class/mtd';
const UBI_DEVDIR = '/dev';
const UBI_TIMEOUT = 20;
// UBOOT-INSPECT-PATHS END

// U-Boot's partition: the mtd at flash offset 0 — the one named "uboot" when there is one, else the smallest there
function ubi_dev() {
	let best = null, brank = null;
	for (let n in (lsdir(UBI_SYSMTD) ?? [])) {
		if (!match(n, /^mtd[0-9]+$/))
			continue;
		const off = +trim(readfile(UBI_SYSMTD + '/' + n + '/offset') ?? '-1');
		const size = +trim(readfile(UBI_SYSMTD + '/' + n + '/size') ?? '0');
		if (off !== 0 || !(size > 0))
			continue;
		// rank: the name "uboot" first, then the smaller size, then the lower number (independent of the directory order)
		const rank = [ (trim(readfile(UBI_SYSMTD + '/' + n + '/name') ?? '') == 'uboot') ? 0 : 1, size, +substr(n, 3) ];
		if (best == null || rank[0] < brank[0] || (rank[0] == brank[0] && (rank[1] < brank[1] ||
		    (rank[1] == brank[1] && rank[2] < brank[2])))) {
			best = n;
			brank = rank;
		}
	}
	return best;
}

function ubi_class(name, known) {
	return UBOOT_SECRETS[name] ? 'secret' : (known[name] ? 'known' : 'unknown');
}

// defaults [ {name, value} ] + the fw_printenv text -> { env, diff, same }; the last of a repeated default wins (U-Boot imports
// the block in order)
function ubi_diff(defaults, text, rc) {
	const known = {};
	for (let k in UBOOT_KNOWN)
		known[k] = true;
	if (is_prx300_nand())
		for (let k in UBOOT_PRX_KNOWN)
			known[k] = true;
	const run = {}, rorder = [];
	let count = 0;
	for (let line in split(text ?? '', '\n')) {
		const i = index(line, '=');
		if (i <= 0)
			continue;
		const k = substr(line, 0, i);
		if (!exists(run, k))
			push(rorder, k);
		run[k] = substr(line, i + 1);
		count++;
	}
	const env = { readable: rc == 0 && count > 0, bad_crc: !!match(text ?? '', /Bad CRC/), count: count };
	if (!env.readable)
		env.error = (rc == 0) ? 'empty' : sprintf('fw_printenv rc %d', rc);
	if (defaults == null)
		return { env: env, diff: [], same: null, run_ver: run.ver ?? null };
	const def = {}, dorder = [];
	for (let e in defaults) {
		if (type(e) != 'object' || type(e.name) != 'string')
			continue;
		if (!exists(def, e.name))
			push(dorder, e.name);
		def[e.name] = '' + e.value;
	}
	const diff = [];
	let same = 0;
	if (!env.readable)
		return { env: env, diff: diff, same: null };
	const item = function(name, status) {
		const c = ubi_class(name, known);
		const rv = exists(run, name) ? run[name] : null;
		return { name: name, status: status, 'class': c, 'default': exists(def, name) ? def[name] : null,
			value: (c != 'unknown') ? rv : null, length: (rv == null) ? null : length(rv) };
	};
	for (let k in dorder) {
		if (!exists(run, k))
			push(diff, item(k, 'removed'));
		else if (run[k] !== def[k])
			push(diff, item(k, 'changed'));
		else
			same++;
	}
	for (let k in sort(rorder))
		if (!exists(def, k))
			push(diff, item(k, 'added'));
	return { env: env, diff: diff, same: same, run_ver: run.ver ?? null };
}

function uboot_inspect() {
	const dev = ubi_dev();
	if (!dev)
		return { error: 'no_partition' };
	const u = omng_doc(UBI_BIN, [ 'uboot_inspect', UBI_DEVDIR + '/' + dev ], 'uboot_inspect', UBI_TIMEOUT);
	const d = u.d;
	if (d == null || type(d.uboot_inspect.errors) != 'array')
		return { error: u.timed_out ? 'timeout' : 'failed', rc: u.rc };
	const q = exec_argv(UBOOT_PRINTENV, [], { err: true });     // (stderr in the text: fw_printenv's "Bad CRC" warning)
	const de = d.uboot_inspect.default_env;
	const r = ubi_diff((type(de) == 'object') ? de.entries : null, q.out, q.rc);
	if (d.uboot_inspect.version == null && r.run_ver != null)
		d.uboot_inspect.version = r.run_ver;
	return { dev: dev, doc: d, env: r.env, diff: r.diff, same: r.same, defaults: (type(de) == 'object') ? de.count : null };
}
// UBOOT-INSPECT-END

// HW-CLOCKS-BEGIN (r630; user 2026-10-08: no clock settings — "the 400mhz clock, not guessed, read, the packet engine clock, not
// guessed, read, the nor speed, again not guessed, read, and the flash model also not guessed"). READ ONLY. Every value is decoded from
// a register read with the GPON driver's reader (`onu onurg`), once per rpcd lifetime (none changes after the kernel's flash probe):
//   SYS1.CPU0CC   0x1EF00040  bit 0 CPUDIV: the nominal clock (400 MHz) or half (W730: 200 MHz is not reachable by software)
//   SYS1.INFRAC   0x1EF000BC  bits 27:26 the packet engine's clock select (769.2 / 625 / 555.6 / 500 MHz), bit 25 enable (W731)
//   SYS1.EBUCC    0x1EF000C4  bit 0: the EBU clock 50 / 100 MHz (W726 §3)
//   EBU.SFTIME    0x18000084  bits 3:0 SCK_PER, the SCK period in half EBU periods (2 = EBU/1 … 14 = EBU/7)
//   EBU.SFCON     0x18000080  RD_OPC 7:0 / DA_PORTW 31:29: the direct-read command spi-falcon programs — 3Bh 1-1-2 (W734) or
//                             6Bh 1-1-4 (W737) = the memory-mapped path in use; the ROM's BBh 1-2-2 = nobody configured it (reads
//                             go through SFCMD, PIO)
//   ubus call luci.gpon flash_part   { name, jedec_id, manufacturer, label } — the kernel's spi-nor probe (sysfs); null when absent
//   ubus call luci.gpon clock_info   { cpu: { mhz, div, cpus }, gpe: { mhz, code, enabled }, nor: { ebu_mhz, sck_mhz, sck_per, read,
//                                      opcode, lines }, flash: flash_part(), raw: { … } } | { error, flash }
const SFC_NOR = '/sys/bus/spi/devices/spi0.0/spi-nor';

function sfc_line(p) {
	const t = readfile(p);
	if (t == null)
		return null;
	const l = trim(split(t, '\n')[0]);
	return (l == '') ? null : l;
}

// the flash part as the kernel probed it (spi-nor's sysfs): jedec_id, manufacturer, partname. THE one table the pages name a
// chip from (W1451 FL), keyed by the JEDEC ID spi-nor read (sysfs jedec_id, lowercase hex: the entry's own ID bytes), never by
// spi-nor's partname alone: 6.18 gives some IDs no name, and then there is no partname file at all (Macronix c22018 — nine
// parts share it, MX25L12805D … MX25L12845G: r696's pages showed "—" for it), and one ID can be several parts (W25Q128BV / FV /
// JV all read ef4018). Longest ID first: the Spansion FL-S and FL-P parts differ only in their fifth and sixth bytes. A part
// not in the table is named by spi-nor's partname, else by its maker alone (the JEDEC ID is shown beside it).
const SFC_PARTS = [
	[ '0120184d0080', 'S25FL128S' ], [ '0120184d0180', 'S25FL128S' ],
	[ '0120184d00', 'S25FL129P' ], [ '0120184d01', 'S25FL129P' ],
	[ 'ef4018', 'W25Q128' ], [ 'c22018', 'MX25L128' ], [ 'c84017', 'GD25Q64' ], [ 'c84018', 'GD25Q128' ]
];
const SFC_MAKERS = { spansion: 'Spansion', winbond: 'Winbond', macronix: 'Macronix', micron: 'Micron', st: 'ST', eon: 'EON',
	gigadevice: 'GigaDevice', issi: 'ISSI', sst: 'SST', atmel: 'Atmel', xmc: 'XMC', xtx: 'XTX' };
function flash_part() {
	const name = sfc_line(SFC_NOR + '/partname'), jedec = sfc_line(SFC_NOR + '/jedec_id'), mfr = sfc_line(SFC_NOR + '/manufacturer');
	let model = null;
	for (let p in SFC_PARTS)
		if (model == null && jedec != null && substr(lc(jedec), 0, length(p[0])) == p[0])
			model = p[1];
	model ??= (name != null) ? uc(name) : null;
	const maker = (mfr != null) ? (SFC_MAKERS[mfr] ?? mfr) : null;
	const label = (maker != null && model != null) ? maker + ' ' + model : (model ?? maker);
	const cap = (jedec != null && length(jedec) >= 6) ? hex(substr(jedec, 4, 2)) : null;
	const size_mb = (cap != null && cap >= 0x14 && cap <= 0x1a) ? (1 << (cap - 20)) : null;
	if (label != null || name != null || jedec != null)
		return { name: name, jedec_id: jedec, manufacturer: mfr, label: label, size_mb: size_mb };
	if (sfc_line('/sys/class/mtd/mtd0/type') == 'nand') {
		let total = 0;
		for (let d in (lsdir('/sys/class/mtd') ?? [])) {
			if (!match(d, /^mtd([0-9]+)$/)) continue;
			const s = sfc_line('/sys/class/mtd/' + d + '/size');
			if (s != null && match(s, /^[0-9]+$/)) total += +s;
		}
		const size_mib = total > 0 ? int((total + 524288) / 1048576) : null;
		const is_sat = is_saturn_nand();
		return {
			name: is_sat ? 'mx35lf1ge4ab' : 'spi-nand',
			jedec_id: null,
			manufacturer: is_sat ? 'Macronix' : null,
			label: is_sat ? 'Macronix SPI-NAND (128 MiB)' : (size_mib ? sprintf('SPI-NAND (%d MiB)', size_mib) : 'SPI-NAND'),
			type: 'nand',
			size_mib: is_sat ? 128 : size_mib,
			size_mb: is_sat ? 128 : size_mib
		};
	}
	return { name: name, jedec_id: jedec, manufacturer: mfr, label: label, size_mb: size_mb };
}

const CLK_GPE_MHZ = [ 769.2, 625, 555.6, 500 ];
const CLK_PORTW = [ '1-1-1', '1-1-2', '1-2-2', '2-2-2', '1-1-4', '1-4-4', '4-4-4', null ];
let clk_regs = null;
function clock_info() {
	if (!clk_regs) {
		const r = { cpu0cc: onu_reg('0x1ef00040'), infrac: onu_reg('0x1ef000bc'), ebucc: onu_reg('0x1ef000c4'),
			sftime: onu_reg('0x18000084'), sfcon: onu_reg('0x18000080') };
		let miss = false;
		for (let k in r)
			if (r[k] == null)
				miss = true;
		if (miss) {
			if (is_saturn_nand()) {
				return {
					platform: 'saturn',
					cpu: { mhz: 500, div: 0, cpus: 1 },
					gpe: null,
					nor: null,
					flash: flash_part()
				};
			}
			if (stat('/sys/kernel/debug/pon_mbox/status') || stat('/dev/switch_api/0')) {
				const cmd = readfile('/proc/cmdline') ?? '';
				const cm = match(cmd, /cpuclk=([0-9]+)/);
				const hz = cm ? +cm[1] : 0;
				const mhz = (hz >= 1000000) ? int(hz / 1000000) : 400;
				const online = trim(readfile('/sys/devices/system/cpu/online') ?? '');
				let threads = 0;
				for (let rg in split(online, ','))
					if (rg != '') {
						const m = match(rg, /^([0-9]+)-([0-9]+)$/);
						threads += m ? (+m[2] - +m[1] + 1) : 1;
					}
				return {
					platform: 'prx300',
					cpu: { mhz: mhz, div: 0, cpus: threads || null },
					gpe: null,
					nor: null,
					flash: flash_part()
				};
			}
			return { error: 'registers not readable (the GPON driver is not loaded)', flash: flash_part() };
		}
		clk_regs = r;
	}
	const c = clk_regs;
	const online = trim(readfile('/sys/devices/system/cpu/online') ?? '');
	let threads = 0;
	for (let rg in split(online, ','))
		if (rg != '') {
			const m = match(rg, /^([0-9]+)-([0-9]+)$/);
			threads += m ? (+m[2] - +m[1] + 1) : 1;
		}
	const code = (c.infrac >> 26) & 3, ebu = (c.ebucc & 1) ? 100 : 50, per = c.sftime & 15;
	const opc = c.sfcon & 255, lines = CLK_PORTW[(c.sfcon >> 29) & 7];
	return {
		cpu: { mhz: (c.cpu0cc & 1) ? 200 : 400, div: c.cpu0cc & 1, cpus: threads || null },
		gpe: { mhz: CLK_GPE_MHZ[code], code: code, enabled: !!((c.infrac >> 25) & 1) },
		nor: { ebu_mhz: ebu, sck_per: per, sck_mhz: (per >= 2 && !(per & 1)) ? ebu / (per / 2) : null,
			read: ((opc == 0x3b && lines == '1-1-2') || (opc == 0x6b && lines == '1-1-4')) ? 'direct' : 'pio',
			opcode: sprintf('%02Xh', opc), lines: lines },
		flash: flash_part(),
		raw: { cpu0cc: sprintf('0x%08x', c.cpu0cc), infrac: sprintf('0x%08x', c.infrac), ebucc: sprintf('0x%08x', c.ebucc),
			sftime: sprintf('0x%08x', c.sftime), sfcon: sprintf('0x%08x', c.sfcon) }
	};
}
// HW-CLOCKS-END

// FLASH-HEALTH-BEGIN (TASKS #607 item 2; omci-utils-ng src/flash_health, STATUS_SCHEMA.md §23). The flash part's OWN health
// registers — READ ONLY: `omng flash_health` reads the kernel's read-only debugfs door (patch 918, DEVIATIONS §F F-FLASH-HEALTH):
// the status/configuration registers, the program/erase error latches (S25FL128S), the factory unique ID, and with a scan the
// internal-ECC status of every 16-byte unit (ECCDI / EECCD / EECC counts per mtd partition, the first flagged units). The
// W25Q128 has no ECC and no latch: its document says so (`supported` false, the reasons), never zeros. On demand, never
// cached or polled (a `linux` scan reads ~460,000 units, an `all` scan 999,424 — 4.1 s on the spare). fh_rpc.py runs this block in
// the target ucode under qemu with a stub applet.
//   ubus call luci.gpon flash_health '{"scan":"none|linux|all"}'   the omci-ng/1 document (tool flash_health) exactly as
//        `omng flash_health --json --scan <scan>` prints it (scan absent = none); { error: 'bad_args' | 'timeout' | 'failed', rc? }
// FLASH-HEALTH-PATHS BEGIN (fh_rpc.py rewrites exactly these lines)
const FH_BIN = '/usr/sbin/omng';
const FH_TIMEOUT = 30;
// FLASH-HEALTH-PATHS END
const FH_SCANS = [ 'none', 'linux', 'all' ];

function flash_health_prx300() {
	const info = prx_ubi_info();
	const fp = flash_part();
	let bad = 0, bbt = 0, corr = 0, fail = 0;
	let erase = 0, write = 0, oob = 0, step = 0, strength = 0;
	for (let m in info.mtds) {
		bad += m.bad_blocks;
		bbt += m.bbt_blocks;
		corr += m.corrected_bits;
		fail += m.ecc_failures;
		if (erase == 0 && m.erasesize > 0) erase = m.erasesize;
		if (write == 0 && m.writesize > 0) write = m.writesize;
		if (oob == 0 && m.oobsize > 0) oob = m.oobsize;
		if (step == 0 && m.ecc_step_size > 0) step = m.ecc_step_size;
		if (strength == 0 && m.ecc_strength > 0) strength = m.ecc_strength;
	}
	return {
		schema: 'omci-ng/1',
		tool: 'flash_health',
		flash_health: {
			available: true,
			supported: false,
			platform: is_saturn_nand() ? 'saturn' : 'prx300',
			part: fp ? fp.label : 'SPI-NAND',
			errors: [],
			nand: {
				mtd_count: length(info.mtds),
				total_bytes: info.flash_size,
				erasesize: erase,
				writesize: write,
				oobsize: oob,
				ecc_step_size: step,
				ecc_strength: strength,
				bad_blocks: bad,
				bbt_blocks: bbt,
				corrected_bits: corr,
				ecc_failures: fail,
				ubi: info.ubi
			}
		}
	};
}

function flash_health(scan) {
	const mode = (scan == null) ? 'none' : scan;
	if (type(mode) != 'string' || index(FH_SCANS, mode) < 0)
		return { error: 'bad_args' };
	if (is_prx300_nand() || is_saturn_nand())
		return flash_health_prx300();
	const r = omng_doc(FH_BIN, [ 'flash_health', '--json', '--scan', mode ], 'flash_health', FH_TIMEOUT);
	const d = r.d;
	if (d == null || type(d.flash_health.errors) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return d;
}
// FLASH-HEALTH-END

// UNIT-ENV-RESET-BEGIN (TASKS #637, W844; omci-utils-ng src/unit_env, STATUS_SCHEMA.md §29). A reset to defaults that works:
// `omng unit_env reset` (omci-utils-ng src/unit_env/ue.h "the reset") — the settings partition ERASED and the boot loader
// settings put back to this module's factory state (the GPON identity: the factory serial, no PLOAM password / LOID; our settings
// gone; the address 192.168.1.1), its calibration, MAC address, console and boot settings kept. --go only commits it (a marker in
// the boot loader settings) and starts the restart (`--reboot`: the same clean reboot as `omng reboot_unit`); the work runs at the
// next start, in preinit before the settings partition is mounted (/lib/preinit/79_unit_env_reset), and leaves its result in
// /var/run/omci-ng/unit_env_reset.json. Every answer is the omci-ng/1 document (tool unit_env_reset) — NAMES, never a value.
// The flash view's "Perform reset" (a menu.d subclass of LuCI's own view) calls these three; nothing here writes the env itself.
//   ubus call luci.gpon unit_env_reset_plan '{"other_slot":false}'   { plan: doc (result planned | refused), last: the last
//        start's doc or null }  — { error: 'bad_args' | 'unsupported' (an omng without the verb) | 'failed', rc? }
//   ubus call luci.gpon unit_env_reset '{"confirm":"reset","other_slot":false}'   the doc (result pending: the module restarts
//        now; refused / failed: nothing was done, refused names why) — { error }
//   ubus call luci.gpon unit_env_reset_cancel '{"confirm":"cancel"}'   the doc (result cancelled / nothing / refused) — { error }
// UNIT-ENV-RESET-PATHS BEGIN (omci-utils-ng src/unit_env/test/uer_rpc.py rewrites exactly these lines)
const UER_BIN = '/usr/sbin/omng';
const UER_REPORT = '/var/run/omci-ng/unit_env_reset.json';
const UER_LOGGER = 'logger -t luci.gpon';
const UER_TIMEOUT = 90;                 // --other-slot erases up to 128 blocks (~12 s at the spare's 92 ms per block, W736)
// UNIT-ENV-RESET-PATHS END

function uer_run(words) {
	const r = omng_doc(UER_BIN, [ 'unit_env', 'reset', ...words, '--json' ], 'unit_env_reset', UER_TIMEOUT);
	const rc = r.rc;
	if (r.d == null)
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	return r.d;
}

function unit_env_reset_plan(other) {
	if (other != null && type(other) != 'bool')
		return { error: 'bad_args' };
	const d = uer_run(other ? [ '--plan', '--other-slot' ] : [ '--plan' ]);
	if (d.error)
		return d;
	let last = jparse(readfile(UER_REPORT));
	if (type(last) != 'object' || last.tool != 'unit_env_reset')
		last = null;
	return { plan: d, last: last };
}

function unit_env_reset_go(confirm, other) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	if (confirm !== 'reset' || (other != null && type(other) != 'bool'))
		return { error: 'bad_args' };
	run(sprintf('%s %s', UER_LOGGER, shellquote('reset to defaults requested from the web interface')), 3);
	return uer_run(other ? [ '--go', '--reboot', '--other-slot' ] : [ '--go', '--reboot' ]);
}

function unit_env_reset_cancel(confirm) {
	if (confirm !== 'cancel')
		return { error: 'bad_args' };
	return uer_run([ '--cancel' ]);
}
// UNIT-ENV-RESET-END

// UNIT-ENV-RESTORE-BEGIN (TASKS #639, W841 §7; omci-utils-ng src/unit_env, STATUS_SCHEMA.md §28). What LuCI's own "Restore backup"
// will do with the archive it just uploaded (/tmp/backup.tar.gz, the path luci-mod-system's flash view uses): `omng unit_env plan
// --archive` — this module's own backup or another module's, and what each part becomes — and, after the restore's restart, the
// report `omng unit_env restore` left in /etc/omci-ng/restore_report.json. Read only; NAMES, never a value (the documents' own rule).
// The flash view (view/gpon/flash.js, a subclass of LuCI's) shows them; nothing here restores anything.
//   ubus call luci.gpon unit_env_restore_plan    the omci-ng/1 document (tool unit_env, verb plan) — { error: 'no_archive' |
//        'unsupported' | 'failed', rc? }
//   ubus call luci.gpon unit_env_restore_report  { report: the last restore's document or null, mtime: its time or null }
// UNIT-ENV-RESTORE-PATHS BEGIN (omci-utils-ng src/unit_env/test/uep_rpc.py rewrites exactly these lines)
const UEP_BIN = '/usr/sbin/omng';
const UEP_ARCHIVE = '/tmp/backup.tar.gz';
const UEP_REPORT = '/etc/omci-ng/restore_report.json';
const UEP_TIMEOUT = 30;
// UNIT-ENV-RESTORE-PATHS END

function unit_env_restore_plan() {
	if (!stat(UEP_ARCHIVE))
		return { error: 'no_archive' };
	const r = omng_doc(UEP_BIN, [ 'unit_env', 'plan', '--archive', UEP_ARCHIVE, '--json' ], 'unit_env', UEP_TIMEOUT);
	const rc = r.rc;
	if (r.d == null)
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	return r.d;
}

function unit_env_restore_report() {
	const st = stat(UEP_REPORT);
	const d = jparse(readfile(UEP_REPORT));
	if (type(d) != 'object' || d.tool != 'unit_env' || type(d.unit_env) != 'object')
		return { report: null, mtime: null };
	return { report: d, mtime: st ? st.mtime : null };
}
// UNIT-ENV-RESTORE-END

// UNIT-ENV-ENVTEST-BEGIN (TASKS #638 step 7, W846; omci-utils-ng src/unit_env — ue.h "the env test + rebuild", STATUS_SCHEMA.md
// §30). The boot loader settings area (U-Boot env, mtd "uboot_env") tested block by block and its two copies rewritten ONE AT A
// TIME (`omng unit_env envtest`), or only rewritten (`omng unit_env rebuild`): the module stays startable throughout — no plain
// "clear" exists (an empty area does not start the module). Both are refused until the user has downloaded this module's
// calibration backup and uploaded it back and it matched byte for byte (`omng unit_env calgate`): the backend holds that proof
// (/var/run/omci-ng/unit_env.calgate, this boot only). Every answer is an omci-ng/1 document (tools unit_env_calgate /
// unit_env_envtest) — NAMES and codes, never a value — except the download, which IS the value.
//   ubus call luci.gpon unit_env_calgate_download   { data: the calibration backup (the env's goi_config, the text the Optical
//        Calibration page's import takes back), length } — { error: 'failed' | 'unsupported', rc }
//   ubus call luci.gpon unit_env_calgate_verify '{"data":"<the file's text>"}'   the doc (result verified | refused, refused = why:
//        not_downloaded · upload_mismatch · upload_empty · calibration_changed · …) — { error: 'bad_args' | 'too_big' | 'failed' }
//   ubus call luci.gpon unit_env_envtest_plan '{"full":false,"rebuild":false}'   { plan: doc (result planned | refused; gate.ok =
//        the proof is there), last: the last run's doc (result started | running | done | failed) or null } — { error }
//   ubus call luci.gpon unit_env_envtest '{"confirm":"envtest"|"rebuild","full":false}'   the doc (result started: the run goes on in
//        the background, poll unit_env_envtest_plan's `last`; refused: nothing done) — { error }
// UNIT-ENV-ENVTEST-PATHS BEGIN (omci-utils-ng src/unit_env/test/uee_rpc.py rewrites exactly these lines)
const UEE_BIN = '/usr/sbin/omng';
const UEE_REPORT = '/var/run/omci-ng/unit_env_envtest.json';
const UEE_TMP = '/tmp';
const UEE_LOGGER = 'logger -t luci.gpon';
const UEE_TIMEOUT = 60;                 // the refusals are answered at once; a run detaches after its plan
// UNIT-ENV-ENVTEST-PATHS END
const UEE_UPLOAD_MAX = 65536;

function uee_run(words, tool) {
	const r = omng_doc(UEE_BIN, [ 'unit_env', ...words, '--json' ], tool, UEE_TIMEOUT);
	const rc = r.rc;
	if (r.d == null)
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	return r.d;
}

function unit_env_calgate_download() {
	const r = exec_argv(UEE_BIN, [ 'unit_env', 'calgate', 'download' ], { secs: UEE_TIMEOUT });
	let out = r.out;
	const rc = r.rc;
	if (rc != 0 || !length(out))
		return { error: (rc == 2) ? 'unsupported' : 'failed', rc: rc };
	if (substr(out, -1) == '\n')
		out = substr(out, 0, length(out) - 1);
	return { data: out, length: length(out) };
}

function unit_env_calgate_verify(data) {
	if (type(data) != 'string')
		return { error: 'bad_args' };
	if (length(data) > UEE_UPLOAD_MAX)
		return { error: 'too_big' };
	const tmp = tmp_new(UEE_TMP, 'calgate');
	if (!tmp)
		return { error: 'failed' };
	const f = tmp + '/upload';
	const h = open(f, 'w', 0600);
	let d = { error: 'failed' };
	if (h) {
		const w = h.write(data), closed = h.close();
		if (w == length(data) && closed)
			d = uee_run([ 'calgate', 'verify', f ], 'unit_env_calgate');
	}
	tmp_free(tmp);
	return d;
}

function unit_env_envtest_plan(full, rebuild) {
	if ((full != null && type(full) != 'bool') || (rebuild != null && type(rebuild) != 'bool') || (full && rebuild))
		return { error: 'bad_args' };
	const d = uee_run([ rebuild ? 'rebuild' : 'envtest', '--plan', ...(full ? [ '--full' ] : []) ], 'unit_env_envtest');
	if (d.error)
		return d;
	let last = jparse(readfile(UEE_REPORT));
	if (type(last) != 'object' || last.tool != 'unit_env_envtest')
		last = null;
	return { plan: d, last: last };
}

function unit_env_envtest_go(confirm, full) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	if ((confirm !== 'envtest' && confirm !== 'rebuild') || (full != null && type(full) != 'bool') || (full && confirm !== 'envtest'))
		return { error: 'bad_args' };
	run(sprintf('%s %s', UEE_LOGGER, shellquote(confirm == 'rebuild' ? 'boot loader settings rebuild requested from the web interface'
						     : 'boot loader settings test requested from the web interface')), 3);
	return uee_run([ confirm, '--go', '--detach', ...(full ? [ '--full' ] : []) ], 'unit_env_envtest');
}
// UNIT-ENV-ENVTEST-END

// FLASH-TEST-BEGIN (W840, TASKS #638 steps 5-6; omci-utils-ng src/flash_test + src/slot_verify, STATUS_SCHEMA.md §31 / §32). The
// partition tools' backend; no page calls them yet (the screens are the UI's: W834 §6.2 / §6.3). Every argument is matched
// against a fixed set before it reaches a command line; ft_rpc.py runs this block in the target ucode under qemu with a stub applet.
//   ubus call luci.gpon flash_test_plan '{"slot":"free|0|1","patterns":"quick|full|LIST"}'   READ: may that slot be tested, and
//        how (`omng flash_test plan --json`: the document; `refused` lists why not); { error: 'bad_args'|'timeout'|'failed', rc? }
//   ubus call luci.gpon flash_test_start '{"slot":…,"patterns":…,"confirm":"erase"}'   WRITE: the test, detached (`omng
//        flash_test run --go --background --json`): the start document; without confirm "erase" { error: 'bad_args' }. The slot is marked not bootable first, erased, tested and left erased; a
//        slot with a failing block is retired (env flash_bad). The running slot, the slot the boot loader starts next, U-Boot and
//        its env are refused (the codes: omci-utils-ng src/common/omng_flash_refuse.h).
//   ubus call luci.gpon flash_test_status       READ: { state: 'none'|'running'|'finished'|'died', doc } — `died` = the
//        document says running but no test holds the lock (a power cut, a kill): the slot is left not bootable
//   ubus call luci.gpon slot_verify_start '{"slot":"running|free|0|1","compare":"/tmp/pp_compare.bin"}'   READ (the flash is
//        only read): starts `omng slot_verify --json` detached (~25 s on the spare's running slot); { started: true } |
//        { error: 'bad_args'|'busy'|'failed' }; compare = the page's firmware upload, which the started job removes when it ends
//   ubus call luci.gpon slot_verify_result '{"slot":…}'   READ: { state: 'none'|'running'|'done', doc }
// FLASH-TEST-PATHS BEGIN (ft_rpc.py rewrites exactly these lines)
const FT_BIN = '/usr/sbin/omng';
const FT_TIMEOUT = 30;
const SV_DIR = '/var/run/omci-ng';
const SV_TIMEOUT = 180;
const SV_COMPARE = '/tmp/pp_compare.bin';          // the compare upload (tools/pp_flash.js COMPARE_PATH; the ACL's one write grant)
// FLASH-TEST-PATHS END
const FT_SLOTS = [ 'free', '0', '1' ];
const SV_SLOTS = [ 'running', 'free', '0', '1' ];

function ft_args(slot, patterns) {
	const s = (slot == null) ? 'free' : slot, p = (patterns == null) ? 'full' : patterns;
	if (type(s) != 'string' || index(FT_SLOTS, s) < 0 || type(p) != 'string' || length(p) > 40 ||
	    !match(p, /^(quick|full|(00|55|aa|addr|prng)(,(00|55|aa|addr|prng)){0,5})$/))
		return null;
	return [ '--slot', s, '--patterns', p ];
}

function ft_doc(words) {
	return omng_doc(FT_BIN, [ 'flash_test', ...words ], 'flash_test', FT_TIMEOUT);
}

function ft_valid(d) {
	return d != null && type(d.flash_test.refused) == 'array';
}

function flash_test_call(verb, slot, patterns, confirm) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	const a = ft_args(slot, patterns);
	if (a == null || (verb == 'start' && confirm !== 'erase'))   // W1039 (W1034 F6): the erase carries its confirm word
		return { error: 'bad_args' };
	const r = ft_doc(verb == 'start' ? [ 'run', '--go', '--background', '--json', ...a ] : [ 'plan', '--json', ...a ]);
	if (!ft_valid(r.d))
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return r.d;
}

function flash_test_status() {
	const r = ft_doc([ 'status', '--json' ]);
	if (jparse(r.out) == null && r.rc == 1)
		return { state: 'none', doc: null };
	if (!ft_valid(r.d))
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return { state: (r.rc == 4) ? 'running' : (r.rc == 5) ? 'died' : 'finished', doc: r.d };
}

function sv_slot_ok(slot) {
	return type(slot) == 'string' && index(SV_SLOTS, slot) >= 0;
}

// W854: when THIS process started each slot's job (mono()); a job's .tmp is "running" for SV_TIMEOUT + 10 s from then — from its
// mtime (file_age) only for a job this process did not start
const sv_started = {};
function sv_running(s, st) {
	if (!st)
		return false;
	return ((sv_started[s] != null) ? mono() - sv_started[s] : file_age(st)) < SV_TIMEOUT + 10;
}

// W1039 (W1034 F4): the compare image is the page's upload, SV_COMPARE — the one file the ACL lets a page write for it — and a
// started job owns it: the job's line moves it to its own name and removes it when the check ends, however the page goes (a page
// left mid-check kept ~7 MB of a ~25 MB unit's RAM until the next check or a reboot). A start that is refused leaves it to the page
// that uploaded it (it has the answer at once). Any other path is bad_args: this READ method never moves another file.
function slot_verify_start(slot, compare) {
	const s = (slot == null) ? 'running' : slot;
	if (!sv_slot_ok(s))
		return { error: 'bad_args' };
	if (compare != null && compare !== SV_COMPARE)
		return { error: 'bad_args' };
	const fin = sprintf('%s/slot_verify.%s.json', SV_DIR, s), tmp = fin + '.tmp', own = fin + '.compare';
	if (sv_running(s, stat(tmp)))
		return { error: 'busy' };
	mkdir(SV_DIR);
	const job = sprintf('timeout %d %s slot_verify --slot %s --json%s > %s', SV_TIMEOUT, FT_BIN, s,
			    (compare != null) ? ' --compare ' + own : '', tmp);
	if (!spawn_bg((compare != null) ? sprintf('mv -f %s %s; %s; rm -f %s; mv -f %s %s', SV_COMPARE, own, job, own, tmp, fin)
					: sprintf('%s; mv -f %s %s', job, tmp, fin)))
		return { error: 'failed' };
	sv_started[s] = mono();
	return { started: true };
}

function slot_verify_result(slot) {
	const s = (slot == null) ? 'running' : slot;
	if (!sv_slot_ok(s))
		return { error: 'bad_args' };
	const fin = sprintf('%s/slot_verify.%s.json', SV_DIR, s);
	if (sv_running(s, stat(fin + '.tmp')))
		return { state: 'running', doc: null };
	const txt = readfile(fin);
	if (txt == null)
		return { state: 'none', doc: null };
	const d = jparse(txt);
	if (type(d) != 'object' || d.schema != 'omci-ng/1' || d.tool != 'slot_verify' || type(d.slot_verify) != 'object')
		return { error: 'failed' };
	return { state: 'done', doc: d };
}
// FLASH-TEST-END

// FLASH-MAP-BEGIN (W950; omci-utils-ng src/flash_map, STATUS_SCHEMA.md §38; record port_scoping/a4_specs/W950_flash_backend.md). The
// GPON › Flash page's backend: the flash map (U-Boot · its settings · image0 · image1) with what each action would refuse, the
// copy of the running firmware with its settings into the other slot, the image0 / image1 boundary and the single-slot layout,
// and the full backup. Every argument is checked against a fixed form before it reaches `omng flash_map`'s fixed argv; the jobs
// run detached in the applet (one flash job at a time: its lock, flash_test's too); nothing here writes the flash or the env.
//   ubus call luci.gpon flash_map           READ: `omng flash_map show --json` — { map: { partitions, layout, fit, refused: { copy,
//        single, factory, boundary } }, job } (the omci-ng/1 document) — { error: 'timeout' | 'failed', rc? }
//   ubus call luci.gpon flash_copy_plan '{"settings":true}'   READ: may the running firmware be copied now (the document; refused
//        names why) — the plan never makes the settings backup
//   ubus call luci.gpon flash_copy_start '{"confirm":"copy","settings":true}'   WRITE: `omng flash_map copy run --go --background
//        --json [--no-settings]`: the start document (state running | refused); poll flash_job_status. Which slot starts is never
//        changed; the copy is marked bootable only after it was read back and compared
//   ubus call luci.gpon flash_layout_plan '{"boundary_kib":N}' | '{"factory":true}' | '{"single":true}'   READ: the layout change's
//        plan (op grow | shrink | single; refused names why). N = image1's start in KiB from the flash start, a multiple of 64
//   ubus call luci.gpon flash_layout_start '{…the same…, "confirm":"layout"}'   WRITE: the change, detached; its state ends in
//        restart_needed — the page then restarts the module (luci.gpon reboot, reason "partition"). A shrink finishes during the
//        next start (preinit) and carries the settings over; then copy-over fills the new image1
//   ubus call luci.gpon flash_job_status    READ: { state: 'none'|'running'|'finished'|'died', doc } — died = the document says
//        running but no job holds the lock (a power cut, a kill): the target slot stays not bootable
//   ubus call luci.gpon flash_backup_plan   READ: { plan: the parts in download order (the settings first), sizes, which part is
//        live; exec: the command the page gives cgi-io's cgi-exec (the ACL grants exactly it); filename: a suggested name }
// The download itself is cgi-io's cgi-exec of `/usr/sbin/omng flash_map backup [--part P]`: ONE uncompressed tar stream (the env
// first, then U-Boot, image0, image1, SHA256SUMS, manifest.json) — nothing is staged in the unit's RAM. The ACL (W1039, W1034 F7):
// cgi-io checks its exec endpoint as (cgi-io, exec, READ) (cgi-io main.c), so that grant is under read; each command is granted
// (file, CMD, exec) under write only, one exact string per part — rpcd matches an ACL object with fnmatch, so a pattern such as
// "--part *" admitted any tail.
// fm_rpc.py runs this block in the target ucode under qemu with a stub applet.
// FLASH-MAP-PATHS BEGIN (fm_rpc.py rewrites exactly these lines)
const FM_BIN = '/usr/sbin/omng';
const FM_TIMEOUT = 30;
// FLASH-MAP-PATHS END
const FM_EXEC = '/usr/sbin/omng flash_map backup';
// the upgrade page's upload (LuCI's own name for it): the one image file these methods take
const FM_IMAGE = '/tmp/firmware.bin';

function fm_doc(words, secs) {
	return omng_doc(FM_BIN, [ 'flash_map', ...words ], 'flash_map', secs ?? FM_TIMEOUT);
}

// the document of a verb, refused or not (rc 3 is an answer); { error } when the applet gave none
function fm_answer(r) {
	if (r.d == null || type(r.d.flash_map) != 'object')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return r.d;
}

function fm_settings_ok(settings) {
	return settings == null || type(settings) == 'bool';
}

// the layout arguments -> the applet's words, or null (exactly one of boundary_kib / factory / single)
function fm_layout_words(a) {
	a = a ?? {};
	const has_b = a.boundary_kib != null, fac = a.factory === true, sgl = a.single === true;
	if ((a.factory != null && type(a.factory) != 'bool') || (a.single != null && type(a.single) != 'bool'))
		return null;
	if ((has_b ? 1 : 0) + (fac ? 1 : 0) + (sgl ? 1 : 0) != 1)
		return null;
	if (has_b) {
		const k = a.boundary_kib;
		if (type(k) != 'int' || k <= 768 || k >= 16384 || k % 64)
			return null;
		return [ '--boundary', '' + k ];
	}
	return [ fac ? '--factory' : '--single' ];
}

function flash_map_prx300() {
	const info = prx_ubi_info();
	const env = envmap(exec_argv(UBOOT_PRINTENV, [], { secs: 5 }).out);
	const sl = slot_names();
	const running = (sl.flash && sl.current == 'bankA') ? 0 : ((sl.flash && sl.current == 'bankB') ? 1 : null);
	const committed_bank = env.commit_bank ?? env.active_bank ?? null;
	const by_mtd = {};
	for (let m in info.mtds)
		by_mtd[m.name] = m;
	const partitions = [];
	if (by_mtd.uboot)
		push(partitions, { name: 'uboot', mtd: by_mtd.uboot.dev, offset: by_mtd.uboot.offset, size: by_mtd.uboot.size });
	if (by_mtd.ubootconfigA) {
		const env_sz = by_mtd.ubootconfigA.size + (by_mtd.ubootconfigB ? by_mtd.ubootconfigB.size : 0);
		push(partitions, { name: 'uboot_env', mtd: by_mtd.ubootconfigA.dev, offset: by_mtd.ubootconfigA.offset, size: env_sz });
	}
	if (by_mtd.calibration)
		push(partitions, { name: 'calibration', mtd: by_mtd.calibration.dev, offset: by_mtd.calibration.offset, size: by_mtd.calibration.size });
	const sys_off = by_mtd.system_sw ? by_mtd.system_sw.offset : 0;
	const sys_sz = by_mtd.system_sw ? by_mtd.system_sw.size : 0;
	const total_ebs = (info.ubi && info.ubi.total_eraseblocks > 0) ? info.ubi.total_eraseblocks : 1;
	const leb = (info.ubi && info.ubi.leb_size > 0) ? info.ubi.leb_size : 126976;
	const s0 = info.slots[0], s1 = info.slots[1];
	const rd = info.by_name.rootfs_data;
	const s0_size = s0 ? s0.size : 0, s1_size = s1 ? s1.size : 0, rd_size = rd ? rd.size : 0;
	const s0_off = sys_off;
	const s1_off = s0_off + s0_size;
	const rd_off = s1_off + s1_size;
	const add_slot = function(idx, name, off, s) {
		const bch = (idx == 0) ? 'A' : 'B';
		const vstr = (idx == 0) ? env.img_validA : env.img_validB;
		const valid = (vstr == 'true' && s && s.ok) ? 1 : 0;
		push(partitions, {
			name: name,
			bank: bch,
			mtd: s ? s.kvol : null,
			rootfs_dev: s ? s.rvol : null,
			bootcore_dev: s ? s.bvol : null,
			offset: off,
			size: s ? s.size : 0,
			image_span: s ? s.span : 0,
			kernel: s ? s.kernel : null,
			rootfs: s ? s.rootfs : null,
			image_name: s ? s.name : null,
			version: (idx == 0) ? (env.img_versionA ?? null) : (env.img_versionB ?? null),
			valid: valid,
			marked_valid: vstr == 'true',
			running: running === idx,
			committed: committed_bank === bch,
			retired: false,
			ok: !!(s && s.ok),
			reason: s ? s.reason : 'absent'
		});
	};
	add_slot(0, 'image0', s0_off, s0);
	add_slot(1, 'image1', s1_off, s1);
	if (rd)
		push(partitions, { name: 'rootfs_data', mtd: rd.vol, offset: rd_off, size: rd_size, data_bytes: rd.data_bytes, read_only: false });
	return {
		schema: 'omci-ng/1',
		tool: 'flash_map',
		flash_map: {
			map: {
				platform: 'prx300',
				flash_size: info.flash_size,
				running: running,
				ram_boot: !sl.flash,
				layout: { kind: 'ubi_dual', mtd: by_mtd.system_sw ? by_mtd.system_sw.dev : 'mtd6', leb_size: leb, total_ebs: total_ebs, sys_offset: sys_off, sys_size: sys_sz },
				partitions: partitions,
				mtds: info.mtds,
				ubi: info.ubi,
				volumes: info.vols,
				refused: {
					copy: 'PRX126 updates banks via sysupgrade rather than raw slot copy',
					single: 'PRX126 uses dual-bank UBI volumes',
					factory: 'PRX126 uses dual-bank UBI volumes',
					boundary: 'PRX126 uses dual-bank UBI volumes'
				}
			}
		}
	};
}

function flash_map_saturn() {
	const next = saturn_next_bank();
	const info = saturn_mtd_info(), sl = slot_names();
	const running = sl.current == 'bankB' ? 1 : (sl.current == 'bankA' ? 0 : null);
	const partitions = [];
	let end = 0;
	for (let m in info.mtds) {
		if (m.offset + m.size > end)
			end = m.offset + m.size;
		if (match(m.name, /^(Rootfs|Kernel)[AB]$/))
			continue;
		if (match(m.name, /^Dtb[AB]$/)) {
			const s = info.slots[m.name == 'DtbB' ? 1 : 0];
			push(partitions, {
				name: 'image' + s.slot, bank: s.bank, mtd: s.kvol, dtb_dev: s.bvol, rootfs_dev: s.rvol,
				offset: s.offset, size: s.size, image_span: s.span, kernel: s.kernel, dtb: s.dtb,
				rootfs: s.rootfs, filesystem: s.filesystem, image_name: s.name, valid: s.ok ? 1 : 0,
				running: running === s.slot, committed: next == (s.slot ? 'bankB' : 'bankA'), ok: s.ok, reason: s.reason
			});
		} else {
			push(partitions, { name: m.name, mtd: m.dev, offset: m.offset, size: m.size });
		}
	}
	const mounted = match(readfile('/proc/mounts') ?? '', /ubi0:([^ ]+) \/overlay ubifs /);
	const fs = mounted ? statvfs('/overlay') : null;
	return { schema: 'omci-ng/1', tool: 'flash_map', flash_map: { map: {
		platform: 'saturn', flash_size: 0x8000000, partitioned: end,
		running: running, ram_boot: !sl.flash,
		layout: { kind: 'saturn_mtd_dual', mtd: 'mtd0..mtd11' },
		partitions: partitions, mtds: info.mtds, ubi: info.ubi, volumes: info.vols,
		overlay: fs ? { volume: mounted[1], size: fs.totalsize, available: fs.bavail * fs.frsize,
			used: (fs.blocks - fs.bfree) * fs.frsize } : null
	} } };
}

function flash_map() {
	if (is_saturn_nand())
		return flash_map_saturn();
	if (is_prx300_nand())
		return flash_map_prx300();
	return fm_answer(fm_doc([ 'show', '--json' ]));
}

function flash_copy_plan(settings) {
	if (!fm_settings_ok(settings))
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'copy', 'plan', '--json', ...(settings === false ? [ '--no-settings' ] : []) ]));
}

function flash_copy_start(confirm, settings) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	if (confirm !== 'copy' || !fm_settings_ok(settings))
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'copy', 'run', '--go', '--background', '--json', ...(settings === false ? [ '--no-settings' ] : []) ], 120));
}

// {settings, replace_other} -> the applet's words after the image file, or null
function fm_upgrade_words(a) {
	a = a ?? {};
	if (!fm_settings_ok(a.settings) || (a.replace_other != null && type(a.replace_other) != 'bool'))
		return null;
	return [ ...(a.settings === false ? [ '--no-settings' ] : []), ...(a.replace_other === true ? [ '--replace-other' ] : []) ];
}

function flash_upgrade_plan(a) {
	const w = fm_upgrade_words(a);
	if (w == null)
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'upgrade', 'plan', FM_IMAGE, '--json', ...w ], 60));
}

function flash_upgrade_start(a) {
	const w = fm_upgrade_words(a);
	if (w == null || (a ?? {}).confirm !== 'upgrade')
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'upgrade', 'run', FM_IMAGE, '--go', '--background', '--remove-image', '--json', ...w ], 60));
}

function flash_start_plan(settings) {
	if (settings !== 'today' && settings !== 'own')
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'start', 'plan', '--settings', settings, '--json' ]));
}

function flash_start(confirm, settings) {
	if (confirm !== 'start' || (settings !== 'today' && settings !== 'own'))
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'start', 'run', '--go', '--settings', settings, ...(settings === 'today' ? [ '--background' ] : []), '--json' ], 60));
}

function flash_layout_plan(a) {
	const w = fm_layout_words(a);
	if (w == null)
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'layout', 'plan', '--json', ...w ]));
}

function flash_layout_start(a) {
	if (is_saturn_nand())
		return { ok: false, error: 'unsupported_on_saturn' };
	const w = fm_layout_words(a);
	if (w == null || (a ?? {}).confirm !== 'layout')
		return { error: 'bad_args' };
	return fm_answer(fm_doc([ 'layout', 'run', '--go', '--background', '--json', ...w ], 120));
}

function flash_job_status() {
	const r = fm_doc([ 'status', '--json' ]);
	if (jparse(r.out) == null && r.rc == 1)
		return { state: 'none', doc: null };
	if (r.d == null || type(r.d.flash_map) != 'object')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return { state: (r.rc == 4) ? 'running' : (r.rc == 5) ? 'died' : 'finished', doc: r.d };
}

function flash_backup_plan() {
	const r = fm_doc([ 'backup', '--plan', '--json' ]);
	if (r.d == null || type(r.d.flash_map) != 'object' || type(r.d.flash_map.backup) != 'object')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	const t = gmtime(time());
	// named after the unit as LuCI's own backup is (backup-<hostname>-…): HUAWEI / NOKIA / Alcatel-Lucent unless the user chose
	// another (98_gpon_board), so one file tells the sticks apart (2026-11-11: every stick's was "ma5671a-flash-…")
	let host = replace(trim(readfile('/proc/sys/kernel/hostname') ?? ''), /[^A-Za-z0-9._-]+/g, '_');
	if (host == '' || host == '_')
		host = is_prx300_nand() ? 'prx126-sfp' : 'falcon-sfp';
	return { plan: r.d.flash_map.backup, exec: FM_EXEC,
		 filename: sprintf('%s-flash-%04d%02d%02d-%02d%02d.tar', is_saturn_nand() ? 'saturn' : host, t.year, t.mon, t.mday, t.hour, t.min) };
}
// FLASH-MAP-END

// EEPROM-BACKUP-BEGIN (the GPON › Flash page's SFP EEPROM card): the physical I2C EEPROM chips (24C02 at 0x50/0x51, or at
// 0x4e/0x4f on the EVA_PON boards) hold this module's SFP identity (A0h, 256 bytes) and its optical thresholds and calibration
// (A2h, 256 bytes). Active transceiver ICs such as the MACOM M02180 on PRX126/WAS-110 expose internal DDMI/calibration storage
// behind A0h upper bytes (96-255) and A2h when engineering write-protection is unlocked, so restore is strictly restricted to:
//   - A0h bytes 0-95 (SFF-8472 Base + Extended ID, never bytes 96-255);
//   - A2h skipped completely (0 bytes) on PRX300 or internally calibrated modules (A0h byte 92 bit 5), and bytes 0-95 otherwise;
//   - minimal diff-only writes (only changed contiguous byte spans are written via dd seek/count; unchanged chips/bytes are never written).
// The feature exists ONLY when a chip answers: an at24 sysfs node exists even when the chip NACKs, so a full 256-byte read of
// both nodes is what counts (eb_probe). eeprom_info reports the chip; eeprom_backup returns both images as one JSON document
// (base64, SHA-256 each); eeprom_restore_plan validates an uploaded document WITHOUT writing (schema, size, base64, SHA-256,
// SFF-8472 identifier and checksums) and compares it with the module's current EEPROM; eeprom_restore writes only changed bytes
// inside the safe window through /bin/dd (fixed argv, span data in a private temp file), reads back, verifies, and on failure
// writes only the previously modified bytes back (best effort). Nothing is written without confirm "eeprom-restore".
//   ubus call luci.gpon eeprom_info           READ: { available, reason: 'no_chip'|null, valid, chips: { a0: { addr, path,
//        size, checksum_ok }, a2: { addr, path, size, restore_size, checksum_ok } }, identity: { vendor, oui, part_number,
//        revision, wavelength_nm, serial, date_code } | null }
//   ubus call luci.gpon eeprom_backup         READ: { ok, backup: { schema, created, chips{ a0, a2 }, identity, checks,
//        decoded{ thresholds, calibration }, … }, filename } | { ok: false, error } — `decoded` is informational only (derived
//        from chips.a2.data for human reading); a restore reads only chips.a0/a2 (size, data, sha256), never `decoded`
//   ubus call luci.gpon eeprom_restore_plan '{"text":"…"}'   READ: { ok, plan: { schema, created, identity, current_identity,
//        diff_fields, foreign, current_valid, current_checks, same_a0, same_a2, same, restore_bytes, chips, hashes } } |
//        { ok: false, error }
//   ubus call luci.gpon eeprom_restore '{"text":"…","confirm":"eeprom-restore"}'   WRITE: { ok, result: 'ok'|'write_failed'|
//        'verify_failed', failed_chip, rc, rollback: { attempted, ok }|null, written, reboot_required } | { ok: false, error }
// EEPROM-BACKUP-PATHS BEGIN (a sandbox test may rewrite exactly these lines)
const EB_SCHEMA = 'peterpon-eeprom/1';
const EB_CHIPS = [
	{ a0: { path: '/sys/bus/i2c/devices/0-0050/eeprom', addr: '0x50' }, a2: { path: '/sys/bus/i2c/devices/0-0051/eeprom', addr: '0x51' } },
	{ a0: { path: '/sys/bus/i2c/devices/0-004e/eeprom', addr: '0x4e' }, a2: { path: '/sys/bus/i2c/devices/0-004f/eeprom', addr: '0x4f' } }
];
const EB_TMP = '/tmp';
const EB_DD = '/bin/dd';
const EB_A0_BYTES = 96;
const EB_A2_BYTES = 96;
const EB_MAX_TEXT = 16384;
// EEPROM-BACKUP-PATHS END

// Active optical transceiver ICs (PRX300 / M02180 or any internally-calibrated SFF-8472 module, A0h[92] bit 5)
// keep internal DDMI/laser calibration behind A2h when unlocked; never write A2h on those modules.
function eb_a2_restore_bytes(a0) {
	if (is_prx300_nand() || is_saturn_nand())
		return 0;
	if (type(a0) == 'string' && length(a0) > 92 && ((ord(a0, 92) ?? 0) & 0x20))
		return 0;
	return EB_A2_BYTES;
}

function eb_diff_count(a, b) {
	const n = length(a) < length(b) ? length(a) : length(b);
	let diff = 0;
	for (let i = 0; i < n; i++)
		if (ord(a, i) !== ord(b, i))
			diff++;
	return diff;
}

let eb_digest_mod = null;
function eb_sha(s) {
	if (eb_digest_mod == null) {
		try { eb_digest_mod = require('digest'); } catch (e) { eb_digest_mod = false; }
	}
	if (!eb_digest_mod)
		return null;
	try { return eb_digest_mod.sha256(s); } catch (e) { return null; }
}

// the chip answers only when a full 256-byte read succeeds (an at24 sysfs node exists even when the chip does not answer)
function eb_read(path) {
	try {
		const s = readfile(path);
		return (type(s) == 'string' && length(s) == 256) ? s : null;
	} catch (e) {
		return null;
	}
}

function eb_probe() {
	for (let c in EB_CHIPS) {
		const a0 = eb_read(c.a0.path), a2 = eb_read(c.a2.path);
		if (a0 != null && a2 != null)
			return { found: true, a0: { path: c.a0.path, addr: c.a0.addr, data: a0 }, a2: { path: c.a2.path, addr: c.a2.addr, data: a2 } };
	}
	return { found: false };
}

function eb_sum(b, n) {
	let s = 0;
	for (let i = 0; i < n; i++)
		s += ord(b, i) ?? 0;
	return s & 0xff;
}
function eb_a0_id_ok(b) { return ord(b, 0) == 3; }                                   // SFF-8472 A0h identifier: SFP
function eb_a0_checksum(b) { return eb_sum(b, 63) == (ord(b, 63) ?? -1); }            // SFF-8472 CC_BASE (bytes 0-62)
function eb_a2_checksum(b) { return eb_sum(b, 95) == (ord(b, 95) ?? -1); }            // SFF-8472 CC_DMI (bytes 0-94)

// a fixed-width printable string field of the A0h table (NUL-terminated, trailing blanks trimmed)
function eb_field(b, off, len) {
	let s = '';
	for (let i = off; i < off + len; i++) {
		const c = ord(b, i);
		if (c == null || c == 0)
			break;
		if (c >= 32 && c < 127)
			s += chr(c);
	}
	return trim(s);
}

function eb_identity(a0) {
	return {
		vendor: eb_field(a0, 20, 16),
		oui: sprintf('%02X:%02X:%02X', ord(a0, 37) ?? 0, ord(a0, 38) ?? 0, ord(a0, 39) ?? 0),
		part_number: eb_field(a0, 40, 16),
		revision: eb_field(a0, 56, 4),
		wavelength_nm: ((ord(a0, 60) ?? 0) << 8) | (ord(a0, 61) ?? 0),
		serial: eb_field(a0, 68, 16),
		date_code: eb_field(a0, 84, 8)
	};
}
const EB_ID_FIELDS = [ 'vendor', 'oui', 'part_number', 'revision', 'wavelength_nm', 'serial', 'date_code' ];
function eb_id_diff(a, b) {
	const out = [];
	for (let k in EB_ID_FIELDS)
		if (a[k] !== b[k])
			push(out, k);
	return out;
}

// ---- decoded A2h (informational only: written into a backup document for a person to read, never used by a restore) ----
let eb_math_mod = null;
function eb_math() {
	if (eb_math_mod == null) {
		try { eb_math_mod = require('math'); } catch (e) { eb_math_mod = false; }
	}
	return eb_math_mod || null;
}
function eb_u16(b, off) { return ((ord(b, off) ?? 0) << 8) | (ord(b, off + 1) ?? 0); }
function eb_s16(b, off) { const u = eb_u16(b, off); return (u & 0x8000) ? u - 0x10000 : u; }
function eb_hex32(b, off) {
	return sprintf('0x%02x%02x%02x%02x', ord(b, off) ?? 0, ord(b, off + 1) ?? 0, ord(b, off + 2) ?? 0, ord(b, off + 3) ?? 0);
}
function eb_pow2(k) {
	let v = 1.0;
	if (k >= 0) { for (let i = 0; i < k; i++) v *= 2.0; }
	else { for (let i = 0; i < -k; i++) v /= 2.0; }
	return v;
}
// SFF-8472 stores the Rx_PWR(4..0) coefficients as IEEE-754 single precision, big-endian; inf/NaN -> null (not JSON numbers)
function eb_f32(b, off) {
	const u = ((ord(b, off) ?? 0) * 16777216) + ((ord(b, off + 1) ?? 0) << 16) + ((ord(b, off + 2) ?? 0) << 8) + (ord(b, off + 3) ?? 0);
	const sign = (u & 0x80000000) ? -1 : 1;
	const exp = (u >> 23) & 0xff;
	const frac = u & 0x7fffff;
	if (exp == 0xff)
		return null;
	if (exp == 0)
		return frac ? sign * frac * eb_pow2(-149) : 0.0;
	return sign * (1.0 + frac / 8388608.0) * eb_pow2(exp - 127);
}
function eb_round(v, n) {
	const m = [ 1, 10, 100, 1000, 10000 ][n] ?? 1;
	return (v < 0 ? -int(-v * m + 0.5) : int(v * m + 0.5)) / (m + 0.0);
}
// dBm of a power word (0.1 uW units), as sfp_i2c.json's thresholds read it: 10*log10(raw/10000 mW), 2 decimals; 0 -> null
function eb_dbm(raw) {
	if (!raw)
		return null;
	const m = eb_math();
	if (!m)
		return null;
	return eb_round(10 * (m.log(raw / 10000.0) / m.log(10)), 2);
}
// SFF-8472 A2h bytes 0-39 (alarm/warning thresholds) and 56-91 (external calibration constants) plus A0h bytes 92-94
// (DDM type / enhanced options / compliance) as readable values. Same conversions as sfp_i2c.json's thresholds:
// temperature s16/256 C; Vcc u16/10000 V; Tx bias u16/500 mA; power u16/10 uW.
function eb_decode_a2(a0, a2) {
	const names = [ 'temperature', 'vcc', 'tx_bias', 'tx_power', 'rx_power' ];
	const units = [ 'C', 'V', 'mA', 'uW', 'uW' ];
	const lims = [ 'high_alarm', 'low_alarm', 'high_warning', 'low_warning' ];
	const thresholds = {};
	for (let q = 0; q < 5; q++) {
		const t = { unit: units[q] };
		for (let k = 0; k < 4; k++) {
			const off = q * 8 + k * 2, raw = eb_u16(a2, off);
			if (q == 0)
				t[lims[k]] = { raw: raw, value: eb_round(eb_s16(a2, off) / 256.0, 2) };
			else if (q == 1)
				t[lims[k]] = { raw: raw, value: eb_round(raw / 10000.0, 4) };
			else if (q == 2)
				t[lims[k]] = { raw: raw, value: eb_round(raw / 500.0, 4) };
			else
				t[lims[k]] = { raw: raw, value: eb_round(raw / 10.0, 1), dbm: eb_dbm(raw) };
		}
		thresholds[names[q]] = t;
	}
	const f32 = function(off) { return { raw: eb_hex32(a2, off), value: eb_f32(a2, off) }; };
	return {
		informational_only: true,
		note: 'Decoded from chips.a0.data / chips.a2.data (SFF-8472 thresholds, calibration constants and DDM flags) for human reading only; a restore uses chips.a0.data and chips.a2.data, never this block.',
		thresholds: thresholds,
		calibration: {
			rx_pwr: {
				rx_pwr4: f32(56),
				rx_pwr3: f32(60),
				rx_pwr2: f32(64),
				rx_pwr1: f32(68),
				rx_pwr0: f32(72)
			},
			tx_i: { slope: eb_u16(a2, 76), offset: eb_s16(a2, 78), unit: '0.1 uA' },
			tx_pwr: { slope: eb_u16(a2, 80), offset: eb_s16(a2, 82), unit: '0.1 uW' },
			temperature: { slope: eb_u16(a2, 84), offset: eb_s16(a2, 86), unit: '1/256 C' },
			vcc: { slope: eb_u16(a2, 88), offset: eb_s16(a2, 90), unit: '0.1 mV' },
			ddm_type: ord(a0, 92) ?? 0,
			enhanced_options: ord(a0, 93) ?? 0,
			sff8472_compliance: ord(a0, 94) ?? 0
		}
	};
}

// the backup document -> { schema, created, a0, a2, identity } or { error: CODE }. Only schema and chips.a0/a2 (size, data,
// sha256) are read: `identity`, `checks` and the human-readable `decoded` block are informational and never trusted here.
function eb_parse_backup(text) {
	if (type(text) != 'string' || length(text) == 0)
		return { error: 'bad_file' };
	if (length(text) > EB_MAX_TEXT)
		return { error: 'too_large' };
	let d;
	try { d = json(text); } catch (e) { return { error: 'bad_json' }; }
	if (type(d) != 'object' || d.schema != EB_SCHEMA || type(d.chips) != 'object')
		return { error: 'bad_schema' };
	const raw = {};
	for (let name in [ 'a0', 'a2' ]) {
		const c = d.chips[name];
		if (type(c) != 'object')
			return { error: 'bad_schema' };
		if (type(c.size) != 'int' || c.size != 256)
			return { error: 'bad_size' };
		if (type(c.data) != 'string' || length(c.data) > 512 || !match(c.data, /^[A-Za-z0-9+\/]+={0,2}$/))
			return { error: 'bad_data' };
		const b = b64dec(c.data);
		if (b == null)
			return { error: 'bad_data' };
		if (length(b) != 256)
			return { error: 'bad_size' };
		if (b64enc(b) != c.data)                 // the canonical form: no padding or character the encoder would not make
			return { error: 'bad_data' };
		const sha = eb_sha(b);
		if (sha == null || type(c.sha256) != 'string' || c.sha256 != sha)
			return { error: 'bad_sha256' };
		raw[name] = b;
	}
	if (!eb_a0_id_ok(raw.a0))
		return { error: 'bad_a0_id' };
	if (!eb_a0_checksum(raw.a0))
		return { error: 'bad_a0_checksum' };
	if (!eb_a2_checksum(raw.a2))
		return { error: 'bad_a2_checksum' };
	return { schema: d.schema, created: (type(d.created) == 'string') ? d.created : null,
		a0: raw.a0, a2: raw.a2, identity: eb_identity(raw.a0) };
}

function eeprom_info() {
	const p = eb_probe();
	if (!p.found)
		return { available: false, reason: 'no_chip', platform: is_prx300_nand() ? 'prx300' : null };
	const a0ok = eb_a0_id_ok(p.a0.data) && eb_a0_checksum(p.a0.data);
	const a2ok = eb_a2_checksum(p.a2.data);
	const a2_len = eb_a2_restore_bytes(p.a0.data);
	return {
		available: true,
		reason: null,
		platform: is_prx300_nand() ? 'prx300' : null,
		valid: a0ok && a2ok,
		a2_protected: a2_len == 0,
		chips: {
			a0: { addr: p.a0.addr, path: p.a0.path, size: 256, restore_size: EB_A0_BYTES, checksum_ok: a0ok },
			a2: { addr: p.a2.addr, path: p.a2.path, size: 256, restore_size: a2_len, checksum_ok: a2ok }
		},
		identity: a0ok ? eb_identity(p.a0.data) : null
	};
}

function eeprom_backup() {
	const p = eb_probe();
	if (!p.found)
		return { ok: false, error: 'no_chip' };
	const sha0 = eb_sha(p.a0.data), sha2 = eb_sha(p.a2.data);
	if (sha0 == null || sha2 == null)
		return { ok: false, error: 'failed' };
	const a2_len = eb_a2_restore_bytes(p.a0.data);
	const t = gmtime(time());
	const doc = {
		schema: EB_SCHEMA,
		created: sprintf('%04d-%02d-%02dT%02d:%02d:%02dZ', t.year, t.mon, t.mday, t.hour, t.min, t.sec),
		chips: {
			a0: { addr: p.a0.addr, size: 256, sha256: sha0, data: b64enc(p.a0.data) },
			a2: { addr: p.a2.addr, size: 256, sha256: sha2, data: b64enc(p.a2.data) }
		},
		identity: eb_identity(p.a0.data),
		checks: { a0: eb_a0_checksum(p.a0.data), a2: eb_a2_checksum(p.a2.data) },
		decoded: eb_decode_a2(p.a0.data, p.a2.data),
		restore_bytes: { a0: EB_A0_BYTES, a2: a2_len },
		note: a2_len == 0
			? 'Full 256-byte A0h/A2h snapshot. Restore writes only changed bytes in A0h 0-95 (SFF-8472 identity); A0h 96-255 and A2h are protected to preserve transceiver internal calibration.'
			: 'Full 256-byte A0h/A2h snapshot. Restore writes only changed bytes in A0h 0-95 and A2h 0-95; A0h 96-255 and A2h 96-255 are not restored.'
	};
	return { ok: true, backup: doc,
		filename: sprintf('eeprom-backup-%04d%02d%02d-%02d%02d.json', t.year, t.mon, t.mday, t.hour, t.min) };
}

function eeprom_restore_plan(text) {
	const p = eb_probe();
	if (!p.found)
		return { ok: false, error: 'no_chip' };
	const b = eb_parse_backup(text);
	if (b.error)
		return { ok: false, error: b.error };
	const cur_a0 = p.a0.data, cur_a2 = p.a2.data;
	const cur_a0_ok = eb_a0_id_ok(cur_a0) && eb_a0_checksum(cur_a0);
	const cur_a2_ok = eb_a2_checksum(cur_a2);
	const cur_id = cur_a0_ok ? eb_identity(cur_a0) : null;
	const a2_len = eb_a2_restore_bytes(cur_a0);
	const b_a0 = substr(b.a0, 0, EB_A0_BYTES), c_a0 = substr(cur_a0, 0, EB_A0_BYTES);
	const b_a2 = a2_len ? substr(b.a2, 0, a2_len) : '', c_a2 = a2_len ? substr(cur_a2, 0, a2_len) : '';
	const a0_diff_bytes = eb_diff_count(c_a0, b_a0);
	const a2_diff_bytes = a2_len ? eb_diff_count(c_a2, b_a2) : 0;
	const same_a0 = (a0_diff_bytes == 0);
	const same_a2 = (a2_diff_bytes == 0);
	const diff = cur_id ? eb_id_diff(b.identity, cur_id) : [];
	return {
		ok: true,
		plan: {
			schema: b.schema,
			created: b.created,
			identity: b.identity,
			current_identity: cur_id,
			diff_fields: diff,
			foreign: (cur_id != null) && (length(diff) > 0),
			current_valid: cur_a0_ok && cur_a2_ok,
			current_checks: { a0: cur_a0_ok, a2: cur_a2_ok },
			a2_protected: a2_len == 0,
			a0_diff_bytes: a0_diff_bytes,
			a2_diff_bytes: a2_diff_bytes,
			same_a0: same_a0,
			same_a2: same_a2,
			same: same_a0 && same_a2,
			restore_bytes: { a0: EB_A0_BYTES, a2: a2_len },
			chips: { a0: p.a0.addr, a2: p.a2.addr },
			hashes: { backup_a0: eb_sha(b_a0), backup_a2: eb_sha(b_a2), current_a0: eb_sha(c_a0), current_a2: eb_sha(c_a2) }
		}
	};
}

// write ONLY changed contiguous byte spans between `old_data` and `new_data` via dd seek/count:
// never touches unchanged bytes or offsets outside the safe window.
function eb_write_diff(path, old_data, new_data, dir, tag) {
	const n = length(new_data);
	let i = 0, written = 0, spans = 0;
	while (i < n) {
		if (ord(old_data, i) === ord(new_data, i)) {
			i++;
			continue;
		}
		const start = i;
		while (i < n && ord(old_data, i) !== ord(new_data, i))
			i++;
		const len = i - start;
		const chunk = substr(new_data, start, len);
		const f = sprintf('%s/%s-%d.bin', dir, tag, start);
		const h = open(f, 'w', 0o600);
		if (!h)
			return { rc: -1, written: written, spans: spans };
		const w = h.write(chunk), c = h.close();
		if (w != len || !c)
			return { rc: -1, written: written, spans: spans };
		const r = exec_argv(EB_DD, [ 'if=' + f, 'of=' + path, 'bs=1', 'seek=' + start, 'count=' + len, 'conv=notrunc' ], { secs: 20 });
		if (r.rc != 0)
			return { rc: r.rc || -1, written: written, spans: spans };
		written += len;
		spans++;
	}
	return { rc: 0, written: written, spans: spans };
}

function eeprom_restore(text, confirm) {
	if (confirm !== 'eeprom-restore')
		return { ok: false, error: 'bad_confirm' };
	const p = eb_probe();
	if (!p.found)
		return { ok: false, error: 'no_chip' };
	const b = eb_parse_backup(text);
	if (b.error)
		return { ok: false, error: b.error };
	const a0_len = EB_A0_BYTES;
	const a2_len = eb_a2_restore_bytes(p.a0.data);
	const orig_a0s = substr(p.a0.data, 0, a0_len), b_a0s = substr(b.a0, 0, a0_len);
	const orig_a2s = a2_len ? substr(p.a2.data, 0, a2_len) : '', b_a2s = a2_len ? substr(b.a2, 0, a2_len) : '';
	const need_a0 = (b_a0s !== orig_a0s);
	const need_a2 = (a2_len > 0) && (b_a2s !== orig_a2s);
	if (!need_a0 && !need_a2) {
		return {
			ok: true,
			result: 'ok',
			error: null,
			written: {
				a0: { bytes: 0, window: a0_len, skipped: true, verified: true, sha256: eb_sha(orig_a0s) },
				a2: { bytes: 0, window: a2_len, skipped: true, protected: a2_len == 0, verified: true, sha256: eb_sha(orig_a2s) }
			},
			rollback: null,
			reboot_required: false
		};
	}
	const dir = tmp_new(EB_TMP, 'eeprom');
	if (!dir)
		return { ok: false, error: 'tmp_failed' };

	let a0_touched = false, a2_touched = false;
	// put only the touched previous bytes back after a failed write or verification (best effort)
	const rollback = function() {
		let ok = true;
		if (a0_touched) {
			const cur = eb_read(p.a0.path);
			const cur_s = (cur != null) ? substr(cur, 0, a0_len) : b_a0s;
			const r1 = eb_write_diff(p.a0.path, cur_s, orig_a0s, dir, 'rollback-a0');
			const v1 = eb_read(p.a0.path);
			ok = ok && r1.rc == 0 && v1 != null && substr(v1, 0, a0_len) === orig_a0s;
		}
		if (a2_touched) {
			const cur = eb_read(p.a2.path);
			const cur_s = (cur != null) ? substr(cur, 0, a2_len) : b_a2s;
			const r2 = eb_write_diff(p.a2.path, cur_s, orig_a2s, dir, 'rollback-a2');
			const v2 = eb_read(p.a2.path);
			ok = ok && r2.rc == 0 && v2 != null && substr(v2, 0, a2_len) === orig_a2s;
		}
		return { attempted: a0_touched || a2_touched, ok: ok };
	};
	const failed = function(chip, kind, rc, rb) {
		tmp_free(dir);
		return { ok: false, result: kind, error: kind, failed_chip: chip, rc: rc ?? null, rollback: rb ?? null,
			reboot_required: !(rb && rb.ok) };
	};

	let a0_written = 0, a2_written = 0;
	let v_a0 = p.a0.data, v_a2 = p.a2.data;

	if (need_a0) {
		a0_touched = true;
		const r = eb_write_diff(p.a0.path, orig_a0s, b_a0s, dir, 'write-a0');
		if (r.rc != 0)
			return failed('a0', 'write_failed', r.rc, rollback());
		a0_written = r.written;
		v_a0 = eb_read(p.a0.path);
		if (v_a0 == null || substr(v_a0, 0, a0_len) !== b_a0s)
			return failed('a0', 'verify_failed', 0, rollback());
	}

	if (need_a2) {
		a2_touched = true;
		const r = eb_write_diff(p.a2.path, orig_a2s, b_a2s, dir, 'write-a2');
		if (r.rc != 0)
			return failed('a2', 'write_failed', r.rc, rollback());
		a2_written = r.written;
		v_a2 = eb_read(p.a2.path);
		if (v_a2 == null || substr(v_a2, 0, a2_len) !== b_a2s)
			return failed('a2', 'verify_failed', 0, rollback());
	}

	tmp_free(dir);
	return {
		ok: true,
		result: 'ok',
		error: null,
		written: {
			a0: { bytes: a0_written, window: a0_len, skipped: !need_a0, verified: true, sha256: eb_sha(substr(v_a0, 0, a0_len)) },
			a2: { bytes: a2_written, window: a2_len, skipped: !need_a2, protected: a2_len == 0, verified: true, sha256: eb_sha(a2_len ? substr(v_a2, 0, a2_len) : '') }
		},
		rollback: null,
		reboot_required: true
	};
}
// EEPROM-BACKUP-END

// STICK-ID-BEGIN (TASKS #640, W847; omci-utils-ng src/stick_id, STATUS_SCHEMA.md §33; design port_scoping/STICK_IDENTIFICATION.md
// §5). Which FALC ON SFP stick this is, as THREE separate verdicts — board family (the U-Boot partition's sha256 + U-Boot's flash
// map), EEPROM (a physical chip or the SoC's emulation, from the record of this boot's `sfp_i2c -d yes` check — the bus is never
// probed again), maker history (factory env marks only) — plus the safety line (a chip AND our A0h at 0x50). READ ONLY: `omng
// stick_id` opens everything O_RDONLY (the env through fw_printenv's lock). On demand, never cached or polled (one call reads the
// 256 KiB U-Boot partition and hashes it). sid_rpc.py runs this block in the target ucode under qemu with a stub applet.
//   ubus call luci.gpon stick_id        the omci-ng/1 document (tool stick_id) exactly as `omng stick_id --json` prints it;
//        { error: 'timeout' | 'failed', rc? }
// STICK-ID-PATHS BEGIN (sid_rpc.py rewrites exactly these lines)
const SID_BIN = '/usr/sbin/omng';
const SID_TIMEOUT = 10;
// STICK-ID-PATHS END

function stick_id() {
	const r = omng_doc(SID_BIN, [ 'stick_id', '--json' ], 'stick_id', SID_TIMEOUT);
	const d = r.d;
	if (d == null || type(d.stick_id.errors) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return d;
}
// STICK-ID-END
// GOI-DECODE-BEGIN (TASKS #539; port_scoping/a4_specs/W630_goi_config_decode.md). The Optical Calibration page's decode: `omng
// goi_decode --env` reads the env's goi_config (fw_printenv's lock, never a write), the rootfs goi_defaults and the driver's
// /proc/driver/optic/temptable + its receiver configuration (a getter ioctl), and prints ONE goi_decode/1 document — handed to
// the page as is, on demand only (it is this unit's calibration: shown on the unit, never cached, published or exported).
// goi_decode_test.py (rpc.*) runs this block in the target ucode under qemu with a stub applet.
//   ubus call luci.gpon goi_decode   { doc } — doc = the goi_decode/1 document; { error: 'failed' | 'timeout', rc? }
// GOI-DECODE-PATHS BEGIN (goi_decode_test.py rewrites exactly these lines)
const GD_BIN = '/usr/sbin/omng';
const GD_TIMEOUT = 20;
// GOI-DECODE-PATHS END

function goi_decode() {
	const r = exec_argv(GD_BIN, [ 'goi_decode', '--env' ], { secs: GD_TIMEOUT });
	const d = jparse(r.out);
	if (type(d) != 'object' || d.schema != 'goi_decode/1' || d.tool != 'goi_decode' || type(d.fields) != 'array')
		return { error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };
	return { doc: d };
}
// GOI-DECODE-END
// LIGHT-LIMITS-BEGIN (TASKS #545). The receiver levels the stick itself acts on, from the driver's receiver configuration:
// `optic bosarcg` (FIO_BOSA_RX_CFG_GET, a getter — oracle bosa_rx_cfg_get only loads; the same bytes goi_decode's live.rx_cfg
// reads), each a q17 mW word (value / 131072 = mW). los_set/los_clear: the driver's loss-of-signal raise/clear (goi_defaults
// LosThreshold_*); overload: RxOverloadThreshold; power_low/power_high: the receive-power alarm levels (set at runtime — omcid,
// INFERENCE: ANI-G's optical thresholds). The router's own levels (the EEPROM's A2 table) are in /var/run/omci-ng/sfp_i2c.json,
// which the pages read themselves. One CLI call (~10 ms), so nothing is cached.
//   ubus call luci.gpon light_limits   { los_set: { q17, nw }, los_clear, overload, power_low, power_high } (null when 0 or
//                                       unread), or { error: 'unread' }
function light_limits() {
	const kv = {};
	for (let w in split(trim(run(OPTIC + ' bosarcg', 3)), /[ \t\n]+/)) {
		const m = match(w, /^([a-z_]+)=(-?[0-9]+)$/);
		if (m)
			kv[m[1]] = +m[2];
	}
	if (kv.errorcode === 0) {
		const q = function(k) {
			const v = kv[k];
			return (type(v) == 'int' && v > 0) ? { q17: v, nw: v * 1000000.0 / 131072 } : null;
		};
		return { los_set: q('los_threshold_set'), los_clear: q('los_threshold_clear'), overload: q('rx_overload_threshold'),
			power_low: q('power_threshold_low'), power_high: q('power_threshold_high') };
	}
	const rx_lim = (raw) => (type(raw) == 'int' && raw > 0 && raw < 65535)
		? { q17: int(raw * 100.0 * 131072 / 1000000.0), nw: raw * 100.0 } : null;
	const a2 = readfile('/sys/bus/i2c/devices/0-0051/eeprom');
	if (type(a2) == 'string' && length(a2) >= 40) {
		const be16 = (off) => ((ord(a2, off) ?? 0) << 8) | (ord(a2, off + 1) ?? 0);
		return {
			los_set: rx_lim(be16(34)),
			los_clear: null,
			overload: rx_lim(be16(32)),
			power_low: rx_lim(be16(38)),
			power_high: rx_lim(be16(36))
		};
	}
	const sfp = jparse(readfile('/var/run/omci-ng/sfp_i2c.json'));
	const rxp = (type(sfp) == 'object' && type(sfp.sfp_i2c) == 'object' &&
		type(sfp.sfp_i2c.thresholds) == 'object' && type(sfp.sfp_i2c.thresholds.rx_power) == 'object')
		? sfp.sfp_i2c.thresholds.rx_power : null;
	if (rxp) {
		return {
			los_set: rx_lim(rxp.low_alarm?.raw),
			los_clear: null,
			overload: rx_lim(rxp.high_alarm?.raw),
			power_low: rx_lim(rxp.low_warning?.raw),
			power_high: rx_lim(rxp.high_warning?.raw)
		};
	}
	return { error: 'unread' };
}
// LIGHT-LIMITS-END

// MAC-TABLE-BEGIN (TASKS #546 §10; port_scoping/a4_specs/W656_learned_mac_table.md). The learned MAC table — "devices behind the
// module" — as mod_onu's own /proc view prints it: gpe_shortfwdmac = ONU_GPE_SHORT_FWD_TABLE_MAC (COP 1 table 2, id 10, 1024 rows),
// one row per valid unicast entry (W656 §1: the driver walks every row with COP READs and writes no row; like 7.5.1 it also turns
// COP 1's trace mode off first, W656 §2), and gpe_bridgeport (a PE table read) for which bridge port is which side: tp_type 0 =
// PPTP Ethernet UNI (the LAN side, the router behind the stick), 2 = 802.1p mapper / 3 = ITP (the network side; the MSB of tp_type
// is the driver's ANI flag). Plus LEARNING_FAIL ("learning not successful", e.g. a full table or a port's learning limit) per bridge
// in use: `onu gpe_sce_counter_get 4 <bridge>`, a COP counter READ that never clears it (W656 §4), all bridges in ONE shell.
// The MACs are returned as read: D12 — the page shows everything and rpcd sits behind the login; nothing that leaves the unit
// calls this method (pon_watch reads the file itself, and only with the user's consent: its PROC_CONSENT). Values the driver
// prints as a blank cell are 0 (its cprintf). At most one reading per MAC_TABLE_MIN_S seconds (the walk costs ~5-10 ms of COP
// reads and spawns `onu`): a call inside that window answers the last reading with its age.
//   ubus call luci.gpon mac_table   { read: [files], entries: [ { row, mac, bridge_index, bridge_port_index, key_code, fid,
//                                     learning_time_stamp, activity, dynamic_enable, limitation, kind: 'mac'|'other', side } ],
//                                     total, active, dynamic, other, skipped, ports: [ { bridge_port_index, bridge_index, tp_type,
//                                     tp_pointer, learning_enable, side, entries, active } ], behind: { entries, active } | null,
//                                     learning_fail: [ { bridge_index, count } ] | null, age_s }
//                                   | { error: 'absent' | 'unread' | 'format', file }
const MAC_TABLE_MIN_S = 5;
const MAC_TABLE_FIELDS = [ 'bridge_index', 'bridge_port_index', 'key_code', 'fid', 'learning_time_stamp', 'activity',
	'dynamic_enable', 'limitation' ];
const MAC_TABLE_PORT_FIELDS = [ 'bridge_index', 'tp_type', 'tp_pointer', 'learning_enable' ];
const MAC_TABLE_SIDE = [ 'uni', null, 'ani', 'ani' ];    // tp_type: 0 PPTP Ethernet UNI · 1 reserved · 2 802.1p mapper · 3 ITP
let mac_table_last = null, mac_table_ts = -1000;

// "0x%04x%08x" (12 hex digits) -> "aa:bb:cc:dd:ee:ff"; a blank cell is the zero address; anything else null
function mt_mac(c) {
	const t = lc(trim(c ?? ''));
	if (t == '')
		return '00:00:00:00:00:00';
	const m = match(t, /^0x([0-9a-f]{12})$/);
	if (!m)
		return null;
	const p = [];
	for (let i = 0; i < 12; i += 2)
		push(p, substr(m[1], i, 2));
	return join(':', p);
}

function mac_table_prx300() {
	const swdev = '/dev/switch_api/0';
	const dppath = '/sys/kernel/debug/dp/port';
	const ports = {};
	const read = [ swdev ];
	const dptxt = readfile(dppath);
	if (type(dptxt) == 'string') {
		push(read, dppath);
		let side = null;
		for (let l in split(dptxt, '\n')) {
			const pm = match(l, /^([0-9]+):.*dp_port=([0-9]+)/);
			if (pm) {
				const dp = +pm[2];
				side = (dp == 2) ? 'ani' : (dp == 4) ? 'uni' : null;
				continue;
			}
			const bm = match(l, /bp=([0-9]+)\(([^)]*)\)/);
			if (bm) {
				const bp = +bm[1];
				const fm = match(bm[2], /Fid=([0-9]+)/);
				const fid = fm ? +fm[1] : null;
				ports['' + bp] = {
					bridge_port_index: bp,
					bridge_index: fid,
					tp_type: (side == 'uni' ? 0 : side == 'ani' ? 2 : null),
					tp_pointer: null,
					learning_enable: 1,
					side: side,
					entries: 0,
					active: 0
				};
			}
		}
	}
	const out = exec_argv(ONU, [ 'gsw_macs' ], { secs: 5 }).out ?? '';
	if (index(out, 'errorcode=0') < 0)
		return { error: 'unread', file: swdev };
	const entries = [];
	let active = 0, dynamic = 0;
	for (let l in split(out, '\n')) {
		const em = match(l, /^mac=([0-9a-f:]+)[ \t]+fid=([0-9]+)[ \t]+bp=([0-9]+)[ \t]+static=([01])[ \t]+age=(-?[0-9]+)[ \t]+hit=([01])[ \t]+subif=([0-9]+)/);
		if (!em)
			continue;
		const fid = +em[2], is_static = (+em[4] != 0), age = +em[5], hit = (+em[6] != 0);
		let raw_bp = +em[3], bp = raw_bp;
		if (raw_bp >= 0x80000000) {
			let mask = raw_bp - 0x80000000;
			bp = 0;
			if (mask > 0) {
				while ((mask & 1) == 0 && bp < 31) {
					mask >>= 1;
					bp++;
				}
			}
		}
		const key = '' + bp;
		let p = ports[key];
		if (!p) {
			p = {
				bridge_port_index: bp,
				bridge_index: fid,
				tp_type: null,
				tp_pointer: null,
				learning_enable: 1,
				side: null,
				entries: 0,
				active: 0
			};
			ports[key] = p;
		}
		const e = {
			row: length(entries),
			mac: em[1],
			bridge_index: fid,
			bridge_port_index: bp,
			key_code: 0,
			fid: fid,
			learning_time_stamp: age,
			activity: (hit || age > 0) ? 1 : 0,
			dynamic_enable: is_static ? 0 : 1,
			limitation: 0,
			kind: 'mac',
			side: p.side
		};
		push(entries, e);
		p.entries++;
		if (e.activity) {
			p.active++;
			active++;
		}
		if (e.dynamic_enable)
			dynamic++;
	}
	const plist = sort(values(ports), (a, b) => a.bridge_port_index - b.bridge_port_index);
	let behind = null;
	if (type(dptxt) == 'string') {
		behind = { entries: 0, active: 0 };
		for (let p in plist)
			if (p.side == 'uni') {
				behind.entries += p.entries;
				behind.active += p.active;
			}
	}
	return {
		read: read,
		entries: entries,
		total: length(entries),
		active: active,
		dynamic: dynamic,
		other: 0,
		skipped: 0,
		ports: plist,
		behind: behind,
		learning_fail: null
	};
}

function mac_table_read() {
	const file = ONU_PROC + '/gpe_shortfwdmac';
	if (!stat(file)) {
		if (is_saturn_nand())
			return { read: [], entries: [], total: 0, active: 0, dynamic: 0, other: 0, skipped: 0, ports: [], behind: null, learning_fail: null };
		if (stat('/dev/switch_api/0'))
			return mac_table_prx300();
		return { error: 'absent', file: file };
	}
	const text = readfile(file);
	if (text == null || text == '')
		return { error: 'unread', file: file };
	const t = mt_table(text);
	if (t.cols == null || t.cols.no !== 0 || t.cols.mac_address == null ||
	    length(filter(MAC_TABLE_FIELDS, (k) => t.cols[k] == null)))
		return { error: 'format', file: file };
	const read = [ file ];

	// the bridge ports (valid rows only: the driver prints no other)
	const ports = {};
	const pfile = ONU_PROC + '/gpe_bridgeport';
	const ptext = readfile(pfile);
	const pt = ptext ? mt_table(ptext) : null;
	const ports_ok = pt != null && pt.cols != null && !length(filter(MAC_TABLE_PORT_FIELDS, (k) => pt.cols[k] == null));
	if (ports_ok) {
		push(read, pfile);
		for (let r in pt.rows) {
			const p = { bridge_port_index: mt_num(r[0]), entries: 0, active: 0 };
			for (let k in MAC_TABLE_PORT_FIELDS)
				p[k] = mt_num(r[pt.cols[k]]);
			if (p.bridge_port_index == null)
				continue;
			p.side = (p.tp_type != null) ? (MAC_TABLE_SIDE[p.tp_type] ?? null) : null;
			ports['' + p.bridge_port_index] = p;
		}
	}

	const entries = [];
	let active = 0, dynamic = 0, other = 0, skipped = 0;
	for (let r in t.rows) {
		const e = { row: mt_num(r[0]), mac: mt_mac(r[t.cols.mac_address]) };
		for (let k in MAC_TABLE_FIELDS)
			e[k] = mt_num(r[t.cols[k]]);
		if (e.row == null || e.mac == null || length(filter(MAC_TABLE_FIELDS, (k) => e[k] == null))) {
			skipped++;
			continue;
		}
		// key codes 0/1/2 are layer-2 (MAC) keys; any other (4 = IPv4, …) is a forwarding entry whose first column is no MAC
		e.kind = (e.key_code <= 2) ? 'mac' : 'other';
		const key = '' + e.bridge_port_index;
		let p = ports[key];
		if (!p) {
			p = { bridge_port_index: e.bridge_port_index, bridge_index: null, tp_type: null, tp_pointer: null,
				learning_enable: null, side: null, entries: 0, active: 0 };
			ports[key] = p;
		}
		e.side = p.side;
		push(entries, e);
		if (e.kind != 'mac') {
			other++;
			continue;
		}
		p.entries++;
		if (e.activity) {
			p.active++;
			active++;
		}
		if (e.dynamic_enable)
			dynamic++;
	}
	const plist = sort(values(ports), (a, b) => a.bridge_port_index - b.bridge_port_index);
	let behind = null;
	if (ports_ok) {
		behind = { entries: 0, active: 0 };
		for (let p in plist)
			if (p.side == 'uni') {
				behind.entries += p.entries;
				behind.active += p.active;
			}
	}

	// LEARNING_FAIL of every bridge in use (the ports' and the entries'; bridge 0 when neither names one), one shell for all
	const seen = {};
	for (let p in plist)
		if (p.bridge_index != null && p.bridge_index >= 0 && p.bridge_index < 8)
			seen['' + p.bridge_index] = true;
	for (let e in entries)
		if (e.bridge_index >= 0 && e.bridge_index < 8)
			seen['' + e.bridge_index] = true;
	const bridges = sort(map(keys(seen), (k) => +k), (a, b) => a - b);
	if (!length(bridges))
		push(bridges, 0);
	let lf = null;
	const out = run(sprintf('for b in %s; do %s gpe_sce_counter_get 4 $b; done', join(' ', bridges), ONU), 5);
	for (let l in split(out, '\n')) {
		const m = match(l, /errorcode=(-?[0-9]+) cnt_type=4 index=([0-9]+) counter=([0-9]+)/);
		if (!m)
			continue;
		lf ??= [];
		push(lf, { bridge_index: +m[2], count: +m[1] == 0 ? +m[3] : null });
	}

	let total = 0;
	for (let e in entries)
		if (e.kind == 'mac')
			total++;
	return { read: read, entries: entries, total: total, active: active, dynamic: dynamic, other: other, skipped: skipped,
		ports: plist, behind: behind, learning_fail: lf };
}

function mac_table() {
	const now = uptime();
	if (mac_table_last && now - mac_table_ts < MAC_TABLE_MIN_S)
		return { ...mac_table_last, age_s: int(now - mac_table_ts) };
	const r = mac_table_read();
	if (r.error)
		return r;                                      // an error is not kept: the next call looks again
	mac_table_last = r;
	mac_table_ts = now;
	return { ...r, age_s: 0 };
}
// MAC-TABLE-END

// PROFILE-BEGIN (TASKS #734; W1189 §1.7 / §1.8; W1230: try and keep, the profile builder's). The ONT profile's ACTIONS, each ONE
// run of the applet `omng profile`
// (omci-utils-ng src/profile: the one exporter, the one credential scan, the one installer; the trial is the agent API's journal,
// which the applet starts) — nothing here reads, judges or writes a profile itself. The applet answers one JSON line with --json
// ({ ok, code, error, … }); that reply is returned as it is, with the members the page reads always present. The text of an
// import goes to a private temporary file (tmp_new: /tmp/luci-gpon-profile.XXXXXX, removed once the applet answered).
// A trial (the journal applies the plan; omcid re-registers in process) runs DETACHED and its answer is awaited WITHOUT holding
// rpcd (W1433 AU8: the plugin's deferred() + every(), its reply file read every PROFILE_POLL_MS from rpcd's loop — until r684
// a `sleep 1` loop inside the method held every rpc of every page for the whole wait) for PROFILE_TRY_WAIT_S; past it the page
// is told the trial is still starting (the journal then shows it). The wait ends before the page stops waiting: LuCI's rpc.js
// gives up on a call after 20 s (`L.env.rpctimeout ?? 20`, which nothing sets) — r684's 20 s answered after it, and the page
// said "Not tried: no answer" while the trial ran.
// An import's size has ONE bound, the applet's (omci-utils-ng src/profile/pf.h PF_FILE_MAX): the text goes to it whole and its
// refusal comes back with its own words (the coordinator's review 2026-11-18: no copy of the number here)
const PROFILE_TMP = '/tmp';
const PROFILE_TRY_WAIT_S = 15;
const PROFILE_POLL_MS = 250;            // (one read of a missing file per tick: the answer reaches the page at most this late)

// the applet's --json reply (one line), or a failure of our own naming what did not answer; file: the temporary file the applet
// read — its refusal names it, the page reads "the file"
function profile_reply(r, what, file) {
	const d = jparse(trim(r.out ?? ''));
	if (type(d) == 'object' && type(d.ok) == 'bool') {
		if (file != null && type(d.error) == 'string')
			d.error = replace(d.error, file, 'the file');
		return d;
	}
	return { ok: false, code: 'failed', error: r.timed_out ? sprintf('%s took too long', what) : sprintf('%s gave no answer (exit %d)', what, r.rc) };
}

// the owner's operator text (omci-utils-ng pf_doc.c pf_operator_ok): 1-40 of letters, digits, blanks and . , - & ( ) ' / +, no
// blank first or last
function profile_operator_ok(s) {
	return type(s) == 'string' && !!match(s, /^[A-Za-z0-9.,&()'\/+-]([A-Za-z0-9 .,&()'\/+-]{0,38}[A-Za-z0-9.,&()'\/+-])?$/);
}

// an import's text -> { dir, file } (written into a private temporary directory) or { error }
function profile_text_file(text) {
	if (type(text) != 'string' || length(text) == 0)
		return { error: 'text: the exported profile is needed' };
	const dir = tmp_new(PROFILE_TMP, 'profile');
	if (!dir)
		return { error: 'no room for a temporary file' };
	const file = dir + '/profile.json';
	const f = open(file, 'w');
	const w = f ? f.write(text) : null, closed = f ? f.close() : null;
	if (w != length(text) || !closed) {
		tmp_free(dir);
		return { error: 'the profile could not be written to a temporary file' };
	}
	return { dir: dir, file: file };
}

// profile_export {operator, country} -> { ok, text, refused: {field, why, advice} | null, not_scannable: [{value, why}], error, code }
// (not_scannable: the values of this unit the scan could not search for — the page names each one the owner must check himself)
function profile_export(operator, country) {
	const none = { ok: false, text: null, refused: null };
	if (operator != null && operator !== '' && !profile_operator_ok(operator))
		return { ...none, code: 'usage', error: 'operator: 1 to 40 letters, digits, blanks and . , - & ( ) \' / +' };
	if (country != null && country !== '' && !(type(country) == 'string' && match(country, /^[A-Z][A-Z]$/)))
		return { ...none, code: 'usage', error: 'country: two capital letters' };
	const args = [ 'profile', 'export', '--json' ];
	if (operator != null && operator !== '')
		push(args, '--operator', operator);
	if (country != null && country !== '')
		push(args, '--country', country);
	const d = profile_reply(exec_argv(BIN_OMNG, args, { secs: 20 }), 'the export');
	return { ok: d.ok === true, code: d.code ?? null, text: (type(d.text) == 'string') ? d.text : null,
		refused: (type(d.refused) == 'object') ? d.refused : null, not_scannable: (type(d.not_scannable) == 'array') ? d.not_scannable : [],
		error: (d.ok === true) ? null : (d.error ?? 'failed') };
}

// profile_import_plan {text} -> the applet's plan ({ ok, name, label, base, grade, checks[], overrides[] }: the unit's values
// against the file's model, W1334 §5.6) or { ok: false, code, error }: nothing is written
function profile_import_plan(text) {
	const t = profile_text_file(text);
	if (t.error)
		return { ok: false, code: 'usage', error: t.error };
	const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'import', t.file, '--plan', '--json' ], { secs: 20 }), 'the check', t.file);
	tmp_free(t.dir);
	return d;
}

// a trial's applet run (`omng profile WORDS…` with the file t.file), DETACHED: its answer lands in t.dir/reply whole (renamed);
// the directory goes 120 s later whatever this call did. done(the applet's reply) once it is there — read every PROFILE_POLL_MS from
// rpcd's loop (every) — or done({ ok: false, code: 'pending', … }) when it still runs after PROFILE_TRY_WAIT_S. -> null (done
// comes later), or the answer now: the applet could not be started / no event loop to wait in (a test's plain ucode: pending)
function profile_detached(t, words, what, done) {
	const out = t.dir + '/reply';
	const pending = { ok: false, code: 'pending', error: 'the trial is still starting: the page shows it once it runs' };
	if (!spawn_bg(sprintf('%s profile %s --json >%s 2>/dev/null; mv %s %s; sleep 120; rm -f %s %s; rmdir %s',
		shellquote(BIN_OMNG), join(' ', map(words, (w) => shellquote(w))), shellquote(out + '.part'),
		shellquote(out + '.part'), shellquote(out), shellquote(t.file), shellquote(out), shellquote(t.dir)))) {
		tmp_free(t.dir);
		return { ok: false, code: 'failed', error: sprintf('%s could not be started', what) };
	}
	let n = 0;
	const tick = () => {
		const txt = readfile(out);
		if (txt == null && ++n * PROFILE_POLL_MS < PROFILE_TRY_WAIT_S * 1000)
			return true;
		if (txt == null)
			return done(pending);
		const d = profile_reply({ out: txt, rc: 0, timed_out: false }, what, t.file);
		tmp_free(t.dir);
		done(d);
	};
	if (!every(PROFILE_POLL_MS, tick))
		return pending;
	return null;
}

// profile_import_try {text} -> { ok, code, name, experiment, revert_in_s, error }: the model document installed, gpon.onu.persona =
// its name tried (W1334 §5.6: the import writes nothing else; `--labels` is gone). Answered through done (the plugin's deferred)
// when the trial runs, else returned
function profile_import_try(text, done) {
	const shape = (d) => ({ ...d, name: d.name ?? null, experiment: d.experiment ?? null, revert_in_s: d.revert_in_s ?? null,
		error: (d.ok === true) ? null : (d.error ?? 'failed') });
	const t = profile_text_file(text);
	if (t.error)
		return shape({ ok: false, code: 'usage', error: t.error });
	const d = profile_detached(t, [ 'import', t.file ], 'the import', (x) => done(shape(x)));
	return d && shape(d);
}

// W1230: profile_try {set, dry, i_understand} -> the journal's reply ({ ok, code, id, trial, costs, needs, ask, error, … }) with
// experiment / revert_in_s always present. The draft goes to the applet as a file (its ONE reader judges it); a dry run is
// answered at once, a trial runs detached (the journal applies it; omcid re-registers in process) and is answered through done
// (the plugin's deferred)
function profile_try(set, dry, i_understand, done) {
	const none = { experiment: null, revert_in_s: null };
	if (type(set) != 'object')
		return { ok: false, code: 'usage', ...none, error: 'set: the options of the draft and their values' };
	if ((dry != null && type(dry) != 'bool') || (i_understand != null && type(i_understand) != 'bool'))
		return { ok: false, code: 'usage', ...none, error: 'dry and i_understand are true or false' };
	const t = profile_text_file(sprintf('%J', set));
	if (t.error)
		return { ok: false, code: 'usage', ...none, error: t.error };
	const words = [ 'try', t.file, ...((i_understand === true) ? [ '--i-understand' ] : []) ];
	const shape = (d) => {
		const trial = (type(d.trial) == 'object') ? d.trial : null;
		return { ...d, experiment: d.id ?? null, revert_in_s: trial ? (trial.revert_in_s ?? null) : null,
			error: (d.ok === true) ? null : (d.error ?? 'failed') };
	};
	if (dry === true) {
		const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', ...words, '--dry-run', '--json' ], { secs: 60 }), 'the dry run', t.file);
		tmp_free(t.dir);
		return shape(d);
	}
	const d = profile_detached(t, words, 'the trial', (x) => done(shape(x)));
	return d && shape(d);
}

// W1446 ED1 (the custom-profile editor): profile_doc_get {name} -> { ok, name, origin, doc, error } — the profile DOCUMENT of
// NAME (a library device, an installed profile x_…, a custom profile u_…) as this unit would resolve it (`omng profile doc NAME`:
// omcid --profile-export --persona NAME through the export's allow-list writer; it stays on the unit, so no scan)
function profile_doc_get(name) {
	if (type(name) != 'string' || !match(name, /^[A-Za-z0-9_-]{1,40}$/))
		return { ok: false, code: 'usage', name: null, origin: null, doc: null, error: 'name: 1 to 40 letters, digits, _ and -' };
	const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'doc', name, '--json' ], { secs: 30 }), 'the document');
	const doc = (d.ok === true && type(d.text) == 'string') ? jparse(d.text) : null;   // (the one parse: luci.gpon's EXEC block)
	if (d.ok === true && type(doc) != 'object')
		return { ok: false, code: 'failed', name: name, origin: null, doc: null, error: 'the document could not be read' };
	return { ok: d.ok === true, code: d.code ?? null, name: name, origin: d.origin ?? null, doc: doc,
		error: (d.ok === true) ? null : (d.error ?? 'failed') };
}

// the loader's refusal sentence -> [{ path, sentence }] (the loader stops at its FIRST refusal: at most one row). The path is the
// member path the sentence names — its "a: b: c: reason" prefix, the words before the last ": " joined by "." (the applet's own
// lead-in "the profile is refused" and a "device NAME" left out); the sentence the loader's own words
function profile_verdict_rows(err) {
	if (type(err) != 'string' || err == '')
		return [];
	let t = replace(err, /^the profile is refused: /, '');
	const parts = split(t, ': ');
	const path = [];
	for (let i = 0; i < length(parts) - 1; i++)
		if (!match(parts[i], /^device /) && !match(parts[i], / /) || match(parts[i], /^[0-9.]+$/))
			push(path, parts[i]);
	return [ { path: join('.', path), sentence: t } ];
}

// W1446 ED1: profile_doc_put {name, doc, dry_run} -> { ok, name, installed, verdict: { ok, rows }, plan, error } — the edited
// document judged by THE ONE LOADER (`omng profile import FILE --plan`: the loader and the plan, nothing written) and, when
// dry_run is false and the loader takes it, installed under its name (`--install-only --replace`: the editor's save writes over
// the profile it opened; the four-profile cap holds). The device's name is forced to NAME (x_ and lower-case letters, digits, _)
function profile_doc_put(name, doc, dry_run) {
	const none = { ok: false, name: name, installed: false, verdict: { ok: false, rows: [] }, plan: null };
	if (type(name) != 'string' || !match(name, /^x_[a-z0-9_]{1,38}$/))
		return { ...none, code: 'usage', error: 'name: an installed profile\'s name (x_ and lower-case letters, digits, _)' };
	if (type(doc) != 'object' || type(doc.device) != 'object' || type(doc.model) != 'object')
		return { ...none, code: 'usage', error: 'doc: a profile document (its device and its model)' };
	if (dry_run != null && type(dry_run) != 'bool')
		return { ...none, code: 'usage', error: 'dry_run is true or false' };
	doc.device.name = name;
	const t = profile_text_file(sprintf('%J', doc));
	if (t.error)
		return { ...none, code: 'usage', error: t.error };
	const plan = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'import', t.file, '--plan', '--json' ], { secs: 30 }), 'the check', t.file);
	if (plan.ok !== true || dry_run !== false) {
		tmp_free(t.dir);
		return { ok: plan.ok === true, code: plan.code ?? null, name: name, installed: false,
			verdict: { ok: plan.ok === true, rows: (plan.ok === true) ? [] : profile_verdict_rows(plan.error) },
			plan: (plan.ok === true) ? plan : null, error: (plan.ok === true) ? null : (plan.error ?? 'failed') };
	}
	const d = profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'import', t.file, '--install-only', '--replace', '--json' ], { secs: 30 }),
		'the save', t.file);
	tmp_free(t.dir);
	return { ok: d.ok === true, code: d.code ?? null, name: name, installed: d.ok === true,
		verdict: { ok: d.ok === true, rows: (d.ok === true) ? [] : profile_verdict_rows(d.error) },
		plan: plan, error: (d.ok === true) ? null : (d.error ?? 'failed') };
}

// profile_remove {name} -> { ok, code, name } or { ok: false, code, error }: an installed model document /etc/omci-ng/models/x_NAME.json
// (refused while gpon.onu.persona or a custom profile's base names it; the answer says which)
function profile_remove(name) {
	if (type(name) != 'string' || !match(name, /^x_[a-z0-9_]{1,38}$/))
		return { ok: false, code: 'usage', error: 'name: an installed profile (x_ and lower-case letters, digits, _)' };
	return profile_reply(exec_argv(BIN_OMNG, [ 'profile', 'remove', name, '--json' ], { secs: 10 }), 'the removal');
}
// PROFILE-END
return { clock_info, eeprom_backup, eeprom_info, eeprom_restore, eeprom_restore_plan, flash_backup_plan, flash_copy_plan, flash_copy_start, flash_health, flash_job_status, flash_layout_plan, flash_layout_start, flash_map, flash_part, flash_start, flash_start_plan, flash_test_call, flash_test_status, flash_upgrade_plan, flash_upgrade_start, goi_decode, light_limits, mac_table, profile_doc_get, profile_doc_put, profile_export, profile_import_plan, profile_import_try, profile_remove, profile_try, slot_inspect, slot_state, slot_verify_result, slot_verify_start, stick_id, uboot_apply, uboot_inspect, uboot_state, uboot_undo, uboot_value, unit_env_calgate_download, unit_env_calgate_verify, unit_env_envtest_go, unit_env_envtest_plan, unit_env_reset_cancel, unit_env_reset_go, unit_env_reset_plan, unit_env_restore_plan, unit_env_restore_report };
};
