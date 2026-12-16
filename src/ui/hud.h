#pragma once

#include <3ds.h>

#include <array>
#include <string>
#include <vector>

#include "assets/fonts.h"
#include "assets/sprites.h"
#include "assets/tables.h"
#include "gfx/renderer.h"
#include "gfx/camera.h"
#include "input/input.h"
#include "ui/settings.h"

// Bottom screen (docs/ui-map.md): an original synthwave-style panel in the game's neon palette.
//  - A glowing touch-aim pad fills most of the screen over a gradient and a scrolling
//    perspective grid; the aim marker is the game's own cursor sprite.
//  - Top strip: equipped weapon with exact ammo (count + pips) and a live combo badge.
//  - Footer: now-playing ticker with an animated equaliser (from the audio mixer).
//  - Dead: a glowing restart button labelled with the bound 3DS button (only while dead).
//  - Mask select happens on the top screen (the game's own menu); here the pad dims with a hint.
//  - Paused (the game's objPause is up on the top screen): a touch panel with tabs GAME (screen,
//    volume, perf info), AIM (aim pad size, smoothing, assist, aim follows movement, deadzone) and
//    CONTROLS (standard / swapped layout; tap an action, then press the 3DS button for it; reset
//    defaults), plus a hidden DEV tab. Saved to SD.
// Points stay on the top screen, drawn by the game's own HUD as in the original.
namespace ui {

// Touch results the main loop feeds into the game's input bridge (keys the original reads).
struct TouchActions {
    bool restartPressed = false;  // -> 'R' (the game's restart key)
    bool maskPrev = false;        // unused (mask select is on the top screen)
    bool maskNext = false;
    bool wearPressed = false;
    bool cutscene = false;        // dialogue or story scene: A also clicks (advances text, interacts)
    bool menuBack = false;        // menu room, not the title's top level: B also sends Escape (back)
    bool exitGame = false;        // unused (the pause button now returns to the main menu)
    bool escape = false;          // touch BACK on the puzzle screen -> Escape (the puzzle's own exit)
};

class Hud {
public:
    bool init(const assets::Names& names, assets::SpriteBank& bank, assets::FontBank& fonts);
    // Settings the pause panel edits; applied live and saved to the given paths.
    void attach(Settings* settings, gfx::Camera* cam, const char* settingsPath, const char* controlsPath);
    // Call before input::Input::update: while a remap is listening, raw.keys are consumed here.
    TouchActions handleTouch(input::Raw& raw, input::Input& in);
    void draw(gfx::Renderer& r, u32 frame, const input::Input& in);
    // In menus the bottom screen shows the top screen's reflection: main copies the lower half of the
    // finished top frame into this texture each frame while inMenu() is true.
    bool inMenu() const { return mode() == Menu; }
    // A dialogue/cutscene object is active: the bottom screen goes black and A also advances text.
    bool inCutscene() const { return mode() == Cutscene; }
    // skip: dark rows at the bottom edge of the top screen to start the mirror above
    void setReflection(C3D_Tex* tex, int skip = 0) { reflect_ = tex; reflectSkip_ = skip; }
    // Gameplay: main draws the level's floor tiles under the pad; this says where to centre it.
    bool floorFocus(float& x, float& y) const;
    void setFloor(bool drawn) { floor_ = drawn; }

private:
    enum Mode { Play, MaskSelect, Dead, Paused, Menu, Cutscene };
    Mode mode() const;
    void text(gfx::Renderer& r, int font, float x, float y, const char* s, float scale, u32 color,
              int halign = 0, float angle = 0);
    void drawBackground(gfx::Renderer& r, u32 frame);
    void drawScreen(gfx::Renderer& r, u32 frame, const input::Input& in);
    void drawStrip(gfx::Renderer& r, u32 frame);
    // Returns the box width. tint != 0 replaces the cycling colours (shadow pass = darker tint).
    float drawCounter(gfx::Renderer& r, u32 frame, const std::string& s, bool right, float slide = 1.f, u32 tint = 0);
    // The game's pause-menu item look (fntMenu): selected = stacked fuchsia->white layers sweeping,
    // otherwise an aqua/white shimmer pair. halign 0 left, 1 centre.
    void menuText(gfx::Renderer& r, u32 frame, const char* s, float x, float y, float scale, bool selected, int halign = 0);
    // A counter-style value box: black box, text in the counters' two cycling colours.
    void valueBox(gfx::Renderer& r, u32 frame, const char* s, float x0, float y0, float x1, float y1, float scale);
    void scanBoxes(gfx::Renderer& r);  // faint light scanlines over this frame's black UI boxes
    void drawPad(gfx::Renderer& r, u32 frame, const input::Input& in, bool dim);
    void drawMaskHint(gfx::Renderer& r, u32 frame, const input::Input& in);
    void drawRestart(gfx::Renderer& r, u32 frame, const input::Input& in);
    void drawFooter(gfx::Renderer& r, u32 frame);
    void drawOverlay(gfx::Renderer& r, u32 frame);
    void drawPause(gfx::Renderer& r, u32 frame, const input::Input& in);
    void drawMenu(gfx::Renderer& r, u32 frame, const input::Input& in);
    void pauseTouch(int x, int y, input::Input& in);
    void changeSetting(int row, int dir, input::Input& in);
    void commit(input::Input& in);
    bool isMenuRoom() const;
    void plain(gfx::Renderer& r, const char* s, float x, float y, float scale, u32 color, int halign = 0);
    void drawTitleWave(gfx::Renderer& r, u32 frame, const char* text, float cx, float cy, float alpha = 1.f);
    int uiFont() const { return fntUi_ >= 0 ? fntUi_ : fntOsd_; }

    const assets::Names* names_ = nullptr;
    assets::SpriteBank* bank_ = nullptr;
    assets::FontBank* fonts_ = nullptr;
    int fntBig_ = -1, fntOsd_ = -1, fntMenu_ = -1, fntUi_ = -1, fntUnlock_ = -1;
    int objPlayer_ = -1, objPlayerDead_ = -1, objMaskMenu_ = -1, objEffector_ = -1;
    std::string slideName_;  // weapon box: name shown and how far it has slid in (0..1)
    float slide_ = 0;
    int objFx_ = -1;         // objEffector instance object (dialogue bars: its blackx)
    bool wasPaused_ = false;   // pause close curtain: last frame was paused, and progress (1 -> 0)
    float pauseCloseT_ = 0;
    int comboShown_ = 0;     // combo meter: count shown, slide (0..1), kill pop (1 -> 0)
    float comboSlide_ = 0, comboPop_ = 0;
    // The game's own sprites used here (from the user's extracted copy)
    int sprCursor_ = -1, sprCursorAction_ = -1, sprNoise_ = -1, sprScanlines_ = -1;
    bool touchHeld_ = false;
    float padX_ = 160, padY_ = 126, padR_ = 86;  // touch-aim pad this frame (AIM PAD setting)
    float lastTouchX_ = 160, lastTouchY_ = 120;
    std::vector<std::array<float, 4>> boxRects_;  // top-bar UI boxes this frame (scanlines go over them)
    bool restartDown_ = false;
    int objPause_ = -1, objPauseUpd_ = -1, objPuzzle_ = -1;
    int objLetter_ = -1, objLetterDone_ = -1, objLetterSocket_ = -1;  // puzzle pieces (mirrored on the touchpad)
    std::vector<int> cutsceneObjs_, storyPlayers_, titleObjs_;
    int sprAim_ = -1;
    std::string lastWeapon_ = "UNARMED";  // shown while a non-weapon attack animation plays
    bool floor_ = false, exitRequested_ = false, menuRequested_ = false;
    u32 exitArmedUntil_ = 0;
    Settings* settings_ = nullptr;
    gfx::Camera* cam_ = nullptr;
    const char* settingsPath_ = nullptr;
    const char* controlsPath_ = nullptr;
    int tab_ = 0;            // 0 game, 1 aim, 2 controls, 3 dev
    int shownTab_ = -1;      // tab drawn last frame; rows slide in again when it changes
    u32 tabFrame_ = 0;       // frame the shown tab opened
    float tabHiX_ = -1;      // the tab highlight's eased position
    int descSetting_ = -1;   // setting changed last on this tab (its one-line description is shown)
    int listen_ = -1;        // action waiting for a button, or -1
    u32 prevKeys_ = 0;
    bool swallow_ = false;   // keys held through a remap don't reach the game
    int flashRow_ = -1;      // row last touched (brief highlight)
    u32 flashUntil_ = 0, frame_ = 0;
    C3D_Tex* reflect_ = nullptr;
    int reflectSkip_ = 0;
};

} // namespace ui
