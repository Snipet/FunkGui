// ui::Element: the builder and its pooled storage (include/funkgui/ui/Element.h).

#include "ElementData.h"

#include <funkgui/media/Picture.h>
#include <funkgui/ui/Element.h>

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    namespace detail
    {
        namespace
        {
            // The pool: a per-thread free list, made on first use and never destroyed (a thread_local pointer has no
            // destructor to run at an awkward time). Bounded by kMaxPooled entries and kMaxPoolBytes (ElementData.h).
            thread_local std::vector<ElementData*>* tPool = nullptr;
            thread_local size_t tPoolBytes = 0;
            // release()'s work list (an entry is expanded once its children are on the list), and whether a release
            // loop is running on this thread.
            struct Pending
            {
                ElementData* d;
                bool expanded;
            };
            thread_local std::vector<Pending>* tPending = nullptr;
            thread_local bool tReleasing = false;
            thread_local uint64_t tDeepCopies = 0;

            std::vector<ElementData*>& pool()
            {
                if (tPool == nullptr)
                    tPool = new std::vector<ElementData*>();
                return *tPool;
            }

            std::vector<Pending>& pending()
            {
                if (tPending == nullptr)
                    tPending = new std::vector<Pending>();
                return *tPending;
            }

            // Clears s, freeing its buffer when it is larger than kMaxKeptBuffer.
            void clearBuffer(std::string& s) noexcept
            {
                if (s.capacity() > kMaxKeptBuffer)
                    std::string().swap(s);
                else
                    s.clear();
            }

            template <class T>
            void clearBuffer(std::vector<T>& v) noexcept
            {
                if (v.capacity() * sizeof(T) > kMaxKeptBuffer)
                    std::vector<T>().swap(v);
                else
                    v.clear();
            }

            // Back to the pool, or deleted when the pool is full.
            void recycle(ElementData* d) noexcept
            {
                auto& p = pool();
                const size_t bytes = retainedBytes(*d);
                if (p.size() < kMaxPooled && tPoolBytes + bytes <= kMaxPoolBytes)
                {
                    p.push_back(d);
                    tPoolBytes += bytes;
                }
                else
                    delete d;
            }

            constexpr const char* kKindNames[] = { "div", "text", "image", "canvas", "svg" };
        }

        const char* kindName(ElementKind k) noexcept { return kKindNames[static_cast<int>(k)]; }

        uint64_t kindHash(ElementKind k) noexcept
        {
            static const uint64_t h[5] = { nameHash("div"), nameHash("text"), nameHash("image"), nameHash("canvas"),
                                           nameHash("svg") };
            return h[static_cast<int>(k)];
        }

        Handlers& ElementData::h()
        {
            if (!handlers)
                handlers = std::make_unique<Handlers>();
            hasHandlers = true;
            return *handlers;
        }

        size_t retainedBytes(const ElementData& d) noexcept
        {
            size_t n = sizeof(ElementData);
            for (const std::string* s : { &d.typeName, &d.idName, &d.classText, &d.label, &d.a11yValue, &d.text,
                                          &d.tooltip })
                n += s->capacity();
            n += d.classes.capacity() * sizeof(uint64_t) + d.children.capacity() * sizeof(Element)
               + d.refinements.capacity() * sizeof(Refinement);
            if (d.handlers)
                n += sizeof(Handlers);
            if (d.enter)
                n += sizeof(EnterSpec);
            return n;
        }

        void ElementData::reset() noexcept
        {
            kind = ElementKind::div;
            style = Style{};
            typeHash = idHash = keyHash = 0;
            clearBuffer(typeName);
            clearBuffer(idName);
            clearBuffer(classes);
            clearBuffer(classText);
            clearBuffer(children);                   // release() took the children's storage out first
            clearBuffer(refinements);
            if (handlers && hasHandlers)
                handlers->clear();
            hasHandlers = false;
            disabled = checked = checkedSet = selected = false;
            focusable = false;
            textInput = hasCaret = false;
            caret = {};
            tabIndex = 0;
            hasRole = false;
            role = A11yRole::staticText;
            clearBuffer(label);
            clearBuffer(a11yValue);
            a11yValueFn = nullptr;
            a11yReadOnly = false;
            hasRange = false;
            v = lo = step = 0.0;
            hi = 1.0;
            clearBuffer(text);
            imageId = 0;
            anim = nullptr;
            svg = nullptr;
            fit = ObjectFit::fill;
            paint = nullptr;
            measure = nullptr;
            hasIntrinsic = false;
            intrinsicW = intrinsicH = 0.0f;
            clearBuffer(tooltip);
            hasEnter = false;
            animates = false;
            animPeriod = 0.0f;
            animOrigin = 0.0;
        }

        void ElementData::copyFrom(const ElementData& o)
        {
            kind = o.kind;
            style = o.style;
            typeHash = o.typeHash;
            idHash = o.idHash;
            keyHash = o.keyHash;
            typeName = o.typeName;
            idName = o.idName;
            classes = o.classes;
            classText = o.classText;
            refinements = o.refinements;
            if (o.hasHandlers && o.handlers)
            {
                h() = *o.handlers;
            }
            disabled = o.disabled;
            checked = o.checked;
            checkedSet = o.checkedSet;
            selected = o.selected;
            focusable = o.focusable;
            textInput = o.textInput;
            hasCaret = o.hasCaret;
            caret = o.caret;
            tabIndex = o.tabIndex;
            hasRole = o.hasRole;
            role = o.role;
            label = o.label;
            a11yValue = o.a11yValue;
            a11yValueFn = o.a11yValueFn;
            a11yReadOnly = o.a11yReadOnly;
            hasRange = o.hasRange;
            v = o.v;
            lo = o.lo;
            hi = o.hi;
            step = o.step;
            text = o.text;
            imageId = o.imageId;
            anim = o.anim;
            svg = o.svg;
            fit = o.fit;
            paint = o.paint;
            measure = o.measure;
            hasIntrinsic = o.hasIntrinsic;
            intrinsicW = o.intrinsicW;
            intrinsicH = o.intrinsicH;
            tooltip = o.tooltip;
            hasEnter = o.hasEnter;
            if (o.hasEnter && o.enter)
            {
                if (!enter)
                    enter = std::make_unique<EnterSpec>();
                *enter = *o.enter;
            }
            animates = o.animates;
            animPeriod = o.animPeriod;
            animOrigin = o.animOrigin;
        }

        ElementData* acquire()
        {
            auto& p = pool();
            if (!p.empty())
            {
                ElementData* d = p.back();
                p.pop_back();
                const size_t bytes = retainedBytes(*d);
                tPoolBytes = tPoolBytes > bytes ? tPoolBytes - bytes : 0;
                return d;
            }
            return new ElementData();
        }

        void release(ElementData* d) noexcept
        {
            if (d == nullptr)
                return;
            auto& work = pending();
            work.push_back({ d, false });
            if (tReleasing)
                return;                              // the loop below (further up this stack) takes it
            tReleasing = true;
            // Post-order, first child first: the pool receives the entries in the order a recursive release gave
            // (a subtree's nodes, then the node), so a rebuild of the same shape gets back entries whose buffers
            // already have the capacity it needs.
            while (!work.empty())
            {
                const Pending top = work.back();
                work.pop_back();
                ElementData* x = top.d;
                if (!top.expanded)
                {
                    work.push_back({ x, true });
                    for (size_t i = x->children.size(); i-- > 0;)
                        if (ElementData* cd = ElementAccess::take(x->children[i]))
                            work.push_back({ cd, false });
                    continue;
                }
                x->reset();                          // a handler destroyed here may release more: they join `work`
                recycle(x);
            }
            if (work.capacity() * sizeof(Pending) > kMaxKeptBuffer * 16)
                std::vector<Pending>().swap(work);
            tReleasing = false;
        }

        void copyTree(ElementData& dst, const ElementData& src)
        {
            std::vector<std::pair<ElementData*, const ElementData*>> work;
            work.emplace_back(&dst, &src);
            while (!work.empty())
            {
                const auto [d, s] = work.back();
                work.pop_back();
                d->copyFrom(*s);
                d->children.clear();
                d->children.reserve(s->children.size());
                for (const Element& c : s->children)
                {
                    d->children.emplace_back();
                    if (c.data() != nullptr)
                        work.emplace_back(&d->children.back().mut(), c.data());
                }
            }
        }
    }

    // ---- Element --------------------------------------------------------------------------------------------------

    Element::~Element() { detail::release(d_); }

    Element& Element::operator=(Element&& o) noexcept
    {
        if (this != &o)
        {
            detail::release(d_);
            d_ = o.d_;
            o.d_ = nullptr;
        }
        return *this;
    }

    Element::Element(const Element& o) : Styled<Element>()
    {
        if (o.d_ != nullptr)
        {
            ++detail::tDeepCopies;
            detail::copyTree(mut(), *o.d_);
        }
    }

    uint64_t Element::deepCopies() noexcept { return detail::tDeepCopies; }

    Element& Element::operator=(const Element& o)
    {
        if (this != &o)
        {
            if (o.d_ == nullptr)
            {
                detail::release(d_);
                d_ = nullptr;
            }
            else
            {
                Element copy(o);
                *this = std::move(copy);
            }
        }
        return *this;
    }

    detail::ElementData& Element::mut()
    {
        if (d_ == nullptr)
            d_ = detail::acquire();
        return *d_;
    }

    Style& Element::styleRef() { return mut().style; }

    const Style& Element::style() const
    {
        static const Style none{};
        return d_ != nullptr ? d_->style : none;
    }

    Element& Element::id(std::string_view name) &
    {
        auto& d = mut();
        d.idName.assign(name);
        d.idHash = name.empty() ? 0 : detail::nameHash(name);
        return *this;
    }

    Element& Element::key(int64_t k) &
    {
        mut().keyHash = detail::mix(0x6b65792d696e74ull, static_cast<uint64_t>(k));
        return *this;
    }

    Element& Element::key(std::string_view k) &
    {
        mut().keyHash = detail::mix(0x6b65792d737472ull, detail::nameHash(k));
        return *this;
    }

    Element& Element::cls(std::string_view classes) &
    {
        auto& d = mut();
        size_t i = 0;
        while (i < classes.size())
        {
            while (i < classes.size() && (classes[i] == ' ' || classes[i] == '\t' || classes[i] == '\n'))
                ++i;
            size_t j = i;
            while (j < classes.size() && classes[j] != ' ' && classes[j] != '\t' && classes[j] != '\n')
                ++j;
            if (j > i)
            {
                const std::string_view name = classes.substr(i, j - i);
                d.classes.push_back(detail::nameHash(name));
                if (!d.classText.empty())
                    d.classText.push_back(' ');
                d.classText.append(name);
            }
            i = j;
        }
        return *this;
    }

    Element& Element::type(std::string_view name) &
    {
        auto& d = mut();
        d.typeName.assign(name);
        d.typeHash = name.empty() ? 0 : detail::nameHash(name);
        return *this;
    }

    Element& Element::disabled(bool on) & { mut().disabled = on; return *this; }

    Element& Element::checked(bool on) &
    {
        auto& d = mut();
        d.checked = on;
        d.checkedSet = true;
        return *this;
    }

    Element& Element::selected(bool on) & { mut().selected = on; return *this; }

    Element& Element::child(Element e) &
    {
        mut().children.push_back(std::move(e));
        return *this;
    }

    Element& Element::child(std::string_view textContent) & { return child(ui::text(std::string(textContent))); }

    Element& Element::children(std::initializer_list<Element> list) &
    {
        auto& d = mut();
        for (const Element& e : list)
            d.children.push_back(Element(e));
        return *this;
    }

    Element& Element::refine(State s, const Style& over) &
    {
        mut().refinements.push_back(detail::Refinement{ s, over });
        return *this;
    }

    namespace
    {
        uint32_t bit(Element::Slot s) { return 1u << static_cast<unsigned>(s); }
    }

    Element& Element::on(Slot s, std::function<void(const ClickEvent&)> f)
    {
        auto& h = mut().h();
        h.click = std::move(f);
        h.mask = h.click ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const MouseEvent&)> f)
    {
        auto& h = mut().h();
        auto& slot = h.mouse[static_cast<int>(s) - static_cast<int>(Slot::doubleClick)];
        slot = std::move(f);
        h.mask = slot ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const MouseWheelEvent&)> f)
    {
        auto& h = mut().h();
        h.wheel = std::move(f);
        h.mask = h.wheel ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const KeyboardEvent&)> f)
    {
        auto& h = mut().h();
        auto& slot = s == Slot::keyUp ? h.keyUp : h.keyDown;
        slot = std::move(f);
        h.mask = slot ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const CompositionEvent&)> f)
    {
        auto& h = mut().h();
        h.composition = std::move(f);
        h.mask = h.composition ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const TextInputEvent&)> f)
    {
        auto& h = mut().h();
        h.textInput = std::move(f);
        h.mask = h.textInput ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const FocusEvent&)> f)
    {
        auto& h = mut().h();
        auto& slot = s == Slot::focus ? h.focus : h.blur;
        slot = std::move(f);
        h.mask = slot ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const DragEvent&)> f)
    {
        auto& h = mut().h();
        auto& slot = h.drag[static_cast<int>(s) - static_cast<int>(Slot::dragStart)];
        slot = std::move(f);
        h.mask = slot ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const DropEvent&)> f)
    {
        auto& h = mut().h();
        h.files = std::move(f);
        h.mask = h.files ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const ScrollEvent&)> f)
    {
        auto& h = mut().h();
        h.scroll = std::move(f);
        h.mask = h.scroll ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::on(Slot s, std::function<void(const TickEvent&)> f)
    {
        auto& h = mut().h();
        h.tick = std::move(f);
        h.mask = h.tick ? (h.mask | bit(s)) : (h.mask & ~bit(s));
        return *this;
    }

    Element& Element::tooltip(std::string text) &
    {
        mut().tooltip = std::move(text);
        return *this;
    }

    Element& Element::appear(float seconds, const Style& from, Easing e) &
    {
        auto& d = mut();
        if (!d.enter)
            d.enter = std::make_unique<detail::EnterSpec>();
        d.enter->from = from;
        d.enter->seconds = seconds;
        d.enter->easing = e;
        d.hasEnter = seconds > 0.0f;
        return *this;
    }

    Element& Element::animate(float period, double origin) &
    {
        auto& d = mut();
        d.animates = true;
        d.animPeriod = period > 0.0f ? period : 0.0f;
        d.animOrigin = origin;
        return *this;
    }

    Element& Element::onA11yAction(A11yActionFn f) &
    {
        mut().h().a11y = std::move(f);
        return *this;
    }

    Element& Element::focusable(bool on) &
    {
        auto& d = mut();
        d.focusable = on;
        d.tabIndex = 0;
        return *this;
    }

    Element& Element::tabIndex(int n) &
    {
        auto& d = mut();
        d.focusable = true;
        d.tabIndex = n;
        return *this;
    }

    Element& Element::textInput(bool on) &
    {
        auto& d = mut();
        d.textInput = on;
        if (on)
            d.focusable = true;
        return *this;
    }

    Element& Element::caretRect(const Rect& local) &
    {
        auto& d = mut();
        d.hasCaret = true;
        d.caret = local;
        return *this;
    }

    Element& Element::role(A11yRole r) &
    {
        auto& d = mut();
        d.hasRole = true;
        d.role = r;
        return *this;
    }

    Element& Element::label(std::string text) & { mut().label = std::move(text); return *this; }
    Element& Element::a11yValue(std::string text) & { mut().a11yValue = std::move(text); return *this; }
    Element& Element::a11yValueFn(std::function<std::string()> fn) & { mut().a11yValueFn = std::move(fn); return *this; }
    Element& Element::a11yReadOnly(bool on) & { mut().a11yReadOnly = on; return *this; }

    Element& Element::a11yRange(double v, double lo, double hi, double step) &
    {
        auto& d = mut();
        d.hasRange = true;
        d.v = v;
        d.lo = lo;
        d.hi = hi;
        d.step = step;
        return *this;
    }

    Element& Element::objectFit(ObjectFit f) & { mut().fit = f; return *this; }
    Element& Element::imageId(uint32_t id) & { mut().imageId = id; return *this; }
    Element& Element::textContent(std::string s) & { mut().text = std::move(s); return *this; }
    Element& Element::paint(PaintFn f) & { mut().paint = std::move(f); return *this; }
    Element& Element::measure(MeasureFunc f) & { mut().measure = std::move(f); return *this; }

    Element& Element::intrinsicSize(float w, float h) &
    {
        auto& d = mut();
        d.hasIntrinsic = true;
        d.intrinsicW = w;
        d.intrinsicH = h;
        return *this;
    }

    ElementKind Element::kind() const { return d_ != nullptr ? d_->kind : ElementKind::div; }
    std::string_view Element::idName() const { return d_ != nullptr ? std::string_view(d_->idName) : std::string_view(); }

    std::string_view Element::typeName() const
    {
        if (d_ == nullptr)
            return "div";
        return d_->typeName.empty() ? std::string_view(detail::kindName(d_->kind)) : std::string_view(d_->typeName);
    }

    const std::string& Element::textValue() const
    {
        static const std::string none;
        return d_ != nullptr ? d_->text : none;
    }

    bool Element::hasClass(std::string_view name) const
    {
        if (d_ == nullptr)
            return false;
        const uint64_t h = detail::nameHash(name);
        for (uint64_t c : d_->classes)
            if (c == h)
                return true;
        return false;
    }

    size_t Element::childCount() const { return d_ != nullptr ? d_->children.size() : 0; }

    const Element& Element::childAt(size_t i) const { return d_->children[i]; }

    // ---- the element functions --------------------------------------------------------------------------------

    Element div()
    {
        Element e;
        e.mut();
        return e;
    }

    Element text(std::string content)
    {
        Element e;
        auto& d = e.mut();
        d.kind = ElementKind::text;
        d.text = std::move(content);
        return e;
    }

    Element image(uint32_t imageId)
    {
        Element e;
        auto& d = e.mut();
        d.kind = ElementKind::image;
        d.imageId = imageId;
        return e;
    }

    Element image(const media::Picture& picture) { return image(picture.id()); }

    Element image(media::AnimatedPicture& picture)
    {
        Element e;
        auto& d = e.mut();
        d.kind = ElementKind::image;
        d.anim = &picture;
        d.imageId = picture.id();
        return e;
    }

    Element svg(media::SvgPicture& picture)
    {
        Element e;
        auto& d = e.mut();
        d.kind = ElementKind::svg;
        d.svg = &picture;
        return e;
    }

    Element canvas(PaintFn paint)
    {
        Element e;
        auto& d = e.mut();
        d.kind = ElementKind::canvas;
        d.paint = std::move(paint);
        return e;
    }

    Element spacer() { return div().flex1(); }

    std::string TextInputEvent::utf8() const
    {
        std::string s;
        const uint32_t c = static_cast<uint32_t>(ch);
        if (c < 0x80)
            s.push_back(static_cast<char>(c));
        else if (c < 0x800)
        {
            s.push_back(static_cast<char>(0xC0 | (c >> 6)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        else if (c < 0x10000)
        {
            s.push_back(static_cast<char>(0xE0 | (c >> 12)));
            s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        else if (c < 0x110000)
        {
            s.push_back(static_cast<char>(0xF0 | (c >> 18)));
            s.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        return s;
    }
}
