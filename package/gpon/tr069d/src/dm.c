/* SPDX-License-Identifier: GPL-2.0-only */
#include "tr069d.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <math.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/sysinfo.h>
#include <unistd.h>

static void init_wan_conn(struct tr069_wan_conn *c, uint32_t id, bool is_ppp)
{
	memset(c, 0, sizeof(*c));
	c->in_use = true;
	c->is_ppp = is_ppp;
	c->inst_id = id;
	c->enable = true;
	c->vlan_id = -1;
	c->pcp = -1;
	c->mcast_vlan = -1;
	snprintf(c->conn_type, sizeof(c->conn_type), "%s",
		 is_ppp ? "PPPoE_Bridged" : "IP_Routed");
	snprintf(c->addr_type, sizeof(c->addr_type), "DHCP");
	snprintf(c->vlan_mode, sizeof(c->vlan_mode), "TAG");
}

static void init_wan_dev(struct tr069_wan_dev *d, uint32_t id)
{
	memset(d, 0, sizeof(*d));
	d->in_use = true;
	d->inst_id = id;
	d->link_vlan = -1;
	d->link_pcp = -1;
	d->link_mode = 2;
}

void tr069_dm_init(struct tr069_runtime *rt)
{
	memset(rt->wan_devs, 0, sizeof(rt->wan_devs));
	rt->userinfo_status = 99;
	rt->userinfo_result = 99;

	/* Pre-populate WANConnectionDevice.1.WANIPConnection.1 as TR069 mgmt */
	init_wan_dev(&rt->wan_devs[0], 1);
	init_wan_conn(&rt->wan_devs[0].conns[0], 1, false);
	snprintf(rt->wan_devs[0].conns[0].name,
		 sizeof(rt->wan_devs[0].conns[0].name), "TR069_R_VID");
	snprintf(rt->wan_devs[0].conns[0].service_list,
		 sizeof(rt->wan_devs[0].conns[0].service_list), "TR069");
}

static bool json_find_double(const char *js, const char *key, double *out)
{
	char pat[64];
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	const char *p = strstr(js, pat);
	if (!p)
		return false;
	p = strchr(p + strlen(pat), ':');
	if (!p)
		return false;
	p++;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '\0' || (*p != '-' && !isdigit((unsigned char)*p)))
		return false;
	*out = strtod(p, NULL);
	return true;
}

static void read_optical_telemetry(struct tr069_optical_info *o)
{
	memset(o, 0, sizeof(*o));
	FILE *f = fopen("/var/run/omci-ng/sfp_i2c.json", "r");
	if (!f)
		return;
	char buf[4096];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';

	double v = 0;
	if (json_find_double(buf, "ploam_state", &v))
		o->ploam_state = (int)v;
	const char *ddm = strstr(buf, "\"ddm\"");
	if (ddm) {
		if (json_find_double(ddm, "temp_c", &o->temp_c))
			o->valid = true;
		json_find_double(ddm, "vcc_v", &o->vcc_v);
		json_find_double(ddm, "bias_ma", &o->bias_ma);
		json_find_double(ddm, "tx_mw", &o->tx_mw);
		json_find_double(ddm, "rx_mw", &o->rx_mw);
		const char *raw = strstr(ddm, "\"raw\"");
		if (raw) {
			raw = strchr(raw, '[');
			if (raw) {
				unsigned int r[5] = { 0 };
				if (sscanf(raw + 1, " %u , %u , %u , %u , %u",
					   &r[0], &r[1], &r[2], &r[3], &r[4]) == 5) {
					for (int i = 0; i < 5; i++)
						o->raw[i] = (uint16_t)r[i];
				}
			}
		}
	}
}

static void read_if_ip_mac(const char *ifname, char *ip_out, size_t ip_sz,
			   char *mac_out, size_t mac_sz)
{
	ip_out[0] = '\0';
	mac_out[0] = '\0';
	if (!ifname || !ifname[0])
		return;

	struct ifaddrs *ifaddr = NULL, *ifa;
	char ip6_fallback[64] = "";
	if (getifaddrs(&ifaddr) == 0) {
		for (ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
			if (!ifa->ifa_addr || !ifa->ifa_name)
				continue;
			if (strcmp(ifa->ifa_name, ifname) != 0)
				continue;
			if (ifa->ifa_addr->sa_family == AF_INET) {
				struct sockaddr_in *sa =
					(struct sockaddr_in *)ifa->ifa_addr;
				inet_ntop(AF_INET, &sa->sin_addr, ip_out,
					  (socklen_t)ip_sz);
				break;
			} else if (ifa->ifa_addr->sa_family == AF_INET6 && !ip6_fallback[0]) {
				struct sockaddr_in6 *sa6 =
					(struct sockaddr_in6 *)ifa->ifa_addr;
				if (!IN6_IS_ADDR_LINKLOCAL(&sa6->sin6_addr) &&
				    !IN6_IS_ADDR_LOOPBACK(&sa6->sin6_addr)) {
					inet_ntop(AF_INET6, &sa6->sin6_addr,
						  ip6_fallback, sizeof(ip6_fallback));
				}
			}
		}
		freeifaddrs(ifaddr);
	}
	if (!ip_out[0] && ip6_fallback[0])
		snprintf(ip_out, ip_sz, "%s", ip6_fallback);

	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd >= 0) {
		struct ifreq ifr = { 0 };
		snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%.15s", ifname);
		if (ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
			const uint8_t *m = (const uint8_t *)ifr.ifr_hwaddr.sa_data;
			snprintf(mac_out, mac_sz,
				 "%02X:%02X:%02X:%02X:%02X:%02X",
				 m[0], m[1], m[2], m[3], m[4], m[5]);
		}
		close(fd);
	}
}

void tr069_dm_refresh_system(struct tr069_runtime *rt)
{
	read_optical_telemetry(&rt->optic);
	read_if_ip_mac(rt->cfg.ifname, rt->local_ip, sizeof(rt->local_ip),
		       rt->local_mac, sizeof(rt->local_mac));
	if (!rt->local_ip[0])
		snprintf(rt->local_ip, sizeof(rt->local_ip), "127.0.0.1");
	snprintf(rt->cfg.source_ip, sizeof(rt->cfg.source_ip), "%s", rt->local_ip);

	bool is_v6 = (strchr(rt->local_ip, ':') != NULL);
	const char *slash = (rt->cfg.conn_req_path[0] == '/') ? "" : "/";
	if (is_v6)
		snprintf(rt->conn_req_url, sizeof(rt->conn_req_url),
			 "http://[%s]:%u%s%s", rt->local_ip, rt->cfg.conn_req_port,
			 slash, rt->cfg.conn_req_path);
	else
		snprintf(rt->conn_req_url, sizeof(rt->conn_req_url),
			 "http://%s:%u%s%s", rt->local_ip, rt->cfg.conn_req_port,
			 slash, rt->cfg.conn_req_path);

	snprintf(rt->wan_devs[0].conns[0].external_ip,
		 sizeof(rt->wan_devs[0].conns[0].external_ip), "%s",
		 rt->local_ip);
	snprintf(rt->wan_devs[0].conns[0].mac_addr,
		 sizeof(rt->wan_devs[0].conns[0].mac_addr), "%s",
		 rt->local_mac);
}

static struct tr069_wan_dev *find_wan_dev(struct tr069_runtime *rt, uint32_t id)
{
	for (int i = 0; i < TR069_MAX_WAN_DEVS; i++) {
		if (rt->wan_devs[i].in_use && rt->wan_devs[i].inst_id == id)
			return &rt->wan_devs[i];
	}
	return NULL;
}

static struct tr069_wan_conn *find_wan_conn(struct tr069_wan_dev *d,
					    bool is_ppp, uint32_t id)
{
	for (int i = 0; i < TR069_MAX_WAN_CONNS; i++) {
		if (d->conns[i].in_use && d->conns[i].is_ppp == is_ppp &&
		    d->conns[i].inst_id == id)
			return &d->conns[i];
	}
	return NULL;
}

int tr069_dm_add_object(struct tr069_runtime *rt, const char *obj_name,
			uint32_t *out_inst)
{
	if (strcmp(obj_name, "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.") == 0) {
		uint32_t max_id = 0;
		int slot = -1;
		for (int i = 0; i < TR069_MAX_WAN_DEVS; i++) {
			if (rt->wan_devs[i].in_use) {
				if (rt->wan_devs[i].inst_id > max_id)
					max_id = rt->wan_devs[i].inst_id;
			} else if (slot < 0) {
				slot = i;
			}
		}
		if (slot < 0)
			return -1;
		uint32_t nid = max_id + 1;
		init_wan_dev(&rt->wan_devs[slot], nid);
		*out_inst = nid;
		rt->wan_dirty = true;
		tr069_log("INFO", "AddObject %s -> %u", obj_name, nid);
		return 0;
	}

	unsigned int dev_id = 0;
	char sub[32] = "";
	if (sscanf(obj_name,
		   "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.%31[^.].",
		   &dev_id, sub) == 2 &&
	    (strcmp(sub, "WANIPConnection") == 0 ||
	     strcmp(sub, "WANPPPConnection") == 0)) {
		struct tr069_wan_dev *d = find_wan_dev(rt, dev_id);
		if (!d)
			return -1;
		bool is_ppp = (strcmp(sub, "WANPPPConnection") == 0);
		uint32_t max_id = 0;
		int slot = -1;
		for (int i = 0; i < TR069_MAX_WAN_CONNS; i++) {
			if (d->conns[i].in_use && d->conns[i].is_ppp == is_ppp) {
				if (d->conns[i].inst_id > max_id)
					max_id = d->conns[i].inst_id;
			} else if (!d->conns[i].in_use && slot < 0) {
				slot = i;
			}
		}
		if (slot < 0)
			return -1;
		uint32_t nid = max_id + 1;
		init_wan_conn(&d->conns[slot], nid, is_ppp);
		if (d->link_vlan >= 0)
			d->conns[slot].vlan_id = d->link_vlan;
		if (d->link_pcp >= 0)
			d->conns[slot].pcp = d->link_pcp;
		*out_inst = nid;
		rt->wan_dirty = true;
		tr069_log("INFO", "AddObject %s -> %u", obj_name, nid);
		return 0;
	}

	/* Shadow accept other AddObject requests (WLAN/VoIP/Monitor etc.) */
	*out_inst = 1;
	tr069_log("INFO", "AddObject (shadow) %s -> 1", obj_name);
	return 0;
}

int tr069_dm_del_object(struct tr069_runtime *rt, const char *obj_name)
{
	unsigned int dev_id = 0, conn_id = 0;
	char sub[32] = "";

	if (sscanf(obj_name,
		   "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.%31[^.].%u.",
		   &dev_id, sub, &conn_id) == 3) {
		struct tr069_wan_dev *d = find_wan_dev(rt, dev_id);
		if (d) {
			bool is_ppp = (strcmp(sub, "WANPPPConnection") == 0);
			struct tr069_wan_conn *c = find_wan_conn(d, is_ppp, conn_id);
			if (c) {
				c->in_use = false;
				rt->wan_dirty = true;
			}
		}
		return 0;
	}

	if (sscanf(obj_name,
		   "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.",
		   &dev_id) == 1 && dev_id > 1) {
		struct tr069_wan_dev *d = find_wan_dev(rt, dev_id);
		if (d) {
			d->in_use = false;
			rt->wan_dirty = true;
		}
		return 0;
	}
	return 0;
}

static bool parse_bool(const char *s)
{
	return s && (strcmp(s, "1") == 0 || strcasecmp(s, "true") == 0);
}

int tr069_dm_set_param(struct tr069_runtime *rt, const char *name,
		       const char *val)
{
	/* ManagementServer */
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.URL") == 0) {
		if (val[0])
			snprintf(rt->cfg.acs_url, sizeof(rt->cfg.acs_url), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.Username") == 0) {
		snprintf(rt->cfg.acs_user, sizeof(rt->cfg.acs_user), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.Password") == 0) {
		snprintf(rt->cfg.acs_pass, sizeof(rt->cfg.acs_pass), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.PeriodicInformEnable") == 0) {
		rt->cfg.periodic_enable = parse_bool(val);
		rt->mgmt_dirty = true;
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.PeriodicInformInterval") == 0) {
		unsigned long iv = strtoul(val, NULL, 10);
		if (iv >= 30 && iv <= 86400 * 7) {
			rt->cfg.periodic_interval = (uint32_t)iv;
			rt->mgmt_dirty = true;
		}
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ConnectionRequestUsername") == 0) {
		snprintf(rt->cfg.conn_req_user, sizeof(rt->cfg.conn_req_user), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ConnectionRequestPassword") == 0) {
		snprintf(rt->cfg.conn_req_pass, sizeof(rt->cfg.conn_req_pass), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ParameterKey") == 0) {
		snprintf(rt->cfg.parameter_key, sizeof(rt->cfg.parameter_key), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.ProvisioningCode") == 0) {
		snprintf(rt->cfg.provisioning_code, sizeof(rt->cfg.provisioning_code), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNEnable") == 0) {
		rt->cfg.stun_enable = parse_bool(val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNServerAddress") == 0) {
		snprintf(rt->cfg.stun_server, sizeof(rt->cfg.stun_server), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNServerPort") == 0) {
		unsigned long p = strtoul(val, NULL, 10);
		if (p > 0 && p <= 65535)
			rt->cfg.stun_port = (uint16_t)p;
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNUsername") == 0) {
		snprintf(rt->cfg.stun_user, sizeof(rt->cfg.stun_user), "%s", val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNPassword") == 0) {
		snprintf(rt->cfg.stun_pass, sizeof(rt->cfg.stun_pass), "%s", val);
		return 0;
	}

	/* IPPingDiagnostics.* */
	if (strncmp(name, "InternetGatewayDevice.IPPingDiagnostics.", 40) == 0) {
		const char *leaf = name + 40;
		if (strcmp(leaf, "DiagnosticsState") == 0) {
			snprintf(rt->ping.state, sizeof(rt->ping.state), "%s", val);
			if (strcmp(val, "Requested") == 0)
				rt->ping.pending = true;
		} else if (strcmp(leaf, "Interface") == 0) {
			snprintf(rt->ping.iface, sizeof(rt->ping.iface), "%s", val);
		} else if (strcmp(leaf, "Host") == 0) {
			snprintf(rt->ping.host, sizeof(rt->ping.host), "%s", val);
		} else if (strcmp(leaf, "NumberOfRepetitions") == 0) {
			rt->ping.reps = (uint32_t)strtoul(val, NULL, 10);
		} else if (strcmp(leaf, "Timeout") == 0) {
			rt->ping.timeout_ms = (uint32_t)strtoul(val, NULL, 10);
		} else if (strcmp(leaf, "DataBlockSize") == 0) {
			rt->ping.block_size = (uint32_t)strtoul(val, NULL, 10);
		} else if (strcmp(leaf, "DSCP") == 0) {
			rt->ping.dscp = (uint32_t)strtoul(val, NULL, 10);
		}
		return 0;
	}

	/* TraceRouteDiagnostics.* */
	if (strncmp(name, "InternetGatewayDevice.TraceRouteDiagnostics.", 44) == 0) {
		const char *leaf = name + 44;
		if (strcmp(leaf, "DiagnosticsState") == 0) {
			snprintf(rt->trace.state, sizeof(rt->trace.state), "%s", val);
			if (strcmp(val, "Requested") == 0)
				rt->trace.pending = true;
		} else if (strcmp(leaf, "Interface") == 0) {
			snprintf(rt->trace.iface, sizeof(rt->trace.iface), "%s", val);
		} else if (strcmp(leaf, "Host") == 0) {
			snprintf(rt->trace.host, sizeof(rt->trace.host), "%s", val);
		} else if (strcmp(leaf, "NumberOfTries") == 0) {
			rt->trace.tries = (uint32_t)strtoul(val, NULL, 10);
		} else if (strcmp(leaf, "Timeout") == 0) {
			rt->trace.timeout_ms = (uint32_t)strtoul(val, NULL, 10);
		} else if (strcmp(leaf, "MaxHopCount") == 0) {
			rt->trace.max_hops = (uint32_t)strtoul(val, NULL, 10);
		}
		return 0;
	}

	/* TR-104 VoiceService.1.* (SIP & H.248 auto-sync to pon_voip) */
	if (strncmp(name, "InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.", 61) == 0) {
		const char *subp = name + 61;
		if (strstr(subp, "_H248.")) {
			const char *leaf = strrchr(subp, '.');
			leaf = leaf ? leaf + 1 : subp;
			if (strcmp(leaf, "MediaGatewayControler") == 0 ||
			    strcmp(leaf, "MediaGatewayController") == 0) {
				snprintf(rt->voip.h248_mgc, sizeof(rt->voip.h248_mgc), "%s", val);
				rt->voip.h248_dirty = true;
			} else if (strcmp(leaf, "MediaGatewayControlerPort") == 0 ||
				   strcmp(leaf, "MediaGatewayControllerPort") == 0) {
				unsigned long p = strtoul(val, NULL, 10);
				if (p > 0 && p <= 65535)
					rt->voip.h248_mgc_port = (uint16_t)p;
				rt->voip.h248_dirty = true;
			} else if (strcmp(leaf, "Standby-MediaGatewayControler") == 0 ||
				   strcmp(leaf, "Standby-MediaGatewayController") == 0) {
				snprintf(rt->voip.h248_mgc_bak, sizeof(rt->voip.h248_mgc_bak), "%s", val);
				rt->voip.h248_dirty = true;
			} else if (strcmp(leaf, "DeviceID") == 0) {
				snprintf(rt->voip.h248_mid, sizeof(rt->voip.h248_mid), "%s", val);
				rt->voip.h248_dirty = true;
			} else if (strcmp(leaf, "PhysicalTermID") == 0 ||
				   strcmp(leaf, "PhysicalTermIDPrefix") == 0) {
				snprintf(rt->voip.h248_term, sizeof(rt->voip.h248_term), "%s", val);
				rt->voip.h248_dirty = true;
			} else if (strcmp(leaf, "RTPPrefix") == 0) {
				snprintf(rt->voip.h248_rtp_prefix, sizeof(rt->voip.h248_rtp_prefix), "%s", val);
				rt->voip.h248_dirty = true;
			}
			return 0;
		}
		if (strcmp(subp, "Enable") == 0) {
			rt->voip.enable = (strcasecmp(val, "Enabled") == 0 || parse_bool(val));
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.ProxyServer") == 0) {
			snprintf(rt->voip.proxy_server, sizeof(rt->voip.proxy_server), "%s", val);
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.ProxyServerPort") == 0) {
			unsigned long p = strtoul(val, NULL, 10);
			if (p > 0 && p <= 65535)
				rt->voip.proxy_port = (uint16_t)p;
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.RegistrarServer") == 0) {
			snprintf(rt->voip.registrar_server, sizeof(rt->voip.registrar_server), "%s", val);
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.RegistrarServerPort") == 0) {
			unsigned long p = strtoul(val, NULL, 10);
			if (p > 0 && p <= 65535)
				rt->voip.registrar_port = (uint16_t)p;
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.OutboundProxy") == 0) {
			snprintf(rt->voip.outbound_proxy, sizeof(rt->voip.outbound_proxy), "%s", val);
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.OutboundProxyPort") == 0) {
			unsigned long p = strtoul(val, NULL, 10);
			if (p > 0 && p <= 65535)
				rt->voip.outbound_port = (uint16_t)p;
			rt->voip.dirty = true;
		} else if (strcmp(subp, "SIP.UserAgentDomain") == 0) {
			snprintf(rt->voip.domain, sizeof(rt->voip.domain), "%s", val);
			rt->voip.dirty = true;
		} else if (strcmp(subp, "Line.1.Enable") == 0) {
			rt->voip.line_enable = (strcasecmp(val, "Enabled") == 0 || parse_bool(val));
			rt->voip.dirty = true;
		} else if (strcmp(subp, "Line.1.DirectoryNumber") == 0) {
			snprintf(rt->voip.directory_number, sizeof(rt->voip.directory_number), "%s", val);
			rt->voip.dirty = true;
		} else if (strcmp(subp, "Line.1.SIP.URI") == 0) {
			if (!rt->voip.directory_number[0] && val[0]) {
				const char *u = val;
				if (strncasecmp(u, "sip:", 4) == 0)
					u += 4;
				const char *at = strchr(u, '@');
				size_t len = at ? (size_t)(at - u) : strlen(u);
				if (len >= sizeof(rt->voip.directory_number))
					len = sizeof(rt->voip.directory_number) - 1;
				memcpy(rt->voip.directory_number, u, len);
				rt->voip.directory_number[len] = '\0';
				if (at && at[1] && !rt->voip.domain[0])
					snprintf(rt->voip.domain, sizeof(rt->voip.domain), "%s", at + 1);
			}
			rt->voip.dirty = true;
		} else if (strcmp(subp, "Line.1.SIP.AuthUserName") == 0) {
			snprintf(rt->voip.auth_user, sizeof(rt->voip.auth_user), "%s", val);
			rt->voip.dirty = true;
		} else if (strcmp(subp, "Line.1.SIP.AuthPassword") == 0) {
			snprintf(rt->voip.auth_pass, sizeof(rt->voip.auth_pass), "%s", val);
			rt->voip.dirty = true;
		}
		return 0;
	}

	/* UserInfo registration status (CT / CU / CMCC) */
	if (strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.Status") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CU_UserInfo.Status") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CMCC_UserInfo.Status") == 0) {
		rt->userinfo_status = atoi(val);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.Result") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CU_UserInfo.Result") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CMCC_UserInfo.Result") == 0) {
		rt->userinfo_result = atoi(val);
		if (rt->userinfo_result == 1)
			rt->wan_dirty = true;
		return 0;
	}

	/* WANConnectionDevice.{i}.X_CT-COM_WANGponLinkConfig.* / WANEponLinkConfig.* */
	unsigned int dev_id = 0, conn_id = 0;
	char sub[48] = "", leaf[64] = "";
	if (sscanf(name,
		   "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.%47[^.].%63s",
		   &dev_id, sub, leaf) == 3 &&
	    (strstr(sub, "GponLinkConfig") || strstr(sub, "EponLinkConfig") ||
	     strstr(sub, "WANUpLinkConfig") || strstr(sub, "EthernetLinkConfig"))) {
		struct tr069_wan_dev *d = find_wan_dev(rt, dev_id);
		if (!d)
			return 0;
		if (strstr(leaf, "VLANID") || strcmp(leaf, "X_HW_VLAN") == 0) {
			d->link_vlan = atoi(val);
			for (int i = 0; i < TR069_MAX_WAN_CONNS; i++) {
				if (d->conns[i].in_use && d->conns[i].vlan_id < 0)
					d->conns[i].vlan_id = d->link_vlan;
			}
			rt->wan_dirty = true;
		} else if (strstr(leaf, "802-1p") || strcmp(leaf, "X_HW_PRI") == 0) {
			d->link_pcp = (int8_t)atoi(val);
			rt->wan_dirty = true;
		} else if (strcmp(leaf, "Enable") == 0) {
			d->link_enable = parse_bool(val);
		} else if (strcmp(leaf, "Mode") == 0) {
			d->link_mode = atoi(val);
		}
		return 0;
	}

	/* WANConnectionDevice.{i}.WAN{IP|PPP}Connection.{j}.<leaf> */
	if (sscanf(name,
		   "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.%47[^.].%u.%63s",
		   &dev_id, sub, &conn_id, leaf) == 4 &&
	    (strcmp(sub, "WANIPConnection") == 0 ||
	     strcmp(sub, "WANPPPConnection") == 0)) {
		struct tr069_wan_dev *d = find_wan_dev(rt, dev_id);
		if (!d)
			return 0;
		bool is_ppp = (strcmp(sub, "WANPPPConnection") == 0);
		struct tr069_wan_conn *c = find_wan_conn(d, is_ppp, conn_id);
		if (!c)
			return 0;

		if (strcmp(leaf, "Enable") == 0)
			c->enable = parse_bool(val);
		else if (strcmp(leaf, "Name") == 0)
			snprintf(c->name, sizeof(c->name), "%s", val);
		else if (strcmp(leaf, "ConnectionType") == 0)
			snprintf(c->conn_type, sizeof(c->conn_type), "%s", val);
		else if (strcmp(leaf, "AddressingType") == 0)
			snprintf(c->addr_type, sizeof(c->addr_type), "%s", val);
		else if (strcmp(leaf, "NATEnabled") == 0)
			c->nat_enabled = parse_bool(val);
		else if (strcmp(leaf, "Username") == 0)
			snprintf(c->username, sizeof(c->username), "%s", val);
		else if (strcmp(leaf, "Password") == 0)
			snprintf(c->password, sizeof(c->password), "%s", val);
		else if (strstr(leaf, "ServiceList") || strstr(leaf, "SERVICELIST"))
			snprintf(c->service_list, sizeof(c->service_list), "%s", val);
		else if (strstr(leaf, "VLANMode"))
			snprintf(c->vlan_mode, sizeof(c->vlan_mode), "%s", val);
		else if (strstr(leaf, "MulticastVlan") || strstr(leaf, "MultiCastVLAN"))
			c->mcast_vlan = atoi(val);
		else if (strstr(leaf, "VLANID") || strcmp(leaf, "X_HW_VLAN") == 0)
			c->vlan_id = atoi(val);
		else if (strstr(leaf, "802-1p") || strstr(leaf, "802_1p") || strcmp(leaf, "X_HW_PRI") == 0)
			c->pcp = (int8_t)atoi(val);
		else if (strstr(leaf, "LanInterface"))
			snprintf(c->lan_interface, sizeof(c->lan_interface), "%s", val);

		rt->wan_dirty = true;
		return 0;
	}

	/* Shadow-accept unrecognized parameters so ITMS provisioning succeeds */
	return 0;
}

int tr069_dm_get_param(struct tr069_runtime *rt, const char *name,
		       char *val, size_t val_sz, const char **xsd_type)
{
	*xsd_type = "xsd:string";
	val[0] = '\0';

	if (strcmp(name, "InternetGatewayDevice.DeviceSummary") == 0) {
		snprintf(val, val_sz,
			 "InternetGatewayDevice:1.4[](Baseline:1,EthernetLAN:1,Time:1)");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.SpecVersion") == 0) {
		snprintf(val, val_sz, "1.0");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.Manufacturer") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.manufacturer);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.ManufacturerOUI") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.oui);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.ProductClass") == 0 ||
	    strcmp(name, "InternetGatewayDevice.DeviceInfo.ModelName") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.product_class);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.SerialNumber") == 0 ||
	    strcmp(name, "InternetGatewayDevice.DeviceInfo.X_CU_SerialNumber") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.serial_number);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.Description") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.product_class);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.X_CU_IPProtocolVersion") == 0) {
		snprintf(val, val_sz, "3");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.X_CU_OS") == 0) {
		snprintf(val, val_sz, "Linux");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.X_CU_DeviceCategory") == 0) {
		snprintf(val, val_sz, "SFU");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.X_CU_POTSDeviceNumber") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "0");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.WANDevice.1.WANCommonInterfaceConfig.WANAccessType") == 0) {
		snprintf(val, val_sz, "GPON");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.LANDevice.1.X_CU_WLANEnable") == 0) {
		*xsd_type = "xsd:boolean";
		snprintf(val, val_sz, "0");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.LANDevice.1.LANEthernetInterfaceNumberOfEntries") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "1");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.LANDevice.1.LANWLANConfigurationNumberOfEntries") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "0");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.LANDevice.1.LANEthernetInterfaceConfig.1.MACAddress") == 0) {
		snprintf(val, val_sz, "%s", rt->local_mac);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.LANDevice.1.LANEthernetInterfaceConfig.1.MaxBitRate") == 0) {
		snprintf(val, val_sz, "10000");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.HardwareVersion") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.hw_version);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.SoftwareVersion") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.sw_version);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.ProvisioningCode") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.provisioning_code);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.UpTime") == 0) {
		struct sysinfo si = { 0 };
		sysinfo(&si);
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "%lu", (unsigned long)si.uptime);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.X_CT-COM_UPLink") == 0) {
		snprintf(val, val_sz, "GPON");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.DeviceInfo.X_CT-COM_MACAddress") == 0) {
		snprintf(val, val_sz, "%s", rt->local_mac);
		return 0;
	}

	/* ManagementServer */
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.URL") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.acs_url);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.Username") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.acs_user);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.Password") == 0) {
		val[0] = '\0';
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.PeriodicInformEnable") == 0) {
		*xsd_type = "xsd:boolean";
		snprintf(val, val_sz, "%s", rt->cfg.periodic_enable ? "1" : "0");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.PeriodicInformInterval") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "%u", rt->cfg.periodic_interval);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ConnectionRequestURL") == 0) {
		snprintf(val, val_sz, "%s", rt->conn_req_url);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ConnectionRequestUsername") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.conn_req_user);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ConnectionRequestPassword") == 0) {
		val[0] = '\0';
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.ParameterKey") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.parameter_key);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNEnable") == 0) {
		*xsd_type = "xsd:boolean";
		snprintf(val, val_sz, "%s", rt->cfg.stun_enable ? "1" : "0");
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNServerAddress") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.stun_server);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.STUNServerPort") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "%u", rt->cfg.stun_port ? rt->cfg.stun_port : 3478);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.UDPConnectionRequestAddress") == 0) {
		snprintf(val, val_sz, "%s", rt->udp_cr_addr);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.ManagementServer.NATDetected") == 0) {
		*xsd_type = "xsd:boolean";
		snprintf(val, val_sz, "%s", rt->nat_detected ? "1" : "0");
		return 0;
	}

	/* IPPingDiagnostics.* */
	if (strncmp(name, "InternetGatewayDevice.IPPingDiagnostics.", 40) == 0) {
		const char *leaf = name + 40;
		if (strcmp(leaf, "DiagnosticsState") == 0) {
			snprintf(val, val_sz, "%s", rt->ping.state[0] ? rt->ping.state : "None");
			return 0;
		}
		if (strcmp(leaf, "Host") == 0) { snprintf(val, val_sz, "%s", rt->ping.host); return 0; }
		if (strcmp(leaf, "Interface") == 0) { snprintf(val, val_sz, "%s", rt->ping.iface); return 0; }
		*xsd_type = "xsd:unsignedInt";
		if (strcmp(leaf, "NumberOfRepetitions") == 0) { snprintf(val, val_sz, "%u", rt->ping.reps ? rt->ping.reps : 4); return 0; }
		if (strcmp(leaf, "Timeout") == 0) { snprintf(val, val_sz, "%u", rt->ping.timeout_ms ? rt->ping.timeout_ms : 2000); return 0; }
		if (strcmp(leaf, "DataBlockSize") == 0) { snprintf(val, val_sz, "%u", rt->ping.block_size ? rt->ping.block_size : 56); return 0; }
		if (strcmp(leaf, "SuccessCount") == 0) { snprintf(val, val_sz, "%u", rt->ping.success_cnt); return 0; }
		if (strcmp(leaf, "FailureCount") == 0) { snprintf(val, val_sz, "%u", rt->ping.failure_cnt); return 0; }
		if (strcmp(leaf, "AverageResponseTime") == 0) { snprintf(val, val_sz, "%u", rt->ping.avg_ms); return 0; }
		if (strcmp(leaf, "MinimumResponseTime") == 0) { snprintf(val, val_sz, "%u", rt->ping.min_ms); return 0; }
		if (strcmp(leaf, "MaximumResponseTime") == 0) { snprintf(val, val_sz, "%u", rt->ping.max_ms); return 0; }
	}

	/* TraceRouteDiagnostics.* */
	if (strncmp(name, "InternetGatewayDevice.TraceRouteDiagnostics.", 44) == 0) {
		const char *leaf = name + 44;
		if (strcmp(leaf, "DiagnosticsState") == 0) {
			snprintf(val, val_sz, "%s", rt->trace.state[0] ? rt->trace.state : "None");
			return 0;
		}
		if (strcmp(leaf, "Host") == 0) { snprintf(val, val_sz, "%s", rt->trace.host); return 0; }
		*xsd_type = "xsd:unsignedInt";
		if (strcmp(leaf, "ResponseTime") == 0) { snprintf(val, val_sz, "%u", rt->trace.resp_ms); return 0; }
		if (strcmp(leaf, "RouteHopsNumberOfEntries") == 0) { snprintf(val, val_sz, "%u", rt->trace.hop_cnt); return 0; }
	}

	/* X_CT-COM_UserInfo / X_CU_UserInfo / X_CMCC_UserInfo */
	if (strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.LOID") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.UserName") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CU_UserInfo.UserName") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CMCC_UserInfo.UserName") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.loid);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.UserId") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.Password") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CU_UserInfo.UserId") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CMCC_UserInfo.UserId") == 0) {
		snprintf(val, val_sz, "%s", rt->cfg.loid_pass);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.Status") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CU_UserInfo.Status") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CMCC_UserInfo.Status") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "%d", rt->userinfo_status);
		return 0;
	}
	if (strcmp(name, "InternetGatewayDevice.X_CT-COM_UserInfo.Result") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CU_UserInfo.Result") == 0 ||
	    strcmp(name, "InternetGatewayDevice.X_CMCC_UserInfo.Result") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "%d", rt->userinfo_result);
		return 0;
	}

	/* Optical telemetry: X_CT-COM_GponInterfaceConfig / EponInterfaceConfig /
	 * China Unicom X_CU_WANGPONInterfaceConfig.OpticalTransceiver */
	if (strstr(name, "GponInterfaceConfig.") ||
	    strstr(name, "EponInterfaceConfig.") ||
	    strstr(name, "OpticalTransceiver.")) {
		const char *leaf = strrchr(name, '.');
		leaf = leaf ? leaf + 1 : name;
		if (strcmp(leaf, "Status") == 0) {
			snprintf(val, val_sz, "%s",
				 rt->optic.ploam_state == 5 ? "Up" : "Down");
			return 0;
		}
		if (strcmp(leaf, "TXPower") == 0) {
			*xsd_type = "xsd:int";
			snprintf(val, val_sz, "%u", rt->optic.raw[3]);
			return 0;
		}
		if (strcmp(leaf, "RXPower") == 0) {
			*xsd_type = "xsd:int";
			snprintf(val, val_sz, "%u", rt->optic.raw[4]);
			return 0;
		}
		if (strcmp(leaf, "TransceiverTemperature") == 0) {
			*xsd_type = "xsd:int";
			snprintf(val, val_sz, "%d", (int)(rt->optic.temp_c * 256.0));
			return 0;
		}
		if (strcmp(leaf, "SupplyVottage") == 0 ||
		    strcmp(leaf, "SupplyVoltage") == 0) {
			*xsd_type = "xsd:unsignedInt";
			snprintf(val, val_sz, "%u", rt->optic.raw[1]);
			return 0;
		}
		if (strcmp(leaf, "BiasCurrent") == 0) {
			*xsd_type = "xsd:unsignedInt";
			snprintf(val, val_sz, "%u", rt->optic.raw[2]);
			return 0;
		}
	}

	/* WANConnectionDevice.{i}.WAN{IP|PPP}Connection.{j}.<leaf> */
	unsigned int dev_id = 0, conn_id = 0;
	char sub[48] = "", leaf[64] = "";
	if (sscanf(name,
		   "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.%47[^.].%u.%63s",
		   &dev_id, sub, &conn_id, leaf) == 4 &&
	    (strcmp(sub, "WANIPConnection") == 0 ||
	     strcmp(sub, "WANPPPConnection") == 0)) {
		struct tr069_wan_dev *d = find_wan_dev(rt, dev_id);
		if (!d)
			return -1;
		bool is_ppp = (strcmp(sub, "WANPPPConnection") == 0);
		struct tr069_wan_conn *c = find_wan_conn(d, is_ppp, conn_id);
		if (!c)
			return -1;

		if (strcmp(leaf, "Enable") == 0) {
			*xsd_type = "xsd:boolean";
			snprintf(val, val_sz, "%s", c->enable ? "1" : "0");
			return 0;
		}
		if (strcmp(leaf, "ConnectionStatus") == 0) {
			snprintf(val, val_sz, "%s",
				 c->enable ? "Connected" : "Disconnected");
			return 0;
		}
		if (strcmp(leaf, "ConnectionType") == 0) {
			snprintf(val, val_sz, "%s", c->conn_type);
			return 0;
		}
		if (strcmp(leaf, "ExternalIPAddress") == 0) {
			snprintf(val, val_sz, "%s",
				 c->external_ip[0] ? c->external_ip : rt->local_ip);
			return 0;
		}
		if (strcmp(leaf, "MACAddress") == 0) {
			snprintf(val, val_sz, "%s",
				 c->mac_addr[0] ? c->mac_addr : rt->local_mac);
			return 0;
		}
		if (strstr(leaf, "ServiceList")) {
			snprintf(val, val_sz, "%s", c->service_list);
			return 0;
		}
		if (strstr(leaf, "VLANID")) {
			*xsd_type = "xsd:int";
			snprintf(val, val_sz, "%d", c->vlan_id);
			return 0;
		}
		if (strstr(leaf, "802-1p")) {
			*xsd_type = "xsd:int";
			snprintf(val, val_sz, "%d", c->pcp);
			return 0;
		}
		if (strstr(leaf, "MulticastVlan")) {
			*xsd_type = "xsd:int";
			snprintf(val, val_sz, "%d", c->mcast_vlan);
			return 0;
		}
		if (strstr(leaf, "VLANMode")) {
			snprintf(val, val_sz, "%s", c->vlan_mode);
			return 0;
		}
		return 0;
	}

	/* TR-104 Services.VoiceService.1.* */
	if (strcmp(name, "InternetGatewayDevice.Services.VoiceServiceNumberOfEntries") == 0 ||
	    strcmp(name, "InternetGatewayDevice.Services.VoiceService.1.VoiceProfileNumberOfEntries") == 0 ||
	    strcmp(name, "InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.NumberOfLines") == 0) {
		*xsd_type = "xsd:unsignedInt";
		snprintf(val, val_sz, "1");
		return 0;
	}
	if (strncmp(name, "InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.", 61) == 0) {
		const char *subp = name + 61;
		if (strcmp(subp, "Enable") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.enable ? "Enabled" : "Disabled");
			return 0;
		}
		if (strcmp(subp, "SIP.ProxyServer") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.proxy_server);
			return 0;
		}
		if (strcmp(subp, "SIP.ProxyServerPort") == 0) {
			*xsd_type = "xsd:unsignedInt";
			snprintf(val, val_sz, "%u", rt->voip.proxy_port ? rt->voip.proxy_port : 5060);
			return 0;
		}
		if (strcmp(subp, "SIP.RegistrarServer") == 0) {
			snprintf(val, val_sz, "%s",
				 rt->voip.registrar_server[0] ? rt->voip.registrar_server : rt->voip.proxy_server);
			return 0;
		}
		if (strcmp(subp, "SIP.RegistrarServerPort") == 0) {
			*xsd_type = "xsd:unsignedInt";
			snprintf(val, val_sz, "%u", rt->voip.registrar_port ? rt->voip.registrar_port : 5060);
			return 0;
		}
		if (strcmp(subp, "SIP.OutboundProxy") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.outbound_proxy);
			return 0;
		}
		if (strcmp(subp, "SIP.OutboundProxyPort") == 0) {
			*xsd_type = "xsd:unsignedInt";
			snprintf(val, val_sz, "%u", rt->voip.outbound_port ? rt->voip.outbound_port : 5060);
			return 0;
		}
		if (strcmp(subp, "SIP.UserAgentDomain") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.domain);
			return 0;
		}
		if (strcmp(subp, "Line.1.Enable") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.line_enable ? "Enabled" : "Disabled");
			return 0;
		}
		if (strcmp(subp, "Line.1.Status") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.enable && rt->voip.line_enable ? "Up" : "Disabled");
			return 0;
		}
		if (strcmp(subp, "Line.1.DirectoryNumber") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.directory_number);
			return 0;
		}
		if (strcmp(subp, "Line.1.SIP.URI") == 0) {
			if (rt->voip.directory_number[0] && rt->voip.domain[0])
				snprintf(val, val_sz, "sip:%s@%s", rt->voip.directory_number, rt->voip.domain);
			else
				snprintf(val, val_sz, "%s", rt->voip.directory_number);
			return 0;
		}
		if (strcmp(subp, "Line.1.SIP.AuthUserName") == 0) {
			snprintf(val, val_sz, "%s", rt->voip.auth_user);
			return 0;
		}
		if (strcmp(subp, "Line.1.SIP.AuthPassword") == 0) {
			val[0] = '\0';
			return 0;
		}
	}

	return -1;
}

static const char *const BASE_PARAMS[] = {
	"InternetGatewayDevice.DeviceSummary",
	"InternetGatewayDevice.DeviceInfo.SpecVersion",
	"InternetGatewayDevice.DeviceInfo.Manufacturer",
	"InternetGatewayDevice.DeviceInfo.ManufacturerOUI",
	"InternetGatewayDevice.DeviceInfo.ProductClass",
	"InternetGatewayDevice.DeviceInfo.SerialNumber",
	"InternetGatewayDevice.DeviceInfo.HardwareVersion",
	"InternetGatewayDevice.DeviceInfo.SoftwareVersion",
	"InternetGatewayDevice.DeviceInfo.UpTime",
	"InternetGatewayDevice.DeviceInfo.ProvisioningCode",
	"InternetGatewayDevice.DeviceInfo.X_CT-COM_UPLink",
	"InternetGatewayDevice.DeviceInfo.X_CT-COM_MACAddress",
	"InternetGatewayDevice.ManagementServer.URL",
	"InternetGatewayDevice.ManagementServer.Username",
	"InternetGatewayDevice.ManagementServer.PeriodicInformEnable",
	"InternetGatewayDevice.ManagementServer.PeriodicInformInterval",
	"InternetGatewayDevice.ManagementServer.ConnectionRequestURL",
	"InternetGatewayDevice.ManagementServer.ConnectionRequestUsername",
	"InternetGatewayDevice.ManagementServer.ParameterKey",
	"InternetGatewayDevice.X_CT-COM_UserInfo.LOID",
	"InternetGatewayDevice.X_CT-COM_UserInfo.UserName",
	"InternetGatewayDevice.X_CT-COM_UserInfo.Status",
	"InternetGatewayDevice.X_CT-COM_UserInfo.Result",
	"InternetGatewayDevice.WANDevice.1.X_CT-COM_GponInterfaceConfig.Status",
	"InternetGatewayDevice.WANDevice.1.X_CT-COM_GponInterfaceConfig.TXPower",
	"InternetGatewayDevice.WANDevice.1.X_CT-COM_GponInterfaceConfig.RXPower",
	"InternetGatewayDevice.WANDevice.1.X_CT-COM_GponInterfaceConfig.TransceiverTemperature",
	"InternetGatewayDevice.WANDevice.1.X_CT-COM_GponInterfaceConfig.SupplyVottage",
	"InternetGatewayDevice.WANDevice.1.X_CT-COM_GponInterfaceConfig.BiasCurrent",
	"InternetGatewayDevice.WANDevice.1.X_CU_WANGPONInterfaceConfig.OpticalTransceiver.Status",
	"InternetGatewayDevice.WANDevice.1.X_CU_WANGPONInterfaceConfig.OpticalTransceiver.TXPower",
	"InternetGatewayDevice.WANDevice.1.X_CU_WANGPONInterfaceConfig.OpticalTransceiver.RXPower",
	"InternetGatewayDevice.WANDevice.1.X_CU_WANGPONInterfaceConfig.OpticalTransceiver.TransceiverTemperature",
	"InternetGatewayDevice.WANDevice.1.X_CU_WANGPONInterfaceConfig.OpticalTransceiver.SupplyVoltage",
	"InternetGatewayDevice.WANDevice.1.X_CU_WANGPONInterfaceConfig.OpticalTransceiver.BiasCurrent",
	"InternetGatewayDevice.Services.VoiceServiceNumberOfEntries",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfileNumberOfEntries",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.Enable",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.NumberOfLines",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.ProxyServer",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.ProxyServerPort",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.RegistrarServer",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.RegistrarServerPort",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.OutboundProxy",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.OutboundProxyPort",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.SIP.UserAgentDomain",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.Line.1.Enable",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.Line.1.Status",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.Line.1.DirectoryNumber",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.Line.1.SIP.URI",
	"InternetGatewayDevice.Services.VoiceService.1.VoiceProfile.1.Line.1.SIP.AuthUserName",
};

int tr069_dm_list_values(struct tr069_runtime *rt, const char *prefix,
			 void (*cb)(const char *name, const char *val,
				    const char *xsd_type, void *ctx),
			 void *ctx)
{
	size_t plen = strlen(prefix);
	char val[256];
	const char *xsd = "xsd:string";

	for (size_t i = 0; i < sizeof(BASE_PARAMS) / sizeof(BASE_PARAMS[0]); i++) {
		if (plen == 0 || strncmp(BASE_PARAMS[i], prefix, plen) == 0) {
			if (tr069_dm_get_param(rt, BASE_PARAMS[i], val,
					       sizeof(val), &xsd) == 0)
				cb(BASE_PARAMS[i], val, xsd, ctx);
		}
	}

	/* Dynamic WAN connections (use carrier-specific vendor prefix) */
	const char *vpfx = "X_CT-COM_";
	if (strcmp(rt->cfg.profile, "cu") == 0)
		vpfx = "X_CU_";
	else if (strcmp(rt->cfg.profile, "cmcc") == 0)
		vpfx = "X_CMCC_";

	static const char *const WAN_STD_LEAVES[] = {
		"Enable", "ConnectionStatus", "ConnectionType",
		"ExternalIPAddress", "MACAddress",
	};
	static const char *const WAN_EXT_LEAVES[] = {
		"ServiceList", "VLANMode", "VLANIDMark",
		"802-1pMark", "MulticastVlan",
	};
	for (int i = 0; i < TR069_MAX_WAN_DEVS; i++) {
		struct tr069_wan_dev *d = &rt->wan_devs[i];
		if (!d->in_use)
			continue;
		for (int j = 0; j < TR069_MAX_WAN_CONNS; j++) {
			struct tr069_wan_conn *c = &d->conns[j];
			if (!c->in_use)
				continue;
			const char *ctype = c->is_ppp ? "WANPPPConnection" : "WANIPConnection";
			for (size_t k = 0; k < sizeof(WAN_STD_LEAVES) / sizeof(WAN_STD_LEAVES[0]); k++) {
				char full[192];
				snprintf(full, sizeof(full),
					 "InternetGatewayDevice.WANDevice.1."
					 "WANConnectionDevice.%u.%s.%u.%s",
					 d->inst_id, ctype, c->inst_id, WAN_STD_LEAVES[k]);
				if (plen == 0 || strncmp(full, prefix, plen) == 0) {
					if (tr069_dm_get_param(rt, full, val,
							       sizeof(val), &xsd) == 0)
						cb(full, val, xsd, ctx);
				}
			}
			for (size_t k = 0; k < sizeof(WAN_EXT_LEAVES) / sizeof(WAN_EXT_LEAVES[0]); k++) {
				char full[192];
				snprintf(full, sizeof(full),
					 "InternetGatewayDevice.WANDevice.1."
					 "WANConnectionDevice.%u.%s.%u.%s%s",
					 d->inst_id, ctype, c->inst_id, vpfx, WAN_EXT_LEAVES[k]);
				if (plen == 0 || strncmp(full, prefix, plen) == 0) {
					if (tr069_dm_get_param(rt, full, val,
							       sizeof(val), &xsd) == 0)
						cb(full, val, xsd, ctx);
				}
			}
		}
	}
	return 0;
}

int tr069_dm_list_names(struct tr069_runtime *rt, const char *prefix,
			bool next_level,
			void (*cb)(const char *name, bool writable, void *ctx),
			void *ctx)
{
	(void)next_level;
	size_t plen = strlen(prefix);
	for (size_t i = 0; i < sizeof(BASE_PARAMS) / sizeof(BASE_PARAMS[0]); i++) {
		if (plen == 0 || strncmp(BASE_PARAMS[i], prefix, plen) == 0)
			cb(BASE_PARAMS[i], false, ctx);
	}
	for (int i = 0; i < TR069_MAX_WAN_DEVS; i++) {
		struct tr069_wan_dev *d = &rt->wan_devs[i];
		if (!d->in_use)
			continue;
		char p[128];
		snprintf(p, sizeof(p),
			 "InternetGatewayDevice.WANDevice.1.WANConnectionDevice.%u.",
			 d->inst_id);
		if (plen == 0 || strncmp(p, prefix, plen) == 0)
			cb(p, true, ctx);
	}
	return 0;
}
