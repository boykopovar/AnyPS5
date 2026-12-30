#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTREPORT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTREPORT_HPP

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct HostRequirement {
    std::string name;
    std::string kind;
    bool required = false;
    bool present = false;
};

enum class HostDriverVersionScheme {
    Unknown,
    Vulkan,
    Nvidia,
    IntelWindows,
    MoltenVk,
};

struct HostMemoryFacts {
    std::uint64_t hostVisibleDeviceLocalMiB = 0;
    std::uint64_t hostImportAlignment = 0;
    bool placedMaps = false;
    bool hostImport = false;
};

struct HostGpuFacts {
    std::string name;
    std::string type;
    std::string driverName;
    std::string driverInfo;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t apiVersion = 0;
    std::uint32_t driverVersion = 0;
    HostDriverVersionScheme driverVersionScheme = HostDriverVersionScheme::Unknown;
    std::uint32_t subgroupSize = 0;
    std::uint64_t deviceLocalMiB = 0;
    std::vector<std::string> candidates;
    std::vector<std::string> presentModes;
    std::string requestedPresentMode;
    std::vector<HostRequirement> requirements;
    HostMemoryFacts memory;
};

struct HostShaderCacheFacts {
    bool enabled = false;
    bool present = false;
    std::uint64_t sizeMiB = 0;
};

struct HostFacts {
    std::string commit;
    std::optional<std::string> os;
    std::optional<std::string> cpuModel;
    std::optional<std::uint64_t> cpuThreads;
    std::optional<std::uint64_t> memoryMiB;
    std::optional<std::vector<std::string>> cpuMissing;
    std::optional<std::string> sdlLinked;
    std::optional<std::string> sdlCompiled;
    std::optional<HostGpuFacts> gpu;
    std::optional<HostShaderCacheFacts> shaderCache;
    std::vector<std::pair<std::string, std::string>> environment;
    std::vector<std::string> redactions;
    std::vector<std::string> unavailable;
};

struct HostSources {
    std::string commit;
    std::function<std::string()> os;
    std::function<std::string()> cpuModel;
    std::function<std::uint64_t()> cpuThreads;
    std::function<std::uint64_t()> memoryMiB;
    std::function<std::vector<std::string>()> cpuMissing;
    std::function<std::string()> sdlLinked;
    std::function<std::string()> sdlCompiled;
    std::function<HostShaderCacheFacts()> shaderCache;
    std::function<std::vector<std::string>()> environment;
    std::function<std::vector<std::string>()> redactions;
};

HostFacts CollectHostFacts(const HostSources& sources);
HostShaderCacheFacts MeasureShaderCache(const std::filesystem::path& directory);
std::vector<std::pair<std::string, std::string>> FilterHostEnvironment(const std::vector<std::string>& entries);
std::vector<std::string> HostRedactionNames(const std::string& user, const std::string& hostName, const std::string& homeDirectory);
std::vector<HostRequirement> MissingRequirements(const HostGpuFacts& gpu);
std::string DescribeMissingRequirements(const HostGpuFacts& gpu, const std::vector<std::string>& redactions = {});
bool ParseHostReportSetting(const char* value);
std::string RedactHostText(const std::string& text, const std::vector<std::string>& names = {});
std::string FormatHostReport(const HostFacts& facts);
struct BootFeatureBuild {
    std::string revision;
    int dirty = -1;
    std::uint64_t buildSourceVersion = 0;
    std::optional<std::uint64_t> sourceVersion;
};

struct BootFeatureSwitch {
    const char* name;
    const char* kind;
};

std::string UppercaseEnvironmentName(std::string entry);
std::vector<std::string> BootFeatureEnvironment(std::vector<std::string>* redactions = nullptr);
std::string FormatBootFeatureManifest(const std::vector<std::string>& environment, std::span<const BootFeatureSwitch> known, const std::vector<std::string>& redactions, const BootFeatureBuild& build);


}

#endif
