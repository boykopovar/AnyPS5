#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PROFILESETTINGS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PROFILESETTINGS_HPP

#include <atomic>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace AgcDriver {

using ProfileSettingValues = std::map<std::string, std::string, std::less<>>;

inline std::atomic<const ProfileSettingValues*>& PublishedProfileSettings() {
    static std::atomic<const ProfileSettingValues*> settings{nullptr};
    return settings;
}

inline const char* ProfileOr(const char* name, const char* environment) {
    if (environment != nullptr) return environment;
    const auto* settings = PublishedProfileSettings().load(std::memory_order_acquire);
    if (settings == nullptr) return nullptr;
    const auto found = settings->find(name);
    return found == settings->end() ? nullptr : found->second.c_str();
}

inline std::optional<std::string> ProfileGpuChange(const std::string& appliedGpu, const ProfileSettingValues& applied, const std::string& gpu, const ProfileSettingValues& settings) {
    if (settings == applied) return std::nullopt;
    return "ANYPS5_PROFILES: the profiles were applied for the GPU " + appliedGpu + ", and the device now uses " + gpu + ", for which they choose other settings; set ANYPS5_GPU to keep one GPU";
}

struct DrawInputsChoice {
    bool copied = false;
    bool inPlace = false;
};

inline DrawInputsChoice ResolveDrawInputs(const char* environmentCopied, const char* environmentInPlace) {
    if (environmentCopied != nullptr) return {true, false};
    if (environmentInPlace != nullptr) return {false, true};
    return {ProfileOr("APS5_NO_DRAW_INPUTS_IN_PLACE", nullptr) != nullptr, ProfileOr("APS5_DRAW_INPUTS_IN_PLACE", nullptr) != nullptr};
}

inline const char* ProfiledVariable(const char* name) {
    const std::string_view variable(name);
    if (variable == "APS5_NO_DRAW_INPUTS_IN_PLACE" || variable == "APS5_DRAW_INPUTS_IN_PLACE") {
        const auto choice = ResolveDrawInputs(std::getenv("APS5_NO_DRAW_INPUTS_IN_PLACE"), std::getenv("APS5_DRAW_INPUTS_IN_PLACE"));
        return (variable == "APS5_NO_DRAW_INPUTS_IN_PLACE" ? choice.copied : choice.inPlace) ? "1" : nullptr;
    }
    return ProfileOr(name, std::getenv(name));
}

}

#endif
