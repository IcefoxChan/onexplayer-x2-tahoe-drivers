
import sys
p='~/sbfix/build/joj42/plugin/nvmtl_vk.c'
s=open(p).read()
old='''    pthread_mutex_lock(&g_desc_lock);
    if (r == VK_SUCCESS && !g_sparePool) { g_sparePool = p; g_spareSets = sets; p = VK_NULL_HANDLE; }
    g_spareBusy = 0;
    pthread_mutex_unlock(&g_desc_lock);
    if (p) pvkDestroyDescriptorPool(g_dev, p, NULL);
'''
new='''    pthread_mutex_lock(&g_desc_lock);
    if (r == VK_SUCCESS) { g_sparePool = p; g_spareSets = sets; }   /* one prefetch at a time and only while no spare waits */
    g_spareBusy = 0;
    pthread_mutex_unlock(&g_desc_lock);
'''
assert s.count(old)==1; s=s.replace(old,new); open(p,'w').write(s)

p='~/sbfix/build/joj42/plugin/NVMTLLibraryLoad.m'
s=open(p).read()
old='''NSData *nvmtl_translate_with_fc_cached(NSString *ll, NSString *stage, NSString *name, NSDictionary *constants,
                                       const uint32_t *idx, const uint32_t *sizes,
                                       const uint8_t *const *payloads, size_t n, NSString **err)
{'''
new='''/* JOJ-42: an entry point whose AIR references a visible function can never be specialized by nvmtl_translate_fc ("native
   emitter: unsupported Metal visible function reference"), whatever its constants: the caller defers it to the link path.
   Without a memo every pipeline of it paid the fc prune (10-14 ms on X2) plus a failed full translation first - RenderBox's
   primitive_custom_fragment in iconservicesagent, once per icon. The verdict is kept per AIR + stage + entry, in memory and
   as a 4-byte marker file next to the fc1 files (read through the shared read-only cache too), so a new process skips it. */
static NSString *nvmtl_vfref_path(NVMTLAirDigest *ad, NSString *stage, NSString *name) {
    NSData *tail = [[NSString stringWithFormat:@"vfref|%@|%@", stage ?: @"", name ?: @""] dataUsingEncoding:NSUTF8StringEncoding];
    return ad && tail ? nvmtl_spvcache_path_air(ad, tail, @"vfr1") : nil;
}
static NSMutableSet *nvmtl_vfref_set(void) {
    static NSMutableSet *set; static dispatch_once_t once;
    dispatch_once(&once, ^{ set = [NSMutableSet new]; });
    return set;
}
static BOOL nvmtl_vfref_known(NSString *path) {
    if (!path) return NO;
    NSMutableSet *set = nvmtl_vfref_set();
    @synchronized(set) { if ([set containsObject:path]) return YES; }
    NSData *d = nvmtl_cache_read(path, "spvcache");
    if (d.length != 4 || memcmp(d.bytes, "VFR1", 4)) return NO;
    @synchronized(set) { [set addObject:path]; }
    return YES;
}
static void nvmtl_vfref_record(NSString *path, NSString *name) {
    if (!path) return;
    NSMutableSet *set = nvmtl_vfref_set();
    @synchronized(set) { if ([set containsObject:path]) return; [set addObject:path]; }
    BOOL stored = [[NSData dataWithBytes:"VFR1" length:4] writeToFile:path atomically:YES];
    nvlog("function constants: %s references a visible function - later specializations go straight to the link path (marker %s)",
          name.UTF8String ?: "?", stored ? "stored" : "not writable here");
}
static BOOL nvmtl_is_vfref_error(NSString *e) {
    return e && ([e rangeOfString:@"visible function reference"].location != NSNotFound ||
                 [e rangeOfString:@"Metal visible function table"].location != NSNotFound);
}

NSData *nvmtl_translate_with_fc_cached(NSString *ll, NSString *stage, NSString *name, NSDictionary *constants,
                                       const uint32_t *idx, const uint32_t *sizes,
                                       const uint8_t *const *payloads, size_t n, NSString **err)
{'''
assert s.count(old)==1; s=s.replace(old,new)
old='''    gFcMiss++;
    NSData *result = nil;
    NSString *pruned = nvmtl_fc_pruned(ll, name, idx, sizes, payloads, n);'''
new='''    NSString *vfPath = fcCacheOn ? nvmtl_vfref_path(airDigest, stage, name) : nil;
    if (nvmtl_vfref_known(vfPath)) {
        static _Atomic unsigned long skipped; unsigned long k = ++skipped;
        if (!(k & (k - 1))) nvlog("function constants: %s skipped specialization #%lu (known visible-function reference) - link path", name.UTF8String, k);
        if (err) *err = @"native emitter: unsupported Metal visible function reference (known for this AIR entry - deferred to the link path)";
        return nil;
    }
    gFcMiss++;
    NSData *result = nil;
    NSString *pruned = nvmtl_fc_pruned(ll, name, idx, sizes, payloads, n);'''
assert s.count(old)==1; s=s.replace(old,new)
old='''    if (!result) result = nvmtl_translate_with_fc(ll, stage, idx, sizes, payloads, n, err);
    if (result) {
        if (path && [result writeToFile:path atomically:YES]) gFcStored++;'''
new='''    if (!result) {
        NSString *ferr = nil;
        result = nvmtl_translate_with_fc(ll, stage, idx, sizes, payloads, n, &ferr);
        if (err) *err = ferr;
        if (!result && nvmtl_is_vfref_error(ferr)) nvmtl_vfref_record(vfPath, name);
    }
    if (result) {
        if (path && [result writeToFile:path atomically:YES]) gFcStored++;'''
assert s.count(old)==1; s=s.replace(old,new)
open(p,'w').write(s)
print("ok")

