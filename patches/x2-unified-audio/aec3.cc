// aec3.cc -- tiny C wrapper around WebRTC AudioProcessing (AEC3) from webrtc-audio-processing 2.1
#include "api/audio/audio_processing.h"
#include "api/scoped_refptr.h"
using namespace webrtc;
static rtc::scoped_refptr<AudioProcessing> apm;
static StreamConfig sc(48000, 1);
extern "C" int aec3_init(int ns_level, int hpf) {
  AudioProcessing::Config c;
  c.echo_canceller.enabled = true; c.echo_canceller.mobile_mode = false;
  c.high_pass_filter.enabled = hpf != 0;
  c.noise_suppression.enabled = ns_level >= 0;
  if (ns_level >= 0) c.noise_suppression.level = (AudioProcessing::Config::NoiseSuppression::Level)ns_level;
  c.gain_controller1.enabled = false; c.gain_controller2.enabled = false;
  apm = AudioProcessingBuilder().SetConfig(c).Create();
  return apm ? 0 : -1;
}
// ref/mic: 480 mono float samples in [-1,1]; mic processed in place
extern "C" void aec3_process(const float* ref, float* mic, int delay_ms) {
  static float tmp[480]; const float* r[1] = {ref}; float* ro[1] = {tmp};
  apm->ProcessReverseStream(r, sc, sc, ro);
  apm->set_stream_delay_ms(delay_ms);
  const float* m[1] = {mic}; float* mo[1] = {mic};
  apm->ProcessStream(m, sc, sc, mo);
}
extern "C" double aec3_erle(void) { AudioProcessingStats s = apm->GetStatistics(); return s.echo_return_loss_enhancement ? *s.echo_return_loss_enhancement : 0; }
extern "C" int aec3_delay(void) { AudioProcessingStats s = apm->GetStatistics(); return s.delay_ms ? *s.delay_ms : -1; }

