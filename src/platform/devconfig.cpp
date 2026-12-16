#include "platform/devconfig.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <3ds.h>

namespace platform {

void DevConfig::load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return;
    loaded = true;
    char line[2048];  // press= / tap= lists get long
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char* eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "room")) room = v;
        else if (!strcmp(k, "level")) level = v;
        else if (!strcmp(k, "killall")) killAll = (unsigned)atoi(v);
        else if (!strcmp(k, "godmode")) godMode = atoi(v) != 0;
        else if (!strcmp(k, "setglobal")) {
            char nm[64] = {0}; int ix = -1; double val = 0;
            if (sscanf(v, "%63[^:]:%d:%lf", nm, &ix, &val) == 3) setGlobals.push_back({nm, ix, val});
        }
        else if (!strcmp(k, "grid")) grid = atoi(v);
        else if (!strcmp(k, "gridcheck")) gridCheck = atoi(v);
        else if (!strcmp(k, "scale")) scaleMode = !strcmp(v, "crop") ? 0 : !strcmp(v, "fill") ? 1 : !strcmp(v, "fit") ? 2 : -1;
        else if (!strcmp(k, "angle")) angle = strtof(v, nullptr);
        else if (!strcmp(k, "zoom")) zoom = strtof(v, nullptr);
        else if (!strcmp(k, "cam")) hasCam = sscanf(v, "%f,%f", &camX, &camY) == 2;
        else if (!strcmp(k, "selftest")) selfTest = !strcmp(v, "input");
        else if (!strcmp(k, "fake_pad")) fakeInput |= sscanf(v, "%d,%d", &fakePadX, &fakePadY) == 2;
        else if (!strcmp(k, "fake_cstick")) fakeInput |= sscanf(v, "%d,%d", &fakeStickX, &fakeStickY) == 2;
        else if (!strcmp(k, "fake_touch")) {
            fakeTouch = sscanf(v, "%d,%d", &fakeTouchX, &fakeTouchY) == 2;
            fakeInput |= fakeTouch;
        }
        else if (!strcmp(k, "fake_keys")) {
            static const struct { const char* n; unsigned m; } keys[] = {
                {"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"L", KEY_L}, {"R", KEY_R},
                {"ZL", KEY_ZL}, {"ZR", KEY_ZR}, {"SELECT", KEY_SELECT}};
            char buf[128];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, "|"); t; t = strtok(nullptr, "|"))
                for (const auto& kk : keys)
                    if (!strcmp(t, kk.n)) fakeKeys |= kk.m;
            fakeInput = true;
        }
        else if (!strcmp(k, "touchaim")) touchAim = atoi(v);
        else if (!strcmp(k, "walk_from")) walkFrom = (unsigned)atoi(v);
        else if (!strcmp(k, "recreate_player")) recreatePlayer = (unsigned)atoi(v);
        else if (!strcmp(k, "trace")) sscanf(v, "%u-%u", &traceFrom, &traceTo);
        else if (!strcmp(k, "stereo")) stereo = (float)atof(v);
        else if (!strcmp(k, "log")) {
            char buf[256];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, ","); t; t = strtok(nullptr, ",")) logAt.push_back((unsigned)atoi(t));
        }
        else if (!strcmp(k, "shot")) {
            char buf[256];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, ","); t; t = strtok(nullptr, ",")) shots.push_back((unsigned)atoi(t));
        }
        else if (!strcmp(k, "profile")) profile = atoi(v) != 0;
        else if (!strcmp(k, "player_at"))
        {
            hasPlayerAt = sscanf(v, "%u:%f,%f", &playerAtFrame, &playerAtX, &playerAtY) == 3;
            if (hasPlayerAt) playerAts.push_back({playerAtFrame, playerAtX, playerAtY});
        }
        else if (!strcmp(k, "dumpvars")) {
            char buf[256];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, ","); t; t = strtok(nullptr, ",")) dumpVars.emplace_back(t);
        }
        else if (!strcmp(k, "watch")) {
            char buf[256];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, ","); t; t = strtok(nullptr, ",")) watch.emplace_back(t);
        }
        else if (!strcmp(k, "spawn") || !strcmp(k, "destroy")) {
            bool d = !strcmp(k, "destroy");
            char buf[256];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, ","); t; t = strtok(nullptr, ",")) {
                unsigned fr = 0; char name[64] = {0}; float x = 0, y = 0, dir = 0, sp = 0;
                int n = sscanf(t, "%u:%63[^:]:%f:%f:%f:%f", &fr, name, &x, &y, &dir, &sp);
                if (n >= 2) spawns.push_back({fr, name, x, y, dir, sp, d});
            }
        }
        else if (!strcmp(k, "tap")) {  // tap=<frame>:<x>:<y>,...  touch held 4 frames
            char buf[256];
            snprintf(buf, sizeof buf, "%s", v);
            for (char* t = strtok(buf, ","); t; t = strtok(nullptr, ",")) {
                unsigned fr = 0; int x = 0, y = 0;
                if (sscanf(t, "%u:%d:%d", &fr, &x, &y) == 3) taps.push_back({fr, x, y});
            }
            fakeInput = true;
        }
        else if (!strcmp(k, "press")) {
            static const struct { const char* n; unsigned m; } keys[] = {
                {"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"L", KEY_L}, {"R", KEY_R},
                {"ZL", KEY_ZL}, {"ZR", KEY_ZR}, {"START", KEY_START}, {"SELECT", KEY_SELECT},
                {"DUP", KEY_DUP}, {"DDOWN", KEY_DDOWN}, {"DLEFT", KEY_DLEFT}, {"DRIGHT", KEY_DRIGHT}};
            char buf[2048];
            snprintf(buf, sizeof buf, "%s", v);
            char* save = nullptr;
            for (char* t = strtok_r(buf, ",", &save); t; t = strtok_r(nullptr, ",", &save)) {
                char* colon = strchr(t, ':');
                if (!colon) continue;
                *colon = 0;
                unsigned m = 0;  // one key, or several joined with | (press=150:A|X)
                char* save2 = nullptr;
                for (char* n = strtok_r(colon + 1, "|", &save2); n; n = strtok_r(nullptr, "|", &save2))
                    for (const auto& kk : keys)
                        if (!strcmp(n, kk.n)) m |= kk.m;
                if (m) presses.push_back({(unsigned)atoi(t), m});
            }
            fakeInput = true;
        }
    }
    fclose(f);
}

} // namespace platform
