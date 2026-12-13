#!/bin/bash
# MeowNPU M2 build on Mac build host: CLT clang, MacKernelSDK, _kmod_info stub, ld_classic. Output /tmp/meow-build-npu2/out
set -u
R=/tmp/meow-build-npu2; SDK=$(xcrun --show-sdk-path); KSDK=/tmp/meow-build-joj45/MacKernelSDK
P=MeowNPU; ID=com.meowxe3.MeowNPU; V=0.2.0
rm -rf $R/out $R/obj; mkdir -p $R/out $R/obj; LOG=$R/out/build.log; : > $LOG
COMMON="-target x86_64-apple-macos10.15 -isysroot $SDK -mkernel -nostdinc -fno-modules -I$KSDK/Headers -I$R/src -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -fno-builtin -fno-common -Os"
CXXF="-x c++ -std=c++17 -fapple-kext -fno-exceptions -fno-rtti -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations -Wno-inconsistent-missing-override -Wno-misleading-indentation -Wno-missing-field-initializers"
rc=0
xcrun clang $COMMON $CXXF -c $R/src/MeowNPU.cpp -o $R/obj/MeowNPU.o >>$LOG 2>&1 || { echo FAIL main; rc=1; }
cat > $R/obj/kext_info.c <<EOF
#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL($ID, "$V", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__ ;
EOF
xcrun clang -x c -std=gnu11 $COMMON -c $R/obj/kext_info.c -o $R/obj/zz_kext_info.o >>$LOG 2>&1 || { echo FAIL kext_info; rc=1; }
[ $rc = 0 ] || { grep -E 'error' $LOG | head -40; exit 1; }
K=$R/out/$P.kext/Contents; mkdir -p $K/MacOS; cp $R/src/Info.plist $K/Info.plist
xcrun clang++ -target x86_64-apple-macos10.15 -isysroot $SDK -nostdlib -Wl,-ld_classic -Xlinker -kext -Xlinker -no_adhoc_codesign -L$KSDK/Library/x86_64 -L$SDK/usr/lib $R/obj/*.o -lkmodc++ -lkmod -lcc_kext -o $K/MacOS/$P >>$LOG 2>&1 || { echo LINK FAIL; tail -30 $LOG; exit 2; }
xcrun clang -O2 -Wall -Wextra -arch x86_64 -mmacosx-version-min=13 -I$R/src -framework IOKit -framework CoreFoundation $R/src/meownpu-ctl.c -o $R/out/meownpu-ctl >>$LOG 2>&1 || { echo CTL FAIL; grep -E "error|warning" $LOG | tail; exit 3; }
cd $R/out; codesign -f -s - $P.kext >>$LOG 2>&1; codesign -f -s - meownpu-ctl >>$LOG 2>&1; codesign --verify --strict $P.kext 2>&1
B=$P.kext/Contents/MacOS/$P
echo "== $P ver=$V uuid=$(dwarfdump --uuid $B | awk '{print $2}') size=$(stat -f %z $B)"
nm $B | grep -E ' _kmod_info$'; otool -l $B | grep nindirectsyms
nm -u $B | sort > undef.txt; echo "undef=$(wc -l < undef.txt)"
echo "compiler warnings: $(grep -c '\.c[p]*:[0-9]*:[0-9]*: warning:' $LOG) (ld notes: $(grep -c '^ld: warning' $LOG))  errors: $(grep -c 'error:' $LOG)"; grep -E 'warning:|error:' $LOG | head -20
plutil -lint $P.kext/Contents/Info.plist; tar czf $R/meownpu-m2.tgz $P.kext meownpu-ctl undef.txt
