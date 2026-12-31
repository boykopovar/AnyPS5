#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using WtfAbi::AtomString;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Table element check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template <typename TException, typename TFunction>
void RequireThrows(TFunction function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

Element* ById(const Document& document, std::string_view id) {
    const AtomString atom{WtfAbi::AtomFrom(id)};
    Element* element = _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document.scope, &atom);
    Require(element != nullptr);
    return element;
}

void TestCellAttributes() {
    struct Case {
        std::u16string_view attributes;
        std::string_view scope;
        unsigned columnSpan;
        unsigned rowSpan;
    };
    constexpr Case cases[] = {
        {u"", "", 1, 1},
        {u"scope=row colspan=2 rowspan=3", "row", 2, 3},
        {u"scope=COL colspan=0 rowspan=0", "col", 1, 0},
        {u"scope=RowGroup colspan=1000 rowspan=65534", "rowgroup", 1000, 65534},
        {u"scope=colgroup colspan=1001 rowspan=65535", "colgroup", 1000, 65534},
        {u"scope=' row' colspan=99999999999 rowspan=99999999999", "", 1000, 65534},
        {u"scope=auto colspan=-2 rowspan=-1", "", 1, 1},
        {u"scope='' colspan='' rowspan=x", "", 1, 1},
        {u"scope=rows colspan=' 7x' rowspan='+4.9'", "", 7, 4},
        {u"scope=ro\u212a colspan=-99999999999 rowspan=-99999999999", "", 1, 1},
    };
    for (const Case& test : cases) {
        const auto document = Html::ParseDocument(std::u16string(u"<table><tr><td id=cell ").append(test.attributes).append(u">"), {true, false}, {});
        const Element* cell = ById(*document, "cell");
        const AtomString* scope = _ZNK7WebCore20HTMLTableCellElement5scopeEv(cell);
        Require(WtfAbi::EqualsLiteral(scope->string.impl, test.scope) && scope == _ZNK7WebCore20HTMLTableCellElement5scopeEv(cell));
        Require(test.scope.empty() || scope->string.impl == WtfAbi::AtomFrom(test.scope).impl);
        std::thread([&] {
            const auto own = Html::ParseDocument(std::u16string(u"<table><tr><td id=cell ").append(test.attributes).append(u">"), {true, false}, {});
            const AtomString* here = _ZNK7WebCore20HTMLTableCellElement5scopeEv(ById(*own, "cell"));
            Require(WtfAbi::EqualsLiteral(here->string.impl, test.scope) && (test.scope.empty() || (here != scope && here->string.impl == WtfAbi::AtomFrom(test.scope).impl)));
        }).join();
        Require(_ZNK7WebCore20HTMLTableCellElement7colSpanEv(cell) == test.columnSpan && _ZNK7WebCore20HTMLTableCellElement18rowSpanForBindingsEv(cell) == test.rowSpan);
    }
}

void TestPlacesInTable() {
    const auto document = Html::ParseDocument(
        u"<table id=table><tfoot id=foot><tr id=f0><tr id=f1></tfoot><caption id=caption>x</caption><thead id=head><tr id=h0><th id=c0>a</th><!--x--><td id=c1>b</td><script type=x></script><th id=c2>c</thead>"
        u"<tbody><tr id=b0><td><table><thead><tr id=inner></thead></table><tr id=b1></tbody><tfoot><tr id=g0></tfoot><thead id=second><tr id=i0></thead><tbody><tr id=d0></tbody></table>"
        u"<table id=empty></table>",
        {true, false}, {});
    struct Row {
        const char* id;
        int index;
        int sectionIndex;
    };
    constexpr Row rows[] = {{"h0", 0, 0}, {"i0", 1, 0}, {"b0", 2, 0}, {"b1", 3, 1}, {"d0", 4, 0}, {"f0", 5, 0}, {"f1", 6, 1}, {"g0", 7, 0}, {"inner", 0, 0}};
    for (const Row& row : rows)
        Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(ById(*document, row.id)) == row.index && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(ById(*document, row.id)) == row.sectionIndex);
    for (int index = 0; index < 3; ++index) {
        const char id[] = {'c', static_cast<char>('0' + index), 0};
        Require(_ZNK7WebCore20HTMLTableCellElement9cellIndexEv(ById(*document, id)) == index);
    }

    const Element* table = ById(*document, "table");
    Element* caption = ById(*document, "caption");
    const auto references = caption->refCountAndParentBit;
    {
        const auto found = _ZNK7WebCore16HTMLTableElement7captionEv(table);
        Require(found.Get() == caption && caption->refCountAndParentBit == references + NodeRefCountIncrement);
    }
    Require(caption->refCountAndParentBit == references);
    Require(_ZNK7WebCore16HTMLTableElement5tHeadEv(table).Get() == ById(*document, "head") && _ZNK7WebCore16HTMLTableElement5tFootEv(table).Get() == ById(*document, "foot"));
    const Element* empty = ById(*document, "empty");
    Require(!_ZNK7WebCore16HTMLTableElement7captionEv(empty) && !_ZNK7WebCore16HTMLTableElement5tHeadEv(empty) && !_ZNK7WebCore16HTMLTableElement5tFootEv(empty));

    const auto create = [&](Dom::ElementName name) { return Dom::CreateElement(*document, Markup::NameForNode(name)); };
    const auto lonelyRow = create(Dom::ElementName::HTML_tr);
    const auto lonelyCell = create(Dom::ElementName::HTML_td);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(lonelyRow.Get()) == -1 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(lonelyRow.Get()) == -1);
    Require(_ZNK7WebCore20HTMLTableCellElement9cellIndexEv(lonelyCell.Get()) == -1);
    const auto body = create(Dom::ElementName::HTML_tbody);
    Dom::ParserAppendChild(*body, *create(Dom::ElementName::HTML_tr));
    Dom::ParserAppendChild(*body, *lonelyRow);
    Dom::ParserAppendChild(*body, *lonelyCell);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(lonelyRow.Get()) == -1 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(lonelyRow.Get()) == 1);
    Require(_ZNK7WebCore20HTMLTableCellElement9cellIndexEv(lonelyCell.Get()) == -1);

    const auto direct = create(Dom::ElementName::HTML_table);
    const auto second = create(Dom::ElementName::HTML_tr);
    Dom::ParserAppendChild(*direct, *body);
    Dom::ParserAppendChild(*direct, *second);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(second.Get()) == 2 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(second.Get()) == 2);
    const auto division = create(Dom::ElementName::HTML_div);
    const auto outside = create(Dom::ElementName::HTML_tr);
    Dom::ParserAppendChild(*division, *outside);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(outside.Get()) == -1 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(outside.Get()) == -1);
}

void TestOtherNamespaces() {
    const auto document = Html::ParseDocument(u"", {true, false}, {});
    const auto create = [&](Dom::ElementName name) { return Dom::CreateElement(*document, Markup::NameForNode(name)); };
    const WtfAbi::String svg = WtfAbi::AtomFrom("http://www.w3.org/2000/svg");
    const auto createSvg = [&](std::string_view name) { return Dom::CreateElement(*document, Markup::Name(WtfAbi::String(), WtfAbi::AtomFrom(name), svg)); };

    const auto division = create(Dom::ElementName::HTML_div);
    const auto table = create(Dom::ElementName::HTML_table);
    Dom::ParserAppendChild(*division, *table);
    Dom::ParserAppendChild(*table, *createSvg("caption"));
    const auto svgHead = createSvg("thead");
    const auto svgFoot = createSvg("tfoot");
    const auto rowInSvg = create(Dom::ElementName::HTML_tr);
    Dom::ParserAppendChild(*svgHead, *rowInSvg);
    Dom::ParserAppendChild(*table, *svgHead);
    Dom::ParserAppendChild(*table, *svgFoot);
    const auto svgRow = createSvg("tr");
    Dom::ParserAppendChild(*table, *svgRow);
    Require(!_ZNK7WebCore16HTMLTableElement7captionEv(table.Get()) && !_ZNK7WebCore16HTMLTableElement5tHeadEv(table.Get()) && !_ZNK7WebCore16HTMLTableElement5tFootEv(table.Get()));

    const auto direct = create(Dom::ElementName::HTML_tr);
    Dom::ParserAppendChild(*table, *direct);
    const auto body = create(Dom::ElementName::HTML_tbody);
    const auto rowInBody = create(Dom::ElementName::HTML_tr);
    Dom::ParserAppendChild(*body, *rowInBody);
    Dom::ParserAppendChild(*table, *body);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(direct.Get()) == 0 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(direct.Get()) == 0);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(rowInBody.Get()) == 1 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(rowInBody.Get()) == 0);
    Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(rowInSvg.Get()) == -1 && _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(rowInSvg.Get()) == -1);

    const auto cell = create(Dom::ElementName::HTML_td);
    Dom::ParserAppendChild(*direct, *createSvg("td"));
    Dom::ParserAppendChild(*direct, *createSvg("th"));
    Dom::ParserAppendChild(*direct, *cell);
    Require(_ZNK7WebCore20HTMLTableCellElement9cellIndexEv(cell.Get()) == 0);
    const auto cellInSvg = create(Dom::ElementName::HTML_td);
    Dom::ParserAppendChild(*svgRow, *cellInSvg);
    Require(_ZNK7WebCore20HTMLTableCellElement9cellIndexEv(cellInSvg.Get()) == -1);
}

template <typename TException>
void RequireAllStop(const Element* element) {
    RequireThrows<TException>([&] { _ZNK7WebCore20HTMLTableCellElement5scopeEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore20HTMLTableCellElement7colSpanEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore20HTMLTableCellElement18rowSpanForBindingsEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore20HTMLTableCellElement9cellIndexEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore16HTMLTableElement7captionEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore16HTMLTableElement5tHeadEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore16HTMLTableElement5tFootEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore19HTMLTableRowElement8rowIndexEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(element); });
}

void TestStops() {
    RequireAllStop<std::invalid_argument>(nullptr);
    RequireAllStop<std::invalid_argument>(reinterpret_cast<const Element*>(std::uintptr_t{8}));
    const auto document = Html::ParseDocument(u"<table id=table><tr id=row><tr id=second>", {true, false}, {});
    const Element* table = ById(*document, "table");
    const Element* second = ById(*document, "second");
    for (const std::uint32_t version : {1u, 0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        RequireAllStop<std::runtime_error>(table);
    }
    for (const std::uint32_t version : {0u, 0x08ffffffu, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(_ZNK7WebCore19HTMLTableRowElement8rowIndexEv(second) == 1);
    }
}

}

int main() {
    try {
        ProgramSdkVersion::Set(0x06000000u);
        TestCellAttributes();
        TestPlacesInTable();
        TestOtherNamespaces();
        TestStops();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    std::puts("table element tests passed");
    return 0;
}
