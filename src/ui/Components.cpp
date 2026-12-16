// UI-COMPONENTS: buttons, choices, slider, progress, select, context menus, tabs, separator, badge, virtualList and
// the overlays (include/funkgui/ui/Components.h). Text fields are ComponentText.cpp, default styles
// ComponentStyles.cpp.

#include "ViewImpl.h"

#include <funkgui/ui/Components.h>
#include <funkgui/widgets/Scroll.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace funkgui::ui
{
    namespace
    {
        // Chevron and tick, drawn in the element's text colour.
        void paintCheck(Canvas& c, const Rect& r, const PaintInfo& info)
        {
            const Col col = faded(info.style->text.color, info.opacity);
            const float xs[3] = { r.x + r.w * 0.08f, r.x + r.w * 0.38f, r.x + r.w * 0.92f };
            const float ys[3] = { r.y + r.h * 0.52f, r.y + r.h * 0.80f, r.y + r.h * 0.18f };
            c.segment(xs[0], ys[0], xs[1], ys[1], 1.8f, col);
            c.segment(xs[1], ys[1], xs[2], ys[2], 1.8f, col);
        }

        void paintChevron(Canvas& c, const Rect& r, const PaintInfo& info)
        {
            const Col col = faded(info.style->text.color, info.opacity);
            const float cx = r.centreX(), cy = r.centreY();
            const float hw = r.w * 0.4f, hh = r.h * 0.22f;
            c.segment(cx - hw, cy - hh, cx, cy + hh, 1.5f, col);
            c.segment(cx, cy + hh, cx + hw, cy - hh, 1.5f, col);
        }

        std::string childId(std::string_view id, int i)
        {
            std::string s(id);
            s.push_back('/');
            s += std::to_string(i);
            return s;
        }

        float clampf(float v, float lo, float hi) noexcept { return clampSafe(v, lo, hi); }   // NaN-safe (REVIEW-C #9)

        // A chain on a temporary (div().cls(…)) yields Element&: take() moves it on instead of copying the subtree.
        template <class E> Element take(E&& e) { return std::move(e); }   // binds a chain on a temporary before and after the rvalue-qualified setters
    }

    // ---- text and buttons ---------------------------------------------------------------------------------------

    Element label(std::string text) { return ui::text(std::move(text)); }

    Element button(std::string label)
    {
        Element e = div();
        e.type("button").focusable().role(A11yRole::button);
        e.label(label);
        e.child(ui::text(std::move(label)));
        return e;
    }

    Element button(media::SvgPicture& icon, std::string label)
    {
        Element e = div();
        e.type("button").focusable().role(A11yRole::button);
        e.label(label);
        e.child(take(svg(icon).cls("button-icon")));
        e.child(ui::text(std::move(label)));
        return e;
    }

    Element iconButton(media::SvgPicture& icon, std::string a11yLabel)
    {
        Element e = div();
        e.type("button").cls("icon").focusable().role(A11yRole::button);
        e.label(std::move(a11yLabel));
        e.child(take(svg(icon).cls("button-icon")));
        return e;
    }

    // ---- choices ----------------------------------------------------------------------------------------------

    Element checkbox(std::string label, bool checked, std::function<void(bool)> onChange)
    {
        Element box = div();
        box.cls("checkbox-box");
        if (checked)
            box.child(take(canvas(&paintCheck).cls("checkbox-mark")));
        Element e = div();
        e.type("checkbox").focusable().role(A11yRole::toggleButton).checked(checked);
        e.label(label);
        e.onClick([checked, cb = std::move(onChange)] { if (cb) cb(!checked); });
        e.child(std::move(box));
        if (!label.empty())
            e.child(ui::text(std::move(label)));
        return e;
    }

    Element toggle(std::string label, bool on, std::function<void(bool)> onChange)
    {
        Element e = div();
        e.type("toggle").focusable().role(A11yRole::toggleButton).checked(on);
        e.label(label);
        e.onClick([on, cb = std::move(onChange)] { if (cb) cb(!on); });
        e.child(take(div().cls("toggle-track").child(take(div().cls("toggle-thumb")))));
        if (!label.empty())
            e.child(ui::text(std::move(label)));
        return e;
    }

    Element radio(std::string label, bool selected, std::function<void()> onSelect)
    {
        Element ring = div();
        ring.cls("radio-ring");
        if (selected)
            ring.child(take(div().cls("radio-dot")));
        Element e = div();
        e.type("radio").focusable().role(A11yRole::radioButton).checked(selected);
        e.label(label);
        e.onClick([cb = std::move(onSelect)] { if (cb) cb(); });
        e.child(std::move(ring));
        if (!label.empty())
            e.child(ui::text(std::move(label)));
        return e;
    }

    Element radioGroup(BuildContext& cx, std::string_view id, int value, const std::vector<std::string>& labels,
                       std::function<void(int)> onChange)
    {
        const int n = static_cast<int>(labels.size());
        const int stop = value >= 0 && value < n ? value : 0;
        auto cb = std::make_shared<std::function<void(int)>>(std::move(onChange));
        Element g = div();
        g.id(id).type("radiogroup").role(A11yRole::radioGroup);
        for (int i = 0; i < n; ++i)
        {
            Element r = radio(labels[static_cast<size_t>(i)], i == value, [cb, i] { if (*cb) (*cb)(i); });
            r.id(childId(id, i)).tabIndex(i == stop ? 0 : -1);
            g.child(std::move(r));
        }
        View* v = &cx.view();
        const std::string gid(id);
        const int cur = value >= 0 && value < n ? value : -1;   // FIX-UI-C (REVIEW-C #8): out of range: none
        g.onKeyDown([v, gid, cb, cur, n](const KeyboardEvent& e)
        {
            if (n <= 0 || e.disabled)
                return;
            int to = -1;
            if (e.key == Key::down || e.key == Key::right)
                to = cur < 0 ? 0 : (cur + 1) % n;
            else if (e.key == Key::up || e.key == Key::left)
                to = cur <= 0 ? n - 1 : cur - 1;
            if (to < 0)
                return;
            e.preventDefault();
            e.stopPropagation();
            if (*cb)
                (*cb)(to);
            v->focus(childId(gid, to));
        });
        return g;
    }

    // ---- slider and progress --------------------------------------------------------------------------------------

    Element slider(float value, std::function<void(float)> onChange, SliderRange range)
    {
        const float lo = range.lo, hi = range.hi > range.lo ? range.hi : range.lo;
        const float span = hi - lo;
        const float v = clampf(value, lo, hi);
        const float frac = span > 0.0f ? (v - lo) / span : 0.0f;
        const float keyStep = range.step > 0.0f ? range.step : span / 100.0f;
        auto set = [lo, hi, v, range, cb = std::move(onChange)](float x)
        {
            if (!std::isfinite(x))
                return;                              // FIX-UI-B (REVIEW-C #9): never onChange(NaN)
            float to = clampf(x, lo, hi);
            if (range.step > 0.0f)
                to = clampf(lo + std::round((to - lo) / range.step) * range.step, lo, hi);
            if (to != v && cb)
                cb(to);
        };
        constexpr float kInset = 8.0f;               // the thumb's half width: its centre's travel ends here
        auto fromPointer = [set, lo, span](float localX, float width)
        {
            const float travel = width - 2.0f * kInset;
            set(lo + (travel > 0.0f ? clampf((localX - kInset) / travel, 0.0f, 1.0f) : 0.0f) * span);
        };
        Element e = div();
        e.type("slider").focusable().role(A11yRole::slider).px(kInset);
        e.a11yRange(v, lo, hi, range.step);
        e.onMouseDown([fromPointer](const MouseEvent& m)
        {
            if (m.button == Button::left && !m.popup)
                fromPointer(m.local.x, m.bounds.w);
        });
        e.onDrag([fromPointer](const DragEvent& d) { fromPointer(d.local.x, d.bounds.w); });
        e.onKeyDown([set, v, lo, hi, keyStep](const KeyboardEvent& k)
        {
            float to = v;
            switch (k.key)
            {
                case Key::left: case Key::down: to = v - keyStep; break;
                case Key::right: case Key::up: to = v + keyStep; break;
                case Key::pageDown: to = v - 10.0f * keyStep; break;
                case Key::pageUp: to = v + 10.0f * keyStep; break;
                case Key::home: to = lo; break;
                case Key::end: to = hi; break;
                default: return;
            }
            k.preventDefault();
            k.stopPropagation();
            set(to);
        });
        e.onWheel([set, v, keyStep](const MouseWheelEvent& w)
        {
            if (w.disabled)
                return;
            const float d = w.dy != 0.0f ? w.dy : -w.dx;
            if (d == 0.0f)
                return;
            w.preventDefault();
            w.stopPropagation();
            // FIX-UI-C (REVIEW-C #12): a notched wheel steps once per event (as before); smooth deltas are summed by
            // the View into notch-equivalents, one step each
            const int k = !w.smooth ? (d > 0.0f ? 1 : -1) : (w.dy != 0.0f ? w.notches : -w.notchesX);
            if (k != 0)
                set(v + static_cast<float>(k) * keyStep);
        });
        e.onA11yAction([set, v, keyStep](A11yAction a, double x)
        {
            if (a == A11yAction::increment)
                set(v + keyStep);
            else if (a == A11yAction::decrement)
                set(v - keyStep);
            else if (a == A11yAction::setValue)
                set(static_cast<float>(x));
        });
        const float pctv = frac * 100.0f;
        e.child(take(div().cls("slider-track")
                         .child(take(div().cls("slider-fill").w(pct(pctv))))
                         .child(take(div().cls("slider-thumb").left(pct(pctv))))));
        return e;
    }

    Element progress(float value)
    {
        const float v = clampf(value, 0.0f, 1.0f);
        Element e = div();
        e.type("progress").role(A11yRole::progressBar);
        e.a11yRange(v, 0.0, 1.0);
        e.child(take(div().cls("progress-fill").w(pct(v * 100.0f))));
        return e;
    }

    Element progressIndeterminate()
    {
        Element e = div();
        e.type("progress").cls("indeterminate").role(A11yRole::progressBar);
        e.child(take(canvas([](Canvas& c, const Rect& r, const PaintInfo& info)
                       {
                           // a segment of 30 % of the width, sweeping across in 1.4 s
                           const double cycle = 1.4;
                           const double ph = std::fmod(info.time, cycle) / cycle;
                           const float segW = r.w * 0.3f;
                           const float x0 = r.x - segW + static_cast<float>(ph) * (r.w + segW);
                           const float a = std::max(r.x, x0), b = std::min(r.right(), x0 + segW);
                           if (b > a)
                               c.rrect(a, r.y, b - a, r.h, r.h * 0.5f, faded(info.style->text.color, info.opacity));
                       })
                    .cls("progress-fill").animate()));
        return e;
    }

    // ---- menus -------------------------------------------------------------------------------------------------

    Element select(BuildContext& cx, int value, std::vector<std::string> options, std::function<void(int)> onChange)
    {
        const int n = static_cast<int>(options.size());
        const std::string current = value >= 0 && value < n ? options[static_cast<size_t>(value)] : std::string();
        View* v = &cx.view();
        const Theme theme = cx.theme();
        auto cb = std::make_shared<std::function<void(int)>>(std::move(onChange));
        auto opts = std::make_shared<std::vector<std::string>>(std::move(options));
        auto open = [v, theme, cb, opts, value](const Rect& anchor)
        {
            HostServices* h = v->host();
            if (h == nullptr || opts->empty())
                return;
            MenuRequest req;
            for (size_t i = 0; i < opts->size(); ++i)
            {
                MenuItem it;
                it.id = static_cast<int>(i) + 1;
                it.label = (*opts)[i];
                it.radio = true;
                it.checked = static_cast<int>(i) == value;
                req.items.push_back(std::move(it));
            }
            req.anchor = anchor;
            req.theme = theme;
            req.selectedId = value >= 0 ? value + 1 : 0;
            req.minWidth = anchor.w;
            // The choice is an index into the options this menu showed, given to the onChange of the build that
            // opened it (both captured together: FIX-UI-C), and only when it is one of them.
            const int count = static_cast<int>(opts->size());
            h->showMenu(req, [v, cb, count](int id)
            {
                if (id > 0 && id <= count && *cb)
                {
                    (*cb)(id - 1);
                    v->invalidate();
                }
            });
        };
        Element e = div();
        e.type("select").focusable().role(A11yRole::comboBox);
        e.label(current);
        e.a11yValue(current);
        e.onClick([open](const ClickEvent& c) { open(c.bounds); });
        const int cur = value >= 0 && value < n ? value : -1;   // FIX-UI-C (REVIEW-C #8)
        e.onKeyDown([cb, cur, n](const KeyboardEvent& k)
        {
            int to = -1;
            if (k.key == Key::down && cur + 1 < n)
                to = cur + 1;                        // (none chosen: the first)
            else if (k.key == Key::up && cur > 0)
                to = cur - 1;
            else if (k.key == Key::up && cur < 0 && n > 0)
                to = n - 1;                          // (none chosen: the last)
            if (k.key != Key::down && k.key != Key::up)
                return;
            k.preventDefault();
            k.stopPropagation();
            if (to >= 0 && *cb)
                (*cb)(to);
        });
        // (an assistive technology's showMenu clicks it: the menu opens at its box; FIX-UI-C)
        e.child(take(ui::text(current).cls("select-value")));
        e.child(take(canvas(&paintChevron).cls("select-chevron")));
        return e;
    }

    std::function<void(const MouseEvent&)> contextMenu(BuildContext& cx, std::vector<MenuItem> items,
                                                       std::function<void(int)> onChoose)
    {
        View* v = &cx.view();
        const Theme theme = cx.theme();
        auto shared = std::make_shared<std::vector<MenuItem>>(std::move(items));
        auto cb = std::make_shared<std::function<void(int)>>(std::move(onChoose));
        return [v, theme, shared, cb](const MouseEvent& e)
        {
            HostServices* h = v->host();
            if (h == nullptr)
                return;
            MenuRequest req;
            req.items = *shared;
            req.anchor = Rect{ e.view.x, e.view.y, 0.0f, 0.0f };
            req.theme = theme;
            e.stopPropagation();
            h->showMenu(req, [v, cb](int id)
            {
                if (id > 0 && *cb)
                {
                    (*cb)(id);
                    v->invalidate();
                }
            });
        };
    }

    // ---- structure ----------------------------------------------------------------------------------------------

    // The bar of tabs() (both forms).
    static Element tabBar(BuildContext& cx, std::string_view id, int active, const std::vector<std::string>& labels,
                   std::function<void(int)> onChange)
    {
        const int n = static_cast<int>(labels.size());
        const int stop = active >= 0 && active < n ? active : 0;
        auto cb = std::make_shared<std::function<void(int)>>(std::move(onChange));
        Element bar = div();
        bar.type("tabbar").role(A11yRole::radioGroup);
        for (int i = 0; i < n; ++i)
        {
            Element t = div();
            t.id(childId(id, i)).type("tab").role(A11yRole::radioButton).selected(i == active)
                            .checked(i == active).tabIndex(i == stop ? 0 : -1);
            t.label(labels[static_cast<size_t>(i)]);
            t.onClick([cb, i, active] { if (*cb && i != active) (*cb)(i); });
            t.child(ui::text(labels[static_cast<size_t>(i)]));
            bar.child(std::move(t));
        }
        View* v = &cx.view();
        const std::string tid(id);
        const int cur = active >= 0 && active < n ? active : -1;   // FIX-UI-C (REVIEW-C #8)
        bar.onKeyDown([v, tid, cb, cur, n](const KeyboardEvent& e)
        {
            if (n <= 0 || e.disabled)
                return;
            int to = -1;
            if (e.key == Key::right)
                to = cur < 0 ? 0 : (cur + 1) % n;
            else if (e.key == Key::left)
                to = cur <= 0 ? n - 1 : cur - 1;
            else if (e.key == Key::home)
                to = 0;
            else if (e.key == Key::end)
                to = n - 1;
            if (to < 0)
                return;
            e.preventDefault();
            e.stopPropagation();
            if (*cb && to != cur)
                (*cb)(to);
            v->focus(childId(tid, to));
        });
        return bar;
    }

    Element tabs(BuildContext& cx, std::string_view id, int active, const std::vector<std::string>& labels,
                 std::function<void(int)> onChange, Element panel)
    {
        Element bar = tabBar(cx, id, active, labels, std::move(onChange));
        return take(div().id(id).type("tabs").child(std::move(bar)).child(take(div().type("tabpanel").child(std::move(panel)))));
    }

    Element tabs(BuildContext& cx, std::string_view id, int active, const std::vector<std::string>& labels,
                 std::function<void(int)> onChange, std::vector<Element> panels)
    {
        Element bar = tabBar(cx, id, active, labels, std::move(onChange));
        Element root = div();
        root.id(id).type("tabs").child(std::move(bar));
        for (size_t i = 0; i < panels.size(); ++i)
        {
            // every panel stays in the tree, keyed by its index; the inactive ones are display: none
            Element p = div();
            p.type("tabpanel").key(static_cast<int64_t>(i)).child(std::move(panels[i]));
            if (static_cast<int>(i) != active)
                p.hidden();
            root.child(std::move(p));
        }
        return root;
    }

    Element separator(bool vertical)
    {
        Element e = div();
        e.type("separator");
        if (vertical)
            e.cls("vertical");
        return e;
    }

    Element badge(std::string text)
    {
        Element e = div();
        e.type("badge");
        e.child(ui::text(std::move(text)));
        return e;
    }

    // ---- lists -------------------------------------------------------------------------------------------------

    namespace
    {
        // FIX-UI-C (REVIEW-C #7): a list's place as a position in its rows (px from the first row's top, in double),
        // kept across builds; `shown` is the scroll offset it was last mapped to.
        struct ListState
        {
            double pos = 0.0;
            float  shown = -1.0f;
            // CONSUMER-FIX: the rows the last build made ([first, last)) and the item count then (-1: no build yet)
            int    builtFirst = 0, builtLast = 0, builtCount = -1;
        };
    }

    Element virtualList(BuildContext& cx, std::string_view id, int itemCount, float itemHeight,
                        const std::function<Element(int)>& row, int overscan)
    {
        const int count = std::max(0, itemCount);
        const double ih = itemHeight > 0.0f && std::isfinite(itemHeight) ? static_cast<double>(itemHeight) : 1.0;
        const float ihf = static_cast<float>(ih);
        const Point off = cx.scrollOffset(id);
        const Rect b = cx.bounds(id);
        const double viewH = b.h > 0.0f ? static_cast<double>(b.h) : static_cast<double>(cx.viewSize().h);
        const int over = std::clamp(overscan, 0, 1 << 16);
        // The content is the rows' height up to kVirtualListMaxPx; beyond it, scroll offsets map linearly onto the
        // rows (the thumb spans the whole list) and the wheel moves the rows by its usual distance.
        const double total = static_cast<double>(count) * ih;
        const double content = std::min(total, kVirtualListMaxPx);
        const double room = std::max(0.0, content - viewH), span = std::max(0.0, total - viewH);
        const double scale = total > kVirtualListMaxPx && room > 0.0 ? span / room : 1.0;
        ListState& st = cx.state<ListState>(id);
        const double s = static_cast<double>(off.y);
        if (scale == 1.0)
            st.pos = s;
        else if (off.y != st.shown)
            st.pos = s * scale;                      // moved by the scrollbar, scrollTo, keys: follow it
        st.pos = std::clamp(st.pos, 0.0, span);
        st.shown = off.y;
        // the rows in view, in double, clamped before any cast
        const double firstD = std::floor(st.pos / ih) - static_cast<double>(over);
        const double lastD = std::ceil((st.pos + viewH) / ih) + static_cast<double>(over);
        const int first = static_cast<int>(std::clamp(firstD, 0.0, static_cast<double>(count)));
        const int last = static_cast<int>(std::clamp(lastD, static_cast<double>(first), static_cast<double>(count)));
        // rows positioned relative to the first one built: their own offsets are small exact numbers; only the
        // block's top is large (and lands on the scroll offset's grid, so rows move together, never apart)
        Element rows = div();
        rows.cls("virtuallist-rows").absolute().left(0).right(0)
            .top(static_cast<float>(s - (st.pos - static_cast<double>(first) * ih)))
            .h(static_cast<float>(static_cast<double>(last - first) * ih));
        if (row)
            for (int i = first; i < last; ++i)
            {
                Element r = row(i);
                r.key(static_cast<int64_t>(i)).absolute().left(0).right(0)
                    .top(static_cast<float>(static_cast<double>(i - first) * ih)).h(ihf);
                // CONSUMER-FIX: a row the list already held (an index under the last build's count) that is new to
                // the tree only because it scrolled into view does not play its appear(); the list's first rows and
                // rows added to the model (indices at or past the last count) still do. Only the row's own appear():
                // an element inside it with one plays it, as before.
                if (st.builtCount >= 0 && i < st.builtCount && (i < st.builtFirst || i >= st.builtLast))
                    r.appear(0.0f, Style{});
                rows.child(std::move(r));
            }
        st.builtFirst = first;
        st.builtLast = last;
        st.builtCount = count;
        Element contentEl = div();
        contentEl.cls("virtuallist-content").relative().shrink0().h(static_cast<float>(content));
        contentEl.child(std::move(rows));
        Element e = div();
        e.id(id).type("virtuallist").onScroll([] {});
        if (scale != 1.0)
        {
            View* v = &cx.view();
            const std::string sid(id);
            ListState* sp = &st;
            e.onWheel([v, sid, sp, scale, span, ihf](const MouseWheelEvent& w)
            {
                if (w.dy == 0.0f || w.mods.shift)
                    return;
                const double px = static_cast<double>(scroll::wheelPx(w.dy, w.smooth, ihf));
                if (!std::isfinite(px))
                    return;
                w.preventDefault();
                w.stopPropagation();
                sp->pos = std::clamp(sp->pos - px, 0.0, span);
                const float to = static_cast<float>(sp->pos / scale);
                sp->shown = to;
                v->scrollTo(sid, 0.0f, to);
                v->invalidate();
            });
        }
        e.child(std::move(contentEl));
        return e;
    }

    // ---- overlays ----------------------------------------------------------------------------------------------

    void popover(BuildContext& cx, std::string_view anchorId, Element content, std::function<void()> onDismiss,
                 Placement placement)
    {
        OverlayOptions o;
        o.anchorId = std::string(anchorId);
        o.placement = placement;
        o.gap = 6.0f;
        o.dismissOnEscape = true;
        o.dismissOnOutsidePress = true;
        o.onDismiss = std::move(onDismiss);
        const float dy = placement == Placement::above ? 4.0f : (placement == Placement::below ? -4.0f : 0.0f);
        cx.overlay(take(div().type("popover").appear(0.12f, [dy](Style& s) { s.opacity(0.0f).translateY(dy); })
                            .child(std::move(content))),
                   std::move(o));
    }

    void modal(BuildContext& cx, std::string_view id, Element content, std::function<void()> onClose)
    {
        auto cb = std::make_shared<std::function<void()>>(std::move(onClose));
        OverlayOptions o;
        o.trapFocus = true;
        o.dismissOnEscape = true;
        o.onDismiss = [cb] { if (*cb) (*cb)(); };
        Element scrim = div();
        scrim.id(id).type("modal").inset(0)
                            .appear(0.15f, [](Style& s) { s.opacity(0.0f); })
                            .onClick([cb] { if (*cb) (*cb)(); });
        scrim.child(take(div().cls("modal-content")
                        .appear(0.18f, [](Style& s) { s.translateY(8.0f); })
                        .onClick([](const ClickEvent& e) { e.stopPropagation(); })
                        .child(std::move(content))));
        cx.overlay(std::move(scrim), std::move(o));
    }

    void dialog(BuildContext& cx, std::string_view id, std::string title, Element body, Element footer,
                std::function<void()> onClose)
    {
        Element d = div();
        d.type("dialog").role(a11yrole::group);
        d.label(title);
        d.child(take(ui::text(std::move(title)).cls("dialog-title")));
        d.child(take(div().cls("dialog-body").child(std::move(body))));
        d.child(take(div().cls("dialog-footer").child(std::move(footer))));
        modal(cx, id, std::move(d), std::move(onClose));
    }
}
