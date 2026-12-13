# X2 unified audio: X2 Harman Speaker + AEC + RNNoise (x2-mic-denoise 2.0)

Status: **working live on X2 (macOS 26.7.3 25G342), 2026-12-13.**

## Devices
| Device | Role |
|---|---|
| **X2 Harman Speaker** (local.x2.HarmanSpeaker, 2ch/48k loopback, BlackHole 6008d29 GPL-3 renamed) | default output. Has VolumeScalar + Mute (volume keys/slider work; volume range -48..0 dB) |
| Built-in Output | physical speaker, untouched; fed only by the daemon (keep at 100%) |
| **X2 Clean Mic** (local.x2.CleanMic, unchanged) | default input |
| Built-in Input | raw mic, read only by the daemon |

Two separate HAL bundles are used (X2CleanMic.driver + X2HarmanSpeaker.driver): a single BlackHole bundle shares one ring buffer between its devices, so the speaker and mic loopbacks would mix.

## Daemon: /usr/local/bin/x2-mic-denoise (same path, LaunchAgent local.x2.micdenoise)
- Playback: X2 Harman Speaker -> HPF 95 Hz (Butterworth) -> PEQ (160 Hz +2.5 dB, 3.2 kHz +2 dB, 10 kHz high-shelf +3 dB) -> soft-knee DRC (thr -14 dB, 2.5:1, knee 8 dB, makeup +4.5 dB) -> 2 ms lookahead limiter, ceiling -1.0 dBFS -> Built-in Output. Drift handling: single-frame slip/repeat, idle (>1 s silence) skips DSP.
- Capture: Built-in Input -> SpeexDSP AEC (480-sample frames, 180 ms tail; reference = post-DSP signal actually sent to the speaker, stored by output host-time with jitter-free continuous sample counters) -> Speex residual echo suppression (-40/-15 dB) -> RNNoise -> X2 Clean Mic. AEC runs only while playback is non-silent (+2 s hold).
- Options: --peq type:f:gain:q (hpf|pk|ls|hs, repeatable), --thr --ratio --makeup --ceil --tail --lead --no-aec --bypass-dsp --stats, plus the 1.x --in/--out/--gain/--wet/--ch/--pipe.
- kill -USR2 <pid>: print stats now (cpu, mic/clean RMS, play peak, underruns, ERLE). kill -USR1: measure speaker->mic delay by cross-correlation (measured ~14-21 ms).

## Measured on X2 (speech, room noise ~-40 dBFS at the raw mic)
| Harman volume | raw mic | X2 Clean Mic | rejection | play peak | underruns |
|---|---|---|---|---|---|
| 0.45 | -27.5 dBFS | -48.0 dBFS | ~20 dB (ERLE 13.5 dB) | -27 dBFS | 0 |
| 0.75 | -17 dBFS | -31 dBFS | ~14 dB (ERLE ~10 dB) | -9 dBFS | 0 |
Loudness: at 0.45 the Harman path put ~+5 dB more speech energy into the room mic than Built-in Output at 0.45 directly. Limiter ceiling -1.0 dBFS (peak <= -0.9 dBFS met). CPU: ~3-6% idle, ~8-11% while playing (getrusage, all threads).

## Build / install (on X2, clang + CLT)
Sources: BlackHole 6008d29, xiph/speexdsp (master), rnnoise-0.2 release tarball, in ~/x2audio/x2-audio-dsp (SRC=...).
    ./build.sh
    sudo cp -R build/X2HarmanSpeaker.driver /Library/Audio/Plug-Ins/HAL/ && sudo chown -R root:wheel /Library/Audio/Plug-Ins/HAL/X2HarmanSpeaker.driver && sudo killall coreaudiod
    launchctl bootout gui/501/local.x2.micdenoise; sudo cp build/x2-mic-denoise build/x2-audio-tool /usr/local/bin/; launchctl bootstrap gui/501 ~/Library/LaunchAgents/local.x2.micdenoise.plist
    x2-audio-tool setdefaultout "X2 Harman Speaker"; x2-audio-tool setdefault "X2 Clean Mic"; x2-audio-tool setvol "X2 Harman Speaker" 0.6

## TCC (important)
The daemon is signed ad-hoc with a fixed identifier (codesign -i x2-mic-denoise-55554944969c9e8dc9ff320d9dcead64cc235f28; x2-audio-tool with -i x2-audio-tool). The Microphone rows in the user TCC.db must carry an identifier-based csreq, otherwise every rebuild (new cdhash) is denied ("Failed to match existing code requirement"). Run from a launchd job (not SSH):
    echo 'identifier "x2-mic-denoise-55554944969c9e8dc9ff320d9dcead64cc235f28"' | csreq -r- -b /tmp/r.req
    sqlite3 ~/Library/Application\ Support/com.apple.TCC/TCC.db "update access set csreq=X'$(xxd -p /tmp/r.req | tr -d '\n')' where service='kTCCServiceMicrophone' and client='/usr/local/bin/x2-mic-denoise';"
    killall tccd
Note: input from *any* device (including the X2 Harman Speaker loopback) needs the Microphone grant.

## Rollback
Backups on X2: ~/meowxe3-backups/unified-audio-20261213-*/ (old x2-mic-denoise, x2-audio-tool, X2CleanMic.driver, plist) and TCC.db.pre-unified-*. Restore the old binary, remove /Library/Audio/Plug-Ins/HAL/X2HarmanSpeaker.driver, killall coreaudiod, set the default output back to Built-in Output.
