#pragma once

// Helpers shared by the fg.ui.* tests of ui::View (not a test: no FUNKGUI_TEST line).

#include <funkgui/canvas/Prim.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/ui/Ui.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace uitest
{
    namespace ui = funkgui::ui;

    // A View whose build() is a function the test sets; counts its builds.
    class FnView final : public ui::View
    {
    public:
        explicit FnView(std::function<ui::Element(ui::BuildContext&)> f, ui::ViewOptions o = {})
            : ui::View(o), fn(std::move(f))
        {
        }
        std::function<ui::Element(ui::BuildContext&)> fn;
        std::function<void(float)> onUpdate;
        int builds = 0;

        ui::Element build(ui::BuildContext& cx) override
        {
            ++builds;
            return fn(cx);
        }
        void update(float dt) override
        {
            if (onUpdate)
                onUpdate(dt);
        }
    };

    inline uint32_t pack(funkgui::Col c)
    {
        return static_cast<uint32_t>(c.r) | (static_cast<uint32_t>(c.g) << 8) | (static_cast<uint32_t>(c.b) << 16)
             | (static_cast<uint32_t>(c.a) << 24);
    }

    // The rrect primitives filled with `fill`, as the boxes they draw (the apron of 1.5 + softness taken off).
    inline std::vector<funkgui::Rect> rrects(const funkgui::PrimList& l, funkgui::Col fill)
    {
        std::vector<funkgui::Rect> out;
        const uint32_t want = pack(fill);
        for (const funkgui::Prim& p : l.prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 0 && p.c0 == want)
            {
                const float pad = 1.5f + p.d2[1];
                out.push_back({ p.x0 + pad, p.y0 + pad, p.x1 - p.x0 - 2.0f * pad, p.y1 - p.y0 - 2.0f * pad });
            }
        return out;
    }

    inline const funkgui::Prim* rrectWithBorder(const funkgui::PrimList& l, funkgui::Col border)
    {
        const uint32_t want = pack(border);
        for (const funkgui::Prim& p : l.prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 0 && p.c1 == want && p.d2[0] > 0.0f)
                return &p;
        return nullptr;
    }

    inline bool same(const funkgui::Rect& a, const funkgui::Rect& b, float tol = 0.01f)
    {
        return std::fabs(a.x - b.x) <= tol && std::fabs(a.y - b.y) <= tol && std::fabs(a.w - b.w) <= tol
            && std::fabs(a.h - b.h) <= tol;
    }

    inline int textPrims(const funkgui::PrimList& l)
    {
        int n = 0;
        for (const funkgui::Prim& p : l.prims)
            n += static_cast<int>(p.d2[2] + 0.5f) == 1 ? 1 : 0;
        return n;
    }
}
