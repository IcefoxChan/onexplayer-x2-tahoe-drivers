# JOJ-44 YouTube Shorts stutter (X2, 2026-12-13) - read-only on X2, nothing installed, no reboot
Patch: /tmp/meow-tracks/joj44-shorts-video.diff (parts: nvmtl-plane-rows.diff, intelxeav1-device-linger.diff)
Evidence: Chrome history = Shorts watched in Chrome 00:56-00:57 X2/PST (16:56-16:57 Taipei). Chrome GPU process (Google
Chrome Helper (Aperitif), pid 1031) has libintelxeav1dec + libavcodec mapped; headless Chrome repro: mediaCapabilities
AV1/VP9/H.264 1080x1920 powerEfficient=true, sample of GPU process shows io.github.yusufklncc.intelxe.av1.emit queue +
DecodeFrame/avcodec -> Shorts decode on the B370 through meow hwdec (AV1 via libavcodec: "41 session memory bindings").
Steady-state decode is fine (AV1 1.5-2 ms, H.264 3.7-4.4, VP9 10.5-14 ms per 1080x1920 frame).
Root causes: (1) Vulkan device torn down/rebuilt per session churn: create 40-60 ms + teardown 40-66 ms; with the device
kept: create 0.4-1.7 ms, teardown 2-22 ms (churn.m KEEP=1). (2) 720/540/480-wide portrait planes (row 736/544/480) refused by
row%64 -> private copies; patch -> zero-copy, ~2x less GPU-side time, texel-exact. Also seen: Chrome GPU "Metal Compiling
Shader" bursts during Shorts (00:55:14 x6, 00:56:13-33 x9, 00:57:14-17 x5) -> JOJ-41 shader-cache area.
VP9 direct path slow (10-14 ms/frame, mesa 0079 not ported) - not patched.
Test tools on X2: /tmp/joj44 (vtprobe, churn, vtdec, vdbench, cvdl, clips, nv/ builds, vt/ objects).
