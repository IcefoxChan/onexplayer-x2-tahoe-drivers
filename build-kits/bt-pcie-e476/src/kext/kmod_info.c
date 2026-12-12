/*
 * kmod_info.c
 *
 * Standard XNU kernel extension module metadata required by OSKext / kmutil.
 * Linked against MacKernelSDK/Library/x86_64/libkmod.a.
 */

#include <mach/mach_types.h>
#include <mach/kmod.h>

extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);

__attribute__((visibility("default")))
KMOD_EXPLICIT_DECL(org.onexplayer.driver.IntelPCIeBluetoothTransport, "0.2.0", _start, _stop)

__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t  *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
