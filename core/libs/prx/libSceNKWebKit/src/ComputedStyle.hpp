#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace NKWebKit {

struct StyleSheet {
    Dom::Ref<Dom::Element> owner;
    WtfAbi::String text;
    bool isInactive{};
    bool isImported{};
};

struct PageStyle {
    std::uint32_t canvasColor{};
    double greatestHeight{};
    std::string unsupported;
};

PageStyle StyleOfPage(Dom::Document& document, const std::vector<StyleSheet>& sheets);

}  // namespace NKWebKit
