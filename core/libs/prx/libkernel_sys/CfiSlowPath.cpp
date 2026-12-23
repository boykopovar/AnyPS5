#include "prx/libkernel_sys/include/AdditionalExports.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>

#if defined(__linux__)
#include <dlfcn.h>
#include <link.h>

#include <map>
#include <mutex>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <vector>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

using CfiCheck = int (APS5_VABI*)(std::uint64_t, void*, void*);

constexpr std::uintptr_t PageShift = 12;
constexpr std::array<const char*, 4> CfiCheckNames{"__cfi_check", "iSB5fJWVqIU", "__cfi_check#guest", "iSB5fJWVqIU#guest"};

#if defined(__linux__)
struct Image {
    bool found = false;
    std::uintptr_t base = 0;
    std::string name;
    unsigned long long adds = 0;
    unsigned long long subs = 0;
};

struct Search {
    std::uintptr_t page = 0;
    Image image;
};

int FindImage(dl_phdr_info* info, std::size_t size, void* data) {
    auto& search = *static_cast<Search*>(data);
    if (size >= offsetof(dl_phdr_info, dlpi_subs) + sizeof(info->dlpi_subs)) {
        search.image.adds = info->dlpi_adds;
        search.image.subs = info->dlpi_subs;
    }
    for (std::uint16_t index = 0; index < info->dlpi_phnum; ++index) {
        const auto& header = info->dlpi_phdr[index];
        if (header.p_type != PT_LOAD || header.p_memsz == 0) continue;
        const auto begin = static_cast<std::uintptr_t>(info->dlpi_addr + header.p_vaddr);
        const auto end = begin + static_cast<std::uintptr_t>(header.p_memsz);
        if (search.page < (begin >> PageShift) || search.page > ((end - 1) >> PageShift)) continue;
        search.image.found = true;
        search.image.base = static_cast<std::uintptr_t>(info->dlpi_addr);
        search.image.name = info->dlpi_name != nullptr ? info->dlpi_name : "";
        return 1;
    }
    return 0;
}

bool OwnedBy(const void* symbol, std::uintptr_t base) {
    Dl_info info{};
    link_map* map = nullptr;
    return ::dladdr1(symbol, &info, reinterpret_cast<void**>(&map), RTLD_DL_LINKMAP) != 0 && map != nullptr && map->l_addr == base;
}

std::uintptr_t ExportedCfiCheck(const Image& image) {
    void* handle = ::dlopen(image.name.empty() ? nullptr : image.name.c_str(), RTLD_LAZY | RTLD_NOLOAD);
    if (handle == nullptr) return 0;
    std::uintptr_t found = 0;
    for (const char* name : CfiCheckNames) {
        void* symbol = ::dlsym(handle, name);
        if (symbol != nullptr && OwnedBy(symbol, image.base)) {
            found = reinterpret_cast<std::uintptr_t>(symbol);
            break;
        }
    }
    ::dlclose(handle);
    return found;
}

std::uintptr_t CachedCfiCheck(const Image& image) {
    static std::mutex mutex;
    static std::map<std::uintptr_t, std::uintptr_t> checks;
    static unsigned long long adds = 0;
    static unsigned long long subs = 0;
    {
        std::lock_guard lock(mutex);
        if (image.adds != adds || image.subs != subs) {
            checks.clear();
            adds = image.adds;
            subs = image.subs;
        }
        const auto cached = checks.find(image.base);
        if (cached != checks.end()) return cached->second;
    }
    const auto check = ExportedCfiCheck(image);
    std::lock_guard lock(mutex);
    if (image.adds == adds && image.subs == subs) checks.emplace(image.base, check);
    return check;
}

std::optional<std::uintptr_t> ModuleCfiCheck(std::uintptr_t address) {
    Search search{address >> PageShift, {}};
    ::dl_iterate_phdr(FindImage, &search);
    if (!search.image.found) return std::nullopt;
    return CachedCfiCheck(search.image);
}
#elif defined(__APPLE__)
struct PageRange {
    std::uintptr_t first = 0;
    std::uintptr_t last = 0;
};

struct LoadedImages {
    std::mutex mutex;
    std::map<const mach_header*, std::vector<PageRange>> pages;
    std::map<const mach_header*, std::uintptr_t> checks;
    unsigned long long removals = 0;
};

LoadedImages& Loaded() {
    static auto* loaded = new LoadedImages;
    return *loaded;
}

void AddImage(const mach_header* header, std::intptr_t slide) {
    if (header == nullptr || header->magic != MH_MAGIC_64) return;
    const auto* image = reinterpret_cast<const mach_header_64*>(header);
    std::vector<PageRange> ranges;
    const auto* command = reinterpret_cast<const unsigned char*>(image + 1);
    for (std::uint32_t index = 0; index < image->ncmds; ++index) {
        const auto* load = reinterpret_cast<const load_command*>(command);
        if (load->cmd == LC_SEGMENT_64) {
            const auto* segment = reinterpret_cast<const segment_command_64*>(load);
            if (segment->vmsize != 0 && segment->initprot != VM_PROT_NONE) {
                const auto begin = static_cast<std::uintptr_t>(segment->vmaddr + slide);
                ranges.push_back({begin >> PageShift, (begin + static_cast<std::uintptr_t>(segment->vmsize) - 1) >> PageShift});
            }
        }
        command += load->cmdsize;
    }
    auto& loaded = Loaded();
    std::lock_guard lock(loaded.mutex);
    loaded.pages[header] = std::move(ranges);
    loaded.checks.erase(header);
}

void RemoveImage(const mach_header* header, std::intptr_t) {
    auto& loaded = Loaded();
    std::lock_guard lock(loaded.mutex);
    loaded.pages.erase(header);
    loaded.checks.erase(header);
    ++loaded.removals;
}

std::uintptr_t ExportedCfiCheck(const mach_header* header) {
    Dl_info image{};
    if (::dladdr(header, &image) == 0 || image.dli_fname == nullptr) return 0;
    void* handle = header->filetype == MH_EXECUTE ? ::dlopen(nullptr, RTLD_LAZY) : ::dlopen(image.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
    if (handle == nullptr) return 0;
    std::uintptr_t found = 0;
    for (const char* name : CfiCheckNames) {
        void* symbol = ::dlsym(handle, name);
        Dl_info owner{};
        if (symbol != nullptr && ::dladdr(symbol, &owner) != 0 && owner.dli_fbase == header) {
            found = reinterpret_cast<std::uintptr_t>(symbol);
            break;
        }
    }
    ::dlclose(handle);
    return found;
}

std::optional<std::uintptr_t> ModuleCfiCheck(std::uintptr_t address) {
    static std::once_flag registered;
    std::call_once(registered, [] {
        _dyld_register_func_for_remove_image(RemoveImage);
        _dyld_register_func_for_add_image(AddImage);
    });
    const auto page = address >> PageShift;
    auto& loaded = Loaded();
    const mach_header* header = nullptr;
    unsigned long long removals = 0;
    {
        std::lock_guard lock(loaded.mutex);
        for (const auto& [image, ranges] : loaded.pages) {
            if (std::any_of(ranges.begin(), ranges.end(), [page](const PageRange& range) { return page >= range.first && page <= range.last; })) {
                header = image;
                break;
            }
        }
        if (header == nullptr) return std::nullopt;
        const auto cached = loaded.checks.find(header);
        if (cached != loaded.checks.end()) return cached->second;
        removals = loaded.removals;
    }
    const auto check = ExportedCfiCheck(header);
    std::lock_guard lock(loaded.mutex);
    if (loaded.removals == removals && loaded.pages.contains(header)) loaded.checks.emplace(header, check);
    return check;
}
#elif defined(_WIN32)
std::optional<std::uintptr_t> ModuleCfiCheck(std::uintptr_t address) {
    constexpr DWORD Flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(Flags, reinterpret_cast<LPCWSTR>(address), &module) || module == nullptr) return std::nullopt;
    for (const char* name : CfiCheckNames) {
        const auto symbol = reinterpret_cast<std::uintptr_t>(GetProcAddress(module, name));
        HMODULE owner = nullptr;
        if (symbol != 0 && GetModuleHandleExW(Flags, reinterpret_cast<LPCWSTR>(symbol), &owner) && owner == module) return symbol;
    }
    return 0;
}
#endif

void SlowPath(const char* caller, std::uint64_t callSiteTypeId, void* target, void* diagData) {
    const auto address = reinterpret_cast<std::uintptr_t>(target);
    const auto check = ModuleCfiCheck(address);
    const bool invalid = !check || (*check != 0 && (address >> PageShift) < (*check >> PageShift));
    if (invalid) {
        if (diagData != nullptr) {
            __ubsan_handle_cfi_check_fail_nid_postfix(static_cast<Ubsan::CfiCheckFailData*>(diagData), address, 0);
            return;
        }
        char message[128];
        std::snprintf(message, sizeof(message), "%s: CFI: invalid memory region for a check target: %p", caller, target);
        throw std::runtime_error(message);
    }
    if (*check == 0) return;
    reinterpret_cast<CfiCheck>(*check)(callSiteTypeId, target, diagData);
}

}

extern "C" {

void APS5_VABI __cfi_slowpath_nid_postfix(std::uint64_t callSiteTypeId, void* target) {
    SlowPath(__func__, callSiteTypeId, target, nullptr);
}

void APS5_VABI __cfi_slowpath_diag_nid_postfix(std::uint64_t callSiteTypeId, void* target, void* diagData) {
    SlowPath(__func__, callSiteTypeId, target, diagData);
}

}
