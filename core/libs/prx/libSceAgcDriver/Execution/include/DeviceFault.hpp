#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DEVICEFAULT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DEVICEFAULT_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include "SubmissionSnapshots.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <unordered_map>
#ifdef _WIN32
#include <windows.h>
#endif
#include <chrono>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct DeviceDiagnostics {
    bool config = false;
    bool checkpoints = false;
    VkDeviceDiagnosticsConfigFlagsNV flags = 0;
};

inline DeviceDiagnostics ChooseDeviceDiagnostics(bool requested, bool configSupported, bool checkpointsSupported) {
    if (!requested || !configSupported) return {};
    return {true, checkpointsSupported, VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_DEBUG_INFO_BIT_NV | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_RESOURCE_TRACKING_BIT_NV | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_AUTOMATIC_CHECKPOINTS_BIT_NV | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_ERROR_REPORTING_BIT_NV};
}

inline const char* DeviceFaultAddressKind(VkDeviceFaultAddressTypeEXT type) {
    switch (type) {
    case VK_DEVICE_FAULT_ADDRESS_TYPE_NONE_EXT: return "none";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT: return "read invalid";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT: return "write invalid";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT: return "execute invalid";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT: return "instruction pointer unknown";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT: return "instruction pointer invalid";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT: return "instruction pointer fault";
    default: return "unknown";
    }
}

inline bool DeviceFaultIsMemoryAddress(VkDeviceFaultAddressTypeEXT type) {
    return type == VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT || type == VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT || type == VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT;
}

inline std::string DeviceFaultText(const char (&text)[VK_MAX_DESCRIPTION_SIZE]) {
    return std::string(text, strnlen(text, VK_MAX_DESCRIPTION_SIZE));
}

inline std::uint64_t DeviceFaultRangeLow(std::uint64_t address, std::uint64_t precision) {
    return precision == 0 ? address : address & ~(precision - 1);
}

inline std::uint64_t DeviceFaultRangeHigh(std::uint64_t address, std::uint64_t precision) {
    return precision == 0 ? address : address | (precision - 1);
}

inline const char* DeviceFaultRangePermissions(std::uint32_t permissions) {
    constexpr std::uint32_t readWrite = ShaderRecompiler::BdaAbi::Read | ShaderRecompiler::BdaAbi::Write;
    if ((permissions & readWrite) == readWrite) return "read write";
    if ((permissions & ShaderRecompiler::BdaAbi::Write) != 0) return "write";
    if ((permissions & ShaderRecompiler::BdaAbi::Read) != 0) return "read";
    return "none";
}

inline std::vector<std::string> DeviceFaultRangeLines(VkDeviceFaultAddressTypeEXT type, std::uint64_t address, std::uint64_t precision, const std::vector<ShaderRecompiler::BdaAbi::Range>& snapshot, std::uint64_t submitSerial, std::uint64_t spaceSerial) {
    std::vector<std::string> lines;
    char line[320];
    const std::uint64_t low = DeviceFaultRangeLow(address, precision);
    const std::uint64_t high = DeviceFaultRangeHigh(address, precision);
    const ShaderRecompiler::BdaAbi::Range* owner = nullptr;
    const ShaderRecompiler::BdaAbi::Range* before = nullptr;
    const ShaderRecompiler::BdaAbi::Range* after = nullptr;
    for (const auto& range : snapshot) {
        if (owner == nullptr && range.begin <= low && high < range.end) owner = &range;
        if (range.end <= low && (before == nullptr || before->end < range.end)) before = &range;
        if (range.begin > high && (after == nullptr || range.begin < after->begin)) after = &range;
    }
    if (owner != nullptr) {
        std::snprintf(line, sizeof(line), "[device-fault] %s at 0x%llx (precision 0x%llx) in guest range [0x%llx, 0x%llx) %s (batch %llu, space %llu)", DeviceFaultAddressKind(type), static_cast<unsigned long long>(address), static_cast<unsigned long long>(precision), static_cast<unsigned long long>(owner->begin), static_cast<unsigned long long>(owner->end), DeviceFaultRangePermissions(owner->permissions), static_cast<unsigned long long>(submitSerial), static_cast<unsigned long long>(spaceSerial));
        lines.emplace_back(line);
        return lines;
    }
    std::snprintf(line, sizeof(line), "[device-fault] %s at 0x%llx (precision 0x%llx) has no guest owner in batch %llu (internal or unmapped)", DeviceFaultAddressKind(type), static_cast<unsigned long long>(address), static_cast<unsigned long long>(precision), static_cast<unsigned long long>(submitSerial));
    lines.emplace_back(line);
    if (before != nullptr) {
        std::snprintf(line, sizeof(line), "[device-fault] previous guest range [0x%llx, 0x%llx) %s ends 0x%llx before the fault range", static_cast<unsigned long long>(before->begin), static_cast<unsigned long long>(before->end), DeviceFaultRangePermissions(before->permissions), static_cast<unsigned long long>(low - before->end));
        lines.emplace_back(line);
    }
    if (after != nullptr) {
        std::snprintf(line, sizeof(line), "[device-fault] next guest range [0x%llx, 0x%llx) %s starts 0x%llx after the fault range", static_cast<unsigned long long>(after->begin), static_cast<unsigned long long>(after->end), DeviceFaultRangePermissions(after->permissions), static_cast<unsigned long long>(after->begin - high));
        lines.emplace_back(line);
    }
    return lines;
}

inline std::vector<std::string> DeviceFaultBatchLines(VkDeviceFaultAddressTypeEXT type, std::uint64_t address, std::uint64_t precision, std::uint64_t submitSerial, const SubmissionSnapshots& snapshots) {
    if (submitSerial == 0) return {};
    const auto found = snapshots.Find(submitSerial);
    if (!found.has_value()) {
        char line[128];
        std::snprintf(line, sizeof(line), "[device-fault] no guest snapshot for batch %llu", static_cast<unsigned long long>(submitSerial));
        return {line};
    }
    return DeviceFaultRangeLines(type, address, precision, *found->ranges, found->submitSerial, found->spaceSerial);
}

inline constexpr std::uint32_t DeviceFaultBracketTokensListed = 8;
inline constexpr std::uint32_t DeviceFaultMaxInfos = 64;
inline constexpr std::uint32_t DeviceFaultMaxLiveResources = 4;
inline constexpr std::size_t DeviceFaultLiveResourceCapacity = 128;

class BindingReportRing {
public:
    static BindingReportRing& Instance() noexcept {
        static BindingReportRing store;
        return store;
    }
    static bool Requested() noexcept {
        static const bool requested = std::getenv("APS5_BIND_REPORT") != nullptr;
        return requested;
    }
    void Note(std::uint64_t address, std::uint64_t size, bool bound, std::uint32_t objectType, std::uint64_t handle) noexcept {
        std::lock_guard<std::mutex> lock(mutex);
        auto& entry = entries[next % Capacity];
        entry = {address, size, handle, objectType, bound, ++serial, std::chrono::steady_clock::now()};
        ++next;
    }
    struct Creator {
        std::array<void*, 10> frames{};
        unsigned count = 0;
    };
    void Label(std::uint64_t handle, std::string text) noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex);
            labels[handle] = std::move(text);
        } catch (...) {
        }
    }
    void Tag(std::uint64_t handle, const Creator& creator) noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex);
            creators[handle] = creator;
        } catch (...) {
        }
    }
    std::vector<std::string> LinesFor(std::uint64_t va) const noexcept {
        std::vector<std::string> lines;
        try {
            std::lock_guard<std::mutex> lock(mutex);
            std::vector<Entry> hits;
            const auto count = std::min<std::uint64_t>(next, Capacity);
            for (std::uint64_t index = 0; index < count; ++index) {
                const auto& entry = entries[index];
                if (entry.size != 0 && va >= entry.address && va - entry.address < entry.size) hits.push_back(entry);
            }
            std::sort(hits.begin(), hits.end(), [](const Entry& left, const Entry& right) { return left.serial > right.serial; });
            const auto now = std::chrono::steady_clock::now();
            for (std::size_t index = 0; index < hits.size() && index < 8; ++index) {
                char line[200];
                const auto& hit = hits[index];
                std::snprintf(line, sizeof(line), "[device-fault] binding %s 0x%llx size 0x%llx object type %u handle 0x%llx, %.1f ms ago (event %llu of %llu)", hit.bound ? "bound" : "UNBOUND", static_cast<unsigned long long>(hit.address), static_cast<unsigned long long>(hit.size), hit.objectType, static_cast<unsigned long long>(hit.handle), std::chrono::duration<double, std::milli>(now - hit.time).count(), static_cast<unsigned long long>(hit.serial), static_cast<unsigned long long>(serial));
                lines.emplace_back(line);
                if (hit.objectType == 9u) {
                    if (const auto label = labels.find(hit.handle); label != labels.end()) lines.emplace_back("[device-fault]   " + label->second);
                    const auto found = creators.find(hit.handle);
                    if (found != creators.end()) {
                        for (unsigned frame = 0; frame < found->second.count; ++frame) {
                            char text[200];
                            std::snprintf(text, sizeof(text), "[device-fault]   created from %s", DescribeCodeAddress(found->second.frames[frame]).c_str());
                            lines.emplace_back(text);
                        }
                    }
                }
            }
            if (hits.empty()) lines.emplace_back("[device-fault] no recorded binding covers the address");
        } catch (...) {
        }
        return lines;
    }
private:
    struct Entry {
        std::uint64_t address = 0;
        std::uint64_t size = 0;
        std::uint64_t handle = 0;
        std::uint32_t objectType = 0;
        bool bound = false;
        std::uint64_t serial = 0;
        std::chrono::steady_clock::time_point time{};
    };
    static constexpr std::uint64_t Capacity = 1u << 18u;
    static std::string DescribeCodeAddress(void* address) {
        char text[160];
#ifdef _WIN32
        HMODULE module = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(address), &module) && module != nullptr) {
            char path[MAX_PATH]{};
            GetModuleFileNameA(module, path, MAX_PATH);
            const char* name = path;
            for (const char* cursor = path; *cursor != 0; ++cursor) {
                if (*cursor == '\\' || *cursor == '/') name = cursor + 1;
            }
            std::snprintf(text, sizeof(text), "%s+0x%llx", name, static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module)));
            return text;
        }
#endif
        std::snprintf(text, sizeof(text), "%p", address);
        return text;
    }
    std::unordered_map<std::uint64_t, Creator> creators;
    std::unordered_map<std::uint64_t, std::string> labels;
    mutable std::mutex mutex;
    std::vector<Entry> entries = std::vector<Entry>(Capacity);
    std::uint64_t next = 0;
    std::uint64_t serial = 0;
};

class FreedRangeRing {
public:
    static FreedRangeRing& Instance() noexcept {
        static FreedRangeRing ring;
        return ring;
    }
    void Note(std::uint64_t address, std::uint64_t size, std::uint64_t guest, const char* kind) noexcept {
        if (address == 0 || size == 0) return;
        std::lock_guard<std::mutex> lock(mutex);
        auto& entry = entries[next % Capacity];
        entry.address = address;
        entry.size = size;
        entry.guest = guest;
        entry.kind = kind;
        entry.time = std::chrono::steady_clock::now();
        entry.serial = ++next;
    }
    std::vector<std::string> LinesFor(std::uint64_t va) const noexcept {
        std::vector<std::string> lines;
        try {
            std::lock_guard<std::mutex> lock(mutex);
            const auto now = std::chrono::steady_clock::now();
            const auto count = next < Capacity ? next : Capacity;
            std::size_t listed = 0;
            for (std::uint64_t back = 0; back < count && listed < 8; ++back) {
                const auto& entry = entries[(next - 1 - back) % Capacity];
                if (va < entry.address || va - entry.address >= entry.size) continue;
                char line[220];
                std::snprintf(line, sizeof(line), "[device-fault] freed %s device 0x%llx size 0x%llx guest 0x%llx, %.1f ms ago (event %llu of %llu)", entry.kind, static_cast<unsigned long long>(entry.address), static_cast<unsigned long long>(entry.size), static_cast<unsigned long long>(entry.guest), std::chrono::duration<double, std::milli>(now - entry.time).count(), static_cast<unsigned long long>(entry.serial), static_cast<unsigned long long>(next));
                lines.emplace_back(line);
                ++listed;
            }
        } catch (...) {
        }
        return lines;
    }
private:
    struct Entry {
        std::uint64_t address = 0;
        std::uint64_t size = 0;
        std::uint64_t guest = 0;
        const char* kind = "";
        std::chrono::steady_clock::time_point time{};
        std::uint64_t serial = 0;
    };
    static constexpr std::uint64_t Capacity = 1u << 14u;
    mutable std::mutex mutex;
    std::array<Entry, Capacity> entries{};
    std::uint64_t next = 0;
};

class LiveResourceRing {
public:
    static LiveResourceRing& Instance() noexcept {
        static LiveResourceRing store;
        return store;
    }
    LiveResourceRing() = default;
    LiveResourceRing(const LiveResourceRing&) = delete;
    LiveResourceRing& operator=(const LiveResourceRing&) = delete;
    void Note(std::uint64_t address, std::uint64_t size, const char* kind) noexcept {
        try {
            if (address == 0 || size == 0 || kind == nullptr || *kind == '\0') return;
            std::lock_guard<std::mutex> lock(mutex);
            const std::uint64_t slot = next.fetch_add(1, std::memory_order_relaxed) % DeviceFaultLiveResourceCapacity;
            Entry& entry = entries[static_cast<std::size_t>(slot)];
            std::size_t length = 0;
            while (length + 1 < sizeof(entry.kind) && kind[length] != '\0') {
                entry.kind[length] = kind[length];
                ++length;
            }
            entry.kind[length] = '\0';
            entry.size.store(size, std::memory_order_relaxed);
            entry.address.store(address, std::memory_order_release);
        } catch (...) {
        }
    }
    std::vector<std::string> LinesFor(std::uint64_t va) const noexcept {
        std::vector<std::string> lines;
        try {
            struct Candidate {
                std::uint64_t distance;
                std::uint64_t address;
                std::uint64_t size;
                char kind[16];
            };
            Candidate found[DeviceFaultLiveResourceCapacity];
            std::size_t count = 0;
            {
                std::lock_guard<std::mutex> lock(mutex);
                for (std::size_t i = 0; i < DeviceFaultLiveResourceCapacity; ++i) {
                    const std::uint64_t address = entries[i].address.load(std::memory_order_acquire);
                    if (address == 0) continue;
                    const std::uint64_t size = entries[i].size.load(std::memory_order_relaxed);
                    if (size == 0) continue;
                    std::uint64_t distance = 0;
                    if (va < address) distance = address - va;
                    else if (va - address >= size) distance = va - address - size;
                    char kind[16]{};
                    const char* stored = entries[i].kind;
                    std::size_t length = 0;
                    while (length + 1 < sizeof(kind) && stored[length] != '\0') {
                        kind[length] = stored[length];
                        ++length;
                    }
                    kind[length] = '\0';
                    found[count].distance = distance;
                    found[count].address = address;
                    found[count].size = size;
                    for (std::size_t k = 0; k < sizeof(kind); ++k) found[count].kind[k] = kind[k];
                    ++count;
                }
            }
            for (std::size_t i = 0; i < count; ++i) {
                for (std::size_t j = i + 1; j < count; ++j) {
                    if (found[j].distance < found[i].distance) {
                        Candidate tmp = found[i];
                        found[i] = found[j];
                        found[j] = tmp;
                    }
                }
            }
            const std::size_t listed = count < DeviceFaultMaxLiveResources ? count : DeviceFaultMaxLiveResources;
            for (std::size_t i = 0; i < listed; ++i) {
                char line[128];
                std::snprintf(line, sizeof(line), "[device-fault] live resource 0x%llx size 0x%llx %s", static_cast<unsigned long long>(found[i].address), static_cast<unsigned long long>(found[i].size), found[i].kind);
                lines.emplace_back(line);
            }
        } catch (...) {
        }
        return lines;
    }
private:
    struct Entry {
        std::atomic<std::uint64_t> address{0};
        std::atomic<std::uint64_t> size{0};
        char kind[16]{};
    };
    std::atomic<std::uint64_t> next{0};
    Entry entries[DeviceFaultLiveResourceCapacity]{};
    mutable std::mutex mutex;
};

inline void DeviceFaultAppendStage(char* line, std::size_t size, std::uint32_t stage) noexcept {
    const std::size_t used = strnlen(line, size);
    if (used + 1 >= size) return;
    if (stage == static_cast<std::uint32_t>(VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT)) std::snprintf(line + used, size - used, " observed at bottom-of-pipe");
    else std::snprintf(line + used, size - used, " at stage 0x%x", static_cast<unsigned>(stage));
}

inline std::vector<std::string> DeviceFaultBracketLines(const SubmitBracket& bracket, const FaultTokenRing& ring, VkQueue queue = VK_NULL_HANDLE) noexcept {
    std::vector<std::string> lines;
    try {
        if (bracket.submitSerial == 0) return lines;
        char line[256];
        if (queue == VK_NULL_HANDLE) std::snprintf(line, sizeof(line), "[device-fault] bracket: last completed %llu, in flight %llu, first not started %llu", static_cast<unsigned long long>(bracket.lastCompleted), static_cast<unsigned long long>(bracket.submitSerial), static_cast<unsigned long long>(bracket.submitSerial + 1));
        else std::snprintf(line, sizeof(line), "[device-fault] bracket: last completed %llu, in flight %llu, first not started %llu, queue 0x%llx", static_cast<unsigned long long>(bracket.lastCompleted), static_cast<unsigned long long>(bracket.submitSerial), static_cast<unsigned long long>(bracket.submitSerial + 1), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
        lines.emplace_back(line);
        if (bracket.firstToken == 0) return lines;
        if (bracket.lastToken < bracket.firstToken) return lines;
        const std::uint64_t tokens = static_cast<std::uint64_t>(bracket.lastToken) - static_cast<std::uint64_t>(bracket.firstToken) + 1;
        const std::uint64_t listed = tokens < DeviceFaultBracketTokensListed ? tokens : DeviceFaultBracketTokensListed;
        const std::uint64_t start = static_cast<std::uint64_t>(bracket.firstToken) + (tokens > listed ? tokens - listed : 0);
        for (std::uint64_t i = 0; i < listed; ++i) {
            const FaultToken token = static_cast<FaultToken>(start + i);
            const auto found = ring.Find(token);
            if (!found.has_value()) {
                if (queue == VK_NULL_HANDLE) std::snprintf(line, sizeof(line), "[device-fault] unknown token %u in batch %llu", static_cast<unsigned>(token), static_cast<unsigned long long>(bracket.submitSerial));
                else std::snprintf(line, sizeof(line), "[device-fault] unknown token %u in batch %llu queue 0x%llx", static_cast<unsigned>(token), static_cast<unsigned long long>(bracket.submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                lines.emplace_back(line);
                continue;
            }
            const std::size_t descLength = strnlen(found->desc, sizeof(found->desc));
            if (queue == VK_NULL_HANDLE) {
                if (descLength == 0) std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu: program 0x%llx variant %llu", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId));
                else std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu: program 0x%llx variant %llu %.*s", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), static_cast<int>(descLength), found->desc);
            } else if (descLength == 0) std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu queue 0x%llx: program 0x%llx variant %llu", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId));
            else std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu queue 0x%llx: program 0x%llx variant %llu %.*s", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), static_cast<int>(descLength), found->desc);
            lines.emplace_back(line);
        }
        if (tokens > listed) {
            std::snprintf(line, sizeof(line), "[device-fault] %llu more bracket tokens", static_cast<unsigned long long>(tokens - listed));
            lines.emplace_back(line);
        }
    } catch (...) {
    }
    return lines;
}

inline std::vector<std::string> DeviceFaultBatchLines(VkDeviceFaultAddressTypeEXT type, std::uint64_t address, std::uint64_t precision, std::uint64_t submitSerial, const SubmissionSnapshots& snapshots, const SubmitBracket& bracket, const FaultTokenRing& ring, VkQueue queue = VK_NULL_HANDLE) noexcept {
    std::vector<std::string> lines;
    try {
        lines = DeviceFaultBatchLines(type, address, precision, submitSerial, snapshots);
        const auto window = DeviceFaultBracketLines(bracket, ring, queue);
        lines.insert(lines.end(), window.begin(), window.end());
    } catch (...) {
    }
    return lines;
}

inline std::vector<std::string> DeviceFaultReport(VkDevice device, PFN_vkGetDeviceFaultInfoEXT faultInfo, VkQueue queue, PFN_vkGetQueueCheckpointDataNV checkpointData, std::uint64_t submitSerial = 0, const SubmissionSnapshots* snapshots = nullptr) {
    std::vector<std::string> lines;
    char line[VK_MAX_DESCRIPTION_SIZE + 128];
    if (checkpointData != nullptr && queue != VK_NULL_HANDLE) {
        std::uint32_t count = 0;
        checkpointData(queue, &count, nullptr);
        std::vector<VkCheckpointDataNV> points(count, VkCheckpointDataNV{VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV});
        if (count != 0) checkpointData(queue, &count, points.data());
        points.resize(count);
        if (points.empty()) lines.emplace_back("[device-fault] no checkpoint reached");
        for (const auto& point : points) {
            std::snprintf(line, sizeof(line), "[device-fault] checkpoint: program 0x%llx at stage 0x%x", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(point.pCheckpointMarker)), static_cast<unsigned>(point.stage));
            lines.emplace_back(line);
        }
    }
    if (faultInfo == nullptr || device == VK_NULL_HANDLE) return lines;
    VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
    if (faultInfo(device, &counts, nullptr) != VK_SUCCESS) {
        lines.emplace_back("[device-fault] vkGetDeviceFaultInfoEXT reported nothing");
        return lines;
    }
    std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
    std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
    counts.vendorBinarySize = 0;
    VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
    info.pAddressInfos = addresses.empty() ? nullptr : addresses.data();
    info.pVendorInfos = vendors.empty() ? nullptr : vendors.data();
    const auto result = faultInfo(device, &counts, &info);
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        lines.emplace_back("[device-fault] vkGetDeviceFaultInfoEXT reported nothing");
        return lines;
    }
    addresses.resize(std::min<std::size_t>(addresses.size(), counts.addressInfoCount));
    vendors.resize(std::min<std::size_t>(vendors.size(), counts.vendorInfoCount));
    std::snprintf(line, sizeof(line), "[device-fault] result %d: %s", static_cast<int>(result), DeviceFaultText(info.description).c_str());
    lines.emplace_back(line);
    for (const auto& address : addresses) {
        std::snprintf(line, sizeof(line), "[device-fault] %s at 0x%llx (precision 0x%llx)", DeviceFaultAddressKind(address.addressType), static_cast<unsigned long long>(address.reportedAddress), static_cast<unsigned long long>(address.addressPrecision));
        lines.emplace_back(line);
        if (!DeviceFaultIsMemoryAddress(address.addressType)) continue;
        if (snapshots != nullptr) {
            const auto correlated = DeviceFaultBatchLines(address.addressType, address.reportedAddress, address.addressPrecision, submitSerial, *snapshots);
            lines.insert(lines.end(), correlated.begin(), correlated.end());
        }
    }
    for (const auto& vendor : vendors) {
        std::snprintf(line, sizeof(line), "[device-fault] vendor: %s (code 0x%llx, data 0x%llx)", DeviceFaultText(vendor.description).c_str(), static_cast<unsigned long long>(vendor.vendorFaultCode), static_cast<unsigned long long>(vendor.vendorFaultData));
        lines.emplace_back(line);
    }
    return lines;
}

inline std::vector<std::string> DeviceFaultReport(VkDevice device, PFN_vkGetDeviceFaultInfoEXT faultInfo, VkQueue queue, PFN_vkGetQueueCheckpointDataNV checkpointData, std::uint64_t submitSerial, const SubmissionSnapshots* snapshots, const SubmitBracket& bracket, const FaultTokenRing& ring) noexcept {
    std::vector<std::string> lines;
    try {
        std::vector<VkCheckpointDataNV> points;
        std::uint64_t tokenSerial = 0;
        if (checkpointData != nullptr && queue != VK_NULL_HANDLE) {
            std::uint32_t count = 0;
            checkpointData(queue, &count, nullptr);
            if (count > DeviceFaultMaxInfos) count = DeviceFaultMaxInfos;
            points.assign(count, VkCheckpointDataNV{VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV});
            if (count != 0) checkpointData(queue, &count, points.data());
            points.resize(count);
            for (const auto& point : points) {
                const FaultToken token = static_cast<FaultToken>(reinterpret_cast<std::uintptr_t>(point.pCheckpointMarker));
                const auto found = ring.Find(token);
                if (found.has_value() && found->submitSerial != 0) tokenSerial = found->submitSerial;
            }
        }
        const std::uint64_t effectiveSerial = submitSerial != 0 ? submitSerial : tokenSerial;
        SubmitBracket effectiveBracket = bracket;
        if (effectiveBracket.submitSerial == 0 && effectiveSerial != 0 && snapshots != nullptr) {
            if (const auto found = snapshots->FindBracket(effectiveSerial)) effectiveBracket = *found;
        }
        const auto window = DeviceFaultBracketLines(effectiveBracket, ring, queue);
        lines.insert(lines.end(), window.begin(), window.end());
        if (effectiveSerial == 0 && device != VK_NULL_HANDLE) lines.emplace_back("[device-fault] no per-submit marker (submit serial unknown; markers need APS5_GPU_CHECKPOINTS on the main queue)");
        if (checkpointData != nullptr && queue != VK_NULL_HANDLE) {
            if (points.empty()) lines.emplace_back("[device-fault] no checkpoint reached");
            char checkpoint[256];
            for (const auto& point : points) {
                const FaultToken token = static_cast<FaultToken>(reinterpret_cast<std::uintptr_t>(point.pCheckpointMarker));
                const auto found = ring.Find(token);
                const auto kind = CheckpointKindOf(point.pCheckpointMarker);
                const std::string lead = kind == CheckpointKind::none ? std::string() : std::string(CheckpointKindName(kind)) + " after ";
                if (kind != CheckpointKind::none && token == 0) {
                    std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %s, no guest token before it on its command buffer, queue 0x%llx", CheckpointKindName(kind), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                } else if (!found.has_value()) {
                    if (kind != CheckpointKind::none) std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %s after token %u, no longer in the ring, queue 0x%llx", CheckpointKindName(kind), static_cast<unsigned>(token), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                    else std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: unknown token %u queue 0x%llx", static_cast<unsigned>(token), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                } else {
                    const std::size_t descLength = strnlen(found->desc, sizeof(found->desc));
                    if (descLength == 0) std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %stoken %u batch %llu queue 0x%llx program 0x%llx variant %llu", lead.c_str(), static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId));
                    else std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %stoken %u batch %llu queue 0x%llx program 0x%llx variant %llu %.*s", lead.c_str(), static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), static_cast<int>(descLength), found->desc);
                }
                DeviceFaultAppendStage(checkpoint, sizeof(checkpoint), point.stage);
                lines.emplace_back(checkpoint);
            }
        }
        if (faultInfo == nullptr || device == VK_NULL_HANDLE) {
            if (points.empty() && effectiveBracket.submitSerial != 0) lines.emplace_back("[device-fault] no device-side fault data; CPU-side bracket only");
            return lines;
        }
        char line[VK_MAX_DESCRIPTION_SIZE + 128];
        VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
        if (faultInfo(device, &counts, nullptr) != VK_SUCCESS) {
            lines.emplace_back("[device-fault] vkGetDeviceFaultInfoEXT reported nothing");
            return lines;
        }
        if (counts.addressInfoCount > DeviceFaultMaxInfos) counts.addressInfoCount = DeviceFaultMaxInfos;
        if (counts.vendorInfoCount > DeviceFaultMaxInfos) counts.vendorInfoCount = DeviceFaultMaxInfos;
        std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
        std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
        counts.vendorBinarySize = 0;
        VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
        info.pAddressInfos = addresses.empty() ? nullptr : addresses.data();
        info.pVendorInfos = vendors.empty() ? nullptr : vendors.data();
        const auto result = faultInfo(device, &counts, &info);
        if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
            lines.emplace_back("[device-fault] vkGetDeviceFaultInfoEXT reported nothing");
            return lines;
        }
        addresses.resize(std::min<std::size_t>(addresses.size(), counts.addressInfoCount));
        vendors.resize(std::min<std::size_t>(vendors.size(), counts.vendorInfoCount));
        std::snprintf(line, sizeof(line), "[device-fault] result %d: %s", static_cast<int>(result), DeviceFaultText(info.description).c_str());
        lines.emplace_back(line);
        for (const auto& address : addresses) {
            std::snprintf(line, sizeof(line), "[device-fault] %s at 0x%llx (precision 0x%llx)", DeviceFaultAddressKind(address.addressType), static_cast<unsigned long long>(address.reportedAddress), static_cast<unsigned long long>(address.addressPrecision));
            lines.emplace_back(line);
            if (!DeviceFaultIsMemoryAddress(address.addressType)) continue;
            if (snapshots != nullptr) {
                const auto correlated = DeviceFaultBatchLines(address.addressType, address.reportedAddress, address.addressPrecision, effectiveSerial, *snapshots);
                lines.insert(lines.end(), correlated.begin(), correlated.end());
            }
            const auto live = LiveResourceRing::Instance().LinesFor(address.reportedAddress);
            lines.insert(lines.end(), live.begin(), live.end());
            const auto freed = FreedRangeRing::Instance().LinesFor(address.reportedAddress);
            lines.insert(lines.end(), freed.begin(), freed.end());
            if (BindingReportRing::Requested()) {
                const auto bindings = BindingReportRing::Instance().LinesFor(address.reportedAddress);
                lines.insert(lines.end(), bindings.begin(), bindings.end());
            }
        }
        for (const auto& vendor : vendors) {
            std::snprintf(line, sizeof(line), "[device-fault] vendor: %s (code 0x%llx, data 0x%llx)", DeviceFaultText(vendor.description).c_str(), static_cast<unsigned long long>(vendor.vendorFaultCode), static_cast<unsigned long long>(vendor.vendorFaultData));
            lines.emplace_back(line);
        }
        if (addresses.empty() && points.empty() && effectiveBracket.submitSerial != 0) lines.emplace_back("[device-fault] no device-side fault data; CPU-side bracket only");
    } catch (...) {
    }
    return lines;
}

inline constexpr std::uint32_t DeviceFaultMaxIndirectWords = 4;

inline const char* DeviceFaultStageName(std::uint32_t stage) noexcept {
    try {
        switch (static_cast<FaultStage>(stage)) {
        case FaultStage::graphics: return "graphics";
        case FaultStage::compute: return "compute";
        case FaultStage::mesh: return "mesh";
        case FaultStage::task: return "task";
        case FaultStage::copy: return "copy";
        case FaultStage::unknown:
        default: return "unknown";
        }
    } catch (...) {
        return "unknown";
    }
}

struct DeviceFaultResidencyProbe {
    bool boundNow = false;
    bool importInFlight = false;
    bool writeWatchRefused = false;
    bool evicted = false;
    std::uint64_t evictedAtSerial = 0;
};

using DeviceFaultGuestWordsReader = bool (*)(std::uint64_t address, std::uint32_t* words, std::uint32_t count) noexcept;
enum class DeviceFaultCheckedWords : std::uint8_t {
    none,
    read,
    deviceLocal,
    released,
};
using DeviceFaultCheckedWordsReader = DeviceFaultCheckedWords (*)(FaultToken token, std::uint32_t* words, std::uint32_t count) noexcept;
inline std::atomic<DeviceFaultGuestWordsReader> deviceFaultGuestWords{nullptr};
inline std::atomic<DeviceFaultCheckedWordsReader> deviceFaultCheckedWords{nullptr};

inline std::string DeviceFaultIndirectNowLine(FaultToken token, const FaultTokenEntry& found) noexcept {
    try {
        constexpr std::uint32_t groupWords = 3;
        const auto guest = deviceFaultGuestWords.load(std::memory_order_acquire);
        if (guest == nullptr || found.argBuffer == 0 || static_cast<FaultStage>(found.stage) != FaultStage::compute) return {};
        const std::uint64_t address = found.argBuffer + found.argOffset;
        char now[224];
        int used = std::snprintf(now, sizeof(now), "[device-fault] indirect token %u now: guest 0x%llx", static_cast<unsigned>(token), static_cast<unsigned long long>(address));
        const auto append = [&](const char* text) {
            if (used > 0 && static_cast<std::size_t>(used) < sizeof(now)) used += std::snprintf(now + used, sizeof(now) - static_cast<std::size_t>(used), "%s", text);
        };
        const auto appendWords = [&](const std::uint32_t* words) {
            for (std::uint32_t i = 0; i < groupWords && used > 0 && static_cast<std::size_t>(used) < sizeof(now) - 10; ++i) {
                used += std::snprintf(now + used, sizeof(now) - static_cast<std::size_t>(used), " %08x", static_cast<unsigned>(words[i]));
            }
        };
        std::uint32_t words[groupWords] = {};
        if (guest(address, words, groupWords)) appendWords(words);
        else append(" unreadable");
        if (const auto checked = deviceFaultCheckedWords.load(std::memory_order_acquire); checked != nullptr) {
            std::uint32_t stored[groupWords] = {};
            switch (checked(token, stored, groupWords)) {
            case DeviceFaultCheckedWords::read:
                append("; checked");
                appendWords(stored);
                break;
            case DeviceFaultCheckedWords::deviceLocal: append("; checked: unavailable (device-local)"); break;
            case DeviceFaultCheckedWords::released: append("; checked: unavailable (released)"); break;
            case DeviceFaultCheckedWords::none:
            default: break;
            }
        }
        return now;
    } catch (...) {
        return {};
    }
}

inline std::string DeviceFaultIndirectLine(FaultToken token, const FaultTokenEntry& found) noexcept {
    try {
        const std::uint32_t words = found.argCount < DeviceFaultMaxIndirectWords ? found.argCount : DeviceFaultMaxIndirectWords;
        char indirect[192];
        int used = std::snprintf(indirect, sizeof(indirect), "[device-fault] indirect token %u args %u words from 0x%llx+%u stride %u:", static_cast<unsigned>(token), static_cast<unsigned>(words), static_cast<unsigned long long>(found.argBuffer), static_cast<unsigned>(found.argOffset), static_cast<unsigned>(found.argStride));
        for (std::uint32_t i = 0; i < words && used > 0 && static_cast<std::size_t>(used) < sizeof(indirect) - 10; ++i) {
            used += std::snprintf(indirect + used, sizeof(indirect) - static_cast<std::size_t>(used), " %08x", static_cast<unsigned>(found.argWords[i]));
        }
        if (used > 0 && static_cast<std::size_t>(used) < sizeof(indirect) - 15 && words != 0) std::snprintf(indirect + used, sizeof(indirect) - static_cast<std::size_t>(used), " (record-time)");
        return indirect;
    } catch (...) {
        return {};
    }
}

inline constexpr std::size_t DeviceFaultLastWorkPerQueue = 4;
inline constexpr std::size_t DeviceFaultLastWorkQueues = 8;
inline constexpr std::size_t DeviceFaultBatchWorkLines = 256;

inline std::string DeviceFaultWorkLine(const char* prefix, const FaultTokenEntry& entry) {
    const std::size_t descLength = strnlen(entry.desc, sizeof(entry.desc));
    char line[400];
    std::snprintf(line, sizeof(line), "[device-fault] %s queue 0x%x batch %llu token %u: program 0x%llx variant %llu stage %s %.*s", prefix, static_cast<unsigned>(entry.queue), static_cast<unsigned long long>(entry.submitSerial), static_cast<unsigned>(entry.token), static_cast<unsigned long long>(entry.programAddress), static_cast<unsigned long long>(entry.variantId), DeviceFaultStageName(entry.stage), static_cast<int>(descLength), entry.desc);
    return line;
}

inline void DeviceFaultAppendBatchWork(std::vector<std::string>& lines, const std::vector<FaultTokenEntry>& work, std::uint64_t serial, const char* why, const StalledProgress& progress) {
    std::vector<FaultTokenEntry> batch;
    std::size_t later = 0;
    for (const FaultTokenEntry& entry : work) {
        if (entry.submitSerial == serial) batch.push_back(entry);
        else if (entry.submitSerial > serial) ++later;
    }
    const std::vector<FaultTokenEntry> recorded = batch;
    std::size_t summarized = 0;
    std::stable_sort(batch.begin(), batch.end(), [](const FaultTokenEntry& left, const FaultTokenEntry& right) { return left.queue < right.queue; });
    std::size_t queues = 0;
    for (std::size_t i = 0; i < batch.size(); ++i) {
        if (i == 0 || batch[i].queue != batch[i - 1].queue) ++queues;
    }
    char line[400];
    std::snprintf(line, sizeof(line), "[device-fault] last recorded work in batch %llu (%s; waited on %llu, first unfinished %llu, last submitted %llu): %zu tokens on %zu queues, %zu tokens in later batches", static_cast<unsigned long long>(serial), why, static_cast<unsigned long long>(progress.waited), static_cast<unsigned long long>(progress.firstUnfinished), static_cast<unsigned long long>(progress.submitted), batch.size(), queues, later);
    lines.emplace_back(line);
    std::size_t listedQueues = 0;
    for (std::size_t begin = 0; begin < batch.size() && listedQueues < DeviceFaultLastWorkQueues; ++listedQueues) {
        std::size_t end = begin;
        while (end < batch.size() && batch[end].queue == batch[begin].queue) ++end;
        const std::size_t listed = std::min(end - begin, DeviceFaultLastWorkPerQueue);
        if (end - begin > listed) {
            std::snprintf(line, sizeof(line), "[device-fault] queue 0x%x: %zu earlier tokens in batch %llu", static_cast<unsigned>(batch[begin].queue), end - begin - listed, static_cast<unsigned long long>(serial));
            lines.emplace_back(line);
        }
        for (std::size_t i = end - listed; i < end; ++i) {
            const FaultTokenEntry& entry = batch[i];
            lines.emplace_back(DeviceFaultWorkLine("last work", entry));
            if (entry.argBuffer != 0) lines.emplace_back(DeviceFaultIndirectLine(entry.token, entry));
        }
        summarized += listed;
        begin = end;
    }
    if (queues > listedQueues) {
        std::snprintf(line, sizeof(line), "[device-fault] %zu more queues in batch %llu", queues - listedQueues, static_cast<unsigned long long>(serial));
        lines.emplace_back(line);
    }
    if (summarized == recorded.size()) return;
    std::snprintf(line, sizeof(line), "[device-fault] all recorded work in batch %llu in recorded order: %zu tokens", static_cast<unsigned long long>(serial), recorded.size());
    lines.emplace_back(line);
    std::size_t printed = 0;
    std::size_t used = 0;
    for (const FaultTokenEntry& entry : recorded) {
        const std::size_t needed = entry.argBuffer != 0 ? 2 : 1;
        if (used + needed > DeviceFaultBatchWorkLines) break;
        lines.emplace_back(DeviceFaultWorkLine("batch work", entry));
        if (entry.argBuffer != 0) lines.emplace_back(DeviceFaultIndirectLine(entry.token, entry));
        used += needed;
        ++printed;
    }
    if (printed < recorded.size()) {
        std::snprintf(line, sizeof(line), "[device-fault] %zu later tokens in batch %llu not listed (%zu lines at most)", recorded.size() - printed, static_cast<unsigned long long>(serial), DeviceFaultBatchWorkLines);
        lines.emplace_back(line);
    }
}

inline SubmitBracket DeviceFaultEffectiveBracket(VkQueue queue, PFN_vkGetQueueCheckpointDataNV checkpointData, std::uint64_t submitSerial, const SubmissionSnapshots* snapshots, const SubmitBracket& bracket, const FaultTokenRing& ring) noexcept {
    try {
        if (bracket.submitSerial != 0 || snapshots == nullptr) return bracket;
        std::uint64_t serial = submitSerial;
        if (serial == 0 && checkpointData != nullptr && queue != VK_NULL_HANDLE) {
            std::uint32_t count = 0;
            checkpointData(queue, &count, nullptr);
            if (count > DeviceFaultMaxInfos) count = DeviceFaultMaxInfos;
            std::vector<VkCheckpointDataNV> points(count, VkCheckpointDataNV{VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV});
            if (count != 0) checkpointData(queue, &count, points.data());
            points.resize(count);
            for (const auto& point : points) {
                const auto found = ring.Find(static_cast<FaultToken>(reinterpret_cast<std::uintptr_t>(point.pCheckpointMarker)));
                if (found.has_value() && found->submitSerial != 0) serial = found->submitSerial;
            }
        }
        if (serial != 0) {
            if (const auto found = snapshots->FindBracket(serial)) return *found;
        }
    } catch (...) {
    }
    return bracket;
}

inline std::vector<std::string> DeviceFaultLastWorkLines(const FaultTokenRing& ring, const StalledBatches& stalled, std::uint64_t recorderId = 0) noexcept {
    std::vector<std::string> lines;
    try {
        std::vector<FaultTokenEntry> work;
        for (const FaultTokenEntry& entry : ring.Recorded()) {
            if (entry.recorderId == recorderId && entry.stage != static_cast<std::uint32_t>(FaultStage::unknown)) work.push_back(entry);
        }
        if (work.empty()) {
            lines.emplace_back("[device-fault] last recorded work: none in the fault-token ring (draw and dispatch tokens need APS5_GPU_CHECKPOINTS; draws are tracked on queue 0 only)");
            return lines;
        }
        const auto holds = [&work](std::uint64_t serial) {
            return std::any_of(work.begin(), work.end(), [serial](const FaultTokenEntry& entry) { return entry.submitSerial == serial; });
        };
        const StalledProgress progress = stalled.Progress();
        const std::uint64_t waited = progress.waited;
        const std::uint64_t firstUnfinished = progress.firstUnfinished;
        const std::uint64_t submitted = progress.submitted;
        std::uint64_t serial = 0;
        const char* why = "";
        if (waited != 0 && firstUnfinished != 0 && firstUnfinished <= waited) {
            serial = firstUnfinished;
            why = progress.sampled ? "the first batch the GPU had not finished" : "the first batch not seen finished before a timed-out wait, inferred without a completion sample";
        } else if (waited != 0) {
            serial = waited;
            why = "the batch a timed-out wait was for";
        } else if (firstUnfinished != 0 && (submitted == 0 || firstUnfinished <= submitted)) {
            serial = firstUnfinished;
            why = "the first batch not yet seen finished";
        }
        if (serial != 0 && holds(serial)) {
            DeviceFaultAppendBatchWork(lines, work, serial, why, progress);
            return lines;
        }
        if (serial != 0) {
            char line[160];
            std::snprintf(line, sizeof(line), "[device-fault] no recorded work for batch %llu (%s) in the fault-token ring", static_cast<unsigned long long>(serial), why);
            lines.emplace_back(line);
        }
        const std::uint64_t attempted = progress.attempted > submitted ? progress.attempted : 0;
        const std::uint64_t limit = attempted != 0 ? attempted : submitted;
        std::uint64_t newest = 0;
        for (const FaultTokenEntry& entry : work) {
            if ((limit == 0 || entry.submitSerial <= limit) && entry.submitSerial > newest) newest = entry.submitSerial;
        }
        if (newest == 0) {
            lines.emplace_back("[device-fault] last recorded work: no submitted batch in the fault-token ring");
            return lines;
        }
        const char* newestWhy = attempted != 0 && newest == attempted ? "the batch being submitted when the loss was reported, submit outcome unknown" : submitted != 0 ? "the newest submitted batch in the ring" : "the newest batch in the ring";
        DeviceFaultAppendBatchWork(lines, work, newest, newestWhy, progress);
    } catch (...) {
    }
    return lines;
}

inline std::vector<std::string> DeviceFaultResidencyLines(std::uint64_t va, std::uint64_t submitSerial, const SubmissionSnapshots* snapshots, const DeviceFaultResidencyProbe& probe) noexcept {
    std::vector<std::string> lines;
    try {
        char line[128];
        if (probe.writeWatchRefused) {
            std::snprintf(line, sizeof(line), "[device-fault] residency 0x%llx write-watch refused", static_cast<unsigned long long>(va));
            lines.emplace_back(line);
            return lines;
        }
        if (probe.importInFlight) {
            std::snprintf(line, sizeof(line), "[device-fault] residency 0x%llx import in flight", static_cast<unsigned long long>(va));
            lines.emplace_back(line);
            return lines;
        }
        if (probe.evicted) {
            if (probe.evictedAtSerial != 0) std::snprintf(line, sizeof(line), "[device-fault] residency 0x%llx evicted at serial %llu", static_cast<unsigned long long>(va), static_cast<unsigned long long>(probe.evictedAtSerial));
            else std::snprintf(line, sizeof(line), "[device-fault] residency 0x%llx evicted", static_cast<unsigned long long>(va));
            lines.emplace_back(line);
            return lines;
        }
        bool snapshotFound = false;
        bool covered = false;
        if (snapshots != nullptr && submitSerial != 0) {
            if (const auto found = snapshots->Find(submitSerial)) {
                snapshotFound = true;
                if (found->ranges != nullptr) {
                    for (const auto& range : *found->ranges) {
                        if (range.begin <= va && va < range.end) {
                            covered = true;
                            break;
                        }
                    }
                }
            }
        }
        if (snapshotFound && !covered && !probe.boundNow) {
            std::snprintf(line, sizeof(line), "[device-fault] residency 0x%llx never bound", static_cast<unsigned long long>(va));
            lines.emplace_back(line);
            return lines;
        }
        std::snprintf(line, sizeof(line), "[device-fault] residency 0x%llx unknown", static_cast<unsigned long long>(va));
        lines.emplace_back(line);
    } catch (...) {
    }
    return lines;
}

struct DeviceFaultStageLinesTag {};

inline std::vector<std::string> DeviceFaultBracketLines(const SubmitBracket& bracket, const FaultTokenRing& ring, VkQueue queue, DeviceFaultStageLinesTag) noexcept {
    std::vector<std::string> lines;
    try {
        if (bracket.submitSerial == 0) return lines;
        char line[320];
        if (queue == VK_NULL_HANDLE) std::snprintf(line, sizeof(line), "[device-fault] bracket: last completed %llu, in flight %llu, first not started %llu", static_cast<unsigned long long>(bracket.lastCompleted), static_cast<unsigned long long>(bracket.submitSerial), static_cast<unsigned long long>(bracket.submitSerial + 1));
        else std::snprintf(line, sizeof(line), "[device-fault] bracket: last completed %llu, in flight %llu, first not started %llu, queue 0x%llx", static_cast<unsigned long long>(bracket.lastCompleted), static_cast<unsigned long long>(bracket.submitSerial), static_cast<unsigned long long>(bracket.submitSerial + 1), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
        lines.emplace_back(line);
        if (bracket.firstToken == 0) return lines;
        if (bracket.lastToken < bracket.firstToken) return lines;
        const std::uint64_t tokens = static_cast<std::uint64_t>(bracket.lastToken) - static_cast<std::uint64_t>(bracket.firstToken) + 1;
        const std::uint64_t listed = tokens < DeviceFaultBracketTokensListed ? tokens : DeviceFaultBracketTokensListed;
        const std::uint64_t start = static_cast<std::uint64_t>(bracket.firstToken) + (tokens > listed ? tokens - listed : 0);
        for (std::uint64_t i = 0; i < listed; ++i) {
            const FaultToken token = static_cast<FaultToken>(start + i);
            const auto found = ring.Find(token);
            if (!found.has_value()) {
                if (queue == VK_NULL_HANDLE) std::snprintf(line, sizeof(line), "[device-fault] unknown token %u in batch %llu", static_cast<unsigned>(token), static_cast<unsigned long long>(bracket.submitSerial));
                else std::snprintf(line, sizeof(line), "[device-fault] unknown token %u in batch %llu queue 0x%llx", static_cast<unsigned>(token), static_cast<unsigned long long>(bracket.submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                lines.emplace_back(line);
                continue;
            }
            const char* stage = DeviceFaultStageName(found->stage);
            const std::size_t descLength = strnlen(found->desc, sizeof(found->desc));
            if (queue == VK_NULL_HANDLE) {
                if (descLength == 0) std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu: program 0x%llx variant %llu stage %s", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), stage);
                else std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu: program 0x%llx variant %llu stage %s %.*s", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), stage, static_cast<int>(descLength), found->desc);
            } else if (descLength == 0) std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu queue 0x%llx: program 0x%llx variant %llu stage %s", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), stage);
            else std::snprintf(line, sizeof(line), "[device-fault] token %u in batch %llu queue 0x%llx: program 0x%llx variant %llu stage %s %.*s", static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), stage, static_cast<int>(descLength), found->desc);
            lines.emplace_back(line);
            if (found->argBuffer != 0) {
                lines.emplace_back(DeviceFaultIndirectLine(token, *found));
                if (auto now = DeviceFaultIndirectNowLine(token, *found); !now.empty()) lines.emplace_back(std::move(now));
            }
        }
        if (tokens > listed) {
            std::snprintf(line, sizeof(line), "[device-fault] %llu more bracket tokens", static_cast<unsigned long long>(tokens - listed));
            lines.emplace_back(line);
        }
    } catch (...) {
    }
    return lines;
}

inline std::vector<std::string> DeviceFaultReport(VkDevice device, PFN_vkGetDeviceFaultInfoEXT faultInfo, VkQueue queue, PFN_vkGetQueueCheckpointDataNV checkpointData, std::uint64_t submitSerial, const SubmissionSnapshots* snapshots, const SubmitBracket& bracket, const FaultTokenRing& ring, DeviceFaultResidencyProbe (*residencyFor)(std::uint64_t va)) noexcept {
    std::vector<std::string> lines;
    try {
        std::vector<VkCheckpointDataNV> points;
        std::uint64_t tokenSerial = 0;
        if (checkpointData != nullptr && queue != VK_NULL_HANDLE) {
            std::uint32_t count = 0;
            checkpointData(queue, &count, nullptr);
            if (count > DeviceFaultMaxInfos) count = DeviceFaultMaxInfos;
            points.assign(count, VkCheckpointDataNV{VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV});
            if (count != 0) checkpointData(queue, &count, points.data());
            points.resize(count);
            for (const auto& point : points) {
                const FaultToken token = static_cast<FaultToken>(reinterpret_cast<std::uintptr_t>(point.pCheckpointMarker));
                const auto found = ring.Find(token);
                if (found.has_value() && found->submitSerial != 0) tokenSerial = found->submitSerial;
            }
        }
        const std::uint64_t effectiveSerial = submitSerial != 0 ? submitSerial : tokenSerial;
        SubmitBracket effectiveBracket = bracket;
        if (effectiveBracket.submitSerial == 0 && effectiveSerial != 0 && snapshots != nullptr) {
            if (const auto found = snapshots->FindBracket(effectiveSerial)) effectiveBracket = *found;
        }
        const auto window = DeviceFaultBracketLines(effectiveBracket, ring, queue, DeviceFaultStageLinesTag{});
        lines.insert(lines.end(), window.begin(), window.end());
        if (effectiveSerial == 0 && device != VK_NULL_HANDLE) lines.emplace_back("[device-fault] no per-submit marker (submit serial unknown; markers need APS5_GPU_CHECKPOINTS on the main queue)");
        if (checkpointData != nullptr && queue != VK_NULL_HANDLE) {
            if (points.empty()) lines.emplace_back("[device-fault] no checkpoint reached");
            char checkpoint[320];
            for (const auto& point : points) {
                const FaultToken token = static_cast<FaultToken>(reinterpret_cast<std::uintptr_t>(point.pCheckpointMarker));
                const auto found = ring.Find(token);
                const auto kind = CheckpointKindOf(point.pCheckpointMarker);
                const std::string lead = kind == CheckpointKind::none ? std::string() : std::string(CheckpointKindName(kind)) + " after ";
                if (kind != CheckpointKind::none && token == 0) {
                    std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %s, no guest token before it on its command buffer, queue 0x%llx", CheckpointKindName(kind), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                } else if (!found.has_value()) {
                    if (kind != CheckpointKind::none) std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %s after token %u, no longer in the ring, queue 0x%llx", CheckpointKindName(kind), static_cast<unsigned>(token), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                    else std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: unknown token %u queue 0x%llx", static_cast<unsigned>(token), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)));
                } else {
                    const char* stage = DeviceFaultStageName(found->stage);
                    const std::size_t descLength = strnlen(found->desc, sizeof(found->desc));
                    if (descLength == 0) std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %stoken %u batch %llu queue 0x%llx program 0x%llx variant %llu stage %s", lead.c_str(), static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), stage);
                    else std::snprintf(checkpoint, sizeof(checkpoint), "[device-fault] checkpoint: %stoken %u batch %llu queue 0x%llx program 0x%llx variant %llu stage %s %.*s", lead.c_str(), static_cast<unsigned>(token), static_cast<unsigned long long>(found->submitSerial), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(queue)), static_cast<unsigned long long>(found->programAddress), static_cast<unsigned long long>(found->variantId), stage, static_cast<int>(descLength), found->desc);
                    if (found->argBuffer != 0) {
                        DeviceFaultAppendStage(checkpoint, sizeof(checkpoint), point.stage);
                        lines.emplace_back(checkpoint);
                        lines.emplace_back(DeviceFaultIndirectLine(token, *found));
                        if (auto now = DeviceFaultIndirectNowLine(token, *found); !now.empty()) lines.emplace_back(std::move(now));
                        continue;
                    }
                }
                DeviceFaultAppendStage(checkpoint, sizeof(checkpoint), point.stage);
                lines.emplace_back(checkpoint);
            }
        }
        if (faultInfo == nullptr || device == VK_NULL_HANDLE) {
            if (points.empty() && effectiveBracket.submitSerial != 0) lines.emplace_back("[device-fault] no device-side fault data; CPU-side bracket only");
            return lines;
        }
        char line[VK_MAX_DESCRIPTION_SIZE + 128];
        VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
        if (faultInfo(device, &counts, nullptr) != VK_SUCCESS) {
            lines.emplace_back("[device-fault] vkGetDeviceFaultInfoEXT reported nothing");
            return lines;
        }
        if (counts.addressInfoCount > DeviceFaultMaxInfos) counts.addressInfoCount = DeviceFaultMaxInfos;
        if (counts.vendorInfoCount > DeviceFaultMaxInfos) counts.vendorInfoCount = DeviceFaultMaxInfos;
        std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
        std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
        counts.vendorBinarySize = 0;
        VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
        info.pAddressInfos = addresses.empty() ? nullptr : addresses.data();
        info.pVendorInfos = vendors.empty() ? nullptr : vendors.data();
        const auto result = faultInfo(device, &counts, &info);
        if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
            lines.emplace_back("[device-fault] vkGetDeviceFaultInfoEXT reported nothing");
            return lines;
        }
        addresses.resize(std::min<std::size_t>(addresses.size(), counts.addressInfoCount));
        vendors.resize(std::min<std::size_t>(vendors.size(), counts.vendorInfoCount));
        std::snprintf(line, sizeof(line), "[device-fault] result %d: %s", static_cast<int>(result), DeviceFaultText(info.description).c_str());
        lines.emplace_back(line);
        for (const auto& address : addresses) {
            std::snprintf(line, sizeof(line), "[device-fault] %s at 0x%llx (precision 0x%llx)", DeviceFaultAddressKind(address.addressType), static_cast<unsigned long long>(address.reportedAddress), static_cast<unsigned long long>(address.addressPrecision));
            lines.emplace_back(line);
            if (!DeviceFaultIsMemoryAddress(address.addressType)) continue;
            if (snapshots != nullptr) {
                const auto correlated = DeviceFaultBatchLines(address.addressType, address.reportedAddress, address.addressPrecision, effectiveSerial, *snapshots);
                lines.insert(lines.end(), correlated.begin(), correlated.end());
            }
            const auto live = LiveResourceRing::Instance().LinesFor(address.reportedAddress);
            lines.insert(lines.end(), live.begin(), live.end());
            const auto freed = FreedRangeRing::Instance().LinesFor(address.reportedAddress);
            lines.insert(lines.end(), freed.begin(), freed.end());
            if (BindingReportRing::Requested()) {
                const auto bindings = BindingReportRing::Instance().LinesFor(address.reportedAddress);
                lines.insert(lines.end(), bindings.begin(), bindings.end());
            }
            try {
                DeviceFaultResidencyProbe probe{};
                bool hasProbe = false;
                if (residencyFor != nullptr) {
                    probe = residencyFor(address.reportedAddress);
                    hasProbe = true;
                }
                if (!hasProbe) {
                    char residency[128];
                    std::snprintf(residency, sizeof(residency), "[device-fault] residency 0x%llx unknown", static_cast<unsigned long long>(address.reportedAddress));
                    lines.emplace_back(residency);
                } else {
                    const auto verdict = DeviceFaultResidencyLines(address.reportedAddress, effectiveSerial, snapshots, probe);
                    lines.insert(lines.end(), verdict.begin(), verdict.end());
                }
            } catch (...) {
                char residency[128];
                std::snprintf(residency, sizeof(residency), "[device-fault] residency 0x%llx unknown", static_cast<unsigned long long>(address.reportedAddress));
                lines.emplace_back(residency);
            }
        }
        for (const auto& vendor : vendors) {
            std::snprintf(line, sizeof(line), "[device-fault] vendor: %s (code 0x%llx, data 0x%llx)", DeviceFaultText(vendor.description).c_str(), static_cast<unsigned long long>(vendor.vendorFaultCode), static_cast<unsigned long long>(vendor.vendorFaultData));
            lines.emplace_back(line);
        }
        if (addresses.empty() && points.empty() && effectiveBracket.submitSerial != 0) lines.emplace_back("[device-fault] no device-side fault data; CPU-side bracket only");
    } catch (...) {
    }
    return lines;
}

}

#endif
