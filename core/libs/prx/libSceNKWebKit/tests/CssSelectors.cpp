#include "prx/libSceNKWebKit/src/CssSelectorParser.hpp"
#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace std::literals;
using namespace NKWebKit;
using namespace NKWebKit::Css;

enum Setting { Plain, Quirky, UserAgent, Prefixes, Disabled, DefaultNamespace };

struct Row {
    Setting setting;
    std::string_view selector;
    std::string_view parts;
};

constexpr Row rows[] = {
    {Plain, "a", "a"},
    {Plain, " DIV > .B  ~  #Id", "#Id~.B>DIV"},
    {Plain, "a b>c+d~e", "e~d+c>b a"},
    {Plain, "a,b , c", "a,b,c"},
    {Plain, "a,", ""},
    {Plain, "a >", ""},
    {Plain, "> a", ""},
    {Plain, "*", "*"},
    {Plain, "*.a", ".a"},
    {Plain, "*|*", "*"},
    {Plain, "|a", "|a"},
    {Plain, "x|a", ""},
    {Plain, "[A]", "[A]"},
    {Plain, "[ a |= \"b\\\"c\" i ]", "[a|=b\"c i]"},
    {Plain, "[a~=b]", "[a~=b]"},
    {Plain, "[a^=b]", "[a^=b]"},
    {Plain, "[a$=b]", "[a$=b]"},
    {Plain, "[a*=b s]", ""},
    {Plain, "[a=1]", ""},
    {Plain, "[a|b=c]", ""},
    {Plain, "#1", ""},
    {Plain, "#\\31 a.\\-b", "#1a.-b"},
    {Plain, ".1", ""},
    {Plain, ":HOVER:any-link", ":Hover:AnyLink"},
    {Plain, ":hover()", ""},
    {Plain, ":unknown", ""},
    {Plain, ":-khtml-drag:-webkit-autofill", ":Drag:Autofill"},
    {Plain, ":BEFORE", "::Before=before"},
    {Plain, "::BEFORE", ""},
    {Plain, "a:first-line", "a::FirstLine=first-line"},
    {Plain, "a:first-letter", "a::FirstLetter=first-letter"},
    {Plain, "a::first-letter", "a::FirstLetter=first-letter"},
    {Plain, "::before:hover", ""},
    {Plain, "::selection:window-inactive", "::Selection=selection:WindowInactive"},
    {Plain, "::selection:hover", ""},
    {Plain, "::-webkit-scrollbar-thumb:horizontal", "::ScrollbarThumb=-webkit-scrollbar-thumb:Horizontal"},
    {Plain, "::-webkit-scrollbar-thumb:focus", ""},
    {Plain, "::-webkit-foo:focus", "::WebkitCustom=-webkit-foo:Focus shadow *"},
    {Plain, "::-webkit-foo:checked", ""},
    {Plain, "a::-WEBKIT-Foo", ""},
    {Plain, "a::-webkit-foo", "::WebkitCustom=-webkit-foo shadow a"},
    {Plain, "::placeholder", "::WebkitCustom=placeholder shadow *"},
    {Plain, "::-webkit-input-placeholder", "::Legacy=placeholder shadow *"},
    {Plain, "input::-webkit-file-upload-button", "::Legacy=file-selector-button shadow input"},
    {Plain, "::before a", ""},
    {Plain, "::cue", "::WebkitCustom=cue shadow *"},
    {Plain, "::cue(b, i)", "::Cue=cue(b,i) shadow *"},
    {Plain, "::cue()", ""},
    {Plain, "::highlight(x)", "::Highlight=highlight x"},
    {Plain, "a.b::part(x  y):hover", "::Part=part x y:Hover part a.b"},
    {Plain, "a::part(x)::before", "::Part=part x::Before=before part a"},
    {Plain, "a::part(x)::part(y)", ""},
    {Plain, "a::part(x):first-child", ""},
    {Plain, "::part", ""},
    {Plain, "::slotted(a.b)", "::Slotted=slotted(a.b) slotted *"},
    {Plain, "::slotted(a b)", ""},
    {Plain, "::slotted(a)::before", "::Slotted=slotted(a)::Before=before slotted *"},
    {Plain, "::slotted(a)::selection", ""},
    {Plain, ":host", ":Host"},
    {Plain, ":host(a, #b)", ":Host(a,#b)"},
    {Plain, ":host(a b)", ""},
    {Plain, "*:host", "*:Host"},
    {Plain, ":is(a, 1, .b #c)", ":Is(a,#c .b)"},
    {Plain, ":is(a::before, b)", ":Is(b)"},
    {Plain, ":is()", ":Is()"},
    {Plain, ":matches(a,b)", ":Matches(a,b)"},
    {Plain, ":-webkit-any(#a, b)", ":Any(#a,b)"},
    {Plain, ":where(#a)", ":Where(#a)"},
    {Plain, ":not(a, .b)", ":Not(a,.b)"},
    {Plain, ":not(a,1)", ""},
    {Plain, ":not()", ""},
    {Plain, ":has(> a, + b)", ":Has(a>:RelativeScope,b+:RelativeScope)"},
    {Plain, ":has(:scope a)", ":Has(a :Scope)"},
    {Plain, ":has(:scope > a)", ":Has(a>:Scope)"},
    {Plain, ":has(> :scope)", ":Has(:Scope>:RelativeScope)"},
    {Plain, ":has(:has(a))", ""},
    {Plain, ":has()", ""},
    {Plain, ":nth-child(2n + 1)", ":NthChild 2n+1"},
    {Plain, ":nth-child(-n+3)", ":NthChild -1n+3"},
    {Plain, ":nth-child(EVEN)", ":NthChild 2n+0"},
    {Plain, ":nth-child(+n)", ":NthChild 1n+0"},
    {Plain, ":nth-child(+ n)", ""},
    {Plain, ":nth-child(n -1)", ":NthChild 1n+-1"},
    {Plain, ":nth-child(n-3)", ":NthChild 1n+-3"},
    {Plain, ":nth-child(n- 3)", ":NthChild 1n+-3"},
    {Plain, ":nth-child(n--3)", ""},
    {Plain, ":nth-child(3)", ":NthChild 0n+3"},
    {Plain, ":nth-child(1.0)", ""},
    {Plain, ":nth-child(n-3a)", ""},
    {Plain, ":nth-child(99999999999)", ":NthChild 0n+2147483647"},
    {Plain, ":nth-child(n-99999999999)", ""},
    {Plain, ":nth-child(-0n+4)", ":NthChild 0n+4"},
    {Plain, ":nth-last-child(2n of a, #b)", ":NthLastChild 2n+0(a,#b)"},
    {Plain, ":nth-of-type(2 of a)", ":NthOfType 0n+2(a)"},
    {Plain, ":lang(en, \"fr-*\")", ":Lang en fr-*"},
    {Plain, ":lang(--a)", ""},
    {Plain, ":lang()", ""},
    {Plain, ":dir(ltr)", ":Dir"},
    {Plain, ":dir(ltr rtl)", ""},
    {Plain, ":role(x)", ":Role"},
    {Plain, ":not", ""},
    {Plain, ":-internal-modal-dialog", ""},
    {Plain, ":focus-visible", ":FocusVisible"},
    {Plain, "a:first", ""},
    {Plain, "a#b.c[d]:hover::after", "a#b.c[d]:Hover::After=after"},
    {Quirky, ".AbC#DeF", ".abc#def"},
    {UserAgent, ":-internal-modal-dialog", ":ModalDialog"},
    {UserAgent, "::before::after", "::Before=before::After=after"},
    {UserAgent, "a::-webkit-foo::-webkit-bar", "::WebkitCustom=-webkit-bar shadow ::WebkitCustom=-webkit-foo shadow a"},
    {UserAgent, "::-webkit-foo b", "b ::WebkitCustom=-webkit-foo shadow *"},
    {Prefixes, "x|a y|B", "y|{urn:y}B x|{urn:x}a"},
    {Prefixes, "x|*", "x|{urn:x}*"},
    {Prefixes, "[x|A]", "[x|{urn:x}A]"},
    {Prefixes, "u|a", ""},
    {Prefixes, "a", "a"},
    {Disabled, ":focus-visible", ""},
    {Disabled, ":has(a)", ""},
    {Disabled, "::highlight(x)", ""},
    {DefaultNamespace, "a", "{urn:d}a"},
    {DefaultNamespace, "*", "{urn:d}*"},
    {DefaultNamespace, ".b", "{urn:d}*.b"},
    {DefaultNamespace, "x|a", "x|{urn:x}a"},
    {DefaultNamespace, "*|a", "*|a"},
    {DefaultNamespace, "|a", "|a"},
    {DefaultNamespace, ":is(.b)", "{urn:d}*:Is(.b)"},
    {DefaultNamespace, ":is(a.b)", "{urn:d}*:Is({urn:d}a.b)"},
    {DefaultNamespace, ":not(*)", "{urn:d}*:Not({urn:d}*)"},
    {DefaultNamespace, "::-webkit-foo", "::WebkitCustom=-webkit-foo shadow {urn:d}*"},
    {DefaultNamespace, "[a]", "{urn:d}*[a]"},
    {Plain, "::-webkit-foo:not(:hover)", "::WebkitCustom=-webkit-foo:Not(:Hover) shadow *"},
    {Plain, "::selection:is(b)", "::Selection=selection:Is(b)"},
    {Plain, ":nth-child(n + +1)", ""},
    {Plain, ":nth-child(n 3)", ""},
    {Plain, ":nth-child(n +3)", ":NthChild 1n+3"},
    {DefaultNamespace, ":is(.b a, .c)", "{urn:d}*:Is({urn:d}a {urn:d}*.b,.c)"},
    {DefaultNamespace, ":not( .b )", "{urn:d}*:Not(.b)"},
    {Plain, "::-webkit-foo:not(:hover):checked", ""},
};

int failures = 0;

void Check(bool passes, std::string_view what, std::string_view got = {}) {
    if (passes) return;
    ++failures;
    std::fprintf(stderr, "libSceNKWebKit CSS selectors: %.*s, got %.*s\n", static_cast<int>(what.size()), what.data(), static_cast<int>(got.size()), got.data());
}

const Namespaces& NamespacesOf(bool hasDefault) {
    static const Namespaces prefixes{WtfAbi::AtomFrom("*"), {{u"x", WtfAbi::AtomFrom("urn:x")}, {u"y", WtfAbi::AtomFrom("urn:y")}}};
    static const Namespaces all{WtfAbi::AtomFrom("urn:d"), prefixes.byPrefix};
    return hasDefault ? all : prefixes;
}

SelectorContext ContextOf(Setting setting) {
    return {
        .isQuirky = setting == Quirky,
        .isUserAgentSheet = setting == UserAgent,
        .isHtmlDocument = setting != Prefixes,
        .isFocusVisibleEnabled = setting != Disabled,
        .isHasEnabled = setting != Disabled,
        .isHighlightEnabled = setting != Disabled,
        .namespaces = setting == Prefixes || setting == DefaultNamespace ? &NamespacesOf(setting == DefaultNamespace) : nullptr,
    };
}

WtfAbi::String StringOf(std::string_view text) { return WtfAbi::MakeString(std::u16string(text.begin(), text.end())); }

SelectorList Parse(std::string_view text, Setting setting = Plain) {
    const auto context = ContextOf(setting);
    Tokenizer tokenizer(StringOf(text));
    return SelectorParser::Parse(tokenizer.Range(), context);
}

#define NKWEBKIT_CSS_PSEUDO_NAME(identifier, name) #identifier,
constexpr std::string_view pseudoClasses[] = {"", NKWEBKIT_CSS_PSEUDO_CLASSES(NKWEBKIT_CSS_PSEUDO_NAME)};
constexpr std::string_view pseudoElements[] = {"", NKWEBKIT_CSS_PSEUDO_ELEMENTS(NKWEBKIT_CSS_PSEUDO_NAME) "WebkitCustom", "Legacy"};
#undef NKWEBKIT_CSS_PSEUDO_NAME

std::string Bytes(const WtfAbi::StringImpl* string) {
    std::string bytes;
    for (const char16_t unit : TextView(WtfAbi::ViewOf(string)).Units()) bytes += static_cast<char>(unit);
    return bytes;
}

std::string NameOf(const WebCore::QualifiedNameImpl& name) {
    const std::string space = name.m_namespace && !WtfAbi::EqualsLiteral(name.m_namespace, "*") ? '{' + Bytes(name.m_namespace) + '}' : "";
    return (name.m_prefix ? Bytes(name.m_prefix) + '|' : "") + space + Bytes(name.m_localName);
}

std::string Describe(const SelectorList& selectors);

std::string DescribeSimple(const Selector& simple) {
    constexpr std::string_view operators[] = {"=", "", "~=", "|=", "", "", "*=", "^=", "$="};
    std::string text;
    switch (simple.Match()) {
        case MatchType::Tag: return NameOf(simple.Tag());
        case MatchType::Id: return '#' + Bytes(simple.Value());
        case MatchType::Class: return '.' + Bytes(simple.Value());
        case MatchType::PseudoClass: text = ':' + std::string(pseudoClasses[static_cast<std::size_t>(simple.PseudoClass())]); break;
        case MatchType::PseudoElement: text = "::" + std::string(pseudoElements[static_cast<std::size_t>(simple.PseudoElement())]) + '=' + Bytes(simple.Value()); break;
        default:
            text = '[' + NameOf(*simple.Attribute().Get());
            if (simple.Match() != MatchType::Set) (text += operators[static_cast<std::size_t>(simple.Match()) - static_cast<std::size_t>(MatchType::Exact)]) += Bytes(simple.Value());
            return text + (simple.IgnoresValueCase() ? " i]" : "]");
    }
    using enum PseudoClassType;
    const auto type = simple.PseudoClass();
    if (type == NthChild || type == NthLastChild || type == NthOfType || type == NthLastOfType) text += ' ' + std::to_string(simple.NthStep()) + "n+" + std::to_string(simple.NthOffset());
    if (const auto* list = simple.Arguments()) for (unsigned index = 0; index < list->size; ++index) text += ' ' + Bytes(list->buffer[index].impl);
    return simple.Selectors() ? text + '(' + Describe(*simple.Selectors()) + ')' : text;
}

std::string Describe(const SelectorList& selectors) {
    constexpr std::string_view relations[] = {"", " ", ">", "+", "~", " shadow ", " part ", " slotted "};
    std::string text;
    for (const auto* first = selectors.First(); first; first = SelectorList::NextInList(first)) {
        if (first != selectors.First()) text += ',';
        for (const auto* simple = first; simple; simple = simple->Next()) {
            text += DescribeSimple(*simple);
            if (simple->Next()) text += relations[static_cast<std::size_t>(simple->Relation())];
        }
    }
    return text;
}

void TestRows() {
    for (const auto& row : rows) {
        const auto parts = Describe(Parse(row.selector, row.setting));
        Check(parts == row.parts, std::to_string(row.setting) + " " + std::string(row.selector), parts);
    }
}

void TestNamesInTwoForms() {
    const auto quirky = Parse(".AbC", Quirky);
    Check(WtfAbi::EqualsLiteral(quirky.First()->Value(), "abc"), "a class of a quirky page is compared in lowercase");
    const auto tag = Parse("DIV");
    Check(WtfAbi::EqualsLiteral(tag.First()->Tag().m_localName, "DIV"), "a tag keeps its name");
    Check(WtfAbi::EqualsLiteral(tag.First()->TagLowercaseLocalName(), "div"), "a tag has a lowercase name");
    for (const bool isHtml : {true, false}) {
        const auto attribute = Parse("[HREF=a i]", isHtml ? Plain : Prefixes);
        Check(WtfAbi::EqualsLiteral(attribute.First()->Attribute().LocalName(), "HREF"), "an attribute keeps its name");
        Check(WtfAbi::EqualsLiteral(attribute.First()->AttributeLowercaseLocalName(), isHtml ? "href" : "HREF"), "only HTML compares attributes in lowercase");
        Check(attribute.First()->IgnoresValueCase(), "the flag i");
    }
    Check(WtfAbi::EqualsLiteral(Parse("y|a", Prefixes).First()->Tag().m_namespace, "urn:y"), "the namespace of a prefix");
    Check(WtfAbi::EqualsLiteral(Parse("a", DefaultNamespace).First()->Tag().m_namespace, "urn:d"), "the default namespace");
    Check(WtfAbi::EqualsLiteral(Parse("[y|a]", Prefixes).First()->Attribute().Get()->m_namespace, "urn:y"), "the namespace of an attribute");
    Check(!Parse("[a]", DefaultNamespace).First()->Next()->Attribute().Get()->m_namespace, "an attribute without a prefix has no namespace");
}

void TestCounting() {
    constexpr std::pair<std::string_view, std::string_view> counts[] = {
        {":nth-child(3)", "0010000000"},
        {":nth-child(odd)", "1010101010"},
        {":nth-child(3n-1)", "0100100100"},
        {":nth-child(3n+4)", "0001001001"},
        {":nth-child(-n+3)", "1110000000"},
        {":nth-child(-3n+8)", "0100100100"},
        {":nth-child(-n-3)", "0000000000"},
        {":nth-child(5n-2147483647)", "0010000100"},
    };
    for (const auto& [selector, expected] : counts) {
        const auto selectors = Parse(selector);
        std::string matches;
        for (int count = 1; count <= 10; ++count) matches += selectors.First()->MatchesNth(count) ? '1' : '0';
        Check(matches == expected, selector, matches);
    }
}

void TestCopies() {
    const auto original = Parse("DIV.a > :is(#b, .c)::part(x y), [q=\"1\"]");
    const auto parts = Describe(original);
    const auto nameOfTag = [&original] {
        const auto* selector = original.First();
        while (selector->Match() != MatchType::Tag) selector = selector->Next();
        return selector->Tag().m_localName;
    };
    const auto* name = nameOfTag();
    Check(WtfAbi::EqualsLiteral(name, "DIV"), "the tag of a selector with a part");
    auto copy = std::make_unique<SelectorList>(original);
    Check(Describe(*copy) == parts, "a copy is the same", Describe(*copy));
    const auto moved = std::move(*copy);
    copy.reset();
    Check(Describe(moved) == parts && Describe(original) == parts && nameOfTag() == name, "a copy outlives its source", Describe(moved));
    Check(SelectorList(SelectorList()).IsEmpty(), "an empty list");
}

void TestReferences() {
    const auto name = WtfAbi::AtomFrom("name");
    const auto references = name.impl->refCount;
    for (const auto& text : {"name"sv, "NAME"sv, "#name"sv, ".name"sv, "[name]"sv, "[a=name]"sv, ":lang(name)"sv, "::part(name)"sv, "::highlight(name)"sv, ":is(.name)::before"sv}) {
        auto selectors = Parse(text);
        auto copy = selectors;
        Check(name.impl->refCount > references, std::string(text) + ": holds its name");
        selectors = SelectorList();
        Check(Describe(copy) == Describe(Parse(text)), std::string(text) + ": the copy keeps its name");
        copy = SelectorList();
        Check(name.impl->refCount == references, std::string(text) + ": gives every reference back", std::to_string(name.impl->refCount));
    }
}

void TestThreads() {
    for (const auto& row : {"*"sv, "*|*"sv, "|a"sv, ".a"sv, "*:host"sv, "[*|a]"sv}) {
        const auto here = Describe(Parse(row));
        std::string there;
        std::thread([&] { there = Describe(Parse(row)); }).join();
        Check(!here.empty() && there == here, std::string(row) + ": the same on another thread", there);
    }
}

void TestSizes() {
    std::string text;
    for (int index = 0; index < 100000; ++index) text += ".a>";
    const auto chain = Parse(text + "b");
    Check(Describe(chain).size() == 100000 * 3 + 1, "a long chain");
    std::string nested;
    for (int index = 0; index < 256; ++index) nested += ":not(";
    Check(!Parse(nested + "a").IsEmpty(), "256 levels");
    bool hasStopped = false;
    try {
        Parse(nested + ":not(a");
    } catch (const std::runtime_error&) {
        hasStopped = true;
    }
    Check(hasStopped, "257 levels stop by name");
}

}

int main() {
    TestRows();
    TestNamesInTwoForms();
    TestCounting();
    TestCopies();
    TestReferences();
    TestThreads();
    TestSizes();
    return failures ? 1 : 0;
}
