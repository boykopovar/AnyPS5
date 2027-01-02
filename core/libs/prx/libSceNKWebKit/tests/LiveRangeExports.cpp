#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/LibraryHeap.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <new>
#include <optional>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace NKWebKit;
using Dom::ContainerNode;
using Dom::Document;
using Dom::Element;
using Dom::LiveRangeRef;
using Dom::Node;
using Dom::Ref;
using Dom::TreeSpan;
using WebCoreAbi::ExceptionOrVoid;
using WebCoreAbi::LiveRange;
using WebCoreAbi::NodeRefCountIncrement;
using WtfAbi::String;

constexpr int IndexSizeError = 0;
constexpr int WrongDocumentError = 2;
constexpr int NotFoundError = 5;
constexpr int InvalidNodeTypeError = 20;
constexpr int FirstErrorResult = 100;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Live range check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template <typename TException, typename TFunction>
std::string MessageOf(TFunction function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const TException& error) {
        return error.what();
    }
    Require(false, location);
    return {};
}

bool Failed(const ExceptionOrVoid& result, int code) {
    return !result.hasValue && result.exception.code == code && !result.exception.message;
}

template <typename TNumber>
int NumberIn(const WebCoreAbi::ExceptionOrNumber<TNumber>& result) {
    if (result.hasValue) return result.value;
    Require(!result.exception.message);
    return FirstErrorResult + result.exception.code;
}

std::int32_t CountOf(const Node& node) {
    return static_cast<std::int32_t>(node.refCountAndParentBit) / static_cast<std::int32_t>(NodeRefCountIncrement);
}

LiveRangeRef NewRange(Node* start, unsigned startOffset, Node* end, unsigned endOffset) {
    const TreeSpan span{{Ref<Node>(start), startOffset}, {Ref<Node>(end), endOffset}};
    return _ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE(&span);
}

bool Covers(const LiveRangeRef& range, const Node* start, unsigned startOffset, const Node* end, unsigned endOffset, std::source_location location = std::source_location::current()) {
    const LiveRange* self = range.Get();
    const bool isCollapsed = start == end && startOffset == endOffset;
    if (self->vtable->startContainer(self) == start && self->vtable->startOffset(self) == startOffset && self->vtable->endContainer(self) == end
        && self->vtable->endOffset(self) == endOffset && self->vtable->collapsed(self) == isCollapsed && self->vtable->isLiveRange(self)) return true;
    std::fprintf(stderr, "line %u: offsets %u and %u\n", static_cast<unsigned>(location.line()), self->start.point.offset, self->end.point.offset);
    return false;
}

String TextOf(const LiveRangeRef& range) {
    return _ZNK7WebCore5Range8toStringEv(range.Get());
}

bool HasText(const LiveRangeRef& range, std::u16string_view text, bool is8Bit = true) {
    const String string = TextOf(range);
    return Dom::UnitsOf(string.impl) == text && WtfAbi::ViewOf(string.impl).is8Bit == is8Bit;
}

struct Paragraphs {
    Ref<Document> document = Html::ParseDocument(u"<!doctype html><div><p>abcd<i>ef</i></p><!--c--><p>ghij</p></div>", false);
    Node* doctype = document->firstChild;
    Element* div = Dom::As<Element>(Dom::BodyOf(*document)->firstChild);
    Element* first = Dom::As<Element>(div->firstChild);
    Node* text = first->firstChild;
    Element* italic = Dom::As<Element>(text->next);
    Node* italicText = italic->firstChild;
    Node* comment = first->next;
    Element* second = Dom::As<Element>(comment->next);
    Node* lastText = second->firstChild;
};

void TestLifetime() {
    const Paragraphs page;
    Document* document = page.document.Get();
    const std::int32_t documentCount = CountOf(*document);
    const std::int32_t textCount = CountOf(*page.text);
    {
        const LiveRangeRef range = _ZN7WebCore5Range6createERNS_8DocumentE(document);
        const LiveRangeRef other = _ZN7WebCore8Document11createRangeEv(document);
        Require(range.Get() != other.Get() && Covers(range, document, 0, document, 0) && Covers(other, document, 0, document, 0));
        Require(range->refCount == 1 && range->ownerDocument.Get() == document && !range->isAssociatedWithSelection);
        Require(CountOf(*document) == documentCount + 6 && document->ranges.KeyCount() == 2);

        const LiveRangeRef inText = NewRange(page.text, 1, page.text, 3);
        const LiveRangeRef copy = _ZNK7WebCore5Range10cloneRangeEv(inText.Get());
        Require(copy.Get() != inText.Get() && Covers(copy, page.text, 1, page.text, 3) && CountOf(*page.text) == textCount + 4);
        _ZN7WebCore5Range8collapseEb(copy.Get(), true);
        Require(Covers(copy, page.text, 1, page.text, 1) && Covers(inText, page.text, 1, page.text, 3));
        ++copy->refCount;
        {
            const LiveRangeRef second(*copy);
        }
        Require(copy->refCount == 1 && document->ranges.KeyCount() == 4);
    }
    Require(!document->ranges.KeyCount() && CountOf(*page.text) == textCount && CountOf(*document) == documentCount);

    using Destructor = void (APS5_VABI*)(LiveRange*);
    for (const Destructor destroy : {&_ZN7WebCore5RangeD1Ev, &_ZN7WebCore5RangeD2Ev}) {
        alignas(LiveRange) unsigned char storage[sizeof(LiveRange)];
        const LiveRangeRef source = NewRange(page.text, 1, page.text, 2);
        auto* range = new (storage) LiveRange{source->vtable, 1, source->ownerDocument, source->start, source->end};
        document->ranges.Add(range);
        destroy(range);
        Require(document->ranges.KeyCount() == 1);
    }
    Require(!document->ranges.KeyCount() && CountOf(*page.text) == textCount && CountOf(*document) == documentCount);
}

void TestNothingIsLeft() {
    if constexpr (!InspectorTest::CanCountLibraryHeap) return;
    Require(InspectorTest::CountLibraryHeap());
    const auto countAfterUse = [] {
        {
            const Paragraphs page;
            std::vector<LiveRangeRef> ranges;
            for (unsigned count = 0; count < 20; ++count) ranges.push_back(NewRange(page.text, count % 4, page.lastText, 2));
            Require(page.document->ranges.KeyCount() == ranges.size());
        }
        return InspectorTest::LibraryAllocationCount();
    };
    const std::size_t count = countAfterUse();
    Require(countAfterUse() == count && countAfterUse() == count);
}

void TestManyRanges() {
    const Paragraphs page;
    std::vector<LiveRangeRef> ranges;
    while (ranges.size() < 1000) ranges.push_back(NewRange(page.text, 1, page.lastText, 2));
    while (ranges.size() > 500) ranges.pop_back();
    Require(page.document->ranges.KeyCount() == ranges.size());
    for (const LiveRangeRef& range : ranges) Require(page.document->ranges.Find(range.Get()));
    Dom::ParserRemoveChild(*page.div, *page.first);
    for (const LiveRangeRef& range : ranges) Require(Covers(range, page.div, 0, page.lastText, 2));
}

void TestDocumentOnlyARangeHolds() {
    std::optional<LiveRangeRef> range;
    {
        const Paragraphs page;
        range.emplace(NewRange(page.text, 1, page.lastText, 2));
    }
    Document* document = (*range)->ownerDocument.Get();
    Require(CountOf(*document) == 1 && HasText(*range, u"bcdefgh"));
    Require(_ZNK7WebCore5Range14intersectsNodeERNS_4NodeE(range->Get(), document));
    WebCoreAbi::DefaultWeakPtrImpl* pointer = Dom::CreateWeakPointer(*document);
    range.reset();
    Require(!pointer->ptr);
    WebCoreAbi::ReleaseWeakImpl(pointer);
}

void TestSettingPositions() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.lastText, 3);
    LiveRange* self = range.Get();
    Require(Covers(range, page.text, 1, page.lastText, 3));
    Require(_ZN7WebCore5Range14setStartBeforeERNS_4NodeE(self, page.italic).hasValue && Covers(range, page.first, 1, page.lastText, 3));
    Require(range->start.childBefore.Get() == page.text);
    Require(_ZN7WebCore5Range13setStartAfterERNS_4NodeE(self, page.italic).hasValue && Covers(range, page.first, 2, page.lastText, 3));
    Require(range->start.childBefore.Get() == page.italic);
    Require(_ZN7WebCore5Range12setEndBeforeERNS_4NodeE(self, page.second).hasValue && Covers(range, page.first, 2, page.div, 2));
    Require(range->end.childBefore.Get() == page.comment);
    Require(_ZN7WebCore5Range11setEndAfterERNS_4NodeE(self, page.second).hasValue && Covers(range, page.first, 2, page.div, 3));
    Require(_ZN7WebCore5Range12setEndBeforeERNS_4NodeE(self, page.text).hasValue && Covers(range, page.first, 0, page.first, 0));
    Require(!range->start.childBefore && !range->end.childBefore);
    Require(_ZN7WebCore5Range13setStartAfterERNS_4NodeE(self, page.second).hasValue && Covers(range, page.div, 3, page.div, 3));
    Require(_ZN7WebCore5Range10selectNodeERNS_4NodeE(self, page.comment).hasValue && Covers(range, page.div, 1, page.div, 2));
    Require(_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(self, page.first).hasValue && Covers(range, page.first, 0, page.first, 2));
    Require(!range->start.childBefore && range->end.childBefore.Get() == page.italic);
    Require(_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(self, page.comment).hasValue && Covers(range, page.comment, 0, page.comment, 1));
    _ZN7WebCore5Range8collapseEb(self, false);
    Require(Covers(range, page.comment, 1, page.comment, 1));

    Require(Covers(NewRange(page.text, 5, page.lastText, 2), page.document.Get(), 0, page.lastText, 2));
    Require(Covers(NewRange(page.text, 2, page.first, 3), page.text, 2, page.text, 2));
    Require(Covers(NewRange(page.lastText, 2, page.text, 1), page.text, 1, page.text, 1));
    Require(Covers(NewRange(page.text, 4, page.div, 3), page.text, 4, page.div, 3));
}

void TestErrors() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.lastText, 3);
    LiveRange* self = range.Get();
    Document* document = page.document.Get();
    Require(Failed(_ZN7WebCore5Range14setStartBeforeERNS_4NodeE(self, document), InvalidNodeTypeError));
    Require(Failed(_ZN7WebCore5Range13setStartAfterERNS_4NodeE(self, document), InvalidNodeTypeError));
    Require(Failed(_ZN7WebCore5Range12setEndBeforeERNS_4NodeE(self, document), InvalidNodeTypeError));
    Require(Failed(_ZN7WebCore5Range11setEndAfterERNS_4NodeE(self, document), InvalidNodeTypeError));
    Require(Failed(_ZN7WebCore5Range10selectNodeERNS_4NodeE(self, document), InvalidNodeTypeError));
    Require(Failed(_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(self, page.doctype), InvalidNodeTypeError));
    Require(Covers(range, page.text, 1, page.lastText, 3));
    Require(!_ZN7WebCore22makeRangeSelectingNodeERNS_4NodeE(document) && _ZN7WebCore5Range10selectNodeERNS_4NodeE(self, page.doctype).hasValue);
    Require(Covers(range, document, 0, document, 1));
}

void TestOtherDocuments() {
    const Paragraphs page;
    const Paragraphs other;
    const LiveRangeRef range = NewRange(page.text, 1, page.text, 2);
    const auto isOnlyIn = [&](const Paragraphs& expected, const Paragraphs& empty) {
        return range->ownerDocument.Get() == expected.document.Get() && expected.document->ranges.KeyCount() == 1 && !empty.document->ranges.KeyCount();
    };
    Require(isOnlyIn(page, other));
    Require(_ZN7WebCore5Range13setStartAfterERNS_4NodeE(range.Get(), other.text).hasValue && Covers(range, other.first, 1, other.first, 1) && isOnlyIn(other, page));
    Require(_ZN7WebCore5Range12setEndBeforeERNS_4NodeE(range.Get(), page.italic).hasValue && Covers(range, page.first, 1, page.first, 1) && isOnlyIn(page, other));
    Require(_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(range.Get(), other.div).hasValue && Covers(range, other.div, 0, other.div, 3) && isOnlyIn(other, page));

    const LiveRangeRef mixed = NewRange(page.text, 1, other.text, 2);
    Require(Covers(mixed, other.text, 2, other.text, 2) && mixed->ownerDocument.Get() == other.document.Get() && !page.document->ranges.KeyCount());
}

void TestComparisons() {
    const Paragraphs page;
    const Paragraphs other;
    const Ref<Dom::CharacterData> loose = Dom::CreateTextNode(*page.document, WtfAbi::MakeString(u"x"));
    const LiveRangeRef range = NewRange(page.text, 2, page.lastText, 2);
    const auto order = [&](Node* node, unsigned offset) { return NumberIn(_ZNK7WebCore5Range12comparePointERNS_4NodeEj(range.Get(), node, offset)); };
    Require(order(page.text, 1) == -1 && order(page.text, 2) == 0 && order(page.italic, 0) == 0 && order(page.lastText, 2) == 0 && order(page.lastText, 3) == 1);
    Require(order(page.div, 0) == -1 && order(page.div, 1) == 0 && order(page.div, 2) == 0 && order(page.div, 3) == 1);
    Require(order(page.text, 9) == FirstErrorResult + IndexSizeError && order(page.div, 4) == FirstErrorResult + IndexSizeError);
    Require(order(page.doctype, 0) == FirstErrorResult + InvalidNodeTypeError && order(other.doctype, 0) == FirstErrorResult + WrongDocumentError);
    Require(order(other.text, 9) == FirstErrorResult + WrongDocumentError && order(other.text, 0) == FirstErrorResult + WrongDocumentError);
    Require(order(loose.Get(), 0) == FirstErrorResult + WrongDocumentError && order(loose.Get(), 9) == FirstErrorResult + WrongDocumentError);

    const auto contains = [&](Node* node, unsigned offset) { return NumberIn(_ZN7WebCore5Range14isPointInRangeERNS_4NodeEj(range.Get(), node, offset)); };
    Require(contains(page.text, 1) == 0 && contains(page.text, 2) == 1 && contains(page.comment, 0) == 1 && contains(page.lastText, 2) == 1 && contains(page.lastText, 3) == 0);
    Require(contains(page.text, 9) == FirstErrorResult + IndexSizeError && contains(page.doctype, 0) == FirstErrorResult + InvalidNodeTypeError);
    Require(contains(other.text, 9) == 0 && contains(other.text, 0) == 0 && contains(loose.Get(), 0) == 0 && contains(loose.Get(), 9) == 0);

    const auto position = [&](Node* node) { return NumberIn(_ZNK7WebCore5Range11compareNodeERNS_4NodeE(range.Get(), node)); };
    Require(position(page.first) == 0 && position(page.second) == 1 && position(page.div) == 2 && position(page.comment) == 3 && position(page.italicText) == 3);
    Require(position(other.comment) == 0 && position(loose.Get()) == 0 && position(page.document.Get()) == FirstErrorResult + NotFoundError);

    const auto intersects = [](const LiveRangeRef& with, Node* node) { return _ZNK7WebCore5Range14intersectsNodeERNS_4NodeE(with.Get(), node); };
    Require(intersects(range, page.text) && intersects(range, page.italic) && intersects(range, page.document.Get()));
    Require(!intersects(range, other.italic) && !intersects(range, other.document.Get()) && !intersects(range, loose.Get()));
    const LiveRangeRef middle = NewRange(page.div, 1, page.div, 2);
    Require(!intersects(middle, page.first) && intersects(middle, page.comment) && !intersects(middle, page.second));

    const LiveRangeRef inLoose = NewRange(loose.Get(), 0, loose.Get(), 1);
    Require(NumberIn(_ZNK7WebCore5Range11compareNodeERNS_4NodeE(inLoose.Get(), page.comment)) == FirstErrorResult + WrongDocumentError);
    Require(NumberIn(_ZNK7WebCore5Range12comparePointERNS_4NodeEj(inLoose.Get(), loose.Get(), 1)) == 0);
}

void TestText() {
    const Paragraphs page;
    Require(HasText(NewRange(page.text, 1, page.text, 3), u"bc") && HasText(NewRange(page.text, 1, page.lastText, 3), u"bcdefghi"));
    Require(HasText(NewRange(page.div, 0, page.div, 3), u"abcdefghij") && HasText(NewRange(page.div, 1, page.div, 2), u""));
    Require(HasText(NewRange(page.first, 1, page.second, 0), u"ef") && HasText(NewRange(page.first, 2, page.lastText, 2), u"gh"));
    Require(HasText(NewRange(page.comment, 0, page.comment, 1), u"") && HasText(NewRange(page.text, 4, page.italic, 0), u""));

    const Ref<Document> wide = Html::ParseDocument(u"<p>a\u00e9<b>\u4e00\u00ff</b>z</p>", false);
    Node* narrowText = Dom::BodyOf(*wide)->firstChild;
    narrowText = Dom::FirstChild(*narrowText);
    Node* wideText = Dom::FirstChild(*narrowText->next);
    Node* lastText = narrowText->next->next;
    Require(HasText(NewRange(narrowText, 0, lastText, 1), u"a\u00e9\u4e00\u00ffz", false) && HasText(NewRange(narrowText, 1, wideText, 0), u"\u00e9"));
    Require(HasText(NewRange(wideText, 1, lastText, 1), u"\u00ffz") && HasText(NewRange(wideText, 0, wideText, 1), u"\u4e00", false));
}

void TestStaleOffsets() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.text, 3);
    range->start.point.offset = 9;
    range->end.point.offset = 0xffffffffu;
    Require(HasText(range, u""));
    range->start.point.offset = 2;
    Require(HasText(range, u"cd"));
    range->start.point.offset = 3;
    range->end.point.offset = 1;
    Require(HasText(range, u"d") && NumberIn(_ZNK7WebCore5Range12comparePointERNS_4NodeEj(range.Get(), page.text, 3)) == 0);
}

void TestRemovedNodes() {
    const Paragraphs page;
    const Ref<Node> keptText(page.text);
    const Ref<Node> keptItalic(page.italic);
    const Ref<Node> keptFirst(page.first);
    const LiveRangeRef inside = NewRange(page.text, 2, page.italicText, 1);
    const LiveRangeRef behind = NewRange(page.first, 2, page.first, 2);
    const LiveRangeRef around = NewRange(page.div, 1, page.div, 3);
    Dom::ParserRemoveChild(*page.first, *page.italic);
    Require(Covers(inside, page.text, 2, page.first, 1) && inside->end.childBefore.Get() == page.text);
    Require(Covers(behind, page.first, 1, page.first, 1) && behind->start.childBefore.Get() == page.text);
    Dom::ParserRemoveChild(*page.first, *page.text);
    Require(Covers(inside, page.first, 0, page.first, 0) && !inside->end.childBefore && Covers(behind, page.first, 0, page.first, 0));
    Dom::ParserRemoveChild(*page.div, *page.first);
    Require(Covers(inside, page.div, 0, page.div, 0) && Covers(around, page.div, 0, page.div, 3));
    Require(!around->start.childBefore && around->end.childBefore.Get() == page.second);

    const LiveRangeRef detached = NewRange(page.first, 0, page.first, 0);
    const LiveRangeRef deep = NewRange(page.lastText, 1, page.lastText, 2);
    const LiveRangeRef outside = NewRange(page.document.Get(), 1, page.document.Get(), 2);
    Dom::TakeAllChildrenFrom(*page.first, *page.div);
    Require(Covers(around, page.div, 0, page.div, 0) && !around->end.childBefore && Covers(deep, page.div, 0, page.div, 0));
    Require(Covers(detached, page.first, 0, page.first, 0) && Covers(outside, page.document.Get(), 1, page.document.Get(), 2));
    Require(Dom::FirstChild(*page.first) == page.comment && page.comment->next == page.second);
}

void TestRemovedNodesAroundACollapsedRange() {
    const Paragraphs page;
    const LiveRangeRef atStart = NewRange(page.div, 1, page.div, 3);
    const LiveRangeRef atEnd = NewRange(page.div, 1, page.div, 3);
    _ZN7WebCore5Range8collapseEb(atStart.Get(), true);
    _ZN7WebCore5Range8collapseEb(atEnd.Get(), false);
    Dom::ParserRemoveChild(*page.div, *page.first);
    Require(Covers(atStart, page.div, 0, page.div, 0) && Covers(atEnd, page.div, 3, page.div, 3));
}

void TestParserInsertions() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 2, page.div, 1);
    const Ref<Dom::CharacterData> inserted = Dom::CreateTextNode(*page.document, WtfAbi::MakeString(u"new"));
    Dom::ParserInsertBefore(*page.div, *inserted, *page.first);
    Dom::ParserAppendData(*Dom::As<Dom::CharacterData>(page.text), WtfAbi::MakeString(u"xy"));
    Require(Covers(range, page.text, 2, page.div, 1) && range->end.childBefore.Get() == page.first);
}

void TestDetachedTreesOfAnotherDocument() {
    const Paragraphs page;
    const Paragraphs other;
    const Ref<Node> kept(page.first);
    Dom::ParserRemoveChild(*page.div, *page.first);
    const LiveRangeRef moved = NewRange(page.text, 1, page.italicText, 1);
    const LiveRangeRef selected = NewRange(page.first, 0, page.first, 2);
    const LiveRangeRef staying = NewRange(page.second, 0, page.second, 1);
    const std::int32_t count = CountOf(*page.document);
    Dom::ParserAppendChild(*other.div, *page.first);
    Require(Covers(moved, page.text, 1, page.italicText, 1) && Covers(selected, page.first, 0, page.first, 2) && Covers(staying, page.second, 0, page.second, 1));
    Require(moved->ownerDocument.Get() == other.document.Get() && selected->ownerDocument.Get() == other.document.Get());
    Require(staying->ownerDocument.Get() == page.document.Get() && CountOf(*page.document) == count - 2);
    Require(page.document->ranges.KeyCount() == 1 && other.document->ranges.KeyCount() == 2);
    Require(NumberIn(_ZNK7WebCore5Range12comparePointERNS_4NodeEj(moved.Get(), other.text, 0)) == -1);
}

void TestSimpleRanges() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.lastText, 3);
    const std::int32_t count = CountOf(*page.text);
    const auto matches = [&](const TreeSpan& span) {
        return span.start.container.Get() == page.text && span.start.offset == 1 && span.end.container.Get() == page.lastText && span.end.offset == 3;
    };
    {
        const TreeSpan span = _ZN7WebCore15makeSimpleRangeERKNS_5RangeE(range.Get());
        const std::optional<TreeSpan> optional = _ZN7WebCore15makeSimpleRangeEPKNS_5RangeE(range.Get());
        Require(matches(span) && optional && matches(*optional) && CountOf(*page.text) == count + 2);
        Require(!_ZN7WebCore15makeSimpleRangeEPKNS_5RangeE(nullptr));
    }
    const std::optional<TreeSpan> selected = _ZN7WebCore22makeRangeSelectingNodeERNS_4NodeE(page.comment);
    Require(selected->start.container.Get() == page.div && selected->start.offset == 1 && selected->end.container.Get() == page.div && selected->end.offset == 2);
    Require(CountOf(*page.text) == count);
}

void TestSelections() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.lastText, 3);
    range->isAssociatedWithSelection = 2;
    Require(Failed(_ZN7WebCore5Range10selectNodeERNS_4NodeE(range.Get(), page.document.Get()), InvalidNodeTypeError));
    Require(Covers(range, page.text, 1, page.lastText, 3) && HasText(range, u"bcdefghi"));
    const LiveRangeRef copy = _ZNK7WebCore5Range10cloneRangeEv(range.Get());
    Require(!copy->isAssociatedWithSelection && Covers(copy, page.text, 1, page.lastText, 3));
    range->isAssociatedWithSelection = 0;
}

void TestDeepTrees() {
    constexpr int Depth = 100000;
    const Ref<Document> document = Html::ParseDocument(u"<body>", false);
    const Markup::Name& name = Markup::NameForNode(Dom::ElementName::HTML_div);
    const Ref<Element> root = Dom::CreateElement(*document, name);
    Element* parent = root.Get();
    for (int depth = 1; depth < Depth; ++depth) {
        const Ref<Element> child = Dom::CreateElement(*document, name);
        Dom::ParserAppendChild(*parent, *child);
        parent = child.Get();
    }
    const Ref<Dom::CharacterData> text = Dom::CreateTextNode(*document, WtfAbi::MakeString(u"deep"));
    Dom::ParserAppendChild(*parent, *text);
    const LiveRangeRef range = NewRange(root.Get(), 0, text.Get(), 3);
    Require(Covers(range, root.Get(), 0, text.Get(), 3) && HasText(range, u"dee"));
    Require(NumberIn(_ZNK7WebCore5Range12comparePointERNS_4NodeEj(range.Get(), parent, 1)) == 1);
    Dom::ParserAppendChild(*Dom::BodyOf(*document), *root);
    Dom::ParserRemoveChild(*Dom::BodyOf(*document), *root);
    Require(Covers(range, Dom::BodyOf(*document), 0, Dom::BodyOf(*document), 0));
}

void TestInvalidPointers() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.text, 2);
    const LiveRange* self = range.Get();
    MessageOf<std::invalid_argument>([] { _ZN7WebCore8Document11createRangeEv(nullptr); });
    MessageOf<std::invalid_argument>([] { _ZN7WebCore5Range8collapseEb(nullptr, true); });
    MessageOf<std::invalid_argument>([] { _ZNK7WebCore5Range8toStringEv(reinterpret_cast<const LiveRange*>(std::uintptr_t{8})); });
    MessageOf<std::invalid_argument>([&] { _ZNK7WebCore5Range14intersectsNodeERNS_4NodeE(self, nullptr); });
    MessageOf<std::invalid_argument>([] { _ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE(nullptr); });
    const TreeSpan withoutEnd{{Ref<Node>(page.text), 1}, {}};
    const TreeSpan withoutStart{{}, {Ref<Node>(page.text), 1}};
    MessageOf<std::invalid_argument>([&] { _ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE(&withoutEnd); });
    MessageOf<std::invalid_argument>([&] { _ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE(&withoutStart); });
    Require(page.document->ranges.KeyCount() == 1 && Covers(range, page.text, 1, page.text, 2));
}

std::set<std::string> StopsOf(const Paragraphs& page, LiveRange* self) {
    Document* document = page.document.Get();
    Node* node = page.text;
    const TreeSpan span{{Ref<Node>(node), 1}, {Ref<Node>(node), 2}};
    std::set<std::string> names;
    const auto stop = [&](auto function, auto... arguments) { names.insert(MessageOf<std::runtime_error>([&] { function(arguments...); })); };
    stop(_ZN7WebCore5Range6createERNS_8DocumentE, document);
    stop(_ZN7WebCore8Document11createRangeEv, document);
    stop(_ZNK7WebCore5Range10cloneRangeEv, self);
    stop(_ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE, &span);
    stop(_ZN7WebCore5RangeD1Ev, self);
    stop(_ZN7WebCore5RangeD2Ev, self);
    stop(_ZN7WebCore5Range14setStartBeforeERNS_4NodeE, self, node);
    stop(_ZN7WebCore5Range13setStartAfterERNS_4NodeE, self, node);
    stop(_ZN7WebCore5Range12setEndBeforeERNS_4NodeE, self, node);
    stop(_ZN7WebCore5Range11setEndAfterERNS_4NodeE, self, node);
    stop(_ZN7WebCore5Range10selectNodeERNS_4NodeE, self, node);
    stop(_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE, self, node);
    stop(_ZN7WebCore5Range8collapseEb, self, true);
    stop(_ZN7WebCore5Range14isPointInRangeERNS_4NodeEj, self, node, 1u);
    stop(_ZNK7WebCore5Range12comparePointERNS_4NodeEj, self, node, 1u);
    stop(_ZNK7WebCore5Range11compareNodeERNS_4NodeE, self, node);
    stop(_ZNK7WebCore5Range14intersectsNodeERNS_4NodeE, self, node);
    stop(_ZNK7WebCore5Range8toStringEv, self);
    stop(_ZN7WebCore15makeSimpleRangeERKNS_5RangeE, self);
    stop(_ZN7WebCore15makeSimpleRangeEPKNS_5RangeE, self);
    stop(_ZN7WebCore22makeRangeSelectingNodeERNS_4NodeE, node);
    return names;
}

void TestOtherWebKits() {
    const Paragraphs page;
    const LiveRangeRef range = NewRange(page.text, 1, page.text, 2);
    LiveRange* self = range.Get();
    for (const std::uint32_t version : {1u, 0x03200001u, 0x05500001u, 0x05ffffffu, 0x09000000u, 0x11000001u, 0xffffffffu}) {
        ProgramSdkVersion::Set(version);
        const std::set<std::string> names = StopsOf(page, self);
        Require(names.size() == 21 && std::ranges::all_of(names, [](const std::string& name) { return name.ends_with(" not implemented"); }));
        Require(MessageOf<std::runtime_error>([&] { _ZN7WebCore15makeSimpleRangeEPKNS_5RangeE(nullptr); }) == "_ZN7WebCore15makeSimpleRangeEPKNS_5RangeE not implemented");
    }
    for (const std::uint32_t version : {0x08600001u, 0u, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(HasText(range, u"b"));
    }
}

std::vector<Document*> AllDocuments() {
    using Traits = Dom::DocumentsMapTraits;
    const auto range = _ZN7WebCore8Document12allDocumentsEv();
    std::vector<Document*> documents;
    for (const auto* entry = range.begin.position; entry != range.end.position; ++entry)
        if (!Traits::IsEmpty(*entry) && !Traits::IsDeleted(*entry)) documents.push_back(entry->document);
    return documents;
}

void APS5_VABI StopAfterTurns(void* context) {
    int& turns = *static_cast<int*>(context);
    if (--turns) WKRunLoopCallOnMainThread(&StopAfterTurns, context);
    else WKRunLoopStopMain();
}

void RunUntilIdle() {
    int turns = 100;
    WKRunLoopCallOnMainThread(&StopAfterTurns, &turns);
    WKRunLoopRunMain();
}

void Load(const void* page, const char* html) {
    const void* markup = WKStringCreateWithUTF8CString(html);
    const void* address = WKURLCreateWithUTF8CString("https://example.test/a");
    WKPageLoadHTMLString(page, markup, address);
    WKRelease(address);
    WKRelease(markup);
    RunUntilIdle();
}

LiveRangeRef RangeOnLoadedPage() {
    const void* configuration = WKPageConfigurationCreate();
    const void* context = WKContextCreate();
    WKPageConfigurationSetContext(configuration, context);
    const void* view = WKViewCreate(configuration);
    const void* page = WKViewGetPage(view);
    Load(page, "<body><p>first</p>page");
    Require(AllDocuments().size() == 1);
    Document* document = AllDocuments().front();
    LiveRangeRef range = _ZN7WebCore8Document11createRangeEv(document);
    Require(_ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(range.Get(), _ZNK7WebCore8Document4bodyEv(document)).hasValue && HasText(range, u"firstpage"));

    Load(page, "<body>second");
    Require(AllDocuments().size() == 2 && std::ranges::count(AllDocuments(), document) == 1 && HasText(range, u"firstpage"));
    {
        const LiveRangeRef copy = _ZNK7WebCore5Range10cloneRangeEv(range.Get());
        Require(HasText(copy, u"firstpage"));
    }
    WKRelease(view);
    WKRelease(context);
    WKRelease(configuration);
    RunUntilIdle();
    Require(AllDocuments() == std::vector{document} && HasText(range, u"firstpage"));
    return range;
}

void TestPagesThatWereLeft() {
    {
        const LiveRangeRef range = RangeOnLoadedPage();
    }
    Require(AllDocuments().empty());
    static const LiveRangeRef releasedAtExit = RangeOnLoadedPage();
}

}

int main() {
    try {
        ProgramSdkVersion::Set(0x06000000u);
        TestLifetime();
        TestNothingIsLeft();
        TestManyRanges();
        TestDocumentOnlyARangeHolds();
        TestSettingPositions();
        TestErrors();
        TestOtherDocuments();
        TestComparisons();
        TestText();
        TestStaleOffsets();
        TestRemovedNodes();
        TestRemovedNodesAroundACollapsedRange();
        TestParserInsertions();
        TestDetachedTreesOfAnotherDocument();
        TestSimpleRanges();
        TestSelections();
        TestDeepTrees();
        TestInvalidPointers();
        TestOtherWebKits();
        TestPagesThatWereLeft();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    return 0;
}
