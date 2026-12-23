# Local Customizations & Upstream Merge Guard

本文档完整记录 `lantiq`（Lantiq FALC ON：MA5671A / G-010S-P / FS-34-20BI）与 `prx300`（MaxLinear PRX126 XGS-PON / XG-PON）两个分支相对上游 **OpenWrt `main`** 与 **Peter-Pon** 的全部本地定制项。

> **铁律**：
> 1. 合并 Peter-Pon 新版本时，对 `prx300` 上所有共享文件必须使用 **3-way merge**，**严禁直接整文件覆盖**！
> 2. 合并 OpenWrt 上游 `origin/main` 或更新 `feeds` 后，必须逐项核对本清单并运行第四章一键自检脚本！
> 3. 本地专属 `scripts/copy_release.sh`（及顶层 `Makefile` 钩子）提交必须始终保留在本地分支最顶部，**严禁推送到 `github`**！

---

## 一、双分支共享定制（`lantiq` + `prx300`）

### 1. 版本号与编译日期（每次合并 Peter-Pon 必查）
- `package/gpon/omci-utils-ng/Makefile`
  - `PETERPON_LABEL ?= dev r704` → 每次同步 Peter-Pon 修订时同步递增。
  - `PETERPON_IOP_VERSION := Final_v2021_12_28_c2 / $(shell date +%Y.%m.%d)` → 编译时自动生成当天日期，不要改回写死日期。
  - `DEPENDS` 保留 `+libuclient +libustream-mbedtls +libmbedtls +zlib`。

### 2. Footstrap 主题定制（`package/luci-theme-footstrap`）
- **禁止 feed 软链接遮蔽内置包**：若存在 `package/feeds/luci/luci-theme-footstrap`，必须删除。
- **侧边栏默认加宽 + 拖拽调宽**：
  - `styles/02-tokens.css`：`--fs-sidebar-w: calc(256px * var(--fs-density-box));`（上游默认 224px）。
  - `styles/theme/20-shell.css`：`:root[data-layout="sidebar"]:not([data-narrow]) .fs-sidebar` 保持 `position: relative;`。
  - `htdocs/luci-static/resources/fs-chrome.js`：`GEOM_DFLT.sidebarW = 256`，`wireRail()` 保留 `.fs-sidebar-resizer` 拖拽手柄（200..420px，`localStorage` key `fs.sidebarW`，双击重置）。
- **胶囊 / 开关滑块跟随主题圆角**：
  - `styles/02-tokens.css`：`--fs-radius-pill: calc(var(--fs-radius-base) * 16 / 12);`（上游默认 `999px`）。
  - `styles/theme/60-inputs.css`：`.cbi-checkbox > label[for]::after` 保持 `border-radius: calc(var(--fs-radius-base) * 8 / 12);`（上游默认 `50%`）。

### 3. `luci-app-gpon` 界面重构、菜单布局与圆角跟随（极易被上游覆盖！）
- **导航栏精简与排序**（`root/usr/share/luci/menu.d/luci-app-gpon.json`）：
  - 移除独立的左侧 `ONT 配置文件`、`MIB` 菜单入口（合并进「ONU 配置 › OLT 看到的内容」子标签页）。
  - 光校准（`config_goi`）位于闪存（`flash`）之后；连接状态（`connection`）位于底部；PON 日志（`logger`）位于连接状态之后。
- **ONU 配置页重构**（`view/gpon/config_onu.js`、`tools/pp_profile_pane.js`、`tools/pp_mib_pane.js`）：
  - 保留「简易 / 高级模式」切换。
  - 「OLT 看到的内容」标签页下内嵌平级子标签：`基础伪装` / `ONT 配置文件` / `MIB`（后两者仅在高级模式显示），切换时不丢失上方流程条与主标签栏。
  - **认证互斥**：LOID 与 PLOAM Password 在 UI 中互斥提示与联动。
- **SVG 与全页面圆角跟随主题**：
  - `tools/gpon_svg.js` 的 `el(tag, attrs, kids)` 保留：
    ```js
    if (tag === 'rect' && attrs && +attrs.rx > 0)
        e.style.setProperty('rx', 'calc(var(--fs-radius-base, 12px) * ' + (+attrs.rx) + ' / 12)');
    ```
  - `htdocs/luci-static/resources/{tools,view}/**/*.js` 中所有 `border-radius` 均使用 `var(--fs-radius-base, 12px)` 或 `calc(var(--fs-radius-base, 12px) * N / 12)`（仅允许 `50%`、`0`、`1px`、`var(--pp-field-r, 4px)`）。
- **中文翻译完整性**（`po/zh_Hans/gpon.po`）：
  - 合并上游后不得出现未翻译的空 `msgstr ""`。

### 4. 本地新增业务包与 LuCI 页面（合并时不得误删）
- `package/gpon/tr069d` + `view/gpon/tr069.js`（TR-069 / ACS 客户端、心跳持久化、Ping/Traceroute 诊断、H.248 自动同步、IPv6/STUN、ONT 快速导入、`pon_alert` webhook、`uci.unset` 保护）。
- `package/gpon/msd_lite` + `view/gpon/msd_lite.js`（IPTV 组播转 HTTP 转发）。
- `view/gpon/voip.js` + `h248-sipd`（H.248/Megaco 本地 SIP 桥、Option 60、静态 IPv4、`pon-voip` 支持 `swv<vid>` 网桥与静态 MGC 路由）。
- `vlan-probe`（OMCI `router_vid` / 严格优先级队列识别 IPTV 与静默 VoIP VLAN、Option 60 DHCP 回退、复用 `pon_mgmt`、组播源 VLAN 检测）。
- **ACL 权限**（`root/usr/share/rpcd/acl.d/luci-app-gpon.json`）：保留 `pon_alert`、`tr069d`、`voip`、`msd_lite` 及上游新增的 `luci.gpon` write 方法（如 `profile_doc_put`）。

### 5. `omci-utils-ng` 共享扩展
- **本地 ONT 预设模型**：`src/src/presets/models/huawei_hs8145x6.json`、`starnet_sg350.json` 等及 `devices.d/` 对应文件（须符合 `oem-model-1` schema）。
- **扩展 VLAN / 组播 / N:1 能力**：
  - `gpon.onu.nto1_vlan`（N:1 VLAN 共享 MAC 学习模式 + LuCI 选项）。
  - `gpon.onu.mc_vlan` 支持 `A[@P][:M]` / `u` / `x` 完整语法（`omng_intent.c`、`omcid_config.c`、`omcid_place.c`、`gpon_keys.c/.h` `mcvlan:0:4094:x`、`gpon.js`、`zh_Hans/gpon.po`）。
  - `host_vlans`、`igmp_version`、物理 A0h EEPROM 读取与校验和修复。
- **OMCI 增强安全控制（`omcid_me_sec.c`）**：
  - OLT crypto capabilities 同时兼容标准 LSB `caps[15] & 0x01` 与 MSB `caps[0] & 0x80`。
  - 允许在 `!g_sec.msk_valid`（TC 层 KEK 场景）下 `Set`/`Get` Broadcast Key Table（Attr 11, mask `0x0020`）。
- **类排序表命名**：r704 起统一为 `omcid_vendor_class_order`（原 `omcid_stock2_class_order`）。

### 6. 上游 OpenWrt 补丁、CI 与双语文档
- **`ucode` 补丁**（`package/utils/ucode/patches/121-*.patch`、`122-*.patch`）：
  - 每次合并 OpenWrt 上游 `origin/main` 升级 `ucode` 时，**必须**测试 `make package/utils/ucode/prepare`（r704+ / `ucode-2026.12.13` 起 `vm.c` 使用 `vm->signal.sigpipe[0] >= 0`）。
- **GitHub Actions CI 与配置种子**：
  - 仅保留 `.github/workflows/build-firmware.yml` 与根目录 `config.seed`。
  - 合并 OpenWrt `origin/main` 时，**不得**把上游的 `packages.yml`、`kernel.yml`、`llm-review.yml` 等 13 个无关 workflow 合并回来。
- **双语文档**：`README.md` 与 `README.zh-CN.md`（不得暴露敏感私有实现细节，许可证表按组件实际源码声明区分）。

---

## 二、`lantiq`（FALC ON：MA5671A / G-010S-P）专属定制

- **195 个覆盖层符号链接保护（高危！）**：
  - `package/feed-overrides/` 与 `package/luci-overrides/` 下的全部软链接在 Git 中**必须**是 `120000` 模式，**严禁**退化为 `100755` 普通文件（否则 CI 检出后 `watchcat` 等包打补丁直接失败）。
- **上游 `feeds/luci` 覆盖补丁检查**：
  - `package/luci-overrides/modules/{luci-base,luci-mod-network,luci-mod-status}/patches/*.patch`：更新 `feeds/luci` 时须检查补丁是否零冲突（如 `luci-mod-status-index.json` 的 `hostapd.* get_clients`）。
- **厂商二进制与默认表保留**：
  - 保留已提交的 `gpon-stack-firmware`、`gpon-stack-bin`、`gpon-stack-config`、`sfp_defaults.h`、`sfp_i2c/tool.mk`、`presets/tool.mk` 及 `OMNG_VENDOR_MIBS=$(TOPDIR)/package/gpon/gpon-stack-config/files/etc/mibs`（勿被 Peter-Pon 开源去厂商化脚本覆盖）。
- **CI `sqlite3` 编译规避**：
  - `.github/workflows/build-firmware.yml` 在 `feeds install -a` 后为 `feeds/packages/libs/sqlite3/Makefile` 注入 `PKG_BUILD_FLAGS:=no-mips16 no-lto`（规避 GCC 15 + MIPS16 + LTO 的 `R_MIPS16_26` 链接错误）。
- **功能与性能优化**：
  - GPE N:1 VLAN 模式（`gpon.onu.nto1_vlan`）；组播转认证 VLAN（`A[@P]:M` + ME 309 DACL row 0）；`G-010S-P` 物理 EEPROM 识别；LCT 与 `omcid` 解耦 + LCT VLAN 管理 UI + `mgmt_mac` / `host.<vid>`；单核 FALC ON 延迟加载 `omci.agent` 与 `key_forms` 优化。

---

## 三、`prx300`（MaxLinear PRX126）专属定制

### 1. 硬件、内核、DTS 与开源 `bootcore`
- **开源 MIPS 4Kec `bootcore`**：
  - 源码位于 `target/linux/lantiq/prx300/bootcore/`。
  - `target/linux/lantiq/image/prx300.mk` 中 `Build/prx300-bootcore` 必须保留 `flock $(KDIR)/bootcore.lock env -u MAKEFLAGS make` 串行锁（防止 `sysupgrade.bin` 与 `fullimage.img` 并行构建踩踏 `bootcore.uimg`）。
  - `sysupgrade.bin` 必须打包 `bootcore`（`prx300-sysupgrade-bootcore`）并支持 Web/CLI 升级同步更新 `bootcore` 卷。
- **内核与内存布局铁律**：
  - 保留 `linux,cma@26400000` 与专用 `bm_pool@40000000`（256 MiB）reserved-memory，CQM BM buffer pools 扩容（156 MiB / 55k bufs）与 PPv4 队列深度优化。
  - 保持 `bootdelay=5`，**不加 `quiet`**，**不启用 UBI Fastmap**。
  - `eth0_0` / 数据 GEM / VLAN / 网桥 MTU 1982、GSWIP `MAC_FLEN` 2048、GEM `max_size` 4095；下行 XGMAC4 `+4B` PON FCS 修复；XGMAC2/XGMAC4 默认流控 `RX: on / TX: off`；sysupgrade UBI resize 前先卸载 overlay/ubifs。

### 2. `omci-utils-ng` PRX300 专属代码（合并 Peter-Pon 时必须 3-way merge！）
- **`slot_inspect` ZSTD EROFS 支持**：
  - `src/src/slot_inspect/zstd-embedded/zstddeclib.c`、`src/src/slot_inspect/si_zstd.c`（零堆 `ZSTD_initStaticDStream`）及 `si_erofs.c` 中的 `ALG_ZSTD` 解码。
- **`omcid_place.h` / `omcid_place.c`**：
  - 保留 `bool mc_owner_placed;` 与 `prx300_is_active()` 组播分支（无 ME 309/310 时桥接组播 GEM + PCP）。
- **`omcid_reload.c`**：
  - 保留 `#include "gpon/prx300.h"` 与 `prx300_is_active()` 下默认全零 PLOAM 密码（`"0x00 0x00 ..."`）。
- **防崩溃与核心适配**：
  - `sfp_daemon.c`：`prx_apply_config()` 中 `sfp_cc_fix` 必须作用于完整 256B `img`（不可作用于 64B `base[64]`）。
  - `ngd_live.h`：`NGD_LIVE_SLOW_COLS` 须 ≥ 上游列数 + PRX300 专属列（`soc.die1_c100`）。
  - `gpon_keys.h`：保留 PRX300 专属 key 与 `GKF_MCAST`。
  - `luci.gpon`：`slot_names()` 保留 PRX300 `bankA`/`bankB` 与 `devs`。
  - XGS-PON GEM 加密（ME 268 attr 10）、独立单播 GEM 绑定独立 T-CONT、网桥 IGMP snooping & MDB 卸载至 GSWIP、`gpon.onu.nto1_vlan` 共享 `swv<ovid>` 网桥、光纤拔插卡 O1 自动恢复、`at24` PMD EEPROM 自动 rebind。

### 3. `luci-app-gpon` PRX126 专属适配（这 7 个 JS 文件合并 Peter-Pon 时**严禁整文件覆盖**！）
- **`tools/pp_metrics.js`**：
  - `uni.link` 枚举保留 `6: '10G', 7: '5G'`（否则路由链路会显示成数字 `6, 全双工`）。
  - 保留 `soc.die1_c100`（CPU1 温度）与 XG-PON / XGS-PON / NG-PON2 波长描述。
- **`tools/gpon_svg.js`**：
  - 保留 `platform === 'prx300'` 与 `ponMode` 动态波长（XG-PON/XGS-PON `1270 nm ↑` / `1577 nm ↓`）、`PON IP`、`10GBASE-R`、`128 MB SPI-NAND`、`XG-PON SFP+` / `XGS-PON SFP+` 铭文。
- **`tools/pp_flash.js`**：
  - 保留 SPI-NAND / UBI（`ubi0`）详情与 `mtd0` 1 MiB U-Boot 说明（`o.isPrx` 分支）。
- **`view/gpon/about.js`**：
  - 保留 `isPrx` 硬件（PRX126、1 GB RAM、128 MB SPI-NAND）、驱动（DPM & GSWIP-3.1）、内核与平台描述。
- **`view/gpon/connection.js`**：
  - 保留 `data[10]` 的 `L.resolveDefault(gpon.callStatus(), null)` 与 `this.ponMode`，以及管理 VLAN 说明。
- **`tools/pp_chart.js` / `view/gpon/logger.js`**：合并时同样执行 3-way merge。
- **PON 模式与菜单名**：PRX126 移除 GPON 模式，菜单名称同步为 `XG-PON` / `XGS-PON`。

---

## 四、合并上游后一键自检脚本

在对应分支的仓库根目录执行以下脚本，**必须全部输出 `OK` / 期望值后方可提交推送**：

```bash
set -e
BRANCH=$(git rev-parse --abbrev-ref HEAD)
echo "=== Self-check on branch: $BRANCH ==="

# 1. 版本号与编译日期
grep -E "PETERPON_LABEL|PETERPON_IOP_VERSION" package/gpon/omci-utils-ng/Makefile

# 2. 确认无 feed Footstrap 软链接遮蔽内置包
test ! -e package/feeds/luci/luci-theme-footstrap && echo "OK: no Footstrap feed shadow"

# 3. Footstrap 侧栏宽度 + 拖拽手柄 + 胶囊/滑块圆角
grep -q "256px" package/luci-theme-footstrap/styles/02-tokens.css && echo "OK: sidebar 256px"
grep -q "fs-radius-base.*8 / 12" package/luci-theme-footstrap/styles/theme/60-inputs.css && echo "OK: checkbox radius"
grep -q "fs-sidebar-resizer" package/luci-theme-footstrap/htdocs/luci-static/resources/fs-chrome.js && echo "OK: sidebar resizer"

# 4. luci-app-gpon SVG rx 与硬编码圆角（应为 0）
grep -q "fs-radius-base" package/luci-app-gpon/htdocs/luci-static/resources/tools/gpon_svg.js && echo "OK: SVG rx"
BAD_R=$(grep -rn "border-radius" package/luci-app-gpon/htdocs/ \
  | grep -vE "50%|border-radius:0|border-radius:1px|var\(--pp-field-r|fs-radius-base" | wc -l)
echo "Hardcoded border-radius (expect 0): $BAD_R"
test "$BAD_R" -eq 0

# 5. 全部 LuCI JS 语法检查
find package/luci-app-gpon/htdocs/ -name '*.js' -print0 | xargs -0 -n1 node --check
echo "OK: all LuCI JS syntax valid"

# 6. 检查 zh_Hans 空翻译（应为 0）
python3 -c "
import re, sys
s = open('package/luci-app-gpon/po/zh_Hans/gpon.po').read()
entries = re.split(r'\n\n+', s)
empty = [e for e in entries if 'msgid \"' in e and 'msgstr \"\"' in e and not re.search(r'msgstr \"\"\n\"', e) and 'msgid \"\"\n' not in e]
print('Empty zh_Hans msgstr (expect 0):', len(empty))
sys.exit(1 if empty else 0)
"

# 7. 检查上游无关 workflow 未被误合并回来（仅允许 build-firmware.yml）
WF_COUNT=$(ls -1 .github/workflows/ | grep -v '^build-firmware\.yml$' | wc -l)
echo "Extra workflows (expect 0): $WF_COUNT"
test "$WF_COUNT" -eq 0

# 8. 双分支专属检查
if [ "$BRANCH" = "lantiq" ]; then
  BAD_SYM=$(git ls-files -s package/feed-overrides package/luci-overrides | awk '$1 == "100755"' | wc -l)
  echo "Broken override symlinks on lantiq (expect 0): $BAD_SYM"
  test "$BAD_SYM" -eq 0
  grep -q "no-mips16 no-lto" .github/workflows/build-firmware.yml && echo "OK: sqlite3 CI workaround"
elif [ "$BRANCH" = "prx300" ]; then
  grep -q "6: '10G'" package/luci-app-gpon/htdocs/luci-static/resources/tools/pp_metrics.js && echo "OK: pp_metrics 10G enum"
  grep -q "soc.die1_c100" package/luci-app-gpon/htdocs/luci-static/resources/tools/pp_metrics.js && echo "OK: pp_metrics CPU1 temp"
  grep -q "1577 nm" package/luci-app-gpon/htdocs/luci-static/resources/tools/gpon_svg.js && echo "OK: gpon_svg XGS-PON wavelength"
  grep -q "d\.nand" package/luci-app-gpon/htdocs/luci-static/resources/tools/pp_flash.js && echo "OK: pp_flash SPI-NAND"
  grep -q "prx300_is_active" package/gpon/omci-utils-ng/src/src/omcid/omcid_reload.c && echo "OK: omcid_reload PRX300 PLOAM"
  grep -q "prx300_is_active" package/gpon/omci-utils-ng/src/src/omcid/omcid_place.c && echo "OK: omcid_place PRX300 mcast"
  test -f package/gpon/omci-utils-ng/src/src/slot_inspect/si_zstd.c && echo "OK: slot_inspect ZSTD"
  grep -q "bootcore\.lock" target/linux/lantiq/image/prx300.mk && echo "OK: bootcore flock"
fi

echo "=== ALL CHECKS PASSED ==="
```

## Saturn 分支补充记录

本地 `saturn` 分支的 Nokia XS-010S-Q（CA8271S）在 Cortina 6.18
驱动中加入了 ponwan、VLAN 111 的 PPPoE 收发、L3FE/HashLite 双向
IPv4 NAT 和 IPv6 路由。常驻服务与模块位于
`package/saturn/saturn-offload`。合并时还需保留 OMCI 业务映射、
saturn-pond、原生 oamd、LuCI 配置与目标镜像软件包列表。
`sh tests/saturn/run.sh` 用于离线回归。完整固件、分区和串口操作见
[Saturn WAN 记录](target/linux/cortina/SATURN_WAN.md)，EPON、NTT
授权接口及硬件验证限制见 [Saturn EPON 记录](target/linux/cortina/SATURN_EPON.md)。

### Saturn CA8271S 原始 NAND 双槽和 Userdata

- `target/linux/cortina/image/Makefile`、`scripts/saturn-slots.py` 与
  `files-6.18/arch/mips/cortina/setup.c` 配套生成带槽位的内核。
  不要移除根分区标记，也不要根据 U-Boot 动态分区名推断物理槽。
- `base-files/lib/upgrade/platform.sh` 与 `lib/preinit/79_saturn_overlay`
  维护共享 overlay。保留卷名 rootfs_data 和旧版 Intelligent 的兼容挂载。
  `scripts/stage-userdata.sh` 仅用于已备份的旧三卷布局，不随系统启动执行。
- `package/saturn/saturn-pond` 提供旧 overlay 的 S05 兼容处理。
  重新合并后运行 `sh tests/saturn/sysupgrade.sh bin/targets/cortina/saturn-glibc/*sysupgrade.bin`、
  `sh tests/saturn/run.sh` 并检查 SATURN_WAN.md 的引导和读回记录。

- 首次从 Nokia 原厂迁移使用 `saturn/saturn_upgrade.sh` 和配套 txt。
  合并后运行 `tests/saturn/nokia-upgrade.py`，核对原厂 userdata 单卷
  挂载兼容、独立 DTB 和两套物理槽的地址。发布时同步更新安装说明中的摘要。
