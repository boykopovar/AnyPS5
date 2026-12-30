#ifndef DOMAIN_GUESTRUNTIME_HPP
#define DOMAIN_GUESTRUNTIME_HPP

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace Domain {

struct GuestImport {
    std::string Name;
    std::uint32_t TargetRva;
    std::uint64_t Addend;
    std::uint32_t RelocationType = 1;
    std::string Library;
    bool Function = false;
    bool Weak = false;
    bool LegacyQualified = false;
};

struct GuestRelroRange {
    std::uint32_t Rva = 0;
    std::uint32_t Size = 0;
};

struct GuestRuntime {
    std::string Path;
    std::vector<GuestImport> Imports;
    std::vector<std::uint32_t> InitArrayRvas;
    std::vector<std::uint32_t> FiniArrayRvas;
    std::uint32_t InitRva = 0;
    std::uint32_t FiniRva = 0;
    bool UsePlatformTlsResolver = true;
    std::vector<std::string> Names;
    std::vector<std::string> UnmatchedImportModules;
    std::set<std::string> ZeroReturnExports;
    bool DeferInitialization = false;
    std::vector<std::string> DeferredDependencies;
    std::vector<std::string> DeferredSweep;
    std::vector<std::string> ImportScope;
    std::vector<GuestRelroRange> RelroRanges;
};

}

#endif
