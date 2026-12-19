#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PROFILESETTINGS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PROFILESETTINGS_HPP

#include <atomic>
#include <map>
#include <string>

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

struct DrawInputsChoice {
    bool copied = false;
    bool inPlace = false;
};

inline DrawInputsChoice ResolveDrawInputs(const char* environmentCopied, const char* environmentInPlace) {
    if (environmentCopied != nullptr) return {true, false};
    if (environmentInPlace != nullptr) return {false, true};
    return {ProfileOr("APS5_NO_DRAW_INPUTS_IN_PLACE", nullptr) != nullptr, ProfileOr("APS5_DRAW_INPUTS_IN_PLACE", nullptr) != nullptr};
}

}

#endif
