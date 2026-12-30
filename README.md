# FunkGui

![macOS 14+ on Apple Silicon](https://img.shields.io/badge/macOS-14%2B%20·%20Apple%20Silicon-555)
![Linux x86-64](https://img.shields.io/badge/Linux-x86--64%20·%20X11%20and%20Wayland-555)
![Windows x64](https://img.shields.io/badge/Windows-x64%20·%20Direct3D%2011-555)
![Browser: wasm32 · WebGL2](https://img.shields.io/badge/browser-wasm32%20·%20WebGL2-555)
![JUCE 8.0.4](https://img.shields.io/badge/JUCE-8.0.4-555)
[![Licence: GPL-3.0](https://img.shields.io/badge/licence-GPL--3.0-555)](LICENSE)

FunkGui is a native C++ user-interface and graphics library for desktop applications, and the GUI toolkit of two JUCE
audio plug-ins. An application builds its interface in C++, with no markup and no browser engine: elements styled with
CSS's vocabulary through fluent setters, laid out by a flexbox engine, given global style sheets and themes, and shown
in any number of native windows, with ready-made controls, transitions and loadable fonts. Everything is drawn through
one recorder, `Canvas`, whose primitives (rounded rectangles, lines, filled areas, gradients, shadows, pictures,
signed-distance-field text) bgfx draws on the GPU: Metal on macOS, Direct3D 11 on Windows, Vulkan on Linux, and WebGL2
in a browser. The same interface also runs headless, with a fixed clock and synthetic input, so a test checks its
layout, text and accessibility and renders any frame to a PNG without a GPU.

The plug-in side is where FunkGui began: the editors of [FCompressor](https://github.com/Snipet/FCompressor) and
HardwareReverb run on it under JUCE's `EditorHost`, and every release keeps what their existing code records and draws
exactly as it was (golden files prove it; [`CHANGELOG.md`](CHANGELOG.md) states each release's impact).

**Status.** FunkGui is at 0.x, and its API may change between minor versions; every release is an annotated tag on
`main` (latest: `v0.29.0`). The UI layer, components, transitions, loadable fonts, the media decoders, gradients and
the multi-window `App` are new in v0.29.0. What is proven where is stated, machine by machine, in [What was run
where](#what-was-run-where): in short, everything was built and tested on one Linux container (on a software Vulkan
driver); macOS and Windows are proved only by GitHub's runners in the `Desktop` workflow; nothing of v0.29.0 has been
run on a person's machine (only v0.28.0's Windows build has).

![Notes, the examples' complete application: a sidebar of tags, a list of notes, and an editor with tags and a body of prose in Inter](examples/pictures/app.png)

*Notes ([`examples/app`](examples/app)), a complete application in seven files over `funkgui::ui` and
`desktop::App`, drawn by FunkGui's CPU rasteriser.*

![Widgets from FunkGui's gallery: slider states, filled areas and a transfer curve, segmented selectors, latches and a focus ring](docs/images/gallery.png)

*Sections of the plug-in widget gallery, rendered headless by `FunkGuiGalleryProbe` and `funkgui_framerender` (no
GPU, no window), cropped and tiled.*

## Contents

- [A first application](#a-first-application)
- [The UI layer](#the-ui-layer)
- [Windows](#windows)
- [Testing an application](#testing-an-application)
- [Drawing](#drawing)
- [Media](#media)
- [Examples](#examples)
- [Plug-ins (JUCE)](#plug-ins-juce)
- [How it works](#how-it-works)
- [Features by layer](#features-by-layer)
- [Requirements](#requirements)
- [Using FunkGui from CMake](#using-funkgui-from-cmake)
- [Building and testing FunkGui](#building-and-testing-funkgui)
- [What was run where](#what-was-run-where)
- [Repository map](#repository-map)
- [Design and history](#design-and-history)
- [Used by](#used-by)
- [Licence](#licence)

## A first application

A window with a count and two buttons. The interface is a `ui::View`: its `build()` returns a tree of elements, and the
View builds it again only after something changed (here: a click).

```cpp
#include <funkgui/desktop/App.h>
#include <funkgui/ui/Ui.h>

#include <cstdio>
#include <functional>
#include <string>
#include <utility>

using namespace funkgui::ui;

class Counter final : public View
{
    int count = 0;

    Element build(BuildContext& cx) override
    {
        return div().sizeFull().p(24).gap(16).bg(cx.theme().ground)
            .child(text("Count: " + std::to_string(count)).textSize(24))
            .child(div().flex().gap(8)
                       .child(button("dec", "-1", [this] { --count; }))
                       .child(button("inc", "+1", [this] { ++count; })));
    }

    static Element button(const char* id, const char* label, std::function<void()> press)
    {
        return div().id(id).px(16).py(8).rounded(6).bg(rgb(0x2563eb)).textColor(white())
            .cursor(Cursor::pointingHand)
            .hover([](Style& s) { s.bg(rgb(0x1d4ed8)); })
            .onClick(std::move(press))
            .child(label);
    }
};

int main()
{
    funkgui::desktop::App app;
    if (app.open<Counter>({ .title = "Counter", .width = 360, .height = 200 }) == nullptr)   // logical px
    {
        std::fprintf(stderr, "%s\n", app.lastError().c_str());   // no display, no GPU driver, ...
        return 1;
    }
    return app.run();                                            // until the last window closes
}
```

And its `CMakeLists.txt`: FunkGui without JUCE, with bgfx and the desktop host (SDL3, fetched by FunkGui).

```cmake
cmake_minimum_required(VERSION 3.30)
project(Counter LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)

include(FetchContent)
set(FUNKGUI_WITH_JUCE OFF)
set(FUNKGUI_WITH_PRESETS OFF)       # FunkGui::presets needs JUCE (left ON, configure says it is not defined)
set(FUNKGUI_WITH_DESKTOP ON)        # FunkGui::desktop over SDL3; FUNKGUI_WITH_BGFX is ON by default
FetchContent_Declare(FunkGui GIT_REPOSITORY https://github.com/Snipet/FunkGui.git GIT_TAG v0.29.0)
FetchContent_MakeAvailable(FunkGui)

add_executable(counter main.cpp)
target_link_libraries(counter PRIVATE FunkGui::core FunkGui::gpu FunkGui::desktop)
funkgui_configure_product(counter PRODUCT Counter OBJC_PREFIX Counter ENV_PREFIX COUNTER_ PREFS_FOLDER Counter)
funkgui_compile_shaders(counter)
funkgui_add_font(counter)           # the licences of what FunkGui compiles in, into licences/ beside counter
```

`funkgui_configure_product()` gives the product's name, Objective-C class prefix, environment-variable prefix and
preferences folder (FunkGui's sources do not compile without it); `funkgui_compile_shaders()` builds the shaders for
the platform's renderer. An application ships the licences of what it holds ([Licence](#licence)):
`funkgui_add_font(counter)` copies FunkGui's into `licences/` beside the executable (on macOS into the `Resources` of a
`MACOSX_BUNDLE` target, which it requires there). It copies no font; `funkgui_add_font(counter INTER)` also ships the
Inter face the examples use ([Fonts](#fonts)).

**The first configure downloads and builds a lot.** It clones bgfx.cmake (with bgfx, bx and bimg) and SDL by git into
the build's `_deps/`, and builds bgfx's shader compiler from source before the first shader compiles: about 2,000
CPU-seconds, several minutes even on eight cores. `FUNKGUI_DEPS_DIR`, the dependency cache FunkGui's own build uses, is
**not** read by a consumer's configure. To reuse what you already have, pass FetchContent's overrides and a prebuilt
`shaderc` ([A consumer's dependencies](#a-consumers-dependencies)).

## The UI layer

`funkgui::ui` (`#include <funkgui/ui/Ui.h>`; plain C++ in `FunkGui::core`, so it compiles in every configuration,
with or without JUCE, and in a browser). The pieces, each with its header's comment as the reference:

| Header | What |
| --- | --- |
| [`ui/Length.h`](include/funkgui/ui/Length.h), [`ui/Color.h`](include/funkgui/ui/Color.h) | lengths (px, percent, auto) and CSS-style colour helpers |
| [`ui/Style.h`](include/funkgui/ui/Style.h) | `Style`, every property as plain data, and `Styled<D>`, the fluent setters |
| [`ui/Layout.h`](include/funkgui/ui/Layout.h) | `LayoutTree`, the flexbox engine (usable on its own) |
| [`ui/Element.h`](include/funkgui/ui/Element.h), [`ui/Events.h`](include/funkgui/ui/Events.h) | the element builder and its events |
| [`ui/StyleSheet.h`](include/funkgui/ui/StyleSheet.h) | style sheets built in C++, and tokens |
| [`ui/View.h`](include/funkgui/ui/View.h) | `View`, a `funkgui::Panel` that runs an element tree; overlays, tweens and springs |
| [`ui/Components.h`](include/funkgui/ui/Components.h) | buttons, checkboxes, toggles, radios, sliders, text fields, menus, tabs, lists, popovers, dialogs |
| [`ui/Transition.h`](include/funkgui/ui/Transition.h) | easing curves and CSS-like transitions |
| [`ui/TextArea.h`](include/funkgui/ui/TextArea.h), [`ui/CodeEditor.h`](include/funkgui/ui/CodeEditor.h) | the multi-line prose field and the code editor |
| [`ui/Markdown.h`](include/funkgui/ui/Markdown.h), [`text/Markdown.h`](include/funkgui/text/Markdown.h) | Markdown documents, and their parser on its own |
| [`text/Fonts.h`](include/funkgui/text/Fonts.h) | TrueType and OpenType faces loaded at run time (not `ui` only: the Canvas draws them too) |

The snippets below assume `using namespace funkgui::ui;`. With `using namespace funkgui;` in force as well, a free
function writes `ui::text(...)`: `funkgui::text` is also a namespace. Inside a View, `text()`, `div()` and the other
element functions are members, and never ambiguous.

### Elements and their style

An `Element` is a value: `div()`, `text()`, `image()`, `svg()`, `canvas()` and `spacer()` make one, the setters
return it, and `child()` adds children. A function that returns an Element is a component; a loop is a list.

```cpp
Element card(const std::string& title, const std::string& body)
{
    return div().p(16).gap(8).rounded(10)
        .bg(rgb(0x1e293b)).border(1, rgba(0xffffff1a))
        .shadow(0, 4, 12, rgba(0x00000066))
        .child(text(title).textSize(16).bold())
        .child(text(body).textColor(rgb(0x94a3b8)));
}
```

A bare number is logical px; `pct(50)`, `auto_()`, `rems(2)` (32 px) and `ui::px(12)` make a `Length` explicitly
(inside a class that mixes in the setters, `px()` is horizontal padding). Colours: `rgb(0xRRGGBB)`, `rgba(0xRRGGBBAA)`,
`rgba(r, g, b, alpha)`, `hsl(h, s, l)`, `hsla(...)`, `transparent()`, `black()`, `white()`, or the theme's
(`cx.theme().accent`). The setters, GPUI- and Tailwind-flavoured (x is horizontal, y vertical; T, R, B, L are sides):

| Family | Setters |
| --- | --- |
| Display, position | `flex()` `hidden()` `display()` `relative()` `absolute()` `top()` `right()` `bottom()` `left()` `inset()` `insetX()` `insetY()` |
| Flex container | `flexRow()` `flexCol()` `flexRowReverse()` `flexColReverse()` `flexWrap()` `flexWrapReverse()` `flexNowrap()` `itemsStart/Center/End/Stretch/Baseline()` `justifyStart/Center/End/Between/Around/Evenly()` `contentStart/Center/End/Stretch/Between/Around/Evenly()` `gap()` `gapX()` `gapY()` |
| Flex item | `grow()` `grow0()` `shrink()` `shrink0()` `basis()` `flex(grow, shrink, basis)` `flex1()` `flexAuto()` `flexInitial()` `flexNone()` `selfAuto/Start/Center/End/Stretch/Baseline()` |
| Size | `w()` `h()` `size()` `minW()` `minH()` `maxW()` `maxH()` `wFull()` `hFull()` `sizeFull()` `aspect()` |
| Spacing | `p()` `px()` `py()` `pt()` `pr()` `pb()` `pl()` `m()` `mx()` `my()` `mt()` `mr()` `mb()` `ml()` `mAuto()` `mxAuto()` `myAuto()` `mtAuto()` `mrAuto()` `mbAuto()` `mlAuto()` |
| Border | `border(w)` `border(w, colour)` `borderX()` `borderY()` `borderT/R/B/L(w[, colour])` `borderColor()` `borderColorT/R/B/L()` |
| Corners | `rounded(r)` `rounded(tl, tr, br, bl)` `roundedT/B/L/R()` `roundedTL/TR/BR/BL()` `roundedFull()` |
| Paint | `bg(Col)` `bg(Gradient)` `opacity()` `shadow(x, y, blur[, spread], colour)` `addShadow()` `shadowNone()` `z()` `outline(w, colour[, offset])` `outlineNone()` |
| Overflow, visibility | `overflowHidden()` `overflowScroll()` `overflowVisible()` `overflowX/YHidden()` `overflowX/YScroll()` `invisible()` `visible()` |
| Interaction | `cursor()` `pointerEventsNone()` `pointerEventsAuto()` |
| Motion (paint only) | `transition(seconds[, easing, delay])` `transitionNone()` `translate(x, y)` `translateX()` `translateY()`; on an element also `appear()`, `animate()` and `tooltip()` |
| Text (inherited) | `textColor()` `textSize()` `bold()` `fontWeight()` `fontNormal()` `font(id)` `tracking()` `lineHeight(multiplier)` `lineHeightPx()` `lineHeightNormal()` `textLeft/Center/Right()` `textAlign()` `nowrap()` `whitespaceNormal()` `whiteSpace(WhiteSpace::pre)` `ellipsis()` `textClip()` `tabular()` |

`Style` itself, the rules of a style sheet and the refinements below take the same setters. A box paints its shadows,
background colour, background gradient, border and outline, then its content and children. Up to two shadows
(`VisualProps::kMaxShadows`), outer only. `font(id)` sets the face of a subtree, inherited as CSS's `font-family`
([Fonts](#fonts)). `WhiteSpace::pre` keeps every space and breaks only at line feeds.

Chains move: every setter has an `&` and an `&&` form, so `child(div().p(4)...)` and `return div()...;` move the subtree
instead of copying it (`Element::deepCopies()` counts copies; `fg.ui.builder_copies` and `fg.examples` hold idiomatic
trees and every `ui` example to none). Two forms still copy: `children({...})` with an initializer list (the language's
rule), and `return named.child(...)` on a named element (write `return std::move(named).child(...)`; in a helper that
names its root and returns from several branches, every one of those returns needs it). Elements nest at
most `ui::kMaxDepth` (128) levels deep; deeper ones are left out with their subtrees and counted (`ViewStats::tooDeep`).

### Layout

Layout is CSS Flexible Box Layout Level 1 in `border-box`, with no dependency
([`ui/Layout.h`](include/funkgui/ui/Layout.h)). Chromium is its oracle: `fg.ui.layout` lays out generated trees and
compares every box with Chromium's `getBoundingClientRect` (388 of 389 match; `node tools/ui/layout-oracle.cjs
tools/ui/layout-cases.cjs` regenerates the data).

- **Block-like by default.** An element that was never made a flex container stacks its children vertically and
  stretches them to its width, and those children do not shrink: the nearest thing to CSS's `display: block`. `flex()`
  makes a row, exactly as CSS's `display: flex`; `flexCol()` and `flexRow()` choose the direction explicitly.
- **Implemented:** row and column and their reverses, wrapping with lines and `align-content`, grow, shrink and basis
  with min/max clamping, `justify-content`, `align-items` and `align-self` (start, center, end, stretch), gaps, margins
  (auto margins absorb free space), padding, borders, percentages, `aspect-ratio`, `position: absolute` and relative
  offsets, `display: none`, overflow (a scroll container's extent), and measure functions for text, pictures and
  `canvas()` leaves. Edges are snapped to whole logical px.
- **Not implemented:** baseline alignment (it aligns as start), `order`, `visibility: collapse`, margin collapsing
  (there is no block layout), writing modes and right-to-left, `safe`/`unsafe`, min/max sizes through an aspect
  ratio; a column that wraps at a height that is not px takes its widest item's width.

```cpp
Element toolbar()
{
    return div().flex().itemsCenter().gap(8).px(12).h(40)
        .child(text("File"))
        .child(text("Edit"))
        .child(spacer())                                // flex: 1 1 0%, so what follows sits at the right
        .child(div().size(24).rounded(4).bg(rgb(0x334155)));
}

Element swatches(int n)
{
    auto wrap = div().flex().flexWrap().gap(8);
    for (int i = 0; i < n; ++i)
        wrap.child(div().key(i).basis(pct(30)).grow().aspect(1.0f).rounded(6).bg(hsl(i * 30.0f, 0.6f, 0.5f)));
    return wrap;
}

Element badge()
{
    return div().size(48).rounded(8).bg(rgb(0x334155))
        .child(div().absolute().top(-4).right(-4).size(16).roundedFull().bg(rgb(0xef4444)));
}
```

On the container that built this release, 3,100 nodes lay out again in about 1.4 ms, and a relayout of the same shape
allocates nothing.

### States and events

A state refinement is a function that styles an empty `Style`; what it sets applies while the state holds (in this
order, a later one winning: hover, focus, focusVisible, active, checked, selected, disabled). Handlers take the event
by `const&`, or nothing. Events bubble from the element under the pointer (or the focused element) to the root;
`stopPropagation()` and `preventDefault()` work as the DOM's.

```cpp
Element button(const std::string& id, const std::string& label, std::function<void()> press)
{
    return div().id(id).px(14).py(6).rounded(6)
        .bg(rgb(0x2563eb)).textColor(white()).cursor(Cursor::pointingHand)
        .hover([](Style& s) { s.bg(rgb(0x1d4ed8)); })
        .active([](Style& s) { s.bg(rgb(0x1e40af)); })
        .disabledStyle([](Style& s) { s.opacity(0.4f); })
        .onClick([press = std::move(press)](const ClickEvent& e) {
            press();
            e.stopPropagation();
        })
        .child(label);
}
```

The events ([`ui/Events.h`](include/funkgui/ui/Events.h)): `onClick` (a left press and release on the element, Enter
or Space on the focused element, or an assistive technology's press), `onDoubleClick`, `onContextMenu`,
`onMouseDown/Up/Move`, `onMouseEnter/Leave` (which do not bubble), `onWheel`, `onKeyDown`, `onKeyUp`, `onTextInput`,
`onTextComposition` (an input method's text in progress), `onFocus`/`onBlur`, `onDragStart`/`onDrag`/`onDragEnd`
(the nearest element with a drag handler owns the drag, with the pointer captured until the release) and
`onFilesDropped`. `disabled()`, `checked()` and `selected()` set the states that `:disabled`, `:checked` and
`:selected` match. A handler may capture `this` of its View; any handler that runs makes the View build again once the
event's dispatch is over.

### Retained state

Hover, press, focus, scroll offsets, an element's last bounds and user state survive rebuilds, matched by identity:
`id("name")` (global), `key(...)` (among siblings: list items), else the element's type and position.
`cx.state<T>(id, init)` keeps a `T` for as long as an element with that id is in the tree.

```cpp
class Disclosure final : public View
{
    Element build(BuildContext& cx) override
    {
        bool& open = cx.state<bool>("details", false);
        return div().p(16).gap(8)
            .child(div().id("details").cursor(Cursor::pointingHand)
                       .onClick([&open] { open = !open; })
                       .child(open ? "Hide details" : "Show details"))
            .childIf(open, text("Kept by the element's id across rebuilds."));
    }
};
```

`build()` runs at attach and then only when asked: `invalidate()`, a handler that ran, a resize, a theme change or a
style sheet's revision moving. A hover or press only restyles (and lays out again if a layout property changed); an idle
View answers `needsDraw()` false, so its host skips the frame. `requestFrame()` asks for the next frame (an animation
driven from `update(dt)`). On the container that built this release, 2,001 elements are built, styled, laid out and
recorded in 1.5 ms with one allocation; with 10,000 rows a hover change took 0.34 to 0.56 ms, a wheel step about 2 ms
and `draw()` about 0.3 ms (subtrees outside the clip are culled). Those figures are wall-clock times the tests take
around `HeadlessHost` calls (`fg.ui.view` and `fg.ui.fix_view` print them as `NOTE` lines); `View::stats()` counts the
work (builds, restyles, layouts, draws, nodes painted and culled) and times nothing ([Testing an
application](#testing-an-application) shows how to time your own).

A View is made with `ViewOptions`, by designated initialisers or fluently (`ViewOptions().size(800, 600).minSize(400,
300)`, `.fixed()`, `.grid(2)`, `.defaultFont(id)`); a minimum of 0 means the smaller of the opening size and 100 px.
`onLayout()` runs after each layout, where `bounds(id)` (the border box) and `contentBounds(id)` (inside border and
padding) are current (inside `build()` they answer the last layout's).
`update(dt)` runs every tick, and `Element::onTick(TickEvent)` gives one element the same hook while it is displayed
(it rebuilds nothing by itself). Every user callback runs under the View's dispatch guard: a handler may change state,
give commands or invalidate, and the View acts on it once the callback returns; a `focus(id)` or `scrollTo` for an
element the coming rebuild creates waits for that build. An `invalidate()` from outside a callback (the model changed)
marks the tree stale: the View rebuilds before it runs any element's callback again (tick, input, commands,
accessibility actions), so a handler never runs against a model item that is gone; until then accessibility answers
its last values and `draw()` leaves `canvas()` callbacks out.

### Style sheets and themes

Global style sheets are built in C++: selectors are parsed, CSS text is not. Selectors: `*`, type, `#id`, `.class`,
compounds, `:hover :active :focus :focus-visible :disabled :checked :selected :first-child :last-child
:nth-child(odd | even | n | an+b)`, descendant and `>` combinators, and lists. The cascade, lowest first: the View's
built-in rules (a 2 px focus outline in `:focus-visible`), `StyleSheet::defaults()`, `StyleSheet::global()`, the
View's own sheet, the element's inline style, its refinements; within a sheet, specificity then source order.

```cpp
void installStyles()
{
    StyleSheet& sheet = StyleSheet::global();
    sheet.set("radius", 6.0f).set("brand", rgb(0x2563eb));
    sheet.rule(".btn").px(14).py(6).cursor(Cursor::pointingHand);
    sheet.rule(".btn", [](Style& s, const Tokens& t) { s.rounded(t.number("radius")).bg(t.color("brand")); });
    sheet.rule(".btn:hover", [](Style& s, const Tokens& t) { s.bg(t.color("accent")); });
    sheet.rule(".btn:disabled").opacity(0.4f);
    sheet.rule(".toolbar").flex().itemsCenter().gap(8);
    sheet.rule("#sidebar > .item:nth-child(odd)").bg(rgba(0xffffff0a));
}

Element saveButton(bool dirty)
{
    return div().cls("btn").disabled(!dirty).child("Save");
}
```

Tokens are named colours, numbers and lengths that a rule's function reads. A View merges, lowest first, the theme's
colours (`ground`, `ink100`, `ink70`, `ink52`, `ink32`, `ink16`, `accent`, `accentDim`, `signal`, and `focus` =
`accent`), then the tokens of `defaults()`, `global()` and its own sheet; changing a token updates every View that
reads it, so a theme is a set of tokens. FunkGui's two themes, graphite and paper, follow the user's preference
(`UiPreferences`) unless a window pins one. `StyleSheet::group(name)` is a set of rules replaced or cleared as a unit
(`auto g = StyleSheet::global().group("mine"); g.clear(); g.rule(".x").p(4);`), how a component or a plug-in instance
registers its rules idempotently; `rule()` called inside `build()` is refused and counted (`ViewStats::refusedRules`):
add rules before attaching, in `onAttach()` or `update()`. A selector that does not parse is listed in `errors()` and
its rule matches nothing.

### Images, animated GIFs and SVGs

```cpp
class Gallery final : public View
{
public:
    Gallery()
        : photo_(funkgui::media::Picture::fromFile("photo.jpg")),
          spinner_(funkgui::media::AnimatedPicture::fromFile("spinner.gif")),
          icon_(funkgui::media::SvgPicture::fromFile("icon.svg"))
    {
    }

private:
    funkgui::media::Picture photo_;
    funkgui::media::AnimatedPicture spinner_;
    funkgui::media::SvgPicture icon_;

    Element build(BuildContext&) override
    {
        return div().flex().itemsCenter().gap(12).p(16)
            .child(image(photo_).w(240).h(160).objectFit(ObjectFit::cover).rounded(8))
            .child(image(spinner_).size(48))                     // plays: the View advances it each tick
            .child(svg(icon_).size(24).textColor(rgb(0x22c55e))); // currentColor takes the text colour
    }
};
```

`image()` fits its picture by `objectFit` (fill, contain, cover, none, scaleDown) and rounds it by the top-left
radius; an SVG is rasterised sharp at its laid-out size and the display's scale whenever the View lays out, never while
drawing. A missing or corrupt file gives an empty handle, which draws nothing ([Media](#media)).

### Custom drawing

`canvas()` hands a callback its content box and the `Canvas`: how a chart, a meter or any existing imperative drawing
(the plug-in widgets included) lives inside a View.

```cpp
Element meter(float level)
{
    return canvas([level](Canvas& c, const Rect& r, const PaintInfo& info) {
               const Theme& th = *info.theme;
               c.rrect(r.x, r.y, r.w, r.h, r.h * 0.5f, th.ink16);
               c.rrect(r.x, r.y, r.w * level, r.h, r.h * 0.5f, th.accent);
           })
        .h(6).wFull();
}
```

`PaintInfo` also carries the element's computed style, its border box, its states, the device scale and the opacity
inherited from its ancestors, which the callback applies to its colours itself. A `canvas()` leaf is sized by its
style, `intrinsicSize(w, h)` or `measure()`.

### Scrolling, focus and the keyboard

`overflowScroll()` (or `overflowYScroll()`) makes a scroll container: the wheel scrolls the nearest one under the
pointer that can still move (Shift turns a vertical wheel horizontal), it draws thin overlay scrollbars whose thumbs
can be dragged, and `scrollTo()` and `scrollIntoView()` move it. `overflowHidden()` clips to the padding box.

```cpp
Element list(const std::vector<std::string>& rows)
{
    auto body = div().id("list").h(240).overflowYScroll().gap(2);
    for (const std::string& row : rows)
        body.child(div().key(row).px(8).py(4).rounded(4).focusable()
                       .hover([](Style& s) { s.bg(rgba(0xffffff14)); })
                       .onKeyDown([](const KeyboardEvent& e) {
                           if (e.key == Key::del)
                               e.preventDefault();                  // a key handled: the host keeps the others
                       })
                       .child(row));
    return body;
}
```

`focusable()` puts an element in the Tab order and `tabIndex(n)` orders it as HTML does; Tab and Shift+Tab move the
focus, Enter and Space click a focused element, a press focuses the nearest focusable element under it, and
`:focus-visible` (the default outline) holds only for focus gained by the keyboard. Keys go to the focused element and
bubble. `textInput()` marks an element that takes text: while it has the focus the host turns on the system's text
input and input method, and `caretRect()` tells the input method where the caret is.

### Accessibility

An element with `role(A11yRole::...)` (button, slider, toggleButton, listItem, ...) is listed by the View's
`accessibility()` with a stable id, its bounds, `label()` (else its descendants' text), `a11yValue()`, `a11yRange()`,
and its checked and enabled states; a `text()` outside any role is listed as static text. An assistive technology's
press or toggle clicks the element, focus focuses it, and the other actions reach `onA11yAction`. `EditorHost` mirrors
the list for the platform's screen reader; the desktop hosts do not yet ([Windows](#windows)).

### Components

[`ui/Components.h`](include/funkgui/ui/Components.h) has the controls an application needs, built from `div`, `text`
and `canvas` like any user code. Every one is **controlled**: it takes the current value and a callback that receives
the new one, and keeps no value itself, so the value lives in the application's model and a handler that runs
rebuilds the View. A component returns its root Element, so `.id()`, `.cls()`, `.disabled()`, `.tooltip()`, `.w()`
and refinements chain on it. Components with internal state (a caret, an open tab) take the BuildContext and an id.

```cpp
class Settings final : public View
{
    std::string name;
    bool remember = true;
    float volume = 0.5f;
    int quality = 1;
    bool confirming = false;

    Element build(BuildContext& cx) override
    {
        if (confirming)
            dialog(cx, "confirm", "Discard changes?", label("The name you typed will be lost."),
                   div().flex().gap(8)
                       .child(button("Cancel").cls("ghost").onClick([this] { confirming = false; }))
                       .child(button("Discard").cls("danger").onClick([this] { name.clear(); confirming = false; })),
                   [this] { confirming = false; });

        return div().sizeFull().p(24).gap(12)
            .child(textInput(cx, "name", name, [this](const std::string& s) { name = s; }, { .placeholder = "Name" }))
            .child(checkbox("Remember me", remember, [this](bool on) { remember = on; }))
            .child(slider(volume, [this](float v) { volume = v; }, { .lo = 0.0f, .hi = 1.0f, .step = 0.05f }))
            .child(select(cx, quality, { "Low", "Medium", "High" }, [this](int i) { quality = i; }))
            .child(div().flex().gap(8)
                       .child(button("Reset").cls("ghost").onClick([this] { confirming = true; }))
                       .child(button("Save").cls("primary").disabled(name.empty())));
    }
};
```

| Kind | Components |
| --- | --- |
| Text | `label(text)` (`ui::text` under a name no `using namespace` makes ambiguous) |
| Buttons | `button(label)`, `button(icon, label)`, `iconButton(icon, a11yLabel)`; classes `primary`, `ghost`, `danger`, `sm`, `lg` |
| Choices | `checkbox`, `toggle`, `radio`, `radioGroup` (one Tab stop, arrows move; an `int` or an enum) |
| Values | `slider` (`SliderRange{ lo, hi, step }`; drag, keys, wheel), `progress`, `progressIndeterminate` |
| Text entry | `textInput`, one line (UTF-8, caret, selection, word moves, clipboard, undo, input-method composition; `TextInputOptions{ placeholder, password, maxLength, onSubmit, label }`); `textArea` ([`ui/TextArea.h`](include/funkgui/ui/TextArea.h)), the multi-line prose field; `codeEditor` ([`ui/CodeEditor.h`](include/funkgui/ui/CodeEditor.h)), the code editor |
| Documents | `markdown` ([`ui/Markdown.h`](include/funkgui/ui/Markdown.h)): [Markdown](#markdown) |
| Menus | `select` (the host's menu, anchored to the element), `contextMenu` (an `onContextMenu` handler) |
| Structure | `tabs` (one panel, or every panel kept mounted so each keeps its state across a switch), `separator`, `badge`, `virtualList` (builds only the visible rows: a rebuild costs the same at 1,000 rows and 1,000,000; rows are keyed by their index, and `appear()` on a row: [Transitions](#transitions-and-animation)) |
| Overlays | `Element::tooltip(text)`, `popover`, `modal`, `dialog` (focus trapped and restored; Escape and a scrim click close), and `cx.overlay(element, OverlayOptions{...})` beneath them: painted above the tree, hit-tested first, placed beside an anchor and kept in the view |

Their look is a set of rules in `StyleSheet::defaults()` on their element types (`button`, `checkbox`, `slider`,
`textinput`, ...) and part classes (`.slider-thumb`, `.checkbox-box`, ...), so an application restyles them with
its own rules (`sheet.rule("button.primary").bg(rgb(0x2563eb))`). Their colours are tokens derived from the theme
when not set (`surface`, `surfaceHover`, `border`, `accentHover`, `onAccent`, `danger`, `inputBg`, `popoverBg`,
`scrim`, ...), with the numbers `radius` (6), `controlHeight` (28) and `tooltipDelay` (0.5 s);
`ui::componentTokens(tokens)` and `View::tokens()` answer the derived values. Their sizes were drawn for the bundled
face at 13 px. A component that animates (a caret's blink, a drag's auto-scroll) does it through `Element::onTick`,
transitions or `animate()`, never in `draw()`.

Three things that surprise a first application:

- **A component's colour is the `accent` token**, the theme's (orange in graphite), not a colour your own sheet names
  `brand`: `button("Add").cls("primary")`, a checked checkbox, a slider's fill and the focus ring follow `accent`, and
  `accentHover` and `onAccent` are derived from it when not set. Recolour every component at once by setting it:
  `StyleSheet::global().set("accent", rgb(0x2563eb));` (or restyle one: `sheet.rule("button.primary").bg(...)`).
- **A component's click bubbles.** Its handlers do not stop propagation, so a `checkbox()` inside a row whose
  `onClick` selects the row also selects it. Stop it on the way, in a wrapper:
  `div().onClick([](const ClickEvent& e) { e.stopPropagation(); }).child(checkbox(...))`. Do not chain `.onClick()`
  on the component itself: an element has one handler per kind, and yours would replace the component's.
- **There is no segmented control** among the components: `tabs()` with an empty panel is one
  (`tabs(cx, "filter", filter, { "All", "Open", "Done" }, [this](int i) { filter = i; }, div())`).

The two multi-line fields:

```cpp
class Note final : public View
{
    int noteId = 1;
    std::string body, script;

    Element build(BuildContext& cx) override
    {
        return div().sizeFull().p(16).gap(12)
            .child(textArea(cx, "body", body, [this](const std::string& s) { body = s; },
                            { .placeholder = "Start writing...", .documentKey = std::to_string(noteId),
                              .autoGrow = true }))
            .child(codeEditor(cx, "script", script, [this](const std::string& s) { script = s; }).h(200));
    }
};
```

- **`textArea`** is for prose: any loaded face, UTF-8 (a code point with its combining marks is one caret stop), soft
  wrapping as a browser's `<textarea>` (`pre-wrap`), hard breaks and tabs, line-by-line navigation, mouse selection
  (word, paragraph, auto-scroll), the clipboard, undo and redo kept as deltas within a byte bound (2 MiB by default),
  an input method's composition shown inline, `maxLength`, a placeholder, read-only, a number of rows or auto-grow.
  State (caret, selection, scroll, undo) is kept per `documentKey`, so one field showing one note at a time keeps
  each note's; a value the application changes is a new document, with no undo step. On the container that built this
  release (Inter 14/1.5) a keystroke took about 0.06 ms in 1 kB of text and about 1 ms in 1 MB.
- **`codeEditor`** is the `TextEditor` widget inside a View: monospaced, highlighting through a `Highlighter` with a
  palette from the View's tokens (`codeKeyword`, `codeType`, `codeComment`, ...; `codeEditorPalette(tokens)`), line
  numbers, find, a minimap; `codeEditorWidget(cx, id)` reaches the widget. It is ASCII-only and shows no input-method
  composition today.

### Markdown

`markdown(cx, id, source, options)` shows a Markdown document as elements: headings, paragraphs, lists, task lists,
quotes, tables, highlighted code with a Copy button, links and images. The parser is FunkGui's own
([`text/Markdown.h`](include/funkgui/text/Markdown.h), usable without a View): CommonMark 0.31.2 with GitHub's tables,
task lists, strikethrough and bare-URL links.

```cpp
class Preview final : public View
{
    std::string source, opened;

    Element build(BuildContext& cx) override
    {
        return div().id("page").sizeFull().p(24).overflowYScroll()
            .child(markdown(cx, "document", source,
                            { .onLink = [this](const std::string& url) { opened = url; },
                              .onTask = [this](size_t at, bool on) { source[at] = on ? 'x' : ' '; },
                              .scrollId = "page" }));
    }
};
```

- **It serves three uses:** a document that does not change (nothing is parsed or laid out again), the live preview of an
  editor (an edit parses and lays out the blocks it touched) and text that streams in (`streaming = true` until it is
  complete: half-written syntax at the end is shown as what it is about to be).
- **The selection crosses blocks**, as a page's in a browser: drag, double and triple press, Shift, Ctrl/Cmd+A and
  Ctrl/Cmd+C, and it stays on its text while more arrives. `markdownSelection(view, id)` answers it.
- **The application decides what leaves the document.** A link does nothing without `onLink`, which gets the URL as it was
  written, whatever its scheme. Images are elements the `image` callback answers with, else their alt text. Raw HTML
  is shown as text.
- **Faces:** `MarkdownFonts{ bold, italic, boldItalic, mono }` takes the application's; bold and italic are made from
  the text's face when they are left out (`fonts::oblique()`), and code is in the bundled monospaced face.
- **Style** it by element type, like everything else: `sheet.rule("mdheading.h1").textSize(28);`,
  `sheet.rule("mdquote").borderL(3, rgb(0x2563eb));`. The header lists the types and the two tokens (`link`, `codeBg`).
- **Cost:** every build makes the whole document's elements, about 0.2 ms per KB of text on the container that built
  this; show a book a chapter at a time.

### Transitions and animation

`.transition(seconds, easing, delay)` on an element, a refinement or a rule makes that element's paint changes
animate, as CSS's `transition: all`: colours, gradients, radii, opacity, shadows, the outline, the text colour and
`translate`. Layout properties (sizes, padding, font size) switch at once, so hit-testing stays exact: animate a size
with `cx.tween()`, which returns the value for this build and keeps the View rebuilding while it moves, or with
`cx.spring()`. `.appear(seconds, from)` is an enter transition; there are no exit transitions.

- **When `appear()` plays:** when the element is new in the tree, so give it an `id()` or a `key()`; an element known
  by its position alone is new again whenever a sibling before it comes or goes. A restyle while it plays (a
  `:hover`) does not cut it short: what was moving goes on from the value shown.
- **In a `virtualList`** rows are built only while in view, so a row is new to the tree each time it scrolls in. The
  list plays a row's own `appear()` for its first rows and for rows at or past its previous item count (an item added
  at the end), not for a row that scrolls into view. An `appear()` on an element inside a row still replays when the
  row scrolls in, and rows are keyed by index, so an item inserted above others does not appear: animate an addition
  from the model instead (a `cx.tween()` keyed by the new item's id).

```cpp
class Drawer final : public View
{
    bool open = false;

    Element build(BuildContext& cx) override
    {
        const float width = cx.tween("drawer", open ? 240.0f : 56.0f, 0.25f, Easing::easeInOut);
        return div().sizeFull().flex()
            .child(div().w(width).hFull().p(8).overflowHidden().bg(cx.theme().ink16)
                       .child(button(open ? "Close" : "Open").onClick([this] { open = !open; })))
            .child(div().flex1().p(16)
                       .child(div().id("card").p(12).rounded(8).bg(rgb(0x1e293b))
                                  .transition(0.15f)
                                  .hover([](Style& s) { s.bg(rgb(0x334155)).translateY(-2); })
                                  .appear(0.3f, [](Style& s) { s.opacity(0.0f).translateY(8); })
                                  .child("Hover me")));
    }
};
```

Everything moves with `tick(dt)` only: an interrupted transition starts from the value shown, the last tick shows the
end value exactly, and with a fixed dt a headless test settles in an exact number of frames. `funkgui::ease`'s
process-wide time scale applies (0: no animation). `animate()` repaints a `canvas()` element with time alone
(`PaintInfo::time`). The built-in controls transition their paint in 0.12 s.

### Fonts

[`text/Fonts.h`](include/funkgui/text/Fonts.h) loads TrueType and OpenType faces (`.ttf`, `.otf` with CFF outlines,
`.ttc` by face index) at run time, from a file or bytes, through the vendored stb_truetype. A loaded face gives
proportional advances, kerning from the face (GPOS `kern` or the legacy table), every codepoint its `cmap` maps, and
fallback faces for what it lacks (`setFallbacks`, `setGlobalFallbacks`). `loadSystemUi()` tries the system's usual UI
face files (Segoe UI, SF Pro, DejaVu Sans, ...; best effort, no platform API). The bundled monospaced face stays id 0
and draws exactly as before.

```cpp
#include <funkgui/desktop/App.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/ui/Ui.h>

#include <cstdio>
#include <string>

void useInter()
{
    const std::string path = funkgui::desktop::App::basePath() + "fonts/Inter-Regular-Latin.ttf";
    std::string why;
    const uint16_t inter = funkgui::fonts::loadFile(path.c_str(), "Inter", &why);
    if (inter == 0)
    {
        std::fprintf(stderr, "Inter: %s\n", why.c_str());     // text stays in the bundled face
        return;
    }
    funkgui::ui::StyleSheet::global().set("font", float(inter));   // every View's default face
}

funkgui::ui::Element heading(const std::string& s)
{
    return funkgui::ui::label(s).font(funkgui::fonts::find("Inter")).textSize(20).bold();   // 20 px em
}
```

- **Sizes.** In `ui`, `textSize()` of a loaded face is its em, CSS's meaning. At the Canvas level, and for the
  bundled face everywhere, `TextStyle::px` is the face's ascent plus descent, not its em: a CSS size s is
  `s * style.px / text::metrics(style).em` (about 1.21 s for Inter). `text::metrics()` gives the ascent, descent, line
  height, cap height, x-height and em of a style.
- **Glyphs** are signed distance fields at the bundled atlas's convention, rasterised on first use into a dynamic atlas
  (1024 texels square, doubling up to 4096) beside the bundled one: about 0.06 ms a glyph on the container that built
  this release, so `prewarm()` a face's alphabet outside a frame. A glyph that does not fit a full atlas draws as
  missing and is not tried again until the atlas is rebuilt, empty, at a later frame's start; `fonts::generation()`
  changes then, and the hosts record such a frame again.
- **A View's face.** The `font` token sets the default face of every View that reads the sheet (as above);
  `ViewOptions::font` (`.defaultFont(id)`) or `View::setDefaultFont(id)` gives one View a default that survives a swap
  of its token set; `font(id)` on an element or a rule sets a subtree's.
- **Threads and hostile faces.** Every function of `funkgui::fonts` may be called from any thread. One mutex guards the
  registry, and nothing that depends on a face's bytes alone (reading and checking a file, outlining, rasterising) runs
  while it is held, so a slow face slows only the thread that loads or draws it. A face's bytes are read with bounds,
  a bad file is refused in words, and budgets measured on 202 system fonts cap what a crafted face can cost (kerning
  subtables, CFF charstring steps, TrueType points, components and edges): over a budget a glyph is missing, or the
  face's kerning is turned off (`FontInfo::kerningOff`), and the face stays usable.
- **Not there:** shaping (no ligatures, no contextual forms, no Arabic or Indic joining, no combining-mark
  positioning, no bidirectional reordering: one codepoint is one glyph, left to right), vertical text, hinting, colour
  glyphs (an emoji draws as its outline when the face has one), CFF2 variable OpenType (refused; a variable TrueType
  draws its default instance), codepoints above U+10FFFF and surrogates.
- **Shipping a face.** `fonts/Inter/` holds a 54 kB Latin subset of Inter 4.0 (SIL OFL 1.1) for the examples and
  tests; the library never embeds it, so an application ships the faces it loads and their licences beside its
  executable, where `App::basePath()` finds them. `funkgui_add_font(<target> INTER)` does it for that subset: it copies
  `Inter-Regular-Latin.ttf` into `fonts/` beside the executable (`Resources/fonts/` in a macOS bundle), which is the
  path the snippet above loads, and its licence into `licences/Inter-LICENSE.txt`; `FONTS <files>` copies your own
  faces and their licences into the same `fonts/`. Without these arguments `funkgui_add_font()` copies licences only,
  never a font.

```cmake
funkgui_add_font(my_app INTER FONTS assets/MyFace-Regular.otf assets/MyFace-OFL.txt)
```

### What it is not

- No markup and no CSS text for the interface: no HTML, XML or `.css` file is read; selectors are the only text parsed.
  (A document's text can be [Markdown](#markdown), and HTML in it is shown as text.)
- No browser engine and no JavaScript.
- No text shaping: one codepoint is one glyph, left to right. Loaded faces give proportional advances and the face's
  kerning, but no ligatures, contextual forms, joining scripts (Arabic, Indic), combining-mark positioning,
  bidirectional text, vertical text or colour emoji ([Fonts](#fonts)).
- No exit transitions, and layout properties do not transition (tween them).
- No group opacity: `opacity` multiplies into each descendant's colours, so overlapping children of a translucent
  parent show through each other (CSS composites the group first).
- Clips are rectangles: `overflowHidden()` and scroll containers do not clip to rounded corners, eight clips nest at
  most, and hit boxes ignore rounded corners.
- No `order`, baseline alignment, grid layout, writing modes or right-to-left layout.

## Windows

`FunkGui::desktop` (`FUNKGUI_WITH_DESKTOP`, no JUCE) shows Panels, a `ui::View` among them, in native windows of
SDL3's, drawn by the JUCE-free part of `FunkGui::gpu`: Metal through SDL's Metal view on macOS, Direct3D 11 on the
window's `HWND`, Vulkan on an X11 window on Linux (XWayland on a Wayland desktop).

`desktop::App` ([`desktop/App.h`](include/funkgui/desktop/App.h), v0.29.0) is the process's loop with any number of
windows; `DesktopHost` ([`desktop/DesktopHost.h`](include/funkgui/desktop/DesktopHost.h), v0.28.0) is one Panel in one
window, kept with its API and now sharing App's implementation.

```cpp
#include <funkgui/desktop/App.h>
#include <funkgui/ui/Ui.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace funkgui::ui;

class Editor final : public View
{
public:
    bool unsaved = true;
    std::string status = "ready";

    Element build(BuildContext&) override
    {
        return div().sizeFull().p(16).gap(8).child(text("Editor")).child(text(status));
    }
};

class Inspector final : public View
{
    Element build(BuildContext&) override { return div().sizeFull().p(16).child(text("Inspector")); }
};

int main()
{
    Editor editor;                                                 // a borrowed Panel outlives its window
    funkgui::desktop::App app;
    funkgui::desktop::Window* main = app.open(editor, { .title = "Editor", .width = 800, .height = 600 });
    if (main == nullptr)
        return std::fprintf(stderr, "%s\n", app.lastError().c_str()), 1;
    main->onCloseRequested = [&] { return !editor.unsaved; };      // false keeps the window open
    app.open<Inspector>({ .title = "Inspector", .width = 280, .height = 400, .parent = main });   // above main

    app.every(30.0, [&] { editor.unsaved = false; });              // a timer on the App's clock
    std::thread worker([&] {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        app.post([&] { editor.status = "indexed"; editor.invalidate(); });   // back on the main thread
    });
    const int code = app.run();                                    // until the last window closes, or quit()
    worker.join();
    return code;
}
```

- **The loop.** Each window keeps its own cadence: frames at the display's vsync while its Panel wants full rate or
  input has just arrived, 12 a second otherwise, asleep between events, unchanged frames left undrawn. `post()` (any
  thread) runs a function on the main thread at the next turn; `after()` and `every()` are timers; `quit(code)` ends
  `run()`; `AppOptions::keepRunning` keeps it running with no window open. `pump()` is one turn.
- **`WindowOptions`:** title, theme, size and minimum/maximum, position or display, borderless, always on top,
  fullscreen, maximised, hidden (and `runHidden`, which ticks and draws while hidden: tests and captures), the window's
  opacity, its icon (RGBA), a parent (a tool window that stays above it and closes with it) and `modal`, and the UI zoom
  steps. Every member has an initialiser, so `{ .title = "Notes", .width = 900 }` names only what it changes.
  `App::basePath()` is the executable's folder (for files shipped beside it), `App::preferencesPath()` the folder the
  preferences live in (for an application's own saved state). A `Window` sets its title, size and position, minimises,
  maximises, restores, goes fullscreen, shows, hides and raises, and reads its frame back from the GPU (`capture()`,
  or `writePng(path)` for a PNG: [Screenshots](#screenshots-of-a-window));
  `onCloseRequested` may veto a close, and the system's quit request asks every window.
- **Input.** Pointer buttons, wheel and pinch, keys (F1 to F12 and Insert in an App's windows), key-up and repeat,
  typed text, an input method's composition (`Panel::textComposition`, `textInputRect` for its candidate window), and
  files dropped on a window (`filesDragEnter` at the drop, then `filesDropped`: SDL names a drag's files only when they
  are dropped, so nothing arrives while a drag moves over the window). Cursors: SDL's system cursors, including the
  v0.29.0 additions `text`, `resizeNwSe`, `resizeNeSw`, `resizeAll`, `wait` and `progress`.
- **Services** (`HostServices`): menus drawn by the Canvas in the same window
  ([`MenuOverlay.h`](include/funkgui/desktop/MenuOverlay.h): rows, separators, headers, ticks and radio dots, shortcuts,
  disabled rows, submenus, the keys and type-ahead), the system's file dialogs (SDL's), the clipboard's text, unbounded
  drags, the UI zoom, `setWindowTitle()`, and `dpi()`, the next frame's device px per logical px (so a Panel makes
  device-resolution resources in `tick()`). `announce()` and `a11yFocus()` do nothing. A Panel may close its own window,
  another, or the App from any callback (`tick`, `draw`, input, a timer, `post`, a menu's callback, `onCloseRequested`);
  the window is released after the turn's frame.
- **Preferences** are kept in `preferences.txt` under SDL's preferences folder for `PREFS_FOLDER`
  (`~/Library/Application Support/<folder>/` on macOS, `%APPDATA%\<folder>\` on Windows, `~/.local/share/<folder>/`
  on Linux), or in `<ENV_PREFIX>PREFS_DIR` when that is set ([`PrefsFile.h`](include/funkgui/desktop/PrefsFile.h)).
- **SDL3** is fetched by git at `release-3.4.20` (its commit is checked) and built as a static library with the video,
  events, joystick, gamepad, haptic, audio and dialog subsystems. A consumer that already defined `SDL3::SDL3` keeps its
  own. FunkGui initialises only SDL's video subsystem; `AppOptions::rawEvent` sees every SDL event first (gamepads,
  joysticks, an application's own shortcuts).
- **Linux** draws with Vulkan into an X11 window. To build, beside Clang, CMake, Ninja and git (Debian and Ubuntu
  names): `libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev
  libxkbcommon-dev libgl1-mesa-dev` for the window (bgfx's own build asks for the OpenGL headers), and for SDL's audio
  and devices `libasound2-dev libpulse-dev libudev-dev libdbus-1-dev`. To run: an X display and a Vulkan driver
  (`mesa-vulkan-drivers` has a software one, lavapipe). SDL's file dialogs there need the desktop's portal
  (`xdg-desktop-portal`) or `zenity`.
- **JUCE and the desktop host exclude each other.** Both define the three functions of `gpu/NativeSurface.h` that
  `BgfxContext` calls, so `FUNKGUI_WITH_DESKTOP` needs `FUNKGUI_WITH_JUCE=OFF` (configure says so). GPU pictures
  (`renderGpuPicture`) answer `unsupported` without JUCE; `Window::capture()` reads a window's frame.
- **Not there** in this release, each left for a later one: per-pixel window transparency (the swap chains are
  opaque); fullscreen and maximise for a fixed-size Panel; popup windows that leave their window (a menu is drawn
  inside it); the system menu bar (macOS's application menu is SDL's default one); accessibility (no mirror of the
  Panel's items, nothing is spoken); a newer bgfx (the pin is the plug-ins'); Wayland natively (XWayland runs it).
- **Waiting for a person at a real machine:** vsync's pacing with several windows, modal and always-on-top
  behaviour, a real input method, real drag and drop, the icon and window opacity, window positions on macOS and
  Windows, and closing the first window on Metal and Direct3D 11.

`funkgui_gallery_desktop` ([`tools/GalleryDesktop`](tools/GalleryDesktop)) is the plug-in widget gallery in such a
window (`--windows N` opens N sections, each in a window of its own, in one `App`), and what the `Desktop` workflow
keeps as an artifact for each platform. A
gallery section's window cannot be resized: each section is a Panel of one fixed size. `--resize` shows a resizable
Panel that draws its own bounds, made for looking at a live resize. A live resize draws a frame for every new size
from inside the system's resize loop and, on macOS, shows a frame of another size than the window unscaled from its
top-left corner; `FUNKGUI_RESIZE_TRACE=1` (the product's `ENV_PREFIX`) prints every resize event and frame, the
switches `RESIZE_EVERY_STEP=0`, `RESIZE_GRAVITY=resize` and `RESIZE_FIXED_SCALE=0` turn each remedy off for a
diagnosis (`src/desktop/HostWindow.cpp`, "Live resize"; `RESIZE_COALESCE=1` draws only the latest of the size events
queued behind a frame, for measuring with the trace), and every example takes `--resize-sweep <folder>` to resize
its first window through a sweep of sizes and write each frame.

```sh
build-desktop/tools/GalleryDesktop/funkgui_gallery_desktop                    # F1/F2: sections, F3: the theme
build-desktop/tools/GalleryDesktop/funkgui_gallery_desktop --resize           # a resizable window: drag its edges
build-desktop/tools/GalleryDesktop/funkgui_gallery_desktop --info             # version, renderer, sizes; exits
build-desktop/tools/GalleryDesktop/funkgui_gallery_desktop --frames 120 --shot gallery.png   # for a machine
```

### Screenshots of a window

`Window::writePng(path, &why)` writes the window's last frame, read back from the GPU, as a PNG at its device size
(`capture()` gives the pixels instead). For a machine (CI, a `--shot` option, as the examples have) the window draws
while hidden on a pinned clock, and the program pumps the loop itself until it has drawn:

```cpp
#include <funkgui/desktop/App.h>
#include <funkgui/ui/Ui.h>

#include <cstdio>
#include <string>

using namespace funkgui::ui;

class Hello final : public View
{
    Element build(BuildContext& cx) override
    {
        return div().sizeFull().p(24).bg(cx.theme().ground).child(text("Hello").textSize(24));
    }
};

int main(int argc, char** argv)
{
    const bool shot = argc == 3 && std::string(argv[1]) == "--shot";       // hello --shot hello.png
    funkgui::desktop::AppOptions options;
    if (shot)
    {
        options.vsync = false;                                              // no waiting for the display
        options.fixedDt = 1.0f / 60.0f;                                     // every turn ticks and draws
    }
    funkgui::desktop::App app(options);
    funkgui::desktop::Window* window = app.open<Hello>({ .title = "Hello", .width = 320, .height = 160,
                                                         .hidden = shot, .runHidden = shot });
    if (window == nullptr)
        return std::fprintf(stderr, "%s\n", app.lastError().c_str()), 1;
    if (!shot)
        return app.run();
    for (int turn = 0; turn < 30 && app.pump(); ++turn)                     // 30 frames drawn
    {
    }
    std::string why;
    const bool written = window->writePng(argv[2], &why);
    if (!written)
        std::fprintf(stderr, "no picture: %s\n", why.c_str());
    window->close();
    return written ? 0 : 1;
}
```

`.hidden` makes the window hidden and `.runHidden` keeps it ticking and drawing so; `AppOptions::fixedDt` pins every
window's clock, so the same frames come out on every run. [`examples/common/ExampleApp.h`](examples/common/ExampleApp.h)
is this with `--frames`, `--theme`, `--size` and several windows. For a picture without a GPU, run the View headless
([Testing an application](#testing-an-application)).

## Testing an application

A View is a `Panel`, so a test runs it on `HeadlessHost`
([`panel/HeadlessHost.h`](include/funkgui/panel/HeadlessHost.h)) in a console program: no window and no GPU, a clock
that moves only when the test ticks it, synthetic pointer and key input, the accessibility tree, and any frame rendered
to a PNG by the CPU rasteriser. The test links `FunkGui::core` alone, so it also builds in a configuration without bgfx
and SDL:

```cmake
add_executable(todo_test todo_test.cpp)
target_link_libraries(todo_test PRIVATE FunkGui::core)        # no GPU, no window
funkgui_configure_product(todo_test PRODUCT Todo OBJC_PREFIX Todo ENV_PREFIX TODO_ PREFS_FOLDER Todo)
enable_testing()
add_test(NAME todo.headless COMMAND todo_test)
```

```cpp
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/ui/Ui.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace funkgui::ui;

struct Task
{
    std::string title;
    bool done = false;
};

class Todo final : public View
{
public:
    std::vector<Task> tasks;
    std::string draft;

    Todo() : View(ViewOptions().size(360, 240)) {}

    Element build(BuildContext& cx) override
    {
        Element list = div().id("tasks").flex().flexCol().gap(4);
        for (size_t i = 0; i < tasks.size(); ++i)
            list.child(checkbox(tasks[i].title, tasks[i].done, [this, i](bool on) { tasks[i].done = on; })
                           .id("task" + std::to_string(i)));
        return div().sizeFull().p(12).gap(8).bg(cx.theme().ground)
            .child(textInput(cx, "new", draft, [this](const std::string& s) { draft = s; },
                             { .placeholder = "New task", .onSubmit = [this](const std::string& s) { add(s); } }))
            .child(std::move(list));
    }

private:
    void add(const std::string& title)
    {
        if (!title.empty())
            tasks.push_back({ title });
        draft.clear();
    }
};

static int failed(const char* what)
{
    std::fprintf(stderr, "FAIL: %s\n", what);
    return 1;
}

int main()
{
    Todo view;
    funkgui::HeadlessHost host(view, 0, 1.0f);              // theme 0 (graphite), dpi 1
    host.settle();                                         // ticks at 1/60 s until nothing moves

    const funkgui::Rect field = view.bounds("new");          // an element's box, by its id
    host.click(field.x + 8, field.y + field.h / 2);        // focuses the field
    host.type("Buy milk");                                 // one key per character
    host.keys("return");                                   // a named key (the grammar: HeadlessHost.h)
    host.settle();
    if (view.tasks.size() != 1 || view.tasks[0].title != "Buy milk" || !view.draft.empty())
        return failed("typing and Enter add a task");
    if (host.log.keysIgnored != 0)
        return failed("every key was understood");

    const funkgui::Rect box = view.bounds("task0");
    host.click(box.x + 8, box.y + box.h / 2);              // ticks it
    host.settle();
    if (!view.tasks[0].done)
        return failed("a click ticks the task");

    bool told = false;                                     // what a screen reader is told
    for (const funkgui::A11yItem& item : host.accessibility())
        told = told || (item.title == "Buy milk" && item.checked);
    if (!told)
        return failed("the task is listed as checked");

    host.draw();                                           // records a frame
    if (!host.writePng("todo.png", 1))                      // 360 x 240 px, no GPU
        return failed("the picture");
    std::printf("ok: %u elements, %llu builds\n", view.stats().nodes,
                static_cast<unsigned long long>(view.stats().builds));
    return 0;
}
```

- **What to click.** `view.bounds(id)` is an element's border box after the last layout, in the View's logical px,
  which are the host's input coordinates; give the elements a test needs an `id()`. A component made without an id is
  found in `host.accessibility()` by its title (each item has its `bounds`).
- **Time.** No input ticks the clock: `tick(n)` advances n frames of 1/60 s, and `settle()` ticks until nothing moves
  (transitions, tweens, a scroll) and returns the frames it took. A handler that ran rebuilds the View when its
  event's dispatch is over, so the next line sees the new tree. **A change the test (or a worker) makes to the model
  outside a callback needs `view.invalidate()`**: the View rebuilds at the next tick or input, or at once with
  `view.flush()`.
- **Keys.** `type("text")` sends one key per code point (`'\n'` is Enter, `'\t'` Tab). `keys("cmd+a, backspace,
  return")` sends a comma-separated list of keys: one character, or `return`, `tab`, `escape`, `backspace`, `delete`,
  `space`, the arrows `up` `down` `left` `right`, `home`, `end`, `pageup`, `pagedown`, each after any of `shift+`,
  `cmd+`, `alt+`, `ctrl+`. A key it does not know (`"Milk"`, `"enter"`) sends nothing and is counted in
  `host.log.keysIgnored`, so assert that it stays 0.
- **What to read.** The model itself (the View's members); `view.computedStyle(id)` (the style shown now, in the
  middle of a transition too); `view.focusedId()`; `host.accessibility()`; `host.cursor()`; and `host.log`: menus,
  file choosers, the clipboard and window titles the View asked for (answer a pending menu with
  `host.chooseMenuItem("Copy")`, a chooser with `host.returnFiles({ path })`).
- **Pictures.** `host.draw()` records a frame and `host.writePng(path, supersample)` rasterises it on the CPU at the
  frame's physical size, the View's logical size times the host's dpi: 2 unless the constructor says otherwise, so a
  1200 x 800 View makes a 2400 x 1600 PNG; give the host dpi 1 for one at logical size. `supersample` (2 by default,
  1 to 4) is samples per pixel per axis, which costs time, not size. With JUCE in the build, hold a
  `funkgui::HeadlessGuiScope` while the test runs ([Plug-ins](#plug-ins-juce)).
- **Timing.** `View::stats()` counts work and does not time it; time a call yourself, as the `fg.ui.*` tests that
  measured this README's figures do:

```cpp
#include <funkgui/panel/HeadlessHost.h>

#include <chrono>

// The mean wall-clock time of n wheel steps at (x, y), in ms: each one scrolls, rebuilds what it must and restyles.
double wheelStepMs(funkgui::HeadlessHost& host, float x, float y, int n = 40)
{
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i)
        host.wheel(x, y, i % 2 == 0 ? -1.0f : 1.0f);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / n;
}
```

## Drawing

`Canvas` ([`canvas/Canvas.h`](include/funkgui/canvas/Canvas.h)) is FunkGui's one way to draw, usable on its own in
any Panel: `draw(Canvas&, const Theme&)` records primitives on the CPU into a `PrimList`, and a sink draws the list.
It makes no GPU call and reads no clock.

- **Primitives.** Rounded rectangles (`rrect`, `rrect4`: a radius per corner, borders, soft edges), hairlines snapped
  to device pixels, segments, polylines, arcs and cubic curves, filled areas and strips, discs and rings, dotted rules,
  and text (`text`, with `funkgui::text`'s measuring and fitting). Each primitive carries a semantic tag and a live
  flag for tests. Clips nest (`pushClip`/`popClip`, `Canvas::ClipScope`; at most eight).
- **Gradients** (v0.29.0, [`canvas/Gradient.h`](include/funkgui/canvas/Gradient.h)): `Canvas::gradient(rect,
  gradient, radius, opacity)` fills a rounded rectangle with a linear, radial, conic or diamond gradient of up to eight
  stops, padded, repeated or reflected, its geometry relative to the rectangle as CSS's is; colours mix with
  premultiplied alpha in the stored (gamma-encoded) space, as CSS's do by default.
- **Shadows** (v0.29.0): `Canvas::shadow(box, radius, dx, dy, blur, spread, colour)` is CSS's outer box-shadow (sigma
  = blur / 2), drawn as one soft rounded rectangle; measured against a true Gaussian its alpha is within 0.1 of the
  colour's at a rounded corner, and its mean difference over a frame below 0.01. There is no inset shadow, and the
  shadow lies under its box too: draw the box over it.
- **Pictures:** `Canvas::image(id, dst, radius, opacity, uv)` draws a picture of the process-wide registry
  ([`canvas/Images.h`](include/funkgui/canvas/Images.h): premultiplied RGBA8 with a mip chain, by id), stretched over
  `dst`, cropped by `uv`, with rounded corners and an opacity. [Media](#media) fills the registry from files.
- **Custom shaders:** `Canvas::shader(id, rect, params)` records a rectangle that a fragment shader of your own fills
  (registered with `funkgui::shaders::set`, [`gpu/ShaderLibrary.h`](include/funkgui/gpu/ShaderLibrary.h)), with its
  rectangle, the frame's clock, 16 parameters and up to four textures as inputs; `funkgui_add_fragment_shader()`
  compiles one at build time.
- **Non-finite input** records nothing: a call that would record a NaN or an infinity (or overflow near `FLT_MAX`) is
  refused whole and counted in `PrimList::rejected` (`Canvas::rejected()`), so one bad number cannot spoil a frame;
  finite calls record exactly what they did before.

```cpp
#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>

void drawCard(funkgui::Canvas& c, const funkgui::Theme& th)
{
    using funkgui::Gradient;
    c.shadow({ 24, 24, 240, 120 }, 12, 0, 6, 18, 0, { 0, 0, 0, 90 });
    c.gradient({ 24, 24, 240, 120 }, Gradient::linear(135, th.accent, th.accentDim), 12);
    c.text("GRADIENT", 40, 48, funkgui::type::kLabel, th.ink100);
    c.gradient({ 280, 24, 120, 120 }, Gradient::conic(0, { { 0.0f, th.accent }, { 0.5f, th.signal },
                                                           { 1.0f, th.accent } }), 60);
}
```

**Draw calls.** `BgfxSink` draws a frame's primitives as instances of one shared quad (80 bytes each), in one draw
call. Each shader rectangle and picture is a draw call of its own, in recording order, and the primitives recorded
after it start a new run (one more draw call). Gradients draw one call each by default, the same calls as before
gradient runs existed. A sink can opt in to batching: `setGradientBatching(GradientBatching::automatic)`, or `FUNKGUI_GRADIENT_BATCH=1` for every
sink of a process. Gradients recorded one after another, with nothing between them, then draw as one instanced call per
256 (runs of at least 4, or 8 on WebGL; 60 in a row: 1 call), and order is still kept. It is off by default because
each batched pixel reads its numbers from a table texture: on the software renderers measured, that cost more than the
draw calls it saved once gradients covered real area, and no real GPU has been measured yet (`gpu/BgfxSink.h` has the
figures). `lastGradientCalls()` reports what a frame cost. A shadow is a primitive and costs no draw call. Text in a
loaded face is recorded as text runs beside the primitives and drawn by the same UI program with the dynamic glyph
atlas bound instead of the bundled one; glyphs are cut to the clip when recorded, so consecutive runs share a draw call:
200 labels in a loaded face over 200 boxes are 2 draw calls (the boxes, then the text).
`WebGlSink` draws the same way in a browser (a shader rectangle draws nothing there), and `SoftRaster`, the CPU
rasteriser that mirrors the fragment shaders, draws everything but a custom shader (a striped placeholder) for tests
and headless pictures. The UI shaders (`vs_ui.sc`, `vs_ui_inst.sc`, `fs_ui.sc`) are unchanged by v0.29.0; gradients
have a program of their own (`fs_gradient.sc`).

## Media

`funkgui::media` (`#include <funkgui/media/Media.h>`; plain C++ in `FunkGui::core`, every configuration) decodes files
into the picture registry:

- **Decoding** ([`media/Bitmap.h`](include/funkgui/media/Bitmap.h)): PNG, JPEG (baseline and progressive), GIF, BMP
  and binary PGM/PPM through the vendored stb_image, and SVG through the vendored nanosvg. `sniff()` reads the format
  from the first bytes, never from a name; `decode()`, `decodeFile()` and `readFile()` give straight RGBA8; `fitted()`
  scales a bitmap down by an exact box filter. Every function is reentrant: decode on a worker, register on the UI
  thread.
- **Handles** ([`media/Picture.h`](include/funkgui/media/Picture.h)): `Picture` (one still picture under one registry
  id, removed when the handle goes) and `AnimatedPicture` (every frame of a GIF registered up front, advanced by
  `advance(dt)`, with its loops; a delay of 10 ms or less plays as 100 ms, as browsers do). Their ids come from
  `0x80000000` up; a product's own registry ids stay below.
- **SVG** ([`media/Svg.h`](include/funkgui/media/Svg.h)): `SvgDocument` parses once and rasterises at any size, with a
  tint for `currentColor` (or for every paint); `SvgPicture::idFor(w, h, dpi[, tint, mode])` keeps rasters on a
  quarter-octave ladder of sizes, so an animated resize rasterises again only every 19 % or so, and up to eight variants
  (size and tint) at once, so one picture in several `svg()` elements of different sizes and text colours rasterises
  each once. nanosvg's subset: shapes, paths, transforms, fills and strokes, linear and radial gradients, opacity,
  `viewBox`, a `<style>` block's simple class rules; no text, filters, masks, clip paths, `<use>` or images.
- **Limits.** Any bytes may be passed: a truncated, corrupt or hostile file is refused with the reason in words, never
  a crash, and memory and time are bounded:
  - memory: a file over 256 MiB, a side over 16,384 or more than 64 Mpx, an SVG over 16 MiB, and more than 512 MB
    allocated while decoding (`kMaxDecodeBytes`, counted for stb_image; in practice a 16-bit PNG stops at about 32 Mpx,
    an interlaced PNG at 38 Mpx, a progressive JPEG at 41 to 63 Mpx, and a PNG whose data inflates past its size is
    refused); an animation keeps at most 16 Mpx of frames, scaled down or decimated with its timing kept;
  - time: an animated GIF's work is planned from the file before decoding (`planAnimation()`, at most 2^30 canvas
    pixels touched, `kMaxAnimationWork`), and frames past it are not read: a 1080p GIF that redraws every frame keeps
    about 130 to 200 frames. An SVG's cost is estimated when it is parsed (`SvgDocument::estimatedWork()`), and one
    over `kMaxSvgWork` (2^27) is refused: about 3,000 shapes at 4,096 px is the ceiling, so some large illustrations
    are refused.
  A picture larger than 4,096 px on a side is fitted to it as it enters the registry. `fg.media.robust` fed more than
  37,000 truncated and bit-flipped files without a bad result, and sanitiser builds (ASan, UBSan) ran the budget tests
  and a 12,000-run fuzz clean. Not read: WebP, colour profiles. In an SVG, write an `objectBoundingBox` gradient's
  coordinates as percentages: nanosvg reads a bare number there as user units.

## Examples

[`examples/`](examples) holds sixteen complete programs to read top to bottom and copy from: fifteen small ones, one
subject and one C++ file each, and `app`, a whole application in seven files ([`examples/README.md`](examples/README.md)
has each one's guide). They build in the `desktop` configuration (`FUNKGUI_BUILD_EXAMPLES`, ON there by default;
`juce_plugin` in a JUCE build with bgfx instead):

```sh
cmake --preset desktop
cmake --build build-desktop --target funkgui_examples
build-desktop/examples/funkgui_example_hello_window
build-desktop/examples/funkgui_example_canvas --hidden --frames 60 --shot canvas.png   # for a machine
```

| Example | What it shows |
| --- | --- |
| `hello_window` | the smallest application: a resizable window, a button with an eased hover, the theme |
| `app` | **Notes**, a complete note-taking application: sidebar, a list fast at 10,000 notes, a prose editor in Inter per note, dialogs, a context menu, shortcuts, search, file dialogs, drops, a second window on the same model, an export on a worker, autosave, both themes |
| `canvas` | every `Canvas` primitive, text styles and fitting, nested clips, an animated chart |
| `gradients` | linear, radial, conic and diamond gradients, hard stops, the spreads, and box shadows |
| `images` | a JPEG cropped and fitted, a PNG with alpha, an animated GIF, tinted SVG icons, a file dropped on the window |
| `windows` | several windows, a tool window, menus, file dialogs, the clipboard, cursors, keys, timers, a worker's `post()`, a close that asks |
| `plugin_widgets` | the plug-in widgets (sliders, dials, selectors, a code editor) in a desktop window |
| `custom_shader` | a fragment shader of your own, compiled at build time and drawn in order with the frame |
| `styling` | a `ui::View`: the style vocabulary as C++ calls (backgrounds, gradients, borders, radii, shadows, text, overflow, refinements, `image`, `svg`, `canvas`) |
| `flexbox` | a flexbox playground (direction, wrap, justify, align, gap, grow, basis), an app shell, a wrapping grid, a centred modal |
| `stylesheet` | a settings screen styled only by a `StyleSheet`: every selector form, specificity, the cascade's layers, token sets swapped at run time |
| `fonts` | a type specimen: Inter loaded from a file, fallbacks, the system UI face, sizes, weights, tracking, tabular digits, kerning, metrics |
| `controls` | every component in a project-settings window, value and callback on one plain struct: text fields, `textArea`, `codeEditor`, choices, sliders, selects, tabs, a 100,000-row `virtualList`, tooltips, a popover, a dialog |
| `markdown` | a Markdown editor with a live preview, the same text streamed in, task boxes that edit the source, a chart as an image |
| `animation` | transitions inline and from rules, an interrupted track, a cross-fading token swap, every `Easing`, `appear()`, tweens, a spring, `animate()`, and an idle window that builds and draws nothing |
| `juce_plugin` | a JUCE plug-in (Standalone, VST3) whose editor is a `ui::View` on `EditorHost`, bound to parameters ([Plug-ins](#plug-ins-juce)) |

| | |
| --- | --- |
| ![controls](examples/pictures/controls.png) | ![stylesheet](examples/pictures/stylesheet.png) |
| ![styling](examples/pictures/styling.png) | ![gradients](examples/pictures/gradients.png) |

`fg.examples` runs every example's Panel headless in every configuration, and `fg.examples.run.<name>` runs each
executable on the GPU path in a hidden window. The pictures are their frames at rest in the graphite theme
(`custom_shader`'s and `animation`'s are the GPU's, Vulkan on lavapipe); CI keeps each platform's as
`funkgui-examples-pictures-<platform>`.
To add one, follow [`examples/README.md`](examples/README.md#adding-an-example); an example is packaged with no further
step.

**Download a build.** Every run of the `Desktop` workflow (the repository's Actions tab) keeps two artifacts per
platform (`macos-arm64`, `windows-x64`, `linux-x64`) for 30 days: `funkgui-examples-<platform>`, every example built
in Release with its `assets/`, the licences of everything in it (`licences/`) and a `README.txt` that says how to run
them (a `.tar.gz` inside the zip on macOS and Linux, which keeps the executable bit), and
`funkgui-gallery-desktop-<platform>`, the widget gallery likewise. `cmake --build build-desktop --target
funkgui_examples_package` stages the same folder from a build of your own, in `build-desktop/examples-package/`.
Nothing in them is signed or notarised.

## Plug-ins (JUCE)

A plug-in's editor is a `Panel` on `EditorHost` ([`gpu/EditorHost.h`](include/funkgui/gpu/EditorHost.h)), a
`juce::AudioProcessorEditor` that runs one Panel on bgfx. A `ui::View` is a Panel, so it runs there too, beside or
instead of the hand-drawn widgets. The same Panel also runs headless in a test and in a browser:

```cpp
#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/Panel.h>

class HelloPanel final : public funkgui::Panel
{
public:
    void attach(funkgui::HostServices&) override {}
    int  width() const override  { return 320; }               // logical px, fixed
    int  height() const override { return 120; }
    void tick(float /*dt*/) override {}                         // advance eases here
    bool wantsFullRate() const override { return false; }       // true while anything moves
    bool needsDraw() const override { return false; }           // true when what draw() records changed (default
                                                                // true: EditorHost draws every frame)
    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        c.rrect(16, 16, 288, 88, 4, th.ink16);
        c.text("HELLO", 32, 40, funkgui::type::kLabel, th.ink100);
    }
    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}
};

// Live: the AudioProcessor's editor (FunkGui::gpu, <funkgui/gpu/EditorHost.h>). A ui::View goes here alike.
juce::AudioProcessorEditor* createEditor() override
{
    return new funkgui::EditorHost(*this, funkgui::EditorConfig{}, std::make_unique<HelloPanel>());
}

// Headless: a console test (FunkGui::core, <funkgui/panel/HeadlessHost.h>, <funkgui/panel/HeadlessGuiScope.h>).
const funkgui::HeadlessGuiScope gui;               // JUCE's GUI initialiser with JUCE (the atlas bakes through it)
HelloPanel panel;
funkgui::HeadlessHost host(panel);                 // theme 0, dpi 2
host.settle();                                     // tick at 1/60 s until nothing moves
host.draw();
host.writePng("hello.png");                        // the CPU rasteriser, no GPU

// In a browser: the page's module (FunkGui::web, <funkgui/web/WebHost.h>, <funkgui/web/WebPrefs.h>), drawing on
// the page's <canvas id="canvas">. The runtime outlives main(), and so must the Panel and its host.
std::unique_ptr<HelloPanel> panel;
std::unique_ptr<funkgui::WebHost> host;

int main()
{
    funkgui::installLocalStoragePrefs(nullptr);    // before the Panel: the preferences in localStorage
    panel = std::make_unique<HelloPanel>();
    host = std::make_unique<funkgui::WebHost>(*panel, funkgui::WebHostConfig{});   // ok() is false without WebGL2
    host->start();                                 // requestAnimationFrame from here on
}
```

- **The Panel rules.** A Panel reads no wall clock: time comes from `tick(dt)`. Every ease snaps onto its target, so
  with a fixed dt a headless run settles in an exact number of frames and draws the same frame every time. `draw()`
  never changes state; environment variables are read only through `funkgui::env()`.
- **The widgets** (`widgets/`): `RuleSlider`, `Dial`, `SegmentedSelector`, `LatchToggle`, `AttachedWord`,
  `ThemeCells`, `HintLine`, `FocusRing`, `DwellSelector` and `TextEditor`, a multi-line code editor. Controls render
  models the product implements and write only through `GestureController`, which wraps every parameter write in a
  begin/end gesture ([Features by layer](#features-by-layer) has each).
- **Golden files.** A fingerprint hashes a frame's geometry and text, leaving out colours and live data, so a test
  pins a layout in a few golden rows; a GPU test checks that a real Metal frame's hashes equal the headless frame's.
  A consumer's golden files change only when a release's changelog entry says so.
- **A `ui::View` as the editor** ([`examples/juce_plugin`](examples/juce_plugin): a gain with a bypass switch,
  Standalone and VST3). Its elements write parameters through `JuceParamPort` and `GestureController`, so a host
  records one gesture per drag, click or wheel burst, and the View follows automation by reading the parameters in
  `update(dt)`. Observed on Linux (Xvfb, lavapipe; the Standalone driven with xdotool): the View drawn by Vulkan inside
  JUCE's window, a click toggling bypass, a drag and the wheel moving the gain, a double-click resetting it, and the
  shown values coming back from the parameters; `fg.ui.editorhost` (52 spec rows) checks sizing, hover, cursors,
  clicks at a zoom, the wheel, typed text, Tab, a drag closed with the editor, and the accessibility items mirrored.
  Not exercised: a DAW (no host automation), macOS, Windows.
- **Keys under `EditorHost`** (v0.29.0): it calls `Panel::keyUp` once for each key it handed the Panel, in the order
  pressed (a held key's repeats carry `KeyEvent::repeat`; focus loss and closing send no ups; typed text sends none),
  and delivers F1 to F12 and Insert to `Panel::key` (a Panel that answers false leaves them to the host, as before).
  `fg.editorhost.keys` checks it; real keyboards on macOS and Windows are not proved. What a View does not get there:
  input methods (`EditorHost` is no `juce::TextInputTarget`; `wantsTextInput`, `textInputRect` and `textComposition`
  are never called, and text arrives through key presses alone), `setWindowTitle()` (a plug-in is a guest in its
  host's window); and on Linux every frame is drawn, as for any Panel there.
- **v0.29.0 for a plug-in:** nothing an existing Panel records, dumps, fingerprints or draws changed, except that a
  key's release is now consumed when its press was. `Panel.h`, `Input.h`, `HostServices.h` and `TextStyle.h` gained
  members with defaults; the new core sources (`src/ui`, `src/media`, the fonts, the vendored decoders) compile into
  every target that links `FunkGui::core`. [`CHANGELOG.md`](CHANGELOG.md) has the details.

## How it works

```
Panel           your UI: one logical size, tick(dt), draw(Canvas&, Theme&), input, accessibility items
  ui::View      a Panel whose draw() is an element tree: build() -> style -> flexbox layout -> record (v0.29.0)
  |
Canvas          records primitives on the CPU into a PrimList, with side lists for shader, picture and gradient
  |             draws; makes no GPU call
  +-- App / DesktopHost + BgfxSink   desktop: windows of SDL3's, no JUCE; any number of windows (App, v0.29.0)
  +-- EditorHost + BgfxSink          plug-in: a juce::AudioProcessorEditor; bgfx on Metal, Vulkan or Direct3D 11,
  |                                  every primitive one 80-byte instance of a shared quad, one draw call per run
  +-- WebHost + WebGlSink            browser: a <canvas>, no JUCE; WebGL2
  +-- HeadlessHost                   tests: fixed dt, synthetic input -> frame dump, fingerprint, PNG, accessibility
  +-- renderGpuPicture               pictures: any recorded frame drawn offscreen by bgfx and read back (JUCE builds)
```

- The host scales the Panel uniformly for the display's backing scale and for optional zoom steps; the Panel always
  draws and takes input in its own logical pixels. A resizable Panel lays itself out in any logical size from its
  minimum: the window follows the user's drag, and the Panel is told its new size between frames.
- A host draws only when the Panel's `needsDraw()` says what it records has changed (an idle View says no), and does
  not submit a frame recorded equal to the last one drawn; on Linux every frame is still drawn, because nothing there
  tells FunkGui when a window's picture is lost.
- Side lists are how drawing grows without changing what existing code records: a shader, picture or gradient draw is
  kept beside the primitives with its place among them, so a frame without one is exactly what it was.

## Features by layer

Public headers live in `include/funkgui/<layer>/`, in namespace `funkgui` (`funkgui::ui`, `funkgui::media`,
`funkgui::desktop`, `funkgui::presets` for the presets, `funkgui::test` for the harness).

- **core**: geometry, colours, two themes (graphite and paper), the type scale, deterministic eases with one
  process-wide animation speed, locale-free number formatting, environment variables read under a product prefix,
  `funkgui::version()`, and `FUNKGUI_HAS_JUCE` (`core/HasJuce.h`): 1 when JUCE is under the build, 0 without.
- **ui** (v0.29.0): lengths and colours, `Style` and its fluent setters, `LayoutTree` (flexbox), `Element` and its
  events, `StyleSheet` and tokens, `View`, the Panel that runs them (with overlays, tweens and springs), the
  components and transitions ([The UI layer](#the-ui-layer)). Plain C++.
- **media** (v0.29.0): PNG, JPEG, GIF, BMP, PNM and SVG decoding, `Picture`, `AnimatedPicture`, `SvgDocument` and
  `SvgPicture` ([Media](#media)). Plain C++; stb_image and nanosvg are compiled inside it with internal linkage only,
  so a process or target holding its own copy of either never collides with FunkGui's.
- **canvas**: the recorder ([Drawing](#drawing)). Rounded rectangles, hairlines, segments, polylines, arcs, cubics,
  filled areas and strips, discs, dotted rules, text, nested clipping, `shader()` (v0.19.0), `image()` (v0.20.0),
  `gradient()` and `shadow()` (v0.29.0); a text dump format, fingerprints, `sameDrawing()` (whether two recorded frames
  draw the same picture), and `SoftRaster`, a CPU rasteriser that mirrors the fragment shaders. `Images.h` is the
  process-wide registry of pictures by id (`images::set`, `remove`, `has`; any thread may read it while one sets); an
  id that is not registered draws nothing and is counted in `PrimList::missingImages`.
- **text**: an SDF font atlas baked on the CPU, through JUCE, from the bundled JetBrains Mono subset (printable ASCII
  and 19 symbols), text measurement and fitting, `LineEdit` (the state of a one-line field), and `Highlighter`, the
  per-line tokeniser interface the code editor highlights through, with `KeywordHighlighter`. A build without JUCE
  loads `fonts/FunkGuiAtlas-macos.bin`, the committed bake from macOS (`fg.font.baked` holds it to a fresh bake, bit
  for bit). From v0.29.0, `funkgui::fonts` loads TrueType and OpenType faces at run time (proportional, kerned, any
  Unicode codepoint the face maps, with fallbacks; no shaping), drawn from a dynamic SDF atlas as text runs; a
  `TextStyle` names its face with `font` (0, the default, is the bundled face, unchanged), and `text::metrics()` gives
  a style's vertical metrics ([Fonts](#fonts)).
- **panel**: the `Panel` interface; `HostServices`, what a Panel may ask of its host (a popup menu with headers, radio
  items, shortcuts and submenus, a file chooser, the clipboard, the UI zoom, the clock), with `services()` saying which
  the host serves; `HeadlessHost`, which serves all of them to a test (every call logged, a menu or a chooser pending
  until the test answers it); `HeadlessGuiScope`; and the capture settings read from the environment. v0.29.0 appended
  `keyUp`, `wantsTextInput`, `textInputRect` and `textComposition` to `Panel`, F1 to F12, Insert, `repeat` and six
  cursors to `Input.h`, and `dpi()` to `HostServices`.
- **params**: `ParamPort` (a host parameter as 0..1), `JuceParamPort` over a `juce::RangedAudioParameter`, and
  `GestureController`, which wraps every write in a begin/end gesture: drags, clicks, wheel bursts and batches.
- **widgets**: `RuleSlider` (a label, a value and a 1 px rule with a caret; detents; live, stepped, locked, derived
  and n/a states), `Dial`, `SegmentedSelector`, `LatchToggle`, `AttachedWord`, `ThemeCells`, `HintLine`, `FocusRing`,
  `DwellSelector`, `widgets/Scroll.h` (the wheel rule and scrollbar geometry every scrolling view shares) and
  `TextEditor`, a multi-line text editor: caret, selection, word and line moves, undo, the clipboard, find, line
  numbers, word wrap, scrolling, syntax highlighting, font presets; decorations (squiggles, match backgrounds, bracket
  boxes) and gutter marks moved with the text, indent guides, a matched bracket pair, auto-closed pairs, a minimap;
  geometry for a product's overlays (`pointOf`, `posAt`, `visibleLineRange`, `wordRangeAt`); one-step undoable edits
  for language services (`replaceRange`, `applyEdits`, `replaceText`); highlight spans kept per line, so drawing never
  runs the highlighter.
- **a11y**: the accessibility items a Panel lists, and their one-line text form for tests.
- **prefs**, **live**, **juce**: UI preferences (theme, zoom, integer keys) behind a storage backend (with JUCE a
  machine-wide file, on the desktop `PrefsFile.h`, in a browser `localStorage`, else memory); `LiveFeed`, which tells a
  live telemetry stream from a stale one; `MenuLook`, the theme applied to JUCE popup menus, drawn in the canvas's
  style (`fg.menulook` writes a picture of every kind of row in both themes).
- **gpu** (`FunkGui::gpu`): `BgfxContext` and `BgfxSink` (Metal, Direct3D 11, Vulkan); `ShaderLibrary.h`
  (`funkgui::shaders`: custom fragment shaders compiled by bgfx's shaderc, checked, linked with FunkGui's vertex
  shader, with up to four textures; `check()` on any thread); the picture and gradient programs; `gpuInfo()`. With
  JUCE also `EditorHost`: Metal on a click-through NSView on macOS, Vulkan on an X11 child window of JUCE's peer on
  Linux, Direct3D 11 on a click-through child window on Windows; the surface lifecycle with a no-GPU fallback screen,
  JUCE's input converted, the accessibility items mirrored for the screen reader, zoom steps, resizing, the services
  through JUCE, frame capture; an idle editor draws nothing (macOS and Windows); `FramePump`, one clock and one
  `bgfx::frame()` per tick for every editor in the process, each editor at its own cadence (full rate while it moves,
  12 Hz calm); Objective-C classes and window classes registered under randomised names, so two products using FunkGui
  in one host never collide; and `GpuPicture.h` (`renderGpuPicture`: a recorded frame drawn offscreen and read back as
  RGBA; macOS and Windows).
- **web** (`FunkGui::web`; Emscripten only, no JUCE): `WebHost`, `EditorHost`'s counterpart on a `<canvas>`, with
  `requestAnimationFrame` as its clock (about 60 Hz while anything moves, 12 Hz idle), the device pixel ratio, the
  browser's pointer, wheel and key events by JUCE's rules, DOM menus and the clipboard write; no file chooser, IME,
  file drops or accessibility mirror. `WebGlSink` draws a recorded frame with WebGL2 from shader text generated out of
  `shaders/*.sc` and rebuilds after a context loss. `installLocalStoragePrefs()` keeps the preferences in
  `localStorage`. Every header is plain C++ and compiles on every host.
- **desktop** (`FunkGui::desktop`; `FUNKGUI_WITH_DESKTOP`, no JUCE): `App` and `Window` (v0.29.0), `DesktopHost`
  (v0.28.0), `DesktopInput.h` (SDL's events by JUCE's rules, header-only and tested without a window), `MenuOverlay`,
  `PrefsFile.h` ([Windows](#windows)).
- **presets** (FunkPresets): a SQLite preset store shared by every plug-in instance, a preset manager with product
  hooks, and an XML preset file format. It does not depend on the GUI layers.
- **test** (`test/Harness.h`): a header-only, JUCE-free probe harness. Spec rows are judged at once and never stored;
  golden rows are compared, with tolerances, against files under a golden root. Candidates are written outside the
  golden tree, each probe writes a JSON result, and exit codes run from 0 (pass) to 4 (harness error).

## Requirements

- **Platforms:** macOS 14 or later on Apple Silicon, x86-64 Linux, and x64 Windows 10 1803 or later with clang-cl.
  The GPU layer needs Metal on macOS, Vulkan on Linux and Direct3D 11 on Windows; configure stops if
  `FUNKGUI_WITH_BGFX` is on anywhere else. On Windows the Direct3D 11 shaders are compiled by shaderc on the Windows
  host itself (HLSL through the system's `d3dcompiler_47.dll`). The preset layer's Windows code paths (Windows' own
  SQLite) are untested. The harness and golden tools also handle x86_64 and wasm32 (per-architecture golden overlays;
  `golden.py adopt` writes no wasm32 overlay).
- **Browser:** the JUCE-free core and `FunkGui::web`, compiled to wasm32 by Emscripten, need WebGL2.
- **Tools:** CMake 3.30 or later, Ninja, Python 3 and git; Xcode or its command-line tools (Apple clang, C++20) on
  macOS, Clang on Linux (the default there unless `CC`/`CXX` say otherwise), clang-cl on Windows. Upstream Clang
  rejects a constructor template in JUCE 8.0.4's `juce_AudioPluginInstance.h`; where it does,
  `cmake/FunkGuiPlatform.cmake` adds `-fdelayed-template-parsing`, and a consumer does the same in its own scope. The
  `web` preset also needs Emscripten (`em-config` on `PATH`, or a `CMAKE_TOOLCHAIN_FILE`) and node, which runs its
  tests; FunkGui pins no Emscripten version (FCompressor pins 6.0.3). The browser pages need Google Chrome or
  Chromium, and node 22 or later for `tools/web/check-page.mjs`. Regenerating the layout oracle's data needs node and
  Chromium (`tools/ui/layout-oracle.cjs`).
- **Dependencies:** JUCE 8.0.4 for a plug-in (another version is a configure error unless
  `FUNKGUI_ALLOW_OTHER_JUCE=ON`); bgfx.cmake `v1.153.9385-561` (bgfx API 153 is checked); SQLite 3 for the presets
  (the macOS SDK's). On Linux with JUCE also GLib (the preset keys' Unicode fold) and the development packages JUCE
  needs (ALSA, FreeType, Fontconfig, X11). A build with `FUNKGUI_WITH_JUCE=OFF` fetches no JUCE and needs none of
  these; with `FUNKGUI_WITH_BGFX=OFF` too it fetches nothing at all. `FUNKGUI_WITH_DESKTOP` adds SDL `release-3.4.20`
  ([Windows](#windows) lists what it needs on Linux). The image and SVG decoders are vendored in `third_party/`
  ([`third_party/README.md`](third_party/README.md): upstream commits and sha256s) and need nothing.

## Using FunkGui from CMake

Consume it with FetchContent at a tag. [A first application](#a-first-application) has a desktop application's
`CMakeLists.txt`. For a plug-in, make JUCE available first: FunkGui never fetches JUCE for a consumer, it compiles
against yours and checks the version.

```cmake
include(FetchContent)

FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# Options are normal variables set before FetchContent_MakeAvailable(FunkGui); these two are the defaults.
set(FUNKGUI_WITH_BGFX ON)
set(FUNKGUI_WITH_PRESETS ON)
FetchContent_Declare(FunkGui GIT_REPOSITORY https://github.com/Snipet/FunkGui.git GIT_TAG v0.29.0)
FetchContent_MakeAvailable(FunkGui)

juce_add_plugin(MyPlugin FORMATS AU VST3 Standalone PRODUCT_NAME "My Plugin")   # plus your usual arguments
target_link_libraries(MyPlugin PRIVATE FunkGui::core FunkGui::gpu FunkGui::presets)
funkgui_configure_product(MyPlugin PRODUCT MyPlugin OBJC_PREFIX MyPl ENV_PREFIX MYPL_ PREFS_FOLDER MyPlugin)
funkgui_compile_shaders(MyPlugin)   # builds the embedded Metal and SPIR-V shaders before MyPlugin
funkgui_add_font(MyPlugin)          # the licences of what FunkGui compiles in, into each bundle's Resources
```

For a browser, configure with Emscripten's toolchain (`emcmake cmake …`) and no JUCE:

```cmake
set(FUNKGUI_WITH_JUCE OFF)          # the JUCE-free core; FunkGui::gpu and FunkGui::presets are not defined
FetchContent_Declare(FunkGui GIT_REPOSITORY https://github.com/Snipet/FunkGui.git GIT_TAG v0.29.0)
FetchContent_MakeAvailable(FunkGui)

add_executable(my_ui ui.cpp)        # one module for the page: my_ui.js and my_ui.wasm
target_link_libraries(my_ui PRIVATE FunkGui::core FunkGui::web)
target_link_options(my_ui PRIVATE -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1)
funkgui_configure_product(my_ui PRODUCT MyPlugin OBJC_PREFIX MyPl ENV_PREFIX MYPL_ PREFS_FOLDER MyPlugin)
```

- **Targets.** `FunkGui::harness` (always), `FunkGui::core` (with `ui` and `media`), `FunkGui::gpu` (with
  `FUNKGUI_WITH_BGFX`), `FunkGui::presets` (with `FUNKGUI_WITH_PRESETS` and JUCE), `FunkGui::web` (under Emscripten;
  linked by name), `FunkGui::desktop` (with `FUNKGUI_WITH_DESKTOP`; linked by name) and `FunkGui` (core plus gpu).
  They are INTERFACE libraries that carry FunkGui's sources, so FunkGui compiles inside your target with your JUCE
  configuration, or with none. There is no install step and no package config.
- **Without JUCE.** `FUNKGUI_WITH_JUCE=OFF` is required under Emscripten (configure stops otherwise, unless
  `FUNKGUI_HARNESS_ONLY` is on) and also builds natively, where `FUNKGUI_WITH_BGFX` stays as given (ON by default):
  `FunkGui::gpu` then holds what names no JUCE symbol (the bgfx context, the sink, custom shaders, pictures, gradients,
  `gpuInfo()`), and a build that wants no GPU says `FUNKGUI_WITH_BGFX=OFF`. `funkgui_add_font(<target>)` bundles the
  licences there too (the bundled face's, stb's and nanosvg's, and bgfx's with bgfx): into a macOS app bundle's
  `Resources`, or `licences/` beside the executable elsewhere; only a harness-only build has nothing to credit. A web
  page carries them itself. [`tools/GalleryWeb`](tools/GalleryWeb) is a complete page.
- **Link PRIVATE.** A PUBLIC link on a `juce_add_plugin` target would compile FunkGui again into every format wrapper.
- **Product identity.** Every target that links `FunkGui::core` calls `funkgui_configure_product()`, which sets the
  product name, the Objective-C class prefix, the environment-variable prefix and the preferences folder. Without it,
  FunkGui's sources fail to compile.
- **bgfx.** In a GPU configuration FunkGui uses your `bgfx` target if one exists and otherwise fetches bgfx.cmake
  itself. The shaders are compiled with bgfx's `shaderc`, which is built from source (about 2,000 CPU-seconds) unless
  `FUNKGUI_SHADERC` names a prebuilt one ([A consumer's dependencies](#a-consumers-dependencies)). A prebuilt one should
  have a `shaderc.stamp` beside it naming the pinned bgfx.cmake commit; FunkGui warns otherwise. If you declare bgfx
  yourself, also build its shader tool (`BGFX_BUILD_TOOLS` and `BGFX_BUILD_TOOLS_SHADER` on) or set `FUNKGUI_SHADERC`.
- **Custom shaders at build time.** `funkgui_add_fragment_shader(<target> NAME <symbol> SOURCE <main.sc>)` compiles a
  fragment shader of yours (its `main()`, after FunkGui's prelude) with the build's shaderc for the platform's
  renderer into `<symbol>.bin.h` on the target's include path, for `funkgui::shaders::set()`; shaderc's errors fail
  the build ([`examples/custom_shader`](examples/custom_shader)).
- `FUNKGUI_VERSION` holds the version, for your own checks, and `funkgui::version()` the one compiled in.

| Option | Default | Effect |
| --- | --- | --- |
| `FUNKGUI_WITH_JUCE` | ON | OFF: `FunkGui::core` without JUCE; no `FunkGui::presets`, and `FunkGui::gpu` without its JUCE-bound part (`EditorHost`, GPU pictures) |
| `FUNKGUI_WITH_BGFX` | ON | `FunkGui::gpu`, the shaders and bgfx. OFF: a headless build with no GPU code |
| `FUNKGUI_WITH_DESKTOP` | OFF | `FunkGui::desktop` over SDL3 (needs `FUNKGUI_WITH_BGFX=ON` and `FUNKGUI_WITH_JUCE=OFF`) |
| `FUNKGUI_WITH_PRESETS` | ON | `FunkGui::presets` (links SQLite 3) |
| `FUNKGUI_HARNESS_ONLY` | OFF | Only `FunkGui::harness`; JUCE is not needed (DSP-only builds) |
| `FUNKGUI_BUILD_TOOLS` | ON at top level | The tool targets, such as `funkgui_framerender` (excluded from `all`) |
| `FUNKGUI_BUILD_TESTS` | ON at top level | FunkGui's own `fg.*` tests (needs the tools) |
| `FUNKGUI_BUILD_EXAMPLES` | ON at top level with `FUNKGUI_WITH_DESKTOP` | `examples/` (`funkgui_examples`, built by `funkgui_tools`); needs `FunkGui::desktop` |
| `FUNKGUI_ALLOW_OTHER_JUCE` | OFF | A JUCE version other than 8.0.4 is a warning instead of an error |
| `FUNKGUI_SHADERC` | empty | Path to a prebuilt, stamped `shaderc` |
| `FUNKGUI_TRANSIENT_VB_MIB` | 32 | bgfx's transient vertex buffer, in MiB, shared by every editor or window in the process |
| `FUNKGUI_WERROR` | ON | `-Werror` on FunkGui's own sources in its tools and tests |
| `FUNKGUI_WEB` | OFF | Top level only (the `web` preset): Emscripten's toolchain, from `em-config` if none is given |

FCompressor's [`cmake/FcmpDeps.cmake`](https://github.com/Snipet/FCompressor/blob/main/cmake/FcmpDeps.cmake) is a
complete plug-in consumer, with a version and commit check on every dependency.

### A consumer's dependencies

A consumer's configure fetches what its options need, by git, into `<build>/_deps/`: with bgfx, bgfx.cmake
`v1.153.9385-561` with its bgfx, bx and bimg submodules, and bgfx's shader compiler `shaderc` built from those sources
with its tool chain (glslang, SPIRV-Tools, tint: about 2,000 CPU-seconds); with `FUNKGUI_WITH_DESKTOP`, SDL
`release-3.4.20`. Then the build compiles bgfx, bx, bimg and SDL (a few minutes more). JUCE is never fetched for a
consumer. **`FUNKGUI_DEPS_DIR` is read only by FunkGui's own top-level build** (its tests and tools, the presets in
[Building and testing FunkGui](#building-and-testing-funkgui)): a consumer's configure ignores it, from the
environment and as a cache variable alike. To reuse sources and a `shaderc` you already have, give FetchContent's own
overrides and FunkGui's:

```sh
cmake -B build -G Ninja \
    -DFETCHCONTENT_SOURCE_DIR_BGFX=/path/to/bgfx.cmake \
    -DFETCHCONTENT_SOURCE_DIR_SDL3=/path/to/SDL \
    -DFUNKGUI_SHADERC=/path/to/shaderc
```

- **The names.** FunkGui declares its dependencies to FetchContent as `bgfx` and `SDL3`, so the overrides are
  `FETCHCONTENT_SOURCE_DIR_BGFX` and `FETCHCONTENT_SOURCE_DIR_SDL3`; FunkGui itself is `FunkGui`
  (`FETCHCONTENT_SOURCE_DIR_FUNKGUI`, a local checkout of FunkGui). A directory given this way is used as it is,
  without a fetch (bgfx.cmake's with its submodules checked out); bgfx's API version (153) is checked, and SDL's
  commit when it is a git checkout (another commit stops the configure). A consumer that declares `bgfx` or `SDL3`
  itself, or defines the `bgfx` or `SDL3::SDL3` target, keeps its own.
- **`FUNKGUI_SHADERC`** names a prebuilt `shaderc` of the pinned bgfx.cmake; with it, bgfx's tool chain is not even
  configured, which saves the 2,000 CPU-seconds. It should have a `shaderc.stamp` beside it whose first line is
  `bgfx.cmake 99752df38e40179cf998bb880fe4c16c0b3d60ca`; a consumer's configure warns when it has none or another.
  FCompressor's `Scripts/deps.sh` builds such a folder (`tools/shaderc-v1.153.9385-561/`).
- Once `_deps/` is populated, `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` keeps later configures off the network.

## Building and testing FunkGui

```sh
git clone https://github.com/Snipet/FunkGui.git
cd FunkGui
cmake --workflow --preset agent-verify        # headless (no bgfx): core, presets, tools and tests
tools/verify.sh build-agent                    # the gate: exits 0 when nothing is blocking
cmake --workflow --preset agent-gui-verify    # adds bgfx, the shaders and the GPU tests
tools/verify.sh build-agent-gui
cmake --workflow --preset nojuce-verify       # the core without JUCE, on the host compiler
tools/verify.sh build-nojuce
cmake --workflow --preset desktop-verify      # without JUCE: the core, bgfx, FunkGui::desktop and the examples
tools/verify.sh build-desktop
cmake --workflow --preset web-verify          # the core without JUCE as wasm32 (Emscripten); node runs the tests
tools/verify.sh build-web
```

The tools and tests are not part of `all`: to build a preset by hand, name them, as
`cmake --build build-desktop --target all funkgui_tools funkgui_tests` (`funkgui_tools` builds the examples too).

Configure fetches JUCE 8.0.4 (and bgfx.cmake for the GPU presets) and checks their commits against the pins. When
`~/audio/.deps` (`FUNKGUI_DEPS_DIR`) holds them, as FCompressor's `Scripts/deps.sh` leaves it, that cache is used
instead, including a prebuilt `shaderc`; the environment's `FUNKGUI_DEPS_DIR` names another such folder (a machine with
no `~/audio`, CI). That cache is FunkGui's own build's only: an application's configure never reads it ([A consumer's
dependencies](#a-consumers-dependencies)). The `nojuce` and `web` presets fetch neither: they build `FunkGuiCoreCheck`
(every core source and, under Emscripten, `FunkGui::web`'s, under `-Werror` with no JUCE on the include path) and the
tools and tests that need no JUCE, and run those tests against the same goldens. The `desktop` preset is `nojuce` with
bgfx, `FunkGui::desktop` and the examples: it fetches bgfx.cmake and SDL, and adds the `fg.desktop.*`, `fg.ui.desktop`
and `fg.examples.run.*` tests, which open real (hidden) windows on the GPU path, on Linux only when `DISPLAY` is set
(Xvfb with Mesa's lavapipe will do). It is also FunkGui's own build on Windows (clang-cl, from an "x64 Native Tools"
prompt), where the tools and tests whose sources need POSIX are left out. The `lead` preset is the Release GPU build
used for tagging.

Every test is a CTest test labelled `verify`, and `tools/verify.sh` classifies the results: blocking (spec failure,
harness error, crash, timeout, disabled test), golden drift, missing golden, and the slowest tests. A test run never
writes `test/golden/`: new or changed rows become candidates in `<build>/golden-candidates`, and
`tools/golden.py adopt` moves reviewed candidates in with a stated reason (it requires `FUNKGUI_ALLOW_BLESS=1`).
Tests labelled `live` need a window on the GPU or a browser and are not part of `verify`; run the GPU ones with
`ctest --test-dir build-agent-gui -L live` in an unlocked desktop session.

node has no WebGL and no document, so `FunkGui::web` is checked in a browser. The `web` build also makes four pages in
`build-web/test/web`: the sink's (`index.html`: WebGL2 against `SoftRaster`, gradients included, a forced context loss
and restore), the host's (`host.html`: `WebHost` against `HeadlessHost` over the gallery's sections, then its sizing,
input, services, teardown, clock and `beforeTick`) the services' (`services.html`: the DOM menu, the clipboard and the
`localStorage` preferences) and the View's (`view.html`, v0.29.0: a `ui::View` on `WebHost` read back against
`SoftRaster` at three device pixel ratios, with a gradient, a picture and Inter text, then hover, cursors, a click, the
wheel, Tab and Enter, typed text and the frame clock). `tools/web/check-page.mjs` serves a page on 127.0.0.1, opens it
in headless Chrome with a throwaway profile, and exits 0 on the page's PASS, 1 on its FAIL and 2 when it could not run.
CTest runs them as `fg.web.page`, `fg.web.host`, `fg.web.services` and `fg.web.view` (label `live`). What `WebHost` does
not do for a View, as that page asserts: resize (a resizable View keeps the size it opened at), key releases, input
methods (text comes only from key presses), and frame skipping (an idle View is still drawn 12 times a second).

```sh
tools/web/check-page.mjs build-web/test/web                 # the sink's page; --page host, services or view
ctest --test-dir build-web -L live --output-on-failure      # all four
```

None of FunkGui's pages makes a sound. Run a page that can (a consumer's, with an `AudioContext`) with
`--chrome-flag --mute-audio`; since any `--chrome-flag` replaces the runner's default GPU flag, give that too
(`--chrome-flag --use-angle=metal` on macOS, `--use-angle=swiftshader --enable-unsafe-swiftshader` elsewhere).

To look at the widgets, render a gallery section to PNGs:

```sh
B=build-agent
$B/FunkGuiGalleryProbe_artefacts/RelWithDebInfo/FunkGuiGalleryProbe --list
$B/FunkGuiGalleryProbe_artefacts/RelWithDebInfo/FunkGuiGalleryProbe fg.gallery.ruleslider \
    --dump-dir /tmp/fg --golden-root test/golden --arch arm64
$B/funkgui_framerender_artefacts/RelWithDebInfo/funkgui_framerender /tmp/fg/ruleslider.rest.dpi2.dump ruleslider.png
```

or run them live on the GPU. The gallery app takes `--section <name>`, and its Section menu switches sections:

```sh
build-agent-gui/tools/GalleryApp/FunkGuiGalleryApp_artefacts/RelWithDebInfo/FunkGuiGalleryApp.app/Contents/MacOS/FunkGuiGalleryApp --section ruleslider
```

or in a browser, from the `web` build (`?section=`, and the capture pins `theme`, `zoom`, `dt` and `scale`):

```sh
python3 -m http.server 8138 --bind 127.0.0.1 --directory build-web/tools/GalleryWeb
# then open http://127.0.0.1:8138/index.html?section=ruleslider
```

## What was run where

**v0.29.0** (2026-12-16). Everything was built and run on one Linux x86-64 cloud container (Ubuntu 24.04, Clang 18,
Xvfb with openbox, Mesa's lavapipe as the Vulkan driver, Emscripten 7.0.5 for `web`, node 22). No machine of
FunkGui's own had a GPU or a screen. **macOS and Windows are proved only by GitHub's runners in the `Desktop`
workflow.** One thing of this release was run on a person's machine: the repository's owner ran the Notes example on
a Mac and reported that its picture shook while the window was resized by a drag. The fix that followed (a frame for
every resize step, a stale Metal frame anchored instead of stretched, a steady scale: [Windows](#windows)) was
reasoned from SDL's and bgfx's sources and **has not yet been seen on a Mac**.

| Preset | Where | Commit | Result |
| --- | --- | --- | --- |
| `nojuce` | the container | `a46054b` | 109/109 |
| `desktop` | the container (hidden windows on Xvfb, lavapipe) | `897c4c0` | 137 tests, 0 blocking; 1 MISSING group: `fg.desktop.menu`'s candidates from v0.28.0 |
| `web` (wasm32 under node) | the container | `a46054b` | 109/109 |
| browser pages (headless Chromium, SwiftShader) | the container | `a46054b` | `fg.web.page`, `fg.web.host` and `fg.web.view` pass; `fg.web.services` failed once and passed three times alone (below) |
| `agent` (JUCE, no GPU) | the container | `897c4c0` | 119 of 120; the failure is `fg.presets.store` (below) |
| `agent-gui` (JUCE with bgfx) | the container | `897c4c0` | 133 of 134; the same one |
| `desktop` on `macos-15`, `windows-latest`, `ubuntu-24.04` | GitHub's `Desktop` workflow | `897c4c0` (run 50049422966) | green, every example run, the examples' package kept |

- `897c4c0` differs from `a46054b` in the desktop host, one desktop test and the changelog only, which `nojuce` and
  `web` do not compile.
- `fg.presets.store` fails ten rows that expect a read-only folder to be refused, in every JUCE preset here, and fails
  the same way on the untouched v0.28.0 tree built in this container: the container runs as root.
- `fg.web.services` (a page from v0.12.0) failed once, at its wait for the bundled face to become a `FontFace` of the
  document, in a run that shared the machine's four cores with another build and test run; run alone it passed three
  times of three. It is sensitive to load; nothing in this release touches what it checks.
- A JUCE build compiles what it compiled: with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`, every compile command of
  v0.28.0's `agent` (2,342) and `agent-gui` (3,244) is still there with the same source, object, flags and definitions
  on `897c4c0` (the version string aside); the additions are 43 new test targets (45 with bgfx) and, in each existing
  target, the 22 (24 with bgfx) new library sources.
- On the runners the workflow proves, beyond the build and the tests: the new Objective-C++ file compiles and the
  resize tests pass on Metal; gradient runs, when turned on, pass `fg.desktop.gradient_batch` on Metal and Direct3D
  11 (it requires the batched program wherever the device reports instancing and RGBA32F textures, and only notes a
  device that does not); a second window resized with only the system's events pumped draws
  each size on Direct3D 11. What a runner cannot show is a person's drag: the compositor between two presents.
- Measured on the container (a busy machine): the flexbox engine matches Chromium's `getBoundingClientRect` on 388 of
  389 generated trees; gradients on lavapipe differ from `SoftRaster` in 0.0625 % of samples by 5 or more (conic hard
  edges through pixel centres); loaded-face text by 5 at most in a channel; a `ui::View` in a hidden window in 0.0000 %
  of pixels; a View in a browser by at most 8 in a channel; kerning matches fontTools on 117 of 117 pairs.
- Hostile input: more than 37,000 truncated and bit-flipped images (valgrind clean) and a 12,000-run fuzz of the
  decoders' budgets, 220,000 structure-aware font mutations, and every `fg.ui.*` test ran clean under ASan and UBSan.
- A `ui::View` as a JUCE plug-in's editor: the Standalone ran on Xvfb and was driven with xdotool
  ([Plug-ins](#plug-ins-juce)).
- **Not run:** anything on a person's machine but the one report above; a DAW; FCompressor, HardwareReverb and
  TestingPlayground against this release. What waits for a person: [Windows](#windows) lists it (vsync with several windows, modal and always-on-top
  windows, an input method, drag and drop, icons and opacity, positions, closing the first window on Metal and
  Direct3D 11), real keyboards under `EditorHost` on macOS and Windows, and everything v0.28.0 left waiting below.

**v0.28.0** (2026-11-24), the desktop host's first release:

- **Linux x86-64**, in the container and on GitHub's `ubuntu-24.04` runner, both with Xvfb, openbox and lavapipe: the
  `desktop` preset's 70 tests pass, and the gallery's frame read back from the GPU is the gallery. An idle gallery
  window there takes about 3 % of one core (every frame is drawn on Linux, 12 a second, by the software driver).
- **macOS arm64**, on GitHub's `macos-15` runner only: the preset builds with no warning, its 70 tests pass and the
  gallery runs 120 frames on Metal. **Windows x64**, on `windows-latest` only: no warning, the 44 tests that exist
  there pass, the gallery runs on Direct3D 11. Not built on Windows: the gallery probe and six tests whose sources need
  POSIX (`fg.gallery.*`, `fg.canvas.image`, `fg.canvas.parity`, `fg.canvas.shader`, `fg.harness.self`,
  `fg.prefs.backend`, `fg.web.prefs`), nor `fg.headers` (a shell script).
- The three renderers draw the same frame: of the gallery's 144,000 pixels at scale 1, Metal's and Direct3D 11's
  differ by at most 2 in a channel, and lavapipe's from either by more than 2 in 161 pixels (6 at most).
- **A person's machine, Windows only:** the repository's owner ran the workflow's Windows artifacts on their own
  Windows 11 machine (3840 x 2160 at 150 %, Direct3D 11) and reported the gallery drawn correctly and sharp, near 0 %
  CPU at rest, the Canvas-drawn menu, the three file dialogs and the clipboard working, and a live resize by dragging
  and maximising working with nothing missing (commits `30a3feb` and `5f7c23f`).
- **Still waiting for a person:** everything on a Mac (a live resize, a Retina display, a trackpad's scrolling and
  pinch, the file dialogs), and on either system a window moved to a monitor of another scale, the cursors, an
  unbounded drag's hidden pointer and vsync's pacing.

## Repository map

```
include/funkgui/     the public API, one directory per layer (ui/ and media/ from v0.29.0)
src/                 the implementations, same layout; only src/gpu/ touches bgfx or Objective-C++
src/ui/              funkgui::ui: style, flexbox layout, elements, style sheets, View (plain C++, FunkGui::core)
src/media/           funkgui::media: the decoders over third_party/ (plain C++, FunkGui::core); src/text/Fonts.cpp and
                     TrueType.cpp: loaded faces over stb_truetype
src/juce/, nojuce/   the core's sources that need JUCE, and their JUCE-free counterparts (FUNKGUI_WITH_JUCE=OFF)
src/web/             FunkGui::web, the only library sources that include Emscripten's headers
src/desktop/         FunkGui::desktop (App, Window, DesktopHost), the only library sources that include SDL's headers
src/gpu/nojuce/      what FunkGui::gpu defines without JUCE in place of a JUCE-bound file
third_party/         vendored code, one folder each with its licence: stb (stb_image, stb_truetype), nanosvg
shaders/             the bgfx shaders: the UI program (vs_ui.sc, vs_ui_inst.sc for instances, fs_ui.sc; four primitive
                     kinds), fs_image.sc for pictures, fs_gradient.sc for gradients (v0.29.0), and vs_custom.sc,
                     varying_custom.def.sc and fs_custom_prelude.sc for a host's custom shaders; WebGL2 gets them as
                     generated GLSL ES 3.00 text
fonts/               the JetBrains Mono subset, the upstream face it was cut from, their licence, and
                     FunkGuiAtlas-macos.bin, the atlas baked on macOS for builds without JUCE; Inter/, a Latin subset of
                     Inter for the examples and tests (never embedded)
examples/            small applications, one file each, their pictures and assets (v0.29.0); Package.cmake and
                     StagePackage.cmake stage funkgui_examples_package, the downloadable folder
cmake/               FunkGuiDeps.cmake (pins and dependency checks), FunkGuiTargets.cmake (targets and functions),
                     FunkGuiPlatform.cmake, FunkGuiShaderText.cmake, FunkGuiEmbed.cmake
test/unit/, smoke/   the fg.* tests, each registered by its own first line
test/web/            the browser pages for FunkGui::web (fg.web.page, fg.web.host, fg.web.services)
test/gallery/        the widget gallery: one section per widget, run headless by the probe and live by the app
test/golden/         the blessed golden files
tools/               verify.sh, golden.py, funkgui_framerender, the gallery probe and app, FontProbe, AtlasDump,
                     AtlasBlob, PrefsCheck, capture-frame.sh, subset-font.sh, check-headers.sh
tools/GalleryWeb/    the gallery as a web page, over WebHost
tools/GalleryDesktop/  the gallery in a desktop window without JUCE, over DesktopHost
tools/web/           check-page.mjs, which runs a page in headless Chrome
tools/ui/            the flexbox oracle: layout-cases.cjs and layout-oracle.cjs (Chromium's boxes for fg.ui.layout)
tools/media/         make_fixtures.py, the decoders' test files
tools/fonts/         the font tests' fixtures and cut_inter.py, which cut fonts/Inter/
.github/workflows/   desktop.yml: the desktop preset built and tested on macOS, Windows and Linux; the gallery and the
                     examples' pictures kept
SEED.tsv             every file first copied from HardwareReverb, with its sha256
```

## Design and history

The design lives in FCompressor:
[`docs/design/02-funkgui-and-ui.md`](https://github.com/Snipet/FCompressor/blob/main/docs/design/02-funkgui-and-ui.md)
(Part 1 is FunkGui) and
[`docs/design/03-build-verify-process.md`](https://github.com/Snipet/FCompressor/blob/main/docs/design/03-build-verify-process.md)
(the harness, the golden files and the process). Code comments cite them as `02 §n` and `03 §n`. The core without
JUCE and `FunkGui::web` were made for FCompressor's browser demo, and its ADR-93
([`docs/DECISIONS.md`](https://github.com/Snipet/FCompressor/blob/main/docs/DECISIONS.md)) records why. The desktop
host (v0.28.0) and the UI layer, media and windows (v0.29.0) widened FunkGui from a plug-in toolkit into a library for
applications; [`CHANGELOG.md`](CHANGELOG.md) has each step. [`CLAUDE.md`](CLAUDE.md) holds the rules for the coding
agents that work on the library.

FunkGui began as a byte-for-byte copy of HardwareReverb's GUI code followed by mechanical renames. `SEED.tsv` lists
each seeded file, and [`docs/PROVENANCE.md`](docs/PROVENANCE.md) has the rename script and the check against the
original.

## Used by

- [FCompressor](https://github.com/Snipet/FCompressor), an all-in-one compressor plug-in (AU, VST3, Standalone). It
  is the reference consumer: each new FunkGui tag is pinned there and must pass FCompressor's full test gate, golden
  files included. Its browser demo runs the plug-in's editor on `WebHost` and `WebGlSink`, without JUCE, and is
  published from FCompressor's `main` at <https://snipet.github.io/FCompressor/>.
- HardwareReverb, a private plug-in.

![FCompressor, built with FunkGui](https://raw.githubusercontent.com/Snipet/FCompressor/main/docs/images/fcompressor.png)

## Licence

FunkGui is GPL-3.0 ([`LICENSE`](LICENSE)).

- The JetBrains Mono files in `fonts/` (the embedded subset and the upstream face) are under the SIL Open Font
  License 1.1 ([`fonts/JetBrainsMono-LICENSE.txt`](fonts/JetBrainsMono-LICENSE.txt)).
- The Inter subset in `fonts/Inter/` is under the SIL Open Font License 1.1
  ([`fonts/Inter/LICENSE.txt`](fonts/Inter/LICENSE.txt)); it is used by examples and tests and never compiled into the
  library.
- stb_image and stb_truetype (`third_party/stb/`) are MIT or public domain, at the user's choice
  ([`third_party/stb/LICENSE`](third_party/stb/LICENSE)), and nanosvg (`third_party/nanosvg/`) is under the zlib
  licence ([`third_party/nanosvg/LICENSE.txt`](third_party/nanosvg/LICENSE.txt)). All three are compiled into
  `FunkGui::core`.
- JUCE is not part of this repository. A consumer provides it; JUCE 8's open-source licence is the AGPLv3. FunkGui's
  own build fetches it for its tools and tests (not in the `nojuce`, `desktop` and `web` presets).
- bgfx, bx and bimg (BSD-2-Clause) and bgfx.cmake (CC0-1.0) are fetched at configure time, and SDL (zlib) with
  `FUNKGUI_WITH_DESKTOP`. The examples' package (`funkgui-examples-<platform>`) carries every one of these licences,
  FunkGui's own and Inter's in `licences/`. `funkgui_add_font()` copies into each plug-in bundle or application the
  licences of what FunkGui compiles into it: the bundled face's, stb's and nanosvg's in every configuration with
  `FunkGui::core`, and bgfx's, bx's, bimg's and bgfx.cmake's with bgfx. SDL's and any face an application loads are the
  application's to ship (`funkgui_add_font(<target> INTER)` ships Inter's subset with its licence, [Fonts](#fonts)).

