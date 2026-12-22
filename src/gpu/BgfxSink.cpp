#include <funkgui/gpu/BgfxSink.h>

#include "DrawBudget.h"
#include "GradientGpu.h"
#include "ImageGpu.h"
#include "ShaderLibraryDetail.h"
#include "TextGpu.h"

#include <funkgui/core/Env.h>
#include <funkgui/gpu/BgfxContext.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <string_view>
#include <memory>

// BgfxSink::submit (02 §3.4, §4.5; G7): the snapshot's SdfCanvas::begin()/end() (gpu/SdfCanvas.cpp, HR
// Source/gui/SdfCanvas.cpp) split at the recorder: the view setup and the single draw call are HR's call for call,
// and the vertex stream is funkgui::expand's, which fg.canvas.expansion proves equal to HR's vertices bit for bit.
// v0.19.0: a frame with shader draws is the same calls, split into the runs funkgui::drawSteps gives, with each
// shader draw submitted between them (gpu/BgfxSink.h); without shader draws there is one run, so one draw call.
// v0.20.0: image draws are split out the same way, each one draw call with the image program (src/gpu/ImageGpu.h).
// v0.29.0: gradient draws likewise, each one draw call with the gradient program (src/gpu/GradientGpu.h); a run of
// them one instanced call of the batched gradient program (gpu/BgfxSink.h "Gradient runs").
// v0.26.0: a run of primitives is one instanced draw call over the context's quad (gpu/BgfxSink.h), the same draw calls
// in the same order; a frame drawn as vertices is the code below as it was.
// v0.29.0: text runs are text primitives over the dynamic glyph atlas (src/gpu/TextGpu.h), drawn in the order
// funkgui::coalesceText gives, which is drawSteps' for a frame without runs.
// v0.30.0: a frame the transient buffer has no room for is drawn from buffers of its own, and one of more draw calls
// than bgfx has room for is held until it has (gpu/BgfxSink.h "Spilled frames", Result::held).

namespace funkgui
{
    namespace
    {
        // The view clear as bgfx wants it (0xRRGGBBAA), from the theme's ground: never a duplicated literal, so a
        // theme cannot desync the two (HR).
        uint32_t clearRgba(Col c) noexcept
        {
            return (static_cast<uint32_t>(c.r) << 24) | (static_cast<uint32_t>(c.g) << 16)
                 | (static_cast<uint32_t>(c.b) << 8) | 0xffu;
        }

        uint16_t px16(int v) noexcept
        {
            return static_cast<uint16_t>(v < 0 ? 0 : (v > 0xffff ? 0xffff : v));
        }

        constexpr uint64_t kState = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA;

        // v0.26.0: u_unorm8 holds canvas/Expand.h unorm8Values' 256 floats, four to a vec4 (BgfxContext's uniform).
        constexpr uint16_t kUnorm8Vec4s = 256 / 4;

        // v0.26.0: whether the transient buffer has `bytes` left, asked in 16-byte units. Every allocation FunkGui
        // makes there starts and ends on 16 bytes (64-byte vertices, 80-byte records), so bgfx rounds nothing here.
        // Asked with a stride the buffer's offset is not a multiple of, bgfx first rounds the offset up, and past the
        // buffer's end its count wraps: a 32 MiB buffer filled to its last byte by vertices, asked for 80-byte records,
        // says that millions fit.
        bool roomFor(uint64_t bytes) noexcept
        {
            constexpr uint64_t kMostUnits = uint64_t{ 1 } << 26;  // 1 GiB: more than any buffer, and no wrap in bgfx
            const uint64_t units = (bytes + 15) / 16;
            if (units == 0)
                return true;
            return units <= kMostUnits && bgfx::getAvailInstanceDataBuffer(static_cast<uint32_t>(units), 16) >= units;
        }

        // v0.29.0: the floats of one gradient table row (src/gpu/GradientGpu.h).
        constexpr std::size_t kRowFloats = static_cast<std::size_t>(gradients::gpu::kTableTexels) * 4u;

        // v0.29.0: BgfxSink::totalSkipped(), over every sink of the process.
        std::atomic<uint32_t> gGradientsNotDrawn{ 0 }, gWithoutAtlas{ 0 }, gStaleRuns{ 0 };

        bool refuseSpill = false;                    // v0.30.0: BgfxSink::setTestRefusals

        // v0.30.0: a buffer for one frame, with a copy of `bytes` bytes at `data`; the caller destroys it once the
        // frame's draw calls are made, and bgfx keeps it until it has run them.
        bgfx::VertexBufferHandle spillBuffer(const void* data, std::size_t bytes, const bgfx::VertexLayout& layout)
        {
            return bgfx::createVertexBuffer(bgfx::copy(data, static_cast<uint32_t>(bytes)), layout);
        }

        // An instance record as a vertex layout: only its stride counts (the shader reads i_data0..4 by offset).
        bgfx::VertexLayout recordLayout()
        {
            bgfx::VertexLayout l;
            l.begin()
                .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
                .add(bgfx::Attrib::TexCoord1, 4, bgfx::AttribType::Float)
                .add(bgfx::Attrib::TexCoord2, 4, bgfx::AttribType::Float)
                .add(bgfx::Attrib::TexCoord3, 4, bgfx::AttribType::Float)
                .add(bgfx::Attrib::TexCoord4, 4, bgfx::AttribType::Float)
                .end();
            return l;
        }
    }

    BgfxSink::Skipped BgfxSink::totalSkipped() noexcept
    {
        Skipped s;
        s.gradientsNotDrawn = gGradientsNotDrawn.load(std::memory_order_relaxed);
        s.textRunsWithoutAtlas = gWithoutAtlas.load(std::memory_order_relaxed);
        s.staleTextRuns = gStaleRuns.load(std::memory_order_relaxed);
        return s;
    }

    bool BgfxSink::gradientProgramReady() noexcept { return gradients::gpu::ready(); }

    void BgfxSink::setTestRefusals(const TestRefusals& r) noexcept
    {
        gradients::gpu::refuseForTesting(r.gradientProgram);
        fonts::gpu::refuseForTesting(r.glyphAtlas);
        gradients::gpu::refuseBatchForTesting(r.gradientBatch, r.gradientTable);
        refuseSpill = r.spill;
    }

    bool BgfxSink::gradientBatchReady() noexcept { return gradients::gpu::batchReady(); }

    BgfxSink::GradientBatching BgfxSink::batchingFromEnvironment() noexcept
    {
        // Off unless asked for (gpu/BgfxSink.h "Gradient runs"): 1 or auto automatic, always always, else off.
        const char* v = env("GRADIENT_BATCH");
        const std::string_view value(v != nullptr ? v : "");
        if (value == "1" || value == "auto")
            return GradientBatching::automatic;
        if (value == "always")
            return GradientBatching::always;
        return GradientBatching::off;
    }

    BgfxSink::Result BgfxSink::submit(const PrimList& list, bgfx::ViewId view, bgfx::FrameBufferHandle fb, int physW,
                                      int physH)
    {
        const BgfxContext& ctx = BgfxContext::get();
        const FrameInfo& info = list.info;

        bgfx::setViewFrameBuffer(view, fb);
        bgfx::setViewRect(view, 0, 0, px16(physW), px16(physH));
        bgfx::setViewClear(view, BGFX_CLEAR_COLOR, clearRgba(info.clear));
        bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
        lastVertices_ = 0;
        lastDraws_ = 0;
        lastBytes_ = 0;
        lastSpill_ = 0;
        lastSkipped_ = Skipped{};
        lastGradientCalls_ = GradientCalls{};
        images::gpu::sweep();                        // v0.20.0: textures of removed or replaced pictures go

        // v0.30.0: room for this frame's draw calls, or it is held before anything of it reaches bgfx, the touch
        // included, which would clear the window (gpu/BgfxSink.h Result::held). At most one call a step, a batched
        // gradient run's counted as if it were not, and the touch.
        drawSteps(list, steps_);
        coalesceText(list, steps_, plan_);           // v0.29.0: labels join one draw call (canvas/Expand.h)
        if (!draws::gpu::reserve(static_cast<uint32_t>(plan_.size()) + 1u) && ++heldInARow_ <= kMaxHeld)
            return Result::held;
        heldInARow_ = 0;
        bgfx::touch(view);                           // the clear happens even when nothing is drawn
        if (list.prims.empty() && list.shaders.empty() && list.images.empty() && list.gradients.empty()
            && list.textRuns.empty())
            return Result::empty;

        // v0.29.0: the dynamic glyph atlas's texture, up to date, before the glyphs' uvs are made from its side.
        uint32_t atlasGeneration = 0;
        int atlasSide = 0;
        const bgfx::TextureHandle glyphAtlas = list.textRuns.empty()
                                                   ? bgfx::TextureHandle(BGFX_INVALID_HANDLE)
                                                   : fonts::gpu::texture(atlasGeneration, atlasSide);
        // A run's glyphs as the text primitives glyphPrim makes; a run of another atlas generation (or with no atlas
        // texture) as empty quads, so every run keeps its place in the stream and draws nothing.
        Skipped skipped;                             // v0.29.0: what this frame cannot draw (lastSkipped)
        for (const TextRun& r : list.textRuns)
        {
            if (!bgfx::isValid(glyphAtlas))
                ++skipped.textRunsWithoutAtlas;
            else if (r.atlas != atlasGeneration)
                ++skipped.staleTextRuns;
        }
        const auto glyphOf = [&](const TextRun& r, const RunGlyph& g) {
            Prim p = glyphPrim(r, g, atlasSide);
            if (r.atlas != atlasGeneration || !bgfx::isValid(glyphAtlas))
                p.x1 = p.x0;
            return p;
        };

        // v0.26.0: the primitives as instances when the context can and every one of them is instanceable; else as
        // expand()'s vertices, at the head of the vertex buffer as before.
        const bool asInstances = ctx.config().instancing && ctx.instancing() && instances(list, instances_);
        const auto glyphInstances = asInstances ? static_cast<uint32_t>(instances_.size()) : 0u;
        if (asInstances)
            for (const TextRun& r : list.textRuns)
                for (uint32_t i = 0; i < r.count && static_cast<std::size_t>(r.first) + i < list.runGlyphs.size(); ++i)
                    instances_.push_back(instance(glyphOf(r, list.runGlyphs[static_cast<std::size_t>(r.first) + i])));
        const auto primInstances = asInstances ? static_cast<uint32_t>(instances_.size()) : 0u;

        // v0.29.0: the gradient runs (gpu/BgfxSink.h "Gradient runs"): which gradient steps of the plan draw in a
        // batched call, each with its record after the primitives' and its table row. Nothing without gradients.
        instances_.resize(primInstances);            // (without instances: nothing, rather than a stale list)
        recordGradient_.clear();
        tableTexels_.clear();
        bgfx::ProgramHandle batchProgram = BGFX_INVALID_HANDLE;
        const float dpi = info.dpi > 0.05f ? info.dpi : 1.0f;     // HR's guard on the backing scale
        if (!list.gradients.empty())
        {
            gradientSlot_.assign(plan_.size(), -1);
            // The batched program draws only where the gradient program does (it is that program's arithmetic): with
            // the gradient program refused, gradient draws are counted and drawn as nothing, as ever.
            if (batching_ != GradientBatching::off && ctx.config().instancing && ctx.instancing()
                && bgfx::isValid(gradients::gpu::program()))
                batchProgram = gradients::gpu::batchProgram();
            for (std::size_t i = 0; i < plan_.size();)
            {
                if (plan_[i].kind != DrawStep::Kind::gradient)
                {
                    ++i;
                    continue;
                }
                std::size_t end = i;
                int drawing = 0;
                for (; end < plan_.size() && plan_[end].kind == DrawStep::Kind::gradient; ++end)
                {
                    const PixelRect px = gradientPixels(list.gradients[plan_[end].first], info, physW, physH);
                    drawing += px.w > 0 && px.h > 0 ? 1 : 0;
                }
                const bool batched = bgfx::isValid(batchProgram) && drawing > 0
                                     && (drawing >= kGradientMinRun || batching_ == GradientBatching::always);
                for (std::size_t k = i; batched && k < end; ++k)
                {
                    const uint32_t g = plan_[k].first;
                    const GradientDraw& d = list.gradients[g];
                    const PixelRect px = gradientPixels(d, info, physW, physH);
                    if (px.w <= 0 || px.h <= 0)
                    {
                        gradientSlot_[k] = -2;           // nothing of it on screen: no record
                        continue;
                    }
                    Vtx quad[kVerticesPerPrim];
                    expandGradient(d, quad);
                    const auto record = static_cast<uint32_t>(recordGradient_.size());
                    gradients::gpu::Record r{};
                    r.corners[0] = quad[0].x;            // a
                    r.corners[1] = quad[0].y;
                    r.corners[2] = quad[2].x;            // c
                    r.corners[3] = quad[2].y;
                    r.px[0] = quad[0].d0[2];
                    r.px[1] = quad[0].d0[3];
                    r.px[2] = quad[2].d0[2];
                    r.px[3] = quad[2].d0[3];
                    r.clip[0] = static_cast<float>(px.x);
                    r.clip[1] = static_cast<float>(px.y);
                    r.clip[2] = static_cast<float>(px.x + px.w);
                    r.clip[3] = static_cast<float>(px.y + px.h);
                    r.row[0] = static_cast<float>(record % static_cast<uint32_t>(kGradientTableRows));
                    Inst slot{};
                    static_assert(sizeof slot == sizeof r, "a gradient record is an instance record's size");
                    std::memcpy(&slot, &r, sizeof r);
                    instances_.push_back(slot);
                    recordGradient_.push_back(g);
                    tableTexels_.resize(tableTexels_.size() + kRowFloats);
                    float* row = tableTexels_.data() + tableTexels_.size() - kRowFloats;
                    gradients::gpu::tableRow(gradientShading(d), row);
                    gradientSlot_[k] = static_cast<int32_t>(record);
                }
                i = end;
            }
        }
        static_assert(gradients::gpu::kTableRows == kGradientTableRows, "one table size");
        auto nInstances = static_cast<uint32_t>(instances_.size());
        if (asInstances)
            scratch_.clear();
        else
            expand(list, scratch_);
        const auto primVertices = static_cast<uint32_t>(scratch_.size());
        if (!list.shaders.empty())
        {
            // v0.19.0: each shader draw's quad after the primitives' vertices, in list order.
            scratch_.resize(scratch_.size() + list.shaders.size() * static_cast<size_t>(kVerticesPerPrim));
            Vtx* dst = scratch_.data() + primVertices;
            for (const ShaderDraw& s : list.shaders)
            {
                expandShader(s, dst);
                dst += kVerticesPerPrim;
            }
        }
        const auto imageVertices = static_cast<uint32_t>(scratch_.size());
        if (!list.images.empty())
        {
            // v0.20.0: each image draw's quad after those, in list order.
            scratch_.resize(scratch_.size() + list.images.size() * static_cast<size_t>(kVerticesPerPrim));
            Vtx* dst = scratch_.data() + imageVertices;
            for (const ImageDraw& m : list.images)
            {
                expandImage(m, dst);
                dst += kVerticesPerPrim;
            }
        }
        const auto gradientVertices = static_cast<uint32_t>(scratch_.size());
        if (!list.gradients.empty())
        {
            // v0.29.0: each gradient draw's quad after those, in list order.
            scratch_.resize(scratch_.size() + list.gradients.size() * static_cast<size_t>(kVerticesPerPrim));
            Vtx* dst = scratch_.data() + gradientVertices;
            for (const GradientDraw& g : list.gradients)
            {
                expandGradient(g, dst);
                dst += kVerticesPerPrim;
            }
        }
        const auto textVertices = static_cast<uint32_t>(scratch_.size());
        if (!asInstances && !list.runGlyphs.empty())
        {
            // v0.29.0: the glyphs' vertices after those, run after run, when the primitives are vertices too.
            scratch_.reserve(scratch_.size() + list.runGlyphs.size() * static_cast<size_t>(kVerticesPerPrim));
            for (const TextRun& r : list.textRuns)
                for (uint32_t i = 0; i < r.count && static_cast<std::size_t>(r.first) + i < list.runGlyphs.size(); ++i)
                {
                    scratch_.resize(scratch_.size() + static_cast<size_t>(kVerticesPerPrim));
                    expand(glyphOf(r, list.runGlyphs[static_cast<std::size_t>(r.first) + i]),
                           scratch_.data() + scratch_.size() - kVerticesPerPrim);
                }
        }
        const auto n = static_cast<uint32_t>(scratch_.size());
        // v0.26.0: the instance records and the vertices come out of the same transient buffer, records first, each
        // allocation starting at the next multiple of its stride (less than one stride on). Room for both, that
        // padding included, is checked before either is allocated, so a frame that does not fit takes nothing from
        // the buffer and a later editor's frame in the same bgfx::frame() may still fit, as before v0.26.0. Without
        // records the check is the one before v0.26.0 (bgfx's count, exact for vertices alone), roomFor's first so
        // that bgfx's count cannot wrap after another editor's records.
        const auto room = [&]
        {
            if (nInstances > 0)
                return roomFor(uint64_t{ nInstances } * kInstanceBytes + (kInstanceBytes - 1)
                               + (n > 0 ? uint64_t{ n } * sizeof(Vtx) + (sizeof(Vtx) - 1) : 0u));
            if (n > 0)
                return roomFor(uint64_t{ n } * sizeof(Vtx))
                       && bgfx::getAvailTransientVertexBuffer(n, ctx.layout()) >= n;
            return true;
        };
        bool fits = room();
        if (!fits && !recordGradient_.empty())
        {
            // v0.29.0: the gradient runs' records are what did not fit: the gradients draw one call each, as before
            // gradient runs (their vertices are in the buffer already), rather than the frame being dropped.
            instances_.resize(primInstances);
            nInstances = primInstances;
            recordGradient_.clear();
            tableTexels_.clear();
            for (int32_t& slot : gradientSlot_)
                if (slot >= 0 || slot == -2)
                    slot = -1;
            fits = room();
        }
        // v0.30.0: the buffers of a frame that does not fit, its own (gpu/BgfxSink.h "Spilled frames").
        bgfx::VertexBufferHandle spilledRecords = BGFX_INVALID_HANDLE, spilledVertices = BGFX_INVALID_HANDLE;
        const auto dropSpill = [&]
        {
            if (bgfx::isValid(spilledRecords))
                bgfx::destroy(spilledRecords);       // bgfx frees them after the frame that reads them
            if (bgfx::isValid(spilledVertices))
                bgfx::destroy(spilledVertices);
        };
        if (!fits)
        {
            const uint64_t recordBytes = uint64_t{ nInstances } * sizeof(Inst);
            const uint64_t vertexBytes = uint64_t{ n } * sizeof(Vtx);
            bool spilled = !refuseSpill && recordBytes + vertexBytes <= kMaxSpillBytes;
            if (spilled && nInstances > 0)
            {
                spilledRecords = spillBuffer(instances_.data(), static_cast<std::size_t>(recordBytes), recordLayout());
                spilled = bgfx::isValid(spilledRecords);
            }
            if (spilled && n > 0)
            {
                spilledVertices = spillBuffer(scratch_.data(), static_cast<std::size_t>(vertexBytes), ctx.layout());
                spilled = bgfx::isValid(spilledVertices);
            }
            if (!spilled)
            {
                // The whole frame is one batch, so a frame without its buffers drops everything rather than one class
                // of widget. Counted, never silent (02 §4.5).
                dropSpill();
                ++overflows_;
                return Result::droppedOverflow;
            }
            lastSpill_ = static_cast<uint32_t>(recordBytes + vertexBytes);
        }

        bgfx::InstanceDataBuffer idb{};
        if (fits && nInstances > 0)
        {
            bgfx::allocInstanceDataBuffer(&idb, nInstances, static_cast<uint16_t>(kInstanceBytes));
            std::memcpy(idb.data, instances_.data(), static_cast<size_t>(nInstances) * sizeof(Inst));
        }
        bgfx::TransientVertexBuffer tvb{};
        if (fits && n > 0)
        {
            bgfx::allocTransientVertexBuffer(&tvb, n, ctx.layout());
            std::memcpy(tvb.data, scratch_.data(), static_cast<size_t>(n) * sizeof(Vtx));
        }
        const auto setVertices = [&](uint32_t first, uint32_t count)
        {
            if (fits)
                bgfx::setVertexBuffer(0, &tvb, first, count);
            else
                bgfx::setVertexBuffer(0, spilledVertices, first, count);
        };
        const auto setRecords = [&](uint32_t first, uint32_t count)
        {
            if (fits)
                bgfx::setInstanceDataBuffer(&idb, first, count);
            else
                bgfx::setInstanceDataBuffer(spilledRecords, first, count);
        };
        const float* unorm8 = unorm8Values();

        const float viewSize[4] = { static_cast<float>(info.logicalW), static_cast<float>(info.logicalH), 1.0f / dpi,
                                    info.seconds };

        // v0.29.0: one gradient draw with the gradient program, as each was before gradient runs (the reference).
        const auto drawGradient = [&](uint32_t index)
        {
            const GradientDraw& g = list.gradients[index];
            const bgfx::ProgramHandle program = gradients::gpu::program();
            const PixelRect px = gradientPixels(g, info, physW, physH);
            if (!bgfx::isValid(program))
            {
                ++skipped.gradientsNotDrawn;         // v0.29.0: the frame draws on, the gradient is counted
                return;
            }
            if (px.w <= 0 || px.h <= 0)
                return;                              // nothing of it on screen
            const GradientShading sh = gradientShading(g);
            const gradients::gpu::Uniforms& u = gradients::gpu::uniforms();
            bgfx::setUniform(ctx.uViewSize(), viewSize);
            bgfx::setUniform(u.rect, sh.rect);
            bgfx::setUniform(u.radii, sh.radii);
            bgfx::setUniform(u.geom, sh.geom);
            bgfx::setUniform(u.params, sh.params);
            bgfx::setUniform(u.range, sh.range);
            bgfx::setUniform(u.pos, sh.pos, static_cast<uint16_t>(Gradient::kMaxStops));
            bgfx::setUniform(u.col, sh.col, static_cast<uint16_t>(Gradient::kMaxStops));
            bgfx::setScissor(px16(px.x), px16(px.y), px16(px.w), px16(px.h));
            setVertices(gradientVertices + index * static_cast<uint32_t>(kVerticesPerPrim),
                        static_cast<uint32_t>(kVerticesPerPrim));
            bgfx::setState(kState);
            bgfx::submit(view, program);
            ++lastDraws_;
            ++lastGradientCalls_.drawCalls;
        };

        // v0.29.0: the gradient tables, made at their first call and destroyed after the frame's draws.
        const auto records = static_cast<uint32_t>(recordGradient_.size());
        const uint32_t tableCount = (records + static_cast<uint32_t>(kGradientTableRows) - 1u)
                                    / static_cast<uint32_t>(kGradientTableRows);
        bgfx::TextureHandle tables[1] = { BGFX_INVALID_HANDLE };   // the common case without a heap
        std::vector<bgfx::TextureHandle> moreTables;
        if (tableCount > 1)
            moreTables.assign(tableCount, bgfx::TextureHandle(BGFX_INVALID_HANDLE));
        bgfx::TextureHandle* table = tableCount > 1 ? moreTables.data() : tables;
        std::vector<uint8_t> tableTried(tableCount, 0);
        const auto tableOf = [&](uint32_t t)
        {
            if (tableTried[t] == 0)
            {
                tableTried[t] = 1;
                const uint32_t first = t * static_cast<uint32_t>(kGradientTableRows);
                const auto rows = static_cast<int>(std::min(records - first,
                                                            static_cast<uint32_t>(kGradientTableRows)));
                table[t] = gradients::gpu::makeTable(tableTexels_.data() + first * kRowFloats, rows);
                if (bgfx::isValid(table[t]))
                    ++lastGradientCalls_.tables;
                else
                    ++lastGradientCalls_.refusedTables;
            }
            return table[t];
        };
        // Records first .. last (one run, in order) as one call per table they lie in.
        const auto drawRecords = [&](uint32_t first, uint32_t last)
        {
            while (first <= last)
            {
                const uint32_t t = first / static_cast<uint32_t>(kGradientTableRows);
                const uint32_t end = std::min(last, (t + 1u) * static_cast<uint32_t>(kGradientTableRows) - 1u);
                const bgfx::TextureHandle texture = tableOf(t);
                if (!bgfx::isValid(texture))
                {
                    for (uint32_t k = first; k <= end; ++k)
                        drawGradient(recordGradient_[k]);   // a refused table: one call each, as before
                }
                else
                {
                    bgfx::setUniform(ctx.uViewSize(), viewSize);
                    bgfx::setTexture(0, gradients::gpu::tableSampler(), texture);
                    bgfx::setVertexBuffer(0, ctx.quad());
                    bgfx::setIndexBuffer(ctx.quadIndices());
                    setRecords(primInstances + first, end - first + 1u);
                    bgfx::setState(kState);
                    bgfx::submit(view, batchProgram);
                    ++lastDraws_;
                    ++lastGradientCalls_.drawCalls;
                    ++lastGradientCalls_.batchedCalls;
                    lastGradientCalls_.batchedDraws += end - first + 1u;
                }
                first = end + 1u;
            }
        };

        for (std::size_t at = 0; at < plan_.size(); ++at)
        {
            const DrawStep& step = plan_[at];
            if (step.kind == DrawStep::Kind::text)
            {
                // v0.29.0: the runs' glyphs as text primitives with the UI program and the dynamic atlas on stage 0.
                if (!bgfx::isValid(glyphAtlas) || step.first + step.count > list.textRuns.size())
                    continue;
                const uint32_t g0 = list.textRuns[step.first].first;
                const TextRun& last = list.textRuns[step.first + step.count - 1];
                const uint32_t glyphs = last.first + last.count - g0;
                if (glyphs == 0)
                    continue;
                bgfx::setUniform(ctx.uViewSize(), viewSize);
                bgfx::setTexture(0, ctx.sTexColor(), glyphAtlas);
                if (asInstances)
                {
                    bgfx::setUniform(ctx.uUnorm8(), unorm8, kUnorm8Vec4s);
                    bgfx::setVertexBuffer(0, ctx.quad());
                    bgfx::setIndexBuffer(ctx.quadIndices());
                    setRecords(glyphInstances + g0, glyphs);
                    bgfx::setState(kState);
                    bgfx::submit(view, ctx.progUiInstanced());
                }
                else
                {
                    setVertices(textVertices + g0 * static_cast<uint32_t>(kVerticesPerPrim),
                                glyphs * static_cast<uint32_t>(kVerticesPerPrim));
                    bgfx::setState(kState);
                    bgfx::submit(view, ctx.progUi());
                }
                ++lastDraws_;
                continue;
            }
            if (step.kind == DrawStep::Kind::prims && asInstances)
            {
                // v0.26.0: the same draw call with one instance per primitive of the run.
                bgfx::setUniform(ctx.uViewSize(), viewSize);
                bgfx::setUniform(ctx.uUnorm8(), unorm8, kUnorm8Vec4s);
                bgfx::setTexture(0, ctx.sTexColor(), ctx.fontTex());
                bgfx::setVertexBuffer(0, ctx.quad());
                bgfx::setIndexBuffer(ctx.quadIndices());
                setRecords(step.first, step.count);
                bgfx::setState(kState);
                bgfx::submit(view, ctx.progUiInstanced());
                ++lastDraws_;
                continue;
            }
            if (step.kind == DrawStep::Kind::prims)
            {
                // HR's call for call; without shader draws this is the frame's one draw call over every vertex.
                bgfx::setUniform(ctx.uViewSize(), viewSize);
                bgfx::setTexture(0, ctx.sTexColor(), ctx.fontTex());
                setVertices(step.first * static_cast<uint32_t>(kVerticesPerPrim),
                            step.count * static_cast<uint32_t>(kVerticesPerPrim));
                bgfx::setState(kState);
                bgfx::submit(view, ctx.progUi());
                ++lastDraws_;
                continue;
            }
            if (step.kind == DrawStep::Kind::image)
            {
                // v0.20.0: one picture with the image program (shaders/fs_image.sc; canvas/PrimList.h ImageDraw).
                const ImageDraw& m = list.images[step.first];
                std::shared_ptr<const images::Picture> pic;
                const bgfx::TextureHandle texture = images::gpu::texture(m.id, pic);
                const bgfx::ProgramHandle program = images::gpu::program();
                const PixelRect px = imagePixels(m, info, physW, physH);
                if (!bgfx::isValid(texture) || !bgfx::isValid(program) || pic == nullptr || px.w <= 0 || px.h <= 0)
                    continue;                        // no picture, no program, or nothing of it on screen
                const int level = imageLevel(m, dpi, pic->w, pic->h);
                const ImageSampling smp = imageSampling(m, level, pic->w, pic->h);
                const images::gpu::Uniforms& u = images::gpu::uniforms();
                const float rect[4] = { m.dst.x, m.dst.y, m.dst.w, m.dst.h };
                const float uv[4] = { smp.u0, smp.v0, smp.du, smp.dv };
                const float clamp[4] = { smp.loU, smp.loV, smp.hiU, smp.hiV };
                const float mask[4] = { m.radius, m.opacity, static_cast<float>(level), 0.0f };
                bgfx::setUniform(ctx.uViewSize(), viewSize);
                bgfx::setUniform(u.rect, rect);
                bgfx::setUniform(u.uv, uv);
                bgfx::setUniform(u.clamp, clamp);
                bgfx::setUniform(u.mask, mask);
                bgfx::setTexture(0, u.sImage, texture);
                bgfx::setScissor(px16(px.x), px16(px.y), px16(px.w), px16(px.h));
                setVertices(imageVertices + step.first * static_cast<uint32_t>(kVerticesPerPrim),
                            static_cast<uint32_t>(kVerticesPerPrim));
                bgfx::setState(kState);
                bgfx::submit(view, program);
                ++lastDraws_;
                continue;
            }
            if (step.kind == DrawStep::Kind::gradient)
            {
                // v0.29.0: one gradient with the gradient program (shaders/fs_gradient.sc; canvas/PrimList.h
                // GradientDraw), its numbers from gradientShading; or, at the first of a batched run, the run's records
                // (gpu/BgfxSink.h "Gradient runs"), the rest of the run then drawn.
                const int32_t slot = gradientSlot_[at];
                if (slot == -1)
                {
                    drawGradient(step.first);
                    continue;
                }
                if (slot < 0)
                    continue;                        // nothing of it on screen
                uint32_t last = static_cast<uint32_t>(slot);
                std::size_t next = at + 1;
                for (; next < plan_.size() && plan_[next].kind == DrawStep::Kind::gradient; ++next)
                    if (gradientSlot_[next] >= 0)
                        last = static_cast<uint32_t>(gradientSlot_[next]);
                drawRecords(static_cast<uint32_t>(slot), last);
                at = next - 1;                       // the run's other steps are drawn
                continue;
            }
            const ShaderDraw& s = list.shaders[step.first];
            const bgfx::ProgramHandle program = shaders::detail::program(s.id);
            const PixelRect px = shaderPixels(s, info, physW, physH);
            if (!bgfx::isValid(program) || px.w <= 0 || px.h <= 0)
                continue;                            // no program, or nothing of it on screen: no draw call
            const float rect[4] = { s.rect.x, s.rect.y, s.rect.w, s.rect.h };
            bgfx::setUniform(ctx.uViewSize(), viewSize);
            bgfx::setUniform(shaders::detail::uRect(), rect);
            bgfx::setUniform(shaders::detail::uParams(), s.params, 4);
            shaders::detail::bindTextures(s.id);     // 0.25.0: its samplers' textures; none without samplers
            bgfx::setScissor(px16(px.x), px16(px.y), px16(px.w), px16(px.h));
            setVertices(primVertices + step.first * static_cast<uint32_t>(kVerticesPerPrim),
                        static_cast<uint32_t>(kVerticesPerPrim));
            bgfx::setState(kState);
            bgfx::submit(view, program);
            ++lastDraws_;
        }
        for (uint32_t t = 0; t < tableCount; ++t)
            if (bgfx::isValid(table[t]))
                bgfx::destroy(table[t]);             // bgfx frees it after the frame that reads it
        dropSpill();
        lastVertices_ = n + primInstances * static_cast<uint32_t>(kVerticesPerPrim);
        lastBytes_ = n * static_cast<uint32_t>(sizeof(Vtx)) + nInstances * static_cast<uint32_t>(kInstanceBytes);
        lastGeometry_ = asInstances ? Geometry::instances : Geometry::vertices;
        lastSkipped_ = skipped;
        gGradientsNotDrawn.fetch_add(skipped.gradientsNotDrawn, std::memory_order_relaxed);
        gWithoutAtlas.fetch_add(skipped.textRunsWithoutAtlas, std::memory_order_relaxed);
        gStaleRuns.fetch_add(skipped.staleTextRuns, std::memory_order_relaxed);
        return Result::submitted;
    }

    uint32_t BgfxSink::imageTextureCount() noexcept { return images::gpu::textureCount(); }
}
