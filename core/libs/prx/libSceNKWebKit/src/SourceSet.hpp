#pragma once

#include <string>
#include <string_view>

namespace NKWebKit {

struct ChosenImage {
    std::u16string address;
    bool dependsOnPageWidth{};
};

ChosenImage ChooseImage(std::u16string_view sourceSet, std::u16string_view source, float deviceScale);

}  // namespace NKWebKit
