#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Dom {

void ProcessBaseElement(Document& document);
void ProcessMetaElement(const Element& meta);

}
