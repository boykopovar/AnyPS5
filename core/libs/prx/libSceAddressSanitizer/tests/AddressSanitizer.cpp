#include "prx/libSceAddressSanitizer/libSceAddressSanitizer.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

int gCallbackCalls = 0;

void APS5_VABI OnAsanReport(const char* report) {
    if (report && std::strlen(report) > 0) {
        ++gCallbackCalls;
    }
}

}

int main() {
    __asan_init();
    __asan_init_v5();
    __asan_version_mismatch_check_v8();

    void* mem = __asan_malloc(64);
    Require(mem != nullptr);
    Require(__sanitizer_get_ownership(mem) == 1);
    Require(__sanitizer_get_allocated_size(mem) == 64);
    Require(__sanitizer_get_allocated_begin(static_cast<char*>(mem) + 16) == mem);
    Require(__asan_malloc_usable_size(mem) >= 64);
    Require(__sanitizer_get_current_allocated_bytes() >= 64);

    __asan_memset(mem, 0x2a, 64);
    auto* bytes = static_cast<std::uint8_t*>(mem);
    Require(bytes[0] == 0x2a && bytes[63] == 0x2a);

    void* zeroed = __asan_calloc(4, 16);
    Require(zeroed != nullptr);
    auto* zbytes = static_cast<std::uint8_t*>(zeroed);
    Require(zbytes[0] == 0 && zbytes[63] == 0);
    __asan_memcpy(zeroed, mem, 32);
    Require(zbytes[0] == 0x2a && zbytes[31] == 0x2a && zbytes[32] == 0);
    __asan_memmove(zbytes + 8, zbytes, 16);
    Require(zbytes[8] == 0x2a && zbytes[23] == 0x2a);

    void* aligned = nullptr;
    Require(__asan_posix_memalign(&aligned, 3, 128) == 22);
    Require(aligned == nullptr);
    Require(__asan_posix_memalign(&aligned, 64, 128) == 0);
    Require(aligned != nullptr);
    Require(__asan_update_allocation_context(aligned) == 1);
    Require(__asan_update_allocation_context(nullptr) == 0);
    Require((reinterpret_cast<std::uintptr_t>(aligned) % 64) == 0);
    aligned = __asan_realloc(aligned, 256);
    Require(aligned != nullptr);
    __asan_free(aligned);
    Require(__sanitizer_get_ownership(aligned) == 0);
    __asan_free(zeroed);

    std::uint8_t unalignedBuf[16]{};
    __sanitizer_unaligned_store16(unalignedBuf + 1, 0x1234u);
    Require(__sanitizer_unaligned_load16(unalignedBuf + 1) == 0x1234u);
    __sanitizer_unaligned_store32(unalignedBuf + 3, 0x12345678u);
    Require(__sanitizer_unaligned_load32(unalignedBuf + 3) == 0x12345678u);
    __sanitizer_unaligned_store64(unalignedBuf + 5, 0x0102030405060708ull);
    Require(__sanitizer_unaligned_load64(unalignedBuf + 5) == 0x0102030405060708ull);

    __asan_poison_memory_region(bytes + 16, 16);
    Require(__asan_address_is_poisoned(bytes + 15) == 0);
    Require(__asan_address_is_poisoned(bytes + 16) == 1);
    Require(__asan_address_is_poisoned(bytes + 31) == 1);
    Require(__asan_address_is_poisoned(bytes + 32) == 0);
    Require(__asan_region_is_poisoned(bytes, 64) == bytes + 16);
    __asan_unpoison_memory_region(bytes + 16, 16);
    Require(__asan_region_is_poisoned(bytes, 64) == nullptr);

    std::size_t cookie = 7;
    __asan_poison_cxx_array_cookie(&cookie);
    Require(__asan_address_is_poisoned(&cookie) == 1);
    Require(__asan_load_cxx_array_cookie(&cookie) == 7);
    __asan_unpoison_memory_region(&cookie, sizeof(cookie));

    std::uint8_t container[32]{};
    __sanitizer_annotate_contiguous_container(container, container + 32, container + 32, container + 12);
    Require(__sanitizer_verify_contiguous_container(container, container + 12, container + 32) == 1);
    Require(__asan_address_is_poisoned(container + 11) == 0);
    Require(__asan_address_is_poisoned(container + 12) == 1);
    __asan_unpoison_memory_region(container, 32);

    const std::uintptr_t fake = __asan_stack_malloc_1(96);
    Require(fake != 0);
    void* fbeg = nullptr;
    void* fend = nullptr;
    Require(__asan_addr_is_in_fake_stack(__asan_get_current_fake_stack(), reinterpret_cast<void*>(fake + 16), &fbeg, &fend) == reinterpret_cast<void*>(fake));
    Require(fbeg == reinterpret_cast<void*>(fake));
    Require(fend != nullptr);
    __asan_stack_free_1(fake, 96);

    __asan_set_error_report_callback(OnAsanReport);
    __asan_poison_memory_region(bytes + 40, 4);
    __asan_load4_noabort(reinterpret_cast<std::uintptr_t>(bytes + 40));
    Require(__asan_report_present() == 1);
    Require(gCallbackCalls >= 1);
    Require(__asan_get_report_access_type() == 0);
    Require(__asan_get_report_access_size() == 4);
    Require(__asan_get_report_address() == bytes + 40);
    Require(__asan_current_error_report_size() > 0);
    __asan_unpoison_memory_region(bytes + 40, 4);
    __asan_free(mem);

    __ubsan_handle_add_overflow(nullptr, 0x1000, 1);
    const char* uType = nullptr;
    const char* uMsg = nullptr;
    char* uAddr = nullptr;
    __ubsan_get_current_report_data(&uType, &uMsg, nullptr, nullptr, nullptr, &uAddr);
    Require(uType != nullptr && std::strcmp(uType, "signed-integer-overflow") == 0);
    Require(uMsg != nullptr && std::strcmp(uMsg, "+") == 0);
    Require(uAddr == reinterpret_cast<char*>(0x1000));
    Require(__ubsan_current_error_report_size() > 0);

    return 0;
}
