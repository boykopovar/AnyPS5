#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "prx/libc/include/General.hpp"
#include "prx/libSceFont/include/FontDriver.hpp"
#include "prx/libSceFont/include/FontInternal.hpp"

#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace {

constexpr std::int32_t ControlCommandLibraryObject = 0x460000;
constexpr std::int32_t ControlCommandLibraryFlag = 0x460001;
constexpr std::int32_t ControlCommandLibrarySlot = 0x460100;
constexpr std::int32_t ControlCommandAliasFontPath = 0x46fa00;

constexpr std::uint32_t ControlAliasUsable = 1;

constexpr std::uint32_t ControlNoSpaceLimit = 0xffffffffu;

constexpr const char* ControlFontPrefix = "/:dev_font:/";

struct ControlFontRecord {
    std::uint32_t fontId;
    std::uint32_t flags;
    std::uint32_t name;
};

constexpr ControlFontRecord ControlFontTable[] = {
    {0x18070043u, 1u, 0u},
    {0x18070044u, 1u, 1u},
    {0x18070045u, 1u, 2u},
    {0x18070047u, 1u, 3u},
    {0x18170043u, 1u, 4u},
    {0x18170044u, 1u, 5u},
    {0x18170045u, 1u, 6u},
    {0x18170047u, 1u, 7u},
    {0x18370044u, 1u, 8u},
    {0x18370047u, 1u, 9u},
    {0x180A0083u, 1u, 13u},
    {0x180A0084u, 1u, 14u},
    {0x180A0085u, 1u, 15u},
    {0x180A0087u, 1u, 16u},
    {0x18080404u, 1u, 10u},
    {0x18080407u, 1u, 11u},
    {0x180C8004u, 1u, 12u},
    {0x11002003u, 1u, 17u},
    {0x11002004u, 1u, 18u},
    {0x11002007u, 1u, 19u},
    {0x180700C3u, 6u, 0u},
    {0x180700C4u, 6u, 1u},
    {0x180700C5u, 6u, 2u},
    {0x180700C7u, 6u, 3u},
    {0x18071053u, 7u, 38u},
    {0x18071054u, 7u, 39u},
    {0x18071055u, 7u, 40u},
    {0x18071057u, 7u, 41u},
    {0x18070444u, 2u, 1u},
    {0x18070447u, 2u, 3u},
    {0x18080444u, 2u, 1u},
    {0x18080447u, 2u, 3u},
    {0x18170444u, 2u, 5u},
    {0x18170447u, 2u, 7u},
    {0x18180444u, 2u, 5u},
    {0x18180447u, 2u, 7u},
    {0x18370444u, 2u, 8u},
    {0x18370447u, 2u, 9u},
    {0x18380444u, 2u, 8u},
    {0x18380447u, 2u, 9u},
    {0x18070454u, 2u, 39u},
    {0x18070457u, 2u, 41u},
    {0x18080454u, 2u, 39u},
    {0x18080457u, 2u, 41u},
    {0x180704C4u, 6u, 1u},
    {0x180704C7u, 6u, 3u},
    {0x180804C4u, 6u, 1u},
    {0x180804C7u, 6u, 3u},
    {0x18071454u, 7u, 39u},
    {0x18071457u, 7u, 41u},
    {0x18081454u, 7u, 39u},
    {0x18081457u, 7u, 41u},
    {0x18078044u, 3u, 1u},
    {0x180C8044u, 3u, 1u},
    {0x180780C4u, 6u, 1u},
    {0x180C80C4u, 6u, 1u},
    {0x18079054u, 7u, 39u},
    {0x180C9054u, 7u, 39u},
    {0x18078444u, 3u, 1u},
    {0x18088444u, 3u, 1u},
    {0x180C8444u, 3u, 1u},
    {0x18072444u, 4u, 1u},
    {0x18072447u, 4u, 3u},
    {0x18082444u, 4u, 1u},
    {0x18082447u, 4u, 3u},
    {0x1807A044u, 4u, 1u},
    {0x180CA044u, 4u, 1u},
    {0x180724C4u, 6u, 1u},
    {0x180724C7u, 6u, 3u},
    {0x180824C4u, 6u, 1u},
    {0x180824C7u, 6u, 3u},
    {0x1807A0C4u, 6u, 1u},
    {0x180CA0C4u, 6u, 1u},
    {0x18073454u, 7u, 39u},
    {0x18073457u, 7u, 41u},
    {0x18083454u, 7u, 39u},
    {0x18083457u, 7u, 41u},
    {0x1807B054u, 7u, 39u},
    {0x180CB054u, 7u, 39u},
    {0x180734D4u, 7u, 39u},
    {0x180734D7u, 7u, 41u},
    {0x180834D4u, 7u, 39u},
    {0x180834D7u, 7u, 41u},
    {0x1807B0D4u, 7u, 39u},
    {0x180CB0D4u, 7u, 39u},
    {0x1807A444u, 4u, 1u},
    {0x1807AC44u, 4u, 1u},
    {0x1808A444u, 4u, 1u},
    {0x180CAC44u, 4u, 1u},
    {0x1807A4C4u, 6u, 1u},
    {0x1807ACC4u, 6u, 1u},
    {0x1808A4C4u, 6u, 1u},
    {0x180CACC4u, 6u, 1u},
    {0x1807B454u, 7u, 39u},
    {0x1807BC54u, 7u, 39u},
    {0x1808B454u, 7u, 39u},
    {0x180CBC54u, 7u, 39u},
    {0x1807B4D4u, 7u, 39u},
    {0x1807BCD4u, 7u, 39u},
    {0x1808B4D4u, 7u, 39u},
    {0x180CBCD4u, 7u, 39u},
    {0x0C430014u, 1u, 20u},
    {0x0C030014u, 1u, 21u},
    {0x1C430014u, 1u, 22u},
    {0x1C030014u, 1u, 23u},
    {0x4C030014u, 1u, 24u},
    {0x5C030014u, 1u, 25u},
    {0x1C830014u, 1u, 26u},
    {0x18080104u, 1u, 27u},
    {0x11080403u, 1u, 28u},
    {0x11080407u, 1u, 29u},
    {0x180A0093u, 1u, 30u},
    {0x180A0094u, 1u, 31u},
    {0x180A0095u, 1u, 32u},
    {0x180A0097u, 1u, 33u},
    {0x180A1003u, 1u, 34u},
    {0x180A1004u, 1u, 35u},
    {0x180A1005u, 1u, 36u},
    {0x180A1007u, 1u, 37u},
    {0x18070053u, 1u, 38u},
    {0x18070054u, 1u, 39u},
    {0x18070055u, 1u, 40u},
    {0x18070057u, 1u, 41u},
    {0x19070443u, 2u, 0u},
    {0x19070447u, 2u, 3u},
    {0x19080444u, 2u, 0u},
    {0x19080447u, 2u, 3u},
    {0x19070453u, 2u, 38u},
    {0x19070457u, 2u, 41u},
    {0x19080453u, 2u, 38u},
    {0x19080457u, 2u, 41u},
    {0x19072443u, 4u, 0u},
    {0x19072447u, 4u, 3u},
    {0x19082444u, 4u, 0u},
    {0x19082447u, 4u, 3u},
    {0x190704C3u, 6u, 0u},
    {0x190704C7u, 6u, 3u},
    {0x190804C4u, 6u, 0u},
    {0x190804C7u, 6u, 3u},
    {0x19071453u, 7u, 38u},
    {0x19071457u, 7u, 41u},
    {0x19081453u, 7u, 38u},
    {0x19081457u, 7u, 41u},
    {0x190724C3u, 6u, 0u},
    {0x190724C7u, 6u, 3u},
    {0x190824C4u, 6u, 0u},
    {0x190824C7u, 6u, 3u},
    {0x19073453u, 7u, 38u},
    {0x19073457u, 7u, 41u},
    {0x19083453u, 7u, 38u},
    {0x19083457u, 7u, 41u},
    {0x190734D3u, 7u, 38u},
    {0x190734D7u, 7u, 41u},
    {0x190834D3u, 7u, 38u},
    {0x190834D7u, 7u, 41u},
};

constexpr const char* ControlFontNames[] = {
    "SST-EU-ROMAN-L.OTF",
    "SST-EU-ROMAN.OTF",
    "SST-EU-ROMAN-M.OTF",
    "SST-EU-ROMAN-B.OTF",
    "SST-ITALIC-L.OTF",
    "SST-ITALIC-R.OTF",
    "SST-ITALIC-M.OTF",
    "SST-ITALIC-B.OTF",
    "SST-TYPEWRITER-R.OTF",
    "SST-TYPEWRITER-B.OTF",
    "SST-JPPRO-R.OTF",
    "SST-JPPRO-B.OTF",
    "SST-CNGB-HEI-R.TTF",
    "SST-ARABIC-L.OTF",
    "SST-ARABIC-R.OTF",
    "SST-ARABIC-M.OTF",
    "SST-ARABIC-B.OTF",
    "SCE-EXT-HANGUL-L.OTF",
    "SCE-EXT-HANGUL-R.OTF",
    "SCE-EXT-HANGUL-B.OTF",
    "SSTCC-SERIF-MONO.OTF",
    "SSTCC-SERIF.OTF",
    "SSTCC-SANSSERIF-MONO.OTF",
    "SSTCC-SANSSERIF.OTF",
    "SSTCC-CUSUAL.OTF",
    "SSTCC-CURSIVE.OTF",
    "SSTCC-SMALLCAPITAL.OTF",
    "SST-ARIB-STD-B24-R.TTF",
    "SCE-JP-CATTLEYA-L.OTF",
    "SCE-JP-CATTLEYA-B.OTF",
    "SST-ARABIC-L.OTF",
    "SST-ARABIC-R.OTF",
    "SST-ARABIC-M.OTF",
    "SST-ARABIC-B.OTF",
    "SST-THAI-L.OTF",
    "SST-THAI-R.OTF",
    "SST-THAI-M.OTF",
    "SST-THAI-B.OTF",
    "SST-VIETNAMESE-L.OTF",
    "SST-VIETNAMESE-R.OTF",
    "SST-VIETNAMESE-M.OTF",
    "SST-VIETNAMESE-B.OTF",
};

struct ControlAliasRequest {
    std::uint64_t destination;
    std::uint64_t end;
    std::uint32_t fontId;
    std::uint32_t written;
};

const ControlFontRecord* FindControlFont(std::uint32_t fontId) {
    for (const auto& entry : ControlFontTable)
        if (entry.fontId == fontId) return &entry;
    return nullptr;
}

int ControlAliasFontPath(void* object, std::uintptr_t argument) {
    if (object != nullptr) NotImplemented_nid_no_patch("sceFontControl");
    if (argument == 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
    ControlAliasRequest request{};
    if (!GuestCopyIn_nid_no_patch(&request, reinterpret_cast<const void*>(argument), sizeof(request)))
        throw std::runtime_error("sceFontControl: unreadable argument");
    if (request.destination == 0 || request.end <= request.destination) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const std::uint64_t available = request.end - request.destination;
    const std::uint32_t budget = available > ControlNoSpaceLimit ? ControlNoSpaceLimit : static_cast<std::uint32_t>(available);
    const ControlFontRecord* found = FindControlFont(request.fontId);
    if (found == nullptr || found->flags != ControlAliasUsable || found->name >= sizeof(ControlFontNames) / sizeof(ControlFontNames[0]))
        return SCE_FONT_ERROR_NO_SUPPORT_FONTSET;
    char path[64] = {};
    std::size_t head = 0;
    for (const char* prefix = ControlFontPrefix; *prefix != 0; ++prefix) path[head++] = *prefix;
    for (const char* name = ControlFontNames[found->name]; *name != 0; ++name) {
        if (head >= sizeof(path) - 1) return SCE_FONT_ERROR_FUNCTIONAL_LIMIT;
        path[head++] = *name;
    }
    const std::uint64_t need = static_cast<std::uint64_t>(head) + 1;
    const auto destination = reinterpret_cast<void*>(static_cast<std::uintptr_t>(request.destination));
    const auto writtenOut = reinterpret_cast<void*>(static_cast<std::uintptr_t>(argument) + offsetof(ControlAliasRequest, written));
    const std::uint32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(writtenOut, &zero, sizeof(zero))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (need > budget) {
        const char terminator = 0;
        GuestCopyOut_nid_no_patch(destination, &terminator, sizeof(terminator));
        return SCE_FONT_ERROR_FUNCTIONAL_LIMIT;
    }
    if (!GuestCopyOut_nid_no_patch(destination, path, static_cast<std::size_t>(need))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const std::uint32_t written = static_cast<std::uint32_t>(need);
    if (!GuestCopyOut_nid_no_patch(writtenOut, &written, sizeof(written))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int ControlLibraryStore(std::int32_t command, void* object, std::uintptr_t argument) {
    if (object == nullptr) return SCE_FONT_OK;
    auto* library = static_cast<Font::FontLibNative*>(object);
    std::uint32_t previous = 0;
    if (!Font::AcquireLibraryLock(library, previous)) return SCE_FONT_ERROR_INVALID_LIBRARY;
    const auto slot = reinterpret_cast<std::uintptr_t>(argument);
    std::memcpy(library->reserved_0x90 + (command == ControlCommandLibrarySlot ? 8 : 0), &slot, sizeof(slot));
    if (command != ControlCommandLibrarySlot) std::memcpy(library->reserved_0x90 + 8, &slot, sizeof(slot));
    Font::ReleaseLibraryLock(library, previous);
    return SCE_FONT_OK;
}

int ControlLibraryFlag(void* object, std::uintptr_t argument) {
    if (object == nullptr || argument == 0) return SCE_FONT_OK;
    char tag[4] = {};
    if (!GuestCopyIn_nid_no_patch(tag, reinterpret_cast<const void*>(argument), sizeof(tag)))
        throw std::runtime_error("sceFontControl: unreadable tag");
    if (std::memcmp(tag, "all", sizeof(tag)) != 0) return SCE_FONT_OK;
    std::uint8_t flags = 0;
    auto* flagByte = static_cast<std::uint8_t*>(object) + 0xb;
    if (!GuestCopyIn_nid_no_patch(&flags, flagByte, sizeof(flags)))
        throw std::runtime_error("sceFontControl: unreadable object");
    flags |= 0x80;
    if (!GuestCopyOut_nid_no_patch(flagByte, &flags, sizeof(flags))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

}

static_assert(sizeof(ControlAliasRequest) == 24);
static_assert(offsetof(ControlAliasRequest, fontId) == 16);
static_assert(offsetof(ControlAliasRequest, written) == 20);

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceFontControl(std::int32_t command, void* object, std::uintptr_t argument) {
    if (command == ControlCommandAliasFontPath) return ControlAliasFontPath(object, argument);
    if (command == ControlCommandLibraryObject || command == ControlCommandLibrarySlot) return ControlLibraryStore(command, object, argument);
    if (command == ControlCommandLibraryFlag) return ControlLibraryFlag(object, argument);
    return SCE_FONT_OK;
}

}

#pragma GCC visibility pop
