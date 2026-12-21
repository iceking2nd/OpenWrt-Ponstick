#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Handle DHCP events on pon_voip: record live status, add IMS routes, and
# configure domain-scoped dnsmasq forwarding without polluting global DNS.
# IMS routes go into the configured VoIP routing table
# (pon_voip.main.route_table); an empty setting uses the main table.

voip_dev=$(uci -q get network.voip.device)
[ -n "$voip_dev" ] || voip_dev="pon_voip"
[ "$interface" = "$voip_dev" ] || [ "$interface" = "pon_voip" ] || exit 0

VOIP_JSON="/var/run/omci-ng/voip.json"
DNSMASQ_CONF="/tmp/dnsmasq.d/pon_voip.conf"

mkdir -p /var/run/omci-ng /tmp/dnsmasq.d

# Routing table for VoIP routes (pon_voip.main.route_table). An empty
# setting (or main/254) means the main table; a named table must be declared
# in /etc/iproute2/rt_tables.
voip_route_table() {
	local t
	t=$(uci -q get pon_voip.main.route_table)
	case "$t" in
		''|main|254) return 0 ;;
		*[!A-Za-z0-9_-]*) return 0 ;;
		*[A-Za-z_-]*)
			awk -v n="$t" '
				/^[[:space:]]*#/ { next }
				NF >= 2 && $2 == n { found = 1; exit }
				END { exit !found }' /etc/iproute2/rt_tables 2>/dev/null || return 0
			;;
		*)
			[ "$t" -ge 1 ] && [ "$t" -le 252 ] || return 0
			;;
	esac
	echo "$t"
}

voip_route_add() {
	local s="$1" gw="$2" dev="$3" tbl="$4"

	if [ -n "$tbl" ]; then
		# drop a main-table copy left by older firmware or an earlier setting
		ip route del "$s" via "$gw" dev "$dev" 2>/dev/null || true
		ip route replace "$s" via "$gw" dev "$dev" table "$tbl" 2>/dev/null || true
	else
		ip route replace "$s" via "$gw" dev "$dev" 2>/dev/null || true
	fi
}

voip_route_del() {
	local s="$1" dev="$2" tbl="$3"

	if [ -n "$tbl" ]; then
		ip route del "$s" dev "$dev" table "$tbl" 2>/dev/null || true
	else
		ip route del "$s" dev "$dev" 2>/dev/null || true
	fi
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
				voip_route_del "$s" "$interface" "$tbl"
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

# Add IMS / H.248 MGC static routes via the VoIP gateway in the configured
# VoIP routing table (main when pon_voip.main.route_table is empty)
if [ -n "$gw" ]; then
	tbl=$(voip_route_table)
	for s in $(voip_route_targets); do
		case "$s" in
			[0-9]*.[0-9]*.[0-9]*.[0-9]*)
				voip_route_add "$s" "$gw" "$interface" "$tbl"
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
