#!/bin/bash
# MeowXE3Accel build (gpurot work). usage: build-accel.sh <srcdir NVRM> <outdir> [extra defines]
set -u
NV=$1; O=$2; shift 2; EXTRA="$*"
J=/tmp/meow-build-joj45; KSDK=$J/MacKernelSDK; SDK=$(xcrun --show-sdk-path)
A=$NV/accel; mkdir -p $O/obj; LOG=$O/build.log; : > $LOG
COMMON="-target x86_64-apple-macos10.15 -isysroot $SDK -mkernel -nostdinc -fno-modules -I$KSDK/Headers -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -fno-builtin -fno-common -O2"
xcrun clang++ -x c++ -std=c++17 $COMMON -fapple-kext -fno-exceptions -fno-rtti -Wall -Wno-unused-parameter -Wno-inconsistent-missing-override -Wno-unused-function \
  -I$NV -I$A -I$A/iofam -I$A/re -I$A/nmx -I/private/tmp/meow-build-gpurot/ogkm/kernel-open/common/inc -I/private/tmp/meow-build-gpurot/ogkm/src/common/sdk/nvidia/inc -I/private/tmp/meow-build-gpurot/ogkm/src/nvidia-modeset/interface -I/private/tmp/meow-build-gpurot/ogkm/src/common/inc -include stddef.h -D_FORTIFY_SOURCE=0 -DNMX_ACCEL -DNM_TAHOE $EXTRA -c $A/nvrm-accel.cpp -o $O/obj/accel.o >>$LOG 2>&1 || { echo COMPILE FAIL; grep -A3 'error' $LOG | head -40; exit 1; }
ID=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' $O/Info.plist); V=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' $O/Info.plist)
cat > $O/obj/kinfo.c <<EOF
#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL($ID, "$V", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__ ;
EOF
K=$O/MeowXE3Accel.kext/Contents; rm -rf $O/MeowXE3Accel.kext; mkdir -p $K/MacOS; cp $O/Info.plist $K/Info.plist
xcrun clang++ -target x86_64-apple-macos10.15 -isysroot $SDK -nostdlib -Wl,-ld_classic -Xlinker -kext -Xlinker -no_adhoc_codesign -L$KSDK/Library/x86_64 -L$SDK/usr/lib $O/obj/accel.o -lkmodc++ -lkmod -lcc_kext -o $K/MacOS/MeowXE3Accel >>$LOG 2>&1 || { echo LINK FAIL; tail -20 $LOG; exit 2; }
codesign -f -s - $O/MeowXE3Accel.kext >>$LOG 2>&1
B=$K/MacOS/MeowXE3Accel
echo "built $ID $V uuid=$(dwarfdump --uuid $B | awk '{print $2}') size=$(stat -f %z $B) warnings=$(grep -c 'warning:' $LOG)"
nm $B | grep -E ' _kmod_info$'; nm -u $B | sort > $O/undef.txt; echo "undef=$(wc -l < $O/undef.txt)"
