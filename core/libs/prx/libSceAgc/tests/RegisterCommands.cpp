#include "prx/libSceAgc/Patch/include/IndirectRegisters.hpp"
#include "prx/libSceAgc/DcbState/include/Registers.hpp"
#include "prx/libSceAgc/Cb/include/Registers.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <vector>

namespace {

thread_local std::size_t allocations = 0;

}

void* operator new(std::size_t size) {
    ++allocations;
    if (void* memory = std::malloc(size != 0 ? size : 1)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void expectFailure(TAction action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("expected invalid input to fail");
}

struct Storage {
    std::array<std::uint32_t, 16> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
};

void testDirect() {
    const std::array writers{sceAgcDcbSetCxRegisterDirect, sceAgcDcbSetShRegisterDirect, sceAgcDcbSetUcRegisterDirect};
    const std::array sizes{sceAgcDcbSetCxRegisterDirectGetSize, sceAgcDcbSetShRegisterDirectGetSize, sceAgcDcbSetUcRegisterDirectGetSize};
    const std::array headers{0xc0016900u, 0xc0017600u, 0xc0017900u};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        Storage storage;
        storage.words.fill(0xabcdef01u);
        auto* packet = writers[i](&storage.buffer, {0xffffu, 0x12345678u});
        const std::array expected{headers[i], 0xffffu, 0x12345678u};
        check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet), "incorrect direct register packet");
        check(storage.buffer.cursor_up == packet + 3 && sizes[i]() == 12, "direct size/cursor mismatch");
        check(packet[3] == 0xabcdef01u, "direct command overwrote following word");
        const auto before = storage.words;
        expectFailure([&] { writers[i](nullptr, {0, 1}); });
        storage.buffer.cursor_down = storage.buffer.cursor_up + 2;
        expectFailure([&] { writers[i](&storage.buffer, {0, 1}); });
        check(storage.words == before && storage.buffer.cursor_up == packet + 3, "invalid direct write modified buffer");
    }
}

void testConfig() {
    Storage storage;
    storage.words.fill(0xabcdef01u);
    auto* direct = sceAgcDcbSetCfRegisterDirect(&storage.buffer, {0x2468u, 0x12345678u});
    const std::array expectedDirect{0xc0016800u, 0x2468u, 0x12345678u};
    check(direct == storage.words.data() && std::equal(expectedDirect.begin(), expectedDirect.end(), direct), "incorrect config register packet");
    const std::array<std::uint32_t, 3> values{1, 2, 3};
    auto* range = sceAgcDcbSetCfRegisterRangeDirect(&storage.buffer, 0x100u, values.data(), values.size());
    const std::array expectedRange{0xc0036800u, 0x100u, 1u, 2u, 3u};
    check(range == direct + 3 && std::equal(expectedRange.begin(), expectedRange.end(), range), "incorrect config register range packet");
    auto* reserved = sceAgcDcbSetCfRegisterRangeDirect(&storage.buffer, 0x200u, nullptr, 2);
    check(reserved == range + 5 && reserved[0] == 0xc0026800u && reserved[1] == 0x200u && reserved[2] == 0xabcdef01u && reserved[3] == 0xabcdef01u, "null config values wrote the payload");
    check(storage.buffer.cursor_up == reserved + 4 && reserved[4] == 0xabcdef01u, "config register cursor mismatch");
    const auto before = storage.words;
    expectFailure([&] { sceAgcDcbSetCfRegisterDirect(nullptr, {0, 1}); });
    expectFailure([&] { sceAgcDcbSetCfRegisterRangeDirect(&storage.buffer, 0x100u, values.data(), 0); });
    expectFailure([&] { sceAgcDcbSetCfRegisterRangeDirect(&storage.buffer, 0xffffu, values.data(), 2); });
    check(storage.words == before && storage.buffer.cursor_up == reserved + 4, "invalid config register write modified buffer");
}

void testDirectConsoleArguments() {
    using DirectWriter = std::uint32_t* (APS5_VABI *)(CommandBuffer*, ShaderRegister);
    struct Writer {
        DirectWriter write;
        std::uint32_t header;
    };
    struct Case {
        ShaderRegister reg;
        std::uint32_t offset;
    };
    const std::array<Writer, 4> writers{{{sceAgcDcbSetCfRegisterDirect, 0xc0016800u}, {sceAgcDcbSetCxRegisterDirect, 0xc0016900u}, {sceAgcDcbSetShRegisterDirect, 0xc0017600u}, {sceAgcDcbSetUcRegisterDirect, 0xc0017900u}}};
    const std::array<Case, 3> cases{{{{0x11111111u, 0u}, 0x1111u}, {{0x22222222u, 0x11111111u}, 0x2222u}, {{0x10000u, 1u}, 0u}}};
    for (const auto& writer : writers) {
        for (const auto& item : cases) {
            Storage storage;
            const auto* packet = writer.write(&storage.buffer, item.reg);
            const std::array expected{writer.header, item.offset, item.reg.value};
            check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet) && storage.buffer.cursor_up == packet + 3, "direct register packet does not match the console's");
        }
    }
    using RangeWriter = std::uint32_t* (APS5_VABI *)(CommandBuffer*, std::uint32_t, const std::uint32_t*, std::uint32_t);
    const std::array<std::uint32_t, 2> rangeHeaders{0xc0007600u, 0xc0007900u};
    const std::array<RangeWriter, 2> rangeWriters{sceAgcCbSetShRegisterRangeDirect, sceAgcCbSetUcRegisterRangeDirect};
    for (std::size_t i = 0; i < rangeWriters.size(); ++i) {
        Storage storage;
        storage.words.fill(0xabcdef01u);
        const auto* packet = rangeWriters[i](&storage.buffer, 0x22222222u, reinterpret_cast<const std::uint32_t*>(0x3333333344444444ull), 0);
        check(packet == storage.words.data() && packet[0] == rangeHeaders[i] && packet[1] == 0x2222u && packet[2] == 0xabcdef01u && storage.buffer.cursor_up == packet + 2, "empty register range does not match the console's packet");
    }
}

void testRangeFromAnyByte() {
    const std::array writers{sceAgcCbSetShRegisterRangeDirect, sceAgcCbSetUcRegisterRangeDirect, sceAgcDcbSetCfRegisterRangeDirect};
    const std::array headers{0xc0047600u, 0xc0047900u, 0xc0046800u};
    alignas(16) std::array<unsigned char, 32> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<unsigned char>(0x10u + i);
    struct Case {
        std::size_t offset;
        std::array<std::uint32_t, 4> values;
    };
    const std::array cases{
        Case{1, {0x14131211u, 0x18171615u, 0x1c1b1a19u, 0x201f1e1du}},
        Case{2, {0x15141312u, 0x19181716u, 0x1d1c1b1au, 0x21201f1eu}},
        Case{3, {0x16151413u, 0x1a191817u, 0x1e1d1c1bu, 0x2221201fu}},
        Case{13, {0x201f1e1du, 0x24232221u, 0x28272625u, 0x2c2b2a29u}},
    };
    for (std::size_t i = 0; i < writers.size(); ++i) {
        for (const auto& entry : cases) {
            Storage storage;
            storage.words.fill(0xabcdef01u);
            const auto* values = reinterpret_cast<const std::uint32_t*>(bytes.data() + entry.offset);
            auto* packet = writers[i](&storage.buffer, 0x40u, values, 4);
            check(packet == storage.words.data() && storage.buffer.cursor_up == packet + 6, "unaligned register range allocation mismatch");
            check(packet[0] == headers[i] && packet[1] == 0x40u && std::equal(entry.values.begin(), entry.values.end(), packet + 2), "unaligned register values were not read byte for byte");
            check(packet[6] == 0xabcdef01u, "unaligned register range overwrote the following word");
        }
    }
}

void testListFromAnyByte() {
    const std::array writers{sceAgcCbSetShRegistersDirect, sceAgcCbSetUcRegistersDirect};
    const std::array opcodes{0x7600u, 0x7900u};
    const std::array<ShaderRegister, 3> registers{{{0x10u, 0x11223344u}, {0x11u, 0x55667788u}, {0x30u, 0x99aabbccu}}};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        for (const std::size_t offset : {1u, 2u, 3u, 5u}) {
            alignas(16) std::array<unsigned char, 48> bytes{};
            std::memcpy(bytes.data() + offset, registers.data(), sizeof(registers));
            Storage storage;
            storage.words.fill(0xabcdef01u);
            const auto* list = reinterpret_cast<const volatile ShaderRegister*>(bytes.data() + offset);
            auto* packet = writers[i](&storage.buffer, list, static_cast<std::uint32_t>(registers.size()));
            const std::array<std::uint32_t, 7> expected{0xc0020000u | opcodes[i], 0x10u, 0x11223344u, 0x55667788u, 0xc0010000u | opcodes[i], 0x30u, 0x99aabbccu};
            check(packet == storage.words.data() && storage.buffer.cursor_up == packet + expected.size(), "unaligned register list allocation mismatch");
            check(std::equal(expected.begin(), expected.end(), packet), "unaligned register list was not read byte for byte");
            check(packet[expected.size()] == 0xabcdef01u, "unaligned register list overwrote the following word");
        }
    }
}

void testIndirect() {
    const std::array writers{sceAgcDcbSetCxRegistersIndirect, sceAgcDcbSetShRegistersIndirect, sceAgcDcbSetUcRegistersIndirect};
    const std::array sizes{sceAgcDcbSetCxRegistersIndirectGetSize, sceAgcDcbSetShRegistersIndirectGetSize, sceAgcDcbSetUcRegistersIndirectGetSize};
    const std::array setters{sceAgcSetCxRegIndirectPatchSetNumRegisters, sceAgcSetShRegIndirectPatchSetNumRegisters, sceAgcSetUcRegIndirectPatchSetNumRegisters};
    const std::array headers{0xc0039f00u, 0xc0036300u, 0xc0036400u};
    ShaderRegister reg{0x10u, 7};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        Storage storage;
        auto* packet = writers[i](&storage.buffer, &reg, 1);
        const auto original = storage.words;
        check(packet[0] == headers[i] && storage.buffer.cursor_up == packet + 5, "incorrect indirect packet");
        for (const auto count : {0u, 0x3fffu, 2u}) {
            check(sizes[i](count) == 20, "indirect size mismatch");
            check(setters[i](packet, count) == 0 && packet[4] == count, "indirect count was not replaced");
            auto expected = original;
            expected[4] = count;
            check(storage.words == expected, "count setter modified unrelated packet data");
        }
        const auto before = storage.words;
        for (const auto count : {0x4000u, 0xffffffffu, 0xf5f5039cu}) {
            check(sizes[i](count) == 20, "indirect size depends on the count");
            expectFailure([&] { setters[i](packet, count); });
        }
        expectFailure([&] { setters[i](nullptr, 0); });
        expectFailure([&] { setters[(i + 1) % setters.size()](packet, 0); });
        check(storage.words == before, "invalid count setter modified packet");
        for (const auto field : {0u, 3u, 4u}) {
            storage.words = before;
            packet[field] = field == 0 ? headers[i] ^ 0x10000u : 0xffffffffu;
            const auto malformed = storage.words;
            expectFailure([&] { setters[i](packet, 1); });
            check(storage.words == malformed, "setter modified malformed packet");
        }
    }
}

void testIndirectPlaceholder() {
    const std::array writers{sceAgcDcbSetCxRegistersIndirect, sceAgcDcbSetShRegistersIndirect, sceAgcDcbSetUcRegistersIndirect};
    const std::array addressSetters{sceAgcSetCxRegIndirectPatchSetAddress, sceAgcSetShRegIndirectPatchSetAddress, sceAgcSetUcRegIndirectPatchSetAddress};
    const std::array countSetters{sceAgcSetCxRegIndirectPatchSetNumRegisters, sceAgcSetShRegIndirectPatchSetNumRegisters, sceAgcSetUcRegIndirectPatchSetNumRegisters};
    const std::array headers{0xc0039f00u, 0xc0036300u, 0xc0036400u};
    const std::array<ShaderRegister, 2> registers{{{0x10u, 7}, {0x11u, 8}}};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        Storage storage;
        auto* packet = writers[i](&storage.buffer, nullptr, 0);
        check(packet[0] == headers[i] && packet[1] == 0 && packet[2] == 0 && packet[3] == 0x80000000u && packet[4] == 0, "placeholder packet mismatch");
        check(storage.buffer.cursor_up == packet + 5, "placeholder cursor mismatch");
        const auto before = storage.words;
        expectFailure([&] { writers[i](&storage.buffer, nullptr, 1); });
        check(storage.words == before && storage.buffer.cursor_up == packet + 5, "null register list with a count modified the buffer");
        check(addressSetters[i](packet, registers.data()) == 0 && countSetters[i](packet, 2) == 0, "placeholder was not patched");
        const auto address = reinterpret_cast<std::uintptr_t>(registers.data());
        check(packet[1] == static_cast<std::uint32_t>(address) && packet[2] == static_cast<std::uint32_t>(address >> 32u) && packet[4] == 2, "patched placeholder mismatch");
    }
}

void testIndirectConsoleArguments() {
    const std::array writers{sceAgcDcbSetCxRegistersIndirect, sceAgcDcbSetShRegistersIndirect, sceAgcDcbSetUcRegistersIndirect};
    const std::array headers{0xc0039f00u, 0xc0036300u, 0xc0036400u};
    struct Case {
        std::uintptr_t address;
        std::uint32_t count;
        std::array<std::uint32_t, 4> words;
    };
    const std::array<Case, 3> cases{{
        {0x11111111u, 0x22222222u, {0x11111110u, 0u, 0x80000000u, 0x2222u}},
        {1u, 2u, {0u, 0u, 0x80000000u, 2u}},
        {0x1111111122222222ull, 0x44444444u, {0x22222220u, 0x11111111u, 0x80000000u, 0x444u}},
    }};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        for (const auto& item : cases) {
            Storage storage;
            const auto* packet = writers[i](&storage.buffer, reinterpret_cast<const volatile ShaderRegister*>(item.address), item.count);
            check(packet == storage.words.data() && packet[0] == headers[i] && std::equal(item.words.begin(), item.words.end(), packet + 1), "indirect register packet does not match the console's");
            check(storage.buffer.cursor_up == storage.words.data() + 5, "indirect register cursor mismatch");
        }
    }
}

void testIndirectOutOfRange() {
    const std::array writers{sceAgcDcbSetCxRegistersIndirect, sceAgcDcbSetShRegistersIndirect, sceAgcDcbSetUcRegistersIndirect};
    const std::array headers{0xc0039f00u, 0xc0036300u, 0xc0036400u};
    const std::array<std::uint64_t, 3> addresses{0x11111111u, 1u, 0x1111111122222222u};
    const std::array<std::uint32_t, 3> counts{0x22222222u, 2u, 0x44444444u};
    const std::array<std::uint32_t, 3> encodedLow{0x11111110u, 0u, 0x22222220u};
    const std::array<std::uint32_t, 3> encodedHigh{0u, 0u, 0x11111111u};
    const std::array<std::uint32_t, 3> encodedCounts{0x2222u, 2u, 0x444u};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        for (std::size_t c = 0; c < addresses.size(); ++c) {
            Storage storage;
            storage.words.fill(0xabcdef01u);
            const auto* regs = reinterpret_cast<const volatile ShaderRegister*>(addresses[c]);
            auto* packet = writers[i](&storage.buffer, regs, counts[c]);
            const std::array expected{headers[i], encodedLow[c], encodedHigh[c], 0x80000000u, encodedCounts[c]};
            check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet), "out-of-range indirect registers were not encoded as the console encodes them");
            check(storage.buffer.cursor_up == packet + 5 && packet[5] == 0xabcdef01u, "out-of-range indirect packet size mismatch");
        }
    }
}

void testDirectList() {
    constexpr std::uint32_t sentinel = 0xabcdef01u;
    constexpr std::uint32_t wordSize = sizeof(std::uint32_t);
    const std::array writers{sceAgcCbSetShRegistersDirect, sceAgcCbSetUcRegistersDirect};
    const std::array sizes{sceAgcCbSetShRegistersDirectGetSize, sceAgcCbSetUcRegistersDirectGetSize};
    const std::array opcodes{0x7600u, 0x7900u};
    const std::array<ShaderRegister, 4> scattered{{{0x12u, 1}, {0x11u, 2}, {0x20u, 3}, {0xffffu, 4}}};
    const std::array<ShaderRegister, 4> adjacent{{{0x10u, 5}, {0x11u, 6}, {0x12u, 7}, {0x13u, 8}}};
    const std::array<ShaderRegister, 4> paired{{{0x10u, 5}, {0x11u, 6}, {0x20u, 7}, {0x21u, 8}}};
    for (std::size_t i = 0; i < writers.size(); ++i) {
        const auto single = 0xc0010000u | opcodes[i];
        for (std::uint32_t count = 1; count <= scattered.size(); ++count) {
            const auto words = sizes[i](count) / wordSize;
            Storage storage;
            check(sizes[i](count) % wordSize == 0 && words != 0 && words <= storage.words.size(), "register list size is not a usable word count");
            storage.words.fill(sentinel);
            storage.buffer.cursor_down = storage.buffer.cursor_up + words;
            auto* packet = writers[i](&storage.buffer, scattered.data(), count);
            check(packet == storage.words.data() && storage.buffer.cursor_up == storage.buffer.cursor_down, "separate registers do not fill the queried size");
            for (std::uint32_t reg = 0; reg < count; ++reg) {
                const std::array expected{single, scattered[reg].offset, scattered[reg].value};
                check(std::equal(expected.begin(), expected.end(), packet + reg * expected.size()), "incorrect register list packet");
            }
            check(std::all_of(storage.words.begin() + words, storage.words.end(), [](std::uint32_t word) { return word == sentinel; }), "register list overwrote following words");
            Storage shortStorage;
            shortStorage.buffer.cursor_down = shortStorage.buffer.cursor_up + words - 1u;
            expectFailure([&] { writers[i](&shortStorage.buffer, scattered.data(), count); });
        }
        const auto limit = sizes[i](4) / wordSize;
        Storage merged;
        merged.buffer.cursor_down = merged.buffer.cursor_up + limit;
        const std::array<std::uint32_t, 6> expectedMerged{0xc0040000u | opcodes[i], 0x10u, 5, 6, 7, 8};
        auto* packet = writers[i](&merged.buffer, adjacent.data(), 4);
        check(std::equal(expectedMerged.begin(), expectedMerged.end(), packet) && merged.buffer.cursor_up == packet + expectedMerged.size(), "adjacent registers were not merged into one range");
        Storage split;
        split.buffer.cursor_down = split.buffer.cursor_up + limit;
        const std::array<std::uint32_t, 8> expectedSplit{0xc0020000u | opcodes[i], 0x10u, 5, 6, 0xc0020000u | opcodes[i], 0x20u, 7, 8};
        packet = writers[i](&split.buffer, paired.data(), 4);
        check(std::equal(expectedSplit.begin(), expectedSplit.end(), packet) && split.buffer.cursor_up == packet + expectedSplit.size(), "register pairs were not written as two ranges");
        check(sizes[i](0) == 0, "an empty register list has a size");
        Storage empty;
        empty.words.fill(sentinel);
        check(writers[i](&empty.buffer, nullptr, 0) == empty.words.data() && empty.buffer.cursor_up == empty.words.data() && empty.words.front() == sentinel, "an empty register list wrote a packet");
        expectFailure([&] { writers[i](nullptr, nullptr, 0); });
        check(sizes[i](0x15555555u) == 0xfffffffcu, "largest register list size mismatch");
        for (const auto count : {0x15555556u, 0x40000000u, 0xffffffffu}) {
            expectFailure([&] { sizes[i](count); });
        }
    }
}

struct Grown {
    std::array<std::uint32_t, 24> oldWords{};
    std::array<std::uint32_t, 64> newWords{};
    CommandBuffer buffer{oldWords.data(), oldWords.data() + oldWords.size(), oldWords.data() + oldWords.size(), oldWords.data() + oldWords.size(), nullptr, nullptr, 0};
    std::size_t callbacks = 0;

    static bool APS5_VABI grow(CommandBuffer* buffer, std::uint32_t, void* user) {
        auto* self = static_cast<Grown*>(user);
        ++self->callbacks;
        self->oldWords.fill(0xdeadbeefu);
        buffer->bottom = self->newWords.data();
        buffer->top = self->newWords.data() + self->newWords.size();
        buffer->cursor_up = self->newWords.data();
        buffer->cursor_down = self->newWords.data() + self->newWords.size();
        return true;
    }

    Grown() {
        buffer.callback = &Grown::grow;
        buffer.user_data = this;
    }
};

void testValuesSurviveBufferGrowth() {
    for (const auto writer : {sceAgcCbSetShRegisterRangeDirect, sceAgcCbSetUcRegisterRangeDirect}) {
        Grown grown;
        const std::array<std::uint32_t, 4> values{11, 22, 33, 44};
        std::copy(values.begin(), values.end(), grown.oldWords.begin() + 4);
        auto* packet = writer(&grown.buffer, 0x30u, grown.oldWords.data() + 4, 4);
        check(grown.callbacks == 1 && packet == grown.newWords.data() && grown.buffer.cursor_up == packet + 6, "grown buffer allocation mismatch");
        check(packet[1] == 0x30u && std::equal(values.begin(), values.end(), packet + 2), "register range values were read after the buffer was replaced");
    }
    Grown grown;
    const std::array<ShaderRegister, 3> registers{{{0x40u, 5}, {0x41u, 6}, {0x42u, 7}}};
    std::memcpy(grown.oldWords.data() + 4, registers.data(), sizeof(registers));
    auto* packet = sceAgcCbSetShRegistersDirect(&grown.buffer, reinterpret_cast<const ShaderRegister*>(grown.oldWords.data() + 4), 3);
    const std::array<std::uint32_t, 5> expected{0xc0030000u | 0x7600u, 0x40u, 5, 6, 7};
    check(grown.callbacks == 1 && packet == grown.newWords.data() && std::equal(expected.begin(), expected.end(), packet), "register list values were read after the buffer was replaced");
}

std::vector<std::uint32_t> referenceRuns(std::uint32_t opcode, const std::vector<ShaderRegister>& registers) {
    std::vector<std::uint32_t> words;
    std::size_t index = 0;
    while (index < registers.size()) {
        const auto offset = registers[index].offset;
        std::size_t length = 1;
        while (index + length < registers.size() && registers[index + length].offset == offset + length && length < 0x3fffu) ++length;
        words.push_back(0xc0000000u | (static_cast<std::uint32_t>(length) << 16u) | opcode);
        words.push_back(offset);
        for (std::size_t i = 0; i < length; ++i) words.push_back(registers[index + i].value);
        index += length;
    }
    return words;
}

void testRegisterListRuns() {
    std::uint32_t seed = 12345u;
    const auto next = [&] {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8u;
    };
    const std::array sizes{1u, 2u, 3u, 63u, 64u, 65u, 66u, 127u, 128u, 129u, 200u, 0x3ffeu, 0x3fffu, 0x4000u, 0x4001u, 0x8005u};
    for (const auto count : sizes) {
        for (std::size_t variant = 0; variant < 4; ++variant) {
            std::vector<ShaderRegister> registers;
            std::uint32_t offset = 0x10u;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto step = variant == 0 ? 1u : variant == 1 ? (next() % 4u == 0 ? 2u : 1u) : variant == 2 ? (i % 70u == 69u ? 5u : 1u) : 1u + next() % 3u;
                offset += i == 0 ? 0u : step;
                registers.push_back({offset, next()});
            }
            for (const auto sh : {true, false}) {
                const auto expected = referenceRuns(sh ? 0x7600u : 0x7900u, registers);
                std::vector<std::uint32_t> words(expected.size() + 4, 0xabcdef01u);
                CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
                auto* packet = (sh ? sceAgcCbSetShRegistersDirect : sceAgcCbSetUcRegistersDirect)(&buffer, registers.data(), count);
                check(packet == words.data() && buffer.cursor_up == packet + expected.size(), "register list length mismatch");
                check(std::equal(expected.begin(), expected.end(), packet), "register list contents mismatch");
                check(std::all_of(words.begin() + expected.size(), words.end(), [](std::uint32_t word) { return word == 0xabcdef01u; }), "register list overwrote following words");
            }
        }
    }
    const std::array<ShaderRegister, 3> wide{{{0x1f18110au, 1u}, {0x18110a03u, 2u}, {0x10000u, 3u}}};
    const std::array wideWriters{sceAgcCbSetShRegistersDirect, sceAgcCbSetUcRegistersDirect};
    const std::array wideOpcodes{0x7600u, 0x7900u};
    for (std::size_t i = 0; i < wideWriters.size(); ++i) {
        std::array<std::uint32_t, 16> words{};
        CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
        const auto wideHeader = 0xc0010000u | wideOpcodes[i];
        const std::array<std::uint32_t, 9> wideExpected{wideHeader, 0x110au, 1u, wideHeader, 0x0a03u, 2u, wideHeader, 0u, 3u};
        auto* packet = wideWriters[i](&buffer, wide.data(), static_cast<std::uint32_t>(wide.size()));
        check(packet == words.data() && buffer.cursor_up == packet + wideExpected.size(), "register list with offset bits above 16 allocation mismatch");
        check(std::equal(wideExpected.begin(), wideExpected.end(), packet), "register list offset was not reduced to its low 16 bits as on the console");
    }
}

void testRegisterWritesAtInlineLimits() {
    std::array<std::uint32_t, 200> values{};
    for (std::uint32_t i = 0; i < values.size(); ++i) values[i] = 0x1000u + i;
    for (const auto count : {64u, 65u, 130u}) {
        for (const auto sh : {true, false}) {
            const auto opcode = sh ? 0x7600u : 0x7900u;
            std::vector<std::uint32_t> words(count + 6u, 0xabcdef01u);
            CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
            const auto before = allocations;
            auto* packet = (sh ? sceAgcCbSetShRegisterRangeDirect : sceAgcCbSetUcRegisterRangeDirect)(&buffer, 0x30u, values.data(), count);
            check(count > 64u || allocations == before, "a register range of at most 64 values allocated");
            check(packet == words.data() && buffer.cursor_up == packet + count + 2u, "register range length mismatch");
            check(packet[0] == (0xc0000000u | (count << 16u) | opcode) && packet[1] == 0x30u, "register range header mismatch");
            check(std::equal(values.begin(), values.begin() + count, packet + 2), "register range contents mismatch");
            check(std::all_of(words.begin() + count + 2u, words.end(), [](std::uint32_t word) { return word == 0xabcdef01u; }), "register range overwrote following words");
        }
    }
    for (const auto count : {32u, 33u, 64u, 65u, 130u}) {
        for (const auto contiguous : {true, false}) {
            std::vector<ShaderRegister> registers;
            for (std::uint32_t i = 0; i < count; ++i) registers.push_back({0x20u + i * (contiguous ? 1u : 2u), 0x2000u + i});
            for (const auto sh : {true, false}) {
                const auto expected = referenceRuns(sh ? 0x7600u : 0x7900u, registers);
                std::vector<std::uint32_t> words(expected.size() + 4u, 0xabcdef01u);
                CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
                const auto before = allocations;
                auto* packet = (sh ? sceAgcCbSetShRegistersDirect : sceAgcCbSetUcRegistersDirect)(&buffer, registers.data(), count);
                check(count > 32u || allocations == before, "a register list of at most 32 registers allocated");
                check(packet == words.data() && buffer.cursor_up == packet + expected.size(), "register list length mismatch");
                check(std::equal(expected.begin(), expected.end(), packet), "register list contents mismatch");
                check(std::all_of(words.begin() + expected.size(), words.end(), [](std::uint32_t word) { return word == 0xabcdef01u; }), "register list overwrote following words");
            }
        }
    }
}

void testRegisterWritesDoNotAllocate() {
    std::array<std::uint32_t, 8> values{1, 2, 3, 4, 5, 6, 7, 8};
    std::array<ShaderRegister, 12> registers;
    for (std::uint32_t i = 0; i < registers.size(); ++i) registers[i] = {0x20u + (i < 6 ? i : i + 4u), i};
    std::array<std::uint32_t, 256> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
    const auto measure = [&](const char* message, auto&& write) {
        const auto before = allocations;
        write();
        check(allocations == before, message);
    };
    measure("sceAgcDcbSetCxRegisterDirect allocated", [&] { sceAgcDcbSetCxRegisterDirect(&buffer, {0x10u, 1}); });
    measure("sceAgcDcbSetShRegisterDirect allocated", [&] { sceAgcDcbSetShRegisterDirect(&buffer, {0x10u, 1}); });
    measure("sceAgcDcbSetUcRegisterDirect allocated", [&] { sceAgcDcbSetUcRegisterDirect(&buffer, {0x10u, 1}); });
    measure("sceAgcCbSetShRegisterRangeDirect allocated", [&] { sceAgcCbSetShRegisterRangeDirect(&buffer, 0x30u, values.data(), 8); });
    measure("sceAgcCbSetUcRegisterRangeDirect allocated", [&] { sceAgcCbSetUcRegisterRangeDirect(&buffer, 0x30u, values.data(), 8); });
    measure("sceAgcCbSetShRegistersDirect allocated", [&] { sceAgcCbSetShRegistersDirect(&buffer, registers.data(), 12); });
    measure("sceAgcCbSetUcRegistersDirect allocated", [&] { sceAgcCbSetUcRegistersDirect(&buffer, registers.data(), 12); });
}

}

int main() {
    try {
        testDirect();
        testConfig();
        testDirectConsoleArguments();
        testRangeFromAnyByte();
        testListFromAnyByte();
        testIndirect();
        testIndirectPlaceholder();
        testIndirectConsoleArguments();
        testIndirectOutOfRange();
        testDirectList();
        testValuesSurviveBufferGrowth();
        testRegisterListRuns();
        testRegisterWritesDoNotAllocate();
        testRegisterWritesAtInlineLimits();
        std::puts("AGC register command tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
