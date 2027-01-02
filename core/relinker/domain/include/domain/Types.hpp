#ifndef DOMAIN_TYPES_HPP
#define DOMAIN_TYPES_HPP

#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <stdexcept>
#include <domain/AddressTypes.hpp>
#include <domain/GuestRuntime.hpp>

namespace Domain {

struct CodeRange {
    ByteCount Begin;
    ByteCount End;
    bool operator==(const CodeRange&) const = default;
};

struct ElfHeader {
    std::uint16_t Machine;
    std::uint16_t Type;
    std::uint8_t OsAbi;
    std::uint8_t AbiVersion;
    std::uint64_t EntryPoint;
    std::uint64_t ProgramHeaderOffset;
    std::uint64_t SectionHeaderOffset;
    std::uint32_t ProgramHeaderEntrySize;
    std::uint16_t ProgramHeaderCount;
    std::uint32_t SectionHeaderEntrySize;
    std::uint16_t SectionHeaderCount;
    std::uint16_t SectionHeaderStringIndex;
};

struct ProgramHeader {
    std::uint32_t Type;
    std::uint32_t Flags;
    FileByteOffset Offset;
    VirtualAddress MappedAddress;
    VirtualAddress PhysicalAddress;
    ByteCount FileSize;
    ByteCount MemorySize;
    std::uint64_t Alignment;
};

struct SectionHeader {
    std::string Name;
    std::uint32_t Type;
    std::uint64_t Flags;
    VirtualAddress MappedAddress;
    FileByteOffset Offset;
    ByteCount SectionSize;
    std::uint32_t Link;
    std::uint32_t Info;
    std::uint64_t Alignment;
    std::uint64_t EntrySize;
};

struct NidReference {
    std::string Nid;
    std::string Library;
    std::uint32_t RelocationTypeValue;
    FileByteOffset RelocationTableOffset;
    VirtualAddress RelocationAddress;
    std::int64_t Addend;
    bool Weak = false;
    bool Function = false;
    std::uint8_t SymbolType = 0;
};

struct CallSiteInfo {
    std::vector<FileByteOffset> Sites;
    bool Resolved;
};

struct SymbolExport {
    std::string Nid;
    std::string Library;
    FileByteOffset GotOffset;
    FileByteOffset PltOffset;
    CallSiteInfo CallSites;
};

struct DynamicTag {
    std::int64_t Tag;
    std::uint64_t Value;
};

struct RelinkerException : std::runtime_error {
    FileByteOffset FailureOffset;
    bool HasFailureOffset;
    std::string InputPath;

    explicit RelinkerException(const std::string& message)
        : std::runtime_error(message), FailureOffset(0), HasFailureOffset(false) {}

    RelinkerException(const std::string& message, const FileByteOffset failureOffset)
        : std::runtime_error(message), FailureOffset(failureOffset), HasFailureOffset(true) {}
};

struct ExecutablePreinitArray {
    VirtualAddress Address;
    ByteCount Size;
};

struct SysVDynamicSection {
    std::vector<std::uint8_t> DynamicSegmentData;
    std::vector<std::uint8_t> DynSymData;
    std::vector<std::uint8_t> DynStrData;
    std::vector<std::uint8_t> RelaData;
    std::vector<std::uint8_t> RelaPltData;
    std::vector<GuestRuntime> GuestModules;
    std::map<VirtualAddress, std::string> ImportModules;
    std::map<VirtualAddress, std::string> UnmatchedImports;
    std::set<VirtualAddress> FunctionImports;
    std::set<VirtualAddress> NamedImports;
    std::set<std::uint64_t> GuestTlsImportSymbols;
    std::set<std::string> UnmatchedImportModules;
    std::optional<ExecutablePreinitArray> PreinitArray;
    std::vector<std::string> NeededLibraries;
    std::set<std::string> ModulesOnExecutable;
    std::optional<std::vector<VirtualAddress>> TailEntries;
};

struct CallRegistryEntry {
    std::string Nid;
    std::string Library;
    std::string RelocationTypeString;
    FileByteOffset RelocationOffset;
    std::string TargetSection;
    FileByteOffset TargetOffset;
    std::vector<FileByteOffset> CallSites;
    bool CallSitesResolved;
    bool Weak = false;
    std::string LinuxLookup{};
    std::string GuestLibcFallback{};
};

}

#endif
