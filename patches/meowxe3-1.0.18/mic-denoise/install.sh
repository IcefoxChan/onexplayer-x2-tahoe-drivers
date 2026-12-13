#!/bin/bash
# Run on X2 (NOT yet run - staged). Installs X2 Clean Mic virtual device + denoise CLI.
set -e
D="$(cd "$(dirname "$0")" && pwd)"
sudo mkdir -p /usr/local/bin
sudo cp "$D/build/x2-mic-denoise" /usr/local/bin/x2-mic-denoise
sudo cp -R "$D/build/X2CleanMic.driver" /Library/Audio/Plug-Ins/HAL/
sudo chown -R root:wheel /Library/Audio/Plug-Ins/HAL/X2CleanMic.driver
sudo killall coreaudiod || true      # HAL plug-in reload; audio blips ~2s
sleep 3
echo "Now run ONCE in Terminal.app:  x2-mic-denoise -v   (approve the Microphone prompt, Ctrl-C)"
echo "Then: cp $D/local.x2.micdenoise.plist ~/Library/LaunchAgents/ && launchctl load ~/Library/LaunchAgents/local.x2.micdenoise.plist"
echo "In apps / System Settings > Sound > Input choose 'X2 Clean Mic'."

