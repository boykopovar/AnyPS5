#pragma once
#include <cstdint>

namespace Icu::FormattedValueBackend {

struct PositionState {
    std::int32_t category;
    std::int32_t field;
    std::int32_t start;
    std::int32_t limit;
    std::int64_t context;
    std::int8_t constraint;
};

const char16_t* GetString(const void* value, std::int32_t* length, std::int32_t* status);
bool NextPosition(const void* value, PositionState& state, std::int32_t* status);

}
