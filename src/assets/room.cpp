#include "assets/room.h"

#include <cstdio>
#include <cstring>

namespace assets {

bool Room::load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(&header, sizeof header, 1, f) == 1 && memcmp(header.magic, "HMRM", 4) == 0 &&
              (header.version == 2 || header.version == 3);
    if (ok) {
        views.resize(header.viewCount);
        instances.resize(header.instanceCount);
        tiles.resize(header.tileCount);
        ok = (views.empty() || fread(views.data(), sizeof(ViewRec), views.size(), f) == views.size()) &&
             (instances.empty() ||
              fread(instances.data(), sizeof(InstanceRec), instances.size(), f) == instances.size()) &&
             (tiles.empty() || fread(tiles.data(), sizeof(TileRec), tiles.size(), f) == tiles.size());
        u16 npages = 0;
        ok = ok && fread(&npages, 2, 1, f) == 1;
        if (ok) {
            pages.resize(npages);
            ok = npages == 0 || fread(pages.data(), 2, npages, f) == npages;
        }
        if (ok && header.version >= 3) {
            u16 nl = 0;
            ok = fread(&nl, 2, 1, f) == 1;
            if (ok) {
                bgLayers.resize(nl);
                ok = nl == 0 || fread(bgLayers.data(), sizeof(BgLayerRec), nl, f) == nl;
            }
        }
        // The file must end exactly here.
        ok = ok && fgetc(f) == EOF;
    }
    fclose(f);
    return ok;
}

} // namespace assets
