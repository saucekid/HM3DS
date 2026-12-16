#include "input/input.h"

#include <3ds.h>

#include <cmath>
#include <cstring>

namespace input {
namespace {

constexpr float kRawMax = 156.f;
constexpr float kPi = 3.14159265358979f;

struct KeyName { const char* name; u32 mask; };
const KeyName kKeys[] = {
    {"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"L", KEY_L}, {"R", KEY_R},
    {"ZL", KEY_ZL}, {"ZR", KEY_ZR}, {"START", KEY_START}, {"SELECT", KEY_SELECT},
    {"DUP", KEY_DUP}, {"DDOWN", KEY_DDOWN}, {"DLEFT", KEY_DLEFT}, {"DRIGHT", KEY_DRIGHT},
};

const char* kActionNames[ActionCount] = {
    "attack", "pickup", "execute", "lockon", "lookfar", "restart", "pause", "menu", "touchaim",
};

float lenOf(float x, float y) { return std::sqrt(x * x + y * y); }

} // namespace

const char* actionName(Action a) { return kActionNames[a]; }

Raw readHid() {
    Raw r;
    r.keys = hidKeysHeld();
    circlePosition p, c;
    hidCircleRead(&p);
    hidCstickRead(&c);
    r.padX = p.dx; r.padY = p.dy;
    r.stickX = c.dx; r.stickY = c.dy;
    if (r.keys & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        r.touching = true;
        r.touchX = t.px; r.touchY = t.py;
    }
    return r;
}

void Bindings::defaults() {
    memset(mask, 0, sizeof mask);
    // Shoulders do the frequent actions (an Old 3DS has no ZL/ZR): R attacks, L picks up / throws;
    // the New 3DS triggers take the occasional ones.
    mask[Attack] = KEY_R;
    mask[PickUp] = KEY_L | KEY_B;
    mask[Execute] = KEY_A;
    mask[LockOn] = KEY_ZR;
    mask[LookFar] = KEY_ZL;
    mask[Restart] = KEY_X;
    mask[Pause] = KEY_START;
    mask[Menu] = KEY_SELECT;
    mask[TouchAimToggle] = 0;  // Y is unbound by default
}

bool Bindings::load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        for (int a = 0; a < ActionCount; ++a) {
            if (strcmp(line, kActionNames[a])) continue;
            u32 m = 0;
            for (char* tok = strtok(eq + 1, "|"); tok; tok = strtok(nullptr, "|"))
                for (const KeyName& k : kKeys)
                    if (!strcmp(tok, k.name)) m |= k.mask;
            mask[a] = m;
        }
    }
    fclose(f);
    // A file still holding the first release's untouched defaults (attack on ZR, pick up on ZL) moves to
    // the current defaults; any remap the player made is kept as it is.
    Bindings old;
    old.defaults();
    old.mask[Attack] = KEY_ZR;
    old.mask[PickUp] = KEY_ZL | KEY_B;
    old.mask[LockOn] = KEY_R;
    old.mask[LookFar] = KEY_L;
    if (!memcmp(old.mask, mask, sizeof mask)) {
        defaults();
        save(path);
    }
    return true;
}

bool Bindings::save(const char* path) const {
    FILE* f = fopen(path, "w");
    if (!f) return false;
    for (int a = 0; a < ActionCount; ++a) {
        fprintf(f, "%s=", kActionNames[a]);
        bool first = true;
        for (const KeyName& k : kKeys)
            if (mask[a] & k.mask) { fprintf(f, "%s%s", first ? "" : "|", k.name); first = false; }
        fputc('\n', f);
    }
    fclose(f);
    return true;
}

float shapeStick(float mag, float dead, float sat, float curve) {
    if (mag <= dead) return 0.f;
    float t = (mag - dead) / (sat - dead);
    if (t >= 1.f) return 1.f;
    return std::pow(t, curve);
}

void Input::update(const Raw& raw, float dt) {
    const Settings& s = settings;

    constexpr u32 kFace = KEY_A | KEY_B | KEY_X | KEY_Y;
    constexpr u32 kDpad = KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT;

    // ---- actions ----
    effective = bindings;
    if (s.swapMoveAim) {
        u32 used = 0;
        for (int a = 0; a < ActionCount; ++a) used |= effective.mask[a] &= ~kFace;
        // An action the player put only on a face button would be lost while the face buttons move:
        // give it a fallback, if nothing else already uses that button.
        const struct { Action a; u32 key; } kFallback[] = {{Execute, kDpad}, {Attack, KEY_R}, {PickUp, KEY_L}};
        for (const auto& f : kFallback)
            if (!effective.mask[f.a] && !(used & f.key)) { effective.mask[f.a] = f.key; used |= f.key; }
    }
    u32 now = 0;
    for (int a = 0; a < ActionCount; ++a)
        if (effective.mask[a] & raw.keys) now |= 1u << a;
    pressed_ = now & ~held_;
    released_ = held_ & ~now;
    held_ = now;
    if (pressed(TouchAimToggle)) settings.touchAim = !settings.touchAim;

    // ---- movement: radial deadzone, rescaled so motion starts at 0 ----
    float px = raw.padX / kRawMax, py = -raw.padY / kRawMax;  // world +y = down
    if (s.swapMoveAim) {
        float fx = ((raw.keys & KEY_A) ? 1.f : 0.f) - ((raw.keys & KEY_Y) ? 1.f : 0.f);
        float fy = ((raw.keys & KEY_B) ? 1.f : 0.f) - ((raw.keys & KEY_X) ? 1.f : 0.f);
        float fm = lenOf(fx, fy);
        if (fm > 0.f) { moveX = fx / fm; moveY = fy / fm; }
        else { moveX = moveY = 0.f; }
    } else {
        float pm = lenOf(px, py);
        float pshaped = shapeStick(pm, s.padDeadzone, 0.95f, 1.f);
        if (pm > 0.f && pshaped > 0.f) { moveX = px / pm * pshaped; moveY = py / pm * pshaped; }
        else { moveX = moveY = 0.f; }
    }

    // ---- aim target ----
    touchOnPad = false;
    if (s.touchAim && raw.touching) {
        float dx = raw.touchX - s.padCx, dy = raw.touchY - s.padCy;
        float d = lenOf(dx, dy);
        // Anywhere on the screen aims: the direction is from the pad's centre, and a touch outside
        // the circle aims at full distance, so the thumb doesn't have to stay inside it.
        touchOnPad = true;
        float k = std::fmin(d / s.padR, 1.f);
        if (d > 0.5f) { targetX_ = dx / d * k * s.distMax; targetY_ = dy / d * k * s.distMax; }
        source = AimSource::Touch;
    }
    if (!touchOnPad) {
        float sx = raw.stickX / kRawMax, sy = -raw.stickY / kRawMax;
        float sm = lenOf(sx, sy);
        if (s.swapMoveAim && lenOf(px, py) > sm) { sx = px; sy = py; sm = lenOf(px, py); }  // Circle Pad aims
        float shaped = shapeStick(sm, s.stickDeadzone, s.stickSaturation, s.stickCurve);
        if (shaped > 0.f) {
            float dist = s.distMin + shaped * (s.distMax - s.distMin);
            targetX_ = sx / sm * dist;
            targetY_ = sy / sm * dist;
            source = AimSource::Stick;
        } else {
            // Released: keep the direction, ease back to the idle distance.
            float tm = lenOf(targetX_, targetY_);
            float dirX = tm > 0.f ? targetX_ / tm : 1.f, dirY = tm > 0.f ? targetY_ / tm : 0.f;
            if (s.aimFollowsMove && (moveX != 0.f || moveY != 0.f)) {
                float mm = lenOf(moveX, moveY);
                dirX = moveX / mm;
                dirY = moveY / mm;
            }
            targetX_ = dirX * s.distIdle;
            targetY_ = dirY * s.distIdle;
            source = AimSource::Idle;
        }
    }

    // ---- smoothing (exponential, frame-rate independent) ----
    if (!init_ || s.smoothTau <= 0.f || source == AimSource::Touch) {
        cursorX = targetX_; cursorY = targetY_;
        init_ = true;
    } else {
        float a = 1.f - std::exp(-dt / s.smoothTau);
        cursorX += (targetX_ - cursorX) * a;
        cursorY += (targetY_ - cursorY) * a;
    }
    if (lenOf(cursorX, cursorY) > 0.01f)
        facingDeg = std::fmod(std::atan2(-cursorY, cursorX) * 180.f / kPi + 360.f, 360.f);
}

// --------------------------------------------------------------------------- self-test

int selfTest(FILE* log) {
    int fails = 0;
    auto check = [&](const char* what, float got, float want, float tol) {
        bool ok = std::fabs(got - want) <= tol;
        if (!ok) ++fails;
        if (log) fprintf(log, "%s %-44s got %9.3f want %9.3f\n", ok ? "PASS" : "FAIL", what, got, want);
    };
    const float dt = 1.f / 60.f;

    // shapeStick
    check("shape: inside deadzone (0.10)", shapeStick(0.10f, 0.2f, 0.85f, 1.5f), 0.f, 1e-6f);
    check("shape: half (0.50)", shapeStick(0.50f, 0.2f, 0.85f, 1.5f), std::pow(0.3f / 0.65f, 1.5f), 1e-4f);
    check("shape: saturated (0.90)", shapeStick(0.90f, 0.2f, 0.85f, 1.5f), 1.f, 1e-6f);

    Input in;
    in.settings.smoothTau = 0.f;  // exact values first
    Raw r;
    r.stickX = 156;
    in.update(r, dt);
    check("full right: cursor x = distMax", in.cursorX, 150.f, 0.01f);
    check("full right: facing 0", in.facingDeg, 0.f, 0.01f);
    r.stickX = 0; r.stickY = 156;
    in.update(r, dt);
    check("full up: cursor y = -distMax", in.cursorY, -150.f, 0.01f);
    check("full up: facing 90", in.facingDeg, 90.f, 0.01f);
    r.stickX = -78; r.stickY = 0;  // magnitude 0.5
    in.update(r, dt);
    check("half left: distance", -in.cursorX, 32.f + std::pow(0.3f / 0.65f, 1.5f) * 118.f, 0.05f);
    check("half left: facing 180", in.facingDeg, 180.f, 0.01f);
    r.stickX = 10; r.stickY = 0;   // inside deadzone -> idle, keep direction
    in.update(r, dt);
    check("released: idle distance", -in.cursorX, 48.f, 0.01f);
    check("released: keeps facing 180", in.facingDeg, 180.f, 0.01f);
    r.padX = 0; r.padY = -156;     // walking down with stick idle -> facing follows movement
    in.update(r, dt);
    check("aim follows move: facing 270", in.facingDeg, 270.f, 0.01f);
    check("move down: moveY = 1", in.moveY, 1.f, 0.01f);
    r.padY = -20;                  // 0.13 < pad deadzone
    in.update(r, dt);
    check("pad inside deadzone: moveY = 0", in.moveY, 0.f, 1e-6f);

    // touch aim overrides the C-stick while touching
    in.settings.touchAim = true;
    r.stickX = 156; r.stickY = 0;
    r.touching = true; r.touchX = 160; r.touchY = 153 + 40;  // pad bottom edge -> straight down
    in.update(r, dt);
    check("touch: owns aim (source=Touch)", (float)(in.source == AimSource::Touch), 1.f, 0.f);
    check("touch: cursor y = distMax", in.cursorY, 150.f, 0.01f);
    check("touch: facing 270 despite C-stick right", in.facingDeg, 270.f, 0.01f);
    r.touchX = 10; r.touchY = 153;   // far outside the pad, to its left -> aims left at full distance
    in.update(r, dt);
    check("touch outside pad: facing 180", in.facingDeg, 180.f, 0.01f);
    check("touch outside pad: full distance", -in.cursorX, 150.f, 0.01f);
    r.touching = false;
    in.update(r, dt);
    check("touch released: C-stick resumes (facing 0)", in.facingDeg, 0.f, 0.01f);
    in.settings.touchAim = false;

    // smoothing: one 60 Hz step with tau 40 ms moves 34.1% of the way
    Input sm;
    sm.settings.smoothTau = 0.040f;
    Raw z;
    z.stickX = 156;
    sm.update(z, dt);              // first update snaps
    z.stickX = -156;
    sm.update(z, dt);
    float a = 1.f - std::exp(-dt / 0.040f);
    check("smoothing: one step at tau 40 ms", sm.cursorX, 150.f + (-150.f - 150.f) * a, 0.01f);

    // bindings
    Raw k;
    k.keys = KEY_R | KEY_B;
    Input b;
    b.update(k, dt);
    check("R held -> attack", (float)b.held(Attack), 1.f, 0.f);
    check("B held -> pickup", (float)b.held(PickUp), 1.f, 0.f);
    check("B press edge -> pickup pressed", (float)b.pressed(PickUp), 1.f, 0.f);
    b.update(k, dt);
    check("still held -> no second press", (float)b.pressed(PickUp), 0.f, 0.f);
    k.keys = 0;
    b.update(k, dt);
    check("release edge", (float)b.released(Attack), 1.f, 0.f);

    // swapped layout: face buttons move, the Circle Pad aims, face buttons do no actions
    Input w;
    w.settings.smoothTau = 0.f;
    w.settings.swapMoveAim = true;
    Raw q;
    q.keys = KEY_A | KEY_X;          // right + up
    q.padX = -156;                    // aim left
    w.update(q, dt);
    check("swap: A+X moves right", w.moveX, 0.7071f, 0.001f);
    check("swap: A+X moves up", w.moveY, -0.7071f, 0.001f);
    check("swap: pad aims left", w.facingDeg, 180.f, 0.01f);
    check("swap: A does not execute", (float)w.held(Execute), 0.f, 0.f);
    q.keys = KEY_DDOWN | KEY_B;
    w.update(q, dt);
    check("swap: D-pad executes", (float)w.held(Execute), 1.f, 0.f);
    check("swap: B does not pick up", (float)w.held(PickUp), 0.f, 0.f);
    q.keys = KEY_L | KEY_R;
    w.update(q, dt);
    check("swap: L picks up", (float)w.held(PickUp), 1.f, 0.f);
    check("swap: R attacks", (float)w.held(Attack), 1.f, 0.f);
    w.settings.swapMoveAim = false;  // menus: back to normal
    q.keys = KEY_A;
    q.padX = 0; q.padY = 156;
    w.update(q, dt);
    check("unswapped: A executes", (float)w.held(Execute), 1.f, 0.f);
    check("unswapped: pad moves up", w.moveY, -1.f, 0.01f);

    if (log) fprintf(log, "%s: %d failure(s)\n", fails ? "SELFTEST FAILED" : "SELFTEST OK", fails);
    return fails;
}

} // namespace input
