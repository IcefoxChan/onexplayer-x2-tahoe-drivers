#!/bin/bash
# build-rt.sh: npu_elf (HPI loader) + meownpu-rt + npu-dtln-test for macOS x86_64 (run on the Mac build host)
set -e
R=$(cd "$(dirname "$0")/.." && pwd); E=$R/linux-npu-driver/third_party/npu_compiler_elf; O=$R/out; mkdir -p $O/obj
INC="-I$E/core/include -I$E/loader/include -I$E/hpi_component/include/common -I$E/hpi_component/include/5000 -I$E/hpi_component/include/4000 -I$E/hpi_component/include/3720 -I$E/3rdparty/nnrt"
CXX="xcrun clang++ -std=c++17 -O2 -arch x86_64 -mmacosx-version-min=13 -DHOST_BUILD -fvisibility=hidden"
if [ ! -f $O/libnpu_elf.a ]; then
  objs=""
  for f in $(cd $E && find core/src loader/src hpi_component/src -name "*.cpp"); do o=$O/obj/$(echo $f | tr / _).o; $CXX $INC -c $E/$f -o $o; objs="$objs $o"; done
  ar rcs $O/libnpu_elf.a $objs
fi
$CXX $INC -I$R/rt -I$R/kext -I$R/linux-npu-driver/firmware/include -c $R/rt/meownpu_rt.cpp -o $O/meownpu_rt.o
xcrun clang -O2 -arch x86_64 -mmacosx-version-min=13 -I$R/rt -c $R/rt/npu-dtln-test.c -o $O/npu-dtln-test.o
$CXX $O/npu-dtln-test.o $O/meownpu_rt.o $O/libnpu_elf.a -framework IOKit -framework CoreFoundation -o $O/npu-dtln-test
codesign -f -s - $O/npu-dtln-test
echo BUILD_OK

