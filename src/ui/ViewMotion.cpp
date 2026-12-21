// ui::View: time, transitions, tweens and springs, animate()d elements, tooltips' timing, scroll events,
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
                    // What was still moving goes on moving from what shows (an appear()'s opacity,
                    // which the element's own style does not set, used to jump to its end when :hover restyled it)
                    T.props = T.running ? watch | T.props : watch;
                    T.from = T.running ? T.shown : T.to;   // from what shows now
                    T.elapsed = 0.0;
                    T.seconds = secs > 0.0f ? secs : 0.0f;
                    T.delay = del > 0.0f ? del : 0.0f;
                    T.easing = s.motion.easing;
                    T.running = true;
                }
                else if (T.running && !T.to.motion.active())
                {
                    // An element with no transition of its own that is appearing: what changed switches at once,
                    // and the rest of the appear() goes on with its own clock.
                    for (int word = 0; word < 2; ++word)
                        for (uint64_t bits = watch.bits[word]; bits != 0; bits &= bits - 1)
                        {
                            const Prop p = static_cast<Prop>(word * 64 + std::countr_zero(bits));
                            if (!s.equals(p, T.to))
                                T.props.remove(p);
                        }
                    T.running = !T.props.empty();
                }
                else
                    T.running = false;               // it had a transition and lost it (or timeScale() is 0):
                                                     // everything stops at once at the new style, as CSS cancels
                T.to = s;                            // (equal in every watched property otherwise: kept)
            }
            T.to.motion = s.motion;                  // the last style's own transition, even when nothing watched
                                                     // changed: the next change asks whether the element still has one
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
        if (T.elapsed > static_cast<double>(T.delay) || !(T.delay > 0.0f))
            transitionMoving = true;                 // a delay alone does not ask for full rate
        return T.shown;
    }

    // ---- the clock --------------------------------------------------------------------------------------------------

    namespace
    {
        constexpr float kSpringMinStiffness = 0.01f, kSpringMax = 1e6f;

        // A damped spring per unit mass, x'' = -k (x - to) - c x', advanced by its exact
        // solution over dt (no integrator to go unstable; the same numbers on every platform up to libm). y is the
        // offset from the target, v the speed.
        void springStep(double k, double c, double dt, double& y, double& v) noexcept
        {
            const double w0 = std::sqrt(k);
            const double zeta = c / (2.0 * w0);
            const double disc = 1.0 - zeta * zeta;
            if (std::fabs(disc) < 1e-9)
            {
                const double e = std::exp(-w0 * dt), b = v + w0 * y;
                const double ny = (y + b * dt) * e;
                v = (v - w0 * b * dt) * e;
                y = ny;
            }
            else if (disc > 0.0)
            {
                const double wd = w0 * std::sqrt(disc), a = zeta * w0;
                const double e = std::exp(-a * dt), cs = std::cos(wd * dt), sn = std::sin(wd * dt);
                const double b = (v + a * y) / wd;
                const double ny = e * (y * cs + b * sn);
                v = e * ((b * wd - a * y) * cs - (y * wd + a * b) * sn);
                y = ny;
            }
            else
            {
                const double s = w0 * std::sqrt(-disc);
                const double r1 = -zeta * w0 + s, r2 = -zeta * w0 - s;   // r2 < r1 < 0
                const double c2 = (v - r1 * y) / (r2 - r1), c1 = y - c2;
                const double e1 = std::exp(r1 * dt), e2 = std::exp(r2 * dt);
                y = c1 * e1 + c2 * e2;
                v = c1 * r1 * e1 + c2 * r2 * e2;
            }
        }
    }

    // Whether node i's paint can be seen now: displayed and visible, not fully transparent, its ink inside
    // the view and its clip, and not wholly under an opaque overlay root drawn above it. A translucent cover (a modal's
    // scrim) shows what is under it: that counts as seen.
    bool View::Impl::seen(uint32_t i) const
    {
        const Node& n = nodes[i];
        if (!n.visible() || !(n.opacity > 0.0f))
            return false;
        Ink view{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h) };
        if (n.clipped)
        {
            const Ink cl = Ink::of(n.clip);
            view = { std::max(view.x0, cl.x0), std::max(view.y0, cl.y0), std::min(view.x1, cl.x1),
                     std::min(view.y1, cl.y1) };
        }
        if (!n.sub.meets(view))
            return false;
        const Ink in{ std::max(n.sub.x0, view.x0), std::max(n.sub.y0, view.y0), std::min(n.sub.x1, view.x1),
                      std::min(n.sub.y1, view.y1) };   // what of it can show
        for (size_t k = n.layer; k < overlays.size(); ++k)
        {
            const uint32_t r = overlays[k].node;
            if (r >= nodes.size())
                continue;
            const Node& o = nodes[r];
            if (!o.visible() || o.opacity < 1.0f || o.computed.visual.background.a != 255
                || (o.ret != nullptr && o.ret->trans && o.ret->trans->running))
                continue;
            const Rect ob = screenBorder(r);
            if (in.x0 >= ob.x && in.y0 >= ob.y && in.x1 <= ob.right() && in.y1 <= ob.bottom())
                return false;
        }
        return true;
    }

    void View::Impl::advance(float dt)
    {
        const double step = dt > 0.0f && std::isfinite(dt) ? static_cast<double>(dt) : 0.0;
        time += step;

        if (transitioning)
        {
            // The nodes that transition are restyled, nothing else; the restyle sets transitioning
            // again while one still runs
            transitioning = false;
            transitionMoving = false;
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
                        sleeping = true;                // a delay sleeps (no restyle, no repaint)
                        continue;
                    }
                    styleQueue.push_back(i);
                    moving = true;
                }
            }
            // A transition that only waits out its delay keeps `transitioning` (it is advanced by
            // every tick, the idle ticks a host gives at >= 10 Hz included) but not transitionMoving, so the View does
            // not ask for full rate while it waits; the restyle sets both again for those that move on
            transitioning = sleeping;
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
                    // The exact solution, parameters clamped (spring()), a non-finite state
                    // and a spring older than kSpringLife snap to the target
                    constexpr double kSpringLife = 20.0;
                    t.elapsed += step;
                    double y = static_cast<double>(t.value) - static_cast<double>(t.to);
                    double v = static_cast<double>(t.vel);
                    if (step > 0.0)
                        springStep(static_cast<double>(t.k), static_cast<double>(t.c), step, y, v);
                    const double nv = static_cast<double>(t.to) + y;
                    t.value = static_cast<float>(nv);
                    t.vel = static_cast<float>(v);
                    const bool finite = std::isfinite(nv) && std::isfinite(v) && std::isfinite(t.value)
                                     && std::isfinite(t.vel);
                    if (!finite || t.elapsed >= kSpringLife
                        || (std::fabs(t.to - t.value) < 1e-3f && std::fabs(t.vel) < 1e-3f))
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
            if (!seen(i))
                continue;                            // clipped out, transparent or covered: no repaint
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

    // Element::onTick, every tick for each displayed, enabled element that has one (the caller holds the
    // dispatch guard). A handler does not rebuild by itself (TickEvent).
    void View::Impl::runTickHandlers(float dt)
    {
        if (tickNodes.empty())
            return;
        const float d = dt > 0.0f && std::isfinite(dt) ? dt : 0.0f;
        for (size_t k = 0; k < tickNodes.size(); ++k)   // by index: a handler cannot rebuild here
        {
            const uint32_t i = tickNodes[k];
            if (i >= nodes.size())
                continue;
            const Node& n = nodes[i];
            if (!n.displayed || n.disabled || !n.el->hasHandlers || !n.el->handlers || !n.el->handlers->tick)
                continue;
            TickEvent e;
            e.dt = d;
            e.time = time;
            e.bounds = screenBorder(i);
            n.el->handlers->tick(e);                 // (no handlerRan: it asks for a rebuild with invalidate())
        }
    }

    // ---- scroll events ------------------------------------------------------------------------------------------

    void View::Impl::checkScroll()
    {
        for (size_t sw = 0; sw < scrollWatch.size(); ++sw)   // by index; handlers cannot rebuild here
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
            e.disabled = n.disabled;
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
        // An anchor in the tree, or in another overlay placed before this one
        if (an != kNone && r.node < nodes.size()
            && (an < mainCount || (nodes[an].layer != nodes[r.node].layer && nodes[an].layer >= 1
                                   && static_cast<size_t>(nodes[an].layer - 1u) < overlayPlaced.size()
                                   && overlayPlaced[nodes[an].layer - 1u] != 0)))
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
                if (d.el->focusable && !d.disabled && d.el->tabIndex >= 0 && d.visible())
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
            return t.value;                          // a non-finite target is dropped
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
        // Clamped; a non-finite or negative parameter takes its default
        t.k = stiffness > 0.0f && std::isfinite(stiffness) ? std::clamp(stiffness, kSpringMinStiffness, kSpringMax)
                                                            : 170.0f;
        t.c = damping >= 0.0f && std::isfinite(damping) ? std::min(damping, kSpringMax) : 26.0f;
        if (!std::isfinite(target))
            return t.value;                          // a non-finite target is dropped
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
            t.elapsed = 0.0;                         // its lifetime counts from the last new target
            if (ease::timeScale() == 0.0f || !(t.c > 0.0f))   // damping 0 never settles: it lands at once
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
