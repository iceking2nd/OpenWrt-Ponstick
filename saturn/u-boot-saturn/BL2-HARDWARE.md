# Nokia XS-010S-Q 的 Saturn BL2 硬件初始化

## 源码追踪

本次检索本地工程、源码归档、公开代码仓库和厂商页面，尚未定位 CA8271S 完整原厂 SDK 或可重建 Nokia BL2 的源文件。以下资料可用于缩小范围。

* [Cortina SFU](https://www.cortina-access.com/Products/SFU) 列出 CA8271 系列及 SDK、硬件参考套件。可向[厂商技术支持](https://www.cortina-access.com/Support/Technical)申请 Saturn SFP+ 的 MIPS 平台包、DDR3 PHY 训练库、时钟树、SPI NAND BSP、BL2 链接脚本及 BL33 调用约定。Nokia 样本的版本字符串为 `v1.3(release):0927d9d`，构建于 2020-07-06 14:50:59。
* [CA8271x 固定版本](https://github.com/YuukiJapanTech/CA8271x/tree/ccb7a66ddd4e1594a1995f93e89383cede5fcb01/mod/siepon_a/SOURCE) 中可见 `usr/lib/libca-sdk.so` 和 `lib/modules/4.4.198.saturn-sfpplus-r1.0.2.9/extra/ca-sdk-cb.ko`。目录名 SOURCE 下包含已编译文件。该版本号只能作为另一款样本的 SDK 检索线索。
* [上游移植补丁](https://lists.u-boot-project.org/pipermail/u-boot/2020-January/398582.html) 对应 Presidio G3。可交叉核对 [UART](https://raw.githubusercontent.com/u-boot/u-boot/v2024.01/drivers/serial/serial_cortina.c) 和 [Serial Flash](https://raw.githubusercontent.com/u-boot/u-boot/v2024.01/drivers/spi/ca_sflash.c) 的寄存器布局，不能据此推定 Saturn 的复位值、DDR 或板级时序。

## 离线复现

在本目录使用 Python 3 和 unicorn 2.1.4。分析器仅接受核对过的 4 MiB 普通备份文件，校验全文件摘要后在模拟内存中执行独立例程。不会访问串口、设备寄存器或生成启动镜像。

```bash
backup=/NAS/Data/Development/XGS_Ponstick/nokia_backup_0/mtd0.bin
mkdir -p out/refs
tar -xjf ../../dl/u-boot-2024.01.tar.bz2 -C out/refs \
  u-boot-2024.01/drivers/serial/serial_cortina.c \
  u-boot-2024.01/drivers/spi/ca_sflash.c
python3 test-ssb.py "$backup"
python3 analyze-bl2-hardware.py "$backup" > out/nokia-bl2-hardware.json
```

Nokia 首份 BL2 从 mtd0 偏移 `0x20178` 开始，长 111104 字节，SHA-256 为 `97a1d04e7745573a4b777d756cc4fdcce773a78db65c1a9ba6be099145432c97`。下文程序地址按 MIPS32 小端、基址 `0x98055000` 标注。例程名称是分析注释。模拟器输入芯片 ID `0x1a17d8f3` 来自已有 Linux 日志。未指定的模拟寄存器初值为零，屏蔽打印，仅记录延时参数。

## 时钟与 UART

静态追踪到 `0x980550a0` 附近的 500 MHz strap override 提示、`0xbc109028/2c` 配置及对 `0xbc109030 & 0x700` 的轮询。后续 U-Boot 串口日志中的 333 MHz 属于 misc_init_r 阶段。两者均不能当作实测 CPU 频率。

复核原厂 0x98055258 至 0x98055270 后修正第一版分析。传入延时初始化函数 0x9806b0a0 的是第二张表的返回值。strap 索引 1 下为 500，已用模拟器在函数入口读取 a0 验证。第一张表的数值会翻倍传给另一例程。

单独运行 `0x9806b2cc / 0x9806b304 / 0x9806b33c`，索引取 `(0xbc100034 寄存器值 >> 1) & 3`。

| 索引 | 第一张表原值 | Count 延时系数 | UART MHz |
|---|---:|---:|---:|
| 0 | 62 | 666 | 125 |
| 1 | 62 | 500 | 125 |
| 2 | 49 | 200 | 125 |
| 3 | 49 | 200 | 125 |

`0x9806b420` 输入 UART0 基址 `0xb2224148`、125000000 Hz 和 115200 baud，写入 UCFG `0x43de3`、采样值 542。零波特率不写寄存器。未模拟 PLL 锁定。

## DDR 冷启动

后续新增的 [SPL DDR 模块与离线测试](spl/README.md) 包含独立的 PHY、校准、训练和内存抽测实现。下文描述原始分析器的回放范围。

1. 静态控制流中 `0x980552c8` 和 `0x98055374` 附近比较 GLB+0x158 与 0x00f80000。两条正常路径都进入 `0x9806762c`，与外设初始化的先后顺序不同。
2. `0x9806720c` 选型，D8F3 进入 `0x980673ec`。模拟 strap 索引 1，分别输入修订字节 10 和 12，得到 A、C，内部标志分别为 0、1。两次均选 DDR3 参数 800 MHz、1250 ps，GLB+0x28 的 bit 4 先置位再清零。实际板级修订和内存组织仍需确认。
3. 静态调用顺序为 PHY 初始化 `0x98066d94`（含 PLL 配置 `0x980664c4` 和 ZQ 校准 `0x98066918`，轮询 `0xbc108220`）、控制器时序 `0x98063c28`、训练 `0x980660f0`。训练返回 -1 时回到 `0x9806767c` 重试。
4. 回放停在 `0x9806781c` 的 PHY 调用前，再单独执行控制器时序计算。两个输入都产生 10 次写入，从 `0xbc108604 = 0x40000223` 到 `0xbc10861c = 0x58726f`。`0x98064404` 条件分支跳过对 `0xbc108620` 的写入。不能把这份列表当作完整冷启动脚本。训练窗口、DQS、ZQ、稳定性和容量均未实测。

## SPI NAND

静态定位 `0x98062ac4` 初始化路径。模拟器预置控制器基址 `0xb2223000`，从复位函数 `0x98062504` 起运行。正常路径写 +0x30 为 0xff、+0x10 为 2，等待后以 GET FEATURE 0x0f 查询 0xc0。+0x10、+0x30、+0x34、+0x38、+0x3c 分别对应上游 ca_sflash_regs 的 asr、ar、ear、adr、dr。

| 注入条件 | 观察结果 |
|---|---|
| 立即完成，状态 0 | RESET 返回 0，延时参数 1000 |
| START bit 1 不清零 | 控制器等待 40 次，RESET 返回 -16 |
| 状态 1 持续忙 | 查询 20 次，状态函数返回 -5，RESET 返回 0 |
| 状态 4 或 8 | 查询 1 次，状态函数返回 -5，RESET 返回 0 |

`0x98062450` 的错误在 `0x98062588` 打印路径后被置零。后续 SPL 应单独传播设备状态错误。当前未回放 READ ID、页读取、ECC 和坏块处理，不能推断 NAND 全链路可用。

## BL33 交接

模拟执行 `0x9806a778` 得到加载目标 `0x84000000`。静态跟踪显示 `0x98068278` 调用加载例程，镜像 ID 为 5。成功后 `0x980682a4` 从入口描述符 +8 取出跳转地址，调用 `0x9806a780` 和 `0x9806a7ac` 操作 CP0 缓存控制位，延时参数 20000，最后 `0x980682b8` 执行 jalr s0。加载目标与实际入口分别取值。未模拟完整加载、缓存一致性、入口寄存器约定或断电启动。

## 三款原厂镜像的封装与入口对比

[只读核对脚本](compare-bl2-layout.py) 接受已固定摘要的 Nokia、LTF7263、CIG XE-99S 三份 4 MiB 普通文件。依赖与 SPL 离线模拟一致。运行时将三个变量设为相应的本地文件路径。

```sh
python3 compare-bl2-layout.py "$nokia" "$ltf7263" "$xe99s" > out/stock-layout.json
```

| 样本 | BL2 构建日期 | 单个 GPT 分区容量（字节） | 单份 FIP 有效长度（字节） | BL2 SHA-256 前 16 位 |
|---|---|---:|---:|---|
| Nokia | 2020-07-06 | 397824 | 396827 | 97a1d04e7745573a |
| LTF7263 | 2019-08-21 | 398848 | 398011 | 38195c2acced7a31 |
| CIG XE-99S | 2019-03-07 | 418816 | 418211 | 66048e52fb1e49ba |

三份主 GPT 头和分区表 CRC 均通过，各自 fip0 和 fip1 的有效内容相同。每份 FIP 有 BL2、BL33 和六张证书，逐副本复核了签名、授权公钥关联、BL2 和 BL33 的内容摘要。三款 BL2 都是 111104 字节，完整摘要各不相同。FIP 的目录标识符合 [TF-A FIP 格式定义](https://github.com/ARM-software/arm-trusted-firmware/blob/master/include/tools_share/firmware_image_package.h)。

分别在 0x98055000 作为假定起点运行三份入口，均保留输入 a0，设置 SP 为 0x98071200，清零 10768 字节且相邻两个字保持不变。在进入平台初始化前停止。该实验从已加载的 BL2 开始，未执行 BootROM，不能证明 ROM 的选副本顺序、物理装载位置或认证决策。

[TF-A Trusted Board Boot](https://trustedfirmware-a.readthedocs.io/en/lts-v2.8.48/design/trusted-board-boot.html) 描述了 BL1 核验证书、公钥和 BL2 摘要的参考流程。CA8271S 为 MIPS 平台，参考设计不能直接确立其 BootROM 行为。[Cortina SFU 产品页](https://www.cortina-access.com/Products/SFU) 列出 SDK 和 HDK，本次未找到该型号公开的 ROM 技术手册、源代码或认证策略说明。Nokia 的用户提供指纹与公钥匹配，仍需厂商对具体芯片修订和设备生产配置的说明或可信启动报告才能确认是否强制认证 BL2。可向 [Cortina 技术支持](https://www.cortina-access.com/Support/Technical) 申请资料。

## BootROM 原厂资料检索复核

本次只查公开资料和本地文件，不访问设备。未找到能对应 CA8271S 的原厂 BootROM 源码、明确覆盖 ROM 认证 BL2 的安全启动技术手册，或 Nokia XS-010S-Q 的出厂认证策略记录。这个结论限于本次可访问的资料。

| 来源 | 能确认的范围 |
|---|---|
| [Realtek 的 CA8271S 介绍](https://www.realtek.com/Article/NewsDetail?app_id=18&id=3906) | 型号与 SFP+ 应用、片内 DRAM，未说明 ROM 认证策略。 |
| [Cortina SFU](https://www.cortina-access.com/Products/SFU) | 厂商向客户提供 SDK 和 HDK，页面未说明其中是否包含 ROM 源码。 |
| [Nokia XS-010S-Q 数据表](https://onestore.nokia.com/asset/f/207691/) | ONU 认证配置及 OMCI 镜像管理，未说明 BL2 认证失败时的操作。 |
| [Nokia 开源入口](https://www.nokia.com/open-source/) | 未定位到该产品对应的 CA8271S ROM 源码发布。 |
| 本地 XGS_Ponstick、AI_Projects 的源码和调试目录、OpenWrt dl、CA8271x 固定版本文件清单 | 同名 bootrom.c 等文件涉及 Ralink、Greybus 等其他平台，不能据此推断 Saturn 行为。 |

需要区分芯片支持安全启动、设备已配置根公钥、某个镜像签名有效与 ROM 强制拒绝认证失败的 BL2。前三项均不能单独证明最后一项。判断 ROM 强制策略还需要确认由哪个阶段执行校验、生产模式是否必选、失败时能否向未通过验证的镜像交接，以及这些规定是否适用于该设备的生产配置。

可向 [Cortina 技术支持](https://www.cortina-access.com/Support/Technical) 索取相应芯片修订版的启动流程与安全启动章节、生产模式策略表、可识别认证阶段及强制状态的只读诊断说明。也可向 Nokia 索取该型号和硬件版本的生产安全配置声明。以上为资料请求建议，未向外部发送消息。
