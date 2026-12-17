#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PROFILES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PROFILES_HPP

#include "prx/libSceAgcDriver/Execution/include/HostReport.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

using ProfileCapabilities = std::map<std::string, std::string>;

enum class ProfileLayer {
    Defaults,
    Hardware,
    Title,
    TitleHardware,
    User,
};

struct ProfileCondition {
    std::string key;
    std::string op;
    std::vector<std::string> values;
};

struct Profile {
    std::string name;
    bool user = false;
    std::vector<ProfileCondition> match;
    std::vector<std::pair<std::string, std::string>> strategies;
    std::vector<std::pair<std::string, std::string>> settings;
};

struct StrategyOption {
    std::string name;
    std::vector<ProfileCondition> requirements;
    std::vector<std::pair<std::string, std::string>> settings;
};

struct StrategyGroup {
    std::string name;
    std::vector<StrategyOption> options;
};

struct ResolvedProfile {
    std::string name;
    ProfileLayer layer = ProfileLayer::Defaults;
    bool applied = false;
    std::string reason;
};

struct ResolvedStrategy {
    std::string group;
    std::string option;
    std::string origin;
    std::vector<std::string> rejected;
};

struct ResolvedSetting {
    std::string name;
    std::string value;
    std::string origin;
    bool environment = false;
    std::string asked;
};

struct ProfileResolution {
    ProfileCapabilities capabilities;
    std::vector<ResolvedProfile> profiles;
    std::vector<ResolvedStrategy> strategies;
    std::vector<ResolvedSetting> settings;
    std::vector<std::string> dropped;
};

struct ProfileEnvironment {
    std::function<std::optional<std::string>(const std::string&)> value;
};

const std::vector<std::string>& ProfileCapabilityKeys();
ProfileCapabilities DescribeProfileCapabilities(const HostGpuFacts& gpu, const std::string& title, const std::string& os, std::optional<std::uint64_t> cpuThreads, std::optional<std::uint64_t> memoryMiB);
const std::vector<StrategyGroup>& BuiltInStrategies();
Profile ParseProfile(std::string_view text, const std::string& name, bool user);
ProfileLayer LayerOf(const Profile& profile);
const char* LayerName(ProfileLayer layer);
std::optional<std::string> UnmetCondition(const ProfileCondition& condition, const ProfileCapabilities& capabilities);
ProfileResolution ResolveProfiles(const ProfileCapabilities& capabilities, const std::vector<Profile>& profiles, const ProfileEnvironment& environment);
std::string FormatProfileReport(const ProfileResolution& resolution);
std::vector<std::string> StrategyVariables();
void CheckProfileSettings(const ProfileResolution& resolution, const std::function<bool(const std::string&)>& settable);
std::optional<std::filesystem::path> ParseProfilesSetting(const char* value);
std::vector<Profile> LoadProfiles(const std::filesystem::path& directory, const std::optional<std::filesystem::path>& user);
void ApplyHostProfiles(const HostGpuFacts& gpu);

}

#endif
