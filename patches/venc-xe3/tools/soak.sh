#!/bin/bash
cd ~/sbtest/venc; export INTELXE_ANV=$PWD/libvulkan_intel_venc.v3.dylib; OUT=$PWD/soak-v3.log; : > $OUT
F0=$(sysctl -n debug.nvaccel_iop_panel_flips); T0=$(date +%s)
for i in 1 2 3; do c=$([ $i = 2 ] && echo h264 || echo hevc); (perl -e 'alarm 900; exec @ARGV' ./out/vtencq --lib stage-nvmtl/libintelxevenc.dylib --codec $c --frames 1800 --size 1920x1080 --fps 60 --bitrate 8000000 --patterns scroll,noise --nodecode --ring 8 2>&1 | grep -E "^(scroll|noise|all|RESULT)|rror" | sed "s/^/[s$i $c] /" >> $OUT) & done; wait
echo "concurrent 3x3600 frames done in $(( $(date +%s) - T0 )) s" >> $OUT
perl -e 'alarm 900; exec @ARGV' ./out/vtencq --lib stage-nvmtl/libintelxevenc.dylib --codec hevc --frames 900 --size 1920x1080 --fps 60 --bitrate 8000000 --patterns scroll --decoder sw 2>&1 | grep -E "^(scroll|RESULT)|rror" >> $OUT
echo "flips $F0 -> $(sysctl -n debug.nvaccel_iop_panel_flips) refused $(sysctl -n debug.nmxaccel_gpu_rotate_refused)" >> $OUT; echo DONE >> $OUT