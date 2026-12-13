
/*
 * ===== MeowXE3 1.0.18 (scan-out part 2): zero-copy direct scan-out of a presented IOSurface =====
 *
 * Every copied frame costs the CPU a full 16 MiB pass (7.9 ms of the 8.33 ms 120 Hz budget on the X2, 270 deg). When
 * a frame needs no rotation or scaling - the extended-desktop head (upright, 1:1) or the panel with the rotation done
 * by WindowServer (meowxe3-fb-transform=5, 1600x2560 upright) - the display engine can scan the IOSurface out of its
 * own pages instead. The pages are scattered system RAM, so not stolen memory: they are mapped through the GGTT
 * (about 4 GB here, not the 64 MiB of stolen memory), which is what xe does for any imported scan-out buffer:
 *
 *   IOSurface pages (NMXGPU's nmx_fb.cpp: prepared IOMemoryDescriptor -> physical runs)
 *     -> a kernel dma-buf exported here (nmx_dma_buf.c), its sg_table dma-mapped per run (IOMMU-safe)
 *     -> drm_driver.gem_prime_import (xe_gem_prime_import: a ttm_bo_type_sg xe_bo)
 *     -> drm_mode_addfb2 on our client file (intel_fb_bo_framebuffer_init sets XE_BO_FLAG_SCANOUT)
 *     -> the plane commit pins it (xe_fb_pin.c __xe_pin_fb_vma_ggtt: one GGTT PTE per 4 KiB page, PAT uncached)
 *
 * Display reads through an uncached PAT: the CPU caches are not snooped, so NMXAccel flushes the surface's lines
 * (CLFLUSHOPT) before asking for the flip. Framebuffers are cached by (memory descriptor, surface id, geometry) in a
 * small LRU (NMX_DIRECT_MAX); an entry on an output is never evicted, idle ones go after NMX_DIRECT_IDLE flips, and
 * the last reference to the buffer gives the descriptor back to NMXGPU (release callback). Any failure of a direct
 * flip commit (or one slower than kFlipMaxNs) puts the outputs back on their own buffers and turns direct scan-out
 * off for this boot: the copy path takes every later frame, so this can never leave the panel dark.
 */
struct nmx_dbuf {
    uint32_t nruns;
    struct nmx_direct_run *runs;
    void (*release)(void *ctx);
    void *ctx;
};

static struct sg_table *dbuf_map(struct dma_buf_attachment *a, enum dma_data_direction dir)
{
    struct nmx_dbuf *d = a->dmabuf->priv;
    struct sg_table *sgt = kzalloc(sizeof(*sgt), GFP_KERNEL);
    struct scatterlist *sg;
    unsigned int i;
    if (sgt == NULL)
        return ERR_PTR(-ENOMEM);
    if (sg_alloc_table(sgt, d->nruns, GFP_KERNEL) != 0) {
        kfree(sgt);
        return ERR_PTR(-ENOMEM);
    }
    for_each_sg(sgt->sgl, sg, sgt->nents, i) {
        dma_addr_t da = linux_dma_map_phys(a->dev, (vm_paddr_t)d->runs[i].phys, (size_t)d->runs[i].len);
        if (da == 0) {
            struct scatterlist *s2;
            unsigned int j;
            for_each_sg(sgt->sgl, s2, i, j)
                linux_dma_unmap(a->dev, sg_dma_address(s2), sg_dma_len(s2));
            sg_free_table(sgt);
            kfree(sgt);
            return ERR_PTR(-EFAULT);
        }
        sg->offset = 0;
        sg->length = (unsigned int)d->runs[i].len;
        sg_dma_address(sg) = da;
        sg_dma_len(sg) = (unsigned int)d->runs[i].len;
    }
    return sgt;
}

static void dbuf_unmap(struct dma_buf_attachment *a, struct sg_table *sgt, enum dma_data_direction dir)
{
    struct scatterlist *sg;
    unsigned int i;
    if (sgt == NULL || IS_ERR(sgt))
        return;
    for_each_sg(sgt->sgl, sg, sgt->nents, i)
        linux_dma_unmap(a->dev, sg_dma_address(sg), sg_dma_len(sg));
    sg_free_table(sgt);
    kfree(sgt);
}

/* the last reference to the buffer: the pages go back to NMXGPU (complete + release of the descriptor) */
static void dbuf_release(struct dma_buf *buf)
{
    struct nmx_dbuf *d = buf->priv;
    if (d == NULL)
        return;
    if (d->release != NULL)
        d->release(d->ctx);
    kfree(d->runs);
    kfree(d);
}

static const struct dma_buf_ops nmx_dbuf_ops = {
    .map_dma_buf = dbuf_map,
    .unmap_dma_buf = dbuf_unmap,
    .release = dbuf_release,
};

static void direct_forget(struct nmx_fb *fb, struct nmx_direct_ent *e)
{
    if (e->used && e->fb_id != 0)
        drm_mode_rmfb(fb->client.dev, e->fb_id, fb->client.file);
    memset(e, 0, sizeof(*e));
}

static int direct_on_output(struct nmx_fb *fb, const struct nmx_direct_ent *e)
{
    int on;
    mutex_lock(&fb->flip_lock);
    on = e->dfb != NULL && (fb->direct_cur[0] == e->dfb || fb->direct_cur[1] == e->dfb);
    mutex_unlock(&fb->flip_lock);
    return on;
}

static struct nmx_direct_ent *direct_find(struct nmx_fb *fb, const struct nmx_direct_req *r)
{
    for (int i = 0; i < NMX_DIRECT_MAX; i++) {
        struct nmx_direct_ent *e = &fb->dent[i];
        if (e->used && e->cookie == r->cookie && e->sid == r->surface_id && e->w == r->width && e->h == r->height &&
            e->pitch == r->pitch)
            return e;
    }
    return NULL;
}

/* a free entry, or the least recently flipped one that is on no output (NULL: all on outputs) */
static struct nmx_direct_ent *direct_slot(struct nmx_fb *fb)
{
    struct nmx_direct_ent *lru = NULL;
    for (int i = 0; i < NMX_DIRECT_MAX; i++) {
        struct nmx_direct_ent *e = &fb->dent[i];
        if (!e->used)
            return e;
        if (!direct_on_output(fb, e) && (lru == NULL || e->last < lru->last))
            lru = e;
    }
    if (lru != NULL)
        direct_forget(fb, lru);
    return lru;
}

/* entries not flipped for NMX_DIRECT_IDLE flips (their surface was most likely destroyed) and on no output */
static void direct_trim(struct nmx_fb *fb)
{
    for (int i = 0; i < NMX_DIRECT_MAX; i++) {
        struct nmx_direct_ent *e = &fb->dent[i];
        if (e->used && fb->direct_tick - e->last > NMX_DIRECT_IDLE && !direct_on_output(fb, e))
            direct_forget(fb, e);
    }
}

/* r's pages as a framebuffer in e. Owns r's release from here: called on failure, else when the buffer dies. */
static int direct_make(struct nmx_fb *fb, struct nmx_direct_ent *e, const struct nmx_direct_req *r)
{
    struct drm_device *dev = fb->client.dev;
    struct dma_buf_export_info info;
    struct drm_mode_fb_cmd2 req;
    struct drm_gem_object *obj;
    struct drm_framebuffer *f;
    struct dma_buf *buf;
    u32 handle = 0;
    int err;
    struct nmx_dbuf *d = kzalloc(sizeof(*d), GFP_KERNEL);
    if (d != NULL)
        d->runs = kmalloc_array(r->nruns, sizeof(*d->runs), GFP_KERNEL);
    if (d == NULL || d->runs == NULL || r->nruns == 0 || dev->driver->gem_prime_import == NULL) {
        if (d != NULL)
            kfree(d->runs);
        kfree(d);
        if (r->release != NULL)
            r->release(r->release_ctx);
        return d == NULL ? ENOMEM : ENOTSUP;
    }
    memcpy(d->runs, r->runs, sizeof(*d->runs) * r->nruns);
    d->nruns = r->nruns;
    d->release = r->release;
    d->ctx = r->release_ctx;
    memset(&info, 0, sizeof(info));
    info.exp_name = "nmx-direct-scanout";
    info.ops = &nmx_dbuf_ops;
    info.size = (size_t)r->size;
    info.priv = d;
    buf = dma_buf_export(&info);
    if (IS_ERR(buf)) {
        if (d->release != NULL)
            d->release(d->ctx);
        kfree(d->runs);
        kfree(d);
        return (int)-PTR_ERR(buf);
    }
    /* from here the pages go back through dbuf_release */
    obj = dev->driver->gem_prime_import(dev, buf);
    dma_buf_put(buf);                   /* the import holds its own reference (xe_gem_prime_import: get_dma_buf) */
    if (IS_ERR(obj))
        return (int)-PTR_ERR(obj);
    err = drm_gem_handle_create(fb->client.file, obj, &handle);
    drm_gem_object_put(obj);
    if (err)
        return -err;
    memset(&req, 0, sizeof(req));
    req.width = r->width;
    req.height = r->height;
    req.pixel_format = DRM_FORMAT_XRGB8888;     /* IOSurface 'BGRA' in memory: B, G, R, A bytes = DRM XRGB8888 */
    req.handles[0] = handle;
    req.pitches[0] = r->pitch;
    err = -drm_mode_addfb2(dev, &req, fb->client.file);
    /* as drm_client_buffer_addfb: the framebuffer holds the object; no handle stays behind */
    drm_gem_handle_delete(fb->client.file, handle);
    if (err)
        return err;
    f = drm_framebuffer_lookup(dev, fb->client.file, req.fb_id);
    if (f == NULL) {
        drm_mode_rmfb(dev, req.fb_id, fb->client.file);
        return ENOENT;
    }
    drm_framebuffer_put(f);             /* the file's list keeps it until drm_mode_rmfb (direct_forget) */
    e->used = 1;
    e->cookie = r->cookie;
    e->sid = r->surface_id;
    e->w = r->width;
    e->h = r->height;
    e->pitch = r->pitch;
    e->fb_id = req.fb_id;
    e->dfb = f;
    e->last = fb->direct_tick;
    fb->direct_made++;
    if (fb->direct_made <= 8)
        printf("NullMoth display: direct scan-out: surface 0x%x %ux%u pitch %u imported (%u runs, %llu KiB, fb %u)\n",
               r->surface_id, r->width, r->height, r->pitch, r->nruns, (unsigned long long)(r->size >> 10), req.fb_id);
    return 0;
}

/*
 * Points what shows head's own buffers (head 0: the slot buffers, head 1: ext[0]) or 'also' at 'to'.
 * client.modeset_mutex taken here.
 */
static void direct_point(struct nmx_fb *fb, int head, const struct drm_framebuffer *also, struct drm_framebuffer *to)
{
    struct drm_mode_set *ms;
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        if (ms->mode == NULL || ms->fb == NULL)
            continue;
        int mine = head == 0 ? fb_is_slot(fb, ms->fb)
                             : (fb->next > 0 && fb->ext[0].buf != NULL && ms->fb == fb->ext[0].buf->fb);
        if (mine || (also != NULL && ms->fb == also))
            ms->fb = to;
    }
    mutex_unlock(&fb->client.modeset_mutex);
}

/* the outputs of head on 'to' (a direct buffer); hp_lock held, and for head 0 flips held, for head 1 ext_lock held */
static int direct_commit(struct nmx_fb *fb, int head, struct drm_framebuffer *to)
{
    struct drm_framebuffer *prev, *home;
    mutex_lock(&fb->flip_lock);
    prev = fb->direct_cur[head];
    mutex_unlock(&fb->flip_lock);
    if (prev == to)
        return 0;       /* the same surface again: it is on the output already, and the display reads its pages */
    home = head == 0 ? fb->slot[fb->front]->fb : fb->ext[0].buf->fb;
    direct_point(fb, head, prev, to);
    uint64_t t0 = ktime_get_ns();
    int err = -drm_client_modeset_commit(&fb->client);
    uint64_t dt = ktime_get_ns() - t0;
    if (err || dt > kFlipMaxNs) {
        /* back on the output's own buffer for good: the copy path takes every frame from now on */
        direct_point(fb, head, to, home);
        if (prev != NULL)
            direct_point(fb, head, prev, home);
        int err2 = fb->dpms_on ? -drm_client_modeset_commit(&fb->client) : 0;
        mutex_lock(&fb->flip_lock);
        fb->direct_cur[head] = NULL;
        mutex_unlock(&fb->flip_lock);
        fb->direct_off = 1;
        printf("NullMoth display: direct scan-out on head %d failed (%d, %llu ms; restore %d): off until restart, "
               "frames are copied\n", head, err, (unsigned long long)(dt / 1000000), err2);
        return err ? err : ETIMEDOUT;
    }
    mutex_lock(&fb->flip_lock);
    fb->direct_cur[head] = to;
    mutex_unlock(&fb->flip_lock);
    return 0;
}

int nmx_fb_direct_flip(void *dev, int head, const struct nmx_direct_req *r)
{
    struct nmx_fb *fb = fb_of(dev);
    int owns = r != NULL && r->runs != NULL;     /* r's pages are ours to give back until direct_make takes them */
    int err = 0;
    if (fb == NULL || r == NULL || head < 0 || head > 1 || !fb->mapped) {
        err = ENODEV;
        goto out_unlocked;
    }
    if (r->width == 0 || r->height == 0 || r->pitch < r->width * 4u || (r->pitch & 63u) != 0 ||
        r->size < (uint64_t)r->pitch * r->height || (r->size & PAGE_MASK) != 0) {
        err = EINVAL;
        goto out_unlocked;
    }
    mutex_lock(&fb->direct_lock);
    if (fb->direct_off) {
        err = EPERM;
        goto out;
    }
    /* the output's mode must be the surface's size: the plane is not scaled */
    if (head == 0 ? (r->width != fb->info.width || r->height != fb->info.height)
                  : (!fb->ext_head || fb->next <= 0 || r->width != fb->ext[0].width || r->height != fb->ext[0].height)) {
        err = ERANGE;
        goto out;
    }
    struct nmx_direct_ent *e = direct_find(fb, r);
    if (e == NULL) {
        if (!owns) {
            err = ENOENT;           /* NMXGPU then describes the pages and asks again */
            goto out;
        }
        e = direct_slot(fb);
        if (e == NULL) {
            err = EBUSY;
            goto out;
        }
        owns = 0;
        err = direct_make(fb, e, r);
        if (err) {
            memset(e, 0, sizeof(*e));
            if (fb->direct_made < 8 && fb->direct_fail++ < 8)
                printf("NullMoth display: direct scan-out: surface 0x%x %ux%u pitch %u not importable (%d): copied\n",
                       r->surface_id, r->width, r->height, r->pitch, err);
            goto out;
        }
    }
    /* a hotplug or power change in progress: this frame is copied */
    if (!mutex_trylock(&fb->hp_lock)) {
        err = EBUSY;
        goto out;
    }
    if (head == 0) {
        if (!fb->flips_ok || !fb->dpms_on || fb->nslots < 1) {
            err = ENODEV;
        } else {
            flips_hold(fb);
            err = direct_commit(fb, 0, e->dfb);
            flips_release(fb);
        }
    } else {
        mutex_lock(&fb->ext_lock);
        if (!fb->ext_head || fb->next <= 0 || !fb->ext[0].mapped || fb->ext[0].buf == NULL || !fb->dpms_on ||
            r->width != fb->ext[0].width || r->height != fb->ext[0].height)
            err = ENODEV;
        else
            err = direct_commit(fb, 1, e->dfb);
        mutex_unlock(&fb->ext_lock);
    }
    mutex_unlock(&fb->hp_lock);
    if (!err) {
        e->last = ++fb->direct_tick;
        direct_trim(fb);
    }
out:
    mutex_unlock(&fb->direct_lock);
out_unlocked:
    if (owns && r->release != NULL)
        r->release(r->release_ctx);
    return err;
}

/* head's outputs back on their own buffer (NMXAccel turned direct scan-out off); 0 when they are there already */
int nmx_fb_direct_home(void *dev, int head)
{
    struct nmx_fb *fb = fb_of(dev);
    struct drm_framebuffer *cur;
    int err = 0;
    if (fb == NULL || head < 0 || head > 1)
        return ENODEV;
    mutex_lock(&fb->direct_lock);
    mutex_lock(&fb->hp_lock);
    mutex_lock(&fb->flip_lock);
    cur = fb->direct_cur[head];
    mutex_unlock(&fb->flip_lock);
    if (cur != NULL) {
        if (head == 0) {
            flips_hold(fb);
            direct_point(fb, 0, cur, fb->slot[fb->front]->fb);
            err = fb->dpms_on ? -drm_client_modeset_commit(&fb->client) : 0;
            flips_release(fb);
        } else {
            mutex_lock(&fb->ext_lock);
            if (fb->next > 0 && fb->ext[0].buf != NULL) {
                direct_point(fb, 1, cur, fb->ext[0].buf->fb);
                err = fb->dpms_on ? -drm_client_modeset_commit(&fb->client) : 0;
            }
            mutex_unlock(&fb->ext_lock);
        }
        if (!err) {
            mutex_lock(&fb->flip_lock);
            fb->direct_cur[head] = NULL;
            mutex_unlock(&fb->flip_lock);
        }
    }
    mutex_unlock(&fb->hp_lock);
    mutex_unlock(&fb->direct_lock);
    return err;
}

