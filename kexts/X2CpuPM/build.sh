set -e
D=/private/tmp/x2cpupm; cd $D
SDK=$(xcrun --sdk macosx --show-sdk-path)
K=$SDK/System/Library/Frameworks/Kernel.framework/Headers
CF="-arch x86_64 -mkernel -fapple-kext -nostdinc -I$K -DKERNEL -DKERNEL_PRIVATE -DAPPLE -DNeXT -mmacosx-version-min=15.0 -O2 -Wall -Wno-unused-parameter"
xcrun clang $CF -c info.c -o info.o
xcrun clang++ $CF -std=gnu++17 -fno-rtti -fno-exceptions -c X2CpuPM.cpp -o X2CpuPM.o
rm -rf X2CpuPM.kext; mkdir -p X2CpuPM.kext/Contents/MacOS
xcrun clang++ -arch x86_64 -mmacosx-version-min=15.0 -nostdlib -Xlinker -kext -Xlinker -ld_classic -Xlinker -export_dynamic info.o X2CpuPM.o -lkmodc++ -lkmod -lcc_kext -o X2CpuPM.kext/Contents/MacOS/X2CpuPM
cp Info.plist X2CpuPM.kext/Contents/Info.plist
codesign -s - -f X2CpuPM.kext >/dev/null 2>&1
nm X2CpuPM.kext/Contents/MacOS/X2CpuPM | grep -E "kmod_info|mp_rendezvous|cpu_number" ; echo BUILD_OK
