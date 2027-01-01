#include "prx/libc/include/GuestWriteWatch.hpp"
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>
#include <linux/fs.h>
#include <linux/userfaultfd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#if !defined(__linux__)
#error The lost protection tests cover the Linux write watch
#endif

using namespace GuestWriteWatch;

#if defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)

namespace {

constexpr int Skipped = 77;
constexpr std::size_t PageBytes = 4096;
constexpr std::size_t Pages = 1200;

int watchDescriptor = -1;
std::set<std::uintptr_t> losing;
std::function<void()> afterScan;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int Forward(int descriptor, unsigned long request, void* argument) noexcept {
    return static_cast<int>(syscall(SYS_ioctl, descriptor, request, argument));
}

void Lose(const pm_scan_arg& scan, int count) {
    for (const auto& region : std::span(reinterpret_cast<const page_region*>(scan.vec), static_cast<std::size_t>(count))) {
        for (auto page = region.start; page < region.end; page += PageBytes) {
            if (losing.erase(page) == 0) continue;
            uffdio_writeprotect protection{};
            protection.range.start = page;
            protection.range.len = PageBytes;
            Require(Forward(watchDescriptor, UFFDIO_WRITEPROTECT, &protection) == 0, "cannot take the protection of a page");
        }
    }
}

struct Region {
    Region() {
        void* mapped = mmap(nullptr, Pages * PageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "cannot map the region");
        base = static_cast<std::uint8_t*>(mapped);
        std::memset(base, 0x11, Pages * PageBytes);
        GuestWriteWatchRegister_nid_postfix(base, Pages * PageBytes);
        Collect();
        Require(Collect().empty(), "an untouched region has written pages");
    }

    ~Region() {
        GuestWriteWatchUnregister_nid_postfix(base, Pages * PageBytes);
        munmap(base, Pages * PageBytes);
    }

    std::uintptr_t Address(std::size_t page) const {
        return reinterpret_cast<std::uintptr_t>(base) + page * PageBytes;
    }

    void Store(std::size_t page) const {
        static_cast<volatile std::uint8_t*>(base)[page * PageBytes] = 0x22;
    }

    std::set<std::size_t> Collect(decltype(&GuestWriteWatchCollectReporting_nid_postfix) collect = &GuestWriteWatchCollectReporting_nid_postfix) const {
        struct Collected {
            std::uintptr_t base;
            std::set<std::size_t> pages;
        } collected{Address(0), {}};
        Require(collect(Address(0), Pages * PageBytes, +[](void* context, std::uintptr_t begin, std::uintptr_t end) {
            auto& into = *static_cast<Collected*>(context);
            for (auto page = begin; page < end; page += PageBytes) into.pages.insert((page - into.base) / PageBytes);
        }, nullptr, &collected), "the region was not collected");
        return collected.pages;
    }

    std::uint8_t* base = nullptr;
};

void CheckLostProtection(std::size_t step) {
    const Region region;
    std::set<std::size_t> stored;
    for (std::size_t page = 0; page < Pages; page += step) {
        region.Store(page);
        stored.insert(page);
        losing.insert(region.Address(page));
    }
    Require(region.Collect() == stored, "the stored pages are not the written ones");
    Require(losing.empty(), "a stored page kept its protection");
    Require(region.Collect().empty(), "a page that only lost its protection counts as written");
    region.Store(step);
    Require(region.Collect() == std::set{step}, "a store after a collect was missed");
}

void CheckStoresBesideCollect() {
    const Region region;
    for (const std::size_t page : {10, 20}) {
        region.Store(page);
        losing.insert(region.Address(page));
    }
    afterScan = [&] {
        region.Store(10);
        region.Store(15);
        region.Store(30);
    };
    Require(region.Collect() == std::set<std::size_t>({10, 20}), "the stored pages are not the written ones");
    Require(region.Collect() == std::set<std::size_t>({15, 30}), "a store to another page during a collect was missed");
    Require(region.Collect().empty(), "an untouched page counts as written");
}

void CheckStoreAfterOwnStore() {
    const Region region;
    region.Store(10);
    afterScan = [&] { region.Store(10); };
    Require(region.Collect(&GuestWriteWatchCollectOwnStore_nid_postfix) == std::set<std::size_t>({10}), "an own store was not collected");
    Require(region.Collect() == std::set<std::size_t>({10}), "a store right after an own store was missed");
    Require(region.Collect().empty(), "an untouched page counts as written");
}

}

extern "C" int ioctl(int descriptor, unsigned long request, ...) noexcept {
    va_list arguments;
    va_start(arguments, request);
    void* argument = va_arg(arguments, void*);
    va_end(arguments);
    const int result = Forward(descriptor, request, argument);
    if (request == UFFDIO_REGISTER) watchDescriptor = descriptor;
    if (request != PAGEMAP_SCAN || result <= 0) return result;
    const auto& scan = *static_cast<const pm_scan_arg*>(argument);
    if ((scan.flags & PM_SCAN_WP_MATCHING) == 0) return result;
    Lose(scan, result);
    if (const auto store = std::exchange(afterScan, nullptr)) store();
    return result;
}

int main() {
    try {
        if (!GuestWriteWatchAvailable_nid_postfix()) {
            std::puts("the userfaultfd write watch is not available");
            return Skipped;
        }
        CheckLostProtection(1);
        CheckLostProtection(2);
        CheckStoresBesideCollect();
        CheckStoreAfterOwnStore();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}

#else

int main() {
    std::puts(GuestWriteWatchUnavailableReason_nid_postfix());
    return 77;
}

#endif
