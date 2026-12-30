#pragma once

#include "prx/libSceNKWebKit/src/HtmlInputStream.hpp"

#include <optional>
#include <string>

namespace NKWebKit::Html {

struct DecodedEntity {
    bool needsMoreInput{false};
    std::u16string characters;
};

DecodedEntity ConsumeEntity(InputStream& source, char16_t additionalAllowedCharacter);

}
