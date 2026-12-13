#!/bin/bash
launchctl unload ~/Library/LaunchAgents/local.x2.micdenoise.plist 2>/dev/null; rm -f ~/Library/LaunchAgents/local.x2.micdenoise.plist
sudo rm -rf /Library/Audio/Plug-Ins/HAL/X2CleanMic.driver /usr/local/bin/x2-mic-denoise
sudo killall coreaudiod || true

