#include <relinker/guest/GuestImage.hpp>
#include <relinker/analysis/ReferencedTail.hpp>
#include <relinker/analysis/SdkSyscallRouteImport.hpp>
#include <relinker/analysis/ReplacedPltStubs.hpp>
#include <relinker/analysis/SceCodeExtent.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <elfpatcher/general/GuestModuleWriter.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <codegen/IAmd64OnlyConverter.hpp>
#include <domain/ImportModule.hpp>
#include <io/NativePath.hpp>
#include <io/BufferUtils.hpp>
#include <nid/NidCompute.hpp>
#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Relinker {

namespace {

std::optional<Domain::VirtualAddress> FindGuestRouteImportAddress(const GuestImage& image, const SdkSyscallRoute& route, const Domain::VirtualAddress rip) {
    std::optional<Domain::VirtualAddress> candidate;
    for (const auto* table : {&image.Dynamic.RelaPltData, &image.Dynamic.RelaData}) {
        for (std::size_t position = 0; position + 24 <= table->size(); position += 24) {
            const auto info = Io::ReadU64(*table, position + 8);
            const unsigned rank = SdkSyscallRouteRelocationRank(static_cast<std::uint32_t>(info));
            if (rank == 0) {
                continue;
            }
            const auto addend = static_cast<std::int64_t>(Io::ReadU64(*table, position + 16));
            if (addend != 0) {
                continue;
            }
            const auto symbolIndex = static_cast<std::size_t>(info >> 32);
            if (symbolIndex >= image.Symbols.size()) {
                continue;
            }
            const auto& symbol = image.Symbols[symbolIndex];
            if (symbol.Section != 0 || !IsSdkSyscallRouteSymbolType(symbol.Info & 0x0F) || !IsSdkSyscallRouteLibrary(symbol.Library) || !IsSdkSyscallRouteName(route, symbol.Name)) {
                continue;
            }
            const auto target = Io::ReadU64(*table, position);
            if (!IsSdkSyscallRouteReachable(target, rip)) {
                continue;
            }
            if (rank == 3) {
                return target;
            }
            if (!candidate) {
                candidate = target;
            }
        }
    }
    return candidate;
}

struct GuestExport {
    std::size_t Provider;
    std::uint8_t Type;
    bool HostInvisible;
};

std::vector<std::string> ReadNeededNames(const Domain::SysVDynamicSection& dynamic) {
    if (dynamic.DynamicSegmentData.size() % 16 != 0) throw Domain::RelinkerException("Invalid executable dependency table");
    std::vector<std::string> names;
    for (std::size_t offset = 0; offset < dynamic.DynamicSegmentData.size(); offset += 16) {
        if (Io::ReadU64(dynamic.DynamicSegmentData, offset) != 1) throw Domain::RelinkerException("Unexpected executable dependency tag");
        const auto nameOffset = Io::ReadU64(dynamic.DynamicSegmentData, offset + 8);
        if (nameOffset >= dynamic.DynStrData.size()) throw Domain::RelinkerException("Invalid dependency string offset");
        const auto start = dynamic.DynStrData.begin() + static_cast<std::ptrdiff_t>(nameOffset);
        const auto end = std::find(start, dynamic.DynStrData.end(), 0);
        if (end == dynamic.DynStrData.end()) throw Domain::RelinkerException("Unterminated dependency string");
        names.emplace_back(start, end);
    }
    return names;
}

std::string SymbolName(const Domain::SysVDynamicSection& dynamic, const std::size_t index) {
    if (dynamic.DynSymData.size() % 24 != 0 || index >= dynamic.DynSymData.size() / 24) throw Domain::RelinkerException("Invalid symbol index");
    const auto nameOffset = Io::ReadU32(dynamic.DynSymData, index * 24);
    if (nameOffset >= dynamic.DynStrData.size()) throw Domain::RelinkerException("Invalid symbol name offset");
    const auto start = dynamic.DynStrData.begin() + nameOffset;
    const auto end = std::find(start, dynamic.DynStrData.end(), 0);
    if (end == dynamic.DynStrData.end()) throw Domain::RelinkerException("Unterminated symbol name");
    return std::string(start, end);
}

std::set<std::string> ExportedNames(const Domain::SysVDynamicSection& dynamic) {
    std::set<std::string> names;
    for (std::size_t index = 1; index < dynamic.DynSymData.size() / 24; ++index) {
        const auto info = dynamic.DynSymData[index * 24 + 4];
        const auto visibility = dynamic.DynSymData[index * 24 + 5] & 3;
        if (Io::ReadU16(dynamic.DynSymData, index * 24 + 6) != 0 && (info >> 4) != 0 && visibility != 1 && visibility != 2)
            names.insert(SymbolName(dynamic, index));
    }
    return names;
}

void BindNamedImportsByNid(GuestImage& image, const std::set<std::string>& kept) {
    for (const auto index : image.NamedImports) {
        const auto name = SymbolName(image.Dynamic, index);
        if (name.ends_with(GuestSymbolSuffix) || kept.contains(name)) continue;
        if (image.Dynamic.DynStrData.size() > std::numeric_limits<std::uint32_t>::max()) throw Domain::RelinkerException("Guest string table too large");
        Io::WriteU32(image.Dynamic.DynSymData, index * 24, static_cast<std::uint32_t>(image.Dynamic.DynStrData.size()));
        Io::AppendString(image.Dynamic.DynStrData, Nid::ComputeNid(name, ""));
    }
}

std::string FoldFilename(std::string name) {
    for (auto& character : name) if (character >= 'A' && character <= 'Z') character = static_cast<char>(character + ('a' - 'A'));
    return name;
}

std::string ModuleStem(std::string name, const bool windows) {
    if (windows) name = FoldFilename(std::move(name));
    for (const std::string_view suffix : {".debug_prx", ".suprx", ".sprx", ".prx"}) {
        if (name.size() > suffix.size() && name.ends_with(suffix)) return name.substr(0, name.size() - suffix.size());
    }
    return {};
}

}

std::vector<GuestArtifact> GuestModuleBuilder::Build(const std::filesystem::path& inputPath, const std::filesystem::path& outputPath, Domain::SysVDynamicSection& dynamic, const bool windows, const bool macos, const bool toIntel, const Codegen::Amd64OnlyTarget target, ISyscallScanner& syscallScanner, const bool lazyBinding, const bool omitUnavailableDependencies, const std::string& runPath, const std::set<std::string>& excludedModules, const std::filesystem::path& root, const std::vector<std::filesystem::path>& runtimeDirectories, std::vector<GuestModuleInput> modules, Domain::IProgress& progress, const bool functionSymbolRoots, const std::set<std::string>& executableModuleNames, const bool rosettaReportHostFeatures, const std::vector<std::string>& unavailableModules, RedZoneCoverage* const redZoneCoverage) const {
    std::vector<std::filesystem::path> paths;
    std::map<std::filesystem::path, GuestImage> discovered;
    const auto normalizedInput = Io::NormalizePath(inputPath);
    const auto normalizedOutput = Io::NormalizePath(outputPath);
    progress.Report({Domain::ProgressStage::Modules, {}, 0, modules.size()});
    for (auto& module : modules) {
        const auto path = Io::NormalizePath(module.Path);
        if (path == normalizedInput) throw Domain::RelinkerException("Module path collides with the input executable: " + Io::Utf8Path(path));
        if (path == normalizedOutput) throw Domain::RelinkerException("Executable output would overwrite an input module: " + Io::Utf8Path(path));
        const auto relative = Io::LexicallyRelative(path, root);
        if (relative.empty() || relative.has_root_path() || *relative.begin() == "..") throw Domain::RelinkerException("Module is outside module root: " + Io::Utf8Path(path));
        if (excludedModules.contains(Io::Utf8Path(path.filename()))) throw Domain::RelinkerException("Excluded module supplied to converter: " + Io::Utf8Path(path));
        if (discovered.contains(path)) throw Domain::RelinkerException("Duplicate module path: " + Io::Utf8Path(path));
        paths.push_back(path);
        auto image = GuestImageReader().Read(path, std::move(module.Bytes), windows, functionSymbolRoots);
        if ((windows || macos) && image.HasTlsDescriptors)
            throw Domain::RelinkerException("TLS descriptors in guest modules require Linux output: " + Io::Utf8Path(path));
        image.PatchedRanges = std::move(module.PatchedRanges);
        discovered.emplace(path, std::move(image));
    }
    const auto neededNames = ReadNeededNames(dynamic);
    std::set<std::string> missingNeeded;
    std::map<std::string, std::filesystem::path> neededAliases;
    std::map<std::string, std::filesystem::path> ambiguousAliases;
    for (const auto& name : neededNames) {
        if (excludedModules.contains(name)) continue;
        if (std::any_of(paths.begin(), paths.end(), [&](const auto& path) { return Io::Utf8Path(path.filename()) == name || (windows && FoldFilename(Io::Utf8Path(path.filename())) == FoldFilename(name)); })) continue;
        const auto stem = ModuleStem(name, windows);
        const auto matchesStem = [&](const auto& path) { return ModuleStem(Io::Utf8Path(path.filename()), windows) == stem; };
        const auto alias = stem.empty() ? paths.end() : std::find_if(paths.begin(), paths.end(), matchesStem);
        if (alias == paths.end()) {
            missingNeeded.insert(name);
            continue;
        }
        neededAliases.emplace(name, *alias);
        const auto other = std::find_if(std::next(alias), paths.end(), matchesStem);
        if (other != paths.end()) ambiguousAliases.emplace(name, *other);
    }
    const auto matchesIdentity = [](const std::string& name, const std::vector<std::string>& identities) {
        const auto stem = std::string_view(name).substr(0, name.size() - Domain::ModuleSuffix(name).size());
        return std::any_of(identities.begin(), identities.end(), [&](const auto& identity) { return name == identity || stem == identity; });
    };
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    if (!paths.empty() && lazyBinding) throw Domain::RelinkerException("Guest modules require eager binding; --lazy-binding is incompatible");
    std::vector<GuestImage> images;
    std::unordered_map<std::string, std::vector<GuestExport>> exports;
    std::map<std::string, std::set<std::size_t>> sharedExports;
    std::set<std::string> outputNames;
    for (const auto& path : paths) {
        auto image = std::move(discovered.at(path));
        const auto fail = [&](const std::string& message) {
            Domain::RelinkerException error(message);
            error.InputPath = Io::Utf8Path(path);
            throw error;
        };
        if (image.OutputName.find_first_of("$\r\n") != std::string::npos) fail("Unsupported guest filename: " + image.OutputName);
        std::string folded = image.OutputName;
        if (windows) {
            for (auto& value : folded) {
                if (static_cast<unsigned char>(value) >= 128 || value == ':' || value == '$') fail("Unsupported Windows guest filename: " + image.OutputName);
                if (value >= 'A' && value <= 'Z') value = static_cast<char>(value + ('a' - 'A'));
            }
        }
        if (!outputNames.insert(folded).second) fail("Conflicting guest output filename: " + image.OutputName);
        for (const auto& symbol : image.Symbols) {
            if (symbol.Section == 0 || symbol.Section == AbsoluteSection || (symbol.Info >> 4) == 0 || symbol.Visibility == 1 || symbol.Visibility == 2) continue;
            auto& providers = exports[symbol.Name];
            const bool repeated = !providers.empty() && providers.back().Provider == images.size();
            const auto type = static_cast<std::uint8_t>(symbol.Info & 15);
            const bool hostInvisible = !windows && !macos && symbol.Value == 0 && type != 6 && (type != 2 || symbol.Section >= 0xff00);
            if (!repeated) providers.push_back({images.size(), type, hostInvisible});
            if (!windows && providers.size() > 1)
                for (const auto& provider : providers) sharedExports[symbol.Name].insert(provider.Provider);
        }
        images.push_back(std::move(image));
    }
    for (const auto& image : images)
        if (image.IgnoredGlobDatAddends != 0)
            progress.Message("Note: " + Io::Utf8Path(image.SourcePath) + ": GLOB_DAT addends ignored per the x86-64 psABI: " + std::to_string(image.IgnoredGlobDatAddends));
    std::map<std::string, std::size_t> guestNames;
    std::map<std::string, std::size_t> windowsGuestFiles;
    for (std::size_t index = 0; index < images.size(); ++index) {
        for (const auto& name : {Io::Utf8Path(images[index].SourcePath.filename()), images[index].Soname}) {
            if (name.empty()) continue;
            const auto [found, inserted] = guestNames.emplace(name, index);
            if (!inserted && found->second != index) throw Domain::RelinkerException("Ambiguous guest dependency name: " + name);
        }
        if (windows) windowsGuestFiles.emplace(FoldFilename(Io::Utf8Path(images[index].SourcePath.filename())), index);
    }
    for (const auto& [name, path] : neededAliases) {
        if (guestNames.contains(name)) continue;
        if (const auto other = ambiguousAliases.find(name); other != ambiguousAliases.end())
            throw Domain::RelinkerException("Ambiguous needed module: " + name + " (" + Io::Utf8Path(path) + " and " + Io::Utf8Path(other->second) + ")");
        const auto image = std::find_if(images.begin(), images.end(), [&](const auto& candidate) { return candidate.SourcePath == path; });
        if (image == images.end()) throw Domain::RelinkerException("Needed module alias has no guest image: " + name);
        const auto index = static_cast<std::size_t>(image - images.begin());
        const auto [found, inserted] = guestNames.emplace(name, index);
        if (!inserted && found->second != index) throw Domain::RelinkerException("Ambiguous guest dependency name: " + name);
    }
    const auto findGuest = [&](const std::string& name) {
        const auto exact = guestNames.find(name);
        if (exact != guestNames.end() || !windows) return exact;
        const auto file = windowsGuestFiles.find(FoldFilename(name));
        return file == windowsGuestFiles.end() ? guestNames.end() : guestNames.emplace(name, file->second).first;
    };
    std::set<std::string> unavailableNames;
    std::set<std::string> unavailableStems;
    for (const auto& name : unavailableModules) {
        unavailableNames.insert(windows ? FoldFilename(name) : name);
        const auto stem = ModuleStem(name, windows);
        if (!stem.empty()) unavailableStems.insert(stem);
    }
    const auto resolveIdentity = [&](const std::string& name) {
        if (findGuest(name) != guestNames.end()) return;
        std::size_t match = images.size();
        for (std::size_t index = 0; index < images.size(); ++index) {
            const auto& identities = images[index].ModuleNames;
            if (!matchesIdentity(name, identities)) continue;
            if (match != images.size()) throw Domain::RelinkerException("Ambiguous guest module identity: " + name);
            match = index;
        }
        if (match != images.size()) guestNames.emplace(name, match);
    };
    const auto unavailableSelf = [&](const std::string& name) {
        return !unavailableNames.empty() && !excludedModules.contains(name) && findGuest(name) == guestNames.end() &&
               (unavailableNames.contains(windows ? FoldFilename(name) : name) || unavailableStems.contains(ModuleStem(name, windows)));
    };
    for (const auto& name : missingNeeded) {
        resolveIdentity(name);
        if (unavailableSelf(name)) throw Domain::RelinkerException("Required SELF module unavailable: " + name);
    }
    for (const auto& image : images) for (const auto& name : image.Dependencies) resolveIdentity(name);
    const auto neededModule = [&](const std::string& module, const std::vector<std::string>& names) {
        std::string matched;
        auto provider = images.size();
        for (const auto& name : names) {
            const auto guest = findGuest(name);
            if (guest == guestNames.end() || guest->second == provider || !matchesIdentity(module, images[guest->second].ModuleNames)) continue;
            if (provider != images.size()) return std::string{};
            provider = guest->second;
            matched = name;
        }
        return matched;
    };
    for (const auto& [address, module] : dynamic.UnmatchedImports) {
        const auto name = neededModule(module, neededNames);
        if (name.empty()) continue;
        dynamic.ImportModules.emplace(address, name);
        dynamic.UnmatchedImportModules.erase(module);
    }
    for (auto& image : images) {
        for (auto& symbol : image.Symbols) {
            if (symbol.UnmatchedModule.empty()) continue;
            symbol.Library = neededModule(symbol.UnmatchedModule, image.Dependencies);
            if (!symbol.Library.empty()) image.Dynamic.UnmatchedImportModules.erase(symbol.UnmatchedModule);
        }
    }
    const auto rejectSharedImport = [&](const std::string& name, const std::string& importer, const std::set<std::size_t>* scope = nullptr) {
        const auto shared = sharedExports.find(name);
        if (shared == sharedExports.end()) return;
        std::string providers;
        for (const auto provider : shared->second) if (scope == nullptr || scope->contains(provider)) providers += " " + Io::Utf8Path(images[provider].SourcePath);
        throw Domain::RelinkerException("Ambiguous guest import " + name + " in " + importer + ": exported by" + providers);
    };
    const auto rename = [](std::vector<std::uint8_t>& symbols, std::vector<std::uint8_t>& strings, std::size_t index, const std::string& name) {
        if (strings.size() > std::numeric_limits<std::uint32_t>::max()) throw Domain::RelinkerException("Guest string table too large");
        Io::WriteU32(symbols, index * 24, static_cast<std::uint32_t>(strings.size()));
        Io::AppendString(strings, name + GuestSymbolSuffix);
    };
    const auto moduleBase = [](const std::string& name) { return name.substr(0, name.size() - Domain::ModuleSuffix(name).size()); };
    for (const auto& option : executableModuleNames)
        for (const auto& name : neededNames)
            if (moduleBase(option) == moduleBase(name)) throw Domain::RelinkerException("--executable-module " + option + " names a library the executable needs: " + name);
    std::set<std::string> matchedExecutableModules;
    const auto noteExecutableModule = [&](const std::string& name) {
        for (const auto& option : executableModuleNames) {
            if (moduleBase(option) != moduleBase(name)) continue;
            if (findGuest(name) != guestNames.end()) throw Domain::RelinkerException("--executable-module " + option + " names a bundled module: " + name);
            matchedExecutableModules.insert(option);
            if (dynamic.ModulesOnExecutable.insert(name).second) progress.Message("Needed module " + name + " is resolved on the executable (--executable-module " + option + ")");
        }
    };
    for (const auto& image : images) for (const auto& name : image.Dependencies) noteExecutableModule(name);
    for (const auto& name : executableModuleNames)
        if (!matchedExecutableModules.contains(name)) progress.Message("Warning: --executable-module " + name + " matches no needed module");
    if (paths.empty()) return {};
    const auto onExecutable = [&](const std::string& name) { return dynamic.ModulesOnExecutable.contains(name); };
    std::map<std::string, std::uint8_t> executableExportTypes;
    for (std::size_t index = 1; !dynamic.ModulesOnExecutable.empty() && index < dynamic.DynSymData.size() / 24; ++index) {
        const auto section = Io::ReadU16(dynamic.DynSymData, index * 24 + 6);
        const auto visibility = dynamic.DynSymData[index * 24 + 5] & 3;
        if (section == 0 || (windows && section >= 0xff00) || (dynamic.DynSymData[index * 24 + 4] >> 4) == 0 || visibility == 1 || visibility == 2) continue;
        const auto name = SymbolName(dynamic, index);
        executableExportTypes.emplace(name.substr(0, name.find('#')), dynamic.DynSymData[index * 24 + 4] & 15);
    }
    const auto bindingName = [&](const std::string& name, const std::size_t provider) {
        if (windows || !sharedExports.contains(name)) return name;
        return name + "#module" + std::to_string(provider);
    };
    const auto rejectHostInvisible = [&](const GuestExport& provider, const std::string& name, const std::string& importer) {
        if (!provider.HostInvisible) return;
        throw Domain::RelinkerException("Guest import " + name + " in " + importer + " binds to an export at address 0 in " +
                                        Io::Utf8Path(images[provider.Provider].SourcePath) + " that the Linux loader skips");
    };
    const auto declaresHost = [&](const std::string& library) { return !windows && !library.empty() && findGuest(library) == guestNames.end(); };
    if (dynamic.DynSymData.size() % 24 != 0) throw Domain::RelinkerException("Invalid executable symbol table");
    std::vector<std::string> executableModules(dynamic.DynSymData.size() / 24);
    std::vector<bool> executableReferences(executableModules.size());
    std::set<std::size_t> executableProviders;
    bool executableLoadsModules = false;
    for (const auto* table : {&dynamic.RelaData, &dynamic.RelaPltData}) {
        if (table->size() % 24 != 0) throw Domain::RelinkerException("Invalid executable relocation table");
        for (std::size_t offset = 0; offset < table->size(); offset += 24) {
            const auto info = Io::ReadU64(*table, offset + 8);
            const auto symbol = info >> 32;
            if (symbol != 0 && symbol < executableReferences.size() && (info & 0xffffffffu) != 0) executableReferences[symbol] = true;
            const auto module = dynamic.ImportModules.find(Io::ReadU64(*table, offset));
            if (symbol != 0 && symbol < executableModules.size() && module != dynamic.ImportModules.end()) executableModules[symbol] = module->second;
        }
    }
    for (std::size_t offset = 0; offset < dynamic.DynSymData.size(); offset += 24) {
        if (Io::ReadU16(dynamic.DynSymData, offset + 6) != 0) continue;
        const auto nameOffset = Io::ReadU32(dynamic.DynSymData, offset);
        if (nameOffset >= dynamic.DynStrData.size()) throw Domain::RelinkerException("Invalid executable symbol name offset");
        const auto start = dynamic.DynStrData.begin() + nameOffset;
        const auto end = std::find(start, dynamic.DynStrData.end(), 0);
        if (end == dynamic.DynStrData.end()) throw Domain::RelinkerException("Unterminated executable symbol name");
        const std::string name(start, end);
        const std::string base = name.substr(0, name.find('#'));
        if (executableReferences[offset / 24] && base == "wzvqT4UqKX8") executableLoadsModules = true;
        if (declaresHost(executableModules[offset / 24])) continue;
        const auto shared = sharedExports.find(base);
        std::size_t needed = 0;
        std::size_t neededProvider = images.size();
        if (shared != sharedExports.end()) {
            for (const auto provider : shared->second) {
                const auto& file = images[provider].SourcePath.filename().string();
                const auto& soname = images[provider].Soname;
                if (std::find(neededNames.begin(), neededNames.end(), file) == neededNames.end() &&
                    (soname.empty() || std::find(neededNames.begin(), neededNames.end(), soname) == neededNames.end())) continue;
                if (++needed > 1) break;
                neededProvider = provider;
            }
        }
        const auto declared = windows || executableModules[offset / 24].empty() ? guestNames.end() : findGuest(executableModules[offset / 24]);
        const auto found = exports.find(name);
        const GuestExport* declaredProvider = nullptr;
        if (declared != guestNames.end() && found != exports.end()) {
            const auto candidate = std::find_if(found->second.begin(), found->second.end(), [&](const auto& entry) { return entry.Provider == declared->second; });
            if (candidate != found->second.end()) declaredProvider = &*candidate;
        }
        if (needed != 1 && declaredProvider == nullptr) rejectSharedImport(base, Io::Utf8Path(inputPath));
        if (windows && (dynamic.DynSymData[offset + 4] & 15) == 6 && executableReferences[offset / 24]) {
            const auto& library = executableModules[offset / 24];
            const auto guest = library.empty() ? guestNames.end() : findGuest(library);
            const GuestExport* provider = nullptr;
            if (found != exports.end()) {
                for (const auto& candidate : found->second) {
                    if (!library.empty() && (guest == guestNames.end() || guest->second != candidate.Provider)) continue;
                    if (provider != nullptr) throw Domain::RelinkerException("Ambiguous guest import after stripping #: " + name);
                    provider = &candidate;
                }
            }
            if (provider == nullptr) throw Domain::RelinkerException("Windows executable TLS import requires a guest TLS export: " + name);
            if (provider->Type != 6) throw Domain::RelinkerException("Guest import/export type mismatch: " + name);
            dynamic.GuestTlsImportSymbols.insert(offset / 24);
        }
        if (!windows && found != exports.end() && (declared == guestNames.end() || declaredProvider != nullptr)) {
            if (declaredProvider != nullptr) {
                const auto type = dynamic.DynSymData[offset + 4] & 15;
                const auto exportType = declaredProvider->Type;
                if (type != 0 && type != exportType && (exportType != 0 || type == 6)) throw Domain::RelinkerException("Guest import/export type mismatch: " + name);
                if (declaredProvider->Type == 6 && type == 0 && executableReferences[offset / 24]) throw Domain::RelinkerException("Non-TLS relocation against guest TLS export: " + name);
            }
            const auto boundProvider = declaredProvider != nullptr ? declared->second : neededProvider;
            rename(dynamic.DynSymData, dynamic.DynStrData, offset / 24, boundProvider != images.size() ? bindingName(name, boundProvider) : name);
            if (executableReferences[offset / 24]) {
                if (declaredProvider != nullptr) rejectHostInvisible(*declaredProvider, name, Io::Utf8Path(inputPath));
                else if (found->second.size() == 1) rejectHostInvisible(found->second.front(), name, Io::Utf8Path(inputPath));
                else if (needed == 1)
                    for (const auto& candidate : found->second)
                        if (candidate.Provider == neededProvider) rejectHostInvisible(candidate, name, Io::Utf8Path(inputPath));
                if (declaredProvider != nullptr) executableProviders.insert(declared->second);
                else if (found->second.size() == 1) executableProviders.insert(found->second.front().Provider);
            }
        }
    }
    std::vector<std::set<std::size_t>> dependencies(images.size());
    std::vector<std::set<std::size_t>> systemImports(images.size());
    std::vector<std::map<std::size_t, std::string>> importBindings(images.size());
    const bool hasGuestTlsResolver = exports.contains("vNe1w4diLCs");
    for (std::size_t index = 0; index < images.size(); ++index) {
        for (const auto& name : images[index].Dependencies) {
            const auto found = findGuest(name);
            if (found != guestNames.end() && found->second != index) dependencies[index].insert(found->second);
        }
    }
    const auto standardDirectory = [&](const std::size_t index) {
        const auto directory = Io::NormalizePath(images[index].SourcePath.parent_path());
        return directory == Io::NormalizePath(root / "sce_module") || directory == Io::NormalizePath(root / "sce_modules") || directory == Io::NormalizePath(root / "prx");
    };
    const auto isRuntime = [&](const std::size_t index) {
        return (executableLoadsModules && standardDirectory(index)) ||
            std::find(runtimeDirectories.begin(), runtimeDirectories.end(), Io::NormalizePath(images[index].SourcePath.parent_path())) != runtimeDirectories.end();
    };
    std::vector<std::set<std::size_t>> importScopes(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        auto& scope = importScopes[index];
        std::vector<std::size_t> pending{index};
        for (std::size_t global = 0; global < images.size(); ++global)
            if (standardDirectory(index) || !isRuntime(index) || standardDirectory(global) || !isRuntime(global)) pending.push_back(global);
        while (!pending.empty()) {
            const auto dependency = pending.back();
            pending.pop_back();
            if (!scope.insert(dependency).second) continue;
            pending.insert(pending.end(), dependencies[dependency].begin(), dependencies[dependency].end());
        }
    }
    for (std::size_t index = 0; index < images.size(); ++index) {
        std::set<std::size_t> referencedSymbols;
        for (const auto* table : {&images[index].Dynamic.RelaData, &images[index].Dynamic.RelaPltData}) {
            for (std::size_t offset = 0; offset < table->size(); offset += 24) {
                const auto info = Io::ReadU64(*table, offset + 8);
                if ((info & 0xffffffffu) != 0) referencedSymbols.insert(info >> 32);
            }
        }
        for (std::size_t symbolIndex = 0; symbolIndex < images[index].Symbols.size(); ++symbolIndex) {
            const auto& symbol = images[index].Symbols[symbolIndex];
            if (symbol.Section != 0 || symbol.Name.empty()) continue;
            if (onExecutable(symbol.Library)) {
                const auto subject = symbol.Name + ", which " + Io::Utf8Path(images[index].SourcePath) + " imports from " + symbol.Library + " (--executable-module)";
                const auto exported = executableExportTypes.find(symbol.Name);
                if (referencedSymbols.contains(symbolIndex)) {
                    if ((symbol.Info & 15) == 6 || (exported != executableExportTypes.end() && exported->second == 6)) throw Domain::RelinkerException("Unsupported TLS import from the executable: " + subject);
                    if (exported == executableExportTypes.end() && (symbol.Info >> 4) != 2) throw Domain::RelinkerException("The executable does not export " + subject);
                    if (exported != executableExportTypes.end() && (symbol.Info & 15) != 0 && exported->second != 0 && (symbol.Info & 15) != exported->second)
                        throw Domain::RelinkerException("Guest import/export type mismatch: " + subject);
                }
                systemImports[index].insert(symbolIndex);
                continue;
            }
            if (declaresHost(symbol.Library)) {
                systemImports[index].insert(symbolIndex);
                continue;
            }
            const bool scopedImport = symbol.Library.empty() && symbol.QualifiedName == symbol.Name;
            const auto declared = symbol.Library.empty() ? guestNames.end() : findGuest(symbol.Library);
            const auto shared = sharedExports.find(symbol.Name);
            if (!scopedImport && (shared == sharedExports.end() || declared == guestNames.end() || !shared->second.contains(declared->second)))
                rejectSharedImport(symbol.Name, Io::Utf8Path(images[index].SourcePath));
            const auto found = exports.find(symbol.Name);
            const GuestExport* provider = nullptr;
            if (found != exports.end()) {
                for (const auto& candidate : found->second) {
                    if (!symbol.Library.empty() && (declared == guestNames.end() || declared->second != candidate.Provider)) continue;
                    if (scopedImport && !importScopes[index].contains(candidate.Provider)) continue;
                    if (provider != nullptr) {
                        rejectSharedImport(symbol.Name, Io::Utf8Path(images[index].SourcePath), &importScopes[index]);
                        throw Domain::RelinkerException("Ambiguous guest import after stripping #: " + symbol.Name);
                    }
                    provider = &candidate;
                }
            }
            if (provider != nullptr) {
                if (windows && symbol.Library.empty() && !scopedImport)
                    images[index].Symbols[symbolIndex].Library = Io::Utf8Path(images[provider->Provider].SourcePath.filename());
                const auto type = symbol.Info & 15;
                if (type != 0 && type != provider->Type && (provider->Type != 0 || type == 6)) throw Domain::RelinkerException("Guest import/export type mismatch: " + symbol.Name);
                if (provider->Type == 6 && type == 0 && referencedSymbols.contains(symbolIndex)) throw Domain::RelinkerException("Non-TLS relocation against guest TLS export: " + symbol.Name);
                if (referencedSymbols.contains(symbolIndex)) rejectHostInvisible(*provider, symbol.Name, Io::Utf8Path(images[index].SourcePath));
                if (provider->Provider != index && referencedSymbols.contains(symbolIndex)) dependencies[index].insert(provider->Provider);
                if (!windows && sharedExports.contains(symbol.Name))
                    importBindings[index].emplace(symbolIndex, bindingName(symbol.Name, provider->Provider));
            } else if (windows && (symbol.Info & 15) == 6) throw Domain::RelinkerException("Windows guest TLS import requires a guest TLS export: " + symbol.Name);
            if (provider == nullptr) systemImports[index].insert(symbolIndex);
        }
        if (!windows) {
            auto& image = images[index];
            for (const auto symbolIndex : systemImports[index]) {
                const auto& symbol = image.Symbols[symbolIndex];
                const bool scoped = symbol.Library.empty() && symbol.QualifiedName == symbol.Name;
                if (symbol.Name == "vNe1w4diLCs" && (scoped || !hasGuestTlsResolver))
                    image.PlatformTlsResolverImports.insert(symbolIndex);
            }
        }
    }
    std::vector<bool> required(images.size());
    const std::function<void(std::size_t)> require = [&](const std::size_t index) {
        if (required[index]) return;
        required[index] = true;
        for (const auto dependency : dependencies[index]) require(dependency);
    };
    for (const auto& name : neededNames) {
        const auto found = findGuest(name);
        if (found != guestNames.end() && (!windows || standardDirectory(found->second))) require(found->second);
    }
    for (const auto provider : executableProviders) require(provider);
    for (std::size_t index = 0; index < images.size(); ++index) {
        if (!isRuntime(index)) require(index);
        if (windows || executableLoadsModules) for (const auto dependency : dependencies[index]) if (standardDirectory(dependency)) require(dependency);
    }
    const auto deferred = [&](const std::size_t index) {
        return !required[index] && isRuntime(index);
    };
    const auto deferredLinuxStart = [&](const std::size_t index) {
        return isRuntime(index) && (!standardDirectory(index) || (executableLoadsModules && !required[index]));
    };
    std::vector<std::string> deferredSweep;
    if (windows) {
        std::set<std::size_t> dependedOn;
        for (std::size_t index = 0; index < images.size(); ++index) for (const auto dependency : dependencies[index]) if (dependency != index && deferred(dependency)) dependedOn.insert(dependency);
        for (const auto dependency : dependedOn) deferredSweep.push_back(images[dependency].OutputName);
    }
    const auto appDirectory = [&](const GuestImage& image) {
        const auto directory = Io::LexicallyRelative(image.SourcePath.parent_path(), root).generic_string();
        return directory == "." ? std::string("app0") : "app0/" + directory;
    };
    if (!windows) {
        const auto executableExports = macos ? std::set<std::string>{} : ExportedNames(dynamic);
        for (std::size_t module = 0; module < images.size(); ++module) {
            auto& image = images[module];
            std::set<std::string> aliased;
            for (std::size_t index = 1; index < image.Symbols.size(); ++index) {
                const auto& symbol = image.Symbols[index];
                const bool exported = symbol.Section != 0 && (symbol.Info >> 4) != 0 && symbol.Visibility != 1 && symbol.Visibility != 2;
                if (((symbol.Section == 0 && !declaresHost(symbol.Library) && !systemImports[module].contains(index)) || exported) && exports.contains(symbol.Name)) {
                    const auto bound = importBindings[module].find(index);
                    rename(image.Dynamic.DynSymData, image.Dynamic.DynStrData, index, bound == importBindings[module].end() ? symbol.Name : bound->second);
                }
                const auto shared = sharedExports.find(symbol.Name);
                if (exported && shared != sharedExports.end() && shared->second.contains(module) && aliased.insert(symbol.Name).second)
                    image.BindingAliases.emplace_back(index, symbol.Name + "#module" + std::to_string(module) + GuestSymbolSuffix);
            }
            if (!macos) BindNamedImportsByNid(image, executableExports);
        }
    }
    std::vector<std::size_t> order;
    std::vector<unsigned char> states(images.size());
    const std::function<void(std::size_t)> visit = [&](std::size_t index) {
        if (states[index] == 1) throw Domain::RelinkerException("Cyclic guest initialization dependency: " + Io::Utf8Path(images[index].SourcePath));
        if (states[index] == 2) return;
        states[index] = 1;
        for (const auto dependency : dependencies[index]) visit(dependency);
        states[index] = 2;
        order.push_back(index);
    };
    for (std::size_t index = 0; index < images.size(); ++index) visit(index);
    std::vector<std::string> hostLibraries;
    std::vector<std::vector<std::string>> moduleHostLibraries(images.size());
    std::set<std::string> uniqueHosts;
    const auto hostLibrary = [&](const std::string& name) { return windows || macos ? name : Domain::NeededLibraryName(name); };
    std::vector<std::filesystem::path> runDirectories;
    bool runDirectoriesExist = !windows && !macos;
    for (std::size_t begin = 0; !windows && !macos && begin <= runPath.size();) {
        const auto end = std::min(runPath.find(':', begin), runPath.size());
        const auto component = std::string_view(runPath).substr(begin, end - begin);
        std::filesystem::path directory;
        if (component == "$ORIGIN") directory = outputPath.parent_path();
        else if (component.starts_with("$ORIGIN/")) directory = outputPath.parent_path() / std::string(component.substr(8));
        else if (component.starts_with('/')) directory = std::string(component);
        std::error_code error;
        const bool exists = !directory.empty() && std::filesystem::is_directory(directory, error) && !error;
        runDirectoriesExist = runDirectoriesExist && exists;
        runDirectories.push_back(std::move(directory));
        begin = end + 1;
    }
    std::set<std::pair<std::size_t, std::string>> reportedDependencies;
    const auto unavailableUnused = [&](std::size_t index, const std::string& dependency) {
        if (findGuest(dependency) != guestNames.end()) return false;
        const bool unavailable = unavailableSelf(dependency);
        if (!runDirectoriesExist && !unavailable) return false;
        const auto stem = ModuleStem(dependency, windows);
        const auto& symbols = images[index].Symbols;
        const bool imported = std::any_of(symbols.begin(), symbols.end(), [&](const auto& symbol) {
            return symbol.Section == 0 && !symbol.Library.empty() &&
                   (symbol.Library == dependency || (!stem.empty() && (symbol.Library == stem || ModuleStem(symbol.Library, windows) == stem)));
        });
        if (imported && unavailable) throw Domain::RelinkerException("Required SELF module unavailable: " + dependency);
        if (imported || stem.empty() || !runDirectoriesExist) return false;
        const auto file = hostLibrary(dependency);
        for (const auto& directory : runDirectories) {
            std::error_code error;
            const auto status = std::filesystem::status(directory / file, error);
            if (std::filesystem::is_regular_file(status) || !std::filesystem::status_known(status) ||
                status.type() == std::filesystem::file_type::unknown) return false;
        }
        if (reportedDependencies.emplace(index, dependency).second) {
            const auto subject = Io::Utf8Path(images[index].SourcePath) + " needs " + dependency + ", which no module or run path library provides and from which it imports nothing";
            progress.Message(omitUnavailableDependencies ? "Warning: " + subject + "; it is left out of the needed libraries" : "Note: " + subject + "; --omit-unavailable-dependencies leaves it out");
        }
        return omitUnavailableDependencies;
    };
    const auto addHost = [&](const std::string& name, const bool startup) {
        if (findGuest(name) != guestNames.end()) return;
        if (name.empty() || name.find_first_of("/\\:$") != std::string::npos) throw Domain::RelinkerException("Invalid host dependency: " + name);
        if (const auto host = hostLibrary(name); startup && uniqueHosts.insert(host).second) hostLibraries.push_back(host);
    };
    for (const auto& name : neededNames) addHost(name, true);
    for (std::size_t index = 0; index < images.size(); ++index) {
        auto& hosts = moduleHostLibraries[index];
        for (const auto& dependency : images[index].Dependencies) {
            if (onExecutable(dependency) || unavailableUnused(index, dependency)) continue;
            addHost(dependency, windows || !deferred(index));
            if (findGuest(dependency) == guestNames.end()) hosts.push_back(hostLibrary(dependency));
        }
        if (!windows && !macos && images[index].HasInit) {
            if (std::find(hosts.begin(), hosts.end(), "libkernel.prx") == hosts.end()) hosts.push_back("libkernel.prx");
            if (!deferred(index) && uniqueHosts.insert("libkernel.prx").second) hostLibraries.push_back("libkernel.prx");
        }
        if (std::find(hosts.begin(), hosts.end(), "libSceLibcInternal.prx") != hosts.end() &&
            std::find(hosts.begin(), hosts.end(), "libc.prx") == hosts.end()) hosts.push_back("libc.prx");
    }
    if (uniqueHosts.contains("libSceLibcInternal.prx") && uniqueHosts.insert("libc.prx").second) hostLibraries.push_back("libc.prx");
    if (uniqueHosts.contains("libkernel.prx")) {
        const std::string provider = "libkernel_sys.prx";
        const bool available = std::any_of(runDirectories.begin(), runDirectories.end(), [&](const auto& directory) {
            std::error_code error;
            return std::filesystem::exists(directory / provider, error) && !error;
        });
        if (available && uniqueHosts.insert(provider).second) hostLibraries.push_back(provider);
    }
    std::set<std::string> loadedHosts;
    for (const auto& name : uniqueHosts) loadedHosts.insert(Domain::NeededLibraryName(name));
    for (const auto& hosts : moduleHostLibraries) for (const auto& name : hosts) loadedHosts.insert(Domain::NeededLibraryName(name));
    for (std::size_t index = 0; !windows && index < images.size(); ++index)
        for (const auto& dependency : images[index].Dependencies)
            if (const auto library = Domain::NeededLibraryName(dependency); onExecutable(dependency) && loadedHosts.contains(library))
                throw Domain::RelinkerException("Needed module " + dependency + " resolved on the executable (--executable-module) is also a host library: " + library);
    dynamic.NeededLibraries = hostLibraries;
    dynamic.DynamicSegmentData.clear();
    const auto addNeeded = [&](const std::string& name) {
        Io::AppendU64(dynamic.DynamicSegmentData, 1);
        Io::AppendU64(dynamic.DynamicSegmentData, dynamic.DynStrData.size());
        Io::AppendString(dynamic.DynStrData, name);
    };
    for (const auto index : order) if (!windows && !deferred(index)) addNeeded("$ORIGIN/" + appDirectory(images[index]) + "/" + images[index].OutputName);
    for (const auto& name : hostLibraries) addNeeded(name);
    if (!windows) for (std::size_t begin = 0; begin <= runPath.size();) {
        const auto end = std::min(runPath.find(':', begin), runPath.size());
        const auto component = std::string_view(runPath).substr(begin, end - begin);
        if (component != "$ORIGIN" && !component.starts_with("$ORIGIN/") && !component.starts_with('/')) throw Domain::RelinkerException("Guest run path must be absolute or begin with $ORIGIN");
        begin = end + 1;
    }
    const auto outputDirectory = Io::NormalizePath(outputPath.parent_path());
    std::vector<GuestArtifact> artifacts;
    for (const auto index : order) {
        auto& image = images[index];
        progress.Report({Domain::ProgressStage::Modules, Io::Utf8Path(image.SourcePath), artifacts.size(), order.size()});
        std::vector<Domain::ProgramHeader> codeHeaders;
        for (const auto& header : image.Headers) if (header.Type == 1 && (header.Flags & 1) != 0) codeHeaders.push_back(header);
        const bool sceImage = std::any_of(image.Headers.begin(), image.Headers.end(), [](const Domain::ProgramHeader& header) { return header.Type == 0x61000000; });
        const bool hasEhFrame = sceImage || std::any_of(image.Headers.begin(), image.Headers.end(), [](const Domain::ProgramHeader& header) { return header.Type == 0x6474e550; });
        const auto unwindFunctions = hasEhFrame ? UnusedNidFilter::ReadExceptionFunctions(image.Bytes, image.Headers, {}, {}) : std::vector<UnusedNidFilter::StrictCodeRegion>{};
        const auto dataTables = DataTableRanges(image.Bytes, image.Headers, unwindFunctions, image.Got, image.Dynamic.RelaPltData.size());
        auto loweredData = dataTables;
        for (const auto& range : SceTrailingDataRanges(image.Bytes, image.Headers, unwindFunctions, image.Got, image.Dynamic.RelaPltData.size())) loweredData.push_back(range);
        std::vector<Domain::CodeRange> unwindRanges;
        if (sceImage)
            for (const auto& function : unwindFunctions)
                if (function.End > function.Begin) unwindRanges.push_back({function.Begin, function.End});
        const auto loweringTarget = toIntel ? target : Codegen::Amd64OnlyTarget::FlushOnly;
        auto converted = Codegen::MakeAmd64OnlyConverter(loweringTarget, [&](auto completed, auto total) { progress.Report({Domain::ProgressStage::Lowering, Io::Utf8Path(image.SourcePath), completed, total}); }, windows || macos, rosettaReportHostFeatures)->Convert(std::move(image.Bytes), image.Headers, loweredData, unwindRanges, GamePatch::PatchedCode(image.PatchedRanges));
        image.Trampolines = std::move(converted.Trampolines);
        image.Bytes = std::move(converted.Bytes);
        for (const auto& report : converted.Reports)
            if (report.Lowering == Codegen::Amd64OnlyLowering::Kept) {
                auto name = Io::Utf8Path(Io::LexicallyRelative(image.SourcePath, root));
                std::replace(name.begin(), name.end(), '\\', '/');
                progress.Message(Codegen::DescribeKept(report, name));
            }
        if (!image.PatchedRanges.empty()) GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.Reports = converted.Reports, .Trampolines = image.Trampolines});
        if (!image.PatchedRanges.empty()) GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.RelaData = image.Dynamic.RelaData, .RelaPltData = image.Dynamic.RelaPltData});
        for (const auto& header : codeHeaders) {
            std::vector<std::uint8_t> code(image.Bytes.begin() + header.Offset, image.Bytes.begin() + header.Offset + header.FileSize);
            if (sceImage)
                if (const auto end = FindSceCodeEnd(code, header.MappedAddress, unwindFunctions, image.Got, image.Dynamic.RelaPltData.size()))
                    code.resize(*end - header.MappedAddress);
            const auto replacedStubs = FindReplacedPltStubs(code, header.MappedAddress, image.Got, image.Dynamic.RelaPltData.size());
            for (const auto& stub : replacedStubs) {
                std::string import;
                for (std::size_t position = 0; position < image.Dynamic.RelaPltData.size(); position += 24)
                    if (Io::ReadU64(image.Dynamic.RelaPltData, position) == stub.GotEntry) import = image.Symbols[Io::ReadU64(image.Dynamic.RelaPltData, position + 8) >> 32].Name;
                auto target = Io::Utf8Path(Io::LexicallyRelative(image.SourcePath, root));
                std::replace(target.begin(), target.end(), '\\', '/');
                progress.Message(DescribeReplacedPltStub(stub, target, import));
            }
            auto scanCode = code;
            for (const auto& table : dataTables)
                if (table.Begin >= header.MappedAddress && table.End <= header.MappedAddress + scanCode.size())
                    std::fill(scanCode.begin() + static_cast<std::ptrdiff_t>(table.Begin - header.MappedAddress), scanCode.begin() + static_cast<std::ptrdiff_t>(table.End - header.MappedAddress), std::uint8_t{0x90});
            const auto scanUnwindRanges = sceImage ? SceUnwindRanges(code, header.MappedAddress, unwindFunctions) : std::vector<CodeRange>{};
            std::vector<RoutedSyscallStub> routedStubs;
            std::vector<std::size_t> syscallTraps;
            try {
                syscallTraps = syscallScanner.ScanCodeSectionForSyscalls(scanCode, header.MappedAddress, scanCode.size(), Io::Utf8Path(image.SourcePath), scanUnwindRanges, &routedStubs);
            } catch (const Domain::RelinkerException& error) {
                if (!error.HasFailureOffset) throw;
                const auto cause = DescribeReplacedPltStubReaching(replacedStubs, code, header.MappedAddress, error.FailureOffset);
                if (cause.empty()) throw;
                Domain::RelinkerException explained(error.what() + cause, error.FailureOffset);
                explained.InputPath = error.InputPath;
                throw explained;
            }
            for (const auto offset : syscallTraps) {
                if (offset > code.size() || code.size() - offset < 2u)
                    throw Domain::RelinkerException("Syscall trap patch exceeds guest executable segment", header.MappedAddress + offset);
                if (!image.PatchedRanges.empty()) {
                    const GamePatch::WriterRange trap{header.Offset + offset, 2, "syscall trap"};
                    GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.Traps = std::span<const GamePatch::WriterRange>(&trap, 1)});
                }
                image.Bytes[header.Offset + offset] = 0x0F;
                image.Bytes[header.Offset + offset + 1] = 0x0B;
            }

            for (const auto& routed : routedStubs) {
                if (const auto* route = FindSdkSyscallRoute(routed.SyscallNumber)) {
                    const Domain::VirtualAddress stubVAddr = header.MappedAddress + routed.StubOffset;
                    auto routeTarget = FindGuestRouteImportAddress(image, *route, stubVAddr + 6);
                    auto bundled = findGuest(SdkSyscallRouteLibraryName(image.Dependencies));
                    if (bundled == guestNames.end())
                        bundled = std::find_if(guestNames.begin(), guestNames.end(), [&](const auto& entry) { return ModuleStem(entry.first, windows) == ModuleStem(std::string(SdkSyscallRouteLibrary), false); });
                    const bool bundledLibrary = bundled != guestNames.end();
                    if (!routeTarget && !bundledLibrary) {
                        if (const auto slot = FindSdkSyscallRouteSlot(image.Headers, stubVAddr + 6)) {
                            auto& load = image.Headers[slot->Header];
                            load.MemorySize = slot->Address + 8 - load.MappedAddress;
                            const auto libraryName = SdkSyscallRouteNeededLibrary(image.Dependencies);
                            const auto host = hostLibrary(libraryName);
                            if (std::find(moduleHostLibraries[index].begin(), moduleHostLibraries[index].end(), host) == moduleHostLibraries[index].end()) moduleHostLibraries[index].push_back(host);
                            if (windows && uniqueHosts.insert(host).second) {
                                hostLibraries.push_back(host);
                                dynamic.NeededLibraries.push_back(host);
                                addNeeded(host);
                            }
                            if (image.Dynamic.DynStrData.size() > std::numeric_limits<std::uint32_t>::max()) throw Domain::RelinkerException("Guest string table too large");
                            const auto symbol = image.Symbols.size();
                            image.Symbols.push_back({std::string(route->Nid), 0x12, 0, 0, 0, 0, libraryName, std::string(route->Nid)});
                            const auto entry = image.Dynamic.DynSymData.size();
                            image.Dynamic.DynSymData.resize(entry + 24, 0);
                            Io::WriteU32(image.Dynamic.DynSymData, entry, static_cast<std::uint32_t>(image.Dynamic.DynStrData.size()));
                            image.Dynamic.DynSymData[entry + 4] = 0x12;
                            Io::AppendString(image.Dynamic.DynStrData, std::string(route->Nid));
                            Io::AppendU64(image.Dynamic.RelaData, slot->Address);
                            Io::AppendU64(image.Dynamic.RelaData, (static_cast<std::uint64_t>(symbol) << 32) | 6);
                            Io::AppendU64(image.Dynamic.RelaData, 0);
                            systemImports[index].insert(symbol);
                            routeTarget = slot->Address;
                        }
                    }
                    if (routeTarget.has_value()) {
                        if (routed.StubOffset + routed.StubLength > code.size())
                            throw Domain::RelinkerException("Syscall route patch exceeds guest executable segment", stubVAddr);
                        const Domain::VirtualAddress ripAfterDisp = stubVAddr + 6;
                        const std::int64_t disp = static_cast<std::int64_t>(*routeTarget) - static_cast<std::int64_t>(ripAfterDisp);
                        if (disp < std::numeric_limits<std::int32_t>::min() || disp > std::numeric_limits<std::int32_t>::max())
                            throw Domain::RelinkerException("Syscall stub relocation distance exceeds 32-bit displacement", stubVAddr);
                        const auto disp32 = static_cast<std::uint32_t>(static_cast<std::int32_t>(disp));
                        const std::array<std::uint8_t, 13> patchBytes = {
                            0xFF, 0x25,
                            static_cast<std::uint8_t>(disp32 & 0xFF),
                            static_cast<std::uint8_t>((disp32 >> 8) & 0xFF),
                            static_cast<std::uint8_t>((disp32 >> 16) & 0xFF),
                            static_cast<std::uint8_t>((disp32 >> 24) & 0xFF),
                            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
                        };
                        if (!image.PatchedRanges.empty()) {
                            const GamePatch::WriterRange route{header.Offset + routed.StubOffset, 13, "syscall route"};
                            GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.Traps = std::span<const GamePatch::WriterRange>(&route, 1)});
                        }
                        std::copy(patchBytes.begin(), patchBytes.end(), image.Bytes.begin() + static_cast<std::ptrdiff_t>(header.Offset + routed.StubOffset));
                        std::ostringstream message;
                        message << "Routing SDK syscall stub " << route->Number << " at code offset 0x" << std::hex << stubVAddr << '\n';
                        progress.Message(message.str());
                    } else if (syscallScanner.TrapsSdkStubs()) {
                        const std::size_t opcodeOffset = routed.StubOffset + 10u;
                        if (opcodeOffset > code.size() || code.size() - opcodeOffset < 2u)
                            throw Domain::RelinkerException("Syscall trap patch exceeds guest executable segment", header.MappedAddress + opcodeOffset);
                        if (!image.PatchedRanges.empty()) {
                            const GamePatch::WriterRange trap{header.Offset + opcodeOffset, 2, "syscall trap"};
                            GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.Traps = std::span<const GamePatch::WriterRange>(&trap, 1)});
                        }
                        image.Bytes[header.Offset + opcodeOffset] = 0x0F;
                        image.Bytes[header.Offset + opcodeOffset + 1] = 0x0B;
                        std::ostringstream message;
                        message << "Trapping SDK syscall instruction at code offset 0x" << std::hex << header.MappedAddress + opcodeOffset << '\n';
                        progress.Message(message.str());
                    } else {
                        const auto where = " in " + Io::Utf8Path(image.SourcePath);
                        throw Domain::RelinkerException(bundledLibrary ? SdkSyscallRouteFailure(*route, where, bundled->first + " is a bundled module, so no import of it is added") : SdkSyscallRouteFailure(*route, where), stubVAddr);
                    }
                }
            }
        }
        auto referencedTail = ScanReferencedTail(syscallScanner, progress, image.Bytes, image.Headers, Io::Utf8Path(image.SourcePath), [&](const SdkSyscallRoute& route, const Domain::VirtualAddress rip) { return FindGuestRouteImportAddress(image, route, rip); });
        for (const auto& patch : referencedTail.Patches) {
            if (!image.PatchedRanges.empty()) {
                const GamePatch::WriterRange write{patch.Offset, patch.Bytes.size(), patch.Bytes.size() == 2 ? "syscall trap" : "syscall route"};
                GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.Traps = std::span<const GamePatch::WriterRange>(&write, 1)});
            }
            std::copy(patch.Bytes.begin(), patch.Bytes.end(), image.Bytes.begin() + static_cast<std::ptrdiff_t>(patch.Offset));
        }
        image.Dynamic.TailEntries = std::move(referencedTail.Continuations);
        RedZoneImageSummary guestRedZone;
        std::optional<std::vector<RedZoneRvaRange>> guestRedZoneRanges;
        if (redZoneCoverage != nullptr && windows) {
            ++redZoneCoverage->GuestModules;
            const auto intelSites = image.Trampolines.size();
            const auto displacements = FrameImageRedZone(image.Bytes, image.Headers, dataTables, image.Trampolines, *redZoneCoverage, [&](std::string_view text) { progress.Message(text); }, Io::Utf8Path(Io::LexicallyRelative(image.SourcePath, root)), false, image.Dynamic.RelaData, &guestRedZone);
            if (guestRedZone.Framed) guestRedZoneRanges = RedZoneRvaRanges(image.Bytes, image.Headers, guestRedZone.Unframed);
            if (!image.PatchedRanges.empty()) GamePatch::CheckOverlaps(Io::Utf8Path(image.SourcePath), image.PatchedRanges, {.RedZoneSites = std::span<const Codegen::TrampolineSite>(image.Trampolines).subspan(intelSites), .RedZoneDisplacements = displacements});
        }
        const auto relativeDirectory = appDirectory(image);
        const auto destination = outputDirectory / Io::NativePath(relativeDirectory).make_preferred();
        const auto target = destination / image.OutputName;
        if (target.lexically_normal() == outputPath.lexically_normal()) throw Domain::RelinkerException("Guest output collides with the executable output");
        Domain::GuestRuntime runtime;
        runtime.Path = relativeDirectory + "/" + image.OutputName;
        runtime.Names = {Io::Utf8Path(image.SourcePath.filename()), image.Soname};
        if (windows) {
            runtime.UsePlatformTlsResolver = std::none_of(image.Symbols.begin(), image.Symbols.end(), [](const auto& symbol) {
                return symbol.Name == "vNe1w4diLCs" && symbol.Section != 0 && symbol.Section != AbsoluteSection &&
                    (symbol.Info >> 4) != 0 && symbol.Visibility != 1 && symbol.Visibility != 2;
            });
            for (const auto dependency : importScopes[index])
                runtime.ImportScope.push_back(appDirectory(images[dependency]) + "/" + images[dependency].OutputName);
        }
        runtime.DeferInitialization = deferred(index);
        if (runtime.DeferInitialization) runtime.DeferredSweep = deferredSweep;
        if (runtime.DeferInitialization) for (const auto dependency : dependencies[index]) if (deferred(dependency)) runtime.DeferredDependencies.push_back(images[dependency].OutputName);
        std::vector<std::uint8_t> output;
        const auto message = [&](std::string_view text) { progress.Message(text); };
        const auto withTail = [&](const auto& write) { return WriteWithReferencedTail(image.Dynamic, Io::Utf8Path(image.SourcePath), message, write); };
        if (windows) {
            output = withTail([&](const auto& report) {
                auto attempt = runtime;
                auto written = Elfpatcher::GuestModuleWriter().WriteWindows(image, attempt, report);
                runtime = std::move(attempt);
                return written;
            });
            if (redZoneCoverage != nullptr && (!guestRedZone.Framed || !guestRedZoneRanges || !MarkRedZoneFramed(output, *guestRedZoneRanges)))
                ++redZoneCoverage->UnmarkedGuestModules;
        }
        else {
            std::string guestRunPath = runPath;
            const auto relativeRoot = Io::LexicallyRelative(outputDirectory, Io::NormalizePath(destination)).generic_string();
            for (std::size_t position = 0; (position = guestRunPath.find("$ORIGIN", position)) != std::string::npos;) {
                position += 7;
                if (position != guestRunPath.size() && guestRunPath[position] != '/' && guestRunPath[position] != ':') continue;
                guestRunPath.insert(position, "/" + relativeRoot);
                position += relativeRoot.size() + 1;
            }
            const bool deferLinuxStart = deferredLinuxStart(index);
            std::vector<std::string> needed;
            std::vector<std::string> deferredNeeded;
            for (const auto dependency : dependencies[index]) {
                const auto dependencyPath = images[dependency].SourcePath.parent_path() / images[dependency].OutputName;
                const auto relative = Io::LexicallyRelative(dependencyPath, image.SourcePath.parent_path()).generic_string();
                needed.push_back("$ORIGIN/" + relative);
                if (deferLinuxStart && deferredLinuxStart(dependency)) deferredNeeded.push_back(relative);
            }
            needed.insert(needed.end(), moduleHostLibraries[index].begin(), moduleHostLibraries[index].end());
            output = macos ? withTail([&](const auto& report) { return Elfpatcher::GuestModuleWriter().WriteMacOs(image, needed, guestRunPath, report); }) : Elfpatcher::GuestModuleWriter().WriteLinux(image, needed, guestRunPath, deferLinuxStart, deferredNeeded);
        }
        std::vector<std::uint8_t>().swap(image.Bytes);
        if (windows) {
            for (const auto& [name, provider] : guestNames) {
                if (provider == index && std::find(runtime.Names.begin(), runtime.Names.end(), name) == runtime.Names.end()) runtime.Names.push_back(name);
            }
        }
        std::vector<Domain::CallRegistryEntry> imports;
        for (const auto* table : {&image.Dynamic.RelaData, &image.Dynamic.RelaPltData}) {
            for (std::size_t position = 0; position < table->size(); position += 24) {
                const auto info = Io::ReadU64(*table, position + 8);
                if ((info & 0xffffffffu) == 0) continue;
                const auto symbolIndex = static_cast<std::size_t>(info >> 32);
                if (!systemImports[index].contains(symbolIndex)) continue;
                const auto& symbol = image.Symbols[symbolIndex];
                imports.push_back({symbol.Name, symbol.Library, {}, 0, {}, Io::ReadU64(*table, position), {}, false, (symbol.Info >> 4) == 2});
            }
        }
        dynamic.GuestModules.push_back(std::move(runtime));
        std::vector<std::string> neededLibraries;
        for (const auto& name : image.Dependencies)
            if (findGuest(name) == guestNames.end() && !onExecutable(name) && !unavailableUnused(index, name)) neededLibraries.push_back(hostLibrary(name));
        artifacts.push_back({target, std::move(output), std::move(imports), image.SourcePath, std::move(neededLibraries)});
        progress.Report({Domain::ProgressStage::Modules, Io::Utf8Path(image.SourcePath), artifacts.size(), order.size()});
    }
    return artifacts;
}


std::vector<BackupCopy> RemoveBackupCopies(std::vector<GuestModuleInput>& modules, const bool) {
    std::map<std::size_t, GuestModuleIdentity> identities;
    const auto identity = [&](std::size_t index) -> const GuestModuleIdentity& {
        const auto [found, inserted] = identities.try_emplace(index);
        if (inserted)
            found->second = GuestImageReader().ReadIdentity(modules[index].Path, modules[index].Bytes);
        return found->second;
    };
    const auto match = [&](std::size_t copy, std::size_t original) -> const char* {
        const auto& left = identity(copy);
        const auto& right = identity(original);
        if (!left.Soname.empty() || !right.Soname.empty()) return left.Soname == right.Soname ? "same SONAME" : nullptr;
        return !left.ModuleNames.empty() && left.ModuleNames == right.ModuleNames ? "same module names" : nullptr;
    };
    std::vector<BackupCopy> skipped;
    std::vector<bool> copies(modules.size());
    for (std::size_t copy = 0; copy < modules.size(); ++copy) {
        const auto& path = modules[copy].Path;
        const auto name = Io::Utf8Path(path.filename());
        for (std::size_t original = 0; original < modules.size(); ++original) {
            const auto& kept = modules[original].Path;
            const auto prefix = Io::Utf8Path(kept.filename());
            if (kept.parent_path() != path.parent_path() || prefix.size() >= name.size() || !name.starts_with(prefix)) continue;
            const auto* matched = match(copy, original);
            if (matched == nullptr) continue;
            copies[copy] = true;
            skipped.push_back({path, kept, matched});
            break;
        }
    }
    std::vector<GuestModuleInput> remaining;
    for (std::size_t index = 0; index < modules.size(); ++index)
        if (!copies[index]) remaining.push_back(std::move(modules[index]));
    modules = std::move(remaining);
    return skipped;
}
}
