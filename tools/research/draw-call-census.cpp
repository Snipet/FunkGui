// Draw-call census of the examples' real frames, and a prototype of an order-safe batch planner.
#define main fg_examples_main
#include "../../test/unit/examples.cpp"
#undef main
#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/core/Theme.h>
#include <random>
#include <map>
using namespace funkgui;
struct Item { DrawStep::Kind k; uint32_t i; float x0, y0, x1, y1; };
struct Batch { uint64_t key; std::vector<uint32_t> items; };
static std::vector<Item> itemsOf(const PrimList& l) {
    std::vector<DrawStep> st; drawSteps(l, st); std::vector<Item> v;
    auto clip = [](Item& it, bool c, const Rect& r) { if (c) { it.x0 = std::max(it.x0, r.x); it.y0 = std::max(it.y0, r.y); it.x1 = std::min(it.x1, r.x + r.w); it.y1 = std::min(it.y1, r.y + r.h); } };
    for (auto& s : st) for (uint32_t n = 0; n < s.count; ++n) {
        const uint32_t i = s.first + n; Item it{ s.kind, i, 0, 0, 0, 0 }; const float a = kImageApron;
        switch (s.kind) {
        case DrawStep::Kind::prims: { auto& p = l.prims[i]; it.x0 = p.x0; it.y0 = p.y0; it.x1 = p.x1; it.y1 = p.y1; break; }
        case DrawStep::Kind::text: { auto& b = l.textRuns[i].bounds; it.x0 = b.x; it.y0 = b.y; it.x1 = b.x + b.w; it.y1 = b.y + b.h; break; }
        case DrawStep::Kind::image: { auto& d = l.images[i]; it.x0 = d.dst.x - a; it.y0 = d.dst.y - a; it.x1 = d.dst.x + d.dst.w + a; it.y1 = d.dst.y + d.dst.h + a; clip(it, d.clipped, d.clip); break; }
        case DrawStep::Kind::gradient: { auto& d = l.gradients[i]; it.x0 = d.rect.x - a; it.y0 = d.rect.y - a; it.x1 = d.rect.x + d.rect.w + a; it.y1 = d.rect.y + d.rect.h + a; clip(it, d.clipped, d.clip); break; }
        case DrawStep::Kind::shader: { auto& d = l.shaders[i]; it.x0 = d.rect.x - a; it.y0 = d.rect.y - a; it.x1 = d.rect.x + d.rect.w + a; it.y1 = d.rect.y + d.rect.h + a; clip(it, d.clipped, d.clip); break; }
        }
        v.push_back(it);
    }
    return v;
}
// what merges: 0 prims, text; 1 + gradients; 2 + same picture; 3 + small pictures in one atlas; 4 + one text atlas
static uint64_t keyOf(const PrimList& l, const Item& it, uint32_t n, int level) {
    switch (it.k) {
    case DrawStep::Kind::prims: return 1;
    case DrawStep::Kind::text: return level >= 4 ? 1 : 2;
    case DrawStep::Kind::gradient: return level >= 1 ? 3 : (uint64_t{ 1 } << 40) + n;
    case DrawStep::Kind::image: { const auto id = l.images[it.i].id; if (level < 2) return (uint64_t{ 1 } << 40) + n;
        if (level >= 3) { auto p = images::picture(id); if (p && p->w <= 256 && p->h <= 256) return 4; }
        return (uint64_t{ 2 } << 40) + id; }
    default: return (uint64_t{ 1 } << 40) + n; }
}
// The planner: an item joins the earliest batch of its key that is not below anything it overlaps.
static std::vector<Batch> plan(const PrimList& l, const std::vector<Item>& v, int level, float cell) {
    std::vector<Batch> out; std::map<uint64_t, std::vector<uint32_t>> byKey;
    const int gw = std::max(1, static_cast<int>(static_cast<float>(l.info.logicalW) / cell) + 1), gh = std::max(1, static_cast<int>(static_cast<float>(l.info.logicalH) / cell) + 1);
    std::vector<uint32_t> grid(static_cast<size_t>(gw) * static_cast<size_t>(gh), 0);
    for (uint32_t n = 0; n < v.size(); ++n) {
        const Item& it = v[n];
        if (!(it.x1 > it.x0 && it.y1 > it.y0) || it.x1 <= 0 || it.y1 <= 0 || it.x0 >= static_cast<float>(l.info.logicalW) || it.y0 >= static_cast<float>(l.info.logicalH)) continue;
        auto c = [cell](float q, int m) { return std::clamp(static_cast<int>(std::floor(q / cell)), 0, m - 1); };
        const int cx0 = c(it.x0, gw), cx1 = c(it.x1, gw), cy0 = c(it.y0, gh), cy1 = c(it.y1, gh);
        uint32_t low = 0;                                   // batch index + 1 of the highest thing under it
        for (int y = cy0; y <= cy1; ++y) for (int x = cx0; x <= cx1; ++x) low = std::max(low, grid[static_cast<size_t>(y * gw + x)]);
        const uint32_t from = low == 0 ? 0 : low - 1;
        auto& ks = byKey[keyOf(l, it, n, level)];
        auto at = std::lower_bound(ks.begin(), ks.end(), from);
        uint32_t b;
        if (at != ks.end()) b = *at; else { b = static_cast<uint32_t>(out.size()); out.push_back({ keyOf(l, it, n, level), {} }); ks.push_back(b); }
        out[b].items.push_back(n);
        for (int y = cy0; y <= cy1; ++y) for (int x = cx0; x <= cx1; ++x) { auto& g = grid[static_cast<size_t>(y * gw + x)]; g = std::max(g, b + 1); }
    }
    return out;
}
static std::vector<Batch> planExact(const PrimList& l, const std::vector<Item>& v, int level) {
    struct Placed { float x0, y0, x1, y1; uint32_t b; };
    constexpr float cell = 32; const int gw = static_cast<int>(static_cast<float>(l.info.logicalW) / cell) + 1, gh = static_cast<int>(static_cast<float>(l.info.logicalH) / cell) + 1;
    struct Bucket { std::vector<Placed> items; uint32_t top = 0; uint32_t floor = 0; };
    static std::vector<Bucket> grid; grid.resize(static_cast<size_t>(gw) * static_cast<size_t>(gh)); for (auto& g : grid) { g.items.clear(); g.top = g.floor = 0; }
    std::vector<Batch> out; std::map<uint64_t, std::vector<uint32_t>> byKey;
    for (uint32_t n = 0; n < v.size(); ++n) { const Item& it = v[n];
        if (!(it.x1 > it.x0 && it.y1 > it.y0) || it.x1 <= 0 || it.y1 <= 0 || it.x0 >= static_cast<float>(l.info.logicalW) || it.y0 >= static_cast<float>(l.info.logicalH)) continue;
        auto c = [](float q, int m) { return std::clamp(static_cast<int>(std::floor(q / cell)), 0, m - 1); };
        const int cx0 = c(it.x0, gw), cx1 = c(it.x1, gw), cy0 = c(it.y0, gh), cy1 = c(it.y1, gh); uint32_t low = 0;
        for (int y = cy0; y <= cy1; ++y) for (int x = cx0; x <= cx1; ++x) { const Bucket& g = grid[static_cast<size_t>(y * gw + x)]; low = std::max(low, g.floor);
            if (g.top > low) for (const Placed& q : g.items) if (q.b > low && !(it.x1 <= q.x0 || it.x0 >= q.x1 || it.y1 <= q.y0 || it.y0 >= q.y1)) low = q.b; }
        const uint64_t key = keyOf(l, it, n, level); auto& ks = byKey[key]; auto at = std::lower_bound(ks.begin(), ks.end(), low == 0 ? 0 : low - 1); uint32_t b;
        if (at != ks.end()) b = *at; else { b = static_cast<uint32_t>(out.size()); out.push_back({ key, {} }); ks.push_back(b); }
        out[b].items.push_back(n);
        for (int y = cy0; y <= cy1; ++y) for (int x = cx0; x <= cx1; ++x) { Bucket& g = grid[static_cast<size_t>(y * gw + x)];
            const bool covers = it.x0 <= static_cast<float>(x) * cell && it.y0 <= static_cast<float>(y) * cell && it.x1 >= static_cast<float>(x + 1) * cell && it.y1 >= static_cast<float>(y + 1) * cell;
            if (covers) { if (b + 1 >= g.top) { g.items.clear(); } g.floor = std::max(g.floor, b + 1); }   // everything under it is covered: one number
            else { if (g.items.size() >= 64) { for (auto& q : g.items) g.floor = std::max(g.floor, q.b); g.items.clear(); } g.items.push_back({ it.x0, it.y0, it.x1, it.y1, b + 1 }); }
            g.top = std::max(g.top, b + 1); }
    }
    return out;
}
static PrimList reordered(const PrimList& l, const std::vector<Item>& v, const std::vector<Batch>& bs) {
    PrimList o; o.info = l.info;
    const auto P = [&] { return static_cast<uint32_t>(o.prims.size()); }; const auto SH = [&] { return static_cast<uint32_t>(o.shaders.size()); };
    const auto IM = [&] { return static_cast<uint32_t>(o.images.size()); }; const auto GR = [&] { return static_cast<uint32_t>(o.gradients.size()); };
    for (auto& b : bs) for (auto n : b.items) { const Item& it = v[n];
        if (it.k == DrawStep::Kind::prims) o.prims.push_back(l.prims[it.i]);
        else if (it.k == DrawStep::Kind::image) { auto d = l.images[it.i]; d.at = P(); d.shaderAt = SH(); o.images.push_back(d); }
        else if (it.k == DrawStep::Kind::gradient) { auto d = l.gradients[it.i]; d.at = P(); d.shaderAt = SH(); d.imageAt = IM(); o.gradients.push_back(d); }
        else if (it.k == DrawStep::Kind::shader) { auto d = l.shaders[it.i]; d.at = P(); o.shaders.push_back(d); }
        else { auto r = l.textRuns[it.i]; r.at = P(); r.shaderAt = SH(); r.imageAt = IM(); r.gradientAt = GR(); const auto f = static_cast<uint32_t>(o.runGlyphs.size());
            for (uint32_t g = 0; g < r.count; ++g) o.runGlyphs.push_back(l.runGlyphs[r.first + g]); r.first = f; o.textRuns.push_back(r); }
    }
    return o;
}
static size_t today(const PrimList& l, bool coalesce) {
    std::vector<DrawStep> a, b; drawSteps(l, a); if (!coalesce) return a.size(); coalesceText(l, a, b); size_t n = 0;
    const int pw = static_cast<int>(static_cast<float>(l.info.logicalW) * l.info.dpi), ph = static_cast<int>(static_cast<float>(l.info.logicalH) * l.info.dpi);
    for (auto& s : b) { bool on = true;
        if (s.kind == DrawStep::Kind::image) { auto r = imagePixels(l.images[s.first], l.info, pw, ph); on = r.w > 0 && r.h > 0; }
        if (s.kind == DrawStep::Kind::gradient) { auto r = gradientPixels(l.gradients[s.first], l.info, pw, ph); on = r.w > 0 && r.h > 0; }
        n += on ? 1 : 0; }
    return n;
}
static size_t diffs(const PrimList& a, const PrimList& b) {
    const Image x = rasterise(a, FontService::get().atlas(), 1), y = rasterise(b, FontService::get().atlas(), 1); size_t d = 0;
    if (x.rgba.size() != y.rgba.size()) return ~size_t{ 0 };
    for (size_t i = 0; i < x.rgba.size(); ++i) d += x.rgba[i] != y.rgba[i] ? 1 : 0; return d;
}
static void report(const char* name, const PrimList& l) {
    const auto v = itemsOf(l); std::printf("%-18s %5zu %4zu %4zu %4zu %3zu | %4zu %4zu |", name, l.prims.size(), l.runGlyphs.size(), l.images.size(), l.gradients.size(), l.shaders.size(), today(l, false), today(l, true));
    size_t d = 0;
    for (int k = 0; k <= 4; ++k) { auto p = planExact(l, v, k); std::printf(" %4zu", p.size()); d += diffs(l, reordered(l, v, p)); }
    const auto time = [&](auto f) { const auto t0 = std::chrono::steady_clock::now(); size_t s = 0; for (int i = 0; i < 100; ++i) s += f(); static volatile size_t sink; sink = s; return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 100; };
    std::printf(" | %5.0f us (items %4.0f, today's %4.0f) | diff %zu\n", time([&] { return planExact(l, v, 3).size(); }), time([&] { return itemsOf(l).size(); }), time([&] { return today(l, true); }), d);
}
int main() {
    const HeadlessGuiScope gui;
    std::printf("%-18s %5s %4s %4s %4s %3s | %4s %4s | %4s %4s %4s %4s %4s | %4s %4s |\n", "frame", "prims", "tgly", "img", "grad", "shd", "raw", "now", "reor", "+gr", "+pic", "+icn", "+txt", "", "");
    for (const Example& ex : examples()) { auto p = ex.make(); HeadlessHost h(*p, 0, 1.0f); run(h, ex.animated); report(ex.name, h.draw()); }
    // A list: 30 rows, each a row box, an icon (6 distinct), a loaded-face label, a gradient badge with text on it.
    const uint16_t inter = notes::loadInter(examplesDir().parent_path() / "fonts" / "Inter" / "Inter-Regular-Latin.ttf");
    std::vector<uint8_t> px(32 * 32 * 4, 200);
    for (uint32_t i = 0; i < 6; ++i) images::set(900001 + i, 32, 32, px.data());
    { Canvas c(FontService::get().atlas()); FrameInfo fi; fi.logicalW = 480; fi.logicalH = 960; fi.dpi = 1.0f; c.begin(fi);
      for (int i = 0; i < 30; ++i) { const float y = 32.0f * static_cast<float>(i); const Col bg{ 40, 44, 52 }, fg{ 230, 230, 230 };
        c.rrect(4, y + 1, 472, 30, 6, bg); c.image(900001 + static_cast<uint32_t>(i % 6), Rect{ 10, y + 6, 20, 20 });
        TextStyle t; t.font = inter; t.px = 14; c.text("Row label", 40, y + 8, t, fg);
        c.gradient(Rect{ 400, y + 6, 60, 20 }, Gradient::linear(90, Col{ 80, 120, 250 }, Col{ 160, 80, 250 }), 10); c.text("New", 410, y + 9, t, fg); }
      report("list of 30 rows", c.end()); }
    { Canvas c(FontService::get().atlas()); FrameInfo fi; fi.logicalW = 1600; fi.logicalH = 1000; fi.dpi = 1; c.begin(fi); std::mt19937 g(3);
      for (int i = 0; i < 20000; ++i) { const float x = static_cast<float>(g() % 1580), y = static_cast<float>(g() % 980); if (i % 10 == 0) c.image(900001 + g() % 6, Rect{ x, y, 16, 16 }); else c.rrect(x, y, 14, 9, 2, Col{ 200, 90, 90 }); }
      report("20,000 random", c.end()); }
    std::printf("exact on random scenes: ");
    std::mt19937 rng(7); size_t bad = 0, before = 0, after = 0, scenes = 200;
    auto pictures = std::vector<uint32_t>{};
    { auto p = examples()[3].make(); HeadlessHost h(*p, 0, 1.0f); h.tick(30); const auto& l = h.draw(); 
      for (size_t s = 0; s < scenes; ++s) { Canvas c(FontService::get().atlas()); FrameInfo fi; fi.logicalW = 320; fi.logicalH = 240; fi.dpi = s % 2 ? 1.0f : 1.5f; fi.clear = Col{ 20, 22, 26 }; c.begin(fi);
        auto f = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
        for (int i = 0; i < 60; ++i) { const float x = f(-10, 300), y = f(-10, 220), w = f(4, 70), hh = f(4, 40); const Col q{ static_cast<uint8_t>(rng()), static_cast<uint8_t>(rng()), static_cast<uint8_t>(rng()), static_cast<uint8_t>(80 + rng() % 176) };
            switch (rng() % 4) { case 0: c.rrect(x, y, w, hh, 4, q); break;
            case 1: { TextStyle t; t.font = inter; t.px = f(9, 22); c.text("Label gy", x, y, t, q); break; }
            case 2: c.image(l.images[rng() % l.images.size()].id, Rect{ x, y, w, hh }); break;
            default: c.gradient(Rect{ x, y, w, hh }, Gradient::linear(f(0, 360), q, Col{ 250, 90, 60, 200 }), 5.0f); } }
        const PrimList& r = c.end(); const auto v = itemsOf(r); before += today(r, true); for (int k : { 0, 3, 4 }) { auto b = planExact(r, v, k); if (k == 3) after += b.size(); bad += diffs(r, reordered(r, v, b)); } } }
    std::printf("%zu scenes, %zu differing bytes, calls %zu -> %zu\n", scenes, bad, before, after);
}
