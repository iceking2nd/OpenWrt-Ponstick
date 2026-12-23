# PRX126 SFP RAM U-Boot

目标是原厂 SFP 的 DDR 466 MHz 档。基于 U-Boot 2024.01，MIPS32r2 大端，依赖前级已经初始化的 DDR、CPU、缓存和 UART0。仅供 RAM 二级控制台离线验证，不能写入 mtd0 或当作 sysupgrade 使用。没有实现冷启动 DDR 训练、网络、NAND、持久环境或真正的双核启动。

## DDR 与板型

对照 PRX300 的 Linux CGU 驱动（target/linux/lantiq/patches-6.18/509-clk-x86-add-MaxLinear-PRX300-CGU-clock-driver.patch）及 prx126_live.dts 的 40 MHz 参考时钟。两个样本 CPU 都是 400 MHz。EVA 在下表中表示原厂板型。

| 项目 | SFP 目标 | EVA 对照 |
|---|---|---|
| machtype | PRX126_SFP_PON | PRX126_SFP_EVA_PON |
| PLL2 CFG0 0xb6200064 | 表内未写，继承 | 0x50000001 |
| CFG1 0xb6200068 | 0x01000002 | 0x01000001 |
| CFG2 0xb620006c | 0x10040023 | 0x10040014 |
| 整数模式下 DDR MHz | 40 × 35 ÷ 1 ÷ 3 ≈ 466.667 | 40 × 20 ÷ 1 ÷ 2 = 400 |
| 0xb2100064 | 0x00388062 | 0x00308054 |
| 0xb2200014 | 0x0000211c | 0x00001d19 |

公开同板型日志 [WAS-110](https://pon.wiki/xgs-pon/ont/bfw-solutions/was-110/) 和 [X-ONU-SFPP](https://pon.wiki/xgs-pon/ont/potron-technology/x-onu-sfpp/) 分别显示 CPU/DDR 400/466 和 400/400。上述频率是配置推算值。SFP 模拟时假定 CFG0 为已启用的整数模式。两套初始化时序有差异，不能只替换 PLL 数值。

控制台运行 ddrinfo 时才读取 PLL2，对非目标频率返回失败，对关闭、分数或无效配置报告未知。运行代码、栈和数据均在 DDR 中，保持时钟和训练结果不变。

## 两份原厂 mtd0

输入分别为 prx126-sfp-pon.mtd0.bin 和 uboot_O.bin，各 1 MiB。区间右侧不包含结束地址。

| 区域 | SFP | EVA |
|---|---|---|
| 首 0x800 字节 | 相同 | 相同 |
| 0x800 处 0x220cddf3 大端初始化表 | 0x6a0 字节，212 对 | 0x748 字节，233 对 |
| 0x5509aaf6 记录 | 0xea8 | 0xf50 |
| 目标 0xa0001000，程序完全相同 | [0xeb4,0x7b78) | [0xf5c,0x7c20) |
| [0x8000,0xf800) | 相同，用途待确认 | 同左 |
| legacy MIPS LZMA firmware uImage | [0xf800,0x34770) | [0xf800,0x34900) |
| 压缩载荷 / 解压字节 | 151344 / 420156 | 151744 / 420884 |
| U-Boot 2016.07 MXL 3.1.261 | 2023-08-21 | 2024-12-24 |

初始化表包含特殊记录，不应逐项当成直接 MMIO 写入。程序后依次解析到 0x880077ff、0x990066ff、0x770888f7，最后一条指向 0xa0001000。主镜像加载和入口均为 0xa0400000，头和数据 CRC 均通过。按 LZMA 头声明的解压长度解码。镜像尾部填充和残留数据有差异。原厂构建路径分别含 prx126-sfp-qspi-nand 与 prx126-eva-qspi-nand。

## Bootcore 交接

两份解压环境及 prx300-ref/uboot_env_boot.txt 显示 flash_flash 选择同槽 kernel、rootfs、bootcore。run_bootcore 初始化 system_sw UBI，读 bootcore_vol 到 0xa0400000，再执行原厂 secboot load_os 0x88000000 0xA0400000 0x800000。该缓冲区复用了原厂主程序重定位前的地址。主核另将 kernel 读入 0x82000000，设置参数并 bootm。现有 SFP 升级包内核加载和入口为 0xa0020000。

0x88000000 属于 4Kec 的执行视图，不能直接当作 Linux 物理地址。参考 DTS 的 DDR 从 0x20000000 开始，大小 0x40000000，Bootcore 保留 [0x3e000000,0x40000000)。本次复用 target/linux/lantiq/prx300/bootcore 的开源实现，独立模拟入口、栈 0xa8010000、NGI 初始化及 WAIT。未模拟原厂 secboot、真实窗口映射、核释放和总线响应。

## 离线复现

在本目录使用已有 OpenWrt MIPS 24kc GCC 15 工具链、host mkimage、dl/u-boot-2024.01.tar.bz2 和 Python 3（模拟测试使用 Unicorn 2.1.4）。D 指向 XGS_Ponstick/prx_126，SYSUPGRADE 为本地 SFP 升级包。

```sh
./build.sh
(cd out && sha256sum -c SHA256SUMS)
python3 inspect_prx.py "$D/prx126-sfp-pon.mtd0.bin" "$D/uboot_O.bin" "$SYSUPGRADE"
python3 test_ram.py
```

- out/u-boot.bin 为 RAM 程序，入口 0xa3100000。预留 [0xa3000000,0xa3400000)，初始栈 0xa30f0000，入口以下 64 字节保存调用上下文。模拟重定位到 0xa33e0000。
- out/bootcore.uimg 仅用于可选的 bcinfo 校验。命令只读 0xa2800000 起的 8 MiB 暂存区，要求未压缩 MIPS uImage 和正确的长度、地址及两项 CRC。无需为启动控制台加载它。
- 模拟执行 version、bdinfo、ddrinfo、bcinfo、back，检查调用方寄存器恢复，并覆盖损坏载荷、空 PLL 和无效返回上下文。独立执行 1264 字节 Bootcore 载荷，观察到 126 次模拟 SSX 写入及 0x88000068 的 WAIT。两次干净构建的两个二进制 SHA256 一致。
- 实机前仍需从原厂 bdinfo 和内存映射确认上述区域及其缓存别名空闲，核对 UART0、看门狗、父程序调用约定及假定的 200 MHz CP0 计数频率。尚未进行板上测试。
