'use strict';
'require view';
'require rpc';
'require ui';

var callStatus = rpc.declare({
	object: 'luci.saturn_pon',
	method: 'status',
	expect: {}
});

var callSetConfig = rpc.declare({
	object: 'luci.saturn_pon',
	method: 'set_config',
	params: ['pon_mac_mode', 'phy_if_port6', 'vendor_id', 'vssn', 'olt_type', 'mac_addr', 'loid', 'passwd', 'gpon_onu_mode', 'epon_onu_mode', 'tvlan', 'epon_enc_mode'],
	expect: {}
});

var callReboot = rpc.declare({
	object: 'luci.saturn_pon',
	method: 'reboot',
	expect: {}
});

var PON_MODES = [
	[5, 'XGS-PON (10G/10G 对称) [0x05]'],
	[4, 'XG-PON1 (10G/2.5G 非对称) [0x04]'],
	[3, 'GPON (2.5G/1.25G) [0x03]'],
	[2, '10G-EPON 对称 (10G/10G BI10G) [0x02]'],
	[1, '10G-EPON 非对称 (10G/1G D10G) [0x01]'],
	[0, '1G-EPON [0x00]'],
	[7, 'Active Ethernet [0x07]']
];

var PHY6_MODES = [
	[9,  'SGMII (1G) [0x09]'],
	[10, 'HSGMII (2.5G) [0x0a]'],
	[17, 'XFI-2500BASE-X (2.5G) [0x11]'],
	[8,  'SXGMII / XFI (10G) [0x08]'],
	[13, 'AUTO-XFI [0x0d]']
];

var OLT_TYPES = ['ALCL', 'HUAWEI', 'ZTE', 'CORTINA', 'CALIX', 'ADTRAN', 'SUMITOMO'];

function mkSelect(id, options, curVal) {
	var sel = E('select', { 'id': id, 'class': 'cbi-input-select' });
	options.forEach(function(o) {
		var val = Array.isArray(o) ? o[0] : o;
		var label = Array.isArray(o) ? o[1] : o;
		var opt = E('option', { 'value': String(val) }, label);
		if (String(val) === String(curVal))
			opt.selected = true;
		sel.appendChild(opt);
	});
	return sel;
}

function mkInput(id, val, placeholder) {
	return E('input', {
		'id': id,
		'type': 'text',
		'class': 'cbi-input-text',
		'value': val != null ? String(val) : '',
		'placeholder': placeholder || ''
	});
}

function mkRow(label, desc, control) {
	return E('div', { 'class': 'cbi-value' }, [
		E('label', { 'class': 'cbi-value-title' }, label),
		E('div', { 'class': 'cbi-value-field' }, [
			control,
			desc ? E('div', { 'class': 'cbi-value-description' }, desc) : ''
		])
	]);
}

return view.extend({
	load: function() {
		return callStatus();
	},

	render: function(data) {
		var sc = (data && data.scfg) || {};
		var gp = (data && data.gpon) || {};
		var optic = (data && data.optic) || {};
		var pon = (data && data.pon) || {};

		var form = E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('PON 制式与接口配置 (/config/scfg.txt)')),
			E('div', { 'class': 'cbi-section-descr' },
				_('修改配置后会写入持久化存储的 /config/scfg.txt，重启光猫棒后生效。当前模块：') +
				(optic.vendor || 'NOKIA') + ' ' + (optic.part_num || 'XS-010S-Q') + ' (' + (optic.wavelength_nm || 1270) + ' nm)'),

			mkRow(_('PON 工作模式'), _('XGS-PON 与 10G-EPON 共用 1270nm/1577nm 波长，可直接切换。'),
				mkSelect('sp_mode', PON_MODES, sc.pon_mac_mode != null ? sc.pon_mac_mode : 4)),

			mkRow(_('SFP+ 电口速率模式 (Port 6)'), _('需与上级交换机/光口速率匹配（如 CRS305 强制 1G 选 SGMII，10G 选 XFI）。'),
				mkSelect('sp_phy6', PHY6_MODES, sc.phy_if_port6 != null ? sc.phy_if_port6 : 9)),

			mkRow(_('PON Vendor ID (4字符)'), _('ONU 序列号前 4 位厂商标识，如 HWTC / ALCL / ZTEG / FHTT。'),
				mkInput('sp_vid', sc.vendor_id || 'HUAW', 'HUAW')),

			mkRow(_('PON VSSN (8位十六进制)'), _('ONU 序列号后 8 位十六进制，如 0x23300003。'),
				mkInput('sp_vssn', sc.vssn || '0x23300003', '0x23300003')),

			mkRow(_('LOID'), _('逻辑标识（可选，ASCII 字符串，最多 24 字节，自动同步到 Peter-Pon omcid）。'),
				mkInput('sp_loid', gp.omci_loid || sc.loid || '', '例如 0519021794124225')),

			mkRow(_('VLAN 转换 (tvlan)'), _('可选，格式 router_vid:olt_vid（如 4:111），留空则按 OLT 原 VLAN 透传。'),
				mkInput('sp_tvlan', gp.tvlan || '', '例如 4:111')),

			mkRow(_('PLOAM / 认证密码'), _('可选，ASCII 字符串，最多 12 字节。'),
				mkInput('sp_pw', sc.passwd || '', '留空则不写入')),

			mkRow(_('OLT 厂商适配'), _('驱动层 OLT 兼容模式。'),
				mkSelect('sp_olt', OLT_TYPES, sc.olt_type || 'ALCL')),

			mkRow(_('设备 MAC 地址'), _('PON 与 eth0 使用的 MAC 地址。'),
				mkInput('sp_mac', sc.mac_addr || '10:39:4e:b5:dc:82', '10:39:4e:b5:dc:82')),

			mkRow(_('GPON ONU 模式'), _('0 = 标准 G.983/G.988, 1 = ZTE, 2 = CALIX'),
				mkSelect('sp_gmode', [[0, '0 - 标准'], [1, '1 - ZTE'], [2, '2 - CALIX']], sc.gpon_onu_mode || 0)),

			mkRow(_('EPON ONU 模式'), _('0 = SIEPON-A (DPoE / auひかり), 2 = SIEPON-C (国内 CTC 10G-EPON), 3 = SIEPON-C (KT)'),
				mkSelect('sp_emode', [[0, '0 - SIEPON-A (DPoE)'], [2, '2 - SIEPON-C (国内 CTC)'], [3, '3 - SIEPON-C KT']], sc.epon_onu_mode != null ? sc.epon_onu_mode : 2)),

			mkRow(_('EPON 加密模式'), _('国内 10G-EPON 选 5 (HW CTC 三重搅动)；auひかり/DPoE 选 1 (AES-CTR)。'),
				mkSelect('sp_enc', [
					[0, '0 - 不加密 (Disabled)'],
					[1, '1 - AES-CTR (SIEPON-A / DPoE)'],
					[2, '2 - AES-CFB (DPoE)'],
					[4, '4 - SW CTC Churning'],
					[5, '5 - HW CTC Churning (国内默认)']
				], sc.epon_enc_mode != null ? sc.epon_enc_mode : 5))
		]);

		var btnSave = E('button', {
			'class': 'btn cbi-button cbi-button-apply',
			'click': function() {
				var mode = parseInt(document.getElementById('sp_mode').value, 10);
				var phy6 = parseInt(document.getElementById('sp_phy6').value, 10);
				var vid = document.getElementById('sp_vid').value;
				var vssn = document.getElementById('sp_vssn').value;
				var olt = document.getElementById('sp_olt').value;
				var mac = document.getElementById('sp_mac').value;
				var loid = document.getElementById('sp_loid').value;
				var pw = document.getElementById('sp_pw').value;
				var gmode = parseInt(document.getElementById('sp_gmode').value, 10);
				var emode = parseInt(document.getElementById('sp_emode').value, 10);
				var tvlan = document.getElementById('sp_tvlan').value;
				var enc = parseInt(document.getElementById('sp_enc').value, 10);

				callSetConfig(mode, phy6, vid, vssn, olt, mac, loid, pw, gmode, emode, tvlan, enc).then(function(res) {
					if (res && res.ok) {
						var msg = res.live_applied
							? _('已保存到 /config/scfg.txt 并实时生效到原生 PON 驱动（无需重启）！')
							: _('已保存到持久化 /config/scfg.txt！请点击“立即重启”使新 PON/电口模式生效。');
						ui.addNotification(null, E('p', msg), 'info');
					} else {
						ui.addNotification(null, E('p', _('保存失败：') + ((res && res.error) || '未知错误')), 'error');
					}
				}).catch(function(err) {
					ui.addNotification(null, E('p', _('RPC 调用失败：') + err.message), 'error');
				});
			}
		}, _('保存配置'));

		var btnReboot = E('button', {
			'class': 'btn cbi-button cbi-button-negative',
			'style': 'margin-left:10px',
			'click': function() {
				if (!confirm(_('确认立即重启光猫棒以应用新配置？')))
					return;
				callReboot().then(function() {
					ui.addNotification(null, E('p', _('正在重启光猫棒，请稍候重新连接…')), 'warning');
				});
			}
		}, _('立即重启'));

		return E('div', { 'class': 'cbi-map' }, [
			E('h2', {}, _('Saturn PON / 10G-EPON 配置')),
			E('div', { 'class': 'cbi-map-descr' },
				_('当前运行模式：') + (pon.mode_name || '-') + '  |  ' +
				_('接收光功率：') + ((optic.rx_los || optic.rx_power_dbm == null) ? 'LOS (无光)' : optic.rx_power_dbm.toFixed(2) + ' dBm') + '  |  ' +
				_('温度：') + (optic.temp_c != null ? optic.temp_c.toFixed(1) + ' °C' : '-')),
			form,
			E('div', { 'class': 'cbi-page-actions' }, [btnSave, btnReboot])
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
