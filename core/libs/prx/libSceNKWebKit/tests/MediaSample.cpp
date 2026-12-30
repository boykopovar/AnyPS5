#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"
#include "prx/libSceNKWebKit/tests/HeapUse.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string_view>

using NKWebKit::WtfAbi::String;

extern "C" String* APS5_VABI CallSampleJSONString(void* storage, const void* sample);
asm(".text\n"
    APS5_ASM_FUNCTION("CallSampleJSONString")
    "    jmp " APS5_ASM_SYMBOL("_ZNK7WebCore11MediaSample12toJSONStringEv") "\n"
    APS5_ASM_FUNCTION_END("CallSampleJSONString"));

extern "C" WTF::MediaTime APS5_VABI SamplePresentation(const void* sample);
asm(".text\n"
    APS5_ASM_FUNCTION("SamplePresentation")
    "    jmp " APS5_ASM_SYMBOL("WriteSamplePresentation") "\n"
    APS5_ASM_FUNCTION_END("SamplePresentation"));

extern "C" WebCore::FloatSize613 APS5_VABI SampleSize613(const void* sample);
asm(".text\n"
    APS5_ASM_FUNCTION("SampleSize613")
    "    push %rbp\n"
    "    call " APS5_ASM_SYMBOL("CheckSampleSizeReceiver") "\n"
    "    pop %rbp\n"
    "    mov $0x40880000, %eax\n"
    "    movd %eax, %xmm0\n"
    "    movabs $0x4128000000000101, %rax\n"
    "    ret\n"
    APS5_ASM_FUNCTION_END("SampleSize613"));

namespace {

using Query = bool (APS5_VABI*)(const void*);

struct Property {
    Query query;
    std::uint32_t mask;
};

constexpr Property Properties[] = {
    {_ZNK7WebCore11MediaSample6isSyncEv, 1},
    {_ZNK7WebCore11MediaSample15isNonDisplayingEv, 2},
    {_ZNK7WebCore11MediaSample8hasAlphaEv, 4},
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "MediaSample check failed at line %u\n", location.line());
    std::abort();
}

const void* expectedSample;
std::uint32_t flags;
unsigned calls;

std::uint32_t APS5_VABI ReadFlags(const void* sample) {
    Require(sample == expectedSample);
    ++calls;
    return flags;
}

void RequireRejected(const void* sample) {
    const unsigned before = calls;
    for (const auto& property : Properties) {
        bool rejected = false;
        try {
            property.query(sample);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        Require(rejected && calls == before);
    }
}

void CheckSample(std::uint32_t version, std::size_t slot) {
    ProgramSdk::Use(version);
    GuardedBuffer methods;
    GuardedBuffer receiver;
    auto* const table = methods.At<std::uintptr_t>(slot + 1);
    auto* const sample = receiver.At<const void*>(1);
    const void* address = nullptr;
    std::memcpy(sample, &address, sizeof(address));
    RequireRejected(sample);
    address = methods.At<std::uintptr_t>(slot);
    std::memcpy(sample, &address, sizeof(address));
    RequireRejected(sample);
    address = table;
    std::memcpy(sample, &address, sizeof(address));
    receiver.ReadOnly();
    std::memset(table, 0, (slot + 1) * sizeof(*table));
    RequireRejected(sample);
    table[slot] = reinterpret_cast<std::uintptr_t>(sample);
    RequireRejected(sample);
    table[slot] = reinterpret_cast<std::uintptr_t>(&ReadFlags);
    methods.ReadOnly();
    expectedSample = sample;
    for (flags = 0; flags < 16; ++flags) {
        for (const auto& property : Properties) {
            calls = 0;
            Require(property.query(sample) == ((flags & property.mask) != 0));
            Require(calls == 1);
        }
    }
    expectedSample = nullptr;
    receiver.NoAccess();
    RequireRejected(sample);
}

void Step(const void* sample, unsigned index) {
    Require(sample == expectedSample && calls == index);
    ++calls;
}

WTF::MediaTime APS5_VABI Decode(const void* sample) {
    Step(sample, 1);
    WTF::MediaTime time(0, 1, WTF::MediaTime::Valid | WTF::MediaTime::DoubleValue);
    time.m_timeValueAsDouble = -0.25;
    return time;
}

WTF::MediaTime APS5_VABI Duration(const void* sample) {
    Step(sample, 2);
    return {0, 0, 0};
}

std::uint32_t APS5_VABI SampleFlags(const void* sample) {
    Step(sample, 3);
    return 0x80000009u;
}

WebCore::FloatSize APS5_VABI SampleSize(const void* sample) {
    Step(sample, 4);
    return {10.5f, 4.25f};
}

struct SizeError {};

WebCore::FloatSize APS5_VABI ThrowSize(const void* sample) {
    Step(sample, 4);
    throw SizeError{};
}

WebCore::FloatSize APS5_VABI NonFiniteSize(const void* sample) {
    Step(sample, 4);
    return {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
}

void RejectJSON(const void* sample, unsigned completed) {
    calls = 0;
    try {
        _ZNK7WebCore11MediaSample12toJSONStringEv(sample);
    } catch (const std::invalid_argument&) {
        Require(calls == completed);
        return;
    }
    Require(false);
}

void CheckText(const String& result, std::string_view size) {
    constexpr std::string_view prefix =
        R"({"pts":{"value":1.5,"numerator":3,"denominator":2,"flags":1},)"
        R"("dts":{"value":-0.25},"duration":{"invalid":true,"numerator":0,"denominator":0,"flags":0},)"
        R"("flags":-2147483639,"presentationSize":)";
    Require(calls == 5);
    Require(result.impl && result.impl->refCount == 2 && (result.impl->hashAndFlags & 4));
    const std::string_view text(static_cast<const char*>(result.impl->data), result.impl->length);
    Require(text.starts_with(prefix) && text.substr(prefix.size()) == size);
}

void CheckJSON(std::uint32_t version, std::size_t flagsSlot, std::size_t sizeSlot, bool mixed) {
    ProgramSdk::Use(version);
    GuardedBuffer methods;
    GuardedBuffer receiver;
    auto* const table = methods.At<std::uintptr_t>(flagsSlot + 1);
    auto* const sample = receiver.At<const void*>(1);
    expectedSample = sample;
    RejectJSON(nullptr, 0);
    *sample = nullptr;
    RejectJSON(sample, 0);
    *sample = methods.At<std::uintptr_t>(2);
    RejectJSON(sample, 0);
    *sample = table;
    receiver.ReadOnly();
    std::memset(table, 0, (flagsSlot + 1) * sizeof(*table));
    RejectJSON(sample, 0);
    table[2] = reinterpret_cast<std::uintptr_t>(&SamplePresentation);
    RejectJSON(sample, 1);
    table[3] = reinterpret_cast<std::uintptr_t>(&Decode);
    RejectJSON(sample, 2);
    table[4] = reinterpret_cast<std::uintptr_t>(&Duration);
    RejectJSON(sample, 3);
    table[flagsSlot] = reinterpret_cast<std::uintptr_t>(&SampleFlags);
    RejectJSON(sample, 4);
    table[sizeSlot] = reinterpret_cast<std::uintptr_t>(sample);
    RejectJSON(sample, 4);
    if (version == ProgramSdk::Sdk900) {
        table[sizeSlot] = reinterpret_cast<std::uintptr_t>(&ThrowSize);
        const auto fail = [&] {
            calls = 0;
            try {
                _ZNK7WebCore11MediaSample12toJSONStringEv(sample);
            } catch (const SizeError&) {
                Require(calls == 5);
                return;
            }
            Require(false);
        };
        fail();
        const auto before = LiveHeapBytes();
        for (unsigned i = 0; i < 64; ++i) fail();
        Require(LiveHeapBytes() < before + 32768);
        table[sizeSlot] = reinterpret_cast<std::uintptr_t>(&NonFiniteSize);
        calls = 0;
        CheckText(_ZNK7WebCore11MediaSample12toJSONStringEv(sample), R"({"width":null,"height":null}})");
    }
    table[sizeSlot] = mixed ? reinterpret_cast<std::uintptr_t>(&SampleSize613)
                            : reinterpret_cast<std::uintptr_t>(&SampleSize);
    methods.ReadOnly();
    calls = 0;
    alignas(String) std::byte storage[sizeof(String)];
    String* result = CallSampleJSONString(storage, sample);
    Require(static_cast<void*>(result) == storage);
    receiver.NoAccess();
    methods.NoAccess();
    CheckText(*result, R"({"width":10.5,"height":4.25}})");
    result->~String();
    RejectJSON(sample, 0);
    expectedSample = nullptr;
}

}

extern "C" [[gnu::used]] WTF::MediaTime* APS5_VABI WriteSamplePresentation(void* storage, const void* sample) {
    Step(sample, 0);
    return new (storage) WTF::MediaTime(3, 2, WTF::MediaTime::Valid);
}

extern "C" [[gnu::used]] void APS5_VABI CheckSampleSizeReceiver(const void* sample) {
    Step(sample, 4);
}

int main() {
    ProgramSdk::Install();
    RequireRejected(nullptr);
    CheckSample(0, 15);
    CheckSample(0x01000000, 17);
    CheckSample(0x02ffffff, 17);
    CheckSample(ProgramSdk::Sdk300, 15);
    CheckSample(0x06000000, 15);
    CheckSample(0x08ffffff, 15);
    CheckSample(ProgramSdk::Sdk900, 13);
    for (auto version : {0x01000000u, 0x02ffffffu}) {
        ProgramSdk::Use(version);
        const void* table = nullptr;
        calls = 0;
        Require(!_ZNK7WebCore11MediaSample12toJSONStringEv(&table).impl && calls == 0);
    }
    CheckJSON(0, 15, 8, true);
    CheckJSON(ProgramSdk::Sdk300, 15, 8, false);
    CheckJSON(0x06000000, 15, 8, true);
    CheckJSON(0x08ffffff, 15, 8, true);
    CheckJSON(ProgramSdk::Sdk900, 13, 7, false);
    return 0;
}
