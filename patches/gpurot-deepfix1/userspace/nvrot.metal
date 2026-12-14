#include <metal_stdlib>
using namespace metal;
/* gfx-gpurot: the composited WindowServer frame (sw x sh, upright logical lw x lh panel) -> the panel's scan-out buffer
 * (dw x dh, physical), rotated and resampled like NMXAccel's CPU copy (nmxCopyScaledT: logical pixel centres
 * src = (l + 0.5) * S / L - 0.5, bilinear, clamp to edge). rot 270: lx = lw-1-dy, ly = dx; 90: lx = dy, ly = lh-1-dx.
 * One threadgroup = one 32x32 destination tile: its source footprint (<= 52x52 texels) is read row-wise into threadgroup
 * memory first, so both the source reads and the destination writes are contiguous (a rotation is a transpose). */
struct NvRotP { uint dw, dh, rot, lw, lh, sw, sh, pad; };
static inline uint2 nvrot_l(uint2 d, constant NvRotP &p) {
    if (p.rot == 270u) return uint2(p.lw - 1u - d.y, d.x);
    if (p.rot == 90u)  return uint2(d.y, p.lh - 1u - d.x);
    if (p.rot == 180u) return uint2(p.lw - 1u - d.x, p.lh - 1u - d.y);
    return d;
}
kernel void nvrot(texture2d<float, access::read> src [[texture(0)]],
                  texture2d<float, access::write> dst [[texture(1)]],
                  constant NvRotP &p [[buffer(0)]],
                  uint2 tg [[threadgroup_position_in_grid]],
                  uint li [[thread_index_in_threadgroup]])
{
    threadgroup uint tile[56 * 56];
    const uint2 d0 = tg * 32u;
    const uint2 d1 = min(d0 + 31u, uint2(p.dw - 1u, p.dh - 1u));
    const uint2 la = nvrot_l(d0, p), lb = nvrot_l(d1, p);
    const uint2 lmin = min(la, lb), lmax = max(la, lb);
    const float2 sc = float2(float(p.sw) / float(p.lw), float(p.sh) / float(p.lh));
    const float2 smax = float2(float(p.sw - 1u), float(p.sh - 1u));
    const float2 s0 = clamp((float2(lmin) + 0.5f) * sc - 0.5f, 0.0f, smax);
    const float2 s1 = clamp((float2(lmax) + 0.5f) * sc - 0.5f, 0.0f, smax);
    const uint2 b0 = uint2(floor(s0));
    const uint2 b1 = min(uint2(floor(s1)) + 1u, uint2(p.sw - 1u, p.sh - 1u));
    const uint bw = min(b1.x - b0.x + 1u, 56u), bh = min(b1.y - b0.y + 1u, 56u);
    for (uint i = li; i < bw * bh; i += 256u) {
        const uint yy = i / bw, xx = i - yy * bw;
        tile[yy * 56u + xx] = pack_float_to_unorm4x8(src.read(uint2(b0.x + xx, b0.y + yy)));
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (uint j = li; j < 1024u; j += 256u) {
        const uint2 d = d0 + uint2(j & 31u, j >> 5);
        if (d.x >= p.dw || d.y >= p.dh) continue;
        const float2 s = clamp((float2(nvrot_l(d, p)) + 0.5f) * sc - 0.5f, 0.0f, smax);
        const uint2 i0 = uint2(floor(s));
        const float2 f = s - float2(i0);
        const uint2 i1 = min(i0 + 1u, uint2(p.sw - 1u, p.sh - 1u));
        const uint2 t0 = min(i0 - b0, uint2(55u)), t1 = min(i1 - b0, uint2(55u));
        const float4 c00 = unpack_unorm4x8_to_float(tile[t0.y * 56u + t0.x]);
        const float4 c10 = unpack_unorm4x8_to_float(tile[t0.y * 56u + t1.x]);
        const float4 c01 = unpack_unorm4x8_to_float(tile[t1.y * 56u + t0.x]);
        const float4 c11 = unpack_unorm4x8_to_float(tile[t1.y * 56u + t1.x]);
        const float4 c = mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
        dst.write(float4(c.rgb, 1.0f), d);
    }
}
