#include "assets/tables.h"

#include <cstdio>
#include <cstring>

namespace assets {

bool Names::load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    sections_.clear();
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '[') {
            char* end = strchr(line, ']');
            if (!end) continue;
            sections_.push_back({std::string(line + 1, end - line - 1), {}});
        } else if (!sections_.empty() && line[0]) {
            sections_.back().second.emplace_back(line);
        }
    }
    fclose(f);
    return !sections_.empty();
}

const std::vector<std::string>& Names::section(const char* name) const {
    static const std::vector<std::string> empty;
    for (const auto& s : sections_)
        if (s.first == name) return s.second;
    return empty;
}

int Names::find(const char* sec, const char* name) const {
    const auto& v = section(sec);
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == name) return (int)i;
    return -1;
}

bool ObjectTable::load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    struct { char magic[4]; u16 version, count; } __attribute__((packed)) h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, "HMOB", 4) == 0 && h.version == 1;
    if (ok) {
        objects_.resize(h.count);
        ok = fread(objects_.data(), sizeof(ObjectRec), h.count, f) == h.count;
    }
    fclose(f);
    return ok;
}

} // namespace assets
