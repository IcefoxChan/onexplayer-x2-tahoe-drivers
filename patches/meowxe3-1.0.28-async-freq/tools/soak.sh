#!/bin/bash
# soak.sh <secs>: async-flip soak; every 30 s counters; anim bursts every 2 min
D=$1; end=$(( $(date +%s) + D )); cd ~/sbtest/async; n=0
while [ $(date +%s) -lt $end ]; do
  echo "$(date +%T) async_state=$(sysctl -n debug.nmxfb_async_state) flips=$(sysctl -n debug.nmxfb_async_flips) fb=$(sysctl -n debug.nmxfb_async_fallbacks) to=$(sysctl -n debug.nmxfb_async_timeouts) offs=$(sysctl -n debug.nmxfb_async_offs) err=$(sysctl -n debug.nmxfb_async_last_err) waitmax=$(sysctl -n debug.nmxfb_async_wait_max_us) rot_flips=$(sysctl -n debug.nmxaccel_gpu_rotate_flips) refused=$(sysctl -n debug.nmxaccel_gpu_rotate_refused) stale=$(sysctl -n debug.nmxaccel_gpu_rotate_stale) slow=$(sysctl -n debug.nmxfb_panel_slow) ordto=$(sysctl -n debug.nmxfb_ord_timeout) iop_panel=$(sysctl -n debug.nvaccel_iop_panel_flips)"
  if [ $((n % 4)) = 1 ]; then ./anim 20 1900 1180 12 0 >/dev/null 2>&1 & fi
  n=$((n+1)); sleep 30
done
echo done
