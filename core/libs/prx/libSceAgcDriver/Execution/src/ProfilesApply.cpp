#include "prx/libSceAgcDriver/Execution/include/Profiles.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostReportSources.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace AgcDriver {

namespace {

std::string operatingSystemFamily() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#else
    return "";
#endif
}

template <typename TValue>
std::optional<TValue> attempt(const std::function<TValue()>& source) {
    if (!source) return std::nullopt;
    try {
        return source();
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

}

void ApplyHostProfiles(const HostGpuFacts& gpu) {
    static std::atomic<bool> applied{false};
    const auto directory = ParseProfilesSetting(std::getenv("ANYPS5_PROFILES"));
    if (!directory || applied.exchange(true)) return;
    const auto userSetting = ParseProfilesSetting(std::getenv("ANYPS5_PROFILE_USER"));
    const auto profiles = LoadProfiles(*directory, userSetting);
    const auto sources = SystemHostSources();
    const auto title = GetAppTitleId_nid_postfix();
    const auto capabilities = DescribeProfileCapabilities(gpu, std::string(title.value, strnlen(title.value, sizeof(title.value))), operatingSystemFamily(), attempt(sources.cpuThreads), attempt(sources.memoryMiB));
    ProfileEnvironment environment;
    environment.value = [](const std::string& name) -> std::optional<std::string> {
        const char* value = std::getenv(name.c_str());
        if (value == nullptr) return std::nullopt;
        return std::string(value);
    };
    const auto resolution = ResolveProfiles(capabilities, profiles, environment);
    const auto strategyVariables = StrategyVariables();
    const auto strategyVariable = [&](const std::string& name) { return std::binary_search(strategyVariables.begin(), strategyVariables.end(), name); };
    CheckProfileSettings(resolution, [&](const std::string& name) { return strategyVariable(name) || Graphics::RuntimeSwitches::Find(name).has_value(); });
    auto published = std::make_unique<ProfileSettingValues>();
    for (const auto& setting : resolution.settings) {
        if (setting.environment) continue;
        if (strategyVariable(setting.name))
            published->emplace(setting.name, setting.value);
        else
            Graphics::RuntimeSwitches::Assign(*Graphics::RuntimeSwitches::Find(setting.name), true);
    }
    PublishedProfileSettings().store(published.release(), std::memory_order_release);
    const auto text = FormatProfileReport(resolution);
    std::fputs(text.c_str(), stderr);
    std::fflush(stderr);
}

}
