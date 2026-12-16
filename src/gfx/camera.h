#pragma once

#include <citro3d.h>

#include <algorithm>

// GameMaker-style view mapped onto the 400x240 top screen.
// The original gameplay view is 480x270; ScaleMode picks how it maps to 400x240
// (compared in Phase 2):
//   Crop1x : 1:1 pixels, shows 400x240 of the world (83% x 89% of the original view)
//   Fill   : scale 240/270 = 0.889, shows 450x270 (full height, 94% width)
//   Fit    : scale 400/480 = 0.833, shows 480x288 (full width, slightly more height)
namespace gfx {

enum class ScaleMode { Crop1x = 0, Fill = 1, Fit = 2, Count = 3 };

inline const char* scaleModeName(ScaleMode m) {
    switch (m) {
        case ScaleMode::Crop1x: return "crop 1:1";
        case ScaleMode::Fill: return "fill 0.889";
        case ScaleMode::Fit: return "fit 0.833";
        default: return "?";
    }
}

// viewW x viewH is the GM view being shown (480x270 in gameplay rooms, 640x480 in menus).
inline float scaleModeFactor(ScaleMode m, float viewW = 480.f, float viewH = 270.f) {
    switch (m) {
        // Fill covers the 400x240 screen (crops the overflow); for the 480x270 gameplay view this is
        // 240/270 as before, and 4:3 rooms (640x480 cards) now fill the width instead of showing bars.
        case ScaleMode::Fill: return std::max(400.f / viewW, 240.f / viewH);
        case ScaleMode::Fit: return std::min(400.f / viewW, 240.f / viewH);
        default: return 1.f;
    }
}

struct Camera {
    float cx = 0, cy = 0;    // world point at screen centre
    float angleDeg = 0;      // GM view_angle (degrees, CCW)
    float zoom = 1;          // extra zoom on top of the scale mode
    float viewW = 480, viewH = 270;
    ScaleMode mode = ScaleMode::Fill;  // in effect this frame
    ScaleMode play = ScaleMode::Fill;  // the player's SCREEN choice; used only in gameplay rooms

    float scale() const { return scaleModeFactor(mode, viewW, viewH) * zoom; }

    // mvp = OrthoTilt(top screen) * T(screen centre) * R(angle) * S(scale) * T(-camera)
    // Like matrix() but with separate x/y scales (screen-space projections fitted exactly).
    void matrixScaled(C3D_Mtx& out, float sx, float sy) const {
        C3D_Mtx proj, view;
        Mtx_OrthoTilt(&proj, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
        Mtx_Identity(&view);
        Mtx_Translate(&view, 200.f, 120.f, 0.f, true);
        Mtx_RotateZ(&view, angleDeg * (float)M_PI / 180.f, true);
        Mtx_Scale(&view, sx, sy, 1.f);
        Mtx_Translate(&view, -cx, -cy, 0.f, true);
        Mtx_Multiply(&out, &proj, &view);
    }

    void matrix(C3D_Mtx& out) const {
        C3D_Mtx proj, view;
        Mtx_OrthoTilt(&proj, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
        Mtx_Identity(&view);
        Mtx_Translate(&view, 200.f, 120.f, 0.f, true);
        Mtx_RotateZ(&view, angleDeg * (float)M_PI / 180.f, true);
        Mtx_Scale(&view, scale(), scale(), 1.f);
        Mtx_Translate(&view, -cx, -cy, 0.f, true);
        Mtx_Multiply(&out, &proj, &view);
    }
};

} // namespace gfx
