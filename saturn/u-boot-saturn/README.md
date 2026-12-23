# Saturn U-Boot RAM 双槽启动与网络救援版

见 [NAND 第二阶段 BL33 的离线分析与构建](BL33.md)。两种入口和产物不可混用。

面向 Nokia XS-010S-Q / CA8271S，基于 U-Boot 2024.01。必须由已经初始化
DDR 和 UART 的原厂引导器调用。已验证串口 RAM 启动，不具备冷启动封装。禁止把
u-boot.bin 作为 mtd0、NAND、sysupgrade 或 Linux 内核镜像刷入。

## 现版 RAM 镜像与实机记录

`CONFIG_TFTP_PORT=y` 允许用临时环境变量 tftpdstp 指定服务器 UDP 端口，省略即使用 69。本次成功传输使用默认端口。YMODEM 传送本目录 out/u-boot.bin，入口 0xa3100000，长度 185368 字节（0x2d418）。原厂控制台执行 `loady a3100000`，发送结束后核对 `crc32 a3100000 2d418` 为 d7eeead0，再执行 `go a3100000`。仅适用于下文列出的现版 SHA-256。

### XFI1 和 TFTP

在 Saturn-RAM> 临时配置管理地址、掩码、网关和跨网段服务器地址。测试文件为当前 EROFS 配套的 kernel-uImage.bin，服务端临时文件名含 CRC。使用其他文件须重新计算校验值。

```sh
setenv ipaddr 192.168.11.33
setenv netmask 255.255.255.0
setenv gatewayip 192.168.11.1
setenv serverip 192.168.1.2
setenv xfi_speed 10000
ping 192.168.1.2
xfi
rescue saturn-7e8d00fe.bin 7e8d00fe
ping 192.168.11.1
rescue saturn-7e8d00fe.bin 7e8d00fe
nistat
```

- 复位修正前，XFI1 Port 6 为 10GBASE-R，status=0000100d，link=up。两端 ping 均收到回应。两次下载至 0xa1000000 均报告 RAM verified，2323657 字节，CRC32 7e8d00fe。板端显示 753.9 和 749 KiB/s，计时器频率未实测，不能据此推算链路吞吐。最终 NI tx=3178 rx=3294 dropped=0 failed=0。
- 首轮网络测试后 back 成功返回原厂提示符。未重启就重新上传运行另一份 RAM 镜像时，XFI 链路为 up，ARP 却超时。经 OpenWrt 正常重启并重新加载后，以上两次传输均成功。旧版联网后直接引导 B 也出现 eth0 收包停在 1 帧、ARP 超时的现象。
- 保留原厂启动器及持久选槽。使用 slotboot 直接读板载内核、DTB 和根分区，TFTP 仅验证下载。A 槽从 mtdblock4（31:4）挂载 SquashFS，内核 6.18.68，串口及 ubus system board 可用，共享 ubi0:rootfs_data 挂载为可写 UBIFS。

### 联网后交接 Linux

现版仅在初始化过 NI 时，先关闭 DMA，再对 GLB_BLK_RST 的网络位 0x0401002f 置位 1 ms，恢复原值并等待 1 ms。避免 Linux 使用上一个收包池遗留的队列状态。模拟测试检查复位前 DMA 已关闭、无关位保持不变和未联网时跳过复位。

实机从原厂加载现版后 ping 服务器、下载同一内核一次，CRC32 一致，NI tx=1590 rx=1674 dropped=0 failed=0。直接执行 slotboot B，87.3 秒进入 Linux，113.3 秒到控制台。eth0 收包从 41 增至 203，板端 ping 网关 2/2，本机 ping 板端 10/10，SSH 登录成功。修正后的 back 再 go 连续重入仅做了离线返回路径测试，仍待实机复测。

### 双槽实机排查

- A 槽两次从 NAND 引导到用户态。第二次从发出 slotboot A 到跳转内核约 87 秒。RAM 版在 KSEG1 执行，Checking Linux image 阶段较长，等待期间不要误判为死机。
- 旧 B 经 slotboot B 约 87 秒进入 0x805d89c0，内核识别 EROFS 31:7，共享卷挂载成功，但停在 procd 的 ubus 阶段。回读 mtd7 并解包确认 /sbin 为 0700，/sbin/ubusd 为 0755。
- 临时返回 A 后先备份 B。修正版 EROFS 升级包 SHA-256 为 ed3e0e1de25477739d7e3fc733b4164cb994ee275051beef62302e1b894b1dfe。原 mtd6 前 2359296 字节与包内 kernelB 逐字节一致，故没有重写内核。仅在 mtd7 写入修正版 root，回读 99 个 128 KiB 块，SHA-256 与源文件相同，为 ddf5366a42f1dd9dbd8ccf517e0f0b53574f30266cc6d91b6c47c30bfa5f91e4。
- 修复后 B 进入 OpenWrt r39889+31-3e2f8801cf，/rom 为 EROFS，/overlay 为共享 UBIFS，/rom/sbin 为 0755，ubusd 和 netifd 均运行。写入前后 mtd0 至 mtd6 和 mtd11 保持一致。重新启动 B 后再次核对了 mtd0、mtd1 和 mtd11 的 SHA-256。没有保存环境或修改默认槽。

## 早期串口实测（旧镜像，仅供对照）

原厂 U-Boot 2015.04（Jul 24 2020，Saturn-ASIC），串口 115200 8N1。本次只用 RAM，未执行 saveenv、擦写 NAND 或启动 Linux。原厂 bdinfo 报告的 memsize 为零，不能用它判断实际容量。

1. 在原厂 SATURN# 执行 `loady a3100000`，用 YMODEM 发送旧镜像（SHA-256 前缀 9826c34a）。接收长度为 0x2d360（185184 字节）。
2. 原厂执行 `crc32 a3100000 2d360` 得到 91ed098c。长度和 CRC 只适用于这次构建。仅当板端与本地镜像一致时才执行 `go a3100000`。
3. 进入 Saturn-RAM> 后，version 显示 U-Boot 2024.01。bdinfo 显示工作区 0xa3000000、大小 4 MiB、重定位 0xa3390000。4 MiB 是测试预留区。nistat 全零，未初始化网络时 xfi 显示 10GBASE-R link=down，未测试实际收发。
4. nandinfo 识别 MX35LF1GE4AB 128 MiB，2048+64，ECC on。两份环境一致，下一槽 B。本次读取环境页的纠错计数为 0，未扫描全片。
5. back 返回原厂 SATURN#，rc=0，原厂 version 可用。保存的 SP 为 0x86f92ce0，RA 为 0x87fb9770。CRC 复核不变，直接再次 go 成功，nandinfo 结果一致。

## 构建和验证

默认使用 OpenWrt 的 dl 和 staging_dir，也可通过 UBOOT_TARBALL 与
CROSS_COMPILE 指定绝对路径。源码在临时目录打补丁。测试需要 Python
和 Unicorn，模拟器不访问物理串口或网卡。

```sh
cd saturn/u-boot-saturn
./build.sh
python3 make_rescue.py
(cd out && sha256sum -c SHA256SUMS)
python3 -m venv /tmp/saturn-emu
/tmp/saturn-emu/bin/pip install unicorn
py=/tmp/saturn-emu/bin/python
"$py" test.py out/u-boot.bin
"$py" test-net.py out/u-boot.bin
"$py" test-net.py out/u-boot.bin file ../../bin/targets/cortina/saturn-glibc/*erofs-kernel-uImage.bin
"$py" test-net.py out/u-boot.bin overflow
"$py" test-boot.py
```

两次干净构建均为 185368 字节，SHA-256 为
`0b695dbe473fdc31649937cfe53094c0793e45ce341643c2fe0735c7f5718c5c`。
测试执行完整 MIPS 二进制，在外部模拟 UART、CP0 Count、寄存器、
DMA 和以太网对端。模拟时钟不反映实机吞吐或 SerDes 锁相时间。

- 依次启动 XFI0 共享 PLL 和 XFI1 数据通道。10G、2.5G、1G 模拟模式均跑通。
  初始化及表来自本仓库 Linux 6.18 的 ca_saturn_eth.c 和 ca_saturn_xfi_tbl.h。
- NI 使用 Port 6，DMA-LSO TXQ0 同步发送，64 个描述符。L2FE 将报文送往
  L3QM CPU0，轮询 8 个 EPP FIFO，循环归还 128 个缓冲区。仅交付来源为
  6 的帧。首次网络操作会重新配置共享硬件和转发表，不能与现网系统并行。
- 验证了 ARP、ICMP、512 字节 TFTP 和 1468 字节 OACK。实际 EROFS 配套
  kernel-uImage.bin 经模拟下载后逐字节相同，2323657 字节，CRC32 为
  7e8d00fe。统计 tx=1586、rx=1585、dropped=1，丢弃项为主动注入的端口 7
  帧。所有 128 个接收缓冲均已归还。
- 验证了 CRC 错误后重试、链路断开、表忙超时、非法 FIFO 初值、
  目标地址越界、24 MiB 加 1 字节的超限传输，以及正常和缺失父调用现场。
  模拟验证了返回地址和被调用者保存寄存器。实机已验证未启用 NI 时的 back。

## 从 NAND 启动当前 OpenWrt

以下命令只在本项目的 `Saturn-RAM>` 下可用。进入控制台后由用户选择，
不会自动执行。ROM、DDR 初始化、原厂默认引导和启动环境均未替换。

| 命令 | 行为 |
| --- | --- |
| `nandinfo` | 识别 MX35LF1GE4AB 并检查 mtd1、mtd11 首块环境 |
| `slotboot A` | 只尝试 A，DTB 0x500000，内核 0x600000，根分区 mtdblock4 |
| `slotboot B` | 只尝试 B，DTB 0x3400000，内核 0x3500000，根分区 mtdblock7 |
| `slotboot auto` | 读明确选槽，目标槽交接前校验失败时尝试另一槽一次 |

SPI NAND 驱动只读 128 MiB MX35LF1GE4AB，按原厂 ID 0x12c200 的
空时钟后两字节 c2 12 识别。页 2048+64，块 128 KiB。仅在必要时
临时启用芯片内部 ECC，退出读取时恢复配置。检查所读块首页 OOB
标记，不跨坏块平移镜像。状态 01 计入纠错页数，10 或 11 拒绝。
控制器卡死、环境选择不确定时返回控制台，避免猜测启动目标。

兼容现有 sysupgrade 的 mirrored bootcmd 和 more_args，忽略两份环境
第 5 字节的代号差异，其余数据及 CRC 必须一致。支持 process0/1 和
外置首次安装脚本的显式 root 参数，不执行环境脚本。原厂动态 process
和 ncig 选槽逻辑没有移植。默认启动仍由原厂管理。回退不更新环境，
也不能检测 Linux 跳转后挂死或服务异常。两个槽共用 rootfs_data，
进入已暂存升级的目标槽后仍由 OpenWrt preinit 执行配置恢复。

直接使用现有升级包写入的带槽位标记的内核。核对固定分区表、根分区
超级块及容量、uImage 头和数据 CRC、加载地址、入口、LZMA 输出长度、
解压后的槽位与 EROFS/SquashFS 标记。仅检查根分区首个页面，不能发现
其余数据损坏。完整 rootfs 回读摘要仍由 sysupgrade 执行。无需修改
sysupgrade 包格式或升级脚本，也不要把升级 tar 包直接交给 netboot。

## TFTP 启动与独立内存救援

使用下文的隔离网络配置。根据需要选择一条命令，不要顺序执行。

- `netboot A kernel-uImage.bin 7e8d00fe` 用通用内核挂载 A 的根文件系统。
- `netboot B kernel-uImage.bin 7e8d00fe` 使用 B 的 DTB 和根文件系统。
- `netboot ram saturn-rescue.bin 30dd446c` 下载带 DTB 与 initramfs 的完整
  救援包，不读取 NAND，进入串口 BusyBox。内核启动后可自行探测 NAND。
  /init 仅挂载 proc 和 sysfs，列出 /proc/mtd，提供只读 mtd 节点。
  不挂载共享 overlay，不自动拨号或刷写。该精简环境不含完整 sysupgrade。

CRC 只适用于当前文件。重新构建后按 make_rescue.py 的输出更新。
打包使用本项目已构建的通用内核、saturn_upgrade.sh 内嵌的 OpenWrt DTB
和 root-cortina 的 BusyBox 及库，不读取设备配置。包的内部布局为
uImage、8 字节对齐的 DTB、4 KiB 对齐的未压缩 newc 格式 initramfs。
当前文件 6580736 字节，校验清单见 out/SHA256SUMS。
不使用原厂备份的旧 DTB，旧版不具备所需的固定双槽分区和 QSPI 描述。

离线覆盖 25 个场景。test-boot.py 使用真实的两种 sysupgrade 文件和
模拟的 NAND 页、环境及 TFTP 对端。原厂日志中六个纠错页都作为注入点，
当前 B 内核仅读到其中的 27527 和 27917 两页。模拟结果核对内核解压
内容、UHI 寄存器、DTB 的 bootargs、initrd 首尾及内核入口 0x805d89c0。
测试在执行 Linux 第一条指令前停止。通用 QEMU 不支持 Taroko 专用 TLS
指令，仅用临时标准 MIPS TLS 副本检查了 BusyBox shell 与 /init 语法。
实机尚未验证 Linux 救援 shell、独立冷启动和光纤业务。

## RAM 布局和交接

| KSEG1 地址 | 用途 |
| --- | --- |
| 0xa0010000 | Linux 解压区，最大 15 MiB，缓存别名 0x80010000 |
| 0xa2900000 至 0xa29407ff | 两份环境与根超级块检查区 |
| 0xa2c00000 | 交接 DTB，最大 128 KiB，UHI a0=-2、a1=0x82c00000 |
| 0xa1000000 至 0xa27fffff | 单个下载文件，最大 24 MiB |
| 0xa3000000 至 0xa33fffff | 4 MiB 测试工作区，含重定位、栈、DMA |
| 0xa30fffc0 至 0xa30fffff | 父调用寄存器预留空间 |
| 0xa3100000 | RAM 镜像入口 |

旧测试版 0xa5100000 落在本板 DTB 的 ddr_cache_buffer 保留区
（物理 0x03c48000 至 0x05c47fff），停用该地址。新窗口避开此范围。
其他板首次测试前仍须核对原厂 bdinfo、内存占用、缓存别名、UART 传输方式、看门狗、
NE 时钟和父程序栈。RAM 版不接管异常向量，依赖父程序已关闭中断。
下载区与原厂 initrd_addr_r 的物理地址可能重叠，不能同时放置 initrd。

## 控制台示例

仅用于隔离测试，文档地址代表光棒和可控 TFTP 服务端。临时本地 MAC
为 02:53:41:54:06:01，同时只能有一个使用该地址的实例。无持久环境。
首次网络命令自动初始化网卡。xfi 仅在网络引擎上电后读取锁存状态。
按需要把 xfi_speed 改为 2500 或 1000。示例 CRC 仅适用于上述已测内核。

```sh
setenv ipaddr 192.0.2.2
setenv serverip 192.0.2.1
setenv netmask 255.255.255.0
setenv xfi_speed 10000
ping 192.0.2.1
xfi
rescue kernel-uImage.bin 7e8d00fe
nistat
```

rescue 接收文件名和八位 CRC32。预期值从可信的本地文件计算。
CRC 用于核对传输完整性。只有出现 RAM verified 才表示下载校验完成。
传输或校验失败会清除文件头和文件地址、长度变量。普通 tftpboot 同样
限制地址和长度，但不比较预期 CRC。rescue 只下载，netboot 校验成功后会启动 Linux。两者均不写入 Flash。

back 仅用于由父 U-Boot 的 go 调用、父栈和返回地址位于 0x86000000
至 0x87ffffff 且 NI 无故障的情况。它停用本驱动的收发并恢复保存的寄存器，
不会恢复父程序所有外设状态。返回后仍需在原厂端独立核对下载数据和
启动参数。不要使用原厂 upd 或 spinand_upd 测试网络。原厂 bootm 和拔电恢复不在本次测试范围内。

## PRX126 原厂源码核查

`python3 check-prx126.py <mtd0备份> [...]` 只读检查 1 MiB 备份中偏移
0xf800 的 uImage 头和压缩数据 CRC，按 LZMA 声明长度解码并识别板型。
两份本地镜像均为 2016.07-MXL-v-3.1.261，加载及入口 0xa0400000。

| 文件 | 编译日期 | 板型 |
| --- | --- | --- |
| prx126-sfp-pon.mtd0.bin | 2023-08-21 | prx126-sfp-qspi-nand |
| uboot_O.bin | 2024-12-24 | prx126-eva-qspi-nand |

[8311 构建记录](https://pon.wiki/xgs-pon/ont/potron-technology/8311-uboot/)
显示 SFP 有社区版本，两板不能据版本号推断可互刷。
[MaxLinear 官方 feed](https://github.com/maxlinear/feed_uboot) 的
[Makefile](https://github.com/maxlinear/feed_uboot/blob/f528d37bd3abe8fda5513712fcdc638c64335658/open_uboot/Makefile#L70-L72)
保留 prx300 平台选择。检查公开分支与标签可达的 24 个提交，未发现
prx126 板型。UPDK 9.2.12 的 43 个补丁可应用到 2022.01，板目录仅含
MaxLinear lightning。按官方目标运行 make prx300_config 实际报错
`Can't find default configuration "arch/../configs/prx300_defconfig"`。
目前仍缺与 MXL 3.1.261 匹配的 PRX300 MIPS BSP、SFP/EVA 板配置和
前级 NAND 镜像构建规则。没有产出 PRX126 引导镜像。

复现时在本目录下使用以下命令，最后一步预期因缺少配置而失败。

```sh
set -e
src=$(realpath ../../dl/u-boot-2022.01.tar.bz2)
work=$(mktemp -d)
git clone https://github.com/maxlinear/feed_uboot.git "$work/feed"
git -C "$work/feed" checkout --detach f528d37bd3abe8fda5513712fcdc638c64335658
mkdir "$work/src"
cd "$work/src"
tar -xjf "$src" --strip-components=1
for f in ../feed/open_uboot/patches/*.patch; do patch --batch -p1 < "$f"; done
cp -r ../feed/open_uboot/files/. .
make prx300_config
```
