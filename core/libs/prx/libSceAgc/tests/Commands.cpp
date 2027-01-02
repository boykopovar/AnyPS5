#include "prx/libSceAgc/include/Agc.hpp"
#include "prx/libSceAgcDriver/Resource/include/Registration.hpp"
#include "prx/libSceAgc/Cb/include/Branch.hpp"
#include "prx/libSceAgc/Cb/include/Sync.hpp"
#include "prx/libSceAgc/Patch/include/Branch.hpp"
#include "prx/libSceAgc/Patch/include/Dma.hpp"
#include "prx/libSceAgc/Patch/include/Rewind.hpp"
#include "prx/libSceAgc/Patch/include/WaitRegMem.hpp"
#include "prx/libSceAgc/Predication/include/Predication.hpp"
#include "prx/libSceAgc/Patch/include/IndirectRegisters.hpp"
#include "prx/libSceAgc/Patch/include/Nop.hpp"
#include "prx/libSceAgc/Patch/include/QueueEndOfPipeAction.hpp"
#include "prx/libSceAgc/Misc/include/Suspend.hpp"
#include "prx/libSceAgc/Misc/include/RegisterDefaults.hpp"
#include "prx/libSceAgc/Patch/include/Jump.hpp"
#include "prx/libSceAgc/Misc/include/PacketInfo.hpp"
#include "prx/libSceAgc/Misc/include/Debug.hpp"
#include "prx/libSceAgc/DcbState/include/Registers.hpp"
#include "prx/libSceAgc/DcbState/include/Workload.hpp"
#include "prx/libSceAgc/DcbState/include/Marker.hpp"
#include "prx/libSceAgc/DcbState/include/Init.hpp"
#include "prx/libSceAgc/DcbState/include/Display.hpp"
#include "prx/libSceAgc/DcbState/include/ContextState.hpp"
#include "prx/libSceAgc/DcbFlow/include/Sync.hpp"
#include "prx/libSceAgc/DcbFlow/include/Memory.hpp"
#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/DcbFlow/include/Control.hpp"
#include "prx/libSceAgc/DcbDraw/include/Instancing.hpp"
#include "prx/libSceAgc/Acb/include/Dispatch.hpp"
#include "prx/libSceAgc/Cb/include/Dispatch.hpp"
#include "prx/libSceAgc/DcbFlow/include/Dispatch.hpp"
#include "prx/libSceAgc/DcbDraw/include/IndexBuffer.hpp"
#include "prx/libSceAgc/DcbDraw/include/DrawIndexed.hpp"
#include "prx/libSceAgc/DcbDraw/include/DrawNonIndexed.hpp"
#include "prx/libSceAgc/DcbDraw/include/Stats.hpp"
#include "prx/libSceAgc/Cb/include/Registers.hpp"
#include "prx/libSceAgc/Acb/include/Control.hpp"
#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "prx/libSceAgc/Command/include/Memory.hpp"
#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/DcbFlow/include/Memory.hpp"
#include "prx/libSceAgc/Command/include/RegisterDefaults.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <array>
#include <initializer_list>
#include <tuple>
#include <cstdio>
#include <stdexcept>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <map>
#include <utility>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename TAction>
void expectFailure(TAction action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        check(error.what()[0] != '\0', "empty exception message");
        return;
    }
    throw std::runtime_error("expected an exception");
}

class StubOutput final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return nullptr; }
    void Fail(std::exception_ptr) noexcept override {}
};

void registerOutputs(const std::shared_ptr<AgcDriver::IVideoOutput>& output) {
    for (const std::uint32_t handle : {1u, 7u, 0xfedcba98u}) AgcDriverRegisterVideoOutput_nid_postfix(handle, output);
}

void unregisterOutputs(const std::shared_ptr<AgcDriver::IVideoOutput>& output) {
    for (const std::uint32_t handle : {1u, 7u, 0xfedcba98u}) AgcDriverUnregisterVideoOutput_nid_postfix(handle, output);
}

struct Storage {
    std::array<std::uint32_t, 64> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};
};

bool APS5_VABI grow(CommandBuffer* buffer, std::uint32_t count, void* userData) {
    auto& storage = *static_cast<Storage*>(userData);
    check(count == 5, "incorrect callback allocation including reserved words");
    buffer->bottom = storage.words.data();
    buffer->top = storage.words.data() + storage.words.size();
    buffer->cursor_up = buffer->bottom;
    buffer->cursor_down = buffer->top;
    return true;
}

bool APS5_VABI growReserved(CommandBuffer* buffer, std::uint32_t count, void* userData) {
    auto& storage = *static_cast<Storage*>(userData);
    check(count == 5 + 4, "incorrect callback allocation including reserved words");
    buffer->bottom = storage.words.data();
    buffer->top = storage.words.data() + storage.words.size();
    buffer->cursor_up = buffer->bottom;
    buffer->cursor_down = buffer->top;
    return true;
}

struct ConcurrentGrowth {
    std::array<std::uint32_t, 64> words{};
    std::atomic<int> inside{0};
    std::atomic<int> most{0};
    std::atomic<int> calls{0};
    std::atomic<bool> entered{false};
};

bool APS5_VABI growConcurrent(CommandBuffer* buffer, std::uint32_t, void* userData) {
    auto& growth = *static_cast<ConcurrentGrowth*>(userData);
    const int now = ++growth.inside;
    int seen = growth.most.load();
    while (now > seen && !growth.most.compare_exchange_weak(seen, now)) {}
    if (++growth.calls == 1) {
        growth.entered = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    buffer->bottom = growth.words.data();
    buffer->top = growth.words.data() + growth.words.size();
    buffer->cursor_up = buffer->bottom;
    buffer->cursor_down = buffer->top;
    --growth.inside;
    return true;
}

void testReserveGrowthLock() {
    ConcurrentGrowth growth;
    CommandBuffer buffer{nullptr, nullptr, nullptr, nullptr, growConcurrent, &growth, 0};
    std::thread reserving([&] { Agc::Command::Reserve(&buffer, 4, __func__); });
    while (!growth.entered) std::this_thread::yield();
    Agc::Command::Allocate(&buffer, 4, __func__);
    reserving.join();
    check(growth.most == 1, "a command buffer grew in two threads at once");
    check(growth.calls == 1, "a command buffer grown by Reserve was grown again by a waiting Allocate");
}

void testResetGrowthLock() {
    ConcurrentGrowth growth;
    CommandBuffer buffer{nullptr, nullptr, nullptr, nullptr, growConcurrent, &growth, 0};
    std::thread reserving([&] { Agc::Command::Reserve(&buffer, 4, __func__); });
    while (!growth.entered) std::this_thread::yield();
    const auto* reset = sceAgcAcbResetQueue(&buffer, 0x40, 0);
    reserving.join();
    check(growth.most == 1 && growth.calls == 1, "queue reset did not share the allocator growth lock");
    check(reset == growth.words.data() && buffer.cursor_up == reset + 15, "waiting reset did not write a complete packet sequence");

    ConcurrentGrowth resetGrowth;
    CommandBuffer growingReset{nullptr, nullptr, nullptr, nullptr, growConcurrent, &resetGrowth, 0};
    std::uint32_t* firstPacket = nullptr;
    std::thread resetting([&] { firstPacket = sceAgcAcbResetQueue(&growingReset, 0x40, 0); });
    while (!resetGrowth.entered) std::this_thread::yield();
    const auto* nextPacket = Agc::Command::Allocate(&growingReset, 4, __func__);
    resetting.join();
    check(resetGrowth.most == 1 && resetGrowth.calls == 1, "allocation did not wait for queue reset growth");
    check(firstPacket == resetGrowth.words.data() && nextPacket == firstPacket + 15, "allocation split the reset packet sequence");
}

void testPackets() {
    Storage storage;
    sceAgcDcbResetQueue(&storage.buffer, 0, 3);
    sceAgcDcbDrawIndexAuto(&storage.buffer, 17, 0);
    const std::array<std::uint32_t, 5> expected{0xc0001200u, 3, 0xc0012d00u, 17, 2};
    check(std::equal(expected.begin(), expected.end(), storage.words.begin()), "reset or draw packet mismatch");
    check(storage.buffer.cursor_up == storage.words.data() + expected.size(), "incorrect packet cursor advance");
    const auto before = storage.words;
    expectFailure([&] { sceAgcDcbResetQueue(&storage.buffer, 0, 16); });
    check(storage.words == before, "invalid reset modified packet memory");
    Storage destination;
    CommandBuffer empty{nullptr, nullptr, nullptr, nullptr, grow, &destination, 0};
    Agc::Command::Emit(&empty, 0x15u, {1, 1, 1, 0x41u}, __func__);
    check(empty.cursor_up == destination.words.data() + 5, "guest ABI allocation callback failed");
    Storage reservedDestination;
    CommandBuffer reserved{nullptr, nullptr, nullptr, nullptr, growReserved, &reservedDestination, 4};
    Agc::Command::Emit(&reserved, 0x15u, {1, 1, 1, 0x41u}, __func__);
    check(reserved.cursor_up == reservedDestination.words.data() + 5, "buffer with less room than its reserved words did not grow");
    Storage exhausted;
    exhausted.buffer.cursor_down = exhausted.words.data() + 2;
    expectFailure([&] { Agc::Command::WriteNop(&exhausted.buffer, 3, __func__); });
    check(exhausted.buffer.cursor_up == exhausted.words.data(), "failed allocation advanced cursor");
    std::array<std::uint32_t, 8> scratch{};
    CommandBuffer noDown{scratch.data(), scratch.data() + scratch.size(), scratch.data(), nullptr, nullptr, nullptr, 0};
    Agc::Command::WriteNop(&noDown, 6, __func__);
    check(noDown.cursor_up == scratch.data() + 6, "buffer without a down cursor did not use its top as the limit");
    expectFailure([&] { Agc::Command::WriteNop(&noDown, 3, __func__); });
    check(noDown.cursor_up == scratch.data() + 6, "allocation past the top of a buffer without a down cursor advanced its cursor");
}

void testNop() {
    Storage storage;
    storage.words.fill(0xdeadbeefu);
    auto* single = sceAgcCbNop_nid_postfix(&storage.buffer, 1);
    auto* pair = sceAgcCbNop_nid_postfix(&storage.buffer, 2);
    auto* triple = sceAgcCbNop_nid_postfix(&storage.buffer, 3);
    const std::array<std::uint32_t, 7> expected{0xffff1000u, 0xc0001000u, 0, 0xc0011000u, 0, 0, 0xdeadbeefu};
    check(single == storage.words.data() && pair == single + 1 && triple == pair + 2, "incorrect NOP placement");
    check(std::equal(expected.begin(), expected.end(), storage.words.begin()), "incorrect NOP packet");
    check(storage.buffer.cursor_up == storage.words.data() + 6, "incorrect NOP cursor advance");
    check(sceAgcCbNop_nid_postfix(&storage.buffer, 0) == nullptr, "an empty NOP did not return null");
    expectFailure([&] { sceAgcCbNop_nid_postfix(&storage.buffer, 0x4002u); });
    check(storage.buffer.cursor_up == storage.words.data() + 6, "invalid NOP advanced the cursor");

    auto* packet = storage.words.data() + 8;
    const auto* savedCursor = storage.buffer.cursor_up;
    for (const auto header : {0xffff1000u, 0xffff1001u, 0xc0001200u, 0xc0001201u, 0xc0012d00u, 0xc0023f01u, 0xc0032200u, 0xc0043701u, 0xc004105cu, 0xfffe2200u, 0xfffe2201u}) {
        *packet = header;
        packet[1] = 0x68750777u;
        const auto dwords = sceAgcGetPacketSize(packet);
        auto expectedWords = storage.words;
        expectedWords[8] = (dwords == 1u ? 0xffff1000u : Agc::Command::Header(0x10u, dwords)) | (header & 1u);
        if (dwords > 1u) {
            expectedWords[9] = 0u;
        }
        check(sceAgcSetNop(packet) == 0, "in-place NOP returned an error");
        check(sceAgcGetPacketSize(packet) == dwords && storage.words == expectedWords, "in-place NOP changed packet size or payload");
        check(storage.buffer.cursor_up == savedCursor, "in-place NOP advanced the cursor");
    }

    for (const auto emitCondExec : {sceAgcDcbCondExec, sceAgcAcbCondExec}) {
        for (const auto address : {std::uintptr_t{0x1068740000ull}, std::uintptr_t{0x1068750000ull}, std::uintptr_t{0x106875fffcull}, std::uintptr_t{0x1068760000ull}}) {
            Storage condStorage;
            condStorage.words.fill(0xa5a5a5a5u);
            const auto* condition = reinterpret_cast<const volatile std::uint32_t*>(address);
            auto* condExec = emitCondExec(&condStorage.buffer, condition, 0);
            const auto* end = condStorage.buffer.cursor_up;
            auto* after = sceAgcDcbClearState(&condStorage.buffer, 2);
            const auto* finalCursor = condStorage.buffer.cursor_up;
            auto expectedCond = condStorage.words;
            expectedCond[0] = 0xc0031000u;
            expectedCond[1] = 0u;
            const auto setNopWithTrailingRegister = reinterpret_cast<int (APS5_VABI*)(std::uint32_t*, const std::uint32_t*)>(sceAgcSetNop);
            check(condExec[0] == 0xc0032200u && condExec[1] == static_cast<std::uint32_t>(address) && end == condExec + 5 && after == condExec + 5, "unexpected empty COND_EXEC layout");
            check(setNopWithTrailingRegister(condExec, end) == 0, "empty COND_EXEC in-place NOP failed");
            check(sceAgcGetPacketSize(condExec) == 5 && condStorage.words == expectedCond && condStorage.buffer.cursor_up == finalCursor,
                "empty COND_EXEC in-place NOP has unexpected contents, size or cursor");
        }
    }

    for (const auto invalidHeader : {0u, 0x40001000u, 0x80000000u, 0xffff2200u, 0xffff2201u, 0xffff1002u}) {
        *packet = invalidHeader;
        const auto before = storage.words;
        expectFailure([&] { sceAgcSetNop(packet); });
        check(storage.words == before && storage.buffer.cursor_up == savedCursor, "rejected in-place NOP modified packet memory");
    }
    expectFailure([] { sceAgcSetNop(nullptr); });
    expectFailure([&] { sceAgcSetNop(reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(packet) + 1)); });
    expectFailure([] { sceAgcSetNop(reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10})); });
    static const std::array<std::uint32_t, 2> readOnlyPacket{0xc0032200u, 0x68750000u};
    expectFailure([] { sceAgcSetNop(const_cast<std::uint32_t*>(readOnlyPacket.data())); });
    check(readOnlyPacket[0] == 0xc0032200u && readOnlyPacket[1] == 0x68750000u, "in-place NOP modified a read-only packet");
}

void testClearState() {
    Storage storage;
    storage.words.fill(0xdeadbeefu);
    for (std::uint32_t command = 0; command <= 0xfu; ++command) {
        auto* packet = sceAgcDcbClearState(&storage.buffer, command);
        check(packet == storage.words.data() + command * 2 && packet[0] == 0xc0001200u && packet[1] == command, "incorrect CLEAR_STATE packet");
    }
    auto* maskedZero = sceAgcDcbClearState(&storage.buffer, 0x10u);
    check(maskedZero == storage.words.data() + 32 && maskedZero[0] == 0xc0001200u && maskedZero[1] == 0, "CLEAR_STATE did not mask the command to four bits");
    auto* maskedF = sceAgcDcbClearState(&storage.buffer, 0xffffffffu);
    check(maskedF == storage.words.data() + 34 && maskedF[0] == 0xc0001200u && maskedF[1] == 0xfu, "CLEAR_STATE did not mask the command to four bits");
    check(storage.buffer.cursor_up == storage.words.data() + 36 && storage.words[36] == 0xdeadbeefu, "incorrect CLEAR_STATE cursor advance");
    const auto before = storage.words;
    expectFailure([] { sceAgcDcbClearState(nullptr, 0); });
    check(storage.words == before && storage.buffer.cursor_up == storage.words.data() + 36, "invalid CLEAR_STATE modified the buffer");
}

struct ContextGrowth {
    Storage destination;
    std::uint32_t* expectedCursor;
    std::uint32_t expectedCount;
    std::uint32_t calls = 0;
    bool success = true;
};

bool APS5_VABI growContext(CommandBuffer* buffer, std::uint32_t count, void* userData) {
    auto& growth = *static_cast<ContextGrowth*>(userData);
    check(++growth.calls == 1, "unexpected repeated context allocation callback");
    check(buffer->cursor_up == growth.expectedCursor, "context callback at wrong packet boundary");
    check(count == growth.expectedCount, "incorrect context reservation size");
    if (!growth.success) {
        return false;
    }
    buffer->bottom = growth.destination.buffer.bottom;
    buffer->top = growth.destination.buffer.top;
    buffer->cursor_up = growth.destination.buffer.cursor_up;
    buffer->cursor_down = growth.destination.buffer.cursor_down;
    return true;
}

void testIndexedIndirectDraws() {
    Storage storage;
    const auto* single = sceAgcDcbDrawIndexIndirect(&storage.buffer, 0x40, 0);
    const std::array<std::uint32_t, 5> expectedSingle{0xc0032500u, 0x40, 0x280, 0x280, 0};
    check(single == storage.words.data() && std::equal(expectedSingle.begin(), expectedSingle.end(), single), "indexed indirect draw packet mismatch");
    alignas(4) std::uint32_t count = 0;
    const auto* multi = sceAgcDcbDrawIndexIndirectMulti(&storage.buffer, 0x80, 1, 8, &count, 20, 0);
    const auto address = reinterpret_cast<std::uintptr_t>(&count);
    const std::array<std::uint32_t, 16> expectedMulti{0xc0017904u, 0x342, 0xc6000005u, 0xc0083800u, 0x80, 0x280, 0x280, 0x40000280u, 8, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 20, 0, 0xc0017904u, 0x342, 0xc6000000u};
    check(multi == storage.words.data() + expectedSingle.size() && std::equal(expectedMulti.begin(), expectedMulti.end(), multi), "indexed indirect multi draw packet mismatch");
    check(storage.buffer.cursor_up == storage.words.data() + expectedSingle.size() + expectedMulti.size(), "incorrect indexed indirect cursor advance");
    check(sceAgcDcbDrawIndexIndirectMultiGetSize() == expectedMulti.size() * sizeof(std::uint32_t), "indexed indirect multi draw size differs from its packets");
    Storage console;
    const auto* unaligned = sceAgcDcbDrawIndexIndirect(&console.buffer, 0x22222222u, 0x3333333344444444ull);
    const std::array<std::uint32_t, 5> expectedUnaligned{0xc0032500u, 0x22222222u, 0x280, 0x94, 0};
    check(unaligned == console.words.data() && std::equal(expectedUnaligned.begin(), expectedUnaligned.end(), unaligned), "indexed indirect draw did not encode an unaligned offset and high modifier bits as the console does");
    const auto* modifierBitOne = sceAgcDcbDrawIndexIndirect(&console.buffer, 0x11111111u, 0x22222222ull);
    const std::array<std::uint32_t, 5> expectedModifierBitOne{0xc0032500u, 0x11111111u, 0x00940280u, 0x10000280u, 0};
    check(modifierBitOne == console.words.data() + expectedUnaligned.size() && std::equal(expectedModifierBitOne.begin(), expectedModifierBitOne.end(), modifierBitOne), "indexed indirect draw did not write the modifier bit 1 start-index register and enable as the console does");
    const auto* startRegisterZero = sceAgcDcbDrawIndexIndirect(&console.buffer, 1, 2);
    const std::array<std::uint32_t, 5> expectedStartRegisterZero{0xc0032500u, 1, 0x008c0280u, 0x10000280u, 0};
    check(startRegisterZero == console.words.data() + expectedUnaligned.size() + expectedModifierBitOne.size() && std::equal(expectedStartRegisterZero.begin(), expectedStartRegisterZero.end(), startRegisterZero), "indexed indirect draw did not name the base start-index register for a modifier bit 1 without register bits");
    const auto before = storage.words;
    expectFailure([&] { sceAgcDcbDrawIndexIndirectMulti(&storage.buffer, 0, 1, 8, nullptr, 20, 0); });
    check(storage.words == before, "invalid indexed indirect draw modified packet memory");
}

void testMeasuredMultiDraws() {
    struct Case {
        std::uint32_t offset;
        std::uint32_t selector;
        std::uint32_t count;
        std::uintptr_t address;
        std::uint32_t stride;
    };
    const std::array<Case, 3> cases{{{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u, 0x55555555u}, {1, 2, 3, 4, 5}, {0x22222222u, 0x44444444u, 0, 0, 0}}};
    for (const auto& item : cases) {
        const auto* address = reinterpret_cast<const volatile void*>(item.address);
        Storage indexed;
        const auto* indexedPacket = sceAgcDcbDrawIndexIndirectMulti(&indexed.buffer, item.offset, item.selector, item.count, address, item.stride, 0);
        const std::array<std::uint32_t, 16> expectedIndexed{0xc0017904u, 0x342u, 0xc6000005u, 0xc0083800u, item.offset, 0x280u, 0x280u, 0x280u, item.count, static_cast<std::uint32_t>(item.address), 0u, item.stride, 0u, 0xc0017904u, 0x342u, 0xc6000000u};
        check(indexedPacket == indexed.words.data() && std::equal(expectedIndexed.begin(), expectedIndexed.end(), indexedPacket), "indexed indirect multi draw differs from the console's packet");
        Storage plain;
        const auto* plainPacket = sceAgcDcbDrawIndirectMulti(&plain.buffer, item.offset, item.selector, item.count, address, item.stride, 0);
        const std::array<std::uint32_t, 16> expectedPlain{0xc0017904u, 0x342u, 0xc6000008u, 0xc0082c00u, item.offset, 0x280u, 0x280u, 0x280u, item.count, static_cast<std::uint32_t>(item.address), 0u, item.stride, 2u, 0xc0017904u, 0x342u, 0xc6000000u};
        check(plainPacket == plain.words.data() && std::equal(expectedPlain.begin(), expectedPlain.end(), plainPacket), "indirect multi draw differs from the console's packet");
    }
    Storage refused;
    const auto before = refused.words;
    expectFailure([&] { sceAgcDcbDrawIndirectMulti(&refused.buffer, 0, 1, 8, nullptr, 16, 0); });
    check(refused.words == before && refused.buffer.cursor_up == refused.words.data(), "refused indirect multi draw modified the buffer");
}

void testMultiDrawStartIndex() {
    struct Case {
        std::uint64_t modifier;
        std::uint32_t vertexAndStart;
        std::uint32_t instance;
        std::uint32_t control;
    };
    const auto* count = reinterpret_cast<const volatile void*>(std::uintptr_t{0x200014800u});
    const auto packet = [&](std::uint32_t opcode, std::uint32_t tag, const Case& item, std::uint32_t initiator) {
        return std::array<std::uint32_t, 16>{0xc0017904u, 0x342u, tag, 0xc0080000u | (opcode << 8u), 0x100u, item.vertexAndStart, item.instance, item.control, 7u, 0x14800u, 2u, 0x10u, initiator, 0xc0017904u, 0x342u, 0xc6000000u};
    };
    for (const auto& item : std::array<Case, 6>{{{0, 0x280u, 0x280u, 0x280u}, {1, 0x8cu, 0x280u, 0x280u}, {2, 0x008c0280u, 0x280u, 0x10000280u}, {3, 0x008c008cu, 0x280u, 0x10000280u}, {4, 0x280u, 0x8cu, 0x280u}, {8, 0x280u, 0x280u, 0x8000008cu}}}) {
        Storage storage;
        const auto expected = packet(0x38u, 0xc6000005u, item, 0);
        const auto* built = sceAgcDcbDrawIndexIndirectMulti(&storage.buffer, 0x100, 0x22222222u, 7, count, 0x10, item.modifier);
        check(built == storage.words.data() && std::equal(expected.begin(), expected.end(), built), ("indexed indirect multi draw with modifier " + std::to_string(item.modifier) + " differs from the console's packet").c_str());
    }
    for (const auto& item : std::array<Case, 4>{{{2, 0x280u, 0x280u, 0x280u}, {3, 0x8cu, 0x280u, 0x280u}, {4, 0x280u, 0x8cu, 0x280u}, {8, 0x280u, 0x280u, 0x8000008cu}}}) {
        Storage storage;
        const auto expected = packet(0x2cu, 0xc6000008u, item, 2);
        const auto* built = sceAgcDcbDrawIndirectMulti(&storage.buffer, 0x100, 0x22222222u, 7, count, 0x10, item.modifier);
        check(built == storage.words.data() && std::equal(expected.begin(), expected.end(), built), ("indirect multi draw with modifier " + std::to_string(item.modifier) + " differs from the console's packet").c_str());
    }
}

void testOddCountSelectors() {
    alignas(4) std::uint32_t count = 0;
    for (const std::uint32_t selector : {0x22222222u, 2u, 0x80000000u, 1u, 3u, 5u, 7u, 0x11111111u, 0x22222223u, 0x80000001u}) {
        const std::uint32_t control = (selector & 1u) != 0 ? 0x40000280u : 0x280u;
        Storage indexed;
        const auto* indexedPacket = sceAgcDcbDrawIndexIndirectMulti(&indexed.buffer, 0x100, selector, 7, &count, 0x10, 0);
        check(indexedPacket == indexed.words.data() && indexedPacket[7] == control, "indexed indirect multi draw did not set the count-indirect bit exactly for an odd count selector");
        Storage plain;
        const auto* plainPacket = sceAgcDcbDrawIndirectMulti(&plain.buffer, 0x100, selector, 7, &count, 0x10, 0);
        check(plainPacket == plain.words.data() && plainPacket[7] == control, "indirect multi draw did not set the count-indirect bit exactly for an odd count selector");
    }
}

void testTagHeaders() {
    Storage draw;
    const auto* multi = sceAgcDcbDrawIndirectMulti(&draw.buffer, 0x40, 0, 5, nullptr, 16, 0);
    const std::array<std::uint32_t, 16> expectedMulti{0xc0017904u, 0x342u, 0xc6000008u, 0xc0082c00u, 0x40u, 0x280u, 0x280u, 0x280u, 5u, 0u, 0u, 16u, 2u, 0xc0017904u, 0x342u, 0xc6000000u};
    check(multi == draw.words.data() && std::equal(expectedMulti.begin(), expectedMulti.end(), multi), "indirect multi draw tag words mismatch");
    alignas(8) std::uint64_t label = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(&label);
    const auto low = static_cast<std::uint32_t>(address);
    const auto high = static_cast<std::uint32_t>(address >> 32u);
    for (const bool compute : {false, true}) {
        const auto tagFlags = compute ? 0u : 4u;
        const std::array<std::uint32_t, 14> expected32{0xc0027900u | tagFlags, 0x342u, 0xc8010000u | high, low, 0xc0053c00u, 0x13u, low, high, 1u, 0xffffffffu, 4u, 0xc0017900u | tagFlags, 0x342u, 0xc8000000u};
        const std::array<std::uint32_t, 16> expected64{0xc0027900u | tagFlags, 0x342u, 0xc8020000u | high, low, 0xc0079300u, 0x13u, low, high, 1u, 0u, 0xffffffffu, 0xffffffffu, 4u, 0xc0017900u | tagFlags, 0x342u, 0xc8000000u};
        Storage storage;
        auto* wait32 = compute ? sceAgcAcbWaitRegMem(&storage.buffer, 0, 3, 0, &label, 1, 0xffffffffu, 0x40) : sceAgcDcbWaitRegMem(&storage.buffer, 0, 3, 0, 0, &label, 1, 0xffffffffu, 0x40);
        auto* wait64 = compute ? sceAgcAcbWaitRegMem(&storage.buffer, 1, 3, 0, &label, 1, ~0ull, 0x40) : sceAgcDcbWaitRegMem(&storage.buffer, 1, 3, 0, 0, &label, 1, ~0ull, 0x40);
        check(wait32 == storage.words.data() && std::equal(expected32.begin(), expected32.end(), wait32), "32-bit wait tag words mismatch");
        check(wait64 == wait32 + expected32.size() && std::equal(expected64.begin(), expected64.end(), wait64), "64-bit wait tag words mismatch");
        check(sceAgcWaitRegMemPatchReference(wait32, 2) == 0 && wait32[8] == 2u, "wait reference patch refused the queue's tag headers");
        check(sceAgcWaitRegMemPatchReference(wait64, 3) == 0 && wait64[8] == 3u, "64-bit wait reference patch refused the queue's tag headers");
        for (const auto header : {0xc0027902u, 0xc0027903u}) {
            const auto start = wait32[0];
            wait32[0] = header;
            const auto before = storage.words;
            expectFailure([&] { sceAgcWaitRegMemPatchReference(wait32, 5); });
            check(storage.words == before, "a wait with another tag header was patched");
            wait32[0] = start;
        }
        wait32[11] ^= 4u;
        const auto before = storage.words;
        expectFailure([&] { sceAgcWaitRegMemPatchReference(wait32, 5); });
        check(storage.words == before, "a wait whose end tag header differs from its wrapper was patched");
    }
}

void testWaitConsoleArguments() {
    const auto pointer = [](std::uintptr_t address) { return reinterpret_cast<const volatile void*>(address); };
    {
        Storage storage;
        const auto* wait = sceAgcAcbWaitRegMem(&storage.buffer, 1, 2, 3, pointer(4), 5, 0, 0);
        const std::array<std::uint32_t, 16> expected{0xc0027900u, 0x342u, 0xc8020000u, 4u, 0xc0079300u, 0x06000012u, 0u, 0u, 5u, 0u, 0u, 0u, 0u, 0xc0017900u, 0x342u, 0xc8000000u};
        check(wait == storage.words.data() && std::equal(expected.begin(), expected.end(), wait), "ACB wait does not match the console's packet");
        check(storage.buffer.cursor_up == storage.words.data() + expected.size(), "ACB wait cursor advance mismatch");
    }
    {
        Storage storage;
        const auto* wait = sceAgcDcbWaitRegMem(&storage.buffer, 1, 2, 3, 4, pointer(5), 0, 1, 0xffff0);
        const std::array<std::uint32_t, 16> expected{0xc0027904u, 0x342u, 0xc8020000u, 5u, 0xc0079300u, 0x152u, 0u, 0u, 0u, 0u, 1u, 0u, 0xffffu, 0xc0017904u, 0x342u, 0xc8000000u};
        check(wait == storage.words.data() && std::equal(expected.begin(), expected.end(), wait), "DCB wait does not match the console's packet");
        check(storage.buffer.cursor_up == storage.words.data() + expected.size(), "DCB wait cursor advance mismatch");
    }
    struct ConsoleWait { std::uint8_t size; std::uint8_t compareFunction; std::uintptr_t address; std::uint32_t pollCycles; std::uint32_t control; std::uint32_t addressLow; std::uint32_t poll; };
    constexpr std::uint64_t reference = 0xa1a2a3a4a5a6a7a8ull;
    constexpr std::uint64_t mask = 0xb1b2b3b4b5b6b7b8ull;
    const std::array<ConsoleWait, 6> consoleWaits{{
        {0, 3, 0x112233445564u, 0x100000u, 0x02000013u, 0x33445564u, 0xffffu},
        {0, 3, 0x112233445564u, ~0u, 0x02000013u, 0x33445564u, 0xffffu},
        {1, 3, 0x112233445560u, ~0u, 0x02000013u, 0x33445560u, 0xffffu},
        {0, 7, 0x112233445564u, 0x1230u, 0x02000017u, 0x33445564u, 0x123u},
        {1, 7, 0x112233445560u, 0x1230u, 0x02000017u, 0x33445560u, 0x123u},
        {0, 3, 0x11223344556fu, 0x1230u, 0x02000013u, 0x3344556cu, 0x123u},
    }};
    for (const bool compute : {false, true}) {
        const auto tagFlags = compute ? 0u : 4u;
        for (const auto& item : consoleWaits) {
            Storage storage;
            const auto* wait = compute ? sceAgcAcbWaitRegMem(&storage.buffer, item.size, item.compareFunction, 1, pointer(item.address), reference, mask, item.pollCycles) : sceAgcDcbWaitRegMem(&storage.buffer, item.size, item.compareFunction, 0, 1, pointer(item.address), reference, mask, item.pollCycles);
            const auto tagLow = static_cast<std::uint32_t>(item.address);
            const std::vector<std::uint32_t> expected = item.size == 0
                ? std::vector<std::uint32_t>{0xc0027900u | tagFlags, 0x342u, 0xc8011122u, tagLow, 0xc0053c00u, item.control, item.addressLow, 0x1122u, 0xa5a6a7a8u, 0xb5b6b7b8u, item.poll, 0xc0017900u | tagFlags, 0x342u, 0xc8000000u}
                : std::vector<std::uint32_t>{0xc0027900u | tagFlags, 0x342u, 0xc8021122u, tagLow, 0xc0079300u, item.control, item.addressLow, 0x1122u, 0xa5a6a7a8u, 0xa1a2a3a4u, 0xb5b6b7b8u, 0xb1b2b3b4u, item.poll, 0xc0017900u | tagFlags, 0x342u, 0xc8000000u};
            check(wait == storage.words.data() && std::equal(expected.begin(), expected.end(), wait), "wait arguments were not encoded as the console does");
            check(storage.buffer.cursor_up == storage.words.data() + expected.size(), "console wait cursor advance mismatch");
        }
        expectFailure([&] {
            Storage storage;
            compute ? sceAgcAcbWaitRegMem(&storage.buffer, 0, 8, 1, pointer(0x1000u), 0, 0, 0) : sceAgcDcbWaitRegMem(&storage.buffer, 0, 8, 0, 1, pointer(0x1000u), 0, 0, 0);
        });
    }
    const auto rejects = [](const auto& build, const char* message) {
        Storage storage;
        storage.words.fill(0xdeadbeefu);
        const auto before = storage.words;
        check(build(storage.buffer) == nullptr && storage.words == before && storage.buffer.cursor_up == storage.words.data(), message);
    };
    rejects([&](CommandBuffer& buffer) { return sceAgcAcbWaitRegMem(&buffer, 0x11, 0x22, 0x33, pointer(0x44444444u), 0x55555555u, 0, 0); }, "ACB wait with size 0x11 wrote a packet");
    rejects([&](CommandBuffer& buffer) { return sceAgcAcbWaitRegMem(&buffer, 0x22, 0x44, 0, nullptr, 0, 0, 0); }, "ACB wait with size 0x22 wrote a packet");
    rejects([&](CommandBuffer& buffer) { return sceAgcDcbWaitRegMem(&buffer, 0x11, 0x22, 0x33, 0x44, pointer(0x55555555u), 0, 0, 0); }, "DCB wait with size 0x11 wrote a packet");
    rejects([&](CommandBuffer& buffer) { return sceAgcDcbWaitRegMem(&buffer, 0x22, 0x44, 0, 0, nullptr, 0, 0, 0); }, "DCB wait with size 0x22 wrote a packet");
}

void testJumpTargetPatch() {
    const auto target = [](std::uintptr_t address) { return reinterpret_cast<const volatile std::uint32_t*>(address); };
    Storage storage;
    auto* packet = sceAgcDcbJump(&storage.buffer, 1, 2, reinterpret_cast<const std::uint32_t*>(0x1000ull), 0x40);
    check(sceAgcJumpPatchSetTarget_0300(packet, 1, target(0x123456789ab0u), 0x80) == 0, "jump target patch with a cache policy failed");
    check(packet[1] == 0x56789ab0u && packet[2] == 0x1234u && packet[3] == 0x1f300080u, "jump target patch did not replace the address, size and cache policy only");
    check(sceAgcJumpPatchSetTarget(packet, target(0x2000u), 0x10) == 0, "jump target patch failed");
    check(packet[1] == 0x2000u && packet[2] == 0 && packet[3] == 0x1f300010u, "jump target patch without a cache policy changed it");
    const auto before = storage.words;
    expectFailure([&] { sceAgcJumpPatchSetTarget_0300(packet, 4, target(0x3000u), 1); });
    expectFailure([&] { sceAgcJumpPatchSetTarget_0300(packet, 0, target(0x3002u), 1); });
    expectFailure([&] { sceAgcJumpPatchSetTarget(packet, target(0x3000u), 0x100000u); });
    packet[0] = Agc::Command::Header(0x3fu, 5);
    expectFailure([&] { sceAgcJumpPatchSetTarget(packet, target(0x3000u), 1); });
    packet[0] = before[0];
    check(storage.words == before, "a refused jump target patch modified the packet");
    const auto unmapped = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    expectFailure([&] { sceAgcJumpPatchSetTarget(unmapped, target(0x3000u), 1); });
    expectFailure([&] { sceAgcJumpPatchSetTarget_0300(unmapped, 0, target(0x3000u), 1); });
    static const std::uint32_t readOnly[4] = {0xc0023f00u, 0, 0, 0};
    auto* readOnlyPacket = const_cast<std::uint32_t*>(readOnly);
    expectFailure([&] { sceAgcJumpPatchSetTarget(readOnlyPacket, target(0x3000u), 1); });
    expectFailure([&] { sceAgcJumpPatchSetTarget_0300(readOnlyPacket, 1, target(0x3000u), 1); });
    check(readOnly[1] == 0 && readOnly[2] == 0 && readOnly[3] == 0, "a jump target patch of a read-only packet changed it");
}

std::uint32_t markerColour(std::uint32_t colour) {
    return ((colour >> 27u) & 31u) | (((colour >> 19u) & 31u) << 5u) | (((colour >> 11u) & 31u) << 10u);
}

void checkMarkerWords(const std::uint32_t* packet, std::initializer_list<std::uint32_t> expected, const char* what) {
    std::size_t index = 0;
    for (const auto word : expected) {
        if (packet[index++] != word) check(false, what);
    }
}

void testMarkers() {
    Storage dcb;
    Storage acb;
    const auto* dcbPush = sceAgcDcbPushMarker(&dcb.buffer, "A", 0u);
    const auto* acbPush = sceAgcAcbPushMarker(&acb.buffer, "A", 0u);
    check(dcbPush == dcb.words.data() && dcb.buffer.cursor_up == dcb.words.data() + 4, "DCB push marker did not write four dwords");
    check(acbPush == acb.words.data() && acb.buffer.cursor_up == acb.words.data() + 4, "ACB push marker did not write four dwords");
    checkMarkerWords(dcbPush, {0xc0027904u, 0x342u, 0xc1008000u, 0x41u}, "DCB push marker packet mismatch");
    checkMarkerWords(acbPush, {0xc0027900u, 0x342u, 0xc1008000u, 0x41u}, "ACB push marker packet mismatch");
    const auto* acbPop = sceAgcAcbPopMarker(&acb.buffer);
    check(acbPop == acb.words.data() + 4 && acbPop[0] == Agc::Command::Header(0x79, 3, 0) && acbPop[1] == 0x342u && acbPop[2] == 0xc2000000u, "ACB pop marker mismatch");
    const auto* dcbPop = sceAgcDcbPopMarker(&dcb.buffer);
    check(dcbPop == dcb.words.data() + 4 && dcbPop[0] == Agc::Command::Header(0x79, 3, 4) && dcbPop[1] == 0x342u && dcbPop[2] == 0xc2000000u, "DCB pop marker mismatch");

    Storage empty;
    const auto* emptySet = sceAgcDcbSetMarker(&empty.buffer, nullptr, 0u);
    check(emptySet == empty.words.data() && empty.buffer.cursor_up == empty.words.data() + 3, "an empty set marker is not one packet of three dwords");
    checkMarkerWords(emptySet, {0xc0017904u, 0x342u, 0xc0000000u}, "empty set marker packet mismatch");
    Storage acbEmpty;
    const auto* acbEmptyPush = sceAgcAcbPushMarker(&acbEmpty.buffer, "", 0u);
    checkMarkerWords(acbEmptyPush, {0xc0017900u, 0x342u, 0xc1000000u}, "empty ACB push marker packet mismatch");
    check(acbEmpty.buffer.cursor_up == acbEmpty.words.data() + 3, "an empty ACB push marker is not three dwords");

    Storage set;
    const auto* setLong = sceAgcDcbSetMarker(&set.buffer, "ABCDEFG", 0x11223344u);
    check(setLong == set.words.data() && set.buffer.cursor_up == set.words.data() + 9, "a seven character set marker is not nine dwords without a pop");
    checkMarkerWords(setLong, {0xc0027904u, 0x342u, 0xc0011882u, 0x44434241u, 0xc0033704u, 0x06010000u, 0x0000c343u, 0u, 0x00474645u}, "set marker with a second packet mismatch");
    Storage acbSet;
    const auto* acbSetLong = sceAgcAcbSetMarker(&acbSet.buffer, "ABCDEFG", 0x11223344u);
    checkMarkerWords(acbSetLong, {0xc0027900u, 0x342u, 0xc0011882u, 0x44434241u, 0xc0033700u, 0x06010000u, 0x0000c343u, 0u, 0x00474645u}, "ACB set marker with a second packet mismatch");

    Storage colourStorage;
    const auto* coloured = sceAgcDcbPushMarker(&colourStorage.buffer, "A", 0x11223344u);
    check(coloured[2] == 0xc1009882u, "colour 0x11223344 is not 0x1882 in the tag");
    for (std::uint32_t bit = 0; bit < 32u; ++bit) {
        Storage one;
        const auto* packet = sceAgcDcbPushMarker(&one.buffer, "A", 1u << bit);
        const bool counted = (bit >= 11u && bit <= 15u) || (bit >= 19u && bit <= 23u) || (bit >= 27u);
        check(packet[2] == (0xc1008000u | (counted ? markerColour(1u << bit) : 0u)), "a colour bit is not encoded as measured");
        check((packet[2] & 0x7fffu) == markerColour(1u << bit), "colour bits outside the top five of bytes 3, 2 and 1 reached the tag");
    }
    Storage lowByte;
    check(sceAgcDcbPushMarker(&lowByte.buffer, "A", 0xffu)[2] == 0xc1008000u, "the lowest colour byte changed the tag");

    Storage longText;
    const char text[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345";
    const auto* longPush = sceAgcDcbPushMarker(&longText.buffer, text, 0u);
    check(longText.buffer.cursor_up == longText.words.data() + 15, "a 32 character push marker is not fifteen dwords");
    check(longPush[0] == 0xc0027904u && longPush[1] == 0x342u && longPush[2] == 0xc1040000u && longPush[3] == 0x44434241u, "the first packet of a 32 character marker mismatch");
    check(longPush[4] == 0xc0093704u && longPush[5] == 0x06010000u && longPush[6] == 0x0000c343u && longPush[7] == 0u, "the second packet header of a 32 character marker mismatch");
    check(std::memcmp(longPush + 8, text + 4, 28) == 0, "the second packet text of a 32 character marker mismatch");

    expectFailure([] { sceAgcAcbPushMarker(nullptr, "frame", 0); });
    expectFailure([] { sceAgcAcbPopMarker(nullptr); });
    expectFailure([] { sceAgcAcbSetMarker(nullptr, "frame", 0); });
}

void testLongMarkers() {
    std::vector<std::uint32_t> words(17000);
    const auto reset = [&](CommandBuffer& buffer) { buffer = CommandBuffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0}; };
    const auto pushWords = [](std::size_t length) { return static_cast<std::uint32_t>((length + 1u + 3u) / 4u) + 1u; };

    CommandBuffer buffer{};
    reset(buffer);
    const std::string longest(2044, 'm');
    const auto* tagged = sceAgcDcbPushMarker(&buffer, longest.c_str(), 0u);
    check(tagged[0] == Agc::Command::Header(0x79, 4, 4) && tagged[2] == (0xc1000000u | (511u << 15u)), "a 2044 character push marker is not the tag packet");

    for (const std::size_t length : {std::size_t{2045}, std::size_t{4000}, std::size_t{65535}}) {
        const std::string text(length, 'm');
        const auto nopHeader = Agc::Command::Header(0x10, pushWords(length), 0x0bu << 2u);
        const auto popHeader = Agc::Command::Header(0x10, 2, 0x0cu << 2u);

        reset(buffer);
        const auto* dcbPush = sceAgcDcbPushMarker(&buffer, text.c_str(), 0u);
        check(dcbPush[0] == nopHeader && std::memcmp(dcbPush + 1, text.c_str(), length + 1) == 0, "a long DCB push marker is not the NOP packet with its whole text");
        check(buffer.cursor_up == words.data() + pushWords(length), "a long DCB push marker advanced the cursor wrongly");

        reset(buffer);
        const auto* acbPush = sceAgcAcbPushMarkerSpan(&buffer, text.c_str(), static_cast<std::uint32_t>(length), 0u);
        check(acbPush[0] == nopHeader && std::memcmp(acbPush + 1, text.c_str(), length) == 0, "a long ACB push marker span is not the NOP packet with its text");

        reset(buffer);
        const auto* dcbSet = sceAgcDcbSetMarker(&buffer, text.c_str(), 0u);
        check(dcbSet[0] == nopHeader && dcbSet[pushWords(length)] == popHeader && dcbSet[pushWords(length) + 1] == 0u, "a long DCB set marker is not a NOP push and pop pair");
        check(buffer.cursor_up == words.data() + pushWords(length) + 2, "a long DCB set marker advanced the cursor wrongly");

        reset(buffer);
        const auto* acbSet = sceAgcAcbSetMarker(&buffer, text.c_str(), 0u);
        check(acbSet[0] == nopHeader && acbSet[pushWords(length)] == popHeader, "a long ACB set marker is not a NOP push and pop pair");
    }
    const std::string tooLong(65536, 'm');
    reset(buffer);
    expectFailure([&] { sceAgcDcbPushMarker(&buffer, tooLong.c_str(), 0u); });
    expectFailure([&] { sceAgcAcbSetMarker(&buffer, tooLong.c_str(), 0u); });
}

void testMarkerSpans() {
    Storage dcb;
    Storage acb;
    const char text[] = "framebuffer";
    const auto* acbPush = sceAgcAcbPushMarkerSpan(&acb.buffer, text, 5, 0x00ff00u);
    const auto* dcbPush = sceAgcDcbPushMarkerSpan(&dcb.buffer, text, 5, 0x00ff00u);
    check(acbPush == acb.words.data() && dcbPush == dcb.words.data(), "a push marker span did not return its packet");
    checkMarkerWords(dcbPush, {0xc0027904u, 0x342u, 0xc1010000u | markerColour(0x00ff00u), 0x6d617266u, 0xc0033704u, 0x06010000u, 0x0000c343u, 0u, 0x65u}, "DCB push marker span packet mismatch");
    checkMarkerWords(acbPush, {0xc0027900u, 0x342u, 0xc1010000u | markerColour(0x00ff00u), 0x6d617266u, 0xc0033700u, 0x06010000u, 0x0000c343u, 0u, 0x65u}, "ACB push marker span packet mismatch");
    check(dcb.buffer.cursor_up == dcb.words.data() + 9 && acb.buffer.cursor_up == acb.words.data() + 9, "a five character marker span is not nine dwords");
    Storage whole;
    sceAgcDcbPushMarker(&whole.buffer, "frame", 0x00ff00u);
    check(dcb.words == whole.words, "marker span differs from the same text pushed whole");
    const auto* acbSet = sceAgcAcbSetMarkerSpan(&acb.buffer, nullptr, 0, 0);
    const auto* dcbSet = sceAgcDcbSetMarkerSpan(&dcb.buffer, nullptr, 0, 0);
    check(acbSet == acb.words.data() + 9 && dcbSet == dcb.words.data() + 9, "set marker span did not return its packet");
    checkMarkerWords(acbSet, {0xc0017900u, 0x342u, 0xc0000000u}, "ACB set marker span packet mismatch");
    checkMarkerWords(dcbSet, {0xc0017904u, 0x342u, 0xc0000000u}, "DCB set marker span packet mismatch");
    check(acb.buffer.cursor_up == acb.words.data() + 12 && dcb.buffer.cursor_up == dcb.words.data() + 12, "an empty set marker span is not three dwords");
    expectFailure([] { sceAgcAcbPushMarkerSpan(nullptr, "frame", 5, 0); });
    expectFailure([] { sceAgcAcbPushMarker(nullptr, reinterpret_cast<const char*>(std::uintptr_t{0x10}), 0); });
    expectFailure([] { sceAgcDcbSetMarkerSpan(nullptr, "frame", 5, 0); });
    expectFailure([&] { sceAgcDcbPushMarkerSpan(&dcb.buffer, nullptr, 4, 0); });

    const auto* unreadable = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    const auto dcbBefore = dcb.words;
    const auto acbBefore = acb.words;
    expectFailure([&] { sceAgcDcbPushMarker(&dcb.buffer, unreadable, 0); });
    expectFailure([&] { sceAgcDcbSetMarker(&dcb.buffer, unreadable, 0); });
    expectFailure([&] { sceAgcDcbPushMarkerSpan(&dcb.buffer, unreadable, 4, 0); });
    expectFailure([&] { sceAgcDcbSetMarkerSpan(&dcb.buffer, unreadable, 4, 0); });
    expectFailure([&] { sceAgcAcbPushMarker(&acb.buffer, unreadable, 0); });
    expectFailure([&] { sceAgcAcbSetMarker(&acb.buffer, unreadable, 0); });
    expectFailure([&] { sceAgcAcbPushMarkerSpan(&acb.buffer, unreadable, 4, 0); });
    expectFailure([&] { sceAgcAcbSetMarkerSpan(&acb.buffer, unreadable, 4, 0); });
    check(dcb.words == dcbBefore && dcb.buffer.cursor_up == dcb.words.data() + 12, "an unreadable DCB marker text changed the command buffer");
    check(acb.words == acbBefore && acb.buffer.cursor_up == acb.words.data() + 12, "an unreadable ACB marker text changed the command buffer");
}

void testEndOfPipeAddressPatch() {
    const auto label = [](std::uintptr_t address) { return reinterpret_cast<const volatile Label*>(address); };
    std::array<std::uint32_t, 8> release{};
    release[0] = Agc::Command::Header(0x49u, 8);
    release[2] = 1u << 29u;
    check(sceAgcQueueEndOfPipeActionPatchAddress(release.data(), label(0x123456789abcu)) == 0 && release[3] == 0x56789abcu && release[4] == 0x1234u, "RELEASE_MEM address patch mismatch");
    release[2] = 2u << 29u;
    const auto before = release;
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(release.data(), label(0x123456789ab4u)); });
    check(release == before, "a 64-bit RELEASE_MEM accepted a label that is not 8-byte aligned");
    check(sceAgcQueueEndOfPipeActionPatchAddress(release.data(), label(0x123456789ab8u)) == 0 && release[3] == 0x56789ab8u, "64-bit RELEASE_MEM address patch mismatch");
    std::array<std::uint32_t, 6> event{};
    event[0] = Agc::Command::Header(0x47u, 6);
    event[3] = (1u << 29u) | 0x00ab0000u;
    check(sceAgcQueueEndOfPipeActionPatchAddress(event.data(), label(0x123456789abcu)) == 0 && event[2] == 0x56789abcu && event[3] == ((1u << 29u) | 0x00ab1234u), "EVENT_WRITE_EOP address patch did not keep the control bits");
    const auto eventBefore = event;
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(event.data(), label(0x1000000000000u)); });
    check(event == eventBefore, "an EVENT_WRITE_EOP accepted an address above 48 bits");
    event[0] = Agc::Command::Header(0x47u, 5);
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(event.data(), label(0x1000u)); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(nullptr, label(0x1000u)); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10}), label(0x1000u)); });
    static const std::uint32_t readOnlyRelease[8] = {0xc0064900u, 0, 1u << 29u, 0, 0, 0, 0, 0};
    static const std::uint32_t readOnlyEvent[6] = {0xc0044700u, 0, 0, 1u << 29u, 0, 0};
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(const_cast<std::uint32_t*>(readOnlyRelease), label(0x1000u)); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchAddress(const_cast<std::uint32_t*>(readOnlyEvent), label(0x1000u)); });
    check(readOnlyRelease[3] == 0 && readOnlyRelease[4] == 0 && readOnlyEvent[2] == 0 && readOnlyEvent[3] == (1u << 29u), "an address patch of a read-only packet changed it");
    constexpr int invalidPacket = static_cast<int>(0x8a6c000cu);
    std::array<std::uint32_t, 6> foreign{Agc::Command::Header(0x37u, 6), 0, 0, 1u << 29u, 0, 0};
    const auto foreignBefore = foreign;
    check(sceAgcQueueEndOfPipeActionPatchAddress(foreign.data(), label(0x1000u)) == invalidPacket, "an address patch of a WRITE_DATA packet did not report an invalid packet");
    check(foreign == foreignBefore, "a six-dword non-EVENT_WRITE_EOP packet was patched");
    std::array<std::uint32_t, 8> nop{Agc::Command::Header(0x10u, 8), 0, 0, 0, 0, 0, 0, 0};
    const auto nopBefore = nop;
    check(sceAgcQueueEndOfPipeActionPatchAddress(nop.data(), label(0x1000u)) == invalidPacket, "an address patch of a NOP packet did not report an invalid packet");
    check(sceAgcQueueEndOfPipeActionPatchAddress(nop.data(), label(0x1002u)) == invalidPacket, "an address patch of a NOP packet checked the address before the packet");
    check(sceAgcQueueEndOfPipeActionPatchAddress(nop.data() + 1, label(0x1000u)) == invalidPacket, "an address patch of a packet body did not report an invalid packet");
    check(nop == nopBefore, "a NOP packet was patched");
}

void testWorkloads() {
    Storage dcb;
    const std::uint32_t ids[2] = {3, 4};
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, ids, 2) == nullptr, "workloads active packet for an unregistered stream");
    check(sceAgcDcbSetWorkloadComplete(&dcb.buffer, 1, 3) == nullptr, "workload complete packet for an unregistered stream");
    check(dcb.buffer.cursor_up == dcb.words.data(), "unregistered stream advanced the cursor");
    const std::uint32_t record[8] = {};
    check(sceAgcDriverRegisterWorkloadStream(1, record) == 0, "workload stream registration failed");
    const auto* active = sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, ids, 2);
    check(active == dcb.words.data() && active[0] == Agc::Command::Header(0x10, 18, 0) && active[1] == 1 && active[2] == 0x18 && active[3] == 0, "workloads active packet");
    for (std::uint32_t word = 4; word < 18; ++word) check(active[word] == 0, "workloads active packet tail is not zero");
    const auto* complete = sceAgcDcbSetWorkloadComplete(&dcb.buffer, 1, 33);
    check(complete == dcb.words.data() + 18 && complete[0] == Agc::Command::Header(0x10, 12, 0) && complete[1] == 1 && complete[2] == 33 && complete[3] == 0xffffffffu && complete[4] == 0xfffffffdu, "workload complete packet");
    for (std::uint32_t word = 5; word < 12; ++word) check(complete[word] == 0, "workload complete packet tail is not zero");
    const auto* inactive = sceAgcDcbSetWorkloadStreamInactive(&dcb.buffer, 1);
    check(inactive == dcb.words.data() + 30 && inactive[0] == Agc::Command::Header(0x10, 9, 0) && inactive[1] == 1, "workload stream inactive packet");
    for (std::uint32_t word = 2; word < 9; ++word) check(inactive[word] == 0, "workload stream inactive packet tail is not zero");
    check(dcb.buffer.cursor_up == dcb.words.data() + 39, "incorrect workload cursor advance");
    const std::uint32_t duplicate[2] = {5, 5};
    const std::uint32_t outOfRange[1] = {64};
    const std::uint32_t top[1] = {63};
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, duplicate, 2) == nullptr, "duplicate workload ids accepted");
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, outOfRange, 1) == nullptr, "workload id 64 accepted");
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, top, 1) != nullptr, "workload id 63 rejected");
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, ids, 0) == nullptr, "workload count 0 accepted");
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, nullptr, 2) == nullptr, "null workload ids accepted");
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 0, ids, 2) == nullptr, "stream id 0 accepted");
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 32, ids, 2) == nullptr, "stream id 32 accepted");
    check(sceAgcDcbSetWorkloadComplete(&dcb.buffer, 1, 64) == nullptr, "workload complete id 64 accepted");
    check(sceAgcDcbSetWorkloadsActive(nullptr, 1, ids, 2) == nullptr, "null command buffer accepted");
    check(sceAgcDcbSetWorkloadComplete(nullptr, 1, 3) == nullptr, "null command buffer accepted for complete");
    check(sceAgcDriverUnregisterWorkloadStream(1) == 0, "workload stream unregistration failed");
    check(sceAgcDcbSetWorkloadComplete(&dcb.buffer, 1, 3) == nullptr, "workload complete packet after unregistration");
}

void testWorkloadStreams() {
    struct Vector {
        std::uint32_t streamId;
        std::uintptr_t workloadIds;
        std::uint32_t workloadCount;
        std::uint32_t workloadId;
    };
    const std::array<Vector, 3> vectors{{
        {0x11111111u, 0x22222222u, 0x33333333u, 0x22222222u},
        {1, 2, 3, 2},
        {0x22222222u, static_cast<std::uintptr_t>(0x3333333344444444ull), 0, 0x44444444u}}};
    for (const auto& vector : vectors) {
        Storage storage;
        storage.words.fill(0xdeadbeefu);
        const auto before = storage.words;
        const auto* ids = reinterpret_cast<const std::uint32_t*>(vector.workloadIds);
        check(sceAgcDcbSetWorkloadsActive(&storage.buffer, vector.streamId, ids, vector.workloadCount) == nullptr, "DCB workloads active returned a packet for an unregistered stream");
        check(sceAgcDcbSetWorkloadComplete(&storage.buffer, vector.streamId, vector.workloadId) == nullptr, "DCB workload complete returned a packet for an unregistered stream");
        check(sceAgcDcbSetWorkloadStreamInactive(&storage.buffer, vector.streamId) == nullptr, "DCB workload stream inactive returned a packet for an unregistered stream");
        check(sceAgcAcbSetWorkloadsActive(&storage.buffer, vector.streamId, ids, vector.workloadCount) == nullptr, "ACB workloads active returned a packet for an unregistered stream");
        check(sceAgcAcbSetWorkloadComplete(&storage.buffer, vector.streamId, vector.workloadId) == nullptr, "ACB workload complete returned a packet for an unregistered stream");
        check(sceAgcAcbSetWorkloadStreamInactive(&storage.buffer, vector.streamId) == nullptr, "ACB workload stream inactive returned a packet for an unregistered stream");
        check(storage.words == before && storage.buffer.cursor_up == storage.words.data(), "a workload call for an unregistered stream wrote to the buffer");
    }

    const std::uint32_t ids[2] = {3, 4};
    Storage exhausted;
    exhausted.buffer.cursor_down = exhausted.words.data() + 3;
    const auto before = exhausted.words;
    check(sceAgcDcbSetWorkloadStreamInactive(&exhausted.buffer, 1) == nullptr && sceAgcAcbSetWorkloadsActive(&exhausted.buffer, 1, ids, 2) == nullptr &&
        sceAgcAcbSetWorkloadComplete(&exhausted.buffer, 1, 3) == nullptr && sceAgcAcbSetWorkloadStreamInactive(&exhausted.buffer, 1) == nullptr,
        "a workload call for an unregistered stream on an exhausted buffer returned a packet");
    check(exhausted.words == before && exhausted.buffer.cursor_up == exhausted.words.data(), "a workload call for an unregistered stream modified an exhausted buffer");
    check(sceAgcDcbSetWorkloadStreamInactive(nullptr, 1) == nullptr && sceAgcAcbSetWorkloadsActive(nullptr, 1, ids, 2) == nullptr &&
        sceAgcAcbSetWorkloadComplete(nullptr, 1, 3) == nullptr && sceAgcAcbSetWorkloadStreamInactive(nullptr, 1) == nullptr,
        "a workload call with a null command buffer returned a packet");

    const std::uint32_t record[8] = {};
    check(sceAgcDriverRegisterWorkloadStream(1, record) == 0, "workload stream registration failed");
    Storage registered;
    registered.words.fill(0xdeadbeefu);
    const auto* acbActive = sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, ids, 2);
    check(acbActive == registered.words.data() && acbActive[0] == Agc::Command::Header(0x10, 18, 0) && acbActive[1] == 1 && acbActive[2] == 0x18 && acbActive[3] == 0, "ACB workloads active packet");
    for (std::uint32_t word = 4; word < 18; ++word) check(acbActive[word] == 0, "ACB workloads active packet tail is not zero");
    const auto* acbComplete = sceAgcAcbSetWorkloadComplete(&registered.buffer, 1, 33);
    check(acbComplete == registered.words.data() + 18 && acbComplete[0] == Agc::Command::Header(0x10, 12, 0) && acbComplete[1] == 1 && acbComplete[2] == 33 && acbComplete[3] == 0xffffffffu && acbComplete[4] == 0xfffffffdu, "ACB workload complete packet");
    for (std::uint32_t word = 5; word < 12; ++word) check(acbComplete[word] == 0, "ACB workload complete packet tail is not zero");
    const auto* acbInactive = sceAgcAcbSetWorkloadStreamInactive(&registered.buffer, 1);
    check(acbInactive == registered.words.data() + 30 && acbInactive[0] == Agc::Command::Header(0x10, 9, 0) && acbInactive[1] == 1, "ACB workload stream inactive packet");
    for (std::uint32_t word = 2; word < 9; ++word) check(acbInactive[word] == 0, "ACB workload stream inactive packet tail is not zero");
    check(registered.buffer.cursor_up == registered.words.data() + 39, "incorrect ACB workload cursor advance");
    const std::uint32_t duplicate[2] = {5, 5};
    const std::uint32_t outOfRange[1] = {64};
    const std::uint32_t top[1] = {63};
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, duplicate, 2) == nullptr, "ACB duplicate workload ids accepted");
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, outOfRange, 1) == nullptr, "ACB workload id 64 accepted");
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, top, 1) != nullptr, "ACB workload id 63 rejected");
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, ids, 0) == nullptr, "ACB workload count 0 accepted");
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, nullptr, 2) == nullptr, "ACB null workload ids accepted");
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 0, ids, 2) == nullptr, "ACB stream id 0 accepted");
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 32, ids, 2) == nullptr, "ACB stream id 32 accepted");
    const auto* cursor = registered.buffer.cursor_up;
    check(sceAgcAcbSetWorkloadsActive(&registered.buffer, 1, reinterpret_cast<const std::uint32_t*>(std::uintptr_t{0x10}), 2) == nullptr && registered.buffer.cursor_up == cursor, "ACB unmapped workload ids accepted");
    check(sceAgcAcbSetWorkloadComplete(&registered.buffer, 1, 64) == nullptr, "ACB workload complete id 64 accepted");
    check(sceAgcAcbSetWorkloadsActive(nullptr, 1, ids, 2) == nullptr, "ACB null command buffer accepted for active");
    check(sceAgcDcbSetWorkloadStreamInactive(nullptr, 1) == nullptr && sceAgcAcbSetWorkloadsActive(nullptr, 1, ids, 2) == nullptr &&
        sceAgcAcbSetWorkloadComplete(nullptr, 1, 3) == nullptr && sceAgcAcbSetWorkloadStreamInactive(nullptr, 1) == nullptr,
        "a workload call with a null command buffer for a registered stream returned a packet");
    check(sceAgcDriverUnregisterWorkloadStream(1) == 0, "workload stream unregistration failed");
    check(sceAgcAcbSetWorkloadComplete(&registered.buffer, 1, 3) == nullptr, "ACB workload complete packet after unregistration");
}

void testDrawPackets() {
    Storage indirect;
    const auto* draw = sceAgcDcbDrawIndirect(&indirect.buffer, 0x40, 0);
    const std::array<std::uint32_t, 5> indirectExpected{0xc0032400u, 0x40, 0x280, 0x280, 2};
    check(draw == indirect.words.data() && std::equal(indirectExpected.begin(), indirectExpected.end(), indirect.words.begin()), "DRAW_INDIRECT packet mismatch");
    Storage flagged;
    sceAgcDcbDrawIndirect(&flagged.buffer, 0, 0x100);
    sceAgcDcbDrawIndirect(&flagged.buffer, 0, 0x100000100ull);
    check(flagged.words[4] == 0x22u && flagged.words[9] == 2, "DRAW_INDIRECT initiator flags mismatch");
    Storage console;
    sceAgcDcbDrawIndirect(&console.buffer, 1, 2);
    sceAgcDcbDrawIndirect(&console.buffer, 0x22222222u, 0x3333333344444444ull);
    sceAgcDcbDrawIndexAuto(&console.buffer, 0x22222222u, 0x3333333344444444ull);
    const std::array<std::uint32_t, 13> consoleExpected{0xc0032400u, 1, 0x280, 0x280, 2, 0xc0032400u, 0x22222222u, 0x280, 0x94, 2, 0xc0012d00u, 0x22222222u, 2};
    check(std::equal(consoleExpected.begin(), consoleExpected.end(), console.words.begin()) && console.buffer.cursor_up == console.words.data() + consoleExpected.size(), "draws did not encode unaligned offsets and high modifier bits as the console does");
    Storage bitOne;
    sceAgcDcbDrawIndirect(&bitOne.buffer, 0x11111111u, 0x22222222ull);
    const std::array<std::uint32_t, 5> expectedBitOne{0xc0032400u, 0x11111111u, 0x280, 0x280, 2};
    check(std::equal(expectedBitOne.begin(), expectedBitOne.end(), bitOne.words.begin()), "non-indexed indirect draw wrote indexed start-index fields for modifier bit 1");
    Storage offset;
    sceAgcDcbDrawIndexOffset(&offset.buffer, 16, 0, 0);
    sceAgcDcbDrawIndexOffset(&offset.buffer, 16, 9, 0);
    const std::array<std::uint32_t, 10> offsetExpected{0xc0033500u, 1, 16, 0, 0, 0xc0033500u, 9, 16, 9, 0};
    check(std::equal(offsetExpected.begin(), offsetExpected.end(), offset.words.begin()), "DRAW_INDEX_OFFSET_2 packet mismatch");
    Storage instances;
    sceAgcDcbSetNumInstances(&instances.buffer, 3);
    check(instances.words[0] == 0xc0002f00u && instances.words[1] == 3, "NUM_INSTANCES packet mismatch");
    Storage size;
    sceAgcDcbSetIndexSize(&size.buffer, 1, 2);
    sceAgcDcbSetIndexSize_0600(&size.buffer, 2, 3, 1);
    sceAgcDcbSetIndexSize(&size.buffer, 0x11, 0x22);
    sceAgcDcbSetIndexSize(&size.buffer, 0x22, 0x44);
    const std::array<std::uint32_t, 12> sizeExpected{0xc0017a00u, 0x20000243u, 0x481u, 0xc0017a00u, 0x20000243u, 0x44c2u, 0xc0017a00u, 0x20000243u, 0x481u, 0xc0017a00u, 0x20000243u, 0x402u};
    check(std::equal(sizeExpected.begin(), sizeExpected.end(), size.words.begin()), "index size packet mismatch");
    Storage sizeThree;
    sceAgcDcbSetIndexSize(&sizeThree.buffer, 3, 0);
    sceAgcDcbSetIndexSize(&sizeThree.buffer, 7, 0);
    sceAgcDcbSetIndexSize(&sizeThree.buffer, 0x13, 0);
    const std::array<std::uint32_t, 9> sizeThreeExpected{0xc0017a00u, 0x20000243u, 0x403u, 0xc0017a00u, 0x20000243u, 0x403u, 0xc0017a00u, 0x20000243u, 0x403u};
    check(std::equal(sizeThreeExpected.begin(), sizeThreeExpected.end(), sizeThree.words.begin()), "an index size with its low two bits set was not written as the console writes it");
    Storage rejected;
    rejected.words.fill(0xa5a5a5a5u);
    const auto rejectedWords = rejected.words;
    const auto* rejectedCursor = rejected.buffer.cursor_up;
    expectFailure([&] { sceAgcDcbSetIndexSize_0600(&rejected.buffer, 0, 0, 2); });
    check(rejected.words == rejectedWords && rejected.buffer.cursor_up == rejectedCursor, "a refused packet changed the command buffer");
    check(sceAgcDcbDrawIndirectGetSize() == 20 && sceAgcDcbDrawIndexOffsetGetSize() == 20 && sceAgcDcbSetNumInstancesGetSize() == 8 && sceAgcDcbSetIndexSizeGetSize() == 12, "draw packet sizes");
}

void testIndexBuffer() {
    Storage storage;
    alignas(4) std::uint16_t indices[2]{};
    const auto address = reinterpret_cast<std::uintptr_t>(indices);
    const auto* bound = sceAgcDcbSetIndexBuffer(&storage.buffer, address);
    check(bound[1] == static_cast<std::uint32_t>(address) && bound[2] == static_cast<std::uint32_t>(address >> 32u), "index buffer address mismatch");
    const auto* unbound = sceAgcDcbSetIndexBuffer(&storage.buffer, 0);
    check(unbound == bound + 3 && unbound[0] == bound[0] && unbound[1] == 0 && unbound[2] == 0, "index buffer was not unbound");
    const auto* odd = sceAgcDcbSetIndexBuffer(&storage.buffer, 0x11111111u);
    check(odd == unbound + 3 && odd[0] == bound[0] && odd[1] == 0x11111110u && odd[2] == 0, "odd index buffer address differs from the console's");
    const auto* one = sceAgcDcbSetIndexBuffer(&storage.buffer, 1);
    check(one == odd + 3 && one[0] == bound[0] && one[1] == 0 && one[2] == 0, "index buffer address 1 differs from the console's");
    const auto* wide = sceAgcDcbSetIndexBuffer(&storage.buffer, 0x1111111122222222u);
    check(wide == one + 3 && wide[0] == bound[0] && wide[1] == 0x22222222u && wide[2] == 0x11111111u, "64-bit index buffer address differs from the console's");
}

void testIndexIndirectArgs() {
    Storage storage;
    const auto* packet = sceAgcDcbSetIndexIndirectArgs(&storage.buffer, 0x1111111122222220u, 0x4444u);
    const std::array<std::uint32_t, 4> expected{0xc0029100u, 0x22222220u, 0x11111111u, 0x4444u};
    check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), packet), "index indirect args packet differs from the console's");
    check(sceAgcDcbSetIndexIndirectArgsGetSize() == expected.size() * sizeof(std::uint32_t), "index indirect args size differs from its packet");
    const auto* cleared = sceAgcDcbSetIndexIndirectArgs(&storage.buffer, 0, 0);
    check(cleared == packet + expected.size() && cleared[0] == expected[0] && cleared[1] == 0 && cleared[2] == 0 && cleared[3] == 0, "null index attribute base was not written as 0");
    const auto* odd = sceAgcDcbSetIndexIndirectArgs(&storage.buffer, 0x11111111u, 0x22222222u);
    check(odd == cleared + expected.size() && odd[0] == expected[0] && odd[1] == 0x11111110u && odd[2] == 0 && odd[3] == 0x2222u, "index indirect args differ from the console's for an odd address");
    const auto* one = sceAgcDcbSetIndexIndirectArgs(&storage.buffer, 1, 2);
    check(one == odd + expected.size() && one[0] == expected[0] && one[1] == 0 && one[2] == 0 && one[3] == 2, "index indirect args differ from the console's for address 1");
    const auto* wide = sceAgcDcbSetIndexIndirectArgs(&storage.buffer, 0x1111111122222222u, 0x44444444u);
    check(wide == one + expected.size() && wide[0] == expected[0] && wide[1] == 0x22222220u && wide[2] == 0x11111111u && wide[3] == 0x4444u, "index indirect args differ from the console's for a 64-bit address");
}

void testIndirectBase() {
    Storage storage;
    alignas(8) std::uint32_t arguments[4]{};
    const auto address = reinterpret_cast<std::uintptr_t>(arguments);
    const auto* bound = sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 0, arguments);
    check(bound[1] == 1 && bound[2] == static_cast<std::uint32_t>(address) && bound[3] == static_cast<std::uint32_t>(address >> 32u), "indirect base address mismatch");
    const auto* cleared = sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 1, nullptr);
    check(cleared == bound + 4 && (cleared[0] & 2u) != 0 && cleared[1] == 1 && cleared[2] == 0 && cleared[3] == 0, "indirect base was not cleared");
    const auto* masked = sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 0, reinterpret_cast<const volatile void*>(address + 6));
    check(masked == cleared + 4 && masked[0] == 0xc0021100u && masked[2] == static_cast<std::uint32_t>(address) && masked[3] == static_cast<std::uint32_t>(address >> 32u), "indirect base kept address bits 1 and 2");
    const std::array<std::uint32_t, 4> expectedWide{0xe2223322u, 1u, 0x22222220u, 0u};
    const auto* wide = sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 0x11111111u, reinterpret_cast<const volatile void*>(std::uintptr_t{0x22222222u}));
    check(wide == masked + 4 && std::equal(expectedWide.begin(), expectedWide.end(), wide), "indirect base differs from the console's packet for a wide shader type");
    const std::array<std::uint32_t, 4> expectedCompute{0xc0021102u, 1u, 0u, 0u};
    const auto* compute = sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 1, reinterpret_cast<const volatile void*>(std::uintptr_t{2}));
    check(compute == wide + 4 && std::equal(expectedCompute.begin(), expectedCompute.end(), compute), "indirect base differs from the console's packet for a compute base");
    const std::array<std::uint32_t, 4> expectedHigh{0xc4465544u, 1u, 0x44444440u, 0x33333333u};
    const auto* high = sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 0x22222222u, reinterpret_cast<const volatile void*>(std::uintptr_t{0x3333333344444444ull}));
    check(high == compute + 4 && std::equal(expectedHigh.begin(), expectedHigh.end(), high), "indirect base differs from the console's packet for a 64-bit address");
    const auto before = storage.words;
    expectFailure([&] { sceAgcDcbSetBaseIndirectArgs(&storage.buffer, 0, reinterpret_cast<const volatile void*>(address + 1)); });
    check(storage.words == before, "odd indirect base modified packet memory");
}

void testContextState() {
    Storage uninitialized;
    expectFailure([&] { sceAgcDcbContextStateOp_0100(&uninitialized.buffer, 0); });
    check(uninitialized.buffer.cursor_up == uninitialized.words.data(), "uninitialized context restore advanced its cursor");
    const std::array<std::array<std::uint32_t, 6>, 4> sizes{{{5}, {5, 8, 9, 3, 2}, {3, 5, 8, 9, 2}, {5, 8, 9, 3, 2, 5}}};
    const std::array<std::array<std::uint32_t, 4>, 4> reservations{{{5}, {22, 3, 2}, {3, 22, 2}, {22, 3, 2, 5}}};
    const std::array<std::uint32_t, 4> totals{5, 27, 27, 32};
    for (std::uint32_t operation = 1; operation < sizes.size(); ++operation) {
        for (std::uint32_t capacity = 0; capacity <= totals[operation]; ++capacity) {
            Storage source;
            source.words.fill(0xdeadbeefu);
            std::uint32_t split = 0;
            std::uint32_t requested = 0;
            for (const auto count : reservations[operation]) {
                if (count > capacity - split) {
                    requested = count;
                    break;
                }
                split += count;
            }
            ContextGrowth growth{{}, source.words.data() + split, requested + 2};
            growth.destination.words.fill(0xdeadbeefu);
            source.buffer.cursor_down = source.words.data() + capacity + 2;
            source.buffer.reserved_dw = 2;
            source.buffer.callback = growContext;
            source.buffer.user_data = &growth;
            auto* first = sceAgcDcbContextStateOp_0100(&source.buffer, operation);
            check(first == (split == 0 ? growth.destination.words.data() : source.words.data()), "incorrect first context packet address");
            check(growth.calls == (requested == 0 ? 0u : 1u), "incorrect context callback count");
            auto* end = requested == 0 ? source.words.data() + totals[operation] : growth.destination.words.data() + totals[operation] - split;
            check(source.buffer.cursor_up == end, "incorrect context cursor advance");
            check(*end == 0xdeadbeefu && source.words[split] == 0xdeadbeefu, "context allocation overwrote adjacent memory");
            std::uint32_t offset = 0;
            for (const auto count : sizes[operation]) {
                if (count == 0) {
                    break;
                }
                const auto* packet = offset < split ? source.words.data() + offset : growth.destination.words.data() + offset - split;
                const auto header = 0xc0001000u | ((count - 2u) << 16u) | (offset == 0 ? 0x68u : 0u);
                check(packet[0] == header, "incorrect context packet header");
                for (std::uint32_t i = 1; i < count; ++i) {
                    check(packet[i] == (offset == 0 && i == 1 ? operation : 0u), "incorrect context packet payload");
                }
                offset += count;
            }
        }
    }
    expectFailure([] { sceAgcDcbContextStateOp_0100(nullptr, 0); });
    Storage invalid;
    check(sceAgcDcbContextStateOp_0100(&invalid.buffer, 4) == nullptr, "invalid context state operation did not return null");
    check(invalid.buffer.cursor_up == invalid.words.data(), "invalid context operation advanced cursor");
    invalid.buffer.cursor_up = invalid.words.data() + 1;
    invalid.buffer.cursor_down = invalid.words.data();
    expectFailure([&] { sceAgcDcbContextStateOp_0100(&invalid.buffer, 0); });
    invalid.buffer.cursor_up = invalid.words.data();
    expectFailure([&] { sceAgcDcbContextStateOp_0100(&invalid.buffer, 1); });
    ContextGrowth growth{{}, invalid.words.data(), 22};
    invalid.buffer.callback = growContext;
    invalid.buffer.user_data = &growth;
    growth.success = false;
    expectFailure([&] { sceAgcDcbContextStateOp_0100(&invalid.buffer, 1); });
    growth.calls = 0;
    growth.success = true;
    growth.destination.buffer.cursor_down = growth.destination.words.data() + 21;
    expectFailure([&] { sceAgcDcbContextStateOp_0100(&invalid.buffer, 1); });
    check(invalid.buffer.cursor_up == growth.destination.words.data(), "failed reservation advanced cursor");
}

void testCondExecConsoleArguments() {
    struct Case {
        std::uintptr_t address;
        std::uint32_t count;
        std::array<std::uint32_t, 5> words;
    };
    const std::array<Case, 3> cases{{
        {0x11111111u, 0x22222222u, {0xc0032200u, 0x11111110u, 0u, 0u, 0x2222u}},
        {1u, 2u, {0xc0032200u, 0u, 0u, 0u, 2u}},
        {0x1111111122222222ull, 0x44444444u, {0xc0032200u, 0x22222220u, 0x11111111u, 0u, 0x444u}},
    }};
    for (const auto write : {sceAgcDcbCondExec, sceAgcAcbCondExec}) {
        for (const auto& item : cases) {
            Storage storage;
            const auto* packet = write(&storage.buffer, reinterpret_cast<const volatile std::uint32_t*>(item.address), item.count);
            check(packet == storage.words.data() && std::equal(item.words.begin(), item.words.end(), packet), "COND_EXEC packet does not match the console's");
            check(storage.buffer.cursor_up == storage.words.data() + item.words.size(), "COND_EXEC cursor mismatch");
        }
    }
}

void testFlowPackets() {
    const auto* target = reinterpret_cast<const std::uint32_t*>(0x123456789ab0ull);
    Storage chained;
    const auto* jump = sceAgcDcbJump(&chained.buffer, 1, 2, target, 0x40);
    const std::array<std::uint32_t, 4> chainedExpected{0xc0023f00u, 0x56789ab0u, 0x1234u, 0x2f300040u};
    check(jump == chained.words.data() && std::equal(chainedExpected.begin(), chainedExpected.end(), chained.words.begin()), "chained INDIRECT_BUFFER packet mismatch");
    Storage called;
    sceAgcDcbJump(&called.buffer, 0, 0, target, 0xfffffu);
    check(called.words[3] == 0x0f2fffffu, "unchained INDIRECT_BUFFER control word mismatch");
    Storage compute;
    sceAgcAcbJump(&compute.buffer, 1, target, 0x10);
    check(compute.words[0] == 0xc0023f00u && compute.words[3] == 0x1f900010u, "compute jumps did not chain");
    struct ConsoleJump {
        bool compute;
        std::uint8_t mode;
        std::uint8_t cachePolicy;
        std::uintptr_t target;
        std::uint32_t size;
        std::array<std::uint32_t, 3> words;
    };
    const std::array<ConsoleJump, 6> consoleJumps{{
        {true, 1, 0x11, 0x22222222u, 0x33333333u, {0x22222220u, 0u, 0x1f933333u}},
        {true, 1, 1, 2u, 3u, {0u, 0u, 0x1f900003u}},
        {true, 1, 0x22, 0x3333333344444444ull, 0u, {0x44444444u, 0x33333333u, 0x2f900000u}},
        {false, 0x11, 0x22, 0x33333333u, 0x44444444u, {0x33333330u, 0u, 0x2f344444u}},
        {false, 1, 2, 3u, 4u, {0u, 0u, 0x2f300004u}},
        {false, 0x22, 0x44, 0u, 0u, {0u, 0u, 0x0f200000u}},
    }};
    for (const auto& item : consoleJumps) {
        Storage storage;
        const auto* jumpTarget = reinterpret_cast<const std::uint32_t*>(item.target);
        const auto* packet = item.compute ? sceAgcAcbJump(&storage.buffer, item.cachePolicy, jumpTarget, item.size) : sceAgcDcbJump(&storage.buffer, item.mode, item.cachePolicy, jumpTarget, item.size);
        check(packet == storage.words.data() && packet[0] == 0xc0023f00u && std::equal(item.words.begin(), item.words.end(), packet + 1), "jump packet does not match the console's");
        check(storage.buffer.cursor_up == storage.words.data() + 4, "jump cursor mismatch");
    }
    check(sceAgcDcbJumpGetSize() == 16 && sceAgcAcbJumpGetSize() == 16, "jump packet sizes");
    Storage stall;
    sceAgcDcbStallCommandBufferParser(&stall.buffer);
    check(stall.words[0] == 0xc0004200u && stall.words[1] == 0 && sceAgcDcbStallCommandBufferParserGetSize() == 8, "PFP_SYNC_ME packet mismatch");
    Storage rendering;
    sceAgcDcbWaitUntilSafeForRendering(&rendering.buffer, 7, 2);
    const std::array<std::uint32_t, 4> renderingExpected{0xc0021018u, 7, 2, 0};
    check(std::equal(renderingExpected.begin(), renderingExpected.end(), rendering.words.begin()), "rendering wait packet mismatch");
    Storage reset;
    sceAgcAcbResetQueue(&reset.buffer, 5, 0);
    check(reset.words[0] == 0xc0027900u && reset.words[1] == 0x342u && reset.words[2] == 0xce200005u, "compute queue reset packet mismatch");
    expectFailure([&] { sceAgcAcbResetQueue(nullptr, 5, 9); });
}

void testFlip() {
    Storage storage;
    storage.words.fill(0xdeadbeefu);
    auto* packet = sceAgcDcbSetFlip(&storage.buffer, 0xfedcba98u, -2, 0x12345678u, -0x123456789abcdefLL);
    const std::array<std::uint32_t, 6> expected{0xc004105cu, 0xfedcba98u, 0xfffffffeu, 0x12345678u, 0x76543211u, 0xfedcba98u};
    check(packet == storage.words.data(), "flip returned wrong packet address");
    check(std::equal(expected.begin(), expected.end(), packet), "flip packet lost argument bits");
    check(storage.buffer.cursor_up == packet + 6 && packet[6] == 0xdeadbeefu, "flip packet overran allocation");
    expectFailure([] { sceAgcDcbSetFlip(nullptr, 1, 0, 1, 0); });
    Storage exhausted;
    exhausted.buffer.cursor_down = exhausted.words.data() + 5;
    expectFailure([&] { sceAgcDcbSetFlip(&exhausted.buffer, 1, 0, 1, 0); });
    check(exhausted.buffer.cursor_up == exhausted.words.data(), "failed flip allocation advanced cursor");
    Storage acb;
    acb.words.fill(0xdeadbeefu);
    auto* wait = sceAgcAcbWaitUntilSafeForRendering(&acb.buffer, 0xfedcba98u, 2);
    const std::array<std::uint32_t, 4> expectedWait{0xc0021018u, 0xfedcba98u, 2, 0};
    check(wait == acb.words.data() && std::equal(expectedWait.begin(), expectedWait.end(), wait), "compute rendering wait packet mismatch");
    check(acb.buffer.cursor_up == wait + 4 && wait[4] == 0xdeadbeefu, "compute rendering wait overran allocation");
    expectFailure([] { sceAgcAcbWaitUntilSafeForRendering(nullptr, 1, 0); });
    Storage full;
    full.buffer.cursor_down = full.words.data() + 3;
    expectFailure([&] { sceAgcAcbWaitUntilSafeForRendering(&full.buffer, 1, 0); });
    check(full.buffer.cursor_up == full.words.data(), "failed compute rendering wait advanced cursor");
    Storage acbFlip;
    acbFlip.words.fill(0xdeadbeefu);
    auto* computeFlip = sceAgcAcbSetFlip(&acbFlip.buffer, 0xfedcba98u, -2, 0x12345678u, -0x123456789abcdefLL);
    check(computeFlip == acbFlip.words.data() && std::equal(expected.begin(), expected.end(), computeFlip), "compute flip packet mismatch");
    check(acbFlip.buffer.cursor_up == computeFlip + 6 && computeFlip[6] == 0xdeadbeefu, "compute flip overran allocation");
    expectFailure([] { sceAgcAcbSetFlip(nullptr, 1, 0, 1, 0); });
    Storage fullFlip;
    fullFlip.buffer.cursor_down = fullFlip.words.data() + 5;
    expectFailure([&] { sceAgcAcbSetFlip(&fullFlip.buffer, 1, 0, 1, 0); });
    check(fullFlip.buffer.cursor_up == fullFlip.words.data(), "failed compute flip advanced cursor");
    check(sceAgcSuspendPoint() == 0, "empty suspend failed");
}

void testUnregisteredFlipHandle() {
    struct Arguments { std::uint32_t handle; std::int32_t index; std::uint32_t mode; std::int64_t argument; };
    const std::array<Arguments, 3> cases{{{0x11111111u, 0x22222222, 0x33333333u, 0x44444444}, {1, 2, 3, 4}, {0x22222222u, 0x44444444, 0, 0}}};
    for (const auto& arguments : cases) {
        const auto refused = [&](auto write) {
            Storage storage;
            storage.words.fill(0xdeadbeefu);
            const bool isNull = write(storage.buffer) == nullptr;
            const bool untouched = std::all_of(storage.words.begin(), storage.words.end(), [](std::uint32_t word) { return word == 0xdeadbeefu; });
            return isNull && untouched && storage.buffer.cursor_up == storage.words.data();
        };
        check(refused([&](CommandBuffer& buffer) { return sceAgcDcbSetFlip(&buffer, arguments.handle, arguments.index, arguments.mode, arguments.argument); }), "graphics flip accepted an unregistered video output");
        check(refused([&](CommandBuffer& buffer) { return sceAgcAcbSetFlip(&buffer, arguments.handle, arguments.index, arguments.mode, arguments.argument); }), "compute flip accepted an unregistered video output");
        check(refused([&](CommandBuffer& buffer) { return sceAgcDcbWaitUntilSafeForRendering(&buffer, arguments.handle, static_cast<std::uint32_t>(arguments.index)); }), "graphics rendering wait accepted an unregistered video output");
        check(refused([&](CommandBuffer& buffer) { return sceAgcAcbWaitUntilSafeForRendering(&buffer, arguments.handle, static_cast<std::uint32_t>(arguments.index)); }), "compute rendering wait accepted an unregistered video output");
    }
}

void testDisplayBufferIndexRange(bool registered) {
    const auto writes = [](const auto& builder, std::int32_t index, const std::vector<std::uint32_t>& expected) {
        Storage storage;
        storage.words.fill(0xdeadbeefu);
        const auto* packet = builder(&storage.buffer, index);
        const bool untouched = std::all_of(storage.words.begin() + expected.size(), storage.words.end(), [](std::uint32_t word) { return word == 0xdeadbeefu; });
        return packet == (expected.empty() ? nullptr : storage.words.data()) && std::equal(expected.begin(), expected.end(), storage.words.begin()) && untouched && storage.buffer.cursor_up == storage.words.data() + expected.size();
    };
    const auto checkBuilders = [&](const auto& flip, const auto& wait) {
        for (const std::int32_t index : {-3, 16, 17, 0x22222222}) {
            check(writes(flip, index, {}), "a flip to a display buffer index outside -2 to 15 was written");
            check(writes(wait, index, {}), "a rendering wait for a display buffer index outside -2 to 15 was written");
        }
        for (const std::int32_t index : {-2, -1, 0, 15}) check(writes(flip, index, registered ? std::vector<std::uint32_t>{0xc004105cu, 1, static_cast<std::uint32_t>(index), 1, 0, 0} : std::vector<std::uint32_t>{}), "flip packet mismatch for a valid display buffer index");
        for (const std::int32_t index : {0, 15}) check(writes(wait, index, registered ? std::vector<std::uint32_t>{0xc0021018u, 1, static_cast<std::uint32_t>(index), 0} : std::vector<std::uint32_t>{}), "rendering wait packet mismatch for a valid display buffer index");
        for (const std::int32_t index : {-2, -1}) check(writes(wait, index, {0xc0021000u, 0, 0, 0}), "a rendering wait for a blank or black buffer is not empty");
    };
    checkBuilders([](CommandBuffer* buffer, std::int32_t index) { return sceAgcDcbSetFlip(buffer, 1, index, 1, 0); }, [](CommandBuffer* buffer, std::int32_t index) { return sceAgcDcbWaitUntilSafeForRendering(buffer, 1, static_cast<std::uint32_t>(index)); });
    checkBuilders([](CommandBuffer* buffer, std::int32_t index) { return sceAgcAcbSetFlip(buffer, 1, index, 1, 0); }, [](CommandBuffer* buffer, std::int32_t index) { return sceAgcAcbWaitUntilSafeForRendering(buffer, 1, static_cast<std::uint32_t>(index)); });
    for (const std::int32_t index : {-3, -1, 0, 16}) {
        expectFailure([&] { sceAgcDcbSetFlip(nullptr, 1, index, 1, 0); });
        expectFailure([&] { sceAgcAcbSetFlip(nullptr, 1, index, 1, 0); });
        expectFailure([&] { sceAgcDcbWaitUntilSafeForRendering(nullptr, 1, static_cast<std::uint32_t>(index)); });
        expectFailure([&] { sceAgcAcbWaitUntilSafeForRendering(nullptr, 1, static_cast<std::uint32_t>(index)); });
    }
}

void testRegisters() {
    Storage storage;
    const std::array<ShaderRegister, 3> registers{{{0x10, 7}, {0x11, 8}, {0x20, 9}}};
    Agc::Command::WriteRegisters(&storage.buffer, 0x76u, registers.data(), registers.size(), true, __func__);
    const std::array<std::uint32_t, 7> expected{0xc0027600u, 0x10, 7, 8, 0xc0017600u, 0x20, 9};
    check(std::equal(expected.begin(), expected.end(), storage.words.begin()), "register run packet mismatch");
    auto* packet = Agc::Command::WriteIndirectRegisters(&storage.buffer, 0x63u, registers.data(), 0x3ffeu, __func__);
    Agc::Command::PatchIndirectCount(packet, 0x63u, 1, __func__);
    check(packet[4] == 0x3fffu, "indirect register count mismatch");
    const auto before = storage.words;
    expectFailure([&] { Agc::Command::PatchIndirectCount(packet, 0x63u, 1, __func__); });
    expectFailure([&] { Agc::Command::PatchIndirectAddress(packet, 0x64u, registers.data(), __func__); });
    check(storage.words == before, "invalid indirect patch modified memory");
}

void testIndirectRegisterPatches() {
    using AddRegisters = int (APS5_VABI *)(std::uint32_t*, std::uint32_t);
    const std::array<ShaderRegister, 2> registers{{{0x10, 7}, {0x11, 8}}};
    const std::array<std::pair<std::uint32_t, AddRegisters>, 3> kinds{{{0x9fu, sceAgcSetCxRegIndirectPatchAddRegisters}, {0x63u, sceAgcSetShRegIndirectPatchAddRegisters}, {0x64u, sceAgcSetUcRegIndirectPatchAddRegisters}}};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        Storage storage;
        auto* packet = Agc::Command::WriteIndirectRegisters(&storage.buffer, kinds[i].first, registers.data(), 2, __func__);
        check(kinds[i].second(packet, 3) == 0 && packet[4] == 5, "indirect register patch did not add to the count");
        check(kinds[i].second(packet, 0x3fffu - 5u) == 0 && packet[4] == 0x3fffu, "indirect register patch did not reach the largest count");
        const auto before = storage.words;
        expectFailure([&] { kinds[i].second(packet, 1); });
        check(storage.words == before, "an overflowing indirect register patch modified the packet");
        expectFailure([&] { kinds[(i + 1) % kinds.size()].second(packet, 1); });
        check(storage.words == before, "an indirect register patch of another packet kind modified the packet");
    }
}

void testRegisterRange() {
    Storage storage;
    storage.words.fill(0xdeadbeefu);
    auto* packet = sceAgcCbSetShRegisterRangeDirect(&storage.buffer, 0x8c, nullptr, 4);
    auto expected = storage.words;
    expected.fill(0xdeadbeefu);
    expected[0] = 0xc0047600u;
    expected[1] = 0x8c;
    check(packet == storage.words.data(), "incorrect register range packet address");
    check(storage.buffer.cursor_up == storage.words.data() + 6, "incorrect register range allocation");
    check(storage.words == expected, "null register values modified payload or adjacent memory");
    const std::array<std::uint32_t, 4> values{1, 2, 3, 4};
    packet = sceAgcCbSetShRegisterRangeDirect(&storage.buffer, 0x90, values.data(), values.size());
    expected[6] = 0xc0047600u;
    expected[7] = 0x90;
    std::copy(values.begin(), values.end(), expected.begin() + 8);
    check(packet == storage.words.data() + 6 && storage.buffer.cursor_up == storage.words.data() + 12, "incorrect populated register range allocation");
    check(storage.words == expected, "register values were not copied correctly");
    const auto* misaligned = reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const unsigned char*>(values.data()) + 1);
    packet = sceAgcCbSetShRegisterRangeDirect(&storage.buffer, 0x8c, misaligned, 3);
    expected[12] = 0xc0037600u;
    expected[13] = 0x8c;
    expected[14] = 0x02000000u;
    expected[15] = 0x03000000u;
    expected[16] = 0x04000000u;
    check(packet == storage.words.data() + 12 && storage.buffer.cursor_up == storage.words.data() + 17, "incorrect misaligned register range allocation");
    check(storage.words == expected, "misaligned register values were not read byte for byte");
}

void testPacketPayloadAddress() {
    Storage storage;
    auto* packet = sceAgcCbSetShRegisterRangeDirect(&storage.buffer, 0x8c, nullptr, 4);
    std::uint32_t* payload = nullptr;
    check(sceAgcGetDataPacketPayloadAddress_0090(&payload, packet, 1) == 0 && payload == packet + 2, "incorrect register packet payload address");
    const std::array<std::uint32_t, 4> values{11, 22, 33, 44};
    std::copy(values.begin(), values.end(), payload);
    const std::array<std::uint32_t, 6> expected{0xc0047600u, 0x8c, 11, 22, 33, 44};
    check(std::equal(expected.begin(), expected.end(), packet), "payload write corrupted register packet");
    check(sceAgcGetDataPacketPayloadAddress_0090(&payload, packet, 0) == 0 && payload == packet + 1, "incorrect generic packet payload address");
    packet[0] = 0xffff1000u;
    check(sceAgcGetDataPacketPayloadAddress_0090(&payload, packet, 0) == 0 && payload == nullptr, "empty payload marker was not recognized");
    check(sceAgcGetDataPacketPayloadAddress_0090(&payload, packet, -1) == 0 && payload == packet + 2, "nonzero payload type did not skip two words");
    expectFailure([&] { sceAgcGetDataPacketPayloadAddress_0090(nullptr, packet, 1); });
    expectFailure([&] { sceAgcGetDataPacketPayloadAddress_0090(&payload, nullptr, 1); });
    auto* misaligned = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(packet) + 1);
    expectFailure([&] { sceAgcGetDataPacketPayloadAddress_0090(&payload, misaligned, 0); });
    check(payload == packet + 2, "invalid packet changed output address");
}

void testMemory() {
    Storage storage;
    Agc::Command::WriteDma(&storage.buffer, false, 1, 0, 0, 0x2000, 2, 0, 0x12345678, 16, 0, 1, 1, __func__);
    const std::array<std::uint32_t, 7> expected{0xc0055000u, 0xc0000001u, 0x12345678, 0, 0x2000, 0, 0x80000010u};
    check(std::equal(expected.begin(), expected.end(), storage.words.begin()), "DMA packet mismatch");
    std::uint64_t value = 0;
    auto* packet = Agc::Command::WriteWait(&storage.buffer, false, 1, 3, 0, 0, &value, 0x1122334455667788ull, 0xffffffffffffffffull, 32, __func__);
    check(packet[0] == 0xc0027904u && packet[4] == 0xc0079300u && packet[5] == 0x13u, "wait packet header mismatch");
    check(packet[8] == 0x55667788u && packet[9] == 0x11223344u && packet[12] == 2u, "wait reference or poll interval mismatch");
    sceAgcWaitRegMemPatchReference(packet, 7);
    check(packet[8] == 7 && packet[9] == 0x11223344u, "reference patch changed the high word");
    auto* truncated = Agc::Command::WriteWait(&storage.buffer, false, 0, 3, 0, 0, &value, 0x100000000ull, 0xffffffff00000001ull, 32, __func__);
    check(truncated[8] == 0u && truncated[9] == 1u, "32-bit wait did not keep the low halves of the reference and mask");
    sceAgcWaitRegMemPatchMask(packet, 0x0f0f0f0fu);
    check(packet[10] == 0x0f0f0f0fu && packet[11] == 0xffffffffu && packet[8] == 7, "64-bit mask patch changed the wrong word");
    sceAgcWaitRegMemPatchMask(truncated, 0xff00u);
    check(truncated[9] == 0xff00u && truncated[8] == 0u && truncated[10] == 2u, "32-bit mask patch changed the wrong word");
    for (auto* waitPacket : {packet, truncated}) {
        const auto lowMask = waitPacket == packet ? 7u : 3u;
        waitPacket[6] |= lowMask;
        waitPacket[7] = 0xa5fc0000u;
        const auto tag = waitPacket[2] & 0xffff0000u;
        const std::uintptr_t address = 0x123456789ab8ull;
        check(sceAgcWaitRegMemPatchAddress(waitPacket, reinterpret_cast<const volatile void*>(address)) == 0, "wait address patch failed");
        check(waitPacket[2] == (tag | 0x1234u) && waitPacket[3] == 0x56789ab8u, "wait wrapper address patch mismatch");
        check(waitPacket[6] == ((0x56789ab8u & ~lowMask) | lowMask) && waitPacket[7] == 0xa5fc1234u, "wait address patch did not preserve control bits");
        for (std::uint32_t comparison = 0; comparison <= 6; ++comparison) {
            const auto control = waitPacket[5] & ~7u;
            check(sceAgcWaitRegMemPatchCompareFunction(waitPacket, static_cast<std::uint8_t>(comparison)) == 0, "wait comparison patch failed");
            check(waitPacket[5] == (control | comparison), "wait comparison patch changed control bits");
        }
        const auto beforeComparison = storage.words;
        for (std::uint32_t comparison = 7; comparison <= 255; ++comparison) {
            expectFailure([&] { sceAgcWaitRegMemPatchCompareFunction(waitPacket, static_cast<std::uint8_t>(comparison)); });
        }
        check(storage.words == beforeComparison, "a rejected wait comparison patch modified packet memory");
    }
    const auto beforeAddress = storage.words;
    expectFailure([&] { sceAgcWaitRegMemPatchAddress(packet, reinterpret_cast<const volatile void*>(std::uintptr_t{0x123456789ab4u})); });
    expectFailure([&] { sceAgcWaitRegMemPatchAddress(truncated, reinterpret_cast<const volatile void*>(std::uintptr_t{0x123456789ab2u})); });
    check(storage.words == beforeAddress, "a misaligned wait address patch modified packet memory");
    check(sceAgcWaitRegMemPatchAddress(truncated, reinterpret_cast<const volatile void*>(std::uintptr_t{0x123456789ab4u})) == 0 && truncated[3] == 0x56789ab4u, "32-bit wait rejected a 4-byte aligned address");
    const auto beforeWideAddress = storage.words;
    expectFailure([&] { sceAgcWaitRegMemPatchAddress(packet, reinterpret_cast<const volatile void*>(std::uintptr_t{0x1000000000008u})); });
    expectFailure([&] { sceAgcWaitRegMemPatchAddress(truncated, reinterpret_cast<const volatile void*>(std::uintptr_t{0x1000000000004u})); });
    check(storage.words == beforeWideAddress, "a wait address above 48 bits modified packet memory");
    const auto beforeMask = storage.words;
    check(sceAgcWaitRegMemPatchMask(packet + 4, 1) == static_cast<int>(0x8a6c000cu), "a mask patch of a bare WAIT_REG_MEM_64 did not report an invalid packet");
    check(storage.words == beforeMask, "invalid mask patch modified packet memory");

    Storage acquireStorage;
    auto* acquire = sceAgcDcbAcquireMem(&acquireStorage.buffer, 0, 0x1200u, 0x567u, nullptr, 0x1000, 0);
    check(acquire[0] == Agc::Command::Header(0x58u, 8), "acquire mem header mismatch");
    check(acquire[1] == 0x1200u, "acquire mem engine bit was set");
    check(sceAgcAcquireMemSetEngine(acquire, 1) == 0, "sceAgcAcquireMemSetEngine failed");
    check(acquire[1] == 0x80001200u, "acquire mem engine bit was not set to 1");
    check(sceAgcAcquireMemSetEngine(acquire, 0) == 0, "sceAgcAcquireMemSetEngine failed");
    check(acquire[1] == 0x1200u, "acquire mem engine bit was not cleared to 0");
    check(sceAgcAcquireMemSetEngine(acquire, 1) == 0, "sceAgcAcquireMemSetEngine failed");
    check(acquire[1] == 0x80001200u, "acquire mem engine bit was not set to 1");
    check(sceAgcAcquireMemSetEngine(acquire, 2) == 0, "sceAgcAcquireMemSetEngine failed with engine 2");
    check(acquire[1] == 0x1200u, "engine 2 did not clear the engine bit");
    check(sceAgcAcquireMemSetEngine(acquire, 3) == 0, "sceAgcAcquireMemSetEngine failed with engine 3");
    check(acquire[1] == 0x80001200u, "engine 3 did not set the engine bit");
    check(sceAgcAcquireMemSetEngine(acquire, 4) == 0, "sceAgcAcquireMemSetEngine failed with engine 4");
    check(acquire[1] == 0x1200u, "engine 4 did not clear the engine bit");
    check(sceAgcAcquireMemSetEngine(acquire, static_cast<std::uint8_t>(0xffffffffu)) == 0, "sceAgcAcquireMemSetEngine failed with 0xffffffff");
    check(acquire[1] == 0x80001200u, "0xffffffff did not set the engine bit");
    check(sceAgcAcquireMemSetEngine(acquire, 0) == 0, "sceAgcAcquireMemSetEngine failed");
    check(acquire[1] == 0x1200u, "acquire mem engine bit was not cleared to 0");
    check(sceAgcAcquireMemSetEngine(acquire, 0xffu) == 0, "sceAgcAcquireMemSetEngine failed with 0xff");
    check(acquire[1] == 0x80001200u, "0xff did not set the engine bit");
    check(sceAgcAcquireMemSetEngine(acquire, 0) == 0, "sceAgcAcquireMemSetEngine failed");
    check(acquire[1] == 0x1200u, "acquire mem engine bit was not cleared to 0");
    const auto beforeAcquire = acquireStorage.words;
    expectFailure([&] { sceAgcAcquireMemSetEngine(nullptr, 0); });
    auto* misalignedAcquire = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(acquire) + 1);
    expectFailure([&] { sceAgcAcquireMemSetEngine(misalignedAcquire, 0); });
    check(acquireStorage.words == beforeAcquire, "invalid acquire engine patch modified packet memory");
    std::uint32_t wrongAcquire[8] = {0xc0065000u, 0x12345678u};
    check(sceAgcAcquireMemSetEngine(wrongAcquire, 0) == static_cast<int>(0x8a6c000c), "non-ACQUIRE_MEM packet did not return 0x8a6c000c");
    check(wrongAcquire[0] == 0xc0065000u && wrongAcquire[1] == 0x12345678u, "non-ACQUIRE_MEM packet was modified");
    check(sceAgcAcquireMemSetEngine(wrongAcquire, 1) == static_cast<int>(0x8a6c000c), "non-ACQUIRE_MEM packet did not return 0x8a6c000c with engine 1");
    check(wrongAcquire[0] == 0xc0065000u && wrongAcquire[1] == 0x12345678u, "non-ACQUIRE_MEM packet was modified with engine 1");

    std::uint32_t customLengthAcquire[4] = {Agc::Command::Header(0x58u, 4), 0x4321u, 0, 0};
    check(sceAgcAcquireMemSetEngine(customLengthAcquire, 1) == 0, "custom length acquire mem failed");
    check(customLengthAcquire[1] == 0x80004321u, "custom length acquire mem engine bit was not set");

    auto* acbAcquire = sceAgcAcbAcquireMem(&acquireStorage.buffer, 0x567u, nullptr, 0x1000, 0);
    check(acbAcquire[1] == 0u, "ACB acquire mem did not select engine 0");
    check(sceAgcAcquireMemSetEngine(acbAcquire, 0) == 0, "sceAgcAcquireMemSetEngine failed on ACB acquire");
    check(acbAcquire[1] == 0u, "ACB acquire mem engine bit was not cleared to 0");
}

void testUnmappedPatchPackets() {
    auto* unmapped = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    const auto* address = reinterpret_cast<const volatile void*>(std::uintptr_t{0x123456789ab8u});
    static const std::array<std::uint32_t, 14> readOnlyWait{0xc0027904u, 0x342u, 0xc8010000u, 0, 0xc0053c00u, 0x13u, 0, 0, 0, 0xffffffffu, 2, 0xc0017904u, 0x342u, 0xc8000000u};
    auto writableWait = readOnlyWait;
    check(sceAgcWaitRegMemPatchAddress(writableWait.data(), address) == 0 && writableWait[3] == 0x56789ab8u, "read-only wait fixture is not a valid wait packet");
    expectFailure([&] { sceAgcWaitRegMemPatchAddress(unmapped, address); });
    expectFailure([&] { sceAgcWaitRegMemPatchAddress(const_cast<std::uint32_t*>(readOnlyWait.data()), address); });
    check(readOnlyWait[3] == 0 && readOnlyWait[6] == 0, "a wait address patch of a read-only packet changed it");
    static const std::array<std::uint32_t, 8> readOnlyAcquire{0xc0065800u, 0x1200u};
    auto writableAcquire = readOnlyAcquire;
    check(sceAgcAcquireMemSetEngine(writableAcquire.data(), 1) == 0 && writableAcquire[1] == 0x80001200u, "read-only acquire fixture is not an ACQUIRE_MEM packet");
    expectFailure([&] { sceAgcAcquireMemSetEngine(unmapped, 1); });
    expectFailure([&] { sceAgcAcquireMemSetEngine(const_cast<std::uint32_t*>(readOnlyAcquire.data()), 1); });
    check(readOnlyAcquire[1] == 0x1200u, "an engine patch of a read-only packet changed it");
}

void testUnmappedWorkloadIds() {
    Storage dcb;
    const std::uint32_t record[8] = {};
    check(sceAgcDriverRegisterWorkloadStream(1, record) == 0, "workload stream registration failed");
    const auto* unmapped = reinterpret_cast<const std::uint32_t*>(std::uintptr_t{0x10});
    check(sceAgcDcbSetWorkloadsActive(&dcb.buffer, 1, unmapped, 2) == nullptr, "unreadable workload ids accepted");
    check(dcb.buffer.cursor_up == dcb.words.data(), "unreadable workload ids advanced the cursor");
    check(sceAgcDriverUnregisterWorkloadStream(1) == 0, "workload stream unregistration failed");
}

void testWaitPatchesOfOtherPackets() {
    constexpr int invalidPacket = static_cast<int>(0x8a6c000cu);
    const auto* misaligned = reinterpret_cast<const volatile void*>(std::uintptr_t{0x1002u});
    using Words = std::array<std::uint32_t, 16>;
    const Words wait32{0xc0027904u, 0x342u, 0xc8010000u, 0, 0xc0053c00u, 0x13u, 0, 0, 0, 0xffffffffu, 2, 0xc0017904u, 0x342u, 0xc8000000u};
    std::vector<Words> others;
    others.push_back(Words{Agc::Command::Header(0x10u, 16)});
    others.push_back(Words{0xffff1000u});
    others.push_back(Words{Agc::Command::Header(0x37u, 6), 0x100u});
    others.push_back(Words{0xc0007904u, 0x342u});
    for (const std::uint32_t index : {1u, 2u, 4u}) {
        auto other = wait32;
        other[index] = index == 1 ? 0x343u : index == 2 ? 0xc6000000u : Agc::Command::Header(0x10u, 7);
        others.push_back(other);
    }
    for (auto& other : others) {
        const auto before = other;
        check(sceAgcWaitRegMemPatchAddress(other.data(), misaligned) == invalidPacket, "a wait address patch of another packet did not report an invalid packet");
        check(sceAgcWaitRegMemPatchReference(other.data(), 1) == invalidPacket, "a wait reference patch of another packet did not report an invalid packet");
        check(sceAgcWaitRegMemPatchMask(other.data(), 1) == invalidPacket, "a wait mask patch of another packet did not report an invalid packet");
        check(sceAgcWaitRegMemPatchCompareFunction(other.data(), 7) == invalidPacket, "a wait comparison patch of another packet did not report an invalid packet");
        check(other == before, "a wait patch of another packet changed it");
    }
    auto mismatched = wait32;
    mismatched[4] = 0xc0079300u;
    const auto before = mismatched;
    expectFailure([&] { sceAgcWaitRegMemPatchReference(mismatched.data(), 1); });
    expectFailure([&] { sceAgcWaitRegMemPatchMask(mismatched.data(), 1); });
    check(mismatched == before, "a wait whose size differs from its tag was patched");
}

void testPredicatedPatches() {
    alignas(8) static std::array<std::uint32_t, 4> target{};
    const auto patchBoth = [](const char* name, auto build, auto patch) {
        Storage plain;
        Storage predicated;
        build(&plain.buffer);
        build(&predicated.buffer);
        check(sceAgcSetRangePredication(predicated.words.data(), predicated.buffer.cursor_up, 1) == 0 && (predicated.words[0] & 1u) != 0, "a built packet was not predicated");
        check(patch(plain.words.data()) == 0, "a patch of a built packet failed");
        try {
            check(patch(predicated.words.data()) == 0, "a patch of a predicated packet failed");
        } catch (const std::exception& error) {
            throw std::runtime_error(std::string("a patch refused a predicated packet: ") + name + ": " + error.what());
        }
        check(sceAgcSetRangePredication(plain.words.data(), plain.buffer.cursor_up, 1) == 0, "a patched packet was not predicated");
        check(predicated.words == plain.words, "a patch of a predicated packet cleared a predicate bit or wrote other words");
    };
    const auto address = reinterpret_cast<std::uint64_t>(target.data());
    for (const std::uint8_t size : {0, 1}) {
        const auto wait = [size](CommandBuffer* buffer) { sceAgcDcbWaitRegMem(buffer, size, 3, 0, 0, target.data(), 1, 1, 16); };
        patchBoth("wait address", wait, [](std::uint32_t* packet) { return sceAgcWaitRegMemPatchAddress(packet, target.data() + 2); });
        patchBoth("wait reference", wait, [](std::uint32_t* packet) { return sceAgcWaitRegMemPatchReference(packet, 7); });
        patchBoth("compute wait mask", [size](CommandBuffer* buffer) { sceAgcAcbWaitRegMem(buffer, size, 3, 0, target.data(), 1, 1, 16); }, [](std::uint32_t* packet) { return sceAgcWaitRegMemPatchMask(packet, 7); });
    }
    patchBoth("DMA_DATA", [address](CommandBuffer* buffer) { sceAgcDcbDmaData(buffer, 0, 0, 0, address, 2, 0, 1, 4, 0, 1, 1); }, [address](std::uint32_t* packet) { return sceAgcDmaDataPatchSetDstAddressOrOffset(packet, address + 8); });
    patchBoth("jump", [](CommandBuffer* buffer) { sceAgcDcbJump(buffer, 0, 0, target.data(), 2); }, [](std::uint32_t* packet) { return sceAgcJumpPatchSetTarget(packet, target.data() + 2, 1); });
    patchBoth("branch", [](CommandBuffer* buffer) { sceAgcCbBranch(buffer, 1, 0, reinterpret_cast<const std::uint64_t*>(target.data()), 0, 0, 0, target.data(), 2, 0, target.data(), 0); }, [](std::uint32_t* packet) { return sceAgcBranchPatchSetThenTarget(packet, target.data() + 2, 1); });
    patchBoth("indirect registers", [](CommandBuffer* buffer) { sceAgcDcbSetShRegistersIndirect(buffer, reinterpret_cast<const ShaderRegister*>(target.data()), 1); }, [](std::uint32_t* packet) { return sceAgcSetShRegIndirectPatchSetNumRegisters(packet, 2); });
    patchBoth("RELEASE_MEM", [](CommandBuffer* buffer) { sceAgcCbReleaseMem(buffer, 0x28, 0, 1, 0, reinterpret_cast<const Label*>(target.data()), 2, 1, 0, 0, 0, 0); }, [](std::uint32_t* packet) { return sceAgcQueueEndOfPipeActionPatchData(packet, 9); });
    patchBoth("REWIND", [](CommandBuffer* buffer) { sceAgcDcbRewind(buffer, 0); }, [](std::uint32_t* packet) { return sceAgcRewindPatchSetRewindState(packet, 1); });
    patchBoth("NOP", [](CommandBuffer* buffer) { sceAgcDcbClearState(buffer, 1); }, [](std::uint32_t* packet) { return sceAgcSetNop(packet); });
}

void testEndOfPipePatches() {
    std::array<std::uint32_t, 8> packet{};
    packet[0] = Agc::Command::Header(0x49u, 8);
    packet[1] = 0xf0000fffu;
    packet[2] = 2u << 29u;
    check(sceAgcQueueEndOfPipeActionPatchData(packet.data(), 0x1122334455667788ull) == 0, "end-of-pipe data patch failed");
    check(packet[5] == 0x55667788u && packet[6] == 0x11223344u, "64-bit end-of-pipe data patch did not write both halves");
    packet[2] = 1u << 29u;
    check(sceAgcQueueEndOfPipeActionPatchData(packet.data(), 0x0badf00du) == 0, "32-bit end-of-pipe data patch failed");
    check(packet[5] == 0x0badf00du && packet[6] == 0u, "32-bit end-of-pipe data patch wrote the wrong words");
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(packet.data(), 0x100000000ull); });
    check(packet[5] == 0x0badf00du && packet[6] == 0u, "a rejected 32-bit data patch changed the packet");
    check(sceAgcQueueEndOfPipeActionPatchGcrCntl(packet.data(), 0x0a5u) == 0, "end-of-pipe GCR control patch failed");
    check(packet[1] == (0xf0000fffu | (0x0a5u << 12u)), "end-of-pipe GCR control patch did not keep the other control bits");
    check(sceAgcQueueEndOfPipeActionPatchGcrCntl(packet.data(), 0x100u) == 0 && packet[1] == (0xf0000fffu | (0x300u << 12u)), "end-of-pipe GCR control 0x100 did not gain 0x200");
    check(sceAgcQueueEndOfPipeActionPatchGcrCntl(packet.data(), 0x200u) == 0 && packet[1] == (0xf0000fffu | (0x200u << 12u)), "end-of-pipe GCR control 0x200 changed");
    const auto before = packet;
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchGcrCntl(packet.data(), 0x1000u); });
    check(packet == before, "a rejected GCR control patch changed the packet");
    std::array<std::uint32_t, 8> gds{};
    gds[0] = Agc::Command::Header(0x49u, 8);
    gds[2] = 5u << 29u;
    gds[5] = 0x00020010u;
    const auto gdsBefore = gds;
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(gds.data(), 1); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(gds.data(), 0x100000000ull); });
    check(gds == gdsBefore, "a rejected GDS release data patch changed the packet");
    check(sceAgcQueueEndOfPipeActionPatchData(gds.data(), 0) == 0 && gds == gdsBefore, "zero data patch changed the GDS offset and size");
    std::array<std::uint32_t, 8> interruptOnly{};
    interruptOnly[0] = Agc::Command::Header(0x49u, 8);
    interruptOnly[2] = 4u << 24u;
    const auto interruptBefore = interruptOnly;
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(interruptOnly.data(), 1); });
    check(interruptOnly == interruptBefore, "a rejected interrupt-only data patch changed the packet");
    check(sceAgcQueueEndOfPipeActionPatchData(interruptOnly.data(), 0) == 0 && interruptOnly == interruptBefore, "zero data patch changed an interrupt-only release");
    interruptOnly[3] = 0x1000u;
    const auto addressed = interruptOnly;
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(interruptOnly.data(), 0); });
    check(interruptOnly == addressed, "an interrupt-only release with an address accepted a data patch");
    constexpr int invalidPacket = static_cast<int>(0x8a6c000cu);
    for (const auto header : {Agc::Command::Header(0x47u, 6), Agc::Command::Header(0x37u, 8), Agc::Command::Header(0x10u, 8), 0xffff1000u, 0u}) {
        packet[0] = header;
        const auto foreign = packet;
        check(sceAgcQueueEndOfPipeActionPatchData(packet.data(), 0x100000000ull) == invalidPacket, "a data patch of another packet did not report an invalid packet");
        check(sceAgcQueueEndOfPipeActionPatchGcrCntl(packet.data(), 0x1000u) == invalidPacket, "a GCR control patch of another packet did not report an invalid packet");
        check(sceAgcQueueEndOfPipeActionPatchType(packet.data(), 0x40u) == invalidPacket, "a type patch of another packet did not report an invalid packet");
        check(packet == foreign, "a data, GCR control or type patch of another packet changed it");
    }
    packet[0] = Agc::Command::Header(0x49u, 6);
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(packet.data(), 1); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchGcrCntl(packet.data(), 1); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchType(packet.data(), 0x28u); });
    packet[0] = before[0];
    check(packet == before, "a data, GCR control or type patch of a short RELEASE_MEM changed it");
    const auto unmapped = reinterpret_cast<std::uint32_t*>(std::uintptr_t{0x10});
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(unmapped, 0); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchGcrCntl(unmapped, 0); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchType(unmapped, 0); });
    static const std::uint32_t readOnly[8] = {0xc0064900u, 0, 2u << 29u, 0, 0, 0, 0, 0};
    auto* readOnlyPacket = const_cast<std::uint32_t*>(readOnly);
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchData(readOnlyPacket, 1); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchGcrCntl(readOnlyPacket, 0x0a5u); });
    expectFailure([&] { sceAgcQueueEndOfPipeActionPatchType(readOnlyPacket, 0x28); });
    check(readOnly[1] == 0 && readOnly[5] == 0 && readOnly[6] == 0, "a patch of a read-only packet changed it");
}

struct AtomicGdsAllocation {
    Storage storage;
    std::uint32_t capacity = 15;
    std::uint32_t calls = 0;
    bool accepted = true;
};

bool APS5_VABI growAtomicGds(CommandBuffer* buffer, std::uint32_t count, void* userData) {
    auto& allocation = *static_cast<AtomicGdsAllocation*>(userData);
    check(count == 15, "atomic GDS allocation omitted packet or reserved words");
    ++allocation.calls;
    if (!allocation.accepted) return false;
    buffer->bottom = allocation.storage.words.data();
    buffer->top = buffer->bottom + allocation.capacity;
    buffer->cursor_up = buffer->bottom;
    buffer->cursor_down = buffer->top;
    return true;
}

void testAtomicGds() {
    Storage storage;
    storage.words.fill(0xdeadbeefu);
    storage.buffer.cursor_up += 2;
    auto* packet = sceAgcAcbAtomicGds_0900(&storage.buffer, 0xffffffffu, 1, 0xffffffffu, 0xffffffffu,
        0xabcd, 0xfedc, 0x12345678u, 0x87654321u, 0xfedcba9876543210ull, 0x0123456789abcdefull);
    const std::array<std::uint32_t, 11> expected{
        0xc0091d00u, 0x001500ffu, 0x13fu, 0xabcdu, 0xfedcu, 0x00340078u,
        0x87654321u, 0x76543210u, 0xfedcba98u, 0x89abcdefu, 0x01234567u};
    check(packet == storage.words.data() + 2, "atomic GDS returned the wrong packet address");
    check(std::equal(expected.begin(), expected.end(), packet), "atomic GDS packet or guest ABI mismatch");
    check(storage.buffer.cursor_up == packet + expected.size(), "atomic GDS did not advance by eleven words");
    check(storage.words[0] == 0xdeadbeefu && storage.words[1] == 0xdeadbeefu &&
        std::all_of(storage.words.begin() + 13, storage.words.end(), [](auto word) { return word == 0xdeadbeefu; }),
        "atomic GDS wrote outside its packet");

    const std::array<std::array<std::uint32_t, 3>, 9> controls{{
        {0, 0, 0}, {0, 1, 0x00020000u}, {0, 2, 0}, {0, 0xffffffffu, 0},
        {0x20u, 1, 0x00040020u}, {0x40u, 1, 0x00120040u},
        {0x200u, 1, 0x00030000u}, {0xfffffd00u, 0, 0}, {0xffu, 1, 0x001400ffu}}};
    for (const auto& entry : controls) {
        Storage controlStorage;
        auto* controlPacket = sceAgcAcbAtomicGds_0900(&controlStorage.buffer, entry[0], entry[1],
            0xfffffffeu, 0xffffffc0u, 0, 0, 0xff00ff00u, 0, 0, 0);
        std::array<std::uint32_t, 11> controlExpected{};
        controlExpected[0] = 0xc0091d00u;
        controlExpected[1] = entry[2];
        check(std::equal(controlExpected.begin(), controlExpected.end(), controlPacket), "atomic GDS control or field masking mismatch");
    }

    auto emit = [](CommandBuffer* buffer) {
        return sceAgcAcbAtomicGds_0900(buffer, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    };
    Storage exact;
    exact.buffer.cursor_down = exact.words.data() + 15;
    exact.buffer.reserved_dw = 4;
    check(emit(&exact.buffer) == exact.words.data() && exact.buffer.cursor_up == exact.words.data() + 11,
        "atomic GDS rejected an exact fit with reserved space");
    const auto exactBefore = exact.words;
    expectFailure([&] { emit(&exact.buffer); });
    check(exact.words == exactBefore && exact.buffer.cursor_up == exact.words.data() + 11,
        "atomic GDS overwrote reserved space");
    Storage exhausted;
    exhausted.buffer.cursor_down = exhausted.words.data() + 10;
    const auto before = exhausted.words;
    expectFailure([&] { emit(&exhausted.buffer); });
    check(exhausted.words == before && exhausted.buffer.cursor_up == exhausted.words.data(),
        "failed atomic GDS allocation modified the buffer");
    expectFailure([&] { emit(nullptr); });

    Storage noDown;
    noDown.buffer.top = noDown.words.data() + 11;
    noDown.buffer.cursor_down = nullptr;
    check(emit(&noDown.buffer) == noDown.words.data() && noDown.buffer.cursor_up == noDown.buffer.top,
        "atomic GDS did not honor a buffer with no down cursor");

    AtomicGdsAllocation allocation;
    CommandBuffer growing{nullptr, nullptr, nullptr, nullptr, growAtomicGds, &allocation, 4};
    check(emit(&growing) == allocation.storage.words.data() && allocation.calls == 1 &&
        growing.cursor_up == allocation.storage.words.data() + 11, "atomic GDS did not use the guest allocation callback");
    const std::array<std::uint32_t, 11> zeroPacket{0xc0091d00u};
    check(std::equal(zeroPacket.begin(), zeroPacket.end(), allocation.storage.words.begin()),
        "atomic GDS callback allocation produced the wrong packet");
    for (const bool accepted : {false, true}) {
        AtomicGdsAllocation failure;
        failure.accepted = accepted;
        failure.capacity = 14;
        const auto failureBefore = failure.storage.words;
        CommandBuffer failed{nullptr, nullptr, nullptr, nullptr, growAtomicGds, &failure, 4};
        expectFailure([&] { emit(&failed); });
        check(failure.calls == 1 && failure.storage.words == failureBefore &&
            failed.cursor_up == (accepted ? failure.storage.words.data() : nullptr),
            "atomic GDS wrote a packet after failed or insufficient allocation");
    }
}

void testCopyDataAndComputeEvents() {
    Storage graphics;
    const auto* copy = sceAgcDcbCopyData(&graphics.buffer, 4, 1, 0x1122334450ull, 0xb, 2, 0x12345678u, 0, 1);
    const std::array<std::uint32_t, 6> graphicsExpected{0xc0044000u, 0x42104205u, 0x12345678u, 0, 0x22334450u, 0x11u};
    check(copy == graphics.words.data() && std::equal(graphicsExpected.begin(), graphicsExpected.end(), graphics.words.begin()), "graphics COPY_DATA packet mismatch");
    Storage wide;
    sceAgcDcbCopyData(&wide.buffer, 4, 0, 0x1000, 0xa, 0, 0x100000000ull, 1, 0);
    check(wide.words[1] == 0x00010205u && wide.words[2] == 0 && wide.words[3] == 1, "a 64-bit immediate COPY_DATA lost its high word");
    Storage compute;
    sceAgcAcbCopyData(&compute.buffer, 2, 0, 0x4000, 5, 0, 7, 0, 0);
    const std::array<std::uint32_t, 6> computeExpected{0xc0044000u, 0x205u, 7, 0, 0x4000u, 0};
    check(std::equal(computeExpected.begin(), computeExpected.end(), compute.words.begin()), "compute COPY_DATA packet mismatch");
    const std::array<std::uint32_t, 6> maskedExpected{0xc0044000u, 0x205u, 1, 0, 0x4000u, 0};
    Storage maskedItemSize;
    const auto* maskedItemSizePacket = sceAgcAcbCopyData(&maskedItemSize.buffer, 2, 0, 0x4000, 5, 0, 1, 2, 0);
    check(maskedItemSizePacket == maskedItemSize.words.data() && std::equal(maskedExpected.begin(), maskedExpected.end(), maskedItemSize.words.begin()) && maskedItemSize.buffer.cursor_up == maskedItemSize.words.data() + maskedExpected.size(), "an ACB item size of 2 did not keep one bit");
    Storage maskedWriteConfirm;
    const auto* maskedWriteConfirmPacket = sceAgcAcbCopyData(&maskedWriteConfirm.buffer, 2, 0, 0x4000, 5, 0, 1, 0, 2);
    check(maskedWriteConfirmPacket == maskedWriteConfirm.words.data() && std::equal(maskedExpected.begin(), maskedExpected.end(), maskedWriteConfirm.words.begin()) && maskedWriteConfirm.buffer.cursor_up == maskedWriteConfirm.words.data() + maskedExpected.size(), "an ACB write confirm of 2 did not keep one bit");
    check(sceAgcDcbCopyDataGetSize() == 24 && sceAgcAcbCopyDataGetSize() == 24, "COPY_DATA packet sizes");
    Storage events;
    sceAgcAcbEventWrite(&events.buffer, 7, nullptr);
    sceAgcAcbEventWrite(&events.buffer, 0x16, nullptr);
    const std::array<std::uint32_t, 4> eventsExpected{0xc0004600u, 0x407u, 0xc0004600u, 0x16u};
    check(std::equal(eventsExpected.begin(), eventsExpected.end(), events.words.begin()), "compute EVENT_WRITE packet mismatch");
    Storage refused;
    refused.words.fill(0xa5a5a5a5u);
    const auto refusedWords = refused.words;
    const auto* refusedCursor = refused.buffer.cursor_up;
    expectFailure([&] { sceAgcAcbEventWrite(&refused.buffer, 0x40, nullptr); });
    check(refused.words == refusedWords && refused.buffer.cursor_up == refusedCursor, "a refused packet changed the command buffer");
    check(sceAgcAcbEventWriteGetSize(7) == 8, "compute EVENT_WRITE packet size");
}

void testDebugRaiseException() {
    int result = -1;
    try {
        result = sceAgcDebugRaiseException(0x1234abcdu);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("debug exception stopped the caller: ") + error.what());
    }
    check(result == 0, "debug exception did not return 0");
}

template <typename TRead>
int readDefaultRange(TRead read, void* destination, std::uint32_t first, std::uint32_t last, std::uint32_t instance) {
    if constexpr (requires { read(destination, first, last, instance); }) {
        return read(destination, first, last, instance);
    } else {
        return read(destination, first);
    }
}

std::map<std::uint32_t, std::uint32_t> expectedContextRegisters(std::uint32_t version) {
    std::map<std::uint32_t, std::uint32_t> values;
    for (const auto* root : {sceAgcGetRegisterDefaults2(version), sceAgcGetRegisterDefaults2Internal(version)}) {
        ShaderRegister** blocks = nullptr;
        std::uint32_t count = 0;
        std::memcpy(&blocks, root, sizeof(blocks));
        std::memcpy(&count, static_cast<const unsigned char*>(root) + 0x20, sizeof(count));
        if (count != 0) check(blocks != nullptr && *blocks != nullptr, "context defaults have no source block");
        for (std::uint32_t index = 0; index < count; ++index) values[(*blocks)[index].offset] = (*blocks)[index].value;
    }
    return values;
}

void testDefaultRangesBeforeInit() {
    for (const auto first : {0u, 4u, 8u}) {
        check(readDefaultRange(sceAgcGetDefaultCxStateFlat, nullptr, first, first == 8 ? 4u : first, 0xffffffffu) == 0, "empty context range inspected the ignored pointer or instance");
    }
    for (const auto instance : {0u, 1u}) {
        std::array<std::uint32_t, 32> words;
        words.fill(0xdeadbeefu);
        check(readDefaultRange(sceAgcGetDefaultCxStateFlat, words.data(), 0, words.size(), instance) == 0, "uninitialized context range failed");
        check(std::all_of(words.begin(), words.end(), [](auto word) { return word == 0xdeadbeefu; }), "uninitialized context range wrote output");
    }
}

void testInitializedDefaultRanges() {
    for (const auto instance : {0u, 1u}) {
        const auto values = expectedContextRegisters(instance == 0 ? 8u : 13u);
        check(!values.empty() && values.rbegin()->first < 1024, "context fixture exceeds the register range");
        std::array<std::uint32_t, 1025> words;
        words.fill(0xdeadbeefu);
        check(readDefaultRange(sceAgcGetDefaultCxStateFlat, words.data(), 0, 1024, instance) == 0, "initialized context range failed");
        for (std::uint32_t index = 0; index < 1024; ++index) {
            const auto found = values.find(index);
            const auto expected = index > values.rbegin()->first + 1 ? 0xdeadbeefu : found == values.end() ? 0u : found->second;
            check(words[index] == expected, "context range mixed versions, register banks, holes or untouched tail");
        }
        check(words.back() == 0xdeadbeefu, "context range wrote past its output");
        const auto before = words;
        check(readDefaultRange(sceAgcGetDefaultCxStateFlat, words.data(), 9, 9, instance) == 0 && words == before, "empty initialized context range changed output");
        check(readDefaultRange(sceAgcGetDefaultCxStateFlat, nullptr, 0, 1, instance) == static_cast<int>(0x80890001u), "null populated context destination was accepted");
        std::array<std::uint32_t, 4> tail{0xdeadbeefu, 0xdeadbeefu, 0xdeadbeefu, 0xdeadbeefu};
        check(readDefaultRange(sceAgcGetDefaultCxStateFlat, tail.data(), 0xfffffffeu, 0xffffffffu, instance) == 0, "high context range failed");
        check(tail == std::array<std::uint32_t, 4>{0, 0xdeadbeefu, 0xdeadbeefu, 0xdeadbeefu}, "context reader filled beyond its terminal zero");
    }
    check(sceAgcInit(8) == 0 && sceAgcInit(13) == 0, "existing context default instances were not reused");
    check(sceAgcInit(7) == static_cast<int>(0x8a6c0004u), "a third context default version was accepted");
    expectFailure([] { readDefaultRange(sceAgcGetDefaultCxStateFlat, nullptr, 0, 1, 2); });
}

void testZeroDefaults() {
    testDefaultRangesBeforeInit();
    check(sceAgcInit(0) == 0, "version-zero initialization failed");
    std::array<std::uint32_t, 1025> first;
    first.fill(0xdeadbeefu);
    check(readDefaultRange(sceAgcGetDefaultCxStateFlat, first.data(), 0, 1024, 0) == 0, "version-zero context read failed");
    const auto values = expectedContextRegisters(0);
    check(!values.empty() && values.rbegin()->first < 1024, "version-zero fixture has no bounded defaults");
    for (std::uint32_t index = 0; index < first.size(); ++index) {
        const auto found = values.find(index);
        const auto expected = index > values.rbegin()->first + 1 ? 0xdeadbeefu : found == values.end() ? 0u : found->second;
        check(first[index] == expected, "version-zero defaults were not constructed");
    }
    check(sceAgcInit(13) == 0, "second version initialization failed");
    auto retained = first;
    check(readDefaultRange(sceAgcGetDefaultCxStateFlat, retained.data(), 0, 1024, 0) == 0 && retained == first, "initializing a second version replaced version zero");
    std::uint32_t second = 0xdeadbeefu;
    check(readDefaultRange(sceAgcGetDefaultCxStateFlat, &second, 0x206, 0x207, 1) == 0 && second == expectedContextRegisters(13).at(0x206), "second version did not occupy the other slot");
    check(sceAgcInit(8) == static_cast<int>(0x8a6c0004u), "version zero did not consume a context slot");
    check(sceAgcInit(0) == 0 && sceAgcInit(13) == 0, "occupied context versions could not be reused");
    retained.fill(0xdeadbeefu);
    check(readDefaultRange(sceAgcGetDefaultCxStateFlat, retained.data(), 0, 1024, 0) == 0 && retained == first, "reusing version zero changed its defaults");
}

void testDefaults() {
    testDefaultRangesBeforeInit();
    std::uint32_t state = 0x12345678;
    check(sceAgcInit_0090(&state, 8) == 0 && state == 0x12345678, "AGC initialization failed or modified caller state");
    check(sceAgcInit_0090(&state, 13) == 0 && state == 0x12345678, "AGC version 13 initialization changed caller state");
    for (const std::uint32_t version : {0u, 1u, 8u, 13u, 14u, 0xffffc278u, 0xffffffffu}) {
        const auto expected = sceAgcInit(version);
        for (const std::uintptr_t ignored : {std::uintptr_t{0}, std::uintptr_t{1}, std::uintptr_t{2}, std::uintptr_t{3}, std::uintptr_t{0x10001}, ~std::uintptr_t{0}, reinterpret_cast<std::uintptr_t>(&state)}) {
            check(sceAgcInit_0090(reinterpret_cast<std::uint32_t*>(ignored), version) == expected, "legacy AGC initialization inspected the ignored argument");
            check(state == 0x12345678, "legacy AGC initialization modified its ignored argument");
        }
    }
    check(sceAgcInit_0090(&state, 14) == 0 && state == 0x12345678, "out-of-range AGC initialization version changed caller state");
    check(sceAgcInit(8) == 0, "AGC version initialization failed");
    check(sceAgcInit(13) == 0, "AGC version 13 initialization failed");
    check(sceAgcInit(14) == 0, "out-of-range AGC version did not return success");
    check(sceAgcInit(0xffffffffu) == 0, "maximum AGC version did not return success");
    check(sceAgcInit(0xffffc278u) == 0, "pointer-valued AGC argument did not return success");
    for (std::uint32_t version = 0; version < 14; ++version) {
        for (const bool internal : {false, true}) {
            auto* first = Agc::Command::GetRegisterDefaults(version, internal, __func__);
            check(first != nullptr && first == Agc::Command::GetRegisterDefaults(version, internal, __func__), "unstable register defaults pointer");
        }
    }
    auto* internalDefaults = sceAgcGetRegisterDefaultsInternal();
    check(internalDefaults != nullptr && internalDefaults == Agc::Command::GetRegisterDefaults(0, true, __func__) && internalDefaults == sceAgcGetRegisterDefaults2Internal(0), "internal register defaults are not the baseline internal table");
    check(internalDefaults != sceAgcGetRegisterDefaults(), "internal register defaults returned the public table");
    testInitializedDefaultRanges();
    expectFailure([] { Agc::Command::GetRegisterDefaults(14, false, __func__); });
    expectFailure([] { Agc::Command::GetRegisterDefaults(0xffffffffu, true, __func__); });
}

constexpr std::size_t PairEntryBytes = 8;
constexpr std::size_t CompactEntryBytes = 12;

std::pair<std::uint32_t, const ShaderRegister*> contextDefaults(const void* root, std::size_t entryBytes, std::uint32_t type) {
    const auto* bytes = static_cast<const unsigned char*>(root);
    ShaderRegister** contextBlocks = nullptr;
    const unsigned char* types = nullptr;
    std::uint32_t count = 0;
    std::memcpy(&contextBlocks, bytes, sizeof(contextBlocks));
    std::memcpy(&types, bytes + 0x30, sizeof(types));
    std::memcpy(&count, bytes + 0x38, sizeof(count));
    check(contextBlocks != nullptr && types != nullptr && count > 0, "register defaults root has no context blocks or types");
    std::uint32_t contexts = 0;
    std::uint32_t matches = 0;
    std::uint32_t block = 0;
    for (std::uint32_t entry = 0; entry < count; ++entry) {
        std::uint32_t key = 0;
        std::uint32_t bankIndex = 0;
        std::memcpy(&key, types + entry * entryBytes, sizeof(key));
        std::memcpy(&bankIndex, types + entry * entryBytes + 4, sizeof(bankIndex));
        bankIndex &= 0x3ffu;
        if ((bankIndex & 3u) == 0)
            ++contexts;
        if (key != type)
            continue;
        check((bankIndex & 3u) == 0, "register defaults of a context type are not in the context bank");
        block = bankIndex >> 2;
        ++matches;
    }
    check(matches == 1 && block < contexts && contextBlocks[block] != nullptr, "a register defaults key is missing, repeated or outside the context blocks");
    return {block, contextBlocks[block]};
}

std::uint32_t colourTargetBlock(const void* root, std::size_t entryBytes) {
    const auto [block, registers] = contextDefaults(root, entryBytes, 0x38e92c91u);
    constexpr std::array<std::uint32_t, 16> offsets{0x318, 0x31b, 0x31c, 0x31d, 0x31e, 0x31f, 0x321, 0x323, 0x324, 0x325, 0x390, 0x398, 0x3a0, 0x3a8, 0x3b0, 0x3b8};
    for (std::size_t i = 0; i < offsets.size(); ++i)
        check(registers[i].offset == offsets[i], "MRT0 defaults block does not hold the colour target registers");
    return block;
}

void testBlendColourDefaults(const void* root, std::size_t entryBytes) {
    const auto* registers = contextDefaults(root, entryBytes, 0x43fbd769u).second;
    constexpr std::array<std::uint32_t, 4> offsets{0x105, 0x107, 0x106, 0x108};
    for (std::size_t i = 0; i < offsets.size(); ++i)
        check(registers[i].offset == offsets[i] && registers[i].value == 0, "blend colour defaults are not red, blue, green, alpha");
}

void testDefaultsTypes() {
    const auto* legacy = sceAgcGetRegisterDefaults();
    check(legacy != sceAgcGetRegisterDefaults2(13), "legacy register defaults reused the compact versioned table");
    check(colourTargetBlock(legacy, PairEntryBytes) == 78, "MRT0 defaults are not block 78 of the 137-entry table");
    check(colourTargetBlock(sceAgcGetRegisterDefaults2(13), CompactEntryBytes) == 78, "versioned MRT0 defaults are not block 78 of the compact 137-entry table");
    check(colourTargetBlock(sceAgcGetRegisterDefaults2(10), CompactEntryBytes) == 73, "versioned MRT0 defaults are not block 73 of the compact 128-entry table");
    for (std::uint32_t version = 4; version < 14; ++version)
        colourTargetBlock(sceAgcGetRegisterDefaults2(version), CompactEntryBytes);

    testBlendColourDefaults(legacy, PairEntryBytes);
    for (std::uint32_t version = 0; version < 14; ++version)
        testBlendColourDefaults(sceAgcGetRegisterDefaults2(version), CompactEntryBytes);

    const auto checkCompactTypes = [](const void* root, std::uint32_t count, std::uint32_t key,
                                      std::uint32_t packedType, std::uint32_t extra) {
        const auto* bytes = static_cast<const unsigned char*>(root);
        const std::uint32_t* types = nullptr;
        std::uint32_t actualCount = 0;
        std::memcpy(&types, bytes + 0x30, sizeof(types));
        std::memcpy(&actualCount, bytes + 0x38, sizeof(actualCount));
        check(types != nullptr && actualCount == count, "versioned register defaults have an invalid compact type table");
        check(types[0] == key && types[1] == packedType && types[2] == extra,
              "versioned register defaults did not preserve their compact type entry");
    };
    checkCompactTypes(sceAgcGetRegisterDefaults2(0), 150, 0xe24f806du, 0x00040400u, 0);
    checkCompactTypes(sceAgcGetRegisterDefaults2(10), 128, 0xe24f806du, 0x00040400u, 0);
    checkCompactTypes(sceAgcGetRegisterDefaults2Internal(0), 15, 0xf58fea31u, 0x00040400u, 0);
}

void testDispatchPackets() {
    Storage graphics;
    const auto* indirect = sceAgcDcbDispatchIndirect(&graphics.buffer, 0x40, 0x8);
    check(indirect == graphics.words.data() && graphics.words[0] == 0xc0011600u && graphics.words[1] == 0x40u && graphics.words[2] == 0x49u, "graphics DISPATCH_INDIRECT packet mismatch");
    Storage compute;
    const auto* arguments = reinterpret_cast<const volatile void*>(0x123456789abcull);
    sceAgcAcbDispatchIndirect(&compute.buffer, arguments, 0x2000u);
    const std::array<std::uint32_t, 4> computeExpected{0xc0021600u, 0x56789abcu, 0x1234u, 0x2041u};
    check(std::equal(computeExpected.begin(), computeExpected.end(), compute.words.begin()), "compute DISPATCH_INDIRECT packet mismatch");
    Storage direct;
    sceAgcCbDispatch(&direct.buffer, 7, 3, 1, 0x8000u);
    const std::array<std::uint32_t, 5> directExpected{0xc0031500u, 7, 3, 1, 0x8041u};
    check(std::equal(directExpected.begin(), directExpected.end(), direct.words.begin()), "DISPATCH_DIRECT packet mismatch");
    const std::array<std::array<std::uint32_t, 2>, 10> modifiers{{
        {4u, 0x41u}, {0x100u, 0x41u}, {0x44444444u, 0x41u},
        {0xffffffffu, 0xa079u}, {8u, 0x49u}, {16u, 0x51u},
        {32u, 0x61u}, {0x2000u, 0x2041u}, {0x8001u, 0x8041u},
        {0x40u, 0x41u}
    }};
    for (const auto& item : modifiers) {
        Storage masked;
        masked.words.fill(0xdeadbeefu);
        auto* packet = sceAgcCbDispatch(&masked.buffer, 1u, 2u, 3u, item[0]);
        const std::array<std::uint32_t, 5> expected{0xc0031500u, 1u, 2u, 3u, item[1]};
        check(packet == masked.words.data() && std::equal(expected.begin(), expected.end(), packet), "direct dispatch did not mask the modifier");
        check(masked.buffer.cursor_up == packet + 5 && masked.words[5] == 0xdeadbeefu, "masked dispatch cursor or sentinel differs");
    }
    Storage maskedIndirect;
    const auto* maskedPacket = sceAgcAcbDispatchIndirect(&maskedIndirect.buffer, reinterpret_cast<const volatile void*>(0x1002ull), 0xffffffffu);
    check(maskedPacket[1] == 0x1002u && maskedPacket[2] == 0u && maskedPacket[3] == 0xa079u, "compute DISPATCH_INDIRECT did not mask its modifier");
    const auto* maskedGraphics = sceAgcDcbDispatchIndirect(&maskedIndirect.buffer, 0x6u, 0xffffffffu);
    check(maskedGraphics[1] == 0x6u && maskedGraphics[2] == 0xa079u, "graphics DISPATCH_INDIRECT did not mask its modifier");
    expectFailure([&] { sceAgcAcbDispatchIndirect(nullptr, nullptr, 0); });
    check(sceAgcDcbDispatchIndirectGetSize() == 12 && sceAgcAcbDispatchIndirectGetSize() == 16 && sceAgcCbDispatchGetSize() == 20, "dispatch packet sizes");
}

void testEventWrite() {
    Storage storage;
    const auto* samplePacket = sceAgcDcbEventWrite(&storage.buffer, 0x38, reinterpret_cast<const void*>(0x1000));
    check(samplePacket == storage.words.data(), "incorrect event 0x38 return pointer");
    check(storage.words[0] == 0xc0024600u, "incorrect event 0x38 packet header");
    check(storage.words[1] == (0x100u | 0x38u), "incorrect event 0x38 first payload word");
    check(storage.words[2] == 0x1000u, "incorrect event 0x38 low address word");
    check(storage.words[3] == 0u, "incorrect event 0x38 high address word");
    check(sceAgcDcbEventWriteGetSize(0x38) == 16, "incorrect event 0x38 size");
    check(sceAgcDcbEventWriteGetSize(0x39) == 16, "incorrect event 0x39 size");

    Storage sample39;
    sceAgcDcbEventWrite(&sample39.buffer, 0x39, reinterpret_cast<const void*>(0x2008));
    check(sample39.words[0] == 0xc0024600u && sample39.words[1] == (0x100u | 0x39u) && sample39.words[2] == 0x2008u && sample39.words[3] == 0u, "incorrect event 0x39 packet");

    expectFailure([&] { sceAgcDcbEventWrite(&storage.buffer, 0x38, reinterpret_cast<const void*>(0x1001)); });
    expectFailure([&] { sceAgcDcbEventWrite(&storage.buffer, 0x40, nullptr); });

    Storage partialFlush;
    sceAgcDcbEventWrite(&partialFlush.buffer, 7, nullptr);
    check(partialFlush.words[0] == 0xc0004600u && partialFlush.words[1] == 0x407u, "incorrect event 7 partial flush packet");
    check(sceAgcDcbEventWriteGetSize(7) == 8, "incorrect event 7 size");

    Storage partialFlush15;
    sceAgcDcbEventWrite(&partialFlush15.buffer, 15, nullptr);
    check(partialFlush15.words[0] == 0xc0004600u && partialFlush15.words[1] == 0x40fu, "incorrect event 15 partial flush packet");

    Storage partialFlush16;
    sceAgcDcbEventWrite(&partialFlush16.buffer, 16, nullptr);
    check(partialFlush16.words[0] == 0xc0004600u && partialFlush16.words[1] == 0x410u, "incorrect event 16 partial flush packet");

    Storage cacheFlushNull;
    sceAgcDcbEventWrite(&cacheFlushNull.buffer, 0x16, nullptr);
    check(cacheFlushNull.words[0] == 0xc0004600u && cacheFlushNull.words[1] == 0x16u, "incorrect event 0x16 null address packet");
    check(sceAgcDcbEventWriteGetSize(0x16) == 8, "incorrect event 0x16 size");

    Storage cacheFlushWithAddress;
    sceAgcDcbEventWrite(&cacheFlushWithAddress.buffer, 0x16, reinterpret_cast<const void*>(0x2d2a10000ull));
    check(cacheFlushWithAddress.words[0] == 0xc0004600u && cacheFlushWithAddress.words[1] == 0x16u, "incorrect event 0x16 with address packet");
}

void testAcquireMem() {
    Storage storage;
    const auto* base = reinterpret_cast<const volatile void*>(0x1234567890ull);
    const auto* packet = sceAgcDcbAcquireMem(&storage.buffer, 0, 0, 0x1234u, base, 0x1000, 400);
    const std::array<std::uint32_t, 8> expected{0xc0065800u, 0, 0x11, 0, 0x12345678u, 0, 25, 0x1234u};
    check(packet == storage.words.data() && std::equal(expected.begin(), expected.end(), storage.words.begin()), "acquire packet does not round its range outward to 256 bytes");
    const std::array<std::pair<std::uint32_t, std::uint32_t>, 18> polls{{{0, 0}, {1, 0}, {15, 0}, {16, 1}, {39, 2}, {40, 2}, {80, 5}, {160, 10}, {400, 25}, {1000, 62}, {4000, 250}, {100000, 6250}, {1000000, 62500}, {0x100000u, 0xffffu}, {0xfffff0u, 0xffffu}, {0x1000000u, 0xffffu}, {0xffffffffu, 0xffffu}, {0x44444444u, 0xffffu}}};
    for (const auto& [pollCycles, pollWord] : polls) {
        Storage measured;
        sceAgcDcbAcquireMem(&measured.buffer, 0, 0, 0x4380u, base, 0x1000, pollCycles);
        check(measured.words[6] == pollWord, "acquire poll word is not the poll cycles shifted right by four");
    }
    const std::array<std::pair<std::uint32_t, std::uint32_t>, 15> controls{{{0, 0}, {1, 1}, {0x80, 0x80}, {0x4000, 0xc000}, {0x4380, 0xc380}, {0x8000, 0x8000}, {0xc380, 0xc380}, {0x1234, 0x1234}, {0x7ffff, 0x7ffff}, {0x4001, 0xc001}, {0x9000, 0x9000}, {0xd000, 0xd000}, {0x4300, 0xc300}, {0x77fff, 0x7ffff}, {0x10000, 0x10000}}};
    for (const auto& [gcrControl, gcrWord] : controls) {
        Storage measured;
        sceAgcDcbAcquireMem(&measured.buffer, 0, 0, gcrControl, base, 0x1000, 0xa0);
        check(measured.words[7] == gcrWord, "acquire cache control word does not set bit 15 with bit 14");
    }
    const auto* measuredBase = reinterpret_cast<const volatile void*>(0x100000ull);
    const std::array<std::tuple<std::uint64_t, std::uint32_t, std::uint32_t>, 13> sizes{{{0, 0, 0}, {1, 1, 0}, {0xff, 1, 0}, {0x100, 1, 0}, {0x101, 2, 0}, {0x1000, 0x10, 0}, {0xffffffffull, 0x1000000u, 0}, {0x100000000ull, 0x1000000u, 0}, {1ull << 40u, 0, 1}, {(1ull << 48u) - 0x100u, 0xffffffffu, 0xff}, {(1ull << 48u) - 0xffu, 0xffffefffu, 0xff}, {(1ull << 48u) - 1u, 0xffffefffu, 0xff}, {0xffffffffffffffffull, 0xffffefffu, 0xff}}};
    for (const auto& [sizeBytes, low, high] : sizes) {
        Storage measured;
        sceAgcDcbAcquireMem(&measured.buffer, 0, 0, 0x4380u, measuredBase, sizeBytes, 0xa0);
        const std::array<std::uint32_t, 8> expectedSize{0xc0065800u, 0, low, high, 0x1000u, 0, 10, 0xc380u};
        check(std::equal(expectedSize.begin(), expectedSize.end(), measured.words.begin()), "acquire size is not the measured block count");
    }
    Storage offset;
    sceAgcDcbAcquireMem(&offset.buffer, 0, 0, 0x4380u, reinterpret_cast<const volatile void*>(0x100010ull), 0x1000, 0xa0);
    check(offset.words[2] == 0x11u && offset.words[4] == 0x1000u, "an unaligned acquire base did not round its range outward");
    const std::array<std::pair<std::uint32_t, std::uint32_t>, 9> operations{{{1, 0}, {2, 0}, {4, 0}, {8, 0}, {0x10, 0}, {0x100, 0x100}, {0x1000, 0x1000}, {0x10000, 0}, {0x100000, 0}}};
    for (const auto& [cbDbOp, word] : operations) {
        Storage measured;
        sceAgcDcbAcquireMem(&measured.buffer, 0, cbDbOp, 0x4380u, measuredBase, 0x1000, 0xa0);
        check(measured.words[1] == word && measured.words[2] == 0x10u && measured.words[4] == 0x1000u, "acquire CB/DB operation is not the measured word");
    }
    for (const std::uint32_t cbDbOp : {0x7fffffffu, 0x4000u, 0x4000000u}) {
        Storage depth;
        sceAgcDcbAcquireMem(&depth.buffer, 1, cbDbOp, 0x4380u, measuredBase, 0x1000, 0xa0);
        const std::array<std::uint32_t, 8> expectedWhole{0xc0065800u, 0x80000000u | (cbDbOp & 0x06007fc0u), 0xfffffffeu, 0xffu, 1, 0, 10, 0xc380u};
        check(std::equal(expectedWhole.begin(), expectedWhole.end(), depth.words.begin()), "a DB operation did not cover the whole range");
    }
    Storage high;
    sceAgcDcbAcquireMem(&high.buffer, 3, 0x2000200u, 0xfff84000u, reinterpret_cast<const volatile void*>(0xabcdef0123456700ull), 0x100, 0);
    const std::array<std::uint32_t, 8> expectedHigh{0xc0065800u, 0x82000200u, 1, 0, 0x01234567u, 0xabcdefu, 0, 0xc000u};
    check(std::equal(expectedHigh.begin(), expectedHigh.end(), high.words.begin()), "acquire did not keep the engine low bit, the CB fields, 19 control bits and the base high bits");
    Storage asynchronous;
    sceAgcAcbAcquireMem(&asynchronous.buffer, 0x55u, base, 0x100, 80);
    const std::array<std::uint32_t, 8> compute{0xc0065800u, 0, 2, 0, 0x12345678u, 0, 5, 0x55u};
    check(std::equal(compute.begin(), compute.end(), asynchronous.words.begin()), "the asynchronous compute acquire did not select engine 0 with no CB/DB operation");
    Storage saturatedAsync;
    sceAgcAcbAcquireMem(&saturatedAsync.buffer, 0, base, 0x100, 0xffffffffu);
    check(saturatedAsync.words[6] == 0xffffu, "the asynchronous compute acquire did not saturate the poll word at 0xffff");
    check(sceAgcDcbAcquireMemGetSize() == 32 && sceAgcAcbAcquireMemGetSize() == 32, "acquire packet size");
}

template <typename TWrite>
std::size_t writtenBytes(TWrite write) {
    Storage storage;
    const auto* start = storage.buffer.cursor_up;
    write(storage.buffer);
    return static_cast<std::size_t>(storage.buffer.cursor_up - start) * sizeof(std::uint32_t);
}

void testPacketSizes() {
    alignas(64) std::uint32_t memory[16]{};
    const std::array<std::uint32_t, 3> values{1, 2, 3};
    check(writtenBytes([](CommandBuffer& buffer) { sceAgcDcbDrawIndexAuto(&buffer, 17, 0); }) == sceAgcDcbDrawIndexAutoGetSize(), "auto index draw size differs from its packet");
    check(writtenBytes([](CommandBuffer& buffer) { sceAgcDcbDrawIndexIndirect(&buffer, 0x40, 0); }) == sceAgcDcbDrawIndexIndirectGetSize(), "indexed indirect draw size differs from its packet");
    check(writtenBytes([](CommandBuffer& buffer) { sceAgcDcbDrawIndirectMulti(&buffer, 0x40, 0, 5, nullptr, 16, 0); }) == sceAgcDcbDrawIndirectMultiGetSize(), "indirect multi draw size differs from its packets");
    check(writtenBytes([&](CommandBuffer& buffer) { sceAgcDcbSetIndexBuffer(&buffer, reinterpret_cast<std::uintptr_t>(memory)); }) == sceAgcDcbSetIndexBufferGetSize(), "index buffer size differs from its packet");
    check(writtenBytes([&](CommandBuffer& buffer) { sceAgcDcbGetLodStats(&buffer, 0, memory, sizeof(memory), 0, 0, 0, 0); }) == sceAgcDcbGetLodStatsGetSize(), "LOD statistics size differs from its packet");
    check(writtenBytes([&](CommandBuffer& buffer) { sceAgcDcbCondExec(&buffer, memory, 4); }) == sceAgcDcbCondExecGetSize(), "graphics conditional execution size differs from its packet");
    check(writtenBytes([&](CommandBuffer& buffer) { sceAgcAcbCondExec(&buffer, memory, 4); }) == sceAgcAcbCondExecGetSize(), "compute conditional execution size differs from its packet");
    check(writtenBytes([](CommandBuffer& buffer) { sceAgcAcbRewind(&buffer, 0); }) == sceAgcAcbRewindGetSize(), "compute rewind size differs from its packet");
    check(writtenBytes([&](CommandBuffer& buffer) { sceAgcCbSetShRegisterRangeDirect(&buffer, 0x90, values.data(), values.size()); }) == sceAgcCbSetShRegisterRangeDirectGetSize(values.size()), "shader register range size differs from its packet");
    check(writtenBytes([&](CommandBuffer& buffer) { sceAgcCbSetUcRegisterRangeDirect(&buffer, 0x90, values.data(), values.size()); }) == sceAgcCbSetUcRegisterRangeDirectGetSize(values.size()), "user config register range size differs from its packet");
}

}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::strcmp(argv[1], "defaults-zero") == 0) {
            testZeroDefaults();
            LibcRunShutdown_nid_postfix();
            std::puts("AGC version-zero context initialization passed");
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "defaults") == 0) {
            testDefaults();
            testDefaultsTypes();
            LibcRunShutdown_nid_postfix();
            std::puts("AGC initialization tests passed");
            return 0;
        }
        const auto output = std::make_shared<StubOutput>();
        registerOutputs(output);
        testPackets();
        testReserveGrowthLock();
        testResetGrowthLock();
        testEventWrite();
        testAcquireMem();
        testNop();
        testDispatchPackets();
        testClearState();
        testIndexedIndirectDraws();
    testMeasuredMultiDraws();
    testMultiDrawStartIndex();
    testOddCountSelectors();
        testTagHeaders();
        testWaitConsoleArguments();
        testMarkers();
        testJumpTargetPatch();
        testMarkerSpans();
        testLongMarkers();
        testWorkloads();
        testEndOfPipeAddressPatch();
        testWorkloadStreams();
        testUnmappedPatchPackets();
        testUnmappedWorkloadIds();
        testIndexBuffer();
        testDrawPackets();
        testIndexIndirectArgs();
        testIndirectBase();
        testContextState();
        testFlowPackets();
        testCondExecConsoleArguments();
        testFlip();
        testDisplayBufferIndexRange(true);
        unregisterOutputs(output);
        testUnregisteredFlipHandle();
        testDisplayBufferIndexRange(false);
        testRegisters();
        testIndirectRegisterPatches();
        testRegisterRange();
        testPacketPayloadAddress();
        testMemory();
        testEndOfPipePatches();
        testPredicatedPatches();
        testWaitPatchesOfOtherPackets();
        testAtomicGds();
        testDebugRaiseException();
        testCopyDataAndComputeEvents();
        testPacketSizes();
        testDefaults();
        testDefaultsTypes();
        LibcRunShutdown_nid_postfix();
        std::puts("AGC command tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { LibcRunShutdown_nid_postfix(); }
        catch (const std::exception& shutdown) { std::fprintf(stderr, "shutdown: %s\n", shutdown.what()); }
        return 1;
    }
}
