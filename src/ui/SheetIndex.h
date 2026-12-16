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

    // FIX-UI-B (#13b): while a ui::View's build() runs on this thread, the counter of its refused rule() calls (the
    // View's ViewStats::refusedRules); null otherwise. StyleSheet::rule() refuses to add a rule while it is set.
    uint64_t*& buildRefusals() noexcept;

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
        uint32_t              rule = 0;              // the rule's slot in its sheet (SheetState::rules)
        uint32_t              order = 0;             // FIX-UI-D (#8): the rule's source order among the sheet's live
                                                     // rules (the cascade's tie-break; a reused slot keeps no order)
    };

    // Parses a selector list; false with `why` and `at` on an error.
    bool parseSelectors(std::string_view text, std::vector<Selector>& out, std::string& why, size_t& at);

    bool matches(const Selector& s, const MatchNode& n) noexcept;

    struct SheetIndex
    {
        std::vector<Selector> selectors;
        std::unordered_map<uint64_t, std::vector<uint32_t>> byId, byClass, byType;
        std::vector<uint32_t> universal;
        // FIX-UI-B (#14): some selector has a compound with a pseudo-class state left of its rightmost one (`.row:hover
        // .cell`): an element's state change can change what its descendants match.
        bool statefulAncestor = false;
        std::vector<Compound> statefulCompounds;     // those compounds (left of the rightmost), deduplicated
        void clear();
        // Whether a change of n's states `changed` can change what a descendant of n matches: some stateful compound
        // names one of the changed states and matches n apart from its states.
        bool forcesDescendants(const MatchNode& n, uint32_t changed) const noexcept;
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
        SheetIndex               index;              // kept current by rule(), a group's clear() and clear()
        uint64_t                 tokenSeen = 0;      // the tokens' own revision when last looked at
        uint64_t                 tokenRev = nextRevision();   // FIX-UI-B (#7): the sheet's own token revision

        // FIX-UI-D (#8): a cleared group's slots are reused by later rules (the deque does not grow with each
        // re-registration), and each rule's parsed selectors are kept, so reindex() parses nothing again.
        std::vector<uint64_t>              seq;      // per slot: when its rule was added (source order)
        std::vector<std::vector<Selector>> parsed;   // per slot: its selectors (empty: removed or invalid)
        std::vector<uint32_t>              freeSlots;
        uint64_t                           nextSeq = 1;
        uint32_t                           nextOrder = 0;   // the order the next rule gets

        void touch() noexcept { rulesRevision = nextRevision(); }
        // Moves whenever the tokens' revision differs from the one last seen (backwards too: an assignment of an older
        // Tokens), so a View notices every token change made through tokens().
        uint64_t tokenRevision() noexcept
        {
            if (tokens.revision() != tokenSeen)
            {
                tokenSeen = tokens.revision();
                tokenRev = nextRevision();
            }
            return tokenRev;
        }
        void reindex();                              // the index again from the rules not removed (source order)
    };
}
