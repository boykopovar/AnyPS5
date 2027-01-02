#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/FormattedValueBackend.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>

namespace {

constexpr std::int32_t Magic = 0x55434600;
constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t InvalidFormatError = 3;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t CategoryUndefined = 0;

enum class Constraint : std::int8_t {
    None,
    Category,
    Field
};

struct Position {
    std::int32_t magic = Magic;
    std::int32_t field = 0;
    std::int32_t start = 0;
    std::int32_t limit = 0;
    std::int32_t category = CategoryUndefined;
    Constraint constraint = Constraint::None;
    std::int64_t context = 0;
};

template <typename T>
bool GuestCopyIn(T& out, const void* source) {
    return GuestPtr<const T>(source).CopyIn(out);
}

template <typename T>
bool GuestCopyOut(void* destination, const T& value) {
    return GuestPtr<T>(destination).CopyOut(value);
}

bool GuestWritable(void* destination, std::size_t bytes) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, bytes);
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, bytes);
    }
    errno = savedErrno;
    return writable;
}

Position* Validate(const UConstrainedFieldPosition* handle, std::int32_t* error, const char* caller) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t currentError = 0;
    if (!GuestCopyIn(currentError, error)) GuestFault_nid_no_patch(caller);
    if (currentError > 0) return nullptr;
    if (!handle) {
        if (!GuestCopyOut(error, IllegalArgumentError)) GuestFault_nid_no_patch(caller);
        return nullptr;
    }
    std::int32_t magic = 0;
    if (!GuestCopyIn(magic, handle)) GuestFault_nid_no_patch(caller);
    if (magic != Magic) {
        if (!GuestCopyOut(error, InvalidFormatError)) GuestFault_nid_no_patch(caller);
        return nullptr;
    }
    return reinterpret_cast<Position*>(const_cast<UConstrainedFieldPosition*>(handle));
}

}

std::int8_t Icu::NextFieldPosition(const void* value, UConstrainedFieldPosition* handle, std::int32_t* status, const char* caller) {
    Position before{};
    if (!GuestCopyIn(before, handle)) GuestFault_nid_no_patch(caller);
    FormattedValueBackend::PositionState state{before.category, before.field, before.start, before.limit, before.context,
                                               static_cast<std::int8_t>(before.constraint)};
    const bool found = FormattedValueBackend::NextPosition(value, state, status);
    Position after = before;
    after.category = state.category;
    after.field = state.field;
    after.start = state.start;
    after.limit = state.limit;
    after.context = state.context;
    if ((after.category != before.category || after.field != before.field || after.start != before.start ||
         after.limit != before.limit || after.context != before.context) &&
        !GuestCopyOut(handle, after)) {
        GuestFault_nid_no_patch(caller);
    }
    return found ? 1 : 0;
}

extern "C" {

UConstrainedFieldPosition* APS5_VABI ucfpos_open_nid_postfix(std::int32_t* error) {
    auto* position = new (std::nothrow) Position();
    if (!position) {
        if (!error) APS5_INVALID_ARG_EX;
        if (!GuestCopyOut(error, MemoryAllocationError)) {
            GuestFault_nid_no_patch(__func__);
        }
        return nullptr;
    }
    return reinterpret_cast<UConstrainedFieldPosition*>(position);
}

void APS5_VABI ucfpos_close_nid_postfix(UConstrainedFieldPosition* handle) {
    std::int32_t error = 0;
    auto* position = Validate(handle, &error, __func__);
    if (!position) return;
    position->magic = 0;
    delete position;
}

void APS5_VABI ucfpos_constrainCategory_nid_postfix(UConstrainedFieldPosition* handle, std::int32_t category, std::int32_t* error) {
    auto* position = Validate(handle, error, __func__);
    if (!position) return;
    position->constraint = Constraint::Category;
    position->category = category;
}

void APS5_VABI ucfpos_constrainField_nid_postfix(UConstrainedFieldPosition* handle, std::int32_t category, std::int32_t field, std::int32_t* error) {
    auto* position = Validate(handle, error, __func__);
    if (!position) return;
    position->constraint = Constraint::Field;
    position->category = category;
    position->field = field;
}

std::int32_t APS5_VABI ucfpos_getCategory_nid_postfix(const UConstrainedFieldPosition* handle, std::int32_t* error) {
    const auto* position = Validate(handle, error, __func__);
    return position ? position->category : CategoryUndefined;
}

std::int32_t APS5_VABI ucfpos_getField_nid_postfix(const UConstrainedFieldPosition* handle, std::int32_t* error) {
    const auto* position = Validate(handle, error, __func__);
    return position ? position->field : 0;
}

void APS5_VABI ucfpos_getIndexes_nid_postfix(const UConstrainedFieldPosition* handle, std::int32_t* start, std::int32_t* limit, std::int32_t* error) {
    const auto* position = Validate(handle, error, __func__);
    if (!position) return;
    if (!start || !limit) APS5_INVALID_ARG_EX;
    if (!GuestWritable(start, sizeof(*start)) ||
        !GuestWritable(limit, sizeof(*limit))) {
        GuestFault_nid_no_patch(__func__);
    }
    if (!GuestCopyOut(start, position->start) ||
        !GuestCopyOut(limit, position->limit)) {
        GuestFault_nid_no_patch(__func__);
    }
}

}
