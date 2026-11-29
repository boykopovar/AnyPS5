#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

struct Memory {
    std::size_t allocations = 0;
    std::size_t frees = 0;
    std::size_t live = 0;
    std::size_t largest = 0;
};

void* APS5_VABI Allocate(const void* context, std::size_t size) {
    auto& memory = *static_cast<Memory*>(const_cast<void*>(context));
    if (size > memory.largest) memory.largest = size;
    void* result = std::malloc(size);
    if (result) {
        ++memory.allocations;
        ++memory.live;
    }
    return result;
}

void* APS5_VABI Reallocate(const void* context, void* pointer, std::size_t size) {
    if (!pointer) return Allocate(context, size);
    auto& memory = *static_cast<Memory*>(const_cast<void*>(context));
    if (size > memory.largest) memory.largest = size;
    return std::realloc(pointer, size);
}

void APS5_VABI Release(const void* context, void* pointer) {
    auto& memory = *static_cast<Memory*>(const_cast<void*>(context));
    if (pointer) {
        ++memory.frees;
        --memory.live;
    }
    std::free(pointer);
}

void Allocator() {
    Memory memory;
    std::int32_t status = 15;
    u_setMemoryFunctions_nid_postfix(&memory, Allocate, Reallocate, Release, &status);
    Expect(status == 15, "allocator input failure");
    status = 0;
    u_setMemoryFunctions_nid_postfix(&memory, nullptr, Reallocate, Release, &status);
    Expect(status == 1, "allocator argument error");
    status = 0;
    u_setMemoryFunctions_nid_postfix(&memory, Allocate, Reallocate, Release, &status);
    Expect(status == 0, "install guest allocator");
    auto* warm = ubrk_open(1, "en", u"warm cache", -1, &status);
    Expect(warm && status <= 0, "warm iterator");
    while (ubrk_next(warm) != -1) {}
    ubrk_close(warm);
    const auto cached = memory.live;
    const auto allocated = memory.allocations;
    status = 0;
    char16_t text[] = u"abc";
    auto* iterator = ubrk_open(0, "en", text, 3, &status);
    Expect(iterator && status <= 0, "iterator with guest allocator");
    Expect(memory.allocations > allocated, "native ICU uses guest allocator");
    ubrk_close(iterator);
    const auto settled = memory.live;
    status = 0;
    iterator = ubrk_open(0, "en", text, 3, &status);
    Expect(iterator && status <= 0, "second iterator with guest allocator");
    const auto beforeClose = memory.frees;
    ubrk_close(iterator);
    Expect(memory.frees > beforeClose && memory.live == settled, "close frees all per-handle allocations");
    const std::u16string large(100000, u'a');
    memory.largest = 0;
    status = 0;
    iterator = ubrk_open(0, "en", large.data(), static_cast<std::int32_t>(large.size()), &status);
    Expect(iterator && status <= 0, "borrow large caller buffer");
    Expect(memory.largest < large.size() * sizeof(char16_t), "open does not allocate a copy of caller text");
    u_cleanup_nid_postfix();
    Expect(memory.live == 0 && memory.allocations == memory.frees, "cleanup frees live iterators and ICU caches before allocator reset");
    bool rejected = false;
    try {
        ubrk_current(iterator);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Expect(rejected, "cleanup invalidates registered iterator handles");
    status = 0;
    iterator = ubrk_open(0, "en", text, 3, &status);
    Expect(iterator && status <= 0, "embedded data survives cleanup");
    ubrk_close(iterator);
    u_cleanup_nid_postfix();
    const auto firstAllocations = memory.allocations;
    const auto firstFrees = memory.frees;
    status = 0;
    iterator = ubrk_open(1, "en", u"no allocator", -1, &status);
    Expect(iterator && status <= 0, "iterator after cleanup without an allocator");
    while (ubrk_next(iterator) != -1) {}
    ubrk_close(iterator);
    u_cleanup_nid_postfix();
    Expect(memory.allocations == firstAllocations && memory.frees == firstFrees, "cleanup unregisters the guest allocator");
    Memory next;
    status = 0;
    u_setMemoryFunctions_nid_postfix(&next, Allocate, Reallocate, Release, &status);
    Expect(status == 0, "reinstall a guest allocator after cleanup");
    status = 0;
    iterator = ubrk_open(1, "en", u"second allocator", -1, &status);
    Expect(iterator && status <= 0, "iterator with second allocator");
    while (ubrk_next(iterator) != -1) {}
    ubrk_close(iterator);
    Expect(next.allocations > 0, "native ICU uses the second allocator");
    Expect(memory.allocations == firstAllocations && memory.frees == firstFrees, "first allocator unused after reconfiguration");
    u_cleanup_nid_postfix();
    Expect(next.live == 0 && next.allocations == next.frees, "cleanup frees every allocation of the second allocator");
    std::printf("guest allocator: %zu allocations, %zu frees, %zu cached after warmup\n", memory.allocations, memory.frees, cached);
}

void Registration() {
    std::int32_t status = 15;
    udata_setCommonData_nid_postfix(nullptr, &status);
    Expect(status == 15, "common data preserves failure");
    udata_setCommonData_nid_postfix(nullptr, nullptr);
    status = 0;
    udata_setCommonData_nid_postfix(nullptr, &status);
    Expect(status == 1, "null common data");
    alignas(16) unsigned char invalid[64] = {};
    status = 0;
    udata_setCommonData_nid_postfix(invalid, &status);
    Expect(status == 3, "invalid common data header");
    std::ifstream input(ANYPS5_ICU_PACKAGED_DATA, std::ios::binary);
    Expect(input.good(), "packaged data file");
    const std::vector<char> bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    std::vector<std::max_align_t> aligned((bytes.size() + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    std::memcpy(aligned.data(), bytes.data(), bytes.size());
    status = 0;
    udata_setCommonData_nid_postfix(aligned.data(), &status);
    Expect(status == 0, "register valid source-built common data");
    status = 15;
    udata_setFileAccess_nid_postfix(3, &status);
    Expect(status == 15, "file access ignores failed status");
    udata_setFileAccess_nid_postfix(3, nullptr);
    status = 0;
    auto* iterator = ubrk_open(0, "en", u"a\u0301", 2, &status);
    Expect(iterator && status <= 0 && ubrk_next(iterator) == 2, "registered data supports break iteration with no file access");
    ubrk_close(iterator);
    udata_setFileAccess_nid_postfix(0, nullptr);
    u_cleanup_nid_postfix();
}

}

int main(int argc, char**) {
    if (argc == 2) Registration();
    else Allocator();
}
