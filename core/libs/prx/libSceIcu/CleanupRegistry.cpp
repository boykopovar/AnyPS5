// Derived from icu4c/source/common/ucln_cmn.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucln_cmn.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   ******************************************************************************
//   * Copyright (C) 2001-2014, International Business Machines
//   *                Corporation and others. All Rights Reserved.
//   ******************************************************************************

#include "prx/libSceIcu/CleanupRegistry.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>

namespace {

using GuestCleanupFn = std::int8_t (APS5_VABI*)();

constexpr std::int32_t UclnStart = -1;
constexpr std::int32_t UclnCommon = 8;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

std::mutex& CleanupMutex() {
    static std::mutex mutex;
    return mutex;
}

std::array<GuestCleanupFn, static_cast<std::size_t>(UclnCommon)>& CleanupSlots() {
    static std::array<GuestCleanupFn, static_cast<std::size_t>(UclnCommon)> slots{};
    return slots;
}

std::size_t ValidLibrarySlot(std::int32_t type, const char* caller) {
    if (type <= UclnStart || type >= UclnCommon) {
        const ErrnoGuard savedErrno;
        throw std::invalid_argument(std::string(caller) + ": invalid ECleanupLibraryType");
    }
    return static_cast<std::size_t>(type);
}

void RegisterCleanupImpl(std::int32_t type, GuestCleanupFn func, const char* caller) {
    const std::size_t index = ValidLibrarySlot(type, caller);
    std::lock_guard<std::mutex> lock(CleanupMutex());
    CleanupSlots()[index] = func;
}

void CleanupOneImpl(std::int32_t type, const char* caller) {
    const std::size_t index = ValidLibrarySlot(type, caller);
    GuestCleanupFn func = nullptr;
    {
        std::lock_guard<std::mutex> lock(CleanupMutex());
        auto& slots = CleanupSlots();
        func = slots[index];
        slots[index] = nullptr;
    }
    if (func) func();
}

}

extern "C" {

void APS5_VABI ucln_registerCleanup_nid_postfix(std::int32_t type, std::int8_t (APS5_VABI* func)()) {
    RegisterCleanupImpl(type, func, __func__);
}

void APS5_VABI ucln_cleanupOne_nid_postfix(std::int32_t type) {
    CleanupOneImpl(type, __func__);
}

}
