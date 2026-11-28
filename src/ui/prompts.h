#pragma once

#include <string>

#include "input/input.h"

// Rewrites the game's on-screen PC key/mouse wording ("R TO RESTART", "left click", "SHIFT",
// "SPACE", "mouse"...) into the 3DS buttons currently bound to those actions. Applied to every
// draw_text call, so tutorial text, HUD prompts and menus all show 3DS controls.
namespace ui {

std::string translatePrompt(const std::string& text, const input::Bindings& b);

// Display name of the first button bound to an action ("ZR", "X", "START"...).
std::string buttonName(const input::Bindings& b, input::Action a);

} // namespace ui
