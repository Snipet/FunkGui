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
        const bool nowrap = n.computed.text.whiteSpace == WhiteSpace::nowrap;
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
        const FontMetrics fm = fontMetrics(ts);
        const Col col = faded(s.text.color, n.opacity);
        if (col.a == 0)
            return;
        const FontAtlasSdf& atlas = textAtlas();
        const bool ellipsis = s.text.textOverflow == TextOverflow::ellipsis;
        const Align align = s.text.textAlign;
        const float em = fm.ascent + fm.descent;
        const std::string& t = n.el->text;
        for (uint32_t li = 0; li < n.lineCount; ++li)
        {
            const Line& ln = lines[n.lineFirst + li];
            scratch.clear();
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

    void View::Impl::paintBox(Canvas& c, const Node& n, const Rect& r)
    {
        const VisualProps& v = n.computed.visual;
        const Edges<float>& bw = n.computed.layout.border;
        const Corners<float>& rad = v.borderRadius;
        const float op = n.opacity;

        for (int i = 0; i < v.shadowCount; ++i)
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
        if (v.outlineWidth > 0.0f && v.outlineColor.a > 0)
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
        const uint32_t id = n.el->anim != nullptr ? n.el->anim->id() : n.el->imageId;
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
        c.image(id, vis, n.computed.visual.borderRadius.topLeft, n.opacity, uv);
    }

    void View::Impl::paintSvg(Canvas& c, const Node& n, const Rect& content)
    {
        media::SvgPicture* p = n.el->svg;
        if (p == nullptr || p->id() == 0 || content.isEmpty())
            return;
        c.image(p->id(), p->fit(content), 0.0f, n.opacity);
    }

    void View::Impl::tickMedia(float dt)
    {
        bool playing = false;
        std::vector<const media::AnimatedPicture*> seen;
        for (const Node& n : nodes)
        {
            media::AnimatedPicture* a = n.el->anim;
            if (a == nullptr || !n.displayed || !*a)
                continue;
            if (std::find(seen.begin(), seen.end(), a) != seen.end())
                continue;
            seen.push_back(a);
            if (a->advance(dt))
                paintDirty = true;
            if (a->playing() && !a->finished() && a->frameCount() > 1)
                playing = true;
        }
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

    void View::Impl::paint(Canvas& c, const Theme& th, uint32_t i, int clipDepth)
    {
        const Node& n = nodes[i];
        if (!n.displayed)
            return;
        const Rect r = screenBorder(i);
        if (n.visible())
        {
            paintBox(c, n, r);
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
                    if (n.el->paint)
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
                        info.disabled = n.el->disabled;
                        info.checked = n.el->checked;
                        info.selected = n.el->selected;
                        info.time = time;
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

    void View::draw(Canvas& c, const Theme& th)
    {
        auto& im = *impl_;
        ++im.stats.draws;
        im.paintDirty = false;
        im.drawnDpi = c.dpi();
        if (im.nodes.empty())
            return;
        im.paint(c, th, 0, c.clipDepth());
        for (const OverlayRec& o : im.overlays)      // the overlay layer, in call order
            if (o.node < im.nodes.size())
                im.paint(c, th, o.node, c.clipDepth());
    }
}
