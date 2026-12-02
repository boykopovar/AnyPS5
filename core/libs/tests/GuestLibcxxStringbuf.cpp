#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace {

void Require(bool value) {
    if (!value)
        std::abort();
}

void TestLibcxxStringbufGetter() {
    struct Stringbuf {
        std::array<std::byte, 16> prefix{};
        const char* getStart = nullptr;
        const char* getCurrent = nullptr;
        const char* getEnd = nullptr;
        const char* putStart = nullptr;
        const char* putCurrent = nullptr;
        const char* putEnd = nullptr;
        std::array<std::byte, 24> storage{};
        const char* highWater = nullptr;
        std::uint32_t mode = 0;
    };
    static_assert(offsetof(Stringbuf, getStart) == 0x10 && offsetof(Stringbuf, mode) == 0x60);

    Stringbuf stream{};
    auto check = [&](std::string_view expected, std::size_t allocation = 0) {
        std::array<unsigned char, 24> result{};
        Require(_ZNKSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strEv_nid_postfix(result.data(), &stream) == result.data());
        const char* bytes = nullptr;
        if (allocation == 0) {
            Require(result[0] == expected.size() * 2);
            bytes = reinterpret_cast<const char*>(result.data() + 1);
        } else {
            std::uint64_t taggedAllocation = 0;
            std::uint64_t size = 0;
            std::memcpy(&taggedAllocation, result.data(), sizeof(taggedAllocation));
            std::memcpy(&size, result.data() + 8, sizeof(size));
            std::memcpy(&bytes, result.data() + 16, sizeof(bytes));
            Require(taggedAllocation == (allocation | 1) && size == expected.size() && bytes != nullptr);
        }
        Require(std::string_view(bytes, expected.size()) == expected && bytes[expected.size()] == '\0');
        if (allocation != 0)
            _ZdlPv_nid_postfix(const_cast<char*>(bytes));
    };

    check("");
    constexpr char Input[] = "ab\0cdefghijklmnopqrstuvwxyz";
    stream.mode = 0x08;
    stream.getStart = Input;
    stream.getCurrent = Input + 5;
    for (const auto size : {0u, 22u, 23u, 24u}) {
        stream.getEnd = Input + size;
        check({Input, size}, size < 23 ? 0 : (size == 23 ? 26 : 32));
        Require(stream.getCurrent == Input + 5 && stream.highWater == nullptr);
    }

    constexpr std::string_view Output = "several buffered characters";
    stream.mode = 0x18;
    stream.putStart = Output.data();
    stream.putCurrent = Output.data() + Output.size();
    stream.highWater = Output.data() + 2;
    check(Output, 32);
    Require(stream.highWater == stream.putCurrent);

    stream.mode = 0x10;
    stream.putCurrent = Output.data() + 5;
    check(Output, 32);
    Require(stream.highWater == Output.data() + Output.size());

    GuardedBuffer guarded;
    auto* const partialResult = guarded.At(16);
    stream.highWater = Output.data() + 2;
    stream.putCurrent = Output.data() + Output.size();
    bool rejected = false;
    try {
        _ZNKSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strEv_nid_postfix(partialResult, &stream);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && stream.highWater == Output.data() + 2);
    Require(std::all_of(partialResult, partialResult + 16, [](unsigned char byte) { return byte == 0xa5; }));
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestLibcxxStringbufGetter();
    return 0;
}
