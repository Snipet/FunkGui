#pragma once

// Model.h: the Notes application's data, in plain C++ with no FunkGui in it. This is where the application's state
// lives: the notes, whether they changed since the last save, and who wants to hear about a change. A View reads it in
// build() and changes it from its handlers; it never keeps a copy of a note.
//
// What to look at:
// - edit(id, fn): every change goes through one function that bumps the note's `modified` counter, marks the model
//   dirty and tells the observers. Nothing else writes a note.
// - observe(fn) / unobserve(token): how two windows showing the same notes stay in step. Each View registers a function
//   that calls its own invalidate(); the model knows nothing about Views. Observers run on the thread that made the
//   change, which is always the UI thread: a worker thread hands its results over with App::post() first.
// - The file format (save/load): plain UTF-8 text, one note per "=== title" line, readable and diffable by people.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace notes
{
    struct Note
    {
        uint64_t id = 0;
        std::string title, body;
        std::vector<std::string> tags;
        std::string image;                           // an attached picture's path; "" for none
        bool pinned = false;
        uint64_t modified = 0;                       // the model's change counter at the last edit (orders the list)
    };

    // What the list shows: a search text (title, body or tag, ignoring ASCII case), a tag, or pinned notes only.
    struct Filter
    {
        std::string text, tag;
        bool pinnedOnly = false;
    };

    class Model
    {
    public:
        // ---- reading ---------------------------------------------------------------------------------------------
        const std::vector<Note>& notes() const noexcept { return notes_; }
        uint64_t revision() const noexcept { return revision_; }   // moves on every change
        bool dirty() const noexcept { return dirty_; }               // changed since the last save or load

        const Note* find(uint64_t id) const
        {
            for (const Note& n : notes_)
                if (n.id == id)
                    return &n;
            return nullptr;
        }

        // The notes the filter lets through, as indices into notes(): pinned first, then the most recently edited.
        std::vector<uint32_t> query(const Filter& f) const
        {
            std::vector<uint32_t> out;
            out.reserve(notes_.size());
            for (uint32_t i = 0; i < notes_.size(); ++i)
            {
                const Note& n = notes_[i];
                if ((f.pinnedOnly && !n.pinned) || (!f.tag.empty() && !hasTag(n, f.tag)))
                    continue;
                if (f.text.empty() || contains(n.title, f.text) || contains(n.body, f.text) || tagMatches(n, f.text))
                    out.push_back(i);
            }
            std::sort(out.begin(), out.end(), [this](uint32_t a, uint32_t b)
            {
                const Note &x = notes_[a], &y = notes_[b];
                return x.pinned != y.pinned ? x.pinned : x.modified > y.modified;
            });
            return out;
        }

        // Every tag in use, in alphabetical order, with how many notes carry it.
        std::vector<std::pair<std::string, int>> tags() const
        {
            std::vector<std::pair<std::string, int>> out;
            for (const Note& n : notes_)
                for (const std::string& t : n.tags)
                {
                    auto it = std::lower_bound(out.begin(), out.end(), t,
                                               [](const auto& p, const std::string& s) { return p.first < s; });
                    if (it != out.end() && it->first == t)
                        ++it->second;
                    else
                        out.insert(it, { t, 1 });
                }
            return out;
        }

        int pinnedCount() const
        {
            return static_cast<int>(std::count_if(notes_.begin(), notes_.end(), [](const Note& n) { return n.pinned; }));
        }

        // ---- changing ---------------------------------------------------------------------------------------------
        uint64_t add(Note n)
        {
            n.id = ++lastId_;
            n.modified = ++clock_;
            notes_.push_back(std::move(n));
            changed();
            return lastId_;
        }

        // Applies fn(Note&) to the note with this id; false when there is none.
        template <class F>
        bool edit(uint64_t id, F&& fn)
        {
            for (Note& n : notes_)
                if (n.id == id)
                {
                    fn(n);
                    n.modified = ++clock_;
                    changed();
                    return true;
                }
            return false;
        }

        bool remove(uint64_t id)
        {
            const auto it = std::find_if(notes_.begin(), notes_.end(), [id](const Note& n) { return n.id == id; });
            if (it == notes_.end())
                return false;
            notes_.erase(it);
            changed();
            return true;
        }

        // Generated notes for trying the application at scale (the menu's "Generate 10,000 notes"); deterministic.
        void generate(int count)
        {
            static const char* kA[] = { "Quarterly", "Weekend", "Kitchen", "Garden", "Reading", "Project", "Travel",
                                        "Team", "Morning", "Budget", "Recipe", "Studio" };
            static const char* kB[] = { "plan", "notes", "ideas", "checklist", "review", "draft", "list", "log",
                                        "sketch", "summary" };
            static const char* kWords[] = { "call", "the", "supplier", "about", "delivery", "dates", "and", "check",
                                            "whether", "prices", "include", "shipping", "remember", "to", "water",
                                            "plants", "before", "leaving", "book", "tickets", "early", "draft",
                                            "outline", "for", "next", "chapter", "ask", "Sam", "a", "question" };
            static const char* kTags[] = { "work", "home", "ideas", "travel", "reading", "recipes" };
            uint32_t s = 12345u;
            const auto next = [&s](uint32_t n) { s = s * 1664525u + 1013904223u; return (s >> 8) % n; };
            notes_.reserve(notes_.size() + static_cast<size_t>(count));
            for (int i = 0; i < count; ++i)
            {
                Note n;
                n.id = ++lastId_;
                n.modified = ++clock_;
                n.title = std::string(kA[next(12)]) + " " + kB[next(10)] + " " + std::to_string(i + 1);
                const uint32_t words = 12 + next(40);
                for (uint32_t w = 0; w < words; ++w)
                    n.body += std::string(w == 0 ? "" : (w % 11 == 10 ? ".\n" : " ")) + kWords[next(30)];
                n.body += ".";
                if (next(3) != 0)
                    n.tags.push_back(kTags[next(6)]);
                n.pinned = next(200) == 0;
                notes_.push_back(std::move(n));
            }
            changed();
        }

        void markSaved()
        {
            dirty_ = false;
            notify();
        }

        // ---- observers -------------------------------------------------------------------------------------------
        int observe(std::function<void()> fn)
        {
            observers_.push_back({ ++lastToken_, std::move(fn) });
            return lastToken_;
        }
        void unobserve(int token)
        {
            std::erase_if(observers_, [token](const auto& o) { return o.first == token; });
        }

        // ---- files -----------------------------------------------------------------------------------------------
        // The text of every note. "=== <title>" starts a note; header lines (tags, pinned, image) follow until a blank
        // line, then the body. A body line that starts with "===" or a backslash gets a backslash in front.
        std::string serialise() const
        {
            std::string out = "# Notes: one note per \"=== title\" line\n";
            for (const Note& n : notes_)
            {
                out += "\n=== " + n.title + "\n";
                if (!n.tags.empty())
                {
                    out += "tags:";
                    for (size_t i = 0; i < n.tags.size(); ++i)
                        out += (i == 0 ? " " : ", ") + n.tags[i];
                    out += "\n";
                }
                if (n.pinned)
                    out += "pinned: yes\n";
                if (!n.image.empty())
                    out += "image: " + n.image + "\n";
                out += "\n";
                size_t at = 0;
                while (at <= n.body.size())
                {
                    size_t end = n.body.find('\n', at);
                    if (end == std::string::npos)
                        end = n.body.size();
                    const std::string_view line(n.body.data() + at, end - at);
                    if (line.starts_with("===") || line.starts_with("\\"))
                        out += "\\";
                    out.append(line);
                    out += "\n";
                    at = end + 1;
                }
            }
            return out;
        }

        // Replaces every note with those of the text (what serialise() writes). Untitled text before the first
        // "===" line becomes a note of its own, so any text file opens as something.
        void parse(std::string_view text)
        {
            notes_.clear();
            Note* n = nullptr;
            bool header = false;
            std::vector<std::string> body;
            const auto finish = [&]
            {
                if (n == nullptr)
                    return;
                while (!body.empty() && body.back().empty())
                    body.pop_back();
                for (size_t i = 0; i < body.size(); ++i)
                    n->body += (i == 0 ? "" : "\n") + body[i];
                body.clear();
            };
            size_t at = 0;
            while (at < text.size())
            {
                size_t end = text.find('\n', at);
                if (end == std::string_view::npos)
                    end = text.size();
                std::string line(text.substr(at, end - at));
                at = end + 1;
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.starts_with("=== "))
                {
                    finish();
                    notes_.push_back(Note{ ++lastId_, line.substr(4), {}, {}, {}, false, ++clock_ });
                    n = &notes_.back();
                    header = true;
                    continue;
                }
                if (n == nullptr)
                {
                    if (line.starts_with("# Notes:") || line.empty())
                        continue;
                    notes_.push_back(Note{ ++lastId_, "Untitled", {}, {}, {}, false, ++clock_ });
                    n = &notes_.back();
                }
                if (header && line.empty())
                    header = false;
                else if (header && line.starts_with("tags:"))
                    n->tags = splitTags(line.substr(5));
                else if (header && line.starts_with("pinned:"))
                    n->pinned = line.find("yes") != std::string::npos;
                else if (header && line.starts_with("image: "))
                    n->image = line.substr(7);
                else
                {
                    header = false;
                    body.push_back(line.starts_with("\\") ? line.substr(1) : line);
                }
            }
            finish();
            dirty_ = false;
            ++revision_;
            notify();
        }

        // The whole file; false (and the model unchanged) when it cannot be read.
        bool load(const std::string& path)
        {
            std::string text;
            if (!readFile(path, text))
                return false;
            parse(text);
            return true;
        }
        bool save(const std::string& path)
        {
            if (!writeFile(path, serialise()))
                return false;
            markSaved();
            return true;
        }

        static bool readFile(const std::string& path, std::string& out)
        {
            std::FILE* f = std::fopen(path.c_str(), "rb");
            if (f == nullptr)
                return false;
            char buf[16384];
            size_t got = 0;
            out.clear();
            while ((got = std::fread(buf, 1, sizeof buf, f)) > 0 && out.size() < (64u << 20))
                out.append(buf, got);
            std::fclose(f);
            return true;
        }
        static bool writeFile(const std::string& path, const std::string& text)
        {
            std::FILE* f = std::fopen(path.c_str(), "wb");
            if (f == nullptr)
                return false;
            const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
            return std::fclose(f) == 0 && ok;
        }

        // ---- helpers the Views share -------------------------------------------------------------------------------
        static bool contains(std::string_view hay, std::string_view needle)
        {
            const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
            return std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                               [&](char a, char b) { return lower(a) == lower(b); }) != hay.end();
        }
        static bool hasTag(const Note& n, std::string_view tag)
        {
            return std::find(n.tags.begin(), n.tags.end(), tag) != n.tags.end();
        }
        static std::vector<std::string> splitTags(std::string_view s)
        {
            std::vector<std::string> out;
            size_t at = 0;
            while (at <= s.size())
            {
                size_t end = s.find(',', at);
                if (end == std::string_view::npos)
                    end = s.size();
                std::string_view t = s.substr(at, end - at);
                while (!t.empty() && t.front() == ' ')
                    t.remove_prefix(1);
                while (!t.empty() && t.back() == ' ')
                    t.remove_suffix(1);
                if (!t.empty())
                    out.emplace_back(t);
                at = end + 1;
            }
            return out;
        }

    private:
        static bool tagMatches(const Note& n, std::string_view text)
        {
            return std::any_of(n.tags.begin(), n.tags.end(), [text](const std::string& t) { return contains(t, text); });
        }

        void changed()
        {
            dirty_ = true;
            ++revision_;
            notify();
        }
        void notify()
        {
            const auto copy = observers_;            // an observer may unobserve while we call them
            for (const auto& o : copy)
                o.second();
        }

        std::vector<Note> notes_;
        std::vector<std::pair<int, std::function<void()>>> observers_;
        uint64_t lastId_ = 0, clock_ = 0, revision_ = 0;
        int lastToken_ = 0;
        bool dirty_ = false;
    };

    // What a first run starts with.
    inline void addSampleNotes(Model& m)
    {
        m.add({ 0, "Groceries", "Oat milk\nLemons\nBasil\nParmesan\nSourdough from the corner bakery", { "home" }, {},
                false, 0 });
        m.add({ 0, "Book list", "The Left Hand of Darkness\nPiranesi\nThe Dispossessed\nKlara and the Sun",
                { "reading" }, {}, false, 0 });
        m.add({ 0, "Trip to Lisbon",
                "Flights on the 14th, back on the 21st.\n\nDay 1: Alfama, the castle at sunset.\nDay 2: tram 28, "
                "Belem, pasteis.\nDay 3: Sintra (book the palace tickets ahead).",
                { "travel", "ideas" }, {}, false, 0 });
        m.add({ 0, "Release checklist",
                "- Bump the version\n- Update the changelog\n- Tag and push\n- Announce in the channel",
                { "work" }, {}, false, 0 });
        m.add({ 0, "Welcome to Notes",
                "This is a small but complete application written with FunkGui: no browser, no markup, one native "
                "window drawn by the GPU.\n\nTry it: Ctrl+N makes a note, Ctrl+F searches, the arrows move through "
                "the list, Delete removes a note. Drop a .txt or .md file on the window to import it, or a picture "
                "to attach it. The ... menu saves, opens, exports and can generate 10,000 notes.",
                { "ideas" }, {}, true, 0 });
        m.markSaved();
    }
}
