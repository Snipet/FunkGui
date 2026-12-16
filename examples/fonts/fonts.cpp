// fonts: TrueType and OpenType faces loaded at run time and set with funkgui::Canvas, as a type specimen. Inter (a
// Latin subset, fonts/Inter/) beside the bundled monospaced face: loading and refusals, a size ladder, weight,
// tracking, tabular digits, alignment, Unicode past ASCII with a fallback face, kerning, the vertical metrics, a
// paragraph wrapped to the window and a line cut with an ellipsis, and the glyph atlas. The wheel scrolls when the
// window is shorter than the sheet.
//
// What to look at:
// - Loading happens once per process, in attach() (never in draw()): fonts::loadFile(path, name, &why) returns a face
//   id (0 and the reason when refused); fonts::find(name) finds it again, so a second Panel loads nothing. A missing
//   file and a file that is not a font are refused with a reason; fonts::loadSystemUi() is best effort (no face is not
//   an error). fonts::setFallbacks(inter, {mono}) names where codepoints Inter lacks come from (fonts::hasGlyph).
//   fonts::prewarm(face, text) rasterises the glyphs up front, so the first frame does not.
// - TextStyle::font selects the face (0 is the bundled one). TextStyle::px is ascent + descent, not the em:
//   text::metrics(style) gives ascent, descent, cap height, x-height and the em; a CSS size s is s * px / em.
// - text::width measures a run (with kerning); there is no paragraph call: wrap() below is the whole of it.
//   text::fitEllipsis cuts a line to a width. text::positions(…, kerning = false) gives every pen position at the
//   advances alone: the "unkerned" pairs are placed with it, and the number is the kerned pen minus the unkerned one.
// - fonts::atlasStats(): the dynamic glyph atlas every loaded face shares.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class FontsPanel final : public funkgui::Panel
{
public:
    // `inter`: Inter-Regular-Latin.ttf (its folder also holds LICENSE.txt, used as "not a font"); `mono`: the bundled
    // face's upstream file, JetBrainsMono-Regular.ttf, loaded as the fallback face.
    FontsPanel(std::filesystem::path inter, std::filesystem::path mono)
        : interPath_(std::move(inter)), monoPath_(std::move(mono)), folder_((interPath_.parent_path() / "").string())
    {
    }

    int  width() const override { return w_; }
    int  height() const override { return h_; }
    bool resizable() const override { return true; }
    int  minWidth() const override { return 500; }
    int  minHeight() const override { return 360; }
    void resize(int w, int h) override { w_ = w; h_ = h; }

    // ---- The one place fonts are loaded -------------------------------------------------------------------------
    void attach(funkgui::HostServices&) override
    {
        namespace fonts = funkgui::fonts;
        if ((inter_ = fonts::find("Inter")) == 0)
            inter_ = fonts::loadFile(interPath_.string().c_str(), "Inter", &interWhy_);
        if ((mono_ = fonts::find("JetBrains Mono")) == 0)
            mono_ = fonts::loadFile(monoPath_.string().c_str(), "JetBrains Mono", &monoWhy_);
        system_ = fonts::loadSystemUi(&systemWhy_);
        fonts::loadFile((interPath_.parent_path() / "no-such-font.ttf").string().c_str(), {}, &missingWhy_);
        fonts::loadFile((interPath_.parent_path() / "LICENSE.txt").string().c_str(), {}, &notFontWhy_);
        if (inter_ != 0 && mono_ != 0)
        {
            const uint16_t chain[] = { mono_ };
            fonts::setFallbacks(inter_, chain);
        }
        std::string all;                                   // every glyph drawn in Inter, rasterised now
        for (char ch = ' '; ch <= '~'; ++ch)
            all += ch;
        all += std::string(kWords) + kPunctuation + kParagraph + kLongLine;
        for (const char* s : kFallback)
            all += s;
        prewarmed_ = inter_ != 0 ? fonts::prewarm(inter_, all) : 0;
        prewarmed_ += system_ != 0 ? fonts::prewarm(system_, kSample) : 0;
    }

    void tick(float dt) override { seconds_ += dt; }
    bool wantsFullRate() const override { return true; }             // the column of numbers moves

    bool wheel(const funkgui::WheelEvent& e) override
    {
        scroll_ = std::clamp(scroll_ - e.dy * 80.0f, 0.0f, std::max(0.0f, layout().contentH - static_cast<float>(h_)));
        return true;
    }

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        const Layout L = layout();
        const float dy = -std::min(scroll_, std::max(0.0f, L.contentH - static_cast<float>(h_)));
        c.text("FONTS", kMargin, 18.0f + dy, funkgui::type::kWordmark, th.ink100);
        note(c, th, "TRUETYPE AND OPENTYPE FACES LOADED AT RUN TIME, BESIDE THE BUNDLED FACE", 96.0f, 20.0f + dy,
             static_cast<float>(w_) - 96.0f - kMargin, th.ink52);
        const char* titles[kSections] = { "LOADING", "SIZES: INTER (LOADED) AND THE BUNDLED FACE", "METRICS",
                                          "WEIGHT, TRACKING, DIGITS, ALIGNMENT", "KERNING", "UNICODE AND FALLBACK",
                                          "THE GLYPH ATLAS" };
        for (int i = 0; i < kSections; ++i)
        {
            funkgui::Rect r = L.section[i];
            r.y += dy;
            c.text(titles[i], r.x, r.y, funkgui::type::kCaption, th.ink52);
            c.hairlineH(r.x, r.y + 16.0f, r.w, th.ink16);
            const funkgui::Rect body{ r.x, r.y + 28.0f, r.w, r.h - 28.0f };
            if (i > 0 && i < kSections - 1 && inter_ == 0)          // without Inter: say why, draw none of it
                note(c, th, ("INTER DID NOT LOAD: " + interWhy_).c_str(), body.x, body.y, body.w, th.accent);
            else
                (this->*kDraw[i])(c, th, body);
        }
        paragraph(c, th, L, dy);
        if (L.contentH > static_cast<float>(h_))                       // a scroll indicator
        {
            const float hh = static_cast<float>(h_), bar = hh * hh / L.contentH;
            c.rrect(static_cast<float>(w_) - 6.0f, -dy * hh / L.contentH, 3.0f, bar, 1.5f, th.ink32);
        }
    }

    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    static constexpr int   kSections = 7;
    static constexpr float kMargin = 24.0f, kGap = 24.0f, kColMin = 440.0f;
    static constexpr float kHeights[kSections] = { 152.0f, 232.0f, 176.0f, 204.0f, 128.0f, 164.0f, 72.0f };
    static constexpr const char* kSample = "Sphinx of black quartz, judge my vow.";
    static constexpr const char* kWords = "Ångström · Čeština · Łódź · Dvořák · Smørrebrød";
    static constexpr const char* kPunctuation = "“Quotes” ‘single’ — en – … • → ← ↑ € 1 234,56";
    static constexpr const char* kFallback[10] = { "A", "é", "€", "→", "λ", "Ж", "≠", "∞", "⌘", "─" };
    static constexpr const char* kParagraph =
        "A loaded face is drawn as text runs beside the primitives, with its own advances and kerning, while the "
        "bundled monospaced face keeps its exact pixels. The Canvas sets one line at a time, so this paragraph is "
        "wrapped by twenty lines of the example: each word is measured with text::width, and a word that would pass "
        "the right edge starts the next line. Resize the window and it reflows; the line below is cut to the width "
        "with text::fitEllipsis instead.";

    static constexpr const char* kLongLine =
        "One line that is never wrapped: text::fitEllipsis keeps the longest run of whole codepoints that fits the "
        "box, drops the spaces at its end and adds an ellipsis, so the window’s width decides where it stops";

    struct Layout
    {
        funkgui::Rect section[kSections];
        std::vector<std::string> lines;                               // the paragraph, wrapped
        float paraTop = 0.0f, contentH = 0.0f;
    };

    funkgui::TextStyle in(float px, float tracking = 0.0f, float weight = 0.0f, bool tabular = false,
                          uint16_t face = 0xFFFF) const
    {
        return { px, tracking, weight, tabular, face == 0xFFFF ? inter_ : face };
    }
    static const funkgui::FontAtlasSdf& atlas() { return funkgui::FontService::get().atlas(); }
    float measure(const char* s, const funkgui::TextStyle& st) const { return funkgui::text::width(atlas(), s, st); }

    // A paragraph has no Canvas call: words measured with text::width, and a line broken before the word that
    // would pass maxW.
    std::vector<std::string> wrap(std::string_view s, const funkgui::TextStyle& st, float maxW) const
    {
        std::vector<std::string> lines(1);
        const float space = measure(" ", st);
        float lineW = 0.0f;
        for (size_t at = 0; at < s.size();)
        {
            const size_t end = std::min(s.find(' ', at), s.size());
            const std::string word(s.substr(at, end - at));
            const float w = measure(word.c_str(), st);
            if (!lines.back().empty() && lineW + space + w > maxW)
            {
                lines.emplace_back();
                lineW = 0.0f;
            }
            lineW += (lines.back().empty() ? 0.0f : space) + w;
            lines.back() += (lines.back().empty() ? "" : " ") + word;
            at = end + 1;
        }
        return lines;
    }

    // Columns of at least kColMin; each section goes to the shortest column; the paragraph spans the width below.
    Layout layout() const
    {
        Layout L;
        const float inner = static_cast<float>(w_) - 2.0f * kMargin;
        const int cols = std::clamp(static_cast<int>((inner + kGap) / (kColMin + kGap)), 1, 3);
        const float colW = (inner - kGap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        float bottom[3] = { 56.0f, 56.0f, 56.0f };
        for (int i = 0; i < kSections; ++i)
        {
            const int k = static_cast<int>(std::min_element(bottom, bottom + cols) - bottom);
            L.section[i] = { kMargin + static_cast<float>(k) * (colW + kGap), bottom[k], colW, kHeights[i] };
            bottom[k] += kHeights[i] + kGap;
        }
        L.paraTop = *std::max_element(bottom, bottom + cols);
        if (inter_ != 0)
            L.lines = wrap(kParagraph, in(16.0f), inner);
        L.contentH = L.paraTop + 28.0f + static_cast<float>(L.lines.size()) * lineStep() + 56.0f;
        return L;
    }
    float lineStep() const { return funkgui::text::metrics(in(16.0f)).lineHeight + 4.0f; }

    // Bundled captions, cut to a width.
    static void note(funkgui::Canvas& c, const funkgui::Theme&, const char* s, float x, float y, float w,
                     funkgui::Col col)
    {
        char out[256];
        funkgui::text::fitEllipsis(atlas(), s, funkgui::type::kMicro, w, out, sizeof out);
        c.text(out, x, y, funkgui::type::kMicro, col);
    }

    void loading(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        namespace fonts = funkgui::fonts;
        auto said = [this](uint16_t id, const std::string& why, const char* more) {
            fonts::FontInfo fi;
            std::string s = why;
            for (size_t at = s.find(folder_); !folder_.empty() && at != std::string::npos; at = s.find(folder_))
                s.erase(at, folder_.size());                       // the reason, without the folder's path
            if (!fonts::info(id, fi))
                return s;
            char v[128];
            // "" for more: the file the face was read from (FontInfo::source), which is how loadSystemUi() says
            // which of the system's fonts it took.
            const std::string from = more[0] != '\0' ? std::string(more)
                                                     : std::filesystem::path(fi.source).filename().string();
            std::snprintf(v, sizeof v, "Face %u · %d glyphs · %s", static_cast<unsigned>(id), fi.glyphCount,
                          from.c_str());
            return std::string(v);
        };
        const std::string rows[5][2] = {
            { "INTER-REGULAR-LATIN.TTF", said(inter_, interWhy_, "the face shown below") },
            { "JETBRAINSMONO-REGULAR.TTF", said(mono_, monoWhy_, "Inter’s fallback") },
            { "LOADSYSTEMUI()", system_ ? said(system_, "", "") : "None found: not an error" },
            { "NO-SUCH-FONT.TTF", said(0, missingWhy_, "") },
            { "LICENSE.TXT", said(0, notFontWhy_, "") } };
        const uint16_t ids[5] = { inter_, mono_, system_, 0, 0 };
        const float split = r.x + 168.0f;
        const funkgui::TextStyle value = in(15.0f);
        for (int i = 0; i < 5; ++i)
        {
            const float y = r.y + static_cast<float>(i) * 21.0f;
            c.text(rows[i][0].c_str(), r.x, c.sharedBaselineTop(y, value, funkgui::type::kMicro), funkgui::type::kMicro,
                   th.ink52);
            char v[200];
            funkgui::text::fitEllipsis(atlas(), rows[i][1].c_str(), value, r.right() - split, v, sizeof v);
            c.text(v, split, y, value, fonts::has(ids[i]) ? th.ink100 : th.accent);
        }
        if (system_ != 0)
        {
            const funkgui::TextStyle sys = in(17.0f, 0.0f, 0.0f, false, system_);
            c.text("SYSTEM-UI SAMPLE", r.x, c.sharedBaselineTop(r.y + 110.0f, sys, funkgui::type::kMicro),
                   funkgui::type::kMicro, th.ink32);
            char v[96];
            funkgui::text::fitEllipsis(atlas(), kSample, sys, r.right() - split, v, sizeof v);
            c.text(v, split, r.y + 110.0f, sys, th.ink100);
        }
    }

    void sizes(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        const float px[7] = { 11.0f, 13.0f, 16.0f, 20.0f, 24.0f, 32.0f, 48.0f };
        const float monoX = r.x + std::floor(r.w * 0.62f);
        float y = r.y;
        for (float p : px)
        {
            const funkgui::TextStyle loaded = in(p), bundled{ p, 0.0f, 0.0f, false };
            char n[8];
            std::snprintf(n, sizeof n, "%g", static_cast<double>(p));
            c.text(n, r.x, c.sharedBaselineTop(y, loaded, funkgui::type::kMicro), funkgui::type::kMicro, th.ink32);
            c.text("Handgloves", r.x + 32.0f, y, loaded, th.ink100);
            c.text("Mono 42", monoX, c.sharedBaselineTop(y, loaded, bundled), bundled, th.ink70);
            y += funkgui::text::metrics(loaded).ascent + funkgui::text::metrics(loaded).descent + 6.0f;
        }
    }

    void metrics(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        const funkgui::TextStyle big = in(96.0f);
        const funkgui::text::TextMetrics m = funkgui::text::metrics(big);
        const float base = r.y + 14.0f + m.ascent;
        const struct { float y; const char* name; float v; } guides[5] = {
            { base - m.ascent, "ASCENT", m.ascent }, { base - m.capHeight, "CAP HEIGHT", m.capHeight },
            { base - m.xHeight, "X-HEIGHT", m.xHeight }, { base, "BASELINE", 0.0f },
            { base + m.descent, "DESCENT", m.descent } };
        for (const auto& g : guides)
        {
            c.hairlineH(r.x, g.y, r.w, g.v == 0.0f ? th.accent : th.ink32);
            char s[40];
            std::snprintf(s, sizeof s, g.v == 0.0f ? "%s" : "%s %.1f", g.name, static_cast<double>(g.v));
            c.text(s, r.right(), g.y - (g.y == base + m.descent ? -3.0f : 12.0f), funkgui::type::kMicro, th.ink52,
                   funkgui::Align::right);
        }
        c.text("Hxgy", r.x + 8.0f, base - m.ascent, big, th.ink100);
        char s[2][120];
        std::snprintf(s[0], sizeof s[0], "TEXTSTYLE::PX 96 = ASCENT + DESCENT; THE EM IS %.1f PX",
                      static_cast<double>(m.em));
        std::snprintf(s[1], sizeof s[1], "CSS SIZE S -> PX = S * 96 / %.1f: CSS 16 PX IS PX %.1f",
                      static_cast<double>(m.em), static_cast<double>(16.0f * 96.0f / m.em));
        note(c, th, s[0], r.x, base + m.descent + 18.0f, r.w, th.ink52);
        note(c, th, s[1], r.x, base + m.descent + 32.0f, r.w, th.ink52);
    }

    void styles(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        const float half = std::floor(r.w * 0.5f), rx = r.x + half + 12.0f, rw = r.w - half - 12.0f;
        note(c, th, "TEXTSTYLE::WEIGHT (SDF)", r.x, r.y, half, th.ink32);
        const float weights[3] = { 0.0f, 0.04f, 0.08f };
        for (int i = 0; i < 3; ++i)
        {
            char s[32];
            std::snprintf(s, sizeof s, "Weight %.2f", static_cast<double>(weights[i]));
            c.text(s, r.x, r.y + 16.0f + static_cast<float>(i) * 26.0f, in(20.0f, 0.0f, weights[i]), th.ink100);
        }
        note(c, th, "TEXTSTYLE::TRACKING", r.x, r.y + 104.0f, half, th.ink32);
        const float tracks[3] = { 0.0f, 1.5f, 4.0f };
        for (int i = 0; i < 3; ++i)
        {
            char s[32];
            std::snprintf(s, sizeof s, "SPACED %+.1f", static_cast<double>(tracks[i]));
            c.text(s, r.x, r.y + 120.0f + static_cast<float>(i) * 22.0f, in(14.0f, tracks[i]), th.ink70);
        }
        // Live numbers, right-aligned: proportional digits jitter, tabular ones stay in their columns.
        const float propX = rx + rw * 0.5f - 16.0f;
        c.text("PROPORTIONAL", propX, r.y, funkgui::type::kMicro, th.ink32, funkgui::Align::right);
        c.text("TABULAR", rx + rw, r.y, funkgui::type::kMicro, th.ink32, funkgui::Align::right);
        for (int i = 0; i < 5; ++i)                // 2 still rows (narrowest, widest digit), 3 live
        {
            const float fi = static_cast<float>(i);
            const float v = 1000.0f * fi * (1.0f + std::sin(seconds_ * (0.4f + 0.13f * fi) + fi));
            char s[24];
            std::snprintf(s, sizeof s, "%.2f", i < 2 ? (i == 0 ? 1111.11 : 4444.44) : static_cast<double>(v));
            const float y = r.y + 16.0f + fi * 20.0f;
            c.text(s, propX, y, in(15.0f), th.ink100, funkgui::Align::right);
            c.text(s, rx + rw, y, in(15.0f, 0.0f, 0.0f, true), th.ink100, funkgui::Align::right);
        }
        note(c, th, "ALIGN: LEFT, CENTRE, RIGHT OF THE RULE", rx, r.y + 124.0f, rw, th.ink32);
        const float mid = rx + std::floor(rw * 0.5f);
        c.hairlineV(mid, r.y + 138.0f, 60.0f, th.accent);
        const funkgui::Align al[3] = { funkgui::Align::left, funkgui::Align::centre, funkgui::Align::right };
        const char* words[3] = { "Left of it", "Centred on it", "Right of it" };
        for (int i = 0; i < 3; ++i)
            c.text(words[i], mid, r.y + 140.0f + static_cast<float>(i) * 19.0f, in(14.0f), th.ink70, al[i]);
    }

    void kerning(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        const char* pairs[5][3] = { { "AV", "A", "V" }, { "To", "T", "o" }, { "Wa", "W", "a" }, { "Ty", "T", "y" },
                                    { "LT", "L", "T" } };
        const funkgui::TextStyle st = in(40.0f);
        const float cell = std::floor(r.w / 5.0f);
        for (int i = 0; i < 5; ++i)
        {
            const float x = r.x + static_cast<float>(i) * cell;
            c.text(pairs[i][0], x, r.y, st, th.ink100);                                 // kerned: one run
            float kerned[2] = {}, plain[2] = {};                    // the pen after each letter, with and without kerning
            funkgui::text::positions(atlas(), pairs[i][0], st, kerned, 2, true);
            funkgui::text::positions(atlas(), pairs[i][0], st, plain, 2, false);
            c.text(pairs[i][1], x, r.y + 48.0f, st, th.ink52);          // unkerned: each letter at its own advance
            c.text(pairs[i][2], x + plain[0], r.y + 48.0f, st, th.ink52);
            const float kern = kerned[1] - plain[1];
            char d[24];
            std::snprintf(d, sizeof d, "%+.1f PX", static_cast<double>(kern));
            note(c, th, d, x, r.y + 98.0f, cell, th.ink52);
        }
    }

    void unicode(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        namespace fonts = funkgui::fonts;
        c.text(kWords, r.x, r.y, in(17.0f), th.ink100);
        c.text(kPunctuation, r.x, r.y + 26.0f, in(17.0f), th.ink100);
        for (int i = 0; i < 10; ++i)                         // whose glyph: Inter's own, or the fallback's (accent)
        {
            const char* p = kFallback[i];
            const uint32_t cp = funkgui::text::decodeUtf8(p);
            const float x = r.x + static_cast<float>(i) * 40.0f + 18.0f;
            const bool own = fonts::hasGlyph(inter_, cp, false);
            if (fonts::hasGlyph(inter_, cp, true))           // never draw a glyph no face has (a missing glyph)
                c.text(kFallback[i], x, r.y + 58.0f, in(22.0f), own ? th.ink100 : th.accent, funkgui::Align::centre);
            c.text(own ? "INTER" : mono_ ? "MONO" : "NONE", x, r.y + 90.0f, funkgui::type::kMicro,
                   own ? th.ink32 : th.accent, funkgui::Align::centre);
        }
        char s[120];
        std::snprintf(s, sizeof s, "U+1F642 IS IN NO FACE (HASGLYPH %s): DRAWN, IT WOULD ADD NO WIDTH",
                      fonts::hasGlyph(inter_, 0x1F642) ? "TRUE" : "FALSE");
        note(c, th, s, r.x, r.y + 116.0f, r.w, th.ink52);
        note(c, th, "AND COUNT IN PRIMLIST::MISSINGGLYPHS, SO IT IS NAMED HERE, NOT DRAWN", r.x, r.y + 130.0f, r.w,
             th.ink52);
    }

    void atlasStats(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r)
    {
        const funkgui::fonts::AtlasStats a = funkgui::fonts::atlasStats();
        char s[3][120];
        std::snprintf(s[0], sizeof s[0], "%d X %d TEXELS, GENERATION %u, %d GLYPHS, %d %% USED", a.side, a.side,
                      a.generation, a.glyphs, static_cast<int>(a.used * 100.0f + 0.5f));
        std::snprintf(s[1], sizeof s[1], "GROWN %u TIMES, REBUILT %u TIMES%s", a.grows, a.rebuilds,
                      a.full ? ", FULL" : "");
        std::snprintf(s[2], sizeof s[2], "PREWARM AT ATTACH ADDED %d GLYPHS (0: AN EARLIER PANEL DID)", prewarmed_);
        for (int i = 0; i < 3; ++i)
            note(c, th, s[i], r.x, r.y + static_cast<float>(i) * 16.0f, r.w, i == 0 ? th.ink70 : th.ink52);
    }

    void paragraph(funkgui::Canvas& c, const funkgui::Theme& th, const Layout& L, float dy)
    {
        const float x = kMargin, w = static_cast<float>(w_) - 2.0f * kMargin;
        float y = L.paraTop + dy;
        c.text("A PARAGRAPH WRAPPED WITH TEXT::WIDTH, AND A LINE CUT WITH TEXT::FITELLIPSIS", x, y,
               funkgui::type::kCaption, th.ink52);
        c.hairlineH(x, y + 16.0f, w, th.ink16);
        y += 28.0f;
        for (const std::string& line : L.lines)
        {
            c.text(line.c_str(), x, y, in(16.0f), th.ink70);
            y += lineStep();
        }
        if (inter_ == 0)
            return;
        char cut[512];
        funkgui::text::fitEllipsis(atlas(), kLongLine, in(16.0f), w - 20.0f, cut, sizeof cut);
        c.rrect(x, y + 8.0f, w, 30.0f, 6.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f, th.ink16);
        c.text(cut, x + 10.0f, c.capCentreTop(y + 23.0f, in(16.0f)), in(16.0f), th.ink100);
    }

    using Section = void (FontsPanel::*)(funkgui::Canvas&, const funkgui::Theme&, funkgui::Rect);
    static constexpr Section kDraw[kSections] = { &FontsPanel::loading, &FontsPanel::sizes, &FontsPanel::metrics,
                                                  &FontsPanel::styles, &FontsPanel::kerning, &FontsPanel::unicode,
                                                  &FontsPanel::atlasStats };

    std::filesystem::path interPath_, monoPath_;
    std::string folder_;                                              // left out of the reasons shown
    uint16_t inter_ = 0, mono_ = 0, system_ = 0;
    std::string interWhy_, monoWhy_, systemWhy_, missingWhy_, notFontWhy_;
    int   prewarmed_ = 0;
    int   w_ = 1040, h_ = 900;
    float seconds_ = 0.0f, scroll_ = 0.0f;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    // examples/CMakeLists.txt copies fonts/Inter/ and the bundled face's upstream file to assets/fonts/.
    const std::filesystem::path assets = examples::besideExecutable("assets/fonts");
    FontsPanel panel(assets / "Inter-Regular-Latin.ttf", assets / "JetBrainsMono-Regular.ttf");
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: fonts";
    window.width = panel.width();
    window.height = panel.height();
    if (app.open(panel, window) == nullptr)
    {
        std::fprintf(stderr, "fonts: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif
