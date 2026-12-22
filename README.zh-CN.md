# OpenWrt-Ponstick

[English](README.md) | [简体中文](README.zh-CN.md)

面向 **GPON**（Lantiq FALC ON）与 **XGS-PON / XG-PON**（MaxLinear PRX126）SFP / SFP+ 光猫棒的现代 OpenWrt 固件。将模块插入路由器的 SFP/SFP+ 光口即可替代运营商光猫：对局端 OLT 完整呈现运营商光猫身份，并将 OLT 下发的各类业务（宽带、IPTV、语音、管理等）干净透明地交付至路由器。

本项目基于上游 OpenWrt 主线快照（Linux 6.18）与 [Peter-Pon](https://github.com/metal-stress/peter-pon-openwrt-falcon) 构建，重点扩展了 **MaxLinear PRX126 XGS-PON / XG-PON** 完整支持（含从零编写的开源 MIPS 4Kec `bootcore`）、**TR-069**、**VoIP 语音**、**IPTV 组播转发（`msd_lite`）**、**N:1 VLAN** 以及完整的中文/英文 LuCI 界面本地化。

---

## 分支与支持硬件

本仓库维护两个跟踪上游 OpenWrt `main` 的活跃平台分支：

| 分支 | 芯片 / 目标平台 | PON 制式 | 支持模块 | 说明 |
|---|---|---|---|---|
| [`lantiq`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/lantiq) | Lantiq FALC ON (`lantiq/falcon`) | GPON (2.5G / 1.25G) | 华为 MA5671A、FS GPON-ONU-34-20BI、诺基亚 G-010S-P、诺基亚 G-010S-A*、合勤 PMG3000-D20B* | 16 KiB 内存页、microLZMA EROFS、16 MiB 模块支持双分区 |
| [`prx300`](https://github.com/wackejohn/OpenWrt-Ponstick/tree/prx300) | MaxLinear PRX126 (`lantiq/prx300`) | XGS-PON / XG-PON (10G) | MaxLinear PRX126 SFP+ PON 光猫棒 | 开源 MIPS 4Kec `bootcore`、SPI-NAND UBI 双 Bank（`Bank A`/`B`）、ZSTD EROFS |

<sub>* G-010S-A 与 PMG3000-D20B 首次刷入需通过串口转换分区布局。</sub>

---

## 核心特性

PON SFP/SFP+ 模块本质上是一台完整的光网络终端加嵌入式 Linux 主机。原厂固件通常停留在十年前的 Linux 3.10 / 4.9 内核，OpenWrt-Ponstick 将其全面升级为现代架构：

- **现代 OpenWrt 底座：** 基于上游 OpenWrt 主线（Linux 6.18、`apk` 包管理、`nftables` 防火墙、`procd` 服务管理、UCI 统一配置）。支持保留配置升级，双槽位 / 双 Bank 设计确保升级安全可回退。
- **驱动与硬件加速：**
  - **`lantiq`（FALC ON）：** 将原厂 GPON、光模块及 SFP I2C/EEPROM 驱动移植并内置到 Linux 6.18，Linux 独占双 VPE、启用全部 6 个包处理器，并由自研引擎接管 SFP EEPROM。
  - **`prx300`（PRX126）：** 完整适配 Linux 6.18 与 `kmod-prx300-mpe` 硬件卸载，采用 SPI-NAND UBI 双 Bank（`Bank A` / `Bank B`）+ ZSTD 压缩 EROFS 根文件系统，并包含从源码构建的 **开源 MIPS 4Kec `bootcore`**（`target/linux/lantiq/prx300/bootcore`），自动打包进 `sysupgrade.bin` 与 `fullimage.img`。
- **OMCI 守护进程与互通性（`omci-utils-ng`）：**
  - 内置多款运营商 ONT 配置文件库，并支持自定义与分享配置文件，完整模拟 Vendor ID、Equipment ID、硬件/软件版本、OMCC 版本与 MIB 模板。
  - **多种认证方式：** 支持序列号（SN）、PLOAM Password 与 CTC/华为 **LOID** 认证（Web 界面自动处理 LOID 与 PLOAM 密码互斥）。
  - **防局端推送固件：** 仅应答流程，绝不将 OLT 下发的固件写入闪存。
- **灵活的 VLAN 与组播交付：**
  - 支持按业务配置 VLAN 转换（`tvlan`）、去标签（Untagged）与 QinQ 交付。
  - **N:1 VLAN 模式：** 支持共享 VLAN MAC 学习，允许多个路由器侧 VLAN 映射到同一个 OLT VLAN。
  - **IPTV 组播转认证 VLAN（`mc_vlan`）：** 支持 `A[@P][:M]` 语法（如 `43@5:40`、`45:4000`、`u`、`x`），并内置 **`msd_lite`** 组播转 HTTP 转发服务。
  - **运营商业务支持：** 支持模块本地管理 VLAN DHCP 获取 IP、**TR-069（`tr069d`）** 远程管理客户端及 **VoIP 语音**（H.248 / SIP）。
- **Web 界面（LuCI Footstrap）：**
  - 提供 **简易 / 高级模式** 切换：日常配置简洁明了，高级模式按需展开全部专业页面。
  - 统一重构的 **ONU 配置** 页面，在「OLT 看到的内容」下集成 *基础伪装*、*ONT 配置文件*、*MIB* 子标签页；配合可视化的 **连接状态** 业务车道图、**闪存** 双 Bank 检查与完整性校验（支持 XZ、LZMA、ZSTD EROFS）、**光校准**、**引导程序** 与 **PON 日志**（默认脱敏隐私数据）。
  - 内置完整的 **简体中文（`zh-cn`）** 与 **英文** 界面。
- **统一命令行工具（`omng`）：** 一站式完成 OMCI 状态查看、连接助手诊断、闪存镜像校验（`omng slot_verify`）及脚本/Agent 调用（`omng agent`）。

---

## 编译指南

需要一台安装了标准 OpenWrt 编译依赖（`build-essential`、`git`、`python3`、`flex`、`bison`、`gawk`、`unzip`、`zstd` 等）的 Linux 主机，以及约 20 GB 可用磁盘空间。

### 1. 编译 MaxLinear PRX126（`prx300` 分支）

```sh
git clone -b prx300 https://github.com/wackejohn/OpenWrt-Ponstick.git openwrt-prx300
cd openwrt-prx300

./scripts/feeds update -a
./scripts/feeds install -a

cp config.seed .config
make defconfig
make -j"$(nproc)"
```

编译产物位于 `bin/targets/lantiq/prx300/`：
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-sysupgrade.bin` — Web 界面 / CLI 升级包（含内核、ZSTD EROFS 根文件系统与开源 `bootcore`）
- `openwrt-lantiq-prx300-maxlinear_prx126-sfp-pon-erofs-fullimage.img` — 完整闪存 / U-Boot 救砖镜像

### 2. 编译 Lantiq FALC ON（`lantiq` 分支）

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
- **PRX126 双 Bank 保护：** `sysupgrade` 会将新固件写入非活动 UBI Bank 并原子切换启动槽位（同步更新 `bootcore` 卷）；可随时在 **XG-PON / XGS-PON › 闪存** 页面或通过 `omng slot_verify --slot 0` / `--slot 1` 校验两个 Bank 的完整性。
- **从原厂固件首次刷入：** 刷机前请务必完整备份原厂闪存及光校准分区。FALC ON 模块刷入后可通过 **闪存** 页面管理双分区与回退。

---

## 问题反馈

在 LuCI 中进入 **PON › PON 日志 › 下载诊断报告** 即可生成包含完整上下文的诊断压缩包。默认已对隐私信息（MAC/IP 地址、序列号、主机名、设备 ID 等）进行脱敏处理；提交到公开 Issue 前仍建议自行检查确认。

---

## 开源许可

各组件沿用其各自源码头与 `LICENSE` 文件中声明的许可证：

| 组件 | 许可证 |
|---|---|
| OpenWrt 基础系统、内核补丁、构建系统、PRX300 `bootcore`、`kmod-prx300-mpe`、`omci-utils-ng` 守护进程与工具、`gpon-pon-watch`、`tr069d` | GPL-2.0-only |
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
- **[Anime4000](https://github.com/Anime4000)** — 早期对 Lantiq 与 Realtek GPON 光猫棒社区固件的开创性改进。
- **[hack-gpon.org](https://hack-gpon.org/)** 与 **恩山无线论坛（right.com.cn）** — 提供硬件资料、引脚定义、OMCI 抓包与社区实测支持。
- **社区贡献者与测试者** — 感谢 鲜牛奶、色铁、封印帝国、T-0、Carlitoxx 以及所有提供 ONT 配置文件、OMCI 抓包与真实 OLT 验证报告的网友。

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
