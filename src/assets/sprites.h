#pragma once

#include <3ds.h>
#include <citro2d.h>

#include <vector>

#include "gfx/renderer.h"

// Sprite bank loaded from romfs:/data/sprites.bin + romfs:/gfx/pageNNN.t3x.
// Binary layout is documented in docs/formats.md and produced by tools/extract.py.
namespace assets {

#pragma pack(push, 1)
struct PageRec   { u16 w, h, group, pad; };
struct SpriteRec {
    u32 nameOff; u16 w, h; s16 xorig, yorig, bboxL, bboxT, bboxR, bboxB;
    u8 colkind, sepmasks; u16 frameCount; u32 firstFrame, maskOff;
};
struct FrameRec  { u16 page, x, y, w, h; s16 ox, oy; u16 pad; };
#pragma pack(pop)
static_assert(sizeof(SpriteRec) == 32, "SpriteRec layout");
static_assert(sizeof(FrameRec) == 16, "FrameRec layout");

class SpriteBank {
public:
    bool load(const char* dataPath);   // tables only; pages load on demand
    void unloadPages();

    int count() const { return (int)sprites_.size(); }
    int pageCount() const { return (int)pages_.size(); }
    int find(const char* name) const;  // -1 if missing
    const char* name(int sprite) const { return strtab_.data() + sprites_[sprite].nameOff; }
    const SpriteRec& sprite(int s) const { return sprites_[s]; }
    const PageRec& pageInfo(int p) const { return pages_[p]; }
    bool pageLoaded(int p) const { return texLoaded_[p]; }
    // Atlas page holding a frame, or -1 if the frame is empty.
    int framePage(int s, int f) const {
        const FrameRec& fr = frames_[sprites_[s].firstFrame + f];
        return fr.page == 0xFFFF ? -1 : fr.page;
    }

    // Loads one atlas page into linear memory. Returns load time in ms, or <0 on failure.
    float loadPage(int page);
    // Draws a frame like GameMaker's draw_sprite_ext: (x,y) is the origin; angle in degrees, CCW.
    void draw(int sprite, int frame, float x, float y, float depth,
              float xscale = 1.f, float yscale = 1.f, float angleDeg = 0.f);
    void unloadPage(int page);
    C3D_Tex* pageTex(int page) { return texLoaded_[page] ? &tex_[page] : nullptr; }
    // Emits a frame into the gameplay batcher like draw_sprite_ext. Returns false if not drawable.
    bool emit(gfx::Renderer& r, int sprite, int frame, float x, float y,
              float xscale, float yscale, float angleDeg, u32 color);
    // draw_sprite_general: the part (left, top, w, h) of the frame's full canvas, drawn with its top-left
    // at (x, y), scaled and rotated about (x, y), one colour per corner (tl, tr, bl, br).
    bool emitPart(gfx::Renderer& r, int sprite, int frame, float left, float top, float w, float h, float x,
                  float y, float xscale, float yscale, float angleDeg, const u32* colors);
    // Precise collision: true if the sprite has a pixel mask (precise and not a filled box).
    bool hasMask(int s) const { return s >= 0 && s < count() && sprites_[s].maskOff != 0xFFFFFFFFu; }
    // Mask bit at canvas pixel (px, py) of a frame; outside the canvas is empty.
    bool maskHit(int s, int frame, int px, int py) const {
        const SpriteRec& r = sprites_[s];
        if (px < 0 || py < 0 || px >= r.w || py >= r.h) return false;
        int stride = (r.w + 7) / 8, f = r.sepmasks && r.frameCount ? ((frame % r.frameCount) + r.frameCount) % r.frameCount : 0;
        size_t at = r.maskOff + (size_t)f * stride * r.h + (size_t)py * stride + (px >> 3);
        return at < masks_.size() && (masks_[at] & (0x80 >> (px & 7)));
    }
    // Draws a whole page scaled into a rectangle (debug view).
    void drawPage(int page, float x, float y, float w, float h, float depth);

private:
    std::vector<PageRec> pages_;
    std::vector<SpriteRec> sprites_;
    std::vector<FrameRec> frames_;
    std::vector<char> strtab_;
    std::vector<u8> masks_;
    std::vector<C3D_Tex> tex_;
    std::vector<bool> texLoaded_;
    std::vector<int> pageRefs_;  // users per page (room views can share pages)
};

} // namespace assets
