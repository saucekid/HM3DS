#include <algorithm>
#include "assets/sprites.h"

#include "gfx/texconv.h"

#include <tex3ds.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace assets {
namespace {

template <typename T>
bool readVec(FILE* f, std::vector<T>& v, size_t n) {
    v.resize(n);
    return n == 0 || fread(v.data(), sizeof(T), n, f) == n;
}

} // namespace

bool SpriteBank::load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    struct { char magic[4]; u16 version, npages; u32 nsprites, nframes, strtab, masks; } __attribute__((packed)) h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, "HMSP", 4) == 0 && h.version == 1 &&
              readVec(f, pages_, h.npages) && readVec(f, sprites_, h.nsprites) &&
              readVec(f, frames_, h.nframes) && readVec(f, strtab_, h.strtab) && readVec(f, masks_, h.masks);
    fclose(f);
    if (!ok) return false;
    tex_.assign(pages_.size(), C3D_Tex{});
    texLoaded_.assign(pages_.size(), false);
    pageRefs_.assign(pages_.size(), 0);
    return true;
}

void SpriteBank::unloadPages() {
    for (size_t i = 0; i < tex_.size(); ++i)
        if (texLoaded_[i]) { C3D_TexDelete(&tex_[i]); texLoaded_[i] = false; }
}

int SpriteBank::find(const char* n) const {
    for (size_t i = 0; i < sprites_.size(); ++i)
        if (strcmp(strtab_.data() + sprites_[i].nameOff, n) == 0) return (int)i;
    return -1;
}

float SpriteBank::loadPage(int p) {
    if (p < 0 || p >= (int)pages_.size()) return -1.f;
    if (texLoaded_[p]) { ++pageRefs_[p]; return 0.f; }  // shared: count the extra user
    char path[64];
    snprintf(path, sizeof path, "romfs:/gfx/page%03d.t3x", p);
    u64 t0 = svcGetSystemTick();
    FILE* f = fopen(path, "rb");
    if (!f) return -1.f;
    Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, &tex_[p], nullptr, false);
    fclose(f);
    if (!t3x) return -2.f;
    Tex3DS_TextureFree(t3x);  // we use our own frame tables, not tex3ds subtextures
    C3D_TexSetFilter(&tex_[p], GPU_LINEAR, GPU_LINEAR);
    if (gfx::lowMemory) gfx::shrinkTexture16(&tex_[p]);  // Old 3DS: half the memory
    texLoaded_[p] = true;
    pageRefs_[p] = 1;
    return (svcGetSystemTick() - t0) * 1000.f / SYSCLOCK_ARM11;
}

void SpriteBank::draw(int s, int frame, float x, float y, float depth,
                      float xscale, float yscale, float angleDeg) {
    if (s < 0 || s >= (int)sprites_.size()) return;
    const SpriteRec& sp = sprites_[s];
    if (sp.frameCount == 0) return;
    const FrameRec& fr = frames_[sp.firstFrame + ((unsigned)frame % sp.frameCount)];
    if (fr.page == 0xFFFF || fr.w == 0 || !texLoaded_[fr.page]) return;

    const PageRec& pg = pages_[fr.page];
    Tex3DS_SubTexture sub;
    sub.width = fr.w;
    sub.height = fr.h;
    sub.left = fr.x / (float)pg.w;
    sub.right = (fr.x + fr.w) / (float)pg.w;
    sub.top = 1.0f - fr.y / (float)pg.h;            // tex3ds stores rows bottom-up
    sub.bottom = 1.0f - (fr.y + fr.h) / (float)pg.h;
    C2D_Image img{&tex_[fr.page], &sub};

    C2D_DrawParams p;
    p.pos.x = x;
    p.pos.y = y;
    p.pos.w = fr.w * xscale;
    p.pos.h = fr.h * yscale;
    // Rotation/scale pivot is the sprite origin, expressed relative to the trimmed frame.
    p.center.x = (sp.xorig - fr.ox) * xscale;
    p.center.y = (sp.yorig - fr.oy) * yscale;
    p.depth = depth;
    p.angle = -angleDeg * (float)M_PI / 180.0f;     // GM: degrees CCW, y down
    C2D_DrawImage(img, &p, nullptr);
}

void SpriteBank::unloadPage(int p) {
    if (p >= 0 && p < (int)tex_.size() && texLoaded_[p]) {
        if (--pageRefs_[p] > 0) return;  // another room view still uses it
        C3D_TexDelete(&tex_[p]);
        texLoaded_[p] = false;
    }
}

bool SpriteBank::emit(gfx::Renderer& r, int s, int frame, float x, float y,
                      float xs, float ys, float angleDeg, u32 color) {
    if (!r.accepting()) return true;  // skipped frame: nothing to build
    if (s < 0 || s >= (int)sprites_.size()) return false;
    const SpriteRec& sp = sprites_[s];
    if (sp.frameCount == 0) return false;
    const FrameRec& fr = frames_[sp.firstFrame + ((unsigned)frame % sp.frameCount)];
    if (fr.page == 0xFFFF || fr.w == 0 || !texLoaded_[fr.page]) return false;
    const PageRec& pg = pages_[fr.page];

    // Corners relative to the origin, then GM rotation (degrees CCW on a y-down screen).
    float l = (fr.ox - sp.xorig) * xs, t = (fr.oy - sp.yorig) * ys;
    float rr = l + fr.w * xs, b = t + fr.h * ys;
    float p[8];
    if (angleDeg == 0.f) {
        float q[8] = {x + l, y + t, x + rr, y + t, x + l, y + b, x + rr, y + b};
        memcpy(p, q, sizeof p);
    } else {
        float a = angleDeg * (float)M_PI / 180.f, c = cosf(a), sn = sinf(a);
        const float lx[4] = {l, rr, l, rr}, ly[4] = {t, t, b, b};
        for (int i = 0; i < 4; ++i) {
            p[2 * i] = x + lx[i] * c + ly[i] * sn;
            p[2 * i + 1] = y - lx[i] * sn + ly[i] * c;
        }
    }
    r.setTexture(&tex_[fr.page]);
    r.quad(p, fr.x / (float)pg.w, 1.f - fr.y / (float)pg.h,
           (fr.x + fr.w) / (float)pg.w, 1.f - (fr.y + fr.h) / (float)pg.h, color);
    return true;
}

bool SpriteBank::emitPart(gfx::Renderer& r, int s, int frame, float left, float top, float w, float h, float x,
                          float y, float xs, float ys, float angleDeg, const u32* col) {
    if (!r.accepting()) return true;
    if (s < 0 || s >= (int)sprites_.size() || w <= 0 || h <= 0) return false;
    const SpriteRec& sp = sprites_[s];
    if (sp.frameCount == 0) return false;
    const FrameRec& fr = frames_[sp.firstFrame + ((unsigned)frame % sp.frameCount)];
    if (fr.page == 0xFFFF || fr.w == 0 || !texLoaded_[fr.page]) return false;
    const PageRec& pg = pages_[fr.page];
    // Clip the requested canvas rectangle to the trimmed frame stored in the atlas.
    float cx0 = std::max(left, (float)fr.ox), cy0 = std::max(top, (float)fr.oy);
    float cx1 = std::min(left + w, (float)(fr.ox + fr.w)), cy1 = std::min(top + h, (float)(fr.oy + fr.h));
    if (cx1 <= cx0 || cy1 <= cy0) return true;  // nothing of the part is opaque
    // Local corners relative to (x, y), then GM rotation (degrees CCW, y down).
    const float lx[4] = {(cx0 - left) * xs, (cx1 - left) * xs, (cx0 - left) * xs, (cx1 - left) * xs};
    const float ly[4] = {(cy0 - top) * ys, (cy0 - top) * ys, (cy1 - top) * ys, (cy1 - top) * ys};
    float a = angleDeg * (float)M_PI / 180.f, c = cosf(a), sn = sinf(a), p[8];
    for (int i = 0; i < 4; ++i) {
        p[2 * i] = x + lx[i] * c + ly[i] * sn;
        p[2 * i + 1] = y - lx[i] * sn + ly[i] * c;
    }
    float u0 = (fr.x + cx0 - fr.ox) / (float)pg.w, u1 = (fr.x + cx1 - fr.ox) / (float)pg.w;
    float v0 = 1.f - (fr.y + cy0 - fr.oy) / (float)pg.h, v1 = 1.f - (fr.y + cy1 - fr.oy) / (float)pg.h;
    const float uv[8] = {u0, v0, u1, v0, u0, v1, u1, v1};
    r.setTexture(&tex_[fr.page]);
    r.quadUVC(p, uv, col);
    return true;
}

void SpriteBank::drawPage(int page, float x, float y, float w, float h, float depth) {
    if (page < 0 || page >= (int)pages_.size() || !texLoaded_[page]) return;
    Tex3DS_SubTexture sub{(u16)pages_[page].w, (u16)pages_[page].h, 0.f, 1.f, 1.f, 0.f};
    C2D_Image img{&tex_[page], &sub};
    C2D_DrawImageAt(img, x, y, depth, nullptr, w / pages_[page].w, h / pages_[page].h);
}

} // namespace assets
