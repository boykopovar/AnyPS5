#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/PageFiles.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace NKWebKit;

constexpr std::size_t kLittleText = 200;

std::string Letters(std::size_t count) {
    std::string text;
    for (std::size_t index = 0; index < count; ++index) text += index % 5 ? "a" : " a";
    return text;
}

std::string Sheets(std::string_view attributes) {
    std::string text;
    for (const char* name : {"one.css", "two.css"}) text += "<link " + std::string(attributes) + " href=" + name + ">";
    return text;
}

struct Row {
    std::string body;
    bool isShownBefore900{};
    bool isShownAtTheEnd{};
    bool isShownWhileReading{};
};

const std::string kPrint = "rel=stylesheet media=print";

std::vector<Row> Rows() {
    const auto print = Sheets(kPrint), active = Sheets("rel=stylesheet"), other = Sheets("rel='alternate stylesheet' title=x");
    const auto little = "<p>" + Letters(kLittleText), much = "<p>" + Letters(kLittleText + 1);
    const std::string policy = "<meta http-equiv=Content-Security-Policy content='style-src http:'>";
    return {
        {print + little, false, true, false},
        {print + much, true, true, true},
        {other + little, false, true, false},
        {other + much, true, true, true},
        {active + much, false, false, false},
        {"<body>" + much + active, true, true, true},
        {"<body>" + active + much, false, false, false},
        {"<body>" + little + active, false, false, false},
        {print + little + "<p hidden>" + Letters(50), false, true, false},
        {print + little + "<p style='color: red; Display : none'>" + Letters(50), false, true, false},
        {print + little + "<template>" + Letters(50) + "</template><noembed>" + Letters(50) + "</noembed><input type=hidden value=" + std::string(50, 'a') + ">", false, true, false},
        {"<title>" + Letters(300) + "</title>" + print + little, false, true, false},
        {print + little + "<input value=a>", true, true, true},
        {print + little + "<input placeholder=a>", true, true, true},
        {print + little + "<textarea>a</textarea>", true, true, true},
        {print + little + "<select><option>a<option>b</select>", true, true, true},
        {print + little + "<select multiple><option>a</select>", false, true, false},
        {print + "<p>" + Letters(kLittleText) + "<select><option>a<option selected></select>", false, true, false},
        {print + little + "<svg><g>" + Letters(50) + "</g></svg><svg><text><desc>" + Letters(50) + "</desc></text><metadata>" + Letters(50) + "</metadata></svg><details><summary></summary>" + Letters(50) + "<p>" + Letters(50) + "</p></details>", false, true, false},
        {print + little + "<details>" + Letters(50) + "</details><option>" + Letters(50) + "</option><optgroup>" + Letters(50) + "</optgroup><canvas>" + Letters(50) + "</canvas><p style='visibility: hidden'>" + Letters(50) + "</p>", false, true, false},
        {print + little + "<svg><text>" + Letters(50) + "</text></svg>", true, true, true},
        {print + little + "<svg><text><tspan><a>" + Letters(50) + "</a></tspan></text></svg>", true, true, true},
        {print + little + "<svg><foreignObject><p>" + Letters(50) + "</p></foreignObject></svg>", true, true, true},
        {print + little + "<details open>" + Letters(50) + "</details>", true, true, true},
        {print + little + "<details>" + Letters(50) + "<summary>" + Letters(50) + "</summary></details>", true, true, true},
        {print + little + "<dialog open>" + Letters(50) + "</dialog>", true, true, true},
        {print + little + "<input type=submit>", true, true, true},
        {print + little + "<input type=file>", true, true, true},
        {print + little + "<textarea placeholder=" + Letters(50) + "></textarea>", true, true, true},
        {print + little + "<dialog>" + Letters(50) + "</dialog>", ProgramWebKitVersion() == WebKitVersion::V610, true, false},
        {print + "<p>" + Letters(kLittleText - 5) + "</p><input type=reset>", false, true, false},
        {print + little + "<svg><desc><p>" + Letters(50) + "</p></desc></svg>", false, true, false},
        {"<body>" + active + "<frameset></frameset>", false, false, false},
        {print + "<body style='color: red; Opacity : 0.0 !important'>" + much, false, false, false},
        {print + "<body style=opacity:0%>" + much, false, false, false},
        {policy + print + "<body style=opacity:0>" + much, true, true, true},
        {policy + print + little + "<p style=display:none>" + Letters(50), true, true, true},
        {policy + print + little + "<p hidden style=display:block>" + Letters(50), false, true, false},
        {print + "<body style='fill-opacity: 0; opacity: 0; opacity: .5'>" + much, true, true, true},
        {print + "<body style='fill-opacity: 0'>" + much, true, true, true},
        {"<head hidden>" + active + "</head>" + much, false, false, false},
        {print + "<body style=visibility:hidden>" + little, false, false, false},
        {print + "<body style=visibility:collapse>" + much, false, false, false},
        {print + "<body style=display:none>" + much, false, false, false},
        {print + "<body hidden>" + much, false, false, false},
        {print + "<body style=display:contents>" + much, false, false, false},
        {print + "<body hidden style=display:block>" + much, true, true, true},
        {"<html style=opacity:0>" + print + much, false, false, false},
        {print + "<body style='opacity:0!important;opacity:1'>" + much, false, false, false},
        {print + "<body style='opacity: 0 ! Important; opacity: 1 !important'>" + much, true, true, true},
        {print + "<body style='opacity:0 !x'>" + much, true, true, true},
        {print + "<body style='/*x*/opacity/**/:/**/0'>" + much, false, false, false},
        {print + "<body style='opa/**/city:0'>" + much, true, true, true},
        {print + "<body style='opacity:0;/*opacity:1'>" + much, false, false, false},
        {"<html style=display:contents>" + print + much, true, true, true},
        {print + "<body style='opacity: 0; opacity: bogus'>" + much, false, false, false},
        {print + little + "<p hidden style='display: bogus'>" + Letters(50), false, true, false},
        {print + little + "<p hidden style='display: block'>" + Letters(50), true, true, true},
        {print + little + "<p style='visibility: hidden; visibility: visible'>" + Letters(50), true, true, true},
    };
}

void AddSheets(PageFiles& files, std::vector<DocumentFile> found) {
    for (auto& request : found) {
        if (request.kind != FileKind::Sheet) std::abort();
        const SheetUse use{{}, {}, request.owner, request.isInactive, request.isAlternate};
        const auto address = EncodeUtf8(Dom::UnitsOf(request.url.impl));
        files.Add(std::move(request), address, nullptr)->uses.push_back(use);
    }
}

void TestManyComments() {
    std::string page = "<!doctype html>" + Sheets(kPrint) + "<body style='";
    for (int count = 0; count < 2000000; ++count) page += "/**/";
    page += "opacity:0'><p>" + Letters(kLittleText + 1);
    DocumentReader reader({{}, {}, Dom::ParseUrl({}, WtfAbi::MakeString(u"http://a.test/")), true, u"text/html"}, {{}, false, true, true}, nullptr, "First layout tests");
    reader.Read(std::vector<std::uint8_t>(page.begin(), page.end()), true);
    PageFiles files("First layout tests", 1);
    AddSheets(files, files.finder.FindNew(reader.TakePlacedElements()));
    std::fputs("libSceNKWebKit first layout: nothing after this line means that comments in a style attribute take too long\n", stderr);
    if (!files.HoldsLayout(reader.Document(), false)) std::abort();
}

void TestFirstLayout() {
    for (const auto& row : Rows()) {
        const std::string page = "<!doctype html>" + row.body;
        const std::vector<std::uint8_t> bytes(page.begin(), page.end());
        for (const bool isReading : {false, true}) {
            DocumentReader reader({{}, {}, Dom::ParseUrl({}, WtfAbi::MakeString(u"http://a.test/")), true, u"text/html"}, {{}, false, true, true}, nullptr, "First layout tests");
            reader.Read(bytes, true);
            PageFiles files("First layout tests", 1);
            AddSheets(files, files.finder.FindNew(reader.TakePlacedElements()));
            const bool isShown = !files.HoldsLayout(reader.Document(), isReading);
            const bool expected = ProgramWebKitVersion() != WebKitVersion::V616 ? row.isShownBefore900 : isReading ? row.isShownWhileReading : row.isShownAtTheEnd;
            if (isShown == expected) continue;
            std::fprintf(stderr, "libSceNKWebKit first layout: %s is %s%s\n", page.c_str(), isShown ? "shown" : "held", isReading ? " while it is read" : "");
            std::abort();
        }
    }
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const auto program : {std::uint32_t{0x05000000}, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(program);
        TestFirstLayout();
    }
    TestManyComments();
    return 0;
}
