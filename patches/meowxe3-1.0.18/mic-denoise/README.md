# X2 mic denoise (staged 2026-12-13, nothing installed live)
Chain: Built-in Input (ALC245 pin 0x12 DMIC) -> x2-mic-denoise (RNNoise v0.2, 48k, AVX2) -> X2 Clean Mic (loopback HAL driver from BlackHole, GPL-3, renamed) -> apps.
Built (clang, no Xcode): build/x2-mic-denoise, build/X2CleanMic.driver (x86_64, ad-hoc signed, codesign --verify --strict OK).
Offline test (fan-like noise + say speech): noise floor -36 dB, speech RMS kept (2962 vs 3035), ~18x realtime.
Options: --gain dB  --wet 0..1  --ch avg|left|right  --in NAME --out NAME  -v
build/vpio-probe: Apple VoiceProcessingIO exists, instantiates & initializes on this x86_64 Tahoe box.
Unverified: live mic capture (needs Microphone TCC grant in a GUI session), loading of the HAL driver on Tahoe (needs install + coreaudiod restart).
Uninstall: ./uninstall.sh

