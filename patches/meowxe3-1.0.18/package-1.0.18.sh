#!/bin/bash
set -euo pipefail
B=/private/tmp/meow-build-unified-1.0.18; W=$B/kernel-work; O=$B/kernel; SC=/tmp/meow-build-scanout/kernel
V=1.0.18
rm -rf $O; mkdir -p $O/branded
ditto $W/out-gpu-1018/NMXGPU.kext $O/NMXGPU.kext
ditto $SC/NMXAccel.kext $O/NMXAccel.kext
mkdir -p $O/branded/MeowXE3.kext/Contents/MacOS $O/branded/MeowXE3Accel.kext/Contents/MacOS
cp $O/NMXGPU.kext/Contents/MacOS/NMXGPU $O/branded/MeowXE3.kext/Contents/MacOS/MeowXE3
cp $O/NMXAccel.kext/Contents/MacOS/NMXAccel $O/branded/MeowXE3Accel.kext/Contents/MacOS/MeowXE3Accel
for k in MeowXE3 MeowXE3Accel; do plutil -convert xml1 -o $O/branded/$k.kext/Contents/Info.plist $SC/branded/$k.kext/Contents/Info.plist; done
plutil -convert xml1 -o $O/NMXGPU.kext/Contents/Info.plist $SC/NMXGPU.kext/Contents/Info.plist
for k in NMXGPU NMXAccel branded/MeowXE3 branded/MeowXE3Accel; do
  P=$O/$k.kext/Contents/Info.plist
  /usr/libexec/PlistBuddy -c "Set :CFBundleVersion $V" -c "Set :CFBundleShortVersionString $V" $P
  plutil -lint $P
  rm -rf $O/$k.kext/Contents/_CodeSignature
  codesign -fs - $O/$k.kext 2>&1 | grep -v 'replacing existing' || true
  echo "$k: id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' $P) ver=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' $P)/$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' $P)"
  codesign --verify --strict --deep --verbose=1 $O/$k.kext 2>&1 | tr '\n' ' '; echo " rc=$?"
done
echo "== MeowXE3Accel IOGLBundleName: $(/usr/libexec/PlistBuddy -c 'Print :IOKitPersonalities:NVAccel:IOGLBundleName' $O/branded/MeowXE3Accel.kext/Contents/Info.plist 2>&1)"
echo "== MeowXE3Accel OSBundleLibraries"; /usr/libexec/PlistBuddy -c 'Print :OSBundleLibraries' $O/branded/MeowXE3Accel.kext/Contents/Info.plist
cmp $O/NMXGPU.kext/Contents/MacOS/NMXGPU $O/branded/MeowXE3.kext/Contents/MacOS/MeowXE3 && echo "MeowXE3 == NMXGPU"
cmp $O/NMXAccel.kext/Contents/MacOS/NMXAccel $O/branded/MeowXE3Accel.kext/Contents/MacOS/MeowXE3Accel && echo "MeowXE3Accel == NMXAccel"
echo "== nm -u vs scanout 1.0.18 NMXGPU"
diff <(nm -u $SC/NMXGPU.kext/Contents/MacOS/NMXGPU) <(nm -u $O/NMXGPU.kext/Contents/MacOS/NMXGPU) && echo "nm -u identical ($(nm -u $O/NMXGPU.kext/Contents/MacOS/NMXGPU | wc -l))"
echo "== strings"
for s in 'kept %u KiB of the GOP' 'GOP logo into scanout slot 0' meowxe3-no-gop-preserve nmxScanoutSurface meowxe3-direct-scanout; do echo "NMXGPU '$s': $(strings -a $O/NMXGPU.kext/Contents/MacOS/NMXGPU | grep -c "$s")"; done
strings -a $O/NMXGPU.kext/Contents/MacOS/NMXGPU | grep -i 'GOP' | head -8
echo "== kmutil undef"
for k in branded/MeowXE3 branded/MeowXE3Accel; do kmutil libraries -p $O/$k.kext --undef-symbols > $B/kmu_$(basename $k).txt 2>&1; echo "$k kmutil rc=$? $(grep -ci 'undefined\|error\|fail' $B/kmu_$(basename $k).txt) suspicious lines"; done
(cd $O && COPYFILE_DISABLE=1 tar czf kernel-bundles.tgz NMXGPU.kext NMXAccel.kext branded)
shasum -a 256 $O/*.kext/Contents/MacOS/* $O/branded/*.kext/Contents/MacOS/*
echo PK_END

