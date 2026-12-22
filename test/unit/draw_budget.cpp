// FUNKGUI_TEST name=fg.gpu.draw_budget timeout=60 gpu=0 links=harness
//
// fg.gpu.draw_budget (v0.30.0; src/gpu/DrawBudget.h): the count of a bgfx frame's draw calls, driven without bgfx by a
// model of what bgfx does (two copies of the frame filled in turn; past a copy's room calls are dropped; a copy asked
// for more than it holds grows in blocks when it is filled again). fg.desktop.limits runs it on bgfx. Spec rows only.
//   fits.*    a frame within the room takes it; the calls of several windows add up; the next frame starts at nothing
//   grow.*    a frame beyond it is refused, the placeholders ask for enough, and each copy takes it once it has grown
//   full.*    once placeholders fill a frame nothing more fits in it, and what was refused after them is asked for too
//   most.*    beyond all the room bgfx can have, a frame is taken as it is (never refused for ever)
//   model.*   20,000 random frames of 1 to 4 windows: the model drops no call that a window was let make, and no
//             window is refused more than 8 times in a row (BgfxSink::kMaxHeld)
//   restart.* reset() forgets the growth

#include "../../src/gpu/DrawBudget.h"

#include <funkgui/test/Harness.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

namespace T = funkgui::test;
using funkgui::detail::DrawBudget;

namespace
{
    constexpr uint32_t kMost = 65535;

    // bgfx's side: Frame::adjustCapacity and EncoderImpl::submit.
    struct Model
    {
        uint32_t room[2] = { DrawBudget::kStart, DrawBudget::kStart };
        uint32_t asked[2] = { 0, 0 };
        uint32_t made = 0;
        int at = 0;
        int64_t stamp = 1;
        uint32_t dropped = 0;

        void call(uint32_t n)
        {
            asked[at] += n;
            const uint32_t fit = std::min(n, room[at] - std::min(made, room[at]));
            made += fit;
            dropped += n - fit;
        }
        void frame()                                 // bgfx::frame(): the other copy starts
        {
            at ^= 1;
            ++stamp;
            if (asked[at] >= room[at] && room[at] < kMost)
                room[at] = std::min(kMost, (asked[at] + 1u + 1023u) / 1024u * 1024u);
            asked[at] = 0;
            made = 0;
        }
        const void* id() const { return &room[at]; }
    };
}

int main(int argc, char** argv)
{
    T::Probe P("fg.gpu.draw_budget", "", argc, argv);
    const uint32_t fit = DrawBudget::kStart - DrawBudget::kSlack;

    {
        DrawBudget b;
        b.reset(kMost);
        Model m;
        b.frame(m.id(), m.stamp);
        P.eq("fits.all_of_it", b.take(fit), 1);
        P.eq("fits.no_more", b.take(1), 0);
        m.frame();
        b.frame(m.id(), m.stamp);
        P.eq("fits.next_frame", b.take(fit - 10) && b.take(10), 1);
        P.eq("fits.adds_up", b.take(1), 0);
        b.frame(m.id(), m.stamp);                    // asked again within the frame: the same count
        P.eq("fits.same_frame", static_cast<int64_t>(b.used()), fit);
    }
    {
        DrawBudget b;
        b.reset(kMost);
        Model m;
        int refused = 0;
        bool takenAfter[4] = {};
        for (int i = 0; i < 6; ++i)
        {
            b.frame(m.id(), m.stamp);
            if (b.take(9000))
            {
                m.call(9000);
                if (refused == 2 && i >= 2)
                    takenAfter[i - 2] = true;
            }
            else
            {
                ++refused;
                m.call(b.grow(9000));
            }
            m.dropped = i < 2 ? 0 : m.dropped;       // the placeholders', which nobody sees
            m.frame();
        }
        P.eq("grow.refused_once_a_copy", refused, 2);
        P.eq("grow.then_taken", takenAfter[0] && takenAfter[1] && takenAfter[2] && takenAfter[3], 1);
        P.eq("grow.nothing_dropped", static_cast<int64_t>(m.dropped), 0);
        b.reset(kMost);
        P.eq("restart.forgets", static_cast<int64_t>(b.room()), DrawBudget::kStart);
    }
    {
        DrawBudget b;
        b.reset(kMost);
        Model m;
        b.frame(m.id(), m.stamp);
        P.eq("full.first_window", b.take(1000), 1);
        P.eq("full.second_refused", b.take(4000), 0);
        const uint32_t first = b.grow(4000);
        P.eq("full.asks_for_both", first >= 5000 + DrawBudget::kSlack, 1);
        P.eq("full.third_refused", b.take(1), 0);
        const uint32_t more = b.grow(3000);
        P.eq("full.and_the_third", first + more >= 8000 + DrawBudget::kSlack, 1);
        m.frame();
        m.frame();
        b.frame(m.id(), m.stamp);
        P.eq("full.all_fit_after", b.take(1000) && b.take(4000) && b.take(3000), 1);
    }
    {
        DrawBudget b;
        b.reset(kMost);
        Model m;
        int refused = 0;
        for (int i = 0; i < 6; ++i)
        {
            b.frame(m.id(), m.stamp);
            if (!b.take(200000))
            {
                ++refused;
                P.eq("most.asked_" + std::to_string(i), b.grow(200000), kMost);
            }
            m.frame();
        }
        P.eq("most.refused_once_a_copy", refused, 2);
        b.frame(m.id(), m.stamp);
        P.eq("most.no_wrap", b.take(0xffffffffu) && b.take(0xffffffffu), 1);
    }
    {
        DrawBudget b;
        b.reset(kMost);
        Model m;
        std::mt19937 rng(20261222);
        uint32_t lost = 0;
        int worst = 0, inARow[4] = {};
        uint32_t scale = 100;
        for (int f = 0; f < 20000; ++f)
        {
            if (f % 2500 == 0)
                scale = std::min(scale * 2, 14000u);
            const int windows = 1 + static_cast<int>(rng() % 4);
            for (int w = 0; w < windows; ++w)
            {
                const uint32_t calls = 1 + static_cast<uint32_t>(rng()) % scale;
                b.frame(m.id(), m.stamp);
                if (b.take(calls))
                {
                    m.dropped = 0;
                    m.call(calls);
                    lost += m.dropped;
                    inARow[w] = 0;
                }
                else
                {
                    m.call(b.grow(calls));
                    worst = std::max(worst, ++inARow[w]);
                }
            }
            m.frame();
            if (rng() % 5 == 0)
                m.frame();                           // a frame FunkGui's sinks did not draw in
        }
        P.eq("model.nothing_lost", static_cast<int64_t>(lost), 0);
        std::printf("NOTE     model: at most %d refusals in a row\n", worst);
        P.eq("model.refusals_end", worst <= 8, 1);
    }
    return P.finish();
}
