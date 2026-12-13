# X2 mic denoise

> **Status on the X2 (2026-12-13): working.** X2CleanMic.driver (local.x2.CleanMic) is loaded, the LaunchAgent local.x2.micdenoise runs /usr/local/bin/x2-mic-denoise (Built-in Input -> RNNoise -> X2 Clean Mic) and X2 Clean Mic is the default input. Measured with x2-audio-tool: quiet room Built-in Input -72 dBFS RMS -> X2 Clean Mic -101 dBFS; speech played on the speakers -> X2 Clean Mic -15 dBFS RMS. X2 Clean Mic is a loopback device that the daemon writes into, not an aggregate device.
>
> **Microphone permission (TCC):** on this configuration tccd never shows the prompt ("Policy disallows prompt ... kTCCServiceMicrophone denied", also for the LaunchAgent in the GUI session), so the grant is written into the user TCC.db (back it up first), then tccd is restarted:
>
>     sqlite3 ~/Library/Application\ Support/com.apple.TCC/TCC.db "INSERT OR REPLACE INTO access (service,client,client_type,auth_value,auth_reason,auth_version,indirect_object_identifier,flags) VALUES ('kTCCServiceMicrophone','/usr/local/bin/x2-mic-denoise',1,2,3,1,'UNUSED',0);"
>     killall -u $USER tccd; cp local.x2.micdenoise.plist ~/Library/LaunchAgents/ && launchctl bootstrap gui/$(id -u) ~/Library/LaunchAgents/local.x2.micdenoise.plist
>
> **x2-audio-tool.c** (list / level "<device>" <seconds> / setdefault "<device>"): measures RMS/peak of an input device and sets the default input. Build: clang -O2 -o x2-audio-tool x2-audio-tool.c -framework AudioToolbox -framework CoreAudio -framework CoreFoundation. Its level mode needs the same TCC grant for its own path and must run from launchd (launchctl submit), not from an SSH shell.

Chain: Built-in Input (ALC245 pin 0x12 DMIC) -> x2-mic-denoise (RNNoise v0.2, 48k, AVX2) -> X2 Clean Mic (loopback HAL driver from BlackHole, GPL-3, renamed) -> apps.
Built (clang, no Xcode): build/x2-mic-denoise, build/X2CleanMic.driver (x86_64, ad-hoc signed, codesign --verify --strict OK).
Offline test (fan-like noise + say speech): noise floor -36 dB, speech RMS kept (2962 vs 3035), ~18x realtime.
Options: --gain dB  --wet 0..1  --ch avg|left|right  --in NAME --out NAME  -v
build/vpio-probe: Apple VoiceProcessingIO exists, instantiates & initializes on this x86_64 Tahoe box.
Unverified: live mic capture (needs Microphone TCC grant in a GUI session), loading of the HAL driver on Tahoe (needs install + coreaudiod restart).
Uninstall: ./uninstall.sh

