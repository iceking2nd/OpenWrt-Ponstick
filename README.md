# OpenWrt-Ponstick

[English](README.md) | [简体中文](README.zh-CN.md)

Modern OpenWrt firmware for **GPON** (Lantiq FALC ON) and **XGS-PON / XG-PON** (MaxLinear PRX126) SFP / SFP+ ONT stick modules. Plug the module into your router's SFP/SFP+ cage: to the operator's OLT it presents as the operator's own ONT, and every service the OLT provisions (Internet, IPTV, VoIP, Management) arrives cleanly at your router.

Built on upstream OpenWrt snapshot (Linux 6.18) and [Peter-Pon](https://github.com/metal-stress/peter-pon-openwrt-falcon), with full **PRX126 XGS-PON / XG-PON** support (including a clean-room open-source MIPS 4Kec `bootcore`), **TR-069**, **VoIP**, **IPTV (`msd_lite`)**, **N:1 VLAN**, and complete Simplified Chinese (`zh-cn`) & English LuCI localization.

---

## Branches & Supported Hardware

This repository maintains two active platform branches tracking upstream OpenWrt `main`:

| Branch | SoC / Target | PON Standard | Supported Modules | Notes |
|---|---|---|---|---|
| [`lantiq`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/lantiq) | Lantiq FALC ON (`lantiq/falcon`) | GPON (2.5G / 1.25G) | Huawei MA5671A, FS GPON-ONU-34-20BI, Nokia G-010S-P, Nokia G-010S-A*, Zyxel PMG3000-D20B* | 16 KiB pages, microLZMA EROFS, dual-slot flash on 16 MiB sticks |
| [`prx300`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/prx300) | MaxLinear PRX126 (`lantiq/prx300`) | XGS-PON / XG-PON (10G) | MaxLinear PRX126 SFP+ PON sticks | Open-source MIPS 4Kec `bootcore`, SPI-NAND UBI dual-bank (`Bank A`/`B`), ZSTD EROFS |

<sub>* G-010S-A and PMG3000-D20B require serial console conversion for first-time installation.</sub>

---

## What It Is

A PON SFP/SFP+ stick is a complete optical network terminal and an embedded Linux computer. Vendor firmwares are typically frozen on decade-old kernels (Linux 3.10 / 4.9). OpenWrt-Ponstick replaces them with a modern, maintainable stack:

- **Modern OpenWrt Base:** Upstream OpenWrt snapshot (Linux 6.18, `apk` package manager, `nftables` firewall, `procd` service management, UCI configuration). Upgrades preserve your settings, and dual-slot / dual-bank layouts give you a safe fallback.
- **Drivers & Hardware Offload:**
  - **`lantiq` (FALC ON):** Ported vendor GPON, optic, and SFP I2C/EEPROM drivers built into Linux 6.18 with both VPEs active for Linux, all six packet processors utilized, and a built-in SFP EEPROM engine.
  - **`prx300` (PRX126):** Linux 6.18 support with `kmod-prx300-mpe` hardware offload, SPI-NAND UBI dual-bank (`Bank A` / `Bank B`) with ZSTD-compressed EROFS rootfs, and a **clean-room open-source MIPS 4Kec `bootcore`** (`target/linux/lantiq/prx300/bootcore`) compiled from source and packaged directly into `sysupgrade.bin` and `fullimage.img`.
- **OMCI Daemon & Interoperability (`omci-utils-ng`):**
  - Built-in ONT profile library and shareable custom ONT profiles so the module matches the operator's ONT identity (Vendor ID, Equipment ID, Version, Software Image versions, OMCC version, MIB template).
  - **Authentication:** Serial Number, PLOAM Password, and CTC/Huawei **LOID** (with mutual exclusion between LOID and PLOAM password in the UI).
  - **OLT Firmware Protection:** Software images pushed by the OLT are never written to flash.
- **Flexible VLAN & Multicast Delivery:**
  - Per-service VLAN translation (`tvlan`), untagged delivery, and QinQ.
  - **N:1 VLAN Mode:** Shared VLAN MAC learning allowing multiple router-side VLANs to map to a single OLT VLAN.
  - **IPTV Multicast-to-Auth VLAN (`mc_vlan`):** Flexible `A[@P][:M]` syntax (e.g., `43@5:40`, `45:4000`, `u`, `x`) plus built-in **`msd_lite`** multicast-to-HTTP relay.
  - **Operator Services:** Local management VLAN DHCP client, **TR-069 (`tr069d`)** ACS management, and **VoIP** (H.248 / SIP) support.
- **Web Interface (LuCI Footstrap):**
  - **Simple / Expert mode** switch keeping daily settings clean while exposing advanced tools on demand.
  - Unified **ONU Configuration** with integrated **OLT Identity** sub-tabs (*Basic Spoofing*, *ONT Profile*, *MIB*), interactive **Connection** delivery-lane diagram, **Flash** dual-bank inspector & integrity verifier (supporting XZ, LZMA, and ZSTD EROFS), **Optic Calibration**, **Bootloader**, and **PON Logger** (personal data masked by default).
  - Full **English** and **Simplified Chinese (`zh-cn`)** translations built in.
- **CLI & Diagnostics (`omng`):** Single unified tool for OMCI state inspection, connection assistant diagnostics, flash verification (`omng slot_verify`), and script/agent integration (`omng agent`).

---

## Build

You need a Linux host with standard OpenWrt build dependencies (`build-essential`, `git`, `python3`, `flex`, `bison`, `gawk`, `unzip`, `zstd`, etc.) and ~20 GB of free disk space.

### 1. Build for MaxLinear PRX126 (`prx300` branch)

```sh
git clone -b prx300 https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-prx300
cd openwrt-prx300

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"
```

Build outputs in `bin/targets/lantiq/prx300/`:
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-sysupgrade.bin` — Web UI / CLI `sysupgrade` image (includes kernel, ZSTD EROFS rootfs, and open-source `bootcore`)
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-fullimage.img` — Full flash / U-Boot recovery image

### 2. Build for Lantiq FALC ON (`lantiq` branch)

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
- **PRX126 dual-bank safety:** `sysupgrade` writes to the inactive UBI bank and updates the boot bank pointer (and `bootcore` volume) atomically; you can inspect or verify both banks anytime in **XG-PON / XGS-PON › Flash** or via `omng slot_verify --slot 0` / `--slot 1`.
- **First-time flashing from vendor firmware:** Back up your original flash and calibration partitions first. On FALC ON sticks, you can inspect and manage slots from the **Flash** page once booted.

---

## Reporting Issues

In LuCI, open **PON › PON Logger › Download report** to generate a diagnostic archive. Personal data (MAC/IP addresses, serial numbers, hostnames, equipment IDs) is masked by default. Please review the generated archive before attaching it to a public GitHub issue.

---

## Licenses

Each component retains its original license as stated in its source headers and `LICENSE` files:

| Component | License |
|---|---|
| OpenWrt base, kernel patches, build system, PRX300 `bootcore`, `kmod-prx300-mpe`, `omci-utils-ng` daemon & tools, `gpon-pon-watch`, `tr069d` | GPL-2.0-only |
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
- **[Anime4000](https://github.com/Anime4000)** — for pioneering community improvements to Lantiq and Realtek GPON SFP stick firmwares.
- **[hack-gpon.org](https://hack-gpon.org/)** & **Right.com.cn (恩山无线论坛)** — for hardware documentation, pinouts, OMCI captures, and community testing.
- **Community contributors & testers** — 鲜牛奶 (Fresh Milk), 色铁, 封印帝国, T-0, Carlitoxx, and all users who contributed ONT profiles, OMCI logs, and real-OLT verification reports.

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
