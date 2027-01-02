#ifndef CORE_LIBS_PRX_LIBSCEMSGDIALOG_INCLUDE_MSGDIALOGPARAM_HPP
#define CORE_LIBS_PRX_LIBSCEMSGDIALOG_INCLUDE_MSGDIALOGPARAM_HPP

#include "prx/libc/include/General.hpp"
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace MsgDialog {

inline constexpr int ModeUserMsg = 1;
inline constexpr int ModeProgressBar = 2;
inline constexpr int ModeSystemMsg = 3;

inline constexpr int ButtonTypeOk = 0;
inline constexpr int ButtonTypeYesNo = 1;
inline constexpr int ButtonTypeNone = 2;
inline constexpr int ButtonTypeOkCancel = 3;
inline constexpr int ButtonTypeYesNoFocusNo = 7;
inline constexpr int ButtonTypeOkCancelFocusCancel = 8;
inline constexpr int ButtonTypeTwoButtons = 9;

inline constexpr int ButtonIdOk = 1;
inline constexpr int ButtonIdNo = 2;

inline constexpr std::size_t ParamBytes = 0x60;
inline constexpr std::size_t MaxMessageBytes = 1024;

struct ParsedParam {
    int mode = ModeUserMsg;
    bool hasUserMessage = false;
    bool hasText = false;
    int buttonType = ButtonTypeOk;
    std::string text;
    std::string labels[2];
};

#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
inline bool ReadGuest(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    bool read = false;
    try {
        read = GuestCopyIn_nid_no_patch(destination, source, bytes);
    } catch (const std::runtime_error&) {
        errno = savedErrno;
        return false;
    }
    errno = savedErrno;
    return read;
}
#else
inline bool ReadGuest(void*, const void*, std::size_t) {
    return false;
}
#endif

inline std::string ReadButtonLabel(const char* label) {
    std::string text;
    const auto address = reinterpret_cast<std::uintptr_t>(label);
    for (std::size_t i = 0; i < MaxMessageBytes && i <= UINTPTR_MAX - address; ++i) {
        char character = 0;
        if (!ReadGuest(&character, reinterpret_cast<const void*>(address + i), sizeof(character))) return {};
        if (character == '\0') return text;
        text.push_back(character);
    }
    return {};
}

inline ParsedParam ParseParam(const void* param) {
    ParsedParam parsed;
    std::uint8_t bytes[ParamBytes]{};
    if (!ReadGuest(bytes, param, sizeof(bytes))) return parsed;
    std::int32_t mode = 0;
    std::memcpy(&mode, bytes + 0x38, 4);
    if (mode >= ModeUserMsg && mode <= ModeSystemMsg) parsed.mode = mode;
    if (parsed.mode != ModeUserMsg) return parsed;
    const std::uint8_t* userMsg = nullptr;
    std::memcpy(&userMsg, bytes + 0x40, 8);
    std::uint8_t userBytes[16]{};
    if (!ReadGuest(userBytes, userMsg, sizeof(userBytes))) return parsed;
    std::int32_t buttonType = 0;
    std::memcpy(&buttonType, userBytes, 4);
    const char* msg = nullptr;
    std::memcpy(&msg, userBytes + 8, 8);
    parsed.hasUserMessage = true;
    parsed.buttonType = buttonType;
    const auto address = reinterpret_cast<std::uintptr_t>(msg);
    for (std::size_t i = 0; i < MaxMessageBytes && i <= UINTPTR_MAX - address; ++i) {
        char character = 0;
        if (!ReadGuest(&character, reinterpret_cast<const void*>(address + i), sizeof(character))) break;
        parsed.hasText = true;
        if (character == '\0') break;
        const auto leadingOnes = std::countl_one(static_cast<unsigned char>(character));
        if (i + leadingOnes > MaxMessageBytes) break;
        parsed.text.push_back(character);
    }
    if (parsed.hasText && buttonType == ButtonTypeTwoButtons) {
        const char* const* buttons = nullptr;
        const char* labels[2]{};
        if (ReadGuest(&buttons, userMsg + 0x10, sizeof(buttons)) && ReadGuest(labels, buttons, sizeof(labels))) {
            parsed.labels[0] = ReadButtonLabel(labels[0]);
            parsed.labels[1] = ReadButtonLabel(labels[1]);
        }
    }
    return parsed;
}

inline std::size_t Utf8SequenceLength(const std::string& text, std::size_t index) {
    const auto isCont = [](unsigned char byte) { return (byte & 0xC0u) == 0x80u; };
    const auto b0 = static_cast<unsigned char>(text[index]);
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (index + 1 < text.size() && isCont(static_cast<unsigned char>(text[index + 1]))) return 2;
        return 0;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (index + 2 >= text.size()) return 0;
        const auto b1 = static_cast<unsigned char>(text[index + 1]);
        const auto b2 = static_cast<unsigned char>(text[index + 2]);
        if (!isCont(b1) || !isCont(b2)) return 0;
        if (b0 == 0xE0u && b1 < 0xA0u) return 0;
        if (b0 == 0xEDu && b1 > 0x9Fu) return 0;
        return 3;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (index + 3 >= text.size()) return 0;
        const auto b1 = static_cast<unsigned char>(text[index + 1]);
        const auto b2 = static_cast<unsigned char>(text[index + 2]);
        const auto b3 = static_cast<unsigned char>(text[index + 3]);
        if (!isCont(b1) || !isCont(b2) || !isCont(b3)) return 0;
        if (b0 == 0xF0u && b1 < 0x90u) return 0;
        if (b0 == 0xF4u && b1 > 0x8Fu) return 0;
        return 4;
    }
    return 0;
}

inline std::string LogText(const std::string& text) {
    constexpr std::size_t maxLoggedBytes = 160;
    std::string shown;
    for (std::size_t i = 0; i < text.size() && shown.size() < maxLoggedBytes;) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte < 0x80u) {
            shown.push_back(((byte >= 0x20u && byte <= 0x7Eu) || byte == '\n') ? static_cast<char>(byte) : '?');
            ++i;
            continue;
        }
        const std::size_t seqLen = Utf8SequenceLength(text, i);
        if (seqLen == 0) {
            shown.push_back('?');
            ++i;
            continue;
        }
        if (shown.size() + seqLen > maxLoggedBytes) break;
        shown.append(text, i, seqLen);
        i += seqLen;
    }
    return shown;
}

}

#endif