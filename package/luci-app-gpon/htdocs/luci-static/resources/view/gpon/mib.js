'use strict';
'require view';
'require tools.gpon as gpon';
'require tools.pp_saturn as saturn';
'require tools.pp_epon as epon';
'require tools.pp_mib_pane as pane';

const base = pane.spec;

return view.extend(Object.assign({}, base, {
	load: function() {
		const self = this;
		return L.resolveDefault(gpon.callStatus(), null).then(function(st) {
			if (epon.isEponStatus(st))
				return Promise.all([ st, L.resolveDefault(epon.callEponStatus(), null) ]).then(function(r) {
					return { epon: true, status: r[0], eponStatus: r[1] };
				});
			return base.load.call(self);
		});
	},

	render: function(data) {
		if (data && data.epon) {
			const st = data.status || {}, es = data.eponStatus || {};
			return E('div', {}, [
				E('h2', {}, [ _('%s MIB & hardware tables').format(saturn.mode(st)) ]),
				E('div', { 'class': 'cbi-map-descr' }, [ _('EPON does not use an OMCI MIB: these are the live MPCP/LLID, OAM, encryption/FEC, VLAN/multicast and counter tables.') ]),
				saturn.connection(st),
				es && es.ok ? epon.grid(st, es) : E('p', {}, [ _('EPON details unavailable') ])
			]);
		}
		return base.render.call(this, data);
	}
}));
