# MeowXE3 1.0.34 — first display sleep after boot killed WindowServer (fbpower)

Symptom: on the first display sleep after boot, the boot WindowServer got no display-sleep notification. It kept
submitting to the powered-off pipe ("Invalid display", "Fallback GPU Display Pipe transaction submission failed"),
the display stayed unready for 10 s, and the watchdog killed it ("Display not ready"). A replacement WindowServer survived.

Root causes and fixes (all in xnu/nmx_fb.cpp):
1. p133 (1.0.33): NMXIntelExtGPUFB answered getAttribute(kIOHardwareCursorAttribute) with kIOReturnUnsupported.
   IOFramebuffer::open returns the last err it saw for an offline head, so the boot WS's open of the ext head failed
   (0xe00002c7 with opened=1). The WS never sent kIOFBWSStartAttribute for it, so the IOFBController shared with the
   panel head (IOFBDependentIndex 0/1) kept fWsWait bit 1 and never sent the WS the power-down notification. The fix
   answers 0/success, and an open that IOFramebuffer completed is reported as success.
2. p134 (1.0.34): IOFBController::systemWork runs checkPowerWork (pipe WillPowerOff, DPMS off) before notifyServer(sleep)
   in the same pass, so a frame could still hit the disabled pipe. The fix passes a panel power-down to
   IOFramebuffer::setPowerState 750 ms later from a thread call. NVRAM meowxe3-fbpwr-delay=2 turns this off.
   ioreg MeowXE3PwrDelays counts the delays.
3. p130 (1.0.30): the panel fb registered its power driver while NMXGPU was still powering up. It sat at PM state 0
   with the panel lit, and AppleBacklightDisplay was capped at 0. The fix calls changePowerStateTo(2) after
   registerPowerDriver and releases it once the IODisplay child is at 2 or higher (60 s max).
   ioreg MeowXE3PMHold shows the state (1 holding, 2 released, 3 timeout). NVRAM meowxe3-fbpm-hold=2 turns it off.
4. p132: diagnostics. ioreg MeowXE3OpenDiag records the first 8 open() calls per head.

Verified: boot 1 passed 5/5 sleep/wake cycles with the boot WS (same pid), and boot 2 passed 3/3. refused=0.
Rollback: ~/sbtest/gpurot/rollback.sh ~/meowxe3-backups/pre-fbpm130-20261214-151115 (1.0.29), then reboot.
