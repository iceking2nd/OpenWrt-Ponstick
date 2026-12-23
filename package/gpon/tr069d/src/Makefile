# SPDX-License-Identifier: GPL-2.0-only
CC ?= gcc
CFLAGS ?= -Os -Wall -Wextra -std=gnu11
LDFLAGS ?=
LIBS ?=

SRCS := main.c md5.c http_client.c conn_req.c soap.c dm.c vlan_apply.c
OBJS := $(SRCS:.c=.o)

all: tr069d vlan-probe h248-sipd voip-reg

tr069d: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

vlan-probe: vlan_probe.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

h248-sipd: h248_sipd.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

voip-reg: voip_reg.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

%.o: %.c tr069d.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) tr069d vlan-probe h248-sipd voip-reg

.PHONY: all clean
