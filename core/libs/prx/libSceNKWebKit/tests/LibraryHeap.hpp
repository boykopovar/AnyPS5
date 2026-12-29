#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif
#include <windows.h>
#endif

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string_view>

namespace InspectorTest {

#ifdef _WIN32

constexpr bool CanCountLibraryHeap = true;

inline std::mutex libraryHeapMutex;
inline std::map<void*, std::size_t> libraryAllocations;
inline decltype(&std::malloc) libraryMalloc;
inline decltype(&std::free) libraryFree;

inline void* AllocateForLibrary(std::size_t size) {
    void* const pointer = libraryMalloc(size);
    const std::lock_guard lock(libraryHeapMutex);
    if (pointer) libraryAllocations[pointer] = size;
    return pointer;
}

inline void FreeForLibrary(void* pointer) {
    {
        const std::lock_guard lock(libraryHeapMutex);
        libraryAllocations.erase(pointer);
    }
    libraryFree(pointer);
}

template<typename TFunction>
bool ReplaceLibraryImport(std::string_view name, TFunction replacement, TFunction& original) {
    auto* const base = reinterpret_cast<std::byte*>(GetModuleHandleA("libSceNKWebKit.prx"));
    if (!base) return false;
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& directory = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (const auto* import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); import->Name; ++import) {
        const auto* imported = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
        for (; imported->u1.AddressOfData; ++imported, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(imported->u1.Ordinal)) continue;
            if (name != reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + imported->u1.AddressOfData)->Name) continue;
            DWORD protection;
            if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) return false;
            original = reinterpret_cast<TFunction>(slot->u1.Function);
            slot->u1.Function = reinterpret_cast<ULONGLONG>(replacement);
            return VirtualProtect(slot, sizeof(*slot), protection, &protection);
        }
    }
    return false;
}

inline bool CountLibraryHeap() {
    return ReplaceLibraryImport("malloc", &AllocateForLibrary, libraryMalloc) && ReplaceLibraryImport("free", &FreeForLibrary, libraryFree);
}

inline std::size_t LibraryAllocationCount() {
    const std::lock_guard lock(libraryHeapMutex);
    return libraryAllocations.size();
}

#else

constexpr bool CanCountLibraryHeap = false;

inline bool CountLibraryHeap() { return false; }
inline std::size_t LibraryAllocationCount() { return 0; }

#endif

}  // namespace InspectorTest
