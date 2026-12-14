#pragma once

#include <citro3d.h>

// Old 3DS memory saver: textures load as RGBA8 and are converted to 16 bits a texel.
namespace gfx {

// True on Old 3DS / 2DS (set once at startup): atlas pages and tilesets are halved in memory.
extern bool lowMemory;

// Replaces an RGBA8 texture with a 16-bit copy: RGBA5551 when every texel is fully opaque or fully
// clear (5 bits of colour), else RGBA4 (keeps soft alpha). Keeps the filter. False leaves it as it was.
bool shrinkTexture16(C3D_Tex* tex);

} // namespace gfx
