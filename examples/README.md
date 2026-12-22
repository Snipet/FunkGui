# FunkGui examples

Small, complete desktop applications, one subject each. Every example is one C++ file to read top to bottom and copy
from: a comment that says what it shows and which calls matter, then the `funkgui::Panel` that is the whole UI, then
a `main()` that opens it in a window with `funkgui::desktop::App`. They need the `desktop` build of FunkGui (no
JUCE; bgfx and SDL3). Sixteen of them, in the order below; two leave that shape: `app` is a whole application in
seven files, and `juce_plugin` is a JUCE plug-in, built with JUCE instead.

## Building and running

```sh
cmake --preset desktop
cmake --build build-desktop --target funkgui_examples        # or the usual: all funkgui_tools funkgui_tests
build-desktop/examples/funkgui_example_hello_window
```

The executables are in `build-desktop/examples/`, with `licences/` (the licences of what they hold) and `assets/`
(the files an example reads) beside them. Each takes the same few options, which CI uses to run them unattended:

```sh
funkgui_example_canvas --theme 1                             # 0 graphite, 1 paper; default: the preference
funkgui_example_canvas --hidden --frames 60 --shot canvas.png   # 60 frames on a pinned clock, then the last frame
                                                                # read back from the GPU as a PNG, and exit
```

`examples/common/ExampleApp.h` is that command line: `examples::App` is `funkgui::desktop::App` with `--frames`,
`--shot`, `--theme` and `--hidden` applied. In your own application write `funkgui::desktop::App app;` and
`app.open(...)` as the examples do; what the command line adds is not in it. To take the same screenshot yourself:
`AppOptions{ .vsync = false, .fixedDt = 1.0f / 60.0f }`, a window opened with `.hidden = true, .runHidden = true`,
`app.pump()` until it has drawn, then `window->writePng("shot.png", &why)` (the main README's ["Screenshots of a
window"](../README.md#screenshots-of-a-window) has the whole program). The examples' faces and pictures are copied
beside each executable by `examples/CMakeLists.txt`; an application of your own ships Inter with
`funkgui_add_font(<target> INTER)` (["Fonts"](../README.md#fonts)). To use FunkGui from your own project's CMake, see
the main README's ["A first application"](../README.md#a-first-application) and ["Using FunkGui from
CMake"](../README.md#using-funkgui-from-cmake) (what a consumer's first configure downloads, and how to avoid it), and
to test it, ["Testing an application"](../README.md#testing-an-application).

### Download a build

Every run of the `Desktop` workflow (`.github/workflows/desktop.yml`, the repository's Actions tab) keeps the examples,
built in Release, as the artifact `funkgui-examples-<platform>` (macos-arm64, windows-x64, linux-x64), for 30 days:
every executable with its `assets/`, `licences/` and a `README.txt` that says how to run them (a `.tar.gz` inside the
zip on macOS and Linux, which keeps the executable bit). `cmake --build build-desktop --target funkgui_examples_package`
stages the same folder from a build of your own, in `build-desktop/examples-package/` (`Package.cmake`).

## The examples

### hello_window

The smallest complete application, and the place to start: one resizable window with a title, a button that counts
its clicks (its hover fading in and out), a cell that switches the theme, and the window's size. Look for
`Panel::tick`/`draw`/`pointerDown`, `Canvas::rrect` and `Canvas::text`, and `App::open` / `App::run`.

![hello_window](pictures/hello_window.png)

### app

The flagship: **Notes**, a complete note-taking application in seven files (`app/README.md` walks through it), the
kind of program people build with Electron. A toolbar, a sidebar of tags that slides away, a list that stays fast with
10,000 notes, an editor with tags, an attached picture and a body of prose in Inter (`textArea`, one field that keeps a
caret and an undo history per note through its `documentKey`), dialogs, a context menu, keyboard shortcuts, search as you
type, save and open through the system's dialogs, files and pictures dropped on the window, a note opened in a second
window that edits the same model, an export on a worker thread with its progress, autosave, both themes, and a layout
that changes below 720 px. Look for the split itself: `Model.h` (plain data and observers), `Theme.h` (the style sheet
and tokens), `NotesView.cpp` (small functions returning `Element`s), `NotesCommands.cpp` (what the events do), and
`main.cpp` (`desktop::App`, windows, `App::post` from the worker, `Window::onCloseRequested`).

![app](pictures/app.png)

### canvas

A tour of `funkgui::Canvas`, the recorder every frame is drawn with: rounded rectangles (borders, a radius per corner,
soft edges), discs and rings, hairlines, segments, dotted rules and polylines, arcs and cubic curves, an animated
chart (`areaStrip`), text in several styles, aligned and cut to fit with an ellipsis, and nested clipping. Look for
`rrect4`, `arc`, `cubic`, `areaStrip`, `text::fitEllipsis`, `Canvas::ClipScope`, and the eases (`ease::toward`,
`ease::hover`) driven by `tick(dt)`.

![canvas](pictures/canvas.png)

### gradients

Every gradient and the box shadow: linear at five angles, radial (centred and off centre), conic (smooth and with hard
stops), diamond, hard stops, a translucent stop over stripes, the repeat, reflect and pad spreads, a radius per
corner, a pill, a gradient clipped to half, two that turn with time, and five cards lifted by shadows of different
offset, blur and spread (one floating). Look for `funkgui::Gradient::linear/radial/conic/diamond`, `withSpread`,
`Canvas::gradient` and `Canvas::shadow`.

![gradients](pictures/gradients.png)

### images

Pictures from files: a JPEG cropped to cover a box (with `uv`), letterboxed and stretched, rounded and at half opacity;
a PNG with transparency; an animated GIF played by `tick(dt)`; SVG icons rasterised sharp at five sizes and tinted;
a picture file dropped onto the window; and the reason, in words, for a file that is missing or corrupt. Look for
`media::Picture::fromFile`, `media::AnimatedPicture`, `media::SvgPicture::idFor`, `Canvas::image` and
`Panel::filesDropped`. The pictures are original, drawn by `images/make_assets.py`.

![images](pictures/images.png)

### windows

An application with several windows and what it asks of its system: more windows, a tool window owned by the main
one, a menu with a submenu, radio items and shortcuts, the system's open and save dialogs, the clipboard, the
pointer's cursors, every key shown as it arrives (F1 to F12 too), fullscreen and maximise, a worker thread's progress,
two timers, and a close that asks first while there are unsaved changes. Look for `HostServices::showMenu`,
`chooseFiles`, `copyText`, `Panel::cursor`, and in `main()`: `App::open` with `WindowOptions::parent`, `App::post`,
`App::every`, `App::after` and `Window::onCloseRequested`.

![windows](pictures/windows.png)

### plugin_widgets

FunkGui's plug-in widgets in a desktop window, as they live in a plug-in's editor: rule sliders (continuous and
stepped), dials, a segmented selector, a latch toggle, the theme cells, the hint line, and a code editor with syntax
highlighting, each driven by a parameter kept in memory. Look for `ParamPort`, `ValueModel` (the least a product
writes), `GestureController`, and how the Panel forwards `tick`, `draw` and input to each widget.

![plugin_widgets](pictures/plugin_widgets.png)

### custom_shader

A fragment shader of your own (`custom_shader/plasma.main.sc`), compiled at build time by the build's shaderc
(`funkgui_add_example(... SHADERS ...)` in `CMakeLists.txt`, which calls FunkGui's public
`funkgui_add_fragment_shader(<target> NAME fs_plasma SOURCE plasma.main.sc)`: what your own CMake writes), registered at start with `shaders::set`, and drawn three
times with different params, in order with the rest of the frame (text over it). Look for `Canvas::shader` and
`funkgui::shaders::set`. Without a GPU (the headless tests' pictures) a shader draw is a striped placeholder; the
picture below is the GPU's (Vulkan, Mesa's lavapipe).

![custom_shader](pictures/custom_shader.png)

### styling

The first of the `funkgui::ui` examples: a `ui::View` (a Panel whose picture is an element tree that `build()`
returns) and CSS's vocabulary as C++ calls, with no markup and no style sheet. Sixteen cards, built with loops and
small functions that return `Element`s: backgrounds (a colour and each kind of gradient), borders (uniform and per
side), corner radii, box shadows at five elevations, opacity, padding and an auto margin, text (sizes, weight, colour,
tracking, alignment, line height, wrapping, an ellipsis), widths in px and percent, overflow hidden and scrolling,
a badge placed with `absolute()` and tiles stacked by `z()`, cursors, buttons with `hover`, `active` and `focusVisible`
refinements, an `image()` with each `objectFit`, an `svg()` icon tinted by its text colour and a `canvas()` chart laid
out with the rest. Look for `div()`, `text()`, `bg(Gradient)`, `shadow`/`addShadow`, `absolute().top().right()`,
`hover(...)`, `focusable()` with `onClick`, `objectFit` and `canvas(...)`.

![styling](pictures/styling.png)

### flexbox

A flexbox playground: chips (plain clickable elements) switch a container's `flexDirection`, `flexWrap`,
`justifyContent`, `alignItems`, `gap` and its number of items, and give item 2 `grow`, a `basis`, a width with and
without `shrink0()` or `selfEnd()`; the container's and the hovered item's rectangles are read back with `bounds()`.
Below, the same engine makes an app shell (toolbar, sidebar, content, status bar), a wrapping grid of cards and a modal
centred over a scrim (`absolute().inset(0)`). Resize the window: everything reflows, and the page scrolls when it no
longer fits. Look for `flex()`, `flexWrap()`, `grow`/`basis`/`flex1()`, `spacer()`, `w(ui::pct(32))`, `maxW`,
`onMouseEnter`, and `View::update`, `bounds` and `requestFrame` for the readout.

![flexbox](pictures/flexbox.png)

### stylesheet

A settings screen that `build()` describes with class names, ids and types only, styled by a `StyleSheet` made in C++:
type, `.class`, `#id`, compound, descendant and child selectors; `:hover`, `:active`, `:focus-visible`, `:disabled`,
`:checked` (the switches), `:selected` (the output device), `:first-child` and `:nth-child(odd)` (the stripes);
specificity and source order shown by the badges, and the cascade's layers (`StyleSheet::defaults()` < `global()` <
the View's sheet < inline) by four chips. The chips at the top swap the token set (the window's theme, graphite, paper,
or a palette of our own) with `setTokens`: the colour rules are functions of the tokens, so everything restyles and no
rule is rebuilt. Look for `styleSheet().rule(...)`, `rule(selector, [](Style&, const Tokens&) {...})`, `Tokens::set`,
`StyleSheet::setTokens`, `cls`, `type`, `selected` and `checked`.

![stylesheet](pictures/stylesheet.png)

### fonts

Loadable TrueType and OpenType faces set with the Canvas, as a type specimen: Inter (the Latin subset in
`fonts/Inter/`, copied beside the executable) loaded from a file, the reasons for a missing file and a file that is not
a font, the system's UI face when one is found (none is not an error), a size ladder beside the bundled monospaced
face, the SDF weight, tracking, proportional and tabular digits in a live column, alignment, Latin-1 and Latin
Extended words, quotes, dashes, arrows and €, a fallback face (the bundled face's upstream file) for what Inter lacks,
kerning (each pair beside its letters drawn alone), the vertical metrics drawn over a large word, a paragraph wrapped
to the window and a line cut with an ellipsis, and the glyph atlas's numbers. Look for `fonts::loadFile`, `find`,
`loadSystemUi`, `setFallbacks`, `hasGlyph`, `prewarm` and `atlasStats` (all in `attach()`, never in `draw()`),
`TextStyle::font`, `text::metrics`, `text::width` (the example's `wrap()`) and `text::fitEllipsis`.

![fonts](pictures/fonts.png)

### controls

Every ready-made component of `ui/Components.h` in one realistic window, a project's settings, and the data flow they
share: **value + callback**. The View owns a plain struct of settings; each control is given the value it shows and a
callback that stores the new one, and the two monospaced lines at the bottom print the struct as it changes (Discard
and Revert are one assignment each). Four tabs: text fields (a length limit with Enter to submit, a password), a
description in a prose `textArea` that grows with its text, a build script in the `codeEditor` (highlighted in the
tokens' colours by its default palette), check boxes, radio groups over an int and over an enum; selects that open the
host's menu, sliders with their values, a progress bar, a switch that enables a section whose controls are disabled
while it is off; a list of 100,000 rows filtered by a search field, of which only the visible rows are built, with a
context menu on each row; badges, a large button and an update check with an indeterminate then a determinate bar.
Around them: icon buttons made from SVG text, tooltips, a popover anchored to Share and a confirmation dialog whose
focus is trapped until Escape or a button closes it. Everything is keyboard-operable (Tab, arrows in groups, Enter and
Space, Escape). Inter (`fonts/Inter/`, copied beside the executable) is the View's default face
(`View::setDefaultFont`); without the file it falls back to the bundled face. The tabs keep every panel mounted, so a
field keeps its caret and undo across a switch. Look for `checkbox`, `slider` with `SliderRange`,
`radioGroup<E>`, `textInput` with `TextInputOptions`, `textArea` with `autoGrow`, `codeEditor`, `tabs`, `select`, `contextMenu`, `virtualList`,
`popover`, `dialog`, `Element::tooltip` and `disabled`.

![controls](pictures/controls.png)

### markdown

A Markdown editor with a live preview, and the same preview fed by text that streams in. The left side is a `textArea`,
the right one `markdown()` of its text: headings, a table, quotes, highlighted code with a Copy button, a link that
answers in the status line, and an image that is a chart painted by a `canvas()`. A click on a task's box changes the
text on the left. "Stream it" plays the text a few characters a frame: half-written syntax is shown as what it is about
to be, and the end stays in view until the reader scrolls up. Select across the preview with a drag, then copy. Look for
`MarkdownOptions` (`streaming`, `onLink`, `onTask`, `image`, `scrollId`), `View::update` and the rule on `mdquote`.

![markdown](pictures/markdown.png)

### animation

Motion in `funkgui::ui`, all driven by `tick(dt)` (so a headless test lands every transition in an exact number of
frames): cards that lift on hover with a CSS-like `transition()` (shadow, translate, colour), transitions set by
style-sheet rules (`rule("button").transition(...)`, a slower and a delayed variant), a track whose knob turns back from
where it is when the hover is interrupted, a palette swap (`setTokens`) that cross-fades the window, each `Easing` drawn
as its curve beside a dot that moves along it, rows that slide in with `appear()` and rows collapsed with `cx.tween`
before the model drops them (there are no exit transitions), a sidebar and an accordion whose sizes are tweens, a chip
that springs back when dropped (`cx.spring`), a spinner and a chart painted by `canvas()` callbacks that read
`PaintInfo::time` (`animate()`), an indeterminate progress bar, an animated GIF, and the frame clock made visible: what
the View built, restyled and drew in the last second (`View::stats()`), falling to one frame a second when the
animations are paused and nothing moves. The picture below is the GPU's (Vulkan, Mesa's lavapipe), which draws every
frame; the CPU rasteriser of the tests draws only the last.

![animation](pictures/animation.png)

### juce_plugin

The one example that is not a desktop application: a JUCE audio plug-in (a gain with a bypass switch, Standalone and
VST3) whose editor is a `ui::View` in FunkGui's `EditorHost`, as FunkGui's own plug-ins are hosted. The slider and
the switch are elements bound to the processor's `AudioProcessorValueTreeState` parameters through
`funkgui::JuceParamPort` and `funkgui::GestureController`, so a host records one automation gesture per drag, click
or wheel burst, and `closeGestures()` ends one left open when the host closes the editor; the View follows automation
by reading the parameters in `update(dt)`, on the editor's frame clock, and calling `invalidate()` when they moved (no
timer, no listener). Look for `createEditor()`, `GainView::update`, `slider()` and `examples/juce_plugin/CMakeLists.txt`
(`juce_add_plugin`, `FunkGui::core FunkGui::gpu` PRIVATE, `funkgui_configure_product`, `funkgui_compile_shaders`,
`funkgui_add_font`, exactly as the main README's "Using FunkGui from CMake"). It needs a JUCE build with bgfx, not the
`desktop` one: `cmake --preset agent-gui -DFUNKGUI_BUILD_EXAMPLES=ON`, then build `funkgui_example_juce_plugin_All`;
the Standalone is `FunkGui Gain` in `build-agent-gui/examples/juce_plugin/funkgui_example_juce_plugin_artefacts/`
`RelWithDebInfo/Standalone/`. The picture is its window captured from the X server (Linux, Vulkan on Mesa's lavapipe).

![juce_plugin](pictures/juce_plugin.png)

## Adding an example

1. Write `examples/<name>/<name>.cpp` in the shape of the others: the comment, the Panel, then `main()` inside
   `#ifndef FUNKGUI_EXAMPLES_NO_MAIN` (the Panel must not need a window, so FunkGui's tests can run it headless).
2. Add one line to `examples/CMakeLists.txt`: `funkgui_add_example(<name>)`, with `ASSETS <folder>` for files it
   reads, `SHADERS <main.sc>` for shaders it compiles and `SOURCES <files>` for an example in several files (`app`).
3. Add it to `test/unit/examples.cpp` (an `#include` and one row of `examples()`), and its picture
   (`examples-<name>.png` in that test's sandbox) to `pictures/` and to this file.

CI runs every `funkgui_example_*` it finds (`.github/workflows/desktop.yml`), so the workflow needs no change.

## The pictures

`pictures/` holds each example's frame at rest in the graphite theme, drawn by FunkGui's CPU rasteriser (the
`fg.examples` test writes them) and reduced to 256 colours; `custom_shader`'s and `animation`'s are the GPU's. CI
keeps each example's frame as macOS, Windows and Linux draw it as the artifact `funkgui-examples-pictures-<platform>`.
