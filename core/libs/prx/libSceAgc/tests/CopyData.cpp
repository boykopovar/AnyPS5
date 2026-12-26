#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "prx/libSceAgc/DcbFlow/include/Memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace {

struct Storage {
    std::array<std::uint32_t, 64> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
};

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void testDrawQueueCopy() {
    Storage storage;
    const auto* packet = sceAgcDcbCopyData(&storage.buffer, 2, 1, 0x123456789ab0ull, 5, 2, 0xdeadbeef00000010ull, 1, 1);
    const std::array<std::uint32_t, 6> expected{0xc0044000u, 0x42114102u, 0x10u, 0xdeadbeefu, 0x56789ab0u, 0x1234u};
    check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet), "DCB COPY_DATA packet mismatch");
    check(storage.buffer.cursor_up == storage.words.data() + expected.size(), "DCB COPY_DATA cursor advance mismatch");
    check(sceAgcDcbCopyDataGetSize() == expected.size() * sizeof(std::uint32_t), "DCB COPY_DATA size differs from its packet");
}

void testComputeQueueCopy() {
    Storage storage;
    const auto* packet = sceAgcAcbCopyData(&storage.buffer, 1, 0, 0x1000, 5, 0, 0x1234, 0, 0);
    const std::array<std::uint32_t, 6> expected{0xc0044000u, 0x105u, 0x1234u, 0, 0x1000u, 0};
    check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet), "ACB COPY_DATA packet mismatch");
    check(storage.buffer.cursor_up == storage.words.data() + expected.size(), "ACB COPY_DATA cursor advance mismatch");
    check(sceAgcAcbCopyDataGetSize() == expected.size() * sizeof(std::uint32_t), "ACB COPY_DATA size differs from its packet");
    const auto* wide = sceAgcAcbCopyData(&storage.buffer, 1, 0, 0x1000, 5, 0, 0x100000000ull, 1, 0);
    check(wide == storage.words.data() + expected.size() && wide[1] == 0x10105u && wide[2] == 0 && wide[3] == 1, "ACB 64-bit immediate COPY_DATA packet mismatch");
}

template <typename TWriter>
void expectConsolePacket(TWriter writer, const std::array<std::uint32_t, 5>& body) {
    Storage storage;
    const auto* packet = writer(&storage.buffer);
    check(packet == storage.words.data() && packet[0] == 0xc0044000u, "console COPY_DATA arguments were refused");
    check(std::equal(body.begin(), body.end(), packet + 1), "console COPY_DATA packet mismatch");
    check(storage.buffer.cursor_up == packet + 6, "console COPY_DATA cursor advance mismatch");
}

void testConsoleArguments() {
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcAcbCopyData(buffer, 0x11, 0x22, 0x33333333u, 0x44, 0x55, 0, 1, 0); }, {0x04012104u, 0, 0, 0x33333333u, 0});
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcAcbCopyData(buffer, 1, 2, 3, 4, 5, 0, 1, 0); }, {0x04012104u, 0, 0, 3, 0});
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcAcbCopyData(buffer, 0x22, 0x44, 0, 0, 0, 0, 1, 0); }, {0x00010200u, 0, 0, 0, 0});
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcDcbCopyData(buffer, 0x11, 0x22, 0x33333333u, 0x44, 0x55, 0, 1, 0); }, {0x04012802u, 0, 0, 0x33333333u, 0});
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcDcbCopyData(buffer, 1, 2, 3, 4, 5, 0, 1, 0); }, {0x04012002u, 0, 0, 3, 0});
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcDcbCopyData(buffer, 0x22, 0x44, 0, 0, 0, 0, 1, 0); }, {0x00010100u, 0, 0, 0, 0});
    expectConsolePacket([](CommandBuffer* buffer) { return sceAgcDcbCopyData(buffer, 4, 1, 0x112233445560ull, 10, 2, 0xa1a2a3a4a5a6a7a8ull, 0, 1); }, {0x02104205u, 0xa5a6a7a8u, 0xa1a2a3a4u, 0x33445560u, 0x1122u});
}

struct BitMaskCase {
    std::uint8_t itemSize;
    std::uint8_t writeConfirm;
    std::uint64_t source;
    std::uint32_t acbControl;
    std::uint32_t dcbControl;
};

void testItemSizeAndWriteConfirmKeepOneBit() {
    constexpr std::uint64_t destination = 0x1111222233334444ull;
    constexpr std::uint64_t source = 0x5555666677778888ull;
    const std::array<BitMaskCase, 8> cases{{
        {2, 1, source, 0x04102305u, 0x44102102u},
        {3, 1, source, 0x04112305u, 0x44112102u},
        {0xff, 1, source, 0x04112305u, 0x44112102u},
        {1, 2, source, 0x04012305u, 0x44012102u},
        {1, 3, source, 0x04112305u, 0x44112102u},
        {1, 0xff, source, 0x04112305u, 0x44112102u},
        {0, 1, source, 0x04102305u, 0x44102102u},
        {0, 1, 0x100000001ull, 0x04102305u, 0x44102102u},
    }};
    for (const auto& item : cases) {
        const std::array<std::uint32_t, 4> body{static_cast<std::uint32_t>(item.source), static_cast<std::uint32_t>(item.source >> 32u), static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u)};
        expectConsolePacket([&](CommandBuffer* buffer) { return sceAgcAcbCopyData(buffer, 3, 2, destination, 5, 1, item.source, item.itemSize, item.writeConfirm); }, {item.acbControl, body[0], body[1], body[2], body[3]});
        expectConsolePacket([&](CommandBuffer* buffer) { return sceAgcDcbCopyData(buffer, 3, 2, destination, 5, 1, item.source, item.itemSize, item.writeConfirm); }, {item.dcbControl, body[0], body[1], body[2], body[3]});
    }
}

void testWriteDataSize() {
    Storage storage;
    const std::array<std::uint32_t, 3> payload{1, 2, 3};
    const auto* packet = sceAgcDcbWriteData(&storage.buffer, 2, 0, 0x2000, payload.data(), static_cast<std::uint32_t>(payload.size()), 1, 0);
    const std::array<std::uint32_t, 7> expected{0xc0053700u, 0x10100u, 0x2000u, 0, 1, 2, 3};
    check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet), "DCB WRITE_DATA packet mismatch");
    check(sceAgcDcbWriteDataGetSize(static_cast<std::uint32_t>(payload.size())) == expected.size() * sizeof(std::uint32_t), "DCB WRITE_DATA size differs from its packet");
    check(sceAgcDcbWriteDataGetSize(1) == 20 && sceAgcDcbWriteDataGetSize(0x3ffd) == 0x3ffd * 4 + 16, "DCB WRITE_DATA size is not four header words plus the payload");
}

struct WriteDataCase {
    std::uint8_t destination;
    std::uint8_t cachePolicy;
    std::uint64_t address;
    std::uint32_t count;
    std::uint8_t increment;
    std::uint8_t writeConfirm;
    std::uint32_t control;
    std::uint32_t addressLow;
};

template <typename TWriter>
void expectConsoleWrites(TWriter writer, const std::array<WriteDataCase, 4>& cases) {
    const std::array<std::uint32_t, 3> payload{0x04030201u, 0x14131211u, 0x24232221u};
    for (const auto& item : cases) {
        Storage storage;
        const auto* packet = writer(&storage.buffer, item.destination, item.cachePolicy, item.address, payload.data(), item.count, item.increment, item.writeConfirm);
        check(packet == storage.words.data() && packet[0] == (0xc0003700u | ((item.count + 2u) << 16u)), "console WRITE_DATA arguments were refused");
        check(packet[1] == item.control && packet[2] == item.addressLow && packet[3] == static_cast<std::uint32_t>(item.address >> 32u), "console WRITE_DATA packet mismatch");
        check(std::equal(payload.begin(), payload.begin() + item.count, packet + 4) && storage.buffer.cursor_up == packet + item.count + 4u, "console WRITE_DATA payload mismatch");
    }
}

void testWriteDataConsoleArguments() {
    expectConsoleWrites(sceAgcDcbWriteData, {{
        {0xa, 1, 0x112233445560ull, 3, 0xff, 0xff, 0x02110500u, 0x33445560u},
        {0xff, 0xff, 0x112233445560ull, 3, 0, 0, 0x46000f00u, 0x33445560u},
        {0xa, 1, 0x11223344556full, 3, 0, 0, 0x02000500u, 0x3344556cu},
        {0, 0, 0x2000u, 1, 0, 1, 0, 0x2000u},
    }});
    expectConsoleWrites(sceAgcAcbWriteData, {{
        {5, 1, 0x112233445560ull, 3, 0xff, 0xff, 0x02110500u, 0x33445560u},
        {0xff, 0xff, 0x112233445560ull, 3, 0, 0, 0x06000f00u, 0x33445560u},
        {5, 1, 0x11223344556full, 3, 0, 0, 0x02000500u, 0x3344556fu},
        {0, 0, 0x2000u, 1, 0, 1, 0, 0x2000u},
    }});
}

struct LargeStorage {
    std::array<std::uint32_t, 256> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
};

bool APS5_VABI clobberAndMove(CommandBuffer* buffer, std::uint32_t, void* userData) {
    auto& spare = *static_cast<LargeStorage*>(userData);
    std::fill(buffer->bottom, buffer->top, 0xdeadbeefu);
    buffer->bottom = spare.words.data();
    buffer->top = spare.words.data() + spare.words.size();
    buffer->cursor_up = buffer->bottom;
    buffer->cursor_down = buffer->top;
    return true;
}

void testWriteDataReadsPayloadBeforeCallback() {
    for (const auto writer : {sceAgcDcbWriteData, sceAgcAcbWriteData}) {
        for (const std::uint32_t count : {4u, 64u, 65u, 100u}) {
            LargeStorage full;
            LargeStorage spare;
            for (std::uint32_t i = 0; i < count; ++i) full.words[i] = 0x1000u + i;
            full.buffer.cursor_up = full.words.data() + count;
            full.buffer.cursor_down = full.buffer.cursor_up + 1;
            full.buffer.callback = clobberAndMove;
            full.buffer.user_data = &spare;
            const auto* packet = writer(&full.buffer, 5, 0, 0x2000, full.words.data(), count, 1, 0);
            check(packet == spare.words.data() && packet[0] == (0xc0003700u | ((count + 2u) << 16u)) && packet[2] == 0x2000u, "WRITE_DATA header mismatch after the allocation callback");
            for (std::uint32_t i = 0; i < count; ++i) check(packet[4 + i] == 0x1000u + i, "WRITE_DATA payload was not read before the allocation callback");
            check(full.buffer.cursor_up == packet + count + 4u, "WRITE_DATA cursor mismatch after the allocation callback");
        }
    }
}

}

int main() {
    try {
        testDrawQueueCopy();
        testComputeQueueCopy();
        testConsoleArguments();
        testItemSizeAndWriteConfirmKeepOneBit();
        testWriteDataSize();
        testWriteDataConsoleArguments();
        testWriteDataReadsPayloadBeforeCallback();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
