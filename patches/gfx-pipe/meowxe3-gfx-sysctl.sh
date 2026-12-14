#!/bin/bash
# MeowXE3 graphics defaults at boot (ordered panel frames + GPU-rotated scan-out). /etc/meowxe3-gfx.conf: one name=value per line.
CONF=/etc/meowxe3-gfx.conf
SET="debug.nmxfb_blob_ordered=1 debug.nmxaccel_gpu_rotate=1"
[ -f $CONF ] && SET=$(grep -v '^#' $CONF | tr '\n' ' ')
for kv in $SET; do
  k=$(echo "$kv" | cut -d= -f1)
  for i in $(seq 1 120); do /usr/sbin/sysctl -n "$k" >/dev/null 2>&1 && break; sleep 1; done
  /usr/sbin/sysctl -w "$kv" || echo "$(date) failed: $kv"
done
