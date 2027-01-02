#ifndef RELINKER_ANALYSIS_SDKSYSCALLROUTEIMPORT_HPP
#define RELINKER_ANALYSIS_SDKSYSCALLROUTEIMPORT_HPP

#include <relinker/analysis/SdkSyscallRoutes.hpp>
#include <domain/ImportModule.hpp>
#include <domain/Types.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker {

inline bool IsSdkSyscallRouteLibrary(const std::string_view library) {
    return library.empty() || library.starts_with("libkernel");
}

inline bool IsSdkSyscallRouteName(const SdkSyscallRoute& route, std::string_view nid) {
    nid = nid.substr(0, nid.find('#'));
    return nid == route.Export || nid == route.Nid || (nid.size() == route.Export.size() + 12 && nid.starts_with(route.Export) && nid.ends_with("_nid_postfix"));
}

inline bool IsSdkSyscallRouteSymbolType(const std::uint8_t symbolType) {
    return symbolType == Elfpatcher::STT_FUNC || symbolType == Elfpatcher::STT_NOTYPE;
}

inline unsigned SdkSyscallRouteRelocationRank(const std::uint32_t relocationType) {
    if (relocationType == Elfpatcher::R_X86_64_JUMP_SLOT) return 3;
    if (relocationType == Elfpatcher::R_X86_64_GLOB_DAT) return 2;
    if (relocationType == Elfpatcher::R_X86_64_64) return 1;
    return 0;
}

inline std::string SdkSyscallRouteLibraryName(const std::vector<std::string>& libraries) {
    const auto library = std::find_if(libraries.begin(), libraries.end(), [](const std::string& name) { return Domain::NeededLibraryName(name) == SdkSyscallRouteLibrary; });
    return library == libraries.end() ? std::string(SdkSyscallRouteLibrary) : *library;
}

inline std::string SdkSyscallRouteNeededLibrary(std::vector<std::string>& libraries) {
    auto library = SdkSyscallRouteLibraryName(libraries);
    if (std::find(libraries.begin(), libraries.end(), library) == libraries.end()) libraries.push_back(library);
    return library;
}

inline bool IsSdkSyscallRouteReachable(const Domain::VirtualAddress target, const Domain::VirtualAddress rip) {
    const auto distance = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(rip);
    return distance >= std::numeric_limits<std::int32_t>::min() && distance <= std::numeric_limits<std::int32_t>::max();
}

struct SdkSyscallRouteSlot {
    std::size_t Header;
    Domain::VirtualAddress Address;
};

inline std::optional<SdkSyscallRouteSlot> FindSdkSyscallRouteSlot(const std::vector<Domain::ProgramHeader>& headers, const Domain::VirtualAddress rip) {
    constexpr std::uint64_t page = 0x1000;
    constexpr auto limit = std::numeric_limits<std::uint64_t>::max();
    const auto covers = [](const Domain::ProgramHeader& header, const std::uint64_t begin, const std::uint64_t end) {
        return header.MappedAddress < end && (header.MappedAddress > limit - header.MemorySize || begin < header.MappedAddress + header.MemorySize);
    };
    for (std::size_t index = 0; index < headers.size(); ++index) {
        const auto& load = headers[index];
        if (load.Type != Elfpatcher::PT_LOAD || (load.Flags & Elfpatcher::PF_W) == 0 || load.MemorySize == 0) continue;
        if (load.MemorySize > limit - 2 * page || load.MappedAddress > limit - 2 * page - load.MemorySize) continue;
        const auto end = load.MappedAddress + load.MemorySize;
        const auto address = (end + 7) & ~std::uint64_t{7};
        if (address + 8 > ((end + page - 1) & ~(page - 1))) continue;
        const bool taken = std::any_of(headers.begin(), headers.end(), [&](const Domain::ProgramHeader& other) {
            if (&other == &load || other.MemorySize == 0) return false;
            if (other.Type == Elfpatcher::PT_GNU_RELRO && covers(other, end - 1, address + 8)) return true;
            if (other.Type != Elfpatcher::PT_LOAD && other.Type != Elfpatcher::PT_TLS && other.Type != Elfpatcher::PT_DYNAMIC) return false;
            return covers(other, end, address + 8);
        });
        if (taken) continue;
        if (!IsSdkSyscallRouteReachable(address, rip)) continue;
        return SdkSyscallRouteSlot{index, address};
    }
    return std::nullopt;
}

inline std::string SdkSyscallRouteFailure(const SdkSyscallRoute& route, const std::string& where = {}, const std::string& reason = "there is no room for an 8-byte import slot after a writable PT_LOAD segment within reach of the stub") {
    return "Homebrew ps5-payload-dev syscall stub " + std::to_string(route.Number) + " cannot be routed: missing libkernel " + std::string(route.Export) + " import" + where + ", and " + reason + "; --trap-sdk-syscall-stubs replaces the stub's syscall with UD2";
}

}

#endif
