#ifndef ELFPATCHER_MACOS_IMAGE_HPP
#define ELFPATCHER_MACOS_IMAGE_HPP

#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <codegen/CodegenTypes.hpp>
#include <domain/Types.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Elfpatcher::MacOs {

inline constexpr std::uint32_t MhMagic64 = 0xfeedfacf;
inline constexpr std::uint32_t CpuTypeX8664 = 0x01000007;
inline constexpr std::uint32_t MhExecute = 2;
inline constexpr std::uint32_t LcSegment64 = 0x19;
inline constexpr std::uint64_t ExportKindAbsolute = 2;
inline constexpr std::uint64_t ExportWeakDefinition = 4;
inline constexpr std::uint64_t MetaVersion = 2;
inline constexpr std::size_t MetaLoadBias = 0x08;

struct MacOsBind {
    std::string Symbol;
    std::uint32_t Rva;
    std::int64_t Addend = 0;
    bool Weak = false;
};

struct MacOsExport {
    std::string Symbol;
    std::uint64_t Value;
    std::uint64_t Flags = 0;
};

struct MacOsTlsImport {
    std::string Symbol;
    std::uint32_t Rva;
    bool Module;
    std::int64_t Addend = 0;
};

struct MacOsTlsExport {
    std::string Symbol;
    std::uint64_t Offset;
    std::uint64_t Flags = 0;
};

struct MacOsTraceImport {
    std::uint32_t Rva;
    std::string Name;
    std::string Library;
};

struct MacOsImageInput {
    bool Executable = true;
    bool FunctionSymbolRoots = false;
    std::string InstallName;
    std::string Identifier;
    const std::vector<std::uint8_t>* Source = nullptr;
    const std::vector<Domain::ProgramHeader>* Headers = nullptr;
    Windows::WindowsLoadImage* Image = nullptr;
    std::vector<std::uint32_t> Rebases;
    std::vector<MacOsBind> Binds;
    std::vector<MacOsExport> Exports;
    std::vector<std::string> Dylibs;
    std::vector<std::string> RunPaths;
    std::uint32_t EntryRva = 0;
    std::uint32_t InitRva = 0;
    std::uint32_t FiniRva = 0;
    std::vector<std::uint32_t> InitArrayRvas;
    std::vector<std::uint32_t> FiniArrayRvas;
    std::vector<std::uint32_t> TlsModuleSlots;
    std::optional<std::vector<Domain::VirtualAddress>> TailEntries;
    std::vector<MacOsTlsImport> TlsImports;
    std::vector<MacOsTlsExport> TlsExports;
    const std::vector<Codegen::TrampolineSite>* Trampolines = nullptr;
    bool TraceImports = false;
    std::vector<MacOsTraceImport> Traced;
    std::function<void(std::string_view)> Message;
};

std::uint64_t GuestTlsBlockSize(const Domain::ProgramHeader& tls);

std::vector<std::uint8_t> WriteMacOsImage(MacOsImageInput& input);

std::string MachOLoadPath(const std::string& path, const std::string& origin);
std::vector<std::string> MachORunPaths(const std::string& paths, const std::string& origin);

std::string MachODependency(const std::string& name, const std::string& origin);

std::vector<std::string> ReadNeededLibraries(const Domain::SysVDynamicSection& dynamicSection);

}

#endif
