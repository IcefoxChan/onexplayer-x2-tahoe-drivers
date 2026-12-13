
import re,sys
p='/tmp/meow-build-scanout/kernel-work/build/gpu-src/xkpi/override/src/nmx_fb_bridge.c'
s=open(p).read()
orig=s
def rep(old,new,cnt=1):
    global s
    n=s.count(old)
    if n!=cnt: sys.exit('anchor count %d != %d: %r'%(n,cnt,old[:80]))
    s=s.replace(old,new)
rep('#include <linux/idr.h>\n', '#include <linux/idr.h>\n#include <linux/dma-buf.h>\n#include <linux/dma-mapping.h>\n#include <linux/scatterlist.h>\n')
rep('#include "nmx_port.h"\n', '#include "nmx_port.h"\n\n/* drm_crtc_internal.h: what drm_client.c uses to make a client framebuffer (MeowXE3 1.0.18 direct scan-out) */\nint drm_mode_addfb2(struct drm_device *dev, void *data, struct drm_file *file_priv);\nint drm_mode_rmfb(struct drm_device *dev, u32 fb_id, struct drm_file *file_priv);\n')
rep('''struct nmx_fb {
    struct drm_client_dev client;''','''/* MeowXE3 1.0.18: a presented IOSurface made a framebuffer for direct scan-out (see nmx_fb_direct_flip) */
#define NMX_DIRECT_MAX 6            /* WindowServer cycles three surfaces per display; two heads */
#define NMX_DIRECT_IDLE 600         /* flips after which an entry not flipped since is dropped */
struct nmx_direct_ent {
    int used;
    uint64_t cookie;                /* the surface's memory descriptor */
    uint32_t sid, w, h, pitch;
    uint32_t fb_id;                 /* on client.file, removed with drm_mode_rmfb */
    struct drm_framebuffer *dfb;
    uint64_t last;                  /* direct_tick of its last flip */
};

struct nmx_fb {
    struct drm_client_dev client;''')
rep('''    void (*ext_head_notify)(void *ctx);
    void *ext_head_ctx;
};''','''    void (*ext_head_notify)(void *ctx);
    void *ext_head_ctx;
    /*
     * MeowXE3 1.0.18: direct scan-out. direct_lock serialises nmx_fb_direct_* (taken before hp_lock). direct_cur[h]
     * (flip_lock) is the direct buffer head h's outputs show (0 = the panel, 1 = the extended-desktop head), NULL when
     * they show their own buffer; an entry there is never removed. direct_off: a direct flip failed, copies only.
     */
    struct mutex direct_lock;
    struct nmx_direct_ent dent[NMX_DIRECT_MAX];
    struct drm_framebuffer *direct_cur[2];
    uint64_t direct_tick;
    int direct_off;
    unsigned direct_made, direct_fail;
};''')
rep('''    mutex_init(&fb->hp_lock);
    mutex_init(&fb->ext_lock);
''','''    mutex_init(&fb->hp_lock);
    mutex_init(&fb->ext_lock);
    mutex_init(&fb->direct_lock);       /* MeowXE3 1.0.18 */
''')
rep('''        if (ms->mode != NULL && fb_is_slot(fb, ms->fb))    /* 0118: not the outputs with a buffer of their own */
            ms->fb = b->fb;''','''        if (ms->mode != NULL && (fb_is_slot(fb, ms->fb) ||   /* 0118: not the outputs with a buffer of their own */
                                 (fb->direct_cur[0] != NULL && ms->fb == fb->direct_cur[0])))  /* 1.0.18 */
            ms->fb = b->fb;''')
rep('''            fb->slot_state[fb->front] = SLOT_FREE;
            fb->slot_state[q] = SLOT_FRONT;
            fb->front = q;''','''            fb->slot_state[fb->front] = SLOT_FREE;
            fb->slot_state[q] = SLOT_FRONT;
            fb->front = q;
            fb->direct_cur[0] = NULL;       /* 1.0.18: a copied frame replaced a direct one on the panel */''')
rep('''    ext_head_sig_of(fb, &hs1);
    if (fb->ext_head && memcmp(&hs0, &hs1, sizeof(hs0)) != 0) {''','''    if (!err) {
        /* 1.0.18: the outputs were re-planned onto their own buffers: no direct buffer is on them any more */
        mutex_lock(&fb->flip_lock);
        fb->direct_cur[0] = fb->direct_cur[1] = NULL;
        mutex_unlock(&fb->flip_lock);
    }
    ext_head_sig_of(fb, &hs1);
    if (fb->ext_head && memcmp(&hs0, &hs1, sizeof(hs0)) != 0) {''')
rep('''void nmx_fb_ext_head_end(void *dev)
{
    struct nmx_fb *fb = fb_of(dev);
    if (fb != NULL)
        mutex_unlock(&fb->ext_lock);
}''','''void nmx_fb_ext_head_end(void *dev)
{
    struct nmx_fb *fb = fb_of(dev);
    if (fb == NULL)
        return;
    /*
     * MeowXE3 1.0.18: the frame just copied went into ext[0]'s own buffer; if the head still shows a direct buffer
     * (the previous frame was scanned out of its surface), put ext[0] back on the output so the copy is what shows
     */
    struct drm_framebuffer *cur;
    mutex_lock(&fb->flip_lock);
    cur = fb->direct_cur[1];
    mutex_unlock(&fb->flip_lock);
    if (cur != NULL && fb->next > 0 && fb->ext[0].buf != NULL && fb->dpms_on) {
        direct_point(fb, 1, cur, fb->ext[0].buf->fb);
        if (drm_client_modeset_commit(&fb->client) == 0) {
            mutex_lock(&fb->flip_lock);
            fb->direct_cur[1] = NULL;
            mutex_unlock(&fb->flip_lock);
        }
    }
    mutex_unlock(&fb->ext_lock);
}''')
# direct_point is used by ext_head_end above: forward declaration after struct defs
rep('static int slot_in_locked(struct nmx_fb *fb, int state);\n','static int slot_in_locked(struct nmx_fb *fb, int state);\nstatic void direct_point(struct nmx_fb *fb, int head, const struct drm_framebuffer *also, struct drm_framebuffer *to);\n')
s += open('/tmp/meow-build-scanout/bridge_add.c').read()
open(p,'w').write(s)
print('bridge patched', len(orig.splitlines()), '->', len(s.splitlines()))
q='/tmp/meow-build-scanout/kernel-work/build/gpu-src/xkpi/bsdcompat/include/nmx_port.h'
t=open(q).read()
anchor='#ifdef __cplusplus\n}\n#endif'
if 'nmx_fb_direct_flip' not in t:
    i=t.rindex(anchor)
    t=t[:i]+open('/tmp/meow-build-scanout/port_add.h').read()+t[i:]
    open(q,'w').write(t)
print('port header patched')

