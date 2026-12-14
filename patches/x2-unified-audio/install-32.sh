#!/bin/bash
# x2-mic-denoise 3.2 (NPU DTLN, --npu-denoise default OFF). Run in the logged-in session (needs gui/501).
#   ./install-32.sh          install 3.2 binary (behaviour identical to 3.1 unless --npu-denoise is given)
#   ./install-32.sh npu-on   also add --npu-denoise to the LaunchAgent and restart it
#   ./install-32.sh npu-off  remove --npu-denoise and restart
#   ./install-32.sh rollback put the 3.1 binary back and restart
set -e
D=$(cd "$(dirname "$0")" && pwd); P=~/Library/LaunchAgents/local.x2.micdenoise.plist; BK=~/meowxe3-backups/micdenoise-3.1-pre32
log(){ echo "[$(date "+%F %T %Z")] npu-audio: $*" >> /Users/chen/sbtest/x2-overnight.log; echo "$*"; }
args(){ /usr/libexec/PlistBuddy -c "Print :ProgramArguments" "$P"; }
case "$1" in
  ""|install) mkdir -p $BK; [ -f $BK/x2-mic-denoise ] || cp -p /usr/local/bin/x2-mic-denoise $BK/; cp "$D/build/x2-mic-denoise" /usr/local/bin/x2-mic-denoise
     launchctl kickstart -k gui/501/local.x2.micdenoise; log "installed x2-mic-denoise 3.2 (npu-denoise off), backup $BK";;
  npu-on) args | grep -q -- --npu-denoise || /usr/libexec/PlistBuddy -c "Add :ProgramArguments: string --npu-denoise" "$P"
     launchctl bootout gui/501 "$P" 2>/dev/null || true; launchctl bootstrap gui/501 "$P"; log "x2-mic-denoise --npu-denoise ON";;
  npu-off) n=$(args | grep -n -- --npu-denoise | cut -d: -f1); if [ -n "$n" ]; then /usr/libexec/PlistBuddy -c "Delete :ProgramArguments:$((n-2))" "$P"; fi
     launchctl bootout gui/501 "$P" 2>/dev/null || true; launchctl bootstrap gui/501 "$P"; log "x2-mic-denoise --npu-denoise OFF";;
  rollback) cp -p $BK/x2-mic-denoise /usr/local/bin/x2-mic-denoise; launchctl kickstart -k gui/501/local.x2.micdenoise; log "rolled back x2-mic-denoise to 3.1";;
esac
