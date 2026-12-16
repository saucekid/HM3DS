#pragma once

#include <3ds/types.h>

#include <cstdio>

// Input layer (docs/controls.md): remappable actions, circle-pad movement,
// C-stick cursor aim (direction + distance), optional touch aim.
// Raw input is a plain struct so the mapping can be driven by HID or by
// synthetic values (dev.ini / self-test).
namespace input {

enum Action {
    Attack, PickUp, Execute, LockOn, LookFar, Restart, Pause, Menu, TouchAimToggle,
    ActionCount
};
const char* actionName(Action a);

enum class AimSource { Idle, Stick, Touch };

struct Raw {
    u32 keys = 0;               // KEY_* held mask
    s16 padX = 0, padY = 0;     // circle pad, about ±156, +y = up
    s16 stickX = 0, stickY = 0; // C-stick, about ±156, +y = up
    bool touching = false;
    u16 touchX = 0, touchY = 0; // bottom-screen pixels
};

Raw readHid();

struct Settings {
    float padDeadzone = 0.15f;
    float stickDeadzone = 0.20f;
    float stickSaturation = 0.85f;
    float stickCurve = 1.5f;
    float distMin = 32.f, distMax = 150.f, distIdle = 48.f;  // world px
    float smoothTau = 0.040f;   // seconds; 0 = off
    bool aimFollowsMove = true;
    int aimAssist = 1;          // 0 off, 1 lock-on only, 2 magnetism
    bool touchAim = false;
    // Swapped layout (set each frame by the HUD, only during play): A/B/X/Y move (X up, B down,
    // Y left, A right) and the Circle Pad aims. Face buttons then do no actions; execute falls back
    // to the D-pad if it was only on a face button.
    bool swapMoveAim = false;
    // Touch-aim pad on the bottom screen (centre and radius in pixels).
    float padCx = 160.f, padCy = 153.f, padR = 40.f;
};

struct Bindings {
    u32 mask[ActionCount];
    void defaults();
    bool load(const char* path);   // "action=KEY|KEY" lines
    bool save(const char* path) const;
};

// Radial deadzone + saturation + response curve: raw magnitude (0..1) -> 0..1.
float shapeStick(float mag, float deadzone, float saturation, float curve);

class Input {
public:
    Settings settings;
    Bindings bindings;    // the player's bindings (controls.ini)
    Bindings effective;   // what is live this frame (bindings, adjusted for the swapped layout)

    Input() { bindings.defaults(); effective = bindings; }
    void update(const Raw& raw, float dt);

    bool held(Action a) const { return (held_ >> a) & 1; }
    bool pressed(Action a) const { return (pressed_ >> a) & 1; }
    bool released(Action a) const { return (released_ >> a) & 1; }

    float moveX = 0, moveY = 0;          // -1..1, +y = down (GM world)
    float cursorX = 0, cursorY = 0;      // cursor offset from the player, world px (smoothed)
    float facingDeg = 0;                 // GM point_direction convention (CCW, 0 = right)
    AimSource source = AimSource::Idle;
    bool touchOnPad = false;             // touch is currently steering the aim

private:
    u32 held_ = 0, pressed_ = 0, released_ = 0;
    float targetX_ = 48.f, targetY_ = 0.f;
    bool init_ = false;
};

// Runs synthetic cases through the mapping and writes PASS/FAIL lines. Returns failures.
int selfTest(FILE* log);

} // namespace input
