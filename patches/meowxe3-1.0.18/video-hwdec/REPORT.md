# ONEXPLAYER X2 (Arc B370 Xe3 8086:B081, macOS 26.7.3) — 硬件视频解码 staging 2026-12-13

**状态：全部离线验证通过，未安装、未重启、未改动 /Library /System OC_EFI。**

## 1. Mesa ANV（Vulkan Video 启用）
- 源码：Mesa bffd91947efc（26.3.0-devel）+ mesa-macos-d96eaca + ericek 0001-0008 + 0009 + **新 0012**（macOS 默认打开 Vulkan Video 解码；`ANV_NO_VIDEO=1` 关闭）
- `-Dvideo-codecs=all`（26.3 支持的值：h264dec/h265dec/av1dec/vp9dec/h264enc/h265enc/av1enc/...）
- 导出符号与线上 ANV 完全一致（143/143）；Zink GL 冒烟测试与线上 ANV 渲染 PPM 逐字节相同。
- X2 Xe3 上实际公布的扩展（无需任何环境变量）：
  VK_KHR_video_queue, VK_KHR_video_decode_queue, VK_KHR_video_decode_h264, VK_KHR_video_decode_h265,
  VK_KHR_video_decode_av1, VK_KHR_video_decode_vp9, VK_KHR_video_maintenance1, VK_KHR_video_maintenance2
  队列族 qf2 = VIDEO_DECODE（videoCodecOperations 0xf）。
- **编码：不公布**。上游 ANV `hw_video_encode_supported = verx10 <= 125`，Xe2/Xe3 没有 VDEnc 实现；
  `ANV_DEBUG=video-encode` 只给出 encode 队列（0x30000）但没有任何 encode 扩展 → 不可用。需要移植 widlarizer/yusuf 的 Xe2 VDEnc 系列（xe2-venc 0002-0018、patches 0010/0012/0015）到 Xe3 再测，今晚没做（编码引擎挂死有风险）。

## 2. 真机硬解（ffmpeg 9.0.2 -hwaccel vulkan，独立 VK_ICD_FILENAMES 指向 staging ANV）
测试片段：testsrc2，x264/x265/SVT-AV1/libvpx 编码；参考 = 软件解码 framemd5。
| 片段 | 帧 | 逐帧 MD5 | HW 解码 (300f wall / CPU) | X2 CPU 软解 (wall / CPU) |
|---|---|---|---|---|
| H.264 High 1080p B帧 | 300/300 | **bit-exact** | 1.04 s / 0.10 s (~289 fps) | 0.46 s / 1.89 s |
| HEVC Main 1080p | 300/300 | **bit-exact** | 0.45 s / 0.10 s (~670 fps) | 0.98 s / 2.71 s |
| HEVC Main10 1080p | 300/300 | **bit-exact** | 0.69 s / 0.10 s (~430 fps) | — |
| AV1 Main 1080p | 300/300 | **bit-exact** | 0.45 s / 0.05 s (~670 fps) | （本构建无软件 AV1） |
| VP9 Profile0 1080p | 300/300 | **bit-exact** | 2.38 s / 0.09 s (~126 fps) | 0.59 s / 1.67 s |
| HEVC 2160p | 120/120 | **bit-exact** | 1.20 s / 0.15 s (~100 fps) | 0.83 s / 3.22 s |
（wall 含 Vulkan 设备初始化；HW 解码 CPU 占用下降 ~95%。VP9 偏慢：参考项目 patch 0079（两个 MV buffer 交替）未移植。）

## 3. VideoToolbox 桥（yusufklncc intel-gpu-macos-driver @235a2f6, MIT）
- FFmpeg 9.0.2 + 10 个补丁 → libavcodec.63 / libavutil.61（LGPL，共享库，仅 AV1/H264/HEVC/VP9 + Vulkan hwaccel）
- libintelxeav1dec.dylib（intelxeav1.c + vtdirect 直通 Vulkan Video 路径，0 warning）
- VTDecompressionSession 离线测试（vtdec --lib，进程内 VTRegisterVideoDecoderWithInfo），NV12/P010 逐图 MD5：
| 片段 | 结果 | 路径 | 解码器 fps |
|---|---|---|---|
| H.264 1080p | 300/300 bit-exact, hardware=yes | direct | 197 |
| HEVC 1080p | 300/300 bit-exact | direct | 444 |
| HEVC Main10 1080p | 300/300 bit-exact | direct | 330 |
| AV1 1080p | 300/300 bit-exact | libavcodec（direct 因 "41 session memory bindings" 回退；参考 mesa patch 0100 未移植） | 317 |
| VP9 1080p (mp4) | 300/300 bit-exact | direct | 114 |
| HEVC 2160p | 120/120 bit-exact | direct | 230 |

## 4. 插件集成（1.0.17 unified NVMTLDevice.m）
- 新文件 `nvmtl_intel_hwdec.inc.m`（构造函数在 bundle 加载时注册，覆盖 VTDecoderXPCService；只在有 NMXAccel + Intel 显示类 PCI 设备时生效；跳过 WindowServer；WebKit 需 opt-in）
- 注册：av01/vp09 rating 1000，avc1 1000，hvc1/hev1 300；工厂是 stub，首个 session 时才 dlopen 解码库；库与目录必须 root 拥有且不可组/他人写。
- 伴随库路径：<插件>/Contents/MacOS/../../../nvmtl/（标准安装 = /Library/GPUBundles/nvmtl，重定位 MeowXE3 = MeowXE3/nvmtl）
- 开关：`NVMTL_NO_HWDEC=1` 或 `sudo touch /Library/GPUBundles/nvmtl/no-hwdec`（全关）；`NVMTL_NO_HWDEC_AVC=1` / no-hwdec-avc（H.264/HEVC 不注册）；`hwdec-webkit` 文件 / `NVMTL_HWDEC_WEBKIT=1`（Safari 进程 opt-in）；`ANV_NO_VIDEO=1`（ANV 层关闭）。
- 编译：与 1.0.17 同 flags，**0 新 warning**（333/333）；新增未定义符号仅 CF/IOKit/lstat。codesign --verify --strict --deep 通过（标准 bundle 与 MeowXE3 重定位树均通过；重定位树 /Library/GPUBundles 引用残留 0）。
- 注册代码离线测试：同一份 .inc.m 编成 harness dylib，DYLD_INSERT_LIBRARIES 注入 vtdec（不用 --lib）→ 6 个片段全部 hardware=yes 且 bit-exact；NVMTL_NO_HWDEC=1 → av01 -12906；NVMTL_NO_HWDEC_AVC=1 → avc1 -12906（X2 无其他硬解）。

## 5. 安装（未执行，需要 ice 确认）
`sudo bash install-hwdec.sh`（叠加在 1.0.17 上，自动备份）；`--meowxe3` 同时更新 Safari Option A 系统副本。
回滚：`sudo bash rollback-hwdec.sh`。生效：新开的 app；注销/重启后 WindowServer 才加载新插件二进制。

## 注意事项
- 新 ANV 替换线上 libvulkan_intel.dylib（同一配方重编 + video）。符号/渲染冒烟一致，但尚未在 WindowServer 真负载下跑过 → 建议先装、注销重登验证桌面，再测 QuickTime/Safari。
- AV1 direct 路径与 VP9 性能补丁（参考 mesa 0079/0100）、Xe3 硬件编码均未做。
- 未测：VTDecoderXPCService 沙盒内真加载（需安装后验证；参考项目 mesa 0009 的 anon_file 已包含在 ericek 0003 中）、Safari/QuickTime 实机播放。
