// markdown: a Markdown editor with a live preview, and the same preview fed by text that streams in. The left side is a
// textArea; the right one is ui::markdown() of its text, rendered with the View's own elements: headings, lists, task
// lists, quotes, tables, highlighted code with a Copy button, links and a picture. Type on the left: only the blocks
// an edit touches are parsed and laid out again. Click a box on the right: the text on the left changes. "Stream it"
// plays the text as if it came from a network, a few characters a frame.
//
// What to look at:
// - markdown(cx, id, source, MarkdownOptions{...}): the whole component. It is a column of ordinary elements, inside a
//   scroll container of the application's.
// - MarkdownOptions::streaming: half-written syntax at the end is shown as what it is about to be, with no flicker
//   (a `**bold` without its end is bold already).
// - onLink: the application decides what a link does (here: the status line). onTask: the byte of the source to change.
//   image: the element for an image's URL (here a chart painted by canvas()), or nullopt for its alt text.
// - Drag across the preview, double-click, Ctrl/Cmd+A, Ctrl/Cmd+C: the selection runs through every block, and stays
//   where it is while more text arrives.
// - MarkdownFonts: bold and italic are made from Inter Regular when no face is given (fonts::oblique), code is set in
//   the bundled monospaced face.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/ui/Ui.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

using namespace funkgui::ui;          // (not `using namespace funkgui` too: funkgui::text is a namespace)

class MarkdownView final : public View
{
public:
    // `inter`: Inter-Regular-Latin.ttf (fonts/Inter/, copied beside the executable). Missing, the View keeps the
    // bundled face.
    explicit MarkdownView(std::filesystem::path inter)
        : View(ViewOptions{ 1040, 760, 560, 360, true, 1.0f }), interPath_(std::move(inter)), source_(kText)
    {
        fillSheet(styleSheet());
    }

    void onAttach() override
    {
        uint16_t face = funkgui::fonts::find("Inter");
        if (face == 0)
            face = funkgui::fonts::loadFile(interPath_.string().c_str(), "Inter");
        if (face != 0)
            setDefaultFont(face);
    }

    Element build(BuildContext& cx) override
    {
        const bool streaming = arrived_ < source_.size();

        MarkdownOptions o;
        o.streaming = streaming;
        o.scrollId = "page";                                           // a selection dragged past its edge scrolls it
        o.onLink = [this](const std::string& url) { status_ = "Link: " + url; };
        o.onTask = [this](size_t at, bool on)
        {
            if (at < source_.size())
                source_[at] = on ? 'x' : ' ';                          // the text is the model: the box follows it
        };
        o.image = [](const std::string& url, const std::string& alt) -> std::optional<Element>
        {
            if (url != "chart:week")
                return std::nullopt;                                   // the alt text
            return canvas([](funkgui::Canvas& c, const funkgui::Rect& r, const PaintInfo& info) { chart(c, r, info); })
                .cls("chart").role(funkgui::A11yRole::image).label(alt);
        };

        return div().cls("screen")
            .child(div().cls("bar")
                       .child(text("Markdown").cls("title"))
                       .child(text(status_).cls("status"))
                       .child(spacer())
                       .child(button(streaming ? "Stop" : "Stream it").id("stream")
                                  .onClick([this, streaming] { streaming ? finish() : start(); })))
            .child(div().cls("panes")
                       .child(textArea(cx, "source", source_, [this](const std::string& s) { source_ = s; finish(); },
                                       { .label = "Markdown source", .tabInserts = true })
                                  .cls("source").font(0))
                       .child(div().id("page").cls("page")
                                  .child(markdown(cx, "preview", std::string_view(source_).substr(0, arrived_),
                                                  std::move(o)))));
    }

    // Text arrives: a few characters a frame, as from a language model or a socket. The end is kept in view until the
    // reader scrolls up.
    void update(float dt) override
    {
        if (following_)
        {
            const float y = scrollOffset("page").y;
            const bool up = y < lastY_ - 24.0f;
            following_ = !up && arrived_ < source_.size();
            lastY_ = y;
            if (!up)
                scrollTo("page", 0.0f, 1.0e6f);                        // clamped to the end
        }
        if (arrived_ >= source_.size())
            return;
        due_ += static_cast<double>(dt) * kCharactersPerSecond;
        const auto n = static_cast<size_t>(due_);
        due_ -= static_cast<double>(n);
        arrived_ = std::min(source_.size(), arrived_ + n);
        if (arrived_ == source_.size())
            status_.clear();
        invalidate();
        requestFrame();
    }

private:
    static constexpr double kCharactersPerSecond = 500.0;

    static constexpr const char* kText =
        "# Release notes\n"
        "\n"
        "Version **2.4** is about *speed*: start-up takes `140 ms`, ~~three~~ four times less than before. "
        "The [change log](https://example.com/log \"Everything that changed\") has the details.\n"
        "\n"
        "![Requests in a week](chart:week)\n"
        "\n"
        "## Before you upgrade\n"
        "\n"
        "- [x] Back up the project folder\n"
        "- [ ] Read the notes on file formats\n"
        "- [ ] Tell the team\n"
        "\n"
        "> Projects saved by 2.4 open in 2.3, *without* their new colours.\n"
        "\n"
        "## Timings\n"
        "\n"
        "| Step        | 2.3 (ms) | 2.4 (ms) |\n"
        "|:------------|---------:|---------:|\n"
        "| Fonts       |      210 |       35 |\n"
        "| Projects    |      290 |       80 |\n"
        "| **Total**   |  **570** |  **140** |\n"
        "\n"
        "## The new call\n"
        "\n"
        "1. Open the project\n"
        "2. Ask for its colours:\n"
        "\n"
        "   ```cpp\n"
        "   // Answers at once; the file is read when it is needed.\n"
        "   auto project = open(\"night-drive\");\n"
        "   return project.colours();\n"
        "   ```\n";

    static void chart(funkgui::Canvas& c, const funkgui::Rect& r, const PaintInfo& info)
    {
        constexpr float kDays[] = { 0.42f, 0.55f, 0.50f, 0.78f, 1.0f, 0.36f, 0.28f };
        const float step = r.w / 7.0f;
        for (int i = 0; i < 7; ++i)
        {
            const float h = kDays[i] * r.h;
            c.rrect(r.x + static_cast<float>(i) * step + 4.0f, r.bottom() - h, step - 8.0f, h, 4.0f,
                    fade(info.style->text.color, i == 4 ? 1.0f : 0.45f));
        }
    }

    void start()
    {
        arrived_ = 0;
        due_ = 0.0;
        lastY_ = 0.0f;
        following_ = true;
        status_ = "Streaming";
        scrollTo("page", 0.0f, 0.0f);
        requestFrame();
    }
    void finish()
    {
        arrived_ = std::string::npos;
        following_ = false;
        status_.clear();
    }

    static void fillSheet(StyleSheet& s)
    {
        using T = const Tokens&;
        s.rule(".screen", [](Style& st, T t) { st.sizeFull().bg(t.color("ground")).textColor(t.color("ink100")); });
        s.rule(".bar", [](Style& st, T t)
               { st.flex().itemsCenter().gap(12).px(16).py(10).borderB(1, t.color("ink16")).shrink0(); });
        s.rule(".title").textSize(16).bold();
        s.rule(".status", [](Style& st, T t) { st.textSize(12).textColor(t.color("ink52")); });
        s.rule(".panes").flex().flex1().minH(0);
        s.rule(".source").flex1().minW(0).hFull().p(16).textSize(12).lineHeight(1.5f).rounded(0).border(0).outlineNone();
        s.rule(".page", [](Style& st, T t)
               { st.flex1().minW(0).hFull().p(24).overflowYScroll().borderL(1, t.color("ink16")).textSize(14); });
        s.rule(".chart", [](Style& st, T t) { st.w(280).h(72).textColor(t.color("accent")); });
        // The document's own types can be styled like any others:
        s.rule("mdquote", [](Style& st, T t) { st.borderL(3, t.color("accent")); });
    }

    std::filesystem::path interPath_;
    std::string source_, status_;
    size_t arrived_ = std::string::npos;     // bytes of source_ that have arrived; npos: all, not streaming
    double due_ = 0.0;
    bool following_ = false;                 // the end is kept in view
    float lastY_ = 0.0f;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the View headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

#include <memory>

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: Markdown";
    // examples/CMakeLists.txt copies fonts/Inter/ beside the executable, in assets/markdown/.
    auto view = std::make_unique<MarkdownView>(examples::besideExecutable("assets/markdown") / "Inter-Regular-Latin.ttf");
    if (app.open(std::move(view), window) == nullptr)
    {
        std::fprintf(stderr, "markdown: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif
