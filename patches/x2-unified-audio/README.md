# X2 unified audio v3: single-direction HAL devices + WebRTC AEC3 + DTLN-aec + RNNoise (x2-mic-denoise 3.0)

Status: **working live on X2 (macOS 26.7.3 25G342), 2026-12-13.**

## Devices (Sound Settings now shows each virtual device in one direction only)
| Device | Visible as | How |
|---|---|---|
| **X2 Harman Speaker** (local.x2.HarmanSpeaker) | Output only (2 ch), default output, VolumeScalar + Mute (-48..0 dB) | BlackHole 6008d29 (GPL-3) built with `kDevice_HasInput=0`; its hidden twin **X2 Harman Speaker Tap** (UID `X2HarmanSpeaker_2_UID`, `kDevice2_IsHidden=1`, input only) shares the driver's in-process ring buffer and clock; the daemon opens the tap by UID |
| **X2 Clean Mic** (local.x2.CleanMic) | Input only (2 ch), default input | same driver with `kDevice_HasOutput=0`; hidden output-only twin **X2 Clean Mic Feed** (UID `X2CleanMic_2_UID`) is what the daemon writes to |
| Built-in Input / Output | unchanged | used only by the daemon (keep Built-in Output at 100%) |

Hidden devices are not listed in kAudioHardwarePropertyDevices, so they never appear in Sound Settings / system_profiler and cannot become default.
The ring is shared inside the plug-in (one process inside coreaudiod), so there is no cross-process shm, no sandbox/permission issue between _coreaudiod and the user, and nothing to recreate after a reboot.

## Daemon: /usr/local/bin/x2-mic-denoise 3.0 (LaunchAgent local.x2.micdenoise, same path + signing identifier, TCC grant kept)
- Playback: Harman tap -> HPF 95 Hz -> PEQ (160 Hz +2.5, 3.2 kHz +2, 10 kHz HS +3) -> DRC (+4.5 dB makeup) -> 2 ms lookahead limiter -1.0 dBFS
  -> **drift-locked cubic resampler** (PI loop on ring fill, +-4000 ppm max, typical +-80 ppm) -> Built-in Output. Replaces the old 1-frame slip/repeat: **slips no longer exist**.
- Echo reference: post-DSP signal actually sent to the speaker, stored by output host time. Sample counters are slewed continuously toward host time
  (no 10 ms re-anchor jumps; hard re-anchor only on >100 ms, i.e. device restart) -> **reanchors = 0** in continuous playback.
- Capture (worker thread, IO threads only copy): Built-in Input
  -> **WebRTC AEC3** (webrtc-audio-processing 2.1, static, 48 kHz, HPF on, NS off)
  -> 48k->16k (96-tap polyphase) -> **DTLN-aec 128** (dual input: mic after AEC3 + speaker ref, 2 ONNX models, ONNX Runtime 1.20.1 CPU, 1 thread)
  -> 16k->48k -> **RNNoise** (fan / room noise) -> drift-locked resampler -> X2 Clean Mic Feed.
  DTLN runs only while the far end is active (+3 s hold); otherwise a delay line of identical length keeps latency and bandwidth constant (saves CPU, keeps idle near-end untouched).
- Live A/B without restart: `echo "AEC3 DTLN RNN" > /tmp/x2-mic-denoise.ctl` (e.g. `1 0 1` = AEC3+RNNoise only, full-duplex friendly; `1 2 1` = DTLN always on). Remove the file to keep defaults across restarts.
- kill -USR2 <pid>: print stats now (cpu, mic/aec3/dtln/clean RMS, AEC3 ERLE/delay, worker ms per 10 ms frame, underruns, trims, resampler ppm, reanchors, ref_missing).
- Latency (capture): AEC3 10 ms frame + decimate/interp ~2 ms + DTLN 24 ms (512/128 OLA) + RNNoise 10 ms + feed ring 25 ms ~= 70 ms worst case (~45 ms algorithmic).

Files: x2-mic-denoise.c, aec3.cc (C wrapper for AEC3), dtln.c (DTLN-aec streaming inference, kiss_fftr from speexdsp), build.sh, X2HarmanSpeaker-Info.plist, X2CleanMic-Info.plist, local.x2.micdenoise.plist, x2-audio-tool.c.
Models: DTLN-aec 128 (N. Westhausen, MIT) ONNX conversion from huggingface.co/Dmitriy-yiu/dtln-aec-128-onnx (sha256 a060e46a... / 6b6e312f...), installed as /usr/local/share/x2audio/dtln_aec_128_{1,2}.onnx; ORT dylib in /usr/local/lib/x2audio/.

## Measured on X2 (2026-12-13, macOS `say` speech through X2 Harman Speaker; room not silent, user present)
| Case | Built-in Input (raw) | X2 Clean Mic | Rejection | v2 (SpeexDSP+RNNoise) |
|---|---|---|---|---|
| far-end speech, Harman 0.45 | -24.2 dBFS | **-76.0 dBFS** (AEC3 -46.5, DTLN -72.7) | **~52 dB** | -27.5 -> -48.0 (~20 dB) |
| far-end speech, Harman 0.70 | -16.1 dBFS | **-63.1 dBFS** (AEC3 -43.4, DTLN -56.6) | **~47 dB** | 0.75: -17 -> -31 (~14 dB) |
| idle / fan floor | -42.9 dBFS | -73.6 dBFS | ~31 dB | - |
| near-end only (Daniel voice via say -a Built-in Output, not in ref) | -14.6 dBFS | -15.4 dBFS | passes (0.8 dB) | - |
| double talk @0.70 (far + near) | -13.2 dBFS | -46.5 dBFS (AEC3 only: -14.5 -> -21.2) | near-end strongly attenuated by DTLN | - |
CPU (getrusage, all threads, % of one core): ~12-16% idle, ~29-34% while far-end speech plays with DTLN (~13% in AEC3+RNNoise mode). Worker 2.2-2.4 ms avg per 10 ms frame with DTLN, 0.7 ms without.
Over all runs: play_underruns=0, clean_underruns=0, trims=0, q_over=0, **reanchors=0**, ref_missing=0, peaks <= -10.8 dBFS at 0.70.
Known trade-off: the test near-end voice comes out of the same laptop speaker as the echo, so DTLN treats it as echo during double talk; a real talker in front of the mic should do better but was not measured. For calls where you talk over playback a lot, use `echo "1 0 1" > /tmp/x2-mic-denoise.ctl`.
DeepFilterNet3 (libdf capi) builds on the Mac build host (x86_64) but is not integrated yet; RNNoise handles fan noise.

## Build / install (on X2, clang + CLT)
Sources under SRC=~/x2audio/x2-audio-dsp: BlackHole 6008d29, speexdsp, rnnoise-0.2, wapinst/ (webrtc-audio-processing v2.1: `pip3 install --user meson ninja; meson setup build --default-library=static --buildtype=release; ninja -C build install`), absl/ (libabsl_*.a from its abseil subproject) + absl-include/, onnxruntime-osx-x86_64-1.20.1/, model_128_{1,2}.onnx.
    ./build.sh            # BOUT=dir to build elsewhere
    sudo mkdir -p /usr/local/lib/x2audio /usr/local/share/x2audio
    sudo cp $SRC/onnxruntime-osx-x86_64-1.20.1/lib/libonnxruntime.1.20.1.dylib /usr/local/lib/x2audio/
    sudo cp $SRC/model_128_1.onnx /usr/local/share/x2audio/dtln_aec_128_1.onnx; sudo cp $SRC/model_128_2.onnx /usr/local/share/x2audio/dtln_aec_128_2.onnx
    launchctl bootout gui/501/local.x2.micdenoise
    sudo cp -R build/X2CleanMic.driver build/X2HarmanSpeaker.driver /Library/Audio/Plug-Ins/HAL/ && sudo chown -R root:wheel /Library/Audio/Plug-Ins/HAL/X2*.driver && sudo killall coreaudiod
    sudo cp build/x2-mic-denoise build/x2-audio-tool /usr/local/bin/; launchctl bootstrap gui/501 ~/Library/LaunchAgents/local.x2.micdenoise.plist
    x2-audio-tool setdefaultout "X2 Harman Speaker"; x2-audio-tool setdefault "X2 Clean Mic"; x2-audio-tool setvol "X2 Harman Speaker" 0.6

## TCC
Unchanged from v2: daemon signed ad-hoc with identifier x2-mic-denoise-55554944969c9e8dc9ff320d9dcead64cc235f28; the Microphone row in the user TCC.db carries an identifier csreq, so rebuilds keep the grant (verified: v3 starts mic IO from launchd without a new grant).

## Rollback
~/meowxe3-backups/unified-audio-v3-20261213/ holds the v2 X2CleanMic.driver, X2HarmanSpeaker.driver, x2-mic-denoise 2.0, x2-audio-tool and plist. Copy the drivers back, killall coreaudiod, copy the binary back, re-bootstrap the agent.



---

## v3.1 on-demand gating (2026-12-14, x2-mic-denoise 3.1, live on X2)
- The daemon listens to kAudioDevicePropertyDeviceIsRunningSomewhere on the public **X2 Clean Mic** and **X2 Harman Speaker** devices
  (the daemon's own IO on the hidden twins does not count, verified). Capture path (Built-in Input + feed) starts the moment an app opens
  X2 Clean Mic; playback path (tap + Built-in Output) starts when an app plays to X2 Harman Speaker. Each stops after 2 s idle.
  Starts are immediate (property listener on a serial queue), stops are evaluated by the 250 ms main-loop tick.
- `--always-on` restores 3.0 behaviour. `--npu-wake` (off by default) runs `sudo -n meownpu-ctl boot` / `sleep` on capture start/stop;
  it is plumbing only, because nothing runs on the NPU yet (see NPU notes in patches/meow-npu-proto).
- Stats line gains `gate: mode cap play cap_wakes play_wakes last_wake: device_start first_mic first_clean`.

| Measured on X2 (no app using audio, nobody logged in) | 3.0 | 3.1 |
|---|---|---|
| daemon CPU, idle (ps cputime over 60 s) | 5.8 s = **9.7 % of a core** (own stats 13-15 %) | 0.07 s = **0.12 %** |
| Built-in Input / Output running while idle | yes / yes | no / no |
| mic open -> capture device started | always on | 11-27 ms |
| mic open -> first processed (AEC3/DTLN/RNNoise) frame in X2 Clean Mic | always on | 21-38 ms (3 trials) |
| capture active CPU (AEC3+RNNoise, DTLN idle) | ~9 % | ~9 % (unchanged) |
- Test client: `x2-audio-probe rec "X2 Clean Mic" 3` / `silence "X2 Harman Speaker" 3` over ssh. The ssh client itself receives zeros (no TCC mic grant
  for ssh), but the daemon's capture path ran with real mic levels (-32..-43 dBFS) and clean output, so the gate works; real-app audio needs a GUI check.
- Rollback: `cp ~/meowxe3-backups/micdenoise-3.0-pre31/x2-mic-denoise /usr/local/bin/ && launchctl kickstart -k gui/501/local.x2.micdenoise`.

