#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/MarkupNames.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace NKWebKit::Html {

using Markup::TagName;

enum class TokenType : std::uint8_t { Uninitialized, Doctype, StartTag, EndTag, Comment, Character, EndOfFile };

struct DoctypeData {
    std::u16string publicIdentifier;
    std::u16string systemIdentifier;
    bool hasPublicIdentifier{false};
    bool hasSystemIdentifier{false};
    bool forceQuirks{false};
};

struct RawAttribute {
    std::u16string name;
    std::u16string value;
};

struct RawToken {
    TokenType type{TokenType::Uninitialized};
    std::u16string data;
    bool isSelfClosing{false};
    std::vector<RawAttribute> attributes;
    DoctypeData doctype;

    void Clear();
};

class Token {
public:
    explicit Token(RawToken&& token);
    Token(TokenType type, TagName tagName, std::vector<Dom::NewAttribute> attributes = {});

    TokenType Type() const { return type; }
    TagName Tag() const { return tagName; }
    void SetTag(TagName value) { tagName = value; }
    const WtfAbi::String& Name() const;
    const DoctypeData& Doctype() const { return doctype; }
    bool IsSelfClosing() const { return isSelfClosing; }
    const std::vector<Dom::NewAttribute>& Attributes() const { return attributes; }
    std::vector<Dom::NewAttribute>& Attributes() { return attributes; }
    bool HasDuplicateAttribute() const { return hasDuplicateAttribute; }
    const Dom::NewAttribute* FindAttribute(Markup::NodeName attributeName) const;
    const std::u16string& Characters() const { return characters; }

private:
    TokenType type;
    TagName tagName{TagName::Unknown};
    WtfAbi::String name;
    DoctypeData doctype;
    bool isSelfClosing{false};
    bool hasDuplicateAttribute{false};
    std::vector<Dom::NewAttribute> attributes;
    std::u16string characters;
};

}
