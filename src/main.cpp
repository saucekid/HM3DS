// HM3DS slice 5: the transpiled game logic runs. A dev boot creates the title object (so its
// create event initialises globals and controls, exactly as the original does), then enters a
// gameplay room. The game's own player, walls, doors and controller code run through the
// GameMaker-compatibility runtime (src/gm); input reaches it as the keyboard/mouse state the
// original reads (docs/controls.md).
// dev.ini: room=, scale=, fake_* input, selftest=input (see platform/devconfig.h).
// Quit: SELECT + START.
#include <3ds.h>
#include <citro2d.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <sys/stat.h>
#include <vector>

#include "assets/fonts.h"
#include "assets/sprites.h"
#include "assets/tables.h"
#include "diag/diag.h"
#include "gfx/camera.h"
#include "gfx/renderer.h"
#include "gfx/texconv.h"
#include "gm/runtime.h"
#include "gm_ids.h"
#include "gen_builtins.h"
namespace gm { Value f_instance_place(Inst* self, Inst* other, Args args); }  // defined in fn_world.cpp
#include "input/input.h"
#include "ui/devtools.h"
#include "ui/hud.h"
#include "ui/settings.h"
#include "ui/prompts.h"
#include "audio/audio.h"
#include "platform/devconfig.h"
#include "platform/n3ds.h"
#include "world/room_view.h"

extern "C" {
// The heap (game state, ~5 MiB in use) is fixed; linear memory (textures, surfaces, audio) gets the
// rest: about 98 MiB on New 3DS. A small memory mode (Old 3DS: ~53 MiB left after the code) gets an
// 8 MiB heap so linear has ~45 MiB, where atlas pages load at 16 bits a texel (gfx/texconv).
// Replaces libctru's weak __system_allocateHeaps with the same steps and our split.
u32 __ctru_heap_size = 14 * 1024 * 1024;
extern u32 __ctru_heap, __ctru_linear_heap, __ctru_linear_heap_size;
extern char* fake_heap_start;
extern char* fake_heap_end;
void __system_allocateHeaps(void) {
    Handle h = 0;
    s64 limit = 0, used = 0;
    ResourceLimitType commit = RESLIMIT_COMMIT;
    svcGetResourceLimit(&h, CUR_PROCESS_HANDLE);
    svcGetResourceLimitLimitValues(&limit, h, &commit, 1);
    svcGetResourceLimitCurrentValues(&used, h, &commit, 1);
    svcCloseHandle(h);
    const u32 remaining = (u32)(limit - used) & ~0xFFFu;
    if (remaining < 80u * 1024 * 1024) __ctru_heap_size = 8 * 1024 * 1024;
    __ctru_linear_heap_size = remaining - __ctru_heap_size;
    u32 tmp = 0;
    if (R_FAILED(svcControlMemory(&tmp, OS_HEAP_AREA_BEGIN, 0, __ctru_heap_size, MEMOP_ALLOC,
                                  (MemPerm)(MEMPERM_READ | MEMPERM_WRITE))))
        svcBreak(USERBREAK_PANIC);
    __ctru_heap = OS_HEAP_AREA_BEGIN;
    if (R_FAILED(svcControlMemory(&__ctru_linear_heap, 0, 0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR,
                                  (MemPerm)(MEMPERM_READ | MEMPERM_WRITE))))
        svcBreak(USERBREAK_PANIC);
    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
    fake_heap_start = (char*)__ctru_heap;
    fake_heap_end = fake_heap_start + __ctru_heap_size;
}
}

namespace {

constexpr u32 kBg  = C2D_Color32(0x14, 0x06, 0x1E, 0xFF);
constexpr u32 kDim = C2D_Color32(0xB0, 0xA0, 0xC0, 0xFF);
constexpr u32 kAqua = C2D_Color32(0x00, 0xFF, 0xFF, 0xFF);

void drawText(C2D_TextBuf buf, const char* s, float x, float y, float scale, u32 color) {
    C2D_Text t;
    C2D_TextParse(&t, buf, s);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.9f, scale, scale, color);
}

float ticksToMs(u64 t) { return t * 1000.f / SYSCLOCK_ARM11; }

// ---- stereoscopic 3D ----
// GM depth -> parallax (0 = screen plane, 1 = furthest back, negative = in front of the screen).
// The game's layers: 9999999 outside gradient, 1000000 floor tiles, 0..3 furniture/doors,
// -1..-3 characters, -10 walls, -99 overhead tiles, -10000 effects/HUD.
constexpr float kStereoMaxShift = 5.f;  // px per eye for the furthest layer at full slider
// Walls are flat top-down sprites that butt against the floor tiles, so any parallax between the two
// slides the floor out past the wall edge in one eye. The level itself (floor tiles, furniture, walls)
// is one plane behind the screen; characters stand a little in front of it, overhead tiles nearer
// still, and only the outside gradient sits further back.
constexpr float kLevelPlane = 0.4f;
float parallaxForDepth(double d) {
    if (d >= 9999999) return 0.6f;                  // outside gradient
    if (d >= -9 && d < 0) return kLevelPlane - 0.15f;  // characters
    if (d >= -50) return kLevelPlane;               // floor tiles, furniture, walls
    if (d >= -999) return 0.1f;                     // overhead tiles
    return 0.0f;                                    // effects, HUD: the screen plane
}

// Boot-stage log (sdmc:/3ds/hm3ds/boot.log): finds where startup stalls.
void bootLog(const char* stage) {
    static u64 t0 = svcGetSystemTick();
    static bool fresh = true;
    FILE* f = fopen("sdmc:/3ds/hm3ds/boot.log", fresh ? "w" : "a");
    fresh = false;
    if (!f) return;
    fprintf(f, "%8.1f ms  %s\n", ticksToMs(svcGetSystemTick() - t0), stage);
    fclose(f);
}

// Collision check for evidence: does the instance's bbox overlap any solid instance?
int overlappingSolids(gm::Inst* p) {
    if (!p) return -1;
    double l, t, r, b;
    gm::instanceBBox(p, p->x, p->y, l, t, r, b);
    int n = 0;
    for (gm::Inst* s : gm::allInstances()) {
        if (s == p || !s->solid || !s->alive) continue;
        double sl, st, sr, sb;
        gm::instanceBBox(s, s->x, s->y, sl, st, sr, sb);
        if (l < sr && sl < r && t < sb && st < b) ++n;
    }
    return n;
}

// ---- globals the bridge callbacks need ----
assets::SpriteBank* gBank = nullptr;
gfx::Renderer* gRenderer = nullptr;
world::RoomView* gView = nullptr;
// Pausing leaves the level (a persistent room) for rmPause. Its room view (tiles, atlas pages) is
// parked instead of unloaded, so unpausing swaps it back instead of reloading it from the SD card.
world::RoomView* gSpareView = nullptr;
int gParkedRoom = -1;
const assets::ObjectTable* gObjects = nullptr;
const assets::Names* gNames = nullptr;
assets::FontBank* gFonts = nullptr;
gfx::Camera* gCam = nullptr;
const input::Bindings* gBindings = nullptr;  // for translating the game's key prompts
int gSpriteDrawFails = 0;
float gCmdUse = 0, gCmdMax = 0;
float gLogicMax = 0; unsigned long gLogicMaxFrame = 0;
unsigned gSnapFrame = 0;  // SELECT snapshot: dump this frame's screens next frame
double gRoomSteps = 0;  // steps since the current room started (background layer scrolling)
int gStepRoom = -1;  // C3D command buffer use: last frame, peak

bool bridgeSpriteInfo(int s, gm::SpriteInfo& o) {
    if (s < 0 || s >= gBank->count()) return false;
    const assets::SpriteRec& r = gBank->sprite(s);
    o = {r.w, r.h, r.xorig, r.yorig, r.bboxL, r.bboxT, r.bboxR, r.bboxB, r.frameCount, gBank->hasMask(s)};
    return true;
}

// Pause backdrop: screen_save asks for the last top-screen frame; it is copied out of the render
// target's colour buffer (240x400, tiled, rotated) into a 256x512 texture before the next clear,
// and drawn as the 480x270 sprite the game loaded from pause.bmp.
C3D_Tex gCapture;
bool gCaptureReady = false, gCaptureWanted = false;
bool gGameplayView = false;  // this room uses the player's SCREEN mode (see the logic step)
void bridgeScreenSave() { gCaptureWanted = true; }
// Menu reflection: copies the lower half of the finished top frame (screen rows 120-239 =
// framebuffer columns 0-119 = the first 15 tiles of each 30-tile row) into a 128x512 texture,
// alpha forced opaque. About 190 KB per frame, only while the HUD is in menu mode.
C3D_Tex gReflect;
bool gReflectReady = false;
int gReflectSkip = 0;  // dark rows at the very bottom of the top screen, skipped by the reflection
void captureReflection(C3D_RenderTarget* target, bool detectSkip) {
    if (!gReflectReady) {
        if (!C3D_TexInit(&gReflect, 128, 512, GPU_RGBA8)) return;
        C3D_TexSetFilter(&gReflect, GPU_LINEAR, GPU_LINEAR);
        memset(gReflect.data, 0, gReflect.size);
        gReflectReady = true;
    }
    const u8* src = (const u8*)target->frameBuf.colorBuf;
    u8* dst = (u8*)gReflect.data;
    for (int ty = 0; ty < 50; ++ty) {
        u8* d = dst + ty * 16 * 256;
        memcpy(d, src + ty * 30 * 256, 15 * 256);
        for (int i = 0; i < 15 * 64; ++i) d[i * 4] = 0xFF;
    }
    GSPGPU_FlushDataCache(dst, gReflect.size);
    // Menus often fade to black at the bottom edge; mirror from where the picture starts instead, so
    // the reflection doesn't open with a dark band. Screen row 239 - fx is framebuffer column fx.
    auto morton = [](int x, int y) {
        int m = 0;
        for (int i = 0; i < 3; ++i) m |= ((x >> i) & 1) << (2 * i) | ((y >> i) & 1) << (2 * i + 1);
        return m;
    };
    if (!detectSkip) return;  // the cut point is held per room; only scan while it settles
    gReflectSkip = 0;
    for (int fx = 0; fx < 60; ++fx) {
        int sum = 0;
        for (int fy = 4; fy < 400; fy += 16) {
            const u8* p = src + (((fy >> 3) * 30 + (fx >> 3)) * 64 + morton(fx & 7, fy & 7)) * 4;
            sum += p[3] + p[2] + p[1];
        }
        if (sum / (25 * 3) > 14) break;
        gReflectSkip = fx + 1;
    }
}

void captureTopScreen(C3D_RenderTarget* target) {
    if (!gCaptureReady) {
        if (!C3D_TexInit(&gCapture, 256, 512, GPU_RGBA8)) return;
        C3D_TexSetFilter(&gCapture, GPU_LINEAR, GPU_LINEAR);
    }
    // The GPU finished the previous frame (C3D_FrameBegin synced), so VRAM can be read directly.
    // Both buffers are 8x8-tiled RGBA8: a tile row is 30 tiles in the target, 32 in the texture.
    const u8* src = (const u8*)target->frameBuf.colorBuf;
    u8* dst = (u8*)gCapture.data;
    const u32 srcRow = 240 * 8 * 4, dstRow = 256 * 8 * 4;
    memset(dst, 0, gCapture.size);
    for (int ty = 0; ty < 400 / 8; ++ty) memcpy(dst + ty * dstRow, src + ty * srcRow, srcRow);
    for (u32 i = 0; i < gCapture.size; i += 4) dst[i] = 0xFF;  // opaque: blending leaves target alpha low
    GSPGPU_FlushDataCache(dst, gCapture.size);
    gCaptureReady = true;
    bootLog("pause backdrop captured");
}
void drawScreenCapture(double x, double y, double xs, double ys, u32 color) {
    (void)xs; (void)ys;
    if (!gCaptureReady || !gCam) return;
    // The capture is exactly what the top screen showed, so it is drawn in screen space over the
    // whole 400x240 screen; (x, y) is the original's small jitter offset (in its view pixels).
    C3D_Mtx saved = gRenderer->matrix(), screen;
    Mtx_OrthoTilt(&screen, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
    gRenderer->setMatrix(screen, false);  // the frozen frame sits on the screen plane in 3D
    float sc = gCam->scale(), x0 = (float)x * sc, y0 = (float)y * sc;
    const float p[8] = {x0, y0, x0 + 400, y0, x0, y0 + 240, x0 + 400, y0 + 240};
    // screen (sx,sy) -> framebuffer column fx = 239 - sy, row fy = sx; texture u = fx/256 and
    // v = 1 - fy/512 (citro3d textures are bottom-up: v = 1 is the first row in memory)
    const float u0 = 240.f / 256.f, u1 = 0.f, v0 = 1.f, v1 = 1.f - 400.f / 512.f;
    const float uv[8] = {u0, v0, u0, v1, u1, v0, u1, v1};  // tl, tr, bl, br
    gRenderer->setTexture(&gCapture);
    gRenderer->quadUV(p, uv, color);
    gRenderer->setMatrix(saved);
}

void bridgeDrawSprite(int s, double f, double x, double y, double xs, double ys, double ang, uint32_t bgr, double a) {
    if (s == gm::kScreenSprite) { drawScreenCapture(x, y, xs, ys, gfx::gmColor(bgr, (float)a)); return; }
    if (!gBank->emit(*gRenderer, s, (int)std::floor(f), (float)x, (float)y, (float)xs, (float)ys, (float)ang,
                     gfx::gmColor(bgr, (float)a)))
        ++gSpriteDrawFails;
}

// Surfaces as recorded draw lists, only for menu objects.
std::vector<gfx::Recording> gSurfaces;
std::vector<bool> gRecordableObj;
std::vector<bool> gLightObj;  // objects whose surfaces are real render targets (lighting)
// Render-to-texture state per surface (lighting): VRAM texture + render target, sized to a power of two.
struct SurfaceGpu {
    bool rtt = false;
    int w = 0, h = 0, texW = 0, texH = 0;
    C3D_Tex tex{};
    C3D_RenderTarget* target = nullptr;
    // d3d_set_projection_ortho set while recording (the disco lights draw world positions through
    // the view's projection, rotation included); applied when the surface is rendered.
    bool hasProj = false;
    double px = 0, py = 0, pw = 0, ph = 0, pa = 0;
};
int gRecSurface = -1;  // surface being recorded, or -1
std::vector<SurfaceGpu> gSurfGpu;
bool bridgeSurfaceRecordable(int object) { return object >= 0 && object < (int)gRecordableObj.size() && gRecordableObj[object]; }
gfx::Recording& surfaceRec(int i) {
    if (i >= (int)gSurfaces.size()) { gSurfaces.resize(i + 1); gSurfGpu.resize(i + 1); }
    return gSurfaces[i];
}
void bridgeSurfaceRecord(int i, int w, int h, int object) {
    gRecSurface = i;
    if (i < 0) { gRenderer->stopRecord(); return; }
    gRenderer->startRecord(&surfaceRec(i));
    if (object >= 0 && object < (int)gLightObj.size() && gLightObj[object]) {
        SurfaceGpu& g = gSurfGpu[i];
        g.rtt = true;
        g.w = std::max(1, w);
        g.h = std::max(1, h);
        g.hasProj = false;  // until the recording sets one
    }
}
void bridgeSurfaceClear(int i, uint32_t bgr, double a) {
    if (i < 0) return;
    gfx::Recording& r = surfaceRec(i);
    r.clear();
    if (a < 0) { gRenderer->releaseGpu(r); return; }  // surface_free
    u32 al = a <= 0 ? 0 : a >= 1 ? 255 : (u32)(a * 255 + 0.5);
    r.clearColor = ((bgr & 0xFF) << 24) | (((bgr >> 8) & 0xFF) << 16) | (((bgr >> 16) & 0xFF) << 8) | al;
}
// Renders each lighting surface's recorded drawing into its texture (once per frame, before the
// top screen). GM draws these surfaces in step events; the texture is what draw_surface shows.
void renderSurfaceTargets() {
    for (size_t i = 0; i < gSurfGpu.size(); ++i) {
        SurfaceGpu& g = gSurfGpu[i];
        if (!g.rtt) continue;
        if (!g.target) {
            // Half resolution: light maps are soft gradients, filtered back up when drawn; 4x fewer
            // pixels to clear and fill each frame (500x288 -> 256x256 instead of 512x512).
            auto pot = [](int v) { int p = 8; while (p < v && p < 1024) p <<= 1; return p; };
            g.texW = pot((g.w + 1) / 2);
            g.texH = pot((g.h + 1) / 2);
            if (!C3D_TexInitVRAM(&g.tex, g.texW, g.texH, GPU_RGBA8)) { g.rtt = false; continue; }
            C3D_TexSetFilter(&g.tex, GPU_LINEAR, GPU_LINEAR);
            g.target = C3D_RenderTargetCreateFromTex(&g.tex, GPU_TEXFACE_2D, 0, -1);
            if (!g.target) { C3D_TexDelete(&g.tex); g.rtt = false; continue; }
        }
        C3D_RenderTargetClear(g.target, C3D_CLEAR_ALL, gSurfaces[i].clearColor, 0);
        C3D_FrameDrawOn(g.target);
        C3D_Mtx m;
        Mtx_Ortho(&m, 0.f, g.texW * 2.f, g.texH * 2.f, 0.f, 0.f, 1.f, true);  // surface coords at half res, y down
        if (g.hasProj && g.pw > 0 && g.ph > 0) {  // world -> surface pixels, exactly as the camera maps world -> screen
            C3D_Mtx v, out;
            Mtx_Identity(&v);
            Mtx_Translate(&v, g.w * 0.5f, g.h * 0.5f, 0.f, true);
            Mtx_RotateZ(&v, (float)(g.pa * M_PI / 180.0), true);
            Mtx_Scale(&v, (float)(g.w / g.pw), (float)(g.h / g.ph), 1.f);
            Mtx_Translate(&v, (float)-(g.px + g.pw * 0.5), (float)-(g.py + g.ph * 0.5), 0.f, true);
            Mtx_Multiply(&out, &m, &v);
            m = out;
        }
        gRenderer->begin(m);
        // Colour only: the subtract blend would also zero the map's alpha wherever a light is drawn,
        // and the renderer's alpha test would then discard those pixels when the map is laid over
        // the scene, turning soft light falloff into hard-edged holes. Alpha stays at the clear value.
        C3D_DepthTest(false, GPU_ALWAYS, (GPU_WRITEMASK)(GPU_WRITE_RED | GPU_WRITE_GREEN | GPU_WRITE_BLUE));
        gRenderer->renderBlended(gSurfaces[i]);
        gRenderer->end();
    }
}
void bridgeSurfaceDraw(int i, double x, double y, double xs, double ys, uint32_t bgr, double a) {
    if (i < 0 || i >= (int)gSurfaces.size()) return;
    const SurfaceGpu& g = gSurfGpu[i];
    if (g.rtt && g.target) {  // a rendered texture, drawn with the game's current blend mode
        float w = (float)(g.w * xs), h = (float)(g.h * ys), x0 = (float)x, y0 = (float)y;
        const float p[8] = {x0, y0, x0 + w, y0, x0, y0 + h, x0 + w, y0 + h};
        float u1 = g.w * 0.5f / g.texW, v1 = g.h * 0.5f / g.texH;  // the map is stored at half resolution
        const float uv[8] = {0, 1.f, u1, 1.f, 0, 1.f - v1, u1, 1.f - v1};  // tl, tr, bl, br
        gRenderer->setTexture(&const_cast<SurfaceGpu&>(g).tex);
        gRenderer->quadUV(p, uv, gfx::gmColor(bgr, (float)a));
        return;
    }
    gRenderer->replay(gSurfaces[i], (float)x, (float)y, (float)xs, (float)ys, gfx::gmColor(bgr, (float)a));
}

void bridgeDrawSpritePart(int s, double f, double l, double t, double w, double h, double x, double y, double xs,
                          double ys, double ang, const uint32_t* bgr4, double a) {
    u32 c[4];
    for (int k = 0; k < 4; ++k) c[k] = gfx::gmColor(bgr4[k], (float)a);
    if (!gBank->emitPart(*gRenderer, s, (int)std::floor(f), (float)l, (float)t, (float)w, (float)h, (float)x,
                         (float)y, (float)xs, (float)ys, (float)ang, c))
        ++gSpriteDrawFails;
}

void bridgeDrawRect(double x1, double y1, double x2, double y2, uint32_t bgr, double a, bool outline) {
    u32 c = gfx::gmColor(bgr, (float)a);
    if (!outline) { gRenderer->rect((float)x1, (float)y1, (float)x2 + 1, (float)y2 + 1, c); return; }
    gRenderer->line((float)x1, (float)y1, (float)x2, (float)y1, 1, c);
    gRenderer->line((float)x2, (float)y1, (float)x2, (float)y2, 1, c);
    gRenderer->line((float)x2, (float)y2, (float)x1, (float)y2, 1, c);
    gRenderer->line((float)x1, (float)y2, (float)x1, (float)y1, 1, c);
}

void bridgeDrawLine(double x1, double y1, double x2, double y2, double w, uint32_t bgr, double a) {
    gRenderer->line((float)x1, (float)y1, (float)x2, (float)y2, (float)w, gfx::gmColor(bgr, (float)a));
}

void bridgeDrawTri(const double* xy, const uint32_t* bgr, double a) {
    const float p[6] = {(float)xy[0], (float)xy[1], (float)xy[2], (float)xy[3], (float)xy[4], (float)xy[5]};
    const u32 c[3] = {gfx::gmColor(bgr[0], (float)a), gfx::gmColor(bgr[1], (float)a), gfx::gmColor(bgr[2], (float)a)};
    gRenderer->tri(p, c);
}

void bridgeDrawQuad(const double* xy, const uint32_t* bgr, double a) {
    float p[8];
    for (int i = 0; i < 8; ++i) p[i] = (float)xy[i];
    u32 c[4];
    for (int i = 0; i < 4; ++i) c[i] = gfx::gmColor(bgr[i], (float)a);
    gRenderer->quad4(p, c);
}

// Readability on the 3DS screens: some of the game's fonts are drawn larger everywhere, and measured
// the same way (string_width/height), so the game's own centring and letter-by-letter layout follow.
// fntDate: chapter-card date and place, loading tips, chapter-select info, location names.
// fntCheckpoint: STAGE CLEAR, secret (letter) pickups.
std::vector<float> gFontScale;
float fontScale(int font) { return font >= 0 && font < (int)gFontScale.size() ? gFontScale[font] : 1.f; }

void bridgeDrawText(int font, double x, double y, const std::string& text, double xs, double ys, double ang,
                    uint32_t bgr, double a, int halign, int valign) {
    const std::string shown = gBindings ? ui::translatePrompt(text, *gBindings) : text;
    xs *= fontScale(font);
    ys *= fontScale(font);
    gFonts->draw(*gRenderer, *gBank, font, (float)x, (float)y, shown, (float)xs, (float)ys, (float)ang,
                 gfx::gmColor(bgr, (float)a), halign, valign);
}

void bridgeTextSize(int font, const std::string& text, double& w, double& h) {
    float fw, fh;
    gFonts->measure(font, gBindings ? ui::translatePrompt(text, *gBindings) : text, fw, fh);
    w = fw * fontScale(font);
    h = fh * fontScale(font);
}

void bridgeSetFog(bool on, uint32_t bgr) { gRenderer->setFlat(on, gfx::gmColor(bgr, 1.f)); }

void bridgeSetProjection(double x, double y, double w, double h, double angle) {
    // While a lighting surface records, the projection belongs to that surface, not the screen.
    if (gRecSurface >= 0 && gRecSurface < (int)gSurfGpu.size() && gSurfGpu[gRecSurface].rtt) {
        SurfaceGpu& g = gSurfGpu[gRecSurface];
        g.hasProj = true;
        g.px = x; g.py = y; g.pw = w; g.ph = h; g.pa = angle;
        return;
    }
    if (!gCam || w <= 0 || h <= 0) return;
    gfx::Camera c = *gCam;
    c.cx = (float)(x + w / 2);
    c.cy = (float)(y + h / 2);
    c.viewW = (float)w;
    c.viewH = (float)h;
    c.angleDeg = (float)angle;
    c.zoom = 1.f;
    // Screen-space projections (the game's HUD, title cards). Shapes close to the screen's 5:3 (the
    // 480x270 HUD) are fitted exactly so nothing at the edges is clipped (ammo counter); other
    // shapes cover the screen like the room views.
    float aspect = (float)(w / h), sx, sy;
    if (std::fabs(aspect / (400.f / 240.f) - 1.f) < 0.1f) {
        sx = 400.f / (float)w;
        sy = 240.f / (float)h;
    } else {
        sx = sy = std::max(400.f / (float)w, 240.f / (float)h);
    }
    C3D_Mtx m;
    c.matrixScaled(m, sx, sy);
    gRenderer->setMatrixHud(m);  // game HUD projection: floats in front of the screen in 3D
}

// ---- Dance floor (objDanceFloor): one native pass for the whole floor --------------------------
// Each tile's draw event draws its tile and frame, then switches to additive blending for its light
// and back: with ~150 tiles that is ~300 blend switches and ~450 GPU batches a frame. The tiles never
// overlap, so drawing every tile and frame first, then every light additively, looks the same. This
// does exactly the tiles' own per-frame work (light animation state, colours, the same random calls in
// the same order) with 2 blend switches. Used for the first tile in the draw order; the rest skip.
int gDanceObj = -1, gDanceFrameSpr = -1, gDanceLight[4] = {-1, -1, -1, -1};
unsigned gDrawPass = 0, gDanceDrawnPass = ~0u;

static uint32_t mergeBGR(uint32_t a, uint32_t b, double t) {  // GM merge_color
    uint32_t out = 0;
    for (int sh = 0; sh < 24; sh += 8) {
        double v = ((a >> sh) & 0xFF) * (1 - t) + ((b >> sh) & 0xFF) * t;
        out |= (uint32_t)std::lround(std::clamp(v, 0.0, 255.0)) << sh;
    }
    return out;
}

void bridgeSetBlend(int mode, int src, int dst);

static void drawDanceFloors() {
    static std::vector<std::pair<gm::Inst*, std::pair<int, uint32_t>>> lights;
    lights.clear();
    const double rad = M_PI / 180.0;
    for (gm::Inst* i : gm::instancesOf(gDanceObj)) {
        if (!i->alive || !i->visible) continue;
        double index = gm::getv(i, V_index).num();
        int k = (int)std::floor(index * 0.5);
        if (k >= 0 && k < 4) gm::setv(i, V_light, gm::Value((double)gDanceLight[k]));
        int light = gm::getv(i, V_light).inum();
        gm::setv(i, V_index, gm::Value(index < 3.5 ? index + 0.5 : 0.0));
        double sdir = gm::getv(i, V_sdir).num();
        uint32_t blend = (uint32_t)i->image_blend;
        bridgeDrawSprite(i->sprite_index, i->image_index, i->x, i->y, i->image_xscale, i->image_yscale, i->image_angle,
                         blend, i->image_alpha);
        bridgeDrawSprite(gDanceFrameSpr, i->image_index, i->x, i->y, i->image_xscale, i->image_yscale, i->image_angle,
                         mergeBGR(blend, 0xFFFFFF, 0.5 + 0.5 * std::cos(sdir * 12 * rad)), i->image_alpha);
        double r1 = gm::randomReal(0.25), r2 = gm::randomReal(1.0);
        uint32_t warm = mergeBGR(0x00FFFF, 0x0000FF, 0.25 + r1);  // c_yellow -> c_red
        uint32_t c = mergeBGR(0, mergeBGR(blend, warm, r2), 0.5 + 0.5 * std::cos(sdir * 30 * rad));
        lights.push_back({i, {light, c}});
    }
    bridgeSetBlend(1, 0, 0);  // bm_add
    for (const auto& l : lights) {
        gm::Inst* i = l.first;
        bridgeDrawSprite(l.second.first, i->image_index, i->x, i->y, i->image_xscale, i->image_yscale, i->image_angle,
                         l.second.second, i->image_alpha);
    }
    bridgeSetBlend(0, 0, 0);
}

static void drawInstance(gm::Inst* i) {
    if (gDanceObj >= 0 && i->object == gDanceObj) {
        if (gDanceDrawnPass != gDrawPass) { gDanceDrawnPass = gDrawPass; drawDanceFloors(); }
        return;
    }
    gm::runDrawEvent(i);
}

void bridgeSetBlend(int mode, int src, int dst) {
    if (mode < 0) gRenderer->setBlendExt(src, dst);
    else gRenderer->setBlend(mode);
}

float gLastRoomLoadMs = 0.f;  // time of the last room switch's loading (run logs)

bool roomLoader(int room, gm::RoomSetup& rs) {
    struct Timer { u64 t0; ~Timer() { gLastRoomLoadMs = ticksToMs(svcGetSystemTick() - t0); } } loadTimer{svcGetSystemTick()};
    const auto& rooms = gNames->section("rooms");
    if (room < 0 || room >= (int)rooms.size()) return false;
    const int leaving = gm::currentRoom();
    if (room == gParkedRoom) {               // back to the paused level: swap its view back in
        gView->unload(*gBank);
        std::swap(gView, gSpareView);
        gParkedRoom = -1;
    } else {
        bool park = leaving >= 0 && leaving != room && gm::roomIsPersistent(leaving);
        if (park) {                          // keep the level resident while the next room runs
            if (gParkedRoom >= 0) gSpareView->unload(*gBank);
            std::swap(gView, gSpareView);
            gParkedRoom = leaving;
        } else if (gParkedRoom >= 0) {       // not coming back (e.g. Quit): free the parked level
            gSpareView->unload(*gBank);
            gParkedRoom = -1;
        }
        if (!gView->load(rooms[room].c_str(), *gBank, *gObjects, *gNames)) return false;
    }
    const assets::Room& r = gView->room();
    rs.index = room;
    rs.width = r.header.width;
    rs.height = r.header.height;
    rs.speed = r.header.speed;
    rs.colour = r.header.colour;
    rs.persistent = r.header.persistent;
    rs.viewsEnabled = r.header.viewsEnabled;
    for (const auto& v : r.views)
        rs.views.push_back({v.visible != 0, v.followObject == 0xFFFF ? -1 : v.followObject, v.xview, v.yview, v.wview,
                            v.hview, v.xport, v.yport, v.wport, v.hport, v.hborder, v.vborder, v.hspeed, v.vspeed});
    for (const auto& in : r.instances)
        rs.instances.push_back({in.object, in.x, in.y, in.xscale, in.yscale, in.rotation, in.colour, in.codeId});
    return true;
}

// 3DS actions -> the keyboard/mouse state the original game reads (docs/controls.md).
void bridgeInput(const input::Input& in, const input::Raw& raw, const gfx::Camera& cam, const ui::TouchActions& ta) {
    gm::InputState& s = gm::input;
    std::memcpy(s.keyPrev, s.key, sizeof s.key);
    std::memcpy(s.mousePrev, s.mouse, sizeof s.mouse);
    std::memset(s.key, 0, sizeof s.key);
    std::memset(s.mouse, 0, sizeof s.mouse);
    constexpr float kDigital = 0.38f;  // 8-way: matches the original's WASD movement
    s.key['W'] = in.moveY < -kDigital || ta.maskPrev;   // touch < in the mask menu = W (previous mask)
    s.key['S'] = in.moveY > kDigital || ta.maskNext;    // touch > = S (next mask)
    s.key['A'] = in.moveX < -kDigital;
    s.key['D'] = in.moveX > kDigital;
    s.key[38] = raw.keys & KEY_DUP;     // arrows for menus
    s.key[40] = raw.keys & KEY_DDOWN;
    s.key[37] = raw.keys & KEY_DLEFT;
    s.key[39] = raw.keys & KEY_DRIGHT;
    s.key[16] = in.held(input::LookFar);   // vk_shift
    s.key[32] = in.held(input::Execute);   // vk_space
    s.key[13] = in.held(input::Execute) || ta.wearPressed;   // vk_enter (menus; touch WEAR)
    s.key['R'] = in.held(input::Restart) || ta.restartPressed;  // touch R TO RESTART
    s.key[27] = in.held(input::Pause) || (ta.menuBack && in.held(input::PickUp));  // vk_escape; B = back in menus
    s.mouse[1] = in.held(input::Attack) || (ta.cutscene && in.held(input::Execute));  // A advances dialogue
    s.mouse[2] = in.held(input::PickUp) && !ta.menuBack;  // in menus B is back, not a right click
    s.mouse[3] = in.held(input::LockOn);
    // Cursor offset (view pixels, screen axes) -> virtual display coordinates around the centre.
    s.displayMouseX = s.displayW * 0.5 + in.cursorX * s.displayW / cam.viewW;
    s.displayMouseY = s.displayH * 0.5 + in.cursorY * s.displayH / cam.viewH;

    // AIM ASSIST: MAGNET. Works on the aim's angle, which is what a shot uses: if a live enemy within
    // 300 px lies within 22 degrees of where you aim, the aim turns 80% of the way onto the closest
    // one in angle, and the crosshair moves out toward its distance. Aiming clearly away is untouched.
    static int magnetObjs[3] = {-2, -2, -2}, magnetPlayer = -2;
    if (magnetObjs[0] == -2) {
        magnetObjs[0] = gNames->find("objects", "objEnemy");
        magnetObjs[1] = gNames->find("objects", "objMiscEnemy");
        magnetObjs[2] = gNames->find("objects", "objBoss");
        magnetPlayer = gNames->find("objects", "objPlayer");
    }
    if (in.settings.aimAssist == 2 && gm::viewsEnabled && magnetPlayer >= 0 && !gm::instancesOf(magnetPlayer).empty()) {
        const gm::View& v = gm::views[0];
        const gm::Inst* pl = gm::instancesOf(magnetPlayer).front();
        // The game aims at player + (display mouse - display centre) * view scale (objEffector),
        // so the aim is an offset from the player.
        const double kx = v.w / s.displayW, ky = v.h / s.displayH;
        double ax = (s.displayMouseX - s.displayW * 0.5) * kx, ay = (s.displayMouseY - s.displayH * 0.5) * ky;
        double alen = std::hypot(ax, ay);
        if (alen > 4) {
            const double aimAng = std::atan2(ay, ax), maxDiff = 22.0 * M_PI / 180.0;
            double bestDiff = maxDiff, bestDist = 0;
            for (int o : magnetObjs) {
                if (o < 0) continue;
                for (gm::Inst* e : gm::instancesOf(o)) {
                    if (!e->alive) continue;
                    double ex = e->x - pl->x, ey = e->y - pl->y, d = std::hypot(ex, ey);
                    if (d < 8 || d > 300) continue;
                    double diff = std::remainder(std::atan2(ey, ex) - aimAng, 2 * M_PI);
                    if (std::fabs(diff) < std::fabs(bestDiff)) { bestDiff = diff; bestDist = d; }
                }
            }
            if (bestDist > 0) {
                double ang = aimAng + bestDiff * 0.8, len = alen + (bestDist - alen) * 0.5;
                s.displayMouseX = s.displayW * 0.5 + std::cos(ang) * len / kx;
                s.displayMouseY = s.displayH * 0.5 + std::sin(ang) * len / ky;
            }
        }
    }

    // The biker's interrogation (objFinalDialogue / objFinalDialogue2) picks one of two questions by
    // where the mouse pointer hovers. Here the D-pad / Circle Pad chooses the line instead (up = the
    // first, down = the second) and the pointer is put on it, so the game's own hover highlight and
    // click run unchanged; A or the attack button asks.
    static int dlg1 = -2, dlg2 = -2, choice = 0;
    static bool prevUp = false, prevDown = false;
    if (dlg1 == -2) { dlg1 = gNames->find("objects", "objFinalDialogue"); dlg2 = gNames->find("objects", "objFinalDialogue2"); }
    bool asking = (dlg1 >= 0 && !gm::instancesOf(dlg1).empty()) || (dlg2 >= 0 && !gm::instancesOf(dlg2).empty());
    if (asking) {
        bool up = (raw.keys & KEY_DUP) || in.moveY < -0.5f, down = (raw.keys & KEY_DDOWN) || in.moveY > 0.5f;
        if (up && !prevUp) choice = 0;
        if (down && !prevDown) choice = 1;
        prevUp = up; prevDown = down;
        // Line centres in the dialogue's 400x256 mouse space: 256-49.5 (first), 256-31.5 (second).
        s.displayMouseX = s.displayW * 0.5;
        s.displayMouseY = s.displayH * ((choice == 0 ? 256 - 49.5 : 256 - 31.5) / 256.0);
        s.mouse[1] = s.mouse[1] || in.held(input::Execute);
    } else {
        choice = 0;
    }

    // The letter puzzle (pause menu > Puzzle) drags letters with the mouse. The bottom screen is its
    // touchpad: the touch point maps onto the puzzle's screen (the pause room's view) and touching
    // holds the left button, so the game's own press / drag / release logic runs.
    static int puzzleObj = -2;
    static double lastTx = 0.5, lastTy = 0.5;
    if (puzzleObj == -2) puzzleObj = gNames->find("objects", "objPuzzle");
    if (puzzleObj >= 0 && !gm::instancesOf(puzzleObj).empty()) {
        if (raw.touching) { lastTx = raw.touchX / 320.0; lastTy = raw.touchY / 240.0; }
        s.displayMouseX = s.displayW * lastTx;
        s.displayMouseY = s.displayH * lastTy;
        s.mouse[1] = raw.touching && !ta.escape;
        // Leave the puzzle: B, START (already Escape) or the BACK box on the touch screen.
        if (in.held(input::PickUp) || ta.escape) s.key[27] = true;
    }
}

} // namespace

int main() {
    const bool n3ds = platform::isNew3DS();
    // The installed CIA asks for the New 3DS's 124 MB mode in its exheader, but the console applies it only
    // when the system itself launches the title: FBI's "launch" right after installing starts it in the
    // 64 MB mode, where the full-size atlas pages don't fit. Relaunch once through the system, which
    // comes back up in the 124 MB mode (same fix as BR3DS). A flag on the SD card stops a loop if even
    // that gets the small mode; a .3dsx can't be relaunched this way and gets what the launcher has.
    const char* kRelaunchFlag = "sdmc:/3ds/hm3ds/relaunch.flag";
    const bool smallRegion = osGetMemRegionSize(MEMREGION_APPLICATION) < 90u * 1024 * 1024;
    if (n3ds && smallRegion && !envIsHomebrew()) {
        if (FILE* f = fopen(kRelaunchFlag, "rb")) {
            fclose(f);
        } else {
            mkdir("sdmc:/3ds", 0777);
            mkdir("sdmc:/3ds/hm3ds", 0777);
            if (FILE* w = fopen(kRelaunchFlag, "wb")) { fputs("1\n", w); fclose(w); }
            aptSetChainloaderToSelf();
            return 0;
        }
    }
    remove(kRelaunchFlag);  // started (or gave up): the next small-mode start may relaunch again

    gfxInitDefault();
    // Old 3DS / 2DS run too, at 268 MHz in 64 MB: no speedup to enable, and the per-frame cuts in
    // platform::lowPower() keep it closer to full speed. A New 3DS still in a small mode (the
    // relaunch above didn't help) keeps its speed but loads 16-bit pages like the Old 3DS.
    if (n3ds) platform::enableSpeedup();
    if (!n3ds || smallRegion) gfx::lowMemory = true;

    diag::Results diagResults;
    diag::run(diagResults);

    // Stereo replays every draw twice (3D slider). Peak use seen is ~2% of 8x, so Old 3DS takes 2x.
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * (gfx::lowMemory ? 2 : 8));
    C2D_Init(4096);
    C2D_Prepare();
    C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget* topRight = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);  // right eye (3D slider)
    bool stereoOn = false;
    C3D_RenderTarget* bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    C2D_TextBuf textBuf = C2D_TextBufNew(4096);
    diagResults.vramFree = vramSpaceFree();
    diag::writeLog(diagResults, "sdmc:/3ds/hm3ds/slice1.log");

    platform::DevConfig dev;
    dev.load("sdmc:/3ds/hm3ds/dev.ini");
    input::Input in;
    gBindings = &in.effective;  // prompts name what is live (the swapped layout changes it in play)
    if (!in.bindings.load("sdmc:/3ds/hm3ds/controls.ini")) in.bindings.save("sdmc:/3ds/hm3ds/controls.ini");
    if (dev.touchAim >= 0) in.settings.touchAim = dev.touchAim != 0;
    if (dev.selfTest) {  // dev.ini selftest=input: the input mapping's synthetic cases -> selftest.log
        if (FILE* f = fopen("sdmc:/3ds/hm3ds/selftest.log", "w")) {
            input::selfTest(f);
            fclose(f);
        }
    }

    // ---- assets ----
    gfx::Renderer renderer;
    Result rfs = romfsInit();
    assets::SpriteBank bank;
    assets::Names names;
    assets::ObjectTable objects;
    world::RoomView viewA, viewB;
    assets::FontBank fonts;
    // Vertices per frame: the busiest rooms logged ~21k, so Old 3DS halves the buffers (49k each).
    bool ok = renderer.init((gfx::lowMemory ? 6 : 12) * 8192) && R_SUCCEEDED(rfs) && bank.load("romfs:/data/sprites.bin") &&
              names.load("romfs:/data/names.txt") && objects.load("romfs:/data/objects.bin") &&
              fonts.load("romfs:/data/fonts.bin");
    for (int p = 0; ok && p < bank.pageCount(); ++p)
        if (bank.pageInfo(p).group == 0) bank.loadPage(p);
    bootLog("core pages loaded");
    if (ok) fonts.setButtons(bank);
    if (ok) {
        gFontScale.assign(names.section("fonts").size(), 1.f);
        for (const char* f : {"fntDate", "fntCheckpoint"}) {
            int i = names.find("fonts", f);
            if (i >= 0) gFontScale[i] = 1.5f;
        }
    }  // inline 3DS button icons in prompts (tools/make_buttons.py)
    gFonts = &fonts;
    gBank = &bank; gRenderer = &renderer; gView = &viewA; gSpareView = &viewB; gObjects = &objects; gNames = &names;

    // ---- runtime ----
    gm::bridge::spriteInfo = bridgeSpriteInfo;
    gm::bridge::spriteMask = [](int s, int f, int px, int py) { return gBank->maskHit(s, f, px, py); };
    gm::bridge::drawSprite = bridgeDrawSprite;
    gm::bridge::drawRect = bridgeDrawRect;
    gm::bridge::drawLine = bridgeDrawLine;
    gm::bridge::drawTri = bridgeDrawTri;
    gm::bridge::drawQuad = bridgeDrawQuad;
    gm::bridge::drawText = bridgeDrawText;
    gm::bridge::textSize = bridgeTextSize;
    gm::bridge::setFog = bridgeSetFog;
    gm::bridge::setBlend = bridgeSetBlend;
    gm::bridge::setProjection = bridgeSetProjection;
    gm::bridge::screenSave = bridgeScreenSave;
    gm::bridge::translatePrompt = [](const std::string& t) {
        return gBindings ? ui::translatePrompt(t, *gBindings) : t;
    };
    gm::bridge::drawSpritePart = bridgeDrawSpritePart;
    gm::bridge::surfaceRecordable = bridgeSurfaceRecordable;
    gm::bridge::surfaceRecord = bridgeSurfaceRecord;
    gm::bridge::surfaceClear = bridgeSurfaceClear;
    gm::bridge::surfaceDraw = bridgeSurfaceDraw;
    gRecordableObj.assign(objects.count(), false);
    gLightObj.assign(objects.count(), false);
    for (const char* n : {"objLightingEngine", "objLightingNormal", "objTutorialLight", "objSequence12Light",
                          "objDiscoLights"}) {
        int o = names.find("objects", n);
        if (o >= 0 && o < (int)gRecordableObj.size()) gRecordableObj[o] = gLightObj[o] = true;
    }
    // Menu/overlay objects that draw text into surfaces, plus the gore system. Lighting (subtract-
    // blended, cleared every frame) is left out: it needs real render-to-texture.
    for (const char* n : {"objPause", "objPauseUpdated", "objPuzzle", "objGoreSurface", "objTitle", "objTitleUpdated",
                          "objLevelSelect", "objLevelTitle", "objMCLevelTitle", "objHospitalTitle", "objMaskUnlock",
                          "objWeaponUnlock", "objScoreDetails", "objScoreStats", "objShowControls", "objCredits",
                          "objBandCredits", "objLeaderboards", "objDateRewind"}) {
        int o = names.find("objects", n);
        if (o >= 0 && o < (int)gRecordableObj.size()) gRecordableObj[o] = true;
    }
    bootLog("assets ok");
    audio::init("romfs:/data/sfx.bin");
    {
        char b[96];
        snprintf(b, sizeof b, "audio: ndsp 0x%08lX, %d sfx, music thread on core %d", (unsigned long)audio::status().ndsp,
                 audio::status().sounds, audio::status().musicCore);
        bootLog(b);
    }
    gm::init(roomLoader, objects.count());
    for (int o = 0; o < objects.count(); ++o) {
        const assets::ObjectRec& r = objects[o];
        gm::setObjectDefaults(o, r.sprite == 0xFFFF ? -1 : r.sprite, r.mask == 0xFFFF ? -1 : r.mask, r.depth,
                              r.visible, r.solid, r.persistent);
    }
    // Normal boot: the game's first room (room order index 0), exactly like the original start-up.
    // dev.ini room=<name> jumps straight to a room after running the title's global initialisation.
    const bool devLevel = !dev.level.empty() && names.find("rooms", dev.level.c_str()) >= 0;
    const bool devJump = devLevel || (!dev.room.empty() && dev.room != "boot");
    int room = devLevel ? std::max(0, names.find("rooms", "rmChapter"))
             : devJump ? std::max(0, names.find("rooms", dev.room.c_str())) : 0;
    u64 bootT0 = svcGetSystemTick();
    if (ok) {
        bootLog("runtime init");
        if (devJump) {
            int title = names.find("objects", "objTitleUpdated");
            int game = names.find("objects", "objGame");  // rmEnableSteam's persistent controller
            if (game >= 0) gm::bootCreate(game);           // (isUpdated: the pause menu with Restart)
            if (title >= 0) gm::bootCreate(title);   // original global/control initialisation
            for (const auto& sg : dev.setGlobals)  // dev: preset globals (e.g. highscores for UI checks)
                for (int vid = 0; vid < kVarCount; ++vid)
                    if (sg.name == gm_var_names[vid]) {
                        if (sg.index < 0) gm::setv(gm::G, vid, gm::Value(sg.value));
                        else gm::setvi(gm::G, vid, gm::Value((double)sg.index), gm::Value::undef(), gm::Value(sg.value));
                        break;
                    }
            if (devLevel) {  // what scrLoadLevel sets before level select goes to rmChapter
                gm::setv(gm::G, V_level, gm::Value((double)names.find("rooms", dev.level.c_str())));
                gm::setv(gm::G, V_title, gm::Value(std::string("DEV")));
                gm::setv(gm::G, V_pretitle, gm::Value(std::string("TEST CHAPTER")));
                gm::setv(gm::G, V_sequence, gm::Value((double)room));
            }
            bootLog("title create done");
        }
        if (dev.tracing(0)) gm::traceHook = bootLog;  // dev: trace the boot room entry too
        gm::enterRoom(room);
        gm::traceHook = nullptr;
        bootLog("room entered");
    }
    float bootMs = ticksToMs(svcGetSystemTick() - bootT0);
    int playerObj = names.find("objects", "objPlayer");
    int bgColorObj = names.find("objects", "objBackgroundColor");  // paints the "outside" gradient
    int pauseRoom = names.find("rooms", "rmPause");
    int pauseOld = names.find("objects", "objPause"), pauseUpd = names.find("objects", "objPauseUpdated");
    int partTitleObj = names.find("objects", "objPartTitle");  // chapter cards ("PART ONE: ...")
    ui::Hud hud;
    bool hudOk = ok && hud.init(names, bank, fonts);
    devtools::init(names);
    gm::godCorpseObj = names.find("objects", "objPlayerDead");
    gm::godPlayerObj = names.find("objects", "objPlayer");
    gDanceObj = names.find("objects", "objDanceFloor");
    gDanceFrameSpr = bank.find("sprDanceFloorFrame");
    for (int k = 0; k < 4; ++k) {
        char nm[32];
        snprintf(nm, sizeof nm, "sprDanceFloorLight%d", k);
        gDanceLight[k] = bank.find(nm);
    }
    if (dev.grid == 0) gm::gridEnabled = false;
    gm::gridCheck = dev.gridCheck != 0;
    C3D_Mtx bottomMvp;  // 320x240 bottom screen, pixel coordinates
    Mtx_OrthoTilt(&bottomMvp, 0.f, 320.f, 240.f, 0.f, 0.f, 1.f, true);

    gfx::Camera cam;
    ui::Settings userSettings;
    if (!userSettings.load("sdmc:/3ds/hm3ds/settings.ini")) userSettings.save("sdmc:/3ds/hm3ds/settings.ini");
    userSettings.apply(in, cam);
    if (dev.scaleMode >= 0) cam.play = cam.mode = (gfx::ScaleMode)dev.scaleMode;  // dev override
    hud.attach(&userSettings, &cam, "sdmc:/3ds/hm3ds/settings.ini", "sdmc:/3ds/hm3ds/controls.ini");
    gCam = &cam;

    u32 frame = 0;
    float logicAvg = 0.f, drawAvg = 0.f;
    u64 lastTick = svcGetSystemTick();
    // Old 3DS: the game steps 60 times a second but the screens redraw at 30. citro3d paces each drawn
    // frame to two vblanks; the step in between runs its draw events with nothing on screen.
    const bool halfRate = !n3ds;
    if (halfRate) C3D_FrameRate(30.f);

    while (aptMainLoop()) {
        hidScanInput();
        if ((hidKeysDown() & KEY_START) && (hidKeysHeld() & KEY_SELECT)) break;
        u64 nowTick = svcGetSystemTick();
        float dt = std::min(0.05f, (nowTick - lastTick) / (float)SYSCLOCK_ARM11);
        lastTick = nowTick;

        input::Raw raw;
        if (dev.fakeInput) {
            raw.keys = dev.fakeKeys | dev.pressedKeys(frame);
            bool walking = frame >= dev.walkFrom;
            raw.padX = walking ? dev.fakePadX : 0; raw.padY = walking ? dev.fakePadY : 0;
            raw.stickX = dev.fakeStickX; raw.stickY = dev.fakeStickY;
            raw.touching = dev.fakeTouch; raw.touchX = dev.fakeTouchX; raw.touchY = dev.fakeTouchY;
            if (const platform::DevConfig::Tap* t = dev.tapAt(frame)) {
                raw.touching = true; raw.touchX = t->x; raw.touchY = t->y;
            }
        } else {
            raw = input::readHid();
        }
        gm::traceHook = dev.tracing(frame) ? bootLog : nullptr;
        if (dev.tracing(frame)) bootLog("  input read");
        ui::TouchActions touch = hud.handleTouch(raw, in);  // may consume keys during a remap
        if (dev.tracing(frame)) bootLog("  hud input done");
        if (touch.exitGame) break;                          // EXIT GAME on the pause panel
        in.update(raw, dt);

        // ---- logic ----
        const gm::View& v0 = gm::views[0];
        cam.viewW = (float)v0.w;
        cam.viewH = (float)v0.h;
        // SCREEN (crop / fill / fit) is a gameplay zoom: it applies in rooms the player has been in this
        // visit (so death keeps it) and the pause room over them. Title, menus, cards and story scenes
        // are laid out for the whole view, so they always fill: 1:1 crop cut off their edges.
        {
            static int seenRoom = -2;
            static bool playerSeen = false;
            if (gm::currentRoom() != seenRoom) { seenRoom = gm::currentRoom(); playerSeen = false; }
            if (!gm::instancesOf(playerObj).empty()) playerSeen = true;
            gGameplayView = playerSeen || gm::currentRoom() == pauseRoom;
            cam.mode = gGameplayView ? cam.play : gfx::ScaleMode::Fill;
        }
        bridgeInput(in, raw, cam, touch);
        for (const auto& pa : dev.playerAts) if (frame == pa.frame) {
            for (gm::Inst* p : gm::instancesOf(playerObj)) { p->x = p->xprevious = pa.x; p->y = p->yprevious = pa.y; gm::gridMarkDirty(p); }
        }
        for (const auto& sp : dev.spawns) {
            if (sp.frame != frame) continue;
            int o = names.find("objects", sp.obj.c_str());
            if (o < 0) continue;
            if (sp.destroy) {
                std::vector<gm::Inst*> v = gm::instancesOf(o);
                for (gm::Inst* i : v) if (i->alive) gm::instanceDestroy(i);
            } else if (gm::Inst* i = gm::instanceCreate(sp.x, sp.y, o)) {
                i->direction = sp.dir; i->speed = sp.speed; i->image_angle = sp.dir;
                i->hspeed = std::cos(sp.dir * 3.14159265 / 180.0) * sp.speed;
                i->vspeed = -std::sin(sp.dir * 3.14159265 / 180.0) * sp.speed;
            }
        }
        if (dev.recreatePlayer && frame == dev.recreatePlayer) {  // dev: what a ground kill does to the player
            int pm = names.find("objects", "objPlayerMouse");
            const auto& ps = gm::instancesOf(pm);
            if (!ps.empty()) {
                gm::Inst* old = ps.front();
                double x = old->x, y = old->y;
                gm::instanceDestroy(old, false);
                gm::instanceCreate(x, y, pm);
            }
        }
        u64 tl = svcGetSystemTick();
        // No periodic boot.log line: each SD write costs ~40 ms, a visible hitch every 30 frames.
        if (frame < 5 || dev.tracing(frame)) { char b[32]; snprintf(b, sizeof b, "frame %lu step", (unsigned long)frame); bootLog(b); }
        renderer.rebaseDraws = userSettings.drawBase;        // DEV tab hardware A/B switches
        renderer.cachedRecordings = userSettings.goreCached;
        gm::godMode = userSettings.godMode || dev.godMode;
        if (dev.killAll && frame == dev.killAll) devtools::requestKillAll();
        if (ok) devtools::runPending();  // pause panel DEV actions (once the level is running)
        if (ok) gm::step();
        // The letter puzzle was laid out for a 400 px wide screen (sockets centred at x 200); the pause
        // room's view is 480 wide, so it is shifted 40 px while the puzzle is open to centre it.
        if (ok) {
            static int puzzleObjId = -2;
            static bool shifted = false;
            if (puzzleObjId == -2) puzzleObjId = names.find("objects", "objPuzzle");
            bool open = puzzleObjId >= 0 && !gm::instancesOf(puzzleObjId).empty();
            if (open) { gm::views[0].x = -40; shifted = true; }
            else if (shifted) { gm::views[0].x = 0; shifted = false; }
        }
        if (ok) { if (gm::currentRoom() != gStepRoom) { gStepRoom = gm::currentRoom(); gRoomSteps = 0; } else ++gRoomSteps; }
        // The pause menu with RESTART: objPause swaps itself for objPauseUpdated when objGame.isUpdated,
        // but objGame (rmEnableSteam's controller) is not always around; do the same swap here.
        if (ok && pauseOld >= 0 && pauseUpd >= 0) {
            std::vector<gm::Inst*> olds;
            for (gm::Inst* i : gm::instancesOf(pauseOld)) if (i->object == pauseOld) olds.push_back(i);
            for (gm::Inst* i : olds) {
                double x = i->x, y = i->y;
                gm::instanceDestroy(i, false);
                gm::instanceCreate(x, y, pauseUpd);
            }
        }
        if (ok) devtools::meleeAssist();
        if (ok) devtools::update(!gm::instancesOf(playerObj).empty());
        float logicMs = ticksToMs(svcGetSystemTick() - tl);
        if (logicMs > gLogicMax) { gLogicMax = logicMs; gLogicMaxFrame = frame; }  // worst frame since the last run log
        if (frame < 4 || dev.tracing(frame)) bootLog("  logic done");
        ++frame;

        // Camera follows GM view 0 (position, size, angle) as the game's own code sets it.
        cam.cx = (float)(v0.x + v0.w / 2);
        cam.cy = (float)(v0.y + v0.h / 2);
        cam.angleDeg = (float)v0.angle;

        char info[700] = "";
        gm::Stats st = gm::stats();
        const auto& players = gm::instancesOf(playerObj);
        gm::Inst* pl = players.empty() ? nullptr : players.front();
        if (halfRate && (frame & 1)) {
            // Skipped frame: draw events still run (GML often updates state there, and draws into
            // surfaces such as gore are kept), but nothing is built for the screens.
            if (ok) {
                std::vector<gm::Inst*> order = gm::drawOrder();
                float sc = cam.scale(), hw = 200.f / sc, hh = 120.f / sc;
                gm::drawCull = {true, cam.cx, cam.cy, std::sqrt(hw * hw + hh * hh), 0};
                gm::runPreDrawEvents(order);
                for (gm::Inst* i : order) drawInstance(i);
                gm::drawCull.on = false;
                if (gm::hasGuiEvents(order)) gm::runGuiEvents(order);
            }
        } else {
        C2D_TextBufClear(textBuf);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        if (gCaptureWanted) { captureTopScreen(top); gCaptureWanted = false; }  // before the clear
        renderer.frameStart();
        if (ok) renderSurfaceTargets();  // lighting surfaces (render-to-texture) before the top screen
        // dev shots, and the frame a SELECT snapshot was taken on (so a hardware-only glitch can be seen)
        std::vector<unsigned> dumpNow(dev.shots.begin(), dev.shots.end());
        if (gSnapFrame) dumpNow.push_back(gSnapFrame);
        for (unsigned sf : dumpNow)  // dump the previous frame's screens (tiled RGBA8)
            if (frame == sf + 1 || (halfRate && frame == sf + 2)) {  // half rate: the next drawn frame
                if (sf == gSnapFrame) gSnapFrame = 0;
                char path[64];
                snprintf(path, sizeof path, "sdmc:/3ds/hm3ds/shot-f%u.raw", sf);
                if (FILE* f = fopen(path, "wb")) { fwrite(top->frameBuf.colorBuf, 1, 240 * 400 * 4, f); fclose(f); }
                snprintf(path, sizeof path, "sdmc:/3ds/hm3ds/shot-f%u-B.raw", sf);  // bottom screen
                if (FILE* f = fopen(path, "wb")) { fwrite(bottom->frameBuf.colorBuf, 1, 240 * 320 * 4, f); fclose(f); }
                if (stereoOn) {  // right eye too
                    snprintf(path, sizeof path, "sdmc:/3ds/hm3ds/shot-f%u-R.raw", sf);
                    if (FILE* f = fopen(path, "wb")) { fwrite(topRight->frameBuf.colorBuf, 1, 240 * 400 * 4, f); fclose(f); }
                }
            }
        if (hudOk && frame > 1 && hud.inMenu()) {  // previous frame is finished (SYNCDRAW)
            // Hold the cut point per room (smallest seen): the bottom edge animates, and following it
            // frame by frame made the reflection jitter.
            static int heldSkip = 60, heldRoom = -2;
            static u32 roomFrames = 0;
            if (gm::currentRoom() != heldRoom) { heldRoom = gm::currentRoom(); heldSkip = 60; roomFrames = 0; }
            // CPU reads of VRAM are slow on hardware: refresh the (soft, rippling) reflection every third
            // frame, and scan for the dark band only while the cut point settles (first 30 frames).
            const bool detect = roomFrames < 30;
            if (roomFrames % 3 == 0 || !gReflectReady) captureReflection(top, detect);
            ++roomFrames;
            if (detect) heldSkip = std::min(heldSkip, gReflectSkip);
            hud.setReflection(gReflectReady ? &gReflect : nullptr, heldSkip);
        } else if (hudOk) {
            hud.setReflection(nullptr);
        }
        u64 td = svcGetSystemTick();
        u32 bg = gView->backgroundColor();
        C2D_TargetClear(top, C2D_Color32(bg & 0xFF, (bg >> 8) & 0xFF, (bg >> 16) & 0xFF, 0xFF));
        C3D_FrameDrawOn(top);
        C3D_Mtx mvp;
        cam.matrix(mvp);
        gSpriteDrawFails = 0;
        std::vector<gm::Inst*> order = gm::drawOrder();
        // 3D slider: stereo when it's up. The frame's draw events run once into a deferred command list,
        // replayed for each eye with a per-depth horizontal shift.
        float slider = dev.stereo >= 0.f ? dev.stereo : osGet3DSliderState();  // dev.ini stereo= overrides
        bool stereo = ok && slider > 0.02f;
        if (stereo != stereoOn) { gfxSet3D(stereo); stereoOn = stereo; }
        if (ok) {
            // No player: title, menus, chapter cards, story screens. Depth by draw order there.
            renderer.setOrderDepth(stereo && gm::instancesOf(playerObj).empty());
            if (stereo) renderer.beginDeferred(mvp);
            else renderer.begin(mvp);
            {   // view circle: half-diagonal of the visible area in world units
                float sc = cam.scale(), hw = 200.f / sc, hh = 120.f / sc;
                gm::drawCull = {true, cam.cx, cam.cy, std::sqrt(hw * hw + hh * hh), 0};
            }
            // Chapter cards draw their gradient band from y=64 down, leaving a hard black bar across the
            // top of the 3DS screen. Extend the band: fill the screen with its colours (color1 above,
            // color2 below) before the scene, so the card reads edge to edge.
            if (partTitleObj >= 0 && !gm::instancesOf(partTitleObj).empty()) {
                gm::Inst* pt = gm::instancesOf(partTitleObj).front();
                u32 c1 = gfx::gmColor((u32)gm::getv(pt, V_color1).inum(), 1.f);
                u32 c2 = gfx::gmColor((u32)gm::getv(pt, V_color2).inum(), 1.f);
                C3D_Mtx scr;
                Mtx_OrthoTilt(&scr, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
                renderer.setMatrix(scr, false);
                const float p[8] = {0, 0, 400, 0, 0, 240, 400, 240};
                const u32 c[4] = {c1, c1, c2, c2};
                renderer.quad4(p, c);
                renderer.setMatrix(mvp);
            }
            ++gDrawPass;  // one top-screen draw pass (the dance floor batches once per pass)
            gm::runPreDrawEvents(order);
            if (gView->hasBackgrounds()) gView->drawBackgrounds(renderer, gRoomSteps, false);  // e.g. the ending's road
            if (stereo)
                gView->drawMergedDepth(renderer, order, [](gm::Inst* i) { drawInstance(i); },
                                     [&](double d) { renderer.setParallax(parallaxForDepth(d)); });
            else
                gView->drawMerged(renderer, order, [](gm::Inst* i) { drawInstance(i); });
            if (gView->hasBackgrounds()) gView->drawBackgrounds(renderer, gRoomSteps, true);
            gm::drawCull.on = false;
            // Draw GUI layer (full-screen effects), fitted exactly to the top screen like GM's window.
            if (gm::hasGuiEvents(order)) {
                if (gm::gui.w <= 0 || gm::gui.h <= 0) {
                    const gm::View& v = gm::views[0];
                    bool port = gm::viewsEnabled && v.visible && v.wport > 0 && v.hport > 0;
                    gm::gui.w = port ? v.wport : gm::roomWidth();
                    gm::gui.h = port ? v.hport : gm::roomHeight();
                }
                gfx::Camera gc = cam;
                gc.cx = (float)(gm::gui.w / 2);
                gc.cy = (float)(gm::gui.h / 2);
                gc.angleDeg = 0;
                C3D_Mtx gm_;
                gc.matrixScaled(gm_, 400.f / (float)gm::gui.w, 240.f / (float)gm::gui.h);
                renderer.setMatrix(gm_, false);
                gm::runGuiEvents(order);
                renderer.setBlend(0);
            }
            // Leaving the pause room: its last frame skips the backdrop (the game deletes the screenshot
            // and asks for the level), which would flash black. Show the frozen frame instead.
            if (gm::currentRoom() == pauseRoom && gm::pendingRoom() >= 0 && gCaptureReady)
                drawScreenCapture(0, 0, 1, 1, 0xFFFFFFFF);
            // FIT shows the whole view with borders. The screen is a little taller than the scaled view,
            // and the game only draws inside its view: without the borders, its full-screen overlays
            // (pause tint, letterbox bars, fades, flashes) would leave uncovered strips of world.
            if (cam.mode == gfx::ScaleMode::Fit) {
                const float sc = cam.scale(), w = cam.viewW * sc, h = cam.viewH * sc;
                const float x0 = 200.f - w / 2, x1 = 200.f + w / 2, y0 = 120.f - h / 2, y1 = 120.f + h / 2;
                if (x0 > 0.25f || y0 > 0.25f) {
                    C3D_Mtx scr;
                    Mtx_OrthoTilt(&scr, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
                    renderer.setMatrix(scr, false);
                    renderer.setParallax(0.f);
                    renderer.setBlend(0);
                    const u32 black = 0xFF000000u;
                    if (y0 > 0.25f) { renderer.rect(0, 0, 400, y0, black); renderer.rect(0, y1, 400, 240, black); }
                    if (x0 > 0.25f) { renderer.rect(0, y0, x0, y1, black); renderer.rect(x1, y0, 400, y1, black); }
                }
            }
            if (stereo) {
                renderer.endDeferred();
                const float shift = slider * kStereoMaxShift;  // px per eye for the furthest layer
                renderer.replayEye(-shift);                     // left eye (top target is bound)
                C2D_TargetClear(topRight, C2D_Color32(bg & 0xFF, (bg >> 8) & 0xFF, (bg >> 16) & 0xFF, 0xFF));
                C3D_FrameDrawOn(topRight);
                renderer.replayEye(shift);                      // right eye
            } else {
                renderer.end();
            }
        }
        float drawMs = ticksToMs(svcGetSystemTick() - td);
        if (frame < 5 || dev.tracing(frame)) bootLog("  top drawn");
        logicAvg = logicAvg * 0.95f + logicMs * 0.05f;
        drawAvg = drawAvg * 0.95f + drawMs * 0.05f;

        C2D_Prepare();
        C2D_SceneBegin(top);
        char hdr[160];
        const auto& rooms = names.section("rooms");
        int cur = gm::currentRoom();
        snprintf(hdr, sizeof hdr, "%s  logic %.2f ms  draw %.2f ms", cur >= 0 ? rooms[cur].c_str() : "?",
                 logicAvg, drawAvg);
        // Dev lines: PERF INFO (frame times) and the DEV tab's live exit line (what the exit waits for).
        std::string exitLine = userSettings.devLine ? devtools::blockersLine() : std::string();
        auto drawDevLines = [&]() {
            float y = 0;
            if (userSettings.perfInfo) {
                C2D_DrawRectSolid(0, y, 0.8f, 400, 13, C2D_Color32(0, 0, 0, 0xA0));
                drawText(textBuf, hdr, 3, y + 1, 0.4f, 0xFFFFFFFF);
                y += 13;
            }
            if (!exitLine.empty()) {
                C2D_DrawRectSolid(0, y, 0.8f, 400, 13, C2D_Color32(0, 0, 0, 0xA0));
                drawText(textBuf, exitLine.c_str(), 3, y + 1, 0.4f, 0xFF80FFFF);
            }
        };
        drawDevLines();
        if (stereoOn && (userSettings.perfInfo || !exitLine.empty())) {  // both eyes, on the screen plane
            C2D_SceneBegin(topRight);
            drawDevLines();
        }

        // ---- bottom screen: HUD (original fonts/sprites + imitation UI) through the batcher ----
        C2D_Flush();
        C2D_TargetClear(bottom, kBg);
        C3D_FrameDrawOn(bottom);
        if (hudOk) {
            // Gameplay: the bottom screen's background is the level's "outside" gradient only.
            float fx, fy;
            bool floor = ok && hud.floorFocus(fx, fy);
            if (floor) {
                renderer.begin(bottomMvp);
                u32 outTop = gfx::gmColor(gView->backgroundColor(), 1.f), outBot = outTop;
                if (bgColorObj >= 0) {
                    const auto& bgs = gm::instancesOf(bgColorObj);
                    if (!bgs.empty()) {
                        // objBackgroundColor paints a color1 -> color2 vertical gradient twice (normal,
                        // then additive); continue it below the top screen: midpoint -> color2, doubled.
                        u32 c1 = (u32)gm::getv(bgs.front(), V_color1).inum();
                        u32 c2 = (u32)gm::getv(bgs.front(), V_color2).inum();
                        auto dbl = [](u32 a, u32 b, float t) {
                            u32 out = 0xFF000000u;
                            for (int sh = 0; sh < 24; sh += 8) {
                                float v = ((a >> sh) & 0xFF) * (1 - t) + ((b >> sh) & 0xFF) * t;
                                out |= (u32)std::min(255.f, v * 2.f) << sh;
                            }
                            return out;
                        };
                        outTop = dbl(c1, c2, 0.5f);
                        outBot = dbl(c1, c2, 1.f);
                    }
                }
                {
                    const float p[8] = {0, 0, 320, 0, 0, 240, 320, 240};
                    const u32 c[4] = {outTop, outTop, outBot, outBot};
                    renderer.quad4(p, c);
                }
            } else {
                renderer.begin(bottomMvp);
            }
            // A room with a second visible view (the biker ending: road on top, credits in view 1)
            // shows that view here, its draw events run again with view_current = 1 as GM does per view.
            bool view2 = ok && gm::viewsEnabled && gm::views[1].visible && gView->room().views.size() > 1 &&
                         gView->room().views[1].visible;
            if (view2) {
                const gm::View& v1 = gm::views[1];
                renderer.rect(0, 0, 320, 240, 0xFF000000u);
                // full view width across the screen; the window runs below the view so text scrolling
                // up from the room's bottom edge has room to enter
                float sc = 320.f / (float)std::max(1.0, v1.w);
                C3D_Mtx vm;
                Mtx_OrthoTilt(&vm, (float)v1.x, (float)(v1.x + v1.w), (float)(v1.y + 240.f / sc), (float)v1.y, 0.f, 1.f, true);
                renderer.setMatrix(vm, false);
                gm::viewCurrent = 1;
                for (gm::Inst* i : gm::drawOrder()) gm::runDrawEvent(i);
                gm::viewCurrent = 0;
                renderer.setMatrix(bottomMvp, false);
            } else {
                hud.setFloor(floor);
                hud.draw(renderer, frame, in);
            }
            renderer.end();
            if (frame < 5 || dev.tracing(frame)) bootLog("  bottom drawn");
        }
        snprintf(info, sizeof info,
                 "TRANSPILED GML RUNNING\n"
                 "instances %d  events run %d\n"
                 "missing builtins hit %d  loop aborts %d\n"
                 "sprite draws skipped %d (page not loaded)\n"
                 "boot %.0f ms\n\n"
                 "player %s %.1f, %.1f  dir %.0f\n"
                 "view %.0f,%.0f %.0fx%.0f angle %.1f\n"
                 "keys %s%s%s%s  mouse %s%s%s\n"
                 "draw calls %d  vertices %d",
                 st.instances, st.eventsRun, st.missingCount, st.loopAborts, gSpriteDrawFails, bootMs,
                 pl ? gm_objects[pl->object].name : "none", pl ? pl->x : 0.0, pl ? pl->y : 0.0,
                 pl ? gm::getv(pl, V_image_angle).num() : 0.0, v0.x, v0.y, v0.w, v0.h, v0.angle,
                 gm::input.key['W'] ? "W" : "", gm::input.key['A'] ? "A" : "", gm::input.key['S'] ? "S" : "",
                 gm::input.key['D'] ? "D" : "", gm::input.mouse[1] ? "L" : "", gm::input.mouse[2] ? "R" : "",
                 gm::input.mouse[3] ? "M" : "", renderer.drawCalls(), renderer.vertices());
        (void)kDim;
        (void)kAqua;
        gCmdUse = C3D_GetCmdBufUsage();  // GPU command buffer filled this frame (1.0 = full: commands drop)
        gCmdMax = std::max(gCmdMax, gCmdUse);
        C3D_FrameEnd(0);
        }  // drawn frame
        if (dev.tracing(frame - 1)) bootLog("  frame end");

        gm::finishFrame();
        if (dev.tracing(frame - 1)) bootLog("  finish (room switch) done");

        // Profiling window: reset after warm-up (mask menu, first room events), write 300 frames later.
        if (frame == 120) { gm::prof.enabled = dev.profile; gm::profileReset(); }
        if (frame == 420) gm::profileWrite("sdmc:/3ds/hm3ds/profile.log", logicAvg, drawAvg);

        // Run logs are a dev tool: only with a dev.ini (each SD write costs ~40 ms, a visible hitch).
        // The SELECT snapshot is gone from release builds; dev.ini log=<frame> takes its place.
        const bool snapshot = false;
        if ((dev.loaded && (frame == 60 || (frame % 150 == 0 && frame <= 1500))) ||
            std::find(dev.logAt.begin(), dev.logAt.end(), frame) != dev.logAt.end()) {
            gm::writeMissingLog("sdmc:/3ds/hm3ds/missing.log");
            char path[64];
            snprintf(path, sizeof path, snapshot ? "sdmc:/3ds/hm3ds/snapshot-f%lu.log" : "sdmc:/3ds/hm3ds/run-f%lu.log",
                     (unsigned long)frame);
            FILE* f = fopen(path, "w");
            if (f && snapshot) {
                const auto& on = names.section("objects");
                fprintf(f, "room %s  view %.0f,%.0f %.0fx%.0f angle %.1f\nall objects:",
                        gm::currentRoom() >= 0 ? names.section("rooms")[gm::currentRoom()].c_str() : "?",
                        gm::views[0].x, gm::views[0].y, gm::views[0].w, gm::views[0].h, gm::views[0].angle);
                for (int o = 0; o < (int)on.size(); ++o) {
                    int c = 0;
                    for (gm::Inst* i : gm::instancesOf(o)) if (i->object == o) ++c;
                    if (c) fprintf(f, " %s=%d", on[o].c_str(), c);
                }
                fprintf(f, "\n");
                const auto& family = gm::instancesOf(playerObj);  // objPlayer and every child
                for (size_t k = 0; k < family.size() && k < 4; ++k) {
                    fprintf(f, "\n== %s at %.1f,%.1f\n", on[family[k]->object].c_str(), family[k]->x, family[k]->y);
                    gm::dumpVars(family[k], f);
                }
            }
            if (f) {
                fprintf(f, "%s\nlogic avg %.2f ms, draw avg %.2f ms\nlast room load %.1f ms\n", info, logicAvg,
                        drawAvg, gLastRoomLoadMs);
                fprintf(f, "player overlaps %d solid instance(s)\n", overlappingSolids(pl));
                fprintf(f, "%s\n", devtools::blockersLine().c_str());
                if (gm::gridCheck)
                    fprintf(f, "grid check: %d mismatches\n%s", gm::gridMismatches, gm::gridMismatchInfo.c_str());
                fprintf(f, "gpu cmdbuf %.0f%% last frame, %.0f%% peak\n", gCmdUse * 100, gCmdMax * 100);
                fprintf(f, "linear free %.1f MiB, gore buffer alloc failures %d\n", linearSpaceFree() / 1048576.0,
                        renderer.allocFails);
                {
                    int nPages = 0;
                    double texMiB = 0;
                    for (int p = 0; p < bank.pageCount(); ++p)
                        if (bank.pageLoaded(p)) {
                            ++nPages;
                            texMiB += bank.pageInfo(p).w * (double)bank.pageInfo(p).h * (gfx::lowMemory ? 2 : 4) / 1048576.0;
                        }
                    fprintf(f, "atlas pages loaded %d (%.1f MiB)\n", nPages, texMiB);
                    struct mallinfo mi = mallinfo();
                    fprintf(f, "heap %.1f MiB in use of %.1f (arena %.1f), linear %.1f MiB in use of %.1f, %s 3DS\n",
                            mi.uordblks / 1048576.0, envGetHeapSize() / 1048576.0, mi.arena / 1048576.0,
                            (envGetLinearHeapSize() - linearSpaceFree()) / 1048576.0,
                            envGetLinearHeapSize() / 1048576.0, platform::isNew3DS() ? "New" : "Old");
                }
                fprintf(f, "worst logic frame since last log: %.1f ms at frame %lu\n", gLogicMax, gLogicMaxFrame);
                gLogicMax = 0;
                fprintf(f, "verts last frame %d, dropped %d, cmds %d\n", renderer.lastUsed(), renderer.lastDropped(),
                        renderer.lastCmds());
                for (size_t si = 0; si < gSurfaces.size(); ++si)
                    if (gSurfaces[si].vertCount)
                        fprintf(f, "surface %u: %d recorded verts in %u batches\n", (unsigned)si,
                                gSurfaces[si].vertCount, (unsigned)gSurfaces[si].batches.size());
                for (const auto& w : dev.watch) {
                    if (w == "*") {  // every object with live instances (direct instances only)
                        const auto& on = names.section("objects");
                        std::vector<int> cnt(on.size(), 0);
                        for (int o = 0; o < (int)on.size(); ++o)
                            for (gm::Inst* i : gm::instancesOf(o)) if (i->object == o) ++cnt[o];
                        fprintf(f, "all objects:");
                        for (int o = 0; o < (int)on.size(); ++o) if (cnt[o]) fprintf(f, " %s=%d", on[o].c_str(), cnt[o]);
                        fprintf(f, "\n");
                        continue;
                    }
                    int o = names.find("objects", w.c_str());
                    const auto& v = o >= 0 ? gm::instancesOf(o) : std::vector<gm::Inst*>();
                    fprintf(f, "watch %s: %d", w.c_str(), o >= 0 ? (int)v.size() : -1);
                    for (size_t k = 0; k < v.size() && k < 8; ++k)
                        fprintf(f, "  [%.0f,%.0f path %d spr %d]", v[k]->x, v[k]->y, (int)v[k]->path_index, v[k]->sprite_index);
                    fputc('\n', f);
                }
                // Line-of-sight probe: walk from each watched enemy to the player in 3 px steps (as the
                // game's own sight script does) and report the first blocking instance.
                if (pl) {
                    static const char* blockers[] = {"objSolid", "objDoorV", "objWallSoftH"};
                    for (const char* en : {"objEnemyMelee", "objEnemy"}) {
                        int eo = names.find("objects", en);
                        const auto& ev = eo >= 0 ? gm::instancesOf(eo) : std::vector<gm::Inst*>();
                        for (size_t k = 0; k < ev.size() && k < 2; ++k) {
                            gm::Inst* e = ev[k];
                            double dx = pl->x - e->x, dy = pl->y - e->y, d = std::sqrt(dx * dx + dy * dy);
                            int steps = (int)std::lround(d / 3);
                            double el, et, er, eb;
                            gm::instanceBBox(e, e->x, e->y, el, et, er, eb);
                            fprintf(f, "los %s#%zu dist %.0f bbox [%.0f,%.0f..%.0f,%.0f]: ", en, k, d, el, et, er, eb);
                            bool hit = false;
                            for (int s = 1; s <= steps && !hit; ++s) {
                                double px = e->x + dx / d * 3 * s, py = e->y + dy / d * 3 * s;
                                for (const char* b : blockers) {
                                    int bo = names.find("objects", b);
                                    gm::Value r = gm::f_instance_place(e, e, {gm::Value(px), gm::Value(py), gm::Value((double)bo)});
                                    gm::Inst* bi = gm::instanceById(r.inum());
                                    if (bi) {
                                        double l, t, rr, bb;
                                        gm::instanceBBox(bi, bi->x, bi->y, l, t, rr, bb);
                                        fprintf(f, "BLOCKED at step %d/%d (%.0f,%.0f) by %s (as %s) bbox [%.0f,%.0f..%.0f,%.0f] solid %d",
                                                s, steps, px, py, gm_objects[bi->object].name, b, l, t, rr, bb, (int)bi->solid);
                                        hit = true;
                                        break;
                                    }
                                }
                            }
                            fprintf(f, "%s\n", hit ? "" : "clear");
                        }
                    }
                }
                {
                    int po = names.find("objects", "objPlayer");
                    gm::Value ex = gm::f_instance_exists(nullptr, nullptr, {gm::Value((double)po)});
                    int alive = 0, total = 0;
                    for (gm::Inst* i : gm::allInstances()) { ++total; if (gm::objectIsA(i->object, po)) ++alive; }
                    fprintf(f, "check instance_exists(objPlayer)=%s  objPlayer-derived in all-list=%d of %d\n",
                            ex.toString().c_str(), alive, total);
                }
                for (const auto& d : dev.dumpVars) {
                    if (d == "global") { gm::dumpVars(gm::G, f); continue; }
                    int o = names.find("objects", d.c_str());
                    if (o < 0) continue;
                    const auto& v = gm::instancesOf(o);
                    for (size_t k = 0; k < v.size() && k < 2; ++k) gm::dumpVars(v[k], f);
                }
                fclose(f);
            }
        }
    }

    viewA.unload(bank);
    viewB.unload(bank);
    bank.unloadPages();
    renderer.fini();
    audio::exit();
    romfsExit();
    C2D_TextBufDelete(textBuf);
    C2D_Fini();
    C3D_Fini();
    irrstExit();
    gfxExit();
    return 0;
}
