// FUNKGUI_TEST name=fg.ui.fix.selector timeout=300 gpu=0
//
// fg.ui.fix.selector (FIX-UI-B, REVIEW-A #11): StyleSheet's selector matching is greedy (each child-combined run of
// compounds at the nearest ancestor where it matches) instead of backtracking. Proved equal to the backtracking
// matcher it replaced, kept here as the reference, on 10,000 random selector/tree pairs (types, classes, :hover,
// descendant and child combinators) through a View's computed styles; and the exponential case of the review
// (`.z .a .a .a .a .a` over a chain of `.a`) timed (a note). Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace ui = funkgui::ui;
using funkgui::Col;
using namespace funkgui::ui;
using uitest::FnView;

namespace
{
    constexpr Col kMark{ 1, 2, 3, 255 };

    uint32_t rng(uint32_t& s)
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }

    struct TNode
    {
        int parent = -1;
        int type = 0;                                // 0 div, 1 "s"
        unsigned classes = 0;                        // bits: a b c
        bool hover = false;
    };

    struct TCompound
    {
        int type = -1;                               // -1 any
        unsigned classes = 0;
        bool hover = false;
    };

    struct TSelector
    {
        std::vector<TCompound> parts;
        std::vector<int> child;                      // child[i]: parts[i] > parts[i + 1]
    };

    bool compoundOk(const TCompound& c, const TNode& n)
    {
        return (c.type < 0 || c.type == n.type) && (c.classes & n.classes) == c.classes && (!c.hover || n.hover);
    }

    // The backtracking matcher StyleSheet.cpp had before FIX-UI-B (the reference).
    bool matchFrom(const TSelector& s, size_t k, const std::vector<TNode>& t, int n)
    {
        if (!compoundOk(s.parts[k], t[static_cast<size_t>(n)]))
            return false;
        if (k == 0)
            return true;
        if (s.child[k - 1] != 0)
            return t[static_cast<size_t>(n)].parent >= 0 && matchFrom(s, k - 1, t, t[static_cast<size_t>(n)].parent);
        for (int a = t[static_cast<size_t>(n)].parent; a >= 0; a = t[static_cast<size_t>(a)].parent)
            if (matchFrom(s, k - 1, t, a))
                return true;
        return false;
    }

    std::string text(const TSelector& s)
    {
        static const char* kCls[] = { "a", "b", "c" };
        std::string out;
        for (size_t k = 0; k < s.parts.size(); ++k)
        {
            if (k > 0)
                out += s.child[k - 1] != 0 ? " > " : " ";
            const TCompound& c = s.parts[k];
            if (c.type == 0)
                out += "div";
            else if (c.type == 1)
                out += "s";
            bool any = c.type >= 0;
            for (int b = 0; b < 3; ++b)
                if ((c.classes >> b) & 1u)
                {
                    out += ".";
                    out += kCls[b];
                    any = true;
                }
            if (c.hover)
            {
                out += ":hover";
                any = true;
            }
            if (!any)
                out += "*";
        }
        return out;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.fix.selector", "", argc, argv);

    uint32_t seed = 0x2545F491u;
    int pairs = 0, disagree = 0, matchedSome = 0;
    for (int tree = 0; tree < 500; ++tree)
    {
        // a random tree, its nodes in preorder, ids n<k>; a hovered chain from a random leaf-ish node
        std::vector<TNode> t;
        const int count = 8 + static_cast<int>(rng(seed) % 40);
        t.push_back({});
        for (int i = 1; i < count; ++i)
        {
            TNode n;
            // mostly deep: the parent is one of the last few nodes
            const int back = 1 + static_cast<int>(rng(seed) % 3);
            n.parent = std::max(0, i - back);
            while (n.parent > 0 && t[static_cast<size_t>(n.parent)].type == 1 && rng(seed) % 2)
                n.parent = t[static_cast<size_t>(n.parent)].parent;
            n.type = rng(seed) % 4 == 0 ? 1 : 0;
            n.classes = rng(seed) % 8;
            t.push_back(n);
        }
        // children lists in preorder: a node's parent always precedes it, and siblings keep index order
        std::vector<std::vector<int>> kids(t.size());
        for (int i = 1; i < count; ++i)
            kids[static_cast<size_t>(t[static_cast<size_t>(i)].parent)].push_back(i);
        // node order the View sees is preorder of this tree; build Elements recursively
        const int hovered = static_cast<int>(rng(seed) % static_cast<uint32_t>(count));
        for (int a = hovered; a >= 0; a = t[static_cast<size_t>(a)].parent)
            t[static_cast<size_t>(a)].hover = true;

        const auto make = [&](auto& self, int i) -> Element
        {
            const TNode& n = t[static_cast<size_t>(i)];
            Element e = div();
            e.id("n" + std::to_string(i)).w(4).h(4);
            if (n.type == 1)
                e.type("s");
            std::string cls;
            for (int b = 0; b < 3; ++b)
                if ((n.classes >> b) & 1u)
                    cls += std::string(cls.empty() ? "" : " ") + "abc"[b];
            if (!cls.empty())
                e.cls(cls);
            for (int c : kids[static_cast<size_t>(i)])
                e.child(self(self, c));
            return e;
        };
        FnView v([&](BuildContext&) { return make(make, 0); }, ViewOptions{ 400, 400, 0, 0, true, 0.0f });
        funkgui::HeadlessHost host(v, 0, 1.0f);
        // hover the chosen node: the pointer at its centre, provided nothing deeper overlaps there (hover by
        // identity is what counts: read it back)
        for (int i = 0; i < count; ++i)
            t[static_cast<size_t>(i)].hover = false;
        {
            const funkgui::Rect b = v.bounds("n" + std::to_string(hovered));
            host.move(b.x + 1.0f, b.y + 1.0f);
            for (int i = 0; i < count; ++i)
                t[static_cast<size_t>(i)].hover = v.isHovered("n" + std::to_string(i));
        }

        for (int q = 0; q < 20; ++q)
        {
            TSelector s;
            const int parts = 1 + static_cast<int>(rng(seed) % 6);
            for (int k = 0; k < parts; ++k)
            {
                TCompound c;
                c.type = rng(seed) % 3 == 0 ? static_cast<int>(rng(seed) % 2) : -1;
                c.classes = rng(seed) % 3 == 0 ? 0u : (1u << (rng(seed) % 3));
                c.hover = rng(seed) % 6 == 0;
                s.parts.push_back(c);
                if (k > 0)
                    s.child.push_back(rng(seed) % 3 == 0 ? 1 : 0);
            }
            StyleSheet sheet;
            sheet.rule(text(s)).bg(kMark);
            v.setStyleSheet(std::move(sheet));
            host.tick(1);
            for (int i = 0; i < count; ++i)
            {
                const Style* cs = v.computedStyle("n" + std::to_string(i));
                const bool got = cs != nullptr && cs->visual.background.r == kMark.r && cs->visual.background.g == kMark.g
                              && cs->visual.background.b == kMark.b && cs->visual.background.a == kMark.a;
                const bool want = matchFrom(s, s.parts.size() - 1, t, i);
                if (got != want)
                {
                    if (disagree < 5)
                        std::printf("DISAGREE tree %d selector \"%s\" node %d got %d want %d\n", tree, text(s).c_str(), i,
                                    got, want);
                    ++disagree;
                }
                matchedSome += want ? 1 : 0;
            }
            ++pairs;
        }
    }
    P.eq("random.pairs", pairs, 10000);
    P.eq("random.agree_with_backtracking", disagree, 0);
    P.eq("random.some_match", matchedSome > 1000, 1);

    // the review's exponential case
    {
        const int depth = 60;
        FnView v([&](BuildContext&)
                 {
                     Element e = div().cls("a");
                     for (int i = 0; i < depth; ++i)
                     {
                         Element p = div();
                         p.cls("a").child(std::move(e));
                         e = std::move(p);
                     }
                     return e;
                 },
                 ViewOptions{ 200, 200, 0, 0, true, 1.0f });
        v.styleSheet().rule(".z .a .a .a .a .a").bg(kMark);
        const auto t0 = std::chrono::steady_clock::now();
        funkgui::HeadlessHost host(v, 0, 1.0f);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.3f", ms);
        std::printf("NOTE     .z .a .a .a .a .a over a chain of 61 .a: first build %s ms\n", buf);
        P.note("descendant_chain_61_ms", buf);
        P.le("descendant.generous_ms", ms, 200.0);
    }

    return P.finish();
}
