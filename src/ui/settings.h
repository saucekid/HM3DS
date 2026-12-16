#pragma once

#include "gfx/camera.h"
#include "input/input.h"

// Player settings (bottom-screen settings panel), saved to sdmc:/3ds/hm3ds/settings.ini.
// Button bindings are saved separately in controls.ini (input::Bindings).
namespace ui {

struct Settings {
    int scale = 1;           // 0 crop 1:1, 1 fill (user's Phase 2 choice), 2 fit
    int smoothing = 1;       // 0 off, 1 low (40 ms), 2 high (90 ms)
    int assist = 1;          // 0 off, 1 lock-on (the original's behaviour), 2 magnetism
    bool followMove = true;  // aim follows movement when the C-stick is idle
    int deadzonePct = 20;    // C-stick inner deadzone, 5..45
    int volumePct = 100;     // master volume, 0..100
    int layout = 0;          // 0 standard; 1 swapped: A/B/X/Y move, the Circle Pad aims (play only)
    int aimPad = 0;          // touch-aim pad: 0 large in the centre, 1 small in the bottom-right corner
    bool perfInfo = false;   // frame-time info bar on the top screen (dev); off by default
    bool devUnlocked = false;  // pause panel DEV tab shown (L + R + SELECT on the pause screen)
    bool godMode = false;    // DEV tab: the player can't die
    bool devLine = false;    // dev: live exit-blocker counts on the top screen (pause panel DEV tab)
    bool drawBase = false;   // dev A/B: Renderer::rebaseDraws
    bool goreCached = true;  // dev A/B: Renderer::cachedRecordings

    bool load(const char* path);
    bool save(const char* path) const;
    // Pushes the values into the live systems (input mapping, camera, audio).
    void apply(input::Input& in, gfx::Camera& cam) const;
};

const char* scaleLabel(int v);
const char* smoothingLabel(int v);
const char* assistLabel(int v);
const char* layoutLabel(int v);
const char* aimPadLabel(int v);

} // namespace ui
