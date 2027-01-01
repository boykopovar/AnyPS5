#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstddef>
#include <span>

namespace NKWebKit {

bool IsInHead(const Dom::Element& element);
bool HasShownText(const Dom::Document& document, std::span<const Dom::Element* const> ends, std::size_t moreThan);

}  // namespace NKWebKit
