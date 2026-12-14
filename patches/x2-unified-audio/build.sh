#!/bin/bash
# Build X2 unified audio v3 on the X2 itself (clang + CLT, no Xcode).
# Needs under SRC (default ~/x2audio/x2-audio-dsp): BlackHole 6008d29, xiph/speexdsp (kiss_fftr only), rnnoise-0.2,
#   webrtc-audio-processing v2.1 built static (WAP=prefix, ABSL=dir with libabsl_*.a), onnxruntime-osx-x86_64-1.20.1 (ORT).
set -e
D="$(cd "$(dirname "$0")" && pwd)"; [ -n "$SRC" ] || SRC=$HOME/x2audio/x2-audio-dsp; B="$D/build"; [ -n "$BOUT" ] && B=$BOUT; mkdir -p "$B/obj"
[ -n "$WAP" ] || WAP=$SRC/wapinst; [ -n "$ABSL" ] || ABSL=$SRC/absl; [ -n "$ABSLINC" ] || ABSLINC=$SRC/absl-include; [ -n "$ORT" ] || ORT=$SRC/onnxruntime-osx-x86_64-1.20.1
CFL="-O2 -arch x86_64 -mmacosx-version-min=13.0 -w"
RN=$SRC/rnnoise-0.2/src; SP=$SRC/speexdsp
cat > "$SP/include/speex/speexdsp_config_types.h" <<'EOF'
#ifndef SPEEXDSP_CONFIG_TYPES_H
#define SPEEXDSP_CONFIG_TYPES_H
#include <stdint.h>
typedef int16_t spx_int16_t; typedef uint16_t spx_uint16_t; typedef int32_t spx_int32_t; typedef uint32_t spx_uint32_t;
#endif
EOF
OBJS=""
for f in denoise rnn pitch kiss_fft celt_lpc nnet nnet_default parse_lpcnet_weights rnnoise_data rnnoise_tables; do
  clang $CFL -I$SRC/rnnoise-0.2/include -I$RN -c $RN/$f.c -o "$B/obj/rn_$f.o"; OBJS="$OBJS $B/obj/rn_$f.o"; done
for f in kiss_fft kiss_fftr; do
  clang $CFL -DFLOATING_POINT -DUSE_KISS_FFT -DEXPORT= -I$SP/include -I$SP/libspeexdsp -c $SP/libspeexdsp/$f.c -o "$B/obj/sp_$f.o"; OBJS="$OBJS $B/obj/sp_$f.o"; done
# NPU=dir with meownpu_rt.h, meownpu_rt.o, libnpu_elf.a (meownpu-rt, built on the Mac host) enables --npu-denoise (DTLN on the Intel NPU)
NPUDEF=""; NPULIB=""; if [ -n "$NPU" ]; then NPUDEF="-DX2_NPU -I$NPU"; NPULIB="$NPU/meownpu_rt.o $NPU/libnpu_elf.a -framework IOKit"; fi
clang $CFL $NPUDEF -DFLOATING_POINT -DUSE_KISS_FFT -I$SP/include -I$SP/libspeexdsp -I$ORT/include -c "$D/dtln.c" -o "$B/obj/dtln.o"
clang++ $CFL -std=c++17 -I$WAP/include/webrtc-audio-processing-2 -I$ABSLINC -DWEBRTC_POSIX -DWEBRTC_MAC -c "$D/aec3.cc" -o "$B/obj/aec3.o"
clang $CFL -I$SRC/rnnoise-0.2/include -c "$D/x2-mic-denoise.c" -o "$B/obj/main.o"
clang++ $CFL -o "$B/x2-mic-denoise" "$B/obj/main.o" "$B/obj/aec3.o" "$B/obj/dtln.o" $OBJS $WAP/lib/libwebrtc-audio-processing-2.a $ABSL/libabsl_*.a $NPULIB \
  -L$ORT/lib -lonnxruntime -Wl,-rpath,/usr/local/lib/x2audio -framework CoreAudio -framework CoreFoundation -framework Foundation
codesign -f -s - -i x2-mic-denoise-55554944969c9e8dc9ff320d9dcead64cc235f28 "$B/x2-mic-denoise"
# HAL plug-ins (BlackHole 6008d29, GPL-3, renamed). Each bundle = one visible single-direction device + one hidden twin
# (kDevice2_IsHidden) sharing the driver's in-process ring buffer and clock; the daemon opens the twin by UID.
DRV="$B/X2HarmanSpeaker.driver"; rm -rf "$DRV"; mkdir -p "$DRV/Contents/MacOS"
sed 's/kVolume_MinDB                       = -64.0/kVolume_MinDB                       = -48.0/' $SRC/BlackHole/BlackHole/BlackHole.c > "$B/obj/X2HarmanSpeaker.c"
grep -q "kVolume_MinDB                       = -48.0" "$B/obj/X2HarmanSpeaker.c"
clang $CFL -bundle -o "$DRV/Contents/MacOS/X2HarmanSpeaker" "$B/obj/X2HarmanSpeaker.c" -framework CoreAudio -framework CoreFoundation -framework Accelerate \
  -DkDriver_Name='"X2HarmanSpeaker"' -DkHas_Driver_Name_Format=0 -DkDevice_Name='"X2 Harman Speaker"' -DkDevice2_Name='"X2 Harman Speaker Tap"' -DkManufacturer_Name='"X2 Hackintosh"' \
  -DkPlugIn_BundleID='"local.x2.HarmanSpeaker"' -DkNumber_Of_Channels=2 -DkDevice_HasInput=0 -DkDevice_HasOutput=1 -DkDevice2_HasInput=1 -DkDevice2_HasOutput=0 -DkDevice2_IsHidden=1
cp "$D/X2HarmanSpeaker-Info.plist" "$DRV/Contents/Info.plist"; codesign -f -s - "$DRV"
DRV="$B/X2CleanMic.driver"; rm -rf "$DRV"; mkdir -p "$DRV/Contents/MacOS"
clang $CFL -bundle -o "$DRV/Contents/MacOS/X2CleanMic" $SRC/BlackHole/BlackHole/BlackHole.c -framework CoreAudio -framework CoreFoundation -framework Accelerate \
  -DkDriver_Name='"X2CleanMic"' -DkHas_Driver_Name_Format=0 -DkDevice_Name='"X2 Clean Mic"' -DkDevice2_Name='"X2 Clean Mic Feed"' -DkManufacturer_Name='"X2 Hackintosh"' \
  -DkPlugIn_BundleID='"local.x2.CleanMic"' -DkNumber_Of_Channels=2 -DkDevice_HasInput=1 -DkDevice_HasOutput=0 -DkDevice2_HasInput=0 -DkDevice2_HasOutput=1 -DkDevice2_IsHidden=1
cp "$D/X2CleanMic-Info.plist" "$DRV/Contents/Info.plist"; codesign -f -s - "$DRV"
clang -O2 -o "$B/x2-audio-tool" "$D/x2-audio-tool.c" -framework AudioToolbox -framework CoreAudio -framework CoreFoundation
codesign -f -s - -i x2-audio-tool "$B/x2-audio-tool"
echo BUILD OK

