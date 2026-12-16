#include "ui/settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio/audio.h"

namespace ui {

const char* scaleLabel(int v) { return v == 0 ? "CROP 1:1" : v == 2 ? "FIT" : "FILL"; }
const char* smoothingLabel(int v) { return v == 0 ? "OFF" : v == 2 ? "HIGH" : "LOW"; }
const char* assistLabel(int v) { return v == 0 ? "OFF" : v == 2 ? "MAGNET" : "LOCK-ON"; }
const char* layoutLabel(int v) { return v == 1 ? "SWAPPED" : "STANDARD"; }
const char* aimPadLabel(int v) { return v == 1 ? "CORNER" : "LARGE"; }

bool Settings::load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[96];
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (!strcmp(line, "scale")) scale = std::clamp(v, 0, 2);
        else if (!strcmp(line, "smoothing")) smoothing = std::clamp(v, 0, 2);
        else if (!strcmp(line, "assist")) assist = std::clamp(v, 0, 2);
        else if (!strcmp(line, "followmove")) followMove = v != 0;
        else if (!strcmp(line, "deadzone")) deadzonePct = std::clamp(v, 5, 45);
        else if (!strcmp(line, "volume")) volumePct = std::clamp(v, 0, 100);
        else if (!strcmp(line, "layout")) layout = std::clamp(v, 0, 1);
        else if (!strcmp(line, "aimpad")) aimPad = std::clamp(v, 0, 1);
        else if (!strcmp(line, "perfinfo")) perfInfo = v != 0;
        else if (!strcmp(line, "devline")) devLine = v != 0;
        else if (!strcmp(line, "god")) godMode = v != 0;
        else if (!strcmp(line, "dev")) devUnlocked = v != 0;
        else if (!strcmp(line, "drawbase")) drawBase = v != 0;
        else if (!strcmp(line, "gorecached")) goreCached = v != 0;
    }
    fclose(f);
    return true;
}

bool Settings::save(const char* path) const {
    FILE* f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "scale=%d\nsmoothing=%d\nassist=%d\nfollowmove=%d\ndeadzone=%d\nvolume=%d\nlayout=%d\naimpad=%d\n",
            scale, smoothing, assist, followMove ? 1 : 0, deadzonePct, volumePct, layout, aimPad);
    fprintf(f, "perfinfo=%d\ndevline=%d\ndrawbase=%d\ngorecached=%d\ndev=%d\ngod=%d\n", perfInfo ? 1 : 0,
            devLine ? 1 : 0, drawBase ? 1 : 0, goreCached ? 1 : 0, devUnlocked ? 1 : 0, godMode ? 1 : 0);
    fclose(f);
    return true;
}

void Settings::apply(input::Input& in, gfx::Camera& cam) const {
    cam.play = cam.mode = (gfx::ScaleMode)scale;
    in.settings.smoothTau = smoothing == 0 ? 0.f : smoothing == 2 ? 0.090f : 0.040f;
    in.settings.aimAssist = assist;
    in.settings.aimFollowsMove = followMove;
    in.settings.stickDeadzone = deadzonePct / 100.f;
    audio::setMasterGain(volumePct / 100.f);
}

} // namespace ui
