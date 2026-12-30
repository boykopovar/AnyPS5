#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_EXECUTION_FIXTUREDEVICESELECTION_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_EXECUTION_FIXTUREDEVICESELECTION_HPP

#include "prx/libSceAgcDriver/Execution/include/GpuIndex.hpp"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct FixtureDeviceRequest {
    std::string_view name;
    std::optional<std::size_t> index;

    bool explicitSelection() const { return !name.empty() || index.has_value(); }
};

inline bool FixtureDeviceMatchesRequest(const VkPhysicalDeviceProperties& device, std::size_t index, FixtureDeviceRequest request) {
    if (request.index.has_value() && index != *request.index) return false;
    if (request.name.empty()) return true;
    const std::string_view name(device.deviceName);
    return std::search(name.begin(), name.end(), request.name.begin(), request.name.end(), [](char left, char right) {
        return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
    }) != name.end();
}

inline int FixtureDeviceRank(VkPhysicalDeviceType type, FixtureDeviceRequest request) {
    if (request.explicitSelection()) return 4;
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 3;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 1;
        default: return 0;
    }
}

inline FixtureDeviceRequest RequestedFixtureDeviceRequest() {
    const char* requestedName = std::getenv("ANYPS5_GPU");
    return {requestedName != nullptr ? std::string_view(requestedName) : std::string_view{}, AgcDriver::RequestedGpuIndex()};
}

inline std::optional<std::size_t> SelectFixtureDevice(std::span<const VkPhysicalDeviceProperties> devices, std::string_view request, std::optional<std::size_t> requestedIndex = std::nullopt) {
    const FixtureDeviceRequest selection{request, requestedIndex};
    std::optional<std::size_t> selected;
    int selectedRank = -1;
    for (std::size_t index = 0; index < devices.size(); ++index) {
        const auto& candidate = devices[index];
        if (candidate.apiVersion < VK_API_VERSION_1_1) continue;
        if (!FixtureDeviceMatchesRequest(candidate, index, selection)) continue;
        const int rank = FixtureDeviceRank(candidate.deviceType, selection);
        if (rank <= selectedRank) continue;
        selected = index;
        selectedRank = rank;
    }
    return selected;
}

inline std::string FixtureSelectionError(std::span<const VkPhysicalDeviceProperties> devices, std::string_view request, std::optional<std::size_t> requestedIndex) {
    if (request.empty() && !requestedIndex.has_value()) return "no Vulkan 1.1 device";
    std::string names;
    for (const auto& candidate : devices) {
        if (!names.empty()) names += ", ";
        names += candidate.deviceName;
    }
    std::string wanted;
    if (requestedIndex.has_value()) wanted = " at ANYPS5_GPU_INDEX=" + std::to_string(*requestedIndex);
    if (!request.empty()) wanted += " whose name contains ANYPS5_GPU=\"" + std::string(request) + "\"";
    return "no Vulkan 1.1 device" + wanted + "; devices: " + names;
}

inline std::optional<std::size_t> SelectRequestedFixtureDevice(std::span<const VkPhysicalDeviceProperties> devices) {
    const auto request = RequestedFixtureDeviceRequest();
    if (const auto selected = SelectFixtureDevice(devices, request.name, request.index)) return selected;
    throw std::runtime_error(FixtureSelectionError(devices, request.name, request.index));
}

inline VkPhysicalDevice SelectFixturePhysicalDevice(std::span<const VkPhysicalDevice> devices, PFN_vkGetPhysicalDeviceProperties physicalProperties) {
    std::vector<VkPhysicalDeviceProperties> properties(devices.size());
    for (std::size_t index = 0; index < devices.size(); ++index) physicalProperties(devices[index], &properties[index]);
    return devices[*SelectRequestedFixtureDevice(properties)];
}

#endif
