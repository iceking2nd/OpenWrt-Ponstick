#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Extract TR-069 ACS URL (Option 43 sub-option 1), ProvisioningCode (sub-option 2),
# and management DNS servers from DHCP on the management interface without
# polluting global /etc/resolv.conf.

TR069_DNS_RULE_BASE=22100
TR069_DNS_RULE_MAX=8

tr069_dns_rules_clear() {
	local i=0
	while [ "$i" -lt "$TR069_DNS_RULE_MAX" ]; do
		ip -4 rule del pref $((TR069_DNS_RULE_BASE + i)) 2>/dev/null || true
		i=$((i + 1))
	done
}

# TR-069 runs over its own management table (tr069) when configured; route
# the DHCP-provided management DNS servers there as well, so resolver
# fallbacks cannot leak to the main table (br-lan).
tr069_route_table() {
	local t
	t=$(uci -q get tr069.main.route_table)
	case "$t" in
		''|main|254) return 0 ;;
		local|default|prelocal|unspec) return 0 ;;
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
	local v tid vid
	v=$(uci -q get pon_voip.main.route_table)
	case "$v" in
		''|main|254) ;;
		*)
			tid=$(route_table_id "$t")
			vid=$(route_table_id "$v")
			if [ -n "$tid" ] && [ "$tid" = "$vid" ]; then
				return 0
			fi
			;;
	esac
	echo "$t"
}

route_table_id() {
	local t="$1"
	case "$t" in
		''|main|254) echo 254; return 0 ;;
		*[!0-9]*) awk -v n="$t" '/^[[:space:]]*#/ { next } NF >= 2 && $2 == n { print $1; exit }' /etc/iproute2/rt_tables 2>/dev/null ;;
		*) echo "$t" ;;
	esac
}

tr069_mgmt_vlan_active() {
	local v
	v=$(uci -q get gpon.onu.mgmt_vlan)
	case "$v" in
		''|*[!0-9]*) return 1 ;;
	esac
	[ "$v" -ge 1 ] && [ "$v" -le 4094 ]
}

tr069_dns_rules_apply() {
	local tbl="$1" list="$2" i=0 d seen=" "

	tr069_dns_rules_clear
	[ -n "$tbl" ] || return 0
	list=$(printf '%s' "$list" | tr ',' ' ')
	for d in $list; do
		case "$d" in
			[0-9]*.[0-9]*.[0-9]*.[0-9]*) ;;
			*) continue ;;
		esac
		case "$seen" in
			*" $d "*) continue ;;
		esac
		[ "$i" -ge "$TR069_DNS_RULE_MAX" ] && break
		seen="$seen$d "
		ip -4 rule add pref $((TR069_DNS_RULE_BASE + i)) to "$d/32" lookup "$tbl" 2>/dev/null || true
		i=$((i + 1))
	done
}

tr_if=$(uci -q get tr069.main.ifname || echo "pon_mgmt")
if [ "$1" = "deconfig" ]; then
	[ "$interface" = "$tr_if" ] || [ "$interface" = "pon_mgmt" ] || exit 0
	tr069_dns_rules_clear
	exit 0
fi
[ "$interface" = "$tr_if" ] || exit 0
[ "$1" = "bound" ] || [ "$1" = "renew" ] || exit 0

mkdir -p /var/run/omci-ng
if [ -n "$dns" ]; then
	printf '%s\n' "$dns" > /var/run/omci-ng/tr069_dns
fi
if tr069_mgmt_vlan_active; then
	tr069_dns_rules_apply "$(tr069_route_table)" "$dns"
else
	# Shared with pon_voip: pon-voip.sh owns the DNS policy rules.
	tr069_dns_rules_clear
fi

if [ -z "$opt43" ]; then
	# Always wake tr069d on DHCP bound/renew so it refreshes its live IP & ConnectionRequestURL
	killall -USR1 tr069d 2>/dev/null || true
	exit 0
fi

hex_to_ascii() {
	local hex="$1" out="" i=0 len=${#hex}
	while [ $((i + 2)) -le "$len" ]; do
		local b=$(printf '%s' "$hex" | cut -c $((i + 1))-$((i + 2)))
		local d=$((0x$b))
		if [ "$d" -ge 32 ] && [ "$d" -le 126 ]; then
			out="${out}$(printf "\\$(printf '%03o' "$d")")"
		else
			out="${out} "
		fi
		i=$((i + 2))
	done
	printf '%s' "$out"
}

# Parse RFC/TR-069 binary TLV Option 43 (sub-option 1 = ACS URL, sub-option 2 = ProvisioningCode)
OPT43_URL=""
OPT43_PROV=""
parse_opt43() {
	local raw="$1"
	case "$raw" in
		http://*|https://*)
			OPT43_URL="$raw"
			return 0
			;;
	esac
	local hex=$(printf '%s' "$raw" | tr -d ': ')
	local i=0 len=${#hex}
	while [ $((i + 4)) -le "$len" ]; do
		local t_hex=$(printf '%s' "$hex" | cut -c $((i + 1))-$((i + 2)))
		local l_hex=$(printf '%s' "$hex" | cut -c $((i + 3))-$((i + 4)))
		local t=$((0x$t_hex)) l=$((0x$l_hex))
		local v_end=$((i + 4 + l * 2))
		[ "$l" -gt 0 ] && [ "$v_end" -le "$len" ] || break
		local v_hex=$(printf '%s' "$hex" | cut -c $((i + 5))-$v_end)
		case "$t" in
			1) OPT43_URL=$(hex_to_ascii "$v_hex" | tr -d ' ') ;;
			2) OPT43_PROV=$(hex_to_ascii "$v_hex") ;;
		esac
		i=$v_end
	done
	# Fallback: scan decoded ASCII for first http(s):// URL if non-TLV format
	if [ -z "$OPT43_URL" ]; then
		OPT43_URL=$(hex_to_ascii "$hex" | grep -oE 'https?://[^[:space:]]+' | head -n 1)
	fi
}

parse_opt43 "$opt43"

changed=0
if [ -n "$OPT43_URL" ]; then
	printf '%s\n' "$OPT43_URL" > /var/run/omci-ng/tr069_opt43_url
	cur_url=$(uci -q get tr069.main.acs_url)
	if [ -z "$cur_url" ]; then
		uci set tr069.main.acs_url="$OPT43_URL"
		uci commit tr069
	fi
	changed=1
fi

if [ -n "$OPT43_PROV" ]; then
	printf '%s\n' "$OPT43_PROV" > /var/run/omci-ng/tr069_opt43_provcode
	changed=1
fi

# Always wake tr069d on DHCP bound/renew so it refreshes IP, DNS, and Option 43
killall -USR1 tr069d 2>/dev/null || true
