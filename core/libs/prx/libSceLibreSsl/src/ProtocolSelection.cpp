#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr int Negotiated = 1;
constexpr int NoOverlap = 2;
constexpr std::uintptr_t PageBytes = 4096;

struct SelectionMatch {
    const unsigned char* entry = nullptr;
    unsigned char length = 0;
};

const unsigned char* At(const unsigned char* list, std::uint32_t offset) {
    return reinterpret_cast<const unsigned char*>(reinterpret_cast<std::uintptr_t>(list) + offset);
}

unsigned char ReadByte(const unsigned char* address, const char* function) {
    unsigned char value = 0;
    if (!GuestPtr<const unsigned char>(address).CopyIn(value)) GuestFault_nid_no_patch(function);
    return value;
}

bool SameBytes(const unsigned char* left, const unsigned char* right, std::size_t length, const char* function) {
    std::array<unsigned char, 255> leftBytes{};
    std::array<unsigned char, 255> rightBytes{};
    for (std::size_t offset = 0, chunk = 0; offset < length; offset += chunk) {
        const auto leftAddress = reinterpret_cast<std::uintptr_t>(left) + offset;
        const auto rightAddress = reinterpret_cast<std::uintptr_t>(right) + offset;
        chunk = std::min({length - offset, PageBytes - (leftAddress & (PageBytes - 1)), PageBytes - (rightAddress & (PageBytes - 1))});
        if (!GuestCopyIn_nid_no_patch(leftBytes.data(), reinterpret_cast<const void*>(leftAddress), chunk) ||
            !GuestCopyIn_nid_no_patch(rightBytes.data(), reinterpret_cast<const void*>(rightAddress), chunk))
            GuestFault_nid_no_patch(function);
        if (std::memcmp(leftBytes.data(), rightBytes.data(), chunk) != 0) return false;
    }
    return true;
}

bool PointerSlotWritable(unsigned char** slot) {
    if (!slot) return false;
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(slot, sizeof(*slot));
        writable = write.Open() && GuestWritable_nid_no_patch(slot, sizeof(*slot));
    }
    errno = savedErrno;
    return writable;
}

SelectionMatch FirstOffered_nid_no_patch(const unsigned char* peer, std::uint32_t peerLength,
    const unsigned char* supported, std::uint32_t supportedLength, const char* function) {
    for (std::uint32_t offered = 0; offered < peerLength;) {
        const unsigned char peerItemLength = ReadByte(At(peer, offered), function);
        for (std::uint32_t local = 0; local < supportedLength;) {
            const unsigned char supportedItemLength = ReadByte(At(supported, local), function);
            if (peerItemLength == supportedItemLength &&
                SameBytes(At(peer, offered + 1), At(supported, local + 1), peerItemLength, function))
                return {At(peer, offered), peerItemLength};
            local += supportedItemLength;
            ++local;
        }
        offered += peerItemLength;
        ++offered;
    }
    return {};
}

}

extern "C" int APS5_VABI SSL_select_next_proto_nid_postfix(unsigned char** output, unsigned char* outputLength,
    const unsigned char* peer, std::uint32_t peerLength, const unsigned char* supported, std::uint32_t supportedLength) {
    const SelectionMatch match = FirstOffered_nid_no_patch(peer, peerLength, supported, supportedLength, __func__);
    const unsigned char* const result = match.entry ? match.entry : supported;
    auto* const chosenOutput = const_cast<unsigned char*>(At(result, 1));
    if (!PointerSlotWritable(output) || !GuestPtr<unsigned char*>(output).CopyOut(chosenOutput))
        GuestFault_nid_no_patch(__func__);
    const unsigned char chosenLength = match.entry ? match.length : ReadByte(result, __func__);
    if (!GuestPtr<unsigned char>(outputLength).CopyOut(chosenLength)) GuestFault_nid_no_patch(__func__);
    return match.entry ? Negotiated : NoOverlap;
}
