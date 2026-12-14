

/*
 * MeowXE3 1.0.26: the panel pipe's hardware cursor plane, for NMXGPUFB's setCursorImage/setCursorState.
 * WindowServer's software cursor is drawn into its composited surface, and at the scaled HiDPI mode the stale copies
 * it leaves behind are the "trails" (x2-ci/hwcursor-plan.md). With the plane on, the cursor never enters that surface.
 * The image is 256x256 premultiplied ARGB8888 in panel orientation (the caller scales and rotates it); x,y is the
 * plane's top-left in panel pixels. Two buffers: a new image goes into the one not on the plane. The plane is updated
 * through its update_plane (i915: intel_legacy_cursor_update, the fast unsynchronised path for a move), and while
 * nmx_fb_hwcursor_keep is set the client's flip commits leave the cursor plane alone (drm_client_modeset.c).
 */
#include <drm/drm_plane.h>
#include <drm/drm_modeset_lock.h>

extern int nmx_fb_hwcursor_keep;            /* drm_client_modeset.c */
#define NMX_CUR_DIM 256

static struct {
    void *dev;
    struct nmx_fb *fb;
    struct drm_client_buffer *buf[2];
    struct iosys_map map[2];
    int nbuf, cur, on;
    int lastx, lasty;
    struct mutex lock;
    int lock_ok;
    unsigned long long calls, images, moves, applied, hides, fails, skipped_dark, nocrtc;
    int last_err;
    unsigned logs;
} g_cur;

static struct drm_crtc *cur_crtc(struct nmx_fb *fb)
{
    struct drm_mode_set *ms;
    struct drm_crtc *c = NULL;
    mutex_lock(&fb->client.modeset_mutex);
    drm_client_for_each_modeset(ms, &fb->client) {
        if (ms->crtc != NULL && ms->mode != NULL && ms->fb != NULL && ms_has_conn(ms, fb->primary_conn_id)) {
            c = ms->crtc;
            break;
        }
    }
    mutex_unlock(&fb->client.modeset_mutex);
    return c;
}

static int cur_apply(struct drm_crtc *crtc, struct drm_framebuffer *dfb, int x, int y)
{
    struct drm_plane *plane = crtc->cursor;
    struct drm_modeset_acquire_ctx ctx;
    int ret;
    if (plane == NULL || plane->funcs == NULL || plane->funcs->update_plane == NULL || plane->funcs->disable_plane == NULL)
        return -ENODEV;
    drm_modeset_acquire_init(&ctx, 0);
retry:
    ret = drm_modeset_lock(&crtc->mutex, &ctx);
    if (ret == 0)
        ret = drm_modeset_lock(&plane->mutex, &ctx);
    if (ret == 0) {
        if (dfb != NULL)
            ret = plane->funcs->update_plane(plane, crtc, dfb, x, y, NMX_CUR_DIM, NMX_CUR_DIM,
                                             0, 0, NMX_CUR_DIM << 16, NMX_CUR_DIM << 16, &ctx);
        else
            ret = plane->funcs->disable_plane(plane, &ctx);
    }
    if (ret == -EDEADLK) {
        drm_modeset_backoff(&ctx);
        goto retry;
    }
    drm_modeset_drop_locks(&ctx);
    drm_modeset_acquire_fini(&ctx);
    return ret;
}

static int cur_alloc(struct nmx_fb *fb)
{
    for (int i = 0; i < 2; i++) {
        struct drm_client_buffer *b = drm_client_framebuffer_create(&fb->client, NMX_CUR_DIM, NMX_CUR_DIM, DRM_FORMAT_ARGB8888);
        if (IS_ERR_OR_NULL(b))
            break;
        if (b->fb == NULL || b->fb->pitches[0] != NMX_CUR_DIM * 4 || drm_client_buffer_vmap(b, &g_cur.map[i]) != 0) {
            printf("NullMoth GPU: hwcursor: buffer %d unusable (pitch %u)\n", i, b->fb ? b->fb->pitches[0] : 0);
            drm_client_framebuffer_delete(b);
            break;
        }
        iosys_map_memset(&g_cur.map[i], 0, 0, NMX_CUR_DIM * NMX_CUR_DIM * 4);
        g_cur.buf[i] = b;
        g_cur.nbuf = i + 1;
    }
    printf("NullMoth GPU: hwcursor: %d buffer(s) of %ux%u ARGB8888\n", g_cur.nbuf, NMX_CUR_DIM, NMX_CUR_DIM);
    return g_cur.nbuf > 0 ? 0 : -ENOMEM;
}

/* img: a new image (NULL keeps the current one); visible 0 takes the plane off. Returns 0 or a positive errno. */
int nmx_fb_cursor_update(void *dev, const uint32_t *img, int x, int y, int visible)
{
    struct nmx_fb *fb = fb_of(dev);
    int ret = 0;
    if (fb == NULL)
        return ENODEV;
    if (!g_cur.lock_ok) {
        mutex_init(&g_cur.lock);
        g_cur.lock_ok = 1;
    }
    mutex_lock(&g_cur.lock);
    g_cur.calls++;
    if (g_cur.dev != dev || g_cur.nbuf == 0) {
        if (g_cur.nbuf == 0 && cur_alloc(fb) != 0) {
            g_cur.fails++;
            g_cur.last_err = ENOMEM;
            mutex_unlock(&g_cur.lock);
            return ENOMEM;
        }
        g_cur.dev = dev;
        g_cur.fb = fb;
    }
    int b = g_cur.cur;
    if (img != NULL) {
        b = (g_cur.nbuf == 2 && g_cur.on) ? !g_cur.cur : g_cur.cur;
        iosys_map_memcpy_to(&g_cur.map[b], 0, img, NMX_CUR_DIM * NMX_CUR_DIM * 4);
        wmb();
        g_cur.images++;
    }
    if (!fb->dpms_on) {             /* outputs dark: nothing to commit; the caller re-applies after power-on */
        if (img != NULL)
            g_cur.cur = b;
        g_cur.skipped_dark++;
        mutex_unlock(&g_cur.lock);
        return EAGAIN;
    }
    struct drm_crtc *crtc = cur_crtc(fb);
    if (crtc == NULL) {
        g_cur.nocrtc++;
        mutex_unlock(&g_cur.lock);
        return ENOENT;
    }
    if (!visible) {
        if (g_cur.on) {
            ret = cur_apply(crtc, NULL, 0, 0);
            if (ret == 0) {
                g_cur.on = 0;
                g_cur.hides++;
            }
        }
        if (img != NULL)
            g_cur.cur = b;
    } else {
        nmx_fb_hwcursor_keep = 1;
        ret = cur_apply(crtc, g_cur.buf[b]->fb, x, y);
        if (ret == 0) {
            if (img == NULL)
                g_cur.moves++;
            g_cur.cur = b;
            g_cur.on = 1;
            g_cur.lastx = x;
            g_cur.lasty = y;
            g_cur.applied++;
        }
    }
    if (ret != 0) {
        g_cur.fails++;
        g_cur.last_err = -ret;
    }
    if (g_cur.logs < 12 && (ret != 0 || img != NULL || g_cur.calls <= 4)) {
        g_cur.logs++;
        printf("NullMoth GPU: hwcursor: call %llu img %d buf %d at %d,%d vis %d -> %d (plane %s)\n", g_cur.calls,
               img != NULL, b, x, y, visible, ret, crtc->cursor ? crtc->cursor->name : "none");
    }
    mutex_unlock(&g_cur.lock);
    return ret < 0 ? -ret : ret;
}

/* out[0..7]: calls, images, moves, applied, hides, fails, last error, (skipped while dark + no crtc) */
void nmx_fb_cursor_stats(void *dev, uint64_t *out)
{
    (void)dev;
    out[0] = g_cur.calls; out[1] = g_cur.images; out[2] = g_cur.moves; out[3] = g_cur.applied;
    out[4] = g_cur.hides; out[5] = g_cur.fails; out[6] = (uint64_t)g_cur.last_err;
    out[7] = g_cur.skipped_dark + g_cur.nocrtc;
}

/* the device goes away: take the plane off and free the buffers (called before the client is released) */
static void cur_free(struct nmx_fb *fb)
{
    if (g_cur.nbuf == 0 || g_cur.fb != fb)
        return;
    nmx_fb_hwcursor_keep = 0;
    for (int i = 0; i < g_cur.nbuf; i++) {
        drm_client_buffer_vunmap(g_cur.buf[i]);
        drm_client_framebuffer_delete(g_cur.buf[i]);
        g_cur.buf[i] = NULL;
    }
    g_cur.nbuf = 0;
    g_cur.on = 0;
    g_cur.dev = NULL;
    g_cur.fb = NULL;
}

