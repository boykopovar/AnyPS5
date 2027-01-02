#pragma once

#include "prx/libSceNKWebKit/src/CssSelector.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <vector>

namespace NKWebKit::Css {

SelectorList ParseQuery(const Dom::Document& document, const WtfAbi::String& text);
std::vector<Dom::Element*> FindElements(Dom::ContainerNode& root, const SelectorList& list, bool isFirstOnly);
bool MatchesQuery(const Dom::Element& element, const SelectorList& list);
Dom::Element* FindClosest(Dom::Element& element, const SelectorList& list);

}
