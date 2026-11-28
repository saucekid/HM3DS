#pragma once

#include <3ds/types.h>

#include <string>
#include <vector>

#include "assets/sprites.h"
#include "gfx/renderer.h"

// GameMaker fonts extracted to romfs:/data/fonts.bin (pre-rendered glyphs on core atlas pages).
namespace assets {

class FontBank {
public:
    bool load(const char* path);
    int count() const { return (int)fonts_.size(); }
    // GM-style text: '#' or '\n' starts a new line ("\#" is a literal '#'); halign/valign 0/1/2;
    // scaled and rotated (degrees, CCW) about (x, y).
    void draw(gfx::Renderer& r, SpriteBank& bank, int font, float x, float y, const std::string& text,
              float xs, float ys, float angleDeg, u32 color, int halign, int valign) const;
    void measure(int font, const std::string& text, float& w, float& h) const;
    // Button icons: "" + code byte in text draws that icon (sprite) at the line's height.
    // Called once at start-up with the bank's hm3dsBtnNN sprites (tools/make_buttons.py).
    void setButtons(const SpriteBank& bank);
    static constexpr char kButtonMark = '';

private:
    struct Glyph { u16 ch, x, y, w, h; s16 shift, offset; };
    struct Font {
        std::string name;
        u16 page, x, y, size;
        int lineHeight = 0;
        std::vector<Glyph> glyphs;  // indexed by char code (w = 0 if missing)
    };
    const Font* font(int i) const;
    static void lines(const std::string& text, std::vector<std::string>& out);
    float lineWidth(const Font& f, const std::string& line) const;

    float buttonAdvance(const Font& f, int code) const;  // 0 if no icon for the code

    std::vector<Font> fonts_;
    std::vector<int> buttonSprite_;   // by code; -1 = none
    std::vector<float> buttonW_, buttonH_;
};

} // namespace assets
