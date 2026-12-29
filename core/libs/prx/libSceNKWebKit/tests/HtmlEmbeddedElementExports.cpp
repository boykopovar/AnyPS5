#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include <limits>

namespace {

using namespace NKWebKit::ElementTests;
using namespace NKWebKit;

void TestImage() {
    const auto document = Parse(u"<img id=a alt='A b'><img id=b alt=''><img id=c>");
    const AtomString* text = _ZNK7WebCore16HTMLImageElement3altEv(ById(*document, "a"));
    Require(Is(text->string, "A b") && text == _ZNK7WebCore16HTMLImageElement3altEv(ById(*document, "a")));
    const StringImpl* empty = _ZNK7WebCore16HTMLImageElement3altEv(ById(*document, "b"))->string.impl;
    Require(empty && !empty->length && !_ZNK7WebCore16HTMLImageElement3altEv(ById(*document, "c"))->string.impl);
}

void TestCrossOrigin() {
    struct Case {
        std::u16string_view value;
        std::string_view result;
    };
    constexpr Case cases[] = {
        {u"", "anonymous"}, {u"anonymous", "anonymous"}, {u"use-credentials", "use-credentials"}, {u"USE-Credentials", "use-credentials"},
        {u"use-credentials ", "anonymous"}, {u"use\rcredentials", "anonymous"}, {u"u\u017fe-credentials", "anonymous"},
    };
    const auto document = Parse(u"");
    for (const Case& test : cases) {
        const String value = WtfAbi::MakeString(test.value);
        Require(Is(_ZNK7WebCore16HTMLImageElement11crossOriginEv(CreateWith(*document, ElementName::HTML_img, NodeName::crossoriginAttr, value).Get()), test.result));
        Require(Is(_ZNK7WebCore16HTMLMediaElement11crossOriginEv(CreateWith(*document, ElementName::HTML_video, NodeName::crossoriginAttr, value).Get()), test.result));
        Require(Is(_ZNK7WebCore16HTMLMediaElement11crossOriginEv(CreateWith(*document, ElementName::HTML_audio, NodeName::crossoriginAttr, value).Get()), test.result));
    }
    Require(!_ZNK7WebCore16HTMLImageElement11crossOriginEv(Create(*document, ElementName::HTML_img).Get()).impl);
    Require(!_ZNK7WebCore16HTMLMediaElement11crossOriginEv(Create(*document, ElementName::HTML_video).Get()).impl);
}

void TestImageOfArea() {
    const auto document = Parse(
        u"<img usemap=one><img usemap=#ONE><b usemap=#one></b><div><img id=first usemap=#one></div><img id=second usemap=#one>"
        u"<img id=double usemap='x##two'><img id=blank usemap='#'><img id=three usemap=#three><img id=spaced usemap='# four'>"
        u"<map name=one><area id=a1><p><area id=a2></p></map><map name=#one><area id=a3></map><map name=##two><area id=a4></map><map name='#'><area id=a5></map><map name=''><area id=a6></map>"
        u"<map id=three><area id=a7></map><map id=other name=three><area id=a8></map><map name=four><area id=a9></map><map name=' four'><area id=a10></map><map name=five><area id=a11></map><map><area id=a12></map><area id=a13>");
    const auto image = [&](std::string_view id) { return _ZNK7WebCore15HTMLAreaElement12imageElementEv(ById(*document, id)); };
    Element* first = ById(*document, "first");
    Require(image("a1") == first && image("a3") == first && image("a8") == ById(*document, "three") && image("a10") == ById(*document, "spaced"));
    Require(image("a4") == ById(*document, "double"));
    for (const std::string_view id : {"a2", "a5", "a6", "a7", "a9", "a11", "a12", "a13"}) Require(!image(id));
}

void TestImageOutsideTheTree() {
    const auto document = Parse(u"<p id=paragraph></p><img id=inside usemap=#one>");
    const auto map = CreateWith(*document, ElementName::HTML_map, NodeName::nameAttr, WtfAbi::MakeString(u"one"));
    const auto area = Create(*document, ElementName::HTML_area);
    Require(!_ZNK7WebCore15HTMLAreaElement12imageElementEv(area.Get()));
    Dom::ParserAppendChild(*map, *CreateWith(*document, ElementName::HTML_img, NodeName::usemapAttr, WtfAbi::MakeString(u"#one")));
    Dom::ParserAppendChild(*map, *area);
    Require(_ZNK7WebCore15HTMLAreaElement12imageElementEv(area.Get()) == ById(*document, "inside"));

    const auto unused = CreateWith(*document, ElementName::HTML_map, NodeName::nameAttr, WtfAbi::MakeString(u"two"));
    const auto unusedArea = Create(*document, ElementName::HTML_area);
    Dom::ParserAppendChild(*unused, *unusedArea);
    Require(!_ZNK7WebCore15HTMLAreaElement12imageElementEv(unusedArea.Get()));

    const auto svgMap = CreateSvg(*document, "map");
    SetFirstAttribute(*svgMap, NodeName::nameAttr, WtfAbi::MakeString(u"one"));
    const auto other = Create(*document, ElementName::HTML_area);
    Dom::ParserAppendChild(*ById(*document, "paragraph"), *svgMap);
    Dom::ParserAppendChild(*svgMap, *other);
    Require(!_ZNK7WebCore15HTMLAreaElement12imageElementEv(other.Get()));

    const auto content = Parse(u"<img usemap=#one><template><map name=one><area></map></template>");
    const Node* holder = content->firstChild;
    while (holder && !Dom::HasElementName(*holder, ElementName::HTML_template_)) holder = Dom::NextInTree(*holder, content.Get());
    Require(holder != nullptr);
    const Node* areaInTemplate = static_cast<const HTMLTemplateElement*>(holder)->content;
    while (areaInTemplate && !Dom::HasElementName(*areaInTemplate, ElementName::HTML_area)) areaInTemplate = Dom::NextInTree(*areaInTemplate, nullptr);
    Require(areaInTemplate && !_ZNK7WebCore15HTMLAreaElement12imageElementEv(static_cast<const Element*>(areaInTemplate)));
}

void TestMarquee() {
    struct Case {
        std::u16string_view value;
        unsigned amount;
        unsigned delay;
        int loop;
    };
    constexpr int Largest = std::numeric_limits<int>::max();
    constexpr Case cases[] = {
        {u"", 6, 85, -1}, {u"0", 0, 0, -1}, {u"-0", 0, 0, -1}, {u"1", 1, 1, 1}, {u" +12px", 12, 12, 12}, {u"-1", 6, 85, -1}, {u"x", 6, 85, -1}, {u"3.9", 3, 3, 3},
        {u"2147483647", 2147483647, 2147483647, Largest}, {u"2147483648", 6, 85, -1}, {u"4294967297", 6, 85, -1},
    };
    const auto document = Parse(u"<marquee id=none>");
    for (const Case& test : cases) {
        const auto with = [&](NodeName name) { return CreateWith(*document, ElementName::HTML_marquee, name, WtfAbi::MakeString(test.value)); };
        Require(_ZNK7WebCore18HTMLMarqueeElement12scrollAmountEv(with(NodeName::scrollamountAttr).Get()) == test.amount);
        Require(_ZNK7WebCore18HTMLMarqueeElement11scrollDelayEv(with(NodeName::scrolldelayAttr).Get()) == test.delay);
        Require(_ZNK7WebCore18HTMLMarqueeElement4loopEv(with(NodeName::loopAttr).Get()) == test.loop);
    }
    const Element* none = ById(*document, "none");
    Require(_ZNK7WebCore18HTMLMarqueeElement12scrollAmountEv(none) == 6 && _ZNK7WebCore18HTMLMarqueeElement11scrollDelayEv(none) == 85 && _ZNK7WebCore18HTMLMarqueeElement4loopEv(none) == -1);
}

void TestMedia() {
    struct Case {
        std::u16string_view value;
        std::string_view preload;
    };
    constexpr Case cases[] = {{u"", "auto"}, {u"auto", "auto"}, {u"None", "none"}, {u"METADATA", "metadata"}, {u"none ", "auto"}, {u"nonE\u017f", "auto"}, {u"meta", "auto"}};
    const auto document = Parse(u"<video id=video></video><audio id=audio muted></audio><video id=both muted=false preload=none></video>");
    for (const Case& test : cases) {
        for (const ElementName name : {ElementName::HTML_video, ElementName::HTML_audio})
            Require(Is(_ZNK7WebCore16HTMLMediaElement7preloadEv(CreateWith(*document, name, NodeName::preloadAttr, WtfAbi::MakeString(test.value)).Get()), test.preload));
    }
    Require(Is(_ZNK7WebCore16HTMLMediaElement7preloadEv(ById(*document, "video")), "auto") && Is(_ZNK7WebCore16HTMLMediaElement7preloadEv(ById(*document, "both")), "none"));
    Require(!_ZNK7WebCore16HTMLMediaElement5mutedEv(ById(*document, "video")) && _ZNK7WebCore16HTMLMediaElement5mutedEv(ById(*document, "audio")) && _ZNK7WebCore16HTMLMediaElement5mutedEv(ById(*document, "both")));
}

void TestCaptions() {
    struct Case {
        std::u16string_view content;
        bool result;
    };
    constexpr Case cases[] = {
        {u"", false}, {u"<track>", true}, {u"<track kind=captions>", true}, {u"<track kind=Subtitles>", true}, {u"<track kind=''>", false}, {u"<track kind=descriptions>", false}, {u"<track kind=chapters>", false},
        {u"<track kind=metadata>", false}, {u"<track kind=forced>", false}, {u"<track kind='captions '>", false}, {u"<track kind=chapters>text<track kind=captions>", true}, {u"<p><track kind=captions></p>", false}, {u"<source><b>x</b><track>", true},
    };
    for (const Case& test : cases) {
        for (const std::u16string_view name : {u"video", u"audio"}) {
            const auto document = Parse(std::u16string(u"<").append(name).append(u" id=x>").append(test.content));
            Require(_ZNK7WebCore16HTMLMediaElement23webkitHasClosedCaptionsEv(ById(*document, "x")) == test.result);
        }
    }
    const auto document = Parse(u"");
    const auto video = Create(*document, ElementName::HTML_video);
    Dom::ParserAppendChild(*video, *CreateSvg(*document, "track"));
    Require(!_ZNK7WebCore16HTMLMediaElement23webkitHasClosedCaptionsEv(video.Get()));
    Dom::ParserAppendChild(*video, *Create(*document, ElementName::HTML_track));
    Require(_ZNK7WebCore16HTMLMediaElement23webkitHasClosedCaptionsEv(video.Get()));
}

void TestStops() {
    const auto document = Parse(u"<img id=image><map><area id=area></map><marquee id=marquee></marquee><video id=video>");
    RequireStops(ById(*document, "image"), _ZNK7WebCore16HTMLImageElement3altEv, _ZNK7WebCore16HTMLImageElement11crossOriginEv);
    RequireStops(ById(*document, "area"), _ZNK7WebCore15HTMLAreaElement12imageElementEv);
    RequireStops(ById(*document, "marquee"), _ZNK7WebCore18HTMLMarqueeElement12scrollAmountEv, _ZNK7WebCore18HTMLMarqueeElement11scrollDelayEv, _ZNK7WebCore18HTMLMarqueeElement4loopEv);
    RequireStops(ById(*document, "video"), _ZNK7WebCore16HTMLMediaElement11crossOriginEv, _ZNK7WebCore16HTMLMediaElement7preloadEv, _ZNK7WebCore16HTMLMediaElement5mutedEv, _ZNK7WebCore16HTMLMediaElement23webkitHasClosedCaptionsEv);
}

void Tests() {
    TestImage();
    TestCrossOrigin();
    TestImageOfArea();
    TestImageOutsideTheTree();
    TestMarquee();
    TestMedia();
    TestCaptions();
    TestStops();
}

}

int main() {
    return RunTests(Tests);
}
