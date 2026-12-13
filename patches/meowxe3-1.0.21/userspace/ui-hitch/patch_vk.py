
import re,sys
p='~/sbfix/build/joj42/plugin/nvmtl_vk.c'
s=open(p).read()
def rep(old,new,cnt=1):
    global s
    n=s.count(old)
    if n!=cnt: sys.exit("count %d != %d for: %s"%(n,cnt,old[:80]))
    s=s.replace(old,new)

rep('''#define NVMTL_MAX_SETS 4096
#define NVMTL_POOL_INITIAL_SETS 8192u
#define NVMTL_POOL_GROW_SETS    16384u
''','''#define NVMTL_MAX_SETS 4096
/* JOJ-42: the 8192-set first pool cost 0.5-1.9 s per Metal process on X2 (iconservicesagent 1555 ms, WindowServer 1078 ms,
   System Settings icons popping in one by one): every set holds 322 descriptors (1 UBO, 33 SSBO, 128 textures, 32 samplers,
   128 storage textures), so 8192 sets = 2.6 M descriptors whose host array ANV allocates with vk_object_zalloc and memsets
   (123 MB of dirty MALLOC_LARGE in iconservicesagent) on top of the descriptor buffer. Measured on X2 (vkCreateDescriptorPool):
   1024 sets 57-72 ms, 2048 sets 116 ms, 4096 sets 333 ms, 8192 sets 833-1774 ms - cost grows faster than linearly.
   The commit high-water seen on X2 is 400-806 sets, so the first pool is 1024 sets; a pool after it doubles the capacity
   (up to 4096 sets per pool) and is created AHEAD of need on a background queue once 3/4 of the open sets are live, so the
   commit path adopts a ready pool instead of waiting for vkCreateDescriptorPool (the NotificationCenter 697 ms stall). */
#define NVMTL_POOL_INITIAL_SETS 1024u
#define NVMTL_POOL_GROW_SETS    4096u   /* largest pool opened after the first one */
''')
rep('''    if (e && *e) { unsigned long v = strtoul(e, NULL, 10); if (v >= 1024 && v <= 32768) return (unsigned)v; }
    return dflt;
}''','''    if (e && *e) { unsigned long v = strtoul(e, NULL, 10); if (v >= 256 && v <= 32768) return (unsigned)v; }
    return dflt;
}
static unsigned long         g_pool_live;                   /* sets allocated out of the pools now (free-list sets included) */
static VkDescriptorPool      g_sparePool;                   /* created ahead of need by nvmtl_desc_pool_prefetch_locked() */
static unsigned              g_spareSets;
static int                   g_spareBusy;                   /* a background vkCreateDescriptorPool is running */''')

# split creation out of nvmtl_desc_pool_open
old_open_start='''static int nvmtl_desc_pool_open(void)
{
    if (g_ndescPools == NVMTL_MAX_POOLS) {
        nvlog("vk: descriptor pool CEILING: %u pools x up to %u sets (%lu sets) all live in one frame — draws are being skipped",
              g_ndescPools, nvmtl_pool_sets_env("NVMTL_DESC_POOL_GROW_SETS", NVMTL_POOL_GROW_SETS), g_poolSetsTotal);
        return -1;
    }
    const unsigned maxSets = g_ndescPools == 0 ? nvmtl_pool_sets_env("NVMTL_DESC_POOL_SETS", NVMTL_POOL_INITIAL_SETS)
                                               : nvmtl_pool_sets_env("NVMTL_DESC_POOL_GROW_SETS", NVMTL_POOL_GROW_SETS);
    VkDescriptorPoolSize sizes[5] = {'''
new_open_start='''/* sets of the next pool: the first is NVMTL_POOL_INITIAL_SETS (env NVMTL_DESC_POOL_SETS), every later one doubles what is
   open, at least 1024 and at most NVMTL_POOL_GROW_SETS (env NVMTL_DESC_POOL_GROW_SETS), both 256..32768 */
static unsigned nvmtl_pool_next_sets(void)
{
    if (g_ndescPools == 0) return nvmtl_pool_sets_env("NVMTL_DESC_POOL_SETS", NVMTL_POOL_INITIAL_SETS);
    const unsigned cap = nvmtl_pool_sets_env("NVMTL_DESC_POOL_GROW_SETS", NVMTL_POOL_GROW_SETS);
    unsigned long want = g_poolSetsTotal < 1024 ? 1024 : g_poolSetsTotal;
    return want > cap ? cap : (unsigned)want;
}
/* vkCreateDescriptorPool for maxSets sets of g_setLayout; needs no lock (only reads g_mutable_layout, fixed before pool 1) */
static VkResult nvmtl_desc_pool_create(unsigned maxSets, VkDescriptorPool *out)
{
    VkDescriptorPoolSize sizes[5] = {'''
rep(old_open_start,new_open_start)
old_tail='''    if (g_mutable_layout) { sizes[2].type = VK_DESCRIPTOR_TYPE_MUTABLE_EXT; sizes[4].type = VK_DESCRIPTOR_TYPE_MUTABLE_EXT; pci.pNext = &pmi; }
    const uint64_t t0 = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    VKCK(pvkCreateDescriptorPool(g_dev, &pci, NULL, &g_descPools[g_ndescPools]), "vkCreateDescriptorPool");
    g_poolSets[g_ndescPools] = maxSets;
    g_poolSetsTotal += maxSets;
    g_ndescPools++;
    /* the creation time is what a frame waits for when it outgrows the pools: log it so the stall can be told apart from GPU waits */
    nvlog("vk: descriptor pool %u opened: %u sets (%lu in all) in %.2f ms%s", g_ndescPools, maxSets, g_poolSetsTotal,
          (clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - t0) / 1e6,
          g_ndescPools > 1 ? " — one frame needed more sets than the earlier pools hold" : "");
    return 0;
}
'''
new_tail='''    if (g_mutable_layout) { sizes[2].type = VK_DESCRIPTOR_TYPE_MUTABLE_EXT; sizes[4].type = VK_DESCRIPTOR_TYPE_MUTABLE_EXT; pci.pNext = &pmi; }
    *out = VK_NULL_HANDLE;
    return pvkCreateDescriptorPool(g_dev, &pci, NULL, out);
}
static void nvmtl_desc_pool_prefetch_run(void *ctx)
{
    const unsigned sets = (unsigned)(uintptr_t)ctx;
    VkDescriptorPool p = VK_NULL_HANDLE;
    const uint64_t t0 = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    VkResult r = nvmtl_desc_pool_create(sets, &p);
    const double ms = (clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - t0) / 1e6;
    pthread_mutex_lock(&g_desc_lock);
    if (r == VK_SUCCESS && !g_sparePool) { g_sparePool = p; g_spareSets = sets; p = VK_NULL_HANDLE; }
    g_spareBusy = 0;
    pthread_mutex_unlock(&g_desc_lock);
    if (p) pvkDestroyDescriptorPool(g_dev, p, NULL);
    if (r == VK_SUCCESS) nvlog("vk: descriptor pool of %u sets created ahead of need in %.2f ms (background, off the commit path)", sets, ms);
    else nvlog("vk: background descriptor pool of %u sets FAILED (%d) - the next growth creates it on the commit path", sets, (int)r);
}
/* called with g_desc_lock held after sets came out of the pools: once 3/4 of what is open is live, create the next pool on a
   background queue so the allocation that outgrows the pools adopts it instead of waiting for vkCreateDescriptorPool */
static void nvmtl_desc_pool_prefetch_locked(void)
{
    if (g_spareBusy || g_sparePool || !g_ndescPools || g_ndescPools >= NVMTL_MAX_POOLS) return;
    if (g_pool_live * 4 < (unsigned long)g_poolSetsTotal * 3) return;
    g_spareBusy = 1;
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), (void *)(uintptr_t)nvmtl_pool_next_sets(), nvmtl_desc_pool_prefetch_run);
}
static int nvmtl_desc_pool_open(void)
{
    if (g_ndescPools == NVMTL_MAX_POOLS) {
        nvlog("vk: descriptor pool CEILING: %u pools x up to %u sets (%lu sets) all live in one frame — draws are being skipped",
              g_ndescPools, nvmtl_pool_sets_env("NVMTL_DESC_POOL_GROW_SETS", NVMTL_POOL_GROW_SETS), g_poolSetsTotal);
        return -1;
    }
    unsigned maxSets; const char *how;
    const uint64_t t0 = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    if (g_sparePool) {
        g_descPools[g_ndescPools] = g_sparePool; maxSets = g_spareSets; g_sparePool = VK_NULL_HANDLE; how = "prefetched";
    } else {
        maxSets = nvmtl_pool_next_sets(); how = g_ndescPools ? "created on the commit path" : "created";
        VKCK(nvmtl_desc_pool_create(maxSets, &g_descPools[g_ndescPools]), "vkCreateDescriptorPool");
    }
    g_poolSets[g_ndescPools] = maxSets;
    g_poolSetsTotal += maxSets;
    g_ndescPools++;
    /* the time is what this allocation waited for: log it so the stall can be told apart from GPU waits */
    nvlog("vk: descriptor pool %u opened: %u sets (%lu in all, %lu live), %s in %.2f ms", g_ndescPools, maxSets, g_poolSetsTotal,
          g_pool_live, how, (clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - t0) / 1e6);
    return 0;
}
'''
rep(old_tail,new_tail)
rep('''        if (r == VK_SUCCESS && !taken) g_dfree_allocated += n;''','''        if (r == VK_SUCCESS && !taken) { g_dfree_allocated += n; g_pool_live += n; nvmtl_desc_pool_prefetch_locked(); }''')
rep('''                pvkFreeDescriptorSets(g_dev, pool, 1, &set);
''','''                pvkFreeDescriptorSets(g_dev, pool, 1, &set); g_pool_live -= 1;
''')
rep('''                    pvkFreeDescriptorSets(g_dev, pool, c->ndcache, back);
''','''                    pvkFreeDescriptorSets(g_dev, pool, c->ndcache, back); g_pool_live -= c->ndcache;
''')
rep('''        if (nb) pvkFreeDescriptorSets(g_dev, (VkDescriptorPool)c->dcachepool, nb, back);''','''        if (nb) { pvkFreeDescriptorSets(g_dev, (VkDescriptorPool)c->dcachepool, nb, back); g_pool_live -= nb; }''')
rep('''            if (n) pvkFreeDescriptorSets(g_dev, p, n, run);''','''            if (n) { pvkFreeDescriptorSets(g_dev, p, n, run); g_pool_live -= n; }''')
open(p,'w').write(s)
print("ok")

