#include "prx/libSceNKWebKit/src/DataAddress.hpp"
#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/FileQueue.hpp"
#include "prx/libSceNKWebKit/src/LinkHeader.hpp"
#include "prx/libSceNKWebKit/src/PageFiles.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SheetImports.hpp"
#include "prx/libSceNKWebKit/src/SourceSet.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace std::literals;
using namespace NKWebKit;

constexpr std::uint32_t kPrograms[] = {0x05000000, ProgramSdk::Sdk800, ProgramSdk::Sdk900};

void Expect(std::string_view actual, std::string_view expected, std::string_view subject) {
    if (actual == expected) return;
    std::fprintf(stderr, "libSceNKWebKit files of a page: %.*s gives \"%.*s\" instead of \"%.*s\"\n", static_cast<int>(subject.size()), subject.data(), static_cast<int>(actual.size()), actual.data(), static_cast<int>(expected.size()), expected.data());
    std::abort();
}

std::string Joined(const std::vector<std::u16string>& texts) {
    std::string joined;
    for (const auto& text : texts) joined += (joined.empty() ? "" : " ") + EncodeUtf8(text);
    return joined;
}

void TestSourceSets() {
    struct Row {
        std::u16string_view sourceSet;
        std::u16string_view source;
        float deviceScale;
        std::string_view chosen;
    };
    constexpr Row rows[] = {
        {u"", u"s", 1, "s"},
        {u"", u"", 1, ""},
        {u"a", u"s", 1, "a"},
        {u"a 2x", u"s", 1, "s"},
        {u"a 2x", u"s", 2, "a"},
        {u"a 2x", u"s", 1.5f, "a"},
        {u"a 2x", u"s", 3, "a"},
        {u"a 1x, b 2x, c 3x", u"s", 2, "b"},
        {u"c 3x, b 2x, a 1x", u"", 2, "b"},
        {u"a .5x", u"", 1, "a"},
        {u"a 2x, b 2x", u"", 2, "a"},
        {u"a,b", u"", 1, "a,b"},
        {u"a, b 2x", u"", 2, "b"},
        {u" ,, a 2x ,b", u"", 1, "b"},
        {u"a 2y, b 2x", u"s", 2, "b"},
        {u"a 2x 3x", u"s", 2, "s"},
        {u"a -1x", u"s", 1, "s"},
        {u"a 1.x", u"s", 1, "s"},
        {u"a 1e1x", u"s", 10, "a"},
        {u"a 5h", u"s", 1, "s"},
        {u"a f(b, c 2x) , d 2x", u"s", 2, "d"},
        {u"a 100w", u"s", 1, "a"},
        {u"a 0w", u"s", 1, "s"},
        {u"a 100w 50h", u"s", 1, "a"},
        {u"a 100w, b 200w", u"s", 1, "a?"},
        {u"a 100w, a 200w", u"s", 1, "a"},
    };
    for (const auto& row : rows) {
        const auto chosen = ChooseImage(row.sourceSet, row.source, row.deviceScale);
        Expect(EncodeUtf8(chosen.address) + (chosen.dependsOnPageWidth ? "?" : ""), row.chosen, EncodeUtf8(row.sourceSet));
    }
}

std::string Describe(const HeaderLink& link) {
    std::string text = EncodeUtf8(link.address) + "=" + EncodeUtf8(link.relation);
    const auto add = [&text](std::string_view name, const std::u16string& value) {
        if (!value.empty()) text += " " + std::string(name) + ":" + EncodeUtf8(value);
    };
    add("as", link.destination);
    add("type", link.mimeType);
    add("media", link.media);
    add("nonce", link.nonce);
    add("policy", link.referrerPolicy);
    if (link.isCrossOrigin) text += " cors:" + EncodeUtf8(link.crossOrigin);
    return text;
}

void TestLinkHeaders() {
    const std::pair<std::u16string_view, std::string_view> rows[] = {
        {u"", ""},
        {u"<a>; rel=preload; as=image", "a=preload as:image"},
        {u" < a >;REL=\"preload\" ; As='style'", "a =preload as:style"},
        {u"<a>; rel=preload, <b>; rel=next", "a=preload|b=next"},
        {u"<a>; rel=preload; rel=next", "a=preload"},
        {u"<a>", ""},
        {u"<>; rel=preload", ""},
        {u"<a>; rel", ""},
        {u"<a>; other; rel=preload", "a=preload"},
        {u"<a>; other=1; rel=preload", "a=preload"},
        {u"<a>; rel=preload; anchor=x", ""},
        {u"a; rel=preload, <b>; rel=preload", "b=preload"},
        {u"<a> rel=preload", ""},
        {u"<a>; rel=preload; crossorigin", "a=preload cors:"},
        {u"<a>; rel=preload; crossorigin; as=style", "a=preload as:style cors:"},
        {u"<a>; rel=preload; crossorigin=; as=style", "a=preload as:style cors:"},
        {u"<a>; rel=preload; crossorigin=\"x", "a=preload cors:x"},
        {u"<a>; rel=preload; crossorigin , <b>; rel=preload", "a=preload cors:|b=preload"},
        {u"<a>; rel=preload; crossorigin;;", "a=preload cors:"},
        {u"<a>; rel=preload; crossorigin x", ""},
        {u"<a>; rel=preload; as=image x", ""},
        {u"<a>; rel=preload; as=style; as", "a=preload"},
        {u"<a>; rel=preload; as=style; as=", "a=preload"},
        {u"<a>; rel=preload; title", ""},
        {u"<a>; rel=preload; title=", ""},
        {u"<a>; rel=preload; type", ""},
        {u"<a>; rel=preload; type=", ""},
        {u"<a>; rel=preload; media", ""},
        {u"<a>; rel=preload; media=", ""},
        {u"<a>; rel=preload; rev", ""},
        {u"<a>; rel=preload; hreflang", ""},
        {u"<a>; rel=preload; imagesrcset", "a=preload"},
        {u"<a>; rel=preload; imagesizes=", "a=preload"},
        {u"<a>; rel=preload; nonce", "a=preload"},
        {u"<a>; rel=preload; referrerpolicy=", "a=preload"},
        {u"<a>; rel=preload; fetchpriority", "a=preload"},
        {u"<a>; rel=preload; foo bar", ""},
        {u"<a>; rel=preload; foo=\"a", "a=preload"},
        {u"<a>; rel=preload; crossorigin=use-credentials; type=text/css; media=\"a, b\"", "a=preload type:text/css media:a, b cors:use-credentials"},
        {u"<a>; rel=\"pre\\\"load\"", "a=pre\\\"load"},
        {u"<a>; rel=\"preload", ""},
        {u"<a>; rel=preload;", "a=preload"},
        {u"<a,b>; rel=preload", "a,b=preload"},
    };
    for (const auto& [header, expected] : rows) {
        std::string text;
        for (const auto& link : ReadLinkHeader(header)) text += (text.empty() ? "" : "|") + Describe(link);
        Expect(text, expected, EncodeUtf8(header));
    }
    const auto links = ReadLinkHeader(u"<a>; rel=preload; nonce=n; referrerpolicy=origin");
    Expect(Describe(links.at(0)), ProgramWebKitVersion() == WebKitVersion::V616 ? "a=preload nonce:n policy:origin" : "a=preload", "the later parameters");
}

void TestSheets() {
    struct Row {
        std::u16string_view text;
        std::string_view imports;
        std::string_view others;
        bool mayImportMore = false;
    };
    const Row rows[] = {
        {u"", "", ""},
        {u"@import 'a';", "a", ""},
        {u"@IMPORT url(a) print; @import url( \"b\" );", "a b", ""},
        {u"@import 'a'", "a", ""},
        {u"@charset \"x\"; @import 'a'; @import 'b';", "a b", ""},
        {u"@import 'a'; @namespace x 'n'; @import 'b';", "a", ""},
        {u"p { color: red } @import 'a';", "", ""},
        {u"@media print { @import 'b'; } @import 'a';", "", "b"},
        {u"@font-face { src: url(f) } @import 'a';", "", "f"},
        {u"@unknown; @import 'a';", "a", ""},
        {u"<!-- @import 'a'; -->", "a", ""},
        {u"/* @import 'a'; */ @import 'b';", "b", ""},
        {u"p { background: url(i), url( 'j' ) } q { content: '' }", "", "i j"},
        {u"@import a;", "", ""},
        {u"@import url('a' b);", "", ""},
        {u"@import '';", "", ""},
        {u"p:strange(x) { }", "", ""},
        {u"@counter-style a { symbols: url(f) } @import 'a';", ProgramWebKitVersion() == WebKitVersion::V616 ? "" : "a", "f", ProgramWebKitVersion() == WebKitVersion::V616},
    };
    for (const auto& row : rows) {
        const auto files = FilesOfSheet(WtfAbi::MakeString(row.text));
        const auto subject = EncodeUtf8(row.text);
        Expect(Joined(files.imports), row.imports, subject);
        Expect(Joined(files.others), row.others, subject);
        Expect(files.mayImportMore ? "unsure" : "sure", row.mayImportMore ? "unsure" : "sure", subject);
    }
    const bool hasLayers = ProgramWebKitVersion() != WebKitVersion::V610;
    Expect(Joined(FilesOfSheet(WtfAbi::MakeString(u"@layer a, b.c; @import 'a'; @layer d; @import 'b';")).imports), hasLayers ? "a" : "a b", "a layer statement");
}

void TestSheetsThatChangeStyle() {
    struct Row {
        std::u16string_view text;
        bool in610{};
        bool in613{};
        bool in616{};
    };
    const Row rows[] = {
        {u"p{color:red}", true, true, true}, {u"p{color:red", true, true, true}, {u"p{}p{color:red}", true, true, true}, {u"/* x */ p { ; color : red }", true, true, true}, {u"@charset 'x';p{color:red}", true, true, true},
        {u"p{color:red}@import 'a';", true, true, true}, {u"@import 'a';p{color:red}", true, true, true}, {u"@media{p{color:red}}", true, true, true}, {u"@media SCREEN{p{color:red}}", true, true, true},
        {u"@media print, screen{p{color:red}}", true, true, true}, {u"@media print{@media screen{@font-face{}}}", true, true, true},
        {u"@font-face{}", true, true, true}, {u"@PAGE{}", true, true, true}, {u"@keyframes a{}", true, true, true}, {u"@-webkit-keyframes a{}", true, true, true}, {u"@supports (x:y){}", true, true, true},
        {u"@layer a{}", false, true, true}, {u"@font-palette-values --a{}", false, true, true}, {u"@container (width>1px){}", false, false, true}, {u"p{&{color:red}}", false, false, true}, {u"p{&{}color:red}", false, false, true}, {u"p{&{};color:red}", true, true, true}, {u"@property --a{}", false, false, true},
        {u"*{color:red}", true, true, true}, {u"body#a.b>P{color:red}", true, true, true}, {u".c,.b{color:red}", true, true, true}, {u".c{color:red}", false, false, false}, {u"#c,i{color:red}", false, false, false}, {u"p body{color:red}", false, false, false}, {u".c{color:red}p{color:red}", true, true, true}, {u".c:hover{color:red}", true, true, true},
        {u"p{}@layer a;", false, true, true}, {u"p{}@layer a", false, true, true}, {u".c{}@layer a, b;", false, true, true}, {u"@import 'a';@layer a;", false, true, true}, {u"@namespace 'a';@layer a;", false, true, true}, {u"@media print{}@layer a;", false, true, true}, {u"@media print{@layer a;}", false, true, true},
        {u"@charset 'x';@layer a;@layer b;", false, false, false}, {u"p!{}@layer a;", false, false, false}, {u"@import;@layer a;", false, false, false}, {u"@namespace;@layer a;", false, false, false}, {u"@font-face x{}@layer a;", false, false, false}, {u"p{}@layer 1;", false, false, false}, {u"p{}@foo a;", false, false, false},
        {u"", false, false, false}, {u" /* p{color:red} */ ", false, false, false}, {u"p", false, false, false}, {u"p{", false, false, false}, {u"p{}", false, false, false}, {u"p{color}", false, false, false}, {u"p{color:}", false, false, false}, {u"p{color: ;}", false, false, false}, {u":x(y){color:red}", false, false, false},
        {u"@import 'a';", false, false, false}, {u"@charset 'x';", false, false, false}, {u"@namespace 'a';", false, false, false}, {u"@layer a;", false, false, false}, {u"@font-face x{}", false, false, false}, {u"@foo{}", false, false, false}, {u"@keyframes{}", false, false, false}, {u"@page :x{}", false, false, false}, {u"@media print{}", false, false, false},
        {u"@media print{p{color:red}}", false, false, false}, {u"@media TV , print{p{color:red}}", false, false, false}, {u"@media print{@media screen{p{color:red}}}", false, false, false},
    };
    const std::string_view page = "<!doctype html><body id=a class=b><p>x</p>";
    DocumentReader reader({{}, {}, {}, true, u"text/html"}, {}, nullptr, "Page file tests");
    reader.Read(std::vector<std::uint8_t>(page.begin(), page.end()), true);
    auto& document = reader.Document();
    for (const auto& row : rows) {
        const auto version = ProgramWebKitVersion();
        const bool expected = version == WebKitVersion::V610 ? row.in610 : version == WebKitVersion::V613 ? row.in613 : row.in616;
        Expect(MayChangeStyle(WtfAbi::MakeString(row.text), document) ? "yes" : "no", expected ? "yes" : "no", EncodeUtf8(row.text));
    }
    const std::string_view quirky = "<body id=a>";
    DocumentReader quirkyReader({{}, {}, {}, true, u"text/html"}, {}, nullptr, "Page file tests");
    quirkyReader.Read(std::vector<std::uint8_t>(quirky.begin(), quirky.end()), true);
    const auto upper = WtfAbi::MakeString(u"#A{color:red}");
    Expect(MayChangeStyle(upper, document) ? "yes" : "no", "no", "a name in another case");
    Expect(MayChangeStyle(upper, quirkyReader.Document()) ? "yes" : "no", "yes", "a name in another case in quirks mode");
    std::string many = "<!doctype html><body>";
    for (int index = 0; index < 20000; ++index) many += "<p>";
    DocumentReader manyReader({{}, {}, {}, true, u"text/html"}, {}, nullptr, "Page file tests");
    manyReader.Read(std::vector<std::uint8_t>(many.begin(), many.end()), true);
    std::u16string sheet;
    for (const auto& [rules, expected] : {std::pair{90, "no"}, {110, "yes"}}) {
        sheet.clear();
        for (int index = 0; index < rules; ++index) sheet += u".c{color:red}";
        Expect(MayChangeStyle(WtfAbi::MakeString(sheet), manyReader.Document()) ? "yes" : "no", expected, "many selectors for many elements");
    }
    for (const auto& [selectors, expected] : {std::pair{90, "no"}, {110, "yes"}}) {
        sheet = u".c";
        for (int index = 1; index < selectors; ++index) sheet += u",.c";
        sheet += u"{color:red}";
        Expect(MayChangeStyle(WtfAbi::MakeString(sheet), manyReader.Document()) ? "yes" : "no", expected, "a long list of selectors for many elements");
    }
    std::u16string deep;
    for (int index = 0; index < 20000; ++index) deep += u"@media{";
    MayChangeStyle(WtfAbi::MakeString(deep), document);
}

void TestRulesBeforeImports() {
    struct Row {
        std::string_view imports;
        std::vector<std::u16string_view> rules;
    };
    const Row rows[] = {
        {"---", {u"@supports (color: red) {}", u"@supports not (color: red) {}", u"@supports not(color: red) {}", u"@supports NOT (color: red) {}", u"@supports (color: red) and (top: 0) {}", u"@supports (color: red)and (top: 0) {}", u"@supports (color: red) or (top: 0) or (left: 0) {}", u"@supports (foo(x)) {}", u"@supports (foo) {}", u"@supports () {}", u"@supports ((color: red) and (top: 0)) {}", u"@keyframes a {}", u"@-webkit-keyframes a {}", u"@-webkit-keyframes \"a\" {}", u"@page {}", u"@page a {}", u"@page :first {}", u"@page :LEFT {}", u"@page a:right {}", u"@media nope nope {}", u"@media {}", u"@font-face {}", u"x", u"x;", u"{ } p", u"} ", u"p { ; }", u"p {}", u"p q {}", u"p>q {}", u"p + q ~ r {}", u"* {}", u"#a {}", u".a {}", u"[a] {}", u"[a=b] {}", u"[a=\"b\" i] {}", u"[a {}", u"[a~=b] {}", u"[*|a] {}", u"[|a] {}", u"*|p {}", u"|p {}", u"*|* {}", u"p:hover {}", u"p:HOVER {}", u"p:first-child {}", u"p:nth-child(2n+1) {}", u"p:nth-child(2n+1 of .a) {}", u"p:nth-last-child(even) {}", u"p:nth-of-type(n) {}", u"p:not(.a) {}", u"p:not(.a, .b) {}", u"p:is(.a, .b) {}", u"p:where(.a) {}", u"p:matches(.a) {}", u"p:-webkit-any(.a) {}", u"p:lang(\"en\", fr) {}", u"p:dir(ltr) {}", u"p:dir(x) {}", u"p:host {}", u":host {}", u":host(p) {}", u":-webkit-any-link {}", u":focus-within {}", u":placeholder-shown {}", u":-webkit-drag {}", u":window-inactive {}", u"p::before {}", u"p:before {}", u"p::after {}", u"p::first-line {}", u"p:first-line {}", u"p::first-letter {}", u"p::selection {}", u"p::marker {}", u"p::placeholder {}", u"p::-webkit-foo {}", u"p::-webkit-scrollbar-thumb:hover {}", u"p::-webkit-scrollbar-button:start:increment {}", u"p::-webkit-input-placeholder {}", u"p::-webkit-file-upload-button {}", u"p::part(a) {}", u"p::part(a b) {}", u"p::part(a):hover {}", u"p::part(a)::before {}", u"p::slotted(p) {}", u"::cue {}", u"::cue(b) {}", u"p::selection:window-inactive {}", u"p:hover::before {}", u"p, q {}", u"p::before, q {}", u"p.a#b[c]:hover {}", u"p:not(p:not(p)) {}", u"p:nth-child(2n + 1) {}", u"p:nth-child(2n+ 1) {}", u"p:nth-child(-n+3) {}", u"p:nth-child(n-3) {}", u"p :hover {}", u"::-webkit- {}", u"::-webkit-FOO {}"}},
        {"--y", {u"@supports (color: red) and(top: 0) {}", u"@supports (color: red) and/**/(top: 0) {}", u"@supports not/**/(color: red) {}", u"@keyframes none {}", u"@keyframes initial {}", u"@keyframes default {}", u"@keyframes revert-layer {}", u"@-webkit-keyframes none {}", u"p:nth-last-of-type(odd of p) {}"}},
        {"yyy", {u"@supports (color: red) and (top: 0) or (left: 0) {}", u"@supports (color: red) xor (top: 0) {}", u"@supports (color: red) nand (top: 0) {}", u"@supports color: red {}", u"@supports {}", u"@supports (top: 0) x {}", u"@supports [top: 0] {}", u"@supports \"x\" {}", u"@keyframes a b {}", u"@keyframes {}", u"@keyframes 1 {}", u"@-moz-keyframes a {}", u"@page a :right {}", u"@page :blank {}", u"@page : first {}", u"@page a b {}", u"@page 1 {}", u"@layer a. b {}", u"@layer a b {}", u"@layer a, b {}", u"@layer 1 {}", u"@font-palette-values a {}", u"@font-palette-values --a b {}", u"@font-palette-values {}", u"@container a {}", u"@container {}", u"@container none (width > 1px) {}", u"@container initial (width > 1px) {}", u"@container (width > 1px) and (height > 1px) or (top) {}", u"@container \"a\" (width > 1px) {}", u"@container (width > 1px) x {}", u"@container and (width > 1px) {}", u"@container not (width > 1px) and (height > 1px) {}", u"@property a {}", u"@property abc {}", u"@property --a b {}", u"@property {}", u"@namespace a \"b\" {}", u"@charset \"x\" {}", u"@import 'zz' {}", u"@unknown x {}", u"@font-face x {}", u"@unknown { @media x { } }", u"@supports (top:0);", u"@page;", u"@keyframes a;", u"@layer a;", u"@layer;", u"@nope;", u"{}", u"p! {}", u"p, {}", u",p {}", u"p > {}", u"> p {}", u"p || q {}", u"#1 {}", u".1 {}", u"[a=\"b\" s] {}", u"[a=b x] {}", u"[a^=] {}", u"[a|b] {}", u"[x|a] {}", u"x|p {}", u"p:nope {}", u"p:nope(x) {}", u"p:nth-child(x) {}", u"p:nth-child() {}", u"p:not() {}", u"p:not(:nope) {}", u"p:any(.a) {}", u"p:lang() {}", u":host(p q) {}", u":host-context(p) {}", u":target-within {}", u":first {}", u"p::nope {}", u"p:-webkit-foo {}", u"p::-moz-foo {}", u"p::-moz-selection {}", u"p::-ms-clear {}", u"p:-webkit-input-placeholder {}", u"p::-internal-foo {}", u"p::-webkit-foo p {}", u"p::-webkit-foo(x) {}", u"p::part() {}", u"::slotted(p q) {}", u"::slotted() {}", u"::details-content {}", u"p::before:hover {}", u"p::before::after {}", u"p::before::marker {}", u"p::before q {}", u"p::before.a {}", u"p::first-line:hover {}", u"p::-webkit-scrollbar.a {}", u"p::after:first-child {}", u"p /deep/ q {}", u"p >>> q {}", u"p, q:nope {}", u"1p {}", u"p% {}", u"p/q {}", u"p$ {}", u"p:not(::before) {}", u"p:nth-child(2 of :nope) {}", u"p:nth-child(+ 2n) {}", u"p:hover(x) {}", u"p:lang {}", u"p:not {}", u"p:nth-child {}", u"p::part {}", u"p: hover {}", u"p:: before {}", u":-internal-animating-full-screen-transition {}", u":autofill-strong-password {}", u":full-page-media {}", u"::-khtml-foo {}", u"::scrollbar {}"}},
        {"y--", {u"@supports selector(p) {}", u"@supports selector(p:nope) {}", u"@supports selector(p) and (top: 0) {}", u"@supports (top: 0) and selector(p) {}", u"@supports not selector(p) {}", u"@layer {}", u"@layer a {}", u"@layer a.b {}", u"@font-palette-values --a {}", u":autofill {}", u":playing {}", u":volume-locked {}", u"p::backdrop {}", u"p::file-selector-button {}"}},
        {"yy-", {u"@supports foo(x) {}", u"@supports font-format(woff) {}", u"@supports font-tech(variations) {}", u"@supports not foo(x) {}", u"@keyframes \"a\" {}", u"@container (width > 1px) {}", u"@container not (width > 1px) {}", u"@container a not (width > 1px) {}", u"@container (width > 1px) and (height > 1px) {}", u"@container (width > 1px) or (height > 1px) {}", u"@container a style(--a) {}", u"@container () {}", u"@container size(width > 1px) {}", u"@container auto (width > 1px) {}", u"@property --a {}", u"@property --a { syntax: \"*\"; inherits: true }", u"@property --a { syntax: \"nope\"; inherits: true }"}},
        {"yy?", {u"@counter-style a {}", u"@font-feature-values a {}", u"@counter-style a { system: cyclic; symbols: x }", u"@counter-style a { symbols: x }", u"@counter-style a { system: numeric; symbols: x }", u"@font-feature-values a { @styleset { b: 1 } }", u":fullscreen {}", u":modal {}", u":popover-open {}", u":user-invalid {}", u":user-valid {}", u"p::BEFORE {}", u"p::-WEBKIT-foo {}", u"p::-apple-foo {}", u"& {}", u"p & {}"}},
        {"yyy", {u"@property --{}", u"@property --a b{}", u"@property --a;", u"@layer a,b{}", u"p::slotted(a):hover{}", u"p::slotted(a)::selection{}", u"p::part(a):first-child{}", u"p::before:hover{}", u"p::before:not(:hover){}", u"p::cue(b):not(:hover){}", u":host(a>b){}", u"p:not(:nope){}"}},
        {"yy-", {u"@property --- {}"}},
        {"y--", {u"@font-palette-values --{}", u"@layer --{}", u"p:-webkit-any(a b){}", u":-webkit-any(a>b){}", u"p:-webkit-any(a > b, c){}", u"p::slotted(a)::before{}", u"p::slotted(a):before{}", u"p::slotted(a)::after{}", u"p::before:-webkit-any(:hover){}", u"p::before:is(a){}", u"p:is(:backdrop, a){}"}},
        {"---", {u":-webkit-any(a, b){}", u"p:is(a > b, c){}", u":where(a+b){}", u"p::part(a)::before{}", u"p::part(a):hover{}", u"p::-webkit-scrollbar:not(:hover){}", u"p::-webkit-foo:hover{}", u"p::before, a:not(b){}"}},
        {"?--", {u"p::part(a):is(:hover){}", u"p::before:not(a){}", u":-webkit-any(p::before){}"}},
        {"?yy", {u"p::part(a):not(.a){}", u"p::-webkit-scrollbar:not(:hover,:focus){}", u":host(p::before){}"}},
        {"--y", {u":host(a, b){}", u":not(:host(a, b)){}"}},
        {"?-?", {u":is(p:nth-of-type(2 of p)){}"}},
        {"?--", {u"p:is() {}", u"p:is(:nope) {}", u"p:is(:nope, p) {}", u"p:is(::before) {}"}},
        {"y?\?", {u"p:has(.a) {}", u"p:has(> .a) {}", u"p:has() {}", u"p:has(:nope) {}", u"p:has(:has(.a)) {}", u":focus-visible {}"}},
    };
    const auto version = ProgramWebKitVersion();
    const std::size_t column = version == WebKitVersion::V610 ? 0 : version == WebKitVersion::V613 ? 1 : 2;
    for (const auto& row : rows) {
        for (const auto rule : row.rules) {
            const auto files = FilesOfSheet(WtfAbi::MakeString(std::u16string(rule) + u" @import 'a';"));
            const char found = files.mayImportMore ? '?' : files.imports.empty() ? '-' : 'y';
            Expect(std::string(1, found), row.imports.substr(column, 1), EncodeUtf8(rule));
        }
    }
}

void TestDataAddresses() {
    enum { Below6 = 1, Below9 = 2, From9 = 4, FromSdk6 = Below9 | From9, All = 7 };
    struct Row {
        int programs;
        std::string_view address;
        std::string_view expected;
    };
    constexpr Row rows[] = {
        {All, "data:,a%20b", "text/plain;charset=US-ASCII|a b"},
        {All, "data:text/css,a", "text/css|a"},
        {All, "data:text/css;base64,YWJj", "text/css|abc"},
        {All, "data:text/css;BASE64,YWI=", "text/css|ab"},
        {All, "data:;charset=x,a", "text/plain;charset=x|a"},
        {All, "data:text,a", "text/plain;charset=US-ASCII|a"},
        {All, "data:text/css", "none"},
        {All, "data:text/css,%4", "text/css|%4"},
        {All, "data:text/css;base64,YWJjZ", "none"},
        {All, "data:text/css;base64,Y*Jj", "none"},
        {Below6, "data:text/css,a#b", "text/css|a#b"},
        {FromSdk6, "data:text/css,a#b", "text/css|a"},
        {Below6, "data:text/#css,a", "text/#css|a"},
        {FromSdk6, "data:text/#css,a", "none"},
        {Below6, "data:text/css; base64,YWJj", "text/css; base64|YWJj"},
        {FromSdk6, "data:text/css; base64 ,YWJj", "text/css|abc"},
        {Below6 | Below9, "data:text/css;base64,_-8", "text/css|\xff\xef"},
        {From9, "data:text/css;base64,_-8", "none"},
        {Below6 | Below9, "data:text/css;base64,YWI==", "text/css|ab"},
        {Below6 | Below9, "data:text/css;base64,_-/8", "none"},
        {All, "data:text/css;base64,Y%20W%0AI%3D", "text/css|ab"},
        {All, "data:text/css;base64,YW%0BJj", "none"},
        {All, "data:text/css;base64,=", "none"},
        {All, "data:text/css;base64,Y=Jj", "none"},
        {All, "data:text/css;base64,", "text/css|"},
        {All, "data:text/css;base64,+/8=", "text/css|\xfb\xff"},
        {From9, "data:text/css;base64,YWI==", "none"},
        {Below6 | Below9, "data:text/css;base64,YW=", "text/css|a"},
        {From9, "data:text/css;base64,YW=", "none"},
    };
    const int program = ProgramWebKitVersion() == WebKitVersion::V610 ? Below6 : ProgramWebKitVersion() == WebKitVersion::V613 ? Below9 : From9;
    for (const auto& row : rows) {
        if (!(row.programs & program)) continue;
        const auto file = ReadDataAddress(row.address);
        const auto text = !file ? "none" : file->response.Header("content-type") + "|" + std::string(file->bytes.begin(), file->bytes.end());
        Expect(text, row.expected, row.address);
    }
}

class QueueCheck {
public:
    FileQueue::Ticket Add(const std::string& name, const void* owner, const std::string& host, bool canWait) {
        return queue.Add({owner, host, host, canWait, [this, name] { started += name; }});
    }

    FileQueue::Ticket Move(FileQueue::Ticket ticket, const std::string& name, const std::string& server) {
        return queue.Move(ticket, server, [this, name] { started += name; });
    }

    void ExpectStarted(std::string_view expected, std::string_view subject) {
        Expect(std::exchange(started, {}), expected, subject);
    }

    FileQueue queue;

private:
    std::string started;
};

void TestQueue() {
    const int first = 0, second = 0;
    {
        QueueCheck check;
        const auto a = check.Add("a", &first, "h", true);
        const auto b = check.Add("b", &first, "h", true);
        const auto c = check.Add("c", &first, "h", true);
        check.Add("d", &first, "h", true);
        check.Add("e", &first, "i", true);
        check.Add("f", &second, "h", true);
        check.Add("g", &first, "h", false);
        check.ExpectStarted("abefg", "two files that can wait");
        check.queue.Remove(a);
        check.ExpectStarted("", "one of three files gone");
        check.queue.Remove(b);
        check.ExpectStarted("c", "two of three files gone");
        check.queue.Remove(c);
        check.queue.Remove(c);
        check.ExpectStarted("d", "the next file gone, twice");
    }
    {
        QueueCheck check;
        for (const char name : "abcd"sv) check.Add(std::string(1, name), &first, "h", true);
        check.queue.Release(&second);
        check.ExpectStarted("ab", "the release of another page");
        check.queue.Release(&first);
        check.ExpectStarted("cd", "the release of the page");
    }
    for (const int* owner : {&first, &second}) {
        QueueCheck check;
        for (const char name : "abc"sv) {
            check.Add(std::string(1, name), &first, "h", true);
            check.Add(std::string(1, name), &second, "i", true);
        }
        check.ExpectStarted("aabb", "two files of each page");
        check.queue.Release(owner);
        check.ExpectStarted("c", "the release of one of two pages");
    }
    QueueCheck check;
    std::vector<FileQueue::Ticket> tickets;
    for (int host = 0; host < 3; ++host) {
        for (int file = 0; file < 7; ++file) tickets.push_back(check.Add(std::to_string(host), &first, std::to_string(host), false));
    }
    check.ExpectStarted("00000011111122222", "seventeen connections");
    Expect(std::to_string(check.queue.OpenConnections()), "17", "the open connections");
    check.queue.Remove(tickets[14]);
    check.ExpectStarted("2", "a connection to a host with room");
    check.queue.Remove(tickets[0]);
    check.ExpectStarted("0", "a connection for the longest waiting file");
    for (const auto ticket : tickets) check.queue.Remove(ticket);
    Expect(std::to_string(check.queue.OpenConnections()), "0", "the empty queue");
}

void TestMovedFiles() {
    const int page = 0;
    QueueCheck check;
    std::vector<FileQueue::Ticket> tickets;
    for (const char name : "abcdefg"sv) tickets.push_back(check.Add(std::string(1, name), &page, "h", false));
    check.ExpectStarted("abcdef", "six files of one server");
    const auto move = [&](std::size_t index, const std::string& name) { tickets[index] = check.Move(tickets[index], name, "i"); };
    for (std::size_t index = 0; index < 5; ++index) move(index, std::to_string(index));
    check.ExpectStarted("g01234", "five files moved to another server");
    Expect(std::to_string(check.queue.OpenConnections()), "7", "the connections to two servers");
    move(5, "5");
    move(6, "6");
    check.ExpectStarted("5", "two more for a server with one place");
    tickets[0] = check.Move(tickets[0], "again", "i");
    check.ExpectStarted("6", "a file moved behind the others of its server");
    check.queue.Remove(tickets[0]);
    check.queue.Remove(tickets[1]);
    check.ExpectStarted("", "a file that ends while it waits");
    Expect(std::to_string(check.queue.OpenConnections()), "5", "the connections after two ends");
    check.queue.Remove(tickets);
    Expect(std::to_string(check.queue.OpenConnections()), "0", "the connections after all moves");

    for (const char name : "wxyz"sv) tickets.push_back(check.Add(std::string(1, name), &page, "h", true));
    check.ExpectStarted("wx", "two files beside which others wait");
    tickets[7] = check.Move(tickets[7], "W", "i");
    check.ExpectStarted("W", "a moved file that others still wait for");
    check.queue.Remove(tickets[7]);
    check.ExpectStarted("y", "the end of the moved file");
}

void TestStepsOfQueue() {
    constexpr std::size_t kFiles = 4000, kStepsPerFile = 3;
    const int page = 0, other = 0;
    for (const bool canWait : {false, true}) {
        for (const bool isClosed : {false, true}) {
            QueueCheck check;
            std::vector<FileQueue::Ticket> tickets;
            for (std::size_t index = 0; index < kFiles; ++index) tickets.push_back(check.Add("a", &page, "h", canWait));
            check.ExpectStarted(canWait ? "aa" : "aaaaaa", "many files of one server");
            for (const char name : "bcdefg"sv) check.Add(std::string(1, name), &other, "h", false);
            check.ExpectStarted(canWait ? "bcde" : "", "the files of another page");
            if (isClosed) check.queue.Remove(tickets);
            else for (const auto ticket : tickets) check.queue.Remove(ticket);
            if (isClosed) check.ExpectStarted(canWait ? "fg" : "bcdefg", "the files that stay after a close");
            Expect(std::to_string(check.queue.OpenConnections()), "6", "the connections after the files");
            const auto steps = check.queue.Steps();
            Expect(steps <= kStepsPerFile * (kFiles + 6) ? "few" : std::to_string(steps), "few", "the steps for many files");
        }
    }
}

void TestKeptText() {
    const std::string text = "<!doctype html><body>" + std::string(300, 'a'), empty = "<!doctype html><body>";
    DocumentReader full({{}, {}, {}, true, u"text/html"}, {}, nullptr, "Page file tests"), other({{}, {}, {}, true, u"text/html"}, {}, nullptr, "Page file tests");
    full.Read(std::vector<std::uint8_t>(text.begin(), text.end()), true);
    other.Read(std::vector<std::uint8_t>(empty.begin(), empty.end()), true);
    PageFiles files("Page file tests", 1);
    Expect(files.HoldsLayout(full.Document(), true) ? "held" : "free", "free", "a page with much text");
    Expect(files.HoldsLayout(other.Document(), true) ? "held" : "free", "free", "a page that was read before");
}

void TestStepsOfShownText() {
    constexpr std::size_t kElements = 20000, kStepsPerElement = 3;
    const auto many = [] {
        std::string text;
        for (std::size_t index = 0; index < kElements; ++index) text += "<p></p>";
        return text;
    }();
    for (const std::string& body : {many, "<details>" + many + "</details>", "<details>" + many + "<summary>a</summary></details>"}) {
        const std::string page = "<!doctype html><body>" + body;
        const std::vector<std::uint8_t> bytes(page.begin(), page.end());
        DocumentReader reader({{}, {}, {}, true, u"text/html"}, {}, nullptr, "Page file tests");
        reader.Read(bytes, true);
        PageFiles files("Page file tests", 1);
        for (int index = 0; index < 100; ++index) Expect(files.HoldsLayout(reader.Document(), false) ? "held" : "free", "free", "a page with many elements");
        const auto steps = files.shownText->Steps();
        Expect(steps <= kStepsPerElement * kElements ? "few" : std::to_string(steps), "few", "the steps for many elements");
    }
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const auto program : kPrograms) {
        ProgramSdk::Use(program);
        TestSourceSets();
        TestLinkHeaders();
        TestSheets();
        TestSheetsThatChangeStyle();
        TestRulesBeforeImports();
        TestDataAddresses();
    }
    TestQueue();
    TestMovedFiles();
    TestStepsOfQueue();
    TestKeptText();
    TestStepsOfShownText();
    return 0;
}
