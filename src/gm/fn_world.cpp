// Builtins: instances, collision, motion, events, rooms, input, display.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "gm/runtime.h"
#include "gm_ids.h"

using gm::Inst;
using gm::Value;
#define A(n) gm::arg(args, n)
#define N(n) gm::arg(args, n).num()

namespace {

constexpr double kNoone = -4;

struct Box { double l, t, r, b; };
Box boxAt(Inst* i, double x, double y) {
    Box b;
    gm::instanceBBox(i, x, y, b.l, b.t, b.r, b.b);
    return b;
}
bool overlap(const Box& a, const Box& b) { return a.l < b.r && b.l < a.r && a.t < b.b && b.t < a.b; }
bool hasMask(Inst* i) { return (i->mask_index >= 0 ? i->mask_index : i->sprite_index) >= 0; }

// Candidates for a GM "obj" argument: object (with children), instance id or all.
gm::WithList candidates(Inst* self, Inst* other, const Value& obj) { return gm::with_targets(self, other, obj); }

Inst* firstMeeting(Inst* self, Inst* other, double x, double y, const Value& obj) {
    ++gm::prof.collisionQueries;
    if (!self || !hasMask(self)) return nullptr;
    Box a = boxAt(self, x, y);
    for (Inst* c : candidates(self, other, obj)) {
        if (c == self || !c->alive || !hasMask(c)) continue;
        ++gm::prof.boxTests;
        if (overlap(a, boxAt(c, c->x, c->y)) && gm::masksOverlap(self, x, y, c, c->x, c->y)) return c;
    }
    return nullptr;
}

bool solidAt(Inst* self, double x, double y) {
    ++gm::prof.collisionQueries;
    if (!self || !hasMask(self)) return false;
    Box a = boxAt(self, x, y);
    for (Inst* c : gm::allInstances()) {
        if (c == self || !c->solid || !c->alive || !hasMask(c)) continue;
        ++gm::prof.boxTests;
        if (overlap(a, boxAt(c, c->x, c->y)) && gm::masksOverlap(self, x, y, c, c->x, c->y)) return true;
    }
    return false;
}

bool pointIn(Inst* c, double px, double py) {
    if (!hasMask(c)) return false;
    Box b = boxAt(c, c->x, c->y);
    return px >= b.l && px < b.r && py >= b.t && py < b.b && gm::maskContains(c, px, py);
}

// Segment vs box (Liang-Barsky).
bool segBox(double x1, double y1, double x2, double y2, const Box& b) {
    double t0 = 0, t1 = 1, dx = x2 - x1, dy = y2 - y1;
    const double p[4] = {-dx, dx, -dy, dy}, q[4] = {x1 - b.l, b.r - x1, y1 - b.t, b.b - y1};
    for (int k = 0; k < 4; ++k) {
        if (p[k] == 0) { if (q[k] < 0) return false; continue; }
        double t = q[k] / p[k];
        if (p[k] < 0) t0 = std::max(t0, t); else t1 = std::min(t1, t);
        if (t0 > t1) return false;
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------- instances
GMFUNC(instance_create) {
    (void)self; (void)other;
    Inst* i = gm::instanceCreate(N(0), N(1), A(2).inum());
    return Value(i ? (double)i->id : kNoone);
}
GMFUNC(instance_destroy) {
    (void)other;
    if (args.size() == 0) gm::instanceDestroy(self);
    else for (Inst* i : gm::with_targets(self, other, A(0))) gm::instanceDestroy(i);
    return Value();
}
GMFUNC(instance_exists) {
    for (Inst* i : gm::with_targets(self, other, A(0))) if (i->alive) return Value(1.0);
    return Value(0.0);
}
GMFUNC(instance_number) {
    (void)self; (void)other;
    int o = A(0).inum();
    return Value((double)(o == -3 ? gm::allInstances().size() : gm::instancesOf(o).size()));
}
GMFUNC(instance_find) {
    (void)self; (void)other;
    int o = A(0).inum(), n = A(1).inum();
    const auto& v = o == -3 ? gm::allInstances() : gm::instancesOf(o);
    return Value(n >= 0 && n < (int)v.size() ? (double)v[n]->id : kNoone);
}
static Value nearestFar(Inst* self, Inst* other, gm::Args args, bool nearest) {
    double best = nearest ? 1e300 : -1;
    Inst* hit = nullptr;
    for (Inst* i : gm::with_targets(self, other, A(2))) {
        double d = std::hypot(i->x - N(0), i->y - N(1));
        if (nearest ? d < best : d > best) { best = d; hit = i; }
    }
    return Value(hit ? (double)hit->id : kNoone);
}
GMFUNC(instance_nearest) { return nearestFar(self, other, args, true); }
GMFUNC(instance_furthest) { return nearestFar(self, other, args, false); }
GMFUNC(instance_change) {
    (void)other;
    if (!self) return Value();
    int o = A(0).inum();
    if (truthy(A(1))) gm::performEvent(self, self, gm::EvDestroy, 0);
    // Re-home the instance under its new object (keeps id and variables, as GM does).
    double x = self->x, y = self->y;
    Inst* n = gm::instanceCreate(x, y, o);
    (void)n;
    gm::instanceDestroy(self, false);
    return Value();
}
GMFUNC(instance_deactivate_all) {
    gm::WithList all = gm::with_targets(self, other, Value(-3.0));
    gm::WithList keep = gm::with_targets(self, other, Value(-4.0));  // empty
    bool notme = gm::truthy(A(0));
    for (Inst* i : all) if (!(notme && i == self)) keep.push(i);
    gm::deactivate(keep);
    return Value();
}
GMFUNC(instance_activate_all) { (void)self; (void)other; (void)args; gm::activateObject(-3); return Value(); }

// ---------------------------------------------------------------- collision
GMFUNC(place_meeting) { return Value(firstMeeting(self, other, N(0), N(1), A(2)) != nullptr); }
GMFUNC(instance_place) { Inst* i = firstMeeting(self, other, N(0), N(1), A(2)); return Value(i ? (double)i->id : kNoone); }
GMFUNC(place_free) { (void)other; return Value(!solidAt(self, N(0), N(1))); }
GMFUNC(place_empty) { return Value(firstMeeting(self, other, N(0), N(1), Value(-3.0)) == nullptr); }
GMFUNC(position_meeting) {
    for (Inst* c : gm::with_targets(self, other, A(2))) if (c->alive && pointIn(c, N(0), N(1))) return Value(1.0);
    return Value(0.0);
}
GMFUNC(instance_position) {
    for (Inst* c : gm::with_targets(self, other, A(2))) if (c->alive && pointIn(c, N(0), N(1))) return Value((double)c->id);
    return Value(kNoone);
}
GMFUNC(collision_point) {
    bool notme = gm::truthy(A(4));
    for (Inst* c : gm::with_targets(self, other, A(2)))
        if (c->alive && !(notme && c == self) && pointIn(c, N(0), N(1))) return Value((double)c->id);
    return Value(kNoone);
}
GMFUNC(collision_rectangle) {
    Box r{std::min(N(0), N(2)), std::min(N(1), N(3)), std::max(N(0), N(2)) + 1, std::max(N(1), N(3)) + 1};
    bool notme = gm::truthy(A(6));
    for (Inst* c : gm::with_targets(self, other, A(4)))
        if (c->alive && !(notme && c == self) && hasMask(c) && overlap(r, boxAt(c, c->x, c->y))) return Value((double)c->id);
    return Value(kNoone);
}
GMFUNC(collision_circle) {
    double cx = N(0), cy = N(1), rad = N(2);
    bool notme = gm::truthy(A(5));
    for (Inst* c : gm::with_targets(self, other, A(3))) {
        if (!c->alive || (notme && c == self) || !hasMask(c)) continue;
        Box b = boxAt(c, c->x, c->y);
        double nx = std::clamp(cx, b.l, b.r), ny = std::clamp(cy, b.t, b.b);
        if ((nx - cx) * (nx - cx) + (ny - cy) * (ny - cy) <= rad * rad) return Value((double)c->id);
    }
    return Value(kNoone);
}
GMFUNC(collision_line) {
    bool notme = gm::truthy(A(6));
    for (Inst* c : gm::with_targets(self, other, A(4)))
        if (c->alive && !(notme && c == self) && hasMask(c) && segBox(N(0), N(1), N(2), N(3), boxAt(c, c->x, c->y)))
            return Value((double)c->id);
    return Value(kNoone);
}
GMFUNC(distance_to_point) {
    (void)other;
    if (!self) return Value(0.0);
    Box b = boxAt(self, self->x, self->y);
    double dx = std::max({b.l - N(0), 0.0, N(0) - b.r}), dy = std::max({b.t - N(1), 0.0, N(1) - b.b});
    return Value(std::hypot(dx, dy));
}
GMFUNC(distance_to_object) {
    if (!self) return Value(0.0);
    Box a = boxAt(self, self->x, self->y);
    double best = 1e9;
    for (Inst* c : gm::with_targets(self, other, A(0))) {
        if (c == self || !hasMask(c)) continue;
        Box b = boxAt(c, c->x, c->y);
        double dx = std::max({b.l - a.r, 0.0, a.l - b.r}), dy = std::max({b.t - a.b, 0.0, a.t - b.b});
        best = std::min(best, std::hypot(dx, dy));
    }
    return Value(best);
}
GMFUNC(move_contact_solid) {
    (void)other;
    if (!self) return Value();
    double dir = N(0) * M_PI / 180.0, maxd = N(1) <= 0 ? 1000 : N(1);
    double dx = std::cos(dir), dy = -std::sin(dir);
    if (solidAt(self, self->x, self->y)) return Value();
    for (double d = 0; d < maxd; d += 1) {
        if (solidAt(self, self->x + dx, self->y + dy)) break;
        self->x += dx; self->y += dy;
    }
    return Value();
}
GMFUNC(move_outside_solid) {
    (void)other;
    if (!self) return Value();
    double dir = N(0) * M_PI / 180.0, maxd = N(1) <= 0 ? 1000 : N(1);
    double dx = std::cos(dir), dy = -std::sin(dir);
    for (double d = 0; d < maxd && solidAt(self, self->x, self->y); d += 1) { self->x += dx; self->y += dy; }
    return Value();
}
GMFUNC(move_towards_point) {
    (void)other;
    if (!self) return Value();
    double dir = std::atan2(-(N(1) - self->y), N(0) - self->x) * 180.0 / M_PI;
    gm::setv(self, V_direction, Value(dir < 0 ? dir + 360.0 : dir));
    gm::setv(self, V_speed, A(2));
    return Value();
}
GMFUNC(motion_set) { (void)other; gm::setv(self, V_direction, A(0)); gm::setv(self, V_speed, A(1)); return Value(); }
GMFUNC(motion_add) {
    (void)other;
    if (!self) return Value();
    double r = N(0) * M_PI / 180.0;
    gm::setv(self, V_hspeed, Value(self->hspeed + N(1) * std::cos(r)));
    gm::setv(self, V_vspeed, Value(self->vspeed - N(1) * std::sin(r)));
    return Value();
}

// ---------------------------------------------------------------- events & scripts
GMFUNC(event_inherited) { (void)args; gm::performInherited(self, other); return Value(); }
GMFUNC(event_perform) { (void)other; gm::performEvent(self, self, A(0).inum(), A(1).inum()); return Value(); }
GMFUNC(event_user) { (void)other; gm::performEvent(self, self, gm::EvOther, 10 + A(0).inum()); return Value(); }
GMFUNC(script_execute) {
    int s = A(0).inum();
    if (s < 0 || s >= kScriptCount) return Value();
    Value a[16];
    int n = std::min((int)args.size() - 1, 16);
    for (int i = 0; i < n; ++i) a[i] = A(i + 1);
    switch (n) {  // initializer_list needs a fixed count
        case 0: return gm_scripts[s](self, other, {});
        case 1: return gm_scripts[s](self, other, {a[0]});
        case 2: return gm_scripts[s](self, other, {a[0], a[1]});
        case 3: return gm_scripts[s](self, other, {a[0], a[1], a[2]});
        case 4: return gm_scripts[s](self, other, {a[0], a[1], a[2], a[3]});
        default: return gm_scripts[s](self, other, {a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]});
    }
}

// ---------------------------------------------------------------- rooms
GMFUNC(room_goto) { (void)self; (void)other; gm::roomGoto(A(0).inum()); return Value(); }
GMFUNC(room_goto_next) { (void)self; (void)other; (void)args; gm::roomGoto(std::min(gm::currentRoom() + 1, kRoomCount - 1)); return Value(); }
GMFUNC(room_goto_previous) { (void)self; (void)other; (void)args; gm::roomGoto(std::max(gm::currentRoom() - 1, 0)); return Value(); }
GMFUNC(room_restart) { (void)self; (void)other; (void)args; gm::roomRestart(); return Value(); }

// ---------------------------------------------------------------- input
GMFUNC(keyboard_check) {
    (void)self; (void)other;
    int k = A(0).inum();
    if (k == 1) { for (int c = 2; c < 256; ++c) if (gm::input.key[c]) return Value(1.0); return Value(0.0); }
    if (k == 0) { for (int c = 2; c < 256; ++c) if (gm::input.key[c]) return Value(0.0); return Value(1.0); }
    return Value(k > 1 && k < 256 && gm::input.key[k]);
}
GMFUNC(keyboard_check_direct) { return gm::f_keyboard_check(self, other, args); }
GMFUNC(keyboard_check_pressed) { (void)self; (void)other; int k = A(0).inum(); return Value(k > 1 && k < 256 && gm::input.key[k] && !gm::input.keyPrev[k]); }
GMFUNC(keyboard_check_released) { (void)self; (void)other; int k = A(0).inum(); return Value(k > 1 && k < 256 && !gm::input.key[k] && gm::input.keyPrev[k]); }
GMFUNC(keyboard_clear) { (void)self; (void)other; int k = A(0).inum(); if (k > 1 && k < 256) gm::input.keyPrev[k] = gm::input.key[k] = false; return Value(); }
static bool mb(int b, int kind) {  // kind 0 held, 1 pressed, 2 released; b = -1 any
    for (int i = 1; i <= 3; ++i) {
        if (b != -1 && b != i) continue;
        bool now = gm::input.mouse[i], was = gm::input.mousePrev[i];
        if (kind == 0 ? now : kind == 1 ? (now && !was) : (!now && was)) return true;
    }
    return false;
}
GMFUNC(mouse_check_button) { (void)self; (void)other; return Value(mb(A(0).inum(), 0)); }
GMFUNC(mouse_check_button_pressed) { (void)self; (void)other; return Value(mb(A(0).inum(), 1)); }
GMFUNC(mouse_check_button_released) { (void)self; (void)other; return Value(mb(A(0).inum(), 2)); }
GMFUNC(mouse_clear) {
    (void)self; (void)other;
    int b = A(0).inum();
    if (b >= 1 && b <= 3) gm::input.mouse[b] = gm::input.mousePrev[b] = false;
    return Value();
}
GMFUNC(io_clear) {
    (void)self; (void)other; (void)args;
    for (int k = 0; k < 256; ++k) gm::input.key[k] = gm::input.keyPrev[k] = false;
    for (int b = 0; b < 4; ++b) gm::input.mouse[b] = gm::input.mousePrev[b] = false;
    return Value();
}
GMFUNC(display_mouse_get_x) { (void)self; (void)other; (void)args; return Value(gm::input.displayMouseX); }
GMFUNC(display_mouse_get_y) { (void)self; (void)other; (void)args; return Value(gm::input.displayMouseY); }
GMFUNC(window_mouse_get_x) { (void)self; (void)other; (void)args; return Value(gm::input.displayMouseX); }
GMFUNC(window_mouse_get_y) { (void)self; (void)other; (void)args; return Value(gm::input.displayMouseY); }
GMFUNC(display_get_width) { (void)self; (void)other; (void)args; return Value((double)gm::input.displayW); }
GMFUNC(display_get_height) { (void)self; (void)other; (void)args; return Value((double)gm::input.displayH); }
GMFUNC(window_get_width) { (void)self; (void)other; (void)args; return Value((double)gm::input.displayW); }
GMFUNC(window_get_height) { (void)self; (void)other; (void)args; return Value((double)gm::input.displayH); }
