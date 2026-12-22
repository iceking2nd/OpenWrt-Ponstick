# Changelog / 更新日志

## 2026-12-22

### 双平台通用（`prx300` & `lantiq`）
- **同步上游 OpenWrt 主线与 Peter-Pon 更新**：
  - 升级至 Linux 6.18.68，清理已被上游合并的 `ustream-ssl` 本地补丁；同步 Peter-Pon `omcid`（保留声明 ME 332 的 ONT 模板、消除 MIB 页面误报警告）。
- **华为 OLT 私有认证与 ONT 预设扩展**：
  - 完整实现 **华为 ME 332 私有认证** 应答流程（PR #4）。
  - 新增 **华为 `HN8145X6N`**（PR #5）与 **MEO `XSR151DK`（XGS-PON）** 预设模型；为华为 `V500R020C10SPC195B235` 补全 ME 373 attr 14。
- **文档与赞助支持**：
  - 更新 `README` 与 `.github/FUNDING.yml`，新增 Ko-fi 赞助入口。

### MaxLinear PRX126（`prx300` 分支）
- **下行组播防 MAC 学习（`mcast_no_learn`）**：
  - 在 `pon_eth` 驱动中新增 PRX300 PCE 组播 UDP 防 MAC 学习保护机制，支持 `sysfs` 实时开关及 **LuCI Web 界面配置 + UCI 持久化**，解决下行组播触发错误 MAC 学习导致的业务异常。
- **10G LAN 口上报与真实 PM 统计**：
  - 正确向局端 OLT 上报 10G LAN 口能力与状态，并按原厂规则补齐真实硬件 PM 性能计数器。

---

## 2026-12-16

### 双平台通用（`prx300` & `lantiq`）
- **同步上游 OpenWrt 主线（`58b362c0f7`）与 Peter-Pon `r704`**：
  - 升级至 Linux 6.18.67、`ucode` 2026.12.13（刷新 `121`/`122` 补丁），合并 Peter-Pon `r704` 的 OMCI 核心改进、untagged QinQ 交付、新增 ONT 型号与 500+ 条简体中文翻译，完整保留本地定制项。
- **Web 界面（LuCI）重构与精简**：
  - 保留「简易 / 高级模式」切换；「ONU 配置 › OLT 看到的内容」内嵌平级子标签页（**基础伪装 / ONT 配置文件 / MIB**，后两者仅高级模式显示），移除左侧冗余菜单入口。
  - 优化左侧导航栏顺序：光校准位于闪存之后，连接状态位于底部，PON 日志紧随连接状态之后。
  - 双分支同步 LOID / PLOAM 密码认证互斥联动及国产 ONT 预设模型（HS8145X6、SG350 等）。
- **组播 VLAN（`mc_vlan`）完善**：
  - 前后端统一支持 `A[@P][:M]` / `u` / `x` 完整校验与解析（如 `43@5:40`、`45:4000`），补齐中文校验文案。
- **开源仓库与自动构建**：
  - 仓库正式公开，新增中英文双语 `README`、各组件开源许可表、`LOCAL_CUSTOMIZATIONS.md` 合并自检清单。
  - 开启双分支 GitHub Actions 自动编译与 Releases 滚动发布（`latest-prx300` / `latest-lantiq`）。

### MaxLinear PRX126（`prx300` 分支）
- **开源 `bootcore` 与 `sysupgrade` 加固**：
  - 集成从源码构建的开源 MIPS 4Kec `bootcore`，同步打包进 `sysupgrade.bin` 与 `fullimage.img`；`prx300.mk` 增加 `flock` 并行编译锁。
  - 修复长时间运行后 Web 升级易失败的问题（升级前停止相关服务、干净卸载 overlay/ubifs、单次原子 `fw_setenv`）。
- **ZSTD EROFS 闪存校验**：
  - `slot_inspect` / `slot_verify` 内嵌零堆内存 ZSTD 解压器（`zstddeclib`），完整校验 Bank A / Bank B 全部文件完整性。
- **PRX126 界面与显示修复**：
  - `pon_mode` 移除 GPON 选项，菜单标题自动同步为 `XG-PON` / `XGS-PON`，隐藏硬件不支持的共享光纤占用项。
  - 完整保留 PRX126 10G/5G 链路速率显示、XG-PON/XGS-PON 1270/1577 nm 波长示意图、CPU1 温度、SPI-NAND UBI 详情与默认全零 PLOAM 密码。

### Lantiq FALC ON（`lantiq` 分支）
- **合并 Peter-Pon `r704` 驱动与启动加速**：
  - 同步 `gpon-onu-drv`（上行流控 / FSQM 改进）、`gpon-optic-drv`、`gpon-sfp-i2c-drv` 与 EROFS 启动顺序优化。
- **构建与覆盖层修复**：
  - 还原 `package/feed-overrides` 与 `package/luci-overrides` 下 195 个软链接模式（`120000`）。
  - 刷新 `luci-mod-status` 补丁以适配最新 `feeds/luci`，并规避 GCC 15 + MIPS16 + LTO 下 `sqlite3` 链接错误。
