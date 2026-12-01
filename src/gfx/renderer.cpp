#include <cstring>
#include "gfx/renderer.h"

#include <cmath>

#include "batch_shbin.h"

namespace gfx {

void StaticBuffer::free() {
    if (verts) linearFree(verts);
    verts = nullptr;
    count = 0;
}

bool Renderer::init(int maxVerts) {
    maxVerts_ = maxVerts;
    for (auto& b : buffers_) {
        b = static_cast<Vertex*>(linearAlloc(sizeof(Vertex) * maxVerts));
        if (!b) return false;
    }
    dvlb_ = DVLB_ParseFile((u32*)batch_shbin, batch_shbin_size);
    shaderProgramInit(&program_);
    shaderProgramSetVsh(&program_, &dvlb_->DVLE[0]);
    uProjection_ = shaderInstanceGetUniformLocation(program_.vertexShader, "projection");

    // 8x8 white texture for untextured primitives.
    if (!C3D_TexInit(&white_, 8, 8, GPU_RGBA8)) return false;
    u32* px = static_cast<u32*>(white_.data);
    for (int i = 0; i < 64; ++i) px[i] = 0xFFFFFFFF;
    C3D_TexFlush(&white_);

    AttrInfo_Init(&attr_);
    AttrInfo_AddLoader(&attr_, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(&attr_, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(&attr_, 2, GPU_UNSIGNED_BYTE, 4);
    return true;
}

bool Renderer::record(const Vertex* v, int n) {
    if (!rec_) return false;
    constexpr int kMaxRecordVerts = 30000;  // ~5000 stamped sprites per surface; caps memory and replay cost
    if (rec_->vertCount + n > kMaxRecordVerts) return true;
    if (rec_->batches.empty() || rec_->batches.back().tex != recTex_ || !(rec_->batches.back().blend == recBlend_))
        rec_->batches.push_back({recTex_, {}, recBlend_});
    rec_->batches.back().verts.insert(rec_->batches.back().verts.end(), v, v + n);
    rec_->vertCount += n;
    return true;
}

void Renderer::retire(void* p) { if (p) retired_.push_back({p, 0}); }

void Renderer::collectRetired() {
    // Two frames of GPU work can still be in flight; free after three frame starts.
    size_t k = 0;
    for (Retired& r : retired_) {
        if (++r.age > 3) linearFree(r.p);
        else retired_[k++] = r;
    }
    retired_.resize(k);
}

void Renderer::releaseGpu(Recording& rec) {
    if (!rec.gpu) return;
    for (StaticBuffer& b : rec.gpu->buf) { retire(b.verts); b.verts = nullptr; b.count = 0; }
    rec.gpu.reset();
}

void Renderer::replay(Recording& rec, float dx, float dy, float xs, float ys, u32 m) {
    if (!active_ || rec.vertCount <= 0) return;
    if (!cachedRecordings) { replayPerFrame(rec, dx, dy, xs, ys, m); return; }
    if (!rec.gpu) rec.gpu.reset(new RecGpu());
    RecGpu& g = *rec.gpu;
    // Appending is possible while the recording only grew at its end with the same transform: every
    // uploaded batch but the last is unchanged, and new vertices go after the uploaded ones.
    bool append = g.gen == rec.gen && g.dx == dx && g.dy == dy && g.xs == xs && g.ys == ys && g.m == m &&
                  g.start.size() <= rec.batches.size();
    int uploaded = g.buf[g.cur].count;
    for (size_t bi = 0; append && bi + 1 < g.start.size(); ++bi)
        append = (int)rec.batches[bi].verts.size() == g.start[bi + 1] - g.start[bi];
    if (append && !g.start.empty())
        append = (int)rec.batches[g.start.size() - 1].verts.size() >= uploaded - g.start.back();
    if (!append) {
        g.cur ^= 1;
        g.buf[g.cur].count = uploaded = 0;
        g.start.clear();
        g.gen = rec.gen;
        g.dx = dx; g.dy = dy; g.xs = xs; g.ys = ys; g.m = m;
    }
    StaticBuffer& sb = g.buf[g.cur];
    if (rec.vertCount > g.cap[g.cur]) {
        int cap = rec.vertCount + rec.vertCount / 2 + 600;
        Vertex* nb = static_cast<Vertex*>(linearAlloc(sizeof(Vertex) * cap));
        if (!nb) { ++allocFails; return; }  // out of linear memory: this surface is skipped this frame
        if (uploaded) {
            memcpy(nb, sb.verts, sizeof(Vertex) * uploaded);
            GSPGPU_FlushDataCache(nb, sizeof(Vertex) * uploaded);
        }
        retire(sb.verts);
        sb.verts = nb;
        g.cap[g.cur] = cap;
    }
    auto mul = [](u32 a, u32 b, int sh) { return ((((a >> sh) & 0xFF) * ((b >> sh) & 0xFF) + 127) / 255) << sh; };
    const bool white = m == 0xFFFFFFFF;
    int n0 = uploaded;
    for (size_t bi = 0; bi < rec.batches.size(); ++bi) {
        const std::vector<Vertex>& src = rec.batches[bi].verts;
        int have = 0;
        if (bi < g.start.size()) have = (bi + 1 < g.start.size() ? g.start[bi + 1] : uploaded) - g.start[bi];
        else g.start.push_back(uploaded);
        for (int i = have; i < (int)src.size(); ++i) {
            Vertex o = src[i];
            o.x = dx + o.x * xs;
            o.y = dy + o.y * ys;
            if (!white) o.color = mul(o.color, m, 0) | mul(o.color, m, 8) | mul(o.color, m, 16) | mul(o.color, m, 24);
            sb.verts[uploaded++] = o;
        }
    }
    if (uploaded > n0) GSPGPU_FlushDataCache(sb.verts + n0, sizeof(Vertex) * (uploaded - n0));
    sb.count = uploaded;
    for (size_t bi = 0; bi < g.start.size(); ++bi) {
        int first = g.start[bi], end = bi + 1 < g.start.size() ? g.start[bi + 1] : uploaded;
        drawStatic(sb, first, end - first, rec.batches[bi].tex);
    }
}

void Renderer::renderBlended(const Recording& rec) {
    if (!active_) return;
    for (const RecBatch& b : rec.batches) {
        if (b.blend.mode < 0) setBlendExt(b.blend.src, b.blend.dst);
        else setBlend(b.blend.mode);
        setTexture(b.tex);
        int n = (int)b.verts.size();
        if (used_ + n > maxVerts_) { dropped_ += n; break; }
        Vertex* v = buffers_[which_] + used_;
        for (int i = 0; i < n; ++i) v[i] = b.verts[i];
        used_ += n;
    }
    setBlend(0);
}

void Renderer::tri(const float* p, const u32* c) {
    Vertex t[3];
    for (int i = 0; i < 3; ++i) t[i] = {p[2 * i], p[2 * i + 1], 0.5f, 0.5f, 0.5f, c[i]};
    if (rec_) { recTex_ = &white_; record(t, 3); return; }
    if (!active_) return;
    if (used_ + 3 > maxVerts_) { dropped_ += 3; return; }
    setTexture(&white_);
    Vertex* v = buffers_[which_] + used_;
    for (int i = 0; i < 3; ++i) v[i] = t[i];
    used_ += 3;
}

void Renderer::quad4(const float* p, const u32* c) {
    const Vertex tl{p[0], p[1], 0.5f, 0.5f, 0.5f, c[0]}, tr{p[2], p[3], 0.5f, 0.5f, 0.5f, c[1]};
    const Vertex bl{p[4], p[5], 0.5f, 0.5f, 0.5f, c[2]}, br{p[6], p[7], 0.5f, 0.5f, 0.5f, c[3]};
    if (rec_) { const Vertex q[6] = {tl, bl, br, tl, br, tr}; recTex_ = &white_; record(q, 6); return; }
    if (!active_) return;
    if (used_ + 6 > maxVerts_) { dropped_ += 6; return; }
    setTexture(&white_);
    Vertex* v = buffers_[which_] + used_;
    v[0] = tl; v[1] = bl; v[2] = br;
    v[3] = tl; v[4] = br; v[5] = tr;
    used_ += 6;
}

void Renderer::applyBlend(int mode) {
    switch (mode) {
        case 1:  // bm_add: src*a + dst
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
            break;
        case 2:  // bm_max: src*a + dst*(1-src)
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_COLOR, GPU_SRC_ALPHA,
                           GPU_ONE_MINUS_SRC_ALPHA);
            break;
        case 3:  // bm_subtract: dst*(1-src)
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_ONE_MINUS_SRC_COLOR, GPU_ZERO,
                           GPU_ONE_MINUS_SRC_ALPHA);
            break;
        default:  // bm_normal
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE,
                           GPU_ONE_MINUS_SRC_ALPHA);
            break;
    }
}

void Renderer::setBlend(int mode) {
    if (rec_) { recBlend_ = RecBlend{mode, 0, 0}; return; }
    if (!active_) return;
    flush();
    if (deferred_) { Cmd c{}; c.op = Op::Blend; c.a = mode; cmds_.push_back(c); return; }
    applyBlend(mode);
}

void Renderer::applyBlendExt(int src, int dst) {
    auto f = [](int b) {
        switch (b) {
            case 1: return GPU_ZERO;
            case 2: return GPU_ONE;
            case 3: return GPU_SRC_COLOR;
            case 4: return GPU_ONE_MINUS_SRC_COLOR;
            case 5: return GPU_SRC_ALPHA;
            case 6: return GPU_ONE_MINUS_SRC_ALPHA;
            case 7: return GPU_DST_ALPHA;
            case 8: return GPU_ONE_MINUS_DST_ALPHA;
            case 9: return GPU_DST_COLOR;
            case 10: return GPU_ONE_MINUS_DST_COLOR;
            case 11: return GPU_SRC_ALPHA_SATURATE;
            default: return GPU_ONE;
        }
    };
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, f(src), f(dst), f(src), f(dst));
}

void Renderer::setBlendExt(int src, int dst) {
    if (rec_) { recBlend_ = RecBlend{-1, src, dst}; return; }
    if (!active_) return;
    flush();
    if (deferred_) { Cmd c{}; c.op = Op::BlendExt; c.a = src; c.b = dst; cmds_.push_back(c); return; }
    applyBlendExt(src, dst);
}

void Renderer::applyFlat(bool on, u32 color) {
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (on) {
        C3D_TexEnvSrc(env, C3D_RGB, GPU_CONSTANT);
        C3D_TexEnvFunc(env, C3D_RGB, GPU_REPLACE);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
        C3D_TexEnvColor(env, color | 0xFF000000);
    } else {
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    }
}

void Renderer::setFlat(bool on, u32 color) {
    if (!active_) return;
    flush();
    if (deferred_) { Cmd c{}; c.op = Op::Flat; c.flag = on; c.color = color; cmds_.push_back(c); return; }
    applyFlat(on, color);
}

void Renderer::rect(float x1, float y1, float x2, float y2, u32 color) {
    setTexture(&white_);
    const float p[8] = {x1, y1, x2, y1, x1, y2, x2, y2};
    quad(p, 0.25f, 0.75f, 0.75f, 0.25f, color);
}

void Renderer::line(float x1, float y1, float x2, float y2, float width, u32 color) {
    float dx = x2 - x1, dy = y2 - y1, len = sqrtf(dx * dx + dy * dy);
    if (len <= 0.f) return;
    float nx = -dy / len * width * 0.5f, ny = dx / len * width * 0.5f;
    setTexture(&white_);
    const float p[8] = {x1 + nx, y1 + ny, x2 + nx, y2 + ny, x1 - nx, y1 - ny, x2 - nx, y2 - ny};
    quad(p, 0.25f, 0.75f, 0.75f, 0.25f, color);
}

void Renderer::fini() {
    C3D_TexDelete(&white_);
    shaderProgramFree(&program_);
    if (dvlb_) DVLB_Free(dvlb_);
    for (auto& b : buffers_) if (b) linearFree(b);
    for (Retired& r : retired_) linearFree(r.p);
    retired_.clear();
}

void Renderer::applyBaseState() {
    C3D_BindProgram(&program_);
    C3D_SetAttrInfo(&attr_);
    BufInfo_Init(&dynInfo_);
    BufInfo_Add(&dynInfo_, buffers_[which_], sizeof(Vertex), 3, 0x210);
    C3D_SetBufInfo(&dynInfo_);
    curBase_ = buffers_[which_];
    curTex_ = nullptr;

    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    for (int i = 1; i < 6; ++i) C3D_TexEnvInit(C3D_GetTexEnv(i));

    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_AlphaTest(true, GPU_GREATER, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                   GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
}

void Renderer::begin(const C3D_Mtx& mvp) {
    active_ = true;
    deferred_ = false;
    mvp_ = mvp;
    batchStart_ = used_;  // keep appending to this frame's buffer (frameStart resets it)
    tex_ = nullptr;
    calls_ = verts_ = 0;
    parallax_ = 0.f;
    applyBaseState();
    setMatrix(mvp);
}

void Renderer::beginDeferred(const C3D_Mtx& mvp) {
    begin(mvp);       // binds base state and uploads the matrix (harmless; replay re-applies everything)
    deferred_ = true;
    cmds_.clear();
    Cmd c{};
    c.op = Op::Matrix;
    c.flag = true;
    c.m = mvp;
    cmds_.push_back(c);
}

// The GPU reads this frame's vertices only once the frame is submitted, so the CPU cache is written
// back once for everything appended since the last sync, not once per batch: a scene of many small
// batches (the disco floor switches blend mode twice per tile) paid a system call per batch.
void Renderer::syncVerts() {
    if (used_ > flushed_)
        GSPGPU_FlushDataCache(buffers_[which_] + flushed_, (used_ - flushed_) * sizeof(Vertex));
    flushed_ = used_;
}

void Renderer::endDeferred() {
    flush();
    syncVerts();
    deferred_ = false;
    active_ = false;
    lastCalls_ = calls_;
    lastVerts_ = verts_;
}

void Renderer::setParallax(float p) {
    if (!deferred_ || p == parallax_) return;
    flush();
    parallax_ = p;
    Cmd c{};
    c.op = Op::Parallax;
    c.f = p;
    cmds_.push_back(c);
}

// Clip-space translation equivalent to moving `shift * par` pixels right on the 400-px top screen.
void Renderer::applyMatrix(const C3D_Mtx& m, bool parallax, float shift, float par) {
    C3D_Mtx eff = m;
    float dx = parallax ? shift * par : 0.f;
    if (dx != 0.f) {
        C3D_Mtx proj;
        Mtx_OrthoTilt(&proj, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
        C3D_FVec d = Mtx_MultiplyFVec4(&proj, FVec4_New(dx, 0.f, 0.f, 0.f));
        Mtx_Translate(&eff, d.x, d.y, 0.f, false);  // left-multiply: shift after projection
    }
    // 3D overscan: each eye's image is shifted sideways by up to |shift| * 1.3 px (deepest layer), so
    // full-screen backgrounds and black bars left an uncovered strip at one edge. Stretch the image
    // horizontally about the screen centre just enough to cover it (both eyes, every layer, so depth
    // relations are unchanged). Screen x is one clip axis under the tilted projection.
    if (shift != 0.f) {
        const float sx = 1.f + 2.f * std::fabs(shift) * 1.3f / 400.f;
        C3D_Mtx proj;
        Mtx_OrthoTilt(&proj, 0.f, 400.f, 240.f, 0.f, 0.f, 1.f, true);
        C3D_FVec axis = Mtx_MultiplyFVec4(&proj, FVec4_New(1.f, 0.f, 0.f, 0.f));
        int row = std::fabs(axis.y) > std::fabs(axis.x) ? 1 : 0;  // clip row that carries screen x
        eff.r[row].x *= sx; eff.r[row].y *= sx; eff.r[row].z *= sx; eff.r[row].w *= sx;
    }
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProjection_, &eff);
}

// Every draw points the GPU's attribute buffer at its own first vertex and draws from index 0.
// Real hardware garbles draws whose first vertex index is large (big frames: tens of thousands of
// vertices into the buffer), drawing triangles from the wrong vertices; emulators don't show it.
void Renderer::drawRange(const Vertex* base, int first, int count) {
    if (count <= 0) return;
    if (rebaseDraws) {
        BufInfo_Init(&rangeInfo_);
        BufInfo_Add(&rangeInfo_, base + first, sizeof(Vertex), 3, 0x210);
        C3D_SetBufInfo(&rangeInfo_);
        curBase_ = nullptr;
        C3D_DrawArrays(GPU_TRIANGLES, 0, count);
        return;
    }
    // The attribute buffer config only changes between the frame buffer and a static buffer (tiles,
    // gore): re-sending it before every draw doubled the command stream, twice over in 3D.
    if (base != curBase_) {
        BufInfo_Init(&rangeInfo_);
        BufInfo_Add(&rangeInfo_, base, sizeof(Vertex), 3, 0x210);
        C3D_SetBufInfo(&rangeInfo_);
        curBase_ = base;
    }
    C3D_DrawArrays(GPU_TRIANGLES, first, count);
}

void Renderer::bindTex(C3D_Tex* t) {
    if (t == curTex_) return;
    C3D_TexBind(0, t);
    curTex_ = t;
}

// The original replay: every frame, each batch is copied (transformed) into the per-frame buffer.
void Renderer::replayPerFrame(const Recording& rec, float dx, float dy, float xs, float ys, u32 m) {
    auto mul = [](u32 a, u32 b, int sh) { return ((((a >> sh) & 0xFF) * ((b >> sh) & 0xFF) + 127) / 255) << sh; };
    for (const RecBatch& b : rec.batches) {
        setTexture(b.tex);
        int n = (int)b.verts.size();
        if (used_ + n > maxVerts_) { dropped_ += n; return; }
        Vertex* v = buffers_[which_] + used_;
        for (int i = 0; i < n; ++i) {
            Vertex o = b.verts[i];
            o.x = dx + o.x * xs;
            o.y = dy + o.y * ys;
            o.color = mul(o.color, m, 0) | mul(o.color, m, 8) | mul(o.color, m, 16) | mul(o.color, m, 24);
            v[i] = o;
        }
        used_ += n;
    }
}

void Renderer::replayEye(float shift) {
    applyBaseState();
    C3D_SetBufInfo(&dynInfo_);
    C3D_Mtx cur;
    Mtx_Identity(&cur);
    bool curPar = true, curHud = false;
    float par = 0.f;
    int draws = 0, drawIdx = 0;
    if (orderDepth_)
        for (const Cmd& c : cmds_) draws += c.op == Op::Draw || c.op == Op::DrawStatic;
    auto orderPar = [&]() {  // first draw at the back (1.0), last slightly in front (-0.3)
        float t = draws > 1 ? (float)drawIdx / (draws - 1) : 0.f;
        ++drawIdx;
        applyMatrix(cur, true, shift, 1.f - 1.3f * t);
    };
    for (const Cmd& c : cmds_) {
        if (orderDepth_ && (c.op == Op::Draw || c.op == Op::DrawStatic)) orderPar();
        switch (c.op) {
            case Op::Matrix:
                cur = c.m;
                curPar = c.flag;
                curHud = c.b == 1;
                if (curHud) applyMatrix(cur, true, shift, kHudParallax);
                else applyMatrix(cur, curPar, shift, par);
                break;
            case Op::Parallax:
                par = c.f;
                if (!curHud) applyMatrix(cur, curPar, shift, par);
                break;
            case Op::Tex: bindTex(c.tex); break;
            case Op::Blend: applyBlend(c.a); break;
            case Op::BlendExt: applyBlendExt(c.a, c.b); break;
            case Op::Flat: applyFlat(c.flag, c.color); break;
            case Op::Draw: drawRange(buffers_[which_], c.a, c.b); break;
            case Op::DrawStatic: {
                bindTex(c.tex);
                drawRange(c.sbuf->verts, c.a, c.b);
                break;
            }
        }
    }
}

void Renderer::setMatrixHud(const C3D_Mtx& mvp) {
    if (!active_) return;
    if (!deferred_) { setMatrix(mvp, false); return; }
    flush();
    mvp_ = mvp;
    Cmd c{};
    c.op = Op::Matrix;
    c.flag = false;
    c.b = 1;  // HUD
    c.m = mvp;
    cmds_.push_back(c);
}

void Renderer::setMatrix(const C3D_Mtx& mvp, bool parallax) {
    if (!active_) return;
    flush();
    mvp_ = mvp;
    matParallax_ = parallax;
    if (deferred_) {
        Cmd c{};
        c.op = Op::Matrix;
        c.flag = parallax;
        c.m = mvp;
        cmds_.push_back(c);
        return;
    }
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProjection_, &mvp);
}

void Renderer::setTexture(C3D_Tex* tex) {
    if (rec_) { recTex_ = tex; return; }
    if (!active_ || tex == tex_) return;
    flush();
    tex_ = tex;
    if (deferred_) { Cmd c{}; c.op = Op::Tex; c.tex = tex; cmds_.push_back(c); return; }
    bindTex(tex);
}

void Renderer::flush() {
    if (!active_) return;
    int n = used_ - batchStart_;
    if (n <= 0) return;
    if (deferred_) {
        Cmd c{};
        c.op = Op::Draw;
        c.a = batchStart_;
        c.b = n;
        cmds_.push_back(c);
    } else {
        drawRange(buffers_[which_], batchStart_, n);
    }
    ++calls_;
    verts_ += n;
    batchStart_ = used_;
}

void Renderer::quadUV(const float* p, const float* t, u32 c) {
    const Vertex tl{p[0], p[1], 0.5f, t[0], t[1], c}, tr{p[2], p[3], 0.5f, t[2], t[3], c};
    const Vertex bl{p[4], p[5], 0.5f, t[4], t[5], c}, br{p[6], p[7], 0.5f, t[6], t[7], c};
    if (rec_) { const Vertex q[6] = {tl, bl, br, tl, br, tr}; record(q, 6); return; }
    if (!active_) return;
    if (used_ + 6 > maxVerts_) { dropped_ += 6; return; }
    Vertex* v = buffers_[which_] + used_;
    v[0] = tl; v[1] = bl; v[2] = br;
    v[3] = tl; v[4] = br; v[5] = tr;
    used_ += 6;
}

void Renderer::quadUVC(const float* p, const float* t, const u32* c) {
    const Vertex tl{p[0], p[1], 0.5f, t[0], t[1], c[0]}, tr{p[2], p[3], 0.5f, t[2], t[3], c[1]};
    const Vertex bl{p[4], p[5], 0.5f, t[4], t[5], c[2]}, br{p[6], p[7], 0.5f, t[6], t[7], c[3]};
    if (rec_) { const Vertex q[6] = {tl, bl, br, tl, br, tr}; record(q, 6); return; }
    if (!active_) return;
    if (used_ + 6 > maxVerts_) { dropped_ += 6; return; }
    Vertex* v = buffers_[which_] + used_;
    v[0] = tl; v[1] = bl; v[2] = br;
    v[3] = tl; v[4] = br; v[5] = tr;
    used_ += 6;
}

void Renderer::quad(const float* p, float u0, float v0, float u1, float v1, u32 c) {
    const Vertex tl{p[0], p[1], 0.5f, u0, v0, c}, tr{p[2], p[3], 0.5f, u1, v0, c};
    const Vertex bl{p[4], p[5], 0.5f, u0, v1, c}, br{p[6], p[7], 0.5f, u1, v1, c};
    if (rec_) { const Vertex q[6] = {tl, bl, br, tl, br, tr}; record(q, 6); return; }
    if (!active_) return;
    if (used_ + 6 > maxVerts_) { dropped_ += 6; return; }  // frame budget exhausted: drop (visible in stats)
    Vertex* v = buffers_[which_] + used_;
    v[0] = tl; v[1] = bl; v[2] = br;
    v[3] = tl; v[4] = br; v[5] = tr;
    used_ += 6;
}

void Renderer::drawStatic(const StaticBuffer& buf, int first, int count, C3D_Tex* tex) {
    if (!active_ || count <= 0) return;
    flush();
    if (deferred_) {
        Cmd c{};
        c.op = Op::DrawStatic;
        c.sbuf = &buf;
        c.a = first;
        c.b = count;
        c.tex = tex;
        cmds_.push_back(c);
        tex_ = nullptr;
        calls_++;
        verts_ += count;
        return;
    }
    bindTex(tex);
    drawRange(buf.verts, first, count);
    ++calls_;
    verts_ += count;
    tex_ = nullptr;  // the next dynamic batch rebinds its texture
}

void Renderer::end() {
    flush();
    syncVerts();
    active_ = false;
    lastCalls_ = calls_;
    lastVerts_ = verts_;
}

} // namespace gfx
