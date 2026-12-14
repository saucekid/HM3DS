#include "gfx/texconv.h"

namespace gfx {

bool lowMemory = false;

bool shrinkTexture16(C3D_Tex* tex) {
    if (!tex->data || tex->fmt != GPU_RGBA8) return false;
    const u32 n = (u32)tex->width * tex->height;
    const u32* src = static_cast<const u32*>(tex->data);  // 0xRRGGBBAA, in the GPU's tiled order
    // Both formats keep the same tile order texel for texel, so the conversion is a straight map.
    bool softAlpha = false;
    for (u32 i = 0; i < n && !softAlpha; ++i) {
        const u32 a = src[i] & 0xFF;
        softAlpha = a != 0 && a != 0xFF;
    }
    C3D_Tex out;
    if (!C3D_TexInit(&out, tex->width, tex->height, softAlpha ? GPU_RGBA4 : GPU_RGBA5551)) return false;
    u16* dst = static_cast<u16*>(out.data);
    if (softAlpha) {
        for (u32 i = 0; i < n; ++i) {
            const u32 c = src[i];
            // round to 4 bits: (v * 15 + 127) / 255
            const u32 r = ((c >> 24) * 15 + 127) / 255, g = (((c >> 16) & 0xFF) * 15 + 127) / 255;
            const u32 b = (((c >> 8) & 0xFF) * 15 + 127) / 255, a = ((c & 0xFF) * 15 + 127) / 255;
            dst[i] = (u16)(r << 12 | g << 8 | b << 4 | a);
        }
    } else {
        for (u32 i = 0; i < n; ++i) {
            const u32 c = src[i];
            const u32 r = ((c >> 24) * 31 + 127) / 255, g = (((c >> 16) & 0xFF) * 31 + 127) / 255;
            const u32 b = (((c >> 8) & 0xFF) * 31 + 127) / 255;
            dst[i] = (u16)(r << 11 | g << 6 | b << 1 | ((c & 0xFF) ? 1 : 0));
        }
    }
    C3D_TexFlush(&out);
    out.param = tex->param;  // filter and wrap
    C3D_TexDelete(tex);
    *tex = out;
    return true;
}

} // namespace gfx
