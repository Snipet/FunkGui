#pragma once

// Private: parsed selectors, a sheet's state and index, and matching (include/funkgui/ui/StyleSheet.h). ui::View
// fills a MatchNode per element and asks each sheet's index for the rules that match.

#include <funkgui/ui/StyleSheet.h>

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace funkgui::ui::detail
{
    uint64_t nextRevision() noexcept;                // the process-wide counter; never 0

    // An element as selectors see it. parent is null for the root; index is 1-based among its parent's children.
    struct MatchNode
    {
        uint64_t         type = 0, id = 0;
        const uint64_t*  classes = nullptr;
        uint32_t         classCount = 0;
        uint32_t         states = 0;                 // 1 << State
        uint32_t         index = 1, count = 1;
        const MatchNode* parent = nullptr;
    };

    struct Nth
    {
        int  a = 0, b = 1;
        bool fromEnd = false;                        // :last-child
    };

    struct Compound
    {
        uint64_t              type = 0;              // 0: any
        uint64_t              id = 0;
        std::vector<uint64_t> classes;
        uint32_t              states = 0;
        std::vector<Nth>      nth;
    };

    struct Selector
    {
        std::vector<Compound> parts;                 // left to right
        std::vector<uint8_t>  child;                 // child[i]: parts[i] and parts[i + 1] joined by '>' (else ' ')
        uint32_t              specificity = 0;       // ids << 20 | (classes + pseudo-classes) << 10 | types
        uint32_t              rule = 0;              // the rule's index in its sheet (source order)
    };

    // Parses a selector list; false with `why` and `at` on an error.
    bool parseSelectors(std::string_view text, std::vector<Selector>& out, std::string& why, size_t& at);

    bool matches(const Selector& s, const MatchNode& n) noexcept;

    struct SheetIndex
    {
        std::vector<Selector> selectors;
        std::unordered_map<uint64_t, std::vector<uint32_t>> byId, byClass, byType;
        std::vector<uint32_t> universal;
        void clear();
        void add(Selector s);

        // Appends to out the index of every selector that matches n (each at most once).
        template <class Out>
        void collect(const MatchNode& n, Out& out) const
        {
            const auto run = [&](const std::vector<uint32_t>& list)
            {
                for (uint32_t i : list)
                    if (matches(selectors[i], n))
                        out.push_back(i);
            };
            if (n.id != 0)
                if (auto it = byId.find(n.id); it != byId.end())
                    run(it->second);
            for (uint32_t c = 0; c < n.classCount; ++c)
            {
                bool seen = false;
                for (uint32_t k = 0; k < c && !seen; ++k)
                    seen = n.classes[k] == n.classes[c];
                if (!seen)
                    if (auto it = byClass.find(n.classes[c]); it != byClass.end())
                        run(it->second);
            }
            if (auto it = byType.find(n.type); it != byType.end())
                run(it->second);
            run(universal);
        }
    };

    struct SheetState
    {
        std::deque<Rule>         rules;
        Tokens                   tokens;
        std::vector<std::string> errors;
        uint64_t                 rulesRevision = 0;
        SheetIndex               index;              // kept current by rule() and clear()

        void touch() noexcept { rulesRevision = nextRevision(); }
    };
}
