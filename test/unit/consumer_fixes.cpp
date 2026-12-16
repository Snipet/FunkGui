// FUNKGUI_TEST name=fg.consumer.fixes timeout=120 gpu=0
//
// fg.consumer.fixes (v0.29.0): what a first application found. HeadlessHost::keys() counts what it cannot send
// (log.keysIgnored) and type() types UTF-8 text; an element's appear() goes on when a hover restyles it mid-way (with
// and without a transition of its own); a virtualList row that scrolls into view does not replay its appear(), while
// the list's first rows and a row added to the model still do. Spec rows only, with a fixed dt of 1/64 s.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <string>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    constexpr float kDt = 1.0f / 64.0f;
    constexpr Col kA{ 0, 0, 0, 255 }, kB{ 128, 64, 255, 255 };
}

int main(int argc, char** argv)
{
    T::Probe P("fg.consumer.fixes", "", argc, argv);

    // ---- keys(): the grammar, and what it cannot send is counted; type() --------------------------------------------
    {
        std::string value, submitted;
        FnView v([&](BuildContext& cx)
                 {
                     return div().sizeFull().p(8)
                         .child(textInput(cx, "name", value, [&](const std::string& s) { value = s; },
                                          { .onSubmit = [&](const std::string& s) { submitted = s; } }));
                 },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.settle(100, kDt);
        const funkgui::Rect f = v.bounds("name");
        host.click(f.x + 4, f.y + f.h * 0.5f);
        host.settle(100, kDt);
        P.eq("keys.ignored_starts_0", host.log.keysIgnored, 0);
        host.keys("M,i,l,k");
        host.settle(100, kDt);
        P.eq("keys.letters", value == "Milk", 1);
        P.eq("keys.letters_none_ignored", host.log.keysIgnored, 0);
        host.keys("Milk");                           // one key that is no key: nothing typed, one counted
        host.settle(100, kDt);
        P.eq("keys.word_types_nothing", value == "Milk", 1);
        P.eq("keys.word_counted", host.log.keysIgnored, 1);
        host.keys("enter");                          // the name is `return`
        host.settle(100, kDt);
        P.eq("keys.enter_not_a_name", submitted.empty() && host.log.keysIgnored == 2, 1);
        host.keys(" s , ,space,X ");                 // spaces around a key are ignored; an empty key is counted
        host.settle(100, kDt);
        P.eq("keys.space_and_trim", value == "Milks X", 1);
        P.eq("keys.empty_counted", host.log.keysIgnored, 3);
        host.keys("backspace,BackSpace,RETURN");     // names in any case
        host.settle(100, kDt);
        P.eq("keys.names_any_case", value == "Milks" && submitted == "Milks", 1);
        host.keys(nullptr);
        host.keys("");
        P.eq("keys.null_and_empty_nothing", host.log.keysIgnored, 3);

        P.eq("type.sent", host.type(", é1"), 4);   // a comma, a space, a two-byte character, a digit
        host.settle(100, kDt);
        P.eq("type.text", value == "Milks, é1", 1);
        P.eq("type.none_ignored", host.log.keysIgnored, 3);
        P.eq("type.controls_ignored", host.type("\r\x01\x7f"), 0);
        P.eq("type.controls_counted", host.log.keysIgnored, 6);
        P.eq("type.malformed", host.type("a\xff" "b"), 2);
        P.eq("type.malformed_counted", host.log.keysIgnored, 7);
        host.settle(100, kDt);
        P.eq("type.enter", host.type("!\n"), 2);
        host.settle(100, kDt);
        P.eq("type.enter_submits", submitted == "Milks, é1ab!", 1);
        P.eq("type.empty", host.type(""), 0);
    }

    // ---- appear() and a hover that restyles the element while it appears ------------------------------------------
    // Before v0.29.0's fix the restyle restarted the transition over the hover's properties only, so the appear's
    // opacity and offset jumped to their end at once (the user saw a row under the pointer land while its neighbours
    // still faded in).
    for (const bool own : { true, false })
    {
        const std::string k = own ? "hover_appear." : "hover_appear_no_transition.";
        int count = 1;
        FnView v([&](BuildContext&)
                 {
                     Element root = div();
                     root.sizeFull();
                     for (int i = 0; i < count; ++i)
                     {
                         Element item = div();
                         item.key(i).id("item" + std::to_string(i)).h(20).bg(kA)
                             .hover([](Style& s) { s.bg(kB); })
                             .appear(0.25f, [](Style& s) { s.opacity(0.0f).translateX(-12.0f); }, Easing::linear);
                         if (own)
                             item.transition(0.125f, Easing::linear);
                         root.child(std::move(item));
                     }
                     return root;
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.settle(100, kDt);
        count = 2;
        v.invalidate();
        host.tick(1, kDt);                           // item1 is new: it starts at opacity 0
        host.tick(4, kDt);                           // 4 / 16 of the way
        const float before = v.computedStyle("item1")->visual.opacity;
        P.near(k + "quarter", before, 0.25, 1e-6);
        host.move(50, 30);                           // onto item1: :hover restyles it
        host.tick(1, kDt);
        const float after = v.computedStyle("item1")->visual.opacity;
        P.eq(k + "goes_on", after > before && after < 1.0f, 1);
        P.eq(k + "still_moving", v.wantsFullRate(), 1);
        if (own)
            P.eq(k + "bg_transitions", v.computedStyle("item1")->visual.background.b < 255, 1);
        else
        {
            P.eq(k + "bg_at_once", v.computedStyle("item1")->visual.background.b == 255, 1);
            P.near(k + "keeps_its_clock", after, 5.0 / 16.0, 1e-6);   // the appear's own timing, undisturbed
        }
        host.settle(100, kDt);
        P.near(k + "lands", v.computedStyle("item1")->visual.opacity, 1.0, 0.0);
        P.eq(k + "lands_hovered", v.computedStyle("item1")->visual.background.b == 255, 1);
        P.near(k + "lands_in_place", v.computedStyle("item1")->visual.translateX, 0.0, 0.0);
    }

    // ---- virtualList: a row that scrolls into view does not replay its appear() -----------------------------------
    {
        int count = 200;
        FnView v([&](BuildContext& cx)
                 {
                     return div().sizeFull().child(
                         virtualList(cx, "list", count, 20.0f,
                                     [](int i)
                                     {
                                         return div().id("row" + std::to_string(i)).bg(kA)
                                             .appear(0.25f, [](Style& s) { s.opacity(0.0f); }, Easing::linear);
                                     },
                                     2)
                             .h(100));
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1, kDt);
        P.eq("vlist.first_rows_appear", v.computedStyle("row0")->visual.opacity < 1.0f, 1);
        host.settle(100, kDt);
        P.eq("vlist.row20_not_built", v.computedStyle("row20") == nullptr, 1);
        // Every frame until the View is still: the rows built, and those of them below full opacity.
        const auto watch = [&](int& built, int& appearing)
        {
            appearing = 0;
            for (int frame = 0; frame < 100; ++frame)
            {
                host.tick(1, kDt);
                built = 0;
                for (int i = 0; i < count; ++i)
                    if (const Style* s = v.computedStyle("row" + std::to_string(i)))
                    {
                        ++built;
                        appearing += s->visual.opacity < 1.0f ? 1 : 0;
                    }
                if (!v.wantsFullRate())
                    break;
            }
        };
        int built = 0, appearing = 0;
        host.wheel(50, 50, -3.0f);                   // down a few rows
        watch(built, appearing);
        P.eq("vlist.scrolled", v.computedStyle("row0") == nullptr && built > 0, 1);
        P.eq("vlist.scrolled_rows_no_appear", appearing, 0);
        v.scrollTo("list", 0.0f, 1.0e6f);            // to the end (every row built there is new to the tree)
        watch(built, appearing);
        P.eq("vlist.end_built", v.computedStyle("row199") != nullptr && v.computedStyle("row150") == nullptr, 1);
        P.eq("vlist.end_rows_no_appear", appearing, 0);
        v.scrollTo("list", 0.0f, 0.0f);              // and back: rows shown before do not appear again
        watch(built, appearing);
        P.eq("vlist.back_rows_no_appear", v.computedStyle("row0") != nullptr && appearing == 0, 1);
        v.scrollTo("list", 0.0f, 1.0e6f);
        host.settle(100, kDt);

        count = 201;                                 // one more task in the model
        v.invalidate();
        host.tick(1, kDt);
        const Style* added = v.computedStyle("row200");
        P.eq("vlist.added_row_appears", added != nullptr && added->visual.opacity < 1.0f, 1);
        P.near("vlist.old_row_untouched", v.computedStyle("row199")->visual.opacity, 1.0, 0.0);
        host.settle(100, kDt);
        P.near("vlist.added_lands", v.computedStyle("row200")->visual.opacity, 1.0, 0.0);
    }

    return P.finish();
}
