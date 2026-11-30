#pragma once

// GameMaker Studio 1.4 compatibility runtime for transpiled GML (strategy B).
// Generated code (build/gen) calls into this API; main.cpp drives it per frame.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "gm/value.h"

namespace gm {

using EventFn = void (*)(Inst* self, Inst* other);
using ScriptFn = Value (*)(Inst* self, Inst* other, Args args);

struct EventEntry { int type, number; EventFn fn; };
struct ObjectInfo { const char* name; int parent; const EventEntry* events; };
struct RoomCode { EventFn creation; const EventFn* instanceCode; int instanceCodeCount; };

enum EvType {
    EvCreate = 0, EvDestroy = 1, EvAlarm = 2, EvStep = 3, EvCollision = 4, EvKeyboard = 5,
    EvMouse = 6, EvOther = 7, EvDraw = 8, EvKeyPress = 9, EvKeyRelease = 10, EvTypeCount = 11
};

constexpr int kInstanceIdBase = 100001;

struct Inst {
    int id = 0;
    int object = -1;
    bool alive = true;
    bool isGlobal = false;
    double x = 0, y = 0, xprevious = 0, yprevious = 0, xstart = 0, ystart = 0;
    double hspeed = 0, vspeed = 0, speed = 0, direction = 0;
    double friction = 0, gravity = 0, gravity_direction = 270;
    int sprite_index = -1, mask_index = -1;
    double image_index = 0, image_speed = 1, image_xscale = 1, image_yscale = 1;
    double image_angle = 0, image_alpha = 1, image_blend = 16777215;
    double depth = 0;
    bool visible = true, solid = false, persistent = false;
    double alarm[12];
    double path_index = -1, path_position = 0, path_speed = 0;
    std::vector<std::pair<uint16_t, Value>> vars;  // sorted by id
    // Bounding-box cache (valid while position, mask/sprite, scale and angle are unchanged).
    struct BBoxCache { double x, y, xs, ys, ang, l, t, r, b; int spr = -2; } bbox;
    // Collision grid registration (cells it was filed under; gx0 < 0 = not filed).
    int gx0 = -1, gy0 = 0, gx1 = -1, gy1 = 0;
    uint32_t gridStamp = 0;
    bool gridDirty = false;

    Inst() { for (double& a : alarm) a = -1; }
    Value* find(uint16_t vid);
    Value& slot(uint16_t vid);
};

extern Inst* G;  // the global pseudo-instance (global.x lives here)

// Snapshot of the instances a `with` (or object-wide field write) iterates.
// Move-only; its vector comes from a free list, so there's no allocation per `with`.
class WithList {
public:
    WithList();
    ~WithList();
    WithList(WithList&& o) noexcept : v_(o.v_) { o.v_ = nullptr; }
    WithList& operator=(WithList&&) = delete;
    WithList(const WithList&) = delete;
    void push(Inst* i) { v_->push_back(i); }
    void assign(const std::vector<Inst*>& src) { v_->assign(src.begin(), src.end()); }
    Inst* const* begin() const { return v_->data(); }
    Inst* const* end() const { return v_->data() + v_->size(); }
    size_t size() const { return v_->size(); }
    bool empty() const { return v_->empty(); }

private:
    std::vector<Inst*>* v_;
};

// ---- variable access used by generated code ----
Value getv(Inst* inst, int vid);
void setv(Inst* inst, int vid, const Value& v);
Value getvi(Inst* inst, int vid, const Value& i, const Value& j);
void setvi(Inst* inst, int vid, const Value& i, const Value& j, const Value& v);
Value field_get(Inst* self, Inst* other, const Value& target, int vid);
void field_set(Inst* self, Inst* other, const Value& target, int vid, const Value& v);
Value field_geti(Inst* self, Inst* other, const Value& target, int vid, const Value& i, const Value& j);
void field_seti(Inst* self, Inst* other, const Value& target, int vid, const Value& i, const Value& j, const Value& v);
WithList with_targets(Inst* self, Inst* other, const Value& target);
inline bool alive(Inst* i) { return i && i->alive; }

// ds accessors ([| [? [#)
Value ds_list_acc_get(const Value& l, const Value& i);
void ds_list_acc_set(const Value& l, const Value& i, const Value& v);
Value ds_map_acc_get(const Value& m, const Value& k);
void ds_map_acc_set(const Value& m, const Value& k, const Value& v);
Value ds_grid_acc_get(const Value& g, const Value& i, const Value& j);
void ds_grid_acc_set(const Value& g, const Value& i, const Value& j, const Value& v);

// Diagnostics: report an unimplemented builtin/action once; runaway-loop guard.
void missing(const char* what);
void loop_guard();

// ---- world (instances, rooms, events) ----
Inst* instanceCreate(double x, double y, int object);
void instanceDestroy(Inst* inst, bool runDestroyEvent = true);
Inst* instanceById(int id);
const std::vector<Inst*>& instancesOf(int object);  // object and its descendants, creation order
const std::vector<Inst*>& allInstances();
bool objectIsA(int object, int ancestor);
bool performEvent(Inst* self, Inst* other, int type, int number);  // with inheritance
bool performInherited(Inst* self, Inst* other);                     // parent's version of the current event
int currentRoom();
void setRoomPersistent(int room, bool on);
void gameRestart();  // game_restart: at the end of the frame, drop everything and start at room 0
extern void (*traceHook)(const char*);   // dev: room-switch trace
int roomWidth();
bool roomIsPersistent(int room);
int roomHeight();  // room_set_persistent / room_persistent
void roomGoto(int room);         // deferred to the end of the frame, like GM
void roomRestart();
void saveState(const std::string& key);          // game_save: snapshot room, instances, globals
bool requestLoadState(const std::string& key);   // game_load: restored at the end of the frame

// Sprite information (bridged to assets::SpriteBank by main).
struct SpriteInfo { int w, h, xorig, yorig, bboxL, bboxT, bboxR, bboxB, frames; bool precise; };
bool spriteInfo(int sprite, SpriteInfo& out);
void instanceBBox(Inst* inst, double x, double y, double& l, double& t, double& r, double& b);
// ---- collision grid: instances filed by bounding box in 64 px cells, so collision queries look
// only at nearby instances. Position/shape changes mark an instance dirty; it is refiled before the
// next query. Changes to the active set (rooms, loads, deactivation, end of frame) rebuild it.
void gridMarkDirty(Inst* i);
void gridInvalidate();
// Alive active instances filed in cells touching [l, r) x [t, b): deduplicated, in no set order.
void gridQuery(double l, double t, double r, double b, std::vector<Inst*>& out);
extern bool gridEnabled;      // dev.ini grid=0 turns it off
extern bool gridCheck;        // dev.ini gridcheck=1: every grid answer is compared with a full scan
extern int gridMismatches;
extern std::string gridMismatchInfo;  // first few differences, for the run log
// After the boxes overlap: precise test when either instance's mask sprite has a pixel mask
// (GM precise collision; only sprites whose shape differs from their box carry one).
bool masksOverlap(Inst* a, double ax, double ay, Inst* b, double bx, double by);
// Precise point test for an instance at its position (box already contains the point).
bool maskContains(Inst* i, double px, double py);

// ---- per-frame input bridge (filled by main from input::Input) ----
struct InputState {
    bool key[256] = {}, keyPrev[256] = {};
    bool mouse[4] = {}, mousePrev[4] = {};   // index = mb_left(1) .. mb_middle(3)
    double displayMouseX = 0, displayMouseY = 0;   // virtual display coordinates
    int displayW = 1366, displayH = 768;           // original target resolution
};
extern InputState input;

// ---- views ----
struct View {
    bool visible = false;
    double x = 0, y = 0, w = 480, h = 270, angle = 0;
    double xport = 0, yport = 0, wport = 400, hport = 240;
    double hborder = 0, vborder = 0, hspeed = -1, vspeed = -1;
    int object = -1;
};
extern View views[8];
extern int viewCurrent;
// Dev god mode: every death creates objPlayerDead (the corpse) and then destroys the player. With
// godMode on, that corpse is not created and the player destroy that follows in the same frame is
// skipped, so nothing can kill the player. Object ids are set by main.
extern bool godMode;
extern int godCorpseObj, godPlayerObj;  // view_current: which view the draw events are running for
extern bool viewsEnabled;

// ---- driving the runtime (main.cpp) ----
struct RoomSetup {  // filled from assets::Room by main
    int index, width, height, speed;
    uint32_t colour;
    bool persistent;
    bool viewsEnabled;
    struct ViewDef { bool visible; int follow; int x, y, w, h, xport, yport, wport, hport, hborder, vborder, hspeed, vspeed; };
    std::vector<ViewDef> views;
    struct InstDef { int object; float x, y, xscale, yscale, rotation; uint32_t colour; int codeId; };
    std::vector<InstDef> instances;
};
using RoomLoader = bool (*)(int room, RoomSetup& out);
void init(RoomLoader loader, int objectCount);
void setObjectDefaults(int object, int sprite, int mask, double depth, bool visible, bool solid, bool persistent);
void enterRoom(int room);            // immediate (boot); runs creates, creation code, room start
void bootCreate(int object);         // create an instance outside any room (dev boot)
void step();                         // one GM frame of logic (60 Hz)
int pendingRoom();                   // room change requested during the frame, or -1
void finishFrame();                  // frees destroyed instances, performs pending room change

// Draw: calls `drawInstance` for each visible instance in depth order (high depth first).
// The callback runs the draw event or draws the default sprite.
std::vector<Inst*> drawOrder();
void runPreDrawEvents(const std::vector<Inst*>& order);
// Draw GUI layer: size from display_set_gui_size (0 = default: view 0's port, else the room).
struct Gui { bool active = false; double w = 0, h = 0; };
extern Gui gui;
void runGuiEvents(const std::vector<Inst*>& order);
bool hasGuiEvents(const std::vector<Inst*>& order);
// Off-screen culling of draws that only draw the instance's own sprite (transpiler analysis).
// The view is a circle so a rotated camera is covered; set each frame before drawing.
struct DrawCull { bool on = false; double cx = 0, cy = 0, r = 0; int culled = 0; };
extern DrawCull drawCull;
int drawEventOwner(Inst* inst);  // object owning the resolved draw event, or -1 (default draw)  // ev_draw 76 for visible instances
void runDrawEvent(Inst* inst);       // draw event with inheritance, or default draw
void pathStep(Inst* inst);           // advance an instance along its path (fn_path.cpp)
void deactivate(const WithList& insts);          // instance_deactivate_*: out of every list, kept alive
void activateObject(int object);                 // -3 = all
constexpr int kScreenSprite = 0x7FFF0;               // sprite_add of the pause screenshot (fn_misc.cpp)
bool drawingToSurface();
Value prompt(const Value& text);  // string literals with key/mouse words (transpiler wraps them)                         // fn_misc.cpp: draws are suppressed while true

// Profiler (inclusive times; enable via setProfiling). Counters are cheap and always on.
enum ProfPhase { PhBeginStep, PhAlarm, PhInput, PhStep, PhMotion, PhCollision, PhEndStep, PhAnim, PhCount };
struct Profile {
    bool enabled = false;
    uint32_t frames = 0;
    uint64_t phase[PhCount] = {};
    std::vector<uint64_t> objTicks;
    std::vector<uint32_t> objCalls;
    uint64_t typeTicks[EvTypeCount + 1] = {};
    uint64_t getv = 0, setv = 0, withLists = 0, withItems = 0, collisionQueries = 0, boxTests = 0;
};
extern Profile prof;
void profileReset();
void profileWrite(const char* path, double logicMsAvg, double drawMsAvg);

// Stats / diagnostics.
struct Stats { int instances, eventsRun, missingCount, loopAborts; };
Stats stats();
void writeMissingLog(const char* path);
void dumpVars(Inst* inst, FILE* f);  // all variables of an instance (debugging)

// Room-local random (GM random()).
double randomReal(double n);

} // namespace gm

// Generated tables (build/gen/gen_tables.cpp).
extern const gm::ObjectInfo gm_objects[];
extern const int gm_event_rank[];  // per object: GM event order (project resource order)
extern const signed char gm_draw_cull[];  // per object: -1 no own draw event, 0 custom, 1 own sprite only
extern const gm::ScriptFn gm_scripts[];
extern const gm::RoomCode gm_room_code[];
extern const char* const gm_var_names[];

// Defines builtin `name`. Declares it too, so builtins the game never calls still compile.
#define GMFUNC(name)                                                       \
    namespace gm { Value f_##name(Inst* self, Inst* other, Args args); }    \
    gm::Value gm::f_##name(gm::Inst* self, gm::Inst* other, gm::Args args)

// Bridge to the 3DS side (set by main): sprites and drawing.
namespace gm::bridge {
extern bool (*spriteInfo)(int sprite, SpriteInfo& out);
extern bool (*spriteMask)(int sprite, int frame, int px, int py);  // precise mask test, canvas coords
extern void (*drawSprite)(int sprite, double frame, double x, double y, double xs, double ys,
                          double angle, uint32_t bgr, double alpha);
extern void (*drawRect)(double x1, double y1, double x2, double y2, uint32_t bgr, double alpha, bool outline);
extern void (*drawLine)(double x1, double y1, double x2, double y2, double width, uint32_t bgr, double alpha);
extern void (*drawTri)(const double* xy /*6*/, const uint32_t* bgr /*3*/, double alpha);
extern void (*drawQuad)(const double* xy /*8: tl,tr,bl,br*/, const uint32_t* bgr /*4*/, double alpha);
extern void (*drawText)(int font, double x, double y, const std::string& text, double xs, double ys, double angle,
                        uint32_t bgr, double alpha, int halign, int valign);
extern void (*textSize)(int font, const std::string& text, double& w, double& h);
extern void (*setFog)(bool on, uint32_t bgr);
extern void (*setBlend)(int mode, int src, int dst);  // mode -1 = ext factors
extern void (*setProjection)(double x, double y, double w, double h, double angle);
// Surfaces as recorded draw lists (menu objects only).
extern void (*drawSpritePart)(int sprite, double frame, double left, double top, double w, double h, double x,
                              double y, double xs, double ys, double angle, const uint32_t* bgr4, double alpha);
extern void (*screenSave)();
extern std::string (*translatePrompt)(const std::string& text);  // PC key words -> bound 3DS buttons                         // capture the last top-screen frame (pause backdrop)
extern bool (*surfaceRecordable)(int object);        // may this object's surface draws be recorded?
extern void (*surfaceRecord)(int surf, int w, int h, int object);  // surf -1 = stop recording
extern void (*surfaceClear)(int surf, uint32_t bgr, double alpha);
extern void (*surfaceDraw)(int surf, double x, double y, double xs, double ys, uint32_t bgr, double alpha);
} // namespace gm::bridge
