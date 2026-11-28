#include <algorithm>
// Builtins: files (SD), silent audio/externals (until slice 8), surfaces (handles only until
// slice 9: drawing to a surface is suppressed), strings, rooms/objects, deactivation.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "audio/audio.h"
#include "gm/runtime.h"
#include "gm_ids.h"

using gm::Inst;
using gm::Value;
#define A(n) gm::arg(args, n)
#define N(n) gm::arg(args, n).num()

// ---------------------------------------------------------------- files
namespace {
const char* kDataDir = "sdmc:/3ds/hm3ds/data";

// Game paths look like working_directory + "\keyboard.dat". Map to the SD data folder.
std::string mapPath(const std::string& p) {
    std::string s = p;
    for (char& c : s) if (c == '\\') c = '/';
    std::string base = kDataDir;
    if (s.compare(0, base.size(), base) == 0) s = s.substr(base.size());
    while (!s.empty() && s[0] == '/') s.erase(0, 1);
    return base + "/" + s;
}
void ensureDir() {
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/hm3ds", 0777);
    mkdir(kDataDir, 0777);
}
std::vector<FILE*> files;
FILE* fh(const Value& v) { int i = v.inum(); return i >= 0 && i < (int)files.size() ? files[i] : nullptr; }
Value openFile(const Value& name, const char* mode) {
    ensureDir();
    FILE* f = fopen(mapPath(name.toString()).c_str(), mode);
    if (!f) return Value(-1.0);
    for (size_t i = 0; i < files.size(); ++i) if (!files[i]) { files[i] = f; return Value((double)i); }
    files.push_back(f);
    return Value((double)files.size() - 1);
}
}

GMFUNC(file_exists) {
    (void)self; (void)other;
    struct stat st;
    return Value(stat(mapPath(A(0).toString()).c_str(), &st) == 0);
}
GMFUNC(file_delete) { (void)self; (void)other; return Value(remove(mapPath(A(0).toString()).c_str()) == 0); }
GMFUNC(file_text_open_read) { (void)self; (void)other; return openFile(A(0), "rb"); }
GMFUNC(file_text_open_write) { (void)self; (void)other; return openFile(A(0), "wb"); }
GMFUNC(file_text_open_append) { (void)self; (void)other; return openFile(A(0), "ab"); }
GMFUNC(file_text_close) {
    (void)self; (void)other;
    int i = A(0).inum();
    if (FILE* f = fh(A(0))) { fclose(f); files[i] = nullptr; }
    return Value();
}
GMFUNC(file_text_write_string) { (void)self; (void)other; if (FILE* f = fh(A(0))) fputs(A(1).toString().c_str(), f); return Value(); }
GMFUNC(file_text_write_real) { (void)self; (void)other; if (FILE* f = fh(A(0))) fprintf(f, " %s", A(1).toString().c_str()); return Value(); }
GMFUNC(file_text_writeln) { (void)self; (void)other; if (FILE* f = fh(A(0))) fputs("\r\n", f); return Value(); }
GMFUNC(file_text_read_string) {  // rest of the current line, not consuming the newline
    (void)self; (void)other;
    FILE* f = fh(A(0));
    std::string s;
    if (!f) return Value("");
    int c;
    while ((c = fgetc(f)) != EOF && c != '\n' && c != '\r') s += (char)c;
    if (c != EOF) ungetc(c, f);
    return Value(s);
}
GMFUNC(file_text_read_real) {
    (void)self; (void)other;
    FILE* f = fh(A(0));
    double d = 0;
    if (f && fscanf(f, "%lf", &d) != 1) d = 0;
    return Value(d);
}
GMFUNC(file_text_readln) {
    (void)self; (void)other;
    FILE* f = fh(A(0));
    if (!f) return Value("");
    std::string s;
    int c;
    while ((c = fgetc(f)) != EOF && c != '\n') if (c != '\r') s += (char)c;
    return Value(s);
}
GMFUNC(file_text_eof) { (void)self; (void)other; FILE* f = fh(A(0)); if (!f) return Value(1.0); int c = fgetc(f); if (c == EOF) return Value(1.0); ungetc(c, f); return Value(0.0); }
GMFUNC(game_save) {
    (void)self; (void)other;
    std::string path = mapPath(A(0).toString());
    gm::saveState(path);
    // The game checks file_exists() on its save before loading: leave a marker file on SD.
    ensureDir();
    if (FILE* f = fopen(path.c_str(), "wb")) { fputs("HM3DS in-memory save state\n", f); fclose(f); }
    return Value();
}
GMFUNC(game_load) {
    (void)self; (void)other;
    if (!gm::requestLoadState(mapPath(A(0).toString()))) gm::missing("game_load: no state saved this session");
    return Value();
}

// ---------------------------------------------------------------- externals (Windows DLLs)
GMFUNC(external_define) { (void)self; (void)other; (void)args; return Value(-1.0); }  // Windows DLLs: Steam, gamepad
GMFUNC(external_call) { (void)self; (void)other; (void)args; return Value(0.0); }
GMFUNC(external_free) { (void)self; (void)other; (void)args; return Value(); }

// ---------------------------------------------------------------- surfaces
// Menu objects (pause, puzzle) get their surface draws recorded and replayed by draw_surface*;
// every other surface (gore, lighting: real render-to-texture) still has its drawing suppressed.
namespace {
std::vector<bool> surfAlive;
std::vector<std::pair<int, int>> surfSize;
int target = -1;
bool recording = false;
bool screenSpriteAlive = false;
bool validSurf(int i) { return i >= 0 && i < (int)surfAlive.size() && surfAlive[i]; }
void stopTarget() {
    if (recording && gm::bridge::surfaceRecord) gm::bridge::surfaceRecord(-1, 0, 0, -1);
    recording = false;
    target = -1;
}
}
namespace gm {
bool drawingToSurface() { return target >= 0 && !recording; }
}
GMFUNC(surface_create) {
    (void)self; (void)other;
    surfAlive.push_back(true);
    surfSize.push_back({std::max(1, A(0).inum()), std::max(1, A(1).inum())});
    return Value((double)surfAlive.size() - 1);
}
GMFUNC(surface_exists) { (void)self; (void)other; return Value(validSurf(A(0).inum())); }
GMFUNC(surface_free) {
    (void)self; (void)other;
    int i = A(0).inum();
    if (!validSurf(i)) return Value();
    if (target == i) stopTarget();
    surfAlive[i] = false;
    if (gm::bridge::surfaceClear) gm::bridge::surfaceClear(i, 0, -1);  // alpha < 0: freed, release GPU copy
    return Value();
}
GMFUNC(surface_set_target) {
    (void)other;
    stopTarget();
    target = A(0).inum();
    if (validSurf(target) && self && gm::bridge::surfaceRecordable && gm::bridge::surfaceRecordable(self->object)) {
        recording = true;
        gm::bridge::surfaceRecord(target, surfSize[target].first, surfSize[target].second, self->object);
    }
    return Value(1.0);
}
GMFUNC(surface_reset_target) { (void)self; (void)other; (void)args; stopTarget(); return Value(1.0); }
static gm::Value surfDraw(gm::Args args, double xs, double ys, uint32_t c, double a) {
    int i = A(0).inum();
    if (validSurf(i) && gm::bridge::surfaceDraw && !gm::drawingToSurface())
        gm::bridge::surfaceDraw(i, A(1).num(), A(2).num(), xs, ys, c, a);
    return gm::Value();
}
GMFUNC(draw_surface) { (void)self; (void)other; return surfDraw(args, 1, 1, 0xFFFFFF, 1); }
GMFUNC(draw_surface_ext) {
    (void)self; (void)other;
    return surfDraw(args, A(3).num(), A(4).num(), (uint32_t)A(6).inum(), A(7).num());
}
GMFUNC(draw_surface_part_ext) { (void)self; (void)other; (void)args; gm::missing("draw_surface_part_ext"); return Value(); }
GMFUNC(draw_surface_stretched) {
    (void)self; (void)other;
    int i = A(0).inum();
    if (!validSurf(i)) return Value();
    return surfDraw(args, A(3).num() / surfSize[i].first, A(4).num() / surfSize[i].second, 0xFFFFFF, 1);
}
GMFUNC(surface_get_width) { (void)self; (void)other; int i = A(0).inum(); return Value(validSurf(i) ? (double)surfSize[i].first : -1.0); }
GMFUNC(surface_get_height) { (void)self; (void)other; int i = A(0).inum(); return Value(validSurf(i) ? (double)surfSize[i].second : -1.0); }
GMFUNC(draw_clear) {
    (void)self; (void)other;
    if (recording && gm::bridge::surfaceClear) gm::bridge::surfaceClear(target, (uint32_t)A(0).inum(), 1.0);
    return Value();
}
GMFUNC(draw_clear_alpha) {
    (void)self; (void)other;
    if (recording && gm::bridge::surfaceClear) gm::bridge::surfaceClear(target, (uint32_t)A(0).inum(), A(1).num());
    return Value();
}

// The pause screen saves a screenshot and loads it with sprite_add; its fade-in, fade-out and the
// return to the game only run while sprite_exists() of it is true. We hand back a pseudo sprite
// drawn from a capture of the last top-screen frame (main.cpp).
GMFUNC(screen_save) { (void)self; (void)other; (void)args; if (gm::bridge::screenSave) gm::bridge::screenSave(); return Value(); }
GMFUNC(sprite_add) { (void)self; (void)other; (void)args; screenSpriteAlive = true; return Value((double)gm::kScreenSprite); }
GMFUNC(sprite_exists) {
    (void)self; (void)other;
    int s = A(0).inum();
    if (s == gm::kScreenSprite) return Value(screenSpriteAlive);
    gm::SpriteInfo si;
    return Value(s >= 0 && gm::spriteInfo(s, si));
}
GMFUNC(sprite_delete) {
    (void)self; (void)other;
    if (A(0).inum() == gm::kScreenSprite) screenSpriteAlive = false;
    return Value();
}

// ---------------------------------------------------------------- strings, rooms, objects
GMFUNC(string_count) {
    (void)self; (void)other;
    std::string sub = A(0).toString(), s = A(1).toString();
    if (sub.empty()) return Value(0.0);
    int n = 0;
    for (size_t p = s.find(sub); p != std::string::npos; p = s.find(sub, p + sub.size())) ++n;
    return Value((double)n);
}
GMFUNC(room_next) { (void)self; (void)other; int r = A(0).inum() + 1; return Value(r < kRoomCount ? (double)r : -1.0); }
GMFUNC(room_previous) { (void)self; (void)other; int r = A(0).inum() - 1; return Value(r >= 0 ? (double)r : -1.0); }
GMFUNC(room_set_persistent) { (void)self; (void)other; gm::setRoomPersistent(A(0).inum(), gm::truthy(A(1))); return Value(); }
GMFUNC(object_get_parent) {
    (void)self; (void)other;
    int o = A(0).inum();
    return Value(o >= 0 && o < kObjectCount ? (double)gm_objects[o].parent : -1.0);
}
GMFUNC(object_get_name) {
    (void)self; (void)other;
    int o = A(0).inum();
    return Value(o >= 0 && o < kObjectCount ? gm_objects[o].name : "<undefined>");
}

// ---------------------------------------------------------------- deactivation
GMFUNC(instance_deactivate_object) { gm::deactivate(gm::with_targets(self, other, A(0))); return Value(); }
GMFUNC(instance_activate_object) { (void)self; (void)other; gm::activateObject(A(0).inum()); return Value(); }

GMFUNC(game_restart) {
    (void)self; (void)other; (void)args;
    audio::stopAll();  // GM stops all sounds on restart
    gm::gameRestart();
    return Value();
}
