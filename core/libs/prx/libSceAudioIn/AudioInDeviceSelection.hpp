#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace audioin::detail {

enum class CaptureDeviceMatchKind {
    Default,
    Found,
    Missing,
    Ambiguous,
};

struct CaptureDeviceMatch {
    CaptureDeviceMatchKind kind;
    int index;
};

template <typename TGetName>
CaptureDeviceMatch selectCaptureDevice(std::string_view requestedName, int deviceCount, TGetName&& getName) {
    if (requestedName.empty() || requestedName == "default") return {CaptureDeviceMatchKind::Default, -1};
    if (deviceCount < 0) return {CaptureDeviceMatchKind::Missing, -1};
    int match = -1;
    for (int index = 0; index < deviceCount; ++index) {
        const char* name = getName(index);
        if (!name || requestedName != name) continue;
        if (match >= 0) return {CaptureDeviceMatchKind::Ambiguous, -1};
        match = index;
    }
    if (match < 0) return {CaptureDeviceMatchKind::Missing, -1};
    return {CaptureDeviceMatchKind::Found, match};
}

inline bool isNumberedName(std::string_view listed, std::string_view name) {
    if (listed.size() < name.size() + 4 || !listed.starts_with(name)) return false;
    const std::string_view suffix = listed.substr(name.size());
    if (!suffix.starts_with(" (") || !suffix.ends_with(')')) return false;
    return std::ranges::all_of(suffix.substr(2, suffix.size() - 3), [](char digit) { return digit >= '0' && digit <= '9'; });
}

template <typename TGetName>
std::string listedDefaultName(const std::string& name, int deviceCount, TGetName&& getName) {
    std::string numbered;
    bool severalNumbered = false;
    for (int index = 0; index < deviceCount; ++index) {
        const char* listed = getName(index);
        if (!listed) continue;
        if (name == listed) return name;
        if (!isNumberedName(listed, name)) continue;
        severalNumbered = !numbered.empty();
        numbered = listed;
    }
    if (severalNumbered) return {};
    return numbered.empty() ? name : numbered;
}

}
