#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"
#include "prx/libSceJsc/src/WtfStringAbi.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

using Jsc::WtfAbi::OptionalString;
using Jsc::WtfAbi::PersistenceAllocator;
using Jsc::WtfAbi::PersistenceDecoder;
using Jsc::WtfAbi::StringImpl;

static_assert(std::is_same_v<decltype(&_ZN3WTF14AtomStringImpl3addEPKh), StringImpl** (APS5_VABI*)(StringImpl**, const unsigned char*)>);
static_assert(std::is_same_v<decltype(&_ZN3WTF14AtomStringImpl3addEPKDs), StringImpl** (APS5_VABI*)(StringImpl**, const char16_t*)>);
static_assert(std::is_same_v<decltype(&_ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE),
                             OptionalString* (APS5_VABI*)(OptionalString*, PersistenceDecoder*)>);

namespace {

constexpr unsigned Flag8Bit = 1u << 2;
constexpr unsigned FlagAtom = 1u << 4;
constexpr std::size_t CharactersOffset = 20;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF AtomString check failed at line %d\n", line);
        std::abort();
    }
}

template<typename ExceptionType, typename Function> bool ThrowsException(Function function) {
    try {
        function();
    } catch (const ExceptionType&) {
        return true;
    }
    return false;
}

template<typename Function> bool ThrowsNotImplemented(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("not implemented") != std::string::npos;
    }
    return false;
}

struct TestAllocatorState {
    std::size_t allocateCalls = 0;
    std::size_t deallocateCalls = 0;
    std::size_t lastAllocateSize = 0;
    void* lastFreed = nullptr;
    std::vector<void*> liveAllocations;
};

TestAllocatorState* activeAllocatorState = nullptr;

void* TestAllocate(std::size_t size) {
    ++activeAllocatorState->allocateCalls;
    activeAllocatorState->lastAllocateSize = size;
    void* ptr = std::malloc(size);
    if (ptr) activeAllocatorState->liveAllocations.push_back(ptr);
    return ptr;
}

void TestDeallocate(void* ptr) {
    ++activeAllocatorState->deallocateCalls;
    activeAllocatorState->lastFreed = ptr;
    auto& live = activeAllocatorState->liveAllocations;
    const auto it = std::find(live.begin(), live.end(), ptr);
    Check(it != live.end(), __LINE__);
    live.erase(it);
    std::free(ptr);
}

StringImpl* Add8(const char* text) {
    StringImpl* result = reinterpret_cast<StringImpl*>(std::uintptr_t{0x5A5A});
    Check(_ZN3WTF14AtomStringImpl3addEPKh(&result, reinterpret_cast<const unsigned char*>(text)) == &result, __LINE__);
    return result;
}

StringImpl* Add16(const char16_t* text) {
    StringImpl* result = reinterpret_cast<StringImpl*>(std::uintptr_t{0x5A5A});
    Check(_ZN3WTF14AtomStringImpl3addEPKDs(&result, text) == &result, __LINE__);
    return result;
}

std::vector<std::uint8_t> Stream(std::initializer_list<std::vector<std::uint8_t>> parts) {
    std::vector<std::uint8_t> bytes;
    for (const auto& part : parts) bytes.insert(bytes.end(), part.begin(), part.end());
    return bytes;
}

std::vector<std::uint8_t> Word(std::uint32_t value) {
    return {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value >> 16),
        static_cast<std::uint8_t>(value >> 24)};
}

std::vector<std::uint8_t> Bytes(const std::string& text) {
    return {text.begin(), text.end()};
}

PersistenceDecoder Decoder(const std::vector<std::uint8_t>& bytes) {
    PersistenceDecoder decoder;
    std::memset(&decoder, 0, sizeof(decoder));
    decoder.buffer = bytes.data();
    decoder.bufferPosition = bytes.data();
    decoder.bufferEnd = bytes.data() + bytes.size();
    decoder.sha1.hash[0] = 0x67452301U;
    decoder.sha1.hash[1] = 0xEFCDAB89U;
    decoder.sha1.hash[2] = 0x98BADCFEU;
    decoder.sha1.hash[3] = 0x10325476U;
    decoder.sha1.hash[4] = 0xC3D2E1F0U;
    return decoder;
}

OptionalString Decode(PersistenceDecoder& decoder) {
    OptionalString result;
    std::memset(&result, 0x5A, sizeof(result));
    Check(_ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE(&result, &decoder) == &result, __LINE__);
    return result;
}

void AddWithoutAllocator() {
    Check(Add8(nullptr) == nullptr, __LINE__);
    Check(Add16(nullptr) == nullptr, __LINE__);
    Check(ThrowsException<std::runtime_error>([] { Add8("needs-malloc"); }), __LINE__);
    Check(ThrowsException<std::runtime_error>([] { Add16(u"needs-malloc"); }), __LINE__);
    Check(ThrowsException<std::invalid_argument>([] {
        _ZN3WTF14AtomStringImpl3addEPKh(nullptr, reinterpret_cast<const unsigned char*>("x"));
    }), __LINE__);
    Check(ThrowsException<std::invalid_argument>([] { _ZN3WTF14AtomStringImpl3addEPKDs(nullptr, u"x"); }), __LINE__);
}

void AddStrings(TestAllocatorState& state) {
    StringImpl* hello = Add8("hello");
    Check(hello && state.allocateCalls == 1 && state.lastAllocateSize == CharactersOffset + 5, __LINE__);
    Check(hello->refCount == 2 && hello->length == 5, __LINE__);
    Check(hello->data == reinterpret_cast<const std::uint8_t*>(hello) + CharactersOffset, __LINE__);
    Check(std::memcmp(hello->data, "hello", 5) == 0, __LINE__);
    Check(hello->hashAndFlags == ((0xD17551u << 8) | FlagAtom | Flag8Bit), __LINE__);

    Check(Add8("hello") == hello && hello->refCount == 4 && state.allocateCalls == 1, __LINE__);
    Check(Add16(u"hello") == hello && hello->refCount == 6 && state.allocateCalls == 1, __LINE__);

    StringImpl* hi = Add8("hi");
    Check(hi != hello && hi->hashAndFlags == ((0x49AE6Au << 8) | FlagAtom | Flag8Bit), __LINE__);
    StringImpl* abc = Add8("abc");
    Check(abc->hashAndFlags == ((0x946882u << 8) | FlagAtom | Flag8Bit), __LINE__);

    StringImpl* cafe = Add16(u"café");
    Check(state.allocateCalls == 4 && state.deallocateCalls == 0, __LINE__);
    Check(cafe->length == 4 && cafe->hashAndFlags == ((0x55010Fu << 8) | FlagAtom | Flag8Bit), __LINE__);
    Check(std::memcmp(cafe->data, "caf\xE9", 4) == 0, __LINE__);
    Check(Add8("caf\xE9") == cafe && cafe->refCount == 4, __LINE__);

    StringImpl* smiley = Add16(u"A☺");
    Check(state.allocateCalls == 6 && state.deallocateCalls == 1, __LINE__);
    Check(state.lastAllocateSize == sizeof(StringImpl) && state.lastFreed != smiley, __LINE__);
    Check(smiley->refCount == 2 && smiley->length == 2 && smiley->hashAndFlags == ((0xF9BBC9u << 8) | FlagAtom), __LINE__);
    const char16_t expected[] = {u'A', static_cast<char16_t>(0x263A)};
    Check(std::memcmp(smiley->data, expected, sizeof(expected)) == 0, __LINE__);
    Check(Add16(u"A☺") == smiley && smiley->refCount == 4 && state.allocateCalls == 6, __LINE__);

    std::vector<char> longText(5001, 'x');
    longText.back() = '\0';
    StringImpl* longAtom = Add8(longText.data());
    Check(longAtom->length == 5000 && state.lastAllocateSize == CharactersOffset + 5000, __LINE__);
    Check(longAtom->hashAndFlags == ((0x49A0BDu << 8) | FlagAtom | Flag8Bit), __LINE__);

    std::vector<std::uint8_t> oddBuffer(2 * 5001 + 1);
    std::vector<char16_t> wideText(5001, u'x');
    wideText.back() = 0;
    std::memcpy(oddBuffer.data() + 1, wideText.data(), wideText.size() * sizeof(char16_t));
    Check(Add16(reinterpret_cast<const char16_t*>(oddBuffer.data() + 1)) == longAtom && longAtom->refCount == 4, __LINE__);

    Check(ThrowsNotImplemented([] { Add8(""); }), __LINE__);
    Check(ThrowsNotImplemented([] { Add16(u""); }), __LINE__);

    errno = 41;
    const auto* unreadable8 = reinterpret_cast<const unsigned char*>(std::uintptr_t{0x10});
    const auto* unreadable16 = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    StringImpl* unused = nullptr;
    Check(ThrowsException<std::invalid_argument>([&] { _ZN3WTF14AtomStringImpl3addEPKh(&unused, unreadable8); }), __LINE__);
    Check(ThrowsException<std::invalid_argument>([&] { _ZN3WTF14AtomStringImpl3addEPKDs(&unused, unreadable16); }), __LINE__);
    Check(errno == 41 && unused == nullptr, __LINE__);

    StringImpl* otherThreadHello = nullptr;
    std::thread([&] { otherThreadHello = Add8("hello"); }).join();
    Check(otherThreadHello && otherThreadHello != hello, __LINE__);
    Check(otherThreadHello->refCount == 2 && otherThreadHello->hashAndFlags == ((0xD17551u << 8) | Flag8Bit), __LINE__);
    Check(Add8("hello") == hello, __LINE__);
}

void DecodeAtoms(TestAllocatorState& state) {
    StringImpl* hello = Add8("hello");
    const unsigned helloRefCount = hello->refCount;
    {
        const auto bytes = Stream({Word(5), {1}, Bytes("hello")});
        auto decoder = Decoder(bytes);
        const std::size_t allocations = state.allocateCalls;
        const std::size_t frees = state.deallocateCalls;
        const auto result = Decode(decoder);
        Check(result.hasValue && result.value == hello && hello->refCount == helloRefCount + 2, __LINE__);
        Check(state.allocateCalls == allocations + 1 && state.deallocateCalls == frees + 1, __LINE__);
        Check(decoder.bufferPosition == bytes.data() + bytes.size(), __LINE__);
    }
    {
        const auto bytes = Stream({Word(5), {0}, {'f', 0, 'r', 0, 'e', 0, 's', 0, 'h', 0}});
        auto decoder = Decoder(bytes);
        const std::size_t frees = state.deallocateCalls;
        const auto result = Decode(decoder);
        Check(result.hasValue && result.value && state.deallocateCalls == frees, __LINE__);
        StringImpl* fresh = result.value;
        Check(fresh->refCount == 2 && fresh->length == 5, __LINE__);
        Check((fresh->hashAndFlags & 0xFFu) == FlagAtom && (fresh->hashAndFlags & ~0xFFu) != 0, __LINE__);
        Check(Add8("fresh") == fresh && fresh->refCount == 4, __LINE__);
        StringImpl* freshAgain = Add16(u"fresh");
        Check(freshAgain == fresh && fresh->refCount == 6, __LINE__);
        const auto rebuilt = Add8("fresh");
        Check(rebuilt == fresh && (rebuilt->hashAndFlags >> 8) != 0, __LINE__);
    }
    {
        const auto bytes = Word(0xFFFFFFFFu);
        auto decoder = Decoder(bytes);
        const std::size_t allocations = state.allocateCalls;
        const auto result = Decode(decoder);
        Check(result.hasValue && result.value == nullptr && state.allocateCalls == allocations, __LINE__);
    }
    {
        const auto bytes = Stream({Word(5), {1}, Bytes("hel")});
        auto decoder = Decoder(bytes);
        const std::size_t allocations = state.allocateCalls;
        const auto result = Decode(decoder);
        Check(!result.hasValue && result.value == nullptr && state.allocateCalls == allocations, __LINE__);
    }
    {
        const std::vector<std::uint8_t> bytes{5, 0};
        auto decoder = Decoder(bytes);
        const auto result = Decode(decoder);
        Check(!result.hasValue && result.value == nullptr, __LINE__);
    }
    {
        const auto bytes = Stream({Word(5), {2}, Bytes("hello")});
        auto decoder = Decoder(bytes);
        Check(ThrowsException<std::invalid_argument>([&] { Decode(decoder); }), __LINE__);
    }
    {
        const auto bytes = Stream({Word(0), {1}});
        auto decoder = Decoder(bytes);
        Check(ThrowsNotImplemented([&] { Decode(decoder); }), __LINE__);
    }
    {
        const auto bytes = Word(0xFFFFFFFFu);
        auto decoder = Decoder(bytes);
        OptionalString result{};
        Check(ThrowsException<std::invalid_argument>([&] {
            _ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE(nullptr, &decoder);
        }), __LINE__);
        Check(ThrowsException<std::invalid_argument>([&] {
            _ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE(&result, nullptr);
        }), __LINE__);
    }
}

#ifdef _WIN32
void DecodeAfterFlsExhaustion() {
    TestAllocatorState state;
    activeAllocatorState = &state;
    const PersistenceAllocator allocator{&TestAllocate, &TestDeallocate};
    RegisterPersistenceAllocator_nid_no_patch(&allocator);
    std::vector<DWORD> slots;
    for (;;) {
        const DWORD slot = FlsAlloc(nullptr);
        if (slot == FLS_OUT_OF_INDEXES) break;
        slots.push_back(slot);
    }
    Check(!slots.empty(), __LINE__);
    const auto bytes = Stream({Word(5), {1}, Bytes("hello")});
    auto decoder = Decoder(bytes);
    Check(ThrowsException<std::runtime_error>([&] { Decode(decoder); }), __LINE__);
    Check(state.allocateCalls == 1 && state.deallocateCalls == 1 && state.liveAllocations.empty(), __LINE__);
    Check(FlsFree(slots.back()), __LINE__);
    slots.pop_back();
    decoder = Decoder(bytes);
    const auto result = Decode(decoder);
    Check(result.hasValue && result.value && result.value->length == 5, __LINE__);
    Check((result.value->hashAndFlags & FlagAtom) != 0, __LINE__);
    Check(std::memcmp(result.value->data, "hello", 5) == 0, __LINE__);
    Check(state.allocateCalls == 2 && state.deallocateCalls == 1 && state.liveAllocations.size() == 1, __LINE__);
    for (DWORD slot : slots) Check(FlsFree(slot), __LINE__);
}
#endif

}

int main(int argc, char** argv) {
#ifdef _WIN32
    if (argc == 2 && std::strcmp(argv[1], "fls-exhaustion") == 0) {
        DecodeAfterFlsExhaustion();
        return 0;
    }
#endif
    RegisterPersistenceAllocator_nid_no_patch(nullptr);
    AddWithoutAllocator();

    TestAllocatorState state;
    activeAllocatorState = &state;
    const PersistenceAllocator allocator{&TestAllocate, &TestDeallocate};
    RegisterPersistenceAllocator_nid_no_patch(&allocator);

    AddStrings(state);
    DecodeAtoms(state);
    return 0;
}
