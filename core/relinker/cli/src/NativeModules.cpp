#include <NativeModules.hpp>
#include <relinker/parsing/Self/SelfReader.hpp>
#include <io/BufferUtils.hpp>
#include <io/FileReader.hpp>
#include <io/NativePath.hpp>
#include <io/FileIdentity.hpp>
#include <domain/ImportModule.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace Cli {

namespace {

bool UsesLinuxInterpreter(const std::filesystem::path& path) try {
    static constexpr char interpreter[] = "/lib64/ld-linux-x86-64.so.2";
    const Relinker::ElfReader reader(Io::FileReader().Read(Io::Utf8Path(path)));
    for (const auto& header : reader.ReadProgramHeaders()) {
        if (header.Type == Elfpatcher::PT_INTERP && header.FileSize == sizeof(interpreter))
            return std::ranges::equal(reader.ReadSegment(header), interpreter);
    }
    return false;
} catch (const Domain::RelinkerException&) {
    return false;
}

struct CandidateHeader {
    bool Elf = false;
    bool Self = false;
    std::uint16_t Type = 0;
};

std::optional<CandidateHeader> TryReadCandidateHeader(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return std::nullopt;
    std::uint8_t header[18]{};
    stream.read(reinterpret_cast<char*>(header), sizeof header);
    if (stream.bad()) return std::nullopt;
    CandidateHeader result;
    if (stream.gcount() < 4) return result;
    const auto byte = [&](const std::size_t index) { return static_cast<unsigned char>(header[index]); };
    result.Self = Relinker::SelfReader::IsSelf(header);
    result.Elf = byte(0) == 0x7f && header[1] == 'E' && header[2] == 'L' && header[3] == 'F';
    if (result.Elf && stream.gcount() == sizeof header) {
        result.Type = static_cast<std::uint16_t>(byte(16) | (byte(17) << 8));
        if ((result.Type == Elfpatcher::ET_EXEC || result.Type == Elfpatcher::ET_DYN) && UsesLinuxInterpreter(path)) result.Elf = false;
    }
    return result;
}

std::string FoldedName(std::string name, const bool foldCase) {
    if (foldCase) for (auto& character : name) if (character >= 'A' && character <= 'Z') character = static_cast<char>(character + ('a' - 'A'));
    return name;
}

std::string_view ModuleStem(const std::string_view name) {
    return name.substr(0, name.size() - Domain::ModuleSuffix(name).size());
}

std::optional<std::uint16_t> NonModuleType(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 18 || !Domain::ModuleSuffix(FoldedName(Io::Utf8Path(path.filename()), true)).empty()) return std::nullopt;
    const auto type = Io::ReadU16(bytes, 16);
    if (type == Elfpatcher::ET_DYN || type == 0xfe18) return std::nullopt;
    return type;
}

}

bool SameDirectory(const std::filesystem::path& first, const std::filesystem::path& second) {
    if (std::filesystem::exists(first) && std::filesystem::exists(second)) return std::filesystem::equivalent(first, second);
    return Io::WeaklyCanonicalPath(first) == Io::WeaklyCanonicalPath(second);
}

NativeModules ReadModules(const std::filesystem::path& inputPath, const std::filesystem::path& sceModulePath, const std::set<std::string>& excludedModules, const std::vector<std::string>& moduleDirectories) {
    using namespace Relinker;
    const auto root = Io::NormalizePath(Io::AbsolutePath(sceModulePath));
    if (!std::filesystem::exists(root)) throw Domain::RelinkerException("Guest module parent directory does not exist: " + Io::Utf8Path(root));
    if (!std::filesystem::is_directory(root)) throw Domain::RelinkerException("Guest module parent path is not a directory: " + Io::Utf8Path(root));
    const auto missingModuleMessage = std::string(GuestModulePattern) + " was not found in: " + Io::Utf8Path(root) + ". Use --skip-sce-module to disable guest module processing.";
    const auto singular = root / "sce_module";
    const auto plural = root / "sce_modules";
    const auto prx = root / "prx";
    const bool hasSingular = std::filesystem::exists(singular);
    const bool hasPlural = std::filesystem::exists(plural);
    const bool hasPrx = std::filesystem::exists(prx);
    if (hasSingular && hasPlural) throw Domain::RelinkerException("Both sce_module and sce_modules exist in the guest module parent directory");
    if (!hasSingular && !hasPlural && !hasPrx && moduleDirectories.empty()) throw Domain::RelinkerException(missingModuleMessage);
    std::vector<std::filesystem::path> directories;
    if (hasSingular || hasPlural) directories.push_back(hasSingular ? singular : plural);
    if (hasPrx) directories.push_back(prx);
    const auto automaticDirectories = directories.size();
    std::vector<std::filesystem::path> runtimeDirectories;
    const auto canonicalRoot = moduleDirectories.empty() ? std::filesystem::path{} : Io::CanonicalPath(root);
    for (const auto& name : moduleDirectories) {
        const auto relative = Io::NativePath(name).lexically_normal();
        if (relative.empty() || relative.has_root_path() || *relative.begin() == "..")
            throw Domain::RelinkerException("--module-dir must be a directory inside the guest module parent directory: " + name);
        auto directory = Io::NormalizePath(root / relative);
        if (!directory.has_filename()) directory = directory.parent_path();
        if (!std::filesystem::is_directory(directory)) throw Domain::RelinkerException("Guest module path is not a directory: " + Io::Utf8Path(directory));
        const auto actualRelative = Io::LexicallyRelative(Io::CanonicalPath(directory), canonicalRoot);
        if (actualRelative.empty() || *actualRelative.begin() == "..")
            throw Domain::RelinkerException("--module-dir must be a directory inside the guest module parent directory: " + name);
        const auto duplicate = std::find_if(directories.begin(), directories.end(), [&](const auto& existing) { return SameDirectory(existing, directory); });
        if (duplicate != directories.end()) {
            const bool automatic = static_cast<std::size_t>(duplicate - directories.begin()) < automaticDirectories;
            throw Domain::RelinkerException("Duplicate guest module directory: " + Io::Utf8Path(directory) +
                (automatic ? " (sce_module, sce_modules and prx are relinked without --module-dir)" : ""));
        }
        directories.push_back(directory);
        runtimeDirectories.push_back(directory);
    }
    std::vector<std::pair<std::filesystem::path, bool>> paths;
    std::map<std::filesystem::path, std::filesystem::path> replacements;
    std::vector<std::filesystem::path> consumed;
    std::set<std::string> unmatchedExclusions = excludedModules;
    for (const auto& directory : directories) {
        if (!std::filesystem::is_directory(directory)) throw Domain::RelinkerException("Guest module path is not a directory: " + Io::Utf8Path(directory));
        std::vector<std::filesystem::path> candidates;
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            const auto filename = Io::Utf8Path(entry.path().filename());
            if (filename.ends_with(GuestModuleSuffix) || !entry.is_regular_file()) continue;
            if (excludedModules.contains(filename)) {
                unmatchedExclusions.erase(filename);
                continue;
            }
            if (Io::SameFile(entry.path(), inputPath)) continue;
            const auto header = TryReadCandidateHeader(entry.path());
            if (!header) {
                std::cout << "Skipping unreadable file: " << entry.path().lexically_relative(root).generic_string() << '\n';
                continue;
            }
            if (header->Elf) {
                candidates.push_back(entry.path());
                continue;
            }
            if (!header->Self) continue;
            const auto backup = entry.path().parent_path() / (filename + ".esbak");
            std::optional<CandidateHeader> backupHeader;
            std::error_code backupError;
            if (std::filesystem::is_regular_file(backup, backupError)) {
                auto backupName = backup.filename();
                for (const auto& sibling : std::filesystem::directory_iterator(directory)) {
                    std::error_code siblingError;
                    if (sibling.is_regular_file(siblingError) && !siblingError && Io::SameFile(sibling.path(), backup)) {
                        backupName = sibling.path().filename();
                        break;
                    }
                }
                if (!excludedModules.contains(Io::Utf8Path(backupName))) backupHeader = TryReadCandidateHeader(backup);
            }
            if (backupHeader && backupHeader->Elf && !Io::SameFile(backup, inputPath)) {
                paths.emplace_back(entry.path(), false);
                replacements.emplace(entry.path(), backup);
                consumed.push_back(backup);
                std::cout << "Using " << backup.lexically_relative(root).generic_string() << " for SELF container "
                          << entry.path().lexically_relative(root).generic_string() << "\n";
            } else {
                paths.emplace_back(entry.path(), true);
            }
        }
        for (const auto& candidate : candidates)
            if (std::none_of(consumed.begin(), consumed.end(), [&](const auto& backup) { return Io::SameFile(backup, candidate); })) paths.emplace_back(candidate, false);
    }
    if (!unmatchedExclusions.empty()) throw Domain::RelinkerException("Excluded guest module file not found: " + *unmatchedExclusions.begin());
    std::sort(paths.begin(), paths.end());
    NativeModules result;
    result.Root = root;
    result.Directories = std::move(directories);
    result.RuntimeDirectories = std::move(runtimeDirectories);
    const auto addModule = [&](const std::filesystem::path& path, std::vector<std::uint8_t> bytes) {
        if (const auto type = NonModuleType(path, bytes)) {
            std::cout << "Skipping file that is not a module: " << path.lexically_relative(root).generic_string()
                      << " (ELF type 0x" << std::hex << *type << std::dec << ")\n";
            return;
        }
        result.Modules.push_back({path, std::move(bytes)});
    };
    for (const auto& [path, self] : paths) {
        if (!self) {
            const auto replacement = replacements.find(path);
            const auto source = replacement == replacements.end() ? path : replacement->second;
            addModule(path, Io::FileReader().Read(Io::Utf8Path(source)));
            continue;
        }
        constexpr std::size_t limit = 512u << 20;
        bool loaded = false;
        try {
            const auto bytes = Io::FileReader().ReadLimited(Io::Utf8Path(path), limit);
            loaded = true;
            addModule(path, SelfReader::Unwrap(bytes));
        } catch (const Domain::RelinkerException& error) {
            if (!loaded) result.UnavailableModules.push_back(Io::Utf8Path(path.filename()));
            std::cout << "Skipping SELF container: " << path.lexically_relative(root).generic_string()
                      << " (" << error.what() << ")\n";
        } catch (const std::bad_alloc&) {
            result.UnavailableModules.push_back(Io::Utf8Path(path.filename()));
            std::cout << "Skipping SELF container: " << path.lexically_relative(root).generic_string()
                      << " (insufficient memory)\n";
        }
    }
    for (const auto& [copy, kept, match] : RemoveBackupCopies(result.Modules))
        std::cout << "Skipping backup copy: " << copy.lexically_relative(root).generic_string() << " (" << match << " as "
                  << kept.lexically_relative(root).generic_string() << ")\n";
    return result;
}

void ReportUnconvertedNeeded(const NativeModules& modules, const std::vector<std::string>& neededLibraries, const bool foldCase, std::ostream& out) {
    std::map<std::string, std::vector<std::string>> stems;
    for (const auto& name : neededLibraries) {
        const auto folded = FoldedName(name, foldCase);
        if (!Domain::ModuleSuffix(folded).empty()) stems[std::string(ModuleStem(folded))].push_back(name);
    }
    if (stems.empty()) return;
    struct Found {
        std::filesystem::path Relative;
        std::string Name;
    };
    std::vector<Found> found;
    std::error_code error;
    for (auto entry = std::filesystem::recursive_directory_iterator(modules.Root, std::filesystem::directory_options::skip_permission_denied, error); !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error)) {
        const auto filename = FoldedName(Io::Utf8Path(entry->path().filename()), foldCase);
        if (Domain::ModuleSuffix(filename).empty()) continue;
        const auto stem = stems.find(std::string(ModuleStem(filename)));
        if (stem == stems.end()) continue;
        if (!entry->is_regular_file(error) || error) {
            error.clear();
            continue;
        }
        const auto header = TryReadCandidateHeader(entry->path());
        if (!header || (!header->Self && !(header->Elf && header->Type == 0xfe18))) continue;
        const auto parent = entry->path().parent_path();
        if (std::any_of(modules.Directories.begin(), modules.Directories.end(), [&](const auto& scanned) {
            std::error_code identityError;
            return std::filesystem::equivalent(scanned, parent, identityError);
        })) continue;
        for (const auto& name : stem->second) found.push_back({entry->path().lexically_relative(modules.Root), name});
    }
    if (error) out << "Warning: the scan of " << Io::Utf8Path(modules.Root) << " stopped early: " << error.message() << '\n';
    std::sort(found.begin(), found.end(), [](const auto& left, const auto& right) { return std::tie(left.Relative, left.Name) < std::tie(right.Relative, right.Name); });
    for (const auto& [relative, name] : found) {
        const auto directory = relative.parent_path().generic_string();
        out << "Needed module not converted: " << name << " at " << relative.generic_string() << "; add --module-dir " << (directory.empty() ? "." : directory) << '\n';
    }
}

}
