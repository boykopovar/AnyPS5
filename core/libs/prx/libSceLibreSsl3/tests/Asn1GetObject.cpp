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

struct Outcome {
    int result;
    int tag;
    int tagClass;
    std::int64_t length;
    std::ptrdiff_t consumed;
};

Outcome Read(const std::array<unsigned char, 160>& bytes, std::size_t size, std::int64_t maximum) {
    const unsigned char* cursor = bytes.data();
    std::int64_t length = -1;
    int tag = -1;
    int tagClass = -1;
    const int result = ASN1_get_object_nid_postfix(&cursor, &length, &tag, &tagClass, maximum);
    return {result, tag, tagClass, length, cursor - bytes.data()};
}

void Run() {
    const long baseline = allocations;
    std::array<unsigned char, 160> bytes{};

    {
        const std::array<unsigned char, 5> sequence = {0x30, 0x03, 0x02, 0x01, 0x05};
        std::memcpy(bytes.data(), sequence.data(), sequence.size());
        const Outcome out = Read(bytes, sequence.size(), static_cast<std::int64_t>(sequence.size()));
        Require(out.result == 0x20, "a constructed object reports the constructed flag");
        Require(out.tag == 16 && out.tagClass == 0 && out.length == 3, "the sequence header is decoded");
        Require(out.consumed == 2, "the cursor stops after the sequence header");
    }

    {
        const std::array<unsigned char, 3> integer = {0x02, 0x01, 0x05};
        std::memcpy(bytes.data(), integer.data(), integer.size());
        const Outcome out = Read(bytes, integer.size(), static_cast<std::int64_t>(integer.size()));
        Require(out.result == 0, "a primitive object reports no flags");
        Require(out.tag == 2 && out.tagClass == 0 && out.length == 1, "the integer header is decoded");
        Require(out.consumed == 2, "the cursor stops after the integer header");
    }

    {
        std::array<unsigned char, 132> longForm{};
        longForm[0] = 0x04;
        longForm[1] = 0x81;
        longForm[2] = 0x80;
        std::memset(longForm.data() + 3, 0x5a, 128);
        std::memcpy(bytes.data(), longForm.data(), longForm.size());
        const Outcome out = Read(bytes, longForm.size(), static_cast<std::int64_t>(longForm.size()));
        Require(out.result == 0, "a long-form length is accepted");
        Require(out.length == 128 && out.consumed == 3, "the long-form length and cursor are decoded");
    }

    {
        const std::array<unsigned char, 4> indefinite = {0x30, 0x80, 0x00, 0x00};
        std::memcpy(bytes.data(), indefinite.data(), indefinite.size());
        const Outcome out = Read(bytes, indefinite.size(), static_cast<std::int64_t>(indefinite.size()));
        Require(out.result == 0x21, "an indefinite constructed object reports both flags");
        Require(out.length == 0 && out.tag == 16 && out.consumed == 2, "the indefinite header is decoded");
    }

    {
        const std::array<unsigned char, 2> primitiveIndefinite = {0x04, 0x80};
        std::memcpy(bytes.data(), primitiveIndefinite.data(), primitiveIndefinite.size());
        const Outcome out = Read(bytes, primitiveIndefinite.size(), static_cast<std::int64_t>(primitiveIndefinite.size()));
        Require(out.result == 0x80, "an indefinite primitive object is a header error");
        Require(out.tag == 0 && out.tagClass == 0 && out.length == 0, "a header error clears the outputs");
    }

    {
        const std::array<unsigned char, 5> tooLong = {0x30, 0x05, 0x02, 0x01, 0x05};
        std::memcpy(bytes.data(), tooLong.data(), tooLong.size());
        const Outcome out = Read(bytes, tooLong.size(), static_cast<std::int64_t>(tooLong.size()));
        Require(out.result == 0xa0, "a length past the bound reports the constructed and error flags");
        Require(out.tag == 16 && out.length == 5, "the over-long header still reports its fields");
        Require(out.consumed == 2, "the cursor still stops after the header");
    }

    {
        const std::array<unsigned char, 4> highTag = {0x1f, 0x81, 0x00, 0x00};
        std::memcpy(bytes.data(), highTag.data(), highTag.size());
        const Outcome out = Read(bytes, highTag.size(), static_cast<std::int64_t>(highTag.size()));
        Require(out.result == 0, "a high tag number is accepted");
        Require(out.tag == 128 && out.length == 0, "the high tag number is decoded");
        Require(out.consumed == 4, "the cursor stops after the high tag header");
    }

    {
        const std::array<unsigned char, 5> context = {0xa0, 0x03, 0x02, 0x01, 0x05};
        std::memcpy(bytes.data(), context.data(), context.size());
        const Outcome out = Read(bytes, context.size(), static_cast<std::int64_t>(context.size()));
        Require(out.result == 0x20, "a context constructed object reports the constructed flag");
        Require(out.tagClass == 0x80 && out.tag == 0, "the context class is shifted into place");
    }

    {
        const std::array<unsigned char, 1> truncated = {0x30};
        std::memcpy(bytes.data(), truncated.data(), truncated.size());
        const Outcome out = Read(bytes, truncated.size(), static_cast<std::int64_t>(truncated.size()));
        Require(out.result == 0x80, "a truncated header is an error");
        Require(out.tag == 0 && out.tagClass == 0 && out.length == 0, "a truncated header clears the outputs");
    }

    {
        std::memset(bytes.data(), 0, bytes.size());
        bytes[0] = 0x30;
        const Outcome out = Read(bytes, bytes.size(), 0);
        Require(out.result == 0x80, "an empty bound is an error");
        Require(out.consumed == 0, "an empty bound consumes nothing");
    }

    Require(allocations == baseline, "the header checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ASN1_get_object tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 ASN1_get_object tests passed");
    return 0;
}
