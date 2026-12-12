# ONEXPLAYER X2 — macOS 26.7.3 Tahoe 完整开发交接文档

> **给 macOS 端 OpenCode Agent 的开场说明**：你现在直接运行在目标真机 **ONE-NETBOOK ONEXPLAYER X2** 的 **macOS 26.7.3 Tahoe (`x86_64`, Build `25G342`)** 系统中！所有最难的冷启动、分区、离线安装、Intel Arc B370 显卡 Metal 3 + 270° 旋转、声卡、以及 **Intel Wi-Fi 7 BE201 (`8086:E440`)** 均已打通并实机验证成功。请先完整阅读本交接文档，严格遵守第 1 节的安全与隐私红线，然后直接按第 5 节的优先级推进开发（首要任务：**实机跑通已修好 Bug 的 PCIe 蓝牙 `8086:E476`**）。

---

## 1. 铁律与红线（务必严格遵守）

1. **隐私与开源仓库规范**：
   - GitHub 账号：`IcefoxChan`
   - 统一驱动构建仓库：`https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers`
   - **必须保持 `PRIVATE`（私有）**，直到用户明确下令公开。
   - **严禁**将真实的 SMBIOS 序列号（`SystemSerialNumber` / `MLB` / `SystemUUID` / `ROM`）或包含真实序列号的 `config.plist` 提交到 Git 仓库。
   - **严禁**读取或触碰用户硬盘上与本 Hackintosh 项目无关的私人代码仓库。
2. **双系统 Windows 安全保护**：
   - **绝对禁止修改** `disk0s1`（100 MB Windows EFI）、Windows `C:` NTFS 分区、`disk0s7`（22 GB `RecoveryImages`），以及 `disk0s8`（2 GB OneXPlayer 辅助分区）。
   - Windows 必须是默认可启动系统；OpenCore 位于独立的 2 GB ESP 分区（`OC_EFI`，通常为 `disk0s4`，挂载前务必用 `diskutil list` 确认卷标/大小）。
3. **目标系统与工程纪律**：
   - 直接面向 **macOS 26.7.3 Tahoe (`x86_64`, Darwin `25.6.0`, Build `25G342`)**，不降级 macOS 15。
   - 修改任何 `.sh` 脚本后必须跑 `bash -n` 校验语法；修改 OpenCore `config.plist` 前必须保留备份并用 `ocvalidate` 验证 0 错误。
   - Panther Lake 固件无 ACPI S3 睡眠，当前保持 `pmset disablesleep 1`（防止 S0ix 假死）。

---

## 2. 目标主机硬件拓扑（已完整实测确认）

| 组件 | 硬件型号 / 标识 | PCI / ACPI / USB 路径 | 状态 |
|---|---|---|---|
| **CPU** | Intel Panther Lake 14 核 (`CPUID 0x000C06C2`) | `AppleACPICPU` (14 核全识别) | ✅ 正常 |
| **GPU** | **Intel Arc B370** (Xe3-LPG, `8086:B081` rev `0x04`) | `GFX0@2` (`NMXGPU` / `MeowXE3 1.0.14`) | ✅ **Metal 3 + 120Hz + 270° 旋转完美工作** |
| **内屏** | `HSX0A23` 原生竖屏 `1600×2560 @ 120Hz`（原生底部在左侧） | `AppleBacklightDisplay` (`DisplayProductID-a23`) | ✅ **`2560×1600 @ 120Hz` 横屏正显，无幽灵副屏** |
| **Wi-Fi 7** | **Intel BE201** CNVio3 (`8086:E440` subsys `8086:00E4`) | `CNVW@14,3` · SC A0 (`HW_REV=0x480`) + FM C0 (`RF_ID=0x20112200`, `CNVi=0x00080A00`) | ✅ **已完美联网工作！** |
| **蓝牙** | **Intel Scorpius Peak PCIe BT** (`8086:E476` subsys `8086:000E`) | `BTPC@14,7` · `CNVi=0x001F3700`, `CNVi_TOP=0x00080A00`, `CNVr_TOP=0x02001910` (`ibt-00a0-0291`) | 🔧 **B1 实机通过；B2 枚举错位 Bug 已修复待实测** |
| **声卡** | Intel PTL HDA (`8086:E428`) + Realtek ALC245 (`10EC:0245`) | 仿冒 `device-id=51CA`, `alcid=12` (`AppleALC 1.9.8` + `SimpleHDA 1.0.3`, SSV 保持封装) | ✅ 扬声器 + 内置麦克风工作；原生 `0xE428` 补丁待编译 |
| **磁吸键盘/触控板** | USB 磁吸键盘 + Precision Touchpad (`1A86:1305`) | `HS06` + `VoodooI2C 2.9.1` + `VoodooI2CHID` | ⚠️ 工作正常，但有 `250Hz CompleteAsyncReceive(0)` 刷屏 & 关机偶发 panic |
| **触摸屏** | Novatek I2C Touchscreen (`NVTK0603`) | `I2C0@15` (`8086:E478`) + GPIO `INTC10BC` | ⏳ 补丁已备好（`tracks/04-input-usb/patches/`），待编译实测 |
| **存储/读卡器/外设** | Phison E27T NVMe (`1987:5027`)、Realtek RTS525A SD (`10EC:525A`)、Xbox 360 手柄 (`045E:028E`)、UVC 摄像头 (`04F2:B7A3`)、电池 (`SMCBatteryManager + ECEnabler`) | 均已驱动 | ✅ 正常 |

---

## 3. macOS 内磁盘挂载与核心目录结构

### 3.1 分区布局（执行 `diskutil list` 二次核对）
- **`OC_EFI`（2 GB FAT32 GPT ESP，Windows 下为 `O:`）**：当前生效的 OpenCore 1.0.8 EFI。
  - 在 macOS 下挂载：
    ```bash
    diskutil list | grep -E "EFI|OC_EFI|UNPLUGGED"
    sudo diskutil mount /dev/disk0s4   # 确认是 2.0 GB 的 OC_EFI 分区，切勿挂载 100 MB 的 Windows EFI！
    ```
  - 生效配置路径：`/Volumes/OC_EFI/EFI/OC/config.plist` 及 `/Volumes/OC_EFI/EFI/OC/Kexts/`
- **`UNPLUGGED`（28 GB ExFAT，Windows 下为 `U:`）**：双系统共享工作盘，macOS 启动后自动挂载在 **`/Volumes/UNPLUGGED`**。
- **`macOS`（470 GB APFS）**：当前运行的 macOS 26.7.3 Tahoe 系统盘。

### 3.2 `/Volumes/UNPLUGGED` 上的全部现成资源
| 路径 | 说明 |
|---|---|
| `/Volumes/UNPLUGGED/HANDOFF-MACOS.md` | 本文档副本 |
| `/Volumes/UNPLUGGED/go.sh` | 快捷测试脚本（`status` / `3` / `bt` / `bt3` 等） |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/test-all-tahoe.sh` | 总控诊断与测试脚本 |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/macos-apps/` | 预置好的 `opencode-desktop-mac-x64.dmg` 与 `opencode-darwin-x64.zip` |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/EFI-BACKUP-WIFI-GPU-WORKING/` | **最新黄金备份 EFI**（GPU B370 270° + 声卡 + Wi-Fi 7 BE201 全正常！） |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/EFI-BACKUP-KNOWN-GOOD/` | 早期极简可进系统兜底 EFI |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/hardware-dump/` | 原机 31 张 ACPI 原始二进制表（`DSDT.aml` / `SSD*.aml`）、PCI/USB/HID/Audio/EDID 完整转储 |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/tracks/` | 5 个 Track 完整工程报告、音频原生补丁（`applealc-ptl-e428.patch`）、I2C/GPIO 补丁（`tracks/04-input-usb/patches/`） |
| `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/compiled-artifacts/` | 最新云端编译产物：`b370-gpu/MeowXE3-1.0.14-b370.zip`、`wifi-be201-e440/AirportItlwm-Tahoe-26.4-and-later-E440-Debug.zip`、`bt-pcie-e476/oxpx2-bt-pcie-e476-tahoe.zip` |
| `/Volumes/UNPLUGGED/logs/` | 历次真机启动的 `full-*` / `wifi-e440/` / `bt-e476/` / `b370-*` 诊断日志 |

### 3.3 统一源码与 CI 仓库（建议直接 `git clone` 到 `~/Projects/`）
- 仓库地址：`https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers`（**PRIVATE**）
- 包含 3 条全自动 GitHub Actions `macos-15` 编译流水线（也可直接在 macOS 本机安装 Xcode CLT / Xcode 编译）：
  1. `.github/workflows/01-build-b370-gpu.yml` — 构建 Arc B370 补丁版 `MeowXE3`（已修复 `CFBundleVersion` 去掉 `-b370` 后缀为 `1.0.14`）
  2. `.github/workflows/02-build-wifi-e440.yml` — 基于 `Ersiter/Eric-AirportItlwm@f821a0a2` 应用 `build-kits/wifi-be201-e440/e440-be201-complete.patch` + 官方 `iwlwifi-sc-a0-fm-c0-c106.ucode`
  3. `.github/workflows/03-build-bt-e476.yml` — 构建自研 PCIe 蓝牙驱动套件（`IntelPCIeBluetoothTransport.kext` + `btintel-ctl` + `btintel-vhcid` + 官方 `ibt-00a0-0291-*` 固件）

---

## 4. 关键技术成果与已经解决的坑（避免走回头路）

### 4.1 Intel Arc B370 (`8086:B081`) + 270° 横屏旋转（已攻克 ✅）
- 原机面板 `HSX0A23` 为竖屏 `1600×2560`，物理底部在左侧（`BIOS Display Policy = Left Rotation`），必须使用 `270°` 顺时针（即 `90°` 逆时针）旋转：`meowxe3-rotate=270` + `ForceDisplayRotationInEFI=270`。
- `MeowXE3` 的 `CFBundleVersion` 不能带连字符（如 `1.0.14-b370` 会被 `kmutil` 拒收，必须是纯数字 `1.0.14`）。
- 已打包 `i915/xe3lpd_dmc.bin` 与定制 `DisplayProductID-a23`，当前系统已稳定运行在 **Metal 3 + 2560×1600 @ 120Hz + 单主屏（无幽灵副屏）+ 0 Panic**。

### 4.2 Intel Wi-Fi 7 BE201 (`8086:E440` SC A0 / FM C0)（已攻克 ✅）
- 基于 `Ersiter/Eric-AirportItlwm@f821a0a2` + 官方 Core 106 固件 `iwlwifi-sc-a0-fm-c0-c106.ucode`（内嵌 TLV 74 PNVM，无需外置 `.pnvm`）。
- 攻克过程中踩过并已彻底解决的关键底层坑：
  1. `ItlHalService::prepareDma()` 原先只对 `0x272b` / `0x7740` 开 64 MiB DMA 池，其他卡默认 32 MiB，与 `8192` RBDs 冲突导致 `dma-rxq-alloc` 失败 -> 现已对 SC 全系开 **64 MiB DMA 池** 且 `iwl_be_sc_cfg.num_rbds = IWX_RX_MQ_RING_COUNT (512)`。
  2. `iwx_nic_config()` 在 Linux `AX210+` / `iwl_mld` 上必须跳过，避免覆写 `CSR_HW_IF_CONFIG_REG`。
  3. `iwx_conf_msix_hw()` / `iwx_enable_fwload_interrupt()` 补齐 `TOP_FATAL_ERR (0x13 / bit 3)` 映射，并在 `ROM_START` 前清掉残留中断和 `CSR_MSIX_AUTOMASK_ST_AD` bit 0。
  4. **最关键突破**：热重启后固件在 IML 交接 (`CPU2=0x0B03`) 后、发 `ALIVE` 前触发 `SW_ERR_V2` (`IrqHwSeen=0x22`)；在 `iwx_enable_fwload_interrupt` 放开 `SW_ERR_V2` 并在 `iwx_start_fw` 首次收到 `SW_ERR_V2` 时自动执行一次 **SC `TOP_RESET` (`IWL_PRPH_SCRATCH_TOP_RESET`) 重载固件**，Wi-Fi 7 随即一次点亮完美工作！（当前版本：Commit `ec135db`，Run `48997120856`，UUID `20A07967-A1D9-3EC0-84C1-D749275E2C98`）。

### 4.3 Intel Scorpius Peak PCIe 蓝牙 (`8086:E476`)（已修好关键 Bug，立即可测 🔧）
- 上一轮真机 B1 测试已经验证：
  - `IntelPCIeBluetoothTransport.kext` 成功通过 runtime `kmutil load` 绑定 `BTPC@14,7`，映射 BAR0、分配 MSI-X (`0x30000`) 与 DMA 环，拿到 **ROM ALIVE (`boot_stage=0x20db0001`)**！
  - 成功通过 PCIe DMA 发送 `0xFC05` 并收到真实 Scorpius Peak TLV：`CNVi=0x00080a00 / CNVr=0x02001910 -> ibt-00a0-0291`！
- 上一轮 B2.1 卡住并触发 `ROM_LOCKDOWN (0x50db0401)` 的**唯一原因已查明并修复**（Commit `71bdca9`，Run `48996997234`）：
  - `btintel_pcie_regs.h` 中的 `INTEL_TLV_*` 枚举从 `0x27` 往后整体错位 1 位，导致 `INTEL_TLV_SBE_TYPE` 读到了 `OTP_BDADDR` 首字节 (`0x63 = 99`)，误判成 RSA 而非 ECDSA (`sbe_type = 1`)。
  - 现已完全对齐 Linux `drivers/bluetooth/btintel.h`，并刷新 `BOOTUP` 回调的实时 `BOOT_STAGE` 读取，且已打包更新到 `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/compiled-artifacts/bt-pcie-e476/oxpx2-bt-pcie-e476-tahoe.zip`。
- OpenCore 中已提前配置好 `BlueToolFixup 2.7.2` 以及 `boot-args`: `-btlfxboardid -btlfxallowanyaddr -btlfxa2dpcheck`。

---

## 5. 后续优化与开发路线图（按优先级排序）

### 🥇 P1：跑通并验证 PCIe 蓝牙 (`8086:E476`) + 桥接 macOS 系统蓝牙
1. 先跑 Stage B1 + B2（加载驱动 + 3 阶段固件刷入 IML -> DSBR `0xFC0A` -> OPFW -> D0 -> DDC + HCI 自检）：
   ```bash
   sudo bash /Volumes/UNPLUGGED/go.sh bt
   ```
   - 预期看到：`sbe=1 secure=1`、真实的 `OTP BD_ADDR`、`IML booted`、`OPFW booted`、`DDC applied`、`HCI_Reset = SUCCESS`、`Read_BD_ADDR` 返回真实 MAC。
   - 如有任何报错，查看 `/Volumes/UNPLUGGED/logs/bt-e476/*-b2-cli.txt` 与 `*-b2-fail/`（现已包含完整 stderr 和 `dmesg-bt.txt`）。
2. B2 通过后立刻跑 Stage B3（启动 `btintel-vhcid` 经 `IOUSBHostControllerInterface` 虚拟 USB HCI 桥接给 `bluetoothd`）：
   ```bash
   sudo bash /Volumes/UNPLUGGED/go.sh bt3
   ```
   - 在 macOS 系统设置 -> 蓝牙中确认开关可点亮、扫描附近设备、实测连接蓝牙耳机/鼠标/键鼠、验证 A2DP 音频和 BLE 稳定性。
   - **后续完善**：如果 `btintel-vhcid` 需要调整 USB 描述符/端点/LE 扫描初始化或打包为 `LaunchDaemon` 开机自启（配合 OpenCore 注入 `IntelPCIeBluetoothTransport.kext` 实现原生开机即用），直接在 macOS 本机迭代测试即可（`build-kits/bt-pcie-e476/` 自带 `Makefile` 和 `build-local-macos.sh`）。

### 🥈 P2：Wi-Fi 7 (`8086:E440`) 深度体检与 Release 优化
1. 采集当前 Wi-Fi 工作态的 `CNVW@14,3` IOReg 属性和网络信息：
   ```bash
   ioreg -r -n CNVW -d 3 | grep -iE "AirportItlwm|ItlwmDMA|TopReset|Firmware|PNVM|Rx"
   ifconfig en0
   system_profiler SPAirPortDataType
   ```
   - 确认是否每次启动都走了 `TopResetRetry=1`、检查 2.4G / 5G / 6GHz / Wi-Fi 7 (EHT 160/320MHz) 协商速率、WPA2/WPA3 连接、测速、断线重连以及从 Windows 热重启回 macOS 的稳定性。
2. 确认稳定后：
   - 精简我们调试期间加入的多余 IOReg 属性，用 `02-build-wifi-e440.yml` 切 `Release` 配置构建体积更小、日志更干净的正式版 `AirportItlwm.kext`。
   - 顺便检查 AirDrop / Handoff / Continuity（蓝牙 + Wi-Fi 7 AWDL 双通之后可一并测试！）。

### 🥉 P3：解决 `VoodooI2CHID` 250Hz 刷屏与关机 Panic + 攻克 I2C 触摸屏 (`NVTK0603`)
1. **消除 `dmesg` 刷屏与关机 Panic**：
   - 目前磁吸键盘/触控板（`1A86:1305`）上的 `VoodooI2CHID` 每秒狂刷 ~250 次 `::CompleteAsyncReceive(0)` / `cancelAsyncRecieveRetry()` / `scheduleAsyncReceive()`，2 秒就把整个内核 `dmesg` 缓冲区冲满；且在关机时偶发 `IOHIDDevice::didTerminate` 空指针解引用 Panic（详见 `/Volumes/UNPLUGGED/logs/full-20261212-154106/Kernel-2026-12-12-145647.panic`）。
   - 定位是哪个 kext 匹配了 `1A86:1305`（检查 `ioreg -l` 里对象 ID `0x1000004b2` 对应的类），消除刷屏日志并修复关机析构竞态。
2. **启用 Novatek I2C 触摸屏 (`NVTK0603`)**：
   - 补丁已准备好在 `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/tracks/04-input-usb/patches/`（为 `VoodooGPIO` 添加 Panther Lake `INTC10BC` 控制器支持，为 `VoodooI2C` 添加 `8086:E478` 支持）。
   - 在 macOS 本机或 GitHub Actions 编译测试，实现原机触屏多点触控（同时注意配合 270° 旋转后的触摸坐标映射！）。

### 🏅 P4：声卡原生化、显卡细节打磨、干净启动与开源整理
1. **声卡原生化（可选增强）**：
   - 编译并测试 `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/tracks/03-audio-alc245/applealc-ptl-e428.patch`（让 `AppleALC` 原生支持 `8086:E428` 与定制 Layout 14，无需再仿冒 `51CA`），实测 3.5mm 耳机插拔自动切换、外放 EQ 和麦克风增益。
2. **Arc B370 显卡细节打磨**：
   - 检查屏幕亮度调节条 / 快捷键、硬件编解码（VideoToolbox）、USB-C / DP 外接显示器热插拔、睡眠/息屏唤醒表现。
3. **干净的日常启动体验**：
   - 全部核心驱动稳定后，备份 EFI，从 `config.plist` 的 `boot-args` 中移除 `-v`（保留 `ForceDisplayRotationInEFI=270` 与必要参数），实现干净的苹果 Logo 横屏启动。
4. **开源发布准备（保持仓库 PRIVATE 直到用户明确同意公开）**：
   - 整理 `IcefoxChan/onexplayer-x2-tahoe-drivers` 的中文/英文 `README.md`、脱敏示例 `EFI`（用占位符替换全部 SMBIOS 字段）、完整编译脚本和 GitHub Release 产物。

---

## 6. 在 macOS 里快速启动 OpenCode 的步骤

1. **安装 OpenCode**：
   - 直接打开 Finder -> `UNPLUGGED` -> `ONEXPLAYER-X2-Hackintosh` -> `macos-apps` -> 双击 **`opencode-desktop-mac-x64.dmg`** 拖入 Applications（命令行版 `opencode-darwin-x64.zip` 也在同一目录）。
2. **拉取仓库并配置开发环境（可选）**：
   ```bash
   xcode-select --install   # 如需在 macOS 本机直接编译 kext / CLI
   mkdir -p ~/Projects && cd ~/Projects
   git clone https://github.com/IcefoxChan/onexplayer-x2-tahoe-drivers.git
   ```
3. **在 OpenCode 中打开工作区**（`~/Projects/onexplayer-x2-tahoe-drivers` 或 `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh`），首句提示词可直接发：
   > 请先阅读 `/Volumes/UNPLUGGED/HANDOFF-MACOS.md`（或仓库根目录的 `HANDOFF-MACOS.md`）。现在我在 macOS 26.7.3 真机里，Wi-Fi 7 和 B370 显卡都已经完美工作了，我们接下来按 P1 优先级直接实机测试并完善 PCIe 蓝牙 (`8086:E476`)。
