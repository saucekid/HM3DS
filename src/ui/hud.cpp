#include "ui/hud.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "audio/audio.h"
#include "gm/runtime.h"
#include "gm_ids.h"
#include "ui/devtools.h"
#include "ui/prompts.h"

namespace ui {
namespace {

constexpr u32 rgba(u8 r, u8 g, u8 b, u8 a = 255) { return r | (g << 8) | (b << 16) | ((u32)a << 24); }
constexpr u32 kAqua = rgba(0x00, 0xFF, 0xFF), kFuchsia = rgba(0xFF, 0x00, 0xFF), kMaroon = rgba(0x80, 0x00, 0x00);
constexpr u32 kWhite = rgba(0xFF, 0xFF, 0xFF), kBlack = rgba(0x00, 0x00, 0x00);
constexpr u32 kSkyTop = rgba(0x10, 0x02, 0x24), kSkyBottom = rgba(0x3C, 0x04, 0x3A), kHot = rgba(0xFF, 0x3A, 0x8C);

// Geometry (320x240).
constexpr float kStripH = 30, kFootY = 222;
constexpr float kPadX = 160, kPadY = 126, kPadR = 86;          // large touch-aim pad (centre of the screen)
constexpr float kCornerX = 266, kCornerY = 168, kCornerR = 46;  // small one, bottom-right (AIM PAD: CORNER)
constexpr float kPuzzleBackX0 = 0, kPuzzleBackY0 = 206, kPuzzleBackX1 = 78, kPuzzleBackY1 = 232;  // puzzle BACK box
constexpr float kBtnX0 = 40, kBtnY0 = 66, kBtnX1 = 280, kBtnY1 = 188;

u32 alpha(u32 c, u8 a) { return (c & 0x00FFFFFF) | ((u32)a << 24); }

gm::Inst* first(int object) {
    const auto& v = gm::instancesOf(object);
    return v.empty() ? nullptr : v.front();
}

std::string upper(std::string s) {
    for (char& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

std::string weaponName(const assets::SpriteBank& bank, int sprite) {
    if (sprite < 0 || sprite >= bank.count()) return "";
    std::string n = bank.name(sprite);
    for (const char* pre : {"sprPWalk", "sprPAttack"})
        if (n.compare(0, strlen(pre), pre) == 0) {
            std::string w = upper(n.substr(strlen(pre)));
            // Bare hands: the walk (Unarmed, Unarmed2) and punch animations are not weapons.
            if (w.rfind("UNARMED", 0) == 0 || w == "PUNCH") return "UNARMED";
            return w;
        }
    return "";
}

// Radial gradient disc (centre colour -> edge colour).
void disc(gfx::Renderer& r, float cx, float cy, float rad, u32 inner, u32 outer, int seg = 48) {
    for (int k = 0; k < seg; ++k) {
        float a0 = k * 2 * (float)M_PI / seg, a1 = (k + 1) * 2 * (float)M_PI / seg;
        const float t[6] = {cx, cy, cx + rad * std::cos(a0), cy + rad * std::sin(a0), cx + rad * std::cos(a1),
                            cy + rad * std::sin(a1)};
        const u32 c[3] = {inner, outer, outer};
        r.tri(t, c);
    }
}

// Ring (annulus) between two radii, optionally only some arcs (for rotating segments).
void ring(gfx::Renderer& r, float cx, float cy, float r0, float r1, u32 c0, u32 c1, int seg = 64,
          float start = 0, int every = 1, int on = 1) {
    for (int k = 0; k < seg; ++k) {
        if (k % every >= on) continue;
        float a0 = start + k * 2 * (float)M_PI / seg, a1 = start + (k + 1) * 2 * (float)M_PI / seg;
        const float p[8] = {cx + r1 * std::cos(a0), cy + r1 * std::sin(a0), cx + r1 * std::cos(a1), cy + r1 * std::sin(a1),
                            cx + r0 * std::cos(a0), cy + r0 * std::sin(a0), cx + r0 * std::cos(a1), cy + r0 * std::sin(a1)};
        const u32 c[4] = {c1, c1, c0, c0};
        r.quad4(p, c);
    }
}


} // namespace

bool Hud::init(const assets::Names& names, assets::SpriteBank& bank, assets::FontBank& fonts) {
    names_ = &names;
    bank_ = &bank;
    fonts_ = &fonts;
    fntBig_ = names.find("fonts", "fntScore");
    fntOsd_ = names.find("fonts", "fntScoreUpdate");
    fntMenu_ = names.find("fonts", "fntMenu");
    fntUi_ = names.find("fonts", "fntPointShow");
    fntUnlock_ = names.find("fonts", "fntUnlock");  // the pause screen's heading font
    objPlayer_ = names.find("objects", "objPlayer");
    objPlayerDead_ = names.find("objects", "objPlayerDead");
    objMaskMenu_ = names.find("objects", "objMaskMenu");
    objEffector_ = names.find("objects", "objEffector");
    objFx_ = objEffector_;  // owns the game's points/ammo HUD (its dir)
    objPause_ = names.find("objects", "objPause");
    objPuzzle_ = names.find("objects", "objPuzzle");
    objLetter_ = names.find("objects", "objLetter");
    objLetterDone_ = names.find("objects", "objLetterDone");
    objLetterSocket_ = names.find("objects", "objLetterSocket");
    objPauseUpd_ = names.find("objects", "objPauseUpdated");
    for (const char* n : {"objPhoneConversation", "objDoctorTalk", "objHospitalTalk", "objPoliceTalk",
                          "objFinalDialogue", "objFinalDialogue2"}) {
        int o = names.find("objects", n);
        if (o >= 0) cutsceneObjs_.push_back(o);
    }
    sprCursor_ = bank.find("sprCursor");
    sprAim_ = bank.find("sprAim");
    for (const char* n : {"objTitleUpdated", "objTitle"}) {
        int o = names.find("objects", n);
        if (o >= 0) titleObjs_.push_back(o);
    }
    for (const char* n : {"objPlayerMouseHouse", "objPlayerHospital"}) {
        int o = names.find("objects", n);
        if (o >= 0) storyPlayers_.push_back(o);
    }
    sprCursorAction_ = bank.find("sprCursorAction");
    sprNoise_ = bank.find("sprNoise");
    sprScanlines_ = bank.find("sprScanlines");
    return fntOsd_ >= 0 && fntBig_ >= 0;
}

void Hud::text(gfx::Renderer& r, int font, float x, float y, const char* s, float scale, u32 color, int halign,
               float angle) {
    fonts_->draw(r, *bank_, font, x + 2, y + 2, s, scale, scale, angle, kMaroon, halign, 0);
    fonts_->draw(r, *bank_, font, x, y, s, scale, scale, angle, color, halign, 0);
}

// The game's NEW WEAPON heading (objWeaponUnlock): the whole word drawn as a stack of up to 22
// copies in fntPointShow, each 0.5 px higher and 1% larger, shading from a purple/fuchsia pulse to
// white. The stack's height breathes (7 + 15 cos(dir * 3)), dir advancing 1 per frame as in the game.
// `scale` enlarges the whole thing for the bottom screen.
void Hud::drawTitleWave(gfx::Renderer& r, u32 frame, const char* text, float cx, float cy, float alpha) {
    const int font = uiFont();  // fntPointShow
    const double dir = frame, rad = M_PI / 180.0;
    int texts = (int)(7 + 15 * std::cos(dir * 3 * rad));
    texts = std::clamp(texts, 1, 22);
    // merge_color(c_purple, c_fuchsia, 0.5 + 0.5 cos(dir * 3.232)): purple (128,0,128) -> fuchsia (255,0,255)
    double p = 0.5 + 0.5 * std::cos(dir * 3.232 * rad);
    double baseR = 128 + (255 - 128) * p, baseB = baseR;
    float tw, th;
    fonts_->measure(font, text, tw, th);
    // As large as fits: the tallest stack's top copy (scale * 1.21) stays 24 px inside the edges.
    const float scale = std::min(1.6f, (320.f - 48.f) / (std::max(1.f, tw) * 1.21f));
    for (int i = 0; i < texts; ++i) {
        double w = i / 22.0;  // toward white
        u8 cr = (u8)(baseR + (255 - baseR) * w), cg = (u8)(0 + 255 * w), cb = (u8)(baseB + (255 - baseB) * w);
        float s = scale * (1 + i * 0.01f);
        fonts_->draw(r, *bank_, font, cx, cy - th * s / 2 - i * 0.5f * scale, text, s, s, 0, rgba(cr, cg, cb, (u8)(255 * std::clamp(alpha, 0.f, 1.f))), 1, 0);
    }
}

void Hud::plain(gfx::Renderer& r, const char* s, float x, float y, float scale, u32 color, int halign) {
    fonts_->draw(r, *bank_, uiFont(), x, y, s, scale, scale, 0, color, halign, 0);
}

void Hud::draw(gfx::Renderer& r, u32 frame, const input::Input& in) {
    Mode m = mode();
    if (wasPaused_ && m != Paused) pauseCloseT_ = 1.f;  // the pause just closed: start the curtain
    wasPaused_ = m == Paused;
    drawScreen(r, frame, in);
    // Closing the pause: the black panel slides down off this screen (ease-out, ~12 frames) with the
    // panel's fuchsia rule on its top edge, uncovering whatever comes next as the game resumes above.
    if (pauseCloseT_ > 0.f && m != Paused) {
        float t = 1.f - pauseCloseT_, e = 1.f - (1.f - t) * (1.f - t);
        float top = 240.f * e;
        r.rect(0, top, 320, 240, kBlack);
        r.rect(0, top, 320, top + 1, alpha(kFuchsia, 0x90));
        pauseCloseT_ = std::max(0.f, pauseCloseT_ - 1.f / 12.f);
    }
}

void Hud::drawScreen(gfx::Renderer& r, u32 frame, const input::Input& in) {
    boxRects_.clear();  // filled again by drawStrip when the top bar is drawn
    Mode m = mode();
    frame_ = frame;
    if (m == Paused && objPuzzle_ >= 0 && first(objPuzzle_)) {
        // Letter puzzle: this screen is the puzzle's touchpad, a scaled mirror of the puzzle above
        // (its 480x270 screen -> 320x240) so a letter is touched where it is drawn, in the pause
        // menu's look: black bands, the title as the selected pause item, a counter-style BACK box.
        const float sx = 320.f / 480.f, sy = 240.f / 270.f;
        const float band = 44.f * sy;
        r.rect(0, 0, 320, 240, rgba(0x06, 0x01, 0x0C));
        r.rect(0, 0, 320, band, kBlack);
        r.rect(0, 240 - band, 320, 240, kBlack);
        menuText(r, frame, "PUZZLE", 160, 9, 1.0f, true, 1);
        for (int o : {objLetterSocket_, objLetterDone_, objLetter_}) {  // sockets, placed, loose (on top)
            if (o < 0) continue;
            for (gm::Inst* i : gm::instancesOf(o)) {
                if (i->sprite_index < 0) continue;
                bank_->emit(r, i->sprite_index, (int)i->image_index, (float)(i->x - gm::views[0].x) * sx, (float)i->y * sy,
                            (float)i->image_xscale * sx, (float)i->image_yscale * sy, (float)i->image_angle, 0xFFFFFFFF);
            }
        }
        // BACK (touch, or B / START): the puzzle's own exit
        valueBox(r, frame, "\x1b\x02 BACK", kPuzzleBackX0, kPuzzleBackY0, kPuzzleBackX1, kPuzzleBackY1, 0.6f);
        if (touchHeld_) {
            r.rect(lastTouchX_ - 9, lastTouchY_, lastTouchX_ + 10, lastTouchY_ + 1, alpha(kFuchsia, 0xC0));
            r.rect(lastTouchX_, lastTouchY_ - 9, lastTouchX_ + 1, lastTouchY_ + 10, alpha(kFuchsia, 0xC0));
        }
        drawOverlay(r, frame);
        return;
    }
    if (m == Paused) {  // plain black like the game's pause screen above, so both read as one
        r.rect(0, 0, 320, 240, kBlack);
        drawPause(r, frame, in);
        return;
    }
    if (m == Menu) {
        drawMenu(r, frame, in);
        return;
    }
    // Mask select: black with PICK A MASK over the play screen. It leaves with the game's own exit:
    // the text fades as the colour strip slides away (maskx 32 -> -10), then the black shrinks down
    // off this screen in step with the top screen's lower bar (blacky 32 -> 0), as if one bar ran
    // across both screens, uncovering the play HUD below.
    float cover = 1.f, textAlpha = 1.f;
    if (m == MaskSelect) {
        if (gm::Inst* mm = first(objMaskMenu_)) {
            cover = std::clamp((float)gm::getv(mm, V_blacky).num() / 32.f, 0.f, 1.f);
            if (gm::getv(mm, V_on).num() == 0)
                textAlpha = std::clamp(((float)gm::getv(mm, V_maskx).num() + 10.f) / 42.f, 0.f, 1.f);
        }
        if (cover >= 1.f) {  // fully covered: nothing underneath shows
            r.rect(0, 0, 320, 240, kBlack);
            drawTitleWave(r, frame, "PICK A MASK", 160, 120, textAlpha);
            return;
        }
    }
    if (m == Cutscene) {  // plain black: nothing competes with the story on the top screen
        r.rect(0, 0, 320, 240, kBlack);
        return;
    }
    if (floor_) r.rect(0, 0, 320, 240, rgba(0x0A, 0x02, 0x16, 0x88));  // the level's floor, dimmed
    else drawBackground(r, frame);
    drawStrip(r, frame);
    drawPad(r, frame, in, m != Play && m != MaskSelect);
    drawOverlay(r, frame);
    if (m == MaskSelect) {  // the retreating black, top edge sliding down to the bottom of the screen
        float top = 240.f * (1.f - cover);
        r.rect(0, top, 320, 240, kBlack);
        if (textAlpha > 0) drawTitleWave(r, frame, "PICK A MASK", 160, std::max(120.f, top + 30.f), textAlpha);
    } else if (m == Play) {
        // A dialogue that just ended leaves its letterbox to objEffector, which shrinks it (blackx,
        // -3 a frame from about 45). The black here retreats with the top screen's lower bar instead of
        // the screen cutting from black to the HUD.
        if (gm::Inst* fx = first(objFx_)) {
            // objEffector rests at 0; its story-room children (objEffectorHouse/Hospital) rest at 15.
            const float rest = fx->object == objFx_ ? 0.f : 15.f;
            float bx = (float)gm::getv(fx, V_blackx).num() - rest;
            if (bx > 0) {
                float c = std::clamp(bx / (45.f - rest), 0.f, 1.f);
                r.rect(0, 240.f * (1.f - c), 320, 240, kBlack);
            }
        }
    }
}

// Calm, static backdrop: dark gradient and a faint fixed floor grid. Nothing animates here so the
// bottom screen never pulls attention from the game.
void Hud::drawBackground(gfx::Renderer& r, u32 frame) {
    (void)frame;
    const float sky[8] = {0, 0, 320, 0, 0, 240, 320, 240};
    const u32 sc[4] = {rgba(0x0A, 0x02, 0x14), rgba(0x0A, 0x02, 0x14), rgba(0x1C, 0x04, 0x1E), rgba(0x1C, 0x04, 0x1E)};
    r.quad4(sky, sc);
    const float horizon = 176, vx = 160;
    u32 line = alpha(kFuchsia, 0x22);
    for (int k = -9; k <= 9; ++k) r.line(vx + k * 8.f, horizon, vx + k * 60.f, 240, 1.f, line);
    for (int i = 1; i < 8; ++i) {
        float t = i / 8.f;
        float y = horizon + (240 - horizon) * t * t;
        r.line(0, y, 320, y, 1.f, alpha(kFuchsia, (u8)(0x10 + 0x20 * t)));
    }
}

// Top bar in the style of the game's own points and ammo counters (scrScoreDrawStory): an opaque
// black box flush against the screen edge, sized to its text, and the text in fntScore drawn twice
// in two cycling colours, each pass orbiting 1 px and wobbling +-2 degrees, dir advancing 1/frame.
namespace {
u32 mergeCol(u32 a, u32 b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    u32 out = 0xFF000000u;
    for (int sh = 0; sh < 24; sh += 8)
        out |= (u32)std::lround(((a >> sh) & 0xFF) * (1 - t) + ((b >> sh) & 0xFF) * t) << sh;
    return out;
}
}  // namespace

float Hud::drawCounter(gfx::Renderer& r, u32 frame, const std::string& s, bool right, float slide, u32 tint) {
    const int font = fntBig_ >= 0 ? fntBig_ : uiFont();  // fntScore
    float tw, th;
    fonts_->measure(font, s, tw, th);
    const float sc = std::min(0.8f, 128.f / std::max(1.f, tw));  // fits half the screen
    const float boxW = tw * sc + 24, y0 = 4, y1 = kStripH - 2, cy = (y0 + y1) / 2;
    // slide: 0 = hidden past the edge it hangs from, 1 = fully in
    const float off = (1.f - std::clamp(slide, 0.f, 1.f)) * boxW * (right ? 1.f : -1.f);
    const float x0 = (right ? 320 - boxW : 0) + off, x1 = (right ? 320 : boxW) + off;
    r.rect(x0, y0, x1, y1, kBlack);
    boxRects_.push_back({x0, y0, x1, y1});
    // The same dir as the game's points/ammo counters (objEffector's), so both screens cycle together.
    double d = frame;
    if (gm::Inst* fx = first(objEffector_)) d = gm::getv(fx, V_dir).num();
    const double rad = M_PI / 180.0;
    const u32 maroon = rgba(0x80, 0, 0), aqua = kAqua, fuchsia = kFuchsia;
    const u32 c2 = mergeCol(mergeCol(aqua, fuchsia, 0.5 + 0.5 * std::cos(d * 2.32 * rad)), kWhite,
                            0.5 + 0.5 * std::cos(d * 3 * rad));
    u32 c1 = mergeCol(maroon, mergeCol(aqua, fuchsia, 0.5 - 0.5 * std::cos(d * 2.32 * rad)),
                      0.75 + 0.25 * std::cos(d * 3 * rad));
    u32 top = c2;
    if (tint) { top = tint | 0xFF000000u; c1 = mergeCol(tint, kBlack, 0.55); }
    // text centred in the box, offset toward the open side like the game's 18 px inset
    const float cx = right ? x0 + boxW / 2 - 3 : x1 - boxW / 2 + 3;
    for (int pass = 0; pass < 2; ++pass) {
        double a = (pass == 0 ? d : d - 180) * rad;
        float ang = (float)(2 * std::cos((d * 1.34 - (pass ? 10 : 0)) * rad));
        fonts_->draw(r, *bank_, font, cx + (float)std::cos(a), cy - (float)std::sin(a), s, sc, sc, ang,
                     pass == 0 ? c1 : top, 1, 1);
    }
    return boxW;
}

void Hud::menuText(gfx::Renderer& r, u32 frame, const char* s, float x, float y, float scale, bool selected,
                   int halign) {
    const int font = fntMenu_ >= 0 ? fntMenu_ : uiFont();
    const double dir = frame * 2.0, rad = M_PI / 180.0;
    if (selected) {  // objPause: repeat (6 + lengthdir_x(5, dir*2)) copies, fuchsia -> white, stepping right
        int reps = std::max(1, (int)(6 + 5 * std::cos(dir * 2 * rad)));
        for (int ii = 0; ii < reps; ++ii)
            fonts_->draw(r, *bank_, font, x + ii * 0.5f, y, s, scale, scale, 0,
                         mergeCol(kFuchsia, kWhite, ii * 0.085), halign, 0);
        return;
    }
    double amount = 0.5 + 0.5 * std::cos(dir * 2 * rad);  // the unselected items' aqua/white shimmer
    fonts_->draw(r, *bank_, font, x + 1, y + 1, s, scale, scale, 0, mergeCol(kWhite, kAqua, amount), halign, 0);
    fonts_->draw(r, *bank_, font, x, y, s, scale, scale, 0, mergeCol(kWhite, kAqua, 1 - amount), halign, 0);
}

void Hud::valueBox(gfx::Renderer& r, u32 frame, const char* s, float x0, float y0, float x1, float y1, float scale) {
    r.rect(x0, y0, x1, y1, kBlack);
    boxRects_.push_back({x0, y0, x1, y1});
    const double d = frame, rad = M_PI / 180.0;  // the points/ammo counters' two colours
    const u32 c2 = mergeCol(mergeCol(kAqua, kFuchsia, 0.5 + 0.5 * std::cos(d * 2.32 * rad)), kWhite,
                            0.5 + 0.5 * std::cos(d * 3 * rad));
    const u32 c1 = mergeCol(rgba(0x80, 0, 0), mergeCol(kAqua, kFuchsia, 0.5 - 0.5 * std::cos(d * 2.32 * rad)),
                            0.75 + 0.25 * std::cos(d * 3 * rad));
    float tw, th;
    fonts_->measure(uiFont(), s, tw, th);
    float cx = (x0 + x1) / 2, ty = (y0 + y1) / 2 - th * scale / 2;
    fonts_->draw(r, *bank_, uiFont(), cx + 1, ty + 1, s, scale, scale, 0, c1, 1, 0);
    fonts_->draw(r, *bank_, uiFont(), cx, ty, s, scale, scale, 0, c2, 1, 0);
}

void Hud::scanBoxes(gfx::Renderer& r) {
    for (const auto& b : boxRects_)
        for (float y = std::floor(b[1]) + 1; y < b[3]; y += 2) r.rect(b[0], y, b[2], y + 1, alpha(kWhite, 0x10));
}

void Hud::drawStrip(gfx::Renderer& r, u32 frame) {
    boxRects_.clear();
    char buf[48];
    gm::Inst* pl = first(objPlayer_);
    std::string wn = pl ? weaponName(*bank_, pl->sprite_index) : "";
    // Attack animations that aren't weapons (face kick, door bash...) keep showing the weapon held.
    if (wn == "FACEKICK" || wn.rfind("KICK", 0) == 0 || wn.find("BASH") != std::string::npos) wn = lastWeapon_;
    else if (!wn.empty()) lastWeapon_ = wn;
    // Weapon name only (no ammo count). Like the game's ammo box: slides in fast when a weapon is
    // picked up (+4/52 a frame), out slowly when it's dropped (-1/52), and pops in again on a swap.
    bool armed = pl && !wn.empty() && wn != "UNARMED" && wn.find("BASH") == std::string::npos;
    if (armed && wn != slideName_) { slideName_ = wn; slide_ = 0; }
    slide_ = armed ? std::min(1.f, slide_ + 4.f / 52.f) : std::max(0.f, slide_ - 1.f / 52.f);
    if (slide_ > 0 && !slideName_.empty()) drawCounter(r, frame, slideName_, false, slide_);
    if (!armed && slide_ <= 0) slideName_.clear();
    int liveCombo = gm::getv(gm::G, V_combo).inum();
    // Combo meter, animated like the counters: slides in from the right edge when a combo starts
    // (fast, as the ammo box does) and out when it ends (slowly, still showing the last count);
    // the multiplier pops on every new kill and wobbles/orbits with the game's HUD dir.
    if (liveCombo > 1) {
        if (liveCombo > comboShown_) comboPop_ = 1.f;
        comboShown_ = liveCombo;
    }
    comboSlide_ = liveCombo > 1 ? std::min(1.f, comboSlide_ + 4.f / 52.f) : std::max(0.f, comboSlide_ - 1.f / 26.f);
    comboPop_ = std::max(0.f, comboPop_ - 0.12f);
    if (comboSlide_ <= 0) comboShown_ = 0;
    int combo = comboShown_;
    if (combo > 1 && comboSlide_ > 0) {
        // Hotter colour as the combo grows; 12+ pulses red.
        u32 col = combo <= 3 ? kAqua : combo <= 5 ? rgba(0xFF, 0xE0, 0x28) : combo <= 8 ? rgba(0xFF, 0x8C, 0x1E)
                : combo <= 11 ? rgba(0xF0, 0x5A, 0xD2)
                : mergeCol(rgba(0xFF, 0x20, 0x20), kWhite, 0.25 + 0.25 * std::sin(frame * 0.35));
        col |= 0xFF000000u;
        const u32 track = mergeCol(rgba(0xC8, 0x28, 0x28), col, 0.15);  // dark red, a hint of the combo colour
        // The story levels cap combotime at 120 (scrScoreDrawStory); arcade levels count down from 240.
        float t = liveCombo > 1 ? std::clamp((float)gm::getv(gm::G, V_combotime).num() / 120.f, 0.f, 1.f) : 0.f;
        snprintf(buf, sizeof buf, "%dX", combo);
        const int font = fntBig_ >= 0 ? fntBig_ : uiFont();
        float tw, th;
        fonts_->measure(font, buf, tw, th);
        const float ts = 1.15f, textW = tw * ts, barW = 104, barH = 9;
        const float boxW = 8 + barW + 10 + textW + 10, y0 = 4, y1 = kStripH - 2;
        // ease-out slide from past the right edge
        const float e = 1.f - (1.f - comboSlide_) * (1.f - comboSlide_);
        const float x0 = 320 - boxW * e;
        const float cy = (y0 + y1) / 2;
        r.rect(x0, y0, x0 + boxW, y1, kBlack);
        boxRects_.push_back({x0, y0, x0 + boxW, y1});
        const float bx0 = x0 + 8, bx1 = bx0 + barW, by0 = cy - barH / 2, by1 = cy + barH / 2;
        // a stroke around the bar (a dimmed shade of the combo colour), then the track
        r.rect(bx0 - 1, by0 - 1, bx1 + 1, by1 + 1, mergeCol(col, kBlack, 0.6));
        r.rect(bx0, by0, bx1, by1, track);
        if (t > 0) r.rect(bx1 - barW * t, by0, bx1, by1, col);
        // The multiplier: two passes like the game's counters (a darker shade, then the colour), each
        // orbiting 1 px and wobbling +-2 degrees with objEffector's dir; a kill makes it pop.
        double d = frame;
        if (gm::Inst* fx = first(objEffector_)) d = gm::getv(fx, V_dir).num();
        const double rad = M_PI / 180.0;
        const float pop = ts * (1.f + 0.45f * comboPop_ * comboPop_);
        const float tx = bx1 + 10 + textW / 2;
        for (int pass = 0; pass < 2; ++pass) {
            double a = (pass == 0 ? d : d - 180) * rad;
            float ang = (float)(2 * std::cos((d * 1.34 - (pass ? 10 : 0)) * rad));
            u32 c = pass == 0 ? mergeCol(col, kBlack, 0.55) : col;
            fonts_->draw(r, *bank_, font, tx + (float)std::cos(a), cy - (float)std::sin(a), buf, pop, pop, ang, c, 1, 1);
        }
    }
}

void Hud::drawPad(gfx::Renderer& r, u32 frame, const input::Input& in, bool dim) {
    u32 edge = dim ? rgba(0x3A, 0x26, 0x50) : alpha(kAqua, 0x90);
    const float px = padX_, py = padY_, pr = padR_;
    disc(r, px, py, pr, rgba(0x1A, 0x08, 0x2A, 0x60), rgba(0x08, 0x02, 0x12, 0xA0));
    ring(r, px, py, pr - 1, pr + 1, edge, edge);
    if (dim) return;
    ring(r, px, py, pr * 0.45f - 0.5f, pr * 0.45f + 0.5f, alpha(edge, 0x40), alpha(edge, 0x40), 48);
    const float tick = pr < 60 ? 7.f : 12.f;
    for (int k = 0; k < 4; ++k) {
        float a = k * (float)M_PI / 2;
        r.line(px + (pr - tick) * std::cos(a), py + (pr - tick) * std::sin(a),
               px + (pr - 4) * std::cos(a), py + (pr - 4) * std::sin(a), 1.5f, alpha(edge, 0x70));
    }
    // aim marker: the game's own cursor sprite
    float k = pr / std::max(1.f, in.settings.distMax);
    float cx = px + std::clamp(in.cursorX * k, -pr, pr);
    float cy = py + std::clamp(in.cursorY * k, -pr, pr);
    r.line(px, py, cx, cy, 1.5f, alpha(in.touchOnPad ? kFuchsia : kAqua, 0x50));
    int aim = sprCursor_ >= 0 ? sprCursor_ : sprAim_;  // the game's mouse cursor
    const float cs = pr < 60 ? 1.5f : 2.f;
    if (aim >= 0) bank_->emit(r, aim, (int)(frame / 3), cx, cy, cs, cs, 0, 0xFFFFFFFF);
}

void Hud::drawMaskHint(gfx::Renderer& r, u32 frame, const input::Input& in) {
    (void)frame;
    std::string wear = buttonName(in.effective, input::Execute);
    text(r, uiFont(), kPadX, kPadY - 18, "PICK A MASK", 0.85f, rgba(0xC8, 0xB8, 0xE0), 1);
    std::string hint = "CIRCLE PAD  CHOOSE   " + wear + "  WEAR";
    text(r, uiFont(), kPadX, kPadY + 8, hint.c_str(), 0.6f, rgba(0xA8, 0x9C, 0xC0), 1);
}

void Hud::drawRestart(gfx::Renderer& r, u32 frame, const input::Input& in) {
    (void)r; (void)frame; (void)in;  // no bottom-screen restart button (the top screen shows the prompt)
}

void Hud::drawFooter(gfx::Renderer& r, u32 frame) {
    (void)frame;
    if (!audio::musicPlaying() || audio::status().track.empty()) return;
    r.rect(0, kFootY, 320, 240, alpha(kBlack, 0x90));
    std::string line = upper(audio::status().track);
    text(r, uiFont(), 160, kFootY + 3, line.c_str(), 0.6f, rgba(0x8A, 0x7C, 0xA0), 1);
}

void Hud::drawOverlay(gfx::Renderer& r, u32 frame) {
    (void)frame;
    // The scanline tile darkens, which can't show on the pure black UI boxes: give the boxes the same
    // CRT striping with faint light lines on every other row (over their text too).
    scanBoxes(r);
    if (sprScanlines_ >= 0) {  // the game's scanline tile, light
        const assets::SpriteRec& sl = bank_->sprite(sprScanlines_);
        for (int ty = 0; ty < 240; ty += sl.h)
            for (int tx = 0; tx < 320; tx += sl.w)
                bank_->emit(r, sprScanlines_, 0, tx + sl.xorig, ty + sl.yorig, 1, 1, 0, 0x30FFFFFF);
    }
}


// ---------------------------------------------------------------------------------------------
// Menus: the bottom screen is the top screen's reflection, as if the scene stood over water at the
// hinge. The lower half of the finished top frame (copied by main) is mirrored, offset 40 px so it
// lines up with the physical position of the bottom screen, stretched, rippled and faded to black.
// Scanlines and, in menu rooms, a faint control hint.
void Hud::drawMenu(gfx::Renderer& r, u32 frame, const input::Input& in) {
    r.rect(0, 0, 320, 240, kBlack);
    if (reflect_) {
        r.setTexture(reflect_);
        const int strips = 48;
        const float t = frame * 0.05f;
        for (int k = 0; k < strips; ++k) {
            float y0 = k * 240.f / strips, y1 = (k + 1) * 240.f / strips;
            // screen row sy = 239 - by/2 -> framebuffer column fx = by/2 -> u = fx/128
            // bottom-screen row by mirrors framebuffer column skip + by * (120 - skip) / 240
            const float span = (120.f - reflectSkip_) / 240.f;
            float u0 = (reflectSkip_ + y0 * span) / 128.f, u1 = (reflectSkip_ + y1 * span) / 128.f;
            float dx = std::sin(y0 * 0.12f + t) * (0.6f + y0 * 0.015f);
            // screen column sx = bx + 40 -> framebuffer row fy -> v = 1 - fy/512
            float vl = 1.f - (40.f + dx) / 512.f, vr = 1.f - (360.f + dx) / 512.f;
            const float p[8] = {0, y0, 320, y0, 0, y1, 320, y1};
            const float uv[8] = {u0, vl, u0, vr, u1, vl, u1, vr};
            auto shade = [](float by) {
                float f = 1.f - by / 240.f, k = 0.05f + 0.72f * f * std::sqrt(f);
                return rgba((u8)(230 * k), (u8)(238 * k), (u8)(255 * k));
            };
            const u32 c[4] = {shade(y0), shade(y0), shade(y1), shade(y1)};
            r.quadUVC(p, uv, c);
        }
    }
    drawOverlay(r, frame);
    (void)in;
}

// ---------------------------------------------------------------------------------------------
// Pause panel: SETTINGS / CONTROLS tabs, shown while the game's own pause menu is on the top screen.
// Text is the game's Justice Solid face (fntPointShow) at about 12 px so it reads on the 3DS.
namespace {

constexpr float kTabH = 30, kRowY0 = 36, kSetRowH = 28, kCtlRowH = 36, kValX = 176, kValMid = 248;
constexpr float kGridY0 = kRowY0 + kSetRowH;  // CONTROLS: the layout row, then the remap grid
constexpr int kTabGame = 0, kTabAim = 1, kTabControls = 2, kTabDev = 3;
constexpr int kLayoutRow = 100;               // flashRow_ value for the CONTROLS tab's layout row

// One list per settings tab, so a tab is just which settings it shows and in what order.
enum SettingId { SetScreen, SetVolume, SetPerf, SetAimPad, SetSmoothing, SetAssist, SetFollow, SetDeadzone, SetLayout };
const SettingId kGameRows[] = {SetScreen, SetVolume, SetPerf};
const SettingId kAimRows[] = {SetAimPad, SetSmoothing, SetAssist, SetFollow, SetDeadzone};
const SettingId* tabRows(int tab, int& n) {
    if (tab == kTabGame) { n = (int)(sizeof kGameRows / sizeof kGameRows[0]); return kGameRows; }
    n = (int)(sizeof kAimRows / sizeof kAimRows[0]);
    return kAimRows;
}
constexpr float kTabScale = 0.85f;              // fntMenu, the font of the top-screen pause items
constexpr float kUiScale = 0.75f;               // fntPointShow rows and values
constexpr float kExitX0 = 196, kExitY0 = 208, kExitX1 = 314, kExitY1 = 236;

const input::Action kRemap[] = {input::Attack, input::PickUp,  input::Execute, input::LockOn,
                                input::LookFar, input::Restart, input::Pause};
constexpr int kRemapCount = sizeof kRemap / sizeof kRemap[0];
const char* const kRemapLabel[] = {"ATTACK", "PICK UP", "EXECUTE", "LOCK ON", "LOOK FAR", "RESTART", "PAUSE"};

struct KeyLabel { const char* name; u32 mask; };
const KeyLabel kKeyLabels[] = {
    {"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"L", KEY_L}, {"R", KEY_R},
    {"ZL", KEY_ZL}, {"ZR", KEY_ZR}, {"START", KEY_START}, {"SELECT", KEY_SELECT},
    {"D-UP", KEY_DUP}, {"D-DOWN", KEY_DDOWN}, {"D-LEFT", KEY_DLEFT}, {"D-RIGHT", KEY_DRIGHT},
};
constexpr u32 kRemapKeys = KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_START |
                           KEY_SELECT | KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT;

std::string maskLabel(u32 m) {
    std::string s;
    for (const KeyLabel& k : kKeyLabels)
        if (m & k.mask) s += (s.empty() ? "" : " / ") + std::string(k.name);
    return s.empty() ? "-" : s;
}

} // namespace

void Hud::attach(Settings* settings, gfx::Camera* cam, const char* settingsPath, const char* controlsPath) {
    settings_ = settings;
    cam_ = cam;
    settingsPath_ = settingsPath;
    controlsPath_ = controlsPath;
}

void Hud::commit(input::Input& in) {
    if (!settings_) return;
    if (cam_) settings_->apply(in, *cam_);
    if (settingsPath_) settings_->save(settingsPath_);
    if (controlsPath_) in.bindings.save(controlsPath_);
}

void Hud::changeSetting(int id, int dir, input::Input& in) {
    Settings& s = *settings_;
    descSetting_ = id;
    switch (id) {
        case SetScreen: s.scale = (s.scale + dir + 3) % 3; break;
        case SetSmoothing: s.smoothing = (s.smoothing + dir + 3) % 3; break;
        case SetAssist: s.assist = (s.assist + dir + 3) % 3; break;  // OFF / LOCK-ON / MAGNET
        case SetFollow: s.followMove = !s.followMove; break;
        case SetDeadzone: s.deadzonePct = std::clamp(s.deadzonePct + dir * 5, 5, 45); break;
        case SetVolume: s.volumePct = std::clamp(s.volumePct + dir * 10, 0, 100); break;
        case SetPerf: s.perfInfo = !s.perfInfo; break;
        case SetAimPad: s.aimPad = 1 - s.aimPad; break;
        case SetLayout: s.layout = 1 - s.layout; break;
    }
    commit(in);
}

void Hud::pauseTouch(int x, int y, input::Input& in) {
    if (y < kTabH) {
        const int n = settings_ && settings_->devUnlocked ? 4 : 3;
        tab_ = std::clamp(x * n / 320, 0, n - 1);
        listen_ = -1;
        return;
    }
    if (tab_ == kTabDev) {  // DEV: three action rows, then the read-only exit report
        int row = (int)((y - kRowY0) / kSetRowH);
        if (y < kRowY0 || row > 5) return;
        if (row == 0) devtools::requestKillAll();
        else if (row == 1) devtools::requestGoToExit();
        else if (settings_) {
            if (row == 2) settings_->devLine = !settings_->devLine;
            if (row == 3) settings_->drawBase = !settings_->drawBase;
            if (row == 4) settings_->goreCached = !settings_->goreCached;
            if (row == 5) settings_->godMode = !settings_->godMode;
            commit(in);
        }
        flashRow_ = row;
        flashUntil_ = frame_ + 8;
        return;
    }
    if (tab_ == kTabGame || tab_ == kTabAim) {
        int n = 0;
        const SettingId* ids = tabRows(tab_, n);
        int row = (int)((y - kRowY0) / kSetRowH);
        if (y < kRowY0 || row >= n || !settings_) return;
        changeSetting(ids[row], x >= kValX && x < kValMid ? -1 : 1, in);
        flashRow_ = row;
    } else if (y >= kRowY0 && y < kGridY0) {  // CONTROLS: layout row
        if (!settings_) return;
        listen_ = -1;
        changeSetting(SetLayout, 1, in);
        flashRow_ = kLayoutRow;
    } else {
        int row = (int)((y - kGridY0) / kCtlRowH), col = x < 160 ? 0 : 1;
        if (y < kGridY0 || row >= 4) return;
        int idx = row * 2 + col;
        flashRow_ = idx;
        if (idx < kRemapCount) {
            listen_ = listen_ == idx ? -1 : idx;  // tap again to cancel
        } else {                                   // last cell: reset defaults
            listen_ = -1;
            in.bindings.defaults();
            commit(in);
        }
    }
    flashUntil_ = frame_ + 8;
}

bool Hud::floorFocus(float& x, float& y) const {
    Mode m = mode();
    if (m != Play && m != MaskSelect && m != Dead) return false;
    gm::Inst* p = first(objPlayer_);
    if (!p && objPlayerDead_ >= 0) p = first(objPlayerDead_);
    if (!p) return false;
    x = (float)p->x;
    y = (float)p->y;
    return true;
}

bool Hud::isMenuRoom() const {
    int room = gm::currentRoom();
    if (room < 0 || room >= (int)names_->section("rooms").size()) return false;
    const std::string& rn = names_->section("rooms")[room];
    for (const char* k : {"Menu", "Select", "Controls", "Option", "Leader"})
        if (rn.find(k) != std::string::npos) return true;
    return false;
}

Hud::Mode Hud::mode() const {
    if ((objPause_ >= 0 && first(objPause_)) || (objPauseUpd_ >= 0 && first(objPauseUpd_))) return Paused;
    for (int o : cutsceneObjs_) if (first(o)) return Cutscene;
    if (objMaskMenu_ >= 0 && first(objMaskMenu_)) return MaskSelect;
    if (objPlayerDead_ >= 0 && first(objPlayerDead_) && !first(objPlayer_)) return Dead;
    if (!first(objPlayer_)) return isMenuRoom() ? Menu : Cutscene;  // splash and story rooms: black
    return Play;
}

TouchActions Hud::handleTouch(input::Raw& raw, input::Input& in) {
    TouchActions out;
    Mode m = mode();
    in.settings.touchAim = (m == Play);  // the pad aims only during play
    const bool corner = settings_ && settings_->aimPad == 1;
    padX_ = corner ? kCornerX : kPadX;
    padY_ = corner ? kCornerY : kPadY;
    padR_ = corner ? kCornerR : kPadR;
    in.settings.padCx = padX_;
    in.settings.padCy = padY_;
    in.settings.padR = padR_;
    // Swapped layout only while playing: menus, mask select and dialogue keep the Circle Pad and A.
    in.settings.swapMoveAim = settings_ && settings_->layout == 1 && m == Play;
    bool down = raw.touching && !touchHeld_;
    if (raw.touching) { lastTouchX_ = (float)raw.touchX; lastTouchY_ = (float)raw.touchY; }
    touchHeld_ = raw.touching;
    restartDown_ = false;

    u32 keys = raw.keys, newKeys = keys & ~prevKeys_ & kRemapKeys;
    prevKeys_ = keys;
    if (m != Paused) listen_ = -1;
    if (listen_ >= 0 && newKeys) {
        u32 k = newKeys & (~newKeys + 1);  // lowest newly pressed button
        input::Action a = kRemap[listen_];
        u32 old = in.bindings.mask[a];
        for (int i = 0; i < input::ActionCount; ++i) {
            if (i == a || !(in.bindings.mask[i] & k)) continue;
            in.bindings.mask[i] &= ~k;
            if (!in.bindings.mask[i]) in.bindings.mask[i] = old & ~k;  // swap so nothing is left unbound
        }
        in.bindings.mask[a] = k;
        listen_ = -1;
        swallow_ = true;
        commit(in);
    }
    if (swallow_ && !keys) swallow_ = false;
    // Hidden DEV tab: hold L + R and press SELECT on the pause screen to show or hide it.
    if (m == Paused && settings_ && listen_ < 0 && (newKeys & KEY_SELECT) && (keys & KEY_L) && (keys & KEY_R)) {
        settings_->devUnlocked = !settings_->devUnlocked;
        tab_ = settings_->devUnlocked ? kTabDev : 0;
        commit(in);
    }
    if (listen_ >= 0 || swallow_) raw.keys = 0;  // remap keys never reach the game

    const bool puzzle = objPuzzle_ >= 0 && first(objPuzzle_);  // the touch screen is the puzzle's mouse
    if (m == Paused && down && !puzzle) pauseTouch(raw.touchX, raw.touchY, in);
    if (m == Paused && puzzle && raw.touching && raw.touchX >= kPuzzleBackX0 && raw.touchX < kPuzzleBackX1 &&
        raw.touchY >= kPuzzleBackY0 && raw.touchY < kPuzzleBackY1)
        out.escape = true;
    // Seamless resume: once the game's pause object switches to resuming (on = 0, not quitting),
    // skip its ~20-frame fade-out of the tinted freeze-frame so play returns within two frames.
    if (m == Paused) {
        gm::Inst* p = first(objPause_);
        if (!p && objPauseUpd_ >= 0) p = first(objPauseUpd_);
        // Wait for the confirming button to be released, so the press that chose Resume doesn't
        // also reach the restored level (A is execute there).
        if (p && raw.keys == 0 && gm::getv(p, V_on).num() == 0 && gm::getv(p, V_fade).num() == 0) {
            if (gm::getv(p, V_blacky).num() > 0.05) gm::setv(p, V_blacky, gm::Value(0.05));
            gm::setv(p, V_blur, gm::Value(0.0));
            gm::setv(p, V_factor, gm::Value(0.0));
        }
    }
    if (m != Paused) { exitArmedUntil_ = 0; menuRequested_ = false; }
    // MAIN MENU: run the game's own Quit (select Quit, fade = 1), as if chosen on the top-screen
    // pause menu, once the pause has fully faded in (on = 1).
    if (m == Paused && menuRequested_) {
        gm::Inst* p = first(objPause_);
        if (!p && objPauseUpd_ >= 0) p = first(objPauseUpd_);
        if (p && gm::getv(p, V_on).num() == 1 && gm::getv(p, V_fade).num() == 0) {
            // Quit: item 2 in objPause, item 3 in objPauseUpdated (Resume, Puzzle, Restart, Quit)
            gm::setv(p, V_select, gm::Value(p->object == objPauseUpd_ ? 3.0 : 2.0));
            gm::setv(p, V_fade, gm::Value(1.0));
            menuRequested_ = false;
        }
    }
    // A also clicks while text is up and in the story scenes (apartment, hospital), where the
    // original advances and interacts with the mouse button and there is nothing to attack.
    bool story = false;
    for (int o : storyPlayers_) story |= first(o) != nullptr;
    out.cutscene = m == Cutscene || story;
    // Mask select listens for W/S (the circle pad); let the D-pad choose masks too.
    if (m == MaskSelect) {
        out.maskPrev = (raw.keys & KEY_DUP) != 0;
        out.maskNext = (raw.keys & KEY_DDOWN) != 0;
    }
    // B goes back in menus (the game's menus go back on Escape). On the title's top level Escape
    // means "Exit Game", so B does nothing there.
    if (m == Menu) {
        bool titleRoot = false;
        for (int o : titleObjs_)
            if (gm::Inst* t = first(o)) titleRoot |= gm::getv(t, V_level).inum() == 0;
        out.menuBack = !titleRoot;
    }
    return out;
}

// Options panel in the game's neon UI: a black backdrop like the pause screen above, a black tab bar
// whose hot slab glides to the active tab (tab names as pause-menu items), rows as slanted strips that
// slide in staggered when a tab opens, values on slanted black slabs in the points counters' cycling
// colours, pulsing aqua arrows, a hot-pink flash on the touched row, remap cards, scanlines over all.
namespace {
std::string maskIcons(u32 m) {  // the bound buttons as inline icons (tools/make_buttons.py codes)
    static const struct { u32 mask; char code; } kIcons[] = {
        {KEY_A, 1}, {KEY_B, 2}, {KEY_X, 3}, {KEY_Y, 4}, {KEY_L, 5}, {KEY_R, 6}, {KEY_ZL, 7}, {KEY_ZR, 8},
        {KEY_START, 9}, {KEY_SELECT, 10}, {KEY_DUP, 11}, {KEY_DDOWN, 12}, {KEY_DLEFT, 13}, {KEY_DRIGHT, 14}};
    std::string out;
    for (const auto& k : kIcons)
        if (m & k.mask) { if (!out.empty()) out += "  "; out += std::string(1, (char)27) + k.code; }
    return out.empty() ? "-" : out;
}
}  // namespace

namespace {
// A slanted slab (top edge shifted right by `skew`), the panel's basic shape: rows, value boxes, tabs.
void slab(gfx::Renderer& r, float x0, float y0, float x1, float y1, float skew, u32 top, u32 bottom) {
    const float xy[8] = {x0 + skew, y0, x1 + skew, y0, x0, y1, x1, y1};
    const u32 c[4] = {top, top, bottom, bottom};
    r.quad4(xy, c);
}
float easeOut(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return 1.f - (1.f - t) * (1.f - t) * (1.f - t);
}
}  // namespace

namespace {
// One short line on what a setting's current value does (shown after it is changed).
const char* describe(int id, const Settings& st) {
    switch (id) {
        case SetScreen: return st.scale == 0 ? "PIXEL PERFECT, SHOWS LESS" : st.scale == 2 ? "WHOLE VIEW, WITH BORDERS"
                                                                                       : "FILLS THE WHOLE SCREEN";
        case SetVolume: return "MUSIC AND SOUND EFFECTS";
        case SetPerf: return st.perfInfo ? "FRAME TIMES ON THE TOP SCREEN" : "NO FRAME TIMES";
        case SetAimPad: return st.aimPad == 1 ? "SMALL PAD, BOTTOM RIGHT" : "BIG PAD IN THE MIDDLE";
        case SetSmoothing: return st.smoothing == 0 ? "AIM MOVES INSTANTLY" : st.smoothing == 2 ? "STEADIER, SLOWER AIM"
                                                                                               : "LIGHT SMOOTHING";
        case SetAssist: return st.assist == 0 ? "NO AIM HELP" : st.assist == 2 ? "AIM PULLS TOWARD ENEMIES"
                                                                               : "HELP ONLY WHILE LOCKED ON";
        case SetFollow: return st.followMove ? "AIM TURNS WHERE YOU WALK" : "AIM STAYS WHERE YOU LEFT IT";
        case SetDeadzone: return "HIGHER IGNORES STICK DRIFT";
        case SetLayout: return st.layout == 1 ? "ABXY MOVE, PAD AIMS, D-PAD EXECUTES" : "PAD MOVES, C-STICK AIMS";
    }
    return nullptr;
}
}  // namespace

void Hud::drawPause(gfx::Renderer& r, u32 frame, const input::Input& in) {
    const u32 label = rgba(0xF2, 0xEE, 0xF6), faint = rgba(0x9A, 0x88, 0xB0);
    const float rs = 0.6f, rad = (float)M_PI / 180.f;
    // Grid: 8 px screen margins; strips and cards keep their slant inside them.
    constexpr float kM = 8, kSkew = 6, kCapY = 218;
    const char* tabs[4] = {"GAME", "AIM", "CONTROLS", "DEV"};
    const bool devTab = settings_ && settings_->devUnlocked;
    if (!devTab && tab_ == kTabDev) tab_ = kTabGame;
    const int nTabs = devTab ? 4 : 3;
    const float tabW = 320.f / nTabs;
    if (tab_ != shownTab_) { shownTab_ = tab_; tabFrame_ = frame; descSetting_ = -1; }  // rows slide in again
    const float since = (float)(frame - tabFrame_);
    float lw, lineH;
    fonts_->measure(uiFont(), "A", lw, lineH);
    auto midY = [&](float y0, float y1, float sc) { return (y0 + y1) / 2 - lineH * sc / 2; };  // text top, centred

    r.rect(0, 0, 320, 240, kBlack);  // plain black, like the game's pause screen above

    // ---- tab bar: black band, a hot slab gliding under the active tab, names centred in their cells ----
    r.rect(0, 0, 320, kTabH, kBlack);
    const int menuFont = fntMenu_ >= 0 ? fntMenu_ : uiFont();
    float widest = 1, tabH = 1;
    for (int t = 0; t < nTabs; ++t) {
        float w, h;
        fonts_->measure(menuFont, tabs[t], w, h);
        widest = std::max(widest, w);
        tabH = h;
    }
    const float tabScale = std::min(0.6f, (tabW - 22) / widest);  // the longest name keeps 11 px each side
    const float target = tab_ * tabW;
    if (tabHiX_ < 0) tabHiX_ = target;
    tabHiX_ += (target - tabHiX_) * 0.3f;
    slab(r, tabHiX_ + 4, 4, tabHiX_ + tabW - 4 - 4, kTabH - 4, 4, rgba(0x9A, 0x00, 0x7A), rgba(0x4A, 0x00, 0x46));
    for (int t = 0; t < nTabs; ++t)  // equal-width cells, matching pauseTouch's hit test
        menuText(r, frame, tabs[t], (t + 0.5f) * tabW + 1, (kTabH - tabH * tabScale) / 2, tabScale, tab_ == t, 1);
    const float glow = 0.5f + 0.5f * std::cos(frame * 3.f * rad);
    r.rect(0, kTabH, 320, kTabH + 1, mergeCol(kFuchsia, kAqua, glow));
    r.rect(0, kTabH + 1, 320, kTabH + 2, alpha(kFuchsia, 0x40));

    const bool flash = frame < flashUntil_;
    const float flashK = flash ? (flashUntil_ - frame) / 8.f : 0.f;
    // value text in the points counters' two cycling colours, on a slanted black slab
    auto value = [&](const char* s, float x0, float y0, float x1, float y1, float sc, float wobble) {
        slab(r, x0, y0, x1, y1, 5, kBlack, kBlack);
        const double d = frame;
        const u32 c2 = mergeCol(mergeCol(kAqua, kFuchsia, 0.5 + 0.5 * std::cos(d * 2.32 * rad)), kWhite,
                                0.5 + 0.5 * std::cos(d * 3 * rad));
        const u32 c1 = mergeCol(kMaroon, mergeCol(kAqua, kFuchsia, 0.5 - 0.5 * std::cos(d * 2.32 * rad)),
                                0.75 + 0.25 * std::cos(d * 3 * rad));
        const float cx = (x0 + x1) / 2 + 2.5f, ty = midY(y0, y1, sc);  // +half the slant: optical centre
        const float ang = wobble * std::cos((float)d * 1.34f * rad);
        fonts_->draw(r, *bank_, uiFont(), cx + 1, ty + 1, s, sc, sc, ang, c1, 1, 0);
        fonts_->draw(r, *bank_, uiFont(), cx, ty, s, sc, sc, ang, c2, 1, 0);
    };
    // One settings row: a slanted strip sliding in from the left (staggered), label with a maroon
    // shadow, < value > on the right; a touched row flashes hot pink and nudges its arrows.
    auto row = [&](int i, const char* name, const char* val, bool arrows, bool hot) {
        const float y0 = kRowY0 + i * kSetRowH + 2, y1 = y0 + kSetRowH - 4;
        const float t = easeOut((since - i * 2.f) / 12.f), dx = (1.f - t) * -330.f;
        const u32 stripTop = hot ? mergeCol(rgba(0x16, 0x04, 0x22), kHot, flashK * 0.7f) : rgba(0x16, 0x04, 0x22, 0xE0);
        slab(r, kM + dx, y0, 320 - kM - kSkew + dx, y1, kSkew, stripTop, alpha(kBlack, 0xE8));
        slab(r, kM + dx, y0, kM + 3 + dx, y1, kSkew, hot ? kWhite : kHot, hot ? kHot : kMaroon);  // accent edge
        text(r, uiFont(), kM + 14 + dx, midY(y0, y1, rs), name, rs, label);
        const float vx0 = 192, vx1 = 280;  // value slab; the arrows sit centred in the gaps either side
        if (arrows) {
            const float pulse = 1.5f * std::sin(frame * 6.f * rad), nudge = hot ? 3.f * flashK : 0.f;
            const u32 ac = mergeCol(kAqua, kWhite, 0.5f + 0.5f * std::sin(frame * 6.f * rad));
            plain(r, "<", vx0 - 8 + dx - pulse - nudge, midY(y0, y1, rs), rs, ac, 1);
            plain(r, ">", vx1 + 16 + dx + pulse + nudge, midY(y0, y1, rs), rs, ac, 1);
        }
        value(val, vx0 + dx, y0 + 3, vx1 + dx, y1 - 3, rs, hot ? 3.f : 1.f);
    };
    // A short caption strip, always in the same place at the bottom.
    auto caption = [&](const char* s, u32 c) {
        if (!s) return;
        const float sc = 0.45f;
        float tw, th;
        fonts_->measure(uiFont(), s, tw, th);
        const float w = tw * sc + 20, x0 = 160 - w / 2 - 2, y0 = kCapY - 3, y1 = kCapY + lineH * sc + 3;
        slab(r, x0, y0, x0 + w, y1, 4, kBlack, kBlack);
        plain(r, s, 160, kCapY, sc, c, 1);
    };

    if ((tab_ == kTabGame || tab_ == kTabAim) && settings_) {
        const Settings& st = *settings_;
        char dz[16], vol[16];
        snprintf(dz, sizeof dz, "%d%%", st.deadzonePct);
        snprintf(vol, sizeof vol, "%d%%", st.volumePct);
        int n = 0;
        const SettingId* ids = tabRows(tab_, n);
        for (int i = 0; i < n; ++i) {
            const char* name = "";
            const char* val = "";
            switch (ids[i]) {  // the tab already says AIM, so its rows don't repeat it
                case SetScreen: name = "SCREEN"; val = scaleLabel(st.scale); break;
                case SetVolume: name = "VOLUME"; val = vol; break;
                case SetPerf: name = "PERFORMANCE"; val = st.perfInfo ? "ON" : "OFF"; break;
                case SetAimPad: name = "TOUCH PAD"; val = aimPadLabel(st.aimPad); break;
                case SetSmoothing: name = "SMOOTHING"; val = smoothingLabel(st.smoothing); break;
                case SetAssist: name = "ASSIST"; val = assistLabel(st.assist); break;
                case SetFollow: name = "FOLLOW MOVE"; val = st.followMove ? "ON" : "OFF"; break;
                case SetDeadzone: name = "DEADZONE"; val = dz; break;
                case SetLayout: break;
            }
            row(i, name, val, true, flash && flashRow_ == i);
        }
        caption(descSetting_ >= 0 ? describe(descSetting_, st) : "TAP A SETTING TO CHANGE IT",
                descSetting_ >= 0 ? label : faint);
    } else if (tab_ == kTabDev) {
        const devtools::Blockers& bl = devtools::blockers();
        const bool queued = devtools::pending();
        const char* names[6] = {"KILL ALL ENEMIES", "GO TO EXIT", "LIVE EXIT LINE", "DRAW OFFSETS", "GORE", "GOD MODE"};
        const char* vals[6] = {queued ? "ON RESUME" : "TAP", queued ? "ON RESUME" : "TAP",
                               settings_ && settings_->devLine ? "ON" : "OFF",
                               settings_ && settings_->drawBase ? "BASE" : "INDEX",
                               settings_ && !settings_->goreCached ? "PER FRAME" : "CACHED",
                               settings_ && settings_->godMode ? "ON" : "OFF"};
        for (int i = 0; i < 6; ++i) row(i, names[i], vals[i], false, flash && flashRow_ == i);
        float y = kRowY0 + 6 * kSetRowH + 1;
        plain(r, bl.valid ? "EXIT IS WAITING FOR" : "NO LEVEL RUNNING", kM + 6, y, 0.5f, faint);
        if (bl.valid) {
            char line[3][64];
            snprintf(line[0], sizeof line[0], "ENEMIES %d   KNOCKED OUT %d   WAITERS ETC %d", bl.enemy, bl.knocked, bl.misc);
            snprintf(line[1], sizeof line[1], "FAT MEN %d   BOSSES %d   FILES %d   SHOTS %d", bl.fatAlive,
                     bl.boss + bl.bossgun, bl.files, bl.ebullet);
            snprintf(line[2], sizeof line[2], "LEVEL DONE %d   ELEVATORS OPEN %d OF %d", bl.done, bl.elevatorsOpen,
                     bl.elevators);
            for (int i = 0; i < 3; ++i) plain(r, line[i], kM + 6, y + 12 + i * 12, 0.45f, label);
        }
    } else if (tab_ == kTabControls) {
        const bool swapped = settings_ && settings_->layout == 1;
        row(0, "LAYOUT", layoutLabel(swapped ? 1 : 0), true, flash && flashRow_ == kLayoutRow);
        // remap grid: slanted cards in two columns with an 8 px gutter, sliding in after the layout row
        constexpr float kGutter = 8, kColW = (320 - 2 * kM - kGutter) / 2;
        for (int idx = 0; idx < 8; ++idx) {
            const int rw = idx / 2, col = idx % 2;
            const float t = easeOut((since - 2.f - idx * 1.5f) / 12.f), dx = (1.f - t) * (col ? 200.f : -200.f);
            const float x0 = kM + col * (kColW + kGutter) + dx, x1 = x0 + kColW - 5;
            const float y0 = kGridY0 + rw * kCtlRowH + 2, y1 = y0 + kCtlRowH - 4;
            const bool listening = listen_ == idx, hot = listening || (flash && flashRow_ == idx);
            const float beat = listening ? 0.5f + 0.5f * std::sin(frame * 12.f * rad) : (hot ? flashK : 0.f);
            if (idx < kRemapCount) {
                slab(r, x0, y0, x1, y1, 5, mergeCol(rgba(0x16, 0x04, 0x22), kHot, beat * 0.6f), alpha(kBlack, 0xE8));
                slab(r, x0, y0, x0 + 3, y1, 5, hot ? kWhite : kAqua, hot ? kHot : alpha(kAqua, 0x40));
                plain(r, kRemapLabel[idx], x0 + 13, y0 + 4, 0.45f, faint);
                if (listening)
                    text(r, uiFont(), x0 + 13, y0 + 15, "PRESS A BUTTON", 0.55f, (frame / 10) & 1 ? kFuchsia : label);
                else
                    plain(r, maskIcons(in.bindings.mask[kRemap[idx]]).c_str(), x0 + 13, y0 + 14, 0.8f, label);
            } else {  // RESET: a solid red button, white text, centred in its card
                const float bx0 = x0 + 28, bx1 = x1 - 28, by0 = y0 + 5, by1 = y1 - 5;
                slab(r, bx0, by0, bx1, by1, 5, mergeCol(rgba(0xB0, 0x10, 0x40), kHot, beat), kMaroon);
                text(r, uiFont(), (bx0 + bx1) / 2 + 2.5f, midY(by0, by1, 0.55f), "RESET", 0.55f, kWhite, 1);
            }
        }
        const char* cap = listen_ >= 0 ? "TAP THE CARD AGAIN TO CANCEL"
                          : descSetting_ == SetLayout && settings_ ? describe(SetLayout, *settings_)
                                                                   : "TAP AN ACTION, THEN PRESS A BUTTON";
        caption(cap, descSetting_ == SetLayout && listen_ < 0 ? label : faint);
    }
    drawOverlay(r, frame);  // scanlines and noise over everything
}

} // namespace ui
