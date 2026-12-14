# gfx-opt 0015: framebuffer fetch for NVMTL (2026-12-14, built + staged-tested, NOT deployed)

Base: 0012 (deployed). 0014 (rotbar) is NOT included. Source tree: X2 ~/sbtest/build-gfxopt/w0015/plugin (local git, 5d9afbc = 0012 baseline, 644c88f = 0015).
Binary: X2 ~/sbtest/build-gfxopt/NVMTLDriver.0015, sha256 740c76efc89a49a383097a46165730233037cfad70d4037abab22c081e2ae848 (unsigned build file; deploy42.sh ad-hoc re-signs, so the deployed sha differs).
Build: same clang line as 0012, 333 warnings (same set as 0012). The baseline rebuild matches NVMTLDriver.0012 except the 16-byte LC_UUID.

## Why
Our translator emits Metal [[color(n)]] reads (programmable blending) as SubpassData images at set 0 / binding 192+n. NVMTL 0012 moves fragment set 0 to 1 and has no binding 192 and no input attachments, so those reads were undefined. WindowServer hits this: its nvmtl.log says "fragment module declares descriptor binding 192 ... framebuffer fetch", and 222 of the 1054 modules in its spvcache read bindings 192..194 (216 with mask 0x7, 6 with 0x1), unconditionally, at entry.
In an app process 0012 even crashes: creating a pipeline with a [[color(0)]] fragment shader gets SIGFPE in ANV anv_nir_apply_pipeline_layout (tests/fetchtest.m).

## What was ported (upstream nullmoth/nvidia-macos-driver 5a81bd6 + 8190702 + 667fde3; same design as the IntelXe fork ref-yusuf 0.1.8)
- Colour-attachment images get VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT. Storage-image views keep the input bit in their usage list.
- Both render-pass makers (nvmtl_make_render_pass, the shape RenderPass2 maker) declare the colour attachments as input attachments in GENERAL layout, with a COLOR_ATTACHMENT_OUTPUT->FRAGMENT_SHADER by-region self-dependency. Every pass declares them, so render-pass compatibility holds.
- Pipeline creation: after the 0->1 fragment retarget, only the SubpassData variables with Binding 192..199 move to DescriptorSet 3 (nvmtl_spirv_fetch_retarget, which returns the mask). The layout gets set 3 = INPUT_ATTACHMENT bindings 192..199. Set 2 becomes an empty layout when there is no heap.
- bind_set binds set 3 to the open pass's colour views. A missing attachment gets g_dummyImg (8190702). The draw goes behind a by-region barrier. There is one set per pass and mask (667fde3). Sets come from separate pools and are freed at retire, never recycled into the main-layout free list.
- nvmtl_fetch_split (8190702, the upstream L8068-8075 stale-cursor-edge fix) draws small (<= NVMTL_FETCH_SPLIT_MAX, default 256) single-instance triangle-list fetch draws one triangle at a time, with the barrier between triangles. Instanced draws stay whole (upstream also splits by baseInstance; not ported).
- Not ported: ce7f624 copy-emulated fetch. It only runs when fetch is off (NVMTL_FETCH_COPY) and needs nvmtl_fetch_copy.h. Real input attachments make it unnecessary. Also not ported: upstream's fetch_zero (a dummy set when fetch is off), so that off = exactly 0012; and fetch-order overlap runs (a perf optimisation).
- Upstream keeps fetch OFF in WindowServer (NVMTL_FBFETCH_WS opt-in). The IntelXe/AMD fork turns it ON in WindowServer for non-NVIDIA ("without fetch the lock-screen clock box composited solid black on the B580"). Ours: ON by default everywhere.

## Switches (read once per process: reboot for WindowServer)
- /var/db/nvmtl-fetch-off or NVMTL_NO_FBFETCH=1: fetch off, which is exactly 0012 behaviour.
- /var/db/nvmtl-fetch-unordered or NVMTL_FETCH_UNORDERED=1: no per-triangle split. NVMTL_FETCH_SPLIT_MAX=N sets the split limit.
- /var/db/nvmtl-dontcare-clears (or the existing NVMTL_DONTCARE_CLEARS=1): MTLLoadActionDontCare clears again. The default is unchanged (keeps).
- Flag files are checked with sandbox_check(NO_REPORT) first, so sandboxed apps produce no deny reports.

## Tests (X2 app process, staged bundle ~/sbtest/stage0015 via libredir MTL_PLUGIN_OVERRIDE; WindowServer untouched)
tests/fetchtest.m and tests/runft.sh:
- A: clear, then solid on the left half, then a 2-triangle fetch add. Left 64 160 0 / right 128 32 0: correct.
- B: one draw covering each pixel twice. 192 64 0: correct, ordered by the split. With UNORDERED it is 128 32 0 (stale in-draw read, the upstream bug).
- C: a CA-style color(0..2) shader in a one-attachment pass. 128 32 0: correct, and the dummy reads 0.
- D: an IOSurface BGRA target. 0 64 192 255: correct.
- Fetch off and live 0012 both get SIGFPE in ANV pipeline creation (the same as before).
- pubtest/pt with 0015 staged: PASS.
- The SPIR-V rewrite over WindowServer's 1054 cached modules: 222 rewritten, set-3 decorations = popcount(mask) in all of them.

## Deploy / verify / rollback (not done)
Deploy: bash ~/sbtest/deploy42.sh ~/sbtest/build-gfxopt/NVMTLDriver.0015, then reboot (logout does not restart WindowServer on macOS 26).
Verify: sudo -n grep -E 'gfx-opt 0015|band this device|could not be made|drawn whole' /private/var/folders/zz/zyxvpxvq6csfxvn_n00000b000002r/T/WindowServer/nvmtl.log. Expect "framebuffer fetch ON" and "render pipeline reads [[color(n)]] mask 0x7 - bound at set 3", and no "could not be made".
Rollback: bash ~/sbtest/deploy42.sh ~/sbtest/build-gfxopt/NVMTLDriver.0012 (deployed sha d83b6b03731d), then reboot. Or: sudo touch /var/db/nvmtl-fetch-off, then reboot.
Risks: GENERAL layout on every colour attachment and the per-triangle barriers may cost WindowServer some GPU time. This has not been proven on the WindowServer desktop.

