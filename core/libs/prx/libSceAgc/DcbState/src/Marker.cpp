#include "prx/libSceAgc/DcbState/include/Marker.hpp"

#include "prx/libSceAgc/Command/include/Packet.hpp"
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr std::uint32_t OpcodeNop = 0x10;
constexpr std::uint32_t CustomPushMarker = 0x0b;
constexpr std::uint32_t CustomPopMarker = 0x0c;
constexpr std::uint32_t OpcodeSetUconfigReg = 0x79;
constexpr std::uint32_t OpcodeSecondPacket = 0x37;
constexpr std::uint32_t MarkerTagRegister = 0x342;
constexpr std::uint32_t PushMarkerTag = 0xc1000000;
constexpr std::uint32_t SetMarkerTag = 0xc0000000;
constexpr std::uint32_t PopMarkerTag = 0xc2000000;
constexpr std::uint32_t TextDwordShift = 15;
constexpr std::uint32_t MaxTextDwords = 0x1ff;
constexpr std::uint32_t SecondPacketControl = 0x06010000;
constexpr std::uint32_t SecondPacketAddress = 0x0000c343;

std::uint32_t ColourBits(std::uint32_t colour) {
    return ((colour >> 27u) & 31u) | (((colour >> 19u) & 31u) << 5u) | (((colour >> 11u) & 31u) << 10u);
}

std::uint32_t* EmitNop(CommandBuffer* buf, bool appendPop, const char* str, std::uint32_t length, const char* function) {
    const std::size_t bytes = std::size_t{length} + 1;
    const auto payload = static_cast<std::uint32_t>((bytes + 3) / 4);
    Agc::Command::Require(payload <= 0x4000u, function, "marker text too long");
    const std::uint32_t pushWords = payload + 1u;
    const std::uint32_t totalWords = appendPop ? payload + 3u : pushWords;
    auto* packet = Agc::Command::Allocate(buf, totalWords, function);
    packet[0] = Agc::Command::Header(OpcodeNop, pushWords, CustomPushMarker << 2);
    std::memset(packet + 1, 0, payload * sizeof(std::uint32_t));
    std::memcpy(packet + 1, str, length);
    if (appendPop) {
        packet[pushWords] = Agc::Command::Header(OpcodeNop, 2, CustomPopMarker << 2);
        packet[pushWords + 1] = 0;
    }
    return packet;
}

std::uint32_t* Emit(CommandBuffer* buf, std::uint32_t kindTag, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    Agc::Command::Require(str != nullptr || length == 0, function, "null marker text");
    const auto textDwords = static_cast<std::uint32_t>((std::size_t{length} + 3u) / 4u);
    if (textDwords > MaxTextDwords) return EmitNop(buf, kindTag == SetMarkerTag, str, length, function);
    const std::uint32_t firstWords = textDwords != 0u ? 4u : 3u;
    const std::uint32_t secondText = textDwords > 1u ? textDwords - 1u : 0u;
    const std::uint32_t secondWords = secondText != 0u ? 4u + secondText : 0u;
    auto* packet = Agc::Command::Allocate(buf, firstWords + secondWords, function);
    packet[0] = Agc::Command::Header(OpcodeSetUconfigReg, firstWords, tagFlags);
    packet[1] = MarkerTagRegister;
    packet[2] = kindTag | (textDwords << TextDwordShift) | ColourBits(color);
    if (textDwords != 0u) {
        packet[3] = 0u;
        std::memcpy(&packet[3], str, length < 4u ? length : 4u);
    }
    if (secondText != 0u) {
        auto* second = packet + firstWords;
        second[0] = Agc::Command::Header(OpcodeSecondPacket, secondWords, tagFlags);
        second[1] = SecondPacketControl;
        second[2] = SecondPacketAddress;
        second[3] = 0u;
        std::memset(second + 4, 0, std::size_t{secondText} * sizeof(std::uint32_t));
        std::memcpy(second + 4, str + 4, length - 4u);
    }
    return packet;
}

std::uint32_t TextLength(const char* str, const char* function) {
    const std::size_t length = str ? std::strlen(str) : 0u;
    Agc::Command::Require(length < 0x10000u, function, "marker text too long");
    return static_cast<std::uint32_t>(length);
}

}

namespace Agc::Marker {

std::uint32_t* Push(CommandBuffer* buf, const char* str, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    return Emit(buf, PushMarkerTag, str ? str : "", TextLength(str, function), color, tagFlags, function);
}

std::uint32_t* PushSpan(CommandBuffer* buf, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    return Emit(buf, PushMarkerTag, str, length, color, tagFlags, function);
}

std::uint32_t* Set(CommandBuffer* buf, const char* str, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    return Emit(buf, SetMarkerTag, str ? str : "", TextLength(str, function), color, tagFlags, function);
}

std::uint32_t* SetSpan(CommandBuffer* buf, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    return Emit(buf, SetMarkerTag, str, length, color, tagFlags, function);
}

std::uint32_t* PopTag(CommandBuffer* buf, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    auto* packet = Agc::Command::Allocate(buf, 3, function);
    packet[0] = Agc::Command::Header(OpcodeSetUconfigReg, 3, tagFlags);
    packet[1] = MarkerTagRegister;
    packet[2] = PopMarkerTag;
    return packet;
}

}

extern "C" {

std::uint32_t* AgcPushNopMarker_nid_no_patch(CommandBuffer* buf, const char* str, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    const char* text = str ? str : "";
    return EmitNop(buf, false, text, TextLength(text, function), function);
}

uint32_t* APS5_VABI sceAgcDcbSetMarker(CommandBuffer* buf, const char* str, uint32_t color) {
    return Agc::Marker::Set(buf, str, color, 4u, __func__);
}

uint32_t* APS5_VABI sceAgcDcbPopMarker(CommandBuffer* buf) {
    return Agc::Marker::PopTag(buf, 4u, __func__);
}

uint32_t* APS5_VABI sceAgcDcbPushMarker(CommandBuffer* buf, const char* str, uint32_t color) {
    return Agc::Marker::Push(buf, str, color, 4u, __func__);
}

uint32_t* APS5_VABI sceAgcDcbPushMarkerSpan(CommandBuffer* buf, const char* str, uint32_t length, uint32_t color) {
    return Agc::Marker::PushSpan(buf, str, length, color, 4u, __func__);
}

uint32_t* APS5_VABI sceAgcDcbSetMarkerSpan(CommandBuffer* buf, const char* str, uint32_t length, uint32_t color) {
    return Agc::Marker::SetSpan(buf, str, length, color, 4u, __func__);
}

}
