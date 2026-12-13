#!/bin/bash
# HIDTerminateFix (Lilu plugin) build: CLT clang, MacKernelSDK, _kmod_info stub, ld_classic
set -u
R=/tmp/meow-build-htf
SDK=$(xcrun --show-sdk-path)
KSDK=/tmp/meow-build-joj45/MacKernelSDK
LILU=$R/Lilu/Lilu
P=HIDTerminateFix; ID=com.meowxe3.HIDTerminateFix; V=1.0.1
rm -rf $R/out $R/obj; mkdir -p $R/out $R/obj
LOG=$R/out/build.log; : > $LOG
COMMON="-target x86_64-apple-macos10.11 -isysroot $SDK -mkernel -nostdinc -fno-modules -I$KSDK/Headers -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -fno-builtin -fno-common -Os"
CXXF="-x c++ -std=c++1y -fapple-kext -fno-exceptions -fno-rtti -Wall -Wno-unused-parameter -Wno-deprecated-declarations -Wno-inconsistent-missing-override -I$LILU -I$LILU/.. -DPRODUCT_NAME=$P -DMODULE_VERSION=$V"
rc=0
xcrun clang $COMMON $CXXF -c $R/src/HIDTerminateFix.cpp -o $R/obj/HIDTerminateFix.o >>$LOG 2>&1 || { echo FAIL main; rc=1; }
xcrun clang $COMMON $CXXF -c $LILU/Library/plugin_start.cpp -o $R/obj/plugin_start.o >>$LOG 2>&1 || { echo FAIL plugin_start; rc=1; }
cat > $R/obj/kext_info.c <<EOF
#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
extern kern_return_t HIDTerminateFix_kern_start(kmod_info_t *ki, void *data);
extern kern_return_t HIDTerminateFix_kern_stop(kmod_info_t *ki, void *data);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL($ID, "$V", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = HIDTerminateFix_kern_start;
__private_extern__ kmod_stop_func_t *_antimain = HIDTerminateFix_kern_stop;
__private_extern__ int _kext_apple_cc = __APPLE_CC__ ;
EOF
xcrun clang -x c -std=gnu11 $COMMON -c $R/obj/kext_info.c -o $R/obj/zz_kext_info.o >>$LOG 2>&1 || { echo FAIL kext_info; rc=1; }
[ $rc = 0 ] || { grep -E 'error' $LOG | head -40; exit 1; }
K=$R/out/$P.kext/Contents; mkdir -p $K/MacOS; cp $R/src/Info.plist $K/Info.plist
xcrun clang++ -target x86_64-apple-macos10.11 -isysroot $SDK -nostdlib -Wl,-ld_classic -Xlinker -kext -Xlinker -no_adhoc_codesign -L$KSDK/Library/x86_64 -L$SDK/usr/lib $R/obj/*.o -lkmodc++ -lkmod -lcc_kext -o $K/MacOS/$P >>$LOG 2>&1 || { echo LINK FAIL; tail -30 $LOG; exit 2; }
cd $R/out
codesign -f -s - $P.kext >>$LOG 2>&1; codesign --verify --strict --verbose=1 $P.kext 2>&1
B=$P.kext/Contents/MacOS/$P
echo "== $P ver=$V uuid=$(dwarfdump --uuid $B | awk '{print $2}') size=$(stat -f %z $B)"
nm $B | grep -E 'kmod_info|realmain|antimain|kext_apple_cc|kern_start|kern_stop'
otool -l $B | grep nindirectsyms
nm -u $B | sort > $R/out/$P.undef; echo "undef=$(wc -l < $R/out/$P.undef)"
echo "warnings: $(grep -c 'warning:' $LOG)  errors: $(grep -c 'error:' $LOG)"
plutil -lint $P.kext/Contents/Info.plist
tar czf $R/htf-1.0.1.tgz $P.kext
