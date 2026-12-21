#include <funkgui/desktop/App.h>

#include "HostWindow.h"

#include <funkgui/canvas/SoftRaster.h>

#include <algorithm>
#include <limits>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// App and Window (v0.29.0): desktop/App.h. A Window is a detail::HostWindow (src/desktop/HostWindow.h, DesktopHost's
// implementation) with the App as its loop group; this file is the App's own part: the windows' lifetimes and the
// close requests, the queue post() fills, the timers and the App's clock.

namespace funkgui::desktop
{
    //==================================================================================================================
    // Window
    //==================================================================================================================

    struct Window::Impl
    {
        Impl(Window& face, App& a, Panel& p, std::unique_ptr<Panel> o, detail::Group& g, detail::WindowSpec spec)
            : app(a), owned(std::move(o)), host(p, face, g, std::move(spec))
        {
        }

        App& app;
        std::unique_ptr<Panel> owned;                // destroyed after `host`, which closes first
        detail::HostWindow host;
        Window* parent = nullptr;
    };

    Window::~Window() = default;

    App&   Window::app() const noexcept { return impl_->app; }
    Panel& Window::panel() const noexcept { return impl_->host.panelRef(); }
    bool   Window::isOpen() const noexcept { return impl_->host.isOpen(); }

    void Window::close()
    {
        if (!isOpen())
            return;
        for (Window* child : app().windows())       // the windows opened over it first, theirs before them
            if (child->impl_->parent == this)
                child->close();
        impl_->host.close();
    }

    void        Window::setTitle(const std::string& t) { impl_->host.setTitle(t); }
    std::string Window::title() const { return impl_->host.title(); }
    bool        Window::setSize(int w, int h) { return impl_->host.setLogicalSize(w, h); }
    bool        Window::position(int& x, int& y) const { return impl_->host.position(x, y); }
    void        Window::setPosition(int x, int y) { impl_->host.setPosition(x, y); }
    void        Window::centre() { impl_->host.centre(); }
    void        Window::minimise() { impl_->host.minimise(); }
    void        Window::maximise() { impl_->host.maximise(); }
    void        Window::restore() { impl_->host.restore(); }
    void        Window::setFullscreen(bool on) { impl_->host.setFullscreen(on); }
    void        Window::setAlwaysOnTop(bool on) { impl_->host.setAlwaysOnTop(on); }
    void        Window::show() { impl_->host.show(); }
    void        Window::hide() { impl_->host.hide(); }
    void        Window::raise() { impl_->host.raise(); }
    bool        Window::hasFocus() const { return impl_->host.hasFocus(); }
    double      Window::displayScale() const { return impl_->host.displayScale(); }

    bool Window::capture(std::vector<std::uint8_t>& rgba, int& w, int& h, std::string& why)
    {
        return impl_->host.capture(rgba, w, h, why);
    }

    bool Window::writePng(const std::string& path, std::string* why)
    {
        Image img;
        std::string reason;
        if (!capture(img.rgba, img.w, img.h, reason))
        {
            if (why != nullptr)
                *why = reason.empty() ? std::string("no frame to read back") : reason;
            return false;
        }
        if (!funkgui::writePng(img, path.c_str()))
        {
            if (why != nullptr)
                *why = "cannot write " + path;
            return false;
        }
        if (why != nullptr)
            why->clear();
        return true;
    }

    Window::Diagnostics Window::diagnostics() const { return impl_->host.diagnostics(); }
    SDL_Window* Window::sdlWindow() const noexcept { return impl_->host.sdlWindow(); }

    void   Window::setUnboundedDrag(bool on) { impl_->host.setUnboundedDrag(on); }
    void   Window::showParamMenu(ParamPort&, float, float) {}
    void   Window::nudgeFullRate() { impl_->host.nudge(); }
    double Window::nowSeconds() const { return impl_->host.nowSeconds(); }
    void   Window::beginBatch() {}
    void   Window::endBatch() {}
    int    Window::themeIndex() const { return impl_->host.themeIndex(); }
    int    Window::zoomPercent() const { return impl_->host.zoomPercent(); }
    void   Window::setZoomPercent(int percent) { impl_->host.setZoomPercent(percent); }
    std::span<const int> Window::zoomSteps() const { return impl_->host.zoomStepList(); }
    bool   Window::zoomFits(int percent) const { return impl_->host.zoomFits(percent); }

    unsigned Window::services() const
    {
        return hostservice::menus | hostservice::fileChooser | hostservice::clipboard;
    }

    bool Window::showMenu(const MenuRequest& r, MenuCallback done) { return impl_->host.showMenu(r, std::move(done)); }
    void Window::dismissMenus() { impl_->host.dismissMenus(); }

    bool Window::chooseFiles(const FileRequest& r, FilesCallback done)
    {
        return impl_->host.chooseFiles(r, std::move(done));
    }

    bool        Window::copyText(std::string_view utf8) { return impl_->host.copyText(utf8); }
    std::string Window::clipboardText() const { return impl_->host.clipboardText(); }
    float       Window::dpi() const { return impl_->host.dpi(); }
    void        Window::setWindowTitle(std::string_view utf8) { impl_->host.setTitle(std::string(utf8)); }

#if defined(__APPLE__)
    bool Window::commandKeyIsMeta() const { return true; }
#else
    bool Window::commandKeyIsMeta() const { return false; }
#endif

    void Window::announce(std::string_view, Announce) {}
    void Window::a11yFocus(uint32_t) {}

    //==================================================================================================================
    // App
    //==================================================================================================================

    struct App::Impl final : detail::Group
    {
        Impl(App& a, AppOptions o) : app(a), options(std::move(o)) {}

        App&       app;
        AppOptions options;
        std::string error;
        std::vector<std::unique_ptr<Window>> windows;   // in the order they opened, closed ones until the next turn
        bool videoUp = false;
        bool quitting = false;
        int  exitCode = 0;
        double pinnedSeconds = 0.0;                     // the App's clock under a pinned dt

        std::mutex posts;                               // post()'s queue: any thread
        std::vector<std::function<void()>> queued;

        struct Timer
        {
            TimerId id = 0;
            double  due = 0.0;                          // seconds on the App's clock
            double  period = 0.0;                       // 0: once
            std::function<void()> fn;
        };
        std::vector<Timer> timers;
        TimerId lastTimer = 0;

        bool pinned() const noexcept { return options.fixedDt > 0.0f; }

        double clock() const
        {
            return pinned() ? pinnedSeconds : detail::nowMs() * 1.0e-3;
        }

        Window* find(const detail::HostWindow& h) const
        {
            for (const auto& w : windows)
                if (&w->impl_->host == &h)
                    return w.get();
            return nullptr;
        }

        bool anyOpen() const
        {
            for (const auto& w : windows)
                if (w->isOpen())
                    return true;
            return false;
        }

        // Closed windows (and the Panels the App owned with them) go, at the start of a turn.
        void purge()
        {
            windows.erase(std::remove_if(windows.begin(), windows.end(),
                                         [](const std::unique_ptr<Window>& w) { return !w->isOpen(); }),
                          windows.end());
        }

        bool ensureVideo()
        {
            if (!videoUp)
            {
                std::string why;
                videoUp = detail::acquireVideo(why, options.composition);
                if (!videoUp)
                    error = why;
            }
            return videoUp;
        }

        // Asks the window; true when it may close.
        static bool mayClose(Window& w)
        {
            return !w.onCloseRequested || w.onCloseRequested();
        }

        // ---- detail::Group ----------------------------------------------------------------------------------------
        std::vector<detail::HostWindow*> members() override
        {
            std::vector<detail::HostWindow*> out;
            for (const auto& w : windows)
                if (w->isOpen())
                    out.push_back(&w->impl_->host);
            return out;
        }

        bool alive() override
        {
            return !quitting && (options.keepRunning || anyOpen());
        }

        bool rawEvent(const SDL_Event& e) override
        {
            return options.rawEvent && options.rawEvent(e);
        }

        void quitRequested() override
        {
            std::vector<Window*> open = app.windows();
            for (Window* w : open)
                if (!mayClose(*w))
                    return;                          // a window keeps the application running
            quitting = true;
        }

        void closeRequested(detail::HostWindow& h) override
        {
            if (Window* w = find(h); w != nullptr && w->isOpen() && mayClose(*w))
                w->close();
        }

        void openFiles(std::vector<std::string> files) override
        {
            if (options.openFiles)
                options.openFiles(files);
        }

        void afterEvents() override
        {
            if (pinned())
                pinnedSeconds += static_cast<double>(options.fixedDt);
            std::vector<std::function<void()>> run;
            {
                const std::lock_guard<std::mutex> lock(posts);
                run.swap(queued);
            }
            for (auto& fn : run)
                if (fn)
                    fn();
            runTimers();
            if (quitting)
                for (auto it = windows.rbegin(); it != windows.rend(); ++it)
                    (*it)->close();
        }

        void runTimers()
        {
            const double now = clock();
            std::vector<TimerId> due;
            {
                std::vector<const Timer*> order;
                for (const Timer& t : timers)
                    if (t.due <= now)
                        order.push_back(&t);
                std::stable_sort(order.begin(), order.end(),
                                 [](const Timer* a, const Timer* b) { return a->due < b->due; });
                for (const Timer* t : order)
                    due.push_back(t->id);
            }
            for (TimerId id : due)
            {
                auto it = std::find_if(timers.begin(), timers.end(), [id](const Timer& t) { return t.id == id; });
                if (it == timers.end())
                    continue;                        // cancelled by an earlier one
                std::function<void()> fn;
                if (it->period > 0.0)
                {
                    fn = it->fn;
                    it->due += it->period;
                    if (it->due <= now)
                        it->due = now + it->period;  // late: never twice in a turn
                }
                else
                {
                    fn = std::move(it->fn);
                    timers.erase(it);
                }
                if (fn)
                    fn();
            }
        }

        void beforeFrames() override
        {
            if (options.beforeTick)
                options.beforeTick();
        }

        bool clockPinned() const override { return pinned(); }

        double clockMs(double now) const override
        {
            return pinned() ? pinnedSeconds * 1.0e3 : now;
        }

        double nextDueMs(double) const override
        {
            double first = std::numeric_limits<double>::max();
            for (const Timer& t : timers)
                first = std::min(first, t.due * 1.0e3);
            return first;
        }
    };

    // ---- Window's constructor, which needs App::Impl -------------------------------------------------------------

    Window::Window(App& app, Panel& panel, std::unique_ptr<Panel> owned, WindowOptions o)
    {
        const AppOptions& ao = app.options();
        detail::WindowSpec s;
        s.title = std::move(o.title);
        s.themeIndex = o.themeIndex;
        s.resizable = o.resizable;
        s.width = o.width;
        s.height = o.height;
        s.minWidth = o.minWidth;
        s.minHeight = o.minHeight;
        s.maxWidth = o.maxWidth;
        s.maxHeight = o.maxHeight;
        s.place = o.positioned ? detail::WindowSpec::Place::at : detail::WindowSpec::Place::centred;
        s.x = o.x;
        s.y = o.y;
        s.display = o.display;
        s.borderless = o.borderless;
        s.alwaysOnTop = o.alwaysOnTop;
        s.fullscreen = o.fullscreen;
        s.maximised = o.maximised;
        s.hidden = o.hidden;
        s.runHidden = o.runHidden;
        s.opacity = o.opacity;
        s.iconRgba = std::move(o.iconRgba);
        s.iconW = o.iconWidth;
        s.iconH = o.iconHeight;
        s.parent = o.parent != nullptr && o.parent->isOpen() ? &o.parent->impl_->host : nullptr;
        s.modal = o.modal && s.parent != nullptr;
        s.zoomSteps = std::move(o.zoomSteps);
        s.defaultZoomPercent = o.defaultZoomPercent;
        s.zoomPrefKey = o.zoomPrefKey != nullptr ? o.zoomPrefKey : "";
        s.vsync = ao.vsync;
        s.fixedDt = ao.fixedDt;
        s.prefsFile = ao.prefsFile;
        s.prefsOrganisation = ao.prefsOrganisation;
        s.moreKeys = true;
        s.composition = ao.composition;
        Window* const parent = s.parent != nullptr ? o.parent : nullptr;
        impl_ = std::make_unique<Impl>(*this, app, panel, std::move(owned), *app.impl_, std::move(s));
        impl_->parent = parent;
        impl_->host.onFocusChanged = [this](bool on)
        {
            if (onFocusChanged)
                onFocusChanged(on);
        };
    }

    App::App(AppOptions options) : impl_(std::make_unique<Impl>(*this, std::move(options)))
    {
        detail::setPrefsOrganisation(impl_->options.prefsOrganisation, false);   // preferencesPath()'s
    }

    App::~App()
    {
        Impl& m = *impl_;
        // A borrowed Panel need only outlive its window, and may already be gone (declared after the App): a window
        // still open here closes without a word to it. An owned Panel is alive and hears closeGestures().
        for (const auto& w : m.windows)
            if (w->impl_->owned == nullptr)
                w->impl_->host.letPanelGo();
        for (auto it = m.windows.rbegin(); it != m.windows.rend(); ++it)
            (*it)->close();                          // the last opened first: the first (bgfx's primary) last
        m.windows.clear();                           // then the Windows and the Panels the App owned
        if (m.videoUp)
            detail::releaseVideo();
    }

    const AppOptions& App::options() const noexcept { return impl_->options; }
    const std::string& App::lastError() const noexcept { return impl_->error; }

    Window* App::open(Panel& panel, WindowOptions options)
    {
        Impl& m = *impl_;
        m.error.clear();
        if (!m.ensureVideo())
            return nullptr;
        std::unique_ptr<Window> w(new Window(*this, panel, nullptr, std::move(options)));
        if (!w->impl_->host.open(m.error))
            return nullptr;
        m.windows.push_back(std::move(w));
        return m.windows.back().get();
    }

    Window* App::open(std::unique_ptr<Panel> panel, WindowOptions options)
    {
        Impl& m = *impl_;
        m.error.clear();
        if (panel == nullptr)
        {
            m.error = "no Panel";
            return nullptr;
        }
        if (!m.ensureVideo())
            return nullptr;
        Panel& p = *panel;
        std::unique_ptr<Window> w(new Window(*this, p, std::move(panel), std::move(options)));
        if (!w->impl_->host.open(m.error))
            return nullptr;                          // the Panel goes with the Window
        m.windows.push_back(std::move(w));
        return m.windows.back().get();
    }

    int App::run()
    {
        while (pump())
        {
        }
        // Every window closed while every Panel is certainly alive (quit() and the last close did it already).
        for (Window* w : windows())
            w->close();
        return impl_->exitCode;
    }

    bool App::pump()
    {
        Impl& m = *impl_;
        m.purge();
        if (m.options.keepRunning)
            static_cast<void>(m.ensureVideo());     // a loop with no window still waits for events
        const bool going = m.turn();
        if (!going && m.quitting)
            for (auto it = m.windows.rbegin(); it != m.windows.rend(); ++it)
                (*it)->close();
        return going;
    }

    void App::quit(int code)
    {
        impl_->exitCode = code;
        impl_->quitting = true;
    }

    std::vector<Window*> App::windows() const
    {
        std::vector<Window*> out;
        for (const auto& w : impl_->windows)
            if (w->isOpen())
                out.push_back(w.get());
        return out;
    }

    void App::post(std::function<void()> fn)
    {
        {
            const std::lock_guard<std::mutex> lock(impl_->posts);
            impl_->queued.push_back(std::move(fn));
        }
        detail::pushWake();                          // any thread: wakes the loop
    }

    App::TimerId App::after(double seconds, std::function<void()> fn)
    {
        Impl& m = *impl_;
        Impl::Timer t;
        t.id = ++m.lastTimer;
        t.due = m.clock() + std::max(0.0, seconds);
        t.fn = std::move(fn);
        m.timers.push_back(std::move(t));
        return m.lastTimer;
    }

    App::TimerId App::every(double seconds, std::function<void()> fn)
    {
        if (!(seconds > 0.0))
            return 0;
        Impl& m = *impl_;
        Impl::Timer t;
        t.id = ++m.lastTimer;
        t.due = m.clock() + seconds;
        t.period = seconds;
        t.fn = std::move(fn);
        m.timers.push_back(std::move(t));
        return m.lastTimer;
    }

    bool App::cancel(TimerId id)
    {
        auto& timers = impl_->timers;
        const auto it = std::find_if(timers.begin(), timers.end(), [id](const Impl::Timer& t) { return t.id == id; });
        if (it == timers.end())
            return false;
        timers.erase(it);
        return true;
    }

    double App::nowSeconds() const { return impl_->clock(); }

    void App::requestFrame() { impl_->requestFrame(); }

    std::string App::basePath()
    {
        const char* path = SDL_GetBasePath();        // SDL's own string, kept for the process: not freed here
        return path != nullptr ? std::string(path) : std::string();
    }

    std::string App::preferencesPath() { return detail::prefsFolder(detail::prefsOrganisation()); }
}
