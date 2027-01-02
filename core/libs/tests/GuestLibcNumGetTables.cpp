#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

constexpr std::int32_t EofBit = 0x1;
constexpr std::int32_t FailBit = 0x2;
constexpr std::int32_t DecFlag = 0x10;
constexpr std::int32_t HexFlag = 0x40;
constexpr std::int32_t BoolAlphaFlag = 0x8000;

int g_freed = 0;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) {
    ++g_freed;
    std::free(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer != nullptr ? 0 : 12;
}

struct InputVtable {
    const void* reserved[7];
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

int APS5_VABI Exhausted(GuestLocale::Streambuf*) { return -1; }

const InputVtable g_inputVtable{{}, Exhausted, Exhausted};

template<typename TChar>
struct Input {
    GuestLocale::Streambuf base{};
    std::basic_string<TChar> text;
    char* next = nullptr;
    char* end = nullptr;

    explicit Input(const char* source) {
        for (; *source != '\0'; ++source) text.push_back(static_cast<TChar>(*source));
        next = reinterpret_cast<char*>(text.data());
        end = next + text.size() * sizeof(TChar);
        base.vtable = reinterpret_cast<const GuestLocale::StreambufVtable*>(&g_inputVtable);
        base.reserved[6] = &next;
        base.reservedCounts[2] = &end;
    }
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    std::size_t Left() const { return static_cast<std::size_t>(end - next) / sizeof(TChar); }

    GuestLocale::InputIterator Iterator() {
        GuestLocale::InputIterator iterator{};
        GuestLocale::Streambuf* const buffer = &base;
        std::memcpy(&iterator, &buffer, sizeof(buffer));
        return iterator;
    }
};

template<typename TChar, typename TValue>
using Getter = GuestLocale::InputIterator (APS5_VABI *)(const GuestLocale::Facet*, GuestLocale::InputIterator, GuestLocale::InputIterator, GuestLocale::IosBase*, std::int32_t*, TValue*);

template<typename TChar, typename TValue>
void Check(const GuestLocale::Facet* facet, Getter<TChar, TValue> get, const char* text, std::int32_t flags, TValue expected, std::int32_t expectedState, std::size_t left, const char* message) {
    Input<TChar> input(text);
    GuestLocale::Implementation* locale = _ZSt21_sceLibcClassicLocale_nid_postfix;
    GuestLocale::IosBase stream{};
    stream.flags = flags;
    stream.locale = &locale;
    std::int32_t state = 0;
    TValue value{};
    get(facet, input.Iterator(), {}, &stream, &state, &value);
    Require(value == expected && state == expectedState && input.Left() == left, message);
}

template<typename TChar>
void CheckTable(const std::uintptr_t (&slots)[kNumGetVtableSlots]) {
    Require(sizeof(slots) == 136 && slots[0] == 0 && slots[1] == 0, "table head");
    for (std::size_t index = 2; index < kNumGetVtableSlots; ++index) Require(slots[index] != 0, "every virtual is filled");

    const auto& table = *reinterpret_cast<const GuestLocale::NumGetVtable*>(&slots[2]);
    auto* facet = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    *facet = {&table.facet, 0, 0};
    table.facet.retain(facet);
    table.facet.retain(facet);
    Require(facet->references == 2 && table.facet.release(facet) == nullptr, "a shared facet stays");
    Require(table.facet.release(facet) == facet && facet->references == 0, "the last release returns the facet");

    Check<TChar>(facet, table.getBool, "1 ", DecFlag, true, 0, 1, "bool");
    Check<TChar>(facet, table.getBool, "false", BoolAlphaFlag, false, EofBit, 0, "bool by name");
    Check<TChar>(facet, table.getBool, "true!", BoolAlphaFlag, true, 0, 1, "bool by name before more text");
    Check<TChar, std::uint16_t>(facet, table.getUnsignedShort, "65535,", DecFlag, 65535, 0, 1, "unsigned short");
    Check<TChar, std::uint16_t>(facet, table.getUnsignedShort, "65536", DecFlag, 65535, EofBit | FailBit, 0, "unsigned short out of range");
    Check<TChar, std::uint32_t>(facet, table.getUnsignedInt, "ffffffff", HexFlag, 0xffffffffu, EofBit, 0, "unsigned int");
    Check<TChar, std::int64_t>(facet, table.getLong, "-9223372036854775808x", DecFlag, std::numeric_limits<std::int64_t>::min(), 0, 1, "long");
    Check<TChar, std::uint64_t>(facet, table.getUnsignedLong, "18446744073709551615", DecFlag, std::numeric_limits<std::uint64_t>::max(), EofBit, 0, "unsigned long");
    Check<TChar, std::int64_t>(facet, table.getLongLong, "-42;", DecFlag, -42, 0, 1, "long long");
    Check<TChar, std::uint64_t>(facet, table.getUnsignedLongLong, "42;", DecFlag, 42, 0, 1, "unsigned long long");
    Check<TChar, float>(facet, table.getFloat, "1.5f", DecFlag, 1.5f, 0, 1, "float");
    Check<TChar, double>(facet, table.getDouble, "-2.25e3 ", DecFlag, -2250.0, 0, 1, "double");
    Check<TChar, long double>(facet, table.getLongDouble, "0.125", DecFlag, 0.125L, EofBit, 0, "long double");
    Check<TChar, void*>(facet, table.getPointer, "1234", DecFlag, reinterpret_cast<void*>(0x1234), EofBit, 0, "pointer");
    Check<TChar, std::int64_t>(facet, table.getLong, "word", DecFlag, 0, FailBit, 4, "no number");

    table.facet.destroy(facet);
    const int freed = g_freed;
    table.facet.deleteObject(facet);
    Require(g_freed == freed + 1, "deleting a facet frees it once");
}

}

int main() try {
    std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&TestAllocate);
    heapApi[1] = reinterpret_cast<void*>(&TestFree);
    heapApi[2] = reinterpret_cast<void*>(&TestCalloc);
    heapApi[3] = reinterpret_cast<void*>(&TestReallocate);
    heapApi[4] = reinterpret_cast<void*>(&TestAlign);
    heapApi[5] = reinterpret_cast<void*>(&TestRealign);
    heapApi[6] = reinterpret_cast<void*>(&TestPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckTable<char>(_ZTVSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE_nid_postfix);
    CheckTable<char16_t>(_ZTVSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE_nid_postfix);
    std::puts("num_get tables passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "num_get tables: %s\n", error.what());
    return 1;
}
