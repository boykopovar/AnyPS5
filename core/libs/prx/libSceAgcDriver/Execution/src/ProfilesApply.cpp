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
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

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
    static std::mutex mutex;
    static std::optional<std::pair<std::string, ProfileSettingValues>> applied;
    const auto directory = ParseProfilesSetting(std::getenv("ANYPS5_PROFILES"));
    if (!directory) return;
    const std::lock_guard lock(mutex);
    const auto userSetting = ParseProfilesSetting(std::getenv("ANYPS5_PROFILE_USER"));
    const auto profiles = LoadProfiles(*directory, userSetting);
    const auto sources = SystemHostSources();
    std::string title;
    try {
        const auto metadata = GetAppTitleId_nid_postfix();
        title.assign(metadata.value, strnlen(metadata.value, sizeof(metadata.value)));
    } catch (const std::exception&) {
    }
    const auto capabilities = DescribeProfileCapabilities(gpu, title, operatingSystemFamily(), attempt(sources.cpuThreads), attempt(sources.memoryMiB));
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
    ProfileSettingValues effective;
    for (const auto& setting : resolution.settings)
        if (!setting.environment) effective.emplace(setting.name, setting.value);
    if (applied) {
        if (const auto change = ProfileGpuChange(applied->first, applied->second, gpu.name, effective)) throw std::runtime_error(*change);
        return;
    }
    applied.emplace(gpu.name, effective);
    auto published = std::make_unique<ProfileSettingValues>();
    for (const auto& [name, value] : effective) {
        if (strategyVariable(name)) published->emplace(name, value);
        if (const auto runtime = Graphics::RuntimeSwitches::Find(name)) Graphics::RuntimeSwitches::AssignFromProfile(*runtime);
    }
    PublishedProfileSettings().store(published.release(), std::memory_order_release);
    const auto text = FormatProfileReport(resolution);
    std::fputs(text.c_str(), stderr);
    std::fflush(stderr);
}

}
