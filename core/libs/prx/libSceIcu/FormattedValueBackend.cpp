#include "prx/libSceIcu/FormattedValueBackend.hpp"
#include "formattedval_impl.h"
#include "unicode/formattedvalue.h"
#include "unicode/utypes.h"

namespace Icu::FormattedValueBackend {

const char16_t* GetString(const void* value, std::int32_t* length, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    const char16_t* text = ufmtval_getString(static_cast<const UFormattedValue*>(value), length, &local);
    *status = static_cast<std::int32_t>(local);
    return text;
}

bool NextPosition(const void* value, PositionState& state, std::int32_t* status) {
    constexpr std::int8_t CategoryConstraint = 1;
    constexpr std::int8_t FieldConstraint = 2;
    icu::ConstrainedFieldPosition position;
    if (state.constraint == CategoryConstraint) position.constrainCategory(state.category);
    if (state.constraint == FieldConstraint) position.constrainField(state.category, state.field);
    position.setState(state.category, state.field, state.start, state.limit);
    position.setInt64IterationContext(state.context);
    auto local = static_cast<UErrorCode>(*status);
    const auto* impl = icu::UFormattedValueApiHelper::validate(static_cast<const UFormattedValue*>(value), local);
    const bool found = impl && impl->fFormattedValue->nextPosition(position, local);
    *status = static_cast<std::int32_t>(local);
    state.category = position.getCategory();
    state.field = position.getField();
    state.start = position.getStart();
    state.limit = position.getLimit();
    state.context = position.getInt64IterationContext();
    return found;
}

}
