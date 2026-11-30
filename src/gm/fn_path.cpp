// Builtins: mp_grid (A* on a cell grid) and paths, plus path motion for instances.
#include <algorithm>
#include <cmath>
#include <queue>
#include <vector>

#include "gm/runtime.h"
#include "gm_ids.h"

using gm::Inst;
using gm::Value;
#define A(n) gm::arg(args, n)
#define N(n) gm::arg(args, n).num()

namespace {

struct Grid {
    double left, top, cw, ch;
    int w, h;
    std::vector<uint8_t> blocked;
    bool cell(int cx, int cy) const { return cx < 0 || cy < 0 || cx >= w || cy >= h || blocked[cy * w + cx]; }
    // Connected regions of free cells (4-way; with no corner cutting, diagonal moves never join two
    // regions), relabelled after the grid changes. A goal in another region fails at once instead
    // of A* searching every free cell, which alerted enemies did every frame (a hitch on hardware).
    uint32_t version = 0, labelled = ~0u;
    std::vector<int> region;
    void label() {
        if (labelled == version) return;
        labelled = version;
        region.assign((size_t)w * h, -1);
        std::vector<int> stack;
        int next = 0;
        for (int s = 0; s < w * h; ++s) {
            if (blocked[s] || region[s] >= 0) continue;
            region[s] = next;
            stack.push_back(s);
            while (!stack.empty()) {
                int c = stack.back();
                stack.pop_back();
                int cx = c % w, cy = c / w;
                const int nb[4][2] = {{cx + 1, cy}, {cx - 1, cy}, {cx, cy + 1}, {cx, cy - 1}};
                for (const auto& q : nb) {
                    if (cell(q[0], q[1])) continue;
                    int n = q[1] * w + q[0];
                    if (region[n] < 0) { region[n] = next; stack.push_back(n); }
                }
            }
            ++next;
        }
    }
};
struct PathPt { double x, y, speed; };
struct Path {
    std::vector<PathPt> pts;
    bool closed = false;
    int kind = 0, precision = 4;
    bool alive = true;
};

std::vector<Grid*> grids;
std::vector<Path> paths;

Grid* grid(const Value& v) { int i = v.inum(); return i >= 0 && i < (int)grids.size() ? grids[i] : nullptr; }
Path* path(const Value& v) {
    int i = v.inum();
    return i >= 0 && i < (int)paths.size() && paths[i].alive ? &paths[i] : nullptr;
}
Path* pathIdx(int i) { return i >= 0 && i < (int)paths.size() && paths[i].alive ? &paths[i] : nullptr; }

double pathLength(const Path& p) {
    double len = 0;
    size_t n = p.pts.size();
    for (size_t i = 1; i < n; ++i) len += std::hypot(p.pts[i].x - p.pts[i - 1].x, p.pts[i].y - p.pts[i - 1].y);
    if (p.closed && n > 1) len += std::hypot(p.pts[0].x - p.pts[n - 1].x, p.pts[0].y - p.pts[n - 1].y);
    return len;
}

// Point at fraction t (0..1) along the polyline (straight segments; smooth kind approximated).
void pathPoint(const Path& p, double t, double& x, double& y) {
    size_t n = p.pts.size();
    if (n == 0) { x = y = 0; return; }
    if (n == 1) { x = p.pts[0].x; y = p.pts[0].y; return; }
    double total = pathLength(p), target = std::clamp(t, 0.0, 1.0) * total;
    size_t segs = p.closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
        const PathPt &a = p.pts[i], &b = p.pts[(i + 1) % n];
        double l = std::hypot(b.x - a.x, b.y - a.y);
        if (target <= l || i == segs - 1) {
            double f = l > 0 ? std::min(1.0, target / l) : 0;
            x = a.x + (b.x - a.x) * f;
            y = a.y + (b.y - a.y) * f;
            return;
        }
        target -= l;
    }
}

} // namespace

// ---------------------------------------------------------------- mp_grid
GMFUNC(mp_grid_create) {
    (void)self; (void)other;
    auto* g = new Grid{N(0), N(1), std::max(1.0, N(4)), std::max(1.0, N(5)), std::max(1, A(2).inum()),
                       std::max(1, A(3).inum()), {}};
    g->blocked.assign((size_t)g->w * g->h, 0);
    grids.push_back(g);
    return Value((double)grids.size() - 1);
}
GMFUNC(mp_grid_destroy) {
    (void)self; (void)other;
    int i = A(0).inum();
    if (grid(A(0))) { delete grids[i]; grids[i] = nullptr; }
    return Value();
}
GMFUNC(mp_grid_clear_all) {
    (void)self; (void)other;
    if (Grid* g = grid(A(0))) { std::fill(g->blocked.begin(), g->blocked.end(), 0); ++g->version; }
    return Value();
}
static void setCell(Grid* g, int cx, int cy, uint8_t v) {
    if (!g || cx < 0 || cy < 0 || cx >= g->w || cy >= g->h) return;
    uint8_t& b = g->blocked[cy * g->w + cx];
    if (b != v) { b = v; ++g->version; }
}
GMFUNC(mp_grid_add_cell) { (void)self; (void)other; setCell(grid(A(0)), A(1).inum(), A(2).inum(), 1); return Value(); }
GMFUNC(mp_grid_clear_cell) { (void)self; (void)other; setCell(grid(A(0)), A(1).inum(), A(2).inum(), 0); return Value(); }
static void markRect(Grid* g, double l, double t, double r, double b, uint8_t v) {
    if (!g) return;
    // A cell is covered when the (half-open) box overlaps it.
    int cx0 = (int)std::floor((l - g->left) / g->cw), cx1 = (int)std::ceil((r - g->left) / g->cw) - 1;
    int cy0 = (int)std::floor((t - g->top) / g->ch), cy1 = (int)std::ceil((b - g->top) / g->ch) - 1;
    for (int cy = cy0; cy <= cy1; ++cy)
        for (int cx = cx0; cx <= cx1; ++cx) setCell(g, cx, cy, v);
}
GMFUNC(mp_grid_add_rectangle) {
    (void)self; (void)other;
    markRect(grid(A(0)), std::min(N(1), N(3)), std::min(N(2), N(4)), std::max(N(1), N(3)) + 1, std::max(N(2), N(4)) + 1, 1);
    return Value();
}
GMFUNC(mp_grid_clear_rectangle) {
    (void)self; (void)other;
    markRect(grid(A(0)), std::min(N(1), N(3)), std::min(N(2), N(4)), std::max(N(1), N(3)) + 1, std::max(N(2), N(4)) + 1, 0);
    return Value();
}
GMFUNC(mp_grid_add_instances) {
    Grid* g = grid(A(0));
    if (!g) return Value();
    for (Inst* i : gm::with_targets(self, other, A(1))) {
        double l, t, r, b;
        gm::instanceBBox(i, i->x, i->y, l, t, r, b);
        if (r > l && b > t) markRect(g, l, t, r, b, 1);
    }
    return Value();
}
GMFUNC(mp_grid_get_cell) {
    (void)self; (void)other;
    Grid* g = grid(A(0));
    return Value(g ? (g->cell(A(1).inum(), A(2).inum()) ? -1.0 : 0.0) : -1.0);
}

// A* over cells; 8-way with no corner cutting when allowdiag (as GM does).
GMFUNC(mp_grid_path) {
    (void)self; (void)other;
    Grid* g = grid(A(0));
    Path* p = path(A(1));
    if (!g || !p) return Value(0.0);
    double xs = N(2), ys = N(3), xg = N(4), yg = N(5);
    bool diag = gm::truthy(A(6));
    int sx = (int)std::floor((xs - g->left) / g->cw), sy = (int)std::floor((ys - g->top) / g->ch);
    int gx = (int)std::floor((xg - g->left) / g->cw), gy = (int)std::floor((yg - g->top) / g->ch);
    if (g->cell(sx, sy) || g->cell(gx, gy)) return Value(0.0);
    int W = g->w, H = g->h, start = sy * W + sx, goal = gy * W + gx;
    g->label();
    if (g->region[start] != g->region[goal]) return Value(0.0);  // unreachable: no search needed
    // Scratch reused across calls; a cell's cost/from count only if stamped with this search.
    static std::vector<float> cost;
    static std::vector<int> from;
    static std::vector<uint32_t> stamp;
    static uint32_t gen = 0;
    if (cost.size() < (size_t)W * H) { cost.resize((size_t)W * H); from.resize((size_t)W * H); stamp.assign((size_t)W * H, 0); }
    if (++gen == 0) { std::fill(stamp.begin(), stamp.end(), 0); gen = 1; }
    auto costOf = [&](int c) { return stamp[c] == gen ? cost[c] : 1e30f; };
    auto setNode = [&](int c, float v, int f) { stamp[c] = gen; cost[c] = v; from[c] = f; };
    using Node = std::pair<float, int>;
    static std::vector<Node> heapStore;
    heapStore.clear();
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open(std::greater<Node>(), std::move(heapStore));
    auto hcost = [&](int c) {
        int dx = std::abs(c % W - gx), dy = std::abs(c / W - gy);
        return diag ? (float)(std::max(dx, dy) + 0.41421356 * std::min(dx, dy)) : (float)(dx + dy);
    };
    setNode(start, 0, -1);
    open.push({hcost(start), start});
    static const int dirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    bool found = false;
    int expanded = 0;
    while (!open.empty() && expanded < W * H) {
        int c = open.top().second;
        open.pop();
        if (c == goal) { found = true; break; }
        ++expanded;
        int cx = c % W, cy = c / W;
        for (int d = 0; d < (diag ? 8 : 4); ++d) {
            int nx = cx + dirs[d][0], ny = cy + dirs[d][1];
            if (g->cell(nx, ny)) continue;
            if (d >= 4 && (g->cell(cx + dirs[d][0], cy) || g->cell(cx, cy + dirs[d][1]))) continue;
            float nc = costOf(c) + (d >= 4 ? 1.41421356f : 1.f);
            int n = ny * W + nx;
            if (nc < costOf(n)) { setNode(n, nc, c); open.push({nc + hcost(n), n}); }
        }
    }
    if (!found) return Value(0.0);
    std::vector<int> cells;
    for (int c = goal; c != -1; c = from[c]) cells.push_back(c);
    std::reverse(cells.begin(), cells.end());
    p->pts.clear();
    p->pts.push_back({xs, ys, 100});
    for (size_t k = 1; k + 1 < cells.size(); ++k)
        p->pts.push_back({g->left + (cells[k] % W + 0.5) * g->cw, g->top + (cells[k] / W + 0.5) * g->ch, 100});
    p->pts.push_back({xg, yg, 100});
    return Value(1.0);
}

// ---------------------------------------------------------------- paths
GMFUNC(path_add) {
    (void)self; (void)other; (void)args;
    for (size_t i = 0; i < paths.size(); ++i)
        if (!paths[i].alive) { paths[i] = Path{}; return Value((double)i); }
    paths.push_back(Path{});
    return Value((double)paths.size() - 1);
}
GMFUNC(path_delete) { (void)self; (void)other; if (Path* p = path(A(0))) { p->alive = false; p->pts.clear(); } return Value(); }
GMFUNC(path_exists) { (void)self; (void)other; return Value(path(A(0)) != nullptr); }
GMFUNC(path_clear_points) { (void)self; (void)other; if (Path* p = path(A(0))) p->pts.clear(); return Value(); }
GMFUNC(path_add_point) { (void)self; (void)other; if (Path* p = path(A(0))) p->pts.push_back({N(1), N(2), N(3)}); return Value(); }
GMFUNC(path_set_closed) { (void)self; (void)other; if (Path* p = path(A(0))) p->closed = gm::truthy(A(1)); return Value(); }
GMFUNC(path_set_kind) { (void)self; (void)other; if (Path* p = path(A(0))) p->kind = A(1).inum(); return Value(); }
GMFUNC(path_set_precision) { (void)self; (void)other; if (Path* p = path(A(0))) p->precision = A(1).inum(); return Value(); }
GMFUNC(path_get_length) { (void)self; (void)other; Path* p = path(A(0)); return Value(p ? pathLength(*p) : 0.0); }
GMFUNC(path_get_number) { (void)self; (void)other; Path* p = path(A(0)); return Value(p ? (double)p->pts.size() : 0.0); }
GMFUNC(path_get_point_x) {
    (void)self; (void)other;
    Path* p = path(A(0));
    int i = A(1).inum();
    return Value(p && i >= 0 && i < (int)p->pts.size() ? p->pts[i].x : 0.0);
}
GMFUNC(path_get_point_y) {
    (void)self; (void)other;
    Path* p = path(A(0));
    int i = A(1).inum();
    return Value(p && i >= 0 && i < (int)p->pts.size() ? p->pts[i].y : 0.0);
}
GMFUNC(path_get_x) { (void)self; (void)other; Path* p = path(A(0)); double x = 0, y = 0; if (p) pathPoint(*p, N(1), x, y); return Value(x); }
GMFUNC(path_get_y) { (void)self; (void)other; Path* p = path(A(0)); double x = 0, y = 0; if (p) pathPoint(*p, N(1), x, y); return Value(y); }

namespace {
struct PathRun { int endaction = 0; bool absolute = true; double ox = 0, oy = 0; };
std::vector<std::pair<int, PathRun>> runs;  // instance id -> path run state
PathRun* runOf(int id) {
    for (auto& r : runs) if (r.first == id) return &r.second;
    return nullptr;
}
}

GMFUNC(path_start) {
    (void)other;
    Path* p = path(A(0));
    if (!self || !p || p->pts.empty()) return Value();
    self->path_index = A(0).inum();
    self->path_position = 0;
    self->path_speed = N(1);
    PathRun pr{A(2).inum(), gm::truthy(A(3)), 0, 0};
    if (!pr.absolute) { pr.ox = self->x - p->pts[0].x; pr.oy = self->y - p->pts[0].y; }
    if (PathRun* r = runOf(self->id)) *r = pr; else runs.push_back({self->id, pr});
    double x, y;
    pathPoint(*p, 0, x, y);
    self->x = x + pr.ox;
    self->y = y + pr.oy;
    gm::gridMarkDirty(self);
    return Value();
}
GMFUNC(path_end) { (void)other; (void)args; if (self) { self->path_index = -1; self->path_speed = 0; } return Value(); }

namespace gm {
// Called by the runtime in the motion phase for every instance on a path.
void pathStep(Inst* i) {
    Path* p = pathIdx((int)i->path_index);
    if (!p) { i->path_index = -1; return; }
    double len = pathLength(*p);
    if (len <= 0) return;
    PathRun* r = runOf(i->id);
    PathRun pr = r ? *r : PathRun{};
    double px = i->x, py = i->y;
    i->path_position += i->path_speed / len;
    bool ended = false;
    if (i->path_position >= 1 || i->path_position < 0) {
        switch (pr.endaction) {
            case 1: i->path_position = std::fmod(i->path_position + 1, 1.0); break;          // restart
            case 2: i->path_position = std::fmod(i->path_position + 1, 1.0);                 // continue
                if (r) { double x0, y0, x1, y1; pathPoint(*p, 0, x0, y0); pathPoint(*p, 1, x1, y1);
                         r->ox += x1 - x0; r->oy += y1 - y0; pr = *r; }
                break;
            case 3: i->path_speed = -i->path_speed; i->path_position = std::clamp(i->path_position, 0.0, 1.0); break;
            default: i->path_position = std::clamp(i->path_position, 0.0, 1.0); ended = true; break;
        }
    }
    double x, y;
    pathPoint(*p, i->path_position, x, y);
    i->x = x + pr.ox;
    i->y = y + pr.oy;
    gm::gridMarkDirty(i);
    if (i->x != px || i->y != py)
        i->direction = std::fmod(std::atan2(-(i->y - py), i->x - px) * 180.0 / M_PI + 360.0, 360.0);
    if (ended) {
        i->path_index = -1;
        performEvent(i, i, EvOther, 8);  // path end
    }
}
} // namespace gm
