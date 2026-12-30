#include "prx/libSceAgcDriver/Execution/include/HostReport.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstddef>
#include <exception>
#include <fstream>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <cwchar>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#elif !defined(__linux__)
extern char** environ;
#endif
#endif

namespace AgcDriver {

namespace {

char asciiUpper(const char value) {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value;
}

#ifdef _WIN32

constexpr UINT Latin1Codepage = 28591;

struct EnvironmentBlock {
    EnvironmentBlock() = default;
    EnvironmentBlock(const EnvironmentBlock&) = delete;
    EnvironmentBlock& operator=(const EnvironmentBlock&) = delete;
    ~EnvironmentBlock() {
        if (block != nullptr) ::FreeEnvironmentStringsW(block);
    }
    wchar_t* block = ::GetEnvironmentStringsW();
};

struct Decoded {
    std::wstring text;
    UINT codepage;
};

std::wstring decodeWide(const std::string& text, const UINT codepage) {
    if (text.empty()) return {};
    const auto flags = codepage == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
    const auto count = ::MultiByteToWideChar(codepage, flags, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring out(static_cast<std::size_t>(count), L'\0');
    ::MultiByteToWideChar(codepage, flags, text.data(), static_cast<int>(text.size()), out.data(), count);
    return out;
}

std::string encodeNarrow(const std::wstring& text, const UINT codepage) {
    if (text.empty()) return {};
    const int count = ::WideCharToMultiByte(codepage, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) return {};
    std::string out(static_cast<std::size_t>(count), '\0');
    ::WideCharToMultiByte(codepage, 0, text.data(), static_cast<int>(text.size()), out.data(), count, nullptr, nullptr);
    return out;
}

Decoded decodeText(const std::string& text) {
    if (text.empty()) return {{}, CP_UTF8};
    const UINT codepages[] = {CP_UTF8, CP_ACP};
    for (const auto codepage : codepages) {
        auto wide = decodeWide(text, codepage);
        if (!wide.empty() && encodeNarrow(wide, codepage) == text) return {std::move(wide), codepage};
    }
    return {decodeWide(text, Latin1Codepage), Latin1Codepage};
}

bool nameCharacter(wchar_t value) {
    if (value == L'_') return true;
    if (value < 0x80) return std::isalnum(static_cast<unsigned char>(value)) != 0;
    WORD type = 0;
    if (!::GetStringTypeW(CT_CTYPE1, &value, 1, &type)) return false;
    return (type & (C1_ALPHA | C1_DIGIT)) != 0;
}

std::size_t findWideName(const std::wstring& text, const std::wstring& name, std::size_t cursor) {
    for (std::size_t at = cursor; at + name.size() <= text.size(); ++at)
        if (::CompareStringOrdinal(text.c_str() + at, static_cast<int>(name.size()), name.c_str(), static_cast<int>(name.size()), TRUE) == CSTR_EQUAL) return at;
    return std::wstring::npos;
}

std::wstring replaceNames(std::wstring text, const std::vector<std::string>& names, const UINT codepage) {
    for (const auto& name : names) {
        if (name.empty()) continue;
        const auto decoded = decodeWide(name, codepage);
        if (decoded.empty()) continue;
        std::wstring result;
        std::size_t cursor = 0;
        for (;;) {
            const auto found = findWideName(text, decoded, cursor);
            if (found == std::wstring::npos) break;
            const auto end = found + decoded.size();
            const bool before = found == 0 || !nameCharacter(text[found - 1]);
            const bool after = end == text.size() || !nameCharacter(text[end]);
            result.append(text, cursor, found - cursor);
            if (before && after) result += L"<redacted>";
            else result.append(text, found, decoded.size());
            cursor = end;
        }
        result.append(text, cursor, std::wstring::npos);
        text = std::move(result);
    }
    return text;
}

std::string replaceNames(std::string text, const std::vector<std::string>& names) {
    const auto decoded = decodeText(text);
    const auto encoded = encodeNarrow(replaceNames(decoded.text, names, decoded.codepage), decoded.codepage);
    if (encoded.empty() && !text.empty()) return text;
    return encoded;
}

#else

bool nameCharacter(unsigned char value) {
    return std::isalnum(value) != 0 || value == '_';
}

std::size_t findName(const std::string& text, const std::string& name, const std::size_t cursor) {
    return text.find(name, cursor);
}

std::string replaceNames(std::string text, const std::vector<std::string>& names) {
    for (const auto& name : names) {
        if (name.empty()) continue;
        std::string result;
        std::size_t cursor = 0;
        for (;;) {
            const auto found = findName(text, name, cursor);
            if (found == std::string::npos) break;
            const auto end = found + name.size();
            const bool before = found == 0 || !nameCharacter(static_cast<unsigned char>(text[found - 1]));
            const bool after = end == text.size() || !nameCharacter(static_cast<unsigned char>(text[end]));
            result.append(text, cursor, found - cursor);
            if (before && after) result += "<redacted>";
            else result.append(text, found, name.size());
            cursor = end;
        }
        result.append(text, cursor, std::string::npos);
        text = std::move(result);
    }
    return text;
}

#endif

bool hardwareAddress(const std::string& token) {
    if (token.size() != 17) return false;
    for (std::size_t index = 0; index < token.size(); ++index) {
        const auto value = static_cast<unsigned char>(token[index]);
        if (index % 3 == 2) {
            if (value != ':' && value != '-') return false;
        } else if (std::isxdigit(value) == 0) {
            return false;
        }
    }
    return true;
}

bool bootFeatureName(std::string_view name) {
    return name.starts_with("APS5_") || name.starts_with("ANYPS5_");
}

bool asciiEqual(std::string_view left, std::string_view right) {
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(), [](char a, char b) { return asciiUpper(a) == asciiUpper(b); });
}

std::vector<std::string> nameLabels(const std::string& name) {
    std::vector<std::string> labels;
    std::string label;
    for (const char character : name) {
        if (character == '_' || character == '-' || character == '.' || character == ' ') {
            if (!label.empty()) labels.push_back(std::move(label));
            label.clear();
        } else {
            label += asciiUpper(character);
        }
    }
    if (!label.empty()) labels.push_back(std::move(label));
    return labels;
}

bool printableName(std::string_view name, const std::vector<std::string>& redactions) {
    if (name.empty() || name.size() > 64) return false;
    if (!std::all_of(name.begin(), name.end(), [](char value) { return (value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9') || value == '_'; })) return false;
    std::vector<std::string_view> tokens;
    for (std::size_t begin = 0; begin <= name.size();) {
        const auto end = std::min(name.find('_', begin), name.size());
        tokens.push_back(name.substr(begin, end - begin));
        begin = end + 1;
    }
    for (const auto& redaction : redactions) {
        const auto labels = nameLabels(redaction);
        if (labels.empty()) continue;
        if (std::search(tokens.begin(), tokens.end(), labels.begin(), labels.end(), [](std::string_view token, const std::string& label) { return token == label; }) != tokens.end()) return false;
        for (const auto& label : labels)
            if (label.size() >= 3 && std::find(tokens.begin(), tokens.end(), label) != tokens.end()) return false;
    }
    return true;
}

bool asciiSpace(const char value) {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r' || value == '\f' || value == '\v';
}

std::string_view trimmedValue(std::string_view value) {
    while (!value.empty() && asciiSpace(value.front())) value.remove_prefix(1);
    while (!value.empty() && asciiSpace(value.back())) value.remove_suffix(1);
    return value;
}

bool decimalDigit(const char value) {
    return value >= '0' && value <= '9';
}

bool hexDigit(const char value) {
    return decimalDigit(value) || (value >= 'a' && value <= 'f') || (value >= 'A' && value <= 'F');
}

bool decimalItem(std::string_view item) {
    std::size_t at = 0;
    const auto sign = [&] {
        if (at < item.size() && (item[at] == '+' || item[at] == '-')) ++at;
    };
    const auto digits = [&](const std::size_t most) {
        const auto begin = at;
        while (at < item.size() && decimalDigit(item[at])) ++at;
        return at > begin && at - begin <= most;
    };
    sign();
    if (!digits(12)) return false;
    if (at < item.size() && item[at] == '.') {
        ++at;
        if (!digits(9)) return false;
    }
    if (at < item.size() && (item[at] == 'e' || item[at] == 'E')) {
        ++at;
        sign();
        if (!digits(3)) return false;
    }
    return at == item.size();
}

bool hexItem(std::string_view item) {
    return item.size() >= 3 && item.size() <= 18 && item[0] == '0' && (item[1] == 'x' || item[1] == 'X') && std::all_of(item.begin() + 2, item.end(), hexDigit);
}

bool booleanItem(std::string_view item) {
    for (const std::string_view word : {"true", "false", "yes", "no", "on", "off"})
        if (asciiEqual(item, word)) return true;
    return false;
}

bool printableValue(std::string_view value) {
    if (value.size() > 32) return false;
    std::size_t items = 0;
    for (std::size_t begin = 0;;) {
        const auto end = std::min(value.find(',', begin), value.size());
        const auto item = value.substr(begin, end - begin);
        if (++items > 4 || !(decimalItem(item) || hexItem(item) || booleanItem(item))) return false;
        if (end == value.size()) return true;
        begin = end + 1;
    }
}

bool kindNames(std::string_view kind, std::string_view word) {
    for (std::size_t begin = 0; begin <= kind.size();) {
        const auto end = std::min(kind.find_first_of(" ,", begin), kind.size());
        if (kind.substr(begin, end - begin) == word) return true;
        begin = end + 1;
    }
    return false;
}

std::string hexDigits(const std::uint64_t value, const int width) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%0*llx", width, static_cast<unsigned long long>(value));
    return buffer;
}

void appendEscaped(std::string& output, std::string_view text) {
    constexpr char digits[] = "0123456789abcdef";
    for (const char character : text) {
        const auto value = static_cast<unsigned char>(character);
        switch (character) {
            case '\\': output += "\\\\"; break;
            case '"': output += "\\\""; break;
            case '\n': output += "\\n"; break;
            case '\r': output += "\\r"; break;
            case '\t': output += "\\t"; break;
            default:
                if (value < 0x20u || value >= 0x7fu) {
                    output += "\\x";
                    output += digits[value >> 4u];
                    output += digits[value & 0xfu];
                } else {
                    output += character;
                }
                break;
        }
    }
}

std::string tokenPlaceholder(const std::string& token) {
    auto begin = token.find_first_not_of("(\"'[,;");
    auto end = token.find_last_not_of(")\"']',;");
    if (begin == std::string::npos || end == std::string::npos || end < begin) return token;
    const auto core = token.substr(begin, end - begin + 1);
    if (core.find("://") != std::string::npos) return "<url>";
    if (hardwareAddress(core)) return "<redacted>";
    const bool drive = core.size() >= 3 && std::isalpha(static_cast<unsigned char>(core[0])) != 0 && core[1] == ':' && (core[2] == '\\' || core[2] == '/');
    if (core[0] == '/' || core[0] == '~' || core.find('\\') != std::string::npos || drive) return "<path>";
    return token;
}

HostFacts sanitized(const HostFacts& facts) {
    const auto clean = [&](const std::string& text) { return RedactHostText(text, facts.redactions); };
    const auto cleanAll = [&](std::vector<std::string> values) {
        for (auto& value : values) value = clean(value);
        return values;
    };
    HostFacts result = facts;
    result.redactions.clear();
    result.commit = clean(facts.commit);
    if (facts.os) result.os = clean(*facts.os);
    if (facts.cpuModel) result.cpuModel = clean(*facts.cpuModel);
    if (facts.cpuMissing) result.cpuMissing = cleanAll(*facts.cpuMissing);
    if (facts.sdlLinked) result.sdlLinked = clean(*facts.sdlLinked);
    if (facts.sdlCompiled) result.sdlCompiled = clean(*facts.sdlCompiled);
    if (facts.gpu) {
        auto& gpu = *result.gpu;
        gpu.name = clean(gpu.name);
        gpu.type = clean(gpu.type);
        gpu.driverName = clean(gpu.driverName);
        gpu.driverInfo = clean(gpu.driverInfo);
        gpu.candidates = cleanAll(gpu.candidates);
        gpu.presentModes = cleanAll(gpu.presentModes);
        gpu.requestedPresentMode = clean(gpu.requestedPresentMode);
        for (auto& requirement : gpu.requirements) {
            requirement.name = clean(requirement.name);
            requirement.kind = clean(requirement.kind);
        }
    }
    result.unavailable = cleanAll(facts.unavailable);
    for (auto& entry : result.environment) {
        entry.first = clean(entry.first);
        entry.second = clean(entry.second);
    }
    return result;
}

std::string hex(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "0x%08x", value);
    return buffer;
}

std::string hex16(std::uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "0x%04x", value);
    return buffer;
}

std::string vulkanVersion(std::uint32_t version) {
    return std::to_string((version >> 22) & 0x7Fu) + "." + std::to_string((version >> 12) & 0x3FFu) + "." + std::to_string(version & 0xFFFu);
}

std::string driverVersion(HostDriverVersionScheme scheme, std::uint32_t version) {
    const auto field = [&](unsigned shift, std::uint32_t mask) { return std::to_string((version >> shift) & mask); };
    switch (scheme) {
        case HostDriverVersionScheme::Vulkan: return field(22, 0x3FFu) + "." + field(12, 0x3FFu) + "." + field(0, 0xFFFu);
        case HostDriverVersionScheme::Nvidia: return field(22, 0x3FFu) + "." + field(14, 0xFFu) + "." + field(6, 0xFFu) + "." + field(0, 0x3Fu);
        case HostDriverVersionScheme::IntelWindows: return field(14, 0x3FFFFu) + "." + field(0, 0x3FFFu);
        case HostDriverVersionScheme::MoltenVk: return std::to_string(version / 10000u) + "." + std::to_string(version / 100u % 100u) + "." + std::to_string(version % 100u);
        case HostDriverVersionScheme::Unknown: break;
    }
    return "unknown";
}

std::string join(const std::vector<std::string>& values) {
    std::string text;
    for (const auto& value : values) {
        if (!text.empty()) text += ", ";
        text += value;
    }
    return text;
}

void line(std::string& output, const std::string& key, const std::string& value) {
    output += key;
    output += ": ";
    output += value;
    output += '\n';
}

void optionalLine(std::string& output, const std::string& key, const std::optional<std::string>& value) {
    line(output, key, value ? *value : std::string("unavailable"));
}

std::optional<std::string> text(const std::optional<std::uint64_t>& value) {
    if (!value) return std::nullopt;
    return std::to_string(*value);
}

}

namespace {

template <typename TValue>
std::optional<TValue> gather(const std::function<TValue()>& source, const char* name, std::vector<std::string>& unavailable) {
    if (!source) {
        unavailable.push_back(std::string(name) + ": no source");
        return std::nullopt;
    }
    try {
        return source();
    } catch (const std::exception& error) {
        unavailable.push_back(std::string(name) + ": " + error.what());
    }
    return std::nullopt;
}

constexpr std::uint64_t MaxCacheEntries = 200000;

}

HostShaderCacheFacts MeasureShaderCache(const std::filesystem::path& directory) {
    HostShaderCacheFacts facts;
    if (directory.empty()) return facts;
    facts.enabled = true;
    std::error_code error;
    facts.present = std::filesystem::is_directory(directory, error) && !error;
    if (!facts.present) return facts;
    std::uint64_t bytes = 0;
    std::uint64_t entries = 0;
#ifdef _WIN32
    std::vector<std::filesystem::path> pending{directory};
    while (!pending.empty() && entries <= MaxCacheEntries) {
        const auto current = std::move(pending.back());
        pending.pop_back();
        WIN32_FIND_DATAW data{};
        const HANDLE find = ::FindFirstFileExW((current / L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) continue;
        do {
            const std::wstring_view name(data.cFileName);
            if (name == L"." || name == L"..") continue;
            if (++entries > MaxCacheEntries) break;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) pending.push_back(current / name);
            else bytes += (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32u) | data.nFileSizeLow;
        } while (::FindNextFileW(find, &data));
        ::FindClose(find);
    }
#else
    std::filesystem::recursive_directory_iterator walk(directory, std::filesystem::directory_options::skip_permission_denied, error);
    for (; !error && walk != std::filesystem::recursive_directory_iterator(); walk.increment(error)) {
        if (++entries > MaxCacheEntries) break;
        std::error_code sizeError;
        if (walk->is_regular_file(sizeError) && !sizeError) {
            const auto size = walk->file_size(sizeError);
            if (!sizeError) bytes += size;
        }
    }
#endif
    facts.sizeMiB = bytes / (1024 * 1024);
    return facts;
}

HostFacts CollectHostFacts(const HostSources& sources) {
    HostFacts facts;
    facts.commit = sources.commit;
    facts.redactions = gather(sources.redactions, "redactions", facts.unavailable).value_or(std::vector<std::string>{});
    facts.os = gather(sources.os, "os", facts.unavailable);
    facts.cpuModel = gather(sources.cpuModel, "cpu", facts.unavailable);
    facts.cpuThreads = gather(sources.cpuThreads, "cpu_threads", facts.unavailable);
    facts.memoryMiB = gather(sources.memoryMiB, "memory", facts.unavailable);
    facts.cpuMissing = gather(sources.cpuMissing, "cpu_gate", facts.unavailable);
    facts.sdlLinked = gather(sources.sdlLinked, "sdl_linked", facts.unavailable);
    facts.sdlCompiled = gather(sources.sdlCompiled, "sdl_compiled", facts.unavailable);
    facts.shaderCache = gather(sources.shaderCache, "shader_cache", facts.unavailable);
    facts.environment = FilterHostEnvironment(gather(sources.environment, "environment", facts.unavailable).value_or(std::vector<std::string>{}));
    return facts;
}

std::vector<std::pair<std::string, std::string>> FilterHostEnvironment(const std::vector<std::string>& entries) {
    std::vector<std::pair<std::string, std::string>> result;
    for (const auto& entry : entries) {
        const auto equals = entry.find('=');
        if (equals == std::string::npos || equals == 0) continue;
        const auto name = entry.substr(0, equals);
        for (const char* prefix : {"APS5_", "ANYPS5_", "VK_", "SDL_"}) {
            if (name.rfind(prefix, 0) == 0) {
                result.emplace_back(name, entry.substr(equals + 1));
                break;
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::string UppercaseEnvironmentName(std::string entry) {
    const auto equals = std::min(entry.find('='), entry.size());
    std::transform(entry.begin(), entry.begin() + static_cast<std::ptrdiff_t>(equals), entry.begin(), asciiUpper);
    return entry;
}

std::vector<std::string> BootFeatureEnvironment(std::vector<std::string>* redactions) {
    std::vector<std::string> entries;
#ifndef __linux__
    static_cast<void>(redactions);
#endif
#ifdef _WIN32
    const EnvironmentBlock environment;
    if (environment.block == nullptr) throw std::runtime_error("cannot read the process environment");
    for (const wchar_t* variable = environment.block; *variable != L'\0'; variable += std::wcslen(variable) + 1) {
        auto entry = UppercaseEnvironmentName(encodeNarrow(variable, CP_UTF8));
        if (bootFeatureName(entry)) entries.push_back(std::move(entry));
    }
#elif defined(__linux__)
    std::ifstream environment("/proc/self/environ", std::ios::binary);
    if (!environment) throw std::runtime_error("cannot open the initial process environment");
    std::string user, login, home;
    for (std::string entry; std::getline(environment, entry, '\0');) {
        if (bootFeatureName(entry)) entries.push_back(std::move(entry));
        else if (entry.starts_with("USER=")) user = entry.substr(5);
        else if (entry.starts_with("LOGNAME=")) login = entry.substr(8);
        else if (entry.starts_with("HOME=")) home = entry.substr(5);
    }
    if (!environment.eof()) throw std::runtime_error("cannot read the initial process environment");
    if (redactions != nullptr) {
        char host[256]{};
        if (::gethostname(host, sizeof(host) - 1) != 0) host[0] = '\0';
        *redactions = HostRedactionNames(user.empty() ? login : user, host, home);
    }
#else
#if defined(__APPLE__)
    char** variables = *_NSGetEnviron();
#else
    char** variables = environ;
#endif
    for (char** variable = variables; variable != nullptr && *variable != nullptr; ++variable)
        if (bootFeatureName(*variable)) entries.emplace_back(*variable);
#endif
    return entries;
}

std::string FormatBootFeatureManifest(const std::vector<std::string>& environment, std::span<const BootFeatureSwitch> known, const std::vector<std::string>& redactions, const BootFeatureBuild& build) {
    std::vector<std::pair<std::string_view, std::string_view>> set;
    for (const auto& entry : environment) {
        const std::string_view text = entry;
        const auto equals = text.find('=');
        if (equals == std::string_view::npos || !bootFeatureName(text)) continue;
        set.emplace_back(text.substr(0, equals), text.substr(equals + 1));
    }
    std::stable_sort(set.begin(), set.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
    set.erase(std::unique(set.begin(), set.end(), [](const auto& left, const auto& right) { return left.first == right.first; }), set.end());
    const auto kindOf = [&](std::string_view name) -> const char* {
        const auto found = std::lower_bound(known.begin(), known.end(), name, [](const BootFeatureSwitch& entry, std::string_view key) { return std::string_view(entry.name) < key; });
        return found != known.end() && std::string_view(found->name) == name ? found->kind : nullptr;
    };
    std::string report;
    std::size_t unknown = 0;
    for (const auto& [name, value] : set) {
        report += "[features] ";
        const char* kind = kindOf(name);
        if (kind == nullptr) {
            report += printableName(name, redactions) ? std::string(name) : std::string("<unknown name>");
            report += "=<set> unknown\n";
            ++unknown;
            continue;
        }
        report += name;
        const auto shown = trimmedValue(value);
        if (kindNames(kind, "identifier")) report += "=<set>";
        else if (!kindNames(kind, "path") && printableValue(shown)) report += "=\"" + std::string(shown) + '"';
        else report += "=<set> length=" + std::to_string(value.size());
        report += '\n';
    }
    std::uint64_t knownHash = 0xcbf29ce484222325ull;
    const auto hash = [&](const char* text, const char end) {
        for (const char* cursor = text; *cursor != '\0'; ++cursor) knownHash = (knownHash ^ static_cast<unsigned char>(*cursor)) * 0x100000001b3ull;
        knownHash = (knownHash ^ static_cast<unsigned char>(end)) * 0x100000001b3ull;
    };
    for (const auto& entry : known) {
        hash(entry.name, '\t');
        hash(entry.kind, '\n');
    }
    report += "[features] known=" + std::to_string(known.size()) + " set=" + std::to_string(set.size()) + " unknown=" + std::to_string(unknown) +
        " known_hash=" + hexDigits((knownHash ^ (knownHash >> 32u)) & 0xffffffffu, 8) + " revision=";
    if (build.revision.empty()) report += "unknown";
    else appendEscaped(report, build.revision);
    report += std::string(" dirty=") + (build.dirty < 0 ? "unknown" : build.dirty == 0 ? "0" : "1") +
        " shader_cache_build_source_version=" + hexDigits(build.buildSourceVersion, 16) +
        " shader_cache_source_version=" + (build.sourceVersion ? hexDigits(*build.sourceVersion, 16) : std::string("none")) + "\n";
    return report;
}

std::vector<std::string> HostRedactionNames(const std::string& user, const std::string& hostName, const std::string& homeDirectory) {
    std::vector<std::string> names;
    const auto add = [&](const std::string& name) {
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    };
    add(user);
    add(hostName);
    auto home = homeDirectory;
    while (!home.empty() && (home.back() == '/' || home.back() == '\\')) home.pop_back();
    const auto separator = home.find_last_of("/\\");
    add(separator == std::string::npos ? home : home.substr(separator + 1));
    return names;
}

std::vector<HostRequirement> MissingRequirements(const HostGpuFacts& gpu) {
    std::vector<HostRequirement> missing;
    for (const auto& requirement : gpu.requirements)
        if (requirement.required && !requirement.present) missing.push_back(requirement);
    std::sort(missing.begin(), missing.end(), [](const auto& left, const auto& right) {
        if (left.kind != right.kind) return left.kind < right.kind;
        return left.name < right.name;
    });
    return missing;
}

std::string DescribeMissingRequirements(const HostGpuFacts& gpu, const std::vector<std::string>& redactions) {
    const auto missing = MissingRequirements(gpu);
    if (missing.empty()) return {};
    std::string lacks;
    for (const auto& requirement : missing) {
        if (!lacks.empty()) lacks += ", ";
        lacks += requirement.name + " (" + requirement.kind + ")";
    }
    std::string driver = gpu.driverName.empty() ? std::string("unknown driver") : gpu.driverName;
    if (!gpu.driverInfo.empty()) driver += " " + gpu.driverInfo;
    std::string driverName = gpu.driverName;
    std::transform(driverName.begin(), driverName.end(), driverName.begin(), [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    const bool honeykrispStores = driverName.find("honeykrisp") != std::string::npos &&
        std::any_of(missing.begin(), missing.end(), [](const auto& item) { return item.name == "vertexPipelineStoresAndAtomics"; });
    std::string text = "Vulkan: " + gpu.name + " (" + driver + ", Vulkan " + vulkanVersion(gpu.apiVersion) + ") lacks " + std::to_string(missing.size()) +
        (missing.size() == 1 ? " item" : " items") + " AnyPS5 needs: " + lacks + ".";
    if (honeykrispStores) {
        text += " Honeykrisp may expose vertexPipelineStoresAndAtomics with hk_enable_vertex_pipeline_stores_atomics=true; this driver opt-in may be unstable.";
        if (missing.size() > 1) text += " Other missing items may still require a graphics driver update.";
    } else {
        text += " Update the graphics driver; an older GPU or driver may not offer them.";
    }
    std::vector<std::string> others;
    for (const auto& candidate : gpu.candidates)
        if (candidate != gpu.name) others.push_back(candidate);
    if (!others.empty()) text += " Other Vulkan devices on this machine: " + join(others) + "; set ANYPS5_GPU to a part of one name to run on it.";
    text += " Start again with ANYPS5_HOST_REPORT=1 and attach the report to the issue.";
    return RedactHostText(text, redactions);
}

bool ParseHostReportSetting(const char* value) {
    const std::string_view text = value != nullptr ? value : "";
    if (text.empty() || text == "0") return false;
    if (text == "1") return true;
    throw std::runtime_error("ANYPS5_HOST_REPORT must be 0 or 1, not '" + std::string(text) + "'");
}

std::string RedactHostText(const std::string& text, const std::vector<std::string>& names) {
    std::string flat = text;
    for (auto& character : flat) {
        const auto value = static_cast<unsigned char>(character);
        if (value < 0x20 || value == 0x7f) character = ' ';
    }
    const auto named = replaceNames(flat, names);
    std::string result;
    std::size_t cursor = 0;
    while (cursor <= named.size()) {
        const auto space = named.find(' ', cursor);
        const auto stop = space == std::string::npos ? named.size() : space;
        result += tokenPlaceholder(named.substr(cursor, stop - cursor));
        if (space == std::string::npos) break;
        result += ' ';
        cursor = space + 1;
    }
    return result;
}

std::string FormatHostReport(const HostFacts& original) {
    const HostFacts facts = sanitized(original);
    std::string output = "AnyPS5 host report (format 1)\n";
    line(output, "commit", facts.commit.empty() ? "unknown" : facts.commit);
    output += "[system]\n";
    optionalLine(output, "os", facts.os);
    optionalLine(output, "cpu", facts.cpuModel);
    optionalLine(output, "cpu_threads", text(facts.cpuThreads));
    optionalLine(output, "memory_mib", text(facts.memoryMiB));
    if (facts.cpuMissing) line(output, "cpu_gate", facts.cpuMissing->empty() ? "passed" : "failed, lacks " + join(*facts.cpuMissing));
    else line(output, "cpu_gate", "unavailable");
    output += "[sdl]\n";
    optionalLine(output, "linked", facts.sdlLinked);
    optionalLine(output, "compiled", facts.sdlCompiled);
    output += "[gpu]\n";
    if (!facts.gpu) {
        line(output, "device", "none selected");
    } else {
        const auto& gpu = *facts.gpu;
        line(output, "device", gpu.name);
        line(output, "type", gpu.type);
        line(output, "vendor_id", hex16(gpu.vendorId));
        line(output, "device_id", hex16(gpu.deviceId));
        line(output, "vulkan_api", vulkanVersion(gpu.apiVersion));
        line(output, "driver", gpu.driverName.empty() ? "unknown" : gpu.driverName);
        line(output, "driver_info", gpu.driverInfo.empty() ? "unknown" : gpu.driverInfo);
        line(output, "driver_version", driverVersion(gpu.driverVersionScheme, gpu.driverVersion));
        line(output, "driver_version_raw", hex(gpu.driverVersion));
        line(output, "subgroup_size", std::to_string(gpu.subgroupSize));
        line(output, "device_local_mib", std::to_string(gpu.deviceLocalMiB));
        line(output, "candidates", gpu.candidates.empty() ? "none" : join(gpu.candidates));
        auto presentModes = gpu.presentModes;
        std::sort(presentModes.begin(), presentModes.end());
        line(output, "present_modes", presentModes.empty() ? "unknown" : join(presentModes));
        line(output, "present_mode_requested", gpu.requestedPresentMode.empty() ? "default" : gpu.requestedPresentMode);
        output += "[vulkan]\n";
        auto requirements = gpu.requirements;
        std::sort(requirements.begin(), requirements.end(), [](const auto& left, const auto& right) {
            if (left.required != right.required) return left.required;
            if (left.kind != right.kind) return left.kind < right.kind;
            return left.name < right.name;
        });
        for (const auto& requirement : requirements) {
            line(output, requirement.name, std::string(requirement.kind) + " " + (requirement.required ? "required" : "optional") + " " + (requirement.present ? "present" : "missing"));
        }
    }
    output += "[shader_cache]\n";
    if (!facts.shaderCache) {
        line(output, "state", "unavailable");
    } else if (!facts.shaderCache->enabled) {
        line(output, "state", "disabled");
    } else if (!facts.shaderCache->present) {
        line(output, "state", "absent");
    } else {
        line(output, "state", "present");
        line(output, "size_mib", std::to_string(facts.shaderCache->sizeMiB));
    }
    output += "[environment]\n";
    auto environment = facts.environment;
    std::sort(environment.begin(), environment.end());
    if (environment.empty()) output += "none\n";
    for (const auto& entry : environment) line(output, entry.first, entry.second);
    if (!facts.unavailable.empty()) {
        auto unavailable = facts.unavailable;
        std::sort(unavailable.begin(), unavailable.end());
        output += "[unavailable]\n";
        for (const auto& item : unavailable) output += item + "\n";
    }
    if (facts.gpu) {
        output += "[memory]\n";
        line(output, "host_visible_device_local_mib", std::to_string(facts.gpu->memory.hostVisibleDeviceLocalMiB));
        line(output, "host_import_alignment", facts.gpu->memory.hostImportAlignment == 0 ? "unsupported" : std::to_string(facts.gpu->memory.hostImportAlignment));
        line(output, "placed_maps", facts.gpu->memory.placedMaps ? "supported" : "unsupported");
    }
    return output;
}

}
