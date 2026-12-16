// FUNKGUI_TEST name=fg.ui.builder_copies timeout=300 gpu=0
//
// fg.ui.builder_copies: idiomatic element trees move, never copy (ui/Element.h "Lifetime", FUNKGUI_UI_FLUENT in
// ui/Style.h), and the element pool's memory is bounded (src/ui/ElementData.h). Spec rows only.
// - types.*: a setter or builder on a named Element/Style returns an lvalue reference, on a temporary an rvalue
//   reference; a style-sheet Rule (used as an lvalue) keeps returning Rule&.
// - zero.*: Element::deepCopies() does not move while the brief's Counter, a 5-deep idiomatic tree with a handler, and
//   the styling and stylesheet examples (compiled here as fg.examples does) are built and rebuilt headless; the
//   handler's functor is not copied either; nor the flexbox example (whose `return page.child(…)` on a named Element
//   made one copy a build until it became `return std::move(page).child(…)`).
// - explicit.*: a copy construction, a copy assignment and children() of an lvalue range count; moves do not.
// - perf.depth_1000_ms: an idiomatic nesting 1,000 deep (div().p(1).bg(…).onClick(…).child(nest(d - 1))), built and
//   destroyed (a note, with a generous bound: before FIX-UI-A it copied the subtree once per level).
// - pool.*: a pooled text buffer that once held 50 MB is freed on release (at most 4096 bytes are kept); 20,000
//   released elements with 3 KB labels leave at most the pool's 32 MiB (+ its list) allocated.

#define FUNKGUI_EXAMPLES_NO_MAIN
#include "../../examples/styling/styling.cpp"
#include "../../examples/flexbox/flexbox.cpp"
#include "../../examples/stylesheet/stylesheet.cpp"

#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/ui/StyleSheet.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace T = funkgui::test;

// Live heap bytes for the pool's bound, read from the C heap's own record of each block (no header in front of a
// block: a header of alignof(max_align_t) = 8 bytes under-aligned every allocation on Windows x64, whose operator new
// promises 16, and a block that a runtime DLL allocated and this program freed had no header to read: a segfault on
// the Desktop workflow's windows-x64). The count is the heap's usable size, a little over what was asked for.
#if defined(_WIN32)
#include <malloc.h>
namespace { std::size_t heapBlockBytes(void* p) { return _msize(p); } }
#elif defined(__APPLE__)
#include <malloc/malloc.h>
namespace { std::size_t heapBlockBytes(void* p) { return malloc_size(p); } }
#else
#include <malloc.h>
namespace { std::size_t heapBlockBytes(void* p) { return malloc_usable_size(p); } }
#endif

namespace
{
    std::atomic<long long> gLive{ 0 };
}

void* operator new(std::size_t n)
{
    void* p = std::malloc(n > 0 ? n : 1);
    if (p == nullptr)
        throw std::bad_alloc();
    gLive += static_cast<long long>(heapBlockBytes(p));
    return p;
}
void operator delete(void* p) noexcept
{
    if (p == nullptr)
        return;
    gLive -= static_cast<long long>(heapBlockBytes(p));
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }

namespace
{
    namespace U = funkgui::ui;

    // The brief's example.
    class Counter final : public U::View
    {
    public:
        int count = 0;
        U::Element build(U::BuildContext& cx) override
        {
            auto row = div().flex().flexRow().gap(8).itemsCenter();
            for (int i = 0; i < 3; ++i)
                row.child(div().size(24).rounded(12).bg(i < count % 4 ? U::rgb(0x3b82f6) : U::rgb(0x334155)));
            return div().flex().flexCol().gap(12).p(16).sizeFull().bg(cx.theme().ground)
                .child(text("Count: " + std::to_string(count)).textSize(18))
                .child(std::move(row))
                .child(div().id("inc").cls("btn").px(12).py(6).rounded(6).bg(U::rgb(0x2563eb))
                           .hover([](U::Style& s) { s.bg(U::rgb(0x1d4ed8)); })
                           .cursor(U::Cursor::pointingHand)
                           .onClick([this](const U::ClickEvent&) { ++count; })
                           .child(text("Increment")));
        }
    };

    int gFunctorCopies = 0;
    struct Functor
    {
        Functor() = default;
        Functor(const Functor&) { ++gFunctorCopies; }
        Functor(Functor&&) noexcept {}
        void operator()() const {}
    };

    class Nested final : public U::View
    {
    public:
        U::Element build(U::BuildContext&) override
        {
            return div().sizeFull()
                .child(div().p(4)
                    .child(div().p(4)
                        .child(div().p(4)
                            .child(div().id("btn").onClick(Functor{}).child(text("x"))))));
        }
    };

    // nest() below recurses once per level, each frame holding the chain's temporaries: that is the test's own
    // recursion, not the library's (whose passes ui::kMaxDepth bounds). Windows' main thread has a 1 MB stack, so
    // 200 levels there (a precaution: the segfault on windows-x64 was the allocator above, not this).
#if defined(_WIN32)
    constexpr int kNestDepth = 200;
#else
    constexpr int kNestDepth = 1000;
#endif

    U::Element nest(int d)
    {
        if (d == 0)
            return U::text("leaf");
        return U::div().p(1).bg(funkgui::Col{ 1, 2, 3, 255 }).onClick([] {}).child(nest(d - 1));
    }

    // Deep copies while the View is made, settled and rebuilt three times.
    uint64_t copiesOf(funkgui::Panel& panel, U::View& view)
    {
        const uint64_t c0 = U::Element::deepCopies();
        funkgui::HeadlessHost host(panel, 0, 1.0f);
        host.settle(600);
        for (int i = 0; i < 3; ++i)
        {
            view.invalidate();
            view.flush();
            host.draw();
        }
        return U::Element::deepCopies() - c0;
    }
}

int main(int argc, char** argv)
{
    const funkgui::HeadlessGuiScope gui;
    T::Probe P("fg.ui.builder_copies", "", argc, argv);
    using U::Element;
    // Where the run is, on stderr and unbuffered: a crash on a platform nobody can debug says which part it was in.
    const auto stage = [](const char* name) { std::fprintf(stderr, "stage %s\n", name); std::fflush(stderr); };

    // ---- types ------------------------------------------------------------------------------------------------------
    stage("types");
    {
        static_assert(std::is_same_v<decltype(std::declval<Element&>().p(4)), Element&>);
        static_assert(std::is_same_v<decltype(U::div().p(4)), Element&&>);
        static_assert(std::is_same_v<decltype(U::div().p(4).id("x").child(U::div())), Element&&>);
        static_assert(std::is_same_v<decltype(std::declval<Element&>().child(U::div())), Element&>);
        static_assert(std::is_same_v<decltype(U::div().hover([](U::Style&) {})), Element&&>);
        static_assert(std::is_same_v<decltype(U::div().onClick([] {})), Element&&>);
        static_assert(std::is_same_v<decltype(U::div().when(true, [](Element&) {})), Element&&>);
        static_assert(std::is_same_v<decltype(U::div().children(std::vector<Element>{})), Element&&>);
        static_assert(std::is_same_v<decltype(U::Style().w(3)), U::Style&&>);
        static_assert(std::is_same_v<decltype(std::declval<U::Style&>().w(3)), U::Style&>);
        static_assert(std::is_same_v<decltype(std::declval<U::Rule&>().w(3)), U::Rule&>);
        U::StyleSheet sheet;
        sheet.rule(".a").px(12).rounded(6);          // Rule& chains as before
        auto row = U::div();
        row.child(U::div()).p(2);                    // an lvalue chain
        P.eq("types.lvalue_chain", row.childCount() == 1 && row.style().layout.padding.top == U::Length(2), 1);
    }

    // ---- zero copies in idiomatic builds ------------------------------------------------------------------------------
    stage("zero");
    {
        Counter v;
        P.eq("zero.readme_counter", static_cast<int64_t>(copiesOf(v, v)), 0);
    }
    {
        Nested v;
        gFunctorCopies = 0;
        P.eq("zero.nested_handler_tree", static_cast<int64_t>(copiesOf(v, v)), 0);
        P.eq("zero.handler_functor_not_copied", gFunctorCopies, 0);
    }
    {
        StylingView v;
        P.eq("zero.example_styling", static_cast<int64_t>(copiesOf(v, v)), 0);
    }
    {
        // flexbox's modal() ends in `return std::move(page).child(…);` on its named Element (TEXTAREA-INTEGRATE: it
        // was `return page.child(…)`, an lvalue chain, one copy per build).
        FlexboxView v;
        P.eq("zero.example_flexbox", static_cast<int64_t>(copiesOf(v, v)), 0);
    }
    {
        StylesheetView v;
        P.eq("zero.example_stylesheet", static_cast<int64_t>(copiesOf(v, v)), 0);
    }

    // ---- explicit copies count ---------------------------------------------------------------------------------------
    stage("explicit");
    {
        const uint64_t c0 = Element::deepCopies();
        Element a = U::div().id("a").child(U::text("t"));
        Element b = a;                               // 1
        Element c;
        c = a;                                       // 2
        Element d = std::move(b);                    // moves do not count
        std::vector<Element> items(4, Element());    // empty Elements: copies of nothing do not count
        const uint64_t c1 = Element::deepCopies();
        std::vector<Element> full;
        for (int i = 0; i < 4; ++i)
            full.push_back(U::text(std::to_string(i)));
        Element list = U::div().children(full);      // 4 (an lvalue range copies)
        Element moved = U::div().children(std::move(full));
        P.eq("explicit.copy_and_assign", static_cast<int64_t>(c1 - c0), 2);
        P.eq("explicit.lvalue_range", static_cast<int64_t>(Element::deepCopies() - c1), 4);
        P.eq("explicit.deep", c.childCount() == 1 && d.childAt(0).textValue() == "t" && moved.childCount() == 4
                                  && list.childCount() == 4, 1);
    }

    // ---- performance --------------------------------------------------------------------------------------------------
    stage("perf");
    {
        const auto t0 = std::chrono::steady_clock::now();
        size_t n = 0;
        for (int r = 0; r < 3; ++r)
        {
            Element e = nest(kNestDepth);
            n += e.childCount();
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 3;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.3f", ms);
        P.note("perf_depth_1000_ms", buf);
        std::printf("NOTE     idiomatic nesting 1,000 deep, built and destroyed: %.3f ms\n", ms);
        P.eq("perf.built", static_cast<int64_t>(n), 3);
        P.le("perf.depth_1000_ms", ms, 50.0);
    }

    // ---- the pool's bounds ------------------------------------------------------------------------------------------
    stage("pool");
    {
        {
            Element big = U::text(std::string(50u << 20, 'x'));
        }
        Element reuse = U::div();                    // the pool's most recent entry
        P.le("pool.big_text_freed", static_cast<double>(reuse.textValue().capacity()), 4096.0);
    }
    {
        const long long before = gLive.load();
        {
            std::vector<Element> many;
            many.reserve(20000);
            for (int i = 0; i < 20000; ++i)
                many.push_back(U::div().label(std::string(3000, 'l')));
        }
        const long long retained = gLive.load() - before;
        std::printf("NOTE     pool: %lld bytes retained after releasing 20,000 elements\n", retained);
        P.le("pool.bounded_bytes", static_cast<double>(retained), static_cast<double>((32u << 20) + (1u << 20)));
    }

    return P.finish();
}
