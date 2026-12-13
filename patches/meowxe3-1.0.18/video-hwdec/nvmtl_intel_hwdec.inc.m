// MeowXE3 1.0.17+hwdec: Intel (8086) hardware video decode for VideoToolbox.
// Ported from yusufklncc/intel-gpu-macos-driver (MIT, nullmoth/plugin/NVMTLDevice.m "IntelXe video codecs", fix28):
// the decoders live in libintelxeav1dec.dylib (H.264 / HEVC Main+Main10 / AV1 / VP9 on Vulkan Video through ANV, with
// libavcodec.63 / libavutil.61 next to it) and are registered in-process with VTRegisterVideoDecoderWithInfo while this
// bundle loads, so every process that maps the Metal plugin gets them - VTDecoderXPCService included (Metal maps the
// bundle there without creating a device). Registration loads nothing: the factories are stubs that dlopen the decoder
// library on the first session.
// Companion location: <plugin>/Contents/MacOS/../../../nvmtl/ - /Library/GPUBundles/nvmtl for the standard install, and
// MeowXE3/nvmtl for the relocated (Safari Option A) tree; the files and their directory must be root-owned and not
// group/world writable.
// Switches: NVMTL_NO_HWDEC=1 (environment) or a root-owned file <nvmtl>/no-hwdec: no Intel decoder anywhere;
// NVMTL_NO_HWDEC_AVC=1: H.264/HEVC stay on Apple's decoders (AV1/VP9 still registered); WebKit processes only with the
// root-owned opt-in file <nvmtl>/hwdec-webkit; WindowServer never. Encoders: none (upstream ANV has no VDEnc for Xe2+).
#include <sys/stat.h>
#include <IOKit/IOKitLib.h>

static bool meow_hwdec_root_only(const char *path)
{
#ifdef MEOW_HWDEC_TEST
    { struct stat t; return lstat(path, &t) == 0 && S_ISREG(t.st_mode); }
#endif
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH))) return false;
    char dir[1024]; strlcpy(dir, path, sizeof dir);
    char *d = dirname(dir);
    struct stat ds;
    if (!d || lstat(d, &ds) != 0 || !S_ISDIR(ds.st_mode)) return false;
    return ds.st_uid == 0 && !(ds.st_mode & (S_IWGRP | S_IWOTH));
}
// <plugin image dir>/../../../nvmtl/<leaf>, resolved once
static const char *meow_hwdec_companion(const char *leaf, char *buf, size_t n)
{
    static char root[1024];
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        Dl_info di; char tmp[1024];
        if (dladdr((const void *)meow_hwdec_companion, &di) && di.dli_fname) {
            strlcpy(tmp, di.dli_fname, sizeof tmp);
            char *d = dirname(tmp);
            char cand[1100]; snprintf(cand, sizeof cand, "%s/../../../nvmtl", d ? d : ".");
            if (!realpath(cand, root)) root[0] = 0;
        }
        if (!root[0]) strlcpy(root, "/Library/GPUBundles/nvmtl", sizeof root);
#ifdef MEOW_HWDEC_TEST
        if (getenv("MEOW_HWDEC_TEST_ROOT")) strlcpy(root, getenv("MEOW_HWDEC_TEST_ROOT"), sizeof root);
#endif
    });
    snprintf(buf, n, "%s/%s", root, leaf);
    return buf;
}
static bool meow_hwdec_flag(const char *env, const char *file)
{
    const char *e = getenv(env);
    if (e && *e && *e != '0') return true;
    char p[1200];
    return file && meow_hwdec_root_only(meow_hwdec_companion(file, p, sizeof p));
}
typedef OSStatus (*MeowCodecFactory)(FourCharCode, CFAllocatorRef, void *);
static MeowCodecFactory meow_hwdec_load(const char *sym)
{
    char lib[1200]; meow_hwdec_companion("libintelxeav1dec.dylib", lib, sizeof lib);
    if (!meow_hwdec_root_only(lib)) { nvlog("meow hwdec: %s is absent or not root-owned - %s unavailable", lib, sym); return NULL; }
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) { nvlog("meow hwdec: dlopen %s FAILED: %s", lib, dlerror()); return NULL; }
    MeowCodecFactory f = (MeowCodecFactory)dlsym(h, sym);
    if (!f) nvlog("meow hwdec: %s has no %s", lib, sym);
    else nvlog("meow hwdec: %s loaded in %s for its first instance", lib, getprogname());
    return f;
}
#define MEOW_HWDEC_STUB(name, sym)                                                                   \
    static OSStatus name(FourCharCode c, CFAllocatorRef a, void *out)                                \
    {                                                                                                \
        static MeowCodecFactory f;                                                                   \
        static dispatch_once_t once;                                                                 \
        dispatch_once(&once, ^{ f = meow_hwdec_load(sym); });                                        \
        return f ? f(c, a, out) : -12906 /* kVTCouldNotFindVideoDecoderErr */;                       \
    }
MEOW_HWDEC_STUB(meow_hwdec_av1_create, "IntelXeAV1_CreateInstance")
MEOW_HWDEC_STUB(meow_hwdec_vp9_create, "IntelXeVP9Dec_CreateInstance")
MEOW_HWDEC_STUB(meow_hwdec_h264_create, "IntelXeH264Dec_CreateInstance")
MEOW_HWDEC_STUB(meow_hwdec_hevc_create, "IntelXeHEVCDec_CreateInstance")

// an Intel display-class PCI device (the B370 / any Xe GPU MeowXE3 drives) behind an NMXAccel accelerator
static bool meow_hwdec_intel_gpu(uint32_t *devid)
{
    io_service_t acc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NMXAccel"));
    if (!acc) return false;
    IOObjectRelease(acc);
    bool found = false;
    io_iterator_t it = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOPCIDevice"), &it) != KERN_SUCCESS) return false;
    for (io_object_t o; !found && (o = IOIteratorNext(it)); IOObjectRelease(o)) {
        CFTypeRef v = IORegistryEntryCreateCFProperty(o, CFSTR("vendor-id"), kCFAllocatorDefault, 0);
        CFTypeRef c = IORegistryEntryCreateCFProperty(o, CFSTR("class-code"), kCFAllocatorDefault, 0);
        CFTypeRef d = IORegistryEntryCreateCFProperty(o, CFSTR("device-id"), kCFAllocatorDefault, 0);
        uint32_t vv = 0, cc = 0, dd = 0;
        if (v && CFGetTypeID(v) == CFDataGetTypeID() && CFDataGetLength(v) >= 4) CFDataGetBytes(v, CFRangeMake(0, 4), (UInt8 *)&vv);
        if (c && CFGetTypeID(c) == CFDataGetTypeID() && CFDataGetLength(c) >= 4) CFDataGetBytes(c, CFRangeMake(0, 4), (UInt8 *)&cc);
        if (d && CFGetTypeID(d) == CFDataGetTypeID() && CFDataGetLength(d) >= 4) CFDataGetBytes(d, CFRangeMake(0, 4), (UInt8 *)&dd);
        if ((vv & 0xffff) == 0x8086 && (cc >> 16) == 0x03) { found = true; if (devid) *devid = dd & 0xffff; }
        if (v) CFRelease(v);
        if (c) CFRelease(c);
        if (d) CFRelease(d);
    }
    IOObjectRelease(it);
    return found;
}
__attribute__((constructor)) static void meow_hwdec_register_at_load(void)
{
    const char *me = getprogname();
    if (!me || !strcmp(me, "WindowServer")) return;
    if (meow_hwdec_flag("NVMTL_NO_HWDEC", "no-hwdec")) { nvlog("meow hwdec: NVMTL_NO_HWDEC / no-hwdec set - not registering in %s", me); return; }
    uint32_t devid = 0;
    if (!meow_hwdec_intel_gpu(&devid)) return;
    char lib[1200]; meow_hwdec_companion("libintelxeav1dec.dylib", lib, sizeof lib);
    if (!meow_hwdec_root_only(lib)) { nvlog("meow hwdec: %s absent or not root-owned - not registering in %s", lib, me); return; }
    CFBundleRef mb = CFBundleGetMainBundle();
    CFStringRef bid = mb ? CFBundleGetIdentifier(mb) : NULL;
    if (bid && CFStringHasPrefix(bid, CFSTR("com.apple.WebKit")) && !meow_hwdec_flag("NVMTL_HWDEC_WEBKIT", "hwdec-webkit")) {
        nvlog("meow hwdec: %s is a WebKit process - not registering (no hwdec-webkit opt-in)", me); return; }
    if (!dlsym(RTLD_DEFAULT, "VTRegisterVideoDecoderWithInfo") &&
        !dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW | RTLD_GLOBAL)) {
        nvlog("meow hwdec: VideoToolbox did not load in %s: %s", me, dlerror()); return; }
    typedef int32_t (*RegFn)(uint32_t, CFDictionaryRef, void *);
    RegFn reg = (RegFn)dlsym(RTLD_DEFAULT, "VTRegisterVideoDecoderWithInfo");
    if (!reg) return;
    typedef void (*SupFn)(uint32_t);
    SupFn sup = (SupFn)dlsym(RTLD_DEFAULT, "VTRegisterSupplementalVideoDecoderIfAvailable");
    @autoreleasepool {
        NSDictionary *av1 = @{ @"CMClassImplementationID": @"com.meowxe3.videodecoder.av1", @"CMClassImplementationName": @"Intel Arc AV1",
                               @"VTRating": @1000, @"VTIsHardwareAccelerated": @YES };
        int32_t s_av1 = reg('av01', (__bridge CFDictionaryRef)av1, (void *)meow_hwdec_av1_create);
        if (sup) sup('vp09');   // without it VideoToolbox never looks 'vp09' decoders up
        NSDictionary *vp9 = @{ @"CMClassImplementationID": @"com.meowxe3.videodecoder.vp9", @"CMClassImplementationName": @"Intel Arc VP9",
                               @"VTRating": @1000, @"VTIsHardwareAccelerated": @YES };
        int32_t s_vp9 = reg('vp09', (__bridge CFDictionaryRef)vp9, (void *)meow_hwdec_vp9_create);
        int32_t s_avc = -1, s_hvc = -1, s_hev = -1;
        // The B370 is the only GPU: Apple's GVA (h264.gva 400 / hevc.gva) cannot run without its own Metal plugin, so
        // H.264 goes above it at 1000 and HEVC at 300 (above hevc.vcp software), as the reference does on the B580.
        if (!meow_hwdec_flag("NVMTL_NO_HWDEC_AVC", "no-hwdec-avc")) {
            NSDictionary *h264 = @{ @"CMClassImplementationID": @"com.meowxe3.videodecoder.h264", @"CMClassImplementationName": @"Intel Arc H.264",
                                    @"VTRating": @1000, @"VTIsHardwareAccelerated": @YES };
            NSDictionary *hevc = @{ @"CMClassImplementationID": @"com.meowxe3.videodecoder.hevc", @"CMClassImplementationName": @"Intel Arc HEVC",
                                    @"VTRating": @300, @"VTIsHardwareAccelerated": @YES };
            s_avc = reg('avc1', (__bridge CFDictionaryRef)h264, (void *)meow_hwdec_h264_create);
            s_hvc = reg('hvc1', (__bridge CFDictionaryRef)hevc, (void *)meow_hwdec_hevc_create);
            s_hev = reg('hev1', (__bridge CFDictionaryRef)hevc, (void *)meow_hwdec_hevc_create);
        }
        nvlog("meow hwdec: Intel %04x decoders in %s: AV1 %d VP9 %d H.264 %d HEVC %d/%d (0 = registered, loads on first use)",
              devid, me, (int)s_av1, (int)s_vp9, (int)s_avc, (int)s_hvc, (int)s_hev);
    }
}
