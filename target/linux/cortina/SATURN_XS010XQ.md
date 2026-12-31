# Nokia XS-010X-Q (Cortina CA8271S + Marvell 88X3310) Support

## Hardware Summary

The Nokia XS-010X-Q is a standalone 10G XGS-PON ONT built on the same Cortina Access Saturn **CA8271S** (Rev D, MIPS Taroko V0.2, 128 MiB DDR3, 128 MiB `MX35LF1GE4AB` SPI-NAND) platform as the Nokia XS-010S-Q SFP+ stick, with two board-level differences:

1. **10G Copper RJ45 PHY (Marvell 88X3310)**:
   - Connected to Saturn **XFI1 (Port 6)** in **USXGMII** mode (10.3125 Gbps SerDes with symbol replication for NBASE-T: 10G / 5G / 2.5G / 1G / 100M / 10M).
   - Controlled over Cortina **PER_MDIO** (`0xb22240d8`, Clause 45 indirect) at **MDIO address 16** (`0x10`), PHY ID `0x002b:0x09ab`.
   - Requires RAM firmware upload (`mvl_10gphy_fw.hdr`, 195,056 bytes, 32-byte header + RAM payload, v0.3.10.0) over MDIO at boot.
2. **Front-panel GPIO LEDs & Optical GPIOs** (`gpio-controller@b2224280`, bank 0):
   - `green:power`: GPIO 6 (active high)
   - `red:power`: GPIO 7 (active low)
   - `green:pon`: GPIO 9 (active low)
   - `red:alarm`: GPIO 12 (active low)
   - `dyinggasp-gpio`: GPIO 1 (active low), `lasertx-gpio`: GPIO 2 (active low), `txdisable-gpio`: GPIO 3 (active low)

## SPI-NAND Flash Layout

Identical 6+40 MiB A/B dual-slot layout to Nokia XS-010S-Q:

| MTD | Offset | Size | Name |
|---|---|---|---|
| mtd0 | `0x0000000` | 4 MiB | `ssb` |
| mtd1 | `0x0400000` | 1 MiB | `uboot-env` |
| mtd2 | `0x0500000` | 1 MiB | `DtbA` |
| mtd3 | `0x0600000` | 6 MiB | `KernelA` |
| mtd4 | `0x0c00000` | 40 MiB | `RootfsA` |
| mtd5 | `0x3400000` | 1 MiB | `DtbB` |
| mtd6 | `0x3500000` | 6 MiB | `KernelB` |
| mtd7 | `0x3b00000` | 40 MiB | `RootfsB` |
| mtd8 | `0x6300000` | 20 MiB | `Userdata` |
| mtd9 | `0x7700000` | 1 MiB | `mfginfo1` |
| mtd10 | `0x7800000` | 1 MiB | `mfginfo2` |
| mtd11 | `0x7900000` | 1 MiB | `uboot-env2` |
| mtd12 | `0x7a00000` | 2 MiB | `uboot2` |

## Driver Architecture

- **`ca_saturn_mvl88x3310.c` / `ca_saturn_mvl88x3310.h`**:
  - Cortina `PER_MDIO` Clause 45 indirect read/write (`0xb22240d8..0xb22240e8`) at 4 MHz MDIO clock.
  - Auto-detects Marvell 88X3310 at DT `cortina,phy-addr` (default 16) without affecting SFP+ sticks (`XS-010S-Q` etc.).
  - Deferred firmware load via `request_firmware("mvl_10gphy_fw.hdr")` on `eth0` open / link poll once rootfs is mounted (skips re-download if AppCode is already running in `1.C050`).
  - Configures C-unit MAC type `7` (USXGMII), RJ45 LEDs (`31.F020..F027`), and runs CA8271S XFI1 USXGMII software auto-negotiation (`4.F0A0`/`4.F0A6` + `XFI1` IDLE handshake + `XFI1_LINKSPDCTL` + `XGE1 + 0xa8` speed sync) whenever copper link comes up or changes speed.
- **DTS**: `saturn/nokia_xs-010x-q.dts`
- **Target Profile**: `CONFIG_TARGET_cortina_saturn_DEVICE_nokia_xs-010x-q=y` in `target/linux/cortina/image/Makefile`.

## Firmware Requirement (`mvl_10gphy_fw.hdr`)

Marvell's proprietary 88X3310 firmware blob is not redistributed in git. Extract `/lib/firmware/mvl_10gphy_fw.hdr` from the stock Nokia XS-010X-Q rootfs and place it into `files/lib/firmware/mvl_10gphy_fw.hdr` before building (or copy it to `/lib/firmware/mvl_10gphy_fw.hdr` on the device).

## First-Time Flashing (`saturn/saturn_upgrade.sh`)

`saturn/saturn_upgrade.sh` detects `Cortina Access Saturn SFU` (`/proc/device-tree/model`), requires a `nokia_xs-010x-q` sysupgrade image (`BOARD=nokia_xs-010x-q`), and embeds the compiled `saturn/nokia_xs-010x-q.dts` DTB for the standby slot. On stock Nokia XS-010X-Q firmware, if the standby `squashfs_ubi` is mounted on `/tmp/upg`, run `umount /tmp/upg` before running `saturn_upgrade.sh`.
