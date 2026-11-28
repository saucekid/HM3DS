#include "assets/fonts.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace assets {

bool FontBank::load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    struct { char magic[4]; u16 version, count; } __attribute__((packed)) h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, "HMFN", 4) == 0 && h.version == 1;
    for (int i = 0; ok && i < h.count; ++i) {
        struct { char name[32]; u16 page, x, y, size, nglyphs; } __attribute__((packed)) fr;
        ok = fread(&fr, sizeof fr, 1, f) == 1;
        if (!ok) break;
        Font font;
        font.name = std::string(fr.name, strnlen(fr.name, 32));
        font.page = fr.page; font.x = fr.x; font.y = fr.y; font.size = fr.size;
        font.glyphs.assign(256, Glyph{});
        for (int g = 0; g < fr.nglyphs && ok; ++g) {
            Glyph gl;
            ok = fread(&gl, sizeof gl, 1, f) == 1;
            if (ok && gl.ch < 256) {
                font.glyphs[gl.ch] = gl;
                font.lineHeight = std::max(font.lineHeight, (int)gl.h);
            }
        }
        fonts_.push_back(std::move(font));
    }
    fclose(f);
    return ok;
}

const FontBank::Font* FontBank::font(int i) const {
    if (fonts_.empty()) return nullptr;
    return &fonts_[(i >= 0 && i < (int)fonts_.size()) ? i : 0];  // GM falls back to a default font
}

void FontBank::lines(const std::string& text, std::vector<std::string>& out) {
    out.assign(1, "");
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '\\' && i + 1 < text.size() && text[i + 1] == '#') { out.back() += '#'; ++i; continue; }
        if (c == '#' || c == '\n') { out.emplace_back(); continue; }
        if (c == '\r') continue;
        out.back() += c;
    }
}

void FontBank::setButtons(const SpriteBank& bank) {
    buttonSprite_.assign(32, -1);
    buttonW_.assign(32, 0);
    buttonH_.assign(32, 0);
    for (int code = 1; code < 32; ++code) {
        char name[16];
        snprintf(name, sizeof name, "hm3dsBtn%02d", code);
        int s = bank.find(name);
        if (s < 0) continue;
        buttonSprite_[code] = s;
        buttonW_[code] = bank.sprite(s).w;
        buttonH_[code] = bank.sprite(s).h;
    }
}

// Icon height: the font's capital height, a little over; width keeps the icon's aspect.
static float iconScale(int lineHeight, float iconH) { return iconH > 0 ? lineHeight * 0.95f / iconH : 0; }

float FontBank::buttonAdvance(const Font& f, int code) const {
    if (code <= 0 || code >= (int)buttonSprite_.size() || buttonSprite_[code] < 0) return 0;
    float k = iconScale(f.lineHeight, buttonH_[code]);
    return buttonW_[code] * k + f.lineHeight * 0.1f;
}

float FontBank::lineWidth(const Font& f, const std::string& line) const {
    float w = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        unsigned char c = line[i];
        if (c == (unsigned char)kButtonMark) {
            if (i + 1 < line.size()) w += buttonAdvance(f, (unsigned char)line[++i]);
            continue;
        }
        w += f.glyphs[c].shift;
    }
    return w;
}

void FontBank::measure(int fi, const std::string& text, float& w, float& h) const {
    const Font* f = font(fi);
    w = h = 0;
    if (!f) return;
    std::vector<std::string> ls;
    lines(text, ls);
    for (const auto& l : ls) w = std::max(w, lineWidth(*f, l));
    h = (float)(ls.size() * f->lineHeight);
}

void FontBank::draw(gfx::Renderer& r, SpriteBank& bank, int fi, float x, float y, const std::string& text,
                    float xs, float ys, float angleDeg, u32 color, int halign, int valign) const {
    const Font* f = font(fi);
    if (!f) return;
    C3D_Tex* tex = bank.pageTex(f->page);
    if (!tex) return;
    const PageRec& pg = bank.pageInfo(f->page);
    std::vector<std::string> ls;
    lines(text, ls);
    float total = (float)(ls.size() * f->lineHeight);
    float oy = valign == 1 ? -total / 2 : valign == 2 ? -total : 0;
    float a = angleDeg * (float)M_PI / 180.f, c = std::cos(a), s = std::sin(a);
    r.setTexture(tex);
    for (size_t li = 0; li < ls.size(); ++li) {
        float lw = lineWidth(*f, ls[li]);
        float cx = halign == 1 ? -lw / 2 : halign == 2 ? -lw : 0;
        float cy = oy + li * f->lineHeight;
        const std::string& ln = ls[li];
        for (size_t ci = 0; ci < ln.size(); ++ci) {
            unsigned char ch = ln[ci];
            if (ch == (unsigned char)kButtonMark) {  // button icon, drawn in the text's frame
                if (ci + 1 >= ln.size()) break;
                int code = (unsigned char)ln[++ci];
                float adv = buttonAdvance(*f, code);
                if (adv <= 0) continue;
                int spr = buttonSprite_[code];
                float k = iconScale(f->lineHeight, buttonH_[code]);
                float lx = cx * xs, ly = (cy + (f->lineHeight - buttonH_[code] * k) * 0.5f) * ys;
                // Dark passes (the game's black shadow/outline copies) draw a silhouette.
                u32 r8 = color & 0xFF, g8 = (color >> 8) & 0xFF, b8 = (color >> 16) & 0xFF;
                u32 tint = (r8 + g8 + b8 < 120) ? color : ((color & 0xFF000000u) | 0x00FFFFFFu);
                bank.emit(r, spr, 0, x + lx * c + ly * s, y - lx * s + ly * c, xs * k, ys * k, angleDeg, tint);
                r.setTexture(tex);
                cx += adv;
                continue;
            }
            const Glyph& g = f->glyphs[ch];
            if (g.w && g.h) {
                // glyph rectangle in text space, then scale + rotate about (x, y)
                float gx0 = (cx + g.offset) * xs, gx1 = (cx + g.offset + g.w) * xs;
                float gy0 = cy * ys, gy1 = (cy + g.h) * ys;
                const float lx[4] = {gx0, gx1, gx0, gx1}, ly[4] = {gy0, gy0, gy1, gy1};
                float p[8];
                for (int k = 0; k < 4; ++k) {
                    p[2 * k] = x + lx[k] * c + ly[k] * s;
                    p[2 * k + 1] = y - lx[k] * s + ly[k] * c;
                }
                float u0 = (f->x + g.x) / (float)pg.w, u1 = (f->x + g.x + g.w) / (float)pg.w;
                float v0 = 1.f - (f->y + g.y) / (float)pg.h, v1 = 1.f - (f->y + g.y + g.h) / (float)pg.h;
                r.quad(p, u0, v0, u1, v1, color);
            }
            cx += g.shift;
        }
    }
}

} // namespace assets
