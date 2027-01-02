#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/HtmlTreeDescription.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace std::literals;
using namespace HtmlTreeTest;
using namespace NKWebKit;

struct Page {
    explicit Page(std::string_view encoding = {}, bool isMarkup = true)
        : reader({{}, std::u16string(encoding.begin(), encoding.end()), {}, isMarkup, isMarkup ? u"text/html" : u"text/plain"}, {}, nullptr, "Document reader tests") {}

    Page& Add(std::string_view text, bool isComplete = false) {
        bytes.insert(bytes.end(), text.begin(), text.end());
        for (const auto& title : reader.Read(bytes, isComplete).titles) titles += title ? "'" + EncodeUtf8(*title) + "' " : "- ";
        return *this;
    }
    Page& End(std::string_view text = {}) { return Add(text, true); }

    std::string Tree() const { return DescribeDocument(reader.Document()); }
    std::string TakeTitles() { return std::exchange(titles, {}); }

    std::vector<std::uint8_t> bytes;
    DocumentReader reader;
    std::string titles;
};

std::string Wide(std::u16string_view text, bool bigEndian) {
    std::string bytes;
    for (const char16_t unit : text) {
        const char low = static_cast<char>(unit & 0xff), high = static_cast<char>(unit >> 8);
        bytes += bigEndian ? high : low;
        bytes += bigEndian ? low : high;
    }
    return bytes;
}

struct Text {
    std::string bytes;
    std::string_view encoding = {};
    bool isMarkup = true;
};

std::vector<Text> Texts() {
    const std::u16string wide = u"<title>\u20ac \U0001f600</title><p id=a>x\U0001f600y&notin;z<p>\r\n\u00e9";
    return {
        {"<!doctype html><html lang=en><head><title>A &amp; b</title><style>p { color: red }</style></head><body class=x><p id=a>one<b>two<p>three</b>four<!-- five --></body></html>\n"},
        {"\xef\xbb\xbf<title>\xe2\x82\xac</title><p>x\xf0\x9f\x98\x80\xc3\xa9y\xe2\x82"},
        {"<title>\xe2\x82\xac</title><p>\xf0\x9f\x98\x80\xff\xe2\x28\xa1\xf0\x90\x80z\xed\xa0\x80", "utf-8"},
        {"<title>caf\xe9</title><p>\x80\x81 na\xefve", "windows-1252"},
        {"<title>caf\xc3\xa9</title><meta charset=utf-8><p>\xc3\xa9<table><tr><td>\xe2\x82\xac<b>x</table>"},
        {"<html><head><meta http-equiv=content-type content='text/html; charset=utf-8'><title>\xc3\xa9</title></head><body>x"},
        {"<?xml version='1.0' encoding='utf-8'?><title>\xc3\xa9</title>x"},
        {"\xff\xfe" + Wide(wide, false)},
        {"\xfe\xff" + Wide(wide, true)},
        {Wide(wide, false) + "\x3d", "utf-16le"},
        {Wide(wide + u"\xd83d", true), "utf-16be"},
        {"<div><title>a</title></div>\r\n\r<frameset></frameset>", "utf-8"},
        {"<textarea>\r\n\nx</textarea><pre>\n\ny</pre><svg><title>no</title><![CDATA[a]]b]]></svg><template><p>t</template>", "utf-8"},
        {"one\r\ntwo\r <b>\xc3\xa9\xe2\x82\xac", "utf-8", false},
        {"\n\r\none", "windows-1252", false},
        {"", "utf-8"},
        {"", "utf-8", false},
        {"\n", {}},
    };
}

void TestPieces() {
    std::mt19937 random(7);
    for (const auto& text : Texts()) {
        const std::string_view bytes = text.bytes;
        Page whole(text.encoding, text.isMarkup);
        whole.End(bytes);
        const auto tree = whole.Tree();
        const auto require = [&](const std::vector<std::size_t>& cuts) {
            Page page(text.encoding, text.isMarkup);
            const auto* const document = &page.reader.Document();
            const Dom::Element* root = nullptr;
            std::size_t start = 0;
            for (const auto cut : cuts) {
                page.Add(bytes.substr(start, cut - start));
                start = cut;
                const auto* const shown = Dom::DocumentElementOf(*document);
                Require(!root || root == shown);
                root = shown;
            }
            page.End(bytes.substr(start));
            Require(page.Tree() == tree && &page.reader.Document() == document && (!root || Dom::DocumentElementOf(*document) == root));
            Require(!page.reader.IsReading());
        };
        for (std::size_t cut = 0; cut <= bytes.size(); ++cut) require({cut});
        std::vector<std::size_t> each;
        for (std::size_t cut = 0; cut <= bytes.size(); ++cut) each.push_back(cut);
        require(each);
        for (int round = 0; round < 100; ++round) {
            std::vector<std::size_t> cuts;
            for (const auto cut : each)
                if (random() % 8 == 0) cuts.push_back(cut);
            require(cuts);
        }
    }
}

void TestTreeWhileReading() {
    Page page("utf-8");
    Require(!Dom::DocumentElementOf(page.reader.Document()) && page.reader.IsReading());
    Require(page.Add("<p id=a>tw").Tree() == "quirks html(head body(p[id=a]('tw')))");
    Require(page.Add("o\xe2\x82").Tree() == "quirks html(head body(p[id=a]('two')))");
    Require(page.Add("\xac&am").Tree() == "quirks html(head body(p[id=a]('two\\u20ac')))");
    Require(page.Add("p;<b").Tree() == "quirks html(head body(p[id=a]('two\\u20ac&')))");
    const auto& document = page.reader.Document();
    Require(document.bParsing && document.readyState == WebCoreAbi::ReadyStateLoading);
    page.reader.Break();
    Require(document.bParsing && !page.reader.IsReading());
    page.reader.Stop();
    Require(!document.bParsing && document.readyState == WebCoreAbi::ReadyStateLoading && page.Tree() == "quirks html(head body(p[id=a]('two\\u20ac&')))");

    Page held;
    Require(held.Add("<title>T</title><p>\xc3\xa9").Tree() == "noquirks " && held.TakeTitles().empty());
    Require(held.Add("<meta charset=utf-8>").Tree() == "quirks html(head(title('T')) body(p('\\u00e9' meta[charset=utf-8])))");
    Require(held.TakeTitles() == "'T' ");
    held.End();
    Require(!held.reader.Document().bParsing && held.reader.Document().readyState == WebCoreAbi::ReadyStateComplete);

    Require(Page("utf-8", false).End().Tree() == "quirks html(head body)");

    Page marked("utf-8");
    marked.Add("\xef\xbb").End("\xbf<p>x");
    Require(marked.Tree() == "quirks html(head body('\\ufeff' p('x')))");
    Require(Page("utf-8").End("\xef\xbb\xbf<p>x").Tree() == "quirks html(head body(p('x')))");
}

void TestTitles() {
    const auto titles = [](std::initializer_list<std::string_view> pieces) {
        Page page("utf-8");
        for (const auto piece : pieces) page.Add(piece);
        return page.End().TakeTitles();
    };
    Require(titles({"<title>He", "llo</title>x", "y"}) == "'He' 'Hello' ");
    Require(titles({"<table><tr><td><title>a</title>", "</td></tr><title>b</title></table>"}) == "'a' - 'b' ");
    Require(titles({"<table><tr><td><title>a</title></td></tr><title>b</title></table>"}) == "'a' - 'b' ");
    Require(titles({"<table><tr><td><title>a</title>", "</td></tr><title></title></table>"}) == "'a' - ");
    Require(titles({"<title>a</title><title>b</title><svg><title>c</title></svg>"}) == "'a' ");
    Require(titles({"<div><title>a</title></div><frameset></frameset>"}) == "'a' - ");
    Require(titles({"<title>a</title>", "<frameset></frameset>"}) == "'a' ");
    Require(titles({"<title>  ", " x ", " y</title>"}) == "'' 'x' 'x y' ");
    Require(titles({"<title></title>x"}).empty());
    Require(titles({"<title>T\xc3"}) == "'T' 'T\xef\xbf\xbd' ");
}

void TestInsecureContent() {
    const DocumentSource source{{}, u"utf-8", ParseURL("https://a.test/").url, true, u"text/html"};
    DocumentReader reader(source, {}, nullptr, "Document reader tests");
    std::vector<std::uint8_t> bytes;
    const auto read = [&](std::string_view text) {
        bytes.insert(bytes.end(), text.begin(), text.end());
        return reader.Read(bytes, false).insecureContent;
    };
    Require(read("<p>x") == Dom::InsecureContent::None);
    Require(read("<form action=http://b.test/></form>") == Dom::InsecureContent::ShownBeforeTitle);
    Require(read("<p>y") == Dom::InsecureContent::None);
}

void TestStops() {
    const auto stop = [](std::string_view text, std::string_view encoding = "utf-8") -> std::string {
        Page page(encoding);
        try {
            page.Add(text);
        } catch (const std::runtime_error& error) {
            return error.what();
        }
        return "";
    };
    Require(stop("<embed src").empty());
    Require(stop("<embed src=x>") == "Document reader tests: a document with the element embed not implemented");
    Require(stop("x", "shift_jis") == "Document reader tests: the encoding \"shift_jis\" not implemented");
    Require(stop("<p><embed src=x></p><frameset></frameset>") == "Document reader tests: a document with the element embed not implemented");
}

void TestEncodingOverPieces() {
    const auto title = [](std::initializer_list<std::string_view> pieces, std::string_view encoding = {}) {
        Page page(encoding);
        for (const auto piece : pieces) page.Add(piece);
        return page.End().TakeTitles();
    };
    const std::string_view asUtf8 = "'\xc3\xa9' ", asWindows1252 = "'\xc3\x83\xc2\xa9' ";
    Require(title({"<meta c", "harset=utf-8><title>\xc3\xa9</title>"}) == asWindows1252);
    Require(title({"<meta ch", "arset=utf-8><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"<title>\xc3\xa9", "</title>", "<meta char", "set=utf-8>"}) == asUtf8);
    Require(title({"<?xml version='1.0' encoding='windows-1252'?>", "<meta charset=utf-8><title>\xc3\xa9</title>"}) == asWindows1252);
    Require(title({"<?xml version='1.0' encoding='windows-1252'?><meta charset=utf-8><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"<?xml version='1.0' enc", "oding='utf-8'?><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"<?xml version='1.0' enc", "oding='utf-8'", "?><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"<?xml version='1.0' encoding='windows-1252'", "?><meta charset=utf-8><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"<?xml ", "version='1.0' encoding='utf-8'?><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"<p><meta charset=utf-8><title>\xc3\xa9</title>" + std::string(1100, 'x')}) == asUtf8);
    Require(title({std::string("<p>") + std::string(1100, 'x') + "<b><meta charset=utf-8><title>\xc3\xa9</title>"}) == asWindows1252);
    Require(title({"<?xml>", "<meta ch", "arset=utf-8><title>\xc3\xa9</title>"}) == asUtf8);
    Require(title({"a", "\xef\xbb\xbf<title>\xc3\xa9</title>"}, "windows-1252") == asUtf8);
    Require(title({"a", "b", "\xef\xbb\xbf<title>\xc3\xa9</title>"}, "windows-1252") == asUtf8);
    Require(title({"a", "b", "c", "\xef\xbb\xbf<title>\xc3\xa9</title>"}, "windows-1252") == asUtf8);
    Require(title({"abc", "\xef\xbb\xbf<title>\xc3\xa9</title>"}, "windows-1252") == asWindows1252);
    Require(title({"\xef", "\xbb", "\xbf<title>\xc3\xa9</title>"}) == asUtf8);

    Page marked("windows-1252");
    marked.Add("\xe9").Add("\xef\xbb\xbfx").End("\xef\xbb\xbf\xc3\xa9");
    Require(marked.Tree() == "quirks html(head body('\\u00e9x\\ufeff\\u00e9'))");
    Require(EncodeUtf8(Dom::UnitsOf(Dom::LoadedPageOf(marked.reader.Document())->encoding.impl)) == "UTF-8");
    Require(EncodeUtf8(marked.reader.KnownEncoding().name) == "UTF-8" && !marked.reader.KnownEncoding().isDefault);
}

void TestUnfinishedBytes() {
    const auto read = [](std::string_view text, std::u16string_view encoding, std::initializer_list<std::size_t> cuts) {
        DocumentDecoder decoder(std::u16string(encoding), {}, false);
        const std::vector<std::uint8_t> bytes(text.begin(), text.end());
        std::vector<std::u16string> pieces;
        for (const auto cut : cuts) pieces.push_back(decoder.Read(std::span(bytes).first(cut), false));
        pieces.push_back(decoder.Read(bytes, true));
        return pieces;
    };
    const auto joined = [&](std::string_view text, std::u16string_view encoding, std::u16string_view expected) {
        for (std::size_t first = 0; first <= text.size(); ++first) {
            for (std::size_t second = first; second <= text.size(); ++second) {
                std::u16string whole;
                for (const auto& piece : read(text, encoding, {first, second})) whole += piece;
                Require(whole == expected);
            }
        }
    };
    using Pieces = std::vector<std::u16string>;
    const bool isOldest = ProgramWebKitVersion() == WebKitVersion::V610;
    joined("\xe2\x61\xc2\xa2", u"utf-8", u"\ufffda\u00a2");
    joined("\xe2\x61", u"utf-8", isOldest ? u"\ufffd" : u"\ufffda");
    joined("\xf0\x90\x61", u"utf-8", isOldest ? u"\ufffd" : u"\ufffda");
    joined("\xe2\x82\x61", u"utf-8", u"\ufffda");
    joined("\xf0\xc2\xa2", u"utf-8", isOldest ? u"\ufffd" : u"\ufffd\u00a2");
    joined("a\xc2", u"utf-8", u"a\ufffd");
    joined("a\xa2z", u"utf-8", u"a\ufffdz");
    joined("\xf0\x9f\x98\x80\xe2\x82\xac", u"utf-8", u"\U0001f600\u20ac");
    joined("a\0\x3d\xd8\0\xde"sv, u"utf-16le", u"a\U0001f600");
    joined("a\0\x3d\xd8z"sv, u"utf-16le", isOldest ? u"a\xd83d" : u"a\ufffd");
    joined("\0a\xd8\x3dz"sv, u"utf-16be", isOldest ? u"a\xd83d" : u"a\ufffd");
    Require(read("\xe2\x61\xc2\xa2", u"utf-8", {2, 3}) == (isOldest ? Pieces{u"", u"\ufffda", u"\u00a2"} : Pieces{u"\ufffda", u"", u"\u00a2"}));
    Require(read("\xf0\xc2\xa2\xe2\x82\xac", u"utf-8", {}) == Pieces{u"\ufffd\u00a2\u20ac"});
    Require(read("\xf0\xc2\xa2\xe2\x82\xac", u"utf-8", {1}) == Pieces{u"", u"\ufffd\u00a2\u0082\ufffd"});
    Require(read("a\xc2\xef\xbb\xbfz", u"utf-8", {2}) == Pieces{u"a", u"z"});
    Require(read("a\xc2\xef\xbb\xbfz", u"utf-8", {}) == Pieces{u"a\ufffd\ufeffz"});
}

void TestNeedsOverPieces() {
    const auto stop = [](std::initializer_list<std::string_view> pieces) -> std::string {
        Page page("utf-8");
        std::size_t index = 0;
        try {
            for (const auto piece : pieces) {
                page.Add(piece);
                ++index;
            }
        } catch (const std::runtime_error& error) {
            const std::string_view message = error.what(), start = "Document reader tests: a document with the ", end = " not implemented";
            Require(message.starts_with(start) && message.ends_with(end));
            return std::to_string(index) + " " + std::string(message.substr(start.size(), message.size() - start.size() - end.size()));
        }
        return "";
    };
    const bool is613 = ProgramWebKitVersion() == WebKitVersion::V613;
    Require(stop({"<video>", "<p>", "</p>", "<source>", "x"}) == "3 element video");
    Require(stop({"<audio><p>", "<source>", "</p></audio>", "<source>"}).empty());
    Require(stop({"<audio>", "<source>"}) == "1 element audio");
    Require(stop({"<audio>", "<track kind=metadata default src=x>"}) == "1 element track");
    Require(stop({"<video>", "<track kind=metadata default src=x>"}) == "1 element track");
    Require(stop({"<video>", "<track kind=metadata default sr", "c=x>"}) == "2 element track");
    Require(stop({"<video>", "<track kind=captions default src=x>", "a</video>", "<track kind=metadata default src=x>"}).empty());
    Require(stop({"<object>", "<param>"}) == "1 element object");
    Require(stop({"<object>", "<embed src=x>"}) == "1 element embed");
    Require(stop({"<object>", "<b><param></b>", "<img src=x>a</object>"}).empty());
    Require(stop({"<object>x", "<param name=a>"}) == "1 element object");
    Require(stop({"<div>", "<param name=a>", "<object></object>"}).empty());
    Require(stop({"<picture>", "<source srcset=x>", "<b>", "</b>", "<img>"}).empty());
    Require(stop({"<style>", "@import", " 'x';", "p{}", "</style>"}).empty());
    Require(stop({"<svg><style>", "@import 'x';", "<g>", "</g>", "</style>"}).empty());
    Require(stop({"<p>x", "<html lang=a>", "<html manifest=x>"}) == "2 attribute manifest");
    Require(stop({"<p>x", "<body class=a>", "<body background=x>"}).empty());
    Require(stop({"<table>", "<tr>", "<embed src=x>"}) == "2 element embed");
    Require(stop({"<template>", "<embed src=x>", "</template>", "<embed>"}).empty());
    Require(stop({"<form>", "</form>", "<input type=hidden>", "<input>"}) == (is613 ? "" : "3 element form"));
    Require(stop({"<button>", "</button>", "<form>"}) == (is613 ? "" : "2 element form"));
    Require(stop({"<form><b>", "</b></form>", "<frameset>", "</frameset>"}).empty());
    Require(stop({"<p>", "<audio src=x></audio><frameset>"}) == "1 element audio");
    Require(stop({"<b background=x><p>", "x</b>", "y"}).empty());
}

void TestPlacedElements() {
    const auto placed = [](std::string_view text) {
        std::string names;
        const auto note = [&](Dom::Element& element) { names += EncodeUtf8(Dom::UnitsOf(element.tagName->m_localName)) + " "; };
        const auto document = Dom::CreateDocument(true, {true, false, "Document reader tests", {}, nullptr, {}, note}, {});
        Html::DocumentParser parser(*document);
        parser.Append(std::u16string(text.begin(), text.end()));
        return names;
    };
    Require(placed("<p>a<br>b") == "html head body p br ");
    Require(placed("<b><p>x</b>") == "html head body b p p b ");
    Require(placed("<b><i><p>x</b>") == "html head body b i p p i b ");
    Require(placed("<p><html a=b><body c=d>") == "html head body p html body ");
}

void TestUncheckedElements() {
    UncheckedElements unchecked;
    const auto note = [&](Dom::Element& element) { unchecked.Add(element); };
    const auto document = Dom::CreateDocument(true, {true, false, "Document reader tests", {}, nullptr, {}, note}, {});
    Html::DocumentParser parser(*document);
    const auto check = [&](std::u16string_view text, std::size_t placed) {
        parser.Append(text);
        Require(unchecked.elements.size() == placed);
        CheckDocument(*document, unchecked, {}, "Document reader tests");
        Require(unchecked.elements.empty());
    };
    check(u"<p>a<b>b", 5);
    check(u"c", 0);
    check(u"</b><i>d", 1);
    check(u"<style>p{", 1);
    check(u"}</style>", 0);
    check(u"<body><body><html><html>", 0);
    check(u"<body a><body b><body a b>", 1);
    check(u"<html a><body c><html b><body c><html a>", 2);
    check(u"</i><div><b><div>x</b>", 4);
    unchecked = {};
}

void TestDocumentsAreFreed() {
    const auto count = Dom::AllDocumentsMap().KeyCount();
    for (const std::string_view text : {"<picture><source srcset=a></picture>", "<style>p{", "<svg><style>p{", "<p>x"}) {
        for (const bool isStopped : {false, true}) {
            Page page("utf-8");
            page.Add(text);
            Require(Dom::AllDocumentsMap().KeyCount() == count + 1);
            if (isStopped) page.reader.Stop();
        }
        Require(Dom::AllDocumentsMap().KeyCount() == count);
        Dom::Ref<Dom::Document> document;
        {
            Page page("utf-8");
            page.Add(text);
            document = Dom::Ref<Dom::Document>(&page.reader.Document());
        }
        Require(Dom::AllDocumentsMap().KeyCount() == count + 1);
        document = nullptr;
        Require(Dom::AllDocumentsMap().KeyCount() == count);
    }
    try {
        Page("utf-8").Add("<video><source>");
        Require(false);
    } catch (const std::runtime_error&) {
    }
    Require(Dom::AllDocumentsMap().KeyCount() == count);
}

}  // namespace

int main() {
    try {
        for (const std::uint32_t version : {0x05500000, 0x08600000, 0x09000000}) {
            ProgramSdkVersion::Set(version);
            TestPieces();
            TestTreeWhileReading();
            TestTitles();
            TestInsecureContent();
            TestStops();
            TestEncodingOverPieces();
            TestUnfinishedBytes();
            TestNeedsOverPieces();
            TestUncheckedElements();
            TestPlacedElements();
            TestDocumentsAreFreed();
        }
        ProgramSdkVersion::Set(0);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    return 0;
}
