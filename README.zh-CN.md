# OpenWrt-Ponstick

[English](README.md) | [简体中文](README.zh-CN.md)

面向 **GPON**（Lantiq FALC ON）与 **XGS-PON / XG-PON**（MaxLinear PRX126 及 Cortina Access Saturn / Nokia XS-010S-Q）SFP / SFP+ 光猫棒的现代 OpenWrt 固件与 **主线 U-Boot 2026.10**。将模块插入路由器的 SFP/SFP+ 光口即可替代运营商光猫：对局端 OLT 完整呈现运营商光猫身份，并将 OLT 下发的各类业务（宽带、IPTV、语音、管理等）干净透明地交付至路由器。

本项目基于上游 OpenWrt 主线快照（Linux 6.18）与 [Peter-Pon](https://github.com/metal-stress/peter-pon-openwrt-falcon) 构建，重点扩展了 **MaxLinear PRX126** 与 **Nokia XS-010S-Q（Saturn）** 10G XGS-PON / XG-PON 完整支持、**主线 U-Boot 2026.10**（内置 DHCP + 免 TTL HTTP Web Failsafe + A/B 自动回滚）、**ME 332 `OMCI_IK` 密钥切换**、**TR-069**、**VoIP 语音**、**IPTV 组播转发（`msd_lite`）**、**N:1 VLAN**、**Intel X710 SFP+ 兼容模式** 以及完整的中文/英文 LuCI 界面本地化。

---

## 分支与支持硬件

本仓库维护三个跟踪上游 OpenWrt `main` 的活跃平台分支：

| 分支 | 芯片 / 目标平台 | PON 制式 | 支持模块 | 说明 |
|---|---|---|---|---|
| [`prx300`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/prx300) | MaxLinear PRX126 (`lantiq/prx300`) | XGS-PON / XG-PON (10G) | MaxLinear PRX126 SFP+ PON 光猫棒（WAS-110、X-ONU-SFPP、Potron 等） | 开源 MIPS 4Kec `bootcore`、SPI-NAND UBI 双 Bank（`Bank A`/`B`）、ZSTD EROFS、主线 U-Boot 2026.10 |
| [`saturn`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/saturn) | Cortina Access CA8271S (`cortina/saturn`) | XGS-PON / XG-PON / GPON / 10G-EPON | Nokia XS-010S-Q SFP+ 光猫棒 | 原生 Linux 6.18 PON/网卡/SFP 驱动、双槽 EROFS/SquashFS、主线 U-Boot 2026.10 二级引导（`mtd12`）、默认 HTTPS、Intel X710 兼容模式 |
| [`lantiq`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/lantiq) | Lantiq FALC ON (`lantiq/falcon`) | GPON (2.5G / 1.25G) | 华为 MA5671A、FS GPON-ONU-34-20BI、诺基亚 G-010S-P、诺基亚 G-010S-A*、合勤 PMG3000-D20B* | 16 KiB 内存页、microLZMA EROFS、16 MiB 模块支持双分区 |

<sub>* G-010S-A 与 PMG3000-D20B 首次刷入需通过串口转换分区布局。</sub>

---

## 预编译发布与文档

- **预编译测试版 Release（含 OpenWrt 固件 + 主线 U-Boot 2026.10 + 刷机脚本与指南）：**
  - PRX126（`prx300`）：[`beta-prx300`](https://github.com/wackejohn/OpenWrt-Ponstick/releases/tag/beta-prx300)
  - Nokia XS-010S-Q（`saturn`）：[`beta-saturn`](https://github.com/wackejohn/OpenWrt-Ponstick/releases/tag/beta-saturn)
  - Lantiq FALC ON（`lantiq`）：[`beta-lantiq`](https://github.com/wackejohn/OpenWrt-Ponstick/releases/tag/beta-lantiq)
- **Wiki 文档中心：**
  - [Wiki 首页](https://github.com/wackejohn/OpenWrt-Ponstick/wiki)
  - [刷机与升级指南](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/Flashing-and-Upgrade)
  - [主线 U-Boot 2026.10 与免 TTL 救砖](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/UBoot-2026-and-Web-Failsafe)
  - [VLAN 与 IPTV 配置指南](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/VLAN-Configuration-Guide) | [华为 XG(S)-PON OLT 接入与避坑指南](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/Huawei-XGPON-OLT-Guide) | [常见问题排查（FAQ）](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/Troubleshooting-FAQ)

---

## 核心特性

PON SFP/SFP+ 模块本质上是一台完整的光网络终端加嵌入式 Linux 主机。原厂固件通常停留在十年前的 Linux 3.10 / 4.9 内核，OpenWrt-Ponstick 将其全面升级为现代架构：

- **现代 OpenWrt 底座：** 基于上游 OpenWrt 主线（Linux 6.18、`apk` 包管理、`nftables` 防火墙、`procd` 服务管理、UCI 统一配置、默认启用 HTTPS 及 HTTP 自动跳转）。支持保留配置升级，双槽位 / 双 Bank 设计确保升级安全可回退。
- **驱动与硬件加速：**
  - **`prx300`（PRX126）：** 完整适配 Linux 6.18 与 `kmod-prx300-mpe` 硬件卸载，采用 SPI-NAND UBI 双 Bank（`Bank A` / `Bank B`）+ ZSTD 压缩 EROFS 根文件系统，并包含从源码构建的 **开源 MIPS 4Kec `bootcore`**（`target/linux/lantiq/prx300/bootcore`），自动打包进 `sysupgrade.bin` 与 `fullimage.img`。
  - **`saturn`（Nokia XS-010S-Q）：** 独立实现的原生 Linux 6.18 Cortina CA8271S PON / 以太网 / L3FE / SFP 驱动，支持 XGS-PON、XG-PON1、GPON 与 10G-EPON，6+40 MiB 双槽（EROFS 与 SquashFS）、可一键还原的 **Intel X710（`i40e`）SFP+ A0h 兼容模式**（`factory` / `10gbase_lr` / `intel_x710`）以及内核原生 ME 332 `OMCI_IK` 切换。
  - **`lantiq`（FALC ON）：** 将原厂 GPON、光模块及 SFP I2C/EEPROM 驱动移植并内置到 Linux 6.18，Linux 独占双 VPE、启用全部 6 个包处理器，并由自研引擎接管 SFP EEPROM。
- **主线 U-Boot 2026.10 与免 TTL Web Failsafe（`prx300` & `saturn`）：**
  - 原生双镜像 SPI-NAND 环境变量读写（PRX126 为 `mtd1`/`mtd2`，Saturn 为 `mtd1`/`mtd11`），与 OpenWrt `fw_printenv`/`fw_setenv` 100% 互通。
  - 支持 `upgrade_available` + `bootcount` / `bootlimit`（默认 3 次）自动 A/B 分区回滚保护。
  - 内置轻量 DHCP Server + 中英双语亮色卡片 HTTP Web Failsafe 界面（`prx-slot web && reboot` / `saturn-slot web && reboot`、上电 3 秒窗口或双槽均损坏自动兜底），支持刷入 `*-sysupgrade.bin`、`*-fullimage.img` 以及安全自更新 U-Boot（PRX126 自动保留本机前 62 KiB 原厂 SPL，Saturn 同步写入 `mtd12` 主备双副本）。
- **OMCI 守护进程与互通性（`omci-utils-ng`）：**
  - 内置多款运营商 ONT 配置文件库，并支持自定义与分享配置文件，完整模拟 Vendor ID、Equipment ID、硬件/软件版本、OMCC 版本、厂商产品码（ME 257）与 MIB 模板。
  - **多种认证方式与增强安全：** 支持序列号（SN）、PLOAM Password、CTC/华为 **LOID** 以及 **ME 332** 双向认证（完整支持华为 3 行 48 字节私有握手与 ITU-T G.9807.1 §C.15.5.2 / Figure C.15.8 `MSK → OMCI_IK` 密钥切换）。
  - **防局端推送固件：** 仅应答流程，绝不将 OLT 下发的固件写入闪存。
- **灵活的 VLAN 与组播交付：**
  - 支持按业务配置 VLAN 转换（`tvlan`）、去标签（Untagged）与 QinQ 交付。
  - **N:1 VLAN 模式：** 支持共享 VLAN MAC 学习，允许多个路由器侧 VLAN 映射到同一个 OLT VLAN。
  - **IPTV 组播转认证 VLAN（`mc_vlan`）：** 支持 `A[@P][:M]` 语法（如 `43@5:40`、`45:4000`、`u`、`x`），并内置 **`msd_lite`** 组播转 HTTP 转发服务。
  - **运营商业务支持：** 支持模块本地管理 VLAN DHCP 获取 IP、**TR-069（`tr069d`）** 远程管理客户端及 **VoIP 语音**（H.248 / SIP）独立策略路由。
- **Web 界面（LuCI Footstrap）：**
  - 提供 **简易 / 高级模式** 切换：日常配置简洁明了，高级模式按需展开全部专业页面。
  - 统一重构的 **ONU 配置** 页面，集成 *基础伪装*、*ONT 配置文件*、*MIB* 子标签页；配合可视化的 **连接状态** 业务车道图、**闪存** 双 Bank 检查与完整性校验、**SFP EEPROM** 备份还原与 X710 兼容切换、**光校准**、**引导程序** 与 **PON 日志**（默认脱敏隐私数据）。
  - 内置完整的 **简体中文（`zh-cn`）** 与 **英文** 界面。
- **统一命令行工具（`omng`）：** 一站式完成 OMCI 状态查看、连接助手诊断、闪存镜像校验（`omng slot_verify`）及脚本/Agent 调用（`omng agent`）。

---

## 编译指南

需要一台安装了标准 OpenWrt 编译依赖（`bc`、`build-essential`、`bzip2`、`git`、`python3`、`flex`、`bison`、`gawk`、`unzip`、`zstd` 等）的 Linux 主机，以及约 20 GB 可用磁盘空间。

### 1. 编译 MaxLinear PRX126（`prx300` 分支）

```sh
git clone -b prx300 https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-prx300
cd openwrt-prx300

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"

# 可选：构建主线 U-Boot 2026.10（输出 prx300/u-boot-prx300/out/u-boot-prx300.uimg）
prx300/u-boot-prx300/build.sh
```

编译产物位于 `bin/targets/lantiq/prx300/`：
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-sysupgrade.bin` — Web 界面 / CLI 升级包（含内核、ZSTD EROFS 根文件系统与开源 `bootcore`）
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-fullimage.img` — 完整闪存 / U-Boot 救砖镜像

### 2. 编译 Nokia XS-010S-Q（`saturn` 分支）

```sh
git clone -b saturn https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-saturn
cd openwrt-saturn

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"

# 可选：构建主线 U-Boot 2026.10 BL33（输出 saturn/u-boot-saturn/out/bl33/bl33.uimage）
saturn/u-boot-saturn/build.sh bl33
```

编译产物位于 `bin/targets/cortina/saturn-glibc/`：
- `openwrt-cortina-saturn-nokia_xs-010s-q-erofs-sysupgrade.bin` — 推荐日常使用的 EROFS 升级包
- `openwrt-cortina-saturn-nokia_xs-010s-q-squashfs-sysupgrade.bin` — SquashFS 升级包（供早期纯 SquashFS 版本迁移过渡）

### 3. 编译 Lantiq FALC ON（`lantiq` 分支）

```sh
git clone -b lantiq https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-lantiq
cd openwrt-lantiq

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"
```

编译产物位于 `bin/targets/lantiq/falcon/`：
- `openwrt-lantiq-falcon-lantiq_falcon-sfp-erofs-sysupgrade.bin` — 适用于所有受支持 FALC ON GPON 光猫棒的通用升级包

---

## 安装与升级

- **已运行 OpenWrt-Ponstick / Peter-Pon 的模块：** 在 LuCI 中打开 **系统 › 备份与更新** 直接上传 `*-erofs-sysupgrade.bin`，或通过 SSH 执行 `sysupgrade /tmp/<镜像>.bin`。默认自动保留配置（如需清空配置，请取消勾选「保留配置」或加上 `-n` 参数）。
- **从原厂 / 8311 固件首次刷入：** 刷机前请务必完整备份原厂闪存及光校准分区，使用对应 Release 附带的安全安装脚本（`prx126_upgrade.sh`、`saturn_upgrade.sh` 或 `falcon_upgrade.sh`）。
- **主线 U-Boot 2026.10 安装与免 TTL 救砖：** 在 Release 下载 `u-boot-prx300.uimg` + `install_uboot_prx126.sh` + `prx126_uboot_guide.txt`（PRX126）或 `bl33.uimage` + `install_uboot2.sh` + `FLASH_GUIDE.txt`（Nokia Saturn），详细图文步骤请参阅 [主线 U-Boot 2026.10 与免 TTL 救砖 Wiki](https://github.com/wackejohn/OpenWrt-Ponstick/wiki/UBoot-2026-and-Web-Failsafe)。

---

## 问题反馈

在 LuCI 中进入 **PON › PON 日志 › 下载诊断报告** 即可生成包含完整上下文的诊断压缩包。默认已对隐私信息（MAC/IP 地址、序列号、主机名、设备 ID 等）进行脱敏处理；提交到公开 Issue 前仍建议自行检查确认。

---

## 开源许可

各组件沿用其各自源码头与 `LICENSE` 文件中声明的许可证：

| 组件 | 许可证 |
|---|---|
| OpenWrt 基础系统、内核补丁、构建系统、PRX300 `bootcore`、`kmod-prx300-mpe`、Cortina Saturn 驱动、`omci-utils-ng` 守护进程与工具、`gpon-pon-watch`、`tr069d` | GPL-2.0-only / GPL-2.0+ |
| 主线 U-Boot 2026.10 平台移植（`prx300/u-boot-prx300`、`saturn/u-boot-saturn`） | GPL-2.0+ |
| FALC ON GPON 与光模块核心驱动（`gpon-onu-drv/src/src`、`gpon-optic-drv`） | GPL-2.0-only OR BSD-2-Clause（Lantiq 原厂双许可） |
| FALC ON 网络与 LED 驱动（`gpon-onu-drv/src/netdev`、`led-trigger`） | GPL-2.0-only |
| SFP I2C 驱动（`gpon-sfp-i2c-drv`，Peter-Pon 编写） | GPL-2.0-only OR BSD-2-Clause（驱动主体）；GPL-2.0-only（`src/engine/` 引擎） |
| `omci-utils-ng` 内嵌第三方库（`xz-embedded`、`zstddeclib`、`sha512crypt`） | 0BSD / BSD-3-Clause OR GPL-2.0-only / MIT |
| LuCI 页面（`luci-app-gpon`）、多语言翻译与 Footstrap 主题 | Apache-2.0 |
| 原厂二进制固件文件（`lantiq` 分支 `gpon-stack-firmware`） | Proprietary（原厂专有二进制，不适用上述开源许可） |

---

## 致谢

- **[Peter-Pon](https://github.com/metal-stress/peter-pon-openwrt-falcon)（metal-stress 及各位贡献者）** — 感谢其构建的现代 OpenWrt FALC ON 架构、Linux 6.18 驱动移植、`omci-utils-ng`（`omcid` / `omng`）、连接助手、ONT 配置文件框架及 Footstrap LuCI 界面，本项目在此基础上持续同步与扩展。
- **[OpenWrt 项目](https://openwrt.org/)** — 提供底层操作系统、构建体系与 LuCI Web 框架。
- **[Das U-Boot](https://docs.u-boot.org/)** — 为 PRX126 与 Nokia XS-010S-Q 提供主线 U-Boot 2026.10 引导底座。
- **[Anime4000](https://github.com/Anime4000)** — 早期对 Lantiq 与 Realtek GPON 光猫棒社区固件的开创性改进。
- **[hack-gpon.org](https://hack-gpon.org/)** 与 **恩山无线论坛（right.com.cn）** — 提供硬件资料、引脚定义、OMCI 抓包与社区实测支持。
- **社区贡献者与测试者** — 感谢 鲜牛奶、色铁、封印帝国、T-0、Carlitoxx、bfmatei 以及所有提供 ONT 配置文件、OMCI 抓包与真实 OLT 验证报告的网友。

---

## 支持项目

本项目的源码与固件完全免费开源。如果它帮你折腾好了光猫棒、省下了不少时间，欢迎点个 Star，或者随缘请作者喝杯咖啡（赞赏完全自愿，将用于购置测试光模块及日常适配维护）：

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/wackejohn)

<details>
<summary>☕ 微信赞赏（点击展开二维码）</summary>

<br>

<img src="docs/wechat-reward.jpg" alt="微信赞赏码" width="240" />

感谢支持！

</details>
