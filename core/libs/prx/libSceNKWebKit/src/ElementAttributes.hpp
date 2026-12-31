#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Dom {

void SynchronizeAllAttributes(const Element& element);

const Attribute* FindSynchronizedAttribute(const Element& element, const WebCore::QualifiedNameImpl& name);
const Attribute* FindSynchronizedAttribute(const Element& element, const String& qualifiedName);
const Attribute* FindSynchronizedAttribute(const Element& element, const String& namespaceURI, const String& localName);

const WtfAbi::AtomString& ValueOf(const Attribute* attribute);
const WtfAbi::AtomString& ValueOf(const Attr& attribute);
const WtfAbi::AtomString& ValueOf(const Element& element, NodeName attributeName);
bool HasAttribute(const Element& element, NodeName attributeName);

String LanguageOf(const Element& element);
String CrossOriginOf(const Element& element);
const WtfAbi::AtomString& ValidDirectionValue(const StringImpl* value);

}
