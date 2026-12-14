#!/bin/bash
# cap.sh: 10-minute background capture for the Chrome fullscreen enter/exit test
D=~/sbtest/prof/cap-$(date +%H%M%S); mkdir -p $D; echo $D > ~/sbtest/prof/cap-latest
date "+%Y-%m-%d %H:%M:%S" > $D/start
perl -MTime::HiRes=time,sleep -e '$e=time+600; while(time<$e){ $v=`sysctl -n debug.nmxfb_panel_ordered debug.nmxaccel_gpu_rotate_flips debug.nmxfb_ord_wait_us debug.nmxfb_panel_slow debug.nmxaccel_gpu_rotate_flip_us`; $v=~s/\n/ /g; printf "%.4f %s\n",time,$v; sleep 0.004 }' > $D/poll.txt &
# sample WindowServer (2 s) whenever Dock starts a fullscreen-space animation; at most one every 8 s
( last=0; log stream --style compact --predicate 'process == "Dock" AND eventMessage CONTAINS "invert="' 2>/dev/null | while read -r l; do now=$(date +%s); if [ $((now-last)) -ge 8 ]; then last=$now; n=$(date +%H%M%S); sudo -n sample $(pgrep -x WindowServer) 2 1 -mayDie -file $D/ws-$n.sample >/dev/null 2>&1 & echo "$n $l" >> $D/triggers.txt; fi; done ) &
L=$!
sleep 600; kill $L 2>/dev/null; pkill -f "log stream --style compact --predicate process == .Dock" 2>/dev/null
date "+%Y-%m-%d %H:%M:%S" > $D/end
LC_ALL=C log show --start "$(cat $D/start)" --style compact --predicate '(process == "Dock" AND (eventMessage CONTAINS "invert=" OR eventMessage CONTAINS[c] "fullscreen" OR eventMessage CONTAINS[c] "space")) OR (process CONTAINS "Chrome" AND (eventMessage CONTAINS "NVMTL" OR eventMessage CONTAINS[c] "fullscreen")) OR (process == "WindowServer" AND (eventMessage CONTAINS "NVMTL" OR eventMessage CONTAINS[c] "fullscreen" OR eventMessage CONTAINS[c] "space" OR eventMessage CONTAINS[c] "transition")) OR (process == "kernel" AND (eventMessage CONTAINS "panel frame of surface" OR eventMessage CONTAINS "NMXAccel"))' 2>/dev/null > $D/log.txt
echo done > $D/done
