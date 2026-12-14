#!/bin/bash
# venc test matrix; usage: matrix.sh <anv dylib> <out log>
cd ~/sbtest/venc; export INTELXE_ANV=$1; OUT=$2; : > $OUT
F0=$(sysctl -n debug.nvaccel_iop_panel_flips)
r() { echo "== $*" >> $OUT; perl -e 'alarm 300; exec @ARGV' ./out/vtencq --lib stage-nvmtl/libintelxevenc.dylib "$@" --decoder sw 2>&1 | grep -E "^(noise|scroll|text|gradient|all|RESULT)|rror" | grep -v "^ *stream" | head -7 >> $OUT; }
r --codec hevc --frames 120 --size 1920x1080 --fps 60 --bitrate 6000000
r --codec hevc --frames 120 --size 1920x1080 --fps 60 --bitrate 6000000 --cbr --realtime
r --codec hevc --10bit --frames 60 --size 1920x1080 --fps 30 --bitrate 8000000 --patterns gradient,scroll
r --codec hevc --frames 60 --size 3840x2160 --fps 30 --bitrate 20000000 --patterns noise,scroll
r --codec h264 --frames 60 --size 3840x2160 --fps 30 --bitrate 20000000 --patterns noise,scroll
r --codec h264 --frames 120 --size 1280x720 --fps 30 --bitrate 3000000 --realtime --cbr
echo "flips $F0 -> $(sysctl -n debug.nvaccel_iop_panel_flips) refused $(sysctl -n debug.nmxaccel_gpu_rotate_refused)" >> $OUT
echo DONE >> $OUT
