/* SPDX-License-Identifier: GPL-2.0-only */
/* saturn.h — Cortina Access Saturn (CA8271S / Nokia XS-010S-Q) backend for omcid. */
#ifndef OMNG_LIB_GPON_SATURN_H
#define OMNG_LIB_GPON_SATURN_H

#include "base/base.h"

struct prx300_svc_rule;

bool saturn_is_active(void);
int  saturn_omci_sock_open(bool *is_packet_sock);
int  saturn_omci_send(int fd, bool is_packet_sock, const u8 *msg, u32 len);
int  saturn_omci_recv(int fd, bool is_packet_sock, u8 *out, u32 cap, u32 *out_len);
int  saturn_omcid_ioctl(bool is_optic, u32 cmd, void *data, u32 size);
void saturn_svc_sync(const struct prx300_svc_rule *rules, u32 nrules);

#endif
