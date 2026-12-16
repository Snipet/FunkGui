// ui::View: input — hit-testing, hover, press and drag capture, clicks, the wheel and scrolling, focus and keys,
// files, accessibility actions (include/funkgui/ui/View.h "Input").

#include "ViewImpl.h"

#include <funkgui/widgets/Scroll.h>

#include <algorithm>
#include <cmath>

namespace funkgui::ui
{
    namespace
    {
        using Slot = Element::Slot;

        // The handler of `slot` for each event type.
        const std::function<void(const ClickEvent&)>* slotOf(const detail::Handlers& h, Slot, const ClickEvent*)
        {
            return &h.click;
        }
        const std::function<void(const MouseEvent&)>* slotOf(const detail::Handlers& h, Slot s, const MouseEvent*)
        {
            return &h.mouse[static_cast<int>(s) - static_cast<int>(Slot::doubleClick)];
        }
        const std::function<void(const MouseWheelEvent&)>* slotOf(const detail::Handlers& h, Slot,
                                                                   const MouseWheelEvent*)
        {
            return &h.wheel;
        }
        const std::function<void(const KeyboardEvent&)>* slotOf(const detail::Handlers& h, Slot s,
                                                                 const KeyboardEvent*)
        {
            return s == Slot::keyUp ? &h.keyUp : &h.keyDown;
        }
        const std::function<void(const TextInputEvent&)>* slotOf(const detail::Handlers& h, Slot,
                                                                 const TextInputEvent*)
        {
            return &h.textInput;
        }
        const std::function<void(const CompositionEvent&)>* slotOf(const detail::Handlers& h, Slot,
                                                                    const CompositionEvent*)
        {
            return &h.composition;
        }
        const std::function<void(const DropEvent&)>* slotOf(const detail::Handlers& h, Slot, const DropEvent*)
        {
            return &h.files;
        }

        template <class E>
        void setLocal(E& e, const Rect& b)
        {
            if constexpr (requires { e.local; e.view; })
                e.local = { e.view.x - b.x, e.view.y - b.y };
        }

        // Disabled elements keep only these.
        bool allowedWhenDisabled(Slot s)
        {
            return s == Slot::mouseEnter || s == Slot::mouseLeave || s == Slot::mouseMove || s == Slot::wheel;
        }

        bool hasSlot(const Node& n, Slot s)
        {
            return n.el->hasHandlers && n.el->handlers && n.el->handlers->has(s)
                && (!n.disabled || allowedWhenDisabled(s));
        }

        PointerFields pointerFields(const PointerEvent& e)
        {
            PointerFields f;
            f.view = { e.x, e.y };
            f.mods = e.mods;
            f.button = e.button;
            f.clicks = e.clicks;
            return f;
        }

        MouseEvent mouseEvent(const PointerEvent& e)
        {
            MouseEvent m;
            static_cast<PointerFields&>(m) = pointerFields(e);
            m.popup = e.popup;
            return m;
        }
    }

    // ---- dispatch -----------------------------------------------------------------------------------------------

    // FIX-UI-D (#1): an event (input, a command, an a11y action) that starts while a rebuild the application asked for
    // from outside is pending rebuilds first, so its handlers, hit test and overlays are the current tree's.
    void View::Impl::beginDispatch()
    {
        if (dispatchDepth == 0 && staleTree)
            refresh();
        ++dispatchDepth;
    }

    void View::Impl::endDispatch()
    {
        if (--dispatchDepth == 0)
            refresh();
    }

    // Runs `slot` on `from` and its ancestors until one stops the propagation. One handler per element; the event's
    // bounds and local position follow the element. Returns whether any handler ran.
    template <class E>
    bool View::Impl::bubble(uint32_t from, E& e, Slot slot)
    {
        bool ran = false;
        for (uint32_t n = from; n != kNone && n < nodes.size(); n = nodes[n].parent)
        {
            const Node& d = nodes[n];
            if (!hasSlot(d, slot))
                continue;
            const auto* fn = slotOf(*d.el->handlers, slot, static_cast<const E*>(nullptr));
            if (fn == nullptr || !*fn)
                continue;
            e.bounds = screenBorder(n);
            e.disabled = d.disabled;
            setLocal(e, e.bounds);
            (*fn)(e);
            ran = true;
            handlerRan = true;
            if (e.propagationStopped())
                break;
        }
        return ran;
    }

    // ---- hit-testing --------------------------------------------------------------------------------------------

    uint32_t View::Impl::hitTest(float x, float y, bool, bool*, bool*) const
    {
        if (nodes.empty())
            return kNone;
        const Point p{ x, y };
        const auto hit = [&](auto& self_, uint32_t n) -> uint32_t
        {
            const Node& d = nodes[n];
            if (!d.displayed || !d.sub.contains(x, y))   // FIX-UI-B (#14): culled like paint; empty when not finite
                return kNone;
            if (d.clipped && !d.clip.contains(p))
                return kNone;
            for (uint32_t k = d.childCount; k > 0; --k)
            {
                const uint32_t r = self_(self_, order[d.orderFirst + k - 1]);
                if (r != kNone)
                    return r;
            }
            if (d.visible() && d.computed.visual.pointerEvents == PointerEvents::autoEvents
                && screenBorder(n).contains(p))
                return n;
            return kNone;
        };
        for (size_t k = overlays.size(); k > 0; --k)  // the overlay layer first, the last on top
            if (overlays[k - 1].node < nodes.size())
                if (const uint32_t r = hit(hit, overlays[k - 1].node); r != kNone)
                    return r;
        return hit(hit, 0);
    }

    bool View::Impl::scrollbarGeometry(uint32_t n, bool vertical, Rect& track, Rect& thumb) const
    {
        const Node& d = nodes[n];
        if (!d.visible() || !(vertical ? d.canScrollY() : d.canScrollX()))
            return false;
        const Point m = maxScroll(d);
        if (!((vertical ? m.y : m.x) > 0.5f))
            return false;
        const Rect p{ d.padding.x - d.shift.x, d.padding.y - d.shift.y, d.padding.w, d.padding.h };
        const float bw = scroll::kBarW, in = scroll::kBarInset;
        if (vertical)
        {
            track = { p.right() - in - bw, p.y + in, bw, std::max(0.0f, p.h - 2.0f * in) };
            const scroll::Thumb t = scroll::thumb(track.h, d.scrollSize.h, d.padding.h, d.ret->scrollY);
            thumb = { track.x, track.y + t.pos, bw, t.size };
        }
        else
        {
            track = { p.x + in, p.bottom() - in - bw, std::max(0.0f, p.w - 2.0f * in), bw };
            const scroll::Thumb t = scroll::thumb(track.w, d.scrollSize.w, d.padding.w, d.ret->scrollX);
            thumb = { track.x + t.pos, track.y, t.size, bw };
        }
        return track.w > 0.0f && track.h > 0.0f;
    }

    // The scroll container from `from` up whose scrollbar track (grown to 10 px across) holds (x, y).
    uint32_t View::Impl::scrollbarAt(uint32_t from, float x, float y, bool& vertical) const
    {
        for (uint32_t n = from; n != kNone; n = nodes[n].parent)
        {
            for (int axis = 0; axis < 2; ++axis)
            {
                Rect track, thumb;
                if (!scrollbarGeometry(n, axis == 0, track, thumb))
                    continue;
                const float grow = (10.0f - scroll::kBarW) * 0.5f;
                const Rect hitR = axis == 0 ? Rect{ track.x - grow, track.y, track.w + 2.0f * grow, track.h }
                                            : Rect{ track.x, track.y - grow, track.w, track.h + 2.0f * grow };
                if (hitR.contains({ x, y }))
                {
                    vertical = axis == 0;
                    return n;
                }
            }
        }
        return kNone;
    }

    void View::Impl::dragBar(float x, float y)
    {
        const uint32_t n = nodeByIdent(barIdent);
        if (n == kNone)
            return;
        Rect track, thumb;
        if (!scrollbarGeometry(n, barVertical, track, thumb))
            return;
        Node& d = nodes[n];
        const Point m = maxScroll(d);
        if (barVertical)
        {
            const float room = track.h - thumb.h;
            const float pos = y - track.y - barGrab;
            if (!std::isfinite(pos))
                return;
            d.ret->scrollY = room > 0.0f ? std::clamp(pos / room, 0.0f, 1.0f) * m.y : 0.0f;
        }
        else
        {
            const float room = track.w - thumb.w;
            const float pos = x - track.x - barGrab;
            if (!std::isfinite(pos))
                return;
            d.ret->scrollX = room > 0.0f ? std::clamp(pos / room, 0.0f, 1.0f) * m.x : 0.0f;
        }
        afterScroll(n);
    }

    // ---- hover and focus ------------------------------------------------------------------------------------------

    void View::Impl::setHover(uint32_t target, const PointerEvent* e)
    {
        const uint64_t ident = target == kNone ? 0 : nodes[target].ident;
        if (ident == hoverIdent)
            return;
        // the old chain, deepest first (member scratch: no allocation once warm)
        std::vector<uint32_t>& oldChain = chainOld;
        std::vector<uint32_t>& newChain = chainNew;
        oldChain.clear();
        newChain.clear();
        for (uint32_t k = nodeByIdent(hoverIdent); k != kNone; k = nodes[k].parent)
            oldChain.push_back(k);
        for (uint32_t k = target; k != kNone; k = nodes[k].parent)
            newChain.push_back(k);
        hoverIdent = ident;
        for (uint32_t k : oldChain)                  // FIX-UI-B (#14): restyle the two chains only
            styleQueue.push_back(k);
        for (uint32_t k : newChain)
            styleQueue.push_back(k);
        paintDirty = true;
        {
            // the tooltip: the nearest element with one, from the hovered one up
            uint64_t tip = 0;
            for (uint32_t k = target; k != kNone && tip == 0; k = nodes[k].parent)
                if (!nodes[k].el->tooltip.empty())
                    tip = nodes[k].ident;
            if (tip != tipIdent)
            {
                if (tipShown)
                {
                    tipShown = false;
                    dirtyBuild = true;
                }
                tipIdent = tip;
                tipElapsed = 0.0;
                tipSuppressed = false;
            }
        }
        MouseEvent m;
        if (e != nullptr)
            m = mouseEvent(*e);
        else
            m.view = pointer;
        const auto in = [](const std::vector<uint32_t>& v, uint32_t n)
        { return std::find(v.begin(), v.end(), n) != v.end(); };
        for (uint32_t n : oldChain)
            if (!in(newChain, n) && hasSlot(nodes[n], Slot::mouseLeave))
            {
                MouseEvent one = m;
                one.bounds = screenBorder(n);
                one.disabled = nodes[n].disabled;
                setLocal(one, one.bounds);
                nodes[n].el->handlers->mouse[static_cast<int>(Slot::mouseLeave) - static_cast<int>(Slot::doubleClick)](one);
                handlerRan = true;
            }
        for (size_t i = newChain.size(); i > 0; --i)
        {
            const uint32_t n = newChain[i - 1];
            if (!in(oldChain, n) && hasSlot(nodes[n], Slot::mouseEnter))
            {
                MouseEvent one = m;
                one.bounds = screenBorder(n);
                one.disabled = nodes[n].disabled;
                setLocal(one, one.bounds);
                nodes[n].el->handlers->mouse[static_cast<int>(Slot::mouseEnter) - static_cast<int>(Slot::doubleClick)](one);
                handlerRan = true;
            }
        }
    }

    void View::Impl::setFocus(uint32_t n, bool keyboard)
    {
        const uint64_t ident = n == kNone ? 0 : nodes[n].ident;
        if (ident == focusIdent)
        {
            if (ident != 0 && keyboard != focusVisible)
            {
                focusVisible = keyboard;
                styleQueue.push_back(n);
                paintDirty = true;
            }
            return;
        }
        const uint32_t old = nodeByIdent(focusIdent);
        focusIdent = ident;
        focusVisible = ident != 0 && keyboard;
        if (old != kNone)
            styleQueue.push_back(old);
        if (n != kNone)
            styleQueue.push_back(n);
        paintDirty = true;
        // FIX-UI-D (#5): a focus()/blur() a blur or focus handler gives waits until this change has fired both events,
        // then runs (in order, through runCommands' bounded rounds), so the events never cross
        ++focusDepth;
        struct Depth
        {
            int& d;
            ~Depth() { --d; }
        } depth{ focusDepth };
        if (old != kNone && hasSlot(nodes[old], Slot::blur))
        {
            FocusEvent f;
            f.keyboard = keyboard;
            f.bounds = screenBorder(old);
            nodes[old].el->handlers->blur(f);
            handlerRan = true;
        }
        if (n != kNone && hasSlot(nodes[n], Slot::focus))
        {
            FocusEvent f;
            f.keyboard = keyboard;
            f.bounds = screenBorder(n);
            nodes[n].el->handlers->focus(f);
            handlerRan = true;
        }
        if (focusDepth == 1 && !commands.empty() && !runningCommands && !inBuild)
            runCommands();                           // (inside runCommands, its own loop takes them)
    }

    // FIX-UI-C: document order, with each overlay's elements right after its anchor's subtree (HTML's popover
    // order); overlays without an anchor in the tree (a modal, a placed rectangle) after everything, in layer order.
    void View::Impl::tabOrder(std::vector<uint32_t>& out) const
    {
        out.clear();
        if (overlays.empty())
        {
            for (uint32_t i = 0; i < nodes.size(); ++i)
                out.push_back(i);
            return;
        }
        // after[n]: the overlays to insert once node n (the last node of an anchor's subtree) is out
        std::vector<std::pair<uint32_t, uint32_t>> after;   // (node, overlay)
        for (size_t k = 0; k < overlays.size(); ++k)
        {
            const uint32_t an = overlayAnchor(k);
            if (an != kNone && nodes[an].layer != k + 1 && overlays[k].node < nodes.size())
                after.push_back({ nodes[an].end - 1u, static_cast<uint32_t>(k) });
        }
        std::sort(after.begin(), after.end());
        std::vector<uint8_t> done(overlays.size(), 0);
        const auto emit = [&](auto& self_, uint32_t first, uint32_t end, int depth) -> void
        {
            for (uint32_t i = first; i < end; ++i)
            {
                out.push_back(i);
                if (depth > 64)
                    continue;
                auto it = std::lower_bound(after.begin(), after.end(), std::make_pair(i, 0u));
                for (; it != after.end() && it->first == i; ++it)
                    if (done[it->second] == 0)
                    {
                        done[it->second] = 1;
                        const uint32_t oroot = overlays[it->second].node;
                        self_(self_, oroot, nodes[oroot].end, depth + 1);
                    }
            }
        };
        emit(emit, 0, mainCount, 0);
        for (size_t k = 0; k < overlays.size(); ++k)
            if (done[k] == 0 && overlays[k].node < nodes.size())
            {
                done[k] = 1;
                emit(emit, overlays[k].node, nodes[overlays[k].node].end, 0);
            }
    }

    bool View::Impl::moveFocus(bool backwards)
    {
        std::vector<uint32_t>& stops = focusStops;
        stops.clear();
        const int trap = topOverlay([](const OverlayOptions& o) { return o.trapFocus; });
        tabOrder(tabScratch);
        for (uint32_t i : tabScratch)
        {
            const Node& d = nodes[i];
            if (trap >= 0 && !pressInside(i, static_cast<size_t>(trap) + 1u))
                continue;                            // a focus trap: its overlay's elements (and those above it) only
            if (d.el->focusable && !d.disabled && d.el->tabIndex >= 0 && d.visible())
                stops.push_back(i);
        }
        if (stops.empty())
            return false;
        std::stable_sort(stops.begin(), stops.end(), [&](uint32_t a, uint32_t b)
        {
            const int ta = nodes[a].el->tabIndex, tb = nodes[b].el->tabIndex;
            const int ka = ta > 0 ? ta : 0x7FFFFFFF, kb = tb > 0 ? tb : 0x7FFFFFFF;
            return ka < kb;
        });
        const uint32_t cur = nodeByIdent(focusIdent);
        const auto it = std::find(stops.begin(), stops.end(), cur);
        size_t next;
        if (it == stops.end())
            next = backwards ? stops.size() - 1 : 0;
        else
        {
            const size_t at = static_cast<size_t>(it - stops.begin());
            next = backwards ? (at + stops.size() - 1) % stops.size() : (at + 1) % stops.size();
        }
        const uint32_t to = stops[next];
        const uint64_t toIdent = nodes[to].ident;
        setFocus(to, true);
        if (nodeByIdent(toIdent) == to && focusIdent == toIdent)   // (still the tree: a handler cannot rebuild
                                                                 // here; FIX-UI-D: and a blur handler's focus() did
                                                                 // not move it on)
        {
            // scroll its ancestors so it shows
            Rect r = nodes[to].border;
            uint32_t top = kNone;
            for (uint32_t a = nodes[to].parent; a != kNone; a = nodes[a].parent)
            {
                Node& s = nodes[a];
                if (!s.clips())
                    continue;
                const Rect& p = s.padding;
                float sy = s.ret->scrollY, sx = s.ret->scrollX;
                if (r.y < p.y + sy)
                    sy = r.y - p.y;
                else if (r.bottom() > p.y + sy + p.h)
                    sy = r.bottom() - p.y - p.h;
                if (r.x < p.x + sx)
                    sx = r.x - p.x;
                else if (r.right() > p.x + sx + p.w)
                    sx = r.right() - p.x - p.w;
                s.ret->scrollX = sx;
                s.ret->scrollY = sy;
                clampScroll(s);
                r.x -= s.ret->scrollX;
                r.y -= s.ret->scrollY;
                top = a;
            }
            if (top != kNone)
                afterScroll(top);
        }
        return true;
    }

    // ---- scrolling ----------------------------------------------------------------------------------------------

    bool View::Impl::scrollBy(uint32_t from, float dx, float dy, bool smooth, bool wheel)
    {
        bool moved = false;
        uint32_t movedNode[2] = { kNone, kNone };
        for (int axis = 0; axis < 2; ++axis)
        {
            const float delta = axis == 0 ? dy : dx;
            if (delta == 0.0f || !std::isfinite(delta))   // FIX-UI-B (#8)
                continue;
            for (uint32_t n = from; n != kNone; n = nodes[n].parent)
            {
                Node& d = nodes[n];
                if (!d.displayed || !(axis == 0 ? d.canScrollY() : d.canScrollX()))
                    continue;
                const Point m = maxScroll(d);
                float& off = axis == 0 ? d.ret->scrollY : d.ret->scrollX;
                const float limit = axis == 0 ? m.y : m.x;
                // a wheel delta: positive scrolls back (toward 0), funkgui::scroll's rule
                float px = delta;
                if (wheel)
                {
                    const float row = d.computed.usedLineHeight(fontMetrics(d.computed.textStyle()).lineHeight);
                    px = -scroll::wheelPx(delta, smooth, row);
                }
                if (!std::isfinite(px) || !std::isfinite(limit))
                    break;
                if ((px > 0.0f && off < limit) || (px < 0.0f && off > 0.0f))
                {
                    off = std::clamp(off + px, 0.0f, limit);
                    moved = true;
                    movedNode[axis] = n;
                    break;
                }
            }
        }
        if (moved)
        {
            // FIX-UI-B (#14): shifts of the scrolled subtree only (no text wrapped again, no order sorted again)
            for (uint32_t m : movedNode)
                if (m != kNone)
                    afterScroll(m);
        }
        return moved;
    }

    // FIX-UI-C (REVIEW-C #12): whole notches for a stepping control.
    void View::Impl::wheelNotches(uint32_t target, MouseWheelEvent& we)
    {
        const uint64_t ident = target == kNone ? 0 : nodes[target].ident;
        float* acc[2] = { &wheelAccY, &wheelAccX };
        const float d[2] = { we.dy, we.dx };
        int* out[2] = { &we.notches, &we.notchesX };
        if (ident != wheelIdent)
        {
            wheelIdent = ident;
            wheelAccY = wheelAccX = 0.0f;
        }
        for (int a = 0; a < 2; ++a)
        {
            const float units = d[a] / scroll::kWheelNotch;
            if (d[a] == 0.0f || !std::isfinite(units))
                continue;
            if (!we.smooth)
            {
                *acc[a] = 0.0f;
                const float r = std::round(units);
                *out[a] = r == 0.0f ? (units > 0.0f ? 1 : -1) : static_cast<int>(std::clamp(r, -1000.0f, 1000.0f));
                continue;
            }
            if ((*acc[a] > 0.0f && units < 0.0f) || (*acc[a] < 0.0f && units > 0.0f))
                *acc[a] = 0.0f;                      // it turned
            *acc[a] = std::clamp(*acc[a] + units, -1000.0f, 1000.0f);
            const float whole = std::trunc(*acc[a]);
            *out[a] = static_cast<int>(whole);
            *acc[a] -= whole;
        }
    }

    // ---- press bookkeeping --------------------------------------------------------------------------------------

    void View::Impl::endPress()
    {
        if (pressed)
            queueChain(nodeByIdent(activeIdent));
        pressed = false;
        dragging = false;
        dragTaken = false;
        activeIdent = 0;
        dragIdent = 0;
        barIdent = 0;
        paintDirty = true;
    }

    bool View::Impl::clickAt(uint32_t n, ClickEvent& e) { return bubble(n, e, Slot::click); }

    // ---- UI-COMPONENTS: tooltips and light dismiss -----------------------------------------------------------------

    void View::Impl::hideTip()
    {
        if (tipShown)
        {
            tipShown = false;
            dirtyBuild = true;
        }
        tipSuppressed = tipIdent != 0;
    }

    // FIX-UI-C (REVIEW-C #3): a press is inside overlay k (layer k) when it hit k, or an overlay whose chain of
    // anchors leads into k (a nested popover, whichever was called first in build()), or an overlay above k that has
    // no anchor element (an overlay placed by rectangle, typically opened from k). An overlay whose anchors lead to
    // the tree outside k is not inside k.
    bool View::Impl::pressInside(uint32_t target, size_t layer) const
    {
        if (target == kNone)
            return false;
        const size_t start = nodes[target].layer;
        size_t l = start;
        for (int guard = 0; l != 0 && guard < 64; ++guard)
        {
            if (l == layer)
                return true;
            const uint32_t an = overlayAnchor(l - 1);
            if (an == kNone)
                return start > layer;
            l = nodes[an].layer;
        }
        return false;
    }

    uint32_t View::Impl::overlayAnchor(size_t k) const
    {
        const OverlayRec& r = overlays[k];
        if (r.anchorIdent != 0)
            return nodeByIdent(r.anchorIdent);
        if (!r.opt.anchorId.empty())
            return nodeById(r.opt.anchorId);
        return kNone;
    }

    void View::Impl::dismissOutside(uint32_t target)
    {
        for (size_t k = overlays.size(); k > 0; --k)
        {
            const OverlayRec& o = overlays[k - 1];
            const bool inside = pressInside(target, k);
            if (o.opt.dismissOnOutsidePress && o.opt.onDismiss && !inside && !(target != kNone && inOverlayAnchor(o, target)))
            {
                const auto dismiss = o.opt.onDismiss;
                dismiss();
                handlerRan = true;
            }
            if (o.opt.trapFocus)
                break;                               // a modal: what lies below it was not pressed
        }
    }

    // ---- View: input --------------------------------------------------------------------------------------------

    void View::pointerMove(const PointerEvent& e)
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.pointer = { e.x, e.y };
        im.pointerInside = true;
        im.hoverStale = false;
        const uint32_t target = im.hitTest(e.x, e.y, false, nullptr, nullptr);
        im.setHover(target, &e);
        bool v = false;
        const uint32_t bar = target == kNone ? kNone : im.scrollbarAt(target, e.x, e.y, v);
        const uint64_t barId = bar == kNone ? 0 : im.nodes[bar].ident;
        if (barId != im.barHover || v != im.barHoverVertical)
        {
            im.barHover = barId;
            im.barHoverVertical = v;
            im.paintDirty = true;
        }
        if (target != kNone)
        {
            MouseEvent m = mouseEvent(e);
            im.bubble(target, m, Slot::mouseMove);
        }
        im.endDispatch();
    }

    void View::pointerExit()
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.pointerInside = false;
        im.setHover(kNone, nullptr);
        if (im.barHover != 0)
        {
            im.barHover = 0;
            im.paintDirty = true;
        }
        im.endDispatch();
    }

    void View::pointerDown(const PointerEvent& e)
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.keyboardLast = false;
        im.pointer = { e.x, e.y };
        im.pointerInside = true;
        if (im.pressed)
            im.endPress();
        const uint32_t target = im.hitTest(e.x, e.y, false, nullptr, nullptr);
        im.setHover(target, &e);
        im.hideTip();
        im.dismissOutside(target);
        bool vertical = false;
        const uint32_t bar = target == kNone ? kNone : im.scrollbarAt(target, e.x, e.y, vertical);
        if (bar != kNone && e.button == Button::left && !e.popup)
        {
            Rect track, thumb;
            im.scrollbarGeometry(bar, vertical, track, thumb);
            im.pressed = true;
            im.barIdent = im.nodes[bar].ident;
            im.barVertical = vertical;
            const float along = vertical ? e.y : e.x;
            const float tStart = vertical ? thumb.y : thumb.x, tSize = vertical ? thumb.h : thumb.w;
            if (along >= tStart && along < tStart + tSize)
                im.barGrab = along - tStart;
            else
            {
                im.barGrab = tSize * 0.5f;           // a press on the track: the thumb's centre jumps there
                im.dragBar(e.x, e.y);
            }
            im.paintDirty = true;
            im.endDispatch();
            return;
        }
        im.pressed = true;
        im.dragging = false;
        im.dragTaken = false;
        im.press = pointerFields(e);
        im.activeIdent = target == kNone ? 0 : im.nodes[target].ident;
        im.dragIdent = 0;
        for (uint32_t n = target; n != kNone; n = im.nodes[n].parent)
            if (hasSlot(im.nodes[n], Slot::dragStart) || hasSlot(im.nodes[n], Slot::drag)
                || hasSlot(im.nodes[n], Slot::dragEnd))
            {
                im.dragIdent = im.nodes[n].ident;
                break;
            }
        im.queueChain(target);
        im.paintDirty = true;

        uint32_t focusTo = kNone;
        for (uint32_t n = target; n != kNone; n = im.nodes[n].parent)
            if (im.nodes[n].el->focusable && !im.nodes[n].disabled)
            {
                focusTo = n;
                break;
            }
        im.setFocus(focusTo, false);

        if (target != kNone)
        {
            MouseEvent m = mouseEvent(e);
            im.bubble(target, m, Slot::mouseDown);
            if (e.popup)
            {
                MouseEvent c = mouseEvent(e);
                im.bubble(target, c, Slot::contextMenu);
            }
        }
        im.endDispatch();
    }

    void View::pointerDrag(const PointerEvent& e)
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.pointer = { e.x, e.y };
        if (im.barIdent != 0)
        {
            im.dragBar(e.x, e.y);
            im.endDispatch();
            return;
        }
        if (!im.pressed)
        {
            im.endDispatch();
            pointerMove(e);
            return;
        }
        im.setHover(im.hitTest(e.x, e.y, false, nullptr, nullptr), &e);
        const uint32_t pressedNode = im.nodeByIdent(im.activeIdent);
        if (pressedNode != kNone)
        {
            MouseEvent m = mouseEvent(e);
            im.bubble(pressedNode, m, Slot::mouseMove);
        }
        const uint32_t owner = im.nodeByIdent(im.dragIdent);
        if (owner != kNone)
        {
            DragEvent d;
            static_cast<PointerFields&>(d) = pointerFields(e);
            d.button = im.press.button;
            d.clicks = im.press.clicks;
            d.startView = im.press.view;
            d.delta = { e.x - im.press.view.x, e.y - im.press.view.y };
            const Rect b = im.screenBorder(owner);
            d.startLocal = { d.startView.x - b.x, d.startView.y - b.y };
            if (!im.dragging)
            {
                im.dragging = true;
                im.dragTaken = true;
                if (hasSlot(im.nodes[owner], Slot::dragStart))
                {
                    DragEvent s = d;
                    s.bounds = b;
                    s.local = { s.view.x - b.x, s.view.y - b.y };
                    im.nodes[owner].el->handlers->drag[0](s);
                    im.handlerRan = true;
                }
            }
            if (im.nodeByIdent(im.dragIdent) == owner)
            {
                DragEvent m = d;
                if (hasSlot(im.nodes[owner], Slot::drag))
                {
                    m.bounds = b;
                    m.local = { m.view.x - b.x, m.view.y - b.y };
                    im.nodes[owner].el->handlers->drag[1](m);
                    im.handlerRan = true;
                }
            }
        }
        im.endDispatch();
    }

    void View::pointerUp(const PointerEvent& e)
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.pointer = { e.x, e.y };
        if (im.barIdent != 0)
        {
            im.endPress();
            im.endDispatch();
            return;
        }
        if (!im.pressed)
        {
            im.endDispatch();
            return;
        }
        const uint32_t pressedNode = im.nodeByIdent(im.activeIdent);
        if (pressedNode != kNone)
        {
            MouseEvent m = mouseEvent(e);
            im.bubble(pressedNode, m, Slot::mouseUp);
        }
        const uint32_t owner = im.nodeByIdent(im.dragIdent);
        if (im.dragging && owner != kNone && hasSlot(im.nodes[owner], Slot::dragEnd))
        {
            DragEvent d;
            static_cast<PointerFields&>(d) = pointerFields(e);
            d.button = im.press.button;
            d.clicks = im.press.clicks;
            d.startView = im.press.view;
            d.delta = { e.x - im.press.view.x, e.y - im.press.view.y };
            d.bounds = im.screenBorder(owner);
            d.local = { e.x - d.bounds.x, e.y - d.bounds.y };
            d.startLocal = { d.startView.x - d.bounds.x, d.startView.y - d.bounds.y };
            im.nodes[owner].el->handlers->drag[2](d);
            im.handlerRan = true;
        }
        const bool taken = im.dragTaken;
        if (pressedNode != kNone && !taken && e.button == Button::left && !e.popup)
        {
            const uint32_t under = im.hitTest(e.x, e.y, false, nullptr, nullptr);
            if (under != kNone && im.chainHas(im.nodes[under].ident, pressedNode))
            {
                ClickEvent c;
                static_cast<PointerFields&>(c) = pointerFields(e);
                im.clickAt(pressedNode, c);
            }
        }
        im.endPress();
        im.setHover(im.hitTest(e.x, e.y, false, nullptr, nullptr), &e);
        im.endDispatch();
    }

    void View::doubleClick(const PointerEvent& e)
    {
        auto& im = *impl_;
        im.beginDispatch();
        const uint32_t target = im.hitTest(e.x, e.y, false, nullptr, nullptr);
        if (target != kNone)
        {
            MouseEvent m = mouseEvent(e);
            im.bubble(target, m, Slot::doubleClick);
        }
        im.endDispatch();
    }

    bool View::wheel(const WheelEvent& e)
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.hideTip();
        const uint32_t target = im.hitTest(e.x, e.y, false, nullptr, nullptr);
        bool consumed = false;
        if (target != kNone)
        {
            MouseWheelEvent w;
            w.view = { e.x, e.y };
            w.dx = std::isfinite(e.dx) ? e.dx : 0.0f;   // FIX-UI-B (#8)
            w.dy = std::isfinite(e.dy) ? e.dy : 0.0f;
            w.smooth = e.smooth;
            w.mods = e.mods;
            im.wheelNotches(target, w);
            im.bubble(target, w, Slot::wheel);
            consumed = w.propagationStopped() || w.defaultPrevented();
            if (!w.defaultPrevented())
            {
                float dx = w.dx, dy = w.dy;
                if (e.mods.shift && dx == 0.0f)
                {
                    dx = dy;
                    dy = 0.0f;
                }
                consumed = im.scrollBy(target, dx, dy, e.smooth, true) || consumed;
            }
        }
        im.endDispatch();
        return consumed;
    }

    bool View::key(const KeyEvent& e)
    {
        auto& im = *impl_;
        if (im.nodes.empty())
            return false;
        im.beginDispatch();
        im.keyboardLast = true;
        im.hideTip();
        const uint32_t focused = im.nodeByIdent(im.focusIdent);
        const uint32_t from = focused != kNone ? focused : 0;
        KeyboardEvent k;
        k.key = e.key;
        k.ch = e.ch;
        k.mods = e.mods;
        k.repeat = e.repeat;
        im.bubble(from, k, Slot::keyDown);
        bool consumed = k.propagationStopped() || k.defaultPrevented();
        if (!k.defaultPrevented())
        {
            const bool chord = e.mods.cmd || e.mods.ctrl;
            const detail::ElementData* fd = focused != kNone ? im.nodes[focused].el : nullptr;
            const int esc = e.key == Key::escape
                ? im.topOverlay([](const OverlayOptions& o) { return o.dismissOnEscape && static_cast<bool>(o.onDismiss); })
                : -1;
            if (esc >= 0)
            {
                const auto dismiss = im.overlays[static_cast<size_t>(esc)].opt.onDismiss;   // a copy: it may rebuild
                dismiss();
                im.handlerRan = true;
                consumed = true;
            }
            else if (e.key == Key::tab && !chord && !e.mods.alt)
                consumed = im.moveFocus(e.mods.shift) || consumed;
            else if (fd != nullptr && (e.key == Key::enter || (e.key == Key::space && !fd->textInput)) && !chord
                     && !im.nodes[focused].disabled && fd->hasHandlers && fd->handlers && fd->handlers->has(Element::Slot::click))
            {
                ClickEvent c;
                c.keyboard = true;
                const Rect b = im.screenBorder(focused);
                c.view = { b.centreX(), b.centreY() };
                im.clickAt(focused, c);
                consumed = true;
            }
            else if ((e.key == Key::character && !chord && e.ch != 0) || (e.key == Key::space && !chord))
            {
                TextInputEvent t;
                t.ch = e.key == Key::space ? U' ' : e.ch;
                if (im.bubble(from, t, Slot::textInput))
                    consumed = true;
            }
        }
        im.endDispatch();
        return consumed;
    }

    void View::keyUp(const KeyEvent& e)
    {
        auto& im = *impl_;
        if (im.nodes.empty())
            return;
        im.beginDispatch();
        const uint32_t focused = im.nodeByIdent(im.focusIdent);
        KeyboardEvent k;
        k.key = e.key;
        k.ch = e.ch;
        k.mods = e.mods;
        k.repeat = e.repeat;
        im.bubble(focused != kNone ? focused : 0, k, Slot::keyUp);
        im.endDispatch();
    }

    bool View::wantsTextInput() const
    {
        const auto& im = *impl_;
        const uint32_t f = im.nodeByIdent(im.focusIdent);
        return f != kNone && im.nodes[f].el->textInput && !im.nodes[f].disabled;
    }

    Rect View::textInputRect() const
    {
        const auto& im = *impl_;
        const uint32_t f = im.nodeByIdent(im.focusIdent);
        if (f == kNone || !im.nodes[f].el->textInput)
            return {};
        const Rect b = im.screenBorder(f);
        if (!im.nodes[f].el->hasCaret)
            return b;
        const Rect& c = im.nodes[f].el->caret;
        return { b.x + c.x, b.y + c.y, c.w, c.h };
    }

    void View::textComposition(const TextComposition& t)
    {
        auto& im = *impl_;
        im.beginDispatch();                          // (FIX-UI-D: a pending rebuild first, then the focused element)
        const uint32_t f = im.nodeByIdent(im.focusIdent);
        if (f == kNone)
        {
            im.endDispatch();
            return;
        }
        CompositionEvent c;
        c.text = t.text;
        c.cursor = t.cursor;
        c.selection = t.selection;
        im.bubble(f, c, Slot::composition);
        im.endDispatch();
    }

    Cursor View::cursor() const
    {
        const auto& im = *impl_;
        if (im.barIdent != 0 || im.barHover != 0)
            return Cursor::normal;
        uint32_t n = kNone;
        if (im.pressed)
            n = im.nodeByIdent(im.activeIdent);
        if (n == kNone)
            n = im.nodeByIdent(im.hoverIdent);
        return n == kNone ? Cursor::normal : im.nodes[n].computed.visual.cursor;
    }

    void View::closeGestures()
    {
        auto& im = *impl_;
        if (!im.pressed)
            return;
        im.beginDispatch();
        const uint32_t owner = im.nodeByIdent(im.dragIdent);
        if (im.dragging && owner != kNone && hasSlot(im.nodes[owner], Slot::dragEnd))
        {
            DragEvent d;
            static_cast<PointerFields&>(d) = im.press;
            d.view = im.pointer;
            d.startView = im.press.view;
            d.delta = { im.pointer.x - im.press.view.x, im.pointer.y - im.press.view.y };
            d.bounds = im.screenBorder(owner);
            d.local = { d.view.x - d.bounds.x, d.view.y - d.bounds.y };
            d.startLocal = { d.startView.x - d.bounds.x, d.startView.y - d.bounds.y };
            im.nodes[owner].el->handlers->drag[2](d);
            im.handlerRan = true;
        }
        im.endPress();
        im.endDispatch();
    }

    // ---- files --------------------------------------------------------------------------------------------------

    bool View::filesInterest(const std::vector<std::string>&) const
    {
        for (const Node& n : impl_->nodes)
            if (n.displayed && hasSlot(n, Slot::filesDropped))
                return true;
        return false;
    }

    void View::filesDragEnter(const std::vector<std::string>&, float x, float y)
    {
        impl_->filesAt = { x, y };
        impl_->filesOver = true;
    }

    void View::filesDragMove(float x, float y) { impl_->filesAt = { x, y }; }
    void View::filesDragExit() { impl_->filesOver = false; }

    void View::filesDropped(const std::vector<std::string>& paths)
    {
        auto& im = *impl_;
        im.beginDispatch();
        im.filesOver = false;
        const uint32_t target = im.hitTest(im.filesAt.x, im.filesAt.y, false, nullptr, nullptr);
        DropEvent d;
        d.view = im.filesAt;
        d.paths = paths;
        im.bubble(target != kNone ? target : 0, d, Slot::filesDropped);
        im.endDispatch();
    }

    // ---- accessibility actions ------------------------------------------------------------------------------------

    void View::a11yAction(uint32_t id, A11yAction action, double value)
    {
        auto& im = *impl_;
        im.beginDispatch();                          // (FIX-UI-D: a pending rebuild first, then the element's id)
        uint32_t n = kNone;
        for (uint32_t i = 0; i < im.nodes.size() && n == kNone; ++i)
        {
            const uint64_t ident = im.nodes[i].ident;
            uint32_t v = static_cast<uint32_t>(ident ^ (ident >> 32)) & 0x7FFFFFFFu;
            if (v == 0)
                v = 1;
            if (v == id)
                n = i;
        }
        if (n == kNone)
        {
            im.endDispatch();
            return;
        }
        const detail::ElementData& d = *im.nodes[n].el;
        if (action == A11yAction::press || action == A11yAction::toggle)
        {
            if (!im.nodes[n].disabled)
            {
                ClickEvent c;
                c.keyboard = true;
                const Rect b = im.screenBorder(n);
                c.view = { b.centreX(), b.centreY() };
                im.clickAt(n, c);
            }
        }
        else if (action == A11yAction::focus)
        {
            if (d.focusable && !im.nodes[n].disabled)
                im.setFocus(n, true);
        }
        else if (d.hasHandlers && d.handlers && d.handlers->a11y && !im.nodes[n].disabled)
        {
            d.handlers->a11y(action, value);
            im.handlerRan = true;
        }
        else if (action == A11yAction::showMenu && !im.nodes[n].disabled && d.hasHandlers && d.handlers
                 && d.handlers->has(Element::Slot::click))
        {
            // FIX-UI-C: showMenu on an element without onA11yAction clicks it (a select opens its menu at its box)
            ClickEvent c;
            c.keyboard = true;
            const Rect b = im.screenBorder(n);
            c.view = { b.centreX(), b.centreY() };
            im.clickAt(n, c);
        }
        im.endDispatch();
    }
}
