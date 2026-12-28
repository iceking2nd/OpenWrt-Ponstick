/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef __CONFIG_PRX126_H
#define __CONFIG_PRX126_H

#define CFG_SYS_SDRAM_BASE		0x80000000
#define CFG_SYS_INIT_RAM_ADDR		0x80300000
#define CFG_SYS_INIT_RAM_SIZE		0x00100000
#define CFG_SYS_INIT_SP_OFFSET		0x000fff00

#define CFG_EXTRA_ENV_SETTINGS \
	"ipaddr=192.168.1.1\0" \
	"netmask=255.255.255.0\0" \
	"gatewayip=192.168.1.1\0" \
	"serverip=192.168.1.2\0" \
	"ethaddr=00:E0:92:00:01:40\0" \
	"lan1-xpcs-mode=10G_KR_MODE\0" \
	"machtype=PRX126_SFP_PON\0" \
	"mem=1024M\0" \
	"console=ttyLTQ0\0" \
	"baudrate=115200\0" \
	"commit_bank=A\0" \
	"active_bank=A\0" \
	"bootlimit=3\0" \
	"bootcount=0\0" \
	"upgrade_available=0\0" \
	"mtdparts=mtdparts=nand.0:1m(uboot),256k(ubootconfigA),256k(ubootconfigB),256k(gphyfirmware),1m(calibration),16m(bootcore),108m(system_sw),-(res)\0"

#endif /* __CONFIG_PRX126_H */
