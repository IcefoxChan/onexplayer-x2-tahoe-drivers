#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
int main(){ @autoreleasepool{
 AudioComponentDescription d={kAudioUnitType_Output,kAudioUnitSubType_VoiceProcessingIO,kAudioUnitManufacturer_Apple,0,0};
 AudioComponent c=AudioComponentFindNext(NULL,&d); printf("VPIO component found: %s\n",c?"YES":"NO");
 if(c){ AudioUnit u; OSStatus e=AudioComponentInstanceNew(c,&u); printf("VPIO instantiate: %d\n",(int)e);
   if(!e){ UInt32 bp=1,sz=4; e=AudioUnitGetProperty(u,kAUVoiceIOProperty_BypassVoiceProcessing,kAudioUnitScope_Global,0,&bp,&sz); printf("bypass=%u (err %d)\n",bp,(int)e);
     UInt32 agc=0; sz=4; e=AudioUnitGetProperty(u,kAUVoiceIOProperty_VoiceProcessingEnableAGC,kAudioUnitScope_Global,0,&agc,&sz); printf("AGC=%u (err %d)\n",agc,(int)e);
     AudioUnitInitialize(u); printf("init ok\n"); } }
 printf("AVCaptureDevice class: preferredMic=%ld activeMic=%ld\n",(long)[AVCaptureDevice preferredMicrophoneMode],(long)[AVCaptureDevice activeMicrophoneMode]);
 printf("auth status audio=%ld\n",(long)[AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]);
 AVCaptureDevice*dv=[AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio]; printf("default capture dev: %s\n",dv.localizedName.UTF8String);
 AVAudioEngine*en=[AVAudioEngine new]; NSError*er=nil; BOOL ok=[en.inputNode setVoiceProcessingEnabled:YES error:&er]; printf("AVAudioEngine setVoiceProcessingEnabled: %d err=%s\n",ok,er.description.UTF8String);
}return 0;}

