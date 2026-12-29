# XS-010S-Q 本机 PPPoE 测试

## 系统内选槽与交替升级

适用机型为 Nokia XS-010S-Q 的 6+40 MiB 双槽布局。运行槽由内核
cmdline 和 /rom 的实际设备共同确认。A 使用 mtd2/3/4，B 使用 mtd5/6/7。
sysupgrade -T 只检查，不更改启动环境。正常 sysupgrade 在 A 运行时更新 B，
在 B 运行时更新 A。升级只写备用内核和根文件系统，保留已检查的 DTB。
校验回读摘要并同步目标槽的待恢复配置后，最后提交下一次启动选择。
丢失电源或环境写入失败时应由串口确认选槽，没有自动健康检查回滚。

- saturn-slot status 显示新版明确指定的下次启动槽。原厂动态命令不猜测。
- saturn-slot A 或 saturn-slot B 仅选择另一个已配对的 OpenWrt 槽，
  不立即重启。手动选择检查布局及镜像头，不能替代刷写时的完整 SHA-256
  校验。LuCI 闪存页专家模式可设置下一次启动槽。
- Linux 使用独立的 /lib/upgrade/saturn.env，指向 mtd1 和 mtd11。
  在实机上只写第二份时 fw_printenv 看到新值，但 U-Boot 又从第一份恢复
  原值。两份均写为 process0 后，B 自动重启进入 A。用 fw_setenv 批量写入
  bootcmd 和 more_args，逐次检查，比较两份环境的 CRC 和数据，允许第
  5 字节的 NAND 代号不同。保留原 process、process0、process1 和 img_*。
- CIG XE-99S 模组的原厂 U-Boot 2015.04 只从 mtd1 读取 4 字节头的单副本
  环境，mtd11 则是 5 字节头的冗余副本。platform.sh 现在自动识别这种
  mixed 布局：用临时的单设备与同设备双行 fw_env 配置分别校验并比较两份
  变量，写入时也分别使用各自的配置保持原生格式。CIG 上 saturn_select
  还会同步 bl33_bootcmd=slotboot A/B，定制 U-Boot 才能把自动启动命令
  指向目标槽。不要在这种布局下手动执行 fw_setenv -c
  /lib/upgrade/saturn.env，它会把 mtd1 转成 5 字节头，导致原厂 U-Boot
  回退到默认环境。saturn-bootok 也改走同一双副本写入函数清除
  upgrade_available 和 bootcount。
- 启动后 U-Boot 可能更新 img_executed 等运行状态。旧版固件仍按该版本
  自身的 sysupgrade 行为执行，安装新版前需留意串口恢复入口。两槽共用
  同一个 overlay，手动回退不会恢复历史配置。
- 2026-12-23 的 11.33 保留配置测试，原 B 更新 A 后，确认 35 个配置文件
  全部暂存成功。A 首次进入 31:4，34 个文件一致，另一个为正常执行后
  清除的 etc/uci-defaults/10_disable_services。O5 约 62.80 s，第一条
  L2FE 规则约 228.07 s。A 为旧版过渡镜像，未内置选槽工具，下一次升级
  使用内存中临时挂载的新版升级脚本。

### B 槽启动故障与修正版

A 升级到 B 后自动进入 EROFS 31:7，挂载 rootfs_data 后停在
约 27.05 秒的 procd ubus 阶段。旧 B 包摘要前缀为 fa6092b031023bd9，
请勿再用。构建时新增 sbin 目录继承了 0700 权限。procd 降权到 ubus
用户后无法穿过该目录执行 ubusd。构建阶段现显式设置目录为 0755。
运行 sh tests/saturn/check-rootfs.sh 可检查两种成品的目录和程序权限、
升级脚本及 LuCI 组件。11.33 已从 A 备份 B 后仅更新 mtd7，原 mtd6 内核与修正版一致。
修正版根镜像回读 SHA-256 为 ddf5366a42f1dd9dbd8ccf517e0f0b53574f30266cc6d91b6c47c30bfa5f91e4。
经 RAM U-Boot 的 slotboot B 进入 EROFS 31:7，确认 /rom/sbin 为 0755，ubus 正常。

恢复时在远端串口中断自动启动，按下文“串口临时启动 A”操作。
当前 A 为 SquashFS。先确认 /rom 为 31:4、管理地址和配置正常，
保留机外备份，保持 A 可启动，再从 A 更新 B。临时引导不会更改默认槽。

### config_restore 与共享卷重建

目标槽首次启动时，preinit 检查 saturn-pending、根设备和实际挂载。
新版暂存包先核对 SHA-256，旧版仅暂存 upper 时在内存打包。
两者均在内存试解包。仅对 20 MiB Userdata 上唯一的动态卷
ubi0_0 rootfs_data 执行卸载、删卷和按可用空间重建，再恢复配置。
-n 使用空配置。普通重启和进入非目标槽不触发重建。
原厂 userdata 和旧 Intelligent 沿用目录恢复。此过程不格式化整个 mtd8。

串口应先出现 config_restore: backup checked in RAM，再出现
config_restore: rebuilding ubi0:rootfs_data 和 config_restore: rootfs_data restored。
删卷至恢复完成期间，设备上的备份仅在内存中，断电可能丢失配置。
若提示 FAILED 并使用临时配置，应在重启前导出配置，检查 UBI 和挂载状态。

### Nokia 原厂 U-Boot 网络限制

nokia_backup_0 与 nokia_backup_1 的 mtd0.bin SHA-256 均为
`2de6433ad786cce81cc15efdb1ed6f10085dc773d9d95693f99353961ae8e9e9`。
原厂版本为 U-Boot 2015.04 (Jul 24 2020) Saturn-ASIC。两份程序位于
mtd0 文件偏移 0x3b378 和 0x11b378，长度 0x44150，逐字节一致。
backup_0 的 mtd1 和 mtd11 中 128 KiB 冗余环境 CRC 均通过，
ethact=Saturn-ASIC，active_port=3，ipaddr=192.168.1.2/24，
serverip=192.168.1.128。以上是备份值，当前值需以串口为准。

第一份网卡初始化在文件偏移 0x5dd08 至 0x5dd10 判断
`(unsigned)(active_port - 3) < 2`。变量缺省时取 4。其余值进入
错误分支，提示 Please change active_port to 3 or 4，随后返回 1。
后续代码为 3 和 4 分别选择 GE PHY 地址 1 和 5。Linux 驱动
ca_saturn_eth.c 使用 XFI1 端口 6，实机 Linux 曾报告 10GBASE-R Link Up。
虽然 U-Boot 有 ping 和 tftpboot 命令，现有端口选择流程无法选中 6。
仅修改 IP 或放宽端口检查无法证明 XFI SerDes 和收发路径可用。

恢复 11.33 优先使用下文“串口临时启动 A”，无需 TFTP。进入 A 后
检查 /rom 和 eth0 链路，在 Linux 中通过网络传输升级包。
若需核对现场环境，串口只读命令为
`printenv ethact active_port ipaddr serverip netmask gatewayip`。
不要写回 mtd0 或保存临时环境。原厂 upd 和 spinand_upd 脚本把
下载与擦写串联，下载失败仍可能擦写，禁止用它们测试网络。

## 管理地址与首次启动

Saturn 与 PRX126 共用 OpenWrt 首次生成的静态 LAN 默认地址
192.168.1.1/24。Saturn 使用 eth0，板级 no_bridge 选项仅跳过单口
自动建桥。删除 99_saturn_network，不再删除首个 device、覆盖地址、
网关或 DNS。保留 /etc/config/network 升级会保留原来的设置。
首次安装或清空配置时若路由器也是 192.168.1.1，请先隔离管理链路。
下文 192.168.11.33 和 192.168.11.1 是历史实测环境示例。

常驻卸载从 network.wan.saturn_lan_peer、network.saturn_mgmt.gateway、
network.lan.gateway 依次取首个已配置的下游 IPv4 地址。若管理网关并非
实际下游路由器，应显式设置 saturn_lan_peer。未配置地址或 eth0 尚无
对应有效 ARP 时保留软件转发。手动诊断流和现网测试脚本仍使用实验网地址。

tests/saturn/network.sh 在 OpenWrt 的临时 UCI 目录验证首次地址、
已有配置保留、下游路由器优先级与普通 LAN 默认建桥。已在 11.33
运行临时测试，未修改运行配置。两种镜像解包均确认旧脚本已移除。


本版本为实验固件，默认维持光棒透传。启用后，指定单播 GEM 经 PDC
进入 L3FE 保留原包，再由 L2FE 按下行 VID 送 CPU0。驱动按 802.1Q VID
和 PPPoE EtherType 过滤，去掉单层标签后交给
`ponwan`。上行由驱动补回 VID，使用 GEM 槽位和 T-CONT 对应的 PUC 队列。
Linux 负责 PPPoE、IP 转发、IPv4 NAT 和可选的 Netfilter 软件流量卸载。
未实现 HashLite 路由或 NAT 卸载。不能按二层线速估计本机拨号的吞吐量。

## 现网与范围

| OLT VID | GEM ID | 原路由器 VID | 本机拨号启用后 |
| --- | --- | --- | --- |
| 45 | 1024 | 45 | 继续桥接 |
| 43 | 1536 | 43 | 继续桥接 |
| 111 | 1792 | 4 | ponwan 上的 PPPoE |

此处的 1792 是 OLT 的 GEM ID。内核槽位由 omcid 动态分配，不能将它写成 4。
仅支持一个独占的单标签单播 GEM。共享 GEM、QinQ 或 IPoE 不应启用此配置。
板上 `eth0` 必须保持开启，负责共享的 DMA 和 NAPI。没有额外启动 DHCP 或 RA 服务。

## 切换前

先在维护窗口确认有可用的串口或独立管理通道。保留原有固件和网络配置。
停止路由器的 wan3 拨号，保留该接口配置供回退。光棒管理地址仍为
192.168.11.33。下游使用 192.168.11.0/24 管理链路时，需将需要走光棒的
流量送往 192.168.11.33，避免路由器和光棒互指默认路由。不要把 LAN 和 WAN 桥接。

在光棒 LuCI 网络接口中为默认禁用的 wan 配置本地 PPPoE 账号。
不要将口令提交到仓库。如升级保留了旧的 wan，首次启动脚本会保留它。
检查 wan 已加入防火墙 wan 区，启用 masquerade 和 mtu_fix，并核对 lan 到 wan 转发。
确认运营商实际下发的 GEM 和 VID 符合上表。以下示例假定原管理网关为
192.168.11.1，管理客户端位于 192.168.1.0/24。先记录原网关和防火墙设置。

```sh
uci set network.saturn_mgmt=route
uci set network.saturn_mgmt.interface=lan
uci set network.saturn_mgmt.target=192.168.1.0/24
uci set network.saturn_mgmt.gateway=192.168.11.1
uci -q delete network.lan.gateway
uci set network.wan.device=ponwan
uci set network.wan.proto=pppoe
uci set network.wan.pon_gem=1792
uci set network.wan.pon_vid=111
uci set network.wan.ipv6=auto
uci set network.wan.mtu=1492
uci set network.wan.auto=1
uci commit network
uci set firewall.@defaults[0].flow_offloading=1
uci set firewall.@defaults[0].flow_offloading_hw=0
uci commit firewall
/etc/init.d/network reload
/etc/init.d/firewall restart
/etc/init.d/saturn-pond restart
```

重新加载 PON 会短暂影响所有业务。修改网络中的 pon_gem、pon_vid 或 auto
后需要重启 saturn-pond 才重新分配业务。IPv6 前缀委派和下游地址分配还需按实际网络配置。

## 验收与回退

```sh
cd /sys/class/saturn-pon/pon0
cat onu_state wan_service tcont gem svc_rule l3fe
ip link show ponwan
grep ponwan /proc/net/dev
ifstatus wan
ip route
ip -6 route
```

确认 O5、wan_service 槽位非零且对应 GEM 1792，svc_rule 中 VID 111
显示 wan，43、45 仍显示 uc。检查 ponwan 收发计数、PPPoE 会话、IPv4/IPv6
默认路由、管理网回程以及另外两条业务。用下游客户端测试双向 TCP 和 UDP。
若内核导出 /proc/net/nf_conntrack，可查看已建立的转发流是否带 OFFLOAD。
仅有流量计数或软件 OFFLOAD 不代表硬件 NAT 命中。

回退时先在光棒执行 ifdown wan，把 network.wan.auto 改回 0，
还原原管理网关及防火墙配置，移除本次创建的 saturn_mgmt 路由并提交。
重新加载网络和防火墙，重启 saturn-pond，确认 4 ↔ 111 恢复 uc，再启用路由器 wan3。

## 原厂模块核对记录

参考 4.14.172.saturn2-sfu-r2.1.3.0 的 ca-ne.ko，Build ID
`78a4c3d12fd0bbf517096172db26678ff62aeef0`。以下为 NE 相对偏移。

| 偏移 | 函数 | 已确认用途 |
| --- | --- | --- |
| 0x3500 | aal_l3pe_pppoe_cfg_set | PPPoE 全局格式 |
| 0x3504 | aal_l3pe_pppoe_ipv4_prot_set / ipv6_prot_set | 低、高半字分别对应 PPP IPv4、IPv6 协议号 |
| 0x3d04 起，步长 12 | aal_hashlite_profile_set | 每个配置三字 |
| 0x3dac、0x3de4 起，步长 4 | aal_hashlite_action_group_get | 两组 14 个动作组掩码，低 24 位 |

hashlite_profile_init 和 ca_hash_flow_add 使用的常规动作掩码 0xfc200
只包含组 9、14 至 19。hashlite_action_dump 中另外的掩码才涉及
L4 端口、IP 改写或 TTL 与目的 MAC。仍需确认多阶段动作如何组合、PPPoE
会话和出口 MAC 如何关联、异常包如何回 CPU，以及流表老化、会话撤销和
双向命中计数。驱动没有启用硬件查表。

在源码根目录运行 `tests/saturn/run.sh` 可重复主机侧测试。它不会连接设备。

## HashLite 动作验证

原厂 ca-ne.ko 静态配置中，profile 0 的两组动作分别为 0xce900、
0xfc200，profile 12 的第一组为 0x2817e。启动时配置可能覆盖这些值。
在 11.33 的测试内核中，两组各 14 个掩码均为零。

| 动作格式 | 已验证字段 | 验证范围 |
| --- | --- | --- |
| 0x2817e | 目的端口起始位 0、源端口 17、目的 IPv4 34、源 IPv4 164，各字段首位为有效位 | 正向 SNAT 与反向 DNAT |
| 0xce900 | TTL 控制 0、目的 MAC 20、目的端口组 129、控制组 148 | MAC 字节序、出口 ID、掩码和 T2 至 T5 字段 |

可用本地原厂模块和 OpenWrt MIPS 工具链进行交叉验证。脚本固定校验模块
SHA256，在临时目录中提取 hashlite_action_dump 的指令，将 printk 重定向
到测试回调，由 qemu-mipsel 比对解码值。仓库不包含原厂模块。

```sh
python3 tests/saturn/vendor-check.py /path/to/ca-ne.ko
```

原厂默认容量模式 0 使用 1024 个 384 位动作槽。NE 偏移 0x3e64 为间接
访问寄存器，低半部选择值为 0x3000 加槽号，高半部另置位 10。每半部的
六个字从 0x3e7c 到 0x3e68 逆序传输。模式 1 使用 2048 个 192 位槽，
不能套用本测试。

在 11.33 旧内核上通过 reg_rw 单独验证了槽 1023。两半写入 SNAT 样本后
逐字读回相符，恢复的 12 个原始字也全部相符。新驱动提供同一流程的手动
自检，仅在维护期间使用，不能与其他寄存器操作并行。自检要求 L3FE 保持
透明配置、动作掩码和相关控制寄存器为零、目标键为空。它不会创建匹配键、
切换流水线或发起拨号。若返回错误，检查内核日志中的恢复状态后再操作。

```sh
cd /sys/class/saturn-pon/pon0
cat l3fe
echo action > l3fe_selftest && echo PASS
```

自检不能验证 TTL 命令的实际语义、PPPoE 封装、校验和更新、命中或吞吐量。
当前仍由 Linux 转发，hw_nat=0。

## 诊断 PPP 协商

在 OpenWrt 源码根目录交叉编译诊断工具，上传到光棒临时目录，在拨号前执行。
工具运行 65 秒。内核套接字过滤器丢弃 PAP、CHAP 和 EAP。LCP（c021）、
IPCP（8021）、IPv6CP（8057）保留帧首 26 字节，输出方向、协议、Code、
Identifier 和 Length。其他 PPPoE 会话帧仅保留前 22 字节，用于报告方向、
协议号和 PPPoE 长度，不记录 IP 载荷。

```sh
export STAGING_DIR="$PWD/staging_dir/target-mipsel_mips1_glibc"
staging_dir/toolchain-mipsel_mips1_*/bin/mipsel-openwrt-linux-gcc \
  -Os -s -Wall -Wextra -o /tmp/saturn-ppp-phases tests/saturn/ppp-phases.c
```

本机测试中，O5 与 LOID 成功后曾等待约 3 分钟才收到完整业务配置。
以 svc_rule 和实际的 ponwan carrier 为准，等待期间不要反复重启服务。

## VLAN 111 实机记录

直接通过 PDC 旁路送 CPU 时，预期的下行 LCP 被报告为 0x0021，协商超时。
改用保留原包路径后，LCP、认证、IPCP 和 IPv6CP 均通过。实测使用旧测试内核
和临时下行分类项 34。新内核预留分类项 32，仍需冷启动验证和 OMCI 重同步测试。

手工运行 pppd 时，要将实际的 PPP 接口加入防火墙 wan 区，确认 IPv6
入站规则允许 RA 和 DHCPv6 应答。仅将 ponwan 加入该区时，测试只取得链路本地地址。
临时加入 ppp-test 后收到 RA、全局地址和 DHCPv6-PD，访问公网 IPv6 目标
3 发 3 收。IPv4 ICMP 载荷 56、1400、1464 字节分别收到 4/5、5/5、5/5。
这些测试从光棒本机发起，未覆盖下游转发、NAT、前缀分发或硬件流表命中。

## 不同固件的流表接口

另一份 MIPS 固件（ca-ne.ko Build ID 为
`3ee9167d81d2e99c6b8376e99183db7cd05a381a`）附带两组 IROS 示例。
`aal/hash/add_hash_v4_lan2wan.tcl` 通过 aal_hash_add 指定源地址和端口改写。
`aal/hashlite/add_hash_v4_lan2wan.tcl` 使用邻居掩码和静态老化值 15，
其 L3_GENERIC 为 0xc2900，与当前解码器的 0xce900 不同。示例设置 TTL
命令 1、目的 MAC 和 metadata word 1，没有启用源地址改写。
两份模块的符号表中都未找到 aal_hash_add 函数。不能假定这些示例在
CA8271S 上可以直接执行，也不能将 Main Hash 的内存布局用于 HashLite。

## HashLite 匹配键与表项自检

`ca_saturn_hl_key.h` 构造 92 字节解析向量和 28 字节掩码。测试向量包含
TCP 或 UDP 的地址、端口、IP 版本、协议、PPPoE 会话 ID 和入口 LSPID。
地址按低字在前的主机序提供。只处理已经选好字段的向量，不能把原始报文
直接作为输入。光棒上行的 VLAN 隔离、分片、TCP 控制包和异常包仍需在
进入查表阶段之前处理。当前没有将测试掩码绑定到生产流量。

对照脚本还会运行原厂 hash_value_calculate 与 reverse_n。它将 1024 组
合成输入送入两份实现，逐字节核对屏蔽后的匹配键，再比较 32 位匹配值和
16 位槽组选择值。该检查不验证芯片解析真实报文时是否生成相同的输入。

在 1K 模式中，选择值的位 9 至 14 指定 64 组中的一组，每组有 16 个槽。
先检查整组是否已有同一匹配值，再选第一个空槽。零匹配值、重复或满组
均拒绝分配。表项老化值每槽 4 位，每组两个字。对同组的更新必须串行。
手动 entry 自检只在该组两个老化字均为零时执行。

```sh
cd /sys/class/saturn-pon/pon0
echo entry > l3fe_selftest && echo PASS
```

在 11.33 旧测试内核上使用 reg_rw 复现了这一流程。样本的匹配值为
0x5faf57be、选择值为 0xefc2，对应第 55 组首槽 880。查表关闭时写入
DNAT 动作、匹配值和老化值 7，每项均读回一致。随后按老化、匹配值、
动作顺序恢复并核对原值。新内核的 sysfs 入口已编译，仍待启动验证。
此测试不测定时老化、报文命中、硬件校验和更新或 PPPoE 封装。

## L3FE 入口与 PPPoE 出口

在 11.33 上读取 STG0_CTRL 得到 0x000c7c7f，位 0 为 1，使用 LPB 索引表。
通过 0x33b8 和 0x33bc 读取的 64 个索引都指向 LPB 0。四组 LPB 配置
相同，LSPID 为 24，默认 LDPID 为 25，T1 为 0，T5 为 15。入口索引共用
一组配置，不能直接改变 LPB 0 来测试单条业务。默认 LDPID 只反映
入口寄存器配置，不能证明 HashLite 未命中时会自动保留原包或回到 CPU。

新驱动提供单独的只读入口诊断。inputs 的第 n 位表示索引 n 引用该组。
仅在 STG0_CTRL 位 0 为 1 时使用此表解释入口。读取会操作间接读选择器，
不会提交映射更改。常规 l3fe 状态查询不操作该选择器。

```sh
cd /sys/class/saturn-pon/pon0
cat l3fe l3fe_ingress
echo egress > l3fe_selftest && echo PASS
```

出口接口表有 64 项，每项 3 个字。间接访问地址为 0x3000，软件字 0、1、2
依次对应 0x300c、0x3008、0x3004。手动自检要求透明转发配置、HashLite
未启用且槽 63 为空。维护时还应确认没有其他模块引用该槽。测试用的
会话 ID 0x1357 为合成数据。使用旧内核 reg_rw 已读回以下两个样本，
并验证原始三字恢复为零。新内核 sysfs 路径尚待启动验证。

| 样本 | 字 0 | 字 1 | 字 2 |
| --- | --- | --- | --- |
| VLAN 111、TPID 编码 0、PPPoE set、LDPID 32 | 00010000 | afa01bc0 | 08200026 |
| 无标签、PPPoE clear、LDPID 6 | 00010000 | 01000000 | 01a00000 |

QEMU 使用原厂 fe_l3e_if_tbl_entry_print 的字段提取指令检查 0 至 65534
的全部会话字段值。零值用于清除动作，65535 在编码前拒绝。路由动作通过
组 8 设置 l3_egress_if_vld，通过组 13 写入 MDATA word 1 的低字节。
原厂动作解码器确认了有效位、写掩码及接口编号的编码。真实报文是否选中
该接口、TPID 对应的 EtherType、封装结果和未命中回退都还需验证。

## DMA 入口限制及失联记录

原厂 ca_ni_virtual_instance_alloc 通过 aal_ni_hv_glb_internal_port_id_cfg_get
读取 NE 0x41c8 的高字节。11.33 读值为 0x0400007e，对应 dma_l3fe 掩码
0x04。当前驱动只初始化 VP0，不能仅凭清除 HEADER_A 的 fe_bypass 位
断定 CPU 发出的帧进入 L3FE。原厂 aal_ni_set_dma_lso_base_depth_addr
按 0xa0 字节步长计算队列配置地址。该信息不能单独证明备用 VP 可用。

在旧测试固件上按错误的 0x100 步长推算 VP2，发起对 0xb400a300 的
读取后设备失联。串口日志最后一条为运行时间 2757.782901 秒时读到
0xb40033b4 = 0x18100190。未见 0xb400a300 的读回记录，也没有异常栈。
reg_rw 在 readl 返回后才打印，因此日志与读操作挂起相符，无法单独确认
总线故障。不要在旧固件重复操作。v6 测试内核在 reg_rw 进入 MMIO 前
拒绝整个 0xb400a000 至 0xb400afff 窗口的读写，正常网卡驱动仍可操作
已知寄存器。tests/saturn/reg-guard.c 在模拟 MMIO 下覆盖所有对齐地址。
l3fe_ingress 使用已确认的 NI 配置寄存器报告 DMA 掩码和当前 TX VP。

## 检查回滚看门狗修复是否进入镜像

启用了 Quilt 的增量编译树可能保留旧的 arch/mips/cortina/setup.c。
本次本地编译树中缺少提交 5d11e2e508 的早期看门狗停止操作。已同步源文件，
并重新生成 v7 测试内核。v6 不通过以下检查。使用本次 GCC 的 MIPS-I 指令
序列检查最终镜像，若更换工具链导致序列变化，应复核 plat_mem_setup 的反汇编。
检查不会连接光棒，也不会触发任何硬件操作。

```sh
python3 tests/saturn/check-kernel.py \
  build_dir/target-mipsel_mips1_glibc/linux-cortina_saturn/linux-6.18.68 \
  bin/targets/cortina/saturn-glibc/*kernel-uImage.bin
```

脚本对照平台源文件和准备好的内核树，检查 uImage 的头与数据 CRC，
再用同次编译的 System.map 定位 plat_mem_setup，核对启动时向 WDT_CTRL
写零的调用。重启函数也会操作看门狗，只在整个文件内搜索地址无法区分两者。
该检查不能确认 U-Boot 是否实际开启了回滚看门狗，也不能确定历史复位原因。

## v7 实机验收

在临时启动的 mtdblock7 上，板载共享 overlay 覆盖了四个新版文件。测试期间
将 /rom 下的 /etc/init.d/saturn-pond、/usr/sbin/omcid、/usr/bin/saturn-pon-ctl
和 /usr/sbin/saturn-pond 绑定到对应路径，重启 PON 服务并核对运行中 omcid
与 ROM 文件一致。绑定仅在本次启动有效。未将拨号凭据写入 UCI 或固件。

v7 内核的 action、entry、egress 三个自检入口均执行成功。启用 WAN 后，
OLT 重新下发业务表，规则 0 自动接管 111，另两条保持 uc。未使用 reg_rw。
临时 PPP 会话通过 IPCP，收到 RA、IPv6 全局地址和 DHCPv6-PD。IPv4
公网 ICMP 载荷 56、1400、1464 字节各 5/5，IPv6 公网 ICMP 3/3。
ppp-test 设备收发丢弃均为零，底层 ponwan 观察到 7 个 TX 丢弃。该计数
合并了协议过滤和发送失败，暂时无法区分原因。测试期间 hw_nat=0。

从源码目录执行以下只读检查，按实际状态二选一。等待 OLT 配置完成，
不要在重新注册期间以空表判断失败。脚本仅适用于本站点的临时启动。
它检查配置，不能代替客户端收发或硬件命中验证。

```sh
ssh -T root@192.168.11.33 'sh -s ponwan' <tests/saturn/check-live.sh
ssh -T root@192.168.11.33 'sh -s bridge' <tests/saturn/check-live.sh
```

## 双向 IPv4 NAT 表项与在线回放

ca_saturn_hl_pair.h 使用连接跟踪的原始和应答元组。上行改写为应答元组
的目的地址及端口，下行恢复原始源地址及端口。仅支持 TCP/UDP 单侧 SNAT。
同组的两个方向共用一次老化字更新。写入前保存两个空槽的动作，先提交动作和
老化值，再按下行、上行顺序写入匹配值。恢复顺序相反。要求持有驱动锁、
查表和老化均关闭。此操作不能直接用于活动表。

驱动新增 pair 自检，WAN 路径已分配时拒绝运行。仅在维护环境下、确认使用
包含该入口的新内核时执行。测试用合成元组，退出时读回核对恢复结果。
若返回 EUCLEAN，应停止后续表操作并检查内核日志。

```sh
echo pair > /sys/class/saturn-pon/pon0/l3fe_selftest
```

tests/saturn/hl-live.c 是独立只读程序。按上文诊断工具方式交叉编译，
添加 -Itarget/linux/cortina/files-6.18/drivers/net/ethernet/cortina。
在光棒运行时要求 ponwan 上仅有一个 PPPoE 会话，ppp-test 已有 IPv4，
且连接跟踪中仍有 192.168.11.1 经光棒访问 223.5.5.5 的 TCP 和 UDP
应答记录。允许已结束但尚未回收的连接，仅用于回放。使用实际 SID、IP、TCP/UDP 端口、
ponwan 和 eth0 的 MAC、PPPoE 对端、下游 ARP 邻居及当前 WAN 槽位。
逻辑入口假定为 25 和 24，出口接口号暂用 62 和 63。程序不输出会话详情，
读取 l3fe 状态，不写硬件表。

v7 上回放 TCP 和 UDP 各一条成功。下游测试 ICMP 5/5，DNS over HTTPS
返回 200。当前上网仍由 Linux NAT 转发。现有 LPB 输入全部映射到同一项，
尚需确认上行进入 L3FE 的路径、改写与路由动作组合、异常回退、连接撤销和
硬件命中计数。不得将回放或 SRAM 读写通过作为卸载成功的依据。

## 单槽 IPv4 NAPT 与 PPPoE 出口联合自检

`ca_saturn_hl_path.h` 生成候选掩码 `0x0ded2e`。使用组 1、2、3、5
省略 IPv6 高位，在组 8、11、13、14、15、18、19 的路由动作中加入组 10
和 16。上行向 PPPoE 对端改写，目的逻辑端口为 32 + T-CONT - 1，
pol_base 取 GEM 槽位。下行目标为端口 6，去掉 PPPoE 和 VLAN。
两个方向各用一个动作槽和一个 L3E 接口。TTL 命令 1、pol_en 值 1、
组 10 按源 MAC 解释、TPID 编码 0 和入口端口号都属于待验证参数。

两份模块的 __validate_action_group 在 QEMU 下对该掩码均累计 358 位，
接受 384 位模式，拒绝 192 位模式。该检查只确认位宽与容量。原厂动作打印
函数没有此组合的解码分支。以下命令按 Build ID 顺序传入两个原厂模块，
第二个参数可省略。

```sh
python3 tests/saturn/vendor-check.py /path/78a4c3d1/ca-ne.ko /path/3ee9167d/ca-ne.ko
```

两份 aal_port_init 都将非深队列逻辑端口 25 映射到物理端口 13。
78a4c3d1 的 ARB 访问和数据寄存器为 NE 0x165c、0x1660，3ee9167d
则为 0x1650、0x1654。本驱动沿用已用于 CPU 和 PON 的后一组。
ELPB[25] 在已有值上设置位 3。此映射与上行重定向相关，实际输入选择
及查表前 LSPID 还需观察。不能把所有 LAN 帧重定向到此入口。

新内核的 l3fe_selftest 增加 path 模式。仅限无 WAN 配置、无桥接、
无业务规则的维护环境，要求 L3E 62、63 为空，所有 HashLite 动作掩码
为零。保存原值后写入两条 L3E 接口、动作、老化字和匹配键，最后更新
ELPB[25] 和两个 ARB 项。逐次读回并逆序恢复。不会安装 L2 分类入口、
改写 LPB 或启用查表。v7 不含此入口。主机与 MIPS 模拟测试分别覆盖
普通双向表项 105 个和联合路径 135 个故障点。

在线验证使用只读回放工具处理 TCP、UDP 各一条。下游 ICMP 5/5，
DNS over HTTPS 200。此结果仅验证现网软件 NAT 和候选表项生成。
正式卸载还需验证隔离的上行分类、未命中回 CPU、报文校验和、TTL、
MAC 与 PPPoE 封装，再接入流量卸载的安装、老化和撤销回调。

## v8 临时启动与硬件表自检

本次只更新 11.33 的测试内核。RootfsB 的 0x1400000 相对偏移处原为
连续 18 个空白擦除块，每块 128 KiB。写入前核对了分区名、坏块计数、
根文件系统摘要和全 FF 数据摘要。填充后内核长度 0x240000，物理地址
0x4f00000，写后完整读回 SHA-256 为
`6acad5463f43a220b30f359eaf210f0bdcd9a7a87b7e93117c564a827fe3fa46`。
v7 位于 0x4b00000，写后复核 v7 摘要未变。未经检查不能在其他设备
或升级根文件系统后复用这些偏移。刷写整个 RootfsB 可能覆盖两个测试内核。

本次 U-Boot 仅在内存中临时启动，未修改默认启动项。以下命令仅适用于
上述布局。若需临时启动 v7，第三行的 0x4f00000 改为 0x4b00000。

```sh
setenv more_args root=/dev/mtdblock7 rootfstype=squashfs
run setparts setbootargs
spi_nand read 0x85100000 0x4f00000 0x240000
spi_nand read 0x85000000 0x3400000 0x20000
run setdtbargs b
```

启动后核对 mtdblock7 和运行内核符号 saturn_hl_path_pack、saturn_pair_test
与 System.map 一致。停止 PON 服务，关闭 PON 和桥接，确认业务表为空、
WAN 未分配后，action、entry、egress、pair、path 五项实机自检均成功。
自检前后动作掩码均为零，未启用转发查表。本次结果验证了间接表写入、读回
和恢复，尚未验证报文命中。

恢复 ROM 中的 PON 程序并临时启动 WAN 后，O5 和三条单播规则已恢复。
VLAN 111 使用 GEM 槽 4，43、45 显示 uc。经光棒转发的下游 ICMP 5/5、
UDP DNS 有应答、DoH 200。三个协议的回包目的地址均匹配 PPP IPv4 地址，
连接跟踪未显示卸载。真实 TCP/UDP 各回放一条成功。光棒取得 IPv6 全局
地址及 PD，IPv6 ICMP 5/5。ppp-test 无丢弃，底层 ponwan TX 丢弃计数为
7，尚未定位原因。测试路由已撤销，拨号仅在当前会话保持，未保存凭据。

## v8 在线流量核对与本地 profile 开发

v8 的 l3fe 输出中 hw_nat=0 是驱动常量。实际核对还要看动作组寄存器、
连接跟踪和 Linux 转发计数。两个源端口 48372 和 48375 分别向
223.5.5.5 发出 4 次预热和 20 次后续查询。每轮对应一条 UDP 连接，
原向及回向计数各从 4 增至 24，均无 OFFLOAD 或 HW_OFFLOAD 标记。
两轮 Ip.ForwDatagrams 分别从 45 增至 93、从 93 增至 141。
两个方向的所有测试包都经 Linux 转发。没有读取芯片独立命中计数器。

下列命令只适用于本站点。先确认 sample 输出 entries=0，若有旧连接，
换一个 48000 至 48999 之间的未用端口。send 需要路由器 wan3 已关闭，
会短暂把本机 192.168.11.1 到 223.5.5.5 的流量交给光棒。正常退出及
收到 HUP、TERM、INT 时删除临时规则和路由。sample 只读，可在预热后
的五秒间隔内另开终端执行。若出现包数差异，需结合独立的硬件计数器、
实际回包和 NAT 地址验证，不能将丢包或连接过期计作命中。

```sh
ssh -T root@192.168.11.33 'sh -s sample 48375' <tests/saturn/nat-flow.sh
ssh -T root@192.168.1.1 'sh -s send 48375' <tests/saturn/nat-flow.sh
ssh -T root@192.168.11.33 'sh -s sample 48375' <tests/saturn/nat-flow.sh
```

本地新增 profile 维护自检，尚未部署。复用 path 的离线保护和双向表项。
按原厂 hl_mask_table 描述将 28 字节掩码分成 4 字和 3 字写入槽 0。
profile 12、13 各用一个 type-0 元组，将空槽和过期回退指向默认动作
14、15。配置最后发布元组数，撤销时首先清除元组数。上行回退目标 CPU0，
下行保留 LPB 原路径。原厂解码器核对了回退字段。尚未验证真实回退行为。
此入口不重定向 L2 分类，不切换共享的 T1 或全局控制。不应在运行中的
PPPoE 上直接修改这些寄存器。在线卸载仍缺少独立分类、连接安装和撤销、
异常包处理及硬件计数接口。

## v8 在线单流诊断模块

`tests/saturn/live` 仅用于本机 CA8271S v8、对应的内核配置和结构布局。
临时模块由 eth0 的平台设备取得 pon0 子设备，检查驱动名和设备关系，
锁定父设备及 PON 互斥锁。不要在其他内核上按相同版本号直接复用。
加载外部模块会在本次启动留下 Linux O 标记（4096）。

限制为默认 conntrack 区域中源地址 192.168.11.1、目的地址 223.5.5.5、
UDP 源端口 48000 至 48999、目的端口 53 的单个已确认且有应答的 SNAT
连接。要求回复地址匹配 ppp-test，拒绝 DNAT、助手和已有卸载。只允许
同时持有一个连接。Linux FORWARD 钩子按连接对象、方向及设备分类计数，
不修改报文和放行结果。会话 ID 和对端地址来自本机 PPPoE、ARP 信息，
不需要拨号口令。工具只适合短期诊断，不追踪所有邻居或会话重协商事件。

使用已经验证过的表窗口写入两个 L3E 接口、双向动作、老化字和标签，
跳过离线自检的 ELPB 和 ARB 端口重配。全局查表和动作掩码必须保持关闭。
每秒重新检查两条标签和老化值，超时 45 秒、连接过期、接口或业务槽位
失效时撤销。所有写操作均读回验证。撤销失败时保留模块和恢复进度再试。
在 installed=1 期间不应同时运行寄存器调试、自检或变更查表配置。

在源码根目录执行以下命令构建到独立临时目录。测试时已通过 SSH 传入
/tmp/pon-online，未写入闪存。加载前应检查镜像身份和 vermagic。

```sh
out=$(mktemp -d)
sh tests/saturn/live/build.sh "$out"
```

已加载模块时，在路由器执行 nat-flow.sh send 48390 48391。
在预热结束后的间隔内在光棒执行第一行，其他行按需执行。

```sh
sh /tmp/pon-online/flow.sh install 48390
cat /sys/kernel/saturn_live/flow
sh /tmp/pon-online/flow.sh remove
```

本次 v8 实测均在同一个 PPPoE 会话下进行。单流 48387 安装后记录
20 对 CPU 报文，手动撤销成功。48388 与 48389 并发时仅选中 48388，
安装后计入 20 对，45 秒自动撤销。48390 与 48391 并发时在线切换目标，
先后计入 8 对和 7 对。两条连接各收到 24 个回复，Ip.ForwDatagrams
从 285 增至 381。四次安装均已撤销，表项年龄没有变化，内核 oops 数为零。
checks 表示表项读回次数，不能解读为命中数。redirect=0 表示未启用
硬件分类重定向。当前没有硬件 NAT 命中证据，独立的硬件入口和命中计数
尚未接通。

## v8 在线 T1 分类实验

本节更新前面的单流诊断结果。仅在与本机 v8 内核和结构布局一致的
临时模块上测试。默认加载仍不发布分类键，加载时指定 bind_t1=1
才让 flow.sh install 执行完整事务。没有修改启动项或固件。

模块复用现有 LPB 的 T1=0。第一组的键 30、31 使用原厂 type 1
IPv4 格式，分别匹配 conntrack 原向及回向。在五元组之外限定 IP 和
L4 有效、非分片、单播、LSPID 25/24、无标签或 VLAN 111，以及回向
PPPoE 会话号。FIB 120/121 和 124/125 选择 T2 配置 12/13。
T3 至 T5 及 keep_orig_pkt 沿用默认动作。vendor-check.py 用原厂
MIPS 解码逻辑核对了两方向键字段和 FIB 控制位。它无法证明芯片实际
解析出的元数据符合这些条件。

安装前检查所有键、八行默认 FIB、四组 LPB、14 个配置入口和动作组。
实机空闲状态 occupied=18f 表示掩码和两套默认动作的 SRAM 内容非零。
只有在所有入口停用且直接配置寄存器为空时，才保存并暂用这些 SRAM。
先准备 NAT、L3E 和 HashLite 配置，最后发布两个分类键。撤销按相反顺序
执行，先停用分类并等待流水线排空，再恢复配置和原 SRAM，逐项读回。
profile_ops=14、cls_ops=6 和 redirect=1 表示表项已发布。checks 是周期
复核次数。这些字段均不表示实际命中。未切换共享 LPB、L2FE、DMA
或 HashLite 全局开关。

48403 与 48404 的双流实验中，四次预热后仅安装 48403。两个端口各有
20 次后续查询和 20 次应答。目标连接 cpu_up=20、cpu_down=20，
age_changes=0，Ip.ForwDatagrams 从 493 增至 573，手动撤销成功。
48405 与 48406 重测，目标流同样 20 对报文经过 CPU，转发计数从 589
增至 669。43 次周期复核后自动撤销成功，occupied 恢复为 18f。
两轮均未观察到硬件 NAT 卸载。LAN 端口 6 默认仍送 CPU0，未证明上行
会到达 LSPID 25。下行也没有独立的分类或 HashLite 命中计数。

## T1 到 T4 HashLite 的绑定修正（离线）

上节两轮实测使用旧模块。目标 ca-ne.ko 的 l3fe_debug 阶段说明将 T2
标为 Hash，T3 标为 LPM，T4 标为 HashLite。旧 FIB 选择 T2 12/13，
T4 保持 15，无法通过该字段选择已准备的 HashLite 配置。旧回归只检查了
T2 的数值。现在 vendor-check.py 在提供目标模块时还运行 CA8271S 的
模式 1 FIB 解码片段，复现旧值，并与 MCONU4 解码器逐项比较新值。

| 方向 | FIB 首行 | 字 5 | 字 6 | T2 | T3 | T4 | T5 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 上行 | 120 | cfff0000 | 000003ff | 15 | 15 | 12 | 15 |
| 下行 | 124 | dfff0000 | 000003ff | 15 | 15 | 13 | 15 |

T4 选择器位于字 5 的 31 至 28 位，有效位为第 27 位。保留原有
keep_orig_pkt、阶段控制、第二行及未命中动作。仅临时模块在显式选择
bind_t1=1 并安装指定连接时发布这些键。未改动全局查表开关和 LAN 入口。

每次检查现在同时核对两方向标签、四段 NAT 动作和两个出口接口。
全部读回成功才更新 age_up、age_down。初始值均为 7。changes_up、
changes_down 统计相邻采样值的变化次数，age_changes 是二者之和。
旧版本会重复统计每次偏离 7 的采样。t4_bound=1 表示两组配置已发布且
至少一次周期复核成功。它和老化值都不能单独证明硬件命中。

本次仅编译临时模块并执行主机和 MIPS 离线测试。尚未确认入口 LSPID、
全局查表状态或真实报文改写。实测需先核对运行内核与模块结构布局，
保留未选中的对照流，核对双向 CPU 转发、外部应答及撤销后的恢复情况。

## v8 实机 T4 双流复测

11.33 上原模块空闲时替换为 /tmp/pon-online/t4.ko，参数 bind_t1=1。
模块 SHA-256 为 c278733e8e62cce649258debcadc92326434356691e7efc025a12197a63b2e84。
原 saturn_live.ko 保留。未写闪存或变更启动项。两轮都只安装首个端口，
每条流先发 4 次，安装后再发 20 次。

| 目标 / 对照 | 各自成功回复 | 安装后目标 CPU 上行 / 下行 | Ip.ForwDatagrams | 复核次数 | 撤销 |
| --- | --- | --- | --- | --- | --- |
| 48411 / 48412 | 24/24 | 20 / 20 | 669 → 765 | 31 | 手动 |
| 48413 / 48414 | 24/24 | 20 / 20 | 765 → 861 | 43 | 超时自动 |

两轮 t4_bound=1，配置 12、13 的动作掩码均为 0x0ded2e。
两个方向的老化值保持 7。四条连接均为 nat=1、offload=none，
CPU 计数覆盖全部目标报文，未观察到硬件卸载。第二轮读取入口表时
64 个输入均指向 LPB 0，其 LSPID 配置为 24，上行键要求 25。
这无法确定报文到达 T1 时的实际 LSPID。后续应优先验证 LAN 到
L3FE 的入口和 T1 分类结果。两轮临时策略均清除，撤销后 occupied=18f、
err=0，ppp-test 的 ifindex 保持 4，未见内核告警。

### LAN 入口和双向 HashLite 实测

仅限 tests/saturn/live 模块，未启用固件默认卸载。测试使用
bind_t1=1、lan_lspid=6、sdk_ctrl=1、trace_hdr=1，仅对已经建立的
192.168.11.1 指定 UDP 源端口至 223.5.5.5:53 流安装硬件动作。
入口规则精确匹配，LPB 输入 6 和 HashLite 控制寄存器由整个端口或
引擎共享。需要独立管理通道，不能据此认定其他流量完全不受影响。

* L2FE 空闲行 0 选择 LDPID 25，ELPB[25] 使用 0x001c018f，
  两个非深队列 ARB 项使用 13。先将输入 6 指向独立 LPB 1，
  保持 LSPID 6、默认目的 CPU 16，避免回到同一条 LAN 入口规则。
  撤销时先删除入口键，等待流水线排空再还原 LPB。
* 下行实际 LSPID 24、TPID 编码 1。将 procfs 输出的原始会话号
  转换为主机字节序。T1 分别选择 T4 配置 12 和 13。
  HashLite 掩码的 TTL 范围模式必须清零。仅有 T1 命中不足以判定卸载。
* 上行采用原厂 PON 动作的深队列、pol_en=3、选择值 2 和动态 GEM
  槽号。测试槽 4 对应 PE 的 pol=0x13。HDR_I 为异步采样，
  同一个包可以多次采到，不能将样本数作为报文数。

48447 / 48448 预热均 4/4。安装后目标流 0/2，对照流 2/2。
T1 和 HashLite 两方向都有样本，age_up 和 age_down 均从 7 到 14，
目标流 Linux 转发计数 0/0。PE 的 DPID 为 32/6，出口接口为 62/63。
上行已有对应下行回包，故不能单凭 drop_src=57 判定实际丢弃。
硬件查表已验证，LAN 交付仍失败。该轮撤销后所有表操作计数及
ctrl_owned 归零，PPPoE 在线。

后续 48449 / 48450 尝试更改 NI RX DEMUX3 的端口 6 路径，目标流 0/2，
对照流 1/2，随后管理地址失联，超过 45 秒仍不能确认设备侧回滚。
路由器临时策略已清除。已从代码撤销该实验，禁止据此推断下行可用。
下次测试先在串口确认启动状态、PPPoE 和表基线，保留原有 DEMUX，
检查 L3PE 实际丢包计数、L3QM 队列和物理 LAN 发包计数的增量。

### v8 重启后复测

v8 镜像读回摘要与上文相同。ROM 的 saturn-pond 和 omcid 在内存中启动，
等待约三分钟后恢复 WAN 111、UC 43 和 UC 45。本次仅添加到测试 DNS
目的地址的主机路由，未修改设备的管理默认路由。未修改 NI RX DEMUX。

新增 upstream_only=1 要求 lan_lspid=6，只发布 T1 上行键，保留空的下行键。
仍检查两个槽位是否空闲，五项写入全部读回，撤销时先删上行键再排空。
此模式用于隔离测试，不能作为稳定的加速配置。trace_counters=1 单独开启
端口、队列和 64 项 PE 丢包统计。XGE1 单播和 L3QM 计数有读清行为，
会影响其他统计读取者。计数覆盖整个端口，不能用作单流命中数。

| 测试源端口 | 预热后的目标 DNS 应答 | 对照 | 观察 |
| --- | --- | --- | --- |
| 48453 | 0/2 | 2/2 | 双向老化 7 → 14，CPU 0/0 |
| 48457 | 0/6 | 6/6 | 双向命中，PE 未观察到丢包计数增长 |
| 48459 | 1/2 | 2/2 | 仅上行，CPU 0/1 |
| 48463 | 1/6 | 6/6 | 仅上行，pol_en 1 |
| 48465 | 0/6 | 6/6 | 仅上行，禁用深队列 |
| 48467 | 1/6 | 6/6 | 仅上行，恢复原厂 PON 动作，关闭采样 |

48461 的长测试跨越了手动撤销，不能把整批 11/20 当作卸载成功率。
48451 和 48469 分别在测试前后走软件转发，各自含预热及对照均为 12/12。
撤销后 LPB 0 恢复全部输入，hl_ctrl=0，PPPoE 保持在线。实验尚未确定
上行间歇性丢包或下行不交付的根因。后续应以可控接收端核验报文与校验和。

### v8 改写后回读与出口隔离

仅上行硬件动作，DNS 填充至 128 字节，48471 应答 3/6、对照 6/6。
临时回读实验将上行转发到 CPU0 并关闭深队列，不发往公网。
首个监听器缺少 af_packet_net，内核在 dev_add_pack 发出告警，
48473 无有效样本。指定 init_net 后，48475 收到 2 个普通样本，
48477 收到 6 个填充样本。共 8 个样本的两个 MAC 地址、源 IP、
PPPoE 会话和长度、IPv4 与 UDP 校验均正确，末次观测 TTL 63。
这只能证明送往 CPU0 时的改写结果，不能证明 PON 线上帧正确。

48479 仅测试下行，使用 DPID 25 和临时 L2FE 规则送往端口 6。
没有改 DEMUX。预热两组均为 4/4，安装后两组均为 0/2，随后管理
失联，超过 45 秒仍无法确认设备侧撤销。路由器临时策略已清除。
这版仅在临时目录构建，未合入，不应在现网复用该出口路径。

可选 cpu_egress=1 实验仍需上板验证。配合 bind_t1=1 sdk_ctrl=1，
单独验证上行还需 lan_lspid=6 upstream_only=1。两个方向均使用
DPID 16，按 v8 接收驱动要求保留 PPPoE 和 VLAN。驱动送出前检查
改写后的连接、长度和校验和。driver_tx 表示 CPU 提交到发送队列，
不代表物理发包成功，不能作为纯硬件转发指标。限单条 512 字节
以内的测试流。端口与地址限制见 ca_saturn_lan.h。默认关闭。

### v8 混合转发崩溃和修复

48481 仅上行测试的预热为 3/4，对照 4/4。安装后管理失联，串口在
运行时间 443.361395 秒记录了 Kernel bug。调用栈从 edited_frame
进入 __dev_queue_xmit、saturn_wan_xmit、skb_release_data、kfree，
最终在 set_freepointer 检测到对象与空闲链表头相同。系统 panic 后
自动重启进入 mtdblock4。这和早期 dev_add_pack 注册告警发生在不同启动中。

原测试代码把具有所有权转移副作用的 dev_queue_xmit(tx) 放在
net_xmit_eval 的宏参数中。成功时表达式执行两次，第二次提交的是已经
被消费的 skb。修复后只传局部返回值。收包回调仅复制匹配测试流的报文，
校验和发送放在工作队列，最多排队 8 个。撤销时先停止发布连接，
等待收包回调退出，再同步取消发送工作并清理队列。构建时检查最终模块中
__dev_queue_xmit 的 MIPS 调用重定位数量为 1。需在 v8 继续验证。

### v8 修复后双向交叉实测

确认 mtdblock7、v8 内核摘要及符号后在内存部署。拨号后最初的纯软件
DNS 测试为 7/12，第二次为 12/12。以下只统计安装后的请求，预热不计。
每轮单独建立已确认的连接，同时测试相邻端口的普通软件转发。

| 端口 | 上行 | 下行 | 目标 | 对照 | 驱动辅助发送 上/下 |
| --- | --- | --- | --- | --- | --- |
| 48487 | 混合 | Linux | 2/2 | 2/2 | 2/0 |
| 48489 | Linux | 混合 | 2/2 | 2/2 | 0/2 |
| 48491 | 混合 | 混合 | 6/6 | 6/6 | 6/6 |
| 48493 | 直出 | 直出 | 0/6 | 6/6 | 关闭 |
| 48495 | 混合 | 混合 | 6/6 | 6/6 | 6/6 |
| 48497 | 混合 | 混合 | 16/16 | 16/16 | 16/16 |
| 48499 | 混合 | 直出 | 0/6 | 6/6 | 6/0 |
| 48501 | 直出 | 混合 | 3/6 | 6/6 | 0/3 |
| 48503 | 混合 | 混合 | 12/12 | 12/12 | 12/12 |

混合与直出均由芯片执行查表和 NAT 改写。混合使用 DPID 16，经 CPU 校验并
提交驱动；直出使用 DPID 32/6。双向混合合计 40/40，上下行各 40 个报文
通过校验并提交发送，invalid 和 tx_error 均为 0。48495 使用 128 字节
DNS 填充，48503 关闭报头采样。双向安装期间 Linux FORWARD 钩子计数
为 0/0，HashLite 双向老化从 7 到 14。直出模式仍有交付故障，单凭
老化变化无法判定成功率。测试不涵盖吞吐、并发、TCP 或长期运行。

后 3 轮新增 cpu_dirs，cpu_egress=1 时 1 仅上行辅助，2 仅下行辅助，
3 双向辅助（默认）。诊断模块 SHA-256 为
69288b564bab9416fd995781c93064c67c73819192bd638b2efabb766f0fa4b4。
最后一轮撤销后模块空闲，未改变永久启动项或全局出口选择。

### v8 独立深队列与 PPPoE 解封装实测

复用同一 PPPoE 会话。NI 6 和 7 初始都选择配置 2，配置内容为 0，
EQ4 和 EQ5 都未启用。独立模块 saturn_dq.ko 仅在 enable=1 且确认
CPU EQ0、其余池空闲、NI 选择器和 HashLite 状态符合 v8 基线时初始化。
使用 DMA API 分配两个 128 × 2048 字节的池，BID 起点 2000、8144，
只加载 EQ4 和 EQ5，配置 2 设为 0x54。队列占用 512 KiB，保留至设备复位。
不支持强制卸载或运行中解绑网卡。未更改 DEMUX 或重载 EQ0。

下行 48513 在路由器物理口 wan 按测试 UDP 端口过滤，软件回包为 VLAN 11
内的 IPv4，长度 107。原直出回包是长度 115 的 PPPoE 帧，TTL 和 MAC 正确。
仅清空两个 PPPoE 动作位的 48515 仍保留封装。48517 改成 SET=1、VLD=0，
恢复为 107 字节。SET 位 23 表示执行编辑，VLD 位 24 选择输出是否带 PPPoE。
本结果修正前文对清除动作的解释。L3E 无标签下行三字为
00010000、00800000、01a00000。NI 直出使用深队列，CPU 辅助保持非深队列。

48511 上行硬件直出、下行驱动辅助 6/6。随后双向纯硬件直出测试，
不含预热，48519 普通查询 6/6、48521 填充 128 字节 12/12、
48523 填充 512 字节 10/10。DPID 32/6，HashLite 双向老化 7 到 14，
Linux FORWARD 钩子 0/0，L3QM no_buf、fe_drop 均无增量。PUC 和 XGE
是端口共享计数。48525 因路由器不支持小数 sleep 提前结束，48527 的统计
输出与手动撤销时间相近，两轮均不计入严格验收。

48529 关闭 trace_hdr 和 trace_counters，cpu_egress=N，目标和对照各
20/20。发送结束后仍为 installed=1、双方老化 14、cpu_up/down=0/0。
45 秒后自动撤销，installed=0、err=0、LPB0 恢复所有输入、hl_ctrl=0。
以上四轮严格验收合计 48/48。仅验证此 IPv4 UDP DNS 测试流，不涵盖
通用连接卸载、吞吐或长期稳定性。最终 live 模块加入 stage 9 队列检查，
未就绪时返回 ENOBUFS。板上 DQ 模块为初次加载版，之后源码补充了
启用前寄存器读回失败时的恢复和模块描述，未重启重载故障分支。

本机同一 v8 布局、三条业务与临时拨号就绪后，可在独立空目录构建两个
模块（tests/saturn/live/build.sh）。首次启用队列前必须确认没有安装流，
加载 saturn_dq.ko enable=1 后检查 /sys/module/saturn_dq/parameters/ready
为 Y。随后加载 saturn_live.ko bind_t1=1 sdk_ctrl=1 lan_lspid=6，
保持 cpu_egress=0。沿用前述 flow.sh 操作，需先建立已收到应答的测试流。
队列模块不应重复加载。当前部署仅在内存，重启后需要重新初始化。

### v8 双栈多连接实测（早期四槽版，已由下节常驻版取代）

在上述 v8、DQ 已就绪的条件下，使用 tests/saturn/live 下的新版模块，
保留 bind_t1=1 sdk_ctrl=1 lan_lspid=6，关闭 trace_hdr 与 cpu_egress。
在光棒执行 sh flow.sh auto 可开启 IPv4 测试窗口。执行
`sh flow.sh dual "$src"` 可同时启用 IPv6，src 是委派给同一路由器的
测试地址，不带前缀长度。执行 sh flow.sh status 查看各 slot，执行
sh flow.sh remove 提前撤销。单流诊断的 installed、cpu_up、cpu_down
不统计批量模式。批量看 auto、added、skipped 和每个 slot 的 active、
age、cpu、error。age 从 7 变为 14 表示对应方向曾命中，不代表包数。
cpu 是安装之后该连接经过 FORWARD 钩子的计数。

该历史版本为 45 秒限时测试模块，最多 4 条双向连接。仅接收 eth0 与 ppp-test
间 192.168.11.1 或指定 IPv6 地址发起、源端口 48000–48999 的已确认
连接。TCP 需 ASSURED 和 ESTABLISHED。IPv4 要求 SNAT，IPv6 纯路由，
仅处理无扩展头的直连 TCP/UDP。IPv6 用 L2FE short key 校验完整地址
和端口，T1 按协议、端口、会话、VLAN 和入口分流，T4 使用全地址。
双栈共用 128 位地址掩码。L2 行 0、3、4、5，T1 行 24–31，L3E 行
56–63。不同连接共享老化行时仅修改各自的四位字段。ELPB25、ARB、
LPB1、T4 配置按批次保存和撤销。槽位满或资源占用时保留软件路径。
未实现常驻会话跟踪，硬件转发的 FIN/RST 不保证被 Linux 观察到。
不要在窗口内重拨、换前缀、修改路由、邻居或防火墙策略。

实机路由器 wan3 关闭。仅测试目的地址在光棒经 ppp-test 路由。
download.sh 使用 162.159.140.220 和原有的 223.5.5.5。
download6.sh 使用 2606:4700:7::da 和 2400:3200::1，需先在光棒为
测试地址配置经路由器链路本地地址的 /128 回程路由。在路由器向
脚本传入 src 环境变量。脚本内网关和 MAC 仅对应此次设备。
路由器临时使用策略表 31111，测试后撤销。下载目标是
speed.cloudflare.com 的 HTTPS __down 路径。结果按 curl 实收字节
和总用时计算，包含首个请求建连，受公网路径与 TLS 性能影响。

| 测试 | 实收 | 结果 |
| --- | --- | --- |
| IPv4 两 TCP 加两 UDP | 2 × 25 MB，DNS 24/24 | 四流均 14/14，cpu 0/0 |
| IPv4 sustained，8 次复用同一连接 | 200 MB / 7.903 s | 202.5 Mbit/s |
| IPv6 sustained，8 次复用同一连接 | 200 MB / 8.179 s | 195.6 Mbit/s |
| 双栈 overlap，每路限制 4 MiB/s | IPv4 100 MB / 25.07 s，IPv6 100 MB / 25.15 s | DNS 12/12 和 5/5，四流均 14/14，cpu 0/0 |

复测时在路由器并发执行 `sh download.sh 48780 25000000 overlap` 与
`src="$src" sh download6.sh 48784 25000000 overlap`，每轮改用新的
源端口并预留相邻端口。单栈复用测试把 overlap 改为 sustained。
单栈数据取自分别使用 IPv4、IPv6 掩码的阶段，最终双栈版本已另做
四流重叠测试。超时后自动恢复 LPB0 全输入及 hl_ctrl=0，PPPoE 保持
在线。测试结果不覆盖整线峰值、长时间稳定性和任意业务自动接管。

### v8 常驻双栈自动卸载

11.33 的 RAM 部署使用 tests/saturn/live 下的 saturn_live、flow.sh 和
resident.sh。DQ 及加载参数沿用上节。模块与脚本依赖 v8 的私有 PON
结构、队列配置、ponwan 和 ppp-test，并且只适用于这块板的业务布局。
确认 /tmp/pon-online/state 为 online 且光棒已经学习 192.168.11.1 的
ARP 项。以下命令在光棒上运行，停止服务不会停止拨号。

```sh
cd /tmp/pon-online
sh resident.sh start
sh flow.sh status
sh resident.sh stop
```

procd 在本次启动期间监管服务。每两秒检查 PPPoE SID、对端、ppp-test
接口索引、IPv4 地址和 LAN 下一跳。绑定变化时先撤表再按新绑定启用。
硬件检查失败后停止卸载，等待绑定变化或人工重启服务。当前没有写入
固件，重启后需恢复队列、模块及服务。服务不负责拨号、PD、默认路由
或防火墙。测试后已清除临时 PD 及测速主机路由。更改网络策略前停服务，
完成后再启动。未实测更换 PPPoE 会话或光纤中断期间的恢复。

* resident 模式不限制源端口或运行时间。只处理绑定路由器 MAC 发往
  ppp-test 的已确认 TCP/UDP，IPv4 限 192.168.11.1 的 SNAT，IPv6 为
  2000::/3 内的原生路由。跳过 helper、其他卸载、IP 选项、IPv6 扩展头
  和不匹配的 NAT。原有单流 install 诊断仍保留 45 秒超时。
* 每个双向连接分配两个 T1 键、四个 FIB 半行、两个 L3E 接口、
  一行 LAN 分类及两个 HashLite 槽。逐项检查空闲，避开在用的业务行。
  首个 T1 库的 32 行决定并发上限为 16。冲突和满表连接走 Linux。
* 每秒抽样并校验动作、分类及标签，将有命中的老化字段重置到 7，
  后续变为 14 才记一次新活跃窗口。fresh 和 windows 统计方向窗口，
  不等于报文数或吞吐量。age 展示本次安装以来观察到的命中。
  UDP 空闲 8 秒、TCP 空闲 15 秒撤硬件表，不删除仍有效的 Linux 连接。
  TCP SYN/FIN/RST 从数据匹配中排除，硬件活跃后重同步 conntrack
  窗口，离开 ESTABLISHED 即撤表。时间另有采样粒度误差。
* 读取 /sys/kernel/saturn_live/flow 的 resident、active、peak、
  released、tcp_close、idle、full_pkts 和逐槽 windows。full_pkts
  统计满表期间未接管的候选包数。首行 installed 属于旧单流诊断。

验证时沿用上节的测试路由、临时 PD 和路由器端策略隔离。在路由器运行
`sh download.sh 49320 0 capacity`，17 条 UDP 三轮共 51/51 成功。
16 条双向 14/14 且 cpu=0/0，第 17 条 conntrack 为 3/3。空闲后全部
回收。双栈长连接使用 resident 测试模式，每路 curl 限制 450 KiB/s。
两路 IPv4 和一路 IPv6 各下载 25 MB，持续约 54.9 秒，关闭后三路进入
TIME_WAIT。该轮 IPv6 DNS 脚本漏传了参数。修复后并发执行
`sh download.sh 49360 10000000 resident` 和
`src="$src" sh download6.sh 49364 10000000 resident`，六条流均双向
命中，DNS 为 24/24 和 5/5，三路下载各 10 MB。记录 tcp_close=3、
idle=3、active=0。后续新连接复用 slot 0 并下载 25 MB。已测试服务
停止恢复 hl_ctrl=0 和再启动。未进行长时间满载或线速测试。

### 完整固件集成与 11.33 双分区升级

本节取代前面的 RAM 安装步骤。目标为 nokia_xs-010s-q，内核 6.18.68，
glibc 和 SquashFS。将常驻模块源码由 tests/saturn/live 移到
package/saturn/saturn-offload/src，单独构建脚本仍使用同一份源码。
kmod-saturn-offload 包内含 saturn_dq.ko、saturn_live.ko、
/etc/init.d/saturn-offload 和 /usr/libexec/saturn-offload。
设备安装列表同时包含 PPPoE、odhcp6c、IPv6 防火墙组件、saturn-pond、
oamd 和 OMCI。EPON 的实现及离线验证边界见 SATURN_EPON.md，
本次 GPON 系列线路没有验证 EPON 或运营商密钥交付。

服务由 procd 在 S98 启动，仅在 ponwan 上恰好一个 PPPoE 会话、VLAN
111 已配置、pppoe-wan 或 ppp-test 已取得 IPv4、eth0 已解析
下游路由器的 MAC 时启用。内核另验 GEM 1792 和队列状态。
现有 UCI 配置及 overlay 保留。没有随镜像分发临时拨号凭据。首次创建
WAN 仅建立默认关闭的配置，不会自行接管路由器的拨号。启动服务不代表
已经产生硬件命中。设置 network.wan.saturn_offload=0 并提交 network
后重启服务可停用。不要另启旧 RAM 监管脚本或卸载已分配 DMA 的队列模块。

```sh
/etc/init.d/saturn-offload status
cat /proc/cmdline
cat /sys/class/saturn-pon/pon0/svc_rule
cat /sys/kernel/saturn_live/flow
```

尚未建立 WAN 时最后一个节点可以不存在。完整构建使用 make defconfig
和 make -j16，构建目录中旧的目标头文件已与源码同步。核对了镜像里的
开机链接、模块和程序。tests/saturn/check-kernel.py 校验 uImage 头、
载荷、入口、目标源码和早期看门狗关闭指令，tests/saturn/run.sh 与
vendor-check.py 的主机及 MIPS 对照回归通过。构建时 feeds/video 的
Qt5/Qt6 Kconfig 报循环依赖，目标未选用 Qt，整包构建和校验完成。

| 镜像 | 字节 | SHA-256 |
| --- | ---: | --- |
| kernel-uImage.bin | 2294492 | `25cf89efd0915e18575f80b79775037f6b8e5e67dd0a13dba60deed76629b87b` |
| KernelB 写入区，按 128 KiB 补零 | 2359296 | `c7d7f41f44dc2f31cb9cf36b4c9e9b173ce7bbacfdf7b9d6e7d4de632cd7f7e2` |
| rootfs.bin | 10747904 | `cdd3d5c420474876ec5bfa99fa8fb312622fe53493f09b297fd308c901cba96b` |

11.33 刷写前已在工作树外保存原始 mtd3、4、6、7。重启进入 A 后
确认根为 mtdblock4，复核 KernelB、RootfsB 全分区摘要与备份一致。
仅对 mtd7 和 mtd6 依次执行 mtd write，逐一读回 82 和 18 个擦除块，
结果与上表完全一致。另验原始 uImage 长度的摘要一致。保留 A、DtbB、
U-Boot 环境和 Userdata。mtd5/6/7 坏块数均为 0。RootfsB 相对偏移
0x1400000 的旧 v8 内核摘要未变，但其对应的旧根文件系统已更新。

首次临时引导时，串口记录的 Kernel command line 指向 mtdblock4。
B 内核误用 A 根文件系统，在 kmodloader 加载 nf_defrag_ipv6 时崩溃。
两个镜像的内核版本字符串同为 6.18.68，但 net_generic 的结构体偏移
不同。A 模块 .text+0x270 处指令为 8c8206a0，与串口异常现场一致。
B 模块指令为 8c8206d4，和 B 内核 ops_init 中的 0x6d4 一致。

在远端串口中断自动启动。仅适用此次 B 布局。more_args 可能仍指向 A，
显式设置 bootargs 后不要再执行 run setbootargs 或 saveenv。

```sh
run setparts
setenv bootargs console=ttyS0,115200 root=/dev/mtdblock7 rootfstype=squashfs ${mtdparts}
spi_nand read 0x85100000 0x3500000 0x240000
spi_nand read 0x85000000 0x3400000 0x20000
fdt addr 0x85000000 0x4000
fdt set /chosen bootargs "${bootargs}"
fdt print /chosen bootargs
```

确认两次读取均成功且 /chosen/bootargs 仅有 root=/dev/mtdblock7，
再执行以下命令。

```sh
bootm 0x85100000 - 0x85000000
```

进入系统后核对 /proc/cmdline 中 root=/dev/mtdblock7，检查
/etc/init.d/saturn-offload status 和实际 WAN 状态。常规重启仍默认走 A。

### 新 B 镜像引导与实际双栈命中复测

显式指定 mtdblock7 后启动正常，/rom 和运行中的 nf_defrag_ipv6.ko
摘要均为 `b6bb39c23c75814dd8c1e3993aa7cef2e79cc1ef38696e3d2c42bde4b6a518b4`。
共享 overlay 仍覆盖 /etc/init.d/saturn-pond 和 /usr/sbin/omcid。
本轮在 /tmp 使用 B 的 ROM 启动脚本副本临时启用 WAN，并运行
/rom/usr/sbin/omcid，未修改持久配置。等待 OLT 下发后达到 O5，
GEM 1792 使用槽 4，T-CONT 1，VID 111，43/45 保持透传。check-live.sh
ponwan 通过。路由器 wan3 保持关闭；临时 PPPoE 通过 IPCP，
获得 DHCPv6-PD /62。固件自带 S98 服务自动加载 saturn_dq 和
saturn_live，ready=Y、hl_ctrl=3、profile 12/13 有效。无需旁加载模块。

使用 49500–49505 六个端口并发，三条 HTTPS 各限速 450 KiB/s。
两条 IPv4 和一条 IPv6 均 HTTP 200，各 10,000,000 字节，耗时
22.35–22.42 秒。IPv4 DNS 24/24，IPv6 DNS 5/5。六条流传输中
age=14/14、cpu=0/0，重复抽样的 fresh 从 17/19 增至 58/60。
关闭后 TCP 各有一个上行包经过 Linux，最终 fresh=82/79、
released=6、tcp_close=3、idle=3、active=0。硬件活动窗口数不能
当包数。无新内核告警。回收临时 IPv6 委派和测速路由后 PPPoE 仍在线，
保留 ppp-test 的临时防火墙关联和 DNS 主机路由，Ping 3/3。
本次未验证无人干预的冷启动自动拨号，未把临时账号或密码写入固件。

### XS-010S-Q 的 sysupgrade 和共享 Userdata

参考 PRX126 的 sysupgrade-tar 和 fwtool 元数据。Saturn 内核和 SquashFS
使用裸 NAND，只有 Userdata 用 UBI。按物理位置配对，忽略 U-Boot
动态交换的 kernel0/1 标签。默认启动项不变，升级前准备远端串口。

| 槽 | DTB | 内核 | 根 | bootargs |
|---|---|---|---|---|
| A | mtd2 | mtd3 KernelA | mtd4 RootfsA | root=/dev/mtdblock4 |
| B | mtd5 | mtd6 KernelB | mtd7 RootfsB | root=/dev/mtdblock7 |

使用 *-squashfs-sysupgrade.bin，先执行 `sysupgrade -T /tmp/update.bin`。
确认提示的非运行槽后再执行 `sysupgrade /tmp/update.bin`。-n 会在新槽
首次启动时清空两槽共用的配置。默认保留 sysupgrade 备份列表内的文件。
不支持通过 -F 绕过布局检查。要求 /rom 的设备号与 cmdline 一致，
目标 DTB magic、分区偏移、容量、擦除块、坏块数和镜像成员均匹配。
拒绝没有配对信息的旧镜像。CONTROL 的 SHA-256 用于完整性检查，
不提供发布者身份证明。只使用可信构建。

升级内核在压缩前写入独立的根分区标记，启动时校正外部 FDT 中
root=/dev/mtdblock4 或 7 的末位，避免 B 复用 A 的 more_args。
独立 kernel-uImage.bin 仍按传入参数启动，用于救援。
升级前清除非运行槽内核，按 128 KiB 块写入并校验 root 和对应内核。
root 限制为 16 MiB，保留 B 尾部的恢复数据。升级期间断电或校验失败
需要串口选择原运行槽，不保证自动回滚。该历史版本未重写环境、DTB 或引导程序。新版选槽见文首。

两槽共用 mtd8 Userdata 的 /overlay/openwrt_upper 与 openwrt_work。
升级时先准备 saturn-pending.new，回读成功后改名为 saturn-pending。
仅目标槽在 fopivot 前接收新配置。另一槽在应用后也会使用更新后的配置。
不要在旧系统直接删除 merged 路径，否则会留下 whiteout。
S05saturn-pon-rom 仅对四个已识别的旧文件做 ROM 绑定，保留未知修改。

#### Userdata 一次性迁移记录

11.33 的 mtd8 为 20 MiB，160 个物理块，每个逻辑块 126976 字节。
迁移前独立备份 mtd8、ubi0_0/1/2、openwrt_upper 并复核摘要。
已在两槽写入支持旧卷和新卷的内核/根镜像，按槽位在非运行分区
分别回读校验。在线分段写入复用 saturn_write，保留原有 upper；
没有执行完整的 sysupgrade stage2 重启流程。

原 Intelligent 的 UBIFS 超级块 max_leb_cnt=67，不能通过单独调整
UBI 容量扩展。用主机 mkfs.ubifs -m 2048 -e 126976 -c 151 -o empty.ubifs
准备可扩展空文件系统。scripts/stage-userdata.sh 仅供旧三卷布局手动
迁移，需把脚本和 empty.ubifs 放到 /tmp，三个参数依次是备份的
ConfigurationA、ConfigurationB 和 empty.ubifs 的 SHA-256。
此操作删除两个原厂配置卷，不应重复执行。删除后 UBI 将坏块预留
从 5 增至 20，原本 84 个块实际可分配 69 个，以 sysfs 为准。
新卷先用临时名 saturn-stage。复制并验证旧 upper，移除已核实的
旧程序副本后，卸载并改名为 rootfs_data。保留旧卷直到重启确认
新卷可读写、管理配置和 PON 程序正确。最后移除已卸载的 Intelligent，
由兼容动态扩容的内核配套 rootfs 在下次启动挂载前扩展唯一卷。

#### 配对包验证

`openwrt-cortina-saturn-nokia_xs-010s-q-squashfs-sysupgrade.bin`
本次构建 SHA-256 为
`159cc975bee5648aee15f145c65efc90bd444a9fa4ea2cb2d952db4025dcf598`。
两个内核均为 18 个擦除块，根为 82 个擦除块。
最终包在 B 实机运行 sysupgrade -T 通过，目标正确识别为 KernelA +
RootfsA。验证过程未改启动项。B 在保存的 more_args 仍为 mtdblock4
时实际挂载 31:7，四个 PON 文件均来自 ROM。模拟测试覆盖双向升级、
拒绝不匹配的 cmdline 和挂载、坏块、镜像截断、写后回读错误、
保留配置、-n 以及共享配置的重复启动。

串口临时启动 A 的命令如下，两次读取都成功且 bootargs 正确后再 bootm。
不要执行 saveenv。B 的地址见上文，当前两份内核均可用 0x240000 长度。

```sh
run setparts
setenv bootargs console=ttyS0,115200 root=/dev/mtdblock4 rootfstype=squashfs ${mtdparts}
spi_nand read 0x85100000 0x600000 0x240000
spi_nand read 0x85000000 0x500000 0x20000
fdt addr 0x85000000 0x4000
fdt set /chosen bootargs "${bootargs}"
fdt print /chosen bootargs
bootm 0x85100000 - 0x85000000
```

#### 11.33 最终扩容与复核

A 先验证 mtdblock4 和共享 rootfs_data 可用，但仍为 69 LEB。
已挂载的 UBIFS 拒绝在线调整（EBUSY）。此内核关闭 DEVTMPFS，
挂载前按 sysfs 提供的设备号补齐 /dev/ubi0 和 /dev/ubi0_0。
本机模拟缺少节点的启动过程，并测试多卷和没有剩余空间时跳过扩容。
修正版仅更新 B，保留已验证能挂载 rootfs_data 的 A。B 的内核和根分区
写后回读通过。未改 U-Boot 环境。以下摘要取代上一节中间版本。

| 最终产物 | SHA-256 |
|---|---|
| sysupgrade.bin | `01581db55765a1d74bac08d33b8765bea723db1e0e4896ac03de18c525fa2b4f` |
| KernelB | `d9065cca21faef582811d20f8791c3cc9f3d4b5e7d50fc4ae97f511e096814de` |
| RootfsB | `a07b78c0bdfc4f1a551b44dd4504f4fa8999e534dc812a1ee9f36cf4924fab3b` |

自动引导后实测 /rom 为 31:7，ubi0 仅余 rootfs_data（卷 0），
136 LEB 共 17268736 字节，未分配块 0，坏块预留 20。
UBIFS 超级块 leb_cnt=136，max_leb_cnt=151。df -k /overlay
总计 13644 KiB，128 KiB 文件写入、同步、回读摘要和删除后可用 13568 KiB。
管理地址 192.168.11.33/24，saturn-pond、omcid 正常运行，四个旧副本
不在 upper 中。最终包在 B 运行 sysupgrade -T 通过，识别目标 A。
重启结束了临时 PPPoE 测试会话，未再次读取拨号配置。

### 从 Nokia 原厂系统首次安装

外置脚本与操作说明位于 `saturn/saturn_upgrade.sh` 和
`saturn/saturn_upgrade.txt`。参考 PRX126 的预检、备用槽写入和读回流程。
原厂两个备份中的 mtd12 为 squashfs_ubi，底层分区通过 ubi0/mtd_num
确定。mtd8 原有一个 userdata 卷，因此增加单卷挂载兼容，不改名或格式化。
原厂 DTB 缺少 ca-qspi 和固定分区表，脚本内嵌与 11.33 板载 DTB 和
本地 test.dtb 一致的 8968 字节版本，仅在备用槽更新 DTB。
本次构建的 sysupgrade.bin 摘要与使用步骤见上述说明。

运行 `python3 tests/saturn/nokia-upgrade.py bin/targets/cortina/saturn-glibc/*sysupgrade.bin`
在主机 BusyBox ash 下模拟原厂双槽及 UBI，检查目标、取消、坏块、损坏、
回读失败及激活顺序。实际原厂环境未刷写，UART 试启动优先。

## Saturn Web、双格式升级和上线时间

概览显示 Nokia XS-010S-Q、PON 制式、ONU ID（含 0）和实际运行槽。
连接页分开显示光纤、DDM、eth0 和本机 WAN 映射。映射状态不代表
PPPoE 在线或硬件 NAT 命中。DDM 改用 I2C_RDWR 合并事务，监视器按网络
字节序读取模拟驱动字段。11.33 上临时运行的采集器曾因缺少 Taroko TLS
补丁异常退出，补丁处理后复测正常。单独复制 ELF 到板上测试也要先执行
target/linux/cortina/scripts/patch-taroko-tls.py。

刷写页交叉比对 cmdline 和 /rom 实际挂载设备，区分 EROFS、SquashFS 和
原厂 UBI。镜像大小分别取 DTB totalsize、uImage 头及载荷、根文件系统的
块数或 bytes_used。共享卷使用量来自 /overlay。单槽原始备份包含 DTB、
内核和完整根分区，可能包含旧数据，须妥善保管。引导与出厂区另行备份，
配置通过系统备份保存。未验证完整分区实际下载与恢复。

### 升级顺序

- 完整构建生成 erofs 和 squashfs 两种 sysupgrade.bin。EROFS 对齐 PRX126
  的 Zstd 15、64 KiB 压缩簇，逻辑块为 4096 B。根镜像仍限制在前 16 MiB，
  共享卷的升级恢复策略见文首 config_restore。
- 已装旧版只认 SquashFS 的 OpenWrt，先用本次 squashfs-sysupgrade.bin
  升级到备用槽，串口启动并验证该槽。再从该版本升级 erofs-sysupgrade.bin
  到另一槽。每一步先运行 sysupgrade -T 检查，禁止强制跳过。第二次写入会
  覆盖原运行槽，先确认过渡系统可以回退。原厂首次安装用配套外置包。
- A 绑定 mtdblock4，B 绑定 mtdblock7。带槽标记的内核在解析 FDT 前修正
  root 与 rootfstype。短参数装不下 squashfs 时去掉类型限制，由内核探测。
  未标记的独立恢复内核仍需显式提供正确的根设备及文件系统类型。
- 安装后核对 /proc/cmdline、/proc/self/mountinfo、df -h /overlay。
  本次加入自动换槽后会持久更新 U-Boot 的启动选择。避免在两个版本间交叉加载内核模块。

### 冷启动复测

11.33 旧版日志中 MAC 启动约 53.07 s，原生 XG-PON 状态 3（O5）
约 56.04 s，第一条 L2FE svc_rule 约 223.58 s。日志有 OMCI 重传和
稍后到达的 MIB Reset。仅凭旧日志不能归因整个间隔。

S05 在确认 ROM 覆盖后异步预读 omcid，保留 S25 以兼容共享层旧链接，在 network 和 omci_ngd 后
启动，network 和 gpon 各加载一次。Saturn 首轮业务映射在 OMCI 安静
300 ms 或 750 ms 没有相关写操作时触发，poll 纳入到期时间。提交非空
规则后恢复 1000/2500 ms，MIB 重建或重新注册重新计时。没有复用上次
OLT 的业务表。此优化仅缩短本机等待，无法控制 OLT 何时开始下发业务。

在同一 OLT 上分别冷启动两种版本，记录串口上电时间和以下单调时间点，
再从路由器侧测首次业务通包。比较多轮中位数，避免用 NTP 校时后的
logread 墙钟时间直接相减。修正版尚无实机冷启动结果。

    dmesg | grep -E 'Mounted root|procd:|MAC/ACTP started|XG-PON state|svc_rule'
    cat /sys/class/saturn-pon/pon0/onu_state
    logread | grep -E 'OMCI daemon initialized|OMCI - retransmit|MIB reset'

回归命令在 OpenWrt 根目录执行。

    B=bin/targets/cortina/saturn-glibc
    sh tests/saturn/run.sh
    node tests/saturn/web.js
    for img in "$B"/*-sysupgrade.bin; do
        sh tests/saturn/sysupgrade.sh "$img" || exit 1
        python3 tests/saturn/nokia-upgrade.py "$img" || exit 1
    done
    staging_dir/host/bin/fsck.erofs --extract "$B"/*-erofs-rootfs.bin
