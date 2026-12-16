// FUNKGUI_TEST name=fg.desktop.app timeout=300 gpu=1 links=desktop
//
// fg.desktop.app (v0.29.0): desktop/App.h, several windows on the one bgfx, on real windows and the real GPU path
// (Metal, Direct3D 11, or Vulkan on X11). As fg.desktop.host: on Linux it runs only when DISPLAY is set, and skips
// every row with a note otherwise. Every window is made hidden and runs hidden; no row depends on where a window
// manager puts a window. The clock is pinned (1/60 s a turn) and vsync is off, except in cadence.*, which runs on
// the loop's clock.
//   two.*      two windows, each a Panel of its own colour and size: both drawn, each capture() its own Panel's
//              pixels at its own size
//   three.*    a third, resizable, opened at a logical size of its own; three windows' captures
//   primary.*  the first window (bgfx's primary) closed: the others go on ticking, drawing and capturing; the closed
//              Window is gone from windows(), and its SDL window is destroyed once bgfx has let it go
//   reopen.*   every window closed: pump() is false; a window opened again draws
//   post.*     post() from other threads runs on the main thread at the next turn, in order
//   timer.*    after() and every() under the pinned clock: the turn each runs in; cancel()
//   veto.*     the close button asks onCloseRequested: false keeps the window, true closes it; a quit request with a
//              veto closes nothing
//   keys.*     F5 with repeat, Insert, a key-up
//   drop.*     a drop of accepted files: filesDragEnter at the drop's place, then filesDropped; a refused drop and
//              a drag that left deliver nothing
//   ime.*      wantsTextInput() starts and stops SDL's text input; a composition reaches textComposition()
//   modal.*    a modal child's parent takes no input while it is open, and takes it again after
//   cadence.*  one window animating and one idle, for a second: the idle one ticks at the idle cadence (about 12),
//              the other at full rate; off Linux (where every frame is drawn) the idle one records almost nothing
//   quit.*     quit(code): run() answers the code, and every window is closed
//   teardown.* the App's destruction closes a child before its parent, and each owned Panel after its window closed
//   close.*    (v0.29.0) a window closed from inside the loop's own calls, without a crash, the others drawing on: its
//              own tick() (the last window), its own draw(), another window's tick() (the primary, already drawn
//              in that turn), App::quit() from a tick, a pointerDown, a timer, a post()ed function, onCloseRequested
//              (closing another window), onFocusChanged, a menu's callback
//   lifetime.* (v0.29.0) an App declared before a borrowed Panel: run() ended by quit() or by close() closes the
//              window (closeGestures) while the Panel lives; ~App after the Panel went calls nothing of it, even with
//              the window still open; an owned Panel still hears closeGestures() from ~App
//   pinned.*   (v0.29.0) a pinned clock with no window open (keepRunning): after(10) fires after 600 turns, fast
//   base.*     App::basePath() (no display needed, so these run everywhere): not empty, ends with the platform's
//              separator, and names the folder this test's executable is in
//   prefs.*    (v0.29.0) App::preferencesPath(), no display needed: <ENV_PREFIX>PREFS_DIR (a folder of the sandbox not
//              there yet) named with the separator and made; on Linux without it, SDL's folder under $XDG_DATA_HOME
//              (pointed into the sandbox), with the organisation of the last App made
//   title.*    (v0.29.0) HostServices::setWindowTitle from the Panel: SDL's title of its window, read back; empty is
//              FUNKGUI_PRODUCT_NAME
// Spec rows only.

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Config.h>
#include <funkgui/core/Env.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/App.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Input.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>

#include <SDL3/SDL.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace T = funkgui::test;
namespace D = funkgui::desktop;
using funkgui::Col;

namespace
{
    // A Panel filled with one colour, which logs what it is given.
    class ColourPanel : public funkgui::Panel
    {
    public:
        ColourPanel(Col c, int width, int height, std::vector<std::string>* log = nullptr, std::string name = "")
            : colour(c), w(width), h(height), log_(log), name_(std::move(name))
        {
        }
        ~ColourPanel() override
        {
            if (log_ != nullptr)
                log_->push_back(name_ + ".destroyed");
        }

        Col  colour;
        int  w, h;
        bool canResize = false;
        bool animate = false;                        // wants full rate and draws every frame
        bool idleQuiet = false;                      // needsDraw() false
        bool text = true;
        int  ticks = 0, draws = 0, closes = 0;
        std::vector<std::string> events;
        funkgui::HostServices* services = nullptr;   // v0.29.0: what the Panel asks setWindowTitle of

        void attach(funkgui::HostServices& s) override { services = &s; }
        int  width() const override { return w; }
        int  height() const override { return h; }
        void tick(float) override { ++ticks; }
        void draw(funkgui::Canvas& c, const funkgui::Theme&) override
        {
            ++draws;
            c.rrect(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, colour);
        }
        bool wantsFullRate() const override { return animate; }
        bool needsDraw() const override { return !idleQuiet; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override
        {
            ++closes;
            if (log_ != nullptr)
                log_->push_back(name_ + ".closed");
        }
        bool resizable() const override { return canResize; }
        int  minWidth() const override { return canResize ? 100 : w; }
        int  minHeight() const override { return canResize ? 60 : h; }
        void resize(int nw, int nh) override
        {
            w = nw;
            h = nh;
        }

        void pointerDown(const funkgui::PointerEvent& e) override { line("down %.0f %.0f", e.x, e.y); }
        bool key(const funkgui::KeyEvent& e) override
        {
            line("key %d repeat=%d", static_cast<double>(static_cast<int>(e.key)), e.repeat ? 1.0 : 0.0);
            return true;
        }
        void keyUp(const funkgui::KeyEvent& e) override
        {
            line("up %d", static_cast<double>(static_cast<int>(e.key)), 0.0);
        }
        bool filesInterest(const std::vector<std::string>& files) const override
        {
            for (const std::string& f : files)
                if (f.size() < 4 || f.compare(f.size() - 4, 4, ".wav") != 0)
                    return false;
            return true;
        }
        void filesDragEnter(const std::vector<std::string>& files, float x, float y) override
        {
            char b[96];
            std::snprintf(b, sizeof b, "enter %zu %.0f %.0f", files.size(), static_cast<double>(x),
                          static_cast<double>(y));
            events.emplace_back(b);
        }
        void filesDragMove(float, float) override { events.emplace_back("move"); }
        void filesDragExit() override { events.emplace_back("exit"); }
        void filesDropped(const std::vector<std::string>& files) override
        {
            std::string s = "dropped";
            for (const std::string& f : files)
                s += " " + f;
            events.push_back(s);
        }
        bool wantsTextInput() const override { return text; }
        void textComposition(const funkgui::TextComposition& c) override
        {
            char b[96];
            std::snprintf(b, sizeof b, "compose '%s' %d %d", c.text.c_str(), c.cursor, c.selection);
            events.emplace_back(b);
        }

    private:
        std::vector<std::string>* log_;
        std::string name_;

        void line(const char* fmt, double a, double b)
        {
            char out[96];
            if (fmt[0] == 'd')
                std::snprintf(out, sizeof out, fmt, a, b);
            else if (fmt[0] == 'k')
                std::snprintf(out, sizeof out, fmt, static_cast<int>(a), static_cast<int>(b));
            else
                std::snprintf(out, sizeof out, fmt, static_cast<int>(a));
            events.emplace_back(out);
        }
    };

    constexpr Col kRed{ 255, 0, 0, 255 }, kGreen{ 0, 255, 0, 255 }, kBlue{ 0, 0, 255, 255 };
    constexpr Col kGrey{ 128, 128, 128, 255 };

    // A Panel that knows when it is called after its destruction: the destructor poisons a flag that lives on (the
    // test's), and closeGestures() counts the calls that find it poisoned (lifetime.*).
    class PoisonPanel final : public ColourPanel
    {
    public:
        PoisonPanel(bool& poisoned, int& lateCalls) : ColourPanel(kRed, 64, 48), poisoned_(poisoned), late_(lateCalls)
        {
            poisoned_ = false;
        }
        ~PoisonPanel() override { poisoned_ = true; }
        void closeGestures() override
        {
            if (poisoned_)
                ++late_;
            else
                ColourPanel::closeGestures();
        }

    private:
        bool& poisoned_;
        int&  late_;
    };

    // A ColourPanel that runs `action` from inside the loop's own call into it: its tick() or draw() number `at`, or
    // its first pointerDown (close.*).
    class HookPanel final : public ColourPanel
    {
    public:
        using ColourPanel::ColourPanel;
        enum class When { never, tick, draw, down };
        When when = When::never;
        int  at = 1;
        std::function<void()> action;
        funkgui::HostServices* host = nullptr;

        void attach(funkgui::HostServices& s) override { host = &s; }
        void tick(float dt) override
        {
            ColourPanel::tick(dt);
            if (when == When::tick && ticks == at)
                fire();
        }
        void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
        {
            ColourPanel::draw(c, th);
            if (when == When::draw && draws == at)
                fire();
        }
        void pointerDown(const funkgui::PointerEvent& e) override
        {
            ColourPanel::pointerDown(e);
            if (when == When::down)
                fire();
        }

    private:
        void fire()
        {
            when = When::never;
            if (action)
                action();
        }
    };

    bool has(const ColourPanel& p, const std::string& line)
    {
        for (const std::string& e : p.events)
            if (e == line)
                return true;
        return false;
    }

    D::WindowOptions hiddenWindow(const char* title)
    {
        D::WindowOptions o;
        o.title = title;
        o.themeIndex = 0;
        o.hidden = true;
        o.runHidden = true;
        return o;
    }

    void pump(D::App& app, int turns)
    {
        for (int i = 0; i < turns; ++i)
            static_cast<void>(app.pump());
    }

    // Turns until `done()` holds, then `settle` more; at most 10 seconds (5 ms between turns). A size asked of a window
    // arrives asynchronously on X11 (the window manager answers it), later than any fixed count of turns on a loaded
    // machine.
    template <class Done>
    void pumpUntil(D::App& app, Done done, int settle = 2)
    {
        const uint64_t until = SDL_GetTicks() + 10000;
        while (app.pump() && !done() && SDL_GetTicks() <= until)
            SDL_Delay(5);
        pump(app, settle);
    }

    // The window's capture is its Panel's size times its scale and the Panel's colour in the middle.
    bool showsPanel(D::Window* w, const ColourPanel& p, std::string& note)
    {
        std::vector<uint8_t> rgba;
        int cw = 0, ch = 0;
        std::string why;
        if (w == nullptr || !w->capture(rgba, cw, ch, why))
        {
            note = "capture failed: " + why;
            return false;
        }
        const D::Window::Diagnostics d = w->diagnostics();
        const bool size = cw == d.physW && ch == d.physH && d.logicalW == p.w && d.logicalH == p.h
                       && std::abs(static_cast<double>(ch) - d.scale * p.h) < 1.0;
        const uint8_t* px = &rgba[(static_cast<std::size_t>(ch / 2) * static_cast<std::size_t>(cw)
                                   + static_cast<std::size_t>(cw / 2)) * 4u];
        const bool colour = std::abs(px[0] - p.colour.r) <= 2 && std::abs(px[1] - p.colour.g) <= 2
                         && std::abs(px[2] - p.colour.b) <= 2;
        char b[160];
        std::snprintf(b, sizeof b, "%d x %d px for %d x %d logical, middle %u %u %u", cw, ch, p.w, p.h, px[0], px[1],
                      px[2]);
        note = b;
        return size && colour;
    }

    void push(SDL_Event e) { SDL_PushEvent(&e); }

    // Whether `w` is among the App's open windows. A closed Window is destroyed at the start of the next turn, so a
    // test asks this after pumping, never w->isOpen().
    bool listed(const D::App& app, const D::Window* w)
    {
        for (const D::Window* o : app.windows())
            if (o == w)
                return true;
        return false;
    }

    SDL_Event windowEvent(uint32_t type, D::Window* w)
    {
        SDL_Event e{};
        e.type = type;
        e.window.windowID = SDL_GetWindowID(w->sdlWindow());
        return e;
    }

    SDL_Event dropEvent(uint32_t type, D::Window* w, float x, float y, const char* data)
    {
        SDL_Event e{};
        e.type = type;
        e.drop.windowID = SDL_GetWindowID(w->sdlWindow());
        e.drop.x = x;
        e.drop.y = y;
        e.drop.data = data;
        return e;
    }

    SDL_Event keyEvent(D::Window* w, SDL_Keycode code, bool down, bool repeat)
    {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.windowID = SDL_GetWindowID(w->sdlWindow());
        e.key.key = code;
        e.key.down = down;
        e.key.repeat = repeat;
        return e;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.app", "", argc, argv);

    // ---- basePath(): before any App, any window, any display -----------------------------------------------------------
    {
        const std::string base = D::App::basePath();
        std::printf("NOTE     basePath() = %s\n", base.c_str());
#if defined(_WIN32)
        const char separator = '\\';
#else
        const char separator = '/';
#endif
        P.eq("base.not_empty", !base.empty(), 1);
        P.eq("base.ends_with_separator", !base.empty() && base.back() == separator, 1);
        std::error_code ec;
        const std::filesystem::path exe = std::filesystem::absolute(argc > 0 ? argv[0] : "", ec);
        const bool same = !base.empty() && !ec
                       && std::filesystem::equivalent(
                              std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(base.data()),
                                                                  base.size())),
                              exe.parent_path(), ec)
                       && !ec;
        P.eq("base.is_the_executables_folder", same, 1);
    }

    // ---- preferencesPath() (v0.29.0): no display needed, so these run everywhere -----------------------------------
    {
#if defined(_WIN32)
        const char separator = '\\';
#else
        const char separator = '/';
#endif
        const auto u8 = [](const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); };
        const char* caller = funkgui::env("PREFS_DIR");
        const std::string callerDir = caller != nullptr ? caller : "";
        std::error_code ec;
        const std::filesystem::path root = std::filesystem::current_path(ec) / "prefs-path";   // the test's sandbox
        std::filesystem::remove_all(root, ec);

        // <ENV_PREFIX>PREFS_DIR names a folder that is not there yet: it is made, and named with the separator.
        const std::string fresh = (root / "fresh").string();
        T::setEnv(FUNKGUI_ENV_PREFIX "PREFS_DIR", fresh.c_str());
        funkgui::envReload();
        const std::string p1 = D::App::preferencesPath();
        std::printf("NOTE     preferencesPath() under PREFS_DIR = %s\n", p1.c_str());
        P.eq("prefs.env_named", p1 == fresh + separator, 1);
        P.eq("prefs.env_made", std::filesystem::is_directory(u8(p1), ec), 1);
        P.eq("prefs.env_twice_same", D::App::preferencesPath() == p1, 1);
        const std::string slashed = fresh + "/";
        T::setEnv(FUNKGUI_ENV_PREFIX "PREFS_DIR", slashed.c_str());
        funkgui::envReload();
        P.eq("prefs.env_separator_kept", D::App::preferencesPath() == slashed, 1);

        // A file there is where the application keeps it, beside the preferences' file.
        {
            const std::filesystem::path file = u8(p1) / "session.txt";
            std::FILE* f = std::fopen(file.string().c_str(), "wb");
            const bool written = f != nullptr && std::fputs("kept\n", f) >= 0;
            if (f != nullptr)
                std::fclose(f);
            P.eq("prefs.env_writable", written && std::filesystem::file_size(file, ec) == 5u, 1);
        }

#if defined(__linux__)
        // Without the variable: SDL's folder, here under $XDG_DATA_HOME pointed into the sandbox (so no real folder
        // of the user's is made); SDL reads its own copy of the environment, which is set too.
        {
            const std::filesystem::path xdg = root / "xdg";
            T::unsetEnv(FUNKGUI_ENV_PREFIX "PREFS_DIR");
            T::setEnv("XDG_DATA_HOME", xdg.string().c_str());
            SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XDG_DATA_HOME", xdg.string().c_str(), true);
            funkgui::envReload();
            const std::string p2 = D::App::preferencesPath();
            std::printf("NOTE     preferencesPath() without PREFS_DIR = %s\n", p2.c_str());
            P.eq("prefs.sdl_named", p2 == (xdg / FUNKGUI_PREFS_FOLDER).string() + "/", 1);
            P.eq("prefs.sdl_made", std::filesystem::is_directory(u8(p2), ec), 1);
            {
                D::AppOptions withOrg;
                withOrg.prefsFile = false;
                withOrg.prefsOrganisation = "fg-organisation";
                const D::App app(withOrg);           // opens nothing
                P.eq("prefs.sdl_organisation",
                     D::App::preferencesPath() == (xdg / "fg-organisation" / FUNKGUI_PREFS_FOLDER).string() + "/", 1);
            }
            const D::App plain{ D::AppOptions{} };   // the last App made names the organisation: none
            P.eq("prefs.sdl_no_organisation", D::App::preferencesPath() == p2, 1);
        }
#else
        std::printf("NOTE     prefs.sdl_*: Linux only (elsewhere SDL's folder is the user's real one)\n");
#endif
        // The caller's sandbox again, for the rows below.
        if (!callerDir.empty())
            T::setEnv(FUNKGUI_ENV_PREFIX "PREFS_DIR", callerDir.c_str());
        else
            T::unsetEnv(FUNKGUI_ENV_PREFIX "PREFS_DIR");
        funkgui::envReload();
    }

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    D::AppOptions ao;
    ao.prefsFile = false;
    ao.vsync = false;
    ao.fixedDt = 1.0f / 60.0f;
    std::string note;

    {
        D::App app(ao);

        // ---- two windows, then three ----------------------------------------------------------------------------
        ColourPanel red(kRed, 200, 120), green(kGreen, 160, 100);
        D::Window* a = app.open(red, hiddenWindow("fg.desktop.app A"));
        D::Window* b = app.open(green, hiddenWindow("fg.desktop.app B"));
        if (a == nullptr || b == nullptr)
            std::printf("NOTE     open() failed: %s\n", app.lastError().c_str());
        P.eq("two.opened", a != nullptr && b != nullptr, 1);
        if (a == nullptr || b == nullptr)
            return P.finish();
        P.eq("two.listed", app.windows().size() == 2 && app.windows()[0] == a && app.windows()[1] == b, 1);
        P.eq("two.is_host", &a->panel() == &red && a->isOpen() && b->sdlWindow() != a->sdlWindow(), 1);
        pump(app, 4);
        P.eq("two.both_ticked", red.ticks >= 3 && green.ticks >= 3, 1);
        P.eq("two.both_drawn", static_cast<int>(a->diagnostics().frames) == red.draws
                                   && static_cast<int>(b->diagnostics().frames) == green.draws && green.draws >= 3, 1);
        const bool aOk = showsPanel(a, red, note);
        std::printf("NOTE     A: %s\n", note.c_str());
        P.eq("two.a_captures_its_panel", aOk, 1);
        const bool bOk = showsPanel(b, green, note);
        std::printf("NOTE     B: %s\n", note.c_str());
        P.eq("two.b_captures_its_panel", bOk, 1);

        ColourPanel blue(kBlue, 120, 80);
        blue.canResize = true;
        D::WindowOptions co = hiddenWindow("fg.desktop.app C");
        co.width = 240;
        co.height = 150;
        D::Window* c = app.open(blue, co);
        P.eq("three.opened", c != nullptr, 1);
        if (c == nullptr)
            return P.finish();
        pump(app, 4);
        P.eq("three.first_size", blue.w == 240 && blue.h == 150, 1);
        const bool cOk = showsPanel(c, blue, note);
        std::printf("NOTE     C: %s\n", note.c_str());
        P.eq("three.c_captures_its_panel", cOk, 1);
        P.eq("three.a_still", showsPanel(a, red, note), 1);
        P.eq("three.b_still", showsPanel(b, green, note), 1);
        P.eq("three.set_size", c->setSize(300, 200), 1);
        P.eq("three.fixed_refuses_set_size", a->setSize(300, 200), 0);
        pumpUntil(app, [&] { return blue.w == 300 && blue.h == 200; });
        P.eq("three.resized", blue.w == 300 && blue.h == 200 && showsPanel(c, blue, note), 1);
        a->setTitle("renamed");
        P.eq("three.title", a->title() == "renamed", 1);

        // ---- v0.29.0: the Panel names its own window (HostServices::setWindowTitle), read back from SDL ------------
        {
            P.eq("title.panel_has_its_window", green.services == static_cast<funkgui::HostServices*>(b), 1);
            const std::string named = "Caf\xc3\xa9 \xe2\x80\x94 B";      // UTF-8
            if (green.services != nullptr)
                green.services->setWindowTitle(named);
            const char* sdl = SDL_GetWindowTitle(b->sdlWindow());
            P.eq("title.panel_sets_sdl", sdl != nullptr && named == sdl, 1);
            P.eq("title.window_reads_it", b->title() == named, 1);
            P.eq("title.other_window_kept", a->title() == "renamed", 1);
            if (green.services != nullptr)
                green.services->setWindowTitle("");
            sdl = SDL_GetWindowTitle(b->sdlWindow());
            P.eq("title.empty_is_product", sdl != nullptr && std::string(sdl) == FUNKGUI_PRODUCT_NAME, 1);
            pump(app, 2);
            P.eq("title.kept_over_frames", b->title() == FUNKGUI_PRODUCT_NAME, 1);
        }

        // ---- the primary closes -----------------------------------------------------------------------------------
        const int bTicks = green.ticks, cTicks = blue.ticks, aCloses = red.closes;
        a->close();
        P.eq("primary.closed", !a->isOpen() && red.closes == aCloses + 1, 1);
        P.eq("primary.not_listed", app.windows().size() == 2 && app.windows()[0] == b, 1);
        pump(app, 6);
        P.eq("primary.others_tick", green.ticks >= bTicks + 5 && blue.ticks >= cTicks + 5, 1);
        {
            int count = 0;
            SDL_Window** all = SDL_GetWindows(&count);
            SDL_free(all);
            P.eq("primary.sdl_window_destroyed", count, 2);       // once bgfx let its view go
        }
        const bool bAfter = showsPanel(b, green, note);
        std::printf("NOTE     B after the primary closed: %s\n", note.c_str());
        P.eq("primary.b_draws", bAfter, 1);
        P.eq("primary.c_draws", showsPanel(c, blue, note), 1);
        const int framesB = static_cast<int>(b->diagnostics().frames);
        pump(app, 3);
        P.ge("primary.b_frames_go_on", static_cast<int>(b->diagnostics().frames), framesB + 3);

        // ---- every window closed; reopened -------------------------------------------------------------------------
        b->close();
        c->close();
        P.eq("reopen.pump_false", app.pump(), 0);
        D::Window* e = app.open(std::make_unique<ColourPanel>(kGrey, 140, 90), hiddenWindow("fg.desktop.app E"));
        P.eq("reopen.opened", e != nullptr, 1);
        if (e == nullptr)
            return P.finish();
        pump(app, 3);
        P.eq("reopen.draws", showsPanel(e, static_cast<ColourPanel&>(e->panel()), note), 1);

        // ---- post() from other threads ----------------------------------------------------------------------------
        {
            std::vector<int> got;
            std::atomic<bool> onMain{ true };
            const std::thread::id mainId = std::this_thread::get_id();
            std::thread worker([&]
            {
                for (int i = 1; i <= 3; ++i)
                    app.post([&got, &onMain, mainId, i]
                    {
                        got.push_back(i);
                        onMain = onMain && std::this_thread::get_id() == mainId;
                    });
            });
            worker.join();
            P.eq("post.not_before_a_turn", got.empty(), 1);
            pump(app, 1);
            P.eq("post.ran_in_order", got.size() == 3 && got[0] == 1 && got[1] == 2 && got[2] == 3, 1);
            P.eq("post.on_the_main_thread", onMain.load(), 1);
        }

        // ---- timers on the pinned clock ---------------------------------------------------------------------------
        {
            const double t0 = app.nowSeconds();
            int onceAt = -1, everyCount = 0, cancelled = 0;
            int turn = 0;
            app.after(0.05, [&] { onceAt = turn; });                  // 3 turns of 1/60 s
            const D::App::TimerId every = app.every(0.1, [&] { ++everyCount; });
            const D::App::TimerId never = app.after(0.02, [&] { ++cancelled; });
            P.eq("timer.cancel", app.cancel(never), 1);
            P.eq("timer.cancel_twice", app.cancel(never), 0);
            for (turn = 1; turn <= 30; ++turn)
                static_cast<void>(app.pump());
            P.eq("timer.after_turn", onceAt, 3);
            P.eq("timer.every_count", everyCount, 5);
            P.eq("timer.cancelled_never_ran", cancelled, 0);
            P.near("timer.clock", app.nowSeconds() - t0, 30.0 / 60.0, 1.0e-4);
            P.eq("timer.every_cancel", app.cancel(every), 1);
            pump(app, 7);
            P.eq("timer.every_stopped", everyCount, 5);
        }

        // ---- the close button and its veto ------------------------------------------------------------------------
        {
            ColourPanel grey(kGrey, 100, 80);
            D::Window* v = app.open(grey, hiddenWindow("fg.desktop.app veto"));
            P.eq("veto.opened", v != nullptr, 1);
            if (v != nullptr)
            {
                int asked = 0;
                bool allow = false;
                v->onCloseRequested = [&] { ++asked; return allow; };
                push(windowEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED, v));
                pump(app, 2);
                P.eq("veto.kept_open", asked == 1 && v->isOpen(), 1);
                SDL_Event q{};
                q.type = SDL_EVENT_QUIT;
                push(q);
                pump(app, 2);
                P.eq("veto.quit_vetoed", asked == 2 && v->isOpen() && e->isOpen(), 1);
                allow = true;
                push(windowEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED, v));
                pump(app, 1);
                P.eq("veto.closed", asked == 3 && !v->isOpen() && grey.closes == 1, 1);
                P.eq("veto.others_stay", e->isOpen() && app.windows().size() == 1, 1);
                pump(app, 1);                        // v is destroyed here: grey outlives it
            }
        }

        // ---- keys, drops, text input -----------------------------------------------------------------------------
        {
            ColourPanel k(kGrey, 200, 100);
            D::Window* w = app.open(k, hiddenWindow("fg.desktop.app input"));
            P.eq("keys.opened", w != nullptr, 1);
            if (w != nullptr)
            {
                pump(app, 2);
                push(keyEvent(w, SDLK_F5, true, true));
                push(keyEvent(w, SDLK_INSERT, true, false));
                push(keyEvent(w, SDLK_ESCAPE, false, false));
                pump(app, 2);
                const auto keyLine = [](funkgui::Key key, int repeat)
                {
                    return "key " + std::to_string(static_cast<int>(key)) + " repeat=" + std::to_string(repeat);
                };
                P.eq("keys.f5_repeat", has(k, keyLine(funkgui::Key::f5, 1)), 1);
                P.eq("keys.insert", has(k, keyLine(funkgui::Key::insert, 0)), 1);
                P.eq("keys.up", has(k, "up " + std::to_string(static_cast<int>(funkgui::Key::escape))), 1);

                int ww = 0, wh = 0;
                SDL_GetWindowSize(w->sdlWindow(), &ww, &wh);
                const float ux = static_cast<float>(ww) / 200.0f, uy = static_cast<float>(wh) / 100.0f;
                static const char wav1[] = "/sounds/a.wav", wav2[] = "/sounds/b.wav", txt[] = "/notes/c.txt";
                k.events.clear();
                push(dropEvent(SDL_EVENT_DROP_BEGIN, w, 0, 0, nullptr));
                push(dropEvent(SDL_EVENT_DROP_POSITION, w, 50.0f * ux, 40.0f * uy, nullptr));
                push(dropEvent(SDL_EVENT_DROP_POSITION, w, 60.0f * ux, 30.0f * uy, nullptr));
                push(dropEvent(SDL_EVENT_DROP_FILE, w, 60.0f * ux, 30.0f * uy, wav1));
                push(dropEvent(SDL_EVENT_DROP_FILE, w, 60.0f * ux, 30.0f * uy, wav2));
                push(dropEvent(SDL_EVENT_DROP_COMPLETE, w, 60.0f * ux, 30.0f * uy, nullptr));
                pump(app, 2);
                P.eq("drop.accepted", k.events.size() == 2 && k.events[0] == "enter 2 60 30"
                                          && k.events[1] == "dropped /sounds/a.wav /sounds/b.wav", 1);
                k.events.clear();
                push(dropEvent(SDL_EVENT_DROP_BEGIN, w, 0, 0, nullptr));
                push(dropEvent(SDL_EVENT_DROP_FILE, w, 10.0f, 10.0f, txt));
                push(dropEvent(SDL_EVENT_DROP_COMPLETE, w, 10.0f, 10.0f, nullptr));
                push(dropEvent(SDL_EVENT_DROP_BEGIN, w, 0, 0, nullptr));
                push(dropEvent(SDL_EVENT_DROP_POSITION, w, 10.0f, 10.0f, nullptr));
                push(dropEvent(SDL_EVENT_DROP_COMPLETE, w, 10.0f, 10.0f, nullptr));      // it left
                pump(app, 2);
                P.eq("drop.refused_and_left_deliver_nothing", k.events.empty(), 1);

                pump(app, 1);
                P.eq("ime.text_input_on", SDL_TextInputActive(w->sdlWindow()), 1);
                k.text = false;
                pump(app, 2);
                P.eq("ime.text_input_off", SDL_TextInputActive(w->sdlWindow()), 0);
                k.text = true;
                pump(app, 2);
                P.eq("ime.text_input_on_again", SDL_TextInputActive(w->sdlWindow()), 1);
                static const char composing[] = "ni\xE3\x81\xAF";
                SDL_Event t{};
                t.type = SDL_EVENT_TEXT_EDITING;
                t.edit.windowID = SDL_GetWindowID(w->sdlWindow());
                t.edit.text = composing;
                t.edit.start = 3;
                t.edit.length = 0;
                push(t);
                pump(app, 1);
                P.eq("ime.composition", has(k, std::string("compose '") + composing + "' 3 0"), 1);

                // A modal child: its parent takes no input meanwhile.
                ColourPanel child(kBlue, 80, 60);
                D::WindowOptions mo = hiddenWindow("fg.desktop.app modal");
                mo.parent = w;
                mo.modal = true;
                D::Window* m = app.open(child, mo);
                P.eq("modal.opened", m != nullptr, 1);
                const auto press = [&]
                {
                    for (const bool down : { true, false })
                    {
                        SDL_Event p{};
                        p.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                        p.button.windowID = SDL_GetWindowID(w->sdlWindow());
                        p.button.button = SDL_BUTTON_LEFT;
                        p.button.down = down;
                        p.button.clicks = 1;
                        p.button.x = 20.0f * ux;
                        p.button.y = 20.0f * uy;
                        push(p);
                    }
                };
                k.events.clear();
                press();
                pump(app, 2);
                P.eq("modal.parent_blocked", k.events.empty(), 1);
                w->close();                          // closes the child first
                P.eq("modal.child_closed_with_parent", m != nullptr && !m->isOpen() && child.closes == 1, 1);
                pump(app, 1);
            }
        }

        // ---- quit -------------------------------------------------------------------------------------------------
        app.post([&app] { app.quit(3); });
        P.eq("quit.code", app.run(), 3);
        P.eq("quit.closed_all", app.windows().empty() && !e->isOpen(), 1);
    }

    // ---- cadence: the loop's own clock ----------------------------------------------------------------------------
    {
        D::AppOptions live = ao;
        live.fixedDt = 0.0f;
        D::App app(live);
        ColourPanel moving(kRed, 120, 80), still(kGreen, 120, 80);
        moving.animate = true;
        still.idleQuiet = true;
        D::Window* m = app.open(moving, hiddenWindow("fg.desktop.app moving"));
        D::Window* s = app.open(still, hiddenWindow("fg.desktop.app still"));
        P.eq("cadence.opened", m != nullptr && s != nullptr, 1);
        if (m != nullptr && s != nullptr)
        {
            const uint64_t start = SDL_GetTicks();
            while (SDL_GetTicks() - start < 1000u && app.pump())
            {
            }
            std::printf("NOTE     1 s: the moving window ticked %d times and drew %d, the still one %d and %d\n",
                        moving.ticks, moving.draws, still.ticks, still.draws);
            P.ge("cadence.moving_runs", moving.ticks, 20);                 // full rate: about 75 a second
            P.eq("cadence.still_is_idle", still.ticks <= 20 && still.ticks * 2 <= moving.ticks, 1);   // about 12
#if !defined(__linux__)
            P.le("cadence.still_records_little", still.draws, 3);          // its first frame, and any the system forced
#endif
        }
    }

    // ---- close.*: a window closed (or the App quit) from inside the loop's own calls ------------------------------------
    // Each case in an App of its own, pinned. A closed window is neither drawn nor submitted again, not even by the
    // frame in progress, and bgfx lets it go after the turn's frame: the process does not crash, and the windows left
    // open go on drawing their own Panels.
    {
        const auto still = [&](const char* key, D::Window* w, const ColourPanel& panel)
        {
            std::string seen;
            const bool ok = w != nullptr && w->isOpen() && showsPanel(w, panel, seen);
            if (!ok)
                std::printf("NOTE     %s: %s\n", key, seen.c_str());
            P.eq(key, ok, 1);
        };
        const auto pushClick = [](D::Window* w, float x, float y)
        {
            for (const bool down : { true, false })
            {
                SDL_Event p{};
                p.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                p.button.windowID = SDL_GetWindowID(w->sdlWindow());
                p.button.button = SDL_BUTTON_LEFT;
                p.button.down = down;
                p.button.clicks = 1;
                p.button.x = x;
                p.button.y = y;
                SDL_PushEvent(&p);
            }
        };

        {   // its only window, from its own tick(): the last window, so bgfx shuts down after the turn
            D::App app(ao);
            HookPanel a(kRed, 64, 48);
            D::Window* wa = app.open(a, hiddenWindow("fg.desktop.app close A"));
            a.when = HookPanel::When::tick;
            a.at = 5;
            a.action = [&] { wa->close(); };
            int turns = 0;
            while (turns < 12 && app.pump())
                ++turns;
            P.eq("close.tick_own_last", wa != nullptr && !listed(app, wa) && a.ticks == 5 && a.draws == 4 && turns < 12,
                 1);
            P.eq("close.tick_own_last_gestures_closed", a.closes, 1);
        }
        {   // its own, from draw(), another window open; then the primary from the other's tick (after it was drawn)
            D::App app(ao);
            HookPanel a(kRed, 64, 48), b(kGreen, 80, 40), c(kBlue, 72, 56);
            D::Window* wa = app.open(a, hiddenWindow("fg.desktop.app close A"));
            D::Window* wb = app.open(b, hiddenWindow("fg.desktop.app close B"));
            D::Window* wc = app.open(c, hiddenWindow("fg.desktop.app close C"));
            b.when = HookPanel::When::draw;
            b.at = 3;
            b.action = [&] { wb->close(); };
            pump(app, 5);
            P.eq("close.draw_own", !listed(app, wb) && b.draws == 3, 1);
            still("close.draw_own_others_draw", wa, a);
            c.when = HookPanel::When::tick;
            c.at = c.ticks + 2;
            c.action = [&] { wa->close(); };         // A, bgfx's primary, was framed before C in this turn
            pump(app, 5);
            P.eq("close.tick_other_primary", !listed(app, wa) && app.windows().size() == 1, 1);
            still("close.tick_other_primary_survivor_draws", wc, c);
        }
        {   // App::quit() from a tick: run() ends after the turn, every window closed
            D::App app(ao);
            HookPanel a(kRed, 64, 48);
            D::Window* wa = app.open(a, hiddenWindow("fg.desktop.app close A"));
            a.when = HookPanel::When::tick;
            a.at = 3;
            a.action = [&] { app.quit(4); };
            static_cast<void>(wa);
            P.eq("close.quit_from_tick", app.run() == 4 && app.windows().empty() && a.ticks == 3, 1);
        }
        {   // input, a timer, a post()ed function, onCloseRequested, onFocusChanged, a menu's callback
            D::App app(ao);
            HookPanel keep(kGrey, 60, 40), a(kRed, 64, 48), b(kGreen, 80, 40), c(kBlue, 72, 56), d(kRed, 50, 50),
                e(kGreen, 66, 44), f(kBlue, 120, 120), g(kRed, 40, 40);
            D::Window* wk = app.open(keep, hiddenWindow("fg.desktop.app keep"));
            D::Window* wa = app.open(a, hiddenWindow("fg.desktop.app input"));
            D::Window* wb = app.open(b, hiddenWindow("fg.desktop.app timer"));
            D::Window* wc = app.open(c, hiddenWindow("fg.desktop.app post"));
            D::Window* wd = app.open(d, hiddenWindow("fg.desktop.app asks"));
            D::Window* we = app.open(e, hiddenWindow("fg.desktop.app asked"));
            D::Window* wf = app.open(f, hiddenWindow("fg.desktop.app menu"));
            D::Window* wg = app.open(g, hiddenWindow("fg.desktop.app focus"));
            P.eq("close.opened", wk && wa && wb && wc && wd && we && wf && wg, 1);
            if (!(wk && wa && wb && wc && wd && we && wf && wg))
                return P.finish();
            pump(app, 2);

            a.when = HookPanel::When::down;
            a.action = [&] { wa->close(); };
            int aw = 0, ah = 0;
            SDL_GetWindowSize(wa->sdlWindow(), &aw, &ah);
            pushClick(wa, static_cast<float>(aw) / 2.0f, static_cast<float>(ah) / 2.0f);
            pump(app, 2);
            P.eq("close.from_input", !listed(app, wa) && has(a, "down 32 24"), 1);

            app.after(1.0 / 30.0, [&] { wb->close(); });
            app.post([&] { wc->close(); });
            pump(app, 4);
            P.eq("close.from_timer", !listed(app, wb), 1);
            P.eq("close.from_post", !listed(app, wc), 1);

            int asked = 0;
            wd->onCloseRequested = [&]
            {
                ++asked;
                we->close();                         // another window, from the question
                return true;
            };
            push(windowEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED, wd));
            pump(app, 2);
            P.eq("close.from_on_close_requested", asked == 1 && !listed(app, wd) && !listed(app, we), 1);

            wg->onFocusChanged = [&](bool) { wg->close(); };
            push(windowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED, wg));
            pump(app, 2);
            P.eq("close.from_on_focus_changed", !listed(app, wg), 1);

            funkgui::MenuRequest request;
            request.theme = funkgui::Theme::byIndex(0);
            request.anchor = { 10.0f, 10.0f, 60.0f, 10.0f };
            request.items.push_back({ .id = 7, .label = "Seven" });
            int chosen = 0;
            const bool shown = wf->showMenu(request, [&](int id)
            {
                chosen = id;
                wf->close();
            });
            pump(app, 2);
            int fw = 0, fh = 0;
            SDL_GetWindowSize(wf->sdlWindow(), &fw, &fh);
            const float u = static_cast<float>(fw) / 120.0f;             // window units per logical px
            pushClick(wf, 40.0f * u, 41.0f * u);                          // the first row, under the anchor
            pump(app, 2);
            P.eq("close.from_menu_callback", shown && chosen == 7 && !listed(app, wf), 1);

            still("close.survivor_draws", wk, keep);
            P.eq("close.one_left", app.windows().size(), 1);
        }
        // A file chooser's answer reaches its callback through the same wake as post() (on the main thread, in the
        // turn's event phase); a system dialog cannot be answered here, so post() stands for it.
    }

    // ---- pinned: a pinned clock with no window open never waits on the wall's clock -------------------------------
    {
        D::AppOptions po = ao;
        po.keepRunning = true;
        D::App app(po);
        bool fired = false;
        app.after(10.0, [&] { fired = true; app.quit(); });
        const uint64_t start = SDL_GetTicksNS();
        int turns = 0;
        while (turns < 2000 && app.pump())
            ++turns;
        const double ms = static_cast<double>(SDL_GetTicksNS() - start) * 1.0e-6;
        std::printf("NOTE     a pinned after(10) with no window: %d turns, %.1f ms\n", turns, ms);
        P.eq("pinned.timer_without_window_fired", fired, 1);
        P.eq("pinned.timer_without_window_turns", turns >= 590 && turns <= 610, 1);
        P.eq("pinned.timer_without_window_fast", ms < 1000.0, 1);
    }

    // ---- lifetime.*: an App declared before the Panel it borrows (the Panel goes first) ------------------------------
    // run() closes every window while the Panels live; ~App calls nothing of a borrowed Panel.
    {
        bool poisoned = false;
        int  late = 0, closesSeen = -1;
        {   // the window closed by quit(): run() returns, the Panel goes, then the App
            D::App app(ao);
            PoisonPanel panel(poisoned, late);
            D::Window* w = app.open(panel, hiddenWindow("fg.desktop.app lifetime quit"));
            P.eq("lifetime.quit_opened", w != nullptr, 1);
            app.after(0.05, [&] { app.quit(); });
            static_cast<void>(app.run());
            closesSeen = panel.closes;
        }
        P.eq("lifetime.quit_gestures_closed_in_run", closesSeen, 1);
        P.eq("lifetime.quit_no_call_after_destruction", late, 0);
        P.eq("lifetime.quit_panel_went_first", poisoned, 1);

        late = 0;
        closesSeen = -1;
        {   // the window closed by close() from a timer: run() returns as the last window closed
            D::App app(ao);
            PoisonPanel panel(poisoned, late);
            D::Window* w = app.open(panel, hiddenWindow("fg.desktop.app lifetime close"));
            app.after(0.05, [&] { w->close(); });
            static_cast<void>(app.run());
            closesSeen = panel.closes;
        }
        P.eq("lifetime.close_gestures_closed", closesSeen, 1);
        P.eq("lifetime.close_no_call_after_destruction", late, 0);

        late = 0;
        {   // a loop of one's own that stops with the window open: the Panel goes, then the App closes the window
            D::App app(ao);
            PoisonPanel panel(poisoned, late);
            P.eq("lifetime.open_at_end_opened", app.open(panel, hiddenWindow("fg.desktop.app lifetime open")) != nullptr,
                 1);
            pump(app, 3);
        }
        P.eq("lifetime.open_at_end_no_call_after_destruction", late, 0);

        {   // an owned Panel still hears closeGestures() from ~App
            std::vector<std::string> log;
            {
                D::App app(ao);
                app.open(std::make_unique<ColourPanel>(kRed, 64, 48, &log, "owned"),
                         hiddenWindow("fg.desktop.app lifetime owned"));
                pump(app, 2);
            }
            P.eq("lifetime.owned_gestures_closed", log.size() == 2 && log[0] == "owned.closed", 1);
        }
    }

    // ---- teardown: children before parents, owned Panels after their windows ----------------------------------------
    {
        std::vector<std::string> log;
        {
            D::App app(ao);
            D::Window* parent = app.open(std::make_unique<ColourPanel>(kRed, 100, 80, &log, "parent"),
                                         hiddenWindow("fg.desktop.app parent"));
            D::WindowOptions co = hiddenWindow("fg.desktop.app child");
            co.parent = parent;
            D::Window* child = app.open(std::make_unique<ColourPanel>(kBlue, 80, 60, &log, "child"), co);
            P.eq("teardown.opened", parent != nullptr && child != nullptr, 1);
            pump(app, 2);
            log.push_back("scope.end");
        }
        std::string all;
        for (const std::string& l : log)
            all += l + " ";
        std::printf("NOTE     teardown: %s\n", all.c_str());
        P.eq("teardown.order", all == "scope.end child.closed parent.closed parent.destroyed child.destroyed "
                                      || all == "scope.end child.closed parent.closed child.destroyed "
                                                "parent.destroyed ", 1);
        bool closedFirst = true;
        for (const char* n : { "parent", "child" })
        {
            std::size_t closed = 99, gone = 0;
            for (std::size_t i = 0; i < log.size(); ++i)
            {
                if (log[i] == std::string(n) + ".closed")
                    closed = i;
                if (log[i] == std::string(n) + ".destroyed")
                    gone = i;
            }
            closedFirst = closedFirst && closed < gone;
        }
        P.eq("teardown.closed_before_destroyed", closedFirst, 1);
    }
    return P.finish();
}
