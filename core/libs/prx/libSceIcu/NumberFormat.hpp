#pragma once
#include <functional>

namespace Icu {

bool AdoptNumberFormat(const void* fmt, const std::function<bool(void*)>& adopt);

}
