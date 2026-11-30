#include "gm/runtime.h"

#include <3ds.h>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>

#include "gm_ids.h"

namespace gm {

// ------------------------------------------------------------------ state
static Inst gGlobal;
Inst* G = &gGlobal;
Profile prof;
InputState input;
View views[8];
int viewCurrent = 0;
bool godMode = false;
int godCorpseObj = -1, godPlayerObj = -1;
static unsigned long gGodBlockedFrame = ~0ul;
bool viewsEnabled = false;

namespace {

struct World {
    RoomLoader loader = nullptr;
    int objectCount = 0;
    std::vector<std::unique_ptr<Inst>> pool;      // owns every instance (freed in finishFrame)
    std::vector<Inst*> all;                       // live instances, creation order
    std::vector<std::vector<Inst*>> byObject;     // object -> instances of it and its descendants
    std::unordered_map<int, Inst*> byId;
    std::vector<Inst*> inactive;                  // deactivated: alive but out of every list
    int nextId = kInstanceIdBase;
    int room = -1, pendingRoom = -1;
    int roomWidth = 640, roomHeight = 480, roomSpeed = 60;
    uint32_t roomColour = 0;
    bool destroyedThisFrame = false;
    int eventsRun = 0, loopAborts = 0;
    std::set<std::string> missing;
    unsigned rng = 0x12345678u;
    uint64_t startMs = 0;
    uint32_t frame = 0;  // logic frames since boot
    // Persistent rooms: room_persistent per room (from the room data, changed by code), and the
    // instances/views kept while a persistent room is left (GM restores them on return).
    std::unordered_map<int, bool> roomPersistent;
    struct Stash {
        std::vector<Inst*> active, inactive;
        View views[8];
        bool viewsEnabled = false;
        int width = 0, height = 0, speed = 60;
        uint32_t colour = 0;
    };
    std::unordered_map<int, Stash> stashes;
} W;

struct Ctx { int owner, type, number; };
std::vector<Ctx> ctxStack;
std::vector<std::jmp_buf*> guardStack;
long loopCount = 0;
constexpr long kLoopLimit = 2000000;

const std::vector<Inst*> kEmpty;

void deg2vec(double speed, double dir, double& hs, double& vs) {
    double r = dir * M_PI / 180.0;
    hs = speed * std::cos(r);
    vs = -speed * std::sin(r);
}

void syncFromHV(Inst* i) {
    i->speed = std::sqrt(i->hspeed * i->hspeed + i->vspeed * i->vspeed);
    if (i->speed > 0) i->direction = std::fmod(std::atan2(-i->vspeed, i->hspeed) * 180.0 / M_PI + 360.0, 360.0);
}
void syncFromSD(Inst* i) { deg2vec(i->speed, i->direction, i->hspeed, i->vspeed); }

const EventEntry* findOwn(int object, int type, int number) {
    for (const EventEntry* e = gm_objects[object].events; e->fn; ++e)
        if (e->type == type && e->number == number) return e;
    return nullptr;
}

// Runs an event function with a context entry and a runaway-loop guard.
void runEvent(EventFn fn, int owner, int type, int number, Inst* self, Inst* other) {
    uint64_t pt0 = prof.enabled ? svcGetSystemTick() : 0;
    std::jmp_buf jb;
    ctxStack.push_back({owner, type, number});
    guardStack.push_back(&jb);
    long savedLoop = loopCount;
    loopCount = 0;
    if (setjmp(jb) == 0) {
        fn(self, other);
    } else {
        ++W.loopAborts;
        char msg[96];
        snprintf(msg, sizeof msg, "loop guard: %s event %d/%d", gm_objects[owner].name, type, number);
        missing(msg);
    }
    loopCount = savedLoop;
    guardStack.pop_back();
    ctxStack.pop_back();
    ++W.eventsRun;
    if (prof.enabled && owner >= 0 && owner < (int)prof.objTicks.size()) {
        uint64_t dt = svcGetSystemTick() - pt0;
        prof.objTicks[owner] += dt;
        ++prof.objCalls[owner];
        prof.typeTicks[(type >= 0 && type < EvTypeCount) ? type : EvTypeCount] += dt;
    }
}

Inst* createRaw(double x, double y, int object) {
    auto up = std::make_unique<Inst>();
    Inst* i = up.get();
    W.pool.push_back(std::move(up));
    i->id = W.nextId++;
    i->object = object;
    i->x = i->xprevious = i->xstart = x;
    i->y = i->yprevious = i->ystart = y;
    W.all.push_back(i);
    W.byId[i->id] = i;
    for (int o = object; o >= 0; o = gm_objects[o].parent) W.byObject[o].push_back(i);
    gridMarkDirty(i);
    return i;
}

void removeFromLists(Inst* i) {
    auto erase = [i](std::vector<Inst*>& v) { v.erase(std::remove(v.begin(), v.end(), i), v.end()); };
    erase(W.all);
    for (int o = i->object; o >= 0; o = gm_objects[o].parent) erase(W.byObject[o]);
    W.byId.erase(i->id);
}

// Object defaults (sprite, depth, visible, solid, persistent, mask) come from the object table
// supplied by main through this hook (assets::ObjectTable).
struct ObjDefaults { int sprite, mask; double depth; bool visible, solid, persistent; };
std::vector<ObjDefaults> gDefaults;

} // namespace

// ------------------------------------------------------------------ instance vars
Value* Inst::find(uint16_t vid) {
    auto it = std::lower_bound(vars.begin(), vars.end(), vid,
                               [](const std::pair<uint16_t, Value>& p, uint16_t v) { return p.first < v; });
    return (it != vars.end() && it->first == vid) ? &it->second : nullptr;
}
Value& Inst::slot(uint16_t vid) {
    auto it = std::lower_bound(vars.begin(), vars.end(), vid,
                               [](const std::pair<uint16_t, Value>& p, uint16_t v) { return p.first < v; });
    if (it != vars.end() && it->first == vid) return it->second;
    return vars.insert(it, {vid, Value()})->second;
}

static double numberOfFrames(int spr) {
    SpriteInfo si;
    return spriteInfo(spr, si) ? si.frames : 0;
}

static Value getGlobalBuiltin(int vid, int idx) {
    const View& v = views[std::clamp(idx, 0, 7)];
    switch (vid) {
        case V_room: return Value((double)W.room);
        case V_room_width: return Value((double)W.roomWidth);
        case V_room_height: return Value((double)W.roomHeight);
        case V_room_speed: return Value((double)W.roomSpeed);
        case V_room_persistent: return Value(W.roomPersistent[W.room]);
        case V_view_enabled: return Value(viewsEnabled);
        case V_view_current: return Value((double)viewCurrent);
        case V_view_visible: return Value(v.visible);
        case V_view_xview: return Value(v.x);
        case V_view_yview: return Value(v.y);
        case V_view_wview: return Value(v.w);
        case V_view_hview: return Value(v.h);
        case V_view_angle: return Value(v.angle);
        case V_view_xport: return Value(v.xport);
        case V_view_yport: return Value(v.yport);
        case V_view_wport: return Value(v.wport);
        case V_view_hport: return Value(v.hport);
        case V_view_object: return Value((double)v.object);
        case V_view_hborder: return Value(v.hborder);
        case V_view_vborder: return Value(v.vborder);
        case V_mouse_x: {
            const View& v0 = views[0];
            return Value(v0.x + input.displayMouseX / input.displayW * v0.w);
        }
        case V_mouse_y: {
            const View& v0 = views[0];
            return Value(v0.y + input.displayMouseY / input.displayH * v0.h);
        }
        case V_fps: case V_fps_real: return Value(60.0);
        case V_instance_count: return Value((double)W.all.size());
        case V_working_directory: case V_program_directory: case V_temp_directory:
            return Value("sdmc:/3ds/hm3ds/data");
        case V_current_time: return Value((double)(osGetTime() - W.startMs));
        default: break;
    }
    Value* p = G->find((uint16_t)vid);
    if (!p) return Value();
    return idx == 0 && !p->isArr() ? *p : aget(*p, Value((double)idx), Value::undef());
}

static bool setGlobalBuiltin(int vid, int idx, const Value& val) {
    View& v = views[std::clamp(idx, 0, 7)];
    double d = val.num();
    switch (vid) {
        case V_room: roomGoto(val.inum()); return true;
        case V_view_enabled: viewsEnabled = truthy(val); return true;
        case V_view_visible: v.visible = truthy(val); return true;
        case V_view_xview: v.x = d; return true;
        case V_view_yview: v.y = d; return true;
        case V_view_wview: v.w = d; return true;
        case V_view_hview: v.h = d; return true;
        case V_view_angle: v.angle = d; return true;
        case V_view_xport: v.xport = d; return true;
        case V_view_yport: v.yport = d; return true;
        case V_view_wport: v.wport = d; return true;
        case V_view_hport: v.hport = d; return true;
        case V_view_object: v.object = val.inum(); return true;
        case V_view_hborder: v.hborder = d; return true;
        case V_view_vborder: v.vborder = d; return true;
        case V_room_speed: W.roomSpeed = val.inum(); return true;
        case V_room_persistent: W.roomPersistent[W.room] = truthy(val); return true;
        default: return false;
    }
}

Value getv(Inst* i, int vid) {
    ++prof.getv;
    if (!i) {
        char m[96];
        snprintf(m, sizeof m, "read from noone: %s (in %s)", vid < kVarCount ? gm_var_names[vid] : "?",
                 ctxStack.empty() ? "-" : gm_objects[ctxStack.back().owner].name);
        missing(m);
        return Value();
    }
    if (i == G) return getGlobalBuiltin(vid, 0);
    if (vid >= kBuiltinVarCount) {
        Value* p = i->find((uint16_t)vid);
        return p ? *p : Value();
    }
    switch (vid) {
        case V_x: return Value(i->x);
        case V_y: return Value(i->y);
        case V_xprevious: return Value(i->xprevious);
        case V_yprevious: return Value(i->yprevious);
        case V_xstart: return Value(i->xstart);
        case V_ystart: return Value(i->ystart);
        case V_hspeed: return Value(i->hspeed);
        case V_vspeed: return Value(i->vspeed);
        case V_speed: return Value(i->speed);
        case V_direction: return Value(i->direction);
        case V_friction: return Value(i->friction);
        case V_gravity: return Value(i->gravity);
        case V_gravity_direction: return Value(i->gravity_direction);
        case V_sprite_index: return Value((double)i->sprite_index);
        case V_image_index: return Value(i->image_index);
        case V_image_speed: return Value(i->image_speed);
        case V_image_xscale: return Value(i->image_xscale);
        case V_image_yscale: return Value(i->image_yscale);
        case V_image_angle: return Value(i->image_angle);
        case V_image_alpha: return Value(i->image_alpha);
        case V_image_blend: return Value(i->image_blend);
        case V_image_number: return Value(numberOfFrames(i->sprite_index));
        case V_mask_index: return Value((double)i->mask_index);
        case V_depth: return Value(i->depth);
        case V_visible: return Value(i->visible);
        case V_solid: return Value(i->solid);
        case V_persistent: return Value(i->persistent);
        case V_object_index: return Value((double)i->object);
        case V_id: return Value((double)i->id);
        case V_alarm: return Value(i->alarm[0]);
        case V_path_index: return Value(i->path_index);
        case V_path_position: return Value(i->path_position);
        case V_path_speed: return Value(i->path_speed);
        case V_sprite_width: case V_sprite_height: case V_sprite_xoffset: case V_sprite_yoffset: {
            SpriteInfo si;
            if (!spriteInfo(i->sprite_index, si)) return Value(0.0);
            if (vid == V_sprite_width) return Value(si.w * i->image_xscale);
            if (vid == V_sprite_height) return Value(si.h * i->image_yscale);
            if (vid == V_sprite_xoffset) return Value(si.xorig * i->image_xscale);
            return Value(si.yorig * i->image_yscale);
        }
        case V_bbox_left: case V_bbox_right: case V_bbox_top: case V_bbox_bottom: {
            double l, t, r, b;
            instanceBBox(i, i->x, i->y, l, t, r, b);
            return Value(vid == V_bbox_left ? l : vid == V_bbox_right ? r - 1 : vid == V_bbox_top ? t : b - 1);
        }
        default: {
            Value* p = i->find((uint16_t)vid);  // timeline_* etc. kept as plain vars
            return p ? *p : Value();
        }
    }
}

void setv(Inst* i, int vid, const Value& v) {
    ++prof.setv;
    if (!i) {
        char m[96];
        snprintf(m, sizeof m, "write to noone: %s (in %s)", vid < kVarCount ? gm_var_names[vid] : "?",
                 ctxStack.empty() ? "-" : gm_objects[ctxStack.back().owner].name);
        missing(m);
        return;
    }
    if (i == G) {
        if (vid < kBuiltinVarCount && setGlobalBuiltin(vid, 0, v)) return;
        G->slot((uint16_t)vid) = v;
        return;
    }
    if (vid >= kBuiltinVarCount) { i->slot((uint16_t)vid) = v; return; }
    double d = v.num();
    switch (vid) {
        case V_x: i->x = d; gridMarkDirty(i); return;
        case V_y: i->y = d; gridMarkDirty(i); return;
        case V_xprevious: i->xprevious = d; return;
        case V_yprevious: i->yprevious = d; return;
        case V_xstart: i->xstart = d; return;
        case V_ystart: i->ystart = d; return;
        case V_hspeed: i->hspeed = d; syncFromHV(i); return;
        case V_vspeed: i->vspeed = d; syncFromHV(i); return;
        case V_speed: i->speed = d; syncFromSD(i); return;
        case V_direction: i->direction = std::fmod(std::fmod(d, 360.0) + 360.0, 360.0); syncFromSD(i); return;
        case V_friction: i->friction = d; return;
        case V_gravity: i->gravity = d; return;
        case V_gravity_direction: i->gravity_direction = d; return;
        case V_sprite_index: i->sprite_index = v.inum(); gridMarkDirty(i); return;
        case V_image_index: i->image_index = d; return;
        case V_image_speed: i->image_speed = d; return;
        case V_image_xscale: i->image_xscale = d; gridMarkDirty(i); return;
        case V_image_yscale: i->image_yscale = d; gridMarkDirty(i); return;
        case V_image_angle: i->image_angle = d; gridMarkDirty(i); return;
        case V_image_alpha: i->image_alpha = d; return;
        case V_image_blend: i->image_blend = d; return;
        case V_mask_index: i->mask_index = v.inum(); gridMarkDirty(i); return;
        case V_depth: i->depth = d; return;
        case V_visible: i->visible = truthy(v); return;
        case V_solid: i->solid = truthy(v); return;
        case V_persistent: i->persistent = truthy(v); return;
        case V_alarm: i->alarm[0] = d; return;
        case V_path_index: i->path_index = d; return;
        case V_path_position: i->path_position = d; return;
        case V_path_speed: i->path_speed = d; return;
        case V_object_index: case V_id: case V_image_number: case V_sprite_width: case V_sprite_height:
        case V_sprite_xoffset: case V_sprite_yoffset: case V_bbox_left: case V_bbox_right:
        case V_bbox_top: case V_bbox_bottom:
            return;  // read-only in GM
        default: i->slot((uint16_t)vid) = v; return;
    }
}

Value getvi(Inst* i, int vid, const Value& a, const Value& b) {
    if (!i) return Value();
    if (i == G && vid < kBuiltinVarCount) return getGlobalBuiltin(vid, a.inum());
    if (vid == V_alarm && i != G) { int k = a.inum(); return Value(k >= 0 && k < 12 ? i->alarm[k] : -1.0); }
    Value* p = i->find((uint16_t)vid);
    return p ? aget(*p, a, b) : Value();
}

void setvi(Inst* i, int vid, const Value& a, const Value& b, const Value& v) {
    if (!i) return;
    if (i == G && vid < kBuiltinVarCount && setGlobalBuiltin(vid, a.inum(), v)) return;
    if (vid == V_alarm && i != G) { int k = a.inum(); if (k >= 0 && k < 12) i->alarm[k] = v.num(); return; }
    aset(i->slot((uint16_t)vid), a, b, v);
}

// target: -1 self, -2 other, -3 all, -4 noone, -5 global, id >= 100001, else object index
static Inst* resolveOne(Inst* self, Inst* other, const Value& target) {
    int t = target.inum();
    if (t == -1) return self;
    if (t == -2) return other;
    if (t == -5) return G;
    if (t >= kInstanceIdBase) return instanceById(t);
    if (t == -3) return W.all.empty() ? nullptr : W.all.front();
    if (t >= 0 && t < W.objectCount) { const auto& v = instancesOf(t); return v.empty() ? nullptr : v.front(); }
    return nullptr;
}

Value field_get(Inst* self, Inst* other, const Value& target, int vid) { return getv(resolveOne(self, other, target), vid); }
Value field_geti(Inst* self, Inst* other, const Value& target, int vid, const Value& i, const Value& j) {
    return getvi(resolveOne(self, other, target), vid, i, j);
}
void field_set(Inst* self, Inst* other, const Value& target, int vid, const Value& v) {
    int t = target.inum();
    if (t == -3 || (t >= 0 && t < W.objectCount)) {  // writes go to every matching instance
        for (Inst* i : with_targets(self, other, target)) setv(i, vid, v);
        return;
    }
    setv(resolveOne(self, other, target), vid, v);
}
void field_seti(Inst* self, Inst* other, const Value& target, int vid, const Value& i, const Value& j, const Value& v) {
    int t = target.inum();
    if (t == -3 || (t >= 0 && t < W.objectCount)) {
        for (Inst* in : with_targets(self, other, target)) setvi(in, vid, i, j, v);
        return;
    }
    setvi(resolveOne(self, other, target), vid, i, j, v);
}

namespace {
std::vector<std::vector<Inst*>*> gWithPool;
}
WithList::WithList() {
    if (gWithPool.empty()) { v_ = new std::vector<Inst*>(); v_->reserve(64); }
    else { v_ = gWithPool.back(); gWithPool.pop_back(); v_->clear(); }
}
WithList::~WithList() { if (v_) gWithPool.push_back(v_); }

WithList with_targets(Inst* self, Inst* other, const Value& target) {
    ++prof.withLists;
    WithList w;
    int t = target.inum();
    if (t == -1) { if (self) w.push(self); }
    else if (t == -2) { if (other) w.push(other); }
    else if (t == -3) w.assign(W.all);
    else if (t >= kInstanceIdBase) { if (Inst* i = instanceById(t)) w.push(i); }
    else if (t >= 0 && t < W.objectCount) w.assign(instancesOf(t));
    return w;
}

// ------------------------------------------------------------------ diagnostics
void missing(const char* what) { W.missing.insert(what); }

void loop_guard() {
    if (++loopCount > kLoopLimit && !guardStack.empty()) std::longjmp(*guardStack.back(), 1);
}

Stats stats() { return {(int)W.all.size(), W.eventsRun, (int)W.missing.size(), W.loopAborts}; }

void dumpVars(Inst* i, FILE* f) {
    if (!i || !f) return;
    fprintf(f, "  %s id %d x %.1f y %.1f depth %.0f spr %d img %.2f speed %.2f dir %.1f path %d alarms",
            i->object >= 0 ? gm_objects[i->object].name : "global", i->id, i->x, i->y, i->depth, i->sprite_index,
            i->image_index, i->speed, i->direction, (int)i->path_index);
    for (double a : i->alarm) fprintf(f, " %.0f", a);
    fputc('\n', f);
    for (const auto& kv : i->vars) {
        std::string v = kv.second.isArr() ? "<array>" : kv.second.toString();
        if (v.size() > 40) v = v.substr(0, 40) + "...";
        fprintf(f, "    %s = %s\n", kv.first < kVarCount ? gm_var_names[kv.first] : "?", v.c_str());
    }
}

void profileReset() {
    bool en = prof.enabled;
    prof = Profile{};
    prof.enabled = en;
    prof.objTicks.assign(W.objectCount, 0);
    prof.objCalls.assign(W.objectCount, 0);
}

void profileWrite(const char* path, double logicMsAvg, double drawMsAvg) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    double frames = prof.frames ? prof.frames : 1;
    auto ms = [&](uint64_t t) { return t * 1000.0 / SYSCLOCK_ARM11 / frames; };
    fprintf(f, "HM3DS runtime profile: %u frames, %d instances, timing %s\n", prof.frames, (int)W.all.size(),
            prof.enabled ? "on" : "off");
    fprintf(f, "frame averages: logic %.3f ms, draw %.3f ms\n\n", logicMsAvg, drawMsAvg);
    static const char* phn[PhCount] = {"begin step", "alarms", "keyboard/mouse", "step", "motion", "collision",
                                       "end step", "animation"};
    fprintf(f, "phase (ms/frame, inclusive)\n");
    for (int p = 0; p < PhCount; ++p) fprintf(f, "  %-16s %7.3f\n", phn[p], ms(prof.phase[p]));
    static const char* tn[EvTypeCount + 1] = {"create", "destroy", "alarm", "step", "collision", "keyboard",
                                              "mouse", "other", "draw", "keypress", "keyrelease", "room code"};
    fprintf(f, "\nevent type (ms/frame, inclusive)\n");
    for (int t = 0; t <= EvTypeCount; ++t)
        if (prof.typeTicks[t]) fprintf(f, "  %-12s %7.3f\n", tn[t], ms(prof.typeTicks[t]));
    std::vector<int> order;
    for (int o = 0; o < (int)prof.objTicks.size(); ++o) if (prof.objTicks[o]) order.push_back(o);
    std::sort(order.begin(), order.end(), [](int a, int b) { return prof.objTicks[a] > prof.objTicks[b]; });
    fprintf(f, "\ntop objects (ms/frame inclusive, events/frame)\n");
    for (size_t k = 0; k < order.size() && k < 20; ++k)
        fprintf(f, "  %-28s %7.3f  %6.1f\n", gm_objects[order[k]].name, ms(prof.objTicks[order[k]]),
                prof.objCalls[order[k]] / frames);
    fprintf(f, "\ncounters per frame\n  getv %.0f  setv %.0f  with lists %.1f (items %.0f)\n"
               "  collision queries %.0f  box tests %.0f\n",
            prof.getv / frames, prof.setv / frames, prof.withLists / frames, prof.withItems / frames,
            prof.collisionQueries / frames, prof.boxTests / frames);
    fclose(f);
}

void writeMissingLog(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "missing builtins/actions reached at runtime: %d\n", (int)W.missing.size());
    for (const auto& m : W.missing) fprintf(f, "%s\n", m.c_str());
    fclose(f);
}

double randomReal(double n) {
    W.rng ^= W.rng << 13; W.rng ^= W.rng >> 17; W.rng ^= W.rng << 5;
    return (W.rng / 4294967296.0) * n;
}

// ------------------------------------------------------------------ instances & events
const std::vector<Inst*>& instancesOf(int object) {
    return (object >= 0 && object < W.objectCount) ? W.byObject[object] : kEmpty;
}
const std::vector<Inst*>& allInstances() { return W.all; }

bool objectIsA(int object, int ancestor) {
    for (int o = object; o >= 0; o = gm_objects[o].parent)
        if (o == ancestor) return true;
    return false;
}

Inst* instanceById(int id) {
    auto it = W.byId.find(id);
    return it == W.byId.end() || !it->second->alive ? nullptr : it->second;
}

// ---- resolved-event cache: per object, the most-derived handler for common events ----
namespace {
struct Resolved { EventFn fn = nullptr; int owner = -1; };
// slot layout: create, destroy, alarm 0-11, step 0-2, other 0-25, draw, pre-draw
constexpr int kSlots = 1 + 1 + 12 + 3 + 26 + 4;
int slotOf(int type, int number) {
    switch (type) {
        case EvCreate: return number == 0 ? 0 : -1;
        case EvDestroy: return number == 0 ? 1 : -1;
        case EvAlarm: return number >= 0 && number < 12 ? 2 + number : -1;
        case EvStep: return number >= 0 && number < 3 ? 14 + number : -1;
        case EvOther: return number >= 0 && number < 26 ? 17 + number : -1;
        case EvDraw: return number == 0 ? 43 : number == 76 ? 44 : number == 64 ? 45 : number == 75 ? 46 : -1;
        default: return -1;
    }
}
std::vector<Resolved> gResolved;                 // objectCount * kSlots
struct InputEv { int type, number, owner; EventFn fn; };
std::vector<std::vector<InputEv>> gInputEvents;  // per object: keyboard/mouse events (most-derived)

void buildEventCache() {
    gResolved.assign((size_t)W.objectCount * kSlots, Resolved{});
    gInputEvents.assign(W.objectCount, {});
    for (int obj = 0; obj < W.objectCount; ++obj) {
        for (int o = obj; o >= 0; o = gm_objects[o].parent) {
            for (const EventEntry* e = gm_objects[o].events; e->fn; ++e) {
                int s = slotOf(e->type, e->number);
                if (s >= 0) {
                    Resolved& r = gResolved[(size_t)obj * kSlots + s];
                    if (!r.fn) r = {e->fn, o};  // nearest definition wins
                } else if (e->type == EvKeyboard || e->type == EvKeyPress || e->type == EvKeyRelease ||
                           e->type == EvMouse) {
                    auto& v = gInputEvents[obj];
                    bool seen = false;
                    for (const InputEv& x : v) seen |= x.type == e->type && x.number == e->number;
                    if (!seen) v.push_back({e->type, e->number, o, e->fn});
                }
            }
        }
    }
}
} // namespace

DrawCull drawCull;

int drawEventOwner(Inst* i) {
    if (gResolved.empty()) return -1;
    const Resolved& r = gResolved[(size_t)i->object * kSlots + 43];
    return r.fn ? r.owner : -1;
}

// GM "pre-draw" (ev_draw, 76): before the draw events, for visible instances. The game's gore system
// stamps settled blood, bodies and debris into its surfaces here.
Gui gui;

// GM's Draw GUI (64) then Draw GUI End (75), after the normal draw, in screen space (main sets the
// projection). Full-screen effects live here: scanlines, the dizzy and hospital scene effects.
void runGuiEvents(const std::vector<Inst*>& order) {
    if (gResolved.empty()) return;
    gui.active = true;
    for (int slot : {45, 46}) {
        int number = slot == 45 ? 64 : 75;
        for (Inst* i : order)
            if (i->alive && i->visible && gResolved[(size_t)i->object * kSlots + slot].fn)
                performEvent(i, i, EvDraw, number);
    }
    gui.active = false;
}

bool hasGuiEvents(const std::vector<Inst*>& order) {
    if (gResolved.empty()) return false;
    for (Inst* i : order)
        if (i->alive && i->visible &&
            (gResolved[(size_t)i->object * kSlots + 45].fn || gResolved[(size_t)i->object * kSlots + 46].fn))
            return true;
    return false;
}

void runPreDrawEvents(const std::vector<Inst*>& order) {
    if (gResolved.empty()) return;
    for (Inst* i : order)
        if (i->alive && i->visible && gResolved[(size_t)i->object * kSlots + 44].fn) performEvent(i, i, EvDraw, 76);
}

bool performEvent(Inst* self, Inst* other, int type, int number) {
    int s = slotOf(type, number);
    if (s >= 0 && !gResolved.empty()) {
        const Resolved& r = gResolved[(size_t)self->object * kSlots + s];
        if (!r.fn) return false;
        runEvent(r.fn, r.owner, type, number, self, other);
        return true;
    }
    for (int o = self->object; o >= 0; o = gm_objects[o].parent) {
        if (const EventEntry* e = findOwn(o, type, number)) {
            runEvent(e->fn, o, type, number, self, other);
            return true;
        }
    }
    return false;
}

bool performInherited(Inst* self, Inst* other) {
    if (ctxStack.empty()) return false;
    Ctx c = ctxStack.back();
    for (int o = gm_objects[c.owner].parent; o >= 0; o = gm_objects[o].parent) {
        if (const EventEntry* e = findOwn(o, c.type, c.number)) {
            runEvent(e->fn, o, c.type, c.number, self, other);
            return true;
        }
    }
    return false;
}

static void applyDefaults(Inst* i) {
    if (i->object < 0 || i->object >= (int)gDefaults.size()) return;
    const ObjDefaults& d = gDefaults[i->object];
    i->sprite_index = d.sprite;
    i->mask_index = d.mask;
    i->depth = d.depth;
    i->visible = d.visible;
    i->solid = d.solid;
    i->persistent = d.persistent;
}

Inst* instanceCreate(double x, double y, int object) {
    if (object < 0 || object >= W.objectCount) return nullptr;
    if (godMode && object == godCorpseObj) { gGodBlockedFrame = W.frame; return nullptr; }  // no death
    Inst* i = createRaw(x, y, object);
    applyDefaults(i);
    performEvent(i, i, EvCreate, 0);
    return i;
}

void instanceDestroy(Inst* i, bool runDestroyEvent) {
    if (!i || !i->alive) return;
    if (godMode && gGodBlockedFrame == W.frame && godPlayerObj >= 0 && objectIsA(i->object, godPlayerObj)) return;
    if (runDestroyEvent) performEvent(i, i, EvDestroy, 0);
    i->alive = false;
    removeFromLists(i);
    W.destroyedThisFrame = true;
}

void deactivate(const WithList& insts) {
    gridInvalidate();
    for (Inst* i : insts) {
        if (!i->alive) continue;
        removeFromLists(i);
        W.inactive.push_back(i);
    }
}

void activateObject(int object) {
    gridInvalidate();
    std::vector<Inst*> keep;
    for (Inst* i : W.inactive) {
        if (!i->alive) continue;
        if (object == -3 || objectIsA(i->object, object)) {
            W.all.push_back(i);
            W.byId[i->id] = i;
            for (int o = i->object; o >= 0; o = gm_objects[o].parent) W.byObject[o].push_back(i);
        } else {
            keep.push_back(i);
        }
    }
    W.inactive.swap(keep);
}

int currentRoom() { return W.room; }
void roomGoto(int room) { W.pendingRoom = room; }
void setRoomPersistent(int room, bool on) { W.roomPersistent[room] = on; }
static bool gRestartPending = false;
void gameRestart() { gRestartPending = true; }
int roomWidth() { return W.roomWidth; }
bool roomIsPersistent(int room) { auto it = W.roomPersistent.find(room); return it != W.roomPersistent.end() && it->second; }
int roomHeight() { return W.roomHeight; }
void roomRestart() { W.pendingRoom = W.room; }
int pendingRoom() { return W.pendingRoom; }

void setObjectDefaults(int object, int sprite, int mask, double depth, bool visible, bool solid, bool persistent) {
    if ((int)gDefaults.size() <= object) gDefaults.resize(object + 1);
    gDefaults[object] = {sprite, mask, depth, visible, solid, persistent};
}

void init(RoomLoader loader, int objectCount) {
    W.loader = loader;
    W.objectCount = objectCount;
    W.byObject.assign(objectCount, {});
    W.startMs = osGetTime();
    buildEventCache();
    G->isGlobal = true;
}

void bootCreate(int object) { instanceCreate(0, 0, object); }

void (*traceHook)(const char*) = nullptr;  // dev: room-switch trace (main sets it while tracing)
static void trace(const char* what, const char* name = nullptr) {
    if (!traceHook) return;
    char b[96];
    snprintf(b, sizeof b, "    room: %s %s", what, name ? name : "");
    traceHook(b);
}

void enterRoom(int room) {
    gridInvalidate();
    trace("enter", nullptr);
    RoomSetup rs;
    if (!W.loader || !W.loader(room, rs)) { missing("room load failed"); return; }
    if (!W.roomPersistent.count(room)) W.roomPersistent[room] = rs.persistent;
    // Room end for everyone. Leaving a persistent room keeps its non-persistent instances (and views)
    // aside, alive; otherwise they are dropped (no destroy event, as in GM).
    for (Inst* i : std::vector<Inst*>(W.all)) { trace("end", gm_objects[i->object].name); performEvent(i, i, EvOther, 5); }
    trace("room end events done");
    const int leaving = W.room;
    if (leaving >= 0 && leaving != room && W.roomPersistent[leaving]) {
        World::Stash& st = W.stashes[leaving];
        st = World::Stash{};
        for (Inst* i : std::vector<Inst*>(W.all))
            if (i->alive && !i->persistent) { removeFromLists(i); st.active.push_back(i); }
        for (Inst* i : W.inactive) if (i->alive && !i->persistent) st.inactive.push_back(i);
        W.inactive.erase(std::remove_if(W.inactive.begin(), W.inactive.end(), [](Inst* i) { return !i->persistent; }),
                         W.inactive.end());
        for (int v = 0; v < 8; ++v) st.views[v] = views[v];
        st.viewsEnabled = viewsEnabled;
        st.width = W.roomWidth; st.height = W.roomHeight; st.speed = W.roomSpeed; st.colour = W.roomColour;
    } else {
        if (leaving == room) W.stashes.erase(room);  // room_restart of a persistent room starts fresh
        for (Inst* i : std::vector<Inst*>(W.all)) if (!i->persistent) { i->alive = false; removeFromLists(i); }
        for (Inst* i : W.inactive) if (!i->persistent) i->alive = false;
        W.inactive.erase(std::remove_if(W.inactive.begin(), W.inactive.end(), [](Inst* i) { return !i->alive; }),
                         W.inactive.end());
    }
    auto stashed = W.stashes.find(room);
    if (stashed != W.stashes.end()) {  // returning to a persistent room: restore it as it was left
        World::Stash st = std::move(stashed->second);
        W.stashes.erase(stashed);
        W.room = room;
        W.pendingRoom = -1;
        W.roomWidth = st.width; W.roomHeight = st.height; W.roomSpeed = st.speed; W.roomColour = st.colour;
        viewsEnabled = st.viewsEnabled;
        for (int v = 0; v < 8; ++v) views[v] = st.views[v];
        for (Inst* i : st.active) {
            W.all.push_back(i);
            W.byId[i->id] = i;
            for (int o = i->object; o >= 0; o = gm_objects[o].parent) W.byObject[o].push_back(i);
        }
        for (Inst* i : st.inactive) W.inactive.push_back(i);
        trace("restored lists");
        for (Inst* i : std::vector<Inst*>(W.all))
            if (i->alive) { trace("start", gm_objects[i->object].name); performEvent(i, i, EvOther, 4); }
        trace("restore done");
        return;
    }
    W.room = room;
    W.pendingRoom = -1;
    W.roomWidth = rs.width;
    W.roomHeight = rs.height;
    W.roomSpeed = rs.speed;
    W.roomColour = rs.colour;
    viewsEnabled = rs.viewsEnabled;
    for (int v = 0; v < 8; ++v) {
        views[v] = View{};
        if (v < (int)rs.views.size()) {
            const auto& d = rs.views[v];
            View& w = views[v];
            w.visible = d.visible;
            w.object = d.follow;
            w.x = d.x; w.y = d.y; w.w = d.w; w.h = d.h;
            w.xport = d.xport; w.yport = d.yport; w.wport = d.wport; w.hport = d.hport;
            w.hborder = d.hborder; w.vborder = d.vborder; w.hspeed = d.hspeed; w.vspeed = d.vspeed;
        }
    }
    const RoomCode& rc = gm_room_code[room];
    // GM:Studio creates every placed instance first, then runs each one's Create event and creation
    // code in placement order, so code can see (and collide with) instances placed after it. E.g. the
    // transitioners in rmHouse3Downstairs stretch until they hit walls placed later in the room.
    std::vector<std::pair<Inst*, int>> created;  // instance, creation-code id
    for (const auto& d : rs.instances) {
        if (d.object < 0 || d.object >= W.objectCount) continue;
        Inst* i = createRaw(d.x, d.y, d.object);
        applyDefaults(i);
        i->image_xscale = d.xscale;
        i->image_yscale = d.yscale;
        i->image_angle = d.rotation;
        i->image_blend = d.colour & 0xFFFFFF;
        created.push_back({i, d.codeId});
    }
    for (auto& [i, codeId] : created) {
        if (!i->alive) continue;
        trace("create", gm_objects[i->object].name);
        performEvent(i, i, EvCreate, 0);
        if (i->alive && codeId >= 0 && codeId < rc.instanceCodeCount && rc.instanceCode[codeId])
            runEvent(rc.instanceCode[codeId], i->object, -1, codeId, i, i);
    }
    if (rc.creation) runEvent(rc.creation, 0, -1, -1, G, G);
    for (Inst* i : std::vector<Inst*>(W.all)) if (i->alive) performEvent(i, i, EvOther, 4);
}

static bool gAnyKey = false;  // computed once per frame in step()

static void keyAndMouseEvents(Inst* i) {
    // Precomputed, most-derived keyboard/mouse events of this object (buildEventCache).
    for (const auto& e : gInputEvents[i->object]) {
        if (!i->alive) return;
        int k = e.number;
        bool fire;
        if (e.type == EvKeyboard) fire = k == 1 ? gAnyKey : k == 0 ? !gAnyKey : (k > 1 && k < 256 && input.key[k]);
        else if (e.type == EvKeyPress) fire = k > 1 && k < 256 && input.key[k] && !input.keyPrev[k];
        else if (e.type == EvKeyRelease) fire = k > 1 && k < 256 && !input.key[k] && input.keyPrev[k];
        else if (k >= 50 && k <= 58) {
            int bt = (k - 50) % 3 + 1, kind = (k - 50) / 3;  // 0 held, 1 pressed, 2 released
            bool now = input.mouse[bt], was = input.mousePrev[bt];
            fire = kind == 0 ? now : kind == 1 ? (now && !was) : (!now && was);
        } else {
            fire = false;  // instance-local mouse events (cursor over the instance) not supported yet
        }
        if (fire) runEvent(e.fn, e.owner, e.type, e.number, i, i);
    }
}

// Times one frame phase into prof.phase[] when profiling is enabled.
struct PhaseTimer {
    int ph;
    uint64_t t0;
    explicit PhaseTimer(int p) : ph(p), t0(prof.enabled ? svcGetSystemTick() : 0) {}
    ~PhaseTimer() { if (prof.enabled) prof.phase[ph] += svcGetSystemTick() - t0; }
};

// ------------------------------------------------------------------ collision grid
bool gridEnabled = true, gridCheck = false;
int gridMismatches = 0;
std::string gridMismatchInfo;
namespace {
constexpr double kCell = 64.0;
struct Grid {
    int cols = 0, rows = 0;
    std::vector<std::vector<Inst*>> cells;
    std::vector<Inst*> dirty;
    uint32_t stamp = 0;
    bool rebuild = true;
} gGrid;

void cellRange(double l, double t, double r, double b, int& x0, int& y0, int& x1, int& y1) {
    auto cl = [](double v, int n) { return v < 0 ? 0 : v >= n ? n - 1 : (int)v; };
    x0 = cl(std::floor(l / kCell), gGrid.cols); x1 = cl(std::floor((r - 1e-6) / kCell), gGrid.cols);
    y0 = cl(std::floor(t / kCell), gGrid.rows); y1 = cl(std::floor((b - 1e-6) / kCell), gGrid.rows);
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
}

void gridFile(Inst* i) {
    i->gridDirty = false;
    i->gx0 = -1;
    if (!i->alive || (i->mask_index < 0 && i->sprite_index < 0)) return;
    double l, t, r, b;
    instanceBBox(i, i->x, i->y, l, t, r, b);
    if (!(l == l) || !(t == t) || !(r == r) || !(b == b)) return;  // NaN: unfiled (boxes can't overlap anyway)
    cellRange(l, t, r, b, i->gx0, i->gy0, i->gx1, i->gy1);
    for (int y = i->gy0; y <= i->gy1; ++y)
        for (int x = i->gx0; x <= i->gx1; ++x) gGrid.cells[(size_t)y * gGrid.cols + x].push_back(i);
}

void gridUnfile(Inst* i) {
    if (i->gx0 < 0) return;
    for (int y = i->gy0; y <= i->gy1; ++y)
        for (int x = i->gx0; x <= i->gx1; ++x) {
            std::vector<Inst*>& c = gGrid.cells[(size_t)y * gGrid.cols + x];
            for (size_t k = 0; k < c.size(); ++k)
                if (c[k] == i) { c[k] = c.back(); c.pop_back(); break; }
        }
    i->gx0 = -1;
}

void gridPrepare() {
    if (gGrid.rebuild) {
        gGrid.rebuild = false;
        gGrid.cols = std::max(1, (int)std::ceil(std::max(1, W.roomWidth) / kCell));
        gGrid.rows = std::max(1, (int)std::ceil(std::max(1, W.roomHeight) / kCell));
        gGrid.cells.resize((size_t)gGrid.cols * gGrid.rows);
        for (auto& c : gGrid.cells) c.clear();
        gGrid.dirty.clear();
        for (Inst* i : W.all) gridFile(i);
        return;
    }
    for (Inst* i : gGrid.dirty) {
        if (!i->gridDirty) continue;
        gridUnfile(i);
        gridFile(i);
    }
    gGrid.dirty.clear();
}
}  // namespace

void gridInvalidate() {
    gGrid.rebuild = true;
    gGrid.dirty.clear();  // may hold instances about to be freed
}

void gridMarkDirty(Inst* i) {
    if (gGrid.rebuild || i->gridDirty) return;
    i->gridDirty = true;
    gGrid.dirty.push_back(i);
}

void gridQuery(double l, double t, double r, double b, std::vector<Inst*>& out) {
    out.clear();
    gridPrepare();
    int x0, y0, x1, y1;
    cellRange(l, t, r, b, x0, y0, x1, y1);
    uint32_t st = ++gGrid.stamp;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            for (Inst* c : gGrid.cells[(size_t)y * gGrid.cols + x]) {
                if (c->gridStamp == st) continue;
                c->gridStamp = st;
                if (c->alive) out.push_back(c);
            }
}

void step() {
    // GM order: object by object in project resource order, instances in creation order within an
    // object. Creation order alone broke the camera once the player was re-created after a ground
    // kill: objEffector then saved the view before the player moved it, and restored it in Draw.
    gridInvalidate();  // refiled from scratch once per frame (also repairs anything a hook missed)
    std::vector<Inst*> snap(W.all);
    std::stable_sort(snap.begin(), snap.end(), [](const Inst* a, const Inst* b) {
        int ra = gm_event_rank[a->object], rb = gm_event_rank[b->object];
        return ra != rb ? ra < rb : a->id < b->id;
    });
    for (Inst* i : snap) { i->xprevious = i->x; i->yprevious = i->y; }
    {
        PhaseTimer pt(PhBeginStep);
        for (Inst* i : snap) if (i->alive) performEvent(i, i, EvStep, 1);
    }
    {
        PhaseTimer pt(PhAlarm);
        for (Inst* i : snap) {
            for (int a = 0; a < 12 && i->alive; ++a) {
                if (i->alarm[a] > 0) {
                    i->alarm[a] -= 1;
                    if (i->alarm[a] <= 0) { i->alarm[a] = -1; performEvent(i, i, EvAlarm, a); }
                }
            }
        }
    }
    {
        PhaseTimer pt(PhInput);
        gAnyKey = false;
        for (int c = 2; c < 256 && !gAnyKey; ++c) gAnyKey = input.key[c];
        for (Inst* i : snap) if (i->alive && !gInputEvents[i->object].empty()) keyAndMouseEvents(i);
    }
    {
        PhaseTimer pt(PhStep);
        for (Inst* i : snap) if (i->alive) performEvent(i, i, EvStep, 0);
    }
    {
        PhaseTimer pt(PhMotion);
        for (Inst* i : snap) {
            if (!i->alive) continue;
            if (i->path_index >= 0) { pathStep(i); continue; }  // path motion replaces speed motion
            if (i->friction != 0 && i->speed > 0) {
                i->speed = std::max(0.0, i->speed - i->friction);
                syncFromSD(i);
            }
            if (i->gravity != 0) {
                double gh, gv;
                deg2vec(i->gravity, i->gravity_direction, gh, gv);
                i->hspeed += gh; i->vspeed += gv;
                syncFromHV(i);
            }
            i->x += i->hspeed;
            i->y += i->vspeed;
            if (i->hspeed != 0 || i->vspeed != 0) gridMarkDirty(i);
        }
    }
    {
        PhaseTimer pt(PhCollision);
        for (Inst* a : snap) {
            if (!a->alive) continue;
            for (int o = a->object; o >= 0 && a->alive; o = gm_objects[o].parent) {
                for (const EventEntry* e = gm_objects[o].events; e->fn && a->alive; ++e) {
                    if (e->type != EvCollision) continue;
                    double al, at, ar, ab;
                    instanceBBox(a, a->x, a->y, al, at, ar, ab);
                    const std::vector<Inst*>& cands = instancesOf(e->number);
                    for (size_t ci = 0, cn = cands.size(); ci < cn && ci < cands.size(); ++ci) {
                        Inst* b = cands[ci];
                        if (b == a || !b->alive || !a->alive) continue;
                        ++prof.boxTests;
                        double bl, bt, br, bb;
                        instanceBBox(b, b->x, b->y, bl, bt, br, bb);
                        if (al < br && bl < ar && at < bb && bt < ab && masksOverlap(a, a->x, a->y, b, b->x, b->y)) {
                            if (a->solid || b->solid) { a->x = a->xprevious; a->y = a->yprevious; gridMarkDirty(a); }
                            runEvent(e->fn, o, EvCollision, e->number, a, b);
                        }
                    }
                }
            }
        }
    }
    {
        PhaseTimer pt(PhEndStep);
        for (Inst* i : snap) if (i->alive) performEvent(i, i, EvStep, 2);
    }
    {
        PhaseTimer pt(PhAnim);
        for (Inst* i : snap) {
            if (!i->alive) continue;
            double n = numberOfFrames(i->sprite_index);
            i->image_index += i->image_speed;
            if (n > 0 && i->image_index >= n) {
                i->image_index -= n * std::floor(i->image_index / n);
                performEvent(i, i, EvOther, 7);
            }
        }
    }
    ++prof.frames;
    ++W.frame;
}

// ------------------------------------------------------------------ save states (game_save / game_load)
// GM save states hold the room, every instance (ids, builtins, variables) and the globals.
// Like GM's, they don't include data structures, surfaces or paths. The original restarts a floor
// after death by loading the state it saved when the floor began.
namespace {
struct Snapshot {
    int room = -1, nextId = kInstanceIdBase, roomWidth = 0, roomHeight = 0, roomSpeed = 60;
    uint32_t roomColour = 0;
    std::vector<Inst> insts;
    std::vector<bool> inactive;
    Inst global;
    View views[8];
    bool viewsEnabled = false;
    // Kept (persistent) rooms as they stood at the save, and which rooms were persistent: loading a
    // checkpoint on a lower floor must bring back the floors above as they were, while the pause
    // menu's Restart (saved at the chapter card, before any floor) starts every floor fresh.
    struct KeptRoom {
        std::vector<Inst> active, inactive;
        View views[8];
        bool viewsEnabled = false;
        int width = 0, height = 0, speed = 60;
        uint32_t colour = 0;
    };
    std::unordered_map<int, KeptRoom> kept;
    std::unordered_map<int, bool> roomPersistent;
};
std::map<std::string, Snapshot> gSnaps;
std::string gPendingLoad;
}

void saveState(const std::string& key) {
    Snapshot& s = gSnaps[key];
    s = Snapshot{};
    s.room = W.room; s.nextId = W.nextId;
    s.roomWidth = W.roomWidth; s.roomHeight = W.roomHeight; s.roomSpeed = W.roomSpeed; s.roomColour = W.roomColour;
    for (Inst* i : W.all) if (i->alive) { s.insts.push_back(*i); s.inactive.push_back(false); }
    for (Inst* i : W.inactive) if (i->alive) { s.insts.push_back(*i); s.inactive.push_back(true); }
    s.global = *G;
    for (int v = 0; v < 8; ++v) s.views[v] = views[v];
    s.viewsEnabled = viewsEnabled;
    for (const auto& kv : W.stashes) {
        Snapshot::KeptRoom& k = s.kept[kv.first];
        for (Inst* i : kv.second.active) if (i->alive) k.active.push_back(*i);
        for (Inst* i : kv.second.inactive) if (i->alive) k.inactive.push_back(*i);
        for (int v = 0; v < 8; ++v) k.views[v] = kv.second.views[v];
        k.viewsEnabled = kv.second.viewsEnabled;
        k.width = kv.second.width; k.height = kv.second.height; k.speed = kv.second.speed; k.colour = kv.second.colour;
    }
    s.roomPersistent = W.roomPersistent;
}

bool requestLoadState(const std::string& key) {
    if (!gSnaps.count(key)) return false;
    gPendingLoad = key;
    return true;
}

static void applyLoad(const Snapshot& s) {
    gridInvalidate();
    for (Inst* i : std::vector<Inst*>(W.all)) { i->alive = false; removeFromLists(i); }
    for (Inst* i : W.inactive) i->alive = false;
    W.inactive.clear();
    // Kept rooms go back to how they stood at the save (see Snapshot::KeptRoom): rooms kept since
    // then belong to the abandoned run, rooms kept before it come back as they were.
    for (auto& kv : W.stashes) {
        for (Inst* i : kv.second.active) i->alive = false;
        for (Inst* i : kv.second.inactive) i->alive = false;
    }
    W.stashes.clear();
    for (const auto& kv : s.kept) {
        World::Stash& st = W.stashes[kv.first];
        auto revive = [](const Inst& src) {
            auto up = std::make_unique<Inst>(src);
            Inst* i = up.get();
            W.pool.push_back(std::move(up));
            i->alive = true;
            return i;
        };
        for (const Inst& i : kv.second.active) st.active.push_back(revive(i));
        for (const Inst& i : kv.second.inactive) st.inactive.push_back(revive(i));
        for (int v = 0; v < 8; ++v) st.views[v] = kv.second.views[v];
        st.viewsEnabled = kv.second.viewsEnabled;
        st.width = kv.second.width; st.height = kv.second.height; st.speed = kv.second.speed; st.colour = kv.second.colour;
    }
    W.roomPersistent = s.roomPersistent;
    RoomSetup rs;
    if (W.loader) W.loader(s.room, rs);  // room graphics (tiles, pages); instances come from the snapshot
    W.room = s.room; W.pendingRoom = -1; W.nextId = s.nextId;
    W.roomWidth = s.roomWidth; W.roomHeight = s.roomHeight; W.roomSpeed = s.roomSpeed; W.roomColour = s.roomColour;
    for (int v = 0; v < 8; ++v) views[v] = s.views[v];
    viewsEnabled = s.viewsEnabled;
    for (size_t k = 0; k < s.insts.size(); ++k) {
        auto up = std::make_unique<Inst>(s.insts[k]);
        Inst* i = up.get();
        W.pool.push_back(std::move(up));
        i->alive = true;
        if (s.inactive[k]) { W.inactive.push_back(i); continue; }
        W.all.push_back(i);
        W.byId[i->id] = i;
        for (int o = i->object; o >= 0; o = gm_objects[o].parent) W.byObject[o].push_back(i);
    }
    *G = s.global;
    G->isGlobal = true;
}

// game_restart, GM 1.4 style: every instance goes (persistent ones too, no events), kept persistent
// rooms are forgotten, then the game starts again at the first room. Globals are kept, as in GM.
static void applyRestart() {
    gridInvalidate();
    for (Inst* i : W.all) i->alive = false;
    for (Inst* i : W.inactive) i->alive = false;
    for (auto& kv : W.stashes) {
        for (Inst* i : kv.second.active) i->alive = false;
        for (Inst* i : kv.second.inactive) i->alive = false;
    }
    W.all.clear();
    W.inactive.clear();
    W.byId.clear();
    for (auto& v : W.byObject) v.clear();
    W.stashes.clear();
    W.roomPersistent.clear();
    W.pendingRoom = -1;
    W.room = -1;
    W.destroyedThisFrame = true;
    enterRoom(0);
    for (Inst* i : std::vector<Inst*>(W.all)) if (i->alive) performEvent(i, i, EvOther, 2);  // game start
}

void finishFrame() {
    gridInvalidate();  // instances are freed below and rooms may change
    if (gRestartPending) {
        gRestartPending = false;
        gPendingLoad.clear();
        applyRestart();
        W.pool.erase(std::remove_if(W.pool.begin(), W.pool.end(),
                                    [](const std::unique_ptr<Inst>& p) { return !p->alive; }),
                     W.pool.end());
        W.destroyedThisFrame = false;
        return;
    }
    if (W.destroyedThisFrame) {
        W.pool.erase(std::remove_if(W.pool.begin(), W.pool.end(),
                                    [](const std::unique_ptr<Inst>& p) { return !p->alive; }),
                     W.pool.end());
        W.destroyedThisFrame = false;
    }
    if (!gPendingLoad.empty()) {
        std::string key = gPendingLoad;
        gPendingLoad.clear();
        applyLoad(gSnaps[key]);
        W.pool.erase(std::remove_if(W.pool.begin(), W.pool.end(),
                                    [](const std::unique_ptr<Inst>& p) { return !p->alive; }),
                     W.pool.end());
        return;
    }
    if (W.pendingRoom >= 0) {
        int r = W.pendingRoom;
        enterRoom(r);
        W.pool.erase(std::remove_if(W.pool.begin(), W.pool.end(),
                                    [](const std::unique_ptr<Inst>& p) { return !p->alive; }),
                     W.pool.end());
    }
}

std::vector<Inst*> drawOrder() {
    std::vector<Inst*> v;
    for (Inst* i : W.all) if (i->alive && i->visible) v.push_back(i);
    std::stable_sort(v.begin(), v.end(), [](Inst* a, Inst* b) { return a->depth > b->depth; });
    return v;
}

} // namespace gm
