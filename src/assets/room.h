#pragma once

#include <3ds/types.h>

#include <vector>

// Room data from romfs:/rooms/<name>.bin (tools/extract.py, docs/formats.md).
namespace assets {

#pragma pack(push, 1)
struct RoomHeader {
    char magic[4]; u16 version, width, height, speed; u32 colour;
    u8 persistent, viewsEnabled; u16 viewCount; u32 instanceCount, tileCount;
};
struct ViewRec {
    u8 visible, pad; u16 followObject;
    s16 xview, yview, wview, hview, xport, yport, wport, hport, hborder, vborder, hspeed, vspeed;
};
struct InstanceRec { u16 object, pad; float x, y, xscale, yscale, rotation; u32 colour; s32 codeId; };
struct TileRec {
    u16 background, pad; s32 x, y; u16 xo, yo, w, h; s32 depth; float xscale, yscale; u32 colour;
};
// v3: a room background image layer (GM room "backgrounds": tiled and scrolling, e.g. a road).
struct BgLayerRec {
    u16 background; u8 visible, foreground, htiled, vtiled, stretch, pad; s32 x, y; float hspeed, vspeed;
    u16 width, height;  // the background image's size
};
#pragma pack(pop)
static_assert(sizeof(BgLayerRec) == 28, "BgLayerRec layout");
static_assert(sizeof(RoomHeader) == 28, "RoomHeader layout");
static_assert(sizeof(ViewRec) == 28, "ViewRec layout");
static_assert(sizeof(InstanceRec) == 32, "InstanceRec layout");
static_assert(sizeof(TileRec) == 36, "TileRec layout");

struct Room {
    RoomHeader header{};
    std::vector<ViewRec> views;
    std::vector<InstanceRec> instances;
    std::vector<TileRec> tiles;
    std::vector<u16> pages;  // v2: room atlas pages this room needs
    std::vector<BgLayerRec> bgLayers;  // v3
    bool load(const char* path);
};

} // namespace assets
