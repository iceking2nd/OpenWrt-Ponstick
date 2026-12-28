/* SPDX-License-Identifier: GPL-2.0-only */
/* saturn.h — Cortina Access Saturn (CA8271S / Nokia XS-010S-Q) backend for omcid. */
#ifndef OMNG_LIB_GPON_SATURN_H
#define OMNG_LIB_GPON_SATURN_H

#include "base/base.h"

struct prx300_svc_rule;

bool saturn_is_active(void);
int  saturn_ploam_state_get(u32 *curr, u32 *prev, u32 *elapsed_ms);
int  saturn_gtc_status_get(u32 *onu_id, u32 *eqd, bool *ds_fec, bool *us_fec);
int  saturn_ddm_read(u8 a2[16], bool *psds_rx_los, bool *laser_en);
int  saturn_i2c_eeprom_read(int minor, u32 off, u8 *buf, u32 len);
int  saturn_i2c_a0_write(const u8 *want, const u8 *cur, u32 len);
int  saturn_tx_disable_write(bool dis);
int  saturn_lan_status(bool *up, u32 *speed_mbps);
int  saturn_omci_sock_open(bool *is_packet_sock);
int  saturn_omci_send(int fd, bool is_packet_sock, const u8 *msg, u32 len);
int  saturn_omci_recv(int fd, bool is_packet_sock, u8 *out, u32 cap, u32 *out_len);
int  saturn_omci_ik_set_msk(const u8 msk[16]);
int  saturn_omcid_ioctl(bool is_optic, u32 cmd, void *data, u32 size);
void saturn_svc_sync(const struct prx300_svc_rule *rules, u32 nrules);

#endif
