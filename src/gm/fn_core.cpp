// Builtins: maths, strings, colours, arrays, ds_list / ds_map, misc.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "gm/runtime.h"

using gm::Value;
#define A(n) gm::arg(args, n)
#define N(n) gm::arg(args, n).num()

namespace {
double gmRound(double v) { return std::nearbyint(v); }  // GM rounds halves to even
double d2r(double d) { return d * M_PI / 180.0; }
}

// ---------------------------------------------------------------- maths
GMFUNC(random) { (void)self; (void)other; return Value(gm::randomReal(N(0))); }
GMFUNC(random_range) { (void)self; (void)other; return Value(N(0) + gm::randomReal(N(1) - N(0))); }
GMFUNC(irandom) { (void)self; (void)other; return Value(std::floor(gm::randomReal(std::floor(N(0)) + 1))); }
GMFUNC(irandom_range) {
    (void)self; (void)other;
    double a = std::floor(N(0)), b = std::floor(N(1));
    return Value(a + std::floor(gm::randomReal(b - a + 1)));
}
GMFUNC(choose) {
    (void)self; (void)other;
    if (args.size() == 0) return Value();
    int k = (int)gm::randomReal((double)args.size());
    return A(std::min(k, (int)args.size() - 1));
}
GMFUNC(randomize) { (void)self; (void)other; (void)args; return Value(); }
GMFUNC(random_set_seed) { (void)self; (void)other; (void)args; return Value(); }
GMFUNC(abs) { (void)self; (void)other; return Value(std::fabs(N(0))); }
GMFUNC(sign) { (void)self; (void)other; double v = N(0); return Value(v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0); }
GMFUNC(round) { (void)self; (void)other; return Value(gmRound(N(0))); }
GMFUNC(floor) { (void)self; (void)other; return Value(std::floor(N(0))); }
GMFUNC(ceil) { (void)self; (void)other; return Value(std::ceil(N(0))); }
GMFUNC(frac) { (void)self; (void)other; double v = N(0); return Value(v - std::trunc(v)); }
GMFUNC(sqr) { (void)self; (void)other; return Value(N(0) * N(0)); }
GMFUNC(sqrt) { (void)self; (void)other; return Value(std::sqrt(std::max(0.0, N(0)))); }
GMFUNC(power) { (void)self; (void)other; return Value(std::pow(N(0), N(1))); }
GMFUNC(exp) { (void)self; (void)other; return Value(std::exp(N(0))); }
GMFUNC(ln) { (void)self; (void)other; return Value(std::log(N(0))); }
GMFUNC(log2) { (void)self; (void)other; return Value(std::log2(N(0))); }
GMFUNC(log10) { (void)self; (void)other; return Value(std::log10(N(0))); }
GMFUNC(sin) { (void)self; (void)other; return Value(std::sin(N(0))); }
GMFUNC(cos) { (void)self; (void)other; return Value(std::cos(N(0))); }
GMFUNC(tan) { (void)self; (void)other; return Value(std::tan(N(0))); }
GMFUNC(arcsin) { (void)self; (void)other; return Value(std::asin(N(0))); }
GMFUNC(arccos) { (void)self; (void)other; return Value(std::acos(N(0))); }
GMFUNC(arctan) { (void)self; (void)other; return Value(std::atan(N(0))); }
GMFUNC(arctan2) { (void)self; (void)other; return Value(std::atan2(N(0), N(1))); }
GMFUNC(degtorad) { (void)self; (void)other; return Value(d2r(N(0))); }
GMFUNC(radtodeg) { (void)self; (void)other; return Value(N(0) * 180.0 / M_PI); }
GMFUNC(min) {
    (void)self; (void)other;
    double m = args.size() ? N(0) : 0;
    for (const Value& v : args) m = std::min(m, v.num());
    return Value(m);
}
GMFUNC(max) {
    (void)self; (void)other;
    double m = args.size() ? N(0) : 0;
    for (const Value& v : args) m = std::max(m, v.num());
    return Value(m);
}
GMFUNC(mean) {
    (void)self; (void)other;
    double s = 0;
    for (const Value& v : args) s += v.num();
    return Value(args.size() ? s / args.size() : 0.0);
}
GMFUNC(median) {
    (void)self; (void)other;
    std::vector<double> v;
    for (const Value& a : args) v.push_back(a.num());
    if (v.empty()) return Value();
    std::sort(v.begin(), v.end());
    return Value(v[v.size() / 2]);
}
GMFUNC(clamp) { (void)self; (void)other; return Value(std::clamp(N(0), N(1), std::max(N(1), N(2)))); }
GMFUNC(lerp) { (void)self; (void)other; return Value(N(0) + (N(1) - N(0)) * N(2)); }
GMFUNC(lengthdir_x) { (void)self; (void)other; return Value(N(0) * std::cos(d2r(N(1)))); }
GMFUNC(lengthdir_y) { (void)self; (void)other; return Value(-N(0) * std::sin(d2r(N(1)))); }
GMFUNC(point_direction) {
    (void)self; (void)other;
    double d = std::atan2(-(N(3) - N(1)), N(2) - N(0)) * 180.0 / M_PI;
    return Value(d < 0 ? d + 360.0 : d);
}
GMFUNC(point_distance) { (void)self; (void)other; return Value(std::hypot(N(2) - N(0), N(3) - N(1))); }
GMFUNC(angle_difference) {
    (void)self; (void)other;
    double d = std::fmod(N(0) - N(1) + 540.0, 360.0) - 180.0;
    return Value(d);
}

// ---------------------------------------------------------------- types & strings
GMFUNC(real) {
    (void)self; (void)other;
    Value v = A(0);
    return v.isStr() ? Value(std::atof(v.str().c_str())) : Value(v.num());
}
GMFUNC(string) { (void)self; (void)other; return Value(A(0).toString()); }
GMFUNC(is_real) { (void)self; (void)other; return Value(A(0).isReal()); }
GMFUNC(is_string) { (void)self; (void)other; return Value(A(0).isStr()); }
GMFUNC(is_array) { (void)self; (void)other; return Value(A(0).isArr()); }
GMFUNC(string_length) { (void)self; (void)other; return Value((double)A(0).toString().size()); }
GMFUNC(ord) { (void)self; (void)other; std::string s = A(0).toString(); return Value(s.empty() ? 0.0 : (double)(unsigned char)s[0]); }
GMFUNC(chr) { (void)self; (void)other; return Value(std::string(1, (char)A(0).inum())); }
GMFUNC(string_char_at) {
    (void)self; (void)other;
    std::string s = A(0).toString();
    int i = A(1).inum();
    return Value(i >= 1 && i <= (int)s.size() ? std::string(1, s[i - 1]) : std::string());
}
GMFUNC(string_copy) {
    (void)self; (void)other;
    std::string s = A(0).toString();
    int i = std::max(1, A(1).inum()), n = std::max(0, A(2).inum());
    if (i > (int)s.size()) return Value("");
    return Value(s.substr(i - 1, n));
}
GMFUNC(string_pos) {
    (void)self; (void)other;
    size_t p = A(1).toString().find(A(0).toString());
    return Value(p == std::string::npos ? 0.0 : (double)p + 1);
}
GMFUNC(string_upper) {
    (void)self; (void)other;
    std::string s = A(0).toString();
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return Value(s);
}
GMFUNC(string_lower) {
    (void)self; (void)other;
    std::string s = A(0).toString();
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return Value(s);
}
GMFUNC(string_delete) {
    (void)self; (void)other;
    std::string s = A(0).toString();
    int i = A(1).inum(), n = A(2).inum();
    if (i >= 1 && i <= (int)s.size()) s.erase(i - 1, std::max(0, n));
    return Value(s);
}
GMFUNC(string_insert) {
    (void)self; (void)other;
    std::string s = A(1).toString();
    int i = std::clamp(A(2).inum(), 1, (int)s.size() + 1);
    s.insert(i - 1, A(0).toString());
    return Value(s);
}
static std::string replaceAll(std::string s, const std::string& a, const std::string& b, bool all) {
    if (a.empty()) return s;
    size_t p = 0;
    while ((p = s.find(a, p)) != std::string::npos) {
        s.replace(p, a.size(), b);
        p += b.size();
        if (!all) break;
    }
    return s;
}
GMFUNC(string_replace) { (void)self; (void)other; return Value(replaceAll(A(0).toString(), A(1).toString(), A(2).toString(), false)); }
GMFUNC(string_replace_all) { (void)self; (void)other; return Value(replaceAll(A(0).toString(), A(1).toString(), A(2).toString(), true)); }
GMFUNC(string_repeat) {
    (void)self; (void)other;
    std::string r, s = A(0).toString();
    for (int i = 0; i < A(1).inum(); ++i) r += s;
    return Value(r);
}
GMFUNC(string_digits) {
    (void)self; (void)other;
    std::string r;
    for (char c : A(0).toString()) if (std::isdigit((unsigned char)c)) r += c;
    return Value(r);
}
GMFUNC(array_length_1d) {
    (void)self; (void)other;
    gm::ArrRep* a = A(0).arr();
    return Value(a && !a->rows.empty() ? (double)a->rows[0].size() : 0.0);
}
GMFUNC(array_height_2d) { (void)self; (void)other; gm::ArrRep* a = A(0).arr(); return Value(a ? (double)a->rows.size() : 0.0); }
GMFUNC(array_length_2d) {
    (void)self; (void)other;
    gm::ArrRep* a = A(0).arr();
    int r = A(1).inum();
    return Value(a && r >= 0 && r < (int)a->rows.size() ? (double)a->rows[r].size() : 0.0);
}

// ---------------------------------------------------------------- colours (BGR ints)
static double bgr(int r, int g, int b) { return (double)((std::clamp(b, 0, 255) << 16) | (std::clamp(g, 0, 255) << 8) | std::clamp(r, 0, 255)); }
GMFUNC(make_color_rgb) { (void)self; (void)other; return Value(bgr(A(0).inum(), A(1).inum(), A(2).inum())); }
GMFUNC(make_colour_rgb) { (void)self; (void)other; return Value(bgr(A(0).inum(), A(1).inum(), A(2).inum())); }
static double hsv(double h, double s, double v) {  // GM: all 0..255
    h = std::fmod(std::fmod(h, 256.0) + 256.0, 256.0) / 255.0 * 360.0;
    s /= 255.0; v /= 255.0;
    double c = v * s, x = c * (1 - std::fabs(std::fmod(h / 60.0, 2.0) - 1)), m = v - c, r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; } else if (h < 120) { r = x; g = c; } else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; } else if (h < 300) { r = x; b = c; } else { r = c; b = x; }
    return bgr((int)std::lround((r + m) * 255), (int)std::lround((g + m) * 255), (int)std::lround((b + m) * 255));
}
GMFUNC(make_color_hsv) { (void)self; (void)other; return Value(hsv(N(0), N(1), N(2))); }
GMFUNC(make_colour_hsv) { (void)self; (void)other; return Value(hsv(N(0), N(1), N(2))); }
GMFUNC(merge_color) {
    (void)self; (void)other;
    long a = (long)N(0), b = (long)N(1);
    double t = std::clamp(N(2), 0.0, 1.0);
    auto ch = [&](int sh) { return (int)std::lround(((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t); };
    return Value(bgr(ch(0), ch(8), ch(16)));
}
GMFUNC(merge_colour) { return gm::f_merge_color(self, other, args); }
GMFUNC(color_get_red) { (void)self; (void)other; return Value((double)((long)N(0) & 255)); }
GMFUNC(color_get_green) { (void)self; (void)other; return Value((double)(((long)N(0) >> 8) & 255)); }
GMFUNC(color_get_blue) { (void)self; (void)other; return Value((double)(((long)N(0) >> 16) & 255)); }

// ---------------------------------------------------------------- ds_list / ds_map
namespace {
std::vector<std::vector<Value>*> lists;
std::vector<std::map<std::string, Value>*> maps;
std::string mapKey(const Value& k) { return k.isStr() ? "s" + k.str() : "r" + k.toString(); }
std::vector<Value>* list(const Value& id) {
    int i = id.inum();
    return i >= 0 && i < (int)lists.size() ? lists[i] : nullptr;
}
std::map<std::string, Value>* map(const Value& id) {
    int i = id.inum();
    return i >= 0 && i < (int)maps.size() ? maps[i] : nullptr;
}
}

GMFUNC(ds_list_create) { (void)self; (void)other; (void)args; lists.push_back(new std::vector<Value>()); return Value((double)lists.size() - 1); }
GMFUNC(ds_list_destroy) { (void)self; (void)other; int i = A(0).inum(); if (list(A(0))) { delete lists[i]; lists[i] = nullptr; } return Value(); }
GMFUNC(ds_list_exists) { (void)self; (void)other; return Value(list(A(0)) != nullptr); }
GMFUNC(ds_list_clear) { (void)self; (void)other; if (auto* l = list(A(0))) l->clear(); return Value(); }
GMFUNC(ds_list_size) { (void)self; (void)other; auto* l = list(A(0)); return Value(l ? (double)l->size() : 0.0); }
GMFUNC(ds_list_empty) { (void)self; (void)other; auto* l = list(A(0)); return Value(!l || l->empty()); }
GMFUNC(ds_list_add) {
    (void)self; (void)other;
    if (auto* l = list(A(0))) for (size_t i = 1; i < args.size(); ++i) l->push_back(A((int)i));
    return Value();
}
GMFUNC(ds_list_find_value) {
    (void)self; (void)other;
    auto* l = list(A(0));
    int i = A(1).inum();
    return l && i >= 0 && i < (int)l->size() ? (*l)[i] : Value();
}
GMFUNC(ds_list_find_index) {
    (void)self; (void)other;
    if (auto* l = list(A(0)))
        for (size_t i = 0; i < l->size(); ++i) if (gm::equals((*l)[i], A(1))) return Value((double)i);
    return Value(-1.0);
}
GMFUNC(ds_list_delete) {
    (void)self; (void)other;
    auto* l = list(A(0));
    int i = A(1).inum();
    if (l && i >= 0 && i < (int)l->size()) l->erase(l->begin() + i);
    return Value();
}
GMFUNC(ds_list_insert) {
    (void)self; (void)other;
    auto* l = list(A(0));
    int i = A(1).inum();
    if (l && i >= 0 && i <= (int)l->size()) l->insert(l->begin() + i, A(2));
    return Value();
}
GMFUNC(ds_list_replace) {
    (void)self; (void)other;
    auto* l = list(A(0));
    int i = A(1).inum();
    if (l && i >= 0 && i < (int)l->size()) (*l)[i] = A(2);
    return Value();
}
GMFUNC(ds_list_shuffle) {
    (void)self; (void)other;
    if (auto* l = list(A(0)))
        for (int i = (int)l->size() - 1; i > 0; --i) std::swap((*l)[i], (*l)[(int)gm::randomReal(i + 1)]);
    return Value();
}
// GM order: reals (numeric) before strings (byte-wise), optionally descending. Stable.
GMFUNC(ds_list_sort) {
    (void)self; (void)other;
    auto* l = list(A(0));
    if (!l) return Value();
    bool asc = gm::truthy(A(1));
    std::stable_sort(l->begin(), l->end(), [asc](const Value& a, const Value& b) {
        bool as = a.isStr(), bs = b.isStr();
        bool less = as != bs ? !as : as ? a.str() < b.str() : a.num() < b.num();
        bool greater = as != bs ? as : as ? b.str() < a.str() : b.num() < a.num();
        return asc ? less : greater;
    });
    return Value();
}
GMFUNC(ds_map_create) { (void)self; (void)other; (void)args; maps.push_back(new std::map<std::string, Value>()); return Value((double)maps.size() - 1); }
GMFUNC(ds_map_destroy) { (void)self; (void)other; int i = A(0).inum(); if (map(A(0))) { delete maps[i]; maps[i] = nullptr; } return Value(); }
GMFUNC(ds_map_exists) { (void)self; (void)other; auto* m = map(A(0)); return Value(m && m->count(mapKey(A(1)))); }
GMFUNC(ds_map_add) { (void)self; (void)other; if (auto* m = map(A(0))) m->emplace(mapKey(A(1)), A(2)); return Value(); }
GMFUNC(ds_map_replace) { (void)self; (void)other; if (auto* m = map(A(0))) (*m)[mapKey(A(1))] = A(2); return Value(); }
GMFUNC(ds_map_delete) { (void)self; (void)other; if (auto* m = map(A(0))) m->erase(mapKey(A(1))); return Value(); }
GMFUNC(ds_map_size) { (void)self; (void)other; auto* m = map(A(0)); return Value(m ? (double)m->size() : 0.0); }
GMFUNC(ds_map_find_value) {
    (void)self; (void)other;
    auto* m = map(A(0));
    if (!m) return Value();
    auto it = m->find(mapKey(A(1)));
    return it == m->end() ? Value() : it->second;
}

namespace gm {
Value ds_list_acc_get(const Value& l, const Value& i) { return f_ds_list_find_value(nullptr, nullptr, {l, i}); }
void ds_list_acc_set(const Value& l, const Value& i, const Value& v) {
    auto* L = list(l);
    int k = i.inum();
    if (!L || k < 0) return;
    if (k >= (int)L->size()) L->resize(k + 1);
    (*L)[k] = v;
}
Value ds_map_acc_get(const Value& m, const Value& k) { return f_ds_map_find_value(nullptr, nullptr, {m, k}); }
void ds_map_acc_set(const Value& m, const Value& k, const Value& v) { f_ds_map_replace(nullptr, nullptr, {m, k, v}); }
Value ds_grid_acc_get(const Value&, const Value&, const Value&) { missing("ds_grid accessor"); return Value(); }
void ds_grid_acc_set(const Value&, const Value&, const Value&, const Value&) { missing("ds_grid accessor"); }
} // namespace gm
