/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef SATURN_RAM_H
#define SATURN_RAM_H
#define CFG_SYS_SDRAM_BASE 0xa3000000
#define CFG_SYS_INIT_SP_OFFSET 0xf0000
#define CFG_EXTRA_ENV_SETTINGS "ethaddr=02:53:41:54:06:01\0" "netretry=no\0ethrotate=no\0autoload=no\0autostart=no\0"
#define SATURN_RESCUE_SIZE 0x01800000UL
#endif
