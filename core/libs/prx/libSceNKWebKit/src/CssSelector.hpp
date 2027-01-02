#pragma once

#include "prx/libSceNKWebKit/src/CssText.hpp"
#include "prx/libSceNKWebKit/src/MarkupNames.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#define NKWEBKIT_CSS_PSEUDO_CLASSES(x) \
    x(Empty, "empty") x(FirstChild, "first-child") x(FirstOfType, "first-of-type") x(LastChild, "last-child") \
    x(LastOfType, "last-of-type") x(OnlyChild, "only-child") x(OnlyOfType, "only-of-type") x(NthChild, "nth-child") \
    x(NthOfType, "nth-of-type") x(NthLastChild, "nth-last-child") x(NthLastOfType, "nth-last-of-type") \
    x(Link, "link") x(Visited, "visited") x(Any, "-webkit-any") x(AnyLink, "any-link") \
    x(AnyLinkDeprecated, "-webkit-any-link") x(Autofill, "autofill") \
    x(AutofillAndObscured, "-webkit-autofill-and-obscured") \
    x(AutofillStrongPassword, "-webkit-autofill-strong-password") \
    x(AutofillStrongPasswordViewable, "-webkit-autofill-strong-password-viewable") x(Hover, "hover") \
    x(Drag, "-webkit-drag") x(Focus, "focus") x(FocusVisible, "focus-visible") x(FocusWithin, "focus-within") \
    x(Active, "active") x(Checked, "checked") x(Enabled, "enabled") x(FullPageMedia, "-webkit-full-page-media") \
    x(Default, "default") x(Disabled, "disabled") x(Is, "is") x(Matches, "matches") x(Where, "where") \
    x(Optional, "optional") x(PlaceholderShown, "placeholder-shown") x(Required, "required") \
    x(ReadOnly, "read-only") x(ReadWrite, "read-write") x(Valid, "valid") x(Invalid, "invalid") \
    x(Indeterminate, "indeterminate") x(Target, "target") x(Lang, "lang") x(Not, "not") x(Root, "root") \
    x(Scope, "scope") x(RelativeScope, "") x(WindowInactive, "window-inactive") x(CornerPresent, "corner-present") \
    x(Decrement, "decrement") x(Increment, "increment") x(Has, "has") x(Horizontal, "horizontal") \
    x(Vertical, "vertical") x(Start, "start") x(End, "end") x(DoubleButton, "double-button") \
    x(SingleButton, "single-button") x(NoButton, "no-button") x(FullScreen, "-webkit-full-screen") \
    x(FullScreenDocument, "-webkit-full-screen-document") x(FullScreenAncestor, "-webkit-full-screen-ancestor") \
    x(AnimatingFullScreenTransition, "-webkit-animating-full-screen-transition") \
    x(FullScreenControlsHidden, "-webkit-full-screen-controls-hidden") x(InRange, "in-range") \
    x(OutOfRange, "out-of-range") x(Future, "future") x(Past, "past") x(Playing, "playing") x(Paused, "paused") \
    x(Seeking, "seeking") x(Buffering, "buffering") x(Stalled, "stalled") x(Muted, "muted") \
    x(VolumeLocked, "volume-locked") x(Dir, "dir") x(Role, "role") x(Host, "host") x(Defined, "defined") \
    x(ModalDialog, "-internal-modal-dialog")

#define NKWEBKIT_CSS_PSEUDO_ELEMENTS(x) \
    x(After, "after") x(Backdrop, "backdrop") x(Before, "before") x(Cue, "cue") x(FirstLetter, "first-letter") \
    x(FirstLine, "first-line") x(Highlight, "highlight") x(Marker, "marker") x(Part, "part") \
    x(Resizer, "-webkit-resizer") x(Scrollbar, "-webkit-scrollbar") \
    x(ScrollbarButton, "-webkit-scrollbar-button") x(ScrollbarCorner, "-webkit-scrollbar-corner") \
    x(ScrollbarThumb, "-webkit-scrollbar-thumb") x(ScrollbarTrack, "-webkit-scrollbar-track") \
    x(ScrollbarTrackPiece, "-webkit-scrollbar-track-piece") x(Selection, "selection") x(Slotted, "slotted")

namespace NKWebKit::Css {

#define NKWEBKIT_CSS_PSEUDO(identifier, name) identifier,

enum class PseudoClassType : std::uint8_t { Unknown, NKWEBKIT_CSS_PSEUDO_CLASSES(NKWEBKIT_CSS_PSEUDO) };

enum class PseudoElementType : std::uint8_t {
    Unknown,
    NKWEBKIT_CSS_PSEUDO_ELEMENTS(NKWEBKIT_CSS_PSEUDO)
    WebkitCustom,
    WebkitCustomLegacyPrefixed
};

#undef NKWEBKIT_CSS_PSEUDO

enum class MatchType : std::uint8_t {
    Unknown,
    Tag,
    Id,
    Class,
    Exact,
    Set,
    List,
    Hyphen,
    PseudoClass,
    PseudoElement,
    Contain,
    Begin,
    End
};

enum class RelationType : std::uint8_t {
    Subselector,
    DescendantSpace,
    Child,
    DirectAdjacent,
    IndirectAdjacent,
    ShadowDescendant,
    ShadowPartDescendant,
    ShadowSlotted
};

class SelectorList;

class Selector {
public:
    Selector() = default;
    explicit Selector(MatchType kind) : match(static_cast<unsigned>(kind)) {}
    explicit Selector(PseudoClassType type) : match(static_cast<unsigned>(MatchType::PseudoClass)), pseudoType(static_cast<unsigned>(type)) {}
    explicit Selector(PseudoElementType type) : match(static_cast<unsigned>(MatchType::PseudoElement)), pseudoType(static_cast<unsigned>(type)) {}
    explicit Selector(const Markup::Name& tag);
    Selector(const Selector& other);
    Selector(Selector&& other) noexcept;
    ~Selector();
    Selector& operator=(Selector other) noexcept;

    MatchType Match() const { return static_cast<MatchType>(match); }
    void SetMatch(MatchType kind) { match = static_cast<unsigned>(kind); }
    RelationType Relation() const { return static_cast<RelationType>(relation); }
    void SetRelation(RelationType kind) { relation = static_cast<unsigned>(kind); }
    bool Is(PseudoClassType type) const { return Match() == MatchType::PseudoClass && pseudoType == static_cast<unsigned>(type); }
    bool Is(PseudoElementType type) const { return Match() == MatchType::PseudoElement && pseudoType == static_cast<unsigned>(type); }
    PseudoClassType PseudoClass() const { return Match() == MatchType::PseudoClass ? static_cast<PseudoClassType>(pseudoType) : PseudoClassType::Unknown; }
    PseudoElementType PseudoElement() const { return Match() == MatchType::PseudoElement ? static_cast<PseudoElementType>(pseudoType) : PseudoElementType::Unknown; }
    void SetPseudoElement(PseudoElementType type) { pseudoType = static_cast<unsigned>(type); }

    const WebCore::QualifiedNameImpl& Tag() const;
    WtfAbi::StringImpl* TagLowercaseLocalName() const;
    WtfAbi::StringImpl* Value() const { return hasRareData ? data.rare->value.impl : data.value; }
    const Markup::Name& Attribute() const { return data.rare->attribute; }
    WtfAbi::StringImpl* AttributeLowercaseLocalName() const { return data.rare->attributeCanonicalLocalName.impl; }
    bool IgnoresValueCase() const { return ignoresValueCase; }
    const WtfAbi::Vector<WtfAbi::String>* Arguments() const { return hasRareData ? data.rare->argumentList.get() : nullptr; }
    const SelectorList* Selectors() const { return hasRareData ? data.rare->selectorList.get() : nullptr; }
    int NthStep() const { return data.rare->nthStep; }
    int NthOffset() const { return data.rare->nthOffset; }
    bool MatchesNth(int count) const;

    void SetValue(const WtfAbi::String& value, bool matchesLowercase = false);
    void SetAttribute(const Markup::Name& name, bool matchesLowercase, bool ignoresCase);
    void SetNth(int step, int offset);
    void SetArguments(const std::vector<WtfAbi::String>& arguments);
    void SetSelectors(SelectorList selectors);

    const Selector* Next() const { return isLastInHistory ? nullptr : this + 1; }


private:
    friend class SelectorList;

    struct RareData {
        unsigned refCount{1};
        WtfAbi::String value;
        int nthStep{0};
        int nthOffset{0};
        Markup::Name attribute;
        WtfAbi::String attributeCanonicalLocalName;
        std::unique_ptr<WtfAbi::Vector<WtfAbi::String>> argumentList;
        std::unique_ptr<SelectorList> selectorList;
    };

    struct NameWithCase {
        unsigned refCount{1};
        Markup::Name originalName;
        WtfAbi::String lowercaseLocalName;
    };

    void swap(Selector& other) noexcept;
    RareData& rareData();

    std::uint32_t relation : 4 {static_cast<unsigned>(RelationType::DescendantSpace)};
    std::uint32_t match : 4 {0};
    std::uint32_t pseudoType : 8 {0};
    std::uint32_t isLastInList : 1 {0};
    std::uint32_t isLastInHistory : 1 {1};
    std::uint32_t hasRareData : 1 {0};
    std::uint32_t hasNameWithCase : 1 {0};
    std::uint32_t ignoresValueCase : 1 {0};
    union {
        WtfAbi::StringImpl* value;
        WebCore::QualifiedNameImpl* tag;
        RareData* rare;
        NameWithCase* nameWithCase;
    } data{nullptr};
};

static_assert(sizeof(Selector) == 16);

using SelectorHistory = std::vector<Selector>;

class SelectorList {
public:
    SelectorList() = default;
    explicit SelectorList(std::vector<SelectorHistory> histories);
    SelectorList(const SelectorList& other);
    SelectorList(SelectorList&& other) noexcept = default;
    SelectorList& operator=(SelectorList other) noexcept { std::swap(selectors, other.selectors); return *this; }

    const Selector* First() const { return selectors.get(); }
    static const Selector* NextInList(const Selector* selector);
    bool IsEmpty() const { return !selectors; }

private:
    std::size_t count() const;

    std::unique_ptr<Selector[]> selectors;
};

static_assert(sizeof(SelectorList) == 8);

PseudoElementType PseudoElementOf(const TextView& name, bool isHighlightEnabled);
Selector PseudoClassSelectorOf(const TextView& name);
Selector PseudoElementSelectorOf(const TextView& name, bool isHighlightEnabled);

}
