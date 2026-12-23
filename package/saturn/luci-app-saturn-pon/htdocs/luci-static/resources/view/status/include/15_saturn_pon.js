'use strict';
'require baseclass';
'require rpc';

var callStatus = rpc.declare({
	object: 'luci.saturn_pon',
	method: 'status',
	expect: {}
});

function fmtBytes(b) {
	if (b == null) return '-';
	var units = ['B', 'KiB', 'MiB', 'GiB', 'TiB'];
	var i = 0, v = Number(b);
	while (v >= 1024 && i < units.length - 1) { v /= 1024; i++; }
	return v.toFixed(i === 0 ? 0 : 2) + ' ' + units[i];
}

function rxColor(dbm, los) {
	if (los || dbm == null) return '#c0392b';
	if (dbm >= -27 && dbm <= -8) return '#27ae60';
	return '#d68910';
}

return baseclass.extend({
	title: _('光纤 / PON (Saturn CA8271S)'),

	load: function() {
		return callStatus().catch(function() { return {}; });
	},

	render: function(data) {
		if (!data || !data.pon) {
			return E('div', { 'class': 'cbi-section-descr' }, _('无法读取 Saturn PON 状态'));
		}

		var pon = data.pon || {};
		var optic = data.optic || {};
		var eth = data.eth || {};
		var daemon = data.daemon || {};

		var stateText = (pon.family === 'epon')
			? (pon.epon_link ? 'LINK UP (MPCP ' + pon.mpcp_state + ')' : '未注册 / 无光 (MPCP ' + pon.mpcp_state + ')')
			: (pon.onu_state_name || ('State ' + pon.onu_state));

		var isOnline = (pon.family === 'epon')
			? !!pon.epon_link
			: (pon.onu_state === 4 || pon.onu_state === 5);

		var rxStr = (optic.rx_los || optic.rx_power_dbm == null)
			? 'LOS (无光)'
			: optic.rx_power_dbm.toFixed(2) + ' dBm';
		var txStr = (optic.tx_power_dbm == null)
			? '激光关闭'
			: optic.tx_power_dbm.toFixed(2) + ' dBm';

		var rows = [
			[_('PON 制式'), E('strong', { 'style': 'color:#2980b9' }, pon.mode_name || '-')],
			[_('上线状态'), E('span', {
				'style': 'font-weight:bold;color:' + (isOnline ? '#27ae60' : '#c0392b')
			}, stateText + (pon.family === 'gpon' && isOnline ? ' (ONU ID: ' + pon.onu_id + ', EQD: ' + pon.eqd + ')' : ''))],
			[_('接收光功率 (RX)'), E('span', {
				'style': 'font-weight:bold;color:' + rxColor(optic.rx_power_dbm, optic.rx_los)
			}, rxStr)],
			[_('发射光功率 / 偏置'), txStr + '  /  ' + (optic.tx_bias_ma != null ? optic.tx_bias_ma.toFixed(2) + ' mA' : '-')],
			[_('光模块温度 / 供电'), (optic.temp_c != null ? optic.temp_c.toFixed(1) + ' °C' : '-') + '  /  ' + (optic.vcc_v != null ? optic.vcc_v.toFixed(2) + ' V' : '-')],
			[_('SFP+ 电口 (Port 6)'), E('span', {
				'style': 'color:' + (eth.port6_link ? '#27ae60' : '#c0392b')
			}, (eth.port6_link ? 'UP' : 'DOWN') + ' · ' + (eth.port6_if_name || '-') + ' · ' + (eth.port6_duplex || '-'))],
			[_('eth0 流量统计'), 'RX ' + fmtBytes(eth.rx_bytes) + '  /  TX ' + fmtBytes(eth.tx_bytes)],
			[_('协议栈 (OMCI / OAM)'), daemon.running
				? E('span', { 'style': 'color:#27ae60' },
					(daemon.protocol || 'OMCI') + (daemon.oam_state ? ' · ' + daemon.oam_state : '') + ' · RX ' + (daemon.rx_frames || 0) + ' / TX ' + (daemon.tx_frames || 0) +
					' · LOID: ' + (daemon.loid_auth || 'Idle'))
				: E('span', { 'style': 'color:#7f8c8d' }, _('未运行'))],
			[_('光模块硬件'), (optic.vendor || '-') + ' ' + (optic.part_num || '') + ' (' + (optic.serial || '-') + ', ' + (optic.wavelength_nm || '-') + ' nm)']
		];

		var table = E('table', { 'class': 'table' });
		rows.forEach(function(r) {
			table.appendChild(E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td left', 'width': '33%' }, r[0]),
				E('td', { 'class': 'td left' }, r[1])
			]));
		});

		return E('div', {}, [
			table,
			E('div', { 'style': 'margin-top:8px;text-align:right' }, [
				E('a', { 'class': 'btn cbi-button', 'href': L.url('admin/saturn_pon/config') }, _('进入 PON / 10G-EPON 配置 →'))
			])
		]);
	}
});
