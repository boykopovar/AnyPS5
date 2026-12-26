#ifndef DOMAIN_IMPORTMODULE_HPP
#define DOMAIN_IMPORTMODULE_HPP

#include <domain/Types.hpp>
#include <algorithm>
#include <array>
#include <set>
#include <span>
#include <string_view>

namespace Domain {

inline constexpr std::array<std::string_view, 4> ModuleSuffixes = {".prx", ".sprx", ".suprx", ".debug_prx"};

inline std::string_view ModuleSuffix(const std::string_view name) {
    const auto suffix = std::find_if(ModuleSuffixes.begin(), ModuleSuffixes.end(), [&](const auto candidate) { return name.ends_with(candidate); });
    return suffix == ModuleSuffixes.end() ? std::string_view{} : *suffix;
}

inline bool ConsoleModuleSuffix(const std::string_view name) {
    const auto suffix = ModuleSuffix(name);
    return !suffix.empty() && suffix != ".prx";
}

inline std::string NeededLibraryName(std::string name) {
    const auto suffix = ModuleSuffix(name);
    if (!suffix.empty() && suffix != ".prx") name.replace(name.size() - suffix.size(), suffix.size(), ".prx");
    if (name == "libSceGnmDriver_padebug.prx") name = "libSceGnmDriver.prx";
    if (name == "libSceSsl2.prx") name = "libSceSsl.prx";
    if (name == "libSceUsbd.so") name = "libSceUsbd.prx";
    return name;
}

inline bool GuestLibcFallback(const GuestRuntime& guest, const std::string& symbol) {
    return std::find(guest.Names.begin(), guest.Names.end(), "libc.prx") != guest.Names.end() && !guest.ZeroReturnExports.contains(symbol);
}

inline std::string ImportModuleName(std::string name) {
    if (name == "libSceUsbd.so") name = NeededLibraryName(std::move(name));
    name.resize(name.size() - ModuleSuffix(name).size());
    if (name.ends_with("-module")) name.resize(name.size() - 7);
    std::replace(name.begin(), name.end(), '.', '_');
    return name;
}

inline std::string DeclaredImportModule(const std::string& symbol, const std::map<std::uint64_t, std::string>& modules, const std::set<std::uint64_t>& ownModules = {}) {
    if (modules.empty()) return {};
    const auto first = symbol.find('#');
    if (first == std::string::npos) return {};
    const auto second = symbol.find('#', first + 1);
    if (second == std::string::npos || second + 1 == symbol.size())
        throw RelinkerException("Invalid qualified import: " + symbol);
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-";
    std::uint64_t id = 0;
    for (const char character : std::string_view(symbol).substr(second + 1)) {
        const auto digit = alphabet.find(character);
        if (digit == std::string_view::npos || id > (65535u - digit) / 64u)
            throw RelinkerException("Invalid import module ID: " + symbol);
        id = id * 64u + digit;
    }
    const auto module = modules.find(id);
    if (module == modules.end()) {
        if (ownModules.contains(id)) return {};
        throw RelinkerException("Unknown import module ID: " + symbol);
    }
    auto name = module->second;
    if (name.empty() || name.find_first_of("/\\:$\r\n") != std::string::npos)
        throw RelinkerException("Invalid import module name: " + name);
    return name;
}

inline std::string ImportModule(const std::string& symbol, const std::map<std::uint64_t, std::string>& modules,
    std::span<const std::string> dependencies = {}, const std::set<std::uint64_t>& ownModules = {}) {
    auto name = DeclaredImportModule(symbol, modules, ownModules);
    if (name.empty()) return {};
    if (name == "libSceUsbd.so") name = NeededLibraryName(std::move(name));
    if (ModuleSuffix(name).empty()) name += ".prx";
    if (std::find(dependencies.begin(), dependencies.end(), name) != dependencies.end()) return name;
    const auto normalized = ImportModuleName(name);
    auto lookup = normalized;
    if (lookup == "libmonosgen") lookup = "libmonosgen-2_0";
    if (lookup == "libSceGnmDriver") lookup = "libSceGnmDriver_padebug";
    if (lookup == "libSceSsl") lookup = "libSceSsl2";
    const auto findMatch = [&](const std::string& candidate) {
        std::string matched;
        for (const auto& dependency : dependencies) {
            if (ImportModuleName(dependency) != candidate) continue;
            if (!matched.empty() && matched != dependency) throw RelinkerException("Ambiguous import module dependency: " + name);
            matched = dependency;
        }
        return matched;
    };
    if (const auto matched = findMatch(normalized); !matched.empty()) return matched;
    return lookup == normalized ? std::string{} : findMatch(lookup);
}

}

#endif
