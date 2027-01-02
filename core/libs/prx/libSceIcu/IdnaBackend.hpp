#pragma once
#include <cstdint>
#include <string>

namespace Icu::IdnaBackend {

struct Conversion {
    std::u16string text;
    std::uint32_t errors = 0;
    bool transitionalDifferent = false;
};

void* OpenUts46(std::uint32_t options, std::int32_t* status);
void Close(void* idna);
Conversion NameToAscii(const void* idna, const std::u16string& name, std::int32_t* status);
Conversion NameToUnicode(const void* idna, const std::u16string& name, std::int32_t* status);

}
