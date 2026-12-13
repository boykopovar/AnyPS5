// Derived from icu4c/source/common/errorcode.cpp and errorcode.h@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/errorcode.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unicode/errorcode.h
//
// The upstream files' notices, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/ErrorCodeObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/ErrorName.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using Slot = const void*;

constexpr std::size_t HandleFailureSlot = 2;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

struct GuestErrorCode {
    const Slot* vtable;
    std::int32_t errorCode;
};

static_assert(sizeof(GuestErrorCode) == 16);
static_assert(offsetof(GuestErrorCode, errorCode) == 8);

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
        throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

}

extern "C" {

void APS5_VABI _ZN6icu_689ErrorCodeD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_689ErrorCodeD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_689ErrorCodeD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_689ErrorCodeD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

std::int32_t APS5_VABI _ZN6icu_689ErrorCode5resetEv_nid_postfix(void* self) {
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null ErrorCode");
    auto guest = Load<GuestErrorCode>(self, __func__);
    const std::int32_t previous = guest.errorCode;
    guest.errorCode = 0;
    Store(self, guest, __func__);
    return previous;
}

void APS5_VABI _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(const void* self) {
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null ErrorCode");
    const auto guest = Load<GuestErrorCode>(self, __func__);
    if (guest.errorCode <= 0) return;
    if (!guest.vtable) throw std::invalid_argument(std::string(__func__) + ": null ErrorCode vtable");
    using Handler = void (APS5_VABI*)(const void*);
    const Slot slot = Load<Slot>(guest.vtable + HandleFailureSlot, __func__);
    if (!slot) throw std::invalid_argument(std::string(__func__) + ": null handleFailure slot");
    reinterpret_cast<Handler>(const_cast<void*>(slot))(self);
}

void APS5_VABI _ZNK6icu_689ErrorCode13handleFailureEv_nid_postfix(const void*) {}

const char* APS5_VABI _ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(const void* self) {
    if (!self) throw std::invalid_argument(std::string(__func__) + ": null ErrorCode");
    const auto guest = Load<GuestErrorCode>(self, __func__);
    return u_errorName_nid_postfix(guest.errorCode);
}

}
