# Saturn RAM 串口测试版

以 U-Boot 2024.01 为基础。构建使用 OpenWrt 本地 dl 目录及 MIPS 小端
工具链，也可通过 UBOOT_TARBALL 与 CROSS_COMPILE 指定绝对路径。
仅在临时目录打补丁。板级代码依赖原厂已初始化 DDR 和 UART，
采用 MIPS I 指令和未缓存的 KSEG1 地址。未实现冷启动或 Flash 封装。

```sh
cd saturn/u-boot-saturn
./build.sh
python3 -m venv /tmp/saturn-emu
/tmp/saturn-emu/bin/pip install unicorn
/tmp/saturn-emu/bin/python test.py out/u-boot.bin
```

两次独立构建的二进制一致。模拟验证串口、version、bdinfo、重定位和
xfi 在 10GBASE-R 及 SGMII/HSGMII 下的上下线状态。xfi 从
0xb4005800 的 PCS 寄存器连续读取两次，使用第二个结果。
不会在启动时访问网络引擎。实机须先确认对应时钟开启，避免总线挂起。
未初始化 SerDes、NI 或网络收发，无 TFTP、持久环境和 NAND 写入功能。

预设工作区为 0xa5000000 至 0xa53fffff，入口 0xa5100000，
模拟重定位至 0xa53e0000。bdinfo 中的 4 MiB 仅为测试窗口。
尚未核实实机窗口占用、原 U-Boot 缓存交接、异常向量、中断和看门狗。
当前执行会接管栈，不能返回原控制台。不要写入 mtd0 或直接在现网运行。
下一步在可复位时核对原版 bdinfo、串口传输与 RAM 布局。

## PRX126 离线核验

`python3 check-prx126.py <mtd0备份> [...]` 核对 1 MiB 备份中偏移
0xf800 的 uImage 头和压缩数据 CRC，按 LZMA 声明长度解码并识别板型。
两份本地镜像均为 2016.07-MXL-v-3.1.261，加载及入口 0xa0400000。

| 文件 | 编译日期 | 板型 |
| --- | --- | --- |
| prx126-sfp-pon.mtd0.bin | 2023-08-21 | prx126-sfp-qspi-nand |
| uboot_O.bin | 2024-12-24 | prx126-eva-qspi-nand |

板型不同，不能据版本号认定可互刷。[8311 构建记录](https://pon.wiki/xgs-pon/ont/potron-technology/8311-uboot/)
显示 SFP 有社区版本。尚未找到匹配的 PRX300 U-Boot BSP、板级配置及
前级引导和 NAND 打包规则，未完成 PRX126 自编译。OpenWrt 内核和
根文件系统构建不包含这个步骤。
