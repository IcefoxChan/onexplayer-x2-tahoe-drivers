#!/bin/bash
# meas.sh [secs]: WindowServer CPU ms per frame at whatever is on screen (frames = gpu_rotate_flips)
S=${1:-20}; P=$(pgrep -x WindowServer | head -1)
caffeinate -u -t $((S+8)) & sleep 4
cpu(){ ps -o time= -p $P | awk -F'[:.]' '{ if (NF==3) print ($1*60+$2)*1000+$3*10; else print (($1*60+$2)*60+$3)*1000+$4*10 }'; }
f0=$(sysctl -n debug.nmxaccel_gpu_rotate_flips); c0=$(cpu); t0=$(date +%s)
sleep $S
f1=$(sysctl -n debug.nmxaccel_gpu_rotate_flips); c1=$(cpu); t1=$(date +%s)
df=$((f1-f0)); dc=$((c1-c0)); dt=$((t1-t0))
echo "WS pid $P: $df frames in ${dt}s = $(echo "scale=1; $df/$dt" | bc) fps; CPU $(echo "scale=1; $dc/($dt*10)" | bc)%; $(echo "scale=2; $dc/$df" | bc) ms/frame"
