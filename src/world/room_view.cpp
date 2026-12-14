#include "world/room_view.h"

#include <tex3ds.h>

#include "gfx/texconv.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace world {

bool RoomView::loadTileset(int bg, const assets::Names& names) {
    const auto& bgs = names.section("backgrounds");
    if (bg < 0 || bg >= (int)bgs.size()) return false;
    if (tilesets_.size() < bgs.size()) {
        tilesets_.resize(bgs.size());
        tilesetLoaded_.resize(bgs.size(), false);
    }
    if (tilesetLoaded_[bg]) return true;
    char path[128];
    snprintf(path, sizeof path, "romfs:/gfx/tl_%s.t3x", bgs[bg].c_str());
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    Tex3DS_Texture t = Tex3DS_TextureImportStdio(f, &tilesets_[bg], nullptr, false);
    fclose(f);
    if (!t) return false;
    Tex3DS_TextureFree(t);
    // Tiles sit edge to edge: nearest filtering avoids seams between neighbouring tiles.
    C3D_TexSetFilter(&tilesets_[bg], GPU_NEAREST, GPU_NEAREST);
    if (gfx::lowMemory) gfx::shrinkTexture16(&tilesets_[bg]);
    tilesetLoaded_[bg] = true;
    return true;
}

void RoomView::unload(assets::SpriteBank& bank) {
    tileBuf_.free();
    ranges_.clear();
    order_.clear();
    for (u16 p : loadedRoomPages_) bank.unloadPage(p);
    loadedRoomPages_.clear();
}

bool RoomView::load(const char* name, assets::SpriteBank& bank, const assets::ObjectTable& objects,
                    const assets::Names& names) {
    u64 t0 = svcGetSystemTick();
    char path[128];
    snprintf(path, sizeof path, "romfs:/rooms/%s.bin", name);
    assets::Room next;
    if (!next.load(path)) return false;

    // Swap atlas pages: drop room pages the new room doesn't need, load the ones it does.
    // Pages are reference counted (two room views can be resident while a level is paused), so keep
    // the pages this view already holds instead of loading them again.
    std::vector<u16> kept;
    for (u16 p : loadedRoomPages_) {
        if (std::find(next.pages.begin(), next.pages.end(), p) == next.pages.end()) bank.unloadPage(p);
        else kept.push_back(p);
    }
    loadedRoomPages_.clear();
    for (u16 p : next.pages) {
        if (std::find(kept.begin(), kept.end(), p) != kept.end()) loadedRoomPages_.push_back(p);
        else if (bank.loadPage(p) >= 0) loadedRoomPages_.push_back(p);
    }

    tileBuf_.free();
    ranges_.clear();
    order_.clear();
    room_ = std::move(next);
    stats_ = RoomStats{};
    stats_.tiles = (int)room_.tiles.size();
    stats_.instances = (int)room_.instances.size();
    stats_.roomPages = (int)loadedRoomPages_.size();

    // ---- tiles -> one static buffer sorted by (depth desc, tileset) ----
    std::vector<int> idx(room_.tiles.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = (int)i;
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
        const auto &ta = room_.tiles[a], &tb = room_.tiles[b];
        return ta.depth != tb.depth ? ta.depth > tb.depth : ta.background < tb.background;
    });
    if (!idx.empty()) {
        tileBuf_.verts = static_cast<gfx::Vertex*>(linearAlloc(sizeof(gfx::Vertex) * 6 * idx.size()));
        if (!tileBuf_.verts) return false;
    }
    int n = 0;
    for (int i : idx) {
        const assets::TileRec& t = room_.tiles[i];
        if (!loadTileset(t.background, names)) continue;
        const C3D_Tex& tex = tilesets_[t.background];
        float x0 = (float)t.x, y0 = (float)t.y;
        float x1 = x0 + t.w * t.xscale, y1 = y0 + t.h * t.yscale;
        float u0 = t.xo / (float)tex.width, u1 = (t.xo + t.w) / (float)tex.width;
        float v0 = 1.f - t.yo / (float)tex.height, v1 = 1.f - (t.yo + t.h) / (float)tex.height;
        u32 c = t.colour;
        gfx::Vertex* v = tileBuf_.verts + n;
        v[0] = {x0, y0, 0.5f, u0, v0, c};
        v[1] = {x0, y1, 0.5f, u0, v1, c};
        v[2] = {x1, y1, 0.5f, u1, v1, c};
        v[3] = v[0];
        v[4] = v[2];
        v[5] = {x1, y0, 0.5f, u1, v0, c};
        if (ranges_.empty() || ranges_.back().depth != t.depth || ranges_.back().bg != t.background)
            ranges_.push_back({t.depth, t.background, n, 0});
        ranges_.back().count += 6;
        n += 6;
    }
    tileBuf_.count = n;
    if (n) GSPGPU_FlushDataCache(tileBuf_.verts, n * sizeof(gfx::Vertex));
    stats_.tileRanges = (int)ranges_.size();

    for (const assets::BgLayerRec& bl : room_.bgLayers) loadTileset(bl.background, names);

    // ---- instances in depth order (stable: creation order within a depth) ----
    for (size_t i = 0; i < room_.instances.size(); ++i) {
        int o = room_.instances[i].object;
        if (o < objects.count()) order_.push_back({objects[o].depth, (int)i});
    }
    std::stable_sort(order_.begin(), order_.end(),
                     [](const InstRef& a, const InstRef& b) { return a.depth > b.depth; });

    playerObject_ = names.find("objects", "objPlayer");
    stats_.loadMs = (svcGetSystemTick() - t0) * 1000.f / SYSCLOCK_ARM11;
    return true;
}

void RoomView::drawBackgrounds(gfx::Renderer& r, double steps, bool foreground) {
    const float rw = room_.header.width, rh = room_.header.height;
    for (const assets::BgLayerRec& bl : room_.bgLayers) {
        if (!bl.visible || (bl.foreground != 0) != foreground) continue;
        if (bl.background >= tilesetLoaded_.size() || !tilesetLoaded_[bl.background]) continue;
        C3D_Tex& tex = tilesets_[bl.background];
        float bw = bl.width ? bl.width : tex.width, bh = bl.height ? bl.height : tex.height;
        if (bl.stretch) { bw = rw; bh = rh; }
        const float u1 = (bl.width ? bl.width : tex.width) / (float)tex.width;
        const float v1 = 1.f - (bl.height ? bl.height : tex.height) / (float)tex.height;
        double ox = bl.x + bl.hspeed * steps, oy = bl.y + bl.vspeed * steps;
        float x0 = (float)ox, y0 = (float)oy;
        if (bl.htiled) x0 = (float)(std::fmod(ox, (double)bw) - (std::fmod(ox, (double)bw) > 0 ? bw : 0));
        if (bl.vtiled) y0 = (float)(std::fmod(oy, (double)bh) - (std::fmod(oy, (double)bh) > 0 ? bh : 0));
        r.setTexture(&tex);
        const float uv[8] = {0, 1.f, u1, 1.f, 0, v1, u1, v1};  // tl, tr, bl, br
        for (float y = y0; y < (bl.vtiled ? rh : y0 + 1); y += bh)
            for (float x = x0; x < (bl.htiled ? rw : x0 + 1); x += bw) {
                const float p[8] = {x, y, x + bw, y, x, y + bh, x + bw, y + bh};
                r.quadUV(p, uv, 0xFFFFFFFF);
            }
    }
}

bool RoomView::focus(float& x, float& y) const {
    int follow = -1;
    for (const auto& v : room_.views)
        if (v.visible && v.followObject != 0xFFFF) { follow = v.followObject; break; }
    for (int want : {follow, playerObject_}) {
        if (want < 0) continue;
        for (const auto& inst : room_.instances)
            if (inst.object == want) { x = inst.x; y = inst.y; return true; }
    }
    return false;
}

void RoomView::draw(gfx::Renderer& r, const gfx::Camera& cam, assets::SpriteBank& bank,
                    const assets::ObjectTable& objects, u32 frame) {
    // Instances further than this from the camera centre can't be on screen.
    float reach = std::sqrt(200.f * 200.f + 120.f * 120.f) / cam.scale();
    size_t ri = 0, ii = 0;
    int drawn = 0;
    while (ri < ranges_.size() || ii < order_.size()) {
        bool tileNext = ri < ranges_.size() && (ii >= order_.size() || ranges_[ri].depth >= order_[ii].depth);
        if (tileNext) {
            const TileRange& tr = ranges_[ri++];
            r.drawStatic(tileBuf_, tr.first, tr.count, &tilesets_[tr.bg]);
            continue;
        }
        const assets::InstanceRec& in = room_.instances[order_[ii++].index];
        const assets::ObjectRec& ob = objects[in.object];
        if (!ob.visible || ob.sprite == 0xFFFF) continue;
        const assets::SpriteRec& sp = bank.sprite(ob.sprite);
        float extent = (float)std::max(sp.w, sp.h) * std::max(std::fabs(in.xscale), std::fabs(in.yscale));
        if (std::fabs(in.x - cam.cx) > reach + extent || std::fabs(in.y - cam.cy) > reach + extent) continue;
        if (bank.emit(r, ob.sprite, (int)(frame / 6), in.x, in.y, in.xscale, in.yscale, in.rotation, in.colour))
            ++drawn;
    }
    stats_.instancesDrawn = drawn;
}

} // namespace world
