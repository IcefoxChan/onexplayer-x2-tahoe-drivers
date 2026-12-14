#!/bin/bash
set -e; cd "$(dirname "$0")"
sudo cp sys-orig.plist /Library/Preferences/com.apple.windowserver.plist
sudo chown root:admin /Library/Preferences/com.apple.windowserver.plist; sudo chmod 644 /Library/Preferences/com.apple.windowserver.plist
echo restored
