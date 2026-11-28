// Builtins: sprites, bounding boxes, drawing state and primitives (through gm::bridge).
#include <algorithm>
#include <cmath>
#include <string>

#include "gm/runtime.h"
#include "gm_ids.h"

using gm::Inst;
using gm::Value;
#define A(n) gm::arg(args, n)
#define N(n) gm::arg(args, n).num()

namespace gm::bridge {
bool (*spriteInfo)(int, SpriteInfo&) = nullptr;
bool (*spriteMask)(int, int, int, int) = nullptr;
void (*drawSprite)(int, double, double, double, double, double, double, uint32_t, double) = nullptr;
void (*drawRect)(double, double, double, double, uint32_t, double, bool) = nullptr;
void (*drawLine)(double, double, double, double, double, uint32_t, double) = nullptr;
void (*drawTri)(const double*, const uint32_t*, double) = nullptr;
void (*drawQuad)(const double*, const uint32_t*, double) = nullptr;
void (*drawText)(int, double, double, const std::string&, double, double, double, uint32_t, double, int, int) = nullptr;
void (*textSize)(int, const std::string&, double&, double&) = nullptr;
void (*setFog)(bool, uint32_t) = nullptr;
void (*setBlend)(int, int, int) = nullptr;
void (*setProjection)(double, double, double, double, double) = nullptr;
void (*drawSpritePart)(int, double, double, double, double, double, double, double, double, double, double,
                       const uint32_t*, double) = nullptr;
void (*screenSave)() = nullptr;
std::string (*translatePrompt)(const std::string&) = nullptr;
bool (*surfaceRecordable)(int) = nullptr;
void (*surfaceRecord)(int, int, int, int) = nullptr;
void (*surfaceClear)(int, uint32_t, double) = nullptr;
void (*surfaceDraw)(int, double, double, double, double, uint32_t, double) = nullptr;
} // namespace gm::bridge

namespace {
struct DrawState {
    double alpha = 1;
    uint32_t colour = 0;  // c_black
    int blend = 0, font = -1, halign = 0, valign = 0;
} ds;
}

namespace gm {

bool spriteInfo(int sprite, SpriteInfo& out) { return bridge::spriteInfo && sprite >= 0 && bridge::spriteInfo(sprite, out); }

// GM bounding box of an instance at (x, y): mask (or sprite) bbox, scaled and rotated,
// as a half-open AABB [l, r) x [t, b).
static void computeBBox(Inst* i, double x, double y, double& l, double& t, double& r, double& b);

void instanceBBox(Inst* i, double x, double y, double& l, double& t, double& r, double& b) {
    int spr = i->mask_index >= 0 ? i->mask_index : i->sprite_index;
    Inst::BBoxCache& c = i->bbox;
    if (c.spr == spr && c.x == x && c.y == y && c.xs == i->image_xscale && c.ys == i->image_yscale &&
        c.ang == i->image_angle) {
        l = c.l; t = c.t; r = c.r; b = c.b;
        return;
    }
    computeBBox(i, x, y, l, t, r, b);
    c = {x, y, i->image_xscale, i->image_yscale, i->image_angle, l, t, r, b, spr};
}

static void computeBBox(Inst* i, double x, double y, double& l, double& t, double& r, double& b) {
    SpriteInfo si;
    int spr = i->mask_index >= 0 ? i->mask_index : i->sprite_index;
    if (!spriteInfo(spr, si)) { l = r = x; t = b = y; return; }
    double x0 = (si.bboxL - si.xorig) * i->image_xscale, x1 = (si.bboxR + 1 - si.xorig) * i->image_xscale;
    double y0 = (si.bboxT - si.yorig) * i->image_yscale, y1 = (si.bboxB + 1 - si.yorig) * i->image_yscale;
    if (i->image_angle == 0) {
        l = x + std::min(x0, x1); r = x + std::max(x0, x1);
        t = y + std::min(y0, y1); b = y + std::max(y0, y1);
        return;
    }
    double a = i->image_angle * M_PI / 180.0, c = std::cos(a), s = std::sin(a);
    const double cx[4] = {x0, x1, x0, x1}, cy[4] = {y0, y0, y1, y1};
    l = t = 1e300; r = b = -1e300;
    for (int k = 0; k < 4; ++k) {
        double px = x + cx[k] * c + cy[k] * s, py = y - cx[k] * s + cy[k] * c;
        l = std::min(l, px); r = std::max(r, px); t = std::min(t, py); b = std::max(b, py);
    }
}

namespace {
struct MaskXf {
    int spr = -1, frame = 0;
    double x = 0, y = 0, c = 1, s = 0, xs = 1, ys = 1, xo = 0, yo = 0;
    bool precise = false;
};
MaskXf maskXf(Inst* i, double x, double y) {
    MaskXf m;
    m.spr = i->mask_index >= 0 ? i->mask_index : i->sprite_index;
    SpriteInfo si;
    if (!bridge::spriteMask || !spriteInfo(m.spr, si) || !si.precise) return m;
    m.precise = true;
    m.frame = (int)std::floor(i->image_index);
    m.x = x; m.y = y;
    double a = i->image_angle * M_PI / 180.0;
    m.c = std::cos(a); m.s = std::sin(a);
    m.xs = i->image_xscale != 0 ? i->image_xscale : 1;
    m.ys = i->image_yscale != 0 ? i->image_yscale : 1;
    m.xo = si.xorig; m.yo = si.yorig;
    return m;
}
// World point -> mask canvas pixel (inverse of the draw transform used for the box).
bool maskAt(const MaskXf& m, double px, double py) {
    double dx = px - m.x, dy = py - m.y;
    double cx = dx * m.c - dy * m.s, cy = dx * m.s + dy * m.c;
    return bridge::spriteMask(m.spr, m.frame, (int)std::floor(cx / m.xs + m.xo), (int)std::floor(cy / m.ys + m.yo));
}
}  // namespace

bool masksOverlap(Inst* a, double ax, double ay, Inst* b, double bx, double by) {
    MaskXf ma = maskXf(a, ax, ay), mb = maskXf(b, bx, by);
    if (!ma.precise && !mb.precise) return true;  // boxes already overlap
    double al, at, ar, ab, bl, bt, br, bb;
    instanceBBox(a, ax, ay, al, at, ar, ab);
    instanceBBox(b, bx, by, bl, bt, br, bb);
    int x0 = (int)std::floor(std::max(al, bl)), x1 = (int)std::ceil(std::min(ar, br));
    int y0 = (int)std::floor(std::max(at, bt)), y1 = (int)std::ceil(std::min(ab, bb));
    for (int py = y0; py < y1; ++py)
        for (int px = x0; px < x1; ++px) {
            double cx = px + 0.5, cy = py + 0.5;
            if (cx < al || cx >= ar || cy < at || cy >= ab || cx < bl || cx >= br || cy < bt || cy >= bb) continue;
            if ((!ma.precise || maskAt(ma, cx, cy)) && (!mb.precise || maskAt(mb, cx, cy))) return true;
        }
    return false;
}

bool maskContains(Inst* i, double px, double py) {
    MaskXf m = maskXf(i, i->x, i->y);
    return !m.precise || maskAt(m, px, py);
}

static bool offscreen(Inst* i) {
    SpriteInfo si;
    if (i->sprite_index < 0 || !spriteInfo(i->sprite_index, si)) return false;
    double ex = std::max(si.xorig, si.w - si.xorig), ey = std::max(si.yorig, si.h - si.yorig);
    double sc = std::max(std::fabs(i->image_xscale), std::fabs(i->image_yscale));
    double reach = std::sqrt(ex * ex + ey * ey) * sc + 16;  // + the 16 px offset the analysis allows
    double dx = i->x - drawCull.cx, dy = i->y - drawCull.cy, lim = drawCull.r + reach;
    return dx * dx + dy * dy > lim * lim;
}

void runDrawEvent(Inst* i) {
    if (drawCull.on) {
        int owner = drawEventOwner(i);
        if ((owner < 0 || gm_draw_cull[owner] == 1) && offscreen(i)) {
            ++drawCull.culled;
            return;
        }
    }
    if (performEvent(i, i, EvDraw, 0)) return;
    if (bridge::drawSprite && i->sprite_index >= 0)
        bridge::drawSprite(i->sprite_index, i->image_index, i->x, i->y, i->image_xscale, i->image_yscale,
                           i->image_angle, (uint32_t)i->image_blend, i->image_alpha);
}

} // namespace gm

static void spr(int s, double f, double x, double y, double xs, double ys, double ang, uint32_t c, double a) {
    if (gm::drawingToSurface()) return;  // surfaces arrive in slice 9
    if (gm::bridge::drawSprite && s >= 0) gm::bridge::drawSprite(s, f, x, y, xs, ys, ang, c, a);
}

GMFUNC(draw_self) {
    (void)other; (void)args;
    if (self) spr(self->sprite_index, self->image_index, self->x, self->y, self->image_xscale, self->image_yscale,
                  self->image_angle, (uint32_t)self->image_blend, self->image_alpha);
    return Value();
}
GMFUNC(draw_sprite) {
    (void)other;
    double f = N(1) < 0 && self ? self->image_index : N(1);
    spr(A(0).inum(), f, N(2), N(3), 1, 1, 0, 0xFFFFFF, ds.alpha);
    return Value();
}
GMFUNC(draw_sprite_ext) {
    (void)other;
    double f = N(1) < 0 && self ? self->image_index : N(1);
    spr(A(0).inum(), f, N(2), N(3), N(4), N(5), N(6), (uint32_t)N(7), N(8));
    return Value();
}
GMFUNC(draw_set_alpha) { (void)self; (void)other; ds.alpha = std::clamp(N(0), 0.0, 1.0); return Value(); }
GMFUNC(draw_get_alpha) { (void)self; (void)other; (void)args; return Value(ds.alpha); }
GMFUNC(draw_set_color) { (void)self; (void)other; ds.colour = (uint32_t)N(0); return Value(); }
GMFUNC(draw_set_colour) { (void)self; (void)other; ds.colour = (uint32_t)N(0); return Value(); }
GMFUNC(draw_get_color) { (void)self; (void)other; (void)args; return Value((double)ds.colour); }
GMFUNC(draw_set_blend_mode) {
    (void)self; (void)other;
    ds.blend = A(0).inum();
    if (!gm::drawingToSurface() && gm::bridge::setBlend) gm::bridge::setBlend(ds.blend, 0, 0);
    return Value();
}
GMFUNC(draw_set_blend_mode_ext) {
    (void)self; (void)other;
    if (!gm::drawingToSurface() && gm::bridge::setBlend) gm::bridge::setBlend(-1, A(0).inum(), A(1).inum());
    return Value();
}
GMFUNC(draw_set_font) { (void)self; (void)other; ds.font = A(0).inum(); return Value(); }
GMFUNC(draw_set_halign) { (void)self; (void)other; ds.halign = A(0).inum(); return Value(); }
GMFUNC(draw_set_valign) { (void)self; (void)other; ds.valign = A(0).inum(); return Value(); }
GMFUNC(draw_rectangle) {
    (void)self; (void)other;
    if (!gm::drawingToSurface() && gm::bridge::drawRect) gm::bridge::drawRect(N(0), N(1), N(2), N(3), ds.colour, ds.alpha, gm::truthy(A(4)));
    return Value();
}
GMFUNC(draw_line) {
    (void)self; (void)other;
    if (!gm::drawingToSurface() && gm::bridge::drawLine) gm::bridge::drawLine(N(0), N(1), N(2), N(3), 1, ds.colour, ds.alpha);
    return Value();
}
GMFUNC(draw_line_width) {
    (void)self; (void)other;
    if (!gm::drawingToSurface() && gm::bridge::drawLine) gm::bridge::drawLine(N(0), N(1), N(2), N(3), N(4), ds.colour, ds.alpha);
    return Value();
}

static Value sprField(gm::Args args, int which) {
    if (A(0).inum() == gm::kScreenSprite) {  // sprite_add("pause.bmp"): the 480x270 screen capture
        const int v[5] = {480, 270, 1, 0, 0};
        return Value((double)v[which]);
    }
    gm::SpriteInfo si;
    if (!gm::spriteInfo(A(0).inum(), si)) return Value(0.0);
    const int v[5] = {si.w, si.h, si.frames, si.xorig, si.yorig};
    return Value((double)v[which]);
}
GMFUNC(sprite_get_width) { (void)self; (void)other; return sprField(args, 0); }
GMFUNC(sprite_get_height) { (void)self; (void)other; return sprField(args, 1); }
GMFUNC(sprite_get_number) { (void)self; (void)other; return sprField(args, 2); }
GMFUNC(sprite_get_xoffset) { (void)self; (void)other; return sprField(args, 3); }
GMFUNC(sprite_get_yoffset) { (void)self; (void)other; return sprField(args, 4); }

// ---------------------------------------------------------------- shapes
static bool canDraw() { return !gm::drawingToSurface(); }
static void outlineQuad(const double* p, uint32_t c) {  // p: tl,tr,bl,br
    if (!gm::bridge::drawLine) return;
    gm::bridge::drawLine(p[0], p[1], p[2], p[3], 1, c, ds.alpha);
    gm::bridge::drawLine(p[2], p[3], p[6], p[7], 1, c, ds.alpha);
    gm::bridge::drawLine(p[6], p[7], p[4], p[5], 1, c, ds.alpha);
    gm::bridge::drawLine(p[4], p[5], p[0], p[1], 1, c, ds.alpha);
}
GMFUNC(draw_rectangle_color) {
    (void)self; (void)other;
    if (!canDraw()) return Value();
    double x1 = std::min(N(0), N(2)), y1 = std::min(N(1), N(3)), x2 = std::max(N(0), N(2)) + 1, y2 = std::max(N(1), N(3)) + 1;
    const double p[8] = {x1, y1, x2, y1, x1, y2, x2, y2};
    // GM order: c1 top-left, c2 top-right, c3 bottom-right, c4 bottom-left
    const uint32_t c[4] = {(uint32_t)N(4), (uint32_t)N(5), (uint32_t)N(7), (uint32_t)N(6)};
    if (gm::truthy(A(8))) outlineQuad(p, c[0]);
    else if (gm::bridge::drawQuad) gm::bridge::drawQuad(p, c, ds.alpha);
    return Value();
}
GMFUNC(draw_rectangle_colour) { return gm::f_draw_rectangle_color(self, other, args); }
static void circle(double cx, double cy, double r, uint32_t cin, uint32_t cout, bool outline) {
    if (!canDraw()) return;
    // Small circles (light sparkles, 1-4 px) don't need 12+ segments; big lights keep up to 48.
    const int seg = r < 4 ? 6 : r < 8 ? 8 : std::clamp((int)(r * 0.75), 12, 48);
    for (int k = 0; k < seg; ++k) {
        double a0 = 2 * M_PI * k / seg, a1 = 2 * M_PI * (k + 1) / seg;
        double x0 = cx + r * std::cos(a0), y0 = cy + r * std::sin(a0), x1 = cx + r * std::cos(a1), y1 = cy + r * std::sin(a1);
        if (outline) { if (gm::bridge::drawLine) gm::bridge::drawLine(x0, y0, x1, y1, 1, cout, ds.alpha); continue; }
        const double t[6] = {cx, cy, x0, y0, x1, y1};
        const uint32_t c[3] = {cin, cout, cout};
        if (gm::bridge::drawTri) gm::bridge::drawTri(t, c, ds.alpha);
    }
}
GMFUNC(draw_circle) { (void)self; (void)other; circle(N(0), N(1), N(2), ds.colour, ds.colour, gm::truthy(A(3))); return Value(); }
GMFUNC(draw_circle_color) { (void)self; (void)other; circle(N(0), N(1), N(2), (uint32_t)N(3), (uint32_t)N(4), gm::truthy(A(5))); return Value(); }
GMFUNC(draw_circle_colour) { return gm::f_draw_circle_color(self, other, args); }
static void tri(gm::Args args, uint32_t c1, uint32_t c2, uint32_t c3, bool outline) {
    if (!canDraw()) return;
    const double t[6] = {N(0), N(1), N(2), N(3), N(4), N(5)};
    if (outline) {
        if (!gm::bridge::drawLine) return;
        gm::bridge::drawLine(t[0], t[1], t[2], t[3], 1, c1, ds.alpha);
        gm::bridge::drawLine(t[2], t[3], t[4], t[5], 1, c2, ds.alpha);
        gm::bridge::drawLine(t[4], t[5], t[0], t[1], 1, c3, ds.alpha);
        return;
    }
    const uint32_t c[3] = {c1, c2, c3};
    if (gm::bridge::drawTri) gm::bridge::drawTri(t, c, ds.alpha);
}
GMFUNC(draw_triangle) { (void)self; (void)other; tri(args, ds.colour, ds.colour, ds.colour, gm::truthy(A(6))); return Value(); }
GMFUNC(draw_triangle_color) { (void)self; (void)other; tri(args, (uint32_t)N(6), (uint32_t)N(7), (uint32_t)N(8), gm::truthy(A(9))); return Value(); }
GMFUNC(draw_triangle_colour) { return gm::f_draw_triangle_color(self, other, args); }

// ---------------------------------------------------------------- text (original fonts via the bridge)
static void text(double x, double y, const Value& v, double xs, double ys, double ang, uint32_t c, double a) {
    if (!canDraw() || !gm::bridge::drawText) return;
    gm::bridge::drawText(ds.font, x, y, v.toString(), xs, ys, ang, c, a, ds.halign, ds.valign);
}
GMFUNC(draw_text) { (void)self; (void)other; text(N(0), N(1), A(2), 1, 1, 0, ds.colour, ds.alpha); return Value(); }
GMFUNC(draw_text_transformed) { (void)self; (void)other; text(N(0), N(1), A(2), N(3), N(4), N(5), ds.colour, ds.alpha); return Value(); }
GMFUNC(draw_text_color) { (void)self; (void)other; text(N(0), N(1), A(2), 1, 1, 0, (uint32_t)N(3), N(7)); return Value(); }
GMFUNC(draw_text_colour) { return gm::f_draw_text_color(self, other, args); }
GMFUNC(draw_text_transformed_color) {
    (void)self; (void)other;
    text(N(0), N(1), A(2), N(3), N(4), N(5), (uint32_t)N(6), N(10));
    return Value();
}
GMFUNC(draw_text_ext) { (void)self; (void)other; text(N(0), N(1), A(2), 1, 1, 0, ds.colour, ds.alpha); return Value(); }
GMFUNC(string_width) {
    (void)self; (void)other;
    double w = 0, h = 0;
    if (gm::bridge::textSize) gm::bridge::textSize(ds.font, A(0).toString(), w, h);
    return Value(w);
}
GMFUNC(string_height) {
    (void)self; (void)other;
    double w = 0, h = 0;
    if (gm::bridge::textSize) gm::bridge::textSize(ds.font, A(0).toString(), w, h);
    return Value(h);
}

// ---------------------------------------------------------------- fog (GM's flat-colour trick)
GMFUNC(d3d_set_fog) {
    (void)self; (void)other;
    if (gm::bridge::setFog) gm::bridge::setFog(gm::truthy(A(0)), (uint32_t)N(1));
    return Value();
}

// Projection for the rest of this frame's drawing: the rectangle (x, y, w, h) fills the view,
// rotated by `angle` (the game uses it to draw its HUD in screen space and to restore the view).
GMFUNC(d3d_set_projection_ortho) {
    (void)self; (void)other;
    if (gm::bridge::setProjection) gm::bridge::setProjection(N(0), N(1), N(2), N(3), N(4));
    return Value();
}

// ---------------------------------------------------------------- sprite parts and tiling
GMFUNC(draw_sprite_general) {
    (void)other;
    if (gm::drawingToSurface() || !gm::bridge::drawSpritePart) return Value();
    double f = N(1) < 0 && self ? self->image_index : N(1);
    const uint32_t c[4] = {(uint32_t)A(11).inum(), (uint32_t)A(12).inum(), (uint32_t)A(13).inum(), (uint32_t)A(14).inum()};
    gm::bridge::drawSpritePart(A(0).inum(), f, N(2), N(3), N(4), N(5), N(6), N(7), N(8), N(9), N(10), c, N(15));
    return Value();
}

// draw_sprite_tiled(_ext): repeats the sprite over the visible area (view 0, widened so a rotated
// view is still covered; the whole room when views are off).
static void tiled(Inst* self, gm::Args args, double xs, double ys, uint32_t c, double a) {
    int s = A(0).inum();
    gm::SpriteInfo si;
    if (s < 0 || !gm::spriteInfo(s, si) || si.w <= 0 || si.h <= 0) return;
    double tw = si.w * std::fabs(xs), th = si.h * std::fabs(ys);
    if (tw < 1 || th < 1) return;
    double f = N(1) < 0 && self ? self->image_index : N(1);
    double x0, y0, x1, y1;
    if (gm::gui.active) {  // Draw GUI: the GUI layer
        x0 = 0; y0 = 0; x1 = gm::gui.w; y1 = gm::gui.h;
    } else if (gm::viewsEnabled && gm::views[0].visible) {
        const gm::View& v = gm::views[0];
        double m = std::max(v.w, v.h) * 0.25;
        x0 = v.x - m; y0 = v.y - m; x1 = v.x + v.w + m; y1 = v.y + v.h + m;
    } else {
        x0 = 0; y0 = 0; x1 = gm::roomWidth(); y1 = gm::roomHeight();
    }
    double sx = N(2) + std::floor((x0 - N(2)) / tw) * tw, sy = N(3) + std::floor((y0 - N(3)) / th) * th;
    int guard = 0;
    for (double y = sy; y < y1 && guard < 4096; y += th)
        for (double x = sx; x < x1 && guard < 4096; x += tw, ++guard)
            spr(s, f, x + si.xorig * xs, y + si.yorig * ys, xs, ys, 0, c, a);
}
GMFUNC(draw_sprite_tiled) { (void)other; tiled(self, args, 1, 1, 0xFFFFFF, ds.alpha); return Value(); }
GMFUNC(draw_sprite_tiled_ext) {
    (void)other;
    tiled(self, args, N(4), N(5), (uint32_t)A(6).inum(), N(7));
    return Value();
}

GMFUNC(draw_line_color) {
    (void)self; (void)other;
    if (!gm::drawingToSurface() && gm::bridge::drawLine) gm::bridge::drawLine(N(0), N(1), N(2), N(3), 1, (uint32_t)A(4).inum(), ds.alpha);
    return Value();
}
GMFUNC(draw_line_width_color) {
    (void)self; (void)other;
    if (!gm::drawingToSurface() && gm::bridge::drawLine) gm::bridge::drawLine(N(0), N(1), N(2), N(3), N(4), (uint32_t)A(5).inum(), ds.alpha);
    return Value();
}
GMFUNC(texture_set_interpolation) { (void)self; (void)other; (void)args; return Value(); }  // the port picks filtering
GMFUNC(display_set_gui_size) { (void)self; (void)other; gm::gui.w = N(0); gm::gui.h = N(1); return Value(); }
GMFUNC(room_exists) { (void)self; (void)other; int r = A(0).inum(); return Value(r >= 0 && r < kRoomCount); }

namespace gm {
Value prompt(const Value& text) {
    if (!text.isStr() || !bridge::translatePrompt) return text;
    return Value(bridge::translatePrompt(text.str()));
}
} // namespace gm
