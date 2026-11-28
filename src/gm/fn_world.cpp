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

// ---- collision queries: the grid gives the nearby instances; lists of a few instances (one object
// type, an id) are scanned directly. Answers match the full scan, including which hit is "first".
constexpr size_t kGridMin = 24;  // object lists shorter than this are scanned directly
std::vector<Inst*> gNear;        // grid query results (queries don't nest)

bool matches(const Inst* c, int t) { return t == -3 || gm::objectIsA(c->object, t); }
bool gridFor(int t) {
    if (!gm::gridEnabled) return false;
    if (t == -3) return true;
    return t >= 0 && t < gm::kInstanceIdBase && gm::instancesOf(t).size() >= kGridMin;
}
void mismatch(const char* what, Inst* self, Inst* a, Inst* b) {
    ++gm::gridMismatches;
    if (gm::gridMismatchInfo.size() > 600) return;
    char m[160];
    snprintf(m, sizeof m, "%s by %s: grid %s, scan %s\n", what, self ? gm_objects[self->object].name : "-",
             a ? gm_objects[a->object].name : "none", b ? gm_objects[b->object].name : "none");
    gm::gridMismatchInfo += m;
}

Inst* firstMeetingScan(Inst* self, Inst* other, double x, double y, const Value& obj, const Box& a) {
    for (Inst* c : candidates(self, other, obj)) {
        if (c == self || !c->alive || !hasMask(c)) continue;
        ++gm::prof.boxTests;
        if (overlap(a, boxAt(c, c->x, c->y)) && gm::masksOverlap(self, x, y, c, c->x, c->y)) return c;
    }
    return nullptr;
}

Inst* firstMeeting(Inst* self, Inst* other, double x, double y, const Value& obj) {
    ++gm::prof.collisionQueries;
    if (!self || !hasMask(self)) return nullptr;
    Box a = boxAt(self, x, y);
    int t = obj.inum();
    if (!gridFor(t)) return firstMeetingScan(self, other, x, y, obj, a);
    gm::gridQuery(a.l, a.t, a.r, a.b, gNear);
    Inst* hit = nullptr;
    int hits = 0;
    for (Inst* c : gNear) {
        if (c == self || !hasMask(c) || !matches(c, t)) continue;
        ++gm::prof.boxTests;
        if (overlap(a, boxAt(c, c->x, c->y)) && gm::masksOverlap(self, x, y, c, c->x, c->y)) { hit = c; ++hits; }
    }
    // Several hits: the first one in the game's own instance order, as the full scan returns.
    if (hits > 1) hit = firstMeetingScan(self, other, x, y, obj, a);
    if (gm::gridCheck) {
        Inst* scan = firstMeetingScan(self, other, x, y, obj, a);
        if (scan != hit) mismatch("place_meeting", self, hit, scan);
    }
    return hit;
}

bool solidScan(Inst* self, double x, double y, const Box& a) {
    for (Inst* c : gm::allInstances()) {
        if (c == self || !c->solid || !c->alive || !hasMask(c)) continue;
        ++gm::prof.boxTests;
        if (overlap(a, boxAt(c, c->x, c->y)) && gm::masksOverlap(self, x, y, c, c->x, c->y)) return true;
    }
    return false;
}

bool solidAt(Inst* self, double x, double y) {
    ++gm::prof.collisionQueries;
    if (!self || !hasMask(self)) return false;
    Box a = boxAt(self, x, y);
    if (!gm::gridEnabled) return solidScan(self, x, y, a);
    gm::gridQuery(a.l, a.t, a.r, a.b, gNear);
    bool hit = false;
    for (Inst* c : gNear) {
        if (c == self || !c->solid || !hasMask(c)) continue;
        ++gm::prof.boxTests;
        if (overlap(a, boxAt(c, c->x, c->y)) && gm::masksOverlap(self, x, y, c, c->x, c->y)) { hit = true; break; }
    }
    if (gm::gridCheck && solidScan(self, x, y, a) != hit) mismatch("place_free", self, nullptr, nullptr);
    return hit;
}

bool pointIn(Inst* c, double px, double py) {
    if (!hasMask(c)) return false;
    Box b = boxAt(c, c->x, c->y);
    return px >= b.l && px < b.r && py >= b.t && py < b.b && gm::maskContains(c, px, py);
}

// First instance of `obj` (in the game's order) whose mask contains the point.
Inst* firstAtPointScan(Inst* self, Inst* other, const Value& obj, double px, double py, bool notme) {
    for (Inst* c : gm::with_targets(self, other, obj))
        if (c->alive && !(notme && c == self) && pointIn(c, px, py)) return c;
    return nullptr;
}
Inst* firstAtPoint(Inst* self, Inst* other, const Value& obj, double px, double py, bool notme) {
    int t = obj.inum();
    if (!gridFor(t)) return firstAtPointScan(self, other, obj, px, py, notme);
    gm::gridQuery(px, py, px + 1, py + 1, gNear);
    Inst* hit = nullptr;
    int hits = 0;
    for (Inst* c : gNear)
        if (!(notme && c == self) && matches(c, t) && pointIn(c, px, py)) { hit = c; ++hits; }
    if (hits > 1) hit = firstAtPointScan(self, other, obj, px, py, notme);
    if (gm::gridCheck) {
        Inst* scan = firstAtPointScan(self, other, obj, px, py, notme);
        if (scan != hit) mismatch("position", self, hit, scan);
    }
    return hit;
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
GMFUNC(position_meeting) { return Value(firstAtPoint(self, other, A(2), N(0), N(1), false) ? 1.0 : 0.0); }
GMFUNC(instance_position) {
    Inst* c = firstAtPoint(self, other, A(2), N(0), N(1), false);
    return Value(c ? (double)c->id : kNoone);
}
GMFUNC(collision_point) {
    Inst* c = firstAtPoint(self, other, A(2), N(0), N(1), gm::truthy(A(4)));
    return Value(c ? (double)c->id : kNoone);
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
        gm::gridMarkDirty(self);
    }
    return Value();
}
// GM's simple (non-precise) bounce: if the next step would hit something, reverse the blocked
// components of the motion; a corner (only the diagonal step blocked) reverses both. Called from
// collision events after the runtime has moved the instance back to its previous position.
static void bounce(Inst* self, bool solidOnly) {
    if (!self) return;
    double h = self->hspeed, v = self->vspeed;
    auto hit = [&](double x, double y) {
        return solidOnly ? solidAt(self, x, y) : firstMeeting(self, nullptr, x, y, Value(-3.0)) != nullptr;
    };
    if (!hit(self->x + h, self->y + v)) return;
    bool hb = hit(self->x + h, self->y), vb = hit(self->x, self->y + v);
    if (hb) h = -h;
    if (vb) v = -v;
    if (!hb && !vb) { h = -h; v = -v; }
    gm::setv(self, V_hspeed, Value(h));
    gm::setv(self, V_vspeed, Value(v));
}
GMFUNC(move_bounce_solid) { (void)other; (void)args; bounce(self, true); return Value(); }
GMFUNC(move_bounce_all) { (void)other; (void)args; bounce(self, false); return Value(); }
GMFUNC(move_outside_solid) {
    (void)other;
    if (!self) return Value();
    double dir = N(0) * M_PI / 180.0, maxd = N(1) <= 0 ? 1000 : N(1);
    double dx = std::cos(dir), dy = -std::sin(dir);
    for (double d = 0; d < maxd && solidAt(self, self->x, self->y); d += 1) { self->x += dx; self->y += dy; gm::gridMarkDirty(self); }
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
