// ui::View, UI-COMPONENTS: time, transitions, tweens and springs, animate()d elements, tooltips' timing, scroll events,
// the overlay layer's placement and focus trap (include/funkgui/ui/View.h "Overlays", ui/Transition.h).

#include "ViewImpl.h"

#include <funkgui/core/Ease.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace funkgui::ui
{
    namespace
    {
        const PropSet& transitionable()
        {
            static const PropSet all = []
            {
                PropSet r;
                for (int i = 0; i < kPropCount; ++i)
                    if (Style::transitions(static_cast<Prop>(i)))
                        r.add(static_cast<Prop>(i));
                return r;
            }();
            return all;
        }

        PropSet interpolable(const PropSet& m)
        {
            const PropSet& t = transitionable();
            PropSet r;
            r.bits[0] = m.bits[0] & t.bits[0];
            r.bits[1] = m.bits[1] & t.bits[1];
            return r;
        }

        // Whether a and b differ in any property of `props`.
        bool differ(const Style& a, const Style& b, const PropSet& props)
        {
            for (int w = 0; w < 2; ++w)
                for (uint64_t bits = props.bits[w]; bits != 0; bits &= bits - 1)
                    if (!a.equals(static_cast<Prop>(w * 64 + std::countr_zero(bits)), b))
                        return true;
            return false;
        }

        float progressOf(const TransitionRec& t) noexcept
        {
            if (t.elapsed >= static_cast<double>(t.delay) + static_cast<double>(t.seconds))
                return 1.0f;
            if (t.elapsed <= static_cast<double>(t.delay) || !(t.seconds > 0.0f))
                return 0.0f;
            return static_cast<float>((t.elapsed - static_cast<double>(t.delay)) / static_cast<double>(t.seconds));
        }
    }

    // ---- transitions --------------------------------------------------------------------------------------------

    Style View::Impl::transitionOf(Node& n, const Style& s, const PropSet& ownMask, bool afterBuild)
    {
        Retained& R = *n.ret;
        const float scale = ease::timeScale();
        if (afterBuild && n.fresh && n.el->hasEnter && n.el->enter)
        {
            if (!R.trans)
                R.trans = std::make_unique<TransitionRec>();
            TransitionRec& T = *R.trans;
            const detail::EnterSpec& en = *n.el->enter;
            Style from = s;
            from.refine(en.from);
            T.from = from;
            T.props = interpolable(ownMask | en.from.setMask);
            T.elapsed = 0.0;
            T.seconds = en.seconds * scale;
            T.delay = 0.0f;
            T.easing = en.easing;
            T.running = T.seconds > 0.0f;
            T.to = s;
            T.ownMask = ownMask;
        }
        else if (!R.trans)
        {
            if (!s.motion.active())
                return s;
            R.trans = std::make_unique<TransitionRec>();
            R.trans->to = s;
            R.trans->shown = s;
            R.trans->ownMask = ownMask;
            return s;                                // a first style: nothing to transition from
        }
        else
        {
            TransitionRec& T = *R.trans;
            const PropSet watch = interpolable(ownMask | T.ownMask);
            if (differ(s, T.to, watch))
            {
                const float secs = s.motion.seconds * scale, del = s.motion.delay * scale;
                if (secs > 0.0f || del > 0.0f)
                {
                    T.from = T.running ? T.shown : T.to;   // from what shows now
                    T.props = watch;
                    T.elapsed = 0.0;
                    T.seconds = secs > 0.0f ? secs : 0.0f;
                    T.delay = del > 0.0f ? del : 0.0f;
                    T.easing = s.motion.easing;
                    T.running = true;
                }
                else
                    T.running = false;
                T.to = s;                            // (equal in every watched property otherwise: kept)
            }
            T.ownMask = ownMask;
            if (!T.running && !s.motion.active())
            {
                R.trans.reset();
                return s;
            }
        }
        TransitionRec& T = *R.trans;
        if (!T.running)
            return s;                                // (shown is read only while running)
        T.shown = transitionLerp(T.from, s, easeValue(T.easing, progressOf(T)), T.props);
        transitioning = true;
        return T.shown;
    }

    // ---- the clock --------------------------------------------------------------------------------------------------

    void View::Impl::advance(float dt)
    {
        const double step = dt > 0.0f ? static_cast<double>(dt) : 0.0;
        time += step;

        if (transitioning)
        {
            // FIX-UI-B (#14): the nodes that transition are restyled, nothing else; the restyle sets transitioning
            // again while one still runs
            transitioning = false;
            bool sleeping = false, moving = false;
            for (uint32_t i = 0; i < nodes.size(); ++i)
            {
                Node& n = nodes[i];
                if (n.ret != nullptr && n.ret->trans && n.ret->trans->running)
                {
                    TransitionRec& T = *n.ret->trans;
                    T.elapsed += step;
                    if (T.elapsed >= static_cast<double>(T.delay) + static_cast<double>(T.seconds))
                        T.running = false;              // the restyle below shows the end value exactly
                    else if (T.elapsed <= static_cast<double>(T.delay))
                    {
                        sleeping = true;                // REVIEW-C #14: a delay sleeps (no restyle, no repaint)
                        continue;
                    }
                    styleQueue.push_back(i);
                    moving = true;
                }
            }
            transitioning = sleeping;                // the restyle sets it again for those that move on
            if (moving)
                paintDirty = true;
        }

        if (tweening)
        {
            tweening = false;
            for (auto& [key, t] : tweens)
            {
                (void)key;
                if (!t.running)
                    continue;
                if (t.spring)
                {
                    const int steps = std::max(1, static_cast<int>(std::ceil(step * 240.0)));
                    const float sub = static_cast<float>(step) / static_cast<float>(steps);
                    for (int i = 0; i < steps; ++i)
                    {
                        const float a = t.k * (t.to - t.value) - t.c * t.vel;
                        t.vel += a * sub;
                        t.value += t.vel * sub;
                    }
                    if (std::fabs(t.to - t.value) < 1e-3f && std::fabs(t.vel) < 1e-3f)
                    {
                        t.value = t.to;
                        t.vel = 0.0f;
                        t.running = false;
                    }
                }
                else
                {
                    t.elapsed += step;
                    if (t.elapsed >= static_cast<double>(t.seconds))
                    {
                        t.value = t.to;
                        t.running = false;
                    }
                    else
                    {
                        const float p = static_cast<float>(t.elapsed / static_cast<double>(t.seconds));
                        t.value = t.from + (t.to - t.from) * easeValue(t.easing, p);
                    }
                }
                tweening = tweening || t.running;
            }
            dirtyBuild = true;                       // build() reads the values
            paintDirty = true;
        }

        animFull = false;
        for (uint32_t i : animNodes)
        {
            Node& n = nodes[i];
            if (!n.visible())
                continue;
            if (!(n.el->animPeriod > 0.0f))
            {
                animFull = true;
                paintDirty = true;
                continue;
            }
            const int64_t k = static_cast<int64_t>(std::floor((time - n.el->animOrigin)
                                                              / static_cast<double>(n.el->animPeriod)));
            if (k != n.ret->animStep)
            {
                n.ret->animStep = k;
                paintDirty = true;
            }
        }

        if (tipIdent != 0 && !tipShown && !tipSuppressed)
        {
            tipElapsed += step;
            mergeTokens();
            if (tipElapsed >= static_cast<double>(merged.number("tooltipDelay", 0.5f)))
                if (const uint32_t k = nodeByIdent(tipIdent); k != kNone)
                {
                    tipText = nodes[k].el->tooltip;
                    tipShown = true;
                    dirtyBuild = true;
                }
        }
    }

    // ---- scroll events ------------------------------------------------------------------------------------------

    void View::Impl::checkScroll()
    {
        for (size_t sw = 0; sw < scrollWatch.size(); ++sw)   // by index (REVIEW-C #1); handlers cannot rebuild here
        {
            const uint32_t i = scrollWatch[sw];
            if (i >= nodes.size())
                continue;
            Node& n = nodes[i];
            Retained& r = *n.ret;
            if (r.scrollX == r.reportedX && r.scrollY == r.reportedY)
                continue;
            r.reportedX = r.scrollX;
            r.reportedY = r.scrollY;
            if (!n.el->hasHandlers || !n.el->handlers || !n.el->handlers->scroll)
                continue;
            ScrollEvent e;
            e.offset = { r.scrollX, r.scrollY };
            e.bounds = screenBorder(i);
            e.disabled = n.el->disabled;
            n.el->handlers->scroll(e);
            handlerRan = true;
        }
    }

    // ---- overlays ----------------------------------------------------------------------------------------------

    int View::Impl::topOverlay(bool (*pred)(const OverlayOptions&)) const
    {
        for (size_t k = overlays.size(); k > 0; --k)
            if (pred(overlays[k - 1].opt))
                return static_cast<int>(k - 1);
        return -1;
    }

    bool View::Impl::inOverlayAnchor(const OverlayRec& r, uint32_t n) const
    {
        uint32_t a = kNone;
        if (r.anchorIdent != 0)
            a = nodeByIdent(r.anchorIdent);
        else if (!r.opt.anchorId.empty())
            a = nodeById(r.opt.anchorId);
        if (a == kNone)
            return false;
        for (uint32_t k = n; k != kNone; k = nodes[k].parent)
            if (k == a)
                return true;
        return false;
    }

    Point View::Impl::placeOverlay(const OverlayRec& r, const Rect& laid) const
    {
        const OverlayOptions& o = r.opt;
        if (o.placement == Placement::none)
            return {};
        Rect a = o.anchor;
        uint32_t an = kNone;
        if (r.anchorIdent != 0)
            an = nodeByIdent(r.anchorIdent);
        else if (!o.anchorId.empty())
            an = nodeById(o.anchorId);
        if (an != kNone && an < mainCount)
            a = screenBorder(an);
        const float W = static_cast<float>(w), H = static_cast<float>(h), ow = laid.w, oh = laid.h, g = o.gap;
        const auto along = [&](float start, float len, float size)
        {
            switch (o.align)
            {
                case PlaceAlign::start:  return start;
                case PlaceAlign::centre: return start + (len - size) * 0.5f;
                case PlaceAlign::end:    return start + len - size;
            }
            return start;
        };
        float x = a.x, y = a.y;
        switch (o.placement)
        {
            case Placement::below:
            case Placement::above:
            {
                const float below = a.bottom() + g, above = a.y - g - oh;
                const bool wantBelow = o.placement == Placement::below;
                if (wantBelow)
                    y = (below + oh > H && above >= 0.0f) ? above : below;
                else
                    y = (above < 0.0f && below + oh <= H) ? below : above;
                x = along(a.x, a.w, ow);
                break;
            }
            case Placement::right:
            case Placement::left:
            {
                const float right = a.right() + g, left = a.x - g - ow;
                if (o.placement == Placement::right)
                    x = (right + ow > W && left >= 0.0f) ? left : right;
                else
                    x = (left < 0.0f && right + ow <= W) ? right : left;
                y = along(a.y, a.h, oh);
                break;
            }
            case Placement::none:
                break;
        }
        x = std::max(0.0f, std::min(x, W - ow));
        y = std::max(0.0f, std::min(y, H - oh));
        if (opt.layoutGrid > 0.0f)
        {
            x = std::round(x * opt.layoutGrid) / opt.layoutGrid;
            y = std::round(y * opt.layoutGrid) / opt.layoutGrid;
        }
        return { x - laid.x, y - laid.y };
    }

    void View::Impl::trapFocus()
    {
        // overlays that trap the focus and just opened: remember the focus, move it in
        for (size_t k = 0; k < overlays.size(); ++k)
        {
            if (!overlays[k].opt.trapFocus || overlays[k].node >= nodes.size())
                continue;
            const uint32_t r = overlays[k].node;
            const uint64_t ident = nodes[r].ident;
            if (trapSaved.count(ident) != 0)
                continue;
            trapSaved[ident] = focusIdent;
            const uint32_t f = nodeByIdent(focusIdent);
            if (f != kNone && nodes[f].layer == k + 1)
                continue;
            uint32_t first = r;
            for (uint32_t i = r; i < nodes.size() && nodes[i].layer == k + 1; ++i)
            {
                const Node& d = nodes[i];
                if (d.el->focusable && !d.el->disabled && d.el->tabIndex >= 0 && d.visible())
                {
                    first = i;
                    break;
                }
            }
            setFocus(first, keyboardLast);
        }
        // overlays that closed: the focus goes back where it was, when it was lost and that element is still here
        for (auto it = trapSaved.begin(); it != trapSaved.end();)
        {
            bool open = false;
            for (const OverlayRec& o : overlays)
                open = open || (o.opt.trapFocus && o.node < nodes.size() && nodes[o.node].ident == it->first);
            if (open)
            {
                ++it;
                continue;
            }
            const uint32_t back = nodeByIdent(it->second);
            if (back != kNone && nodeByIdent(focusIdent) == kNone)
                setFocus(back, keyboardLast);
            it = trapSaved.erase(it);
        }
    }

    // ---- View --------------------------------------------------------------------------------------------------

    void View::overlay(Element e, OverlayOptions o)
    {
        auto& im = *impl_;
        if (!im.inBuild)
            return;
        OverlayRec r;
        r.el = std::move(e);
        r.opt = std::move(o);
        im.pendingOverlays.push_back(std::move(r));
    }

    float View::tween(std::string_view key, float target, float seconds, Easing easing)
    {
        auto& im = *impl_;
        auto [it, made] = im.tweens.try_emplace(detail::nameHash(key));
        TweenRec& t = it->second;
        t.used = im.generation;
        if (!std::isfinite(target))
            return t.value;                          // FIX-UI-B (REVIEW-C #9): a non-finite target is dropped
        if (made)
        {
            t.value = t.to = target;
            return t.value;
        }
        if (t.spring || target != t.to)
        {
            const float secs = std::isfinite(seconds) ? seconds * ease::timeScale() : 0.0f;
            t.spring = false;
            t.from = t.value;
            t.to = target;
            t.elapsed = 0.0;
            t.seconds = secs;
            t.easing = easing;
            t.vel = 0.0f;
            t.running = secs > 0.0f && t.from != t.to;
            if (!t.running)
                t.value = target;
            im.tweening = im.tweening || t.running;
        }
        return t.value;
    }

    float View::spring(std::string_view key, float target, float stiffness, float damping)
    {
        auto& im = *impl_;
        auto [it, made] = im.tweens.try_emplace(detail::nameHash(key));
        TweenRec& t = it->second;
        t.used = im.generation;
        t.k = stiffness > 0.0f && std::isfinite(stiffness) ? stiffness : 170.0f;
        t.c = damping >= 0.0f && std::isfinite(damping) ? damping : 26.0f;
        if (!std::isfinite(target))
            return t.value;                          // FIX-UI-B (REVIEW-C #9): a non-finite target is dropped
        if (made)
        {
            t.value = t.to = target;
            t.spring = true;
            return t.value;
        }
        if (!t.spring || target != t.to)
        {
            t.spring = true;
            t.to = target;
            if (ease::timeScale() == 0.0f)
            {
                t.value = target;
                t.vel = 0.0f;
                t.running = false;
            }
            else
                t.running = t.value != t.to || t.vel != 0.0f;
            im.tweening = im.tweening || t.running;
        }
        return t.value;
    }
}
