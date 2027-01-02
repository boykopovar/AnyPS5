#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstddef>
#include <span>
#include <unordered_set>

namespace NKWebKit {

bool IsInHead(const Dom::Element& element);

class ShownText {
public:
    ShownText(const Dom::Document& document, std::size_t moreThan);

    bool IsPageHidden() const { return isPageHidden; }
    bool IsReachedBefore(std::span<const Dom::Element* const> sheets) const;
    std::size_t Steps() const { return steps; }

private:
    bool isInClosedDetails(const Dom::Node& node);
    bool isShown(const Dom::Node& text);
    bool hidesItself(const Dom::Element& element);

    std::unordered_set<const Dom::Element*> sheetsBefore;
    const Dom::Element* details = nullptr;
    const Dom::Node* summary = nullptr;
    std::size_t steps = 0;
    bool isPageHidden = false;
    bool isReached = false;
};

}  // namespace NKWebKit
