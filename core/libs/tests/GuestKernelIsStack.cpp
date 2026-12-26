#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

static constexpr int SCE_OK = 0;
#ifdef ANYPS5_ENABLE_ASAN
static constexpr std::uintptr_t APPLICATION_AREA_END = 0x000010FC00000000ull;
#else
static constexpr std::uintptr_t APPLICATION_AREA_END = 0x000000FC00000000ull;
#endif
static int global = 0;

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "GuestKernelIsStack failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

template <typename Call>
static bool Faults(Call call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

struct WorkerContext {
    std::atomic<bool> queried{false};
    std::atomic<bool> release{false};
    void* local = nullptr;
    void* start = nullptr;
    void* end = nullptr;
    int result = -1;
    VirtualQueryInfo region{};
    int regionResult = -1;
};

static void* APS5_VABI Worker(void* arg) {
    auto& context = *static_cast<WorkerContext*>(arg);
    int local = 0;
    context.local = &local;
    context.result = sceKernelIsStack(&local, &context.start, &context.end);
    context.regionResult = sceKernelVirtualQuery(&local, 0, &context.region, sizeof(context.region));
    context.queried.store(true);
    while (!context.release.load()) {}
    return nullptr;
}

int main() {
    int local = 0;
    void* start = nullptr;
    void* end = nullptr;
    Require(sceKernelIsStack(&local, &start, &end) == SCE_OK);
    Require(start <= static_cast<void*>(&local) && static_cast<void*>(&local) < end);
    Require(sceKernelIsStack(&local, nullptr, nullptr) == SCE_OK);

    start = &local;
    end = &local;
    Require(sceKernelIsStack(&global, &start, &end) == SCE_OK);
    Require(start == nullptr && end == nullptr);

    auto* const badPointerStore = reinterpret_cast<void**>(0x10);
    Require(Faults([&] { sceKernelIsStack(&local, badPointerStore, &end); }));
    start = nullptr;
    Require(Faults([&] { sceKernelIsStack(&local, &start, badPointerStore); }));
    Require(start != nullptr);
    Require(sceKernelQueryMemoryProtection(&local, badPointerStore, &end, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelQueryMemoryProtection(&local, &start, badPointerStore, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    auto* const badProtectionStore = reinterpret_cast<int*>(0x10);
    Require(sceKernelQueryMemoryProtection(&local, &start, &end, badProtectionStore) == SCE_KERNEL_ERROR_EFAULT);

    WorkerContext context;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Worker, &context, nullptr) == SCE_OK);
    while (!context.queried.load()) {}
    Require(context.result == SCE_OK);
    Require(context.start <= context.local && context.local < context.end);
    Require(context.regionResult == SCE_OK);
    Require(context.region.is_stack == 1 && context.region.is_flexible == 1 && context.region.is_committed == 1 && context.region.is_direct == 0);
    Require(context.region.start <= reinterpret_cast<std::uintptr_t>(context.local) && reinterpret_cast<std::uintptr_t>(context.local) < context.region.end);
#if defined(__linux__) || defined(__APPLE__)
    Require(reinterpret_cast<std::uintptr_t>(context.local) < APPLICATION_AREA_END);
#endif
    Require(sceKernelIsStack(&local, &start, &end) == SCE_OK);
    Require(context.end <= start || context.start >= end);
    void* workerStart = nullptr;
    void* workerEnd = nullptr;
    Require(sceKernelIsStack(context.local, &workerStart, &workerEnd) == SCE_OK);
    Require(workerStart == context.start && workerEnd == context.end);
    VirtualQueryInfo region{};
    Require(sceKernelVirtualQuery(context.local, 0, &region, sizeof(region)) == SCE_OK && region.is_stack == 1);
    context.release.store(true);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);

    constexpr std::size_t page = 0x4000;
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, page, 3, 0) == SCE_OK);
    Require(sceKernelVirtualQuery(mapped, 0, &region, sizeof(region)) == SCE_OK && region.is_stack == 0);
    Require(sceKernelIsStack(mapped, &start, &end) == SCE_OK);
    Require(start == nullptr && end == nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == SCE_OK);
    Require(sceKernelIsStack(mapped, &start, &end) == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelIsStack(reinterpret_cast<void*>(~std::uintptr_t{0}), &start, &end) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelIsStack(nullptr, &start, &end) == SCE_KERNEL_ERROR_EACCES);
}
