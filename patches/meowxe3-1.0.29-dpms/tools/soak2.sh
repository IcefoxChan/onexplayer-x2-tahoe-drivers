#!/bin/bash
# soak2.sh <secs>: async-flip soak at login screen; counters every 30 s; anim burst + cursor warp burst alternating
D=$1; end=$(( $(date +%s) + D )); cd ~/sbtest/async; n=0
while [ $(date +%s) -lt $end ]; do
  echo "$(date +%T) st=$(sysctl -n debug.nmxfb_async_state) flips=$(sysctl -n debug.nmxfb_async_flips) fb=$(sysctl -n debug.nmxfb_async_fallbacks) to=$(sysctl -n debug.nmxfb_async_timeouts) offs=$(sysctl -n debug.nmxfb_async_offs) err=$(sysctl -n debug.nmxfb_async_last_err) waitmax=$(sysctl -n debug.nmxfb_async_wait_max_us) rot=$(sysctl -n debug.nmxaccel_gpu_rotate_flips) refused=$(sysctl -n debug.nmxaccel_gpu_rotate_refused) stale=$(sysctl -n debug.nmxaccel_gpu_rotate_stale) slow=$(sysctl -n debug.nmxfb_panel_slow) ordto=$(sysctl -n debug.nmxfb_ord_timeout) ws=$(pgrep -x WindowServer)"
  case $((n % 4)) in
   1) ./anim 20 1900 1180 12 0 >/dev/null 2>&1 & sudo -n launchctl asuser 88 ./warp 20 >/dev/null 2>&1 & ;;
   3) sudo -n launchctl asuser 88 ./warp 25 >/dev/null 2>&1 & ;;
  esac
  n=$((n+1)); sleep 30
done
echo done
