#include "prx/libSceIcu/FormattedValueBackend.hpp"
#include "unicode/formattedvalue.h"
#include "unicode/utypes.h"

namespace Icu::FormattedValueBackend {

const char16_t* GetString(const void* value, std::int32_t* length, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const char16_t* text = ufmtval_getString(static_cast<const UFormattedValue*>(value), length, &local);
    *status = static_cast<std::int32_t>(local);
    return text;
}

}
