#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/Cb/include/Sync.hpp"
#include "prx/libSceAgc/DcbFlow/include/Sync.hpp"
#include "prx/libSceAgc/DcbState/include/Marker.hpp"
#include "prx/libSceAgc/Patch/include/Nop.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "prx/libSceAgc/include/Agc.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libSceAgcDriver/include/AgcDriver.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

static void Require(bool condition) {
    if (!condition) std::abort();
}

template<typename TAction>
static void Reject(TAction action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    Require(rejected);
}

int main() {
    std::array<std::uint32_t, 32> words{};
    CommandBuffer buffer{words.data(), words.data() + words.size(), words.data(), words.data() + words.size(), nullptr, nullptr, 0};

    Require(sceAgcCbNopGetSize(0) == 0);
    Require(sceAgcCbNopGetSize(1) == 4);
    Require(sceAgcCbNopGetSize(2) == 8);
    Require(sceAgcCbNopGetSize(3) == 12);
    Require(sceAgcCbNopGetSize(5) == 20);
    Require(sceAgcCbNopGetSize(0x4001u) == 0x10004u);

    auto* single = sceAgcCbNop_nid_postfix(&buffer, 1);
    Require(single == words.data());
    Require(single[0] == 0xffff1000u);
    Require(AgcDriver::Pm4::FillerPacket(single[0]));
    Require(AgcDriver::Pm4::PacketWords(single[0]) == 1);

    AgcDriver::QueueState queue;
    AgcDriver::Pm4::Validate({single, 1}, 0);
    AgcDriver::Pm4::Validate({single, 1}, 0x20);
    AgcDriver::Pm4::Execute({single, 1}, queue);

    auto* pair = sceAgcCbNop_nid_postfix(&buffer, 2);
    Require(pair == words.data() + 1);
    Require(pair[0] == 0xc0001000u);
    Require(pair[1] == 0);
    Require(!AgcDriver::Pm4::FillerPacket(pair[0]));
    Require(AgcDriver::Pm4::PacketWords(pair[0]) == 2);

    AgcDriver::Pm4::Validate({pair, 2}, 0);
    AgcDriver::Pm4::Validate({pair, 2}, 0x20);
    AgcDriver::Pm4::Execute({pair, 2}, queue);

    auto* triple = sceAgcCbNop_nid_postfix(&buffer, 3);
    Require(triple == words.data() + 3);
    Require(triple[0] == 0xc0011000u);
    Require(triple[1] == 0 && triple[2] == 0);
    Require(AgcDriver::Pm4::PacketWords(triple[0]) == 3);

    AgcDriver::Pm4::Validate({triple, 3}, 0);
    AgcDriver::Pm4::Validate({triple, 3}, 0x20);
    AgcDriver::Pm4::Execute({triple, 3}, queue);

    auto* quad = sceAgcCbNop_nid_postfix(&buffer, 4);
    Require(quad == words.data() + 6);
    Require(quad[0] == 0xc0021000u);
    Require(AgcDriver::Pm4::PacketWords(quad[0]) == 4);

    AgcDriver::Pm4::Validate({quad, 4}, 0);
    AgcDriver::Pm4::Execute({quad, 4}, queue);

    alignas(4) std::uint32_t condition = 0;
    auto* emptyCondExec = sceAgcDcbCondExec(&buffer, &condition, 0);
    auto* cursorAfterCondExec = buffer.cursor_up;
    Require(emptyCondExec == words.data() + 10 && emptyCondExec[0] == 0xc0032200u && cursorAfterCondExec == emptyCondExec + 5);
    const std::array<std::uint32_t, 4> condPayload{emptyCondExec[1], emptyCondExec[2], emptyCondExec[3], emptyCondExec[4]};
    Require(sceAgcSetNop(emptyCondExec) == 0);
    Require(emptyCondExec[0] == 0xc0031000u && buffer.cursor_up == cursorAfterCondExec);
    Require(emptyCondExec[1] == 0u && std::equal(condPayload.begin() + 1, condPayload.end(), emptyCondExec + 2));
    Require(AgcDriver::Pm4::PacketWords(emptyCondExec[0]) == 5);
    AgcDriver::Pm4::Validate({emptyCondExec, 5}, 0);
    AgcDriver::Pm4::Validate({emptyCondExec, 5}, 0x20);
    AgcDriver::Pm4::Execute({emptyCondExec, 5}, queue);

    for (const auto emitCondExec : {sceAgcDcbCondExec, sceAgcAcbCondExec}) {
        for (const auto address : {std::uintptr_t{0x1068740000ull}, std::uintptr_t{0x1068750000ull}, std::uintptr_t{0x106875fffcull}, std::uintptr_t{0x1068760000ull}}) {
            std::array<std::uint32_t, 5> condWords{};
            CommandBuffer condBuffer{condWords.data(), condWords.data() + condWords.size(), condWords.data(), condWords.data() + condWords.size(), nullptr, nullptr, 0};
            const auto* guestCondition = reinterpret_cast<const volatile std::uint32_t*>(address);
            auto* pkt = emitCondExec(&condBuffer, guestCondition, 0);
            Require(pkt == condWords.data() && pkt[1] == static_cast<std::uint32_t>(address));
            Require(sceAgcSetNop(pkt) == 0 && pkt[0] == 0xc0031000u && pkt[1] == 0u);
            AgcDriver::Pm4::Validate({pkt, 5}, 0);
            AgcDriver::Pm4::Validate({pkt, 5}, 0x20);
            AgcDriver::Pm4::Execute({pkt, 5}, queue);
        }
    }

    Require(AgcDriver::Pm4::PacketWords(0x80000000u) == 1);
    Require(AgcDriver::Pm4::FillerPacket(0x80000000u));
    Require(AgcDriver::Pm4::PacketWords(0xc0001000u) == 2);
    Require(AgcDriver::Pm4::PacketWords(0xc0011000u) == 3);
    Require(AgcDriver::Pm4::PacketWords(0xc0021000u) == 4);
    Require(AgcDriver::Pm4::PacketWords(0xc0031000u) == 5);
    Require(AgcDriver::Pm4::PacketWords(0xc3ff1000u) == 0x401u);
    Require(AgcDriver::Pm4::PacketWords(0xdfff1000u) == 0x2001u);
    Require(AgcDriver::Pm4::PacketWords(0xffff1001u) == 1);
    Require(AgcDriver::Pm4::PacketWords(0xffff1002u) == 0x4001u);

    Reject([&] { AgcDriver::Pm4::Validate({}, 0); });

    const std::array<std::uint32_t, 1> singleWordType3{0xc0001000u};
    Reject([&] { AgcDriver::Pm4::Validate(singleWordType3, 0); });

    const std::array<std::uint32_t, 2> fillerTooLong{0xffff1000u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(fillerTooLong, 0); });

    const std::array<std::uint32_t, 3> fillerThreeWords{0xffff1000u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(fillerThreeWords, 0); });

    const std::array<std::uint32_t, 2> type2FillerTooLong{0x80000000u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(type2FillerTooLong, 0); });

    const std::array<std::uint32_t, 3> count0TooLong{0xc0001000u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(count0TooLong, 0); });

    const std::array<std::uint32_t, 4> count0FourWords{0xc0001000u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(count0FourWords, 0); });

    const std::array<std::uint32_t, 2> count1TooShort{0xc0011000u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(count1TooShort, 0); });

    const std::array<std::uint32_t, 4> count1TooLong{0xc0011000u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(count1TooLong, 0); });

    const std::array<std::uint32_t, 3> count2TooShort{0xc0021000u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(count2TooShort, 0); });

    const std::array<std::uint32_t, 5> count2TooLong{0xc0021000u, 0u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(count2TooLong, 0); });

    const std::array<std::uint32_t, 2> maxCountTooShort{0xdfff1000u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(maxCountTooShort, 0); });

    const std::array<std::uint32_t, 2> type0Nop{0x00001000u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(type0Nop, 0); });

    const std::array<std::uint32_t, 2> type1Nop{0x40001000u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(type1Nop, 0); });

    const std::array<std::uint32_t, 2> nopBit0Flag{0xc0001001u, 0u};
    AgcDriver::Pm4::Validate(nopBit0Flag, 0);

    const std::array<std::uint32_t, 2> nopBit1Flag{0xc0001002u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(nopBit1Flag, 0); });

    const std::array<std::uint32_t, 2> nopBothFlags{0xc0001003u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(nopBothFlags, 0); });

    const std::array<std::uint32_t, 2> validDispatchReset{0xc0001024u, 0u};
    AgcDriver::Pm4::Validate(validDispatchReset, 0x20);
    AgcDriver::Pm4::Execute(validDispatchReset, queue);

    const std::array<std::uint32_t, 3> dispatchResetCount1{0xc0011024u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(dispatchResetCount1, 0x20); });

    const std::array<std::uint32_t, 4> dispatchResetCount2{0xc0021024u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(dispatchResetCount2, 0x20); });

    const std::array<std::uint32_t, 4> validWaitFlipDone{0xc0021018u, 0u, 0u, 0u};
    AgcDriver::Pm4::Validate(validWaitFlipDone, 0);

    const std::array<std::uint32_t, 2> waitFlipDoneCount0{0xc0001018u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(waitFlipDoneCount0, 0); });

    const std::array<std::uint32_t, 3> waitFlipDoneCount1{0xc0011018u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(waitFlipDoneCount1, 0); });

    const std::array<std::uint32_t, 5> waitFlipDoneCount3{0xc0031018u, 0u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(waitFlipDoneCount3, 0); });

    const std::array<std::uint32_t, 6> validFlip{0xc004105cu, 0u, 0u, 0u, 0u, 0u};
    AgcDriver::Pm4::Validate(validFlip, 0);

    const std::array<std::uint32_t, 2> flipCount0{0xc000105cu, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(flipCount0, 0); });

    const std::array<std::uint32_t, 4> flipCount2{0xc002105cu, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(flipCount2, 0); });

    const std::array<std::uint32_t, 7> flipCount5{0xc005105cu, 0u, 0u, 0u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(flipCount5, 0); });

    const std::array<std::uint32_t, 3> validContextState3{0xc0011068u, 0u, 0u};
    AgcDriver::Pm4::Validate(validContextState3, 0);

    const std::array<std::uint32_t, 5> validContextState5{0xc0031068u, 0u, 0u, 0u, 0u};
    AgcDriver::Pm4::Validate(validContextState5, 0);

    const std::array<std::uint32_t, 2> contextStateCount0{0xc0001068u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(contextStateCount0, 0); });

    const std::array<std::uint32_t, 4> contextStateCount2{0xc0021068u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(contextStateCount2, 0); });

    const std::array<std::uint32_t, 6> contextStateCount4{0xc0041068u, 0u, 0u, 0u, 0u, 0u};
    Reject([&] { AgcDriver::Pm4::Validate(contextStateCount4, 0); });

    auto* savedCursor = buffer.cursor_up;
    Require(sceAgcCbNop_nid_postfix(&buffer, 0) == nullptr);
    Require(buffer.cursor_up == savedCursor);
    Reject([&] { sceAgcCbNop_nid_postfix(&buffer, 0x4002u); });
    Require(buffer.cursor_up == savedCursor);
    Reject([&] { sceAgcCbNop_nid_postfix(&buffer, 0xffffffffu); });
    Require(buffer.cursor_up == savedCursor);
    Reject([&] { sceAgcCbNop_nid_postfix(nullptr, 1); });
    Reject([&] { sceAgcSetNop(nullptr); });
    Reject([&] { sceAgcSetNop(reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(emptyCondExec) + 1)); });
    for (const auto badHeader : {0x80000000u, 0xffff2200u, 0xffff1002u}) {
        std::uint32_t badPacket = badHeader;
        Reject([&] { sceAgcSetNop(&badPacket); });
        Require(badPacket == badHeader);
    }

    buffer.cursor_down = buffer.cursor_up + 2;
    Reject([&] { sceAgcCbNop_nid_postfix(&buffer, 3); });
    Require(buffer.cursor_up == savedCursor);
    buffer.cursor_down = words.data() + words.size();

    Require(sceAgcDriverNopDataGetPacketSize(0) == 2);
    Require(sceAgcDriverNopDataGetPacketSize(1) == 3);
    Require(sceAgcDriverNopDataGetPacketSize(4) == 3);
    Require(sceAgcDriverNopDataGetPacketSize(5) == 4);
    Require(sceAgcDriverNopDataGetPacketSize(0xffffffffu) == 0x40000002u);

    std::array<std::uint32_t, 8> dataStorage{};
    const std::uint32_t payload = 0x12345678u;
    Require(sceAgcDriverNopDataWritePacket(dataStorage.data(), 0x1000u, nullptr, 0) == 2);
    Require(dataStorage[0] == 0xc0001000u);
    Require(dataStorage[1] == 0x1000u);
    AgcDriver::Pm4::Validate({dataStorage.data(), 2}, 0);

    Require(sceAgcDriverNopDataWritePacket(dataStorage.data(), 0x2000u, &payload, sizeof(payload)) == 3);
    Require(dataStorage[0] == 0xc0011000u);
    Require(dataStorage[1] == 0x2000u);
    Require(dataStorage[2] == 0x12345678u);
    AgcDriver::Pm4::Validate({dataStorage.data(), 3}, 0);

    std::array<std::uint32_t, 32> markerWords{};
    CommandBuffer markerBuffer{markerWords.data(), markerWords.data() + markerWords.size(), markerWords.data(), markerWords.data() + markerWords.size(), nullptr, nullptr, 0};

    auto* setFrame = sceAgcDcbSetMarker(&markerBuffer, "frame", 0xff0000u);
    Require(setFrame == markerWords.data());
    Require(markerBuffer.cursor_up == markerWords.data() + 9);
    Require(setFrame[0] == Agc::Command::Header(0x79u, 4u, 4u));
    Require(setFrame[1] == 0x342u);
    Require(setFrame[2] == 0xc00103e0u);
    Require(setFrame[3] == 0x6d617266u);
    Require(setFrame[4] == Agc::Command::Header(0x37u, 5u, 4u));
    Require(setFrame[5] == 0x06010000u && setFrame[6] == 0x0000c343u && setFrame[7] == 0u && setFrame[8] == 0x65u);
    AgcDriver::Pm4::Validate({setFrame, 4}, 0);

    auto* setSpan = sceAgcDcbSetMarkerSpan(&markerBuffer, "framebuffer", 5u, 0x00ff00u);
    Require(setSpan == markerWords.data() + 9);
    Require(markerBuffer.cursor_up == markerWords.data() + 18);
    Require(setSpan[0] == Agc::Command::Header(0x79u, 4u, 4u));
    Require(setSpan[1] == 0x342u);
    Require(setSpan[2] == 0xc0017c00u);
    Require(setSpan[3] == 0x6d617266u);
    Require(setSpan[4] == Agc::Command::Header(0x37u, 5u, 4u));
    Require(setSpan[5] == 0x06010000u && setSpan[6] == 0x0000c343u && setSpan[7] == 0u && setSpan[8] == 0x65u);

    auto* setEmpty = sceAgcDcbSetMarkerSpan(&markerBuffer, nullptr, 0u, 0u);
    Require(setEmpty == markerWords.data() + 18);
    Require(markerBuffer.cursor_up == markerWords.data() + 21);
    Require(setEmpty[0] == Agc::Command::Header(0x79u, 3u, 4u));
    Require(setEmpty[1] == 0x342u);
    Require(setEmpty[2] == 0xc0000000u);
    AgcDriver::Pm4::Validate({setEmpty, 3}, 0);

    markerWords.fill(0xA5A5A5A5u);
    markerBuffer.cursor_up = markerWords.data();
    const auto expectedMarkerWords = markerWords;
    auto* const savedMarkerCursor = markerBuffer.cursor_up;

    markerBuffer.cursor_down = markerBuffer.cursor_up + 8;
    Reject([&] { sceAgcDcbSetMarker(&markerBuffer, "frame", 0u); });
    Require(markerBuffer.cursor_up == savedMarkerCursor);
    Require(markerWords == expectedMarkerWords);
    Reject([&] { sceAgcDcbSetMarkerSpan(&markerBuffer, "framebuffer", 5u, 0u); });
    Require(markerBuffer.cursor_up == savedMarkerCursor);
    Require(markerWords == expectedMarkerWords);

    markerBuffer.cursor_down = markerBuffer.cursor_up + 2;
    Reject([&] { sceAgcDcbSetMarker(&markerBuffer, nullptr, 0u); });
    Require(markerBuffer.cursor_up == savedMarkerCursor);
    Require(markerWords == expectedMarkerWords);
    Reject([&] { sceAgcDcbSetMarkerSpan(&markerBuffer, nullptr, 0u, 0u); });
    Require(markerBuffer.cursor_up == savedMarkerCursor);
    Require(markerWords == expectedMarkerWords);

    markerBuffer.cursor_down = markerWords.data() + markerWords.size();
    Reject([&] { sceAgcDcbSetMarker(nullptr, "frame", 0u); });
    Reject([&] { sceAgcDcbSetMarkerSpan(nullptr, "frame", 5u, 0u); });
    Reject([&] { sceAgcDcbSetMarkerSpan(&markerBuffer, nullptr, 4u, 0u); });
    Require(markerBuffer.cursor_up == savedMarkerCursor);
    Require(markerWords == expectedMarkerWords);

    return 0;
}