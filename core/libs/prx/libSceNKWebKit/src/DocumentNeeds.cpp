#include "prx/libSceNKWebKit/src/DocumentNeeds.hpp"

#include "prx/libSceNKWebKit/src/CssKeywords.hpp"
#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceIcu/Properties.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <unordered_set>
#include <vector>

namespace NKWebKit {

namespace {

using namespace std::string_view_literals;
using Dom::Element;
using Dom::ElementName;
using Dom::Namespace;
using Dom::Node;
using Dom::NodeName;

constexpr std::size_t kNotFound = std::u16string_view::npos;
constexpr std::u16string_view kSvgAttributesWithAddress[] = {u"clip-path", u"cursor", u"fill", u"filter", u"marker-end", u"marker-mid", u"marker-start", u"mask", u"stroke"};
constexpr ElementName kShadowHosts[] = {ElementName::HTML_article, ElementName::HTML_aside, ElementName::HTML_blockquote, ElementName::HTML_body, ElementName::HTML_div, ElementName::HTML_footer,
    ElementName::HTML_h1, ElementName::HTML_h2, ElementName::HTML_h3, ElementName::HTML_h4, ElementName::HTML_h5, ElementName::HTML_h6, ElementName::HTML_header, ElementName::HTML_main,
    ElementName::HTML_nav, ElementName::HTML_p, ElementName::HTML_section, ElementName::HTML_span};
constexpr std::u16string_view kAnimationValues[] = {u"by", u"from", u"to", u"values"};
constexpr std::int32_t kWhiteSpaceNeutral = 9;

bool IsSpace(char16_t character) {
    return character == u' ' || (character >= u'\t' && character <= u'\r' && character != u'\v');
}

bool IsSpaceOrNewline(char16_t character) {
    return character > 0xff ? u_charDirection_nid_postfix(character) == kWhiteSpaceNeutral : IsSpace(character) || character == u'\v';
}

std::u16string_view Trimmed(std::u16string_view text, bool (*isRemoved)(char16_t) = IsSpace) {
    while (!text.empty() && isRemoved(text.front())) text.remove_prefix(1);
    while (!text.empty() && isRemoved(text.back())) text.remove_suffix(1);
    return text;
}

std::u16string Lowered(std::u16string_view text) {
    std::u16string lowered(text);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
        [](char16_t character) { return character >= u'A' && character <= u'Z' ? static_cast<char16_t>(character + (u'a' - u'A')) : character; });
    return lowered;
}

bool IsNamed(const Css::Token& token, std::string_view name) { return Css::EqualsIgnoringAsciiCase(token.Value(), name); }

bool IsImageSet(const Css::Token& token) {
    const auto number = Css::ProgramKeywordNumber(token.Value());
    return number == Css::ProgramKeywordNumber(Css::TextView("image-set"sv)) || number == Css::ProgramKeywordNumber(Css::TextView("-webkit-image-set"sv));
}

std::u16string_view WordThatLoads(const Css::Token& token, const Css::Token& next, bool isFragmentLoaded) {
    const auto isLoaded = [isFragmentLoaded](const Css::TextView& address) { return isFragmentLoaded || address.IsEmpty() || address[0] != u'#'; };
    switch (token.Type()) {
    case Css::TokenType::AtKeyword:
        return IsNamed(token, "import") ? u"@import"sv : u""sv;
    case Css::TokenType::Url:
        return isLoaded(token.Value()) ? u"url("sv : u""sv;
    case Css::TokenType::Function:
        if (IsImageSet(token)) return u"image-set(";
        return IsNamed(token, "url") && next.Type() == Css::TokenType::String && isLoaded(next.Value()) ? u"url("sv : u""sv;
    default:
        return {};
    }
}

bool IsAnimationValue(std::u16string_view svgAttribute) {
    return std::ranges::find(kAnimationValues, svgAttribute) != std::end(kAnimationValues);
}

bool TakesStyleAddress(std::u16string_view svgAttribute) {
    return std::ranges::find(kSvgAttributesWithAddress, svgAttribute) != std::end(kSvgAttributesWithAddress) || IsAnimationValue(svgAttribute);
}

bool MayNameCursor(std::u16string_view svgAttribute) {
    return svgAttribute == u"cursor" || IsAnimationValue(svgAttribute);
}

bool LoadsFragmentAsImage() {
    return ProgramWebKitVersion() == WebKitVersion::V610;
}

void CheckStyleText(std::u16string_view style, const std::string& caller, bool isFragmentLoaded) {
    const Css::Tokenizer tokenizer(WtfAbi::MakeString(style));
    for (auto range = tokenizer.Range(); !range.AtEnd();) {
        const auto& token = range.ConsumeIncludingWhitespace();
        isFragmentLoaded = isFragmentLoaded || (token.Type() == Css::TokenType::AtKeyword && IsNamed(token, "font-face"));
        const auto word = WordThatLoads(token, range.Peek(), isFragmentLoaded);
        if (!word.empty()) NotImplemented_nid_no_patch((caller + " with the style text " + EncodeUtf8(word)).c_str());
    }
}

bool NamesAnotherDocument(std::u16string_view address) {
    const auto trimmed = Trimmed(address);
    return !trimmed.empty() && trimmed.front() != u'#';
}

bool NamesOwnElement(std::u16string_view address) {
    const auto trimmed = Trimmed(address);
    return trimmed.size() > 1 && trimmed.front() == u'#';
}

std::vector<std::u16string_view> ListedValues(std::u16string_view values) {
    std::vector<std::u16string_view> parts;
    for (std::size_t start = 0; start < values.size();) {
        const auto end = std::min(values.find(u';', start), values.size());
        parts.push_back(Trimmed(values.substr(start, end - start), IsSpaceOrNewline));
        start = end + 1;
    }
    return parts;
}

bool HasFragment(std::u16string_view address) {
    const auto start = address.find(u'#');
    return start != kNotFound && start + 1 != address.size();
}

class DocumentCheck {
public:
    DocumentCheck(const DocumentSettings& settings, const std::string& caller) : settings(settings), caller(caller) {}

    void Check(const Dom::Document& document) {
        for (const Node* node = document.firstChild; node; node = Dom::NextInTree(*node, nullptr)) {
            const auto* element = Dom::As<Element>(node);
            if (!element) continue;
            checkAttributes(*element);
            checkElement(*element);
        }
        if (Dom::UnsupportedStateOf(document).hasUncertainFormAction) stop(u"a form action that may be insecure");
        if (hasForm && hasControl && ProgramWebKitVersion() != WebKitVersion::V613) stop(u"the element form");
    }

private:
    [[noreturn]] void stop(const std::u16string& reason) const {
        NotImplemented_nid_no_patch((caller + ": a document with " + EncodeUtf8(reason)).c_str());
    }

    [[noreturn]] void stopAt(const Element& element) const {
        stop(u"the element " + Dom::UnitsOf(element.tagName->m_localName));
    }

    static std::u16string valueOf(const Element& element, NodeName attribute) {
        return Dom::UnitsOf(Dom::AttributeValue(element, attribute));
    }

    static bool has(const Element& element, NodeName attribute) {
        return !Trimmed(valueOf(element, attribute)).empty();
    }

    void checkAttributes(const Element& element) const {
        const bool isScriptingEnabled = Dom::ParserEnvironmentOf(Dom::DocumentOf(element)).isScriptingEnabled;
        const bool isSvg = Dom::NamespaceOf(element) == Namespace::SVG;
        for (const auto& attribute : Dom::AttributesOf(element)) {
            if (Dom::IsAttributeRefused(element, attribute)) continue;
            const auto name = Dom::UnitsOf(attribute.name->m_localName);
            const auto value = Dom::UnitsOf(attribute.value);
            if (isScriptingEnabled && name.starts_with(u"on")) stop(u"the attribute " + name);
            if (name == u"style") CheckStyle(value, caller + ": a document");
            else if (isSvg && TakesStyleAddress(name)) checkSvgStyle(name, value);
            else if (isSvg && name == u"attributeName" && namesAddress(element, value) && setsAddressToLoad(element)) stopAt(element);
        }
    }

    void checkSvgStyle(std::u16string_view name, std::u16string_view value) const {
        const bool isFragmentLoaded = MayNameCursor(name) && LoadsFragmentAsImage();
        for (const auto part : name == u"values" ? ListedValues(value) : std::vector{value}) CheckStyleText(part, caller + ": a document", isFragmentLoaded);
    }

    void checkElement(const Element& element) {
        switch (Dom::ElementNameOf(element)) {
        case ElementName::HTML_iframe:
        case ElementName::HTML_frame:
            stopAt(element);
        case ElementName::HTML_img:
            if (has(element, NodeName::srcAttr) || has(element, NodeName::srcsetAttr) || picturesWithSource.contains(element.parentNode)) stopAt(element);
            return;
        case ElementName::HTML_source:
            if (isInPicture(element) && has(element, NodeName::srcsetAttr)) picturesWithSource.insert(element.parentNode);
            return;
        case ElementName::HTML_audio:
        case ElementName::HTML_video:
            if (has(element, NodeName::srcAttr) || has(element, NodeName::posterAttr) || hasChild(element, ElementName::HTML_source) || showsFailedLoad(element)) stopAt(element);
            return;
        case ElementName::HTML_track:
            if (loadsWithoutMedia(element)) stopAt(element);
            return;
        case ElementName::HTML_embed:
            if (has(element, NodeName::srcAttr) || has(element, NodeName::typeAttr)) stopAt(element);
            return;
        case ElementName::HTML_object:
            if (has(element, NodeName::dataAttr) || has(element, NodeName::typeAttr) || has(element, NodeName::classidAttr) || hasChild(element, ElementName::HTML_param)) stopAt(element);
            return;
        case ElementName::HTML_link:
            checkLink(element);
            return;
        case ElementName::HTML_meta:
            checkMeta(element);
            return;
        case ElementName::HTML_style:
        case ElementName::SVG_style:
            checkStyleElement(element);
            return;
        case ElementName::HTML_html:
            if (has(element, NodeName::manifestAttr)) stop(u"the attribute manifest");
            return;
        case ElementName::HTML_template_:
            if (makesShadowRoot(element)) stop(u"the attribute shadowrootmode");
            return;
        case ElementName::HTML_body:
        case ElementName::HTML_table:
        case ElementName::HTML_colgroup:
        case ElementName::HTML_col:
        case ElementName::HTML_thead:
        case ElementName::HTML_tbody:
        case ElementName::HTML_tfoot:
        case ElementName::HTML_tr:
        case ElementName::HTML_td:
        case ElementName::HTML_th:
            if (has(element, NodeName::backgroundAttr)) stop(u"the attribute background");
            return;
        case ElementName::HTML_form:
            hasForm = true;
            return;
        case ElementName::HTML_input:
            checkInput(element);
            return;
        case ElementName::HTML_button:
        case ElementName::HTML_select:
        case ElementName::HTML_textarea:
            hasControl = true;
            return;
        case ElementName::SVG_use:
            if (NamesAnotherDocument(Dom::UnitsOf(addressOf(element)))) stopAt(element);
            return;
        case ElementName::SVG_image:
            if (!Trimmed(Dom::UnitsOf(addressOf(element))).empty()) stopAt(element);
            return;
        case ElementName::SVG_feImage:
            if (addressOf(element) && !HasFragment(Dom::UnitsOf(addressOf(element)))) stopAt(element);
            return;
        case ElementName::SVG_font_face_uri:
            if (addressOf(element)) stopAt(element);
            return;
        default:
            return;
        }
    }

    static bool hasChild(const Element& element, ElementName name) {
        for (const Node* child = element.firstChild; child; child = child->next)
            if (Dom::HasElementName(*child, name)) return true;
        return false;
    }

    static bool isInPicture(const Element& element) {
        return element.parentNode && Dom::HasElementName(*element.parentNode, ElementName::HTML_picture);
    }

    static bool showsFailedLoad(const Element& media) {
        return Dom::AttributeValue(media, NodeName::srcAttr) && ProgramWebKitVersion() == WebKitVersion::V613;
    }

    static bool loadsWithoutMedia(const Element& track) {
        const auto* kind = Dom::AttributeValue(track, NodeName::kindAttr);
        if (!kind || !Dom::AttributeValue(track, NodeName::defaultAttr) || !has(track, NodeName::srcAttr)) return false;
        const auto name = Lowered(Dom::UnitsOf(kind));
        if (name == u"captions" || name == u"forced" || name == u"subtitles") return false;
        const auto* parent = track.parentNode;
        return parent && (Dom::HasElementName(*parent, ElementName::HTML_audio) || Dom::HasElementName(*parent, ElementName::HTML_video));
    }

    static bool mayHostShadowRoot(const Element* element) {
        return element && (std::ranges::find(kShadowHosts, Dom::ElementNameOf(*element)) != std::end(kShadowHosts) || Dom::UnitsOf(element->tagName->m_localName).find(u'-') != kNotFound);
    }

    static bool makesShadowRoot(const Element& element) {
        if (ProgramWebKitVersion() != WebKitVersion::V616 || !mayHostShadowRoot(Dom::ParentElement(element))) return false;
        return std::ranges::any_of(Dom::AttributesOf(element), [](const auto& attribute) {
            const auto mode = Lowered(Dom::UnitsOf(attribute.value));
            return Dom::UnitsOf(attribute.name->m_localName) == u"shadowrootmode" && (mode == u"open" || mode == u"closed");
        });
    }

    static const WtfAbi::StringImpl* addressOf(const Element& element) {
        const auto* address = Dom::AttributeValue(element, NodeName::hrefAttr);
        return address ? address : Dom::AttributeValue(element, NodeName::XLink_hrefAttr);
    }

    static bool namesAddress(const Element& animation, std::u16string_view attributeName) {
        return attributeName == u"href" || (attributeName == u"xlink:href" && isXLinkDeclaredFor(animation));
    }

    static bool isXLinkDeclaredFor(const Element& animation) {
        for (const Element* element = &animation; element; element = Dom::ParentElement(*element)) {
            for (const auto& attribute : Dom::AttributesOf(*element)) {
                const auto& name = *attribute.name;
                if (Markup::FindNamespace(name.m_namespace) == Namespace::XMLNS && Dom::UnitsOf(name.m_localName) == u"xlink")
                    return Markup::FindNamespace(attribute.value) == Namespace::XLink;
            }
        }
        return false;
    }

    static bool setsAddressToLoad(const Element& animation) {
        for (const auto& attribute : Dom::AttributesOf(animation)) {
            const auto name = Dom::UnitsOf(attribute.name->m_localName);
            const auto value = Dom::UnitsOf(attribute.value);
            if ((name == u"to" || name == u"from" || name == u"by") && !NamesOwnElement(value)) return true;
            if (name == u"values" && listsAddressToLoad(value)) return true;
        }
        return false;
    }

    static bool listsAddressToLoad(std::u16string_view values) {
        return std::ranges::any_of(ListedValues(values), [](std::u16string_view address) { return !Trimmed(address).empty() && !NamesOwnElement(address); });
    }

    static bool isPreloadOfScript(const Element& link) {
        const auto destination = valueOf(link, NodeName::asAttr);
        return destination != u"font" && destination != u"image" && destination != u"style" && destination != u"track" && Lowered(destination) != u"fetch";
    }

    void checkLink(const Element& element) const {
        const auto relation = Lowered(valueOf(element, NodeName::relAttr));
        const bool hasAddress = has(element, NodeName::hrefAttr);
        const bool isPreload = relation == u"preload" && (hasAddress || has(element, NodeName::imagesrcsetAttr));
        const bool isPrefetch = relation == u"prefetch" && hasAddress;
        const bool isModulePreload = relation == u"modulepreload" && hasAddress && ProgramWebKitVersion() == WebKitVersion::V616 && isPreloadOfScript(element);
        if (isPreload || isPrefetch || isModulePreload || (hasAddress && isStyleSheet(element, relation) && !Dom::IsStyleRefused(element, Dom::StyleSource::Element))) stopAt(element);
    }

    static bool isStyleSheet(const Element& link, std::u16string relation) {
        std::replace(relation.begin(), relation.end(), u'\n', u' ');
        if ((u' ' + relation + u' ').find(u" stylesheet ") == kNotFound || Dom::AttributeValue(link, NodeName::disabledAttr)) return false;
        const auto type = Lowered(valueOf(link, NodeName::typeAttr));
        return !Dom::AttributeValue(link, NodeName::typeAttr) || Trimmed(std::u16string_view(type).substr(0, type.find(u';'))) == u"text/css";
    }

    void checkMeta(const Element& element) const {
        if (settings.isHttpEquivEnabled && Lowered(valueOf(element, NodeName::http_equivAttr)) == u"refresh" && has(element, NodeName::contentAttr))
            stop(u"the http-equiv refresh");
    }

    void checkStyleElement(const Element& element) const {
        if (!Dom::HasFlag(element, WebCoreAbi::NodeFlagIsParsingChildrenFinished) || Dom::IsStyleRefused(element, Dom::StyleSource::Element)) return;
        const auto* type = Dom::AttributeValue(element, NodeName::typeAttr);
        const auto equals = Dom::NamespaceOf(element) == Namespace::HTML ? WtfAbi::EqualsLettersIgnoringAsciiCase : WtfAbi::EqualsLiteral;
        if (!type || !type->length || equals(type, "text/css")) CheckStyle(Dom::UnitsOf(Dom::TextContent(element, false).impl), caller + ": a document");
    }

    void checkInput(const Element& element) {
        const auto type = Lowered(valueOf(element, NodeName::typeAttr));
        if (type == u"image" && has(element, NodeName::srcAttr)) stopAt(element);
        if (type != u"hidden") hasControl = true;
    }

    const DocumentSettings& settings;
    const std::string& caller;
    std::unordered_set<const Node*> picturesWithSource;
    bool hasForm = false;
    bool hasControl = false;
};

}  // namespace

void CheckStyle(std::u16string_view style, const std::string& caller) {
    CheckStyleText(style, caller, LoadsFragmentAsImage());
}

void CheckDocument(const Dom::Document& document, const DocumentSettings& settings, const std::string& caller) {
    DocumentCheck(settings, caller).Check(document);
}

}  // namespace NKWebKit
