# Changelog

Every entry states its **golden impact** (`none`, `atlas`, or `geometry: <widgets>`) so consumers can plan
re-blessing (FCompressor docs/design/02-funkgui-and-ui.md §1.10). Tags are annotated `v0.MINOR.PATCH` on `main`.

## v0.29.0 — 2026-12-16 · MINOR: a UI layer for applications (elements, flexbox, style sheets, components, text fields, transitions), several windows, loadable fonts, image/GIF/SVG decoding, gradients and shadows, fifteen examples

FunkGui becomes a general-purpose native UI library for desktop applications as well as the plug-ins' toolkit: the
README is rewritten around that. Every addition is new code beside the old (new headers, new side lists, members
appended with defaults), so a plug-in's editor is what it was.

Golden impact: **none** (no golden file changed and none was added; nothing an existing Panel records, draws, dumps,
fingerprints or rasterises from finite input differs, and no shader file that existed changed: `vs_ui.sc`,
`vs_ui_inst.sc` and `fs_ui.sc` are byte-identical). Every new test uses spec rows only. In every configuration:
`fg.ui.element`, `fg.ui.events`, `fg.ui.layout`, `fg.ui.layout_robust`, `fg.ui.media`, `fg.ui.paint`, `fg.ui.style`,
`fg.ui.stylesheet`, `fg.ui.text`, `fg.ui.view`, `fg.ui.components`, `fg.ui.components.fonts`,
`fg.ui.components.sheet`, `fg.ui.transition`, `fg.ui.textarea`, `fg.ui.codeeditor`, `fg.ui.builder_copies`,
`fg.ui.fix.selector`, `fg.ui.fix.view`, `fg.ui.fixc.api`, `fg.ui.fixc.review`, `fg.ui.fixd.review`,
`fg.ui.fixtext.review`, `fg.media.decode`, `fg.media.picture`,
`fg.media.robust`, `fg.media.svg`, `fg.media.budget`, `fg.canvas.gradient`, `fg.canvas.gradient_guard`,
`fg.canvas.guard`, `fg.canvas.shadow`, `fg.canvas.textrun`, `fg.text.fonts`, `fg.text.hostile`, `fg.text.ellipsis`,
`fg.host.services.dpi`, `fg.host.services.title`, `fg.desktop.options`, `fg.consumer.fixes`, `fg.ui.motion.restyle`,
`fg.examples` and `fg.examples.resize`; with `FUNKGUI_WITH_DESKTOP` `fg.desktop.app`, `fg.desktop.consumer`,
`fg.desktop.resize`, `fg.desktop.resize.switches`,
`fg.desktop.gradient`, `fg.desktop.gradient_batch`, `fg.desktop.guard`, `fg.desktop.text`, `fg.desktop.text_stale`,
`fg.ui.desktop` and `fg.examples.run.<name>`; with JUCE and bgfx `fg.ui.editorhost` and `fg.editorhost.keys`; under
Emscripten the page `fg.web.view` (label `live`). `fg.desktop.menu`'s 40 golden rows are still candidates from v0.28.0
(`tools/verify.sh` lists them as MISSING; the test passes). `fg.shader.hash` does not pin `fs_gradient` yet: its rows
would be golden rows, the owner's to add.

**Changes for a consumer** (a plug-in on `EditorHost`):
- Nothing an existing Panel records or draws from finite input changes, and no existing function changed its
  signature. Two behaviours did: a Canvas call that would record a non-finite number (or overflows near `FLT_MAX`, or
  text at px 0) now records nothing and is counted in `PrimList::rejected`; and `EditorHost` now sends key releases
  and F1 to F12 and Insert (below), so a key's release is consumed when its press was.
- **Appended enumerators:** `Key` gained `f1`…`f12` and `insert`, `Cursor` gained `text`, `resizeNwSe`, `resizeNeSw`,
  `resizeAll`, `wait` and `progress` (the old values keep their numbers). A consumer's own `switch` over `Key` or
  `Cursor` without a `default:` now warns (`-Wswitch`), which `-Werror` makes an error.
- **Appended members with defaults:** `KeyEvent::repeat`; `TextStyle::font` (0, the bundled face, as before);
  `Panel::keyUp`, `wantsTextInput` (true, as every host behaved), `textInputRect` and `textComposition`;
  `HostServices::dpi()` (default 1; every FunkGui host implements it) and `setWindowTitle()` (default nothing;
  `EditorHost` leaves it so); `PrimList::rejected`, `gradients`, `textRuns`. A Panel or host of the consumer's own
  with a member function of one of those names should check that it means the same.
- **Picture ids:** `media::Picture` and its kin take registry ids from `0x80000000` up; a product's own
  `images::set()` ids must stay below.
- **More code in every target that links `FunkGui::core`:** the new library sources join each target: `src/ui/*`,
  `src/media/*`, `src/text/Fonts.cpp` and `TrueType.cpp`, `src/canvas/CanvasPaint.cpp` and `CanvasText.cpp`, and with
  bgfx `src/gpu/GradientGpu.cpp` and `TextGpu.cpp`. They compile the vendored stb_image,
  stb_truetype and nanosvg with internal linkage only (a target with its own copy of any of them does not collide).
- **Licences:** stb_image and stb_truetype are MIT or public domain, nanosvg zlib (`third_party/README.md`).
  `funkgui_add_font()` now bundles `stb-LICENSE.txt` and `nanosvg-LICENSE.txt` with the others, and works without
  bgfx too (before, it did nothing there); only a harness-only build has nothing to bundle.

What is new:
- **`funkgui::ui`** (`ui/Ui.h`; core, plain C++): `Length` and colour helpers (`rgb`, `rgba`, `hsl`, …); `Style`
  (layout, visual and text groups, a set mask, `refine`, `inheritFrom`, `changes`, `lerp`) and `Styled<D>`, the fluent
  GPUI/Tailwind-style setters, each an `&`/`&&` pair so chains move; `LayoutTree`, CSS Flexible Box Level 1 in
  border-box with Chromium as its oracle (not implemented: baseline alignment, `order`, `visibility: collapse`,
  right-to-left and writing modes, `safe`/`unsafe`, min/max through aspect-ratio); `Element` (`div`, `text`, `image`,
  `svg`, `canvas`, `spacer`; block-like by default, a row with `flex()`), ids, keys, classes and type names, state
  refinements, bubbling events with `stopPropagation`/`preventDefault`, pointer capture and drags, focus traversal and
  `:focus-visible`, text input and input-method composition, `onScroll`, `onTick`, `a11yValueFn`, accessibility items;
  `WhiteSpace::pre`; `StyleSheet` (selectors over type, `#id`, `.class`, pseudo-classes, `:nth-child()`, descendant
  and child combinators, lists; specificity and order; the layers built-in < `defaults()` < `global()` < the View's <
  inline < refinements; tokens for theming; `group(name)`; no CSS text parser); and `View`, a `Panel` that builds only
  when something changed, says `needsDraw()` false when idle, retains state by id or key (`cx.state<T>`), scrolls
  with overlay scrollbars, stacks as CSS's simple stacking, multiplies opacity down the subtree (no offscreen group),
  clips rectangles (eight deep), culls what is outside the clip, wraps, aligns and ellipsises text, nests elements at
  most `ui::kMaxDepth` (128) deep, and puts elements on an overlay layer (`cx.overlay`: anchored placement, light
  dismiss, focus trap, overlays inside overlays). `ViewOptions` takes designated initialisers or a fluent form
  (`size`, `minSize`, `fixed`, `grid`, `defaultFont`); `View::onLayout()`, `setDefaultFont()`, `tokens()`. A View runs
  under `HeadlessHost`, `DesktopHost` and `App`, `WebHost` and `EditorHost`.
- **Components** (`ui/Components.h`), controlled (a value and a callback): `label`, `button` (with an icon),
  `iconButton`, `checkbox`, `toggle`, `radio`, `radioGroup` (an int or an enum), `slider` (whole wheel notches:
  `MouseWheelEvent::notches`), `progress`, `progressIndeterminate`, `textInput` (UTF-8, selection, clipboard, undo,
  composition, password), `select`, `contextMenu`, `tabs` (one panel, or every panel kept mounted), `separator`,
  `badge`, `virtualList` (exact to 10^7 rows and beyond), `Element::tooltip`, `popover`, `modal` and `dialog`; styled
  by rules in `StyleSheet::defaults()` on their types and part classes, coloured by tokens derived from the theme
  (`ui::componentTokens`).
- **Text fields:** `textArea` (`ui/TextArea.h`), the multi-line prose field: any loaded face, UTF-8 caret stops over
  combining marks, `pre-wrap` soft wrapping, visual-line navigation, mouse selection with auto-scroll, clipboard,
  undo and redo as deltas within a byte bound, inline composition, `maxLength`, placeholder, read-only, rows or
  auto-grow, state per `documentKey`. `codeEditor` (`ui/CodeEditor.h`), the `TextEditor` widget in a View:
  highlighting with a palette from the tokens (`codeEditorPalette`), line numbers, find, a minimap; ASCII only.
- **Transitions** (`ui/Transition.h`): `transition(seconds, easing, delay)` on an element, a refinement or a rule
  animates paint properties (colours, gradients, radii, opacity, shadows, outline, text colour, `translate`); layout
  properties switch at once; `appear()` enter transitions (no exit transitions); `animate()` for `canvas()`;
  `cx.tween`, `cx.spring` (the exact solution), `cx.time()`; CSS's easing curves. All driven by `tick(dt)`.
- **Loadable fonts** (`text/Fonts.h`, `TextStyle::font`, `text::metrics`, `text::positions`): TrueType, OpenType (CFF)
  and collections through vendored stb_truetype 1.28; proportional advances, the face's kerning, any codepoint its
  `cmap` maps, fallback faces, `loadSystemUi()`, `prewarm()`, `generation()`; a dynamic SDF atlas beside the bundled
  one; loaded-face text recorded as text runs (`PrimList::textRuns`, dump lines `text` and `tg`) and drawn with the
  existing UI program and the dynamic atlas (200 labels over 200 boxes: 2 draw calls); hosts record again after an
  atlas rebuild. In `ui`, `font(id)`, the `font` token and `ViewOptions::font` set the face, and a loaded face's
  `textSize` is its em. Not there: shaping, bidirectional text, colour glyphs, CFF2. `fonts/Inter/`: a 54 kB Latin
  subset of Inter 4.0 (OFL 1.1) for the examples and tests, never embedded.
- **`funkgui::media`** (`media/Media.h`; core): PNG, JPEG (baseline, progressive), GIF (animated, composited), BMP and
  PNM through vendored stb_image, SVG through vendored nanosvg (rasterised at the size drawn); `Picture`,
  `AnimatedPicture` (every frame registered up front; delays of 10 ms or less play as 100 ms), `SvgDocument`,
  `SvgPicture::idFor` (a quarter-octave ladder of raster sizes; up to eight size and tint variants). No WebP.
- **Gradients and shadows** (`canvas/Gradient.h`, `Canvas::gradient`, `Canvas::shadow`): linear, radial, conic and
  diamond gradients, pad/repeat/reflect, up to eight stops with CSS's fix-up, premultiplied mixing in gamma space; a
  side list (`PrimList::gradients`, a `gradient` dump line, fingerprinted), drawn by `SoftRaster`, `BgfxSink` (a new
  `fs_gradient.sc`) and `WebGlSink`. CSS's outer box-shadow as one soft rrect (sigma = blur / 2; within 0.1 of a
  Gaussian's alpha at a rounded corner); no inset shadows.
- **Gradient runs (opt-in)**: `BgfxSink` and `WebGlSink` can draw consecutive `Canvas::gradient` draws with nothing
  between them as one instanced call per 256 (`vs_gradient_batch.sc` / `fs_gradient_batch.sc`: one 80-byte instance
  each and a row of 21 RGBA32F texels in a table made per submit; 60 in a row are 1 call, 600 are 3). Order is never
  changed. It is off by default, one call per gradient exactly as before: batching saves draw calls but costs a table
  read per pixel, and on the software renderers measured (lavapipe, SwiftShader) that cost won once gradients covered
  real area; no real GPU has been measured. Turn it on with `setGradientBatching(automatic | always)` on either sink,
  or `FUNKGUI_GRADIENT_BATCH=1|auto|always`. `automatic` batches runs of at least 4 natively and 8 on WebGL, where the
  device has instancing and a sampled RGBA32F texture; a frame whose records do not fit the instance buffer draws one
  call each. `lastGradientCalls()` reports the calls. Against one call each on the same device, 0 channels differ in
  headless Chromium and 24 of 7.68 million differ by 1 on lavapipe (a quad crossing the frame's top edge).
  `fs_gradient.sc` and the UI shaders are byte-identical; the new shaders have no golden rows. `ShaderLibrary` now
  reserves the `u_grad*` uniform names (a custom sampler of that name broke its texture binding).
- **`desktop::App` and `Window`** (`desktop/App.h`): any number of windows on one bgfx (closing the first promotes the
  next); `post()` from any thread; `after`/`every` timers; `quit`; `keepRunning`; close vetoes; title, size,
  position, minimise, maximise, restore, fullscreen, always on top, show, hide, raise, capture; `WindowOptions` (size
  limits, position or display, borderless, always on top, fullscreen, maximised, hidden, `runHidden`, opacity, icon,
  parent, modal, zoom), every member with an initialiser (also `AppOptions` and `DesktopHost::Options`);
  `App::basePath()`, `App::preferencesPath()`. File drops, text input and input methods, `keyUp`, key repeat, F1 to
  F12 and Insert, six more cursors. `DesktopHost` keeps its API and shares App's implementation; several may be open
  at once. `funkgui_gallery_desktop --windows N`.
- **Hosts:** `HostServices::dpi()` (the next frame's device px per logical px) and `setWindowTitle()`; `EditorHost`
  calls `Panel::keyUp` (one release per key it handed the Panel, in press order) and delivers F1 to F12 and Insert.
- **`funkgui_add_fragment_shader(<target> NAME <symbol> SOURCE <main.sc>)`**: a consumer's custom fragment shader
  compiled at build time by the build's shaderc into `<symbol>.bin.h`.
- **`examples/`**: fifteen programs: `hello_window`, `app` (Notes, a complete application in seven files), `canvas`,
  `gradients`, `images`, `windows`, `plugin_widgets`, `custom_shader`, `styling`, `flexbox`, `stylesheet`, `fonts`,
  `controls`, `animation`, and `juce_plugin` (a JUCE plug-in whose editor is a `ui::View`; built in a JUCE build with
  bgfx and `FUNKGUI_BUILD_EXAMPLES=ON`), with `examples/common/ExampleApp.h` (`--frames`, `--shot`, `--theme`,
  `--hidden`, `--size`), `funkgui_add_example()` (`ASSETS`, `SHADERS`, `SOURCES`), the umbrella target
  `funkgui_examples` (built by `funkgui_tools`), the option `FUNKGUI_BUILD_EXAMPLES` (ON at top level with
  `FUNKGUI_WITH_DESKTOP`), pictures in `examples/pictures/`, and `funkgui_examples_package` (`examples/Package.cmake`,
  `StagePackage.cmake`): every desktop example with its assets, every licence and a `README.txt` in one folder.
- **CI:** the `Desktop` workflow runs every example on the three platforms and keeps `funkgui-examples-<platform>`
  (the package) and `funkgui-examples-pictures-<platform>`; a branch's compiler cache follows its pushes (saved after
  20 misses or more), a `caches` job keeps each platform's newest per branch, `main` is built every five days so
  caches do not age out, and the desktop tests' step builds every `fg_desktop_*` target by name.
- **`third_party/`**: stb_image 2.34, stb_truetype 1.28 and nanosvg at pinned upstream commits, each with its licence
  and sha256 (`third_party/README.md`).
- **Tools:** `tools/ui/layout-oracle.cjs` and `layout-cases.cjs` (Chromium's boxes for `fg.ui.layout`),
  `tools/media/make_fixtures.py`, `tools/fonts/` (the font tests' fixtures, `cut_inter.py`, `measure_budgets.py`).

Fixes and hardening, by area (each found by this release's reviews before it shipped):
- **Recorder:** non-finite input is refused whole and counted (`PrimList::rejected`, a `rejected N` dump line when
  not 0); `pushClip` of a non-finite rectangle pushes an empty clip; the gradient dump parser refuses what
  `Canvas::gradient` never records. `BgfxSink` counts what it could not draw (`lastSkipped`, `totalSkipped`), and
  `WebGlSink` starts without the gradient program when it fails to compile (`gradientError`, `gradientsNotDrawn`).
- **Layout and builder:** any number in, a finite box out (non-finite and huge values clamped to `ui::kMaxLayoutPx`,
  the freeze loop bounded); element destruction and copy no longer recurse; the element pool is bounded.
- **View:** every user callback runs under the dispatch guard (no re-entrant refresh); `cx.state<T>` lives until the
  first build that neither shows its element nor asks for it; `draw()` reads no user-owned picture; a throwing
  `build()` no longer wedges the View; commands for an element the next build creates wait for it; `rule()` inside
  `build()` is refused and counted; hover is hit-tested again after a rebuild or a scroll; focus outlines paint
  outside ancestor clips; `disabled` is inherited. A hover change at 10,000 rows: 21–23 ms → 0.34–0.56 ms; `draw()`
  3.7–4.1 ms → 0.28–0.34 ms (a busy machine, g++ -O2).
- **Fonts:** budgets measured on 202 system fonts (kerning subtables, CFF charstring steps, TrueType points,
  components and edges) and every allocation sized from a file bounded first, so no face can abort the process, hang a
  load or stall other threads (the locking rule in `Fonts.h`: nothing that depends on a face's bytes alone runs under
  the registry's mutex); a full atlas settles instead of rebuilding every frame; caches bounded; `fitEllipsis` is one
  forward pass (20,000 characters: 667 ms → 0.2 ms with the bundled face).
- **Media:** a GIF's work is planned before decoding (`planAnimation`, `kMaxAnimationWork`), an SVG's cost estimated at
  parse (`kMaxSvgWork`), decoding allocates at most `kMaxDecodeBytes` (512 MB); the SVG sanitiser no longer reads
  uninitialised memory.
- **Desktop host:** a Panel may close its own window, another or the App from any callback; the event watch reads no
  main-thread state on other threads; a pinned clock never waits; `~App` calls nothing of a borrowed Panel and
  `run()` closes every window first; a resize the host asks for is waited for (`SDL_SyncWindow`), which ends
  `fg.desktop.host`'s occasional `zoom.more_pixels` failure on X11 (450 of 450 runs under load).
- **Components:** springs use the exact solution; nested overlays are placed in dependency order and light dismiss
  counts a press in a child as inside its parents; `textInput` paints only what is in view and caps its undo;
  `radioGroup`, `tabs` and `select` clamp an out-of-range index; a waiting transition no longer asks for full rate;
  the code editor's caret blinks through `onTick`, not in `draw()`.
- **Text fields** (an independent review's ten findings, `fg.ui.fixtext.review`): `textArea`: a held double or triple
  press no longer keeps stale word bounds when the text changes (a heap overflow, and bytes deleted that were never
  selected), every stored offset is checked again when the text changes by any route, a double press never splits a
  combining mark, the wrap cache follows `fonts::generation()`, a long line without wrapping keeps its caret stops and
  paints only its visible part, and a value adopted from the application re-wraps only the paragraphs that changed (one
  character at 1 MB: 9.6 ms → 2.1 ms). `textInput`: one filter for typed, pasted, composed and application text (line
  breaks and tabs become a space, other control characters are dropped, invalid UTF-8 becomes U+FFFD; no read before
  the pen positions on a leading NUL), and undo gets past an `onChange` that filters. `codeEditor`: the editor's box
  is the content box everywhere (no layout per frame with a border or padding, the IME rectangle in the right place),
  and `draw()` changes no state. Read-only `textArea` and `codeEditor` say so to accessibility
  (`Element::a11yReadOnly`). The fields' fuzzers, unrestricted, under ASan and UBSan: 9.7 million operations, 0 errors.
- **View** (a second review's nine findings, `fg.ui.fixd.review`): no element callback runs on a tree the application
  invalidated from outside (a heap use-after-free in `onTick` and `a11yValueFn`): tick, input, commands and
  accessibility actions rebuild first, accessibility answers its last values meanwhile, and `draw()` leaves `canvas()`
  callbacks out. One `SvgPicture` in several Views keeps every View's rasters (`SvgPicture::pinVariant`), and a colour
  transition no longer rasterises a variant per frame: the icon takes the transition's end colour. Overlays follow an
  anchor that a restyle translated; hover is hit-tested again after a layout, a geometry restyle or a sheet edit. A
  View lays out again when `fonts::generation()` moves. `focus()` or `blur()` from a focus or blur handler runs after
  the change in progress (at most 8 rounds). Re-registering a style group reuses its slots (8,000 times: 4.25 s →
  0.09 s; a `Rule&` of a removed rule may now name the next rule added). A scroll container narrower than its
  scrollbar keeps it. New: `View::contentBounds(id)`. Incremental restyle against a full one, and culling against
  none, over 1,500 random sequences: 0 mismatches.
- **For a first application** (what a first-time user found building a task tracker from the documentation alone;
  `fg.consumer.fixes`, `fg.desktop.consumer`): `HeadlessHost::keys()`'s grammar is documented, a key it cannot send
  is counted in `log.keysIgnored` instead of vanishing, and `HeadlessHost::type(utf8)` types text; `Window::writePng()`
  writes a screenshot in one call; `funkgui_add_font(<target> INTER FONTS <files>)` also ships Inter's subset or the
  application's own faces beside the executable (without the arguments it does what it did). A restyle while an
  element appears (a `:hover`) no longer ends its `appear()` at once, and a `virtualList` row no longer replays its
  `appear()` each time it scrolls into view (the list's first rows and rows added at the end still play it). The
  README gains "Testing an application", "Screenshots of a window" and "A consumer's dependencies" (a consumer's
  configure does not read `FUNKGUI_DEPS_DIR`; `FETCHCONTENT_SOURCE_DIR_BGFX`, `_SDL3` and `FUNKGUI_SHADERC` avoid the
  clones and the 2,000 CPU-second `shaderc` build), and warnings where the user was surprised: a component's click
  bubbles, the components follow the `accent` token, `tabs()` with an empty panel is the segmented control.
- **A live resize on the desktop** (reported on a Retina Mac with the Notes example: the GUI shook while a window edge
  was dragged; found from the sources, not reproduced): the frame drawn from inside the system's resize loop is never
  skipped for a size the window has not drawn (the 4 ms spacing could swallow a step right after SDL's 60 Hz expose,
  leaving the old frame up to 16 ms); on macOS the window's `CAMetalLayer` anchors a frame of another size at the
  window's top-left instead of stretching it (Core Animation's default; Metal presents outside AppKit's transaction,
  so between a step and its frame the old picture was scaled, nearest-neighbour, each step); a resizable window draws
  at exactly its display scale times its zoom (at a fractional scale the ratio of drawable to logical size changed
  each step, rescaling the whole picture). Each is on by default and switchable for a diagnosis
  (`RESIZE_EVERY_STEP=0`, `RESIZE_GRAVITY=resize|top|bottom`, `RESIZE_FIXED_SCALE=0` with the product's
  `ENV_PREFIX`), `RESIZE_TRACE=1` prints every resize event and frame, `Diagnostics::resizeFrames` and
  `resizeSkipped` count them, and the examples take `--resize-sweep <folder>`. `src/gpu/MetalLayerSetup.mm` compiles
  only into `FunkGui::desktop` on Apple's platforms. `fg.desktop.resize` resizes a window through the event watch and
  checks every frame's size and corner landmarks; `fg.examples.resize` sweeps the Notes and flexbox layouts one px at
  a time (no lag, no flicker, no history).
- **After an independent review of the live resize and the transitions**: on Windows a secondary window resized
  inside the system's modal size loop showed nothing new until the drag ended (its framebuffer is made two bgfx frames
  after the old one goes, and no frame ran while it could not submit): the event watch now runs the frames bgfx owes
  and draws into the new framebuffer at once, and the loop does not sleep while they are owed (`fg.desktop.resize`
  drives that path on Linux through a test switch, `Diagnostics::pendingFrames`); an element that had a transition
  and loses it, or keeps it under a time scale of 0, stops at once again (`fg.ui.motion.restyle`); a Panel its limits
  clamp takes the pointer at the scale it is drawn at; on macOS the Metal layer's background is the theme's ground
  (the strip a smaller stale frame leaves uncovered); `RESIZE_TRACE` gives each frame's `bgfx::frame()` time and the
  size events queued behind it, and `RESIZE_COALESCE=1` (off by default) draws only the latest of those
  (`Diagnostics::resizeCoalesced`, `fg.desktop.resize.switches`; `RESIZE_QUEUED_MS` sets how soon after a frame an
  event counts as queued, 1 ms by default).

**Verified** (README, "What was run where", keeps the table up to date). On one Linux x86-64 cloud container (Ubuntu
24.04, Clang 18, Xvfb with openbox and Mesa's lavapipe, Emscripten 7.0.5, node 22): `nojuce` 109/109 and `web`
109/109 as wasm32 on `a46054b`; `desktop` 137 tests, 0 blocking, on `897c4c0` (the one MISSING group is
`fg.desktop.menu`'s; that commit differs from `a46054b` in the desktop host and one desktop test only); the four
browser pages in headless Chromium (SwiftShader), of which `fg.web.services` failed once on a busy machine and passed
three times alone; `agent` 119 of 120 and `agent-gui` 133 of 134 on `897c4c0`. The one JUCE failure,
`fg.presets.store` (ten rows that expect a read-only folder to be refused), fails the same way on the untouched
v0.28.0 tree in this container: it runs as root. A JUCE build compiles what it compiled (every compile command of
v0.28.0's `agent`, 2,342, and `agent-gui`, 3,244, unchanged on `897c4c0`; the additions are the new tests and the
new library sources above). **macOS and Windows are proved only by GitHub's `Desktop` workflow** (run 50049422966 on
`897c4c0`: green on `macos-15`, `windows-latest` and `ubuntu-24.04`, every example run, the package kept). **On a
person's machine:** the owner ran the Notes example on a Mac and reported the picture shaking during a live resize;
the fix above has not yet been seen on a Mac. **Not run:** anything else on a person's machine; a DAW; FCompressor,
HardwareReverb and TestingPlayground against this release.

Not in this release, each listed in the README: per-pixel window transparency, fullscreen and maximise for a
fixed-size Panel, popup windows that leave their window, the system menu bar, accessibility on the desktop, native
Wayland, input methods under `EditorHost`, text shaping, exit transitions, inset shadows, group opacity, rounded clips,
CSS text, WebP.

## v0.28.0 — 2026-11-24 · MINOR: FunkGui on the desktop without JUCE (SDL3)

Golden impact: **none** (no golden file changed; nothing an existing Panel records, draws, dumps or hashes differs,
and with JUCE on every target compiles what it compiled: see "Proved" below). New tests: `fg.desktop.input`,
`fg.desktop.files` and `fg.desktop.png` (every configuration), and with `FUNKGUI_WITH_DESKTOP` `fg.desktop.host`,
`fg.desktop.menu` and `fg.desktop.prefs`. `fg.desktop.menu` adds 40 golden rows (`frame.theme<0|1>.dpi<1|2>.*`: the
fingerprints of a frame with a menu, a submenu and every kind of row), which are **candidates until the lead adopts
them** (`tools/verify.sh` lists them as MISSING; the test passes).

**Verified** (README, "Desktop", says the same at more length):
- **Linux x86-64** (an Ubuntu 24.04 container, Clang 18; Xvfb with openbox and Mesa's lavapipe for the window):
  `desktop` 70/70 and `nojuce` 66/66, no warnings, `tools/verify.sh` with nothing blocking and nothing drifting
  (missing: the 40 new rows above, in `desktop`); `web` 66/66 as wasm32 under node (Emscripten 7.0.1), no warnings
  (its browser pages were not run). With JUCE: `agent` and `agent-gui` were configured at v0.27.0 and at this release
  and their compile commands compared (below), and the three new tests that exist there built and passed in `agent`;
  neither preset was built whole or run.
- **GitHub's runners** (the new `Desktop` workflow, on the `desktop` preset): `ubuntu-24.04` 70/70 and the gallery's
  frame read back from Vulkan (lavapipe on Xvfb); `macos-15` (arm64) 70/70 with no warning and the gallery's frame
  read back from Metal (a virtual machine's Apple GPU); `windows-latest` (clang-cl, warnings as errors) with no
  warning, 44/44 (the six `fg.desktop.*` and the 38 others that exist there) and the gallery's frame read back from
  Direct3D 11's software adapter. Seven sources that need POSIX (`open_memstream`, `<unistd.h>`) are not built on
  Windows: the gallery probe, so no `fg.gallery.*` there, and `fg.canvas.image`, `fg.canvas.parity`,
  `fg.canvas.shader`, `fg.harness.self`, `fg.prefs.backend` and `fg.web.prefs`; nor is `fg.headers` (a shell script).
  The three renderers' frames of the gallery agree: Metal's and Direct3D 11's within 2 a channel, Vulkan's within 6.
- **A person's machine, Windows:** the repository's owner ran the workflow's Windows artifacts on their own Windows
  11 machine (3840 x 2160 at 150 % scale, Direct3D 11) and reported: the gallery's primitives section drawn
  correctly and sharp, near 0 % CPU at rest, `fg.desktop: ok renderer=Direct3D 11 frames=825` on closing (commit
  `30a3feb`, before the menus and file dialogs); in the `services` section the Canvas-drawn menu, the three file
  dialogs and the clipboard all working; and with `--resize` (commit `5f7c23f`) a live resize by dragging and
  maximising both working, with nothing missing when maximised and no lag, stretch or flash reported.
- **Not run:** macOS on a person's machine (nothing on a real display there: a live resize, Retina, a trackpad's pinch
  and scrolling, the file dialogs); a second monitor of another scale on either system; a JUCE preset built whole;
  FCompressor, HardwareReverb and TestingPlayground against this release.
- **Proved, not assumed: a JUCE build is what it was.** With `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`, the `agent` preset
  has 2,296 compile commands at v0.27.0 and the `agent-gui` preset 3,198; at this release every one of them is there
  with the same source, object, flags and definitions (the version string aside), and the only additions are the 46
  commands of the three new tests' targets (`fg_desktop_png`, `fg_desktop_input`, `fg_desktop_files`).

**One change for a consumer:** a native build with `FUNKGUI_WITH_JUCE=OFF` used to have bgfx turned off for it. It now
keeps `FUNKGUI_WITH_BGFX` as given, which is ON by default: such a build that wants no GPU sets
`FUNKGUI_WITH_BGFX=OFF` (FunkGui's `nojuce` preset now does). Emscripten builds are unchanged (bgfx is still turned
off there), and so is every build with JUCE.

- **`FunkGui::gpu` without JUCE.** `FUNKGUI_WITH_BGFX=ON` with `FUNKGUI_WITH_JUCE=OFF` is a valid combination on
  macOS, Linux and Windows. `FunkGuiGpu` then holds the files that name no JUCE symbol: `BgfxContext`, `BgfxSink`,
  `ShaderLibrary`, the image program, `gpuInfo()` and, on Apple's platforms, the Metal shader check, with the shaders.
  `EditorHost`, `FramePump`, the render views, the cursors, the display link, `A11yBridge` and `GpuPicture.cpp` join
  only with JUCE; without it `renderGpuPicture()` answers `unsupported` and `gpuPicturesSupported()` false
  (`src/gpu/nojuce/`). A JUCE-free host supplies the three functions of `gpu/NativeSurface.h` that `BgfxContext`
  calls (`nativeDisplay`, `retainRenderView`, `releaseRenderView`); `FunkGui::desktop` does.
- **`FUNKGUI_WITH_DESKTOP`** (OFF by default; needs `FUNKGUI_WITH_BGFX=ON` and, in this release,
  `FUNKGUI_WITH_JUCE=OFF`) and **SDL3**, pinned in `cmake/FunkGuiDeps.cmake` at `release-3.4.20` (commit
  `f00dc919`, asserted), fetched by git, built static with the video, events, joystick, gamepad, haptic, audio and
  dialog subsystems; skipped when the consumer already defined `SDL3::SDL3`. On Linux only SDL's X11 video driver is
  built and asked for (README, "Desktop", lists the packages).
- **`FunkGui::desktop`: `DesktopHost`** (`desktop/DesktopHost.h`), the host of a Panel in an SDL3 window on bgfx:
  Metal through the layer of SDL's Metal view on macOS (no Objective-C in FunkGui's desktop sources), Direct3D 11 on
  the window's `HWND`, Vulkan on the X11 window. `open()`, `run()`, `pump()`, `requestFrame()` (any thread),
  `close()`, `window()`, `capture()` (the last frame drawn again offscreen by the GPU and read back as RGBA, on
  Vulkan too) and `diagnostics()`. The frame is `EditorHost`'s, unchanged frames left undrawn included; the loop paces
  full-rate frames by the swap chain's vsync and idles at 12 Hz asleep in SDL's event wait, with `Panel::idle` at
  10 Hz; frames are drawn from SDL's event watch during a live resize. The window is sized for the display's content
  scale and the UI zoom; a resizable Panel gets a resizable window.
- **Input** (`desktop/DesktopInput.h`, header-only, no SDL header): SDL's modifiers, buttons, key codes, typed text,
  wheel and pinch as the Panel's structs, by JUCE's rules as `web/WebInput.h` has them; the middle button is a press
  (as under `EditorHost`); a chord of the command key makes `Key::character`, typed text comes from
  `SDL_EVENT_TEXT_INPUT`.
- **Services:** menus drawn by the Canvas in the same window (`desktop/MenuOverlay.h`, in `MenuLook`'s metrics and
  palette: rows, separators, headers, ticks and radio dots, shortcuts, disabled rows, submenus, the keys, type-ahead,
  a press outside dismisses, kept inside the window, scrolling when taller); file choosers through SDL's dialogs, the
  callback on the main thread; the clipboard's text read and written; the cursor on SDL's system cursors;
  `setUnboundedDrag` through relative mouse mode; the UI zoom; `announce()` and `a11yFocus()` do nothing.
- **Preferences in a text file** (`desktop/PrefsFile.h`): a `UiPreferences` backend over `preferences.txt`, which the
  first `open()` installs under SDL's preferences folder for `PREFS_FOLDER`, or in `<ENV_PREFIX>PREFS_DIR`.
- **A PNG writer without JUCE** (`src/nojuce/WritePng.cpp`): 8-bit RGBA, the pixels in stored deflate blocks, with
  CRC-32 and Adler-32 of its own and no new dependency. `funkgui::writePng` and `HeadlessHost::writePng` returned
  false in every build without JUCE before; they now write the file (as large as the pixels).
- **`funkgui_gallery_desktop`** (`tools/GalleryDesktop`): the gallery in a `DesktopHost`'s window; `--section`,
  `--theme`, `--frames N`, `--shot file.png`, `--info`, `--list`; F1 and F2 change the section, F3 the theme. A
  section's window is fixed-size, as its Panel is; `--resize` shows a resizable Panel that draws its own bounds, for
  looking at a live resize.
- **The `desktop` preset** and `desktop-verify` workflow preset; `links=desktop` for a test that links
  `FunkGui::desktop`.
- **CI:** `.github/workflows/desktop.yml` builds and tests the `desktop` preset on macOS (arm64), Windows (x64,
  clang-cl) and Linux (x86-64), on Linux on Xvfb with Mesa's software Vulkan, and keeps each platform's gallery as an
  artifact (`funkgui-gallery-desktop-<platform>`), with caches for the fetched sources, bgfx's shader compiler and
  the compilers' objects. It is FunkGui's first workflow.
- **FunkGui's own build on Windows** (the `desktop` preset there; it was built on Windows only inside a consumer
  before): clang-cl is the default compiler at top level; FunkGui's warning and floating-point flags are spelt for it
  (`/W4`, `/WX`, `/clang:-ffp-contract=off`); the static C runtime unless the caller chose one; a prebuilt
  `shaderc.exe` is found in `FUNKGUI_DEPS_DIR`. A tool or test whose source needs POSIX is not defined on a Windows
  host, nor is `fg.headers`, and a Python script's test runs through the interpreter CMake finds.
- **`FUNKGUI_DEPS_DIR` from the environment:** at top level the dependency cache's default is the environment's
  `FUNKGUI_DEPS_DIR` when it is set, else `~/audio/.deps` as before.
- **A tool directory that needs JUCE is not added without it** (`tools/GalleryApp`, whose own check was for bgfx).

Not in this release, each listed in the README: a second window, popup windows, the system menu bar, accessibility,
input methods, drag and drop, a newer bgfx, Wayland natively, text beyond the atlas.

## v0.27.0 — 2026-11-15 · MINOR: mouse buttons and pinch, the TextEditor's scrolling made public, version() and gpuInfo()

Golden impact: **none** (no golden file changed; nothing records, draws, dumps or hashes differently: the old
`HeadlessHost` calls send `Button::left`, bit for bit as before, and the `TextEditor` scrolls and draws its bar by
the same arithmetic, now `widgets/Scroll.h`'s). New tests: `fg.host.buttons`, `fg.host.magnify`, `fg.widgets.scroll`
and `fg.gpu.info` (its live rows where GPU pictures exist; skipped and noted elsewhere), with `button.from_dom` rows
in `fg.web.input`. **Verified on Linux x86-64 only** (an Ubuntu 24.04 container, Mesa's lavapipe under Xvfb with
openbox), at this commit: `agent-gui` 86/86, `agent` 74/74 and `nojuce` 63/63, no warnings, `tools/verify.sh` with
nothing blocking, drifting or missing. **Not run: macOS** (so nothing on Metal: `fg.gpu.info`'s live rows, the live
tests, `EditorHost`'s `mouseMagnify` from a real trackpad), **`web`** (`WebHost`'s change is compiled by no preset run
here; its `fg.web.input` rows are plain C++ and pass in all three), Windows, and FCompressor. A consumer
(TestingPlayground's circuit editor) builds against this code and passes its suite on Linux; its CI is the first
build of this release on macOS and Windows.

- **A press's mouse button** (`panel/Input.h`): `enum class Button { left, middle, right }` and
  `PointerEvent::button`, the button of a press, its drags and its release. `EditorHost` sets it from JUCE's
  modifiers; `WebHost` from the DOM's button (the middle button is still not taken there); `HeadlessHost` gains
  `Button` overloads of `click`, `doubleClick`, `drag` and `press`. A Panel that never reads it behaves as before:
  a middle press was delivered as a left one and still is, now saying `Button::middle`. `popup` is unchanged and
  independent of it: a right press is `Button::right` and `popup`; a ctrl-click is `popup` with `Button::left`.
- **A trackpad's pinch:** `MagnifyEvent` (its place, `scale` since the last event: above 1 opens, below 1 closes, and
  the modifiers) and `Panel::magnify(const MagnifyEvent&)`, true when consumed. `EditorHost` forwards JUCE's
  `mouseMagnify`; `HeadlessHost` gains `magnify(const MagnifyEvent&)` and `wheel(const WheelEvent&)`. A browser
  reports a pinch as a wheel with Ctrl, so a web host never sends one.
- **`widgets/Scroll.h`** (`funkgui::scroll`): the `TextEditor`'s wheel rule and scrollbar geometry, public, so a list
  or any other view that scrolls moves and draws as the `TextEditor` does: `kWheelPxPerUnit`, `kWheelNotch`,
  `kRowsPerNotch`, `kBarW`, `kBarInset`, `kBarMin`, `wheelPx(delta, smooth, rowHeight)` and
  `thumb(area, content, view, offset)`. `TextEditor` uses them itself: there is one definition. Plain arithmetic, no
  JUCE.
- **`funkgui::version()`** (`core/Version.h`): `project(FunkGui VERSION ...)` of the FunkGui compiled into the
  binary, as "MAJOR.MINOR.PATCH", for a product's about or debug page. Core: no JUCE, no bgfx.
- **`funkgui::gpuInfo()`** (`gpu/GpuInfo.h`): what the GPU layer runs on, read-only and with no bgfx type: whether
  bgfx runs, the renderer's name, the GPU's vendor and device ids, the largest texture side, the transient vertex
  buffer's size, whether primitives are drawn as instances, the picture textures and custom shaders alive, and
  whether the platform has GPU pictures. While bgfx does not run, the fields that come from it are empty or 0.

## v0.26.1 — 2026-11-09 · PATCH: custom shaders under Direct3D 11

Golden impact: **none** (no golden file changed; nothing records, draws, dumps or hashes differently: Metal's and
SPIR-V's binaries count FunkGui's uniforms as before, and only a count of 0 is read differently). New rows in
`fg.shader.library` (`set.test_reads_u_rect`, `set.rect_counted_0`, `set.rect_counted_0.not_otherwise` and
`set.rect_counted_2.*`). GPU sources only (`src/gpu/ShaderLibrary.cpp`) and that test: `agent-gui` 91/91, `agent`
72/72 and `nojuce` 60/60 on macOS arm64, no warnings; `web` not run (it builds neither). FCompressor and Linux: not run
(FCompressor pins v0.21.0; the change reads a count only Direct3D's binaries write, and the new rows patch bytes: the
SPIR-V test binary counts `u_rect` 1, as Metal's does). Windows: not compiled here; found by a consumer's first
Windows CI run, whose custom shaders are its check.

- **Fix: Direct3D 11's custom shaders refused.** shaderc's HLSL path writes a uniform's count as its reflection's
  `Elements` (`D3D11_SHADER_TYPE_DESC`), which is 0 for a uniform that is no array; Metal's and SPIR-V's binaries count
  it 1. `shaders::check()` and `set()` asked for 1 at least, so on Windows they refused every custom shader that reads
  `u_viewSize` or `u_rect` ("the shader declares u_viewSize otherwise than FunkGui: uniform vec4 u_viewSize;"). A count
  of 0 is now one vec4; one above the declaration (`u_rect[2]`, `u_params[16]`) is still refused.

## v0.26.0 — 2026-11-07 · MINOR: primitives drawn as instances

Golden impact: **none** on existing rows (nothing records, dumps, fingerprints or draws differently: the instanced
frame is the vertex frame pixel for pixel, and `vs_ui.sc`, `fs_ui.sc`, the WebGL2 text and `SoftRaster` are byte for
byte unchanged); `fg.shader.hash` gains four rows pinning the new vertex shader (`shader.vs_ui_inst.{mtl,spv}.{hash,
bytes}`). New tests: `fg.canvas.instance` (every preset, wasm32 too) and `fg.gpu.instancing` (headless Metal
read-back and the overflow paths of both geometries; skipped without a Metal device); `fg.shader.sampler` refuses a
sampler named `u_unorm8`; `fg.gallery.live`'s overflow case now runs with a 4 KiB transient buffer (8 KiB holds its
frame as instances). On macOS arm64: `agent-gui` 91/91 (`fg.shader.hash`'s four new rows its only
candidates), `agent` 72/72, `nojuce` 60/60 and `web` 60/60, no warnings, and the 9 live tests. FCompressor (its
`agent` and `agent-gui` checks with this FunkGui) green; Linux x86-64 (an Arch container) `nojuce` 60/60 and
`agent-gui` 82/82, no warnings. Windows: not compiled here (shaderc compiles Direct3D 11 on a Windows host only).

- **Primitives as instances** (`BgfxSink`): each primitive is uploaded as one 80-byte record (`canvas/Expand.h`
  `Inst`: five vec4 of bgfx instance data) instead of six 64-byte vertices (384 bytes), and a run of primitives is one
  instanced draw call over a shared unit quad (four corners and the indices 0 1 2 0 2 3, `expand()`'s triangles). The
  new vertex shader `shaders/vs_ui_inst.sc` makes from the record the very vertex `expand()` writes for each corner:
  positions and local coordinates are picked, never computed; the two colours and the kind travel as three integers
  below 2^24, unpacked by steps that are exact in binary floating point whatever a compiler reorders, and each colour
  byte becomes its entry in the uniform table `u_unorm8` (`unorm8Values()`: c / 255 rounded to the nearest float, the
  value the vertex fetch makes of a normalised Uint8); `vs_ui.sc`'s transform is written as it is there. `fs_ui.sc`
  serves both vertex shaders unchanged. The draw calls, their order, state, textures and scissors are as before;
  shader and image draws keep their six vertices each.
- **The same pixels:** `fg.canvas.instance` proves, for every primitive of its frames (every kind and variant, every
  colour byte in every channel of both colours, 5,000 seeded primitives, a frame split by image draws) at dpi 1, 1.5
  and 2, that the shader's steps on the CPU (`instanceCorner()`) give `expand()`'s vertices byte for byte.
  `fg.gpu.instancing` draws the same frames both ways on Metal and compares them byte for byte in BGRA8 and bit for
  bit in RGBA32F, a frame that sees a local coordinate moved by one unit in the last place where an 8-bit frame rounds
  it away; every colour byte goes through the table there (computing c / 255 in the shader instead differs). By hand,
  every gallery state (252 frames: 19 sections, every state at dpi 1 and 2) is equal both ways too. Vulkan and
  Direct3D 11 run the same shader, compiled by shaderc from the same source: SPIR-V on every host (pinned by
  `fg.shader.hash`); Direct3D 11's bytecode on a Windows host only, as every FunkGui shader (here, bgfx's HLSL of it
  passes clang's HLSL front end with nothing reported in the shader's own code). Their vertex fetch defines the
  UNORM8 conversion as c / 255 too; a driver that rounded a byte one unit in the last place otherwise could change a
  pixel only where its 8-bit value lies on a rounding boundary. Not run on either here.
- **Measured** (`fg_gpu_instancing --frames <n> [--dumps <dir>]`; Apple silicon, headless Metal, other builds running):
  the thread CPU time of `BgfxSink::submit()` and of the `bgfx::frame()` that renders it, and the GPU time bgfx
  reports, both paths alternating in blocks of 20 frames, medians. Every gallery state (176 primitives on average):
  67,459 bytes uploaded a frame become 14,054, CPU 100.7 us becomes 74.6 us, GPU the same (92 and 91 us); the 30
  states of 500 primitives or more: CPU 151 to 101 us, GPU 152 to 144 us. 5,000 primitives of a pixel or two: CPU
  618 to 210 us, GPU 12 % less. 5,000 large overlapping primitives (the stress frame): 1,920,000 bytes become
  400,000, CPU 650 to 250 us, but GPU 12 to 23 % more (1.6 to 1.8 ms became 2.0 to 2.1 ms): where blended pixels
  dominate a frame, the instanced draw takes longer on this GPU, for a reason not found here.
- **Fallback:** `BgfxContext` makes the instanced program, the quad and the table with the UI program when bgfx
  reports `BGFX_CAPS_INSTANCING` (Metal, Vulkan and Direct3D 11 do); without them, with
  `BgfxContext::Config::instancing = false` (new, default true), or for a frame holding a primitive whose kind is not
  an integer 0..255 (no Canvas records one), the frame is drawn as `expand()`'s vertices exactly as before.
- **Budgets:** the transient buffer (`FUNKGUI_TRANSIENT_VB_MIB`, 32 MiB) now holds about 400,000 primitives a frame
  across every editor, where it held about 87,000. The records and the vertices of a frame share it, so room for
  both (with each allocation's alignment) is checked before either is allocated: a frame that does not fit takes
  nothing, and a later editor's frame in the same `bgfx::frame()` may still fit, as before. Room is asked in 16-byte
  units, because bgfx's count of 80-byte records wraps in a buffer that vertices filled to its last byte (it reported
  room for millions of them). A frame of vertices alone is checked as before.
- **Custom shaders:** a sampler may not be named `u_unorm8`, the instanced program's table, as for FunkGui's other
  uniforms: `shaders::check()` and `set()` refuse it (bgfx would otherwise give one name two types).
- **API:** additive only. `canvas/Expand.h`: `Inst`, `kInstanceBytes`, `instanceable()`, `instance()`, `instances()`,
  `instanceCorner()`, `unorm8Values()`. `BgfxContext`: `Config::instancing`, `instancing()`, `progUiInstanced()`,
  `quad()`, `quadIndices()`, `uUnorm8()`. `BgfxSink`: `Geometry`, `lastGeometry()`, `lastUploadBytes()`;
  `lastVertexCount()` still counts six vertices per primitive. `WebGlSink` is unchanged (it draws vertices).

## v0.25.1 — 2026-11-06 · PATCH: the last frame drawn is shown at once, and input frames come at full rate

Golden impact: **none** (no golden file changed; nothing records, draws, dumps or hashes differently: bgfx presents
the same frames, earlier, and `FrameInfo`'s rate still reports each editor's own request, so a capture's frames are as
before). New test `fg.gpu.flip` (28 spec rows on headless Metal, of which v0.25.0's flags fail 8); new and changed rows
in `fg.framepump.cadence` (114 rows, was 77; the v0.25.0 rows that expected a nudged editor to go calm at once now
expect the hold), `fg.editorhost.cadence` (82, was 64) and `fg.editorhost.skip` (78, was 77). GPU sources only
(`src/gpu/`, `include/funkgui/gpu/` comments) and `fg.framepump.cadence`, which every preset builds: `agent-gui`
89/89, `agent` 71/71 and `nojuce` 59/59 on macOS arm64, and the 9 live tests; `web` not run (of this it builds only
`fg.framepump.cadence`, plain C++, and `FunkGui::web` uses none of it). FCompressor green against it (agent and
agent-gui). Linux x86-64 (a container): `nojuce` 59/59 and `agent-gui` 81/81. Windows: not compiled here; the change
there is the same bgfx flag and plain C++.

- **Fix: the last frame drawn was not on screen.** bgfx runs single-threaded here and, without
  `BGFX_RESET_FLIP_AFTER_RENDER`, presents each frame at the start of the next `bgfx::frame()`. Since v0.25.0 the
  FramePump runs no `bgfx::frame()` while every editor leaves its picture up, so the last frame drawn stayed rendered
  but unpresented until something drew again: a hover highlight a step behind the pointer, a view switch shown only at
  the next pointer move or readout change. `BgfxContext` now gives bgfx `BGFX_RESET_FLIP_AFTER_RENDER` (still no
  vsync) at `bgfx::init` and at every `bgfx::reset` (a reset replaces the flags; one constant,
  `src/gpu/BgfxReset.h`), so each frame is presented before the `bgfx::frame()` that renders it returns. The flag moves
  only bgfx's own call to the renderer's present: Metal commits the command buffer that presents the drawables
  without waiting, Vulkan queues its swapchains' presents, Direct3D 11 presents with no sync interval; none waits for
  the display. GPU pictures count their read in frames, not presents, and run the same frames as before.
- **Fix: a button's release and the pointer leaving did not nudge.** `EditorHost::mouseUp` and `mouseExit` now nudge
  their editor to full rate as the other input events do, so a calm editor draws them at the next tick rather than at
  its own twelfth of a second.
- **Input frames at full rate:** a nudge (input, a resize, `HostServices::nudgeFullRate()`) now holds its editor at
  full rate for a quarter of a second of the pump's clock from the frame that takes it (`ClientCadence::kHoldSec`):
  the editor runs at every tick and the pump stays at its full rate meanwhile, and each nudge starts the hold again.
  Before, a hover (which changes at once and animates nothing) asked for full rate only until the frame that drew
  it, so the display link fell back to the idle rate after each input frame and the next pointer event waited for an
  idle tick. Every other cadence rule is unchanged; `FramePump::wantedFullRate(c)` and `FrameInfo`'s rate report the
  editor's request, not the hold.
- **No API change.** No declaration changed; `FramePump.h` and `EditorHost.h` changed in comments only.

## v0.25.0 — 2026-11-06 · MINOR: idle editors draw nothing, textures for custom shaders, menus in the canvas's style

Golden impact: **none** (no golden file changed; nothing records, draws, dumps or hashes differently for a Panel that
draws: a skipped frame is one that would have drawn the same picture). New tests: `fg.editorhost.skip`,
`fg.framepump.cadence`, `fg.editorhost.cadence`, `fg.shader.check`, `fg.shader.texture`, `fg.shader.sampler`,
`fg.menulook`, with new rows in `fg.texteditor`, `fg.gpu.picture` and `fg.host.services.live`. FCompressor green
against it (agent and agent-gui). Linux: the changes there are plain C++ or a stated fallback (below); `nojuce` and
`agent-gui` pass on x86-64 (a container, under Xvfb with no compositor, so menus there have no shadow margin).
Windows: not compiled here.

- **Unchanged frames are not drawn** (macOS, Windows): `Panel::needsDraw()` (new, default `true`) lets a Panel say
  nothing it draws has changed; the editor then records, uploads and submits nothing and leaves its last picture up.
  A frame recorded equal to the last one drawn (`sameDrawing()`, new in `canvas/FrameCompare.h`) is not submitted
  either. A new size, scale, zoom or theme, a surface made again, and a window shown again or no longer occluded
  always draw. `EditorHost::Diagnostics` counts `skipped` and `unchanged` frames. **Linux** draws every frame, as
  before (`renderViewKeepsFrame()` is false there: a compositor or bgfx's Vulkan acquire may drop a frame without
  telling FunkGui). A GPU picture now frees its render targets before it returns.
- **Each editor its own cadence:** the FramePump still ticks at 60 Hz while any editor wants full rate and 12 Hz
  otherwise, but a calm editor now runs only at the tick nearest 1/12 s after its own last frame, even while another
  editor runs at full rate. Input, a resize and `HostServices::nudgeFullRate()` nudge only their own editor;
  `nudgeFullRate()` with no argument nudges every editor. New: `FramePump::nudgeFullRate(const FrameClient*)`,
  `measuredFps(const FrameClient*)`, `wantedFullRate(const FrameClient*)`; `Diagnostics::fps` and `FrameInfo`'s fps
  and rate are the editor's own. One editor alone runs as before.
- **TextEditor keeps each line's highlight spans**, refreshed where `rehighlightFrom` already tracks changes, so a
  frame highlights only the lines an edit, undo or redo touched; drawing rows and the minimap reads the kept spans.
  New: `TextEditor::rehighlight()`, for a highlighter whose output changed with no text change (for example new type
  names): it re-runs every line and leaves the text and `revision()` unchanged.
- **Shader checks off the message thread:** `shaders::check(binary, size, why)` runs `set()`'s checks (on Metal, the
  library compile) on any thread; `set()` then does not compile a code that was checked lately. The record keeps the
  last 256 codes, at most 2 MiB; past those the least recently used is compiled again, as without `check()`.
- **Textures for custom shaders:** `shaders::setTexture(id, w, h, TextureFormat::rgba8 | r8, texels, stride,
  TextureSampling)`, `removeTexture`, `hasTexture`, `bindTexture(shaderId, sampler, textureId)` and
  `unbindTexture`, up to 4096 px a side and 4 sampler stages, on Metal, Vulkan and Direct3D 11; headless GPU pictures
  sample them too. `SoftRaster` keeps its striped placeholder. A shader's samplers are read from each compiler's own
  marks: a 2D float sampler is accepted, and multisampled, arrayed or storage images are refused with their reason.
  The 16-float `u_params` is unchanged.
- **Menus in the canvas's style** (`juce/MenuLook`): JUCE's popup menus are drawn as a rounded panel of the theme's
  surface with a hairline edge and a soft shadow (a non-opaque window where the platform allows it), a hover pill,
  ticks and radio dots, section headers, separators, dimmed disabled rows, submenu chevrons, a shortcut column, a
  maximum height that scrolls, keyboard navigation and type-ahead, in both themes. `MenuItem` gains `header`,
  `radio`, `shortcut` and `submenu`, and `MenuRequest` gains `selectedId` and `minWidth` (in the Panel's own px);
  `validMenu()` checks a request. The look detaches itself from menu windows that outlive it. `setTheme` is
  unchanged.
- **API:** additive only. Private members changed in `FramePump`, `EditorHost`, `TextEditor` and `MenuLook`; a
  consumer builds FunkGui from source at the tag.

## v0.24.0 — 2026-11-03 · MINOR: Windows (the GPU layer on Direct3D 11 into a child window)

Golden impact: **none** (nothing records, draws, dumps or hashes differently on macOS or Linux: the new code is
Windows-only, behind `_WIN32` and `src/gpu/win/`, and the Direct3D 11 shader headers exist in Windows builds alone, so
`fg.shader.hash` keeps its rows). FunkGui's own tests are not run on Windows (its CI is macOS's): the Windows layer is
checked by its first consumer's Windows build and probes (TestingPlayground, x64, clang-cl), which also draw every GPU
picture against SoftRaster.

- **The render view** (`src/gpu/win/NativeSurface.cpp`): a child window of JUCE's peer HWND, of a window class each
  binary registers under the randomised name macOS gives its Objective-C class (and unregisters with its last view),
  made in the peer's DPI awareness context and placed in its client pixels at the drawable's scale. It answers
  `WM_NCHITTEST` with `HTTRANSPARENT`, as JUCE's own click-through windows do, so every pointer event and the focus
  stay with JUCE's peer; it erases and paints nothing. Counted like macOS's NSView: `destroyRenderView` hides it and
  takes it out of the peer at once, and it is destroyed with its last reference, after bgfx has let go of it.
- **bgfx on Direct3D 11 only** (`init.fallback = false`, as Vulkan on Linux): every Windows 10 and 11 has it, where a
  Vulkan driver is not a given; a failed start is EditorHost's fallback screen. Headless too (no swap chain), so GPU
  pictures (`renderGpuPicture`) are supported on Windows. No display link: the FramePump runs on its timer. The closed
  hand and the not-allowed cursor are Linux's standard stand-ins.
- **A second editor's window resized** (Windows): DXGI allows one flip-model swap chain per window, and bgfx makes a
  frame's framebuffers before it destroys that frame's, so `resizeWindow` destroys a non-primary window's framebuffer
  and `afterFrame` makes the new one two frames later; meanwhile its editor submits nothing (`BgfxContext::drawable()`,
  new, true elsewhere and for the primary) rather than draw into the primary's backbuffer. The render view is placed
  in its peer's DPI context as it is made (Windows reads `SetWindowPos`'s coordinates in the calling thread's).
- **Shaders:** `dx11` (`--platform windows -p s_5_0`) joins the profiles on a Windows host only (shaderc compiles HLSL
  with the system's `d3dcompiler_47.dll`); `ShaderLibrary::target()` is `{"windows", "s_5_0"}` there, and `set()`
  checks a custom shader's code for the DXBC container's magic. The profile pattern takes digits and underscores.
- **The core and the harness on Windows:** `CLocale.cpp` over the C runtime's `_strtof_l`, `_strtol_l`,
  `_vsnprintf_s_l` and `_vfprintf_l` (C99's snprintf rules kept), and `Harness.h` over `_putenv_s` and `_getpid` in
  place of `<unistd.h>`.
- **Build:** `FUNKGUI_WITH_BGFX` is accepted on Windows; `src/<module>/win/**` compiles on Windows only, as `linux/**`
  on Linux; bgfx's own warnings are silenced there as on Linux.
- **API:** additive only: `BgfxContext::drawable()`; and in comments, `NativeSurface.h`, `DisplayLink.h`,
  `ShaderLibrary.h`, `GpuPicture.h`, `BgfxContext.h` and `CLocale.h` say what Windows does.

## v0.23.1 — 2026-10-29 · PATCH: the GPU picture's hold takes no editor slot

Golden impact: **none** (nothing records, draws, dumps or hashes differently: `BgfxContext` counts its window slots
differently, and nothing else changed). `fg.gpu.picture` gains `slots.*` (30 spec rows on headless Metal, 108 in all),
of which v0.23.0 fails 7 of the 24 it reaches; `fg.gpu.picture.live` unchanged (34 rows, its presenting rows skipped
as macOS 27 reports the window occluded). GPU sources only (`src/gpu/`, `include/funkgui/gpu/`): nothing the `nojuce`
and `web` presets compile changed. FCompressor f9d3598 green against it (agent and agent-gui, 529/529 each; web not
run, it compiles none of this). Linux not run (`BgfxContext.cpp` is Vulkan's there too and changed only in plain C++;
no GPU picture on Linux).

- **Fix: the hold took one of the editors' slots.** A headless registration of `BgfxContext` (the null window,
  `acquire(nullptr, 0, 0)`: a GPU picture's hold, alone or registered behind an editor) counted against
  `Config::maxWindows`, so while the hold lasted a product that set `maxWindows = N` got N − 1 editors, and at N = 1
  none: `EditorHost` waits while `hasFreeSlot()` is false, for a slot that never freed. `maxWindows` and
  `hasFreeSlot()` now count windows only, and headless registrations have room of their own beside them (as many as
  there can be windows, so nothing v0.23.0 registered is refused). Every other rule of the null window is as in
  v0.23.0: a window acquired while bgfx runs headless restarts it on itself, the headless registrations following it;
  bgfx goes back to headless only when no window remains; views, release order and the retired list are unchanged.
- **No API change.** `BgfxContext.h` changes only private members (the registrations' array, now `kMaxWindows +
  kMaxHeadless` long, and `windowsRegistered()`) and the inline body of `hasFreeSlot()`; a consumer builds FunkGui
  from source at the tag, so the class's new size asks nothing of it. `GpuPicture.h`'s note on the slot says so.
- **Tests:** `slots.*` registers the test's own `CAMetalLayer`s as editors' windows while the picture holds bgfx. At
  `maxWindows` 1 the window gets the slot (the primary, presenting, the hold behind it), a second is refused, and a
  headless registration behind it is granted. At 16 every window is granted while the hold lasts and the 17th is
  refused, each presenting, a picture drawing on them; the hold is released and a headless registration taken with
  every slot full; they close, the primary first; the hold and the 16 are taken again; nothing is left registered.

## v0.23.0 — 2026-10-28 · MINOR: GPU pictures

Golden impact: **none** (nothing records, draws, dumps or hashes differently; a new API in `FunkGui::gpu` and
`BgfxContext`'s handling of the null window, and no golden rows). New tests: `fg.gpu.picture` (GPU, in `verify`: 78
spec rows on headless Metal, windows registered while it holds bgfx included; skipped without a Metal device) and
`fg.gpu.picture.live` (label `live`: 34 rows with a real editor window, 46 where macOS reports the window visible).
FCompressor f9d3598 green against it (agent and agent-gui, 529/529 each; web not run, its Emscripten pin is being
moved). Linux not run (no GPU picture there: the stated fallback).

For a product that shows a picture of its UI to a person or a model (TestingPlayground's `view_panel` tool, a headless
GUI process): the frame as the screen draws it, custom shaders and pictures included, where `SoftRaster` draws each
shader draw as its striped placeholder.

- **`gpu/GpuPicture.h`**: `renderGpuPicture(list, options)` submits a `PrimList` (`Canvas::end()`,
  `HeadlessHost::draw()`) with `BgfxSink::submit` itself into an offscreen BGRA8 target, blits it to a read-back
  texture and returns a `GpuPicture`: `status`, `image` (an RGBA8 `Image`, opaque, at `SoftRaster`'s size
  round(logical × dpi)), `startedContext`, `drawCalls`. Away from shader draws it matches `rasterise(list, font, 1)`
  within `fg.image.draw`'s bounds (measured on an Apple M5, text included, at dpi 2 and 1.25: largest difference 1,
  no pixel over 2).
- **Threads.** bgfx's thread is JUCE's message thread. Called there, the picture is drawn inline and never waits, also
  inside a `FramePump` frame (a Panel's tick or draw: the editors that already submitted are presented by the
  picture's `bgfx::frame()`, the rest by the pump's). From any other thread it is posted (`MessageManager::callAsync`)
  and waited for at most `GpuPictureOptions::timeoutMs` (2000 by default): `timedOut` when the message thread did not
  run it in time, at once from a thread holding the `MessageManagerLock`; a job that timed out is dropped when the
  message thread reaches it (`gpuPictureCounters().abandoned`). `noMessageThread` without a `MessageManager`.
- **The context.** With editors open, their `BgfxContext`, on bgfx's last two views (`maxViews - 2` and `- 1`), both
  drawing into the picture's own target (never an editor's drawable). With no window in the process, the first call
  starts bgfx headless (`BgfxContext::acquire(nullptr, 0, 0)`; `startedContext`) and holds it for later calls; an
  editor that opens meanwhile takes bgfx over (restarted on its window, the hold registered behind it), and bgfx goes
  back to headless when the last editor closes while the hold lasts. `releaseGpuPictureContext()` lets the hold go
  (bgfx shuts down unless an editor holds it), and so does JUCE's shutdown (the hold is a `juce::DeletedAtShutdown`).
  `gpuPictureContextHeld()`. The hold takes one of `BgfxContext`'s window slots while it lasts.
- **`BgfxContext`: the null window.** A window never draws behind a headless bgfx: Metal started without a window has
  no default swapchain, and bgfx never presents a window's framebuffer in its place (an editor opened while bgfx ran
  headless drew every frame and showed none). A window acquired while the primary is headless now starts bgfx again on
  itself, the headless registrations following it; `acquire(nullptr, 0, 0)` while bgfx runs registers a headless user
  with no framebuffer and no view; and when the primary is released the first remaining window becomes the primary,
  bgfx going back to headless only when no window remains. Nothing changes for a process that never registers the null
  window: every editor-only path is as before.
- **Where there is none**, the product draws with `SoftRaster` (the header's example): `unsupported` on Linux (Vulkan
  read-back is not implemented; `gpuPicturesSupported()` is false), `initFailed` without a Metal device, and no header
  at all without `FunkGui::gpu` (test `FUNKGUI_HAS_BGFX`). Also `badSize` (under 1 px, over 16384 or the GPU's texture
  limit), `overflow` (bgfx's transient vertex buffer full that frame) and `failed`; `toString(status)` names them.

## v0.22.0 — 2026-10-28 · MINOR: code-editor hooks on TextEditor

Golden impact: **none** on existing rows (every new look is off by default; an editor that does not ask draws, hashes
and dumps exactly as before). `fg.gallery.texteditor` gains three states, `ide`, `find` and `braces` (blessed; identical
on arm64 and wasm32). `fg.texteditor` gains the rows of every rule below. New tags `EDIT_MARK` (25), `EDIT_GUIDE` (26)
and `EDIT_MAP` (27). Core only (JUCE-free; every preset, wasm32 too). Linux not run (no platform code).

For a product that makes a language's editor of `TextEditor` (TestingPlayground's FMinus editor): the editor draws
what the product marks and hands it geometry and edits; completion lists, hover cards, signature help and a find bar
stay the product's, drawn over the editor (it sees every key first).

- **Decorations** (`setDecorations(list, kinds)`, `decorations()`): ranges of a `DecorationKind`, replaced by kind
  (`decorationBit`, `kDiagnosticDecorations`, `kFindDecorations`, `kAllDecorations`), clamped and sorted. `error`,
  `warning`, `info`: a wavy underline (2 px high, 4 px period on the row's own grid) in `options().inks`; `highlight`
  (occurrences) ink16, `findMatch` accentDim at half alpha, `findCurrent` accentDim boxed in accent, under the text;
  `bracket` a 1 px ink52 box. An empty range draws one space width. They stay across edits until set again, moving with
  the text as a caret does (typed inside widens, typed at an end does not, a range whose text is removed is dropped; Tab
  and Shift-Tab over lines and a wrapped selection keep them, piece by piece); `setText` clears them.
- **Line marks** (`setLineMarks`, `LineMark{ line, Kind::info|warning|error }`): with `markColumn` a column at the
  gutter's left (disc, square, ring); without it the line number takes the mark's ink. They move with their line.
  `DecorationInks` (in the options) holds the three inks: the theme has no danger or warning ink, so error and
  warning default to fixed red and amber, info to the theme's signal.
- **Options** (`TextEditorOptions`, all off): `indentGuides` (a rule per indent level; blank lines take their
  block's), `showTrailingBlanks`, `matchBrackets` (the pair at the caret boxed while focused; `bracketPair()` finds
  it by nesting among brackets of its own highlight style, so a bracket in a string is not counted), `autoClosePairs`
  (( [ { " ' close themselves before blanks, line ends and ;:.,=}])>; quotes not after a word character; a typed
  opener or quote wraps a selection; a closer the editor inserted is stepped over; Backspace removes an empty pair),
  `braceIndent` (with or without `autoIndent`: Return after an opener indents a level past its line's own indent,
  between a pair it opens the block with the closer below; a closer typed on a blank line takes its opener's line
  indent when that is shallower, and outdents a level when no opener is found), `minimap` and `minimapWidth` (a strip
  at the right: 2 px rows, 1 px columns, bars in the highlight styles' inks, a slider over the rows in view that a
  press centres and a drag moves), `markColumn`.
- **Geometry**: `pointOf(TextPos)`, `posAt(Point)` (nullopt outside the rows), `visibleLineRange()`,
  `wordRangeAt(TextPos)`, `minimapArea()`.
- **Edits for language services**, each one undo step restoring the caret and selection: `replaceRange(from, to,
  text)`, `applyEdits(std::vector<TextEdit>)` (non-overlapping, any order, applied as one step of several pieces; the
  caret and anchor mapped through them), `replaceText(text)` (the whole text as its smallest single replacement, the
  caret's line and column kept). Undo steps now hold a list of pieces (internal).

## v0.21.0 — 2026-10-27 · MINOR: several editors in one host

Golden impact: **none** (no drawing changed: the clock and the views' lifetimes only). New test: `fg.editorhost.multi`
(labels `live`: real windows, the pump's own display link and watchdog), which at v0.20.0 fails its `hidden.*` rows
(the second editor drew 0 frames once the first's window was hidden). FCompressor a5fe769 green against it (agent,
agent-gui, web; `--strict`). Linux not run (its pump is the fallback timer, which this changes not; its new functions
are no-ops with a stated fallback).

Found in Ableton Live with two instances of a FunkGui plug-in: the second's window showed only its background, and
deleting it crashed Live in `bgfx::mtl::SwapChainMtl::init` (an `objc_msgSend` to a freed NSView).

- **The clock follows a shown editor.** `FramePump`'s display link was on the first editor's view, and a display link
  stops while its window is ordered out or minimised: a host that shows one plug-in window at a time hides the first
  to show the second, and every editor in the process froze. The link now goes on a client whose view is on screen
  (`viewOnScreen`, new in `gpu/DisplayLink.h`: its window shown and not minimised, the view not hidden; not the
  window's occlusion state, which reads "not visible" for shown windows and whose links fire anyway), and a watchdog
  (a `juce::Timer` at 4 Hz while any editor is open) moves it to a shown editor's view when it has not fired for a
  quarter of a second. `FramePump::linkRebinds()` counts the moves (diagnostics).
- **A view outlives bgfx's commands.** bgfx makes and destroys a window's framebuffer at its next frame, not at the
  call, so an editor closed before that frame (opened while no frame ran, which the frozen clock made common, or
  resized and closed within one) left bgfx making a swapchain on the NSView the editor had just released.
  `BgfxContext` now holds every registered view (`retainRenderView`, new in `gpu/NativeSurface.h`) from `acquire()`
  until two frames after `release()` (`afterFrame()`, called by `FramePump::tick` after `bgfx::frame()`), or until bgfx
  shuts down; `retiringViews()` counts those still held. On Linux `retainRenderView` and `releaseRenderView` do nothing
  (X windows have no reference count) and a render view's window still goes when its editor does.

## v0.20.0 — 2026-10-26 · MINOR: images on the Canvas

Golden impact: **none** on existing rows (a frame without image draws records, hashes, dumps and draws exactly as
before; the UI program and `vs_custom` are byte for byte unchanged); `fg.shader.hash` gains four rows pinning the new
fragment shader (`shader.fs_image.{mtl,spv}.*`) and `fg.shader.web` four for the image program's GLSL ES 3.00 text
(`shader.{vs_custom,fs_image}.es300.*`). New tests: `fg.image.registry` and `fg.canvas.image` (every preset, wasm32
too), `fg.image.draw` (headless Metal read-back: pixels, the clip, the order, parity with SoftRaster, the texture
lifecycle; skipped without a Metal device); the browser page (`check-page.mjs`) draws pictures in every frame and
replaces and removes one. FCompressor a5fe769 green against it (agent, agent-gui, web; `--strict`). Linux not run (its
Vulkan path compiles `fs_image.spv` and is otherwise the Metal code).

- **`canvas/Images.h`** (`funkgui::images`): a process-wide picture registry. `set(id, w, h, rgba, strideBytes = 0)`
  copies straight RGBA8 (1..4096 a side) and stores it premultiplied with a full box-filtered level chain; replacing
  an id makes a new revision. `remove`, `has`, `width`, `height`; for sinks and tests `picture(id)` (a shared,
  immutable `Picture`: levels, pixels, revision), `generation()` and `levelCount()`. Safe from any thread (a mutex and
  shared immutable pictures). FunkGui decodes nothing: a host hands it decoded pixels.
- **`Canvas::image(id, dst, radius = 0, opacity = 1, uv = {0, 0, 1, 1})`** records the picture stretched over `dst`
  (logical px), sampling the sub-rectangle `uv` (callers crop for "cover"), with corners rounded and antialiased
  exactly as an rrect's, its alpha times `opacity`, in order with the primitives and the shader draws, under the clip
  in force (a scissor; the quad is never cut), with the current tag and live flag. An id not in the registry records
  nothing and counts in `PrimList::missingImages`; `PrimList::images` holds the draws (`ImageDraw`), so
  `HeadlessHost::draw()` reports images drawn and missing. The dump gains `image` lines in drawing order and an
  `images missing N` line; fingerprints hash image draws into geometry (not their opacity or pixels) and add
  `<prefix>.images` only when there are some; `funkgui_framerender --fingerprint` prints `images`.
- **Every sink draws them.** `canvas/Expand.h`: `DrawStep::Kind::image` (`drawSteps` merges shader and image draws in
  recording order), `expandImage`, `imagePixels`, `imageLevel` (one level per draw: the largest power of two at or
  below the texels per device px) and `imageSampling` (the sample point kept inside uv's texels, so a crop never
  bleeds). `SoftRaster` draws the pictures (bilinear on the chosen level, the rounded mask, opacity, clip), so
  headless PNGs show them. `BgfxSink` draws each with FunkGui's image program (`shaders/vs_custom.sc` +
  `shaders/fs_image.sc`), one texture per id for the process, uploaded at its first draw per revision, destroyed at
  the next submit after a removal or replacement and when bgfx shuts down (`BgfxSink::imageTextureCount()`).
  `WebGlSink` draws them too (no fallback): the same program as generated GLSL ES 3.00 (`vs_custom_es300`,
  `fs_image_es300` in `ui.es300.h`), textures per sink, rebuilt after a context loss; shader draws still split no run
  there.
- `shaders/vs_custom.sc`: a comment reworded (no `$` outside its directive lines, which the GLSL ES 3.00 script
  refuses); its binaries are unchanged.

## v0.19.0 — 2026-10-26 · MINOR: custom shaders

Golden impact: **none** on existing rows (a frame without shader draws records, hashes, dumps and draws exactly as
before, in one draw call); `fg.shader.hash` gains four rows pinning the new vertex shader. New tests:
`fg.canvas.shader` (every preset, wasm32 too), `fg.shader.library` and `fg.shader.draw` (headless Metal read-back:
pixels, the clip and the order; skipped without a Metal device). Linux not run (its path checks SPIR-V by magic and
size only). FCompressor a5fe769 passed its agent and agent-gui gates against it unchanged (529/529);
TestingPlayground and TestingPlaygroundSynth draw their `.gui` files' shaders with it.

- **`Canvas::shader(id, rect, params, n)`** records a rectangle filled by a host's own fragment shader, in order with
  the primitives (what was recorded before draws under it, what comes after over it), with the clip in force as a
  scissor and up to 16 params (`u_params`). `PrimList::shaders`, `ShaderDraw`; the dump gains `shader` lines in
  drawing order; fingerprints hash shader draws into geometry only when there are some.
- **`gpu/ShaderLibrary.h`** (`funkgui::shaders`): a process-wide registry of programs, each FunkGui's vertex shader
  (`shaders/vs_custom.sc`) with the host's fragment shader, compiled at run time with the pinned bgfx's shaderc.
  `set(id, binary, size, why)` checks the binary (bgfx header, stage, renderer, the `$input v_uv, v_px` varyings, no
  textures, only FunkGui's and bgfx's uniforms, and on macOS Metal's own compiler, which would otherwise abort the
  process inside bgfx) and keeps it, so programs come back after bgfx restarts; `remove`, `has`, `target()` (shaderc's
  `--platform` and `-p`), and the texts a host compiles with: `varyingDef()`, `fragmentPrelude()`, `bgfxShaderSh()`.
- **`BgfxSink`** splits a frame at each shader draw (`drawSteps`), the view sequential; `lastDrawCalls()`.
  `SoftRaster` draws a striped placeholder (`shaderPlaceholder`); `WebGlSink` draws nothing for them (the web has no
  registry).

## v0.18.0 — 2026-10-24 · MINOR: resizable Panels, and the pointer after an unbounded drag

Golden impact: **none** (no drawing changes; every existing row unchanged on macOS with JUCE, in the JUCE-free core
and as wasm32 under node). New tests: `fg.headless.resize` (19 spec rows) and `fg.widgets.relayout` (13), JUCE-free,
in every preset and as wasm32 under node; `fg.editorhost.resize` (44, GPU). Linux not run. Additive: a Panel that
does not override the new virtuals is fixed as before. FCompressor a5fe769 passed its agent, agent-gui and web gates
against it unchanged; TestingPlayground and TestingPlaygroundSynth, whose editors resize, pass theirs.

- **Resizable Panels** (`panel/Panel.h` "Resizing"): `resizable()`, `minWidth()`, `minHeight()` and `resize(w, h)`,
  defaults keeping a Panel fixed. A resizable Panel lays itself out in any logical size from its minimum; the host
  calls `resize` between frames, never during `tick()` or `draw()`.
- **`EditorHost`** resizes for such a Panel: the host's window edges and JUCE's corner resizer, limits from the
  Panel's minimum to `EditorConfig::maxWidth` x `maxHeight` (0: none), both times the zoom; `resized()` gives the Panel
  its new logical size before the next frame, syncs the accessibility mirror and calls `EditorConfig::sizeChanged`
  (the product keeps the size and opens the next editor at it). A zoom change keeps the logical size.
- **`HeadlessHost::resize`** drives it in a probe (clamped to the minimum; counted in `log.resizes`). `WebHost` keeps a
  Panel at the size it opened at.
- **Unbounded drags** (`HostServices::setUnboundedDrag`): when the drag ends, the pointer stays where it is if it never
  left the display's user area, and otherwise appears where the drag virtually ended, constrained to that area,
  instead of at the editor's centre (JUCE's keep-visible mode). A drag that starts in the Dock's band no longer snaps
  the pointer to the middle of the editor.
- **Relayout setters**: `Dial::setGeom`, `SegmentedSelector::setCells` and `setCaptionAt`, so a Panel can move its
  widgets in `resize`.

## v0.17.0 — 2026-10-24 · MINOR: a multi-line text editor, and syntax highlighting

Golden impact: **none** on existing rows on macOS with JUCE and in the JUCE-free core, natively and as wasm32 under node
(every existing `fg.gallery.*`, `fg.shader.hash`, `fg.shader.web`, `fg.font.probe`, `fg.font.baked` and `fg.a11yline`
unchanged). Linux x86-64: the JUCE-free core (the `nojuce` preset) passed `tools/verify.sh` with the first commit; with
JUCE, not run. New rows: `fg.gallery.texteditor` (338: the frame's 330 and 10 a11y line files), byte for byte the
same files on macOS with and without JUCE and as wasm32. New tests (JUCE-free: every preset, and wasm32 under node):
`fg.texteditor` (336 spec rows) and `fg.gallery.texteditor` (72 besides its goldens). `fg.modoverlay`'s row that pinned
tag 20 as unnamed now pins 25, the first free tag; no other test's source changes, and `fg.headers` takes the two new
headers by its glob. Additive: FCompressor a5fe769 passed its agent, agent-gui and web gates against it unchanged, and
TestingPlayground and TestingPlaygroundSynth, whose editors are a TextEditor, pass theirs.

- **`TextEditor`** (`funkgui/widgets/TextEditor.h`): a multi-line text field that owns its text, lays it out, draws
  itself and takes the pointer, the wheel and the keys; the product gives it bounds, options, its host (the clipboard
  and the keyboard convention) and the input it receives, and reads the text back. Core, JUCE-free, the same on every
  host. Lines of printable ASCII and tabs (anything else becomes '?', CR LF and CR become LF). A caret and a selection
  (click, Shift-click, drag, double click a word, triple click or a gutter press a line, Cmd-A); moves by character,
  word, row and document with a goal column, Home's toggle and the page keys, under both keyboard conventions
  (`HostServices::commandKeyIsMeta`); Return with auto-indent; Tab, soft tabs, and the indent and outdent of a
  selection; Backspace and Delete by character, word and row; undo and redo, typing coalesced (at most `maxUndo`
  steps); copy, cut and paste through `HostServices` (and the editor's own copy where the host reads none, as a web
  host); `find`; line numbers; the caret line's band; a placeholder; read-only; word wrap; scrolling by the wheel and
  by draggable scrollbars, everything that scrolls clipped (only the rows in view are recorded) and cut again at the
  gutter's edge; a caret blink driven by `tick()`; one `editableText` accessibility item. Fonts: `editorFont()`'s
  presets `code` (12 px, tabular digits, the default), `prose`, `compact` and `large`, or any `TextStyle`. Escape and
  Return with Cmd are the product's (`key()` returns false).
- **`Highlighter`** (`funkgui/text/Highlighter.h`): the interface a product implements for its language, one line at
  a time with a state carried across lines, so the editor keeps each line's start state, re-runs the highlighter
  after an edit only until a start state comes out unchanged, and tokenises only the rows it draws. `Span` (a run of
  a line in one style) and `HighlightStyle` (an ink of the theme or a colour, a weight, an underline), and
  `KeywordHighlighter`, a data-driven one over `KeywordRules` (keywords, types, line and block comments, strings,
  numbers, operators, preprocessor lines; `cLike()` and `scriptLike()`). `TextEditor::defaultPalette()` fits its
  eight styles.
- **Tags** (`canvas/Tags.h`, appended): `editFrame` 20, `editGutter` 21, `editText` 22, `editSelect` 23, `editCaret` 24
  (`EDIT_FRAME` ... `EDIT_CARET`).

**Consumers**: nothing to do to keep building; the widget is new. A product that shows one routes the Panel's input
to it while it has the caret (it consumes Tab, the arrows and Return), and gives it `attach(host)` for the clipboard.

## v0.16.0 — 2026-10-15 · MINOR: a rotary dial, modulation overlays on the dial and the slider

Golden impact: **none** on existing rows on macOS with JUCE and in the JUCE-free core, natively and as wasm32 under node
(every existing `fg.gallery.*`, `fg.shader.hash`, `fg.shader.web`, `fg.font.probe`, `fg.font.baked` and `fg.a11yline`
unchanged; `fg.gallery.ruleslider`, whose widget gains the band, is byte for byte its golden: 344 rows and 9 a11y line
files). Linux x86-64 with JUCE: not run (the run was waived for this tag on 2026-10-15; this release has no platform
code, and its widgets code was not built on Linux). New rows: `fg.gallery.dial` (228, and 6 a11y line files) and
`fg.gallery.modoverlay` (90, and 2 a11y line files), byte for byte the same files on macOS, natively without JUCE and
as wasm32. New tests (JUCE-free: every preset, and wasm32 under node): `fg.dial.input` (305 spec rows), `fg.modoverlay`
(103), `fg.gallery.dial` (44 besides its goldens) and `fg.gallery.modoverlay` (16 besides its goldens). No existing
test's source changes; `fg.headers` takes the two new headers and `fg.web.host` (live) the two new sections, at rest, by
their globs. Additive, with the notes under **Consumers**: FCompressor a5fe769 passed its agent, agent-gui and web gates
against it unchanged, and FSynth 5ade43c passed its agent gate. (FSynth card G2.)

- **`Dial`** (`funkgui/widgets/Dial.h`): a rotary control over a `ValueModel` with `RuleSlider`'s contract: the same
  five states, the same writes through `GestureController`, the same keys and the same a11y (a slider; stepped in
  index space). It has no detent labels, attached word or `pointerMove`: hover comes through `tick()`. It comes in a
  60 x 80 cell (`DialSize::primary`) or a 54 x 52 cell (`compact`, whose only text is the label). `DialGeom{x, top,
  size}` gives the cell (`w()`, `h()`), `hit()` (2 px gutters at the sides, 4 px below), `centre()`, `radius()` (15;
  compact 11), `ringRadius()` (radius() + 5) and the text lines (`labelTop()`, `valueTop()`, `subTop()`). The sweep is
  270 degrees (`Dial::kSweepDeg`), from 7:30 through 12:00 to 4:30, in `Canvas::arc`'s angles: track position t sits
  at 135 + 270 t degrees, and a stepped view's detent i at (i + 0.5) / n, where `ValueView::track` puts it.
  - Drags: travel is dx - dy, 240 px a sweep (Shift 1200, Cmd 6000: `kDragPx`, `kFinePx`, `kUltraPx`), re-anchored
    when a modifier toggles. A continuous drag (not a hybrid's) sticks to a soft notch within 1/60 of the sweep, 4 of a
    full sweep's 240 px whatever the modifiers (20 px of travel under Shift). Stepped: clamp(240/(n-1), 24, 64) px a
    detent, committing at 0.5 p + 6 px, one gesture, with a ghost pointer.
  - Hybrid end steps: 20-degree end cells (`kEndCellDeg`) past each end of the sweep, entered 18 px past the edge.
    **At most two a side**, which the Dial does not check: four cells fill 80 of the 90-degree gap, a third a side
    would overlap the other side's at 6:00, and the Dial neither shrinks nor drops cells, so a role with more uses a
    `RuleSlider`.
  - Wheel and keys work as `RuleSlider`'s. Double-click and Delete write the Mode default. Locked, derived and n/a
    refuse every write, and the popup click still opens the host menu.
  - `cursorAt` is `upDown` over a writable dial, and `grab` over `ringContains()` when an overlay with routes is set
    and the dial is not locked, derived or n/a. `valueBox()` (primary {x + 2, top + 54, 56, 14}, compact {x + 2,
    top + 36, 50, 14}) and `takesTypedKeys()` are for the product's typed-value field. `flashLabel()` marks a
    Mode-switch landing.
  - The sub line shows "CLAMPED" for a clamped continuous view, else the view's tag in every state but n/a.
  - A derived dial's LINKED box and the focus ring use the hit rect grown 2 px up and down, {x + 2, top - 2, w - 4, h}:
    both reach above the cell (the box 2 px, the ring, drawn 1 px inside, 1 px), and the box stops 2 px short of the
    cell's bottom, so the boxes of two derived dials stacked meet edge to edge, their borders side by side.
    `contains()` and the a11y bounds stay the hit rect.
  - It draws with `Canvas::arc` and `arcDotted` and four new tags (below). Sines and cosines are taken in double and
    rounded once to float, so macOS, natively and as wasm32, records the same points (the new rows above); Linux: not
    run (waived).
- **`ModOverlay`** (`funkgui/widgets/ModOverlay.h`): what a modulated control draws over its value, as plain data the
  product owns, in the widget's track space 0..1: `routes`; the reachable `lo`..`hi`; the `live` position and
  `liveValid`; `inert`; `editing` with the edited route's `editLo`..`editHi`; and a `key` the product changes whenever
  it changes a field. The API around it: `Dial::setMod` and `RuleSlider::setMod` (`nullptr`, the default, means no
  overlay; the widget keeps the pointer, so the overlay lives until `setMod(nullptr)` or the widget goes),
  `Dial::ringContains` (the annulus radius() + 2 to ringRadius() + 4) and `RuleSlider::bandContains`
  ({x, trackY() + 3, w, 8}).
  - Copying: the widget copies the overlay at `setMod()`, then again whenever `key` differs, where it re-reads its
    view: in `tick()` and the input calls (a press, a drag, a double-click, the wheel, keys, a11y actions). The copy is
    clamped to 0..1 (a NaN counts as 0) and each pair is put in order. `settled()` is false while a newer key waits.
  - Drawing: nothing while `routes` <= 0, and the frame is then the plain control's, primitive for primitive.
    Otherwise:
    - a 2 px band from lo to hi in the theme's `signal` (ink16 when `inert`). A band is never less than a 2 px mark,
      so a route at depth 0 is still seen.
    - the edited band in `accent` over it while `editing`.
    - the live value, when `liveValid` and not `inert`, as a live primitive, so fingerprints leave telemetry out.
  - Shapes: on a dial, the band is an arc at `ringRadius()` and the live value a disc of r 2.5. On a slider, the band
    runs at `trackY()` + 6 on the drawn track (the continuous part between a hybrid's end cells) and the live value is
    a 1 x 5 tick.
  - A11y: the description gains "modulated by <n> route(s)" (", no effect" when inert). The range in display units is
    the product's to add.
  - The hit tests are geometry only: the depth edit is the product's. The band's ink, the live value and the a11y
    clause follow `inert` alone, so a product marks inert the overlay of a locked, derived or n/a control (whose cursor
    is never `grab`).
- **Tags** (`funkgui/canvas/Tags.h`): `tags::dialTrack` (14), `dialArc`, `dialPointer`, `dialNotch`, `modBand` and
  `modDot` (19), dumped as `DIAL_TRACK`, `DIAL_ARC`, `DIAL_POINTER`, `DIAL_NOTCH`, `MOD_BAND` and `MOD_DOT` and
  appended to `kFunkGuiTagNames`.
- **Gallery**: two new sections, in `FunkGuiGalleryProbe`, the gallery app, the web gallery and the web host page.
  `dial` shows both sizes and every state, in the states rest, hover, drag, ghost, keys and refused. `modoverlay`
  shows dials and both slider sizes, in the states rest and editing.
- **Consumers:**
  - Tag names: the six names above now belong to FunkGui. A product that registers one of them for its own tag has the
    registration ignored, and that tag dumps as its number. FCompressor's `Tags.h` `static_assert` refuses such a
    name. FCompressor, HardwareReverb and FSynth use none of them. A loop over `kFunkGuiTagNames` sees 19 entries.
  - `RuleSlider` gains private members (its size changes; every consumer builds from source), and `RuleSlider.h` now
    includes `ModOverlay.h`. A slider with no overlay draws, ticks, settles, lists and sets the cursor as before.
  - With an overlay, a slider's cursor can be `grab` outside `contains()`: `bandContains()` reaches below the hit rect
    (1 px on a primary slider, 5 px on a secondary), and on a secondary slider the band and the live tick draw up to
    4 px below it. A Panel that routes depth drags tests `bandContains()` before `contains()`.
  - `Dial::key` and `RuleSlider::key` take Alt+Up/Down as value steps, as before, so a product handles its depth keys
    before them.
- No Apple-only or Linux-only file, and nothing under `src/gpu`, `src/juce`, `src/nojuce` or `src/web`. Run on macOS
  arm64 with and without JUCE, as wasm32 under node, and in Chrome on macOS: the `index`, `host` and `services` pages.
  The host page draws both new sections, WebGL within 1 per channel of SoftRaster. Linux x86-64: not run (waived,
  2026-10-15).

## v0.15.0 — 2026-10-15 · MINOR: curves, drag cursors, the clipboard read and paste, drags in steps, roles for graphs and tables, scope kinds

Golden impact: **none** on existing rows on macOS with JUCE and in the JUCE-free core, natively and as wasm32 under node
(every existing `fg.gallery.*`, `fg.shader.hash`, `fg.shader.web`, `fg.font.probe`, `fg.font.baked` and `fg.a11yline`
unchanged); Linux x86-64 with JUCE: not run (the run was waived for this tag on 2026-10-15; the Linux sources are
reviewed, not built). New rows: `fg.gallery.curves` (22, and 1 a11y line file, empty) and `fg.gallery.a11ytable` (82,
and 3 a11y line files), byte for byte the same files on macOS, natively without JUCE and as wasm32. New tests:
`fg.canvas.curves`, `fg.headless.press`, `fg.clipboard`, `fg.lineedit.paste`, `fg.a11y.roles`, `fg.announce`,
`fg.gallery.curves`, `fg.gallery.a11ytable` (JUCE-free: every preset, and wasm32 under node); `fg.editorhost.cursor`
(gpu; one name, a macOS file and a Linux file); `fg.a11ybridge.table` (gpu, macOS only). `fg.web.input` gains 4 rows,
`fg.harness.self` 49, `fg.golden.self` 26; `fg.gallery.live` (live, never in `verify`) gains the cases `curves` and
`a11ytable_open`. Additive, with the exceptions under **Consumers**: FCompressor a5fe769 passed its agent, agent-gui and
web gates against it unchanged. (FSynth card G1.)

- **Curves** (`funkgui/core/Flatten.h`; `Canvas::arc`, `arcDotted`, `cubic`): `geom::flattenCubic`, `arcSegments`,
  `flattenArc`, `cubicAt` and `distToPolyline`, pure functions with no state and no allocation, and the constants
  `geom::kFlattenDevicePx` (0.6), `kArcDevicePx` (0.1) and `kMaxCurvePoints` (129). `arc` and `cubic` flatten their
  curve at the frame's dpi to the chord error in device px given as their last argument (by default `kArcDevicePx`
  for `arc`, `kFlattenDevicePx` for `cubic`), at most 128 pieces a call; a tolerance that is not > 0 records nothing.
  `arcDotted` takes no tolerance: a round dot every `stepPx` of arc length from `a0` (a dot) towards `a1` (none), each
  centred on the circle itself. All three record capsule segments through `polyline()`: no new primitive, shader or
  dump field, and the colour must be opaque (`premix()` it). Sines, cosines and the arc cosine are taken in double and
  rounded to float once, so macOS and wasm32 record the same points (the new rows above); Linux: not run (waived).
- **Cursors** `grab`, `grabbing`, `copy`, `notAllowed`, appended to `funkgui::Cursor` (the first five keep their
  numbers). `EditorHost`: JUCE's dragging hand for `grab` and its copy cursor for `copy`; on macOS the system's closed
  hand and not-allowed sign, made once per process while any editor lives; **on Linux `grabbing` is the same hand as
  `grab` and `notAllowed` the normal arrow** (JUCE reaches neither there), so a refusal must also show in what is
  drawn. `WebHost`: the CSS cursors `grab`, `grabbing`, `copy`, `not-allowed`. `HeadlessHost::cursor()` reports the
  Panel's.
- **`HostServices::clipboardText()`**, the read beside `copyText` (synchronous, message thread; empty when the
  clipboard holds no text): `EditorHost` reads `juce::SystemClipboard` (on Linux the X11 CLIPBOARD selection, then
  PRIMARY); `HeadlessHost` reads an in-memory clipboard that `setClipboard()` and `copyText()` fill; **`WebHost` and
  the default read empty**, so a paste on a web host inserts nothing. No `hostservice` bit; `services()` is unchanged.
  `text::LineEdit::paste(text, maxLength)` inserts the text at the caret, line breaks and tabs as spaces and the rest
  made printable as `printable()` does, cut to `maxLength`; while the buffer is all selected it replaces it; nothing
  inserted returns false and changes nothing. `key()` never pastes: the Panel calls `paste` with `clipboardText()` on
  its command-V chord.
- **`HeadlessHost::press`, `moveTo`, `release`**: a drag in steps, so a probe can draw a frame half-way; together they
  send `drag()`'s events bit for bit. Also `pressed()`, `pointer()`, `dropFiles(paths, x, y)` (EditorHost's file-drag
  sequence; `log.drops`), `setClipboard()` and `cursor()`. `click()`, `doubleClick()` and `drag()` release a press left
  open before their own events.
- **Accessibility for graphs and tables**: six roles as constants of `A11yRole`, `funkgui::a11yrole::{group, list,
  table, row, cell, editableText}` (values 10 to 15; not enumerators, so a consumer's switch over the ten enumerators
  still compiles: compare them with `==`), and `A11yItem::rows`, `cols`, `row`, `col` (appended), which `a11yDumpLine`
  prints only when set, so no existing dump line moves. `HostServices::announce(text, priority)`
  (`HostServices::Announce::{low, medium, high}`, default `medium`) and `HostServices::a11yFocus(itemId)` (0 clears):
  `EditorHost` posts the announcement through `juce::AccessibilityHandler::postAnnouncement` (nothing without an
  assistive client) and gives the item's bridge child JUCE's accessibility focus, keeping it as the focus target
  across bridge syncs until the screen reader moves elsewhere or the item goes; `HeadlessHost` logs both
  (`log.announcements`, `log.a11yFocusId`, `log.a11yFocusCalls`); `WebHost` and the default do nothing. On Linux the
  same JUCE calls run and nothing is spoken or heard (JUCE 8.0.4 has no native accessibility there). `A11yBridge`: the
  six JUCE roles, a table interface over the item's `rows` and `cols` with the rows and cells listed, a cell interface
  on a table's rows and cells, a read-only text value on every `editableText` item (an empty one too, so typing keeps
  its handler), and `handlerEpoch(id)`.
- **Harness `--kind <kind>`** and `golden.py` kinds: a Mode probe's scope becomes `<kind>/<mode>` for its goldens,
  overlays, sidecars and candidates; without the flag it is `modes/<mode>` as before, and nothing moves. A kind is
  `[a-z][a-z0-9]{0,15}` and never `global`; `--kind` on a probe without a mode is a harness error. With the flag the
  results and the RESULT line gain `"kind"` directly after `"ms"`; the results file is still `<probe>.<mode>.json`.
  `golden.py` reads results without `"kind"` as `modes`, takes `--only` globs such as `<kind>/*/<probe>`, and `adopt`
  refuses a candidate whose results were written for another scope, and any scope that is not `global` or
  `<kind>/<key>`.
- **Consumers:** a `switch` over `funkgui::Cursor` that names the five v0.14.0 values and has no `default` now fails
  `-Wswitch` under `-Werror` (FCompressor and HardwareReverb have none). `Probe::note("kind", …)` is now a harness
  error, as for the other standard members. A `HostServices` that forwards to another (FCompressor's
  `Panel::HostProxy`) must forward `clipboardText`, `announce` and `a11yFocus`, or its Panel gets the defaults (an
  empty clipboard, nothing spoken or focused). `EditorHost` and `HeadlessHost` override `announce` without the default
  priority: call it through `HostServices&` or pass the priority.
- Apple-only files: `src/gpu/Cursors.mm`, `test/unit/editorhost_cursor.mm`, `test/unit/a11ybridge_table.mm`.
  Linux-only: `src/gpu/linux/Cursors.cpp`, `test/unit/editorhost_cursor_linux.cpp`. Run on macOS arm64 with and
  without JUCE, as wasm32 under node, and in Chrome on macOS (the `index`, `host` and `services` pages, which draw both
  new sections); Linux x86-64: not run (waived, 2026-10-15).

## v0.14.0 — 2026-10-02 · MINOR: a hook before each tick of a web host

Golden impact: **none**. No new test: `fg.web.host` (the `web` preset, live) gains 15 claims. Additive: nothing a JUCE
build compiles changes. (FCompressor ADR-93, web Sprint D.)

- **`WebHostConfig::beforeTick`** (`funkgui/web/WebHost.h`): a function `WebHost::frame()` calls once in every frame
  that ticks the Panel, just before `Panel::tick`, so the tick sees what the hook brought in the same frame. It follows
  the host's cadence (60 Hz at full rate, 12 Hz idle); a frame that ticks without drawing calls it; a frame of a hidden
  document, which ticks nothing, does not; the 10 Hz idle timer, input events and the destructor never call it, and
  the clock calls nothing after `stop()`. It runs inside the frame (a `frame()` from it is refused) and must not stop
  or destroy the host. Empty, the default, is nothing. FCompressor's editor module pulls its telemetry from the
  AudioWorklet's engine here.

## v0.13.0 — 2026-10-01 · MINOR: a web host

Golden impact: **none**. New tests: `fg.web.input`, `fg.web.clock`, `fg.web.prefs` (JUCE-free: every preset, and
wasm32 under node); `fg.web.host` and `fg.web.services` (the `web` preset, live: a browser, like `fg.web.page`). All
additive: nothing a JUCE build compiles changes. (FCompressor ADR-93, web Sprint C.)

- **`WebHost`** (`funkgui/web/WebHost.h`, `FunkGui::web`): `EditorHost`'s counterpart on a canvas, over a `Panel&` and
  one `WebGlSink`. `EditorHost`'s frame order on single-shot `requestAnimationFrame` (60 Hz at full rate, 12 Hz idle,
  a frame at the next vsync after input, nothing while the document is hidden) and a 10 Hz `Panel::idle`. The canvas
  has the zoomed CSS size and a drawing buffer of that times the device pixel ratio; dpi = physical height / logical
  height; the zoom is fitted to the window less the config's margins (the smallest step when nothing fits). Its own
  DOM listeners: pointer capture, fractional coordinates, JUCE's modifiers (off Apple platforms Ctrl is the command
  key and sets both flags), the popup rule, click counts, up-then-doubleClick, the wheel in JUCE's units,
  `EditorHost`'s key table; `preventDefault` only for what the Panel consumed. A press whose release never reaches
  the page (capture lost, the document hidden) is ended. `services()` = menus | clipboard: no file chooser, no IME, no
  file drops, no accessibility mirror, no pointer lock. `commandKeyIsMeta()` is the browser's platform. The capture
  pins come from `WebHostConfig`, not the environment.
- **`web/WebInput.h`, `web/WebClock.h`**: those rules as plain header-only C++ (the conversions, the click counter,
  the frame cadence, the zoom fit), tested natively and under node.
- **Web services** (behind `WebHost`): a popup menu as DOM elements (`role=menu`; items, ticks, separators, disabled
  items) in the request's Theme and the bundled face, with the native menu's metrics (`MenuLook` over JUCE's
  `LookAndFeel_V4`: a 9.3 px em, 18 px rows), placed beside the anchor as JUCE places a `PopupMenu` and kept inside
  the window. A click, Up/Down and Return or Space, or a release with the opening button held, choose; a press
  outside, Escape, the window's blur or resize, or a scroll that moves the canvas dismiss; a press on the canvas that
  dismisses the menu goes no further, as natively. Every `HostServices` callback rule holds, and nothing stays in the
  document. `copyText` is `navigator.clipboard.writeText` (inside a user's gesture) with a fallback.
- **`web/WebPrefs.h`**: `installLocalStoragePrefs(keyPrefix)`, a `UiPreferences` backend over localStorage with an
  in-memory mirror (`WebPrefsBackend`, `WebStorage`); a write the browser refuses is kept for the page's life. Call it
  before the Panel is made.
- **`tools/GalleryWeb`**: the gallery as a web page over `WebHost` (`?section=`, `?theme=`, `?zoom=`, `?dt=`,
  `?scale=`). `tools/web/check-page.mjs --page <stem>` runs a page of `test/web`; a failure raised by a page's own
  error hooks is part of its verdict.
- **Known differences from a native host:** Chrome gives no scroll-direction flag, so under natural scrolling a value
  control turns the other way than natively on a Mac; a notched mouse wheel arrives in pixels and moves a stepped
  control about two detents. Only Chrome on macOS has been run.

## v0.12.0 — 2026-10-01 · MINOR: FunkGui without JUCE, host services, a WebGL2 sink

Golden impact: **none** on existing rows (no row moves on macOS or Linux with JUCE; the JUCE-free configurations run
the same rows against the same goldens). New rows: `fg.shader.web` (4) and `fg.gallery.services` (275, and 11 a11y
line files). New tests: `fg.font.blob`, `fg.font.baked` (macOS), `fg.prefs.backend`, `fg.host.services` (JUCE-free:
also `nojuce` and wasm32), `fg.host.services.editor` (gpu), `fg.host.services.live` (live), `fg.shader.web`,
`fg.gallery.services`, and `fg.web.page` (the `web` preset, live: a browser). All additive: a consumer that changes
nothing builds and behaves as with v0.11.1. (FCompressor ADR-93, web Sprints A and B.)

**The core without JUCE**

- **`FUNKGUI_WITH_JUCE`** (CMake option, default ON: nothing changes). OFF gives a `FunkGui::core` with no JUCE under
  it, for a host that is not a JUCE plug-in (the browser). `FunkGui::gpu` and `FunkGui::presets` need JUCE and are not
  defined there. Sources that need JUCE live in `src/juce/`, their counterparts in `src/nojuce/`. Consumers read
  `FUNKGUI_HAS_JUCE` (`funkgui/core/HasJuce.h`), an interface definition of `FunkGui::core` and `FunkGui::harness`.
- **The font atlas, baked ahead.** `FontAtlasSdf::serialise()` and `load()`; `fonts/FunkGuiAtlas-macos.bin` is the
  committed bake of the bundled face on macOS (`tools/AtlasBlob.cpp` writes it; `fg.font.baked` holds it to a fresh
  bake bit for bit). A JUCE-free build loads it, since it has no JUCE to rasterise glyphs.
- **Preferences behind a storage backend:** `UiPreferences::Backend`, `setBackend()`, `memoryBackend()`. With JUCE
  the default backend is the same properties file as before, read the same way (the theme still reads as `atoi`
  did). `file()` and `defaultFile()` exist only with JUCE.
- **`HeadlessGuiScope`** (`funkgui/panel/HeadlessGuiScope.h`): what a headless test or tool holds before it draws:
  JUCE's GUI initialiser with JUCE, nothing without, so the same source builds in both configurations.
- **Emscripten:** `CLocale` has a branch for it, the Harness knows `--arch wasm32`, and FunkGui's own `web` preset
  builds the JUCE-free tests as wasm32 and runs them under node. The `nojuce` preset is the same core natively, so the
  option stays honest on every gate.

**Host services**

- **`HostServices`** gains a popup menu, a file chooser and the clipboard as plain calls, so a Panel needs no JUCE and
  no `ownerComponent()` for them: `services()` (a mask of `hostservice::menus | fileChooser | clipboard`),
  `showMenu(MenuRequest, MenuCallback)`, `dismissMenus()`, `chooseFiles(FileRequest, FilesCallback)`, `copyText(utf8)`
  and `commandKeyIsMeta()`. Not pure: a host written before them compiles and refuses. A callback runs on the message
  thread, at most once, never inside the call that took it, and never after `dismissMenus()`, after the host has let
  go of the Panel or after the host is destroyed; a second request replaces the first of its kind. A menu is flat
  (items, ticks, separators); a request with no item that is not a separator is refused. A Panel must not call a
  service from its destructor.
- **`EditorHost`** serves all three over JUCE: a `juce::PopupMenu` in a `MenuLook` of the request's Theme, anchored
  under the UI zoom; a native `juce::FileChooser` on the editor, starting in Documents; `juce::SystemClipboard`. A
  save's path ends in the pattern's extension. `ownerComponent()` stays.
- **`HeadlessHost`** reports every service, logs each call (`log.menuRequests`, `menuDismissals`, `fileRequests`,
  `copies`, `lastMenu`, `lastFiles`, `lastCopy`) and holds a menu or chooser pending until the test answers it:
  `pendingMenu()`, `pendingFiles()`, `chooseMenuItem(id | label)`, `cancelMenu()`, `returnFiles(paths)`,
  `cancelFiles()`, `setCommandKeyIsMeta()`. A Panel that calls no service draws, ticks and logs as before.
- The gallery app has a `services` section to try the JUCE side by hand.

**`FunkGui::web`: a WebGL2 sink**

- **`WebGlSink`** (`funkgui/web/WebGlSink.h`, Emscripten only): `BgfxSink`'s contract on WebGL2. One draw call from
  `funkgui::expand`, one program, the R8 atlas, its own context on a canvas named by a selector (no alpha, antialias,
  depth or stencil). It reports failure instead of aborting, rebuilds its program, buffer and texture after a context
  loss, and refuses a canvas that already has a sink (a replacement is constructed after the old sink is destroyed).
- **The shader text.** `FunkGuiShaderText` generates `<funkgui/shaders/ui.es300.h>` (GLSL ES 3.00) from `shaders/*.sc`
  with CMake alone, in every configuration; `fg.shader.web` pins it, the same on every host.
- **Clips and the fill rule.** A hard edge that passes through device pixel centres in y is filled one row further down
  by WebGL than by SoftRaster and the native sinks. Put clip edges on device pixels with `Canvas::snapX`/`snapY`
  (`Canvas::pushClip`'s comment says so now): whole logical px are not enough once dpi is physical height over logical
  height.
- **The browser check:** `test/web` and `tools/web/check-page.mjs` (CTest `fg.web.page`). Against SoftRaster in Chrome
  154 on this Mac: ANGLE Metal differs by at most 1 per channel; SwiftShader by at most 8, with at most 5.1 ‰ of a
  frame's samples over 2. A forced context loss and restore gives the same frames byte for byte.

## v0.11.1 — 2026-10-01 · PATCH: the SQLite target name under CMake before 4.3

Golden impact: **none**.

- `FunkPresets` linked `SQLite3::SQLite3`, which CMake's FindSQLite3 defines only from 4.3; up to 4.2 the target is
  `SQLite::SQLite3` (kept as a deprecated alias since). FunkGui asks for CMake 3.30, so a Linux configure with CMake
  3.30 to 4.2 failed to generate (FCompressor's first Linux CI run: Ubuntu 24.04, CMake 3.31.6). It now links whichever
  the running CMake defines. macOS and CMake 4.3 or later are unchanged.

## v0.11.0 — 2026-10-01 · MINOR: Linux

Golden impact: **none on macOS** (no macOS row moves; `fg.shader.hash` gains four SPIR-V rows, the same on every host).
New: `fg.font.probe-linux` and `fg.smoke.gpu` (Linux), each on Linux only. Linux x86-64 runs every other `fg` test
against the same goldens as macOS. (FCompressor ADR-92.)

- **The GPU layer on Linux:** bgfx on **Vulkan** into an X11 child window of JUCE's peer (`src/gpu/linux/`). The view
  is created on JUCE's display connection through JUCE's own dynamically loaded Xlib, selects no events (every event
  reaches JUCE's peer, as with JUCE's OpenGL child window), and is placed and sized in device pixels at the drawable's
  scale. JUCE's peers are X11 windows, so a Wayland desktop runs the editor through XWayland, like every JUCE plug-in.
  Vulkan only: bgfx's OpenGL path (EGL) aborts the process on any initialisation failure, its Vulkan path fails softly
  into `EditorHost`'s fallback screen. `BgfxContext` asks bgfx for Vulkan without its renderer fallback (with it, a
  failed Vulkan went on to that OpenGL path and then to Noop, so init never failed), and on every platform an init
  that came up on another renderer than the shaders' counts as failed. There is no display link on Linux: `FramePump` runs on its timer.
- **API (additive):** `nativeDisplay()` (bgfx's `PlatformData::ndt`: JUCE's X11 `Display*` on Linux, nullptr on macOS)
  and `setRenderViewScale(view, scale)` (the scale `EditorHost` sizes the drawable at, so on Linux the X window, the
  swapchain and the drawable agree even under a `UI_SCALE` override; nothing on macOS) in `gpu/NativeSurface.h`;
  `funkgui/core/CLocale.h` (`strtofC`, `strtolC`, `snprintfC`, `fprintfC`: C-locale number text on macOS and Linux,
  replacing direct calls to xlocale's `*_l` functions with a null `locale_t`, which is Apple's alone).
- **Shaders:** `FunkGuiShaders` compiles every profile on every host (`<name>.mtl.h` and `<name>.spv.h`). shaderc's
  output depends on the pinned bgfx only: the Metal pair compiled on Linux is the macOS golden byte for byte.
- **Storage on Linux:** `UiPreferences` in `~/.config/<PREFS_FOLDER>/preferences.settings` and `PresetStore` in
  `~/.config/<product>/Presets.db`, not JUCE's defaults (`~/<folder>/` and `~/.config/Application Support/`). The
  `XDG_CONFIG_HOME` variable is not read yet: JUCE 8.0.4 resolves the directory from `user-dirs.dirs`, never from the
  environment. The preset keys' fold uses GLib (full Unicode case fold, diacritics, width, NFC),
  the counterpart of CoreFoundation's, instead of the ASCII-only fallback.
- **Build:** configure accepts `FUNKGUI_WITH_BGFX` on Linux; bgfx is fetched without its Wayland backend (no
  `libwayland-egl` dependency) and compiled with `-w` there. Top-level builds default to Clang on Linux, turn off C++20
  module scanning, and apply `cmake/FunkGuiPlatform.cmake`: upstream Clang rejects the layout constructor template in
  JUCE 8.0.4's `juce_AudioPluginInstance.h`, so where it does, `-fdelayed-template-parsing` (and the silencing of its
  C++20 deprecation warning). `funkgui_add_font` copies the licences into the VST3 bundle's `Contents/Resources` and
  beside other executables at PRE_LINK on Linux. Tests: `*.mm` and `*_apple.cpp` register on Apple only, `*_linux.cpp`
  on Linux only; `fg.headers` skips the compiler's own include directories and takes `--extra-flag`.
- **Keys:** `EditorHost` delivers a chord whose text is a control character as its key code (`Key::character`, `ch`
  the key), as it already does for a chord with no text: X11 reports Ctrl-Z, the command chord on Linux, as 0x1A, so a
  Panel that tests `mods.cmd` and `ch == 'z'` sees it. `mods.cmd` and `mods.ctrl` are both set there (JUCE's command
  modifier is Ctrl off macOS).
- **Tools:** the gallery app puts its Section menu in the window on Linux; `PrefsCheck`, `fg.presets.store` and
  `fg.font.probe` know each platform's paths and atlas.

## v0.10.0 — 2026-09-30 · MINOR: the animation speed

Golden impact: **none** (the default scale is 1, which is bit for bit the eases as they were; every `fg` golden is
unchanged). `fg.ease` gains 12 spec rows.

- `ease::setTimeScale(float)` / `ease::timeScale()`: every tau that `ease::toward`, `hover` and `shown` take (and so
  every widget and `DwellSelector` / `ScreenFader`, which ease through them) is multiplied by it. 0 is no animation:
  each ease lands on its target in one call, as tau <= 0 always did. 2 is twice as slow. One value for the process,
  set on the message thread by the product from a machine-wide preference; values outside 0 … 8 (a NaN, a negative)
  are taken as 1. Only these eases read it, so meters, clocks and dwells keep their own time. (FCompressor ADR-90: an
  ANIMATION slider in the settings screen, whose fastest setting is none.)

## v0.9.0 — 2026-09-28 · MINOR: Canvas clipping

Golden impact: **none** (additive API; nothing records a clip unless it asks for one, and every `fg` golden is
unchanged). New spec-only test `fg.canvas.clip`.

- `Canvas::pushClip(const Rect&)` / `popClip()`, `Canvas::ClipScope` and `clipDepth()`: every primitive recorded
  between a push and its pop is cropped to the rectangle (intersected with the enclosing clips). The quad is cut at
  the rectangle and its local coordinates (a glyph's atlas uvs) are interpolated to the new corners, so each sample
  inside draws as the uncropped primitive's did; a primitive wholly outside is dropped, one wholly inside is kept bit
  for bit. It is done on the CPU at `popClip()`: `PrimList`, the dump, fingerprints, `SoftRaster` and `BgfxSink` see
  ordinary primitives, and no shader, vertex layout or dump format changes. Nested up to `Canvas::kMaxClips` (8);
  deeper pushes are ignored with their pops; `begin()` drops clips left open and `end()` closes them. Axis records
  are never clipped. The cut is a hard edge, so a caller puts it on a device px. (FCompressor ADR-84: smooth,
  pixel-exact scrolling of the preset browser.)
- `fg.canvas.clip`: a scene of every kind rasterised with and without a clip through all of it at dpi 1 and 2,
  supersample 1 and 2, is identical inside the clip and the clear colour outside; kept, dropped and cut primitives;
  nesting; the depth rules; `ClipScope`.

## v0.8.1 — 2026-09-25 · PATCH: golden.py lines-only probes; FunkPresets on Windows

Golden impact: **none** (tooling and Windows link only; no source a product compiles on macOS changed).

- **Fix:** `tools/golden.py` attributed the `.lines` sidecars of a probe that has no `.txt` by the file name's last
  dot, so a key holding dots (FCompressor `ui.a11y.chars.colour`) created a phantom probe and `adopt` refused the
  real one as stale. The probe's name now comes from the build's results. Self-test rows `discover.lines_only_dotted`
  and `adopt.lines_only_dotted` catch the old behaviour.
- FunkPresets links Windows' own SQLite (`winsqlite3`, `Normaliz`, `FUNKGUI_WINSQLITE=1`) instead of
  `find_package(SQLite3)` on Windows, as HR's preset layer did (from HR's migration phase 2). Untested on Windows here.

## v0.8.0 — 2026-09-24 · S11: FunkPresets (G8), UI zoom (G7c)

Golden impact: **new** `fg.gallery.zoom`; no existing golden moved (every `fg` golden, `fg.gallery.live` and the
legacy-hr parity are unchanged). New spec-only tests `fg.presets.{store,file,hooks}`. All additive (MINOR).

### FunkPresets (card G8)

- `FunkGui::presets` now has sources: HR's preset layer (S11.L1 snapshot, HR 34cb23b; SEED.tsv) generalised per
  FCompressor 01 §9.2; SQLite3 from the SDK; no GUI dependency.
- `ProductConfig{productName, fileExtension, xmlRoot, dbEnvVar}` + `isValid()`; `Attribute`, `Preset::{attributes, attr,
  setAttr}`.
- `PresetHooks{isPresetParameter, beginApply, applyBefore, onApplied, captureExtra, findFactory, initialPreset,
  mixParameter}`; `PresetManager(apvts, hooks)`: begin → before → values → identity → onApplied; `<PRESET>` state
  carries `ATTR`.
- `PresetStore(const ProductConfig&)`: Application Support/<productName>/Presets.db or `$<dbEnvVar>`; schema v2
  (attributes; min_reader 1); WAL, in-memory fallback, corrupt files set aside; read-only older files migrated in memory.
- `PresetFile::{toXmlString, fromXmlString, write, read}(config, …)`: `<xmlRoot plugin=productName>` with `ATTR` + `PARAM`;
  tags and timestamps never exported.
- Removed: `FactoryPresets.*` (product data). `Platform.h`/`Sqlite.h` private; `FUNKGUI_WINSQLITE` replaces
  `HRVB_WINSQLITE`.
- Tests: `fg.presets.store`, `fg.presets.file`, `fg.presets.hooks` (new `FUNKGUI_TEST` value `links=presets`).

### UI zoom (card G7c; FCompressor ADR-68, which revises ADR-06's "one `setSize`")

- **UI zoom in `EditorHost`**: one machine-wide preference scales the whole panel uniformly while the Panel keeps its
  logical size W × H and draws, hit-tests and lists accessibility in its own px. At an effective zoom z the editor is
  round(W·z) × round(H·z); the drawable is sized at z × backing scale and the frame's `dpi` is that product, so pixel
  snapping (hairlines, text) lands on device px at the effective scale. Canvas, PrimList, dump v2 and fingerprints stay
  logical. Pointer, wheel, drag and file-drag positions reach the Panel divided by z; `showParamMenu` positions are
  multiplied back; `A11yBridge` children are placed at z × their items.
- `EditorConfig::{zoomSteps, defaultZoomPercent, zoomPrefKey}` (defaults: no steps = no zoom, 100, not persisted).
  FCompressor passes `{100, 125, 150, 175}`, `125`, `"uiZoom"` (UF1b); HardwareReverb passes nothing.
- `HostServices::zoomPercent()` (default 100), `setZoomPercent(int)` (default no-op), `zoomSteps()` (default empty
  `std::span<const int>`). `EditorHost` validates the step, writes the preference (`UiPreferences::setInt`), answers at
  once and resizes at the start of the next frame (`setSize`; the host resizes its window; the render view and
  drawable follow before that frame is recorded and submitted); every open editor follows the preferences revision,
  like the theme. A missing, damaged or unlisted preference reads as the default.
- Fit: a window larger than the user area of the editor's display is drawn at the largest step that fits; the
  preference is kept. `EditorHost::Diagnostics::zoomPercent` reports the effective zoom.
- `HostServices::zoomFits(percent)` (lead; default true): whether choosing that step would draw at it, so a ZOOM
  control can mark the steps the current display cannot show (EditorHost: a listed step that fits, or any step under
  a pin; `HeadlessHost::setZoomFitLimit` simulates a display).
- Capture: `CaptureConfig::uiZoom` (`<PREFIX>UI_ZOOM=<percent>`, 25–400) pins the zoom (not persisted, not fitted);
  under `CANVAS_DUMP` the zoom is 100 % unless `UI_ZOOM` is set, so captures and `gui-live` are unchanged.
- `A11yBridge::setScale/scale`; `HeadlessHost::setZoom(steps, percent)` and `Log::zooms` (HeadlessHost stays logical:
  it only answers the three calls, for a Panel's ZOOM control).
- Gallery: section `zoom` (ZOOM cells over the host's steps, a readout, density samples); `FunkGuiGalleryApp` now has
  steps 100/125/150/175 (default 100, preference `uiZoom`), so the section resizes its window live.
- Tests `fg.editorhost.zoom` (gpu), `fg.editorhost.zoom.live` (gpu, live), `fg.gallery.zoom`; new
  `fg.editorhost.headless` rows.

### Fix (lead, from the HardwareReverb migration)

- `funkgui_framerender --legacy-hr`: the six count rows (`layout.static_count`, `text_count`, `rank_strokes`,
  `segments`, `view_w`, `view_h`) declare `abs:0`, as HR's goldens hold them, instead of `exact`; `--check` against
  HR's unedited goldens now passes. No FunkGui golden holds these rows.

## v0.7.1 — 2026-09-24 · S11: EditorHost follows ancestor moves; theme index, file drags, owner component

Golden impact: **none** (no drawing changed; every existing `fg` golden and `fg.gallery.live` unchanged). Card G7b.
All additive: every new virtual has a default, so a Panel or host written against v0.7.0 compiles and behaves as before.

- **Fix:** `EditorHost` keeps its render view on the editor when an *ancestor* moves inside the same window (a
  `juce::ComponentMovementWatcher` on the editor). JUCE's Standalone lays its content out under the title bar after the
  view attaches, which left the Metal view 27 px too high. Products can delete their own watchers (FCompressor U7's
  `Editor::AncestorWatcher`). Test `fg.editorhost.follow` (label `live`).
- `HostServices::themeIndex()` (default 0): the index of the Theme the next `draw()` receives — `EditorHost`: the
  `UI_THEME` override, else `UiPreferences::theme()`, so a theme cell's click reads the new index at once and the next
  frame ticks and draws with it; `HeadlessHost`: its constructor's index. Replaces matching the Theme's colours.
- `HostServices::ownerComponent()` (default `nullptr`): the `juce::Component` to anchor a `PopupMenu` or parent a
  `FileChooser` — `EditorHost` returns itself, `HeadlessHost` `nullptr`. Replaces product-side `setOwner()`.
- `Panel::filesDragEnter(paths, x, y)`, `filesDragMove(x, y)`, `filesDragExit()` (defaults ignore them): `EditorHost`
  now overrides JUCE's `fileDragEnter/Move/Exit` and forwards them like the drop (no exit follows a drop).
- Tests `fg.editorhost.headless` (core), `fg.editorhost.api` (gpu), `fg.editorhost.follow` (gpu, live).

## v0.7.0 — 2026-09-24 · S8: EditorHost, GPU sink, runtime ObjC names, live parity

Golden impact: **none** (35/35 `fg`; `fg.gallery.live` proves a live Metal capture's geometry, text and a11y hashes equal
the headless ones for `primitives`, `area`, `ruleslider`, a key-replay case and an overflow case). Card G7.

- `EditorHost` (surface lifecycle, fallback screen, retry, backing scale, `FramePump` client, diagnostics incl. the
  transient-buffer overflow counter; `CaptureConfig` read once from `<PREFIX>` env; fixed-dt capture; teardown order),
  `EditorConfig` (+ `beginBatch`/`endBatch`; size 0 = the Panel's).
- `A11yBridge` (VoiceOver tree from the Panel's a11y model) — the planned v0.7.1 split is not needed.
- `BgfxSink::submit` over `expand()`; `BgfxContext::configure()` (atlas from `FontService`, 32 MiB transient buffer).
- Objective-C classes registered at runtime as `juce::ObjCClass` under `<PREFIX>RenderView_…` / `<PREFIX>DisplayLinkTarget_…`
  with randomised suffixes (`fg.objc.names`), so two consumers in one host never collide.
- **Removed:** the snapshot `SdfCanvas` (the recorder `Canvas` + `BgfxSink` replace it).
- `tools/GalleryApp` (plain JUCE app hosting `GalleryPanel`), `tools/capture-frame.sh <app> <out.dump> <ENV_PREFIX>`.

## v0.6.0 — 2026-09-23 · S5: cell widgets and UI utilities

Golden impact: **new** `fg.gallery.{segmented,latch,theme,hint,dwell,lineedit}`; no existing golden moved
(`fg.prefs.check` unchanged: new int keys are more `<VALUE>` elements in the same file). Card G6.

- `SegmentedSelector` with `CellText`, `ParamCells` (choice parameter), `PrefCells` (int preference); `CellModel::help`;
  `SegmentedSelector::{settled,setSpokenTitle,bounds}`.
- `LatchToggle` (+ `settled`, `reason`) and `ParamToggle`; `ThemeCells`; `HintLine` (+ `remaining`, `alpha`, `kCut`).
- `DwellSelector` (+ `pinned`, `held`, `dwellLeft`) and `ScreenFader` (fixed dt, `kScreenFadeTau`).
- `LiveFeed<Frame>` + `LiveState` (staleness rule).
- `UiPreferences::{getInt,setInt,file,defaultFile}` (per-product folder, Q7); `reload()` bumps the revision on any key.
- `MenuLook` (+ `setTheme`), `text::LineEdit` (+ `set`), `text::printable` overloads.
- Tests `fg.livefeed`, `fg.lineedit`, `fg.dwell`; new `fg.prefs.check` rows.

## v0.5.0 — 2026-09-23 · S4: RuleSlider, AttachedWord, FocusRing

Golden impact: **new** `fg.gallery.{ruleslider,word,focusring}`; no existing golden moved. Card G5.

- `RuleSlider`: live / stepped / locked / derived / n/a states, hybrid end cells, rename / `+` / `~` / clamped markers,
  detent ticks with the adjacent-pair label fit rule (`detentLabelsFit`, shared with products' text-fit lints),
  index-space accessibility (0…n−1, step 1), arrows and PageUp/Down move one detent, wheel accumulation
  (`kWheelNotch` 0.10), drags land on detents, locked/derived/n/a refuse writes. Additive API: `pointerMove`,
  `pointerExit`, `settled`, `detentLabelsDrawn`, `kWheelNotch`, `kEndCell`, `kEndGap`.
- `AttachedWord` with `WordModel : ToggleModel` (`visible()`): hidden when n/a, disabled with its reason when locked.
- `FocusRing`. Test `fg.ruleslider.input` (201 spec rows).

## v0.4.0 — 2026-09-23 · S3: shapes, AREA shader, SoftRaster, FrameRender CLI, glyphs

Golden impact: **atlas** (`fg.font.probe` re-blessed: 10 glyphs appended via `Glyphs.def`; ASCII and HR's nine keep
their UVs, so `fg.gallery.primitives` is unchanged) and **shader** (`fg.shader.hash`: range-classified branch chain +
`KIND_AREA`; kinds 0–2 maths unchanged). New goldens `fg.gallery.area`, `fg.gallery.glyphs`. Card G4.

- `Canvas`: `area`, `areaStrip`, `polyline`, `disc`, `dotted`, `axis` (`src/canvas/CanvasShapes.cpp`).
- `shaders/fs_ui.sc`: `KIND_AREA = 3` with edge-stroke flags; `SoftRaster` CPU mirror in the same commit (flag decode
  proven equal for flags 0–7; kinds 0–2 differ from HR's FrameRender maths by 0 per channel).
- `HeadlessHost::writePng()` wired to SoftRaster. `funkgui_framerender`: `<dump> <png> [ss]`, `--fingerprint`, `--check`,
  `--legacy-hr`.
- Glyphs: `include/funkgui/text/Glyphs.def` (append-only) feeds `FontAtlasSdf::kExtraChars` (+10: µ − … ≤ ≥ ≈ Δ — • ←);
  subset regenerated reproducibly by `tools/subset-font.sh` (fonttools 4.65.0), proven equal to upstream by FontProbe.
- Test fixtures for "missing glyph" now use U+2206/U+21BA (absent upstream).

## v0.3.0 — 2026-09-23 · S2: recorder, dump v2, fingerprint, HeadlessHost, gallery

Golden impact: **new** `fg.gallery.primitives` (149 rows). Card G3. Spike passed: the recorder's vertex expansion is
bit-identical to HardwareReverb's `SdfCanvas` for every rrect/hairline/segment/text case at dpi 1, 1.5, 2.

- `Canvas` recorder (HR primitive maths byte-identical), tag/live scopes, dump v2 write/parse (reads HR v1 dumps; strict
  parser, C locale), `Fingerprint` (skips live prims, colours, tags and text gamma), `FontService` (CPU bake;
  `atlasHash()` equals FontProbe's), bgfx-free `expand()` (HR's a,b,c,a,c,d order).
- `HeadlessHost`: fixed dt, `settle()` (returns maxFrames+1 when it never settles), key/drag/wheel replay, host-call log,
  `writeDump`. `writePng()` returns false until SoftRaster (G4).
- Gallery: `GalleryPanel` with self-registering `gallery::Section`s and `FunkGuiGalleryProbe` (`--section`, scripted
  states, dpi 1/2, theme invariance, a11y lines); each widget card adds `fg.gallery.<section>`.
- Tests: `fg.canvas.parity`, `fg.canvas.expansion`, `fg.headless.settle`, `fg.gallery.primitives`.

## v0.2.0 — 2026-09-23 · S1: public UI API (FZ1) and core utilities

Golden impact: **none** (`fg.font.probe`, `fg.shader.hash` unchanged). Card G2.

- Public headers frozen at FZ1 (public declarations only; private sections marked provisional may grow in G3–G7):
  `core/{Geometry,Ease,Format}`, `text/{TextStyle,FontService,TextFit}`, `canvas/{Prim (84 B),PrimList,Canvas,Tags,
  Axis,Fingerprint,SoftRaster,Expand (Vtx 64 B)}`, `panel/{Input,Panel,HostServices,CaptureConfig,HeadlessHost}`,
  `params/{ParamPort,GestureController,JuceParamPort}`, `widgets/*` (9), `a11y/A11yItem`.
- Implemented: `GestureController` (begin/set/end, drag, wheel, `tapMany` bracketed by `HostServices::beginBatch/
  endBatch`), `JuceParamPort`, `ease`, `fmt` (U+2212), `text::width/fits/fitEllipsis`, `a11yDumpLine`,
  `FontAtlasSdf::baked()`.
- `Theme::ice` renamed `signal` (values bit-identical); `Col::fade/premix`; `TypeScale` via `text/TextStyle.h` (now
  standalone and covered by `fg.headers`).
- Tests: `fg.gesture`, `fg.paramport`, `fg.textfit`, `fg.format`, `fg.ease`, `fg.a11yline` (spec rows only).

## v0.1.0 — 2026-09-23 · S0: build system, tools on Harness v2, GPU build chain, review fixes

First tag FCompressor consumes. Goldens blessed: `fg.font.probe`, `fg.prefs.check`, `fg.shader.hash` (golden impact
for consumers: none). Includes card G1 (FunkGui CMake, presets, tools ported, `golden.py`, self-tests) and the S0
review fixes below.

### S0 review fixes (FCompressor docs/sprints/s0-review.md, R-G1 #1–#12)

Golden impact: **none** (FunkGui has no goldens yet; for consumers, no stored row changes meaning — rows that used to
drift against their own blessed value now pass, and rows that could never be valid are now refused).

- **Harness v2 (`include/funkgui/test/Harness.h`)**
  - `--bless-to` equal to, inside or containing `--golden-root` is a harness error (exit 4). Paths are compared after
    resolving symlinks and `..`, and by file identity on case-insensitive volumes (#3).
  - A probe's candidate files always come from its latest run. After writing, every other `<probe>.txt`, `<probe>.diff`
    and `<probe>.<key>.lines` in its candidate directory is removed, including after a partial (`--only`/`--quick`) or
    failed run. A `.diff` is now written on drift even when the run has no golden rows left (#4).
  - `num()` stores and compares the `"%.9g"` value the golden file holds, so a freshly blessed row no longer drifts
    under `le:0`/`ge:0`/`abs:0`/`rel:0` (#6).
  - `num()` refuses NaN and ±Inf. `text()` values and golden-file values spelled as a non-finite number
    (`[+-]inf|infinity|nan|nan(…)`, any case) are refused. A golden row with a numeric tolerance must hold a finite
    number (#7).
- **`tools/golden.py`**
  - `report` and `diff` accept (and ignore) `--allow-env`, so FCompressor's wrapper works for every subcommand (#1).
  - `adopt` refuses an `--allow-env` name that does not match `^[A-Z][A-Z0-9_]*_ALLOW_BLESS$` (#8).
  - `adopt` accepts only the statuses `pass`, `golden_drift` and `golden_missing` (an unreadable results file is
    refused). It refuses Mode-scoped candidates unless every build given has a results JSON with a `"provisional"`
    list: dsp.registry must `note("provisional", "[]")` even when no Mode is provisional (#5).
  - `adopt` refuses a candidate whose files do not hold the `golden_rows` its results report (stale files) (#4).
  - `selftest` checks the reason for each refusal, covers the refusals above and the wrapper's command line, and
    isolates itself from the user's git hooks and signing.
- **CMake**
  - `FunkGuiFonts` (juce_add_binary_data) is built with hidden visibility, so plug-ins no longer export its
    `funkguifonts::` symbols (#2).
  - A given `FUNKGUI_SHADERC` needs a `shaderc.stamp` beside it whose first line is `bgfx.cmake <pinned SHA>`: FATAL
    at top level, a WARNING in a consumer. `<funkgui/shaders/shaderc_stamp.h>` (generated) carries the stamp in use
    (#9).
- **Tests**
  - New `fg.golden.self` (`test/smoke/golden_py.cpp`: runs `tools/golden.py selftest`) (#10).
  - `fg.shader.hash`: new spec row `shaderc.stamp_is_pin`, so a shaderc from another bgfx fails the test (#9).
  - `fg.smoke.gpu` checks the class of the view `createRenderView` returns: rows `objc.render_view_is_nsview`,
    `objc.render_view_name_root` (the name starts with `<OBJC_PREFIX>RenderView`) and `objc.render_view_not_hr`. The
    `objc_getClass` rows are gone (`objc.render_view_class`, `objc.display_link_target_class`,
    `objc.hr_names_absent`, `surface.class`), so G7's randomised runtime class names pass unchanged (#11).
  - `fg.harness.self` pins #3, #4, #6 and #7 (140 spec rows).
- `CMakePresets.json`: `jobs: 6` with no `-l` for the agent build presets and 6 test jobs (#12; already on `main`
  as 0e083be).

## v0.0.1 — 2026-09-22 — Seed snapshot + bootstrap + Harness v2

Golden impact: **none** (no goldens exist yet).

- Snapshot of HardwareReverb's GUI (byte for byte, `SEED.tsv`), then mechanical renames only (script in
  `README.md` → Provenance). HR file stems are kept; the snapshot sources are not compiled yet.
- Bootstrap `CMakeLists.txt`: `FunkGui::harness` (INTERFACE, header-only); **empty placeholder** INTERFACE targets
  `FunkGui::core`, `FunkGui::gpu`, `FunkGui::presets`; `FUNKGUI_VERSION` (CACHE INTERNAL); options
  `FUNKGUI_WITH_BGFX`, `FUNKGUI_WITH_PRESETS`, `FUNKGUI_HARNESS_ONLY`, `FUNKGUI_BUILD_TOOLS`; placeholder functions
  `funkgui_configure_product`, `funkgui_compile_shaders`, `funkgui_add_font` that only print.
- `include/funkgui/test/Harness.h`: Harness v2 (03 §3.2.1–§3.2.4): `Tol` grammar, spec vs golden rows, `lines`
  sidecars, base + arch-overlay goldens, duplicate-key errors, `--bless-to` candidates written atomically, the
  `RESULT` JSON line and exit codes 0–4. Replaces HR's v1 harness (`--check`/`--bless`).
