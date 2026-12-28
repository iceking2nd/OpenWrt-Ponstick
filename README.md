# OpenWrt-Ponstick

[English](README.md) | [简体中文](README.zh-CN.md)

Modern OpenWrt firmware & **mainline U-Boot 2026.10** for **GPON** (Lantiq FALC ON) and **XGS-PON / XG-PON** (MaxLinear PRX126 & Cortina Access Saturn / Nokia XS-010S-Q) SFP / SFP+ ONT stick modules. Plug the module into your router's SFP/SFP+ cage: to the operator's OLT it presents as the operator's own ONT, and every service the OLT provisions (Internet, IPTV, VoIP, Management) arrives cleanly at your router.

Built on upstream OpenWrt snapshot (Linux 6.18) and [Peter-Pon](https://github.com/metal-stress/peter-pon-openwrt-falcon), with full **PRX126** and **Nokia XS-010S-Q (Saturn)** 10G XGS-PON / XG-PON support, **mainline U-Boot 2026.10** with UART-free DHCP + HTTP Web Failsafe and A/B bootcount rollback, **ME 332 `OMCI_IK` transition**, **TR-069**, **VoIP**, **IPTV (`msd_lite`)**, **N:1 VLAN**, **Intel X710 SFP+ compatibility**, and complete Simplified Chinese (`zh-cn`) & English LuCI localization.

---

## Branches & Supported Hardware

This repository maintains three active platform branches tracking upstream OpenWrt `main`:

| Branch | SoC / Target | PON Standard | Supported Modules | Notes |
|---|---|---|---|---|
| [`prx300`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/prx300) | MaxLinear PRX126 (`lantiq/prx300`) | XGS-PON / XG-PON (10G) | MaxLinear PRX126 SFP+ PON sticks (WAS-110, X-ONU-SFPP, Potron, etc.) | Open-source MIPS 4Kec `bootcore`, SPI-NAND UBI dual-bank (`Bank A`/`B`), ZSTD EROFS, mainline U-Boot 2026.10 |
| [`saturn`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/saturn) | Cortina Access CA8271S (`cortina/saturn`) | XGS-PON / XG-PON / GPON / 10G-EPON | Nokia XS-010S-Q SFP+ PON stick | Native Linux 6.18 PON/Ethernet/SFP driver, dual-slot EROFS/SquashFS, mainline U-Boot 2026.10 BL33 (`mtd12`), default HTTPS, Intel X710 SFP+ compat mode |
| [`lantiq`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/lantiq) | Lantiq FALC ON (`lantiq/falcon`) | GPON (2.5G / 1.25G) | Huawei MA5671A, FS GPON-ONU-34-20BI, Nokia G-010S-P, Nokia G-010S-A*, Zyxel PMG3000-D20B* | 16 KiB pages, microLZMA EROFS, dual-slot flash on 16 MiB sticks |

<sub>* G-010S-A and PMG3000-D20B require serial console conversion for first-time installation.</sub>

---

## Releases & Documentation

- **Pre-built Beta Releases (Firmware + Mainline U-Boot 2026.10 + Flash Scripts):**
  - PRX126 (`prx300`): [`beta-prx300`](https://github.com/wackejohn/OpenWrt-Ponstick/releases/tag/beta-prx300)
  - Nokia XS-010S-Q (`saturn`): [`beta-saturn`](https://github.com/wackejohn/OpenWrt-Ponstick/releases/tag/beta-saturn)
  - Lantiq FALC ON (`lantiq`): [`beta-lantiq`](https://github.com/wackejohn/OpenWrt-Ponstick/releases/tag/beta-lantiq)
- **Wiki Documentation:**
  - [Wiki Home](https://github.com/wackejohn/OpenWrt-Ponstick/wiki)
  - [Flashing & Upgrade Guide (刷机与升级指南)](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/Flashing-and-Upgrade)
  - [Mainline U-Boot 2026.10 & Web Failsafe (主线 U-Boot 2026.10 与免 TTL 救砖)](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/UBoot-2026-and-Web-Failsafe)
  - [VLAN & IPTV Guide](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/VLAN-Configuration-Guide) | [Huawei XG(S)-PON OLT Guide](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/Huawei-XGPON-OLT-Guide) | [Troubleshooting FAQ](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/Troubleshooting-FAQ)

---

## What It Is

A PON SFP/SFP+ stick is a complete optical network terminal and an embedded Linux computer. Vendor firmwares are typically frozen on decade-old kernels (Linux 3.10 / 4.9). OpenWrt-Ponstick replaces them with a modern, maintainable stack:

- **Modern OpenWrt Base:** Upstream OpenWrt snapshot (Linux 6.18, `apk` package manager, `nftables` firewall, `procd` service management, UCI configuration, HTTPS by default with P-256 certificate and HTTP-to-HTTPS redirect). Upgrades preserve your settings, and dual-slot / dual-bank layouts give you a safe fallback.
- **Drivers & Hardware Offload:**
  - **`prx300` (PRX126):** Linux 6.18 support with `kmod-prx300-mpe` hardware offload, SPI-NAND UBI dual-bank (`Bank A` / `Bank B`) with ZSTD-compressed EROFS rootfs, and a **clean-room open-source MIPS 4Kec `bootcore`** (`target/linux/lantiq/prx300/bootcore`) compiled from source and packaged directly into `sysupgrade.bin` and `fullimage.img`.
  - **`saturn` (Nokia XS-010S-Q):** Clean-room native Linux 6.18 Cortina CA8271S PON/Ethernet/L3FE/SFP driver supporting XGS-PON, XG-PON1, GPON, and 10G-EPON, dual-slot 6+40 MiB flash (EROFS & SquashFS), reversible **Intel X710 (`i40e`) SFP+ A0h compatibility mode** (`factory` / `10gbase_lr` / `intel_x710`), and native kernel ME 332 `OMCI_IK` transition.
  - **`lantiq` (FALC ON):** Ported vendor GPON, optic, and SFP I2C/EEPROM drivers built into Linux 6.18 with both VPEs active for Linux, all six packet processors utilized, and a built-in SFP EEPROM engine.
- **Mainline U-Boot 2026.10 & UART-Free Web Failsafe (`prx300` & `saturn`):**
  - Native redundant SPI-NAND environment (`mtd1`/`mtd2` on PRX126, `mtd1`/`mtd11` on Saturn), 100% compatible with Linux `fw_printenv`/`fw_setenv`.
  - Automatic A/B bootcount rollback (`upgrade_available` + `bootcount`/`bootlimit=3`).
  - Built-in DHCP server + bilingual (CN/EN) HTTP Web Failsafe UI (`prx-slot web && reboot` / `saturn-slot web && reboot`, 3 s power-on window, or automatic dual-bank failure fallback) supporting `*-sysupgrade.bin`, `*-fullimage.img`, and safe U-Boot self-updates (preserving PRX126's 62 KiB board SPL in `mtd0`, or updating Saturn's dual-copy `mtd12` `bl33.uimage`).
- **OMCI Daemon & Interoperability (`omci-utils-ng`):**
  - Built-in ONT profile library and shareable custom ONT profiles so the module matches the operator's ONT identity (Vendor ID, Equipment ID, Version, Software Image versions, OMCC version, `vendor_product_code`, MIB template).
  - **Authentication & Enhanced Security:** Serial Number, PLOAM Password, CTC/Huawei **LOID**, and **ME 332** mutual authentication (including Huawei 3-row 48-byte private handshake and ITU-T G.9807.1 §C.15.5.2 / Figure C.15.8 `MSK -> OMCI_IK` transition).
  - **OLT Firmware Protection:** Software images pushed by the OLT are never written to flash.
- **Flexible VLAN & Multicast Delivery:**
  - Per-service VLAN translation (`tvlan`), untagged delivery, and QinQ.
  - **N:1 VLAN Mode:** Shared VLAN MAC learning allowing multiple router-side VLANs to map to a single OLT VLAN.
  - **IPTV Multicast-to-Auth VLAN (`mc_vlan`):** Flexible `A[@P][:M]` syntax (e.g., `43@5:40`, `45:4000`, `u`, `x`) plus built-in **`msd_lite`** multicast-to-HTTP relay.
  - **Operator Services:** Local management VLAN DHCP client, **TR-069 (`tr069d`)** ACS management, and **VoIP** (H.248 / SIP) support with dedicated routing tables.
- **Web Interface (LuCI Footstrap):**
  - **Simple / Expert mode** switch keeping daily settings clean while exposing advanced tools on demand.
  - Unified **ONU Configuration** with integrated **OLT Identity** sub-tabs (*Basic Spoofing*, *ONT Profile*, *MIB*), interactive **Connection** delivery-lane diagram, **Flash** dual-bank inspector & integrity verifier, **SFP EEPROM** backup/restore & X710 compat selector, **Optic Calibration**, **Bootloader**, and **PON Logger** (personal data masked by default).
  - Full **English** and **Simplified Chinese (`zh-cn`)** translations built in.
- **CLI & Diagnostics (`omng`):** Single unified tool for OMCI state inspection, connection assistant diagnostics, flash verification (`omng slot_verify`), and script/agent integration (`omng agent`).

---

## Build

You need a Linux host with standard OpenWrt build dependencies (`bc`, `build-essential`, `bzip2`, `git`, `python3`, `flex`, `bison`, `gawk`, `unzip`, `zstd`, etc.) and ~20 GB of free disk space.

### 1. Build for MaxLinear PRX126 (`prx300` branch)

```sh
git clone -b prx300 https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-prx300
cd openwrt-prx300

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"

# Optional: build mainline U-Boot 2026.10 (outputs prx300/u-boot-prx300/out/u-boot-prx300.uimg)
prx300/u-boot-prx300/build.sh
```

Build outputs in `bin/targets/lantiq/prx300/`:
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-sysupgrade.bin` — Web UI / CLI `sysupgrade` image (includes kernel, ZSTD EROFS rootfs, and open-source `bootcore`)
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-fullimage.img` — Full flash / U-Boot recovery image

### 2. Build for Nokia XS-010S-Q (`saturn` branch)

```sh
git clone -b saturn https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-saturn
cd openwrt-saturn

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"

# Optional: build mainline U-Boot 2026.10 BL33 (outputs saturn/u-boot-saturn/out/bl33/bl33.uimage)
saturn/u-boot-saturn/build.sh bl33
```

Build outputs in `bin/targets/cortina/saturn-glibc/`:
- `openwrt-cortina-saturn-nokia_xs-010s-q-erofs-sysupgrade.bin` — Recommended EROFS `sysupgrade` image
- `openwrt-cortina-saturn-nokia_xs-010s-q-squashfs-sysupgrade.bin` — SquashFS `sysupgrade` image (for legacy SquashFS migration)

### 3. Build for Lantiq FALC ON (`lantiq` branch)

```sh
git clone -b lantiq https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-lantiq
cd openwrt-lantiq

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"
```

Build output in `bin/targets/lantiq/falcon/`:
- `openwrt-lantiq-falcon-lantiq_falcon-sfp-erofs-sysupgrade.bin` — Universal `sysupgrade` image for supported FALC ON GPON sticks

---

## Install & Upgrade

- **Existing OpenWrt-Ponstick / Peter-Pon installs:** Upload the `*-erofs-sysupgrade.bin` image via **System › Backup / Flash Firmware** in LuCI, or run `sysupgrade /tmp/<image>.bin` over SSH. Settings are preserved automatically (unless you untick *Keep settings* or pass `-n`).
- **First-time flashing from stock / 8311 firmware:** Back up your original flash and calibration partitions first, then use the platform installer script bundled in each Release (`prx126_upgrade.sh`, `saturn_upgrade.sh`, or `falcon_upgrade.sh`).
- **Mainline U-Boot 2026.10 (PRX126 & Nokia XS-010S-Q):** Download `u-boot-prx300.uimg` + `install_uboot_prx126.sh` + `prx126_uboot_guide.txt` (PRX126) or `bl33.uimage` + `install_uboot2.sh` + `FLASH_GUIDE.txt` (Saturn) from Releases, or see the [U-Boot 2026.10 & Web Failsafe Wiki](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/UBoot-2026-and-Web-Failsafe).

---

## Reporting Issues

In LuCI, open **PON › PON Logger › Download report** to generate a diagnostic archive. Personal data (MAC/IP addresses, serial numbers, hostnames, equipment IDs) is masked by default. Please review the generated archive before attaching it to a public GitHub issue.

---

## Licenses

Each component retains its original license as stated in its source headers and `LICENSE` files:

| Component | License |
|---|---|
| OpenWrt base, kernel patches, build system, PRX300 `bootcore`, `kmod-prx300-mpe`, Cortina Saturn drivers, `omci-utils-ng` daemon & tools, `gpon-pon-watch`, `tr069d` | GPL-2.0-only / GPL-2.0+ |
| Mainline U-Boot 2026.10 board ports (`prx300/u-boot-prx300`, `saturn/u-boot-saturn`) | GPL-2.0+ |
| FALC ON GPON & optic core drivers (`gpon-onu-drv/src/src`, `gpon-optic-drv`) | GPL-2.0-only OR BSD-2-Clause (dual-licensed as published by Lantiq) |
| FALC ON network & LED drivers (`gpon-onu-drv/src/netdev`, `led-trigger`) | GPL-2.0-only |
| SFP I2C driver (`gpon-sfp-i2c-drv`, Peter-Pon) | GPL-2.0-only OR BSD-2-Clause (driver); GPL-2.0-only (`src/engine/`) |
| Embedded libraries in `omci-utils-ng` (`xz-embedded`, `zstddeclib`, `sha512crypt`) | 0BSD / BSD-3-Clause OR GPL-2.0-only / MIT |
| LuCI pages (`luci-app-gpon`), translations, and Footstrap theme | Apache-2.0 |
| Vendor binary firmware blobs (`gpon-stack-firmware` on `lantiq` branch) | Proprietary (original vendor binaries; not covered by open-source licenses above) |

---

## Credits

- **[Peter-Pon](https://github.com/metal-stress/peter-pon-openwrt-falcon) (metal-stress & contributors)** — for the modern OpenWrt FALC ON architecture, Linux 6.18 driver ports, `omci-utils-ng` (`omcid` / `omng`), connection assistant, ONT profile framework, and Footstrap LuCI UI that this project builds upon and syncs with.
- **[The OpenWrt Project](https://openwrt.org/)** — the operating system, build system, and LuCI web interface.
- **[Das U-Boot](https://docs.u-boot.org/)** — mainline U-Boot 2026.10 bootloader base for PRX126 and Nokia XS-010S-Q.
- **[Anime4000](https://github.com/Anime4000)** — for pioneering community improvements to Lantiq and Realtek GPON SFP stick firmwares.
- **[hack-gpon.org](https://hack-gpon.org/)** & **Right.com.cn (恩山无线论坛)** — for hardware documentation, pinouts, OMCI captures, and community testing.
- **Community contributors & testers** — 鲜牛奶 (Fresh Milk), 色铁, 封印帝国, T-0, Carlitoxx, bfmatei, and all users who contributed ONT profiles, OMCI logs, and real-OLT verification reports.

---

## Support

All firmware builds and source code in this repository are completely free and open-source. If this project helped you get your PON stick up and running, feel free to leave a Star or buy the maintainer a coffee (100% voluntary — contributions go toward test SFP/SFP+ modules and ongoing maintenance):

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/wackejohn)

<details>
<summary>☕ WeChat Reward / 微信赞赏 (Click to expand)</summary>

<br>

<img src="docs/wechat-reward.jpg" alt="WeChat Reward QR Code" width="240" />

Thank you for your support!

</details>
