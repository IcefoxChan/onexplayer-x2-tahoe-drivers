# p129.py: MeowXE3 1.0.29 = 1.0.28 + display-sleep flip fix
# nmx_fb_power raced flip_worker: a copied frame's blocking flip commit ran while the DPMS-off commit turned the pipe off,
# took ~870 ms (> kFlipMaxNs), and flips_ok went to 0 until reboot. Every later frame was copied onto the front buffer
# and gpurot/direct scan-out was refused (ENODEV) after the first display sleep. Now: flips held (hp_busy) across the
# power change, and a successful power-on re-arms flips that a failure turned off.
import os, shutil, sys
G = '/private/tmp/meow-build-gpurot'
X = G + '/kw/build/gpu-src/xkpi'
B = G + '/bak129'
os.makedirs(B, exist_ok=True)
p = X + '/override/src/nmx_fb_bridge.c'; o = B + '/nmx_fb_bridge.c.1028'
if not os.path.exists(o): shutil.copy2(p, o)
s = open(o).read()
a = '''            mutex_lock(&fbs[i].fb->hp_lock);           /* 0118: not in the middle of a hotplug reconfiguration */
            if (fbs[i].fb->flip_wq != NULL)
                flush_work(&fbs[i].fb->flip_work);     /* no flip commit racing the power change */
            int err = -drm_client_modeset_dpms(&fbs[i].fb->client, on ? DRM_MODE_DPMS_ON : DRM_MODE_DPMS_OFF);
            nmx_trace("fb: power done (err)", err);
            if (err == 0)
                fbs[i].fb->dpms_on = !!on;
            mutex_unlock(&fbs[i].fb->hp_lock);
            return err;'''
b = '''            struct nmx_fb *pf = fbs[i].fb;
            mutex_lock(&pf->hp_lock);           /* 0118: not in the middle of a hotplug reconfiguration */
            /* 1.0.29: hold flips across the power change, not just flush them: a frame queued after the flush used to
             * start a blocking flip commit while the DPMS commit turned the pipe off; it took ~870 ms, over kFlipMaxNs,
             * and turned flips (and so gpurot/direct scan-out) off until reboot after the first display sleep */
            flips_hold(pf);
            int err = -drm_client_modeset_dpms(&pf->client, on ? DRM_MODE_DPMS_ON : DRM_MODE_DPMS_OFF);
            nmx_trace("fb: power done (err)", err);
            if (err == 0)
                pf->dpms_on = !!on;
            if (err == 0 && on && pf->flip_wq != NULL && pf->nslots >= 2) {
                mutex_lock(&pf->flip_lock);
                int was = pf->flips_ok;
                if (!was) {
                    for (int k = 0; k < pf->nslots; k++)
                        if (k != pf->front)
                            pf->slot_state[k] = SLOT_FREE;
                    pf->flips_ok = 1;
                }
                mutex_unlock(&pf->flip_lock);
                if (!was)
                    printf("NullMoth display: power on: flips re-armed (a failed or slow flip had turned them off)\\n");
            }
            flips_release(pf);
            mutex_unlock(&pf->hp_lock);
            return err;'''
assert s.count(a) == 1, 'anchor'
s = s.replace(a, b)
# flips_hold/flips_release are defined before nmx_fb_power?
assert s.index('static void flips_hold(') < s.index('int nmx_fb_power(void *dev, int on)')
open(p, 'w').write(s); print('p129 applied')
