# K2445 re-enumeration / shutdown panic (IOHIDDevice::didTerminate) — VoodooInput 1.1.12 + VoodooI2CHID dispatch fix + HIDTerminateFix 1.0.1

Verified on the ONEXPLAYER X2, macOS 26 Tahoe 25G342, 2026-12-13.

## Symptom

Detaching/re-attaching the magnetic K2445 keyboard/touchpad (USB 1A86:1305; a USB re-enumeration) or a shutdown/restart
panicked (or hung) in the IOKit terminate thread:

```
IOEventSource::closeGate + 0x9                     CR2 0x30 / 0x31 / 0x48, RDI = 0
IOHIDDevice::didTerminate + 0x27  (IOHIDFamily)
IOService::actionDidTerminate + 0x1ad
IOWorkLoop::runAction + 0x3e
IOService::terminateWorker + 0x659
IOService::terminateThread + 0x107
```

## Root cause

`IOService::actionDidTerminate` calls the client's didTerminate slot. For the VoodooI2C precision-touchpad event
driver (`VoodooI2CPrecisionTouchpadHIDEventDriver`, an `IOHIDEventService`, provider `IOHIDInterface`) that slot
dispatches at run time into Apple's `IOHIDDevice::didTerminate`. IOHIDDevice code then reads `this+0xc8`
(IOHIDDevice `_reserved`; in the Voodoo driver it is `digitiser.fingers`), follows `+0x48` as the event source
and calls `closeGate` on garbage / NULL.

## Fix (three parts, all loaded together)

| Part | Version / UUID | What it does |
|---|---|---|
| `VoodooInput.kext` (VoodooI2C PlugIn) | 1.1.12, A8D88D05-644A-3C8C-929C-5F303733746F | Terminate guard for the simulator/actuator nubs (`voodooinput-1.1.12.diff`) |
| `VoodooI2CHID.kext` | 1, 3E4B5B74-3328-335C-976F-EC05698731BE | `VoodooI2CJOJ43Dispatch.h`: Multitouch, PrecisionTouchpad, Touchscreen and SensorHub event drivers define didTerminate / setProperty(OSSymbol*,OSObject*) / configureReport / updateReport themselves and call the IOService / IORegistryEntry code by symbol (`voodooi2chid-dispatch.diff`). Also ships TouchscreenCollectionEvents = false (`voodooi2chid-touchscreen-collection-off.diff`) |
| `HIDTerminateFix.kext` (Lilu plugin, new) | 1.0.1, 5C219153-E7B7-37E8-BEF0-A86A402B438E | Routes `IOHIDDevice::willTerminate/didTerminate`. Before touching `this+0xc8` it checks `OSDynamicCast(IOHIDDevice, this)`; non-IOHIDDevice objects, or an IOHIDDevice with an invalid `_reserved` / event source, are forwarded to `IOService::willTerminate/didTerminate` and logged (tag non-hid / bad-res / bad-es, class, provider, vptr, caller). Log: `sysctl debug.hidtermfix`. Disable with boot-arg `-htfoff` |

The VoodooI2CHID override alone did **not** stop the misdispatch on this machine (the precision-touchpad slot still
reaches IOHIDDevice::didTerminate once per re-enumeration), so HIDTerminateFix is the part that actually prevents the
panic. Keep all three.

OpenCore `Kernel -> Add`: `HIDTerminateFix.kext` directly after `Lilu.kext` (see `EFI-TEMPLATE/OC/config.plist`);
`VoodooInput.kext` replaces `VoodooI2C.kext/Contents/PlugIns/VoodooInput.kext`.

## Build

All kexts are built with CLT clang + MacKernelSDK, `-target x86_64-apple-macos10.11 -fapple-kext`, an Xcode-equivalent
`kext_info.c` (`_kmod_info`) and `-Wl,-ld_classic` so `nindirectsyms == 0` (required for OpenCore injection on Tahoe),
then ad-hoc signed. `hidterminatefix/build-htf.sh` is the HIDTerminateFix build (needs a Lilu 1.7.2 checkout for
`plugin_start.cpp` and the Lilu headers). The diffs are against the trees used for the previous builds (VoodooI2CHID
with the patches in `patches/i2c-gpio-pantherlake/`; VoodooInput with `patches/voodoo-input-shutdown-panic/`).

## Verification (2026-12-13, X2, OpenCore injection)

| Test | Result |
|---|---|
| Boot | HIDTerminateFix 1.0.1, VoodooI2CHID 3E4B5B74, VoodooInput 1.1.12 loaded; K2445 mounted; NVTK0603 TouchscreenActiveMode = 3, TouchscreenActiveCollectionEvents = No; 0 VoodooInput/Multitouch/Magic nodes under TPL1 |
| K2445 re-enumeration x2 | rc = 0, K2445 re-attached both times, **0 panics**; `debug.hidtermfix` hits = 1 per re-enumeration: `did non-hid this=VoodooI2CPrecisionTouchpadHIDEventDriver provider=IOHIDInterface`, caller actionDidTerminate+0x1ad |
| Unassisted restart after re-enumeration (x3, incl. one with the previous VoodooI2CHID build) | back on SSH in ~30 s, **0 panics** |
| Without HIDTerminateFix (VoodooI2CHID dispatch fix only) | re-enumeration and shutdown still panic (same backtrace) |
| Display sleep/wake | not tested yet (`pmset displaysleepnow` returns error 1004 without a logged-in GUI session) |
