#!/bin/bash
# mc.sh: Mission Control in/out while sampling WindowServer and polling the GT clock + panel frame counters
OUT=~/sbtest/prof; mkdir -p $OUT
c(){ sysctl -n debug.nmxfb_panel_ordered debug.nmxaccel_gpu_rotate_flips debug.nmxfb_ord_wait_us debug.nmxfb_ord_waited debug.nmxaccel_gpu_rotate_flip_us | tr '\n' ' '; }
WS=$(pgrep -x WindowServer)
( for i in $(seq 1 40); do echo "$(date +%s.%N | cut -c1-14) $(ioreg -r -c NMXIntelGPUFB -d 1 -l 2>/dev/null | grep -m1 MeowXE3GPUFreq | sed 's/.*= //') | $(c)"; sleep 0.1; done ) > $OUT/freq-$1.txt &
P=$!
sudo -n sample $WS 4 1 -mayDie -file $OUT/ws-$1.sample >/dev/null 2>&1 &
S=$!
sleep 0.3; B=$(c); T0=$(date +%s.%N)
open -a "Mission Control"; sleep 1.5; open -a "Mission Control"; sleep 1.5
T1=$(date +%s.%N); A=$(c)
wait $S; wait $P
echo "before: $B"; echo "after:  $A"; echo "secs: $(echo "$T1 - $T0" | bc)"
