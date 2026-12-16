#include <funkgui/desktop/DesktopHost.h>

#include "HostWindow.h"

#include <utility>
#include <vector>

// DesktopHost (v0.28.0): since v0.29.0 a façade over one detail::HostWindow (src/desktop/HostWindow.h, which has the
// choices this file used to list) and a loop group of its own: the same frame, input, services and teardown as
// before, shared with App's windows (desktop/App.h). What stays DesktopHost's own: SDL_EVENT_QUIT and the window's
// close button close it at the end of the turn they arrive in (no veto), F1..F12 and Insert are not keys of its
// Panel's (keyFromSdl alone, as in v0.28.0), and the window is placed where the system puts it.

namespace funkgui::desktop
{
    namespace
    {
        detail::WindowSpec specOf(const Options& o)
        {
            detail::WindowSpec s;
            s.title = o.title;
            s.themeIndex = o.themeIndex;
            s.resizable = o.resizable;
            s.maxWidth = o.maxWidth;
            s.maxHeight = o.maxHeight;
            s.hidden = o.hidden;
            s.runHidden = o.hidden;                  // "made hidden and stays so (tests)": it runs
            s.zoomSteps = o.zoomSteps;
            s.defaultZoomPercent = o.defaultZoomPercent;
            s.zoomPrefKey = o.zoomPrefKey != nullptr ? o.zoomPrefKey : "";
            s.vsync = o.vsync;
            s.fixedDt = o.fixedDt;
            s.prefsFile = o.prefsFile;
            s.prefsOrganisation = o.prefsOrganisation;
            s.setUiAttached = o.setUiAttached;
            s.beginBatch = o.beginBatch;
            s.endBatch = o.endBatch;
            s.beforeTick = o.beforeTick;
            return s;
        }
    }

    struct DesktopHost::Impl final : detail::Group
    {
        Impl(DesktopHost& host, Panel& panel, Options o)
            : options(std::move(o)), window(panel, host, *this, specOf(options))
        {
        }

        ~Impl() override
        {
            window.close();
        }

        Options            options;
        detail::HostWindow window;
        bool               quit = false;

        std::vector<detail::HostWindow*> members() override
        {
            if (window.isOpen())
                return { &window };
            return {};
        }
        bool alive() override { return window.isOpen(); }
        bool rawEvent(const SDL_Event& e) override { return options.rawEvent && options.rawEvent(e); }
        void quitRequested() override { quit = true; }
        void closeRequested(detail::HostWindow&) override { quit = true; }
        void afterEvents() override
        {
            if (quit)
                window.close();
        }
    };

    DesktopHost::DesktopHost(Panel& panel, Options options)
        : impl_(std::make_unique<Impl>(*this, panel, std::move(options)))
    {
    }

    DesktopHost::~DesktopHost()
    {
        close();
    }

    bool DesktopHost::isOpen() const noexcept { return impl_->window.isOpen(); }
    SDL_Window* DesktopHost::window() const noexcept { return impl_->window.sdlWindow(); }

    bool DesktopHost::open(std::string& why)
    {
        if (impl_->window.isOpen())
        {
            why.clear();
            return true;
        }
        impl_->quit = false;
        return impl_->window.open(why);
    }

    void DesktopHost::close() { impl_->window.close(); }

    int DesktopHost::run()
    {
        while (pump())
        {
        }
        return 0;
    }

    bool DesktopHost::pump()
    {
        return impl_->turn();
    }

    void DesktopHost::requestFrame() { impl_->requestFrame(); }

    DesktopHost::Diagnostics DesktopHost::diagnostics() const { return impl_->window.diagnostics(); }

    bool DesktopHost::capture(std::vector<std::uint8_t>& rgba, int& w, int& h, std::string& why)
    {
        return impl_->window.capture(rgba, w, h, why);
    }

    // ---- HostServices -----------------------------------------------------------------------------------------------

    void   DesktopHost::setUnboundedDrag(bool on) { impl_->window.setUnboundedDrag(on); }
    void   DesktopHost::showParamMenu(ParamPort&, float, float) {}
    void   DesktopHost::nudgeFullRate() { impl_->window.nudge(); }
    double DesktopHost::nowSeconds() const { return impl_->window.nowSeconds(); }
    void   DesktopHost::beginBatch() { impl_->window.beginBatch(); }
    void   DesktopHost::endBatch() { impl_->window.endBatch(); }
    int    DesktopHost::themeIndex() const { return impl_->window.themeIndex(); }
    int    DesktopHost::zoomPercent() const { return impl_->window.zoomPercent(); }
    void   DesktopHost::setZoomPercent(int percent) { impl_->window.setZoomPercent(percent); }
    std::span<const int> DesktopHost::zoomSteps() const { return impl_->window.zoomStepList(); }
    bool   DesktopHost::zoomFits(int percent) const { return impl_->window.zoomFits(percent); }

    unsigned DesktopHost::services() const
    {
        return hostservice::menus | hostservice::fileChooser | hostservice::clipboard;
    }

    bool DesktopHost::showMenu(const MenuRequest& r, MenuCallback done)
    {
        return impl_->window.showMenu(r, std::move(done));
    }
    void DesktopHost::dismissMenus() { impl_->window.dismissMenus(); }

    bool DesktopHost::chooseFiles(const FileRequest& r, FilesCallback done)
    {
        return impl_->window.chooseFiles(r, std::move(done));
    }

    bool DesktopHost::copyText(std::string_view utf8) { return impl_->window.copyText(utf8); }
    std::string DesktopHost::clipboardText() const { return impl_->window.clipboardText(); }
    float       DesktopHost::dpi() const { return impl_->window.dpi(); }
    void        DesktopHost::setWindowTitle(std::string_view utf8) { impl_->window.setTitle(std::string(utf8)); }

#if defined(__APPLE__)
    bool DesktopHost::commandKeyIsMeta() const { return true; }
#else
    bool DesktopHost::commandKeyIsMeta() const { return false; }
#endif

    void DesktopHost::announce(std::string_view, Announce) {}
    void DesktopHost::a11yFocus(uint32_t) {}
}
