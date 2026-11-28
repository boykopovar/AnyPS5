// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
******************************************************************************
*
*   Copyright (C) 1999-2010, International Business Machines
*   Corporation and others.  All Rights Reserved.
*
******************************************************************************/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/udatamem.cpp

#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/DataMemoryOwnership.hpp"
#include "prx/libc/include/General.hpp"
#include <cmemory.h>
#include <cerrno>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <udatamem.h>
#include <unordered_map>
#include <unordered_set>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace IcuDataMemoryOwnership {

namespace {

constexpr std::size_t MaxQuarantinedEntries = 256;

struct OwnershipState {
    std::mutex mutex;
    std::unordered_map<void*, TrustedRecord> registry;
    std::unordered_set<void*> quarantined;
    std::deque<void*> quarantineOrder;

    ~OwnershipState() {
        std::lock_guard<std::mutex> lock(mutex);
        for (void* pointer : quarantineOrder) {
            uprv_free(pointer);
        }
        quarantineOrder.clear();
        quarantined.clear();
    }
};

OwnershipState& State() {
    static OwnershipState state;
    return state;
}

}

bool IsQuarantined(void* pointer) {
    if (!pointer) return false;
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.quarantined.find(pointer) != state.quarantined.end();
}

void Register(void* pointer, const void* pHeader, void* mapAddr, void* map) {
    if (!pointer) return;
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.registry[pointer] = TrustedRecord{pHeader, mapAddr, map};
}

bool TryTakeAndQuarantine(void* pointer, TrustedRecord& out, void*& evictedToFree) {
    evictedToFree = nullptr;
    if (!pointer) return false;
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.registry.find(pointer);
    if (it == state.registry.end()) return false;
    out = it->second;
    state.registry.erase(it);
    if (state.quarantined.insert(pointer).second) {
        state.quarantineOrder.push_back(pointer);
        if (state.quarantineOrder.size() > MaxQuarantinedEntries) {
            evictedToFree = state.quarantineOrder.front();
            state.quarantineOrder.pop_front();
            state.quarantined.erase(evictedToFree);
        }
    }
    return true;
}

}

extern "C" {

void APS5_VABI udata_close_nid_postfix(UDataMemory* data) {
    if (!data) return;
    if (IcuDataMemoryOwnership::IsQuarantined(data)) return;

    const int savedErrno = errno;
    UDataMemory local{};
    const bool readable = GuestCopyIn_nid_no_patch(&local, data, sizeof(local));
    errno = savedErrno;
    if (!readable) throw std::invalid_argument(__func__);

    IcuDataMemoryOwnership::TrustedRecord trusted{};
    void* evictedToFree = nullptr;
    if (IcuDataMemoryOwnership::TryTakeAndQuarantine(data, trusted, evictedToFree)) {
#if defined(_WIN32)
        if (trusted.map && trusted.pHeader) {
            UnmapViewOfFile(const_cast<void*>(trusted.pHeader));
            CloseHandle(static_cast<HANDLE>(trusted.map));
        }
#else
        if (trusted.map && trusted.mapAddr && trusted.pHeader) {
            const auto length = static_cast<char*>(trusted.map) - static_cast<char*>(trusted.mapAddr);
            if (length > 0) munmap(trusted.mapAddr, static_cast<std::size_t>(length));
        }
#endif
        UDataMemory cleared{};
        cleared.length = -1;
        std::memcpy(data, &cleared, sizeof(cleared));
        if (evictedToFree) {
            uprv_free(evictedToFree);
        }
        errno = savedErrno;
        return;
    }

    UDataMemory cleared{};
    cleared.length = -1;
    const int savedCopyErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(data, &cleared, sizeof(cleared));
    errno = savedCopyErrno;
    if (!written) throw std::invalid_argument(__func__);
}

}
