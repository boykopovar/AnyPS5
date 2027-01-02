#include "prx/libSceNKWebKit/src/ShownText.hpp"

#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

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
constexpr ElementName kSheetElements[] = {ElementName::HTML_link, ElementName::HTML_style, ElementName::SVG_style};
constexpr std::u16string_view kVisibilities[] = {u"visible", u"hidden", u"collapse", u"inherit", u"initial", u"unset", u"revert"};
constexpr std::u16string_view kDisplays[] = {
    u"none", u"block", u"inline", u"inline-block", u"flow-root", u"list-item", u"contents", u"flex", u"inline-flex", u"grid", u"inline-grid", u"table", u"inline-table",
    u"table-row", u"table-cell", u"table-column", u"table-caption", u"table-row-group", u"table-column-group", u"table-header-group", u"table-footer-group", u"inherit", u"initial", u"unset", u"revert",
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

std::u16string WithoutComments(std::u16string_view text) {
    std::u16string kept;
    for (auto start = text.find(u"/*"); start != std::u16string_view::npos; start = text.find(u"/*")) {
        kept.append(text.substr(0, start)) += u' ';
        const auto end = text.find(u"*/", start + 2);
        text.remove_prefix(end == std::u16string_view::npos ? text.size() : end + 2);
    }
    return kept.append(text);
}

std::optional<std::u16string> ValueInStyle(const Element& element, std::u16string_view property, bool (*isValid)(std::u16string_view)) {
    if (Dom::IsStyleRefused(element, Dom::StyleSource::Attribute)) return std::nullopt;
    const auto style = WithoutComments(Lowered(ValueOf(element, NodeName::styleAttr)));
    bool isImportant = false;
    std::optional<std::u16string> value;
    for (std::u16string_view rest = style; !rest.empty();) {
        const auto declaration = rest.substr(0, rest.find(u';'));
        rest.remove_prefix(std::min(rest.size(), declaration.size() + 1));
        const auto colon = declaration.find(u':');
        if (colon == std::u16string_view::npos || Trimmed(declaration.substr(0, colon)) != property) continue;
        const auto text = declaration.substr(colon + 1);
        const auto mark = text.find(u'!');
        const bool isMarked = mark != std::u16string_view::npos;
        const auto found = Trimmed(text.substr(0, mark));
        if (!isValid(found) || (isMarked ? Trimmed(text.substr(mark + 1)) != u"important" : isImportant)) continue;
        value = found;
        isImportant = isMarked;
    }
    return value;
}

std::optional<double> OpacityOf(std::u16string_view value) {
    const std::string text(value.begin(), value.end());
    double number = 1;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    const std::string_view unit(end, text.data() + text.size());
    return error == std::errc() && (unit.empty() || unit == "%") ? std::optional(number) : std::nullopt;
}

bool IsTransparent(const Element& element) {
    const auto value = ValueInStyle(element, u"opacity", [](std::u16string_view text) { return OpacityOf(text).has_value(); });
    return value && *OpacityOf(*value) <= 0;
}

bool IsInvisible(const Element& element) {
    const auto value = ValueInStyle(element, u"visibility", [](std::u16string_view text) { return std::ranges::find(kVisibilities, text) != std::end(kVisibilities); });
    return value == u"hidden" || value == u"collapse";
}

std::optional<std::u16string> DisplayOf(const Element& element) {
    return ValueInStyle(element, u"display", [](std::u16string_view text) { return std::ranges::find(kDisplays, text) != std::end(kDisplays); });
}

bool IsNotDisplayed(const Element& element, bool isHiddenWithoutStyle) {
    const auto value = DisplayOf(element);
    return value ? *value == u"none" : isHiddenWithoutStyle;
}

bool HasHiddenAttribute(const Element& element) {
    return Dom::NamespaceOf(element) == Dom::Namespace::HTML && HasNamed(element, u"hidden");
}

bool IsHiddenRoot(const Element* element) {
    return element && (IsNotDisplayed(*element, HasHiddenAttribute(*element)) || IsInvisible(*element) || IsTransparent(*element));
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

bool ShownText::isInClosedDetails(const Dom::Node& node) {
    const auto* parent = Dom::ParentElement(node);
    if (!parent || !Dom::HasElementName(*parent, ElementName::HTML_details) || HasNamed(*parent, u"open")) return false;
    if (std::exchange(details, parent) != parent) {
        summary = Dom::FirstChild(*parent);
        for (; summary && !Dom::HasElementName(*summary, ElementName::HTML_summary); ++steps) summary = Dom::NextSkippingChildren(*summary, parent);
    }
    return summary != &node;
}

bool ShownText::isShown(const Dom::Node& text) {
    if (isInClosedDetails(text)) return false;
    for (const auto* parent = Dom::ParentElement(text); parent && Dom::NamespaceOf(*parent) == Dom::Namespace::SVG; parent = Dom::ParentElement(*parent)) {
        const auto name = Dom::ElementNameOf(*parent);
        if (name == ElementName::SVG_text) return true;
        if (std::ranges::find(kPartsOfSvgText, name) == std::end(kPartsOfSvgText)) return false;
    }
    return true;
}

bool ShownText::hidesItself(const Element& element) {
    if (isInClosedDetails(element)) return true;
    const bool isClosedDialog = Dom::HasElementName(element, ElementName::HTML_dialog) && ProgramWebKitVersion() != WebKitVersion::V610 && !HasNamed(element, u"open");
    return IsNotDisplayed(element, isClosedDialog || HasHiddenAttribute(element)) || IsInvisible(element);
}

ShownText::ShownText(const Dom::Document& document, std::size_t moreThan) {
    const auto* body = Dom::BodyOf(document);
    isPageHidden = IsHiddenRoot(body ? Dom::ParentElement(*body) : nullptr) || IsHiddenRoot(body) || (body && DisplayOf(*body) == u"contents");
    std::size_t length = 0;
    const auto* node = Dom::FirstChild(document);
    for (; node && length <= moreThan; ++steps) {
        if (Dom::IsText(*node)) {
            if (isShown(*node)) length += LengthOf(Dom::UnitsOf(static_cast<const Dom::CharacterData&>(*node).data));
            node = Dom::NextInTree(*node, nullptr);
            continue;
        }
        if (!Dom::HasFlag(*node, WebCoreAbi::NodeFlagIsElementNode)) {
            node = Dom::NextSkippingChildren(*node, nullptr);
            continue;
        }
        const auto& element = static_cast<const Element&>(*node);
        if (std::ranges::find(kSheetElements, Dom::ElementNameOf(element)) != std::end(kSheetElements)) sheetsBefore.insert(&element);
        const bool isVisible = !hidesItself(element);
        const bool isInput = Dom::HasElementName(element, ElementName::HTML_input), isSelect = Dom::HasElementName(element, ElementName::HTML_select);
        if (isVisible && isInput) length += LengthOf(TextOfInput(element));
        if (isVisible && Dom::HasElementName(element, ElementName::HTML_textarea) && !Dom::FirstChild(element)) length += LengthOf(ValueOf(element, NodeName::placeholderAttr));
        if (isVisible && isSelect) length += LengthOf(TextOfSelect(element));
        node = isVisible && !isSelect && !HidesItsChildren(element) ? Dom::NextInTree(element, nullptr) : Dom::NextSkippingChildren(element, nullptr);
    }
    isReached = length > moreThan;
}

bool ShownText::IsReachedBefore(std::span<const Element* const> sheets) const {
    return isReached && std::ranges::none_of(sheets, [&](const Element* sheet) { return sheetsBefore.contains(sheet); });
}

}  // namespace NKWebKit
