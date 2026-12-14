#!/bin/zsh
# usage: warm-run.sh <log> <cycles>   (MeowNPU 0.2.3 warm D0i3 test; never quiesce/flags)
L=$1; N=$2
C=/usr/local/bin/meownpu-ctl; FW=/usr/local/share/meownpu/vpu_50xx_v1.bin
lg(){ echo "[$(date +%T) PST] $*" >> $L; sync; }
cmd(){ echo "[$(date +%T) PST] \$ $*" >> $L; sync; "$@" >> $L 2>&1; r=$?; echo "[$(date +%T) PST] rc=$r" >> $L; sync; return $r; }
lg "START v0.2.3 warm test uptime: $(uptime)"
cmd sudo -n $C status
cmd sudo -n $C boot $FW || { lg "cold boot failed"; exit 1; }
cmd sudo -n $C ping 3
i=1
while [ $i -le $N ]; do
  lg "===== warm cycle $i/$N"
  cmd sudo -n $C sleepwarm
  cmd sudo -n $C status
  sleep 1
  cmd sudo -n $C wake || { lg "warm wake failed -> cold boot fallback"; cmd sudo -n $C boot $FW; }
  cmd sudo -n $C ping 3
  i=$((i+1))
done
cmd sudo -n $C sleep
cmd sudo -n $C status
lg "DONE"

