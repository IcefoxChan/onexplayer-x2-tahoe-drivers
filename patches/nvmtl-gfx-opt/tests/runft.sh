#!/bin/bash
cd ~/sbtest/build-gfxopt/w0015
run() { name=$1; shift; echo "=== $name"; rm -f /tmp/jojo-ft-$name.log
  env "$@" NVMTL_LOG_PATH=/tmp/jojo-ft-$name.log ./fetchtest > /tmp/jojo-ft-$name.out 2>&1 & P=$!
  for i in $(seq 1 40); do sleep 0.5; kill -0 $P 2>/dev/null || break; done
  kill -0 $P 2>/dev/null && { echo HUNG; kill -9 $P; }
  grep -v '^\[override\]' /tmp/jojo-ft-$name.out | head -12
  echo "--- log:"; grep -E 'gfx-opt 0015|band this device|fetch|REFUSED|FAIL' /tmp/jojo-ft-$name.log 2>/dev/null | cut -c1-200 | head -8; }
OV="DYLD_INSERT_LIBRARIES=$HOME/sbtest/libredir.dylib MTL_PLUGIN_OVERRIDE=../../../Users/chen/sbtest/stage0015/NVMTLDriver NVMTL_GPU_ROOT=/Library/GPUBundles"
run live0012 X=1
run s0015 $OV
run s0015off $OV NVMTL_NO_FBFETCH=1
run s0015unord $OV NVMTL_FETCH_UNORDERED=1

