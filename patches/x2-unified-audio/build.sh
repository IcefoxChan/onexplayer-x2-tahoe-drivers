#!/bin/bash
# Build X2 unified audio on the X2 itself (clang + CLT, no Xcode).
# Needs: BlackHole 6008d29, xiph/speexdsp, rnnoise-0.2 under SRC (default ~/x2audio/x2-audio-dsp).
set -e
D="$(cd "$(dirname "$0")" && pwd)"; [ -n "$SRC" ] || SRC=$HOME/x2audio/x2-audio-dsp; B="$D/build"; mkdir -p "$B/obj"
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
for f in mdf preprocess filterbank fftwrap kiss_fft kiss_fftr; do
  clang $CFL -DFLOATING_POINT -DUSE_KISS_FFT -DEXPORT= -I$SP/include -I$SP/libspeexdsp -c $SP/libspeexdsp/$f.c -o "$B/obj/sp_$f.o"; OBJS="$OBJS $B/obj/sp_$f.o"; done
clang $CFL -I$SRC/rnnoise-0.2/include -I$SP/include -o "$B/x2-mic-denoise" "$D/x2-mic-denoise.c" $OBJS -framework CoreAudio -framework CoreFoundation
codesign -f -s - -i x2-mic-denoise-55554944969c9e8dc9ff320d9dcead64cc235f28 "$B/x2-mic-denoise"
# X2 Harman Speaker HAL plug-in (BlackHole 6008d29, GPL-3, renamed; volume range -48..0 dB)
DRV="$B/X2HarmanSpeaker.driver"; rm -rf "$DRV"; mkdir -p "$DRV/Contents/MacOS"
sed 's/kVolume_MinDB                       = -64.0/kVolume_MinDB                       = -48.0/' $SRC/BlackHole/BlackHole/BlackHole.c > "$B/obj/X2HarmanSpeaker.c"
grep -q "kVolume_MinDB                       = -48.0" "$B/obj/X2HarmanSpeaker.c"
clang $CFL -bundle -o "$DRV/Contents/MacOS/X2HarmanSpeaker" "$B/obj/X2HarmanSpeaker.c" -framework CoreAudio -framework CoreFoundation -framework Accelerate \
  -DkDriver_Name='"X2HarmanSpeaker"' -DkHas_Driver_Name_Format=0 -DkDevice_Name='"X2 Harman Speaker"' -DkManufacturer_Name='"X2 Hackintosh"' \
  -DkPlugIn_BundleID='"local.x2.HarmanSpeaker"' -DkNumber_Of_Channels=2
cp "$D/X2HarmanSpeaker-Info.plist" "$DRV/Contents/Info.plist"
codesign -f -s - "$DRV"
clang -O2 -o "$B/x2-audio-tool" "$D/x2-audio-tool.c" -framework AudioToolbox -framework CoreAudio -framework CoreFoundation
codesign -f -s - -i x2-audio-tool "$B/x2-audio-tool"
echo BUILD OK
