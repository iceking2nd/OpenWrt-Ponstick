# PRX126 SFP RAM U-Boot

目标是原厂 SFP 的 DDR 466 MHz 档。基于 U-Boot 2024.01，MIPS32r2 大端，依赖前级已经初始化的 DDR、CPU、缓存和 UART0。仅供 RAM 二级控制台离线验证，不能写入 mtd0 或当作 sysupgrade 使用。RAM 控制台本身不做 DDR 训练，不含网络、NAND 或持久环境。冷启动使用下文独立的 BootROM 记录和原厂交接脚本。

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

## SFP 466 MHz 冷启动与双核交接

本版复用 PRX126 SFP 原厂 BootROM、SPL 和 U-Boot 的 UBI、secboot 及 bootm。冷启动路径与 RAM 诊断控制台相互独立。没有替换原厂 SPL，也没有把脚本写进原厂默认启动环境。

1. 从 sfp466.rom 编译出 out/sfp466.ddr，含 212 对大端操作字和 8 字节记录头，覆盖 PLL、控制器、PHY、DFI 及训练序列。保留重复项、低位操作码、等待记录和末尾标记，由 BootROM 解释。不能直接转换成一系列 32 位寄存器写入。编译器校验整段 SHA256，拒绝错误的频率或时序。
2. 给 cold.py 提供本地 SFP mtd0 后，重建 out/sfp466.prefix。保留原厂首部、SPL、后续记录和填充，验证前 0xf800 字节与基准一致，校验后续主镜像的两项 CRC。这个前缀缺少主镜像，不能单独启动或刷写。EVA 备份会被拒绝。原厂二进制不纳入源码或压缩包。
3. out/handoff.scr 是供**原厂 U-Boot** 使用的可选 legacy script。上层先确定 active_bank。脚本只接受 PRX126_SFP_PON 及预期 loadaddr，复用 switchbankA/B，并校验三个卷名。按原厂顺序挂接 system_sw，读取 Bootcore，调用 secboot load_os，成功后才读取同槽内核、组装启动参数及调用 bootm。脚本不执行 select_image、saveenv 或 reset。它不处理待激活槽，不能直接替代升级选槽流程。镜像 CRC 检查在离线工具中进行，运行时依赖原厂加载器返回值。脚本自身的 RAM 地址须避开各加载区。
4. 4KEc 运行开源 Bootcore 并进入 WAIT。两个 interAptiv 物理核分别从 CPU0 和 CPU2 进入 Linux。沿用内核 522-lantiq-prx300-enable-cps-smp.patch 的 U6 路径。保留 DDR 低 128 KiB 的 SPL 和邮箱，避免重新复位 Core 1。CPU2 发布就绪状态 8，邮箱命令区位于 0xa0000168，命令 1 后接动态 CPS 向量，使用 GIC 共享中断 201。CPU3 的 MPEFW 分工不变。

### 验证步骤

在上文 ./build.sh 完成后执行以下命令。

```sh
python3 cold.py "$D/prx126-sfp-pon.mtd0.bin"
cmp -n 63488 out/sfp466.prefix "$D/prx126-sfp-pon.mtd0.bin"
python3 test_cold.py "$D/prx126-sfp-pon.mtd0.bin" "$SYSUPGRADE"
```

本地 SFP EROFS 升级包的测试结果如下。

- 22 个 shell 用例验证两个槽的调用顺序、错误板型、无效槽、混槽、挂接与读卷失败、加载失败及 bootm 返回。mock_uboot.sh 用 /bin/sh 模拟命令返回值，未运行原厂 Hush 或 secboot。对 DDR、SPL、主镜像及 Bootcore 头和载荷的破坏测试均被离线工具拒绝。
- Bootcore 在独立 Unicorn 实例执行到 0x88000068。CPU0 从内核 0xa0020000 跳到 0xa093c3ec。CPU2 从原厂 SPL 的 0xa00025f0 执行到 WAIT，空命令重新等待，启动命令跳转到测试向量，再进入真实内核的 mips_cps_core_boot 0xa0042580。内核入口地址由测试包解析，随构建变化。
- 模型提供发送端、唤醒事件、测试向量及一致性寄存器值。两条 Linux 路径都停在首次写 SegCtl0 前，交叉比对后续 EVA 地址映射代码。各阶段分别测试，未验证硬件训练、电气时序、实际 GIC 投递、缓存一致性或 Linux CPU online。这里的 EVA 地址映射与 EVA 板型名称无关。

## PRX126 SFP 拔插计数与 A/B 故障回退

计数功能随 OpenWrt 的 prx_bank_commit 安装，不需要改写 mtd0。它只覆盖原厂自动执行 bootcmd 的路径，独立的 handoff.scr、手动 run flash_flash 和到达 bootcmd 前的掉电都不会计数。冷拔插、看门狗和软件重启都会触发自动启动，计数器记录连续未确认的启动尝试，无法区分复位来源。

- 首次健康启动后，服务核对 SFP 板型、原厂 bootcmd、flash_flash 和 select_image 的选槽逻辑，批量安装环境宏。已有自定义 bootcmd 保持原样。初次安装前仍由原厂升级试启动保护。
- 已确认槽的启动次数依次保存为 1、2、3。第 4 次自动启动通过 img_activate 试用另一个 img_valid=true 的槽，由原厂 select_image 负责保存并清除一次性选择。无效备用槽不会启动，计数停在 3。两槽共享 rootfs_data，切换无法修复共享卷本身。
- START=99 阶段要求 /overlay 已读写挂载 UBIFS、ubus 系统接口和 netifd 能响应、内核根槽与 active_bank 一致且没有待执行的 img_activate。满足后同一批提交 commit_bank、记录 prx_slot、清零 prx_tries。无需 O5 或 PPPoE。失败时保留未确认状态，等下一次重启，不主动触发复位。
- 试用槽启动失败后，下次返回最后确认槽。推荐两槽都运行含该服务的版本。旧系统可能无法确认试用或继续计数，prx_slot 限制了计数的适用槽。自带 sysupgrade 在修改备用卷前先将其标为无效，升级完成才重新标为有效并回读选槽信息。外置刷写工具不走此路径。
- 正常计数启动通常写环境两次，分别由 U-Boot 保存次数和 Linux 清零。原厂使用两份冗余 NAND 环境，仍存在擦写损耗及写入中断风险。手动中断串口自启后可用 run flash_flash 跳过本次计数。

系统内查询状态

```sh
fw_printenv bootcmd prx_enable prx_slot prx_tries active_bank commit_bank img_validA img_validB
logread -e prx_bank_commit
```

已安装后可用以下命令停用计数。恢复时将第一行的 0 改成 1，保留第二行清零。

```sh
printf 'prx_enable 0\nprx_tries 0\n' | fw_setenv -s -
```

离线回归在 PRX300 仓库根目录运行。需要 qemu-mips、构建树的 MIPS root-lantiq 和包含原厂 mtd1.bin、mtd2.bin 的备份目录。

```sh
python3 prx126/test_bootcount.py "$D/001_backup"
```

测试只写临时副本。通过 QEMU 运行固件中的 fw_printenv 和 fw_setenv，用主机 shell 模拟 Hush 和 saveenv 的状态变化。未模拟 NAND 擦写中的掉电、原厂 Hush 解析器及看门狗硬件。
