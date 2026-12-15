#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

using Bytes = std::array<unsigned char, 40>;

struct WrapCase {
    int kekBits;
    std::array<unsigned char, 32> kek;
    std::array<unsigned char, 32> data;
    std::uint32_t dataLength;
    Bytes wrapped;
    std::uint32_t wrappedLength;
};

const WrapCase Cases[] = {
    {128,
     {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f},
     {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff},
     16,
     {0x1f, 0xa6, 0x8b, 0x0a, 0x81, 0x12, 0xb4, 0x47, 0xae, 0xf3, 0x4b, 0xd8, 0xfb, 0x5a, 0x7b, 0x82,
      0x9d, 0x3e, 0x86, 0x23, 0x71, 0xd2, 0xcf, 0xe5},
     24},
    {192,
     {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
      0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17},
     {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff},
     16,
     {0x96, 0x77, 0x8b, 0x25, 0xae, 0x6c, 0xa4, 0x35, 0xf9, 0x2b, 0x5b, 0x97, 0xc0, 0x50, 0xae, 0xd2,
      0x46, 0x8a, 0xb8, 0xa1, 0x7a, 0xd8, 0x4e, 0x5d},
     24},
    {256,
     {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
      0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f},
     {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff},
     16,
     {0x64, 0xe8, 0xc3, 0xf9, 0xce, 0x0f, 0x5b, 0xa2, 0x63, 0xe9, 0x77, 0x79, 0x05, 0x81, 0x8a, 0x2a,
      0x93, 0xc8, 0x19, 0x1e, 0x7d, 0x6e, 0x8a, 0xe7},
     24},
    {256,
     {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
      0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f},
     {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
      0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f},
     32,
     {0x28, 0xc9, 0xf4, 0x04, 0xc4, 0xb8, 0x10, 0xf4, 0xcb, 0xcc, 0xb3, 0x5c, 0xfb, 0x87, 0xf8, 0x26,
      0x3f, 0x57, 0x86, 0xe2, 0xd8, 0x0e, 0xd3, 0x26, 0xcb, 0xc7, 0xf0, 0xe7, 0x1a, 0x99, 0xf4, 0x3b,
      0xfb, 0x98, 0x8b, 0x9b, 0x7a, 0x02, 0xdd, 0x21},
     40},
};

void CheckCase(const WrapCase& test) {
    AesKey wrapKey{};
    Require(AES_set_encrypt_key_nid_postfix(test.kek.data(), test.kekBits, &wrapKey) == 0, "the wrap key is set");
    Bytes wrapped{};
    const int wrappedLength = AES_wrap_key_nid_postfix(&wrapKey, nullptr, wrapped.data(), test.data.data(), test.dataLength);
    Require(wrappedLength == static_cast<int>(test.wrappedLength), "the wrapped length is the input plus eight");
    Require(std::memcmp(wrapped.data(), test.wrapped.data(), test.wrappedLength) == 0, "the wrapped output matches RFC 3394");

    const std::array<unsigned char, 8> defaultIv = {0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6};
    Bytes explicitIv{};
    Require(AES_wrap_key_nid_postfix(&wrapKey, defaultIv.data(), explicitIv.data(), test.data.data(), test.dataLength) == wrappedLength,
            "the wrapped length with an explicit IV is the input plus eight");
    Require(std::memcmp(explicitIv.data(), wrapped.data(), static_cast<std::size_t>(wrappedLength)) == 0,
            "the explicit default IV matches the implicit one");

    AesKey unwrapKey{};
    Require(AES_set_decrypt_key_nid_postfix(test.kek.data(), test.kekBits, &unwrapKey) == 0, "the unwrap key is set");
    Bytes data{};
    Require(AES_unwrap_key_nid_postfix(&unwrapKey, nullptr, data.data(), test.wrapped.data(), test.wrappedLength)
                == static_cast<int>(test.dataLength),
            "the unwrapped length is the input minus eight");
    Require(std::memcmp(data.data(), test.data.data(), test.dataLength) == 0, "the unwrapped output matches the data");

    Bytes corrupted{};
    std::memcpy(corrupted.data(), test.wrapped.data(), test.wrappedLength);
    corrupted[8] ^= 0x01;
    std::memset(data.data(), 0x5a, data.size());
    Require(AES_unwrap_key_nid_postfix(&unwrapKey, nullptr, data.data(), corrupted.data(), test.wrappedLength) == 0,
            "a corrupted wrapped block fails the integrity check");
    bool cleared = true;
    for (std::uint32_t index = 0; index < test.dataLength; ++index) cleared = cleared && data[index] == 0;
    Require(cleared, "a failed unwrap clears the output");
}

void Run() {
    const long baseline = allocations;
    for (const auto& test : Cases) CheckCase(test);

    AesKey wrapKey{};
    const std::array<unsigned char, 16> kek = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                               0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    Require(AES_set_encrypt_key_nid_postfix(kek.data(), 128, &wrapKey) == 0, "the length check key is set");
    std::array<unsigned char, 24> buffer{};
    const std::array<unsigned char, 24> data{};
    Require(AES_wrap_key_nid_postfix(&wrapKey, nullptr, buffer.data(), data.data(), 8) == -1, "eight bytes are too short");
    Require(AES_wrap_key_nid_postfix(&wrapKey, nullptr, buffer.data(), data.data(), 12) == -1, "twelve bytes are not a block multiple");
    Require(AES_wrap_key_nid_postfix(&wrapKey, nullptr, buffer.data(), data.data(), 20) == -1, "twenty bytes are not a block multiple");
    Require(AES_unwrap_key_nid_postfix(nullptr, nullptr, buffer.data(), data.data(), 16) == -1, "too short to unwrap");
    Require(AES_unwrap_key_nid_postfix(nullptr, nullptr, buffer.data(), data.data(), 20) == -1, "not a block multiple to unwrap");

    Require(allocations == baseline, "the wrap fixtures are released");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "AES key wrap tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 AES key wrap tests passed");
    return 0;
}
