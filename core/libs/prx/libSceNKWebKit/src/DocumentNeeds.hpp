#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace NKWebKit {

struct DocumentSettings {
    std::u16string defaultEncoding;
    bool usesEncodingDetector = false;
    bool isScriptingEnabled = false;
    bool isHttpEquivEnabled = false;
    Dom::OriginSettings origin{};
    std::vector<std::string> secureSchemes{};
    std::vector<std::string> policyBypassingSchemes{};

    bool operator==(const DocumentSettings&) const = default;
};

struct UncheckedElements {
    void Add(Dom::Element& element);

    std::vector<Dom::Ref<Dom::Element>> elements;
    std::unordered_set<const Dom::Element*> waiting;
    std::vector<Dom::Ref<Dom::Element>> openStyles;
    std::unordered_map<const Dom::Node*, Dom::Ref<Dom::Node>> picturesWithSource;
    bool hasForm = false;
    bool hasControl = false;
};

void CheckStyle(std::u16string_view style, const std::string& caller);
void CheckDocument(const Dom::Document& document, UncheckedElements& unchecked, const DocumentSettings& settings, const std::string& caller);

}  // namespace NKWebKit
