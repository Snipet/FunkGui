// FUNKGUI_TEST name=fg.examples.resize timeout=600 gpu=0
//
// fg.examples.resize (v0.29.0, MAC-RESIZE): the layout of the Notes application (examples/app) and of the flexbox
// example through a live resize, one logical px at a time, headless (HeadlessHost; no window, no GPU). A desktop
// window's resize is a run of Panel::resize() calls each followed by one frame (src/desktop/HostWindow.cpp, the
// event watch); what the View lays out in that one frame is what is shown. For each Panel, at dpi 1 and 2, the width
// swept from the window's smallest to 400 px wider and back at a fixed height, then the height likewise at a fixed
// width. Every step records the accessibility list's rectangles (every operable or readable element, by id) once after
// the step's single frame and once settled. Spec rows (for <name> app and flexbox, <axis> width and height, d 1 and 2):
//   <name>.<axis>.dpi<d>.no_lag            the step's first frame lays out as the settled one (no layout one frame
//                                          late: a build that reads the previous layout's size, a second pass that
//                                          moves things); a breakpoint's step (the set of elements changes there, and
//                                          the Notes sidebar starts its tween on purpose) is exempt, noted in lag_exempt
//   <name>.<axis>.dpi<d>.no_flicker        no element's rectangle at a size differs from equal ones one px either side
//                                          (what a drag across that size would show as shaking)
//   <name>.<axis>.dpi<d>.breakpoints_once  the set of elements changes at most at one size on the way up
//   <name>.<axis>.dpi<d>.no_history        every size lays out the same on the way down as on the way up
// Jumps (an edge moving by more than the step, or backwards: a flex line that wraps differently, as CSS does) are
// noted, not judged. The first offending element and size of each failed row is printed.

#define FUNKGUI_EXAMPLES_NO_MAIN
#include "../../examples/flexbox/flexbox.cpp"
#include "../../examples/app/NotesView.cpp"
#include "../../examples/app/NotesCommands.cpp"
#include "../../examples/app/NoteWindow.cpp"

#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace T = funkgui::test;

namespace
{
    std::filesystem::path fontsDir()
    {
        return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "fonts";
    }

    struct NotesShell final : notes::Shell
    {
        void setWindowTitle(const std::string&) override {}
        void openNoteWindow(uint64_t) override {}
        void exportMarkdown(std::vector<notes::Note>, std::string) override {}
        void after(double, std::function<void()>) override {}
        void quit() override {}
    };
    struct NotesState
    {
        notes::Model model;
        NotesShell shell;
        NotesState() { notes::addSampleNotes(model); }
    };
    class NotesApp final : public NotesState, public notes::NotesView
    {
    public:
        explicit NotesApp(uint16_t font) : NotesState(), notes::NotesView(model, font, &shell) {}
    };

    // One layout: each element's rectangle by its accessibility id and role (ids are stable across rebuilds).
    using Layout = std::map<std::string, funkgui::Rect>;

    Layout layoutOf(const funkgui::HeadlessHost& host)
    {
        Layout out;
        std::map<std::string, int> seen;
        for (const funkgui::A11yItem& it : host.accessibility())
        {
            // Not the title: an ellipsised text's title changes with the width.
            std::string key = std::to_string(it.id) + ":" + std::to_string(static_cast<int>(it.role));
            const int n = seen[key]++;
            if (n > 0)
                key += "#" + std::to_string(n);
            out[key] = it.bounds;
        }
        return out;
    }

    bool sameKeys(const Layout& a, const Layout& b)
    {
        if (a.size() != b.size())
            return false;
        for (auto ia = a.begin(), ib = b.begin(); ia != a.end(); ++ia, ++ib)
            if (ia->first != ib->first)
                return false;
        return true;
    }

    constexpr float kEps = 0.02f;

    bool sameRect(const funkgui::Rect& a, const funkgui::Rect& b)
    {
        return std::fabs(a.x - b.x) <= kEps && std::fabs(a.y - b.y) <= kEps && std::fabs(a.w - b.w) <= kEps
            && std::fabs(a.h - b.h) <= kEps;
    }

    // The first element whose rectangle differs, or "" when the layouts are equal.
    std::string firstDifference(const Layout& a, const Layout& b)
    {
        if (!sameKeys(a, b))
            return "(the set of elements)";
        for (const auto& [k, r] : a)
            if (!sameRect(r, b.at(k)))
                return k;
        return {};
    }

    struct Step
    {
        int size = 0;
        Layout first, settled;
    };

    struct Sweep
    {
        std::vector<Step> up, down;
    };

    Sweep sweep(funkgui::HeadlessHost& host, funkgui::Panel& panel, bool widthAxis, int from, int to, int other)
    {
        Sweep s;
        const auto stepTo = [&](int v, std::vector<Step>& into)
        {
            Step st;
            st.size = v;
            if (widthAxis)
                host.resize(v, other);
            else
                host.resize(other, v);
            host.tick(1);
            host.draw();
            st.first = layoutOf(host);
            host.settle(600);
            host.draw();
            st.settled = layoutOf(host);
            into.push_back(std::move(st));
        };
        // Start settled at the first size.
        if (widthAxis)
            host.resize(from, other);
        else
            host.resize(other, from);
        host.settle(600);
        host.draw();
        static_cast<void>(panel);
        for (int v = from; v <= to; ++v)
            stepTo(v, s.up);
        for (int v = to; v >= from; --v)
            stepTo(v, s.down);
        return s;
    }

    // A note's key: letters, digits and underscores only.
    std::string noteKey(const std::string& key, const char* what)
    {
        std::string k = key + "_" + what;
        for (char& c : k)
            if (c == '.')
                c = '_';
        return k;
    }

    void judge(T::Probe& P, const std::string& key, const Sweep& s, bool widthAxis)
    {
        // No lag: the step's first frame is the settled layout, except at a breakpoint (the step where the set of
        // elements changes), where a tween may start on purpose (the Notes sidebar).
        int lagged = 0, exempt = 0;
        std::string lagNote;
        for (const std::vector<Step>* run : { &s.up, &s.down })
            for (std::size_t i = 0; i < run->size(); ++i)
            {
                const Step& st = (*run)[i];
                if (i > 0 && !sameKeys((*run)[i - 1].settled, st.settled))
                {
                    ++exempt;
                    continue;
                }
                const std::string d = firstDifference(st.first, st.settled);
                if (!d.empty() && lagged++ == 0)
                    lagNote = "size " + std::to_string(st.size) + ": " + d;
            }
        P.eq(key + ".no_lag", lagged, 0);
        P.note(noteKey(key, "lag_exempt"), std::to_string(exempt));
        if (lagged > 0)
            std::printf("%s.no_lag: %d steps, first at %s\n", key.c_str(), lagged, lagNote.c_str());

        // Steady along the swept axis, on the settled layouts of each direction. Jumps (an edge moving by more than
        // the step, or backwards: a flex line that wraps differently) are a note; a flicker (an element whose
        // rectangle at size v differs from the equal ones at v - 1 and v + 1) is a defect, as is a breakpoint
        // crossed more than once on the way up.
        int jumps = 0, flickers = 0, breakpoints = 0, changesUp = 0;
        std::string jumpNote, flickerNote;
        for (const std::vector<Step>* run : { &s.up, &s.down })
        {
            const bool upward = run == &s.up;
            for (std::size_t i = 1; i < run->size(); ++i)
            {
                const Layout& a = (*run)[i - 1].settled;
                const Layout& b = (*run)[i].settled;
                if (!sameKeys(a, b))
                {
                    ++breakpoints;
                    if (upward)
                        ++changesUp;
                    continue;
                }
                const float step = static_cast<float>((*run)[i].size - (*run)[i - 1].size);    // +1 or -1
                for (const auto& [k, ra] : a)
                {
                    const funkgui::Rect& rb = b.at(k);
                    const float nearA = widthAxis ? ra.x : ra.y, nearB = widthAxis ? rb.x : rb.y;
                    const float farA = widthAxis ? ra.x + ra.w : ra.y + ra.h;
                    const float farB = widthAxis ? rb.x + rb.w : rb.y + rb.h;
                    const float dn = (nearB - nearA) * step, df = (farB - farA) * step;     // per +1 px of window
                    if ((dn < -kEps || dn > 1.0f + kEps || df < -kEps || df > 1.0f + kEps) && jumps++ == 0)
                    {
                        char buf[256];
                        std::snprintf(buf, sizeof buf, "%s %d -> %d: near %+.3f far %+.3f per px", k.c_str(),
                                      (*run)[i - 1].size, (*run)[i].size, static_cast<double>(dn),
                                      static_cast<double>(df));
                        jumpNote = buf;
                    }
                    if (i + 1 < run->size())
                    {
                        const Layout& c = (*run)[i + 1].settled;
                        const auto ic = c.find(k);
                        if (ic != c.end() && sameRect(ra, ic->second) && !sameRect(ra, rb) && flickers++ == 0)
                            flickerNote = k + " at " + std::to_string((*run)[i].size);
                    }
                }
            }
        }
        P.eq(key + ".no_flicker", flickers, 0);
        P.note(noteKey(key, "jumps"), std::to_string(jumps));
        P.note(noteKey(key, "breakpoints"), std::to_string(breakpoints));
        P.eq(key + ".breakpoints_once", changesUp <= 1, 1);
        if (flickers > 0)
            std::printf("%s.no_flicker: %d, first %s\n", key.c_str(), flickers, flickerNote.c_str());
        if (jumps > 0)
            std::printf("NOTE     %s: %d jumps (reflows), first %s\n", key.c_str(), jumps, jumpNote.c_str());

        // No history: the way down lays out as the way up.
        int differs = 0;
        std::string diffNote;
        const std::size_t n = s.up.size();
        for (std::size_t i = 0; i < n && i < s.down.size(); ++i)
        {
            const Step& u = s.up[i];
            const Step& d = s.down[n - 1 - i];
            const std::string what = firstDifference(u.settled, d.settled);
            if (!what.empty() && differs++ == 0)
                diffNote = "size " + std::to_string(u.size) + ": " + what;
        }
        P.eq(key + ".no_history", differs, 0);
        if (differs > 0)
            std::printf("%s.no_history: %d sizes, first at %s\n", key.c_str(), differs, diffNote.c_str());
    }
}

int main(int argc, char** argv)
{
    const funkgui::HeadlessGuiScope gui;
    T::Probe P("fg.examples.resize", "", argc, argv);

    const uint16_t inter = notes::loadInter(fontsDir() / "Inter" / "Inter-Regular-Latin.ttf");
    P.eq("app.inter_loaded", inter != 0, 1);

    struct Case
    {
        const char* name;
        std::function<std::unique_ptr<funkgui::Panel>()> make;
        int minW, minH, fixedW, fixedH;
    };
    const std::vector<Case> cases = {
        // The Notes window's limits and first size (examples/app/main.cpp).
        { "app", [inter] { return std::make_unique<NotesApp>(inter); }, 420, 360, 1120, 720 },
        { "flexbox", [] { return std::make_unique<FlexboxView>(); }, 0, 0, 0, 0 },
    };
    for (const Case& c : cases)
        for (int dpi = 1; dpi <= 2; ++dpi)
            for (int axis = 0; axis < 2; ++axis)
            {
                const std::unique_ptr<funkgui::Panel> panel = c.make();
                funkgui::HeadlessHost host(*panel, 0, static_cast<float>(dpi));
                host.settle(600);
                const int minW = std::max(c.minW, panel->minWidth()), minH = std::max(c.minH, panel->minHeight());
                const int fixedW = c.fixedW > 0 ? c.fixedW : panel->width();
                const int fixedH = c.fixedH > 0 ? c.fixedH : panel->height();
                const bool widthAxis = axis == 0;
                const int from = widthAxis ? minW : minH;
                const Sweep s = sweep(host, *panel, widthAxis, from, from + 400, widthAxis ? fixedH : fixedW);
                judge(P, std::string(c.name) + (widthAxis ? ".width" : ".height") + ".dpi" + std::to_string(dpi), s,
                      widthAxis);
            }
    return P.finish();
}
