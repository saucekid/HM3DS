#pragma once

#include <3ds.h>
#include <citro3d.h>

#include <memory>
#include <vector>

// Batched textured-quad renderer for gameplay (sprites, tiles). One shader,
// one dynamic vertex buffer per frame (double-buffered), a draw call per
// texture change. Static buffers (room tile layers) are drawn without CPU cost.
namespace gfx {

struct Vertex {
    float x, y, z;
    float u, v;
    u32 color;  // bytes R,G,B,A in memory == GameMaker colour | alpha << 24
};
static_assert(sizeof(Vertex) == 24, "Vertex layout");

// GameMaker colours are BGR ints; combined with alpha they match Vertex::color.
inline u32 gmColor(u32 bgr, float alpha = 1.f) {
    u32 a = alpha <= 0.f ? 0 : alpha >= 1.f ? 255 : (u32)(alpha * 255.f + 0.5f);
    return (bgr & 0xFFFFFF) | (a << 24);
}

// A recorded GM surface (menu text drawn in step events): vertices grouped by texture, replayed
// with an offset/scale/colour when the game calls draw_surface*.
struct RecBlend {
    int mode = 0;        // GM blend mode; -1 = extended factors below
    int src = 0, dst = 0;
    bool operator==(const RecBlend& o) const { return mode == o.mode && src == o.src && dst == o.dst; }
};
struct RecBatch {
    C3D_Tex* tex;
    std::vector<Vertex> verts;
    RecBlend blend;
};
struct StaticBuffer {
    Vertex* verts = nullptr;  // linear memory
    int count = 0;
    void free();
};

// A recording's replay, kept in linear memory across frames (gore surfaces grow by appending), so
// it is drawn from its own buffer instead of being copied into the per-frame vertex budget each frame.
struct RecGpu {
    StaticBuffer buf[2];      // ping-pong: a rebuild writes the buffer the GPU did not read last frame
    int cap[2] = {0, 0};
    int cur = 0;
    std::vector<int> start;   // first vertex of each uploaded batch in buf[cur]
    unsigned gen = ~0u;
    float dx = 0, dy = 0, xs = 0, ys = 0;
    u32 m = 0;
};
struct Recording {
    std::vector<RecBatch> batches;
    int vertCount = 0;
    u32 clearColor = 0;  // C3D clear colour (0xRRGGBBAA) for render-to-texture surfaces
    unsigned gen = 0;                 // bumped on clear: the GPU copy must be rebuilt
    std::unique_ptr<RecGpu> gpu;
    void clear() { batches.clear(); vertCount = 0; ++gen; }
};

class Renderer {
public:
    bool init(int maxVertsPerFrame);
    void fini();

    // Starts a batch on the current render target with the given matrix (projection * camera).
    void begin(const C3D_Mtx& mvp);
    // `parallax` = false: screen-space drawing (HUD projection, freeze-frame) stays on the screen plane.
    void setMatrix(const C3D_Mtx& mvp, bool parallax = true);
    // Screen-space HUD: in stereo it floats a fixed distance in front of the screen.
    void setMatrixHud(const C3D_Mtx& mvp);
    const C3D_Mtx& matrix() const { return mvp_; }
    void setTexture(C3D_Tex* tex);
    // Axis-aligned or rotated quad: corners in world space (tl, tr, bl, br) with UV rect.
    void quad(const float* xy /*8 floats tl,tr,bl,br*/, float u0, float v0, float u1, float v1, u32 color);
    // Quad with explicit per-corner UVs (tl,tr,bl,br), e.g. a rotated framebuffer capture.
    void quadUV(const float* xy /*8*/, const float* uv /*8*/, u32 color);
    // Same with a colour per corner (tl,tr,bl,br), e.g. draw_sprite_general.
    void quadUVC(const float* xy /*8*/, const float* uv /*8*/, const u32* colors /*4*/);
    // Per-vertex coloured triangle / quad (tl,tr,bl,br) with the white texture.
    void tri(const float* xy /*6*/, const u32* colors /*3*/);
    void quad4(const float* xy /*8*/, const u32* colors /*4*/);
    // GameMaker blend modes: 0 normal, 1 add, 2 max, 3 subtract.
    void setBlend(int gmMode);
    // draw_set_blend_mode_ext with GM factor ids (bm_zero=1 .. bm_src_alpha_sat=11).
    void setBlendExt(int src, int dst);
    // Flat-colour mode (GM's d3d_set_fog trick): RGB replaced by `color`, alpha kept.
    void setFlat(bool on, u32 color);
    // Solid rectangle / thick line in world space (uses a built-in white texture).
    void rect(float x1, float y1, float x2, float y2, u32 color);
    void line(float x1, float y1, float x2, float y2, float width, u32 color);
    // Draws a range of a static buffer with a texture.
    void drawStatic(const StaticBuffer& buf, int first, int count, C3D_Tex* tex);
    void end();

    // ---- stereoscopic 3D (the 3D slider) ----
    // Deferred mode records the frame's GPU commands (vertices stay in the frame's buffer) so they can
    // be replayed once per eye; draw events run only once. setParallax tags following draws with a
    // depth: 0 = screen plane, 1 = furthest back (negative = in front). replay() draws the recording
    // on the current render target, shifting each draw horizontally by eyeShift * parallax pixels.
    void beginDeferred(const C3D_Mtx& mvp);
    void endDeferred();
    void replayEye(float eyeShift);
    void setParallax(float p);
    // Menus: everything comes from one or two objects at one depth, so stereo would look flat. With
    // order depth on, replay spreads depth by draw order instead (painter's order: first = back).
    void setOrderDepth(bool on) { orderDepth_ = on; }

    // While recording, geometry goes into `rec` instead of the GPU (works outside begin/end).
    void startRecord(Recording* rec) { rec_ = rec; recTex_ = &white_; recBlend_ = RecBlend{}; }
    void stopRecord() { rec_ = nullptr; }
    bool recording() const { return rec_ != nullptr; }
    // False on a skipped (not drawn) frame outside a surface: geometry would be thrown away.
    bool accepting() const { return active_ || rec_ != nullptr; }
    // Draws a recording translated/scaled, colour-multiplied (Vertex colour layout).
    void replay(Recording& rec, float dx, float dy, float xs, float ys, u32 colorMul);
    // Draws a recording with its own blend modes (render-to-texture surfaces); restores normal blend.
    void renderBlended(const Recording& rec);
    // Call once per frame after C3D_FrameBegin: every pass this frame appends to the same vertex
    // buffer, so a later pass (render-to-texture, bottom screen) never overwrites an earlier one.
    // Frees a recording's GPU copy once the GPU can no longer be reading it.
    void releaseGpu(Recording& rec);
    void frameStart() {
        collectRetired(); which_ ^= 1; lastUsed_ = used_; lastDropped_ = dropped_; lastCmds_ = (int)cmds_.size(); used_ = batchStart_ = dropped_ = flushed_ = 0; }
    int lastUsed() const { return lastUsed_; }
    int lastDropped() const { return lastDropped_; }
    int lastCmds() const { return lastCmds_; }

    // Stats for the last finished frame.
    int drawCalls() const { return lastCalls_; }
    int vertices() const { return lastVerts_; }

private:
    void flush();
    bool record(const Vertex* v, int n);  // true if consumed by a recording
    void applyBlend(int mode);
    void applyBlendExt(int src, int dst);
    void applyFlat(bool on, u32 color);
    void applyBaseState();
    void applyMatrix(const C3D_Mtx& m, bool parallax, float shift, float par);
    static constexpr float kHudParallax = -0.4f;  // in front of the screen (2 px per eye at full slider)

    enum class Op : u8 { Draw, DrawStatic, Matrix, Tex, Blend, BlendExt, Flat, Parallax };
    struct Cmd {
        Op op;
        bool flag;          // Matrix: parallax applies; Flat: on
        int a, b;           // Draw: first, count; Blend: mode; BlendExt: src, dst
        u32 color;          // Flat
        float f;            // Parallax
        C3D_Tex* tex;       // Tex, DrawStatic
        const StaticBuffer* sbuf;
        C3D_Mtx m;          // Matrix
    };
    bool deferred_ = false;
    std::vector<Cmd> cmds_;
    float parallax_ = 0.f;
    bool matParallax_ = true;
    bool orderDepth_ = false;

    C3D_Mtx mvp_{};
    Recording* rec_ = nullptr;
    C3D_Tex* recTex_ = nullptr;
    RecBlend recBlend_;

    DVLB_s* dvlb_ = nullptr;
    shaderProgram_s program_{};
    int uProjection_ = -1;
    C3D_AttrInfo attr_{};
    C3D_BufInfo dynInfo_{}, staticInfo_{}, rangeInfo_{};
    void drawRange(const Vertex* base, int first, int count);
    void syncVerts();
    void bindTex(C3D_Tex* t);
    const void* curBase_ = nullptr;  // attribute buffer the GPU is set to (replay/immediate)
    C3D_Tex* curTex_ = nullptr;      // texture bound on unit 0 during replay
    int flushed_ = 0;  // this frame's vertices written back to memory for the GPU so far
    void replayPerFrame(const Recording& rec, float dx, float dy, float xs, float ys, u32 m);
public:
    // Hardware A/B switches (pause panel DEV tab), for issues only real 3DS hardware shows:
    // rebaseDraws: each draw points the attribute buffer at its first vertex and draws from index 0
    //   (off: one buffer base, draws start at their offset, as before 47cf529).
    // cachedRecordings: surface recordings (gore) drawn from their own persistent buffer
    //   (off: copied into the per-frame vertex buffer every frame, the original path).
    bool rebaseDraws = false, cachedRecordings = true;
    int allocFails = 0;  // recording GPU buffers that could not be allocated (diagnostics)
private:
    Vertex* buffers_[2] = {nullptr, nullptr};
    void retire(void* p);
    void collectRetired();
    struct Retired { void* p; int age; };
    std::vector<Retired> retired_;
    int which_ = 0, maxVerts_ = 0, used_ = 0, batchStart_ = 0, dropped_ = 0, lastUsed_ = 0, lastDropped_ = 0, lastCmds_ = 0;
    C3D_Tex* tex_ = nullptr;
    C3D_Tex white_{};
    bool active_ = false;  // between begin() and end(); draws outside are discarded (as in GM)
    int calls_ = 0, verts_ = 0, lastCalls_ = 0, lastVerts_ = 0;
};

} // namespace gfx
