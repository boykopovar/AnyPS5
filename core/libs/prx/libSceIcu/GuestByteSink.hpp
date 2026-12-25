#pragma once

#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <string_view>

namespace Icu {

void AppendGuestSink(LocaleByteSink* sink, std::string_view text, const char* caller);

}
