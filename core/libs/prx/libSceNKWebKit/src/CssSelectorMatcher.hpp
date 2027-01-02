#pragma once

#include "prx/libSceNKWebKit/src/CssSelector.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

namespace NKWebKit::Css {

bool Matches(const Selector& selector, const Dom::Element& element, const Dom::Node* scope);

}
