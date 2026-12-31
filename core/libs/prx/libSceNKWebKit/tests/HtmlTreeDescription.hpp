#pragma once

#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <string>
#include <string_view>

namespace HtmlTreeTest {

using namespace NKWebKit;

inline void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "HTML parser check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

inline std::string Escaped(const WtfAbi::StringImpl* string) {
    std::string result;
    if (!string) return result;
    const auto view = WtfAbi::ViewOf(string);
    for (unsigned index = 0; index < view.length; ++index) {
        const char16_t unit = WtfAbi::CodeUnitAt(view, index);
        if (unit == u'\n') {
            result += "\\n";
        } else if (unit >= 0x20 && unit < 0x7f && unit != u'\\') {
            result += static_cast<char>(unit);
        } else {
            char escape[8];
            std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(unit));
            result += escape;
        }
    }
    return result;
}

inline std::string EscapedValue(const WtfAbi::StringImpl* string) {
    std::string result = Escaped(string);
    for (auto space = result.find(' '); space != std::string::npos; space = result.find(' ', space)) result.replace(space, 1, "\\u0020");
    return result;
}

inline std::string EscapedOrDash(const WtfAbi::StringImpl* string) {
    return string && string->length ? Escaped(string) : "-";
}

inline std::string Describe(const Dom::Node& node);

inline std::string DescribeChildren(const Dom::Node& parent) {
    std::string result;
    for (const Dom::Node* child = Dom::FirstChild(parent); child; child = child->next) {
        Require(child->parentNode == &parent);
        Require(child->next ? child->next->previous == child : WebCoreAbi::LastChild(parent) == child);
        if (child != Dom::FirstChild(parent)) result += ' ';
        result += Describe(*child);
    }
    return result;
}

inline std::string DescribeElement(const Dom::Element& element) {
    std::string result;
    if (Dom::NamespaceOf(element) == Dom::Namespace::SVG) result = "svg ";
    if (Dom::NamespaceOf(element) == Dom::Namespace::MathML) result = "math ";
    result += Escaped(element.tagName->m_localName);
    char separator = '[';
    for (const Dom::Attribute& attribute : Dom::AttributesOf(element)) {
        result += separator;
        separator = ' ';
        Require(!attribute.name->m_prefix || attribute.name->m_namespace);
        if (attribute.name->m_prefix) result += Escaped(attribute.name->m_prefix) + ':';
        result += Escaped(attribute.name->m_localName) + '=' + EscapedValue(attribute.value);
    }
    if (separator == ' ') result += ']';
    std::string children = DescribeChildren(element);
    if (const Dom::ContainerNode* content = Dom::TemplateContentIfExists(element))
        children = '{' + DescribeChildren(*content) + '}' + (children.empty() ? "" : " ") + children;
    return children.empty() ? result : result + '(' + children + ')';
}

inline std::string Describe(const Dom::Node& node) {
    switch (Dom::TypeOf(node)) {
    case Dom::NodeType::Element:
        return DescribeElement(static_cast<const Dom::Element&>(node));
    case Dom::NodeType::Text:
        return '\'' + Escaped(static_cast<const Dom::CharacterData&>(node).data) + '\'';
    case Dom::NodeType::Comment:
        return "<!--" + Escaped(static_cast<const Dom::CharacterData&>(node).data) + "-->";
    case Dom::NodeType::DocumentType: {
        const auto& doctype = static_cast<const Dom::DocumentType&>(node);
        return "<!" + EscapedOrDash(doctype.name) + ' ' + EscapedOrDash(doctype.publicId) + ' ' + EscapedOrDash(doctype.systemId) + '>';
    }
    default:
        Require(false);
        return {};
    }
}

inline std::string DescribeDocument(const Dom::Document& document) {
    switch (document.compatibilityMode) {
    case Dom::CompatibilityMode::Quirks:
        return "quirks " + DescribeChildren(document);
    case Dom::CompatibilityMode::LimitedQuirks:
        return "limited " + DescribeChildren(document);
    case Dom::CompatibilityMode::NoQuirks:
        break;
    }
    return "noquirks " + DescribeChildren(document);
}

inline std::string ParseWhole(std::u16string_view input, bool isScriptingEnabled = false) {
    return DescribeDocument(*Html::ParseDocument(input, isScriptingEnabled));
}

inline std::string ParseInPieces(std::u16string_view input, std::size_t pieceLength) {
    const Dom::Ref<Dom::Document> document = Dom::CreateDocument(true, {}, {});
    Html::DocumentParser parser(*document);
    for (; !input.empty(); input.remove_prefix(std::min(pieceLength, input.size()))) parser.Append(input.substr(0, pieceLength));
    parser.Finish();
    return DescribeDocument(*document);
}

}
