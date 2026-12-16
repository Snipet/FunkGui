// FUNKGUI_TEST name=fg.ui.layout_robust timeout=300 gpu=0
//
// fg.ui.layout_robust: ui::LayoutTree (ui/Layout.h, "Robustness") under hostile input. Spec rows only.
// - hang.*: the review's trigger (an item with grow(inf) beside one with grow(1)), two grow(1e38) that overflow their
//   sum, shrink(inf): compute() returns and every rectangle is finite.
// - numeric.*: p(inf), w(inf), NaN margins, a NaN/inf measure answer, compute() in a NaN/inf space: finite boxes within
//   ±kMaxLayoutPx; a sane tree beside them is not moved.
// - fuzz.*: 10,000 random trees (1..24 nodes, every layout property drawn from NaN, ±inf, ±1e38, ±3.4e38, denormals,
//   negative and ordinary sizes, px/percent/auto; random measure answers and pixel scales): all finish within a
//   generous bound and every value of every LayoutBox is finite and within ±kMaxLayoutPx (sizes 0..kMaxLayoutPx).
// - depth.*: a chain of 100,000 nodes (built iteratively) lays out: levels below kMaxDepth are displayed, the rest are
//   dropped (droppedNodes() counts them, their boxes are empty); stack_per_level measures the stack one level of the
//   recursive passes uses (the address of a local in a measure function at the deepest laid-out level, against the
//   caller's), for the worst of several shapes, and asserts it stays under 4 KB (so kMaxDepth levels fit in 1 MB).
// - small_stack.* (POSIX only, not Windows or Emscripten): the same 100,000-deep layout, and a 100,000-deep ui::Element
//   tree built, deep-copied and destroyed, on a thread with a 512 KB stack.

#include <funkgui/test/Harness.h>
#include <funkgui/ui/Element.h>
#include <funkgui/ui/Layout.h>
#include <funkgui/ui/Style.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <pthread.h>
#define FG_SMALL_STACK_ROWS 1
#else
#define FG_SMALL_STACK_ROWS 0
#endif

namespace T = funkgui::test;
namespace ui = funkgui::ui;

namespace
{
    constexpr float kInf = std::numeric_limits<float>::infinity();
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

    bool finiteRect(const funkgui::Rect& r, bool sizesNonNegative = true)
    {
        const float M = ui::kMaxLayoutPx;
        auto in = [&](float v, float lo) { return std::isfinite(v) && v >= lo && v <= M; };
        const float lo = sizesNonNegative ? 0.0f : -M;
        return in(r.x, -M) && in(r.y, -M) && in(r.w, lo) && in(r.h, lo);
    }

    bool finiteEdges(const ui::Edges<float>& e, float lo)
    {
        auto in = [&](float v) { return std::isfinite(v) && v >= lo && v <= ui::kMaxLayoutPx; };
        return in(e.top) && in(e.right) && in(e.bottom) && in(e.left);
    }

    bool finiteBox(const ui::LayoutBox& b)
    {
        return finiteRect(b.rect) && finiteRect(b.absRect) && finiteRect(b.paddingRect) && finiteRect(b.contentRect)
            && finiteEdges(b.margin, -ui::kMaxLayoutPx) && finiteEdges(b.border, 0.0f) && finiteEdges(b.padding, 0.0f)
            && std::isfinite(b.scrollSize.w) && std::isfinite(b.scrollSize.h) && b.scrollSize.w >= 0.0f
            && b.scrollSize.h >= 0.0f && b.scrollSize.w <= ui::kMaxLayoutPx && b.scrollSize.h <= ui::kMaxLayoutPx;
    }

    bool allFinite(const ui::LayoutTree& t)
    {
        for (ui::NodeId i = 0; i < t.size(); ++i)
            if (!finiteBox(t.box(i)))
                return false;
        return true;
    }

    // A measure function answering fixed (possibly hostile) numbers.
    struct Fixed
    {
        float w = 0.0f, h = 0.0f;
        static ui::Size measure(void* ctx, float, ui::MeasureMode, float, ui::MeasureMode)
        {
            const Fixed* f = static_cast<const Fixed*>(ctx);
            return { f->w, f->h };
        }
    };

    // xorshift64*: deterministic on every platform.
    struct Rng
    {
        uint64_t s = 0x9e3779b97f4a7c15ull;
        uint64_t next()
        {
            s ^= s >> 12;
            s ^= s << 25;
            s ^= s >> 27;
            return s * 2685821657736338717ull;
        }
        uint32_t below(uint32_t n) { return static_cast<uint32_t>((next() >> 33) % n); }
        float number()
        {
            static const float kHostile[] = { kNaN, kInf, -kInf, 1e38f, -1e38f, 3.4e38f, -3.4e38f, 1e-40f, -1e-40f,
                                              -5.0f, -1e7f, 0.0f, 1.0f, 10.0f, 37.5f, 100.0f, 1e7f, 1e9f, 0.5f };
            return kHostile[below(sizeof kHostile / sizeof kHostile[0])];
        }
        ui::Length length()
        {
            switch (below(4))
            {
                case 0: return ui::auto_();
                case 1: return ui::pct(number());
                default: return ui::Length(number());
            }
        }
    };

    ui::LayoutProps hostileProps(Rng& r)
    {
        ui::LayoutProps s;
        s.display = r.below(12) == 0 ? ui::Display::none : ui::Display::flex;
        s.position = r.below(5) == 0 ? ui::Position::absolute : ui::Position::relative;
        s.flexDirection = static_cast<ui::FlexDirection>(r.below(4));
        s.flexWrap = static_cast<ui::FlexWrap>(r.below(3));
        s.alignItems = static_cast<ui::FlexAlign>(r.below(9));
        s.alignSelf = static_cast<ui::FlexAlign>(r.below(9));
        s.alignContent = static_cast<ui::FlexAlign>(r.below(9));
        s.justifyContent = static_cast<ui::FlexAlign>(r.below(9));
        s.overflowX = static_cast<ui::Overflow>(r.below(3));
        s.overflowY = static_cast<ui::Overflow>(r.below(3));
        s.flexGrow = r.number();
        s.flexShrink = r.number();
        s.aspectRatio = r.below(3) == 0 ? r.number() : 0.0f;
        s.flexBasis = r.length();
        s.width = r.length();
        s.height = r.length();
        s.minWidth = r.length();
        s.minHeight = r.length();
        s.maxWidth = r.length();
        s.maxHeight = r.length();
        s.rowGap = r.length();
        s.columnGap = r.length();
        s.inset = { r.length(), r.length(), r.length(), r.length() };
        s.margin = { r.length(), r.length(), r.length(), r.length() };
        s.padding = { r.length(), r.length(), r.length(), r.length() };
        s.border = { r.number(), r.number(), r.number(), r.number() };
        return s;
    }

    // The stack one level of the recursive passes uses: the deepest address seen by a measure function at the
    // deepest laid-out level, against the caller's.
    uintptr_t gProbeLo = 0, gProbeHi = 0;

    ui::Size stackProbe(void*, float, ui::MeasureMode, float, ui::MeasureMode)
    {
        volatile char here = 0;
        const uintptr_t a = reinterpret_cast<uintptr_t>(&here);
        if (gProbeLo == 0 || a < gProbeLo) gProbeLo = a;
        if (a > gProbeHi) gProbeHi = a;
        return { 10.0f, 10.0f };
    }

    // A chain of `depth` nodes (each the only child of the previous); `shape` picks the styles. Returns the leaf.
    ui::NodeId chain(ui::LayoutTree& t, int depth, int shape)
    {
        t.clear();
        ui::NodeId parent = ui::kNoNode;
        for (int i = 0; i < depth; ++i)
        {
            ui::Style s;
            switch (shape)
            {
                case 0: s.flexCol(); break;                                       // columns, auto sizes
                case 1: s.flexRow(); break;                                       // rows: fit-content widths
                case 2: (i % 2 == 0 ? s.flexRow() : s.flexCol()).p(1); break;    // alternating, padded
                case 3: s.flexCol().flexWrap().h(5000.0f).w(ui::pct(90)); break; // column wrap at a px height
                case 4: (i % 3 == 0 ? s.absolute().left(1) : s.flexRow().grow(1)); break;
                default: break;
            }
            parent = t.add(parent, s);
        }
        return parent;
    }

    // Lays out 100,000 nested nodes; true when the depth limit held (checked by the caller).
    struct DeepResult
    {
        uint32_t dropped = 0;
        bool lastLaidOutShown = false, firstDroppedHidden = false, finite = false;
    };

    DeepResult deepLayout(int depth)
    {
        ui::LayoutTree t;
        t.reserve(static_cast<size_t>(depth));
        chain(t, depth, 2);
        t.compute(800.0f, 600.0f, 2.0f);
        DeepResult r;
        r.dropped = t.droppedNodes();
        r.lastLaidOutShown = t.box(ui::kMaxDepth - 1).displayed;
        r.firstDroppedHidden = !t.box(ui::kMaxDepth).displayed && t.box(ui::kMaxDepth).rect.w == 0.0f
                            && !t.box(static_cast<ui::NodeId>(depth - 1)).displayed;
        r.finite = allFinite(t);
        return r;
    }

    // A 100,000-deep Element tree, built from the leaf up, copied deeply and destroyed: no recursion per level.
    bool deepElements(int depth)
    {
        ui::Element e = ui::text("leaf");
        for (int i = 0; i < depth; ++i)
            e = ui::div().p(1).child(std::move(e));
        ui::Element copy = e;                        // deep, iterative
        size_t levels = 0;
        const ui::Element* p = &copy;
        while (p->childCount() == 1)
        {
            p = &p->childAt(0);
            ++levels;
        }
        return levels == static_cast<size_t>(depth) && p->textValue() == "leaf";
    }

#if FG_SMALL_STACK_ROWS
    struct SmallStackJob
    {
        DeepResult layout;
        bool elements = false;
    };

    void* smallStackMain(void* arg)
    {
        auto* job = static_cast<SmallStackJob*>(arg);
        job->layout = deepLayout(100000);
        job->elements = deepElements(100000);
        return nullptr;
    }
#endif
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.layout_robust", "", argc, argv);

    // ---- hangs --------------------------------------------------------------------------------------------------------
    {
        ui::LayoutTree t;
        const ui::NodeId root = t.add(ui::kNoNode, ui::Style().flex().w(300));
        t.add(root, ui::Style().grow(kInf).h(5));
        t.add(root, ui::Style().grow(1).h(5));
        t.compute(400, 300);
        P.eq("hang.grow_inf_returns", allFinite(t), 1);
        P.near("hang.grow_inf_root", t.box(root).absRect.w, 300.0, 0.0);
    }
    {
        ui::LayoutTree t;
        const ui::NodeId root = t.add(ui::kNoNode, ui::Style().flex().w(300));
        t.add(root, ui::Style().grow(1e38f).h(5));
        t.add(root, ui::Style().grow(1e38f).h(5));
        t.add(root, ui::Style().grow(3.4e38f).w(10).h(5));
        t.compute(400, 300);
        P.eq("hang.grow_overflow_returns", allFinite(t), 1);
        P.le("hang.grow_overflow_fits", t.box(1).absRect.w + t.box(2).absRect.w + t.box(3).absRect.w, 300.01);
    }
    {
        ui::LayoutTree t;
        const ui::NodeId root = t.add(ui::kNoNode, ui::Style().flex().w(100));
        t.add(root, ui::Style().w(200).shrink(kInf));
        t.add(root, ui::Style().w(200).shrink(kNaN));
        t.add(root, ui::Style().w(200).shrink(-kInf));
        t.compute(400, 300);
        P.eq("hang.shrink_inf_returns", allFinite(t), 1);
    }

    // ---- non-finite values ------------------------------------------------------------------------------------------
    {
        ui::LayoutTree t;
        Fixed nanText{ kNaN, kInf };
        const ui::NodeId root = t.add(ui::kNoNode, ui::Style().flex().flexCol().p(kInf));
        const ui::NodeId a = t.add(root, ui::Style().w(kInf).h(kNaN).m(kNaN));
        const ui::NodeId b = t.add(root, ui::Style().w(ui::pct(kInf)).minH(-kInf).maxW(kNaN).aspect(kInf));
        const ui::NodeId c = t.add(root, ui::Style().border(kInf).gap(kNaN).basis(kNaN));
        t.setMeasure(c, &Fixed::measure, &nanText);
        const ui::NodeId d = t.add(root, ui::Style().w(1e30f).h(ui::pct(1e30f)).top(kInf).left(1e38f));
        t.compute(400, 300);
        P.eq("numeric.all_finite", allFinite(t), 1);
        P.eq("numeric.padding_inf_is_0", t.box(root).padding.top == 0.0f && t.box(root).padding.left == 0.0f, 1);
        P.eq("numeric.width_inf_is_auto", t.box(a).absRect.w == 400.0f, 1);   // stretched in the column, as auto
        P.eq("numeric.width_1e30_clamped", t.box(d).absRect.w == ui::kMaxLayoutPx, 1);
        P.eq("numeric.displayed", t.box(a).displayed && t.box(b).displayed && t.box(c).displayed, 1);
        t.compute(kNaN, kInf, kInf);
        P.eq("numeric.hostile_space", allFinite(t), 1);
        t.compute(-kInf, kNaN, kNaN);
        P.eq("numeric.hostile_space2", allFinite(t), 1);
    }
    {
        // A sane tree is untouched by the sanitising: a row of three with grow, gap and padding.
        ui::LayoutTree t;
        const ui::NodeId root = t.add(ui::kNoNode, ui::Style().flex().gap(10).p(5).w(330));
        t.add(root, ui::Style().grow(1).h(20));
        t.add(root, ui::Style().grow(2).h(20).m(-3));
        t.add(root, ui::Style().w(ui::pct(10)).h(20));
        t.compute(800, 600);
        const funkgui::Rect r1 = t.box(1).absRect, r2 = t.box(2).absRect, r3 = t.box(3).absRect;
        // inner 320, gaps 20, the 10% item 32, margins -6: 274 px shared 1:2
        P.near("numeric.sane.r1x", r1.x, 5.0, 1e-4);
        P.near("numeric.sane.r1w", r1.w, 274.0 / 3.0, 1e-3);
        P.near("numeric.sane.r2x", r2.x, 5.0 + 274.0 / 3.0 + 10.0 - 3.0, 1e-3);
        P.near("numeric.sane.r2w", r2.w, 548.0 / 3.0, 1e-3);
        P.near("numeric.sane.r3x", r3.x, 293.0, 1e-3);
        P.near("numeric.sane.r3w", r3.w, 32.0, 1e-4);
    }

    // ---- fuzz: 10,000 hostile trees ---------------------------------------------------------------------------------
    {
        Rng rng;
        ui::LayoutTree t;
        std::vector<Fixed> measures(32);
        int bad = 0;
        uint64_t nodes = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int tree = 0; tree < 10000; ++tree)
        {
            t.clear();
            const uint32_t count = 1 + rng.below(24);
            for (uint32_t i = 0; i < count; ++i)
            {
                const ui::NodeId parent = i == 0 ? ui::kNoNode : static_cast<ui::NodeId>(rng.below(i));
                const ui::NodeId id = t.add(parent, hostileProps(rng));
                if (rng.below(3) == 0)
                {
                    measures[i] = { rng.number(), rng.number() };
                    t.setMeasure(id, &Fixed::measure, &measures[i]);
                }
            }
            const float scales[] = { 0.0f, 1.0f, 2.0f, kNaN, kInf, -1.0f, 1e30f };
            t.compute(rng.number(), rng.number(), scales[rng.below(7)]);
            nodes += count;
            if (!allFinite(t))
                ++bad;
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.1f", ms);
        P.note("fuzz_ms", buf);
        std::printf("NOTE     fuzz: 10,000 hostile trees (%llu nodes) in %.1f ms\n",
                    static_cast<unsigned long long>(nodes), ms);
        P.eq("fuzz.all_finite", bad, 0);
        P.le("fuzz.generous_ms", ms, 60000.0);
    }

    // ---- depth --------------------------------------------------------------------------------------------------------
    {
        const DeepResult r = deepLayout(100000);
        P.eq("depth.dropped", static_cast<int64_t>(r.dropped), 100000 - ui::kMaxDepth);
        P.eq("depth.last_level_laid_out", r.lastLaidOutShown, 1);
        P.eq("depth.beyond_hidden", r.firstDroppedHidden, 1);
        P.eq("depth.finite", r.finite, 1);
        P.eq("depth.elements_deep_copy", deepElements(100000), 1);

        double worst = 0.0;
        for (int shape = 0; shape < 5; ++shape)
        {
            ui::LayoutTree t;
            const ui::NodeId leaf = chain(t, ui::kMaxDepth, shape);
            t.setMeasure(leaf, &stackProbe, nullptr);
            volatile char base = 0;
            const uintptr_t b = reinterpret_cast<uintptr_t>(&base);
            gProbeLo = gProbeHi = 0;
            t.compute(800.0f, 600.0f);
            const uintptr_t far = gProbeLo < b ? gProbeLo : gProbeHi;   // whichever way the stack grows
            const double used = static_cast<double>(far > b ? far - b : b - far);
            const double perLevel = used / static_cast<double>(ui::kMaxDepth - 1);
            std::printf("NOTE     stack: shape %d, %.0f bytes over %d levels, %.0f bytes a level\n", shape, used,
                        ui::kMaxDepth - 1, perLevel);
            P.eq("depth.probe_reached_" + std::to_string(shape), gProbeLo != 0, 1);
            if (perLevel > worst)
                worst = perLevel;
        }
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.0f", worst);
        P.note("stack_bytes_per_level", buf);
        P.le("depth.stack_per_level", worst, 4096.0);
    }

#if FG_SMALL_STACK_ROWS
    {
        SmallStackJob job;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        pthread_t th;
        const bool started = pthread_create(&th, &attr, &smallStackMain, &job) == 0;
        if (started)
            pthread_join(th, nullptr);
        pthread_attr_destroy(&attr);
        P.eq("small_stack.started", started, 1);
        P.eq("small_stack.layout", job.layout.finite && job.layout.dropped == 100000 - ui::kMaxDepth, 1);
        P.eq("small_stack.elements", job.elements, 1);
    }
#endif

    return P.finish();
}
