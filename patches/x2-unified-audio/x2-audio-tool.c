// x2-audio-tool: list | level "<device name>" <seconds> | setdefault "<device name>" | setdefaultout "<device name>" | setvol "<device name>" <0..1>
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static AudioObjectID findDev(const char *name, CFStringRef *uidOut) {
  AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  UInt32 sz = 0; AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &sz);
  int n = sz / sizeof(AudioObjectID); AudioObjectID ids[64]; if (n > 64) n = 64; sz = n * sizeof(AudioObjectID);
  AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &sz, ids);
  for (int i = 0; i < n; i++) {
    CFStringRef s = NULL; UInt32 s2 = sizeof(s);
    AudioObjectPropertyAddress na = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    if (AudioObjectGetPropertyData(ids[i], &na, 0, NULL, &s2, &s) || !s) continue;
    char buf[256]; CFStringGetCString(s, buf, sizeof buf, kCFStringEncodingUTF8); CFRelease(s);
    if (!name) { printf("%u %s\n", ids[i], buf); continue; }
    if (!strcmp(buf, name)) {
      if (uidOut) { AudioObjectPropertyAddress ua = {kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}; s2 = sizeof(*uidOut); AudioObjectGetPropertyData(ids[i], &ua, 0, NULL, &s2, uidOut); }
      return ids[i];
    }
  }
  return 0;
}
static double sumsq = 0; static float peak = 0; static long nsamp = 0;
static void cb(void *u, AudioQueueRef q, AudioQueueBufferRef b, const AudioTimeStamp *t, UInt32 np, const AudioStreamPacketDescription *d) {
  float *f = (float *)b->mAudioData; UInt32 n = b->mAudioDataByteSize / sizeof(float);
  for (UInt32 i = 0; i < n; i++) { float v = fabsf(f[i]); sumsq += (double)f[i] * f[i]; if (v > peak) peak = v; } nsamp += n;
  AudioQueueEnqueueBuffer(q, b, 0, NULL);
}
int main(int argc, char **argv) {
  if (argc >= 2 && !strcmp(argv[1], "list")) { findDev(NULL, NULL); return 0; }
  if (argc >= 3 && !strcmp(argv[1], "setdefaultout")) {
    AudioObjectID id = findDev(argv[2], NULL); if (!id) { printf("no device\n"); return 1; }
    OSStatus e = 0; AudioObjectID cur = 0; UInt32 sz;
    AudioObjectPropertySelector sels[2] = {kAudioHardwarePropertyDefaultOutputDevice, kAudioHardwarePropertyDefaultSystemOutputDevice};
    for (int k = 0; k < 2; k++) { AudioObjectPropertyAddress a = {sels[k], kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
      e |= AudioObjectSetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, sizeof(id), &id); sz = sizeof(cur); AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &sz, &cur); }
    printf("setdefaultout %s id=%u status=%d now=%u\n", argv[2], id, (int)e, cur); return e ? 1 : 0;
  }
  if (argc >= 4 && !strcmp(argv[1], "setvol")) {
    AudioObjectID id = findDev(argv[2], NULL); if (!id) { printf("no device\n"); return 1; }
    Float32 v = atof(argv[3]); OSStatus e = -1;
    for (UInt32 el = 0; el <= 2; el++) { AudioObjectPropertyAddress a = {kAudioDevicePropertyVolumeScalar, kAudioDevicePropertyScopeOutput, el};
      if (AudioObjectHasProperty(id, &a)) { OSStatus e2 = AudioObjectSetPropertyData(id, &a, 0, NULL, sizeof(v), &v); if (!e2) e = 0;
        Float32 g = 0; UInt32 sz = sizeof(g); AudioObjectGetPropertyData(id, &a, 0, NULL, &sz, &g); printf("setvol %s el=%u -> %.3f (st %d)\n", argv[2], el, g, (int)e2); } }
    return e ? 1 : 0;
  }
  if (argc >= 3 && !strcmp(argv[1], "setdefault")) {
    AudioObjectID id = findDev(argv[2], NULL); if (!id) { printf("no device\n"); return 1; }
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    OSStatus e = AudioObjectSetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, sizeof(id), &id);
    AudioObjectID cur = 0; UInt32 sz = sizeof(cur); AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &sz, &cur);
    printf("setdefault %s id=%u status=%d now=%u\n", argv[2], id, (int)e, cur); return e ? 1 : 0;
  }
  if (argc >= 4 && !strcmp(argv[1], "level")) {
    CFStringRef uid = NULL; AudioObjectID id = findDev(argv[2], &uid); if (!id || !uid) { printf("no device\n"); return 1; }
    AudioStreamBasicDescription f = {48000, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked, 4, 1, 4, 1, 32, 0};
    AudioQueueRef q; OSStatus e = AudioQueueNewInput(&f, cb, NULL, CFRunLoopGetCurrent(), kCFRunLoopCommonModes, 0, &q);
    if (e) { printf("AudioQueueNewInput %d\n", (int)e); return 1; }
    e = AudioQueueSetProperty(q, kAudioQueueProperty_CurrentDevice, &uid, sizeof(uid)); if (e) printf("set device %d\n", (int)e);
    for (int i = 0; i < 4; i++) { AudioQueueBufferRef b; AudioQueueAllocateBuffer(q, 4800 * 4, &b); AudioQueueEnqueueBuffer(q, b, 0, NULL); }
    e = AudioQueueStart(q, NULL); if (e) { printf("start %d\n", (int)e); return 1; }
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, atof(argv[3]), false);
    AudioQueueStop(q, true);
    double rms = nsamp ? sqrt(sumsq / nsamp) : 0;
    printf("level %s samples=%ld rms=%.6f (%.1f dBFS) peak=%.6f (%.1f dBFS)\n", argv[2], nsamp, rms, rms > 0 ? 20 * log10(rms) : -999.0, peak, peak > 0 ? 20 * log10(peak) : -999.0);
    return 0;
  }
  fprintf(stderr, "usage\n"); return 2;
}
