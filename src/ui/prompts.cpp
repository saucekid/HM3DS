#include "ui/prompts.h"

#include <3ds.h>

#include <cctype>
#include <unordered_map>
#include <vector>

namespace ui {
namespace {

bool isWordChar(char c) { return std::isalnum((unsigned char)c) != 0; }

bool allUpper(const std::string& s) {
    bool any = false;
    for (char c : s) {
        if (std::islower((unsigned char)c)) return false;
        any |= std::isupper((unsigned char)c) != 0;
    }
    return any;
}

std::string toUpper(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

// Case-insensitive, whole-word replacement. Keeps all-caps sources all-caps.
std::string replaceWord(const std::string& text, const std::string& from, const std::string& to) {
    if (from.empty() || text.size() < from.size()) return text;
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        bool match = i + from.size() <= text.size() && (i == 0 || !isWordChar(text[i - 1])) &&
                     (i + from.size() == text.size() || !isWordChar(text[i + from.size()]));
        for (size_t k = 0; match && k < from.size(); ++k)
            match = std::tolower((unsigned char)text[i + k]) == std::tolower((unsigned char)from[k]);
        if (match) {
            std::string src = text.substr(i, from.size());
            out += allUpper(src) ? toUpper(to) : to;
            i += from.size();
        } else {
            out += text[i++];
        }
    }
    return out;
}

struct KeyName { u32 mask; const char* name; };
const KeyName kNames[] = {
    {KEY_ZR, "ZR"}, {KEY_ZL, "ZL"}, {KEY_A, "A"}, {KEY_B, "B"}, {KEY_X, "X"}, {KEY_Y, "Y"},
    {KEY_R, "R"}, {KEY_L, "L"}, {KEY_START, "START"}, {KEY_SELECT, "SELECT"},
    {KEY_DUP, "D-Pad Up"}, {KEY_DDOWN, "D-Pad Down"}, {KEY_DLEFT, "D-Pad Left"}, {KEY_DRIGHT, "D-Pad Right"},
};

// Icon codes for tools/make_buttons.py's hm3dsBtnNN sprites (drawn inline by the font renderer).
struct KeyIcon { u32 mask; char code; };
const KeyIcon kIcons[] = {
    // Shoulders first: an action bound to both (pick up = ZL or B) is shown by its main button.
    {KEY_ZR, 8}, {KEY_ZL, 7}, {KEY_R, 6}, {KEY_L, 5}, {KEY_A, 1}, {KEY_B, 2}, {KEY_X, 3}, {KEY_Y, 4},
    {KEY_START, 9}, {KEY_SELECT, 10}, {KEY_DUP, 11}, {KEY_DDOWN, 12}, {KEY_DLEFT, 13}, {KEY_DRIGHT, 14},
};
constexpr char kMark = '';
const std::string kCirclePad = std::string(1, kMark) + '', kCStick = std::string(1, kMark) + '';

// The bound button as an inline icon ("" + code); its name if it has no icon.
std::string buttonIcon(const input::Bindings& b, input::Action a) {
    for (const KeyIcon& k : kIcons)
        if (b.mask[a] & k.mask) return std::string(1, kMark) + k.code;
    return "?";
}

} // namespace

std::string buttonName(const input::Bindings& b, input::Action a) {
    for (const KeyName& k : kNames)
        if (b.mask[a] & k.mask) return k.name;
    return "?";
}

static std::string translateUncached(const std::string& text, const input::Bindings& b);

// The game redraws the same strings every frame; memoise per string, reset when bindings change.
std::string translatePrompt(const std::string& text, const input::Bindings& b) {
    static std::unordered_map<std::string, std::string> cache;
    static u32 lastSig = 0;
    u32 sig = 2166136261u;
    for (int a = 0; a < input::ActionCount; ++a) sig = (sig ^ b.mask[a]) * 16777619u;
    if (sig != lastSig || cache.size() > 1024) {
        cache.clear();
        lastSig = sig;
    }
    auto it = cache.find(text);
    if (it != cache.end()) return it->second;
    return cache.emplace(text, translateUncached(text, b)).first->second;
}

static std::string translateUncached(const std::string& text, const input::Bindings& b) {
    // Quick reject: most strings drawn per frame contain none of these words.
    static const char* kTriggers[] = {"mouse", "click", "shift", "space", "enter", "esc", "lmb", "rmb", "mmb",
                                      "wasd", " to ", "r to"};
    std::string low = text;
    for (char& c : low) c = (char)std::tolower((unsigned char)c);
    bool any = false;
    for (const char* t : kTriggers) any |= low.find(t) != std::string::npos;
    if (!any) return text;
    if (low.find("*click") != std::string::npos) return text;  // the empty gun's sound, not a prompt

    // On-screen prompts show the bound buttons as icons.
    const std::string attack = buttonIcon(b, input::Attack), pickup = buttonIcon(b, input::PickUp);
    const std::string lockon = buttonIcon(b, input::LockOn), look = buttonIcon(b, input::LookFar);
    const std::string execute = buttonIcon(b, input::Execute), restart = buttonIcon(b, input::Restart);
    const std::string pause = buttonIcon(b, input::Pause);

    // Longest phrases first so "left mouse button" wins over "mouse".
    const std::vector<std::pair<std::string, std::string>> rules = {
        {"left mouse button", attack}, {"right mouse button", pickup}, {"middle mouse button", lockon},
        {"left mouse", attack}, {"right mouse", pickup}, {"middle mouse", lockon},
        {"left click", attack}, {"right click", pickup}, {"middle click", lockon},
        {"left-click", attack}, {"right-click", pickup}, {"middle-click", lockon},
        {"mouse wheel", lockon}, {"mousewheel", lockon},
        {"lmb", attack}, {"rmb", pickup}, {"mmb", lockon},
        {"spacebar", execute}, {"space", execute}, {"enter", execute},
        {"shift", look}, {"escape", pause}, {"esc", pause},
        {"wasd-keys", kCirclePad}, {"-keys", ""},  // "your WASD-keys and MOUSE" (also split in two)
        {"wasd", kCirclePad}, {"w a s d", kCirclePad},
        {"mouse", kCStick}, {"click", attack},
    };
    // Only rewrite text that reads like a control prompt; story/dialogue lines that merely contain
    // "enter" or "space" stay untouched.
    static const char* kPromptCues[] = {"press", "hold", "click", "button", "key", "mouse", "to restart",
                                        "to aim", "to shoot", "to attack", "to throw", "to pick", "lmb", "rmb"};
    bool prompt = false;
    for (const char* c : kPromptCues) prompt |= low.find(c) != std::string::npos;
    // "[SPACE] FOR GROUND KILLS", "Space to finish!": a key word in brackets or followed by to/for.
    for (const char* k : {"space", "shift", "enter", "esc", "lmb", "rmb", "mmb"}) {
        std::string w(k);
        prompt |= low.find("[" + w) != std::string::npos || low.find(w + " to ") != std::string::npos ||
                  low.find(w + " for ") != std::string::npos || low.find(w + "] ") != std::string::npos;
    }
    std::string out = text;
    if (prompt)
        for (const auto& r : rules) out = replaceWord(out, r.first, r.second);
    // "[SPACE] FOR GROUND KILLS" -> "<A icon> FOR GROUND KILLS": an icon needs no key-cap brackets.
    for (size_t i = 0; i + 3 < out.size(); ++i)
        if (out[i] == '[' && out[i + 1] == kMark && out[i + 3] == ']') { out.erase(i + 3, 1); out.erase(i, 1); }
    // The death prompt is built as <restart key> + " TO RESTART": swap the key letter.
    if (low.find("restart") != std::string::npos) {
        out = replaceWord(out, "R to restart", restart + " to restart");
        out = replaceWord(out, "R to", restart + " to");
    }
    return out;
}

} // namespace ui
