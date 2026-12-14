#!/bin/bash
# login screen in the same HiDPI 1920x1200 (3840x2400) mode as user chen -> no display reconfigure at login. Takes effect at the next WindowServer start.
set -e; cd "$(dirname "$0")"
sudo cp -p /Library/Preferences/com.apple.windowserver.plist ./sys-backup-$(date +%Y%m%d-%H%M%S).plist
sudo cp sys-candidate.plist /Library/Preferences/com.apple.windowserver.plist
sudo chown root:admin /Library/Preferences/com.apple.windowserver.plist; sudo chmod 644 /Library/Preferences/com.apple.windowserver.plist
echo installed
