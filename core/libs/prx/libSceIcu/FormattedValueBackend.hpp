#pragma once
#include <cstdint>

namespace Icu::FormattedValueBackend {

const char16_t* GetString(const void* value, std::int32_t* length, std::int32_t* status);

}
