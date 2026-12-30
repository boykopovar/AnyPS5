#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Dom {

void ProcessBaseElement(Document& document);
void ProcessMetaElement(const Element& meta);

void MetadataElementInserted(const Element& element);
void MetadataElementRemoved(const Element& element, Document& document);
void MetadataAttributeChanged(const Element& element, const Attribute& attribute);

}
