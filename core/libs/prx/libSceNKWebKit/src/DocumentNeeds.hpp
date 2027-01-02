#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit {

struct DocumentSettings {
    std::u16string defaultEncoding;
    bool usesEncodingDetector = false;
    bool isScriptingEnabled = false;
    bool isHttpEquivEnabled = false;
    Dom::OriginSettings origin{};
    std::vector<std::string> secureSchemes{};

    bool operator==(const DocumentSettings&) const = default;
};

struct ChangeRules {
    DocumentSettings settings;
    Dom::ParserEnvironment environment;
};

std::optional<ChangeRules> ChangeRulesOf(const Dom::Document& document, const std::string& caller);
void CheckStyle(std::u16string_view style, const std::string& caller);
void CheckChangedElement(const Dom::Element& element, const DocumentSettings& settings, const std::string& caller);
void CheckDocument(const Dom::Document& document, const DocumentSettings& settings, const std::string& caller);

}  // namespace NKWebKit
