#pragma once

#include <3ds.h>
#include <citro3d.h>

#include <string>
#include <vector>

#include "assets/room.h"
#include "assets/sprites.h"
#include "assets/tables.h"
#include "gfx/camera.h"
#include "gfx/renderer.h"

// Static room renderer for slice 3: tiles (static GPU buffer) and placed instances
// drawn with their object's default sprite, merged in GameMaker depth order
// (higher depth first; tiles before instances at equal depth). No game logic yet.
namespace world {

struct RoomStats {
    int tiles = 0, tileRanges = 0, instances = 0, instancesDrawn = 0;
    int roomPages = 0;
    float loadMs = 0.f;
};

class RoomView {
public:
    bool load(const char* name, assets::SpriteBank& bank, const assets::ObjectTable& objects,
              const assets::Names& names);
    void unload(assets::SpriteBank& bank);
    void draw(gfx::Renderer& r, const gfx::Camera& cam, assets::SpriteBank& bank,
              const assets::ObjectTable& objects, u32 frame);

    // Draws tile layers merged with externally ordered instances (depth descending; tiles first
    // at equal depth). `drawInst(inst)` renders one instance (draw event or default sprite).
    template <class Inst, class DrawInst>
    void drawMerged(gfx::Renderer& r, const std::vector<Inst*>& insts, DrawInst drawInst) {
        size_t ri = 0, ii = 0;
        while (ri < ranges_.size() || ii < insts.size()) {
            bool tileNext = ri < ranges_.size() && (ii >= insts.size() || ranges_[ri].depth >= insts[ii]->depth);
            if (tileNext) {
                const TileRange& tr = ranges_[ri++];
                r.drawStatic(tileBuf_, tr.first, tr.count, &tilesets_[tr.bg]);
            } else {
                drawInst(insts[ii++]);
            }
        }
    }

    // Same, calling onDepth(depth) before each tile range / instance (stereo parallax tagging).
    template <class Inst, class DrawInst, class OnDepth>
    void drawMergedDepth(gfx::Renderer& r, const std::vector<Inst*>& insts, DrawInst drawInst, OnDepth onDepth) {
        size_t ri = 0, ii = 0;
        while (ri < ranges_.size() || ii < insts.size()) {
            bool tileNext = ri < ranges_.size() && (ii >= insts.size() || ranges_[ri].depth >= insts[ii]->depth);
            if (tileNext) {
                const TileRange& tr = ranges_[ri++];
                onDepth((double)tr.depth);
                r.drawStatic(tileBuf_, tr.first, tr.count, &tilesets_[tr.bg]);
            } else {
                onDepth((double)insts[ii]->depth);
                drawInst(insts[ii++]);
            }
        }
    }

    // Room background image layers (behind everything, or in front when `foreground`), tiled and
    // scrolled as GM does: each layer moves by (hspeed, vspeed) per step. `steps` = steps since the
    // room started.
    void drawBackgrounds(gfx::Renderer& r, double steps, bool foreground);
    bool hasBackgrounds() const { return !room_.bgLayers.empty(); }

    // Tile layers only (the floor), in depth order; used for the bottom screen's floor backdrop.
    void drawTiles(gfx::Renderer& r) {
        for (const TileRange& tr : ranges_) r.drawStatic(tileBuf_, tr.first, tr.count, &tilesets_[tr.bg]);
    }

    const assets::Room& room() const { return room_; }
    const RoomStats& stats() const { return stats_; }
    u32 backgroundColor() const { return room_.header.colour; }  // GM BGR
    bool focus(float& x, float& y) const;  // follow object / player start, if any

private:
    bool loadTileset(int bg, const assets::Names& names);

    struct TileRange { s32 depth; int bg; int first, count; };
    struct InstRef { s32 depth; int index; };

    assets::Room room_;
    gfx::StaticBuffer tileBuf_;
    std::vector<TileRange> ranges_;
    std::vector<InstRef> order_;
    std::vector<u16> loadedRoomPages_;
    std::vector<C3D_Tex> tilesets_;
    std::vector<bool> tilesetLoaded_;
    int playerObject_ = -1;
    RoomStats stats_;
};

} // namespace world
