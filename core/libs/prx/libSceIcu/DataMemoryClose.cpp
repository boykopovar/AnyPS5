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
#include <mutex>
#include <stdexcept>
#include <udatamem.h>
#include <unordered_map>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace IcuDataMemoryOwnership {

namespace {

struct TrustedRecord {
    const void* pHeader;
    void* mapAddr;
    void* map;
};

std::mutex registryMutex;
std::unordered_map<void*, TrustedRecord> registry;

}

void Register(void* pointer, const void* pHeader, void* mapAddr, void* map) {
    if (!pointer) return;
    std::lock_guard<std::mutex> lock(registryMutex);
    registry[pointer] = TrustedRecord{pHeader, mapAddr, map};
}

bool TryClose(void* pointer) {
    if (!pointer) return false;
    std::lock_guard<std::mutex> lock(registryMutex);
    auto it = registry.find(pointer);
    if (it == registry.end()) return false;
    const TrustedRecord trusted = it->second;
    registry.erase(it);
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
    uprv_free(pointer);
    return true;
}

bool IsRegistered(void* pointer) {
    if (!pointer) return false;
    std::lock_guard<std::mutex> lock(registryMutex);
    return registry.find(pointer) != registry.end();
}

}

extern "C" {

void APS5_VABI udata_close_nid_postfix(UDataMemory* data) {
    if (!data) return;

    const int savedErrno = errno;
    UDataMemory local{};
    const bool readable = GuestCopyIn_nid_no_patch(&local, data, sizeof(local));
    errno = savedErrno;
    if (!readable) throw std::invalid_argument(__func__);

    if (IcuDataMemoryOwnership::TryClose(data)) {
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
