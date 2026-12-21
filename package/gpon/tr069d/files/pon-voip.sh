#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Handle DHCP events on pon_voip: record live status, add IMS routes, and
# configure domain-scoped dnsmasq forwarding without polluting global DNS.
# IMS routes go into the VoIP/TR-069 routing table (pon_voip.main.route_table),
# never into the main table.

voip_dev=$(uci -q get network.voip.device)
[ -n "$voip_dev" ] || voip_dev="pon_voip"
[ "$interface" = "$voip_dev" ] || [ "$interface" = "pon_voip" ] || exit 0

VOIP_JSON="/var/run/omci-ng/voip.json"
DNSMASQ_CONF="/tmp/dnsmasq.d/pon_voip.conf"

mkdir -p /var/run/omci-ng /tmp/dnsmasq.d

# Dedicated VoIP/TR-069 routing table (pon_voip.main.route_table, default voip)
voip_route_table() {
	local t
	t=$(uci -q get pon_voip.main.route_table)
	[ -n "$t" ] || t=$(uci -q get network.voip.ip4table)
	case "$t" in
		''|*[!A-Za-z0-9_-]*) echo voip ;;
		*) echo "$t" ;;
	esac
}

voip_route_targets() {
	printf '%s %s %s %s' \
		"$(uci -q get pon_voip.main.ims_subnets)" \
		"$(uci -q get pon_voip.main.sip_proxy)" \
		"$(uci -q get pon_voip.main.h248_mgc)" \
		"$(uci -q get pon_voip.main.h248_mgc_backup)" | tr ',' ' '
}

if [ "$1" = "deconfig" ]; then
	tbl=$(voip_route_table)
	for s in $(voip_route_targets); do
		case "$s" in
			[0-9]*.[0-9]*.[0-9]*.[0-9]*)
				ip route del "$s" table "$tbl" 2>/dev/null || true
				;;
		esac
	done
	rm -f "$DNSMASQ_CONF"
	cat <<EOF > "$VOIP_JSON"
{"up":false,"ifname":"${interface}","vlan":$(uci -q get pon_voip.main.voip_vlan || echo 0),"ip":"","router":"","dns":"","opt120":""}
EOF
	exit 0
fi

[ "$1" = "bound" ] || [ "$1" = "renew" ] || exit 0

vid=$(uci -q get pon_voip.main.voip_vlan || echo 0)
gw_mode=$(uci -q get pon_voip.main.gateway_mode || echo auto)
if [ "$gw_mode" = "auto" ]; then
	if [ -x /usr/sbin/asterisk ]; then gw_mode="asterisk"
	elif [ -x /usr/sbin/siproxd ]; then gw_mode="siproxd"
	else gw_mode="nat"; fi
fi
gw=$(printf '%s' "$router" | awk '{print $1}')
first_dns=$(printf '%s' "$dns" | awk '{print $1}')

# Write live VoIP runtime JSON
cat <<EOF > "${VOIP_JSON}.tmp"
{"up":true,"ifname":"${interface}","vlan":${vid:-0},"gateway":"${gw_mode}","ip":"${ip}","subnet":"${subnet}","router":"${gw}","dns":"${dns}","opt120":"${opt120}","ts":$(date +%s)}
EOF
mv -f "${VOIP_JSON}.tmp" "$VOIP_JSON"

# Add IMS / H.248 MGC static routes via the VoIP gateway in the VoIP/TR-069 routing table
if [ -n "$gw" ]; then
	tbl=$(voip_route_table)
	for s in $(voip_route_targets); do
		case "$s" in
			[0-9]*.[0-9]*.[0-9]*.[0-9]*)
				# drop a main-table copy left by older firmware
				ip route del "$s" via "$gw" dev "$interface" 2>/dev/null || true
				ip route replace "$s" via "$gw" dev "$interface" table "$tbl" 2>/dev/null || true
				;;
		esac
	done
fi

# Configure domain-scoped DNS forwarding for ISP IMS domains (zero global DNS pollution)
domains=$(uci -q get pon_voip.main.ims_domains)
sip_dom=$(uci -q get pon_voip.main.sip_domain)
if [ -n "$first_dns" ] && [ -n "$domains$sip_dom" ]; then
	: > "${DNSMASQ_CONF}.tmp"
	for d in $(printf '%s %s' "$domains" "$sip_dom" | tr ',' ' '); do
		[ -n "$d" ] && printf 'server=/%s/%s\n' "$d" "$first_dns" >> "${DNSMASQ_CONF}.tmp"
	done
	mv -f "${DNSMASQ_CONF}.tmp" "$DNSMASQ_CONF"
	/etc/init.d/dnsmasq reload >/dev/null 2>&1 || true
else
	rm -f "$DNSMASQ_CONF"
fi
