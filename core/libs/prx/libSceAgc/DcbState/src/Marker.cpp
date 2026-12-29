#include "prx/libSceAgc/DcbState/include/Marker.hpp"

#include "prx/libSceAgc/Command/include/Packet.hpp"
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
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
constexpr std::size_t MaxTextBytes = 0x10000;
constexpr int TextUnterminated = 63;
constexpr std::uint32_t SecondPacketControl = 0x06010000;
constexpr std::uint32_t SecondPacketAddress = 0x0000c343;

std::uint32_t ColourBits(std::uint32_t colour) {
    return ((colour >> 27u) & 31u) | (((colour >> 19u) & 31u) << 5u) | (((colour >> 11u) & 31u) << 10u);
}

std::uint32_t* EmitNop(CommandBuffer* buf, bool appendPop, const std::string& text, const char* function) {
    const std::size_t bytes = text.size() + 1;
    const auto payload = static_cast<std::uint32_t>((bytes + 3) / 4);
    Agc::Command::Require(payload <= 0x4000u, function, "marker text too long");
    const std::uint32_t pushWords = payload + 1u;
    const std::uint32_t totalWords = appendPop ? payload + 3u : pushWords;
    auto* packet = Agc::Command::Allocate(buf, totalWords, function);
    packet[0] = Agc::Command::Header(OpcodeNop, pushWords, CustomPushMarker << 2);
    std::memset(packet + 1, 0, payload * sizeof(std::uint32_t));
    std::memcpy(packet + 1, text.data(), text.size());
    if (appendPop) {
        packet[pushWords] = Agc::Command::Header(OpcodeNop, 2, CustomPopMarker << 2);
        packet[pushWords + 1] = 0;
    }
    return packet;
}

std::uint32_t* Emit(CommandBuffer* buf, std::uint32_t kindTag, const std::string& text, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    const auto textDwords = static_cast<std::uint32_t>((text.size() + 3u) / 4u);
    if (textDwords > MaxTextDwords) return EmitNop(buf, kindTag == SetMarkerTag, text, function);
    const std::uint32_t firstWords = textDwords != 0u ? 4u : 3u;
    const std::uint32_t secondText = textDwords > 1u ? textDwords - 1u : 0u;
    const std::uint32_t secondWords = secondText != 0u ? 4u + secondText : 0u;
    auto* packet = Agc::Command::Allocate(buf, firstWords + secondWords, function);
    packet[0] = Agc::Command::Header(OpcodeSetUconfigReg, firstWords, tagFlags);
    packet[1] = MarkerTagRegister;
    packet[2] = kindTag | (textDwords << TextDwordShift) | ColourBits(color);
    if (textDwords != 0u) {
        packet[3] = 0u;
        std::memcpy(&packet[3], text.data(), text.size() < 4u ? text.size() : 4u);
    }
    if (secondText != 0u) {
        auto* second = packet + firstWords;
        second[0] = Agc::Command::Header(OpcodeSecondPacket, secondWords, tagFlags);
        second[1] = SecondPacketControl;
        second[2] = SecondPacketAddress;
        second[3] = 0u;
        std::memset(second + 4, 0, std::size_t{secondText} * sizeof(std::uint32_t));
        std::memcpy(second + 4, text.data() + 4, text.size() - 4u);
    }
    return packet;
}

std::string ReadText(const char* str, const char* function) {
    std::string text;
    if (str == nullptr) return text;
    const int error = CopyGuestString_nid_no_patch(str, MaxTextBytes, text);
    Agc::Command::Require(error != TextUnterminated, function, "marker text too long");
    Agc::Command::Require(error == 0, function, "marker text is not readable");
    return text;
}

std::string ReadSpan(const char* str, std::uint32_t length, const char* function) {
    Agc::Command::Require(str != nullptr || length == 0, function, "null marker text");
    Agc::Command::Require(length < MaxTextBytes, function, "marker text too long");
    std::string text(length, '\0');
    Agc::Command::Require(length == 0 || GuestCopyIn_nid_no_patch(text.data(), str, length), function, "marker text is not readable");
    return text;
}

}

namespace Agc::Marker {

std::uint32_t* Push(CommandBuffer* buf, const char* str, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    return Emit(buf, PushMarkerTag, ReadText(str, function), color, tagFlags, function);
}

std::uint32_t* PushSpan(CommandBuffer* buf, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    return Emit(buf, PushMarkerTag, ReadSpan(str, length, function), color, tagFlags, function);
}

std::uint32_t* Set(CommandBuffer* buf, const char* str, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    return Emit(buf, SetMarkerTag, ReadText(str, function), color, tagFlags, function);
}

std::uint32_t* SetSpan(CommandBuffer* buf, const char* str, std::uint32_t length, std::uint32_t color, std::uint32_t tagFlags, const char* function) {
    Agc::Command::Require(buf != nullptr, function, "null command buffer");
    return Emit(buf, SetMarkerTag, ReadSpan(str, length, function), color, tagFlags, function);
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
    return EmitNop(buf, false, ReadText(str, function), function);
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
