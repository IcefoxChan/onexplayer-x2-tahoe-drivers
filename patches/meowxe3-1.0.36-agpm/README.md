# MeowXE3 1.0.36: AGPM (AppleGraphicsPowerManagement) drives the GPU clock limits

1.0.35 + Apple's AGPM attached to our GPU the way it drives native Intel iGPUs. Apple's AGPM kext is not modified.

## Findings (reverse-engineered from AGPM 137 and AppleIntelICLLPGraphicsFramebuffer, extracted from SystemKernelExtensions.kc with kcx.py)
- AGPMController looks up Machines[board-id][ "Vendor%04xDevice%04x" or GPU name ]. Board Mac-5F9802EFE386AA28 only had "IGPU"; our GPU is "GFX0",
  so AGPM made an empty AGPM object (Heuristic-ID -1, control-id 17) registered as an external GPU.
- The Intel interface is the framebuffer: IOFramebuffer setAttribute/getAttribute with four-char codes. AGPM's 0xe3ff8014
  (kApplePrivateMessageFBSetAttribute) is its own IOCommandGate action (AGPM::_doAction), which ends in fFB->setAttribute.
- Intel = heuristic 2: AGPM pushes parameters (setPMAttributes), plimit from X86PlatformPlugin gpu-internal-plimit-notification,
  boost, floor/ceiling, cap; the driver does the DVFS.
- set: ' pen' ' pcp'(ptr) ' g3c' ' gcf' ' g2f' ' g3f' ' lpe' ' ctc'(ptr) ' rcx'(ptr) ' cpg'(ptr) ' cap' ' bst' ' p2l' ' tml' ' prs' ' agl' 'sfre' 'ssli'
  get: ' min' 'gnps' ' vft' ' dgs' ' prt' ' prg' 'gsli' 'gfre'

## Change
- Info.plist: personality AGPM-MeowXE3 (IOClass AGPMController, CFBundleIdentifier com.apple.driver.AGPM, IOProbeScore 5000),
  Machines = only Mac-5F9802EFE386AA28: Apple's IGPU entry + GFX0 (copy of IGPU, Heuristic ID 2, control-id 16, GT2/GT3Floor 8, BoostPState 44, LogControl 4).
- nmx_fb.cpp: NMXGPUFB set/getAttribute -> nmx_agpm_attr_hook (set by xe module).
- nmx_xe_module.c: waitboost work item now owns SLPC min AND max: max = min(RP0, AGPM g3c/gcf/p2l/cap, testceil);
  min = boost (waitboost or AGPM ' bst') ? max : max(our floor 1500, AGPM floor) clamped to max. Units: <=64 = 50 MHz ratio, else MHz.
  get ' min' = RPn/50, 'gnps' = (RP0-RPn)/50+1; other gets unsupported.
- Counters (ioreg -rc NMXGPU -l -d1 | grep MeowXE3): AGPMSets/Gets/Unsupported/LastAttr/LastValue/FloorMHz/CeilingMHz/CeilG3C/CeilGCF/
  PlimitMHz/CapPercent/ThermalSets/BoostSets/Boost/Boosts/CappedBoosts/Applies/TestCeil, GPUMinMHz/GPUMaxMHz, WaitBoost*.
- Switches (NVRAM, re-read about once a second while the GPU works): meowxe3-agpm=2 off (as 1.0.35), =3 observe only;
  meowxe3-agpm-testceil=MHz fake AGPM ceiling for testing.

## Build/install
p136.py on the Mac build host (anchors on 1.0.35 sources), run136.sh, then binary -> stage136/MeowXE3.kext, Info.plist from 1.0.35 + personality, codesign -s -.
install-136.sh on X2 (backs up, rebuilds AuxKC with the 5 kexts). Rollback: ~/sbtest/gpurot/rollback.sh ~/meowxe3-backups/pre-fbpm136-20261215-051622 + reboot.
