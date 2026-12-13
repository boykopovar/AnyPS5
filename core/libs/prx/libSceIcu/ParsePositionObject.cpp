// Derived from icu4c/source/common/parsepos.cpp and parsepos.h@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/parsepos.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unicode/parsepos.h
//
// The upstream files' notices, verbatim (parsepos.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2003, International Business Machines
//   Corporation and others.  All Rights Reserved.
// parsepos.h:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2005, International Business Machines Corporation and others. All Rights Reserved.

#include "prx/libSceIcu/ParsePositionObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using Slot = const void*;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct GuestParsePosition {
    const Slot* vtable;
    std::int32_t index;
    std::int32_t errorIndex;
};

static_assert(sizeof(GuestParsePosition) == 16);
static_assert(offsetof(GuestParsePosition, index) == 8);
static_assert(offsetof(GuestParsePosition, errorIndex) == 12);

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

const Vtable<3>& ParsePositionTable() {
    static const Vtable<3> table{
        0, nullptr,
        {At(&_ZN6icu_6813ParsePositionD1Ev_nid_postfix), At(&_ZN6icu_6813ParsePositionD0Ev_nid_postfix),
         At(&_ZNK6icu_6813ParsePosition17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename T>
T Load(const void* address, const char* caller) {
    T value{};
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable ParsePosition");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable ParsePosition");
    }
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813ParsePositionD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813ParsePositionD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813ParsePositionD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6813ParsePositionD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(const void* self) {
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null ParsePosition");
    const GuestParsePosition source = Load<GuestParsePosition>(self, __func__);
    void* copy = uprv_malloc_nid_postfix(sizeof(GuestParsePosition));
    if (!copy) return nullptr;
    GuestParsePosition cloned{ParsePositionTable().slots, source.index, source.errorIndex};
    Store(copy, cloned, __func__);
    return copy;
}

}
