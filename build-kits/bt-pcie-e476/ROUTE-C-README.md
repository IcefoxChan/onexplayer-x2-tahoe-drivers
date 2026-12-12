# Route C: Intel Scorpius Peak PCIe Bluetooth (`8086:E476`) — macOS 26.7.3 Tahoe Engineering Build Kit

> **Target Platform**: ONEXPLAYER X2 (Intel Panther Lake-H404, bare-metal **macOS 26.7.3 Tahoe `x86_64` / Darwin 25**)  
> **Hardware**: `PCI\VEN_8086&DEV_E476&SUBSYS_000E8086&REV_01` (`PCI 00:14.7`, ACPI `PC00.BTPC`, Class `0x0d1100`)  
> **Silicon**: Intel Scorpius Peak A0 (`CNVi = 0x00A0`, `hw_variant = 0x1F`) + Filmore Peak 2 C0 / BE201 (`CNVr = 0x0291`)  
> **Bus**: **PCIe DMA / MSI-X** (NOT USB — zero `8087:*` USB Bluetooth exists on XHCI/TXHC)

> **Status (2026-12-12/13, verified on the real ONEXPLAYER X2 / macOS 26.7.3):** Stages B1-B3 work end to end and the stack is installed boot-persistently (section 6). `system_profiler SPBluetoothDataType` reports `State: On`, address `9C:97:1B:9B:82:63`, and BLE scanning receives events. Not yet exercised: pairing / A2DP / SCO soak tests, sleep/wake, and a cold-boot proof of the firmware upload from the permanent firmware directory (the controller was already operational when the LaunchDaemon was first started, so that path was only exercised from a temporary directory).

---

## 1. Package Contents

```text
bt-pcie-e476/
├── ROUTE-C-README.md                          # This guide
├── Makefile                                   # Builds kext + btintel-ctl + btintel-vhcid
├── build-local-macos.sh                       # One-command local macOS Tahoe build + verify
├── test-bt-e476.sh                            # Safe non-boot-looping runtime B1/B2/B3 tester
├── install-persistent.sh                      # Boot-persistent userspace install (firmware + daemon + LaunchDaemon)
├── .github/workflows/
│   └── build-tahoe-bt-e476.yml                # GitHub Actions macos-15 CI build + artifact bundle
├── firmware/                                  # REAL upstream linux-firmware blobs (git.kernel.org)
│   ├── ibt-00a0-0291-iml.sfi                  #  63,180 B | RSA+ECDSA | bootAddr 0xB02FF000 | fw 110-44.26
│   ├── ibt-00a0-0291-pci.sfi                  # 990,792 B | RSA+ECDSA | bootAddr 0x10000800 | fw 110-44.26
│   ├── ibt-00a0-0291-pci.ddc                  #       4 B | hex: 03 28 01 18 (DDC ID 0x0128 = 0x18)
│   └── SHA256SUMS.txt                         # Verified SHA-256 checksums
├── prebuilt/                                  # Official Acidanthera release for macOS 26 Tahoe
│   ├── BrcmPatchRAM-2.7.2-RELEASE.zip         # SHA-256 e1c1c55347526d031a8ae2fdd1f52efa3019161e497fb38e1cfa809752f8af21
│   └── BlueToolFixup.kext/                    # v2.7.2 (includes macOS 26 Tahoe bluetoothd patches!)
└── src/
    ├── kext/                                  # Compilable against acidanthera/MacKernelSDK
    │   ├── Info.plist                         # Matches 0xe4768086, Class 0x0d1100, IOUserClientClass
    │   ├── btintel_pcie_regs.h                # Linux btintel_pcie.h/btintel.c verified CSR/DMA/HCI defs
    │   ├── btintel_userclient_shared.h        # Shared Kernel <-> CLI <-> VHCI ABI (7 selectors)
    │   ├── kmod_info.c                        # XNU KMOD_EXPLICIT_DECL (_kmod_info)
    │   ├── IntelPCIeBluetoothTransport.hpp
    │   └── IntelPCIeBluetoothTransport.cpp
    ├── cli/
    │   └── btintel-ctl.cpp                    # Stage B1-B2 CLI (status, probe, boot, hci-test, bringup, reset)
    └── vhcid/
        ├── btintel-vhcid.mm                   # Stage B3 ObjC++ IOUSBHostControllerInterface VHCI daemon
        ├── entitlements.plist                 # com.apple.developer.usb.host-controller-interface
        └── com.oxpx2.btintel-vhcid.plist      # LaunchDaemon plist (installed by install-persistent.sh)
```

---

## 2. Verified Real Firmware Inventory (`firmware/SHA256SUMS.txt`)

Downloaded directly from `https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/intel/` and header-verified:

| File | Exact Size | SHA-256 | Verified Binary Metadata |
|---|---:|---|---|
| `ibt-00a0-0291-iml.sfi` | `63,180` B | `48c1f0008ddfedd2a2f2fc9f8dba4bbac88099dbaf4f3412aad9180731c6a5f2` | CSS0 `0x00010000` (RSA 644B), tag `0x06`, CSS1 `0x00020000` (ECDSA 320B), 259 HCI cmds, `0xFC0E` bootAddr `0xB02FF000`, ver `110-44.26` |
| `ibt-00a0-0291-pci.sfi` | `990,792` B | `42e5402ee7977a78c1b04c529ee82718d76ece130d44f5980b08f01aafa9a09b` | CSS0 `0x00010000` (RSA 644B), tag `0x06`, CSS1 `0x00020000` (ECDSA 320B), 4014 HCI cmds, `0xFC0E` bootAddr `0x10000800`, ver `110-44.26` |
| `ibt-00a0-0291-pci.ddc` | `4` B | `e0fb10fe29f60607d6507ced3f697492d9611f62c4765feaee59c4bd4101d3e7` | Raw hex `03 28 01 18` -> 1 DDC record (`len=3`, ID `0x0128`, val `0x18`) |

---

## 3. Key Engineering Audits & Fixes Over Track 5 Scaffold

Every API and hardware register was audited against **`acidanthera/MacKernelSDK`**, **`apple-oss-distributions/IOPCIFamily`**, **`apple-oss-distributions/xnu`**, **Apple macOS 15.5 SDK `IOUSBHost.framework`**, and **upstream Linux `torvalds/linux/drivers/bluetooth/{btintel_pcie.*,btintel.c}`**:

1. **MSI-X Compatibility with `MacKernelSDK` on macOS 26 Tahoe**:
   - `MacKernelSDK` (based on macOS 11 headers) lacks `IOPCIDevice::configureInterrupts()` and `kIOInterruptTypePCIMessagedX (0x00020000)`. Calling `fPciDevice->configureInterrupts(...)` directly fails compilation against `MacKernelSDK`.
   - Meanwhile, macOS 13–26 `IOPCIFamily` defaults non-Ethernet PCI devices to MSI unless `configureInterrupts(kIOInterruptTypePCIMessagedX, 1, 1, 0)` is invoked *before* `getInterruptType()`.
   - Fix: Invoke the exact LP64 Itanium ABI symbol `_ZN11IOPCIDevice19configureInterruptsEjjjj` exported by `com.apple.iokit.IOPCIFamily` (v2.9) before scanning `getInterruptType()` for `0x00020000` (MSI-X) with graceful fallback to `kIOInterruptTypePCIMessaged`.
2. **Fragmentation-Safe Late-Load Coherent DMA**:
   - Instead of requesting 256 KB (64 contiguous physical pages) for RX buffers (which can fail on late `kmutil load`), the control pool (`TFD+URBD0+FRBD+URBD1+4xIA+ctx_info` = 2,688 B) fits in a single 4 KB page, and each of the 32 TX and 64 RX 4 KB buffers is allocated as an individual 1-page 64-bit `IOBufferMemoryDescriptor` + `IODMACommand`.
3. **Real Blocking Event Synchronization & Proper Lock Hygiene**:
   - Replaced `IOSleep(1)` polling with `IOLockSleepDeadline` / `IOLockWakeup` using `clock_interval_to_deadline`.
   - Avoided `IOSimpleLockLockDisableInterrupt()` (which depends on `ml_set_interrupts_enabled` in `com.apple.kpi.unsupported`) because `IOInterruptEventSource` runs in workloop thread context; kext uses only public supported KPIs (`IOPCIFamily`, `bsd`, `iokit`, `libkern`, `mach`).
   - Added explicit `__sync_synchronize()` full memory barriers (`mfence`) around DMA descriptor/index updates and MMIO doorbells (`OSSynchronizeIO()` is an empty inline on x86_64).
4. **Complete 7-Selector `IOUserClient` Bridge**:
   - Implemented `kSelectorGetStatus (0)`, `kSelectorLoadFirmwareChunk (1)` (supports both 4 KB inline structs and out-of-line `IOMemoryDescriptor`), `kSelectorBootStage (2)` (Probe / IML+DSBR / OPFW+D0 / DDC+Mask / Full), `kSelectorSendHci (3)`, `kSelectorRecvHci (4)` (with blocking timeout), `kSelectorReset (5)`, and `kSelectorRegisterRxNotify (6)` (balanced `OSAsyncReference64` Mach port notification).
5. **Clean Built-In `LE_Set_Random_Address (0x2005)` Quirk**:
   - When an external host (`bluetoothd`) sends `LE_Set_Scan_Parameters (0x200B)`, the kext synchronously injects `0x2005` and swallows its internal Command Complete so `bluetoothd`'s HCI command flow counter stays synchronized.
6. **Verified Apple `IOUSBHostControllerInterface` VHCI Daemon (`btintel-vhcid.mm`)**:
   - Uses exact verified Objective-C methods of `IOUSBHostControllerInterface`, `IOUSBHostCIControllerStateMachine`, `IOUSBHostCIPortStateMachine`, `IOUSBHostCIDeviceStateMachine`, and `IOUSBHostCIEndpointStateMachine`, serialized on a single `dispatch_queue_t`.
   - Publishes a standard USB 2.0 Full-Speed Bluetooth Primary Controller (`0xE0/0x01/0x01`, VID `0x8087`, PID `0x0037`) with EP0 Control HCI CMD (`bmRT=0x20`), EP `0x81` Interrupt IN HCI EVT, EP `0x02`/`0x82` Bulk ACL (with TX packet reassembly & async RX pending transfer delivery), and Interface 1 Alt 0/1 Isochronous SCO (`0x03`/`0x83`).

---

## 4. Building

### Option A — Directly on ONEXPLAYER X2 (macOS 26.7.3 Tahoe)
```bash
cd /Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/build-kits/bt-pcie-e476
./build-local-macos.sh
```
*(Requires Xcode Command Line Tools: `xcode-select --install`.)*

### Option B — GitHub Actions CI (`macos-15`)
Push `.github/workflows/build-tahoe-bt-e476.yml` (either in the repo root or alongside `build-kits/bt-pcie-e476/`) and trigger **Build Tahoe Intel PCIe BT 8086:E476 (Route C)** via `workflow_dispatch`. Download the `oxpx2-bt-pcie-e476-tahoe.zip` artifact to macOS Tahoe.

---

## 5. Safe Staged Bring-Up Runbook (Zero Boot-Loop Risk)

> **Never install untested kexts into OpenCore EFI or `/Library/Extensions`!**  
> `test-bt-e476.sh` loads the kext strictly from `/tmp` at runtime via `kmutil load` and saves full `dmesg` + `ioreg` logs into `/Volumes/UNPLUGGED/logs/bt-e476/`.

### Prerequisites already active on ONEXPLAYER X2 macOS 26.7.3 Tahoe:
- `csr-active-config = 430A0000`
- `boot-args` includes `amfi_get_out_of_my_way=0x1 amfi=0x80`
- For **Stage B3** (`bluetoothd`), ensure `Lilu.kext` + `prebuilt/BlueToolFixup.kext` (v2.7.2) are active with boot-args `-btlfxboardid -btlfxallowanyaddr -btlfxa2dpcheck`.

### Stage B1 — PCIe BAR0, CSR Reset, MSI-X, DMA Rings, ROM Alive
```bash
sudo ./test-bt-e476.sh b1
```
**Expected pass**: `IntelPCIeBluetoothTransport` loads cleanly; `btintel-ctl status` shows `8086:E476`, MSI-X vector attached, `BOOT_STAGE` has `ROM|ALIVE`; `btintel-ctl probe` prints `platform=0x37 variant=0x1f (Scorpius Peak)` and `ibt-00a0-0291`.

### Stage B2 — Real 2-Stage Firmware Boot (`IML` -> `OPFW` -> `D0` -> `DDC`) + HCI Test
```bash
sudo ./test-bt-e476.sh b2
```
**Expected pass**:
- `ibt-00a0-0291-iml.sfi` boots (`bootAddr=0xB02FF000`), `DSBR (0xFC0A)` succeeds
- `ibt-00a0-0291-pci.sfi` boots (`bootAddr=0x10000800`), transitions to **D0**
- `ibt-00a0-0291-pci.ddc` applies 1 record (`0x0128`)
- `HCI_Reset (0x0C03)` -> `SUCCESS`
- `HCI_Read_Local_Version (0x1001)` -> Manufacturer `0x0002 (Intel Corp.)`
- `HCI_Read_BD_ADDR (0x1009)` -> Real ONEXPLAYER X2 hardware MAC address!

### Stage B3 — Virtual USB Bluetooth HCI (`btintel-vhcid`) -> Tahoe `bluetoothd`
```bash
sudo ./test-bt-e476.sh b3
```
**Expected pass**:
- `btintel-vhcid` publishes Virtual USB Host Controller + `Intel Scorpius Peak PCIe Bluetooth` (`0x8087:0x0037`) in `system_profiler SPUSBDataType`
- macOS 26.7.3 Tahoe System Settings -> Bluetooth turns **On** and discovers nearby BLE / Classic Bluetooth devices!

### Clean Unload
```bash
sudo ./test-bt-e476.sh unload
```

---

## 6. Persistent Install (boot-time) — as deployed on ONEXPLAYER X2

Design decision: **no OpenCore injection and no `/Library/Extensions` copy for the BT kext.** `IntelPCIeBluetoothTransport.kext` was loaded through the normal approved auxiliary kernel collection flow (`test-bt-e476.sh b1`), so it is already embedded in `/Library/KernelCollections/AuxiliaryKernelExtensions.kc` (alongside `MeowXE3`), which is loaded and matched against `8086:E476` on every boot. Adding a second copy via `OC/Kexts` would register the same bundle identifier twice (BootKC + AuxKC), and touching `/Library/Extensions` would make `kernelmanagerd` schedule an AuxKC rebuild/approval cycle that can disturb the already-approved `MeowXE3`. The OpenCore EFI is unchanged by this work (`BlueToolFixup 2.7.2` was already injected there).

Run once (idempotent, does not reboot):

~~~bash
sudo ./install-persistent.sh --bootstrap     # omit --bootstrap to only install; the daemon then starts at next boot
~~~

Resulting layout:

| What | Path |
|---|---|
| Firmware (default of `--firmware-dir`) | `/Library/Application Support/IntelPCIeBT/firmware/ibt-00a0-0291-{iml.sfi,pci.sfi,pci.ddc}` + `SHA256SUMS.txt` |
| Reference copy of the kext (not scanned by the kernel manager) | `/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext` |
| VHCI daemon (ad-hoc signed, entitlement `com.apple.developer.usb.host-controller-interface`) | `/usr/local/libexec/btintel-vhcid` |
| CLI | `/usr/local/bin/btintel-ctl` |
| LaunchDaemon (`root:wheel`, `0644`, `RunAtLoad` + `KeepAlive`, `ThrottleInterval 10`) | `/Library/LaunchDaemons/com.oxpx2.btintel-vhcid.plist` |
| Log (no `--verbose`) | `/var/log/btintel-vhcid.log` |

Check: `launchctl print system/com.oxpx2.btintel-vhcid` (state = running) and `system_profiler SPBluetoothDataType` (`State: On`). Once the LaunchDaemon is loaded, `test-bt-e476.sh b3` detects it and does not start a second daemon.

Known caveat: the AuxKC entry for this kext was created from a build directory under `/private/tmp`. The cached binary is what boots, so reboots are fine; but if the AuxKC is ever rebuilt (for example by installing another kext), reload the kext once from the reference copy with `sudo kmutil load -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext"` so its source path is permanent.
