#include "prx/libSceAgcDriver/Execution/include/StartupProbeCache.hpp"

#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace AgcDriver {
namespace {

constexpr std::uint32_t CacheFormatVersion = 1u;
constexpr std::string_view FileMagic = "APS5PROBE1\n";
constexpr std::size_t MaxEntryBytes = 65536u;
constexpr std::uint64_t FnvOffset = 14695981039346656037ull;
constexpr std::uint64_t FnvPrime = 1099511628211ull;

std::atomic<std::uint64_t> TempCounter{0};

void MixByte(std::uint64_t& hash, std::uint8_t value) {
    hash ^= value;
    hash *= FnvPrime;
}

void MixU64(std::uint64_t& hash, std::uint64_t value) {
    for (unsigned shift = 0; shift < 64u; shift += 8u) {
        MixByte(hash, static_cast<std::uint8_t>((value >> shift) & 0xffu));
    }
}

void MixBytes(std::uint64_t& hash, std::span<const std::byte> bytes) {
    MixU64(hash, bytes.size());
    for (const auto byte : bytes) {
        MixByte(hash, std::to_integer<std::uint8_t>(byte));
    }
}

void MixString(std::uint64_t& hash, std::string_view text) {
    MixU64(hash, text.size());
    for (const char ch : text) {
        MixByte(hash, static_cast<unsigned char>(ch));
    }
}

std::uint64_t HashPayload(std::string_view payload) {
    std::uint64_t hash = FnvOffset;
    for (const char ch : payload) {
        MixByte(hash, static_cast<unsigned char>(ch));
    }
    return hash;
}

std::string Hex64(std::uint64_t value) {
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(value));
    return std::string(buffer, 16u);
}

std::optional<std::uint64_t> ParseHex64(std::string_view text) {
    if (text.size() != 16u) return std::nullopt;
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

std::uint64_t ProcessId() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

bool ReplaceFileAtomic(const std::filesystem::path& source, const std::filesystem::path& destination) {
#ifdef _WIN32
    return MoveFileExW(source.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return ::rename(source.c_str(), destination.c_str()) == 0;
#endif
}

}

std::filesystem::path StartupProbeCacheDirectory() {
    const char* text = std::getenv("APS5_STARTUP_PROBE_CACHE");
    if (text == nullptr || *text == '\0') return {};
    return std::filesystem::path(text);
}

std::uint64_t HashStartupProbeKey(const StartupProbeDeviceKey& device, std::string_view probe, std::span<const std::uint64_t> extra) {
    std::uint64_t hash = FnvOffset;
    MixU64(hash, CacheFormatVersion);
    MixString(hash, probe);
    MixU64(hash, device.vendorId);
    MixU64(hash, device.deviceId);
    MixU64(hash, device.driverVersion);
    MixU64(hash, device.driverId);
    MixU64(hash, device.subgroupSize);
    MixU64(hash, device.subgroupControlBarriers ? 1u : 0u);
    MixU64(hash, device.sourceVersion);
    MixU64(hash, device.probeSourceVersion);
    for (const auto byte : device.pipelineCacheUuid) MixByte(hash, byte);
    MixString(hash, device.deviceName);
    MixString(hash, device.driverInfo);
    MixBytes(hash, device.switchKey);
    MixU64(hash, extra.size());
    for (const auto word : extra) MixU64(hash, word);
    return hash;
}

std::filesystem::path StartupProbeEntryPath(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key) {
    return directory / (std::string(probe) + "-" + Hex64(key) + ".txt");
}

std::optional<std::string> LoadStartupProbeEntry(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key) {
    const auto path = StartupProbeEntryPath(directory, probe, key);
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > MaxEntryBytes) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input.good() && !input.eof()) return std::nullopt;
    const std::string content = buffer.str();
    if (!content.starts_with(FileMagic)) return std::nullopt;
    const auto keyEnd = content.find('\n', FileMagic.size());
    if (keyEnd == std::string::npos) return std::nullopt;
    const auto storedKey = ParseHex64(std::string_view(content).substr(FileMagic.size(), keyEnd - FileMagic.size()));
    if (!storedKey || *storedKey != key) return std::nullopt;
    const auto hashStart = keyEnd + 1u;
    const auto hashEnd = content.find('\n', hashStart);
    if (hashEnd == std::string::npos) return std::nullopt;
    const auto storedHash = ParseHex64(std::string_view(content).substr(hashStart, hashEnd - hashStart));
    if (!storedHash) return std::nullopt;
    const std::string_view payload(content.data() + hashEnd + 1u, content.size() - (hashEnd + 1u));
    if (HashPayload(payload) != *storedHash) return std::nullopt;
    return std::string(payload);
}

bool StoreStartupProbeEntry(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key, std::string_view payload) {
    if (payload.size() + 64u > MaxEntryBytes) return false;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (!std::filesystem::is_directory(directory, error)) return false;
    const auto destination = StartupProbeEntryPath(directory, probe, key);
    std::string framed;
    framed.reserve(FileMagic.size() + 34u + payload.size());
    framed.append(FileMagic);
    framed.append(Hex64(key));
    framed.push_back('\n');
    framed.append(Hex64(HashPayload(payload)));
    framed.push_back('\n');
    framed.append(payload);
    auto tempPath = destination;
    tempPath += "." + std::to_string(ProcessId()) + "." + std::to_string(TempCounter.fetch_add(1u, std::memory_order_relaxed)) + ".tmp";
    {
        std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);
        if (!output) return false;
        output.write(framed.data(), static_cast<std::streamsize>(framed.size()));
        output.flush();
        if (!output) {
            output.close();
            std::filesystem::remove(tempPath, error);
            return false;
        }
    }
    if (!ReplaceFileAtomic(tempPath, destination)) {
        std::filesystem::remove(tempPath, error);
        return false;
    }
    return true;
}

}
