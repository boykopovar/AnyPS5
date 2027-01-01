#include "prx/libSceNKWebKit/src/ShownText.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>

namespace NKWebKit {

namespace {

using Dom::Element;
using Dom::ElementName;
using Dom::NodeName;

constexpr ElementName kElementsWithoutText[] = {
    ElementName::HTML_area, ElementName::HTML_audio, ElementName::HTML_iframe, ElementName::HTML_link, ElementName::HTML_meta,
    ElementName::HTML_meter, ElementName::HTML_noembed, ElementName::HTML_noframes, ElementName::HTML_optgroup, ElementName::HTML_option, ElementName::HTML_param, ElementName::HTML_progress, ElementName::HTML_rp, ElementName::HTML_script, ElementName::HTML_style,
    ElementName::HTML_title, ElementName::HTML_video, ElementName::SVG_desc, ElementName::SVG_script, ElementName::SVG_style, ElementName::SVG_title,
};
constexpr std::u16string_view kInputsWithoutText[] = {u"checkbox", u"color", u"hidden", u"image", u"radio", u"range"};
constexpr ElementName kPartsOfSvgText[] = {ElementName::SVG_a, ElementName::SVG_textPath, ElementName::SVG_tref, ElementName::SVG_tspan};

std::u16string ValueOf(const Element& element, NodeName attribute) {
    return Dom::UnitsOf(Dom::AttributeValue(element, attribute));
}

bool Has(const Element& element, NodeName attribute) {
    return Dom::AttributeValue(element, attribute) != nullptr;
}

bool HasNamed(const Element& element, std::u16string_view attribute) {
    return Dom::FindAttribute(element, WtfAbi::MakeString(attribute));
}

std::size_t LengthOf(std::u16string_view text) {
    return static_cast<std::size_t>(std::ranges::count_if(text, [](char16_t unit) { return !IsSpaceUnit(unit); }));
}

bool IsInClosedDetails(const Dom::Node& node) {
    const auto* parent = Dom::ParentElement(node);
    if (!parent || !Dom::HasElementName(*parent, ElementName::HTML_details) || HasNamed(*parent, u"open")) return false;
    const auto* child = Dom::FirstChild(*parent);
    while (child && !Dom::HasElementName(*child, ElementName::HTML_summary)) child = Dom::NextSkippingChildren(*child, parent);
    return child != &node;
}

bool IsShownText(const Dom::Node& text) {
    if (IsInClosedDetails(text)) return false;
    for (const auto* parent = Dom::ParentElement(text); parent && Dom::NamespaceOf(*parent) == Dom::Namespace::SVG; parent = Dom::ParentElement(*parent)) {
        const auto name = Dom::ElementNameOf(*parent);
        if (name == ElementName::SVG_text) return true;
        if (std::ranges::find(kPartsOfSvgText, name) == std::end(kPartsOfSvgText)) return false;
    }
    return true;
}

bool HidesItself(const Element& element) {
    if (IsInClosedDetails(element)) return true;
    if (Dom::HasElementName(element, ElementName::HTML_dialog) && ProgramWebKitVersion() != WebKitVersion::V610 && !HasNamed(element, u"open")) return true;
    if (Dom::NamespaceOf(element) == Dom::Namespace::HTML && HasNamed(element, u"hidden")) return true;
    auto style = Lowered(ValueOf(element, NodeName::styleAttr));
    std::erase_if(style, IsSpaceUnit);
    return style.find(u"display:none") != std::u16string::npos || style.find(u"visibility:hidden") != std::u16string::npos;
}

bool HidesItsChildren(const Element& element) {
    const auto name = Dom::ElementNameOf(element);
    if (name == ElementName::HTML_noscript || name == ElementName::HTML_canvas) return Dom::ParserEnvironmentOf(Dom::DocumentOf(element)).isScriptingEnabled;
    return std::ranges::find(kElementsWithoutText, name) != std::end(kElementsWithoutText);
}

std::u16string TextOfInput(const Element& input) {
    const auto type = Lowered(ValueOf(input, NodeName::typeAttr));
    if (type == u"file") return u"Choose File";
    if (std::ranges::find(kInputsWithoutText, type) != std::end(kInputsWithoutText)) return {};
    if (!Has(input, NodeName::valueAttr) && type == u"submit") return u"Submit";
    if (!Has(input, NodeName::valueAttr) && type == u"reset") return u"Reset";
    const auto value = ValueOf(input, NodeName::valueAttr);
    return value.empty() ? ValueOf(input, NodeName::placeholderAttr) : value;
}

std::u16string TextOfSelect(const Element& select) {
    const auto size = ValueOf(select, NodeName::sizeAttr);
    if (Has(select, NodeName::multipleAttr) || (!size.empty() && size != u"0" && size != u"1")) return {};
    const Element* shown = nullptr;
    for (const auto* node = Dom::FirstChild(select); node; node = Dom::NextInTree(*node, &select)) {
        if (!Dom::HasElementName(*node, ElementName::HTML_option)) continue;
        const auto& option = static_cast<const Element&>(*node);
        if (!shown || Has(option, NodeName::selectedAttr)) shown = &option;
    }
    return shown ? Dom::UnitsOf(Dom::TextContent(*shown, false).impl) : std::u16string();
}

}  // namespace

bool IsInHead(const Element& element) {
    for (const auto* parent = Dom::ParentElement(element); parent; parent = Dom::ParentElement(*parent)) {
        if (Dom::HasElementName(*parent, ElementName::HTML_head)) return true;
    }
    return false;
}

bool HasShownText(const Dom::Document& document, std::span<const Element* const> ends, std::size_t moreThan) {
    std::size_t length = 0;
    const auto* node = Dom::FirstChild(document);
    while (node && length <= moreThan) {
        if (Dom::IsText(*node)) {
            if (IsShownText(*node)) length += LengthOf(Dom::UnitsOf(static_cast<const Dom::CharacterData&>(*node).data));
            node = Dom::NextInTree(*node, nullptr);
            continue;
        }
        if (!Dom::HasFlag(*node, WebCoreAbi::NodeFlagIsElementNode)) {
            node = Dom::NextSkippingChildren(*node, nullptr);
            continue;
        }
        const auto& element = static_cast<const Element&>(*node);
        if (std::ranges::find(ends, &element) != ends.end()) break;
        const bool isShown = !HidesItself(element);
        const bool isInput = Dom::HasElementName(element, ElementName::HTML_input), isSelect = Dom::HasElementName(element, ElementName::HTML_select);
        if (isShown && isInput) length += LengthOf(TextOfInput(element));
        if (isShown && Dom::HasElementName(element, ElementName::HTML_textarea) && !Dom::FirstChild(element)) length += LengthOf(ValueOf(element, NodeName::placeholderAttr));
        if (isShown && isSelect) length += LengthOf(TextOfSelect(element));
        node = isShown && !isSelect && !HidesItsChildren(element) ? Dom::NextInTree(element, nullptr) : Dom::NextSkippingChildren(element, nullptr);
    }
    return length > moreThan;
}

}  // namespace NKWebKit
