#pragma once

#include <3ds/types.h>

#include <string>
#include <vector>

// Name tables (romfs:/data/names.txt) and per-object defaults (romfs:/data/objects.bin).
namespace assets {

class Names {
public:
    bool load(const char* path);
    const std::vector<std::string>& section(const char* name) const;
    int find(const char* section, const char* name) const;  // -1 if missing

private:
    std::vector<std::pair<std::string, std::vector<std::string>>> sections_;
};

#pragma pack(push, 1)
struct ObjectRec {
    u16 sprite, mask, parent;  // 0xFFFF = none
    u8 visible, solid, persistent, pad;
    s32 depth;
};
#pragma pack(pop)
static_assert(sizeof(ObjectRec) == 14, "ObjectRec layout (matches extract.py '<HHHBBBBi')");

class ObjectTable {
public:
    bool load(const char* path);
    int count() const { return (int)objects_.size(); }
    const ObjectRec& operator[](int i) const { return objects_[i]; }

private:
    std::vector<ObjectRec> objects_;
};

} // namespace assets
