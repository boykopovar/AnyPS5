#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <string>
#include <vector>

namespace NKWebKit {

struct SheetFiles {
    std::vector<std::u16string> imports;
    std::vector<std::u16string> others;
    bool mayImportMore{};
};

SheetFiles FilesOfSheet(const WtfAbi::String& text);
bool MayChangeStyle(const WtfAbi::String& text);

}  // namespace NKWebKit
