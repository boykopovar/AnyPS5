#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <source_location>
#include <string>
#include <vector>
#include "prx/libc/include/PageZeroAlias.hpp"
#ifdef _WIN32
#include <atomic>
#include <chrono>
#include <thread>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#ifdef __APPLE__
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#endif

static void Require(bool value, const std::source_location& location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "module info check failed at line %u\n", location.line());
        std::abort();
    }
}
template<typename TFunction>
static bool ThrowsInvalidArgument(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}
template<typename TFunction>
static bool Faults(const char* function, TFunction call) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        return std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0;
    }
    return false;
}
static ModuleInfoEx Query(const void* address, int expected) {
    ModuleInfoEx info{};
    info.st_size = sizeof(ModuleInfoEx);
    Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(address), 1, &info) == expected);
    return info;
}
#ifdef _WIN32
static int QueryWhileHostModulesUnload() {
    constexpr const wchar_t* HostModules[] = {L"mscms.dll", L"msimg32.dll", L"avrt.dll", L"cabinet.dll"};
    std::atomic<bool> stop = false;
    std::atomic<unsigned> unloads = 0;
    std::thread loader([&] {
        while (!stop) {
            for (const auto* name : HostModules) {
                const auto module = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
                if (module == nullptr) continue;
                FreeLibrary(module);
                if (GetModuleHandleW(name) == nullptr) ++unloads;
            }
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    unsigned queries = 0;
    const unsigned unloadsBefore = unloads;
    std::string failure;
    try {
        for (; std::chrono::steady_clock::now() < deadline || unloads < unloadsBefore + 100 || queries < 100; ++queries) {
            std::size_t available = 0, count = 0;
            Require(sceKernelAvailableFlexibleMemorySize(&available) == 0);
            std::vector<KernelModule> handles(256);
            Require(sceKernelGetModuleList(handles.data(), handles.size(), &count) == 0 && count != 0);
        }
    } catch (const std::exception& error) {
        failure = error.what();
    }
    stop = true;
    loader.join();
    std::printf("%u queries during %u unloads: %s\n", queries, unloads.load(), failure.empty() ? "passed" : failure.c_str());
    return failure.empty() ? 0 : 1;
}
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    if (argc == 2 && std::strcmp(argv[1], "--host-unloads") == 0) return QueryWhileHostModulesUnload();
#endif
    Require(argc == 2);
    void* module = dlopen_nid_postfix(argv[1], 2);
    Require(module != nullptr);
    const void* add = dlsym_nid_postfix(module, "GuestModuleAdd");
    Require(add != nullptr);
    const auto info = Query(add, 0);
    Require(info.st_size == 0);
    Require(info.id == static_cast<KernelModule>(reinterpret_cast<std::intptr_t>(module)));
    Require(std::string(info.name) == std::string(argv[1]).substr(std::string(argv[1]).find_last_of("/\\") + 1));
    Require(info.segment_count > 0 && info.segment_count <= 4 && info.ref_count == 1);
    bool executable = false;
    for (std::uint32_t i = 0; i < info.segment_count; ++i) {
        const auto& segment = info.segments[i];
        if (reinterpret_cast<std::uintptr_t>(add) >= segment.address && reinterpret_cast<std::uintptr_t>(add) - segment.address < segment.size)
            executable = (segment.prot & 5) == 5;
    }
    Require(executable);
#if defined(_WIN32) && defined(__SEH__)
    Require(info.eh_frame_addr == 0 && info.eh_frame_size == 0);
#elif defined(__APPLE__)
    unsigned long frameSize = 0;
    const auto* frames = getsectiondata(reinterpret_cast<const mach_header_64*>(info.segments[0].address), SEG_TEXT, "__eh_frame", &frameSize);
    Require(info.eh_frame_addr == reinterpret_cast<std::uintptr_t>(frames) && info.eh_frame_size == frameSize);
    Require(info.eh_frame_hdr_addr == 0 && info.eh_frame_hdr_size == 0);
#else
    Require(info.eh_frame_addr != 0 && info.eh_frame_size != 0);
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
    Require(info.eh_frame_hdr_addr != 0 && info.eh_frame_hdr_size != 0);
#endif
    Require(info.init_proc_addr == 0 || info.init_proc_addr >= info.segments[0].address);
    const auto self = Query(reinterpret_cast<const void*>(&Require), 0);
    Require(self.id != info.id && Query(reinterpret_cast<const void*>(&Query), 0).id == self.id);
    void* second = dlopen_nid_postfix(argv[1], 2);
    Require(second && Query(add, 0).id == info.id);
    Require(dlclose_nid_postfix(second) == 0);
    std::vector<KernelModule> handles(512, -1);
    std::size_t count = 0;
    Require(sceKernelGetModuleList(handles.data(), handles.size(), &count) == 0);
    Require(count >= 2 && count < handles.size() && handles[count] == -1);
    handles.resize(count);
    Require(handles.front() == self.id);
    const auto mainHandle = sceKernelGetExecutableModuleHandle();
    Require(mainHandle == self.id);
    ModuleInfo executableInfo{};
    executableInfo.st_size = sizeof(ModuleInfo);
    Require(sceKernelGetModuleInfo(mainHandle, &executableInfo) == 0 && std::string(executableInfo.name) == self.name);
    bool holdsOwnCode = false;
    for (std::uint32_t i = 0; i < executableInfo.segment_count; ++i) {
        const auto code = reinterpret_cast<std::uintptr_t>(&Query);
        holdsOwnCode = holdsOwnCode || (code >= executableInfo.segments[i].address && code - executableInfo.segments[i].address < executableInfo.segments[i].size);
    }
    Require(holdsOwnCode);
    const auto kernel = Query(reinterpret_cast<const void*>(&sceKernelGetModuleList), 0).id;
    Require(std::count(handles.begin(), handles.end(), kernel) == 1);
    Require(std::count(handles.begin(), handles.end(), info.id) == 0);
    auto sorted = handles;
    std::sort(sorted.begin(), sorted.end());
    Require(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end());
    std::vector<KernelModule> shorter(count, -1);
    std::size_t untouched = 99;
    Require(sceKernelGetModuleList(shorter.data(), count - 1, &untouched) == SCE_KERNEL_ERROR_ENOMEM);
    Require(untouched == 99 && shorter.back() == -1 && std::equal(handles.begin(), handles.end() - 1, shorter.begin()));
    Require(sceKernelGetModuleList(nullptr, 0, &untouched) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleList(reinterpret_cast<KernelModule*>(0x10), count, &untouched) == SCE_KERNEL_ERROR_EFAULT);
    std::vector<KernelModule> written(count, -1);
    Require(sceKernelGetModuleList(written.data(), written.size(), nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleList(written.data(), written.size(), reinterpret_cast<std::size_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(written == handles);
    const auto kernelEx = Query(reinterpret_cast<const void*>(&sceKernelGetModuleInfo), 0);
    ModuleInfo kernelInfo{};
    kernelInfo.st_size = sizeof(ModuleInfo);
    Require(sceKernelGetModuleInfo(kernel, &kernelInfo) == 0);
    Require(kernelInfo.st_size == sizeof(ModuleInfo) && std::string(kernelInfo.name) == kernelEx.name);
    Require(kernelInfo.segment_count == kernelEx.segment_count && kernelInfo.segment_count > 0);
    for (std::uint32_t i = 0; i < kernelInfo.segment_count; ++i)
        Require(kernelInfo.segments[i].address == kernelEx.segments[i].address && kernelInfo.segments[i].size == kernelEx.segments[i].size && kernelInfo.segments[i].prot == kernelEx.segments[i].prot);
    Require(std::all_of(std::begin(kernelInfo.fingerprint), std::end(kernelInfo.fingerprint), [](std::uint8_t byte) { return byte == 0; }));
    for (const auto handle : handles) {
        ModuleInfo listed{};
        listed.st_size = sizeof(ModuleInfo);
        Require(sceKernelGetModuleInfo(handle, &listed) == 0 && listed.name[0] != '\0');
        if (handle == self.id) Require(std::string(listed.name) == self.name);
    }
    ModuleInfo program{};
    program.st_size = sizeof(ModuleInfo);
    Require(sceKernelGetModuleInfo(self.id, &program) == 0 && program.segment_count > 0);
    void* textAddress = nullptr;
    std::size_t textSize = 0;
    Require(sceKernelGetLibkernelTextLocation_nid_postfix(&textAddress, &textSize) == 0);
    Require(reinterpret_cast<std::uintptr_t>(textAddress) == program.segments[0].address);
    Require(textSize == program.segments[0].size);
    Require(Faults("sceKernelGetLibkernelTextLocation_nid_postfix", [&] { sceKernelGetLibkernelTextLocation_nid_postfix(nullptr, &textSize); }));
    Require(Faults("sceKernelGetLibkernelTextLocation_nid_postfix", [&] { sceKernelGetLibkernelTextLocation_nid_postfix(&textAddress, nullptr); }));
    errno = 71;
    Require(ThrowsInvalidArgument([&] { sceKernelGetLibkernelTextLocation_nid_postfix(reinterpret_cast<void**>(0x10), &textSize); }));
    Require(errno == 71);
    Require(ThrowsInvalidArgument([&] { sceKernelGetLibkernelTextLocation_nid_postfix(&textAddress, reinterpret_cast<std::size_t*>(0x10)); }));
    Require(errno == 71);
    InternalSegmentInfo segment{};
    Require(sceKernelInternalMemoryGetModuleSegmentInfo_nid_postfix(&segment) == 0);
    Require(segment.address == program.segments[0].address && segment.size == program.segments[0].size);
    Require(Faults("sceKernelInternalMemoryGetModuleSegmentInfo_nid_postfix", [] { sceKernelInternalMemoryGetModuleSegmentInfo_nid_postfix(nullptr); }));
    errno = 71;
    Require(ThrowsInvalidArgument([] { sceKernelInternalMemoryGetModuleSegmentInfo_nid_postfix(reinterpret_cast<InternalSegmentInfo*>(0x10)); }));
    Require(errno == 71);
    for (const std::uint64_t size : {0x158, 0x1a8, 0x1b0, 0x200, 0}) {
        ModuleInfo sized{};
        sized.st_size = size;
        sized.name[0] = 'x';
        Require(sceKernelGetModuleInfo(kernel, &sized) == SCE_KERNEL_ERROR_EINVAL && sized.st_size == size && sized.name[0] == 'x');
    }
    Require(sceKernelGetModuleInfo(kernel, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleInfo(kernel, reinterpret_cast<ModuleInfo*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    ModuleInfo unknown{};
    unknown.st_size = sizeof(ModuleInfo);
    Require(sceKernelGetModuleInfo(info.id, &unknown) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelGetModuleInfo(-1, &unknown) == SCE_KERNEL_ERROR_ESRCH && unknown.name[0] == '\0');
    std::vector<KernelModule> titleHandles(handles.size() + 1, -1);
    std::size_t titleCount = 0;
    Require(sceKernelGetModuleList2(titleHandles.data(), titleHandles.size(), &titleCount) == 0);
    Require(titleCount >= 1 && titleCount < count && titleHandles[titleCount] == -1);
    titleHandles.resize(titleCount);
    Require(titleHandles.front() == self.id);
    for (const auto handle : titleHandles) {
        Require(std::count(handles.begin(), handles.end(), handle) == 1);
        ModuleInfo title{}, listed{};
        title.st_size = listed.st_size = sizeof(ModuleInfo);
        Require(sceKernelGetModuleInfo2(handle, &title) == 0 && sceKernelGetModuleInfo(handle, &listed) == 0);
        Require(std::string(title.name) == listed.name && title.segment_count == listed.segment_count);
    }
    std::size_t titleUntouched = 99;
    Require(sceKernelGetModuleList2(titleHandles.data(), titleCount - 1, &titleUntouched) == SCE_KERNEL_ERROR_ENOMEM && titleUntouched == 99);
    Require(sceKernelGetModuleList2(nullptr, 0, &titleUntouched) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleList2(reinterpret_cast<KernelModule*>(0x10), titleHandles.size(), &titleUntouched) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleList2(titleHandles.data(), titleHandles.size(), nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleList2(titleHandles.data(), titleHandles.size(), reinterpret_cast<std::size_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelGetModuleInfo2(kernel, reinterpret_cast<ModuleInfo*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    for (const auto handle : handles) {
        if (std::count(titleHandles.begin(), titleHandles.end(), handle) != 0) continue;
        ModuleInfo system{};
        system.st_size = sizeof(ModuleInfo);
        system.name[0] = 'x';
        Require(sceKernelGetModuleInfo2(handle, &system) == SCE_KERNEL_ERROR_EPERM && system.name[0] == 'x');
        Require(sceKernelGetModuleInfo2(handle, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        system.st_size = 0x158;
        Require(sceKernelGetModuleInfo2(handle, &system) == SCE_KERNEL_ERROR_EINVAL);
    }
    ModuleInfo absent{};
    absent.st_size = sizeof(ModuleInfo);
    Require(sceKernelGetModuleInfo2(-1, &absent) == SCE_KERNEL_ERROR_ESRCH && absent.name[0] == 0);
    int local = 0;
    Query(&local, SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(add), 2, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    ModuleInfoEx invalid{};
    invalid.st_size = sizeof(ModuleInfoEx);
    for (const int flags : {-1, 0, 3, 4, 8}) {
        std::memset(&invalid, 0xbb, sizeof(invalid));
        Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(add), flags, &invalid) == SCE_KERNEL_ERROR_EINVAL);
        Require(std::all_of(reinterpret_cast<const unsigned char*>(&invalid), reinterpret_cast<const unsigned char*>(&invalid + 1), [](unsigned char value) { return value == 0; }));
    }
    for (const int flags : {-1, 0, 3, 4, 8})
        Require(Faults("sceKernelGetModuleInfoFromAddr", [&] { sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(add), flags, nullptr); }));
    std::vector<KernelModule> everyModule(64);
    std::vector<KernelModule> titleOnlyModules(64);
    std::size_t everyCount = 0;
    std::size_t titleOnlyCount = 0;
    Require(sceKernelGetModuleList(everyModule.data(), everyModule.size(), &everyCount) == 0);
    Require(sceKernelGetModuleList2(titleOnlyModules.data(), titleOnlyModules.size(), &titleOnlyCount) == 0);
    const auto systemModule = std::find_if(everyModule.begin(), everyModule.begin() + static_cast<std::ptrdiff_t>(everyCount),
        [&](KernelModule handle) { return std::find(titleOnlyModules.begin(), titleOnlyModules.begin() + static_cast<std::ptrdiff_t>(titleOnlyCount), handle) == titleOnlyModules.begin() + static_cast<std::ptrdiff_t>(titleOnlyCount); });
    Require(systemModule != everyModule.begin() + static_cast<std::ptrdiff_t>(everyCount));
    ModuleInfo systemInfo{};
    systemInfo.st_size = sizeof(ModuleInfo);
    Require(sceKernelGetModuleInfo(*systemModule, &systemInfo) == 0 && systemInfo.segment_count > 0);
    const auto systemAddress = static_cast<std::uintptr_t>(systemInfo.segments[0].address);
    ModuleInfoEx anyModule{};
    Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(&Query), 2, &anyModule) == 0 && anyModule.segment_count > 0 && anyModule.st_size == 0);
    Require(sceKernelGetModuleInfoFromAddr(systemAddress, 1, &anyModule) == 0 && anyModule.id == *systemModule);
    std::memset(&anyModule, 0xbb, sizeof(anyModule));
    Require(sceKernelGetModuleInfoFromAddr(systemAddress, 2, &anyModule) == SCE_KERNEL_ERROR_ESRCH && anyModule.segment_count == 0 && anyModule.name[0] == 0);
    Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(add), 1, &anyModule) == 0 && anyModule.id == info.id);
    ModuleInfoEx unset{};
    unset.st_size = 0xf0000;
    Require(sceKernelGetModuleInfoFromAddr(reinterpret_cast<std::uintptr_t>(add), 1, &unset) == 0 && unset.st_size == 0);
    const auto again = Query(add, 0);
    Require(again.eh_frame_hdr_addr == info.eh_frame_hdr_addr && again.eh_frame_hdr_size == info.eh_frame_hdr_size);
    Require(again.eh_frame_addr == info.eh_frame_addr && again.eh_frame_size == info.eh_frame_size);
    Require(dlclose_nid_postfix(module) == 0);
    void* reloaded = dlopen_nid_postfix(argv[1], 2);
    Require(reloaded != nullptr);
    const void* reloadedAdd = dlsym_nid_postfix(reloaded, "GuestModuleAdd");
    Require(reloadedAdd != nullptr);
    const auto fresh = Query(reloadedAdd, 0);
    Require(fresh.eh_frame_size == info.eh_frame_size && fresh.eh_frame_hdr_size == info.eh_frame_hdr_size);
    if (info.eh_frame_addr)
        Require(fresh.eh_frame_addr - fresh.segments[0].address == info.eh_frame_addr - info.segments[0].address);
    else Require(fresh.eh_frame_addr == 0);
    Require(dlclose_nid_postfix(reloaded) == 0);
    Require(sceKernelGetExecutableModuleHandle() == self.id);
#if !defined(_WIN32) && !defined(__APPLE__)
    {
        ElfW(Phdr) phdrs[4]{};
        phdrs[0].p_type = PT_LOAD; phdrs[0].p_offset = 0x1000; phdrs[0].p_vaddr = 0; phdrs[0].p_memsz = 0x1000;
        phdrs[1].p_type = PT_LOAD; phdrs[1].p_offset = 0x1000; phdrs[1].p_vaddr = 0x400000;
        phdrs[2].p_type = PT_LOAD; phdrs[2].p_offset = 0x3000; phdrs[2].p_vaddr = 0x401000;
        phdrs[3].p_type = PT_LOAD; phdrs[3].p_offset = 0x5000; phdrs[3].p_vaddr = 0;
        const dl_phdr_info aliasedImage{0, "", phdrs, 4};
        Require(IsPageZeroAlias(aliasedImage, phdrs[0]));
        Require(!IsPageZeroAlias(aliasedImage, phdrs[1]));
        Require(!IsPageZeroAlias(aliasedImage, phdrs[2]));
        Require(!IsPageZeroAlias(aliasedImage, phdrs[3]));
        const dl_phdr_info plainImage{0, "", &phdrs[1], 2};
        Require(!IsPageZeroAlias(plainImage, phdrs[1]) && !IsPageZeroAlias(plainImage, phdrs[2]));
    }
#endif
}
