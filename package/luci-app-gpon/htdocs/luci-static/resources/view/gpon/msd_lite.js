'use strict';
'require view';
'require form';
'require uci';
'require fs';
'require network';

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('msd_lite').catch(function() {}),
			network.getDevices().catch(function() { return []; }),
			fs.exec('/bin/pidof', ['msd_lite']).then(function(r) {
				return (r && r.code === 0 && r.stdout && r.stdout.trim()) ? r.stdout.trim() : '';
			}).catch(function() { return ''; })
		]);
	},

	render: function(data) {
		var devs = data[1] || [];
		var pid = data[2] || '';

		var m = new form.Map('msd_lite', _('IPTV Multicast Proxy'),
			_('High-performance zero-copy UDP/RTP multicast to HTTP unicast proxy for IPTV playback (replaces udpxy). Example playback URL: http://<stick-ip>:7088/rtp/239.x.x.x:5140 or /udp/239.x.x.x:5140'));

		var s = m.section(form.NamedSection, 'config', 'msd_lite', _('Service Settings'));
		s.anonymous = true;
		s.addremove = false;

		var o = s.option(form.DummyValue, '_status', _('Running Status'));
		o.cfgvalue = function() {
			return pid ? _('Running (PID %s)').format(pid) : _('Stopped');
		};

		o = s.option(form.Flag, 'enabled', _('Enable msd_lite'));
		o.rmempty = false;

		o = s.option(form.Value, 'bind_addr', _('IPv4 Listen Address'));
		o.placeholder = '0.0.0.0:7088';
		o.default = '0.0.0.0:7088';

		o = s.option(form.Value, 'bind_addr6', _('IPv6 Listen Address (Optional)'));
		o.placeholder = '[::]:7088';
		o.rmempty = true;

		o = s.option(form.Value, 'source_ifname', _('Multicast Source Interface'),
			_('Interface receiving IPTV multicast streams (e.g. swv1017, eth0_0.1017, br-lan). Leave empty to auto-detect OMCI multicast bridge.'));
		o.value('', _('Auto-detect'));
		devs.forEach(function(d) {
			var name = d.getName();
			if (name && name !== 'lo')
				o.value(name, name);
		});
		o.rmempty = true;

		o = s.option(form.Value, 'threads', _('Worker Threads'),
			_('0 = auto-detect CPU cores.'));
		o.datatype = 'uinteger';
		o.default = '0';

		o = s.option(form.Flag, 'bind_to_cpu', _('Bind Threads to CPU'));
		o.default = '1';

		o = s.option(form.Flag, 'drop_slow_clients', _('Drop Slow Clients'));
		o.default = '0';

		o = s.option(form.Value, 'precache_size', _('Precache Size (KB)'));
		o.datatype = 'uinteger';
		o.default = '4096';

		o = s.option(form.Value, 'ring_buffer_size', _('Ring Buffer Size (KB)'));
		o.datatype = 'uinteger';
		o.default = '1024';

		o = s.option(form.Value, 'multicst_recv_buffer_size', _('Multicast Receive Buffer (KB)'));
		o.datatype = 'uinteger';
		o.default = '512';

		o = s.option(form.Value, 'multicst_recv_timeout', _('Multicast Receive Timeout (s)'));
		o.datatype = 'uinteger';
		o.default = '2';

		o = s.option(form.Value, 'rejoin_time', _('IGMP Rejoin Interval (s)'),
			_('0 = disable periodic IGMP leave+join.'));
		o.datatype = 'uinteger';
		o.default = '0';

		return m.render();
	}
});
