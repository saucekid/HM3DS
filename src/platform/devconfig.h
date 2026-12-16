#pragma once

#include <string>
#include <vector>

// Optional developer settings read from sdmc:/3ds/hm3ds/dev.ini (key=value lines).
// Lets automated emulator runs pick a room/view without scripted key presses.
//   room=<room name>      start room (default: first gameplay room found)
//   scale=crop|fill|fit   top-screen scale mode
//   angle=<degrees>       camera angle
//   zoom=<factor>         extra zoom
//   cam=<x>,<y>           camera centre (default: player start / follow object)
namespace platform {

struct DevConfig {
    std::string room;
    int scaleMode = -1;     // -1 = default
    float angle = 0.f;
    float zoom = 1.f;
    bool hasCam = false;
    float camX = 0.f, camY = 0.f;
    // Input testing without emulator key injection:
    bool selfTest = false;          // selftest=input  -> run input::selfTest, log, continue
    bool fakeInput = false;         // any fake_* key set
    int fakePadX = 0, fakePadY = 0, fakeStickX = 0, fakeStickY = 0;
    bool fakeTouch = false;
    int fakeTouchX = 0, fakeTouchY = 0;
    unsigned fakeKeys = 0;          // fake_keys=ZR|L  (KEY_* names)
    int touchAim = -1;              // touchaim=1/0
    // press=<frame>:<KEY>[|KEY...][,...]  pulses the key(s) for 6 frames (e.g. confirm a menu)
    struct Press { unsigned frame; unsigned keys; };
    std::vector<Press> presses;
    unsigned pressedKeys(unsigned frame) const {
        unsigned k = 0;
        for (const Press& p : presses) if (frame >= p.frame && frame < p.frame + 6) k |= p.keys;
        return k;
    }
    // tap=<frame>:<x>:<y>[,...]  touches the bottom screen there for 4 frames
    struct Tap { unsigned frame; int x, y; };
    std::vector<Tap> taps;
    const Tap* tapAt(unsigned frame) const {
        for (const Tap& t : taps) if (frame >= t.frame && frame < t.frame + 4) return &t;
        return nullptr;
    }
    // player_at=<frame>:<x>,<y>  dev-only: move the player instance there at that frame (combat tests)
    bool hasPlayerAt = false;
    unsigned playerAtFrame = 0;
    float playerAtX = 0, playerAtY = 0;
    struct PlayerAt { unsigned frame; float x, y; };
    std::vector<PlayerAt> playerAts;  // every player_at line (repeatable)
    // walk_from=<frame>  fake_pad only applies from this frame on
    unsigned walkFrom = 0;
    // recreate_player=<frame>  destroys objPlayerMouse and creates a new one in place (as executions do)
    unsigned recreatePlayer = 0;
    // shot=<frame>[,<frame>...]  dumps that frame's finished top screen to shot-f<frame>.raw
    std::vector<unsigned> shots;
    // log=<frame>[,<frame>...]  extra run logs (run-f<frame>.log) at exactly those frames
    std::vector<unsigned> logAt;
    // trace=<from>-<to>  logs every frame's phases (logic, top, bottom) to boot.log in that range
    unsigned traceFrom = 0, traceTo = 0;
    // stereo=<0..1>  forces the 3D slider value (testing stereo in an emulator); -1 = real slider
    float stereo = -1.f;
    bool tracing(unsigned frame) const { return frame >= traceFrom && frame <= traceTo && traceTo > 0; }
    // profile=1  time phases/objects (adds a system-tick call per event); profile.log after 420 frames
    bool profile = false;
    // watch=objA,objB  instance counts written to the slice logs
    std::vector<std::string> watch;
    // dumpvars=objA,objB  all variables of the first 2 instances, in the run logs
    std::vector<std::string> dumpVars;
    // spawn=<frame>:<obj>:<x>:<y>:<dir>:<speed>,...  dev-only: instance_create plus motion
    // destroy=<frame>:<obj>,...  dev-only: instance_destroy every instance of obj
    // level=<room>  dev-only: start that floor through the chapter card (rmChapter), as level select does
    std::string level;
    unsigned killAll = 0;
    bool godMode = false;
    // setglobal=<name>:<index>:<value>  sets global.name[index] (index -1 = plain variable) at boot
    struct SetGlobal { std::string name; int index; double value; };
    std::vector<SetGlobal> setGlobals;  // godmode=1: the player can't die
    int grid = -1, gridCheck = 0;  // grid=0 turns the collision grid off; gridcheck=1 compares it with full scans  // killall=<frame>: the DEV tab's KILL ALL at that frame
    struct Spawn { unsigned frame; std::string obj; float x, y, dir, speed; bool destroy; };
    std::vector<Spawn> spawns;
    bool loaded = false;

    void load(const char* path);
};

} // namespace platform
