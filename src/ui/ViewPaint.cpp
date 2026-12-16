// ui::View: text (words, wrapping, lines), painting (boxes, text, images, SVGs, canvas() callbacks, scrollbars), the
// media in the tree (animated pictures, SVG rasters) and draw() (include/funkgui/ui/View.h "Painting").

#include "ViewImpl.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Picture.h>
#include <funkgui/media/Svg.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/widgets/Scroll.h>

#include <algorithm>
#include <cmath>

namespace funkgui::ui
{
    // ---- fonts: the one place that reads the atlas' metrics -----------------------------------------------------

    const FontAtlasSdf& textAtlas() noexcept { return FontService::get().atlas(); }

    FontMetrics fontMetrics(const TextStyle& ts) noexcept
    {
        FontMetrics m;
        if (ts.font == 0)
        {
            // the bundled face, as it always was measured (bit for bit)
            const FontAtlasSdf& a = textAtlas();
            const float k = ts.px / FontAtlasSdf::kBasePx;
            m.ascent = a.ascent() * k;
            m.descent = a.descent() * k;
            m.lineHeight = a.lineHeight() * k;
            m.capHeight = a.capHeight() * k;
            m.space = a.spaceAdvance() * k;
            return m;
        }
        const text::TextMetrics t = text::metrics(ts);   // a loaded face (text/Fonts.h)
        m.ascent = t.ascent;
        m.descent = t.descent;
        m.lineHeight = t.lineHeight;
        m.capHeight = t.capHeight;
        m.space = text::width(textAtlas(), " ", ts);
        return m;
    }

    Col faded(Col c, float opacity) noexcept
    {
        if (opacity >= 1.0f)
            return c;
        return fade(c, opacity > 0.0f ? opacity : 0.0f);
    }

    void paintGradient(Canvas& c, const Rect& r, const Gradient& g, const Corners<float>& radii, float opacity)
    {
        c.gradient(r, g, radii.topLeft, radii.topRight, radii.bottomRight, radii.bottomLeft, opacity);
    }

    void paintShadow(Canvas& c, const Rect& r, const BoxShadow& s, const Corners<float>& radii, float opacity)
    {
        c.shadow(r, radii.topLeft, radii.topRight, radii.bottomRight, radii.bottomLeft, s.x, s.y, s.blur, s.spread,
                 faded(s.color, opacity));
    }

    // ---- text ---------------------------------------------------------------------------------------------------

    namespace
    {
        // FIX-UI-B (whiteSpace pre): t[start, start + len) with each tab replaced by the spaces that reach the next tab
        // stop (stops every kTabSpaces space advances from the line's start, CSS's tab-size 8), '\r' dropped. Measuring
        // and painting both use this, so they agree.
        constexpr int kTabSpaces = 8;

        void expandPre(const std::string& t, size_t start, size_t len, const TextStyle& ts, float space,
                       std::string& out)
        {
            out.clear();
            const size_t end = std::min(t.size(), start + len);
            for (size_t i = start; i < end; ++i)
            {
                const char ch = t[i];
                if (ch == '\r')
                    continue;
                if (ch != '\t')
                {
                    out.push_back(ch);
                    continue;
                }
                const float stop = space * static_cast<float>(kTabSpaces);
                const float x = out.empty() ? 0.0f : text::width(textAtlas(), out.c_str(), ts);
                if (!(stop > 0.0f) || !(space > 0.0f) || !std::isfinite(x))
                {
                    out.push_back(' ');
                    continue;
                }
                const float next = (std::floor(x / stop) + 1.0f) * stop;
                const int n = std::max(1, static_cast<int>(std::lround((next - x) / space)));
                out.append(static_cast<size_t>(std::min(n, kTabSpaces)), ' ');
            }
        }
    }

    void View::Impl::prepareText(Node& n)
    {
        const Style& s = n.computed;
        const TextStyle ts = s.textStyle();
        const FontMetrics fm = fontMetrics(ts);
        const FontAtlasSdf& atlas = textAtlas();
        n.lineH = s.usedLineHeight(fm.lineHeight);
        n.gapW = fm.space + 2.0f * ts.tracking;
        n.wordFirst = static_cast<uint32_t>(words.size());
        const std::string& t = n.el->text;
        if (s.text.whiteSpace == WhiteSpace::pre)
        {
            // one word per line, its spaces and tabs kept; a line feed is the only break
            float maxLine = 0.0f;
            size_t i = 0;
            bool firstLine = true;
            while (i < t.size())
            {
                size_t j = t.find('\n', i);
                if (j == std::string::npos)
                    j = t.size();
                expandPre(t, i, j - i, ts, fm.space, scratch);
                Word wd;
                wd.start = static_cast<uint32_t>(i);
                wd.len = static_cast<uint32_t>(j - i);
                wd.w = scratch.empty() ? 0.0f : text::width(atlas, scratch.c_str(), ts);
                if (!std::isfinite(wd.w))
                    wd.w = 0.0f;
                wd.breakBefore = !firstLine;
                firstLine = false;
                maxLine = std::max(maxLine, wd.w);
                words.push_back(wd);
                i = j + 1;                           // a trailing line feed makes no empty last line (CSS)
            }
            n.wordCount = static_cast<uint32_t>(words.size()) - n.wordFirst;
            n.textMinW = maxLine;
            n.textMaxW = maxLine;
            return;
        }
        const bool nowrap = s.text.whiteSpace == WhiteSpace::nowrap;
        bool pendingBreak = false;
        size_t i = 0;
        float minW = 0.0f;
        while (i < t.size())
        {
            const char ch = t[i];
            if (ch == '\n')
            {
                if (!nowrap)
                    pendingBreak = true;
                ++i;
                continue;
            }
            if (ch == ' ' || ch == '\t' || ch == '\r')
            {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < t.size() && t[j] != ' ' && t[j] != '\t' && t[j] != '\r' && t[j] != '\n')
                ++j;
            scratch.assign(t, i, j - i);
            Word wd;
            wd.start = static_cast<uint32_t>(i);
            wd.len = static_cast<uint32_t>(j - i);
            wd.w = text::width(atlas, scratch.c_str(), ts);
            wd.breakBefore = pendingBreak && (words.size() > n.wordFirst);
            pendingBreak = false;
            minW = std::max(minW, wd.w);
            words.push_back(wd);
            i = j;
        }
        n.wordCount = static_cast<uint32_t>(words.size()) - n.wordFirst;
        n.textMinW = minW;
        if (s.text.textOverflow == TextOverflow::ellipsis)
            n.textMinW = std::min(minW, text::width(atlas, "\xE2\x80\xA6", ts));
        float maxW = 0.0f;
        uint32_t count = 0;
        wrapText(n, INFINITY, nullptr, maxW, count);
        n.textMaxW = maxW;
    }

    // Greedy lines at `width`: a word goes on the line while the line (its words' widths and the gaps between them,
    // summed left to right) stays within width + 0.01; a line feed ends a line (not under nowrap); a word wider than
    // the width stands alone. The same sums in the same order every time, so measuring at a width this returned
    // breaks the lines the same way.
    void View::Impl::wrapText(const Node& n, float width, std::vector<Line>* out, float& maxW, uint32_t& count) const
    {
        maxW = 0.0f;
        count = 0;
        const bool nowrap = n.computed.text.whiteSpace != WhiteSpace::normal;   // nowrap, pre
        Line cur;
        bool open = false;
        const auto close = [&]()
        {
            if (out != nullptr)
                out->push_back(cur);
            maxW = std::max(maxW, cur.w);
            ++count;
            open = false;
        };
        for (uint32_t k = 0; k < n.wordCount; ++k)
        {
            const Word& wd = words[n.wordFirst + k];
            if (open && wd.breakBefore)
                close();
            if (!open)
            {
                cur = { n.wordFirst + k, 1, wd.w };
                open = true;
                continue;
            }
            const float cand = cur.w + n.gapW + wd.w;
            if (!nowrap && cand > width + 0.01f)
            {
                close();
                cur = { n.wordFirst + k, 1, wd.w };
                open = true;
            }
            else
            {
                cur.w = cand;
                ++cur.words;
            }
        }
        if (open)
            close();
    }

    void View::Impl::layoutText(Node& n)
    {
        n.lineFirst = static_cast<uint32_t>(lines.size());
        float maxW = 0.0f;
        uint32_t count = 0;
        // Snapping edges to the layout grid may take up to one grid step off the width the text was measured at:
        // wrap with that much room, so a line that fitted when measured stays one line.
        const float slack = opt.layoutGrid > 0.0f ? 1.0f / opt.layoutGrid : 0.0f;
        wrapText(n, n.content.w + slack, &lines, maxW, count);
        n.lineCount = count;
    }

    void View::Impl::paintText(Canvas& c, const Node& n, const Rect& content)
    {
        if (n.lineCount == 0)
            return;
        const Style& s = n.computed;
        const TextStyle ts = s.textStyle();
        if (!std::isfinite(ts.px) || !(ts.px > 0.0f) || !std::isfinite(n.lineH))
            return;                                  // FIX-UI-B (#9)
        const FontMetrics fm = fontMetrics(ts);
        const Col col = faded(s.text.color, n.opacity);
        if (col.a == 0)
            return;
        const bool pre = s.text.whiteSpace == WhiteSpace::pre;
        const FontAtlasSdf& atlas = textAtlas();
        const bool ellipsis = s.text.textOverflow == TextOverflow::ellipsis;
        const Align align = s.text.textAlign;
        const float em = fm.ascent + fm.descent;
        const std::string& t = n.el->text;
        for (uint32_t li = 0; li < n.lineCount; ++li)
        {
            const Line& ln = lines[n.lineFirst + li];
            scratch.clear();
            if (pre)
            {
                const Word& wd = words[ln.firstWord];
                expandPre(t, wd.start, wd.len, ts, fm.space, scratch);
                if (scratch.empty())
                    continue;
            }
            else
                for (uint32_t k = 0; k < ln.words; ++k)
                {
                    const Word& wd = words[ln.firstWord + k];
                    if (k > 0)
                        scratch.push_back(' ');
                    scratch.append(t, wd.start, wd.len);
                }
            const char* str = scratch.c_str();
            float lineW = ln.w;
            if (ellipsis && ln.w > content.w + 0.01f)
            {
                scratch2.resize(scratch.size() + 8);
                text::fitEllipsis(atlas, scratch.c_str(), ts, std::max(0.0f, content.w), scratch2.data(),
                                  scratch2.size());
                str = scratch2.data();
                lineW = text::width(atlas, str, ts);
            }
            const float top = content.y + static_cast<float>(li) * n.lineH + (n.lineH - em) * 0.5f;
            const float baseline = c.snapY(top + fm.ascent);
            const float yTop = baseline - fm.ascent;
            if (!std::isfinite(yTop) || !std::isfinite(content.x) || !std::isfinite(content.w))
                return;
            float x = content.x;
            if (align == Align::centre)
                x = content.x + content.w * 0.5f;
            else if (align == Align::right)
                x = content.right();
            (void)lineW;
            c.text(str, x, yTop, ts, col, align);
        }
    }

    // ---- boxes --------------------------------------------------------------------------------------------------

    namespace
    {
        float fin(float v) noexcept { return std::isfinite(v) ? v : 0.0f; }
        bool finShadow(const BoxShadow& s) noexcept
        {
            return std::isfinite(s.x) && std::isfinite(s.y) && std::isfinite(s.blur) && std::isfinite(s.spread);
        }
    }

    // FIX-UI-B (#9): every number handed to the Canvas is finite: a non-finite radius or border width counts as 0, a
    // shadow or outline with one is left out.
    void View::Impl::paintBox(Canvas& c, const Node& n, const Rect& r, bool withOutline)
    {
        const VisualProps& v = n.computed.visual;
        const Edges<float> bw{ fin(n.computed.layout.border.top), fin(n.computed.layout.border.right),
                               fin(n.computed.layout.border.bottom), fin(n.computed.layout.border.left) };
        const Corners<float> rad{ fin(v.borderRadius.topLeft), fin(v.borderRadius.topRight),
                                  fin(v.borderRadius.bottomRight), fin(v.borderRadius.bottomLeft) };
        const float op = std::isfinite(n.opacity) ? n.opacity : 0.0f;

        for (int i = 0; i < v.shadowCount && i < VisualProps::kMaxShadows; ++i)
            if (finShadow(v.shadows[i]))
                paintShadow(c, r, v.shadows[i], rad, op);

        const bool uniform = bw.top == bw.right && bw.top == bw.bottom && bw.top == bw.left
                          && v.borderColor.top.r == v.borderColor.right.r && v.borderColor.top.g == v.borderColor.right.g
                          && v.borderColor.top.b == v.borderColor.right.b && v.borderColor.top.a == v.borderColor.right.a
                          && v.borderColor.top.r == v.borderColor.bottom.r && v.borderColor.top.g == v.borderColor.bottom.g
                          && v.borderColor.top.b == v.borderColor.bottom.b && v.borderColor.top.a == v.borderColor.bottom.a
                          && v.borderColor.top.r == v.borderColor.left.r && v.borderColor.top.g == v.borderColor.left.g
                          && v.borderColor.top.b == v.borderColor.left.b && v.borderColor.top.a == v.borderColor.left.a;
        const Col bg = faded(v.background, op);
        const bool grad = !v.backgroundGradient.isNone();
        const Col bc = faded(v.borderColor.top, op);
        const bool ring = uniform && bw.top > 0.0f && bc.a > 0;

        if (bg.a > 0 || (ring && !grad))
            c.rrect4(r.x, r.y, r.w, r.h, rad.topLeft, rad.topRight, rad.bottomRight, rad.bottomLeft, bg,
                     ring && !grad ? bw.top : 0.0f, bc);
        if (grad)
        {
            paintGradient(c, r, v.backgroundGradient, rad, op);
            if (ring)
                c.rrect4(r.x, r.y, r.w, r.h, rad.topLeft, rad.topRight, rad.bottomRight, rad.bottomLeft,
                         Col{ 0, 0, 0, 0 }, bw.top, bc);
        }
        if (!uniform)
        {
            const Col ct = faded(v.borderColor.top, op), cr = faded(v.borderColor.right, op);
            const Col cb = faded(v.borderColor.bottom, op), cl = faded(v.borderColor.left, op);
            if (bw.top > 0.0f && ct.a > 0)
                c.rrect(r.x, r.y, r.w, bw.top, 0.0f, ct);
            if (bw.bottom > 0.0f && cb.a > 0)
                c.rrect(r.x, r.bottom() - bw.bottom, r.w, bw.bottom, 0.0f, cb);
            const float midY = r.y + bw.top, midH = r.h - bw.top - bw.bottom;
            if (bw.left > 0.0f && cl.a > 0 && midH > 0.0f)
                c.rrect(r.x, midY, bw.left, midH, 0.0f, cl);
            if (bw.right > 0.0f && cr.a > 0 && midH > 0.0f)
                c.rrect(r.right() - bw.right, midY, bw.right, midH, 0.0f, cr);
        }
        if (withOutline)
            paintOutline(c, n, r);
    }

    void View::Impl::paintOutline(Canvas& c, const Node& n, const Rect& r)
    {
        const VisualProps& v = n.computed.visual;
        const Corners<float> rad{ fin(v.borderRadius.topLeft), fin(v.borderRadius.topRight),
                                  fin(v.borderRadius.bottomRight), fin(v.borderRadius.bottomLeft) };
        const float op = std::isfinite(n.opacity) ? n.opacity : 0.0f;
        if (v.outlineWidth > 0.0f && std::isfinite(v.outlineWidth) && std::isfinite(v.outlineOffset)
            && v.outlineColor.a > 0)
        {
            const float g = v.outlineOffset + v.outlineWidth;
            const Rect o = r.expanded(g);
            const auto grow = [g](float x) { return x > 0.0f ? std::max(0.0f, x + g) : 0.0f; };
            c.rrect4(o.x, o.y, o.w, o.h, grow(rad.topLeft), grow(rad.topRight), grow(rad.bottomRight),
                     grow(rad.bottomLeft), Col{ 0, 0, 0, 0 }, v.outlineWidth, faded(v.outlineColor, op));
        }
    }

    // ---- images and SVGs ------------------------------------------------------------------------------------------

    void View::Impl::paintImage(Canvas& c, const Node& n, const Rect& content)
    {
        const uint32_t id = n.mediaId;               // FIX-UI-B (#5): read at placement, never from the picture here
        const float iw = static_cast<float>(images::width(id)), ih = static_cast<float>(images::height(id));
        if (!(iw > 0.0f) || !(ih > 0.0f) || content.isEmpty())
            return;
        float sx = 1.0f, sy = 1.0f;
        switch (n.el->fit)
        {
            case ObjectFit::fill:
                sx = content.w / iw;
                sy = content.h / ih;
                break;
            case ObjectFit::contain:
                sx = sy = std::min(content.w / iw, content.h / ih);
                break;
            case ObjectFit::cover:
                sx = sy = std::max(content.w / iw, content.h / ih);
                break;
            case ObjectFit::none:
                break;
            case ObjectFit::scaleDown:
                sx = sy = std::min(1.0f, std::min(content.w / iw, content.h / ih));
                break;
        }
        const float dw = iw * sx, dh = ih * sy;
        const Rect dst{ content.x + (content.w - dw) * 0.5f, content.y + (content.h - dh) * 0.5f, dw, dh };
        const float x0 = std::max(dst.x, content.x), y0 = std::max(dst.y, content.y);
        const float x1 = std::min(dst.right(), content.right()), y1 = std::min(dst.bottom(), content.bottom());
        if (!(x1 > x0) || !(y1 > y0))
            return;
        const Rect vis{ x0, y0, x1 - x0, y1 - y0 };
        const Rect uv{ (vis.x - dst.x) / dst.w, (vis.y - dst.y) / dst.h, vis.w / dst.w, vis.h / dst.h };
        if (!finiteRect(vis) || !finiteRect(uv))
            return;
        c.image(id, vis, fin(n.computed.visual.borderRadius.topLeft), n.opacity, uv);
    }

    void View::Impl::paintSvg(Canvas& c, const Node& n, const Rect& content)
    {
        if (n.mediaId == 0 || content.isEmpty())
            return;
        const Rect r{ content.x + n.mediaFit.x, content.y + n.mediaFit.y, n.mediaFit.w, n.mediaFit.h };
        if (finiteRect(r))
            c.image(n.mediaId, r, 0.0f, n.opacity);
    }

    void View::Impl::tickMedia(float dt)
    {
        bool playing = false, moved = false;
        mediaSeen.clear();
        for (uint32_t i : mediaNodes)                // FIX-UI-B (#14): the media nodes only, no allocation
        {
            const Node& n = nodes[i];
            media::AnimatedPicture* a = n.el->anim;
            if (a == nullptr || !n.displayed || !*a)
                continue;
            if (std::find(mediaSeen.begin(), mediaSeen.end(), a) != mediaSeen.end())
                continue;
            mediaSeen.push_back(a);
            if (a->advance(dt))
            {
                paintDirty = true;
                moved = true;
            }
            if (a->playing() && !a->finished() && a->frameCount() > 1)
                playing = true;
        }
        if (moved)
            for (uint32_t i : mediaNodes)
                if (nodes[i].el->anim != nullptr)
                    syncMediaNode(i);
        animating = playing;
    }

    // ---- scrollbars ---------------------------------------------------------------------------------------------

    void View::Impl::paintScrollbars(Canvas& c, const Theme& th, uint32_t n)
    {
        const Node& d = nodes[n];
        for (int axis = 0; axis < 2; ++axis)
        {
            Rect track, thumb;
            if (!scrollbarGeometry(n, axis == 0, track, thumb))
                continue;
            const bool hot = (barIdent == d.ident && barVertical == (axis == 0))
                          || (barHover == d.ident && barHoverVertical == (axis == 0));
            c.rrect(thumb.x, thumb.y, thumb.w, thumb.h, scroll::kBarW * 0.5f, faded(hot ? th.ink52 : th.ink32, d.opacity));
        }
    }

    // ---- the tree ------------------------------------------------------------------------------------------------

    // FIX-UI-B (#14): a subtree whose bounds (sub) miss the clip it is seen through, or the view, records nothing (the
    // Canvas would drop it all: the frame is the same).
    void View::Impl::paint(Canvas& c, const Theme& th, uint32_t i, int clipDepth)
    {
        const Node& n = nodes[i];
        if (!n.displayed)
            return;
        Ink view{ -1.0f, -1.0f, static_cast<float>(w) + 1.0f, static_cast<float>(h) + 1.0f };
        if (n.clipped)
        {
            const Ink cl = Ink::of(n.clip, 1.0f);
            view = { std::max(view.x0, cl.x0), std::max(view.y0, cl.y0), std::min(view.x1, cl.x1),
                     std::min(view.y1, cl.y1) };
        }
        if (!n.sub.meets(view))
        {
            ++stats.culled;
            return;
        }
        ++stats.painted;
        const Rect r = screenBorder(i);
        if (!finiteRect(r))
            return;
        if (n.visible())
        {
            paintBox(c, n, r, i != focusOutlineNode);
            const Rect content = screenContent(i);
            switch (n.el->kind)
            {
                case ElementKind::text:
                    paintText(c, n, content);
                    break;
                case ElementKind::image:
                    paintImage(c, n, content);
                    break;
                case ElementKind::svg:
                    paintSvg(c, n, content);
                    break;
                case ElementKind::canvas:
                    // FIX-UI-D (#1): not while a rebuild the application asked for from outside is pending (its model
                    // may have dropped what the callback captures); draw() then leaves needsDraw() true
                    if (n.el->paint && !staleTree)
                    {
                        PaintInfo info;
                        info.theme = &th;
                        info.style = &n.computed;
                        info.border = r;
                        info.opacity = n.opacity;
                        info.dpi = c.dpi();
                        info.hovered = (n.states & stateBit(State::hover)) != 0;
                        info.active = (n.states & stateBit(State::active)) != 0;
                        info.focused = (n.states & stateBit(State::focus)) != 0;
                        info.focusVisible = (n.states & stateBit(State::focusVisible)) != 0;
                        info.disabled = n.disabled;
                        info.checked = n.el->checked;
                        info.selected = n.el->selected;
                        info.time = time;
                        if (finiteRect(content))
                            n.el->paint(c, content, info);
                    }
                    break;
                case ElementKind::div:
                    break;
            }
        }
        bool pushed = false;
        if (n.clips() && n.childCount > 0)
        {
            const float x0 = c.snapX(n.padding.x - n.shift.x), y0 = c.snapY(n.padding.y - n.shift.y);
            const float x1 = c.snapX(n.padding.x - n.shift.x + n.padding.w);
            const float y1 = c.snapY(n.padding.y - n.shift.y + n.padding.h);
            c.pushClip({ x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0) });
            pushed = true;
        }
        for (uint32_t k = 0; k < n.childCount; ++k)
            paint(c, th, order[n.orderFirst + k], clipDepth + (pushed ? 1 : 0));
        if (pushed)
            c.popClip();
        if (n.visible() && n.clips())
            paintScrollbars(c, th, i);
    }

    // FIX-UI-B: the focused element's outline is painted after its layer (the tree, or its overlay), outside the
    // clips of its ancestors but inside the nearest one grown by the outline's reach, so a ring at a clip's edge shows
    // whole and one scrolled far out of view does not.
    void View::Impl::paintFocusOutline(Canvas& c, uint16_t layer)
    {
        if (focusOutlineNode == kNone || nodes[focusOutlineNode].layer != layer)
            return;
        const Node& n = nodes[focusOutlineNode];
        if (!n.visible())
            return;
        const VisualProps& v = n.computed.visual;
        const Rect r = screenBorder(focusOutlineNode);
        if (!finiteRect(r))
            return;
        bool pushed = false;
        if (n.clipped)
        {
            const float g = std::fabs(fin(v.outlineOffset)) + fin(v.outlineWidth) + 1.0f;
            const Rect cl = n.clip.expanded(g);
            const float x0 = c.snapX(std::max(0.0f, cl.x)), y0 = c.snapY(std::max(0.0f, cl.y));
            const float x1 = c.snapX(std::min(static_cast<float>(w), cl.right()));
            const float y1 = c.snapY(std::min(static_cast<float>(h), cl.bottom()));
            if (!(x1 > x0) || !(y1 > y0))
                return;
            c.pushClip({ x0, y0, x1 - x0, y1 - y0 });
            pushed = true;
        }
        paintOutline(c, n, r);
        if (pushed)
            c.popClip();
    }

    void View::draw(Canvas& c, const Theme& th)
    {
        auto& im = *impl_;
        ++im.stats.draws;
        im.paintDirty = false;
        im.drawnDpi = c.dpi();
        im.stats.painted = 0;
        im.stats.culled = 0;
        if (im.nodes.empty())
            return;
        ++im.dispatchDepth;                          // FIX-UI-B (#1): a canvas() callback cannot rebuild under draw()
        const uint32_t f = im.nodeByIdent(im.focusIdent);
        im.focusOutlineNode = f != kNone && im.nodes[f].computed.visual.outlineWidth > 0.0f ? f : kNone;
        im.paint(c, th, 0, c.clipDepth());
        im.paintFocusOutline(c, 0);
        for (const OverlayRec& o : im.overlays)      // the overlay layer, in call order
            if (o.node < im.nodes.size())
            {
                im.paint(c, th, o.node, c.clipDepth());
                im.paintFocusOutline(c, im.nodes[o.node].layer);
            }
        --im.dispatchDepth;
        if (im.staleTree)
            im.paintDirty = true;                    // FIX-UI-D: drawn again (whole) after the rebuild
    }
}
