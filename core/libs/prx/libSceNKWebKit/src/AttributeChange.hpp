#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstdint>
#include <optional>

namespace NKWebKit::Dom {

enum class ExceptionCode : std::int32_t { InvalidCharacter = 3, NotFound = 5, InUseAttribute = 7, Syntax = 9, Namespace = 11 };

struct AttributeNodeResult {
    Ref<Attr> node{};
    std::optional<ExceptionCode> error{};
};

void SetAttribute(Element& element, const Name& name, const String& value);
void SetAttribute(Element& element, NodeName name, const String& value);
std::optional<ExceptionCode> SetAttribute(Element& element, const String& qualifiedName, const String& value);
std::optional<ExceptionCode> SetAttribute(Element& element, const String& namespaceURI, const String& qualifiedName, const String& value);
bool RemoveAttribute(Element& element, const Attribute* attribute);

void SetValue(Attr& node, const String& value);
AttributeNodeResult SetAttributeNode(Element& element, Attr& node);
AttributeNodeResult SetNamespacedAttributeNode(Element& element, Attr& node);
AttributeNodeResult RemoveAttributeNode(Element& element, Attr& node);
AttributeNodeResult DetachAttribute(Element& element, const Attribute* attribute);

}
