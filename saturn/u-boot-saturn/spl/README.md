# Saturn SPL 离线启动模拟

本目录生成两种独立的 MIPS II 小端 SRAM 程序。sram.elf 在 DDR 就绪后停止，保留原来的硬件初始化测试。stock.elf 继续在 SPL 内部执行只读 NAND 驱动、原厂版本验证、BL33 装载及交接。两种版本均未封装成 BootROM 启动镜像。**禁止在运行中的 DDR 上执行或直接刷入测试产物。** 复位 PHY 会破坏当前内存。

## 复现

在 saturn/u-boot-saturn 目录执行。使用 OpenWrt 的 mipsel 工具链和同时安装 unicorn 2.1.4 和 cryptography 50.0.1 的 Python 3 环境。

```bash
backup=/NAS/Data/Development/XGS_Ponstick/nokia_backup_0/mtd0.bin
spl/build.sh
python3 spl/stock_sim.py "$backup"
python3 spl/test-stock.py "$backup"
python3 spl/test-ddr.py
python3 spl/test-boot.py
python3 spl/compare-boot.py /NAS/Data/Development/XGS_Ponstick/nokia_backup_0/mtd0.bin
python3 spl/compare-ddr.py /NAS/Data/Development/XGS_Ponstick/nokia_backup_0/mtd0.bin
```

构建生成 out/spl 下的独立 DDR 测试程序和 SRAM 版 sram.elf、sram.map、sram.symbols、sram-test.bin。test-ddr.py 和 test-boot.py 只读取本地编译结果。两个 compare 脚本复用 [BL2 分析器](../analyze-bl2-hardware.py) 的版本和摘要检查，只读取本地普通备份文件。

## SPL 本体验证路径

[构建脚本](build-stock.sh) 从本地 dl/mbedtls-3.6.8.tar.bz2 校验 SHA-256 后在临时目录构建。使用 Mbed TLS 的 SHA-256 和 RSA PKCS#1 v1.5 公钥验签实现，使用 32 KiB SRAM 静态分配池。构建不读取设备或备份。产物位于 out/spl 下，包括 stock.elf、stock.map、stock.symbols 和 stock-test.bin。当前链接结果为 30068 字节代码及只读数据、8 字节初始化数据、32912 字节 BSS。SRAM 链接边界与原硬件测试程序相同。

* 阶段 6 的 [QSPI 驱动](nand.c) 仅发 READ ID、GET FEATURE、PAGE READ 和 READ CACHE。假定控制器已有基础时钟及引脚配置。要求 MX35LF1GE4AB 现有 ECC 已开启且未处于 OTP 访问模式，不发送 SET FEATURE、写使能、编程或擦除命令。读取 2048 页到 0xa1000000，每块检查首个 OOB 标记。不可纠正 ECC、坏块、忙超时均停止。模拟的 OOB 标记和 ECC 状态为测试输入。
* 阶段 7 的 [原厂校验](verify.c) 限定到已核对的单一 Nokia 4 MiB mtd0 发布版本。先比较两份 FIP，再核对整个 mtd0 的固定 SHA-256，包含 GPT、目录和填充区。只有匹配才使用预先核对的固定 DER 字段位置。分别验证六份 RSA-2048/SHA-256 签名、五组公钥关联、非可信分支计数器一致性，以及 BL2 和 BL33 的签名内容摘要。原厂样本身份由 SPL 内置的完整备份摘要限定。没有通用 X.509 解析、在线时钟有效期检查、设备 OTP 判定或硬件防回滚计数器检查。其他批次、证书或填充区的改变也会被拒绝。
* 阶段 8 通过 KSEG1 将 278864 字节原厂 BL33 复制到 0xa4000000，经 Taroko 缓存控制操作后在 SPL 中重新计算目标内容摘要，与 SRAM 内置的原厂 BL33 摘要比对。阶段 9 复查串口及栈哨兵，[汇编代码](start.S) 从 0x84000000 执行原厂入口，若意外返回则停机。
* [stock_sim.py](stock_sim.py) 只提供 CPU、DRAM、计时、串口、QSPI 等模拟硬件与观察点。从 _start 到原厂 0x84006360 连续运行，无主机验签、装载或设置 BL33 入口 PC。检查六次验签调用、全部页读取及纠错统计、实际跳转、载荷字节、SP、GP 和 RA。未模拟真实芯片的缓存时序，也未运行后续完整 U-Boot。
* [test-stock.py](test-stock.py) 的 12 个场景覆盖正常路径、DDR 失败、控制器及 NAND 超时、ID 和 ECC 配置异常、不可纠正 ECC、坏块、副本差异、固定摘要错误、最后一张证书签名损坏及 DDR 装载后损坏。所有故障注入仅影响模拟内存。错误码见 [loader.h](loader.h)。原始备份的完整性检查会先于 RSA 拒绝文件变更，因此签名故障在模拟验签调用时注入，以单独测试错误传播。

## 原主机参考模型

完成上述构建后执行以下命令。仅接受 Nokia 原厂 mtd0 普通文件，输入为去掉 OOB 的 4 MiB 本地备份。

```bash
backup=/NAS/Data/Development/XGS_Ponstick/nokia_backup_0/mtd0.bin
python3 spl/simulate.py "$backup"
python3 spl/test-simulate.py "$backup"
```

[模拟器](simulate.py) 的 JSON 输出包含阶段、串口记录、校验结果、实际读取页数和交接寄存器。成功返回 0，失败返回非零。UART 内容仅来自 SRAM 代码，后续阶段由模拟器记录。

1. SRAM 阶段执行已编译的 MIPS 指令。必须到达停止点，状态、错误码、串口均符合就绪条件后才开始模拟读页。
2. [只读 NAND 模型](nand_model.py) 支持 RESET、READ ID、GET FEATURE、PAGE READ、READ CACHE。仅建模 mtd0 的 2048 页，每页 2048 字节，每块 128 KiB。拒绝写入、擦除、越界和忙时读缓存。最多查询状态 20 次。纠正成功时使用备份中的已纠正数据，坏块或不可纠正的 ECC 直接停止。故障通过模拟输入注入，没有推测原厂坏块映射或自动选副本策略。
3. VERIFY 阶段在主机上使用同一份不可变读回数据，核对 GPT CRC、两份 FIP 的边界与一致性、六张证书的签名和有效期、扩展绑定的公钥及计数器、BL2 和 BL33 内容摘要，最后要求完整 mtd0 SHA-256 匹配预先固定的 Nokia 样本。任一条件失败不装载。此处没有模拟 BootROM、OTP 或原厂 BL2 的安全策略。
4. LOAD 阶段将 278864 字节的原厂 BL33 放入同一模拟 CPU 的 DDR，设为只读可执行，并逐字节回读。HANDOFF 从 0x84000000 运行原厂指令，最多 512 条。要求 PC 到达 0x84006360、SP 为 0x801fff70、GP 为 0x84049550、RA 为零，并确认入口清零了预填非零数据的栈区。到达 BL33_STARTUP 即停，不执行下一段板级初始化或启动 OpenWrt。

[端到端测试](test-simulate.py) 包含 23 个场景。除正常启动和可纠正 ECC 外，覆盖上游 DDR 与异常失败、错误器件 ID、超时、坏块、不可纠正 ECC、GPT 与 FIP 损坏、副本不一致、两个载荷及六张证书分别损坏、填充区变化、DDR 装载错误和入口栈故障。损坏只发生在内存副本上。另有读命令和只读约束测试。模拟器未实现 SPI 总线电气时序、真实 ECC 算法或硬件缓存一致性。

## 入口、时钟和串口

* [链接脚本](sram.ld) 参考 Nokia BL2 的加载起点 0x98055000 和原厂设置 SP 的 0x98071200，预留 4 KiB 主栈和 2 KiB 备用异常栈。链接器检查 BSS 与栈的边界。芯片 SRAM 的实际可用范围和加载方保留区尚未实测。
* [汇编入口](start.S) 假定上一级已在特权模式加载代码、保证指令可见且可访问 SRAM。关闭普通中断，按原厂行为清除 Cause 的 DC 位，重建栈、清 BSS、写栈哨兵、保留 a0。使用小端 MIPS II、O32、无 PIC、无 GP 小数据区。没有使用未经确认的 EBase 写入。
* [启动控制](boot.c) 通过 UART0 的 125 MHz 模型设置 115200，使用原厂 TX FIFO 满标志 bit 2 和有界轮询。只提供诊断输出。检查 GLB+0x40 低 9 位为 0x1ff。当 GLB+0x158 等于 0x00f80000 时先设 CPU 时钟再初始化 DDR，其他情况先初始化 DDR。只移植原厂时钟子集 GLB+0x9010、0x9014、0x9028、0x902c，轮询 GLB+0x9030 的 0x700 掩码至清零。500 MHz 是原厂提示中的目标值，实际频率尚未测量。
* 复核原厂调用点后，strap 索引 1 下延时系数从 62 修正为 500。前者来自另一张表。独立测试对 10 微秒请求注入跨越计数器回绕的 4999 和 5000 tick 两个边界值。

## 失败现场

SRAM 中的 spl_log 记录魔数、阶段、错误码、串口可用状态、入口参数、strap、启动顺序寄存器、时钟状态及 DDR 报告。阶段 1 至 5 分别对应入口、串口、CPU 时钟、DDR、就绪。错误码 0x100 至 0x105 分别是硬件组合不符、串口超时、自检异常、时钟提交超时、栈哨兵损坏、异常。DDR 直接使用 [ddr.h](ddr.h) 的状态码。失败时停在 spl_halt。

spl_exception 不依赖原有 SP，在 spl_fault 保存 SP、RA、Status、Cause、EPC 和 BadVAddr，切换备用栈后打印，重入时保留首份记录并停机。测试主动重定向 PC 并注入 CP0 异常寄存器。平台通用异常向量如何路由到该入口仍待确认。仓库的 Taroko INTVEC 实现只用于硬件 IRQ，不能据此推断同步异常的入口。

## 输入和约束

* `saturn_ddr_init(report)` 预期运行于片内 SRAM，调用方、栈、只读数据和报告都需留在 DRAM 之外。需要可用的 CP0 Count 和已设置的基础 CPU 时钟。只对 ID 0x1a17d8f3、strap[2:1] 为 1、修订字节 12 的组合建模，其他组合在写寄存器前返回 DDR_PROFILE。该修订字节对应原厂算法中的 C，实物取值未知。
* 固定 DDR3 800 MHz，假定 x16 和 128 MiB。容量参考已有 U-Boot 日志，未探测颗粒和布线。使用 500 Count/us 模型、tRFC 110 ns 和 tREFI 3900 ns。真实频率、锁定位语义、复位值、校准延时、刷新参数都需要板级确认。
* 仅在返回 DDR_OK 后才可考虑后续使用内存。失败后不得继续加载镜像，寄存器可能已被部分配置。状态码见 [ddr.h](ddr.h)。报告保留 RZQ、两组 ZQ、两路写入边沿、共用写数据相位、两路门控、最窄窗口和首次内存错误的地址及读写值。

## 算法与边界

1. 调整 I/O 时钟并脉冲复位，装载 PLL 和 PHY 参数。参考原厂 0x98066858 的等待条件，用 GLB+0x870c bit 0 作为就绪判据，延时后复查，并在内存检测前后复查。每个轮询最多 10000 轮。Count 停止时延时循环也有独立上限。
2. RZQ480 等待 GLB+0x8388 bit 0，码值要求 1 至 18，码值无效时最多尝试三次。依次触发两组 ZQ，检查 GLB+0x8220 bit 31、错误位及 ODTP/ODTN 饱和情况。校准异常直接退出。
3. 设置 pad、控制器时序、写入校准和诊断图样。两通道分别寻找写入边沿，初值已高则拒绝。未移植原厂移动 CK 的补偿路径。诊断模式使用 44 次间接写入，以 GLB+0x86dc 高 16 位作为合并错误指示。
4. 自研训练策略逐点扫描共用写相位，逐通道寻找 DQS 门控失败边沿并回退两档。对 16 位数据的上升沿和下降沿分别扫描 32 档，其他字段固定，选最长连续通过区间的中点。最小宽度 5 档，全通过视为无法确定边界。初始诊断必须通过。最后连续复测 8 次。算法未实现原厂多轮 CK 扫描，不承诺覆盖所有可训练板卡。
5. 内存检测为破坏性快速抽测。通过 KSEG1 做数据线走 1 和走 0、地址线别名检测，在首部、中部、末尾各取 4 KiB，写入六组图样并延时回读。覆盖地址范围 128 MiB，连续抽测共 12 KiB。不能代替全容量、长时间、温度和电压变化下的稳定性测试。

## 本地结果

SRAM 指令级测试覆盖两种顺序、错误芯片和修订、串口及 CPU 时钟超时、自检、栈破坏、DDR 故障、异常和重入，共 16 个场景。另有 Count 边界测试。对称模型下核对了原厂 Count 参数、两次 UART 和四次 CPU 时钟配置写入。

DDR 独立指令级模拟 31 个场景全部通过，包括非对称边沿、分裂窗口、错误型号、计时器停止、PLL 失锁、校准超时和饱和、控制器及诊断挂起、窗口过窄、无边沿、地址别名、固定位和读回翻转。模拟器提供合成的反馈信号和加速的 Count 读数，未模拟电气行为和真实经过时间。

在两路写入边沿同为 3、RZQ 码为 16、ZQ 返回 0x80088800 的输入下，从 Nokia BL2 的 0x9806762c 回放至 0x980654d4。到首次诊断命令为止，两份独立运行的机器码产生相同的 231 次有序寄存器写入。比较仅包含写地址、值和先后顺序，不覆盖读取、延时、后续训练结果或冷上电可靠性。原厂样本来源见 [硬件分析记录](../BL2-HARDWARE.md)。
