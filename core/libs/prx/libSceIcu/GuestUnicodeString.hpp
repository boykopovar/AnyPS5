#pragma once

#include "unicode/unistr.h"

namespace Icu {

void ReadGuestUnicodeString_nid_no_patch(icu::UnicodeString& result, const void* object, const char* caller);

}
