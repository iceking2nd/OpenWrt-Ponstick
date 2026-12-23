# Saturn U-Boot RAM 网络救援版

面向 Nokia XS-010S-Q / CA8271S，基于 U-Boot 2024.01。必须由已经初始化
DDR 和 UART 的原厂引导器调用。仅离线验证，不具备冷启动封装。禁止把
u-boot.bin 作为 mtd0、NAND、sysupgrade 或 Linux 内核镜像刷入。

## 构建和验证

默认使用 OpenWrt 的 dl 和 staging_dir，也可通过 UBOOT_TARBALL 与
CROSS_COMPILE 指定绝对路径。源码在临时目录打补丁。测试需要 Python
和 Unicorn，模拟器不访问物理串口或网卡。

```sh
cd saturn/u-boot-saturn
./build.sh
(cd out && sha256sum -c SHA256SUMS)
python3 -m venv /tmp/saturn-emu
/tmp/saturn-emu/bin/pip install unicorn
py=/tmp/saturn-emu/bin/python
"$py" test.py out/u-boot.bin
"$py" test-net.py out/u-boot.bin
"$py" test-net.py out/u-boot.bin file ../../bin/targets/cortina/saturn-glibc/*erofs-kernel-uImage.bin
"$py" test-net.py out/u-boot.bin overflow
```

两次干净构建均为 140664 字节，SHA-256 为
`0651f1943d6042f308abf07fd0c02f33581f78d31aeed2c48b67c56902fe0ebf`。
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
  模拟验证了返回地址和被调用者保存寄存器，尚未在原厂 U-Boot 实测。

## RAM 布局和交接

| KSEG1 地址 | 用途 |
| --- | --- |
| 0xa1000000 至 0xa27fffff | 单个下载文件，最大 24 MiB |
| 0xa3000000 至 0xa33fffff | 4 MiB 测试工作区，含重定位、栈、DMA |
| 0xa30fffc0 至 0xa30fffff | 父调用寄存器预留空间 |
| 0xa3100000 | RAM 镜像入口 |

旧测试版 0xa5100000 落在本板 DTB 的 ddr_cache_buffer 保留区
（物理 0x03c48000 至 0x05c47fff），停用该地址。新窗口避开此范围。
实机前仍须核对原厂 bdinfo、内存占用、缓存别名、UART 传输方式、看门狗、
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
限制地址和长度，但不比较预期 CRC。没有自动执行、擦除或写入 Flash 的流程。

back 仅用于由父 U-Boot 的 go 调用、父栈和返回地址位于 0x86000000
至 0x87ffffff 且 NI 无故障的情况。它停用本驱动的收发并恢复保存的寄存器，
不会恢复父程序所有外设状态。返回后仍需在原厂端独立核对下载数据和
启动参数。不要使用原厂 upd 或 spinand_upd 测试网络。没有验证实板
返回、bootm、DTB 传递、Linux 启动或拔电恢复。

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
