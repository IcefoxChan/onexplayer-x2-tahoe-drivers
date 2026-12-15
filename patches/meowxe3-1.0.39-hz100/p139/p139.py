# p139.py: MeowXE3 1.0.39 = 1.0.38 + a second panel mode (same raster, alternate refresh, default 100 Hz) by stretching the
# panel's vertical front porch (EDID's own 60 Hz timing does the same: same 585.79 MHz clock, vtotal 5516), + the
# vbl-phase fix (a phase over half a frame skipped every other tick: 60/s).
# NVRAM: meowxe3-hz100=2 removes the mode; meowxe3-alt-hz=N (48..119) picks another refresh for it.
import os, shutil
G = '/private/tmp/meow-build-gpurot'
K = G + '/kw/build/gpu-src'
X = K + '/xkpi'
B = G + '/bak139'
os.makedirs(B, exist_ok=True)
def load(p):
    o = B + '/' + p.replace('/', '_') + '.1038'
    if not os.path.exists(o): shutil.copy2(p, o)
    return open(o).read()
def rep(s, a, b):
    assert s.count(a) == 1, ('anchor', a[:90], s.count(a))
    return s.replace(a, b)

# ---- bridge: re-time the panel ----
p = X + '/override/src/nmx_fb_bridge.c'; s = load(p)
s = rep(s, 'static int bridge_hotplug(struct drm_client_dev *client)\n{',
r'''static int bridge_hotplug(struct drm_client_dev *client);
static struct nmx_fb *fb_of(void *dev);
/*
 * MeowXE3 1.0.39: the panel's vertical total (its refresh at the same pixel clock), for NMXGPUFB's second mode. Only the
 * vertical front porch grows (vsync moves with it), as in the panel's own 60 Hz EDID timing. 0 = the mode as opened.
 * Flips are held and drained like a hotplug; the panel's modeset gets the new mode and the slot buffer, and the next
 * direct flip puts the rotated frame back. Refused while the outputs are dark (the DPMS-on commit keeps the old mode).
 */
static struct drm_display_mode *nmx_panel_base;
int nmx_fb_panel_vtotal(void *devp, uint32_t vtotal)
{
    struct nmx_fb *fb = fb_of(devp);
    struct drm_mode_set *ms;
    struct drm_display_mode *want, *old;
    int err, n = 0;
    if (fb == NULL || fb->panel_mode == NULL || !fb->registered || fb->buffer == NULL)
        return ENODEV;
    struct drm_device *dev = fb->client.dev;
    if (nmx_panel_base == NULL && (nmx_panel_base = drm_mode_duplicate(dev, fb->panel_mode)) == NULL)
        return ENOMEM;
    const struct drm_display_mode *b = nmx_panel_base;
    if (vtotal == 0)
        vtotal = b->vtotal;
    if (vtotal < (uint32_t)b->vtotal || vtotal > 3u * (uint32_t)b->vtotal)
        return EINVAL;
    if ((uint32_t)fb->panel_mode->vtotal == vtotal)
        return 0;
    if (!fb->dpms_on)
        return EBUSY;
    want = drm_mode_duplicate(dev, b);
    if (want == NULL)
        return ENOMEM;
    {
        int d = (int)vtotal - b->vtotal;
        want->vsync_start += d;
        want->vsync_end += d;
        want->vtotal = vtotal;
        drm_mode_set_crtcinfo(want, 0);
    }
    mutex_lock(&fb->hp_lock);
    flips_hold(fb);
    old = fb->panel_mode;
    for (int pass = 0; pass < 2; pass++) {
        struct drm_display_mode *use = pass == 0 ? want : old;
        fb->panel_mode = use;
        mutex_lock(&fb->flip_lock);
        struct drm_framebuffer *front = fb->buffer->fb;
        mutex_unlock(&fb->flip_lock);
        n = 0;
        mutex_lock(&fb->client.modeset_mutex);
        drm_client_for_each_modeset(ms, &fb->client)
            if (ms->mode != NULL && ms_has_conn(ms, fb->primary_conn_id)) {
                struct drm_display_mode *d = drm_mode_duplicate(dev, use);
                if (d != NULL) {
                    drm_mode_destroy(dev, ms->mode);
                    ms->mode = d;
                    ms->fb = front;
                    n++;
                }
            }
        mutex_unlock(&fb->client.modeset_mutex);
        err = n ? -drm_client_modeset_commit(&fb->client) : ENOENT;
        printf("NullMoth display: panel vtotal %d -> %u (%s, err %d)\n", old->vtotal, (unsigned)use->vtotal,
               pass == 0 ? "set" : "restored", err);
        if (err == 0 || pass == 1)
            break;
    }
    if (fb->panel_mode == want)
        drm_mode_destroy(dev, old);
    else
        drm_mode_destroy(dev, want);
    mutex_lock(&fb->flip_lock);
    fb->direct_cur[0] = fb->direct_cur[1] = NULL;
    mutex_unlock(&fb->flip_lock);
    flips_release(fb);
    mutex_unlock(&fb->hp_lock);
    nmx_trace("fb: panel vtotal (err)", err);
    return err;
}

static int bridge_hotplug(struct drm_client_dev *client)
{''')
open(p, 'w').write(s)

for h in (X + '/bsdcompat/include/nmx_port.h', X + '/bsdcompat/include/nmxxnu/nmx_port.h'):
    s = load(h)
    s = rep(s, 'int nmx_fb_power(void *dev, int on);', 'int nmx_fb_power(void *dev, int on);\nint nmx_fb_panel_vtotal(void *dev, uint32_t vtotal);   /* MeowXE3 1.0.39 */')
    open(h, 'w').write(s)

# ---- framebuffer: mode 2 ----
p = X + '/xnu/nmx_fb.cpp'; s = load(p)
s = rep(s, '    IODisplayModeID fCurMode = 1;           /* 1 = the native mode, else a programmed detailed-timing mode */',
'''    IODisplayModeID fCurMode = 1;           /* 1 = the native mode, else a programmed detailed-timing mode */
    /* 1.0.39: mode 2 = the native raster at fAltHz (vertical total fAltVt); fCurVt = what the panel runs now */
    uint32_t fBaseVt = 0, fAltVt = 0, fCurVt = 0, fAltHz = 0;
    bool nativeMode(IODisplayModeID m) const { return m == 1 || (m == 2 && fAltVt); }
    uint32_t r16ForVt(uint32_t vt) const {
        if (!vt || !fInfo.pclk_khz || !fInfo.htotal) return fRefresh16;
        const uint64_t mhz = (uint64_t)fInfo.pclk_khz * 1000000ull / ((uint64_t)fInfo.htotal * vt);
        return (uint32_t)((mhz << 16) / 1000);
    }
    /* the panel's vertical total of a timing as presented (landscape presentation: macOS's horizontal axis) */
    uint32_t vtOfTiming(const IODetailedTimingInformationV2 &t) const {
        return (fRotateDeg == 90 || fRotateDeg == 270) ? t.horizontalActive + t.horizontalBlanking
                                                       : t.verticalActive + t.verticalBlanking;
    }
    bool nativeTimingVt(IODetailedTimingInformationV2 &d, uint32_t vt) const {
        if (!nativeTiming(d)) return false;
        if (!vt || vt == fInfo.vtotal) return true;
        const uint32_t add = vt - fInfo.vtotal;
        if (fRotateDeg == 90 || fRotateDeg == 270) { d.horizontalBlanking += add; d.horizontalSyncOffset += add; }
        else { d.verticalBlanking += add; d.verticalSyncOffset += add; }
        return true;
    }
    uint32_t vtForMode(IODisplayModeID mode) const {
        if (mode == 1) return fBaseVt;
        if (mode == 2 && fAltVt) return fAltVt;
        IODetailedTimingInformationV2 t; uint32_t w = 0, h = 0;
        if (modeGeometry(mode, &w, &h, nullptr, &t)) { const uint32_t v = vtOfTiming(t); return v == fAltVt && fAltVt ? fAltVt : fBaseVt; }
        return fBaseVt;
    }
    void applyVt(uint32_t vt) {
        if (!vt || vt == fCurVt || !fDev) return;
        const int err = nmx_fb_panel_vtotal(fDev, vt == fBaseVt ? 0 : vt);
        if (err == 0) {
            fCurVt = vt;
            fRefresh16 = r16ForVt(vt);
            const uint64_t mhz = (uint64_t)fInfo.pclk_khz * 1000000ull / ((uint64_t)fInfo.htotal * vt);
            if (mhz >= 20000) fFrameNs = 1000000000000ull / mhz;
        }
        FBLOG("panel refresh: vtotal %u (%u.%02u Hz) err %d", vt, r16ForVt(vt) >> 16, ((r16ForVt(vt) & 0xFFFF) * 100) >> 16, err);
    }''')
# init
s = rep(s, '''                fRefresh16 = (uint32_t)((mhz << 16) / 1000);
                fFrameNs = 1000000000000ull / mhz;
            }
        }
        return true;
    }''', '''                fRefresh16 = (uint32_t)((mhz << 16) / 1000);
                fFrameNs = 1000000000000ull / mhz;
            }
        }
        /* 1.0.39: the alternate-refresh mode (NVRAM meowxe3-hz100=2: off; meowxe3-alt-hz=48..119, default 100) */
        fBaseVt = fCurVt = info.vtotal;
        fAltVt = fAltHz = 0;
        if (nmx_xnu_nvram_int("meowxe3-hz100") != 2 && info.pclk_khz && info.htotal && info.vtotal && (fFlags & kFbAccelHead)) {
            int hz = nmx_xnu_nvram_int("meowxe3-alt-hz");
            if (hz < 48 || hz > 119) hz = 100;
            const uint64_t den = (uint64_t)info.htotal * (uint64_t)hz;
            const uint32_t vt = (uint32_t)(((uint64_t)info.pclk_khz * 1000ull + den / 2) / den);
            if (vt > info.vtotal && vt <= 3u * info.vtotal) { fAltVt = vt; fAltHz = (uint32_t)hz; }
        }
        FBLOG("panel modes: 1 = vtotal %u (%u Hz)%s", fBaseVt, fRefresh16 >> 16, fAltVt ? "" : ", no alternate refresh");
        if (fAltVt) FBLOG("panel modes: 2 = vtotal %u (%u Hz, NVRAM meowxe3-hz100=2 removes it)", fAltVt, fAltHz);
        return true;
    }''')
s = rep(s, '        if (fApShadow && fCurMode != 1) return', '        if (fApShadow && !nativeMode(fCurMode)) return')
s = rep(s, '    IOItemCount getDisplayModeCount() override { return 1; }\n    /* the driver\'s own mode only',
           '    IOItemCount getDisplayModeCount() override { return fAltVt ? 2 : 1; }\n    /* the driver\'s own mode only')
s = rep(s, '    IOReturn getDisplayModes(IODisplayModeID *modes) override { modes[0] = 1; return kIOReturnSuccess; }\n\n    /*\n     * HiDPI (0125)',
           '    IOReturn getDisplayModes(IODisplayModeID *modes) override { modes[0] = 1; if (fAltVt) modes[1] = 2; return kIOReturnSuccess; }\n\n    /*\n     * HiDPI (0125)')
# scaledSize: accept the alternate totals too
s = rep(s, '''        if (t.horizontalActive + t.horizontalBlanking != n.horizontalActive + n.horizontalBlanking ||
            t.verticalActive + t.verticalBlanking != n.verticalActive + n.verticalBlanking) return false;''',
'''        if (t.horizontalActive + t.horizontalBlanking != n.horizontalActive + n.horizontalBlanking ||
            t.verticalActive + t.verticalBlanking != n.verticalActive + n.verticalBlanking) {
            IODetailedTimingInformationV2 a;          /* 1.0.39: or the alternate-refresh totals */
            if (!fAltVt || !nativeTimingVt(a, fAltVt) ||
                t.horizontalActive + t.horizontalBlanking != a.horizontalActive + a.horizontalBlanking ||
                t.verticalActive + t.verticalBlanking != a.verticalActive + a.verticalBlanking) return false;
        }''')
s = rep(s, '''        if (mode == 1) {
            *w = fLogWidth; *h = fLogHeight;
            if (pitch) *pitch = fLogPitch;
            if (t) nativeTiming(*t);
            return true;
        }''', '''        if (mode == 1 || (mode == 2 && fAltVt)) {
            *w = fLogWidth; *h = fLogHeight;
            if (pitch) *pitch = fLogPitch;
            if (t) { if (mode == 2) nativeTimingVt(*t, fAltVt); else nativeTiming(*t); }
            return true;
        }''')
s = rep(s, '''            info->nominalWidth = w;
            info->nominalHeight = h;
            info->refreshRate = fRefresh16;
            info->maxDepthIndex = 0;''', '''            info->nominalWidth = w;
            info->nominalHeight = h;
            info->refreshRate = r16ForVt(vtOfTiming(*t));
            info->maxDepthIndex = 0;''')
s = rep(s, '        if (mode == 1) return f | kDisplayModeDefaultFlag | (fRetina ? kDisplayModeNativeFlag | kDisplayModeValidForHiResFlag : 0);',
'''        if (mode == 1) return f | kDisplayModeDefaultFlag | (fRetina ? kDisplayModeNativeFlag | kDisplayModeValidForHiResFlag : 0);
        if (mode == 2 && fAltVt) return f | (fRetina ? kDisplayModeNativeFlag | kDisplayModeValidForHiResFlag : 0);''')
s = rep(s, '''        info->nominalWidth = w;
        info->nominalHeight = h;
        info->refreshRate = fRefresh16;
        info->flags = modeFlags(mode, w, h);''', '''        info->nominalWidth = w;
        info->nominalHeight = h;
        info->refreshRate = r16ForVt(vtForMode(mode));
        info->flags = modeFlags(mode, w, h);''')
s = rep(s, '''        if (!info) return kIOReturnUnsupportedMode;
        if (mode != 1) {''', '''        if (!info) return kIOReturnUnsupportedMode;
        if (mode == 2 && fAltVt) {
            bzero(info, sizeof(*info));
            info->appleTimingID = kIOTimingIDInvalid;
            if (nativeTimingVt(info->detailedInfo.v2, fAltVt)) info->flags = kIODetailedTimingValid;
            return kIOReturnSuccess;
        }
        if (mode != 1) {''')
s = rep(s, '''    IOReturn setDisplayMode(IODisplayModeID mode, IOIndex depth) override {
        nmx_trace("publish: cb setDisplayMode", (long)mode);
        if (depth != 0) return kIOReturnUnsupported;
        if (mode == 1) {''', '''    IOReturn setDisplayMode(IODisplayModeID mode, IOIndex depth) override {
        nmx_trace("publish: cb setDisplayMode", (long)mode);
        if (depth != 0) return kIOReturnUnsupported;
        if (mode == 2 && fAltVt) {
            if (fCurMode != 2) FBLOG("panel modes: native mode %ux%u at %u Hz", fLogWidth, fLogHeight, fAltHz);
            fCurMode = 2;
            applyVt(fAltVt);
            return kIOReturnSuccess;
        }
        const IOReturn r = setDisplayModeGeom(mode);
        if (r == kIOReturnSuccess && fAltVt) applyVt(vtForMode(mode));
        return r;
    }
    IOReturn setDisplayModeGeom(IODisplayModeID mode) {
        if (mode == 1) {''')
# vbl phase fix: round to the grid without the phase, then add it
s = rep(s, '''                uint64_t k = (next - hw + period / 2) / period;''',
'''                const uint64_t since = next - hw > ph ? next - hw - ph : 0;   /* 1.0.39: phase out of the rounding */
                uint64_t k = (since + period / 2) / period;''')
open(p, 'w').write(s)
print('p139 applied')


# ---- 1.0.39b: let the eDP panel take a vtotal-stretched mode between its own fixed modes ----
p = K + '/kpi/drm-kmod/drivers/gpu/drm/i915/display/intel_panel.c'; s = load(p)
s = rep(s, '''	is_vrr = intel_vrr_is_in_range(connector, vrefresh) &&
		intel_vrr_is_in_range(connector, fixed_mode_vrefresh);

	if (!is_vrr) {''', '''	is_vrr = intel_vrr_is_in_range(connector, vrefresh) &&
		intel_vrr_is_in_range(connector, fixed_mode_vrefresh);

	/*
	 * MeowXE3 1.0.39: a mode that is a fixed mode with only a longer vertical front porch, within the vertical totals the
	 * panel itself lists at that pixel clock (the X2's EDID: 2758 = 120 Hz and 5516 = 60 Hz), is taken as asked (the
	 * 100 Hz panel mode, vtotal 3310), as the VRR path below does for a panel with a range.
	 */
	int stretch_vtotal = 0;
	if (!is_vrr && abs(vrefresh - fixed_mode_vrefresh) > 1 &&
	    adjusted_mode->clock == fixed_mode->clock && adjusted_mode->hdisplay == fixed_mode->hdisplay &&
	    adjusted_mode->htotal == fixed_mode->htotal && adjusted_mode->vdisplay == fixed_mode->vdisplay &&
	    adjusted_mode->vtotal > fixed_mode->vtotal) {
		const struct drm_display_mode *m;
		int vmax = 0;
		list_for_each_entry(m, &connector->panel.fixed_modes, head)
			if (m->clock == fixed_mode->clock && m->hdisplay == fixed_mode->hdisplay &&
			    m->htotal == fixed_mode->htotal && m->vdisplay == fixed_mode->vdisplay && m->vtotal > vmax)
				vmax = m->vtotal;
		list_for_each_entry(m, &connector->base.modes, head)
			if (m->clock == fixed_mode->clock && m->hdisplay == fixed_mode->hdisplay &&
			    m->htotal == fixed_mode->htotal && m->vdisplay == fixed_mode->vdisplay && m->vtotal > vmax)
				vmax = m->vtotal;
		if (adjusted_mode->vtotal <= vmax)
			stretch_vtotal = adjusted_mode->vtotal;
		drm_dbg_kms(connector->base.dev, "[CONNECTOR:%d:%s] vtotal %d within the panel's %d..%d: %s\\n",
			    connector->base.base.id, connector->base.name, adjusted_mode->vtotal, fixed_mode->vtotal, vmax,
			    stretch_vtotal ? "taken" : "refused");
	}

	if (!is_vrr && !stretch_vtotal) {''')
s = rep(s, '''	drm_mode_copy(adjusted_mode, fixed_mode);

	if (is_vrr && fixed_mode_vrefresh != vrefresh)''', '''	drm_mode_copy(adjusted_mode, fixed_mode);

	if (stretch_vtotal) {
		const int d = stretch_vtotal - adjusted_mode->vtotal;
		adjusted_mode->vsync_start += d;
		adjusted_mode->vsync_end += d;
		adjusted_mode->vtotal = stretch_vtotal;
	}

	if (is_vrr && fixed_mode_vrefresh != vrefresh)''')
open(p, 'w').write(s)

# ---- 1.0.39b: a failed re-time reports the set's error, not the restore's ----
p = X + '/override/src/nmx_fb_bridge.c'; s = open(p).read()
s = rep(s, '''    int err, n = 0;
    if (fb == NULL || fb->panel_mode == NULL || !fb->registered || fb->buffer == NULL)
        return ENODEV;
    struct drm_device *dev = fb->client.dev;''', '''    int err, err0 = 0, n = 0;
    if (fb == NULL || fb->panel_mode == NULL || !fb->registered || fb->buffer == NULL)
        return ENODEV;
    struct drm_device *dev = fb->client.dev;''')
s = rep(s, '''        if (err == 0 || pass == 1)
            break;
    }''', '''        if (pass == 0)
            err0 = err;
        if (err == 0 || pass == 1)
            break;
    }
    if (fb->panel_mode != want)
        err = err0 ? err0 : EIO;''')
open(p, 'w').write(s)

p = X + '/xnu/nmx_fb.cpp'; s = open(p).read()
s = rep(s, '''    void applyVt(uint32_t vt) {
        if (!vt || vt == fCurVt || !fDev) return;''', '''    bool applyVt(uint32_t vt) {
        if (!vt || vt == fCurVt) return true;
        if (!fDev) return false;''')
s = rep(s, '''        FBLOG("panel refresh: vtotal %u (%u.%02u Hz) err %d", vt, r16ForVt(vt) >> 16, ((r16ForVt(vt) & 0xFFFF) * 100) >> 16, err);
    }''', '''        FBLOG("panel refresh: vtotal %u (%u.%02u Hz) err %d", vt, r16ForVt(vt) >> 16, ((r16ForVt(vt) & 0xFFFF) * 100) >> 16, err);
        return err == 0;
    }''')
s = rep(s, '''        if (mode == 2 && fAltVt) {
            if (fCurMode != 2) FBLOG("panel modes: native mode %ux%u at %u Hz", fLogWidth, fLogHeight, fAltHz);
            fCurMode = 2;
            applyVt(fAltVt);
            return kIOReturnSuccess;
        }
        const IOReturn r = setDisplayModeGeom(mode);
        if (r == kIOReturnSuccess && fAltVt) applyVt(vtForMode(mode));
        return r;''', '''        if (mode == 2 && fAltVt) {
            if (!applyVt(fAltVt)) return kIOReturnUnsupportedMode;
            if (fCurMode != 2) FBLOG("panel modes: native mode %ux%u at %u Hz", fLogWidth, fLogHeight, fAltHz);
            fCurMode = 2;
            return kIOReturnSuccess;
        }
        if (fAltVt && !applyVt(vtForMode(mode))) return kIOReturnUnsupportedMode;   /* the panel stays as it was */
        return setDisplayModeGeom(mode);''')
open(p, 'w').write(s)
print('p139b applied')

