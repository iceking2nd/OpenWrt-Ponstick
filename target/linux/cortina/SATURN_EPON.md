# Saturn EPON 实现与验证

当前实现面向 CA8271S 原生 Linux 6.18 驱动，覆盖 10G/10G-EPON 接入：
MAC/MPCP LLID 注册、CTC 3.0 OAM 信息发现与 LOID 认证、L2FE 透明桥接、
LAN 管理 ARP 上送 CPU0、广播/组播 LLID 下行转发、多 LLID 注册配置、
CTC 扩展管理对象子集、业务 VLAN 下发和 EPON 加密协商。已在真实
10G/10G-EPON OLT 上验证 OAM 注册、PPPoE 拨号、LAN ARP/SSH 与 IPTV 组播
（常驻组播及需 IGMP 加组的组播）；1G-EPON 与 10G/1G-EPON 初始化路径已
实现，但未在真实线路上验证。镜像编译成功或模拟器测试不能替代真机接入
验证。

## 启动和配置

saturn-pond 软件包同时安装 /usr/sbin/oamd 和 /etc/init.d/saturn-pond。
procd 在 1g-epon、10g1g-epon、10g-epon 模式下启动独立 oamd，
GPON 系列沿用 omcid。不要同时运行原厂 ca-app 与原生 oamd。
原生 EPON 模式需要带 epon_mac 属性的新内核和匹配的根文件系统。
现有 ponwan PPPoE 自动启动依赖 GPON GEM，启用时启动脚本拒绝切换到 EPON。

配置位于 /etc/config/gpon 的 onu 节，也可以在 LuCI 的 ONU 配置页面设置。
切换制式会重置 PON 链路，只适合接入对应测试线路后操作。

| UCI 选项 | 用途 |
|---|---|
| pon_mode | 1g-epon、10g1g-epon 或 10g-epon |
| saturn_epon_mode | 2 为 CTC（默认） |
| pon_mac | 可选单播 MAC，留空使用 eth0 默认地址 |
| epon_loid | 最多 24 字节，留空不发送认证响应 |
| epon_password | 最多 12 字节，仅用于 EPON CTC |
| saturn_epon_enc | EPON 加密模式：0 关闭、1 AES-CTR、2 AES-CFB、4 SW CTC、5 HW CTC |

oamd 使用 libuci 读取独立配置。不会从 omci_loid、omci_lpwd、
ploam_password 或 PPPoE 配置取值。认证帧明文承载 LOID 和密码，
不要在真实接入时记录帧内容。状态文件中不含凭据。

## 状态和限制

只读状态入口如下。

```sh
cat /sys/class/saturn-pon/pon0/mode
cat /sys/class/saturn-pon/pon0/llid
cat /sys/class/saturn-pon/pon0/epon_mpcp_status
cat /sys/class/saturn-pon/pon0/epon_mpcp_timer
cat /sys/class/saturn-pon/pon0/epon_queue
cat /sys/class/saturn-pon/pon0/epon_laser_mode
cat /var/run/saturn-pon/daemon.json
```

只有 reg_mask=0x00000001 才启动发现。其余情况进入 WAIT_LLID，
清除对端和认证状态。驱动没有给每个接收帧提供独立 LLID 元数据。
ACTIVE_SEND_LOCAL 周期发送本地信息，SEND_LOCAL_REMOTE 表示已学习
对端，SEND_LOCAL_REMOTE_OK 等待稳定标志，SEND_ANY 表示收到了
对本机信息的正确回显和对端稳定标志。认证结果另见 loid_auth。
五秒未收到有效信息帧会重启发现。rx_frames 统计接受的协议帧，
tx_frames 仅表示设备写入成功。rejected、tx_errors、timeouts 各自独立。

当前使用既有 /dev/saturn_omci 通道。内核在 ponwan 分流前识别
来自逻辑端口 7、24、25 的未打标签慢协议 OAM 帧。模式切换清空 FIFO，
跨 EPON 会话的旧文件描述符失效。芯片特殊包规则在硬件桥接时将 OAM
上送 CPU、上行队列与 LLID 绑定及 OLT 协商认证已在真机上验证。
EPON 广播/组播 LLID 的 PDC 映射必须在释放数据通路复位后写入，
epon_pdc_map_all_llids() 会在 EPON 初始化后统一重写 LLID 索引 0..31
及 64..95 镜像。如已注册且 tx_frames 增长而 rx_frames 为零，应先核对
硬件分流和 RX 计数。

### 多 LLID、CTC 扩展对象、VLAN 与加密

- 多 LLID：`llid` sysfs 接受 `<idx> <0|1>`，驱动通过 MPCP REG_START 为
  每个使能 LLID 发起注册，并保留 PDC 0..31/64..95 映射；LLID0 继续承载
  OAM。CTC 多 LLID 管理对象通过 `llid` 节点联动。
- CTC 扩展管理对象：oamd 处理 VAR_REQ/SET_REQ，支持 ONU 基本信息/能力、
  链路与管理状态、端口 VLAN 模式（transparent/tag/translate/aggregate/
  trunk）、组播开关、LLID 队列配置以及多 LLID 管理；未支持的 leaf 按
  CTC 规范返回不支持状态。
- 业务 VLAN：`epon_vlan` sysfs 接受 clear/mode/default/entry/apply；
  translate、aggregate 与 trunk 模式均在 L2FE CLS 中编程上下行硬件规则：
  translate/aggregate 执行 VLAN ID 交换，trunk 为每个配置的 VLAN 安装
  保留标签的匹配转发规则并按默认 VLAN 配置上行 PVID 与下行 POP。
  Tag 模式通过 L2FE ILPB[6] 为上行 Port6 配置硬件 PVID 打标（PVID
  有效位与 VID），并在下行 PON 入向 CLS 中匹配 PVID 执行 POP 动作
  （top_vlan_cmd=2，仍待在真实 OLT 上进一步验证）。规则最多 16 条，
  trunk 与 translate/aggregate 使用独立下行槽位避免冲突。
  PVID 打标同时作用于被 L2FE ingress CLS 的 ARP trap（slot 0）重定向到
  CPU0 的未打标签 LAN 帧，使其带上 PVID 802.1Q 标签到达 Linux；管理接口
  没有对应的 VLAN 子接口，内核会将这类帧判为 PACKET_OTHERHOST 丢弃，
  导致广播 ARP 无应答。驱动 RX 按 `epon_pvid` 识别并剥离该 PVID 标签
  后再上交协议栈（与 ponwan 路径的 VLAN 剥离共用同一逻辑），单播
  MY_MAC 上送给 CPU0 的帧不受 PVID 影响。
  模式切换会清空 L2FE CLS slot 0..63（含 ARP trap 与 EPON VLAN 槽位）；
  新模式初始化完成后按 `bridge_enabled` 重新应用桥接配置，重装 ARP trap、
  PVID 并重放最近一次应用的 `epon_vlan` 规则，避免运行中改 mode 后
  ARP trap 或业务 VLAN 规则丢失。
- 加密协商：`epon_enc_mode` 配置硬件加密模式，`epon_key` 写入每 LLID
  双密钥槽，`epon_enc` 切换活动密钥并按原厂 `aal_epon_crypto_xg_llid_set`
  方向0（RX）流程使能该 LLID 的 MACsec SA（从 MPCP LLID 表读取已分配
  LLID，写 0x14ec/0x14f0），同时更新密钥槽/活动密钥元数据与有效掩码
  （0x1484/0x1488、0x15c4/0x15c8）。oamd 处理 CTC CHURNING 请求，每次
  生成新的随机密钥，仅在 `epon_key` 与 `epon_enc` 均写入成功后回复，响应
  携带新密钥索引及前 9 字节（10G/10G、10G/1G）或 3 字节（1G）密钥。
  原厂 churning 路径使能 RX 方向并关闭 TX 方向，TX 使能路径未启用。
  10G/10G-EPON 与 10G/1G-EPON 的 XG 密钥表写入已实现；1G-EPON 实现了
  1G 加密模式配置（0/2/4/5）、双密钥槽/间接命令密钥写入及每 LLID RX
  使能路径，但尚未在真实 1G-EPON 线路上验证。驱动拒绝写入时 oamd 不
  回复 CHURNING，避免 OLT 启用加密后注销 LLID。密钥材料不记录到日志或
  状态文件。
- DPoE：原生 oamd 增加 DPoE OAM（OUI 00:10:00）核心处理，按扩展 OAM
  操作码分发 GET(1)/SET(3)/MC_CTRL(5)/MC_REG(6)/KEY_EXCHANGE(8)/FILE_TRANS(9)，
  并处理 1/3/5/6 的响应（2/4/10/7）。管理对象采用 0xd6 标签、大端 16 位
  对象号、长度和负载的 TLV 格式；核心对象提供设备 MAC、LLID 注册/使能
  掩码、固件标识、能力位、OAM 统计和状态，SET 返回逐对象状态，MC 控制与
  注册请求返回确认，密钥交换和文件传输操作码可接收。完整 DPoE 专有业务
  对象仍可按同一分发框架扩展。
- 管理与诊断接口：`epon_mpcp_timer` 读写 MPCP 定时器值（500..16383）
  与定时器选择（0/1，对应 0x204c 低 14 位和 0x2024 bit16）；
  `epon_queue` 读写四组 PUC 队列阈值（0x8078/0x807c）；`epon_mpcp_status`
  只读输出 LLID 模式、注册/使能掩码、同步时间、重试次数、注册标志、OLT
  MAC 及已注册 LLID 的分配值；`epon_laser_mode` 读写激光发送模式 0/1/2
  （控制 PSDS A218 bit15 与 burst 使能）；`epon_fec` 读写 10G FEC 模式/
  使能并输出 FEC 统计；`epon_stats` 通过 MIB 间接访问读取 MPCP/端口/LLID
  完整计数并支持 `llid <n>` 选择和 `clear <0|1>`；`epon_llid_ctrl` 控制
  LLID traffic 与 loopback 掩码；`epon_cls`、`epon_vlan_action` 编程 L2FE
  CLS 分类与 VLAN forward/drop/pop/swap 动作；`epon_mcast` 通过
  `add <mac> <vid> <portmask>` / `del <mac> <vid> <portmask>` 管理硬件
  逐组复制，`portmask` 为十六进制 64 位目标逻辑端口位图（bit6 为 XFI1/
  LAN，bit16 为 CPU0，bit32..63 为 PON LLID0..31 虚拟 ldpid）。每组分配
  独立 MCGID，按需编程 ARB 组播 FIB 目标项、MCGID 复制位图和 FDB
  （MAC+VLAN 到 MCGID），状态输出组信息、MCGID 与硬件位图回读值，最多
  16 组。1G FEC 写路径及部分厂商专有业务对象仍未实现。
- 硬件/软件路径审计：10G-EPON 网桥/FDB、ARP 与 OAM 上送分类、业务
  VLAN 转换/trunk、组播逐组复制、PDC/ARB LLID 映射、流量使能、加密、
  FEC 与 MIB 统计均使用硬件寄存器；CTC 组播开关与 LLID 队列在原厂
  SDK 适配层为空实现/返回不支持，仅保留管理状态；逐 LLID 环回暂使用
  10G MAC 环回寄存器与软件掩码状态（完整逐 LLID 环路需同时重排 PDC/
  ILPB/内部端口/ARB 路由）。

## 离线复现

在源码根目录执行。后者需要已编译的 MIPS 工具链、目标 libuci、
root-cortina 和 qemu-mipsel。脚本通过本地套接字模拟控制帧，使用临时
目录中的虚构凭据和 LLID，不访问真实设备。

```sh
sh tests/saturn/run.sh
python3 tests/saturn/oamd.py
```
