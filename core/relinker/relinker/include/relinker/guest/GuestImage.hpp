#ifndef RELINKER_GUESTIMAGE_HPP
#define RELINKER_GUESTIMAGE_HPP

#include <relinker/pipeline/RedZoneFraming.hpp>
#include <codegen/CodegenTypes.hpp>
#include <domain/Types.hpp>
#include <relinker/domain/ISyscallScanner.hpp>
#include <relinker/patching/GamePatch.hpp>
#include <filesystem>
#include <domain/IProgress.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Relinker {

inline constexpr char GuestSymbolSuffix[] = "#guest";
inline constexpr char GuestModuleSuffix[] = ".guest.prx";
inline constexpr char GuestModulePattern[] = "sce_module/*.prx";
inline constexpr std::uint16_t AbsoluteSection = 0xfff1;
inline constexpr char GuestInitializeExport[] = "__aps5_guest_initialize";
inline constexpr std::uint32_t GuestDeferredDependenciesMagic = 0x44504541;
inline constexpr std::uint32_t GuestDeferredSweepMagic = 0x57534550;
inline constexpr std::size_t GuestMaximumDeferredDependencies = 4096;

struct GuestSymbol {
    std::string Name;
    std::uint8_t Info;
    std::uint8_t Visibility;
    std::uint16_t Section;
    std::uint64_t Value;
    std::uint64_t Size;
    std::string Library;
    std::string QualifiedName;
    std::string UnmatchedModule;
};

inline bool IdenticalOrdinaryFunctionExport(const GuestSymbol& left, const GuestSymbol& right) {
    return left.Section != 0 && left.Section < 0xff00 && (left.Info >> 4) != 0 &&
        left.Visibility != 1 && left.Visibility != 2 && (left.Info & 15) == 2 &&
        left.Info == right.Info && left.Visibility == right.Visibility &&
        left.Section == right.Section && left.Value == right.Value && left.Size == right.Size;
}

inline bool OwnTlsSymbol(const GuestSymbol& symbol) {
    return symbol.Section == 0 && symbol.Value == 0 && symbol.Name.empty() && symbol.Info == 6;
}

struct GuestImage {
    std::filesystem::path SourcePath;
    std::string OutputName;
    std::string Soname;
    std::vector<std::string> ModuleNames;
    std::vector<std::uint8_t> Bytes;
    std::vector<Codegen::TrampolineSite> Trampolines;
    std::vector<GamePatch::PatchedRange> PatchedRanges;
    std::vector<Domain::ProgramHeader> Headers;
    std::vector<GuestSymbol> Symbols;
    std::vector<std::string> Dependencies;
    std::vector<std::pair<std::size_t, std::string>> BindingAliases;
    Domain::SysVDynamicSection Dynamic;
    std::vector<std::uint64_t> InitArray;
    std::vector<std::uint64_t> FiniArray;
    std::uint64_t Init = 0;
    bool HasInit = false;
    std::uint64_t Fini = 0;
    bool HasFini = false;
    std::uint64_t Got = 0;
    std::set<std::size_t> PlatformTlsResolverImports;
    bool HasTlsDescriptors = false;
    bool Symbolic = false;
    bool FunctionSymbolRoots = false;
    std::uint64_t IgnoredGlobDatAddends = 0;
    std::vector<std::size_t> NamedImports;
};

struct GuestModuleIdentity {
    std::string Soname;
    std::vector<std::string> ModuleNames;
};

class GuestImageReader {
public:
    GuestModuleIdentity ReadIdentity(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) const;
    GuestImage Read(const std::filesystem::path& path, std::vector<std::uint8_t> bytes, bool windows = false, bool functionSymbolRoots = false) const;
};

struct GuestArtifact {
    std::filesystem::path Path;
    std::vector<std::uint8_t> Bytes;
    std::vector<Domain::CallRegistryEntry> Imports;
    std::filesystem::path SourcePath;
    std::vector<std::string> NeededLibraries;
};

struct GuestModuleInput {
    std::filesystem::path Path;
    std::vector<std::uint8_t> Bytes;
    std::vector<GamePatch::PatchedRange> PatchedRanges;
};

struct BackupCopy {
    std::filesystem::path Copy;
    std::filesystem::path Kept;
    std::string Match;
};

std::vector<BackupCopy> RemoveBackupCopies(std::vector<GuestModuleInput>& modules, bool functionSymbolRoots = false);

class GuestModuleBuilder {
public:
    std::vector<GuestArtifact> Build(const std::filesystem::path& inputPath, const std::filesystem::path& outputPath, Domain::SysVDynamicSection& dynamic, bool windows, bool macos, bool toIntel, Codegen::Amd64OnlyTarget target, ISyscallScanner& syscallScanner, bool lazyBinding, bool omitUnavailableDependencies, const std::string& runPath, const std::set<std::string>& excludedModules, const std::filesystem::path& root, const std::vector<std::filesystem::path>& runtimeDirectories, std::vector<GuestModuleInput> modules, Domain::IProgress& progress, bool functionSymbolRoots = false, const std::set<std::string>& executableModuleNames = {}, bool rosettaReportHostFeatures = false, const std::vector<std::string>& unavailableModules = {}, RedZoneCoverage* redZoneCoverage = nullptr, bool redZoneDefault = false) const;
};

}

#endif
